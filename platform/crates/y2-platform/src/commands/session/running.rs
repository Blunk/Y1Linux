//! One program in front, from its start to its end.
// SPDX-License-Identifier: GPL-2.0-only
use super::{
    catalog::{self, Entry},
    daemon::Session,
    front,
    input::Buttons,
    policy::{Act, Policy},
    server::{Asked, Request, SOCKET},
};
use crate::{commands::service::update, reply::Failure};
use serde_json::{json, Value};
use std::{
    fs,
    os::{
        fd::{AsFd, AsRawFd, OwnedFd},
        unix::{
            fs::{DirBuilderExt, OpenOptionsExt, PermissionsExt},
            process::ExitStatusExt,
        },
    },
    process::{Child, Command, ExitStatus, Stdio},
    time::Duration,
};
use y2p_core::{command, front::ProcessIdentity, sys, Root};

/// A chosen home that has not drawn by then is given up.
const FIRST_FRAME: f64 = 30.0;
/// The light of a program that never says `ready`.
const LIGHT_ANYWAY: f64 = 3.0;
/// From SIGTERM to SIGKILL when another program follows (the home saves its session).
const STOP_FOR_NEXT: f64 = 5.0;
/// The same when the player shuts down (its step for this is 3 s).
const STOP_FOR_SHUTDOWN: f64 = 2.0;

/// Why a program is no longer in front.
#[derive(Debug)]
pub enum End {
    Exited(ExitStatus),
    NoFirstFrame,
    /// The session itself was asked to stop.
    Stopped,
    Open(Box<Entry>),
    /// Back to the home (whichever is chosen now).
    Home,
    /// The owner held Power.
    PowerOff,
}

pub struct Running<'s> {
    session: &'s mut Session,
    entry: Entry,
    child: Child,
    identity: ProcessIdentity,
    exited: OwnedFd,
    started: f64,
    drawn: bool,
    /// When the light goes on for a program that has not said `ready`.
    light_at: Option<f64>,
    /// The session's own Power handling (none for a program that owns it).
    policy: Option<Policy>,
    buttons: Buttons,
}

/// A private directory of the program's, its parents made; a link in its place refuses the start.
fn private(root: &Root, name: &str) -> Result<(), Failure> {
    let path = root.path(name);
    match fs::symlink_metadata(&path) {
        Ok(meta) if !meta.is_dir() => return Err(Failure::value("unsafe_program_directory")),
        Ok(_) => {}
        Err(_) => fs::DirBuilder::new()
            .recursive(true)
            .mode(0o700)
            .create(&path)?,
    }
    Ok(fs::set_permissions(
        &path,
        fs::Permissions::from_mode(0o700),
    )?)
}

fn spawn(root: &Root, entry: &Entry) -> Result<Child, Failure> {
    let logs = entry.logs();
    let mut directories = entry.manifest.directories.clone();
    directories.push(logs.clone());
    if !entry.is_image() {
        directories.push(entry.data());
    }
    for directory in &directories {
        private(root, directory)?;
    }
    // Replaced at every start, so it stays small.
    let errors = fs::OpenOptions::new()
        .write(true)
        .create(true)
        .truncate(true)
        .mode(0o600)
        .custom_flags(libc::O_NOFOLLOW)
        .open(root.path(&format!("{logs}/startup-last.jsonl")))?;
    let mut child = Command::new(root.path(&entry.exec()));
    child
        .args(&entry.manifest.args)
        .current_dir(root.path(&entry.directory()))
        .env("Y2_SESSION_SOCKET", root.path(SOCKET))
        .env("Y2_PROGRAM_ID", entry.id())
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(errors);
    if !entry.is_image() {
        let data = root.path(&entry.data());
        child.env("Y2_PROGRAM_DATA", &data).env("HOME", &data);
    }
    command::new_session(&mut child);
    Ok(child.spawn()?)
}

impl<'s> Running<'s> {
    pub fn start(session: &'s mut Session, entry: &Entry) -> Result<Self, Failure> {
        if !entry.manifest.splash_handoff {
            front::end_boot_screen(&session.root);
        }
        let mut child = spawn(&session.root, entry)?;
        let watched = (|| {
            let pid = child.id();
            let identity = session.identity_of(pid.into())?;
            Ok((identity, sys::pidfd_open(pid as libc::pid_t)?))
        })();
        let (identity, exited) = match watched {
            Ok(watched) => watched,
            Err(error) => {
                let _ = child.kill();
                let _ = child.wait();
                return Err(error);
            }
        };
        let now = session.now();
        let managed = entry.managed();
        let running = Self {
            policy: managed.then(|| Policy::new(!entry.is_home(), session.unscaled(now))),
            buttons: if managed {
                Buttons::open(&session.root)
            } else {
                Buttons::none()
            },
            light_at: managed.then_some(now + session.scaled(LIGHT_ANYWAY)),
            session,
            entry: entry.clone(),
            child,
            identity,
            exited,
            started: now,
            drawn: false,
        };
        running.publish();
        Ok(running)
    }

    fn publish(&self) {
        let written = front::publish(
            &self.session.root,
            &self.entry,
            self.identity,
            self.session.identity,
        );
        self.session.note("front.json", written);
    }

    pub fn seconds(&self) -> f64 {
        self.session.now() - self.started
    }

    /// Until the program ends or has to.
    pub fn run(&mut self) -> Result<End, Failure> {
        loop {
            let deadline = self.deadline();
            let woken = self.session.wait(
                deadline,
                std::iter::once(self.exited.as_fd()).chain(self.buttons.fds()),
            )?;
            if woken.stop {
                return Ok(End::Stopped);
            }
            if let Some(status) = self.child.try_wait()? {
                return Ok(End::Exited(status));
            }
            for asked in self.session.server.read() {
                if let Some(end) = self.serve(asked) {
                    return Ok(end);
                }
            }
            if let Some(end) = self.buttons_and_clock() {
                return Ok(end);
            }
        }
    }

    /// The first frame is only waited for where another home can take over.
    fn first_frame_due(&self) -> Option<f64> {
        let waits = self.policy.is_some() && self.entry.is_home() && !self.drawn;
        waits.then(|| self.started + self.session.scaled(FIRST_FRAME))
    }

    fn deadline(&self) -> Option<f64> {
        [
            self.policy
                .as_ref()
                .and_then(Policy::deadline)
                .map(|at| self.session.scaled(at)),
            self.light_at,
            self.first_frame_due(),
        ]
        .into_iter()
        .flatten()
        .min_by(f64::total_cmp)
    }

    fn buttons_and_clock(&mut self) -> Option<End> {
        let now = self.session.now();
        if self.first_frame_due().is_some_and(|at| now >= at) {
            return Some(End::NoFirstFrame);
        }
        if self.light_at.is_some_and(|at| now >= at) {
            self.light_at = None;
            front::light(&self.session.root, true);
        }
        let keys = self.buttons.read();
        let now = self.session.unscaled(now);
        let policy = self.policy.as_mut()?;
        let mut acts: Vec<Act> = Vec::new();
        for (key, down) in keys {
            // What was due before this key counts first (a hold that ended just now).
            acts.extend(policy.due(now));
            acts.extend(policy.key(key, down, now));
        }
        acts.extend(policy.due(now));
        acts.into_iter().find_map(|act| self.act(act))
    }

    fn tell(&mut self, event: &str) {
        let leader = self.child.id();
        self.session
            .server
            .tell(|pid| sys::session_of(pid) == Some(leader), event);
    }

    fn act(&mut self, act: Act) -> Option<End> {
        let root = &self.session.root;
        match act {
            Act::ScreenOff => {
                front::light(root, false);
                self.light_at = None;
                self.tell("screen_off");
            }
            Act::ScreenOn => {
                self.tell("screen_on");
                front::light(&self.session.root, true);
            }
            Act::Sleep => {
                // On its own thread: the helper it starts asks this loop for `sleep_prepare`. The
                // command, not the function: a refusal is in the sleep receipt either way.
                let root = root.clone();
                let argv = ["/usr/sbin/y2-platform", "sleep", "request"];
                std::thread::spawn(move || drop(command::run(&root, &argv, 20.0)));
            }
            Act::PowerOff => return Some(End::PowerOff),
            Act::Leave => return Some(End::Home),
        }
        None
    }

    fn serve(&mut self, asked: Asked) -> Option<End> {
        let own = sys::session_of(asked.pid) == Some(self.child.id());
        if asked.request.only_from_program() && !own {
            return None;
        }
        let (client, now) = (asked.client, self.session.unscaled(self.session.now()));
        match asked.request {
            Request::Ready => self.ready(),
            Request::ScreenIsOff => {
                if let Some(policy) = &mut self.policy {
                    policy.screen_is_off(now);
                }
            }
            Request::KeepAwake(on) => {
                if let Some(policy) = &mut self.policy {
                    policy.keep_awake(on, now);
                }
            }
            Request::Open(id) => {
                let found = self.openable(&id);
                let answer = found.as_ref().map(drop).map_err(|e| (*e).to_owned());
                self.session.server.answer(client, answer);
                return found.ok().map(|entry| End::Open(Box::new(entry)));
            }
            Request::Close => {
                let app = !self.entry.is_home();
                let answer = app.then_some(()).ok_or_else(|| "no_app_open".to_owned());
                self.session.server.answer(client, answer);
                return app.then_some(End::Home);
            }
            Request::Home => {
                self.session.server.answer(client, Ok(()));
                let wanted = self.session.home().map(|e| e.id().to_owned());
                return (wanted.as_deref() != Some(self.entry.id())).then_some(End::Home);
            }
            Request::Status(id) => {
                let status = self.status();
                self.session.server.result(client, &id, Ok(status));
            }
            Request::SleepPrepare(id) => {
                let dark = self.policy.as_ref().is_some_and(Policy::dark_confirmed);
                let answer = dark
                    .then(|| json!({"sleep_ready": true, "screen_off": true}))
                    .ok_or("screen_not_off");
                self.session.server.result(client, &id, answer);
            }
            Request::SleepRestore { id, dark } => {
                let act = self.policy.as_mut().and_then(|p| p.woke(dark, now));
                let lit = self.policy.as_ref().is_some_and(Policy::lit);
                let answer = json!({"sleep_ready": false, "screen_off": !lit});
                self.session.server.result(client, &id, Ok(answer));
                return act.and_then(|act| self.act(act));
            }
            Request::Unknown => {
                let answer = Err("unknown_request".to_owned());
                self.session.server.answer(client, answer);
            }
        }
        None
    }

    fn ready(&mut self) {
        if self.drawn {
            return;
        }
        self.drawn = true;
        self.light_at = None;
        front::light(&self.session.root, true);
        let written = front::drawn(&self.session.root, self.identity);
        self.session.note("application-ready.json", written);
    }

    /// What the update health check reads (Reborn answers the same fields).
    fn status(&self) -> Value {
        json!({
            "healthy": self.drawn,
            "graphics": {"available": self.drawn},
            "uptime_seconds": self.seconds() as i64,
        })
    }

    fn openable(&self, id: &str) -> Result<Entry, &'static str> {
        let root = &self.session.root;
        if root.path("/run/y2/shutdown.json").exists() {
            return Err("shutting_down");
        }
        if update::journal_state(root).installing() {
            return Err("update_check");
        }
        let entry = catalog::find(root, id).ok_or("not_installed")?;
        (!entry.is_home()).then_some(entry).ok_or("not_an_app")
    }

    /// End the program: SIGTERM, then SIGKILL.
    pub fn stop(mut self, end: &End) {
        let limit = match end {
            End::Stopped => STOP_FOR_SHUTDOWN,
            _ => STOP_FOR_NEXT,
        };
        let limit = self.session.scaled(limit);
        if !matches!(end, End::Exited(_)) {
            // Its whole process group (it leads one): a script's child too. Not for a program
            // that owns Power: Reborn's own platform requests outlive it.
            let pid = self.child.id() as libc::pid_t;
            let group = if self.policy.is_some() { -pid } else { pid };
            let _ = sys::kill(group, libc::SIGTERM);
            let mut gone = [libc::pollfd {
                fd: self.exited.as_raw_fd(),
                events: libc::POLLIN,
                revents: 0,
            }];
            let wait = Duration::from_secs_f64(limit);
            let _ = sys::poll(&mut gone, wait, sys::Rounding::Up);
            let _ = sys::kill(group, libc::SIGKILL);
            // Not waited for without end: a process in uninterruptible I/O stays until the kernel
            // lets it go.
            let _ = sys::poll(&mut gone, Duration::from_secs(1), sys::Rounding::Up);
            let _ = self.child.try_wait();
        }
        // The buffer the display falls back to is an old picture: never lit.
        front::light(&self.session.root, false);
        let leader = self.child.id();
        self.session
            .server
            .forget(|pid| sys::session_of(pid).is_none_or(|s| s == leader));
    }
}

/// `exited` with its code, or `signalled` with its signal.
pub fn describe(status: ExitStatus) -> (&'static str, Option<i32>) {
    match status.signal() {
        Some(signal) => ("signalled", Some(signal)),
        None => ("exited", status.code()),
    }
}

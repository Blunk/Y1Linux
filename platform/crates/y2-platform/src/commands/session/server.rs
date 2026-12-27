//! The session's socket (`/run/y2/session.sock`), JSON lines both ways:
//!
//! - the program in front keeps a connection and says `ready`, `screen_is_off` and `keep_awake`; it is
//!   told `screen_off` and `screen_on` (its end is SIGTERM);
//! - `y2-platform app` and any program ask `open`, `close` and `home`, answered `{"ok": …}`;
//! - sleep and the update health check ask `status`, `sleep_prepare` and `sleep_restore` in the form
//!   Reborn's control socket has (`{"version", "id", "command": {"op"}}`).
// SPDX-License-Identifier: GPL-2.0-only
use crate::{
    commands::power::unix,
    reply::{At, Failure},
};
use serde::{Deserialize, Serialize};
use serde_json::{json, Value};
use std::{
    io::{ErrorKind, Read, Write},
    os::{
        fd::{AsFd, BorrowedFd},
        unix::{
            fs::FileTypeExt,
            net::{UnixListener, UnixStream},
        },
    },
};
use y2p_core::{sys, Root};

pub const SOCKET: &str = "/run/y2/session.sock";
pub const LINE_LIMIT: usize = 4096;
const CLIENTS: usize = 8;

/// The answer to `open`, `close` and `home`.
#[derive(Debug, Serialize, Deserialize)]
pub struct Answer {
    pub ok: bool,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub reason: Option<String>,
}

#[derive(Debug, PartialEq)]
pub enum Request {
    Ready,
    ScreenIsOff,
    KeepAwake(bool),
    Open(String),
    Close,
    Home,
    /// A platform request with its id, to answer with [`Server::result`].
    Status(Value),
    SleepPrepare(Value),
    SleepRestore {
        id: Value,
        dark: bool,
    },
    Unknown,
}

#[derive(Deserialize)]
struct Line {
    #[serde(default)]
    op: String,
    #[serde(default)]
    id: Value,
    #[serde(default)]
    on: bool,
    command: Option<Command>,
}

#[derive(Deserialize)]
struct Command {
    op: String,
    #[serde(default)]
    dark: bool,
}

impl Request {
    fn read(line: &[u8]) -> Request {
        let Ok(line) = serde_json::from_slice::<Line>(line) else {
            return Request::Unknown;
        };
        if let Some(command) = line.command {
            return match command.op.as_str() {
                "status" => Request::Status(line.id),
                "sleep_prepare" => Request::SleepPrepare(line.id),
                "sleep_restore" => Request::SleepRestore {
                    id: line.id,
                    dark: command.dark,
                },
                _ => Request::Unknown,
            };
        }
        match (line.op.as_str(), line.id) {
            ("ready", _) => Request::Ready,
            ("screen_is_off", _) => Request::ScreenIsOff,
            ("keep_awake", _) => Request::KeepAwake(line.on),
            ("open", Value::String(id)) => Request::Open(id),
            ("close", _) => Request::Close,
            ("home", _) => Request::Home,
            _ => Request::Unknown,
        }
    }

    /// Whether only the program in front may say it.
    pub fn only_from_program(&self) -> bool {
        matches!(
            self,
            Request::Ready | Request::ScreenIsOff | Request::KeepAwake(_)
        )
    }
}

struct Client {
    key: u64,
    stream: UnixStream,
    input: Vec<u8>,
    /// The peer's process.
    pid: i64,
}

pub struct Server {
    listener: UnixListener,
    clients: Vec<Client>,
    next: u64,
}

/// A request and who made it.
pub struct Asked {
    pub client: u64,
    pub pid: i64,
    pub request: Request,
}

impl Server {
    pub fn listen(root: &Root) -> Result<Self, Failure> {
        let path = root.path(SOCKET);
        if let Ok(meta) = std::fs::symlink_metadata(&path) {
            if !meta.file_type().is_socket() {
                return Err(Failure::value("unsafe_session_socket_path"));
            }
            std::fs::remove_file(&path).at(&path)?;
        }
        Ok(Self {
            listener: unix::listen(&path)?,
            clients: Vec::new(),
            next: 0,
        })
    }

    pub fn fds(&self) -> impl Iterator<Item = BorrowedFd<'_>> {
        std::iter::once(self.listener.as_fd()).chain(self.clients.iter().map(|c| c.stream.as_fd()))
    }

    fn accept(&mut self) {
        while let Ok((stream, _)) = self.listener.accept() {
            let peer = sys::peer_credentials(stream.as_fd());
            // Its own user only: root on the player.
            let Some((pid, _)) = peer
                .ok()
                .filter(|(_, uid)| sys::own_uid().is_ok_and(|own| own == *uid))
            else {
                continue;
            };
            if self.clients.len() >= CLIENTS || stream.set_nonblocking(true).is_err() {
                continue;
            }
            self.next += 1;
            self.clients.push(Client {
                key: self.next,
                stream,
                input: Vec::new(),
                pid: i64::from(pid),
            });
        }
    }

    /// Everything asked since the last call. A client that closed or talks too much is dropped.
    pub fn read(&mut self) -> Vec<Asked> {
        self.accept();
        let mut asked = Vec::new();
        self.clients.retain_mut(|client| {
            let mut block = [0u8; 1024];
            let open = loop {
                match client.stream.read(&mut block) {
                    Ok(0) => break false,
                    Ok(n) => client.input.extend_from_slice(&block[..n]),
                    Err(e) if e.kind() == ErrorKind::Interrupted => {}
                    Err(e) => break e.kind() == ErrorKind::WouldBlock,
                }
                if client.input.len() > LINE_LIMIT {
                    return false;
                }
            };
            while let Some(end) = client.input.iter().position(|b| *b == b'\n') {
                let line: Vec<u8> = client.input.drain(..=end).collect();
                asked.push(Asked {
                    client: client.key,
                    pid: client.pid,
                    request: Request::read(&line),
                });
            }
            open
        });
        asked
    }

    fn send(&mut self, wanted: impl Fn(&Client) -> bool, line: &str) {
        let line = format!("{line}\n");
        // A few bytes into an empty socket buffer: one that does not take them is not listening.
        self.clients
            .retain_mut(|c| !wanted(c) || c.stream.write_all(line.as_bytes()).is_ok());
    }

    /// Tell every connection of the program `owns` accepts.
    pub fn tell(&mut self, owns: impl Fn(i64) -> bool, event: &str) {
        self.send(|c| owns(c.pid), &json!({"event": event}).to_string());
    }

    pub fn answer(&mut self, client: u64, result: Result<(), String>) {
        let answer = Answer {
            ok: result.is_ok(),
            reason: result.err(),
        };
        if let Ok(line) = serde_json::to_string(&answer) {
            self.send(|c| c.key == client, &line);
        }
    }

    /// The answer to a platform request.
    pub fn result(&mut self, client: u64, id: &Value, result: Result<Value, &str>) {
        let line = match result {
            Ok(result) => json!({"version": 1, "id": id, "ok": true, "result": result}),
            Err(error) => json!({"version": 1, "id": id, "ok": false, "error": error}),
        };
        self.send(|c| c.key == client, &line.to_string());
    }

    /// Drop the connections of a program that ended.
    pub fn forget(&mut self, owns: impl Fn(i64) -> bool) {
        self.clients.retain(|c| !owns(c.pid));
    }
}

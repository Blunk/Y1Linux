# Programs on Y2Linux (Reborn separated from the platform)

Owner decision 2026-12-27 (Y2Linux #189, #183, Y2Reborn #260): Reborn is a program that runs on Y2Linux, not a
part of it. Other people can write a program, install it on a player, and replace Reborn with it.

## Model

One program is **in front**: it has the screen, the buttons and the sound. `y2-platform session-daemon` starts it,
watches it and says who it is in `/run/y2/front.json`; sleep, shutdown and the update health check read that record
and know no program by name.

| Role | What it is |
|---|---|
| `home` | What starts at boot and what an app returns to. Reborn is the image's default home. |
| `app` | Opened from the home, ends on its own or by holding Back; then the home starts again. |

Programs never share the screen. Opening an app stops the home cleanly and starts it again afterwards. This was
chosen over lending the display (`drmSetMaster`, revoked input descriptors): nothing new is asked of the kernel, a
hung app can always be ended, and the app has the memory and the sound card to itself. The cost: music stops while
an app is open.

## Files

- Image programs: `/usr/share/y2linux/programs/<id>.json`; one home says `"default": true`.
- Installed programs: `/data/apps/<id>/app/` (files and `manifest.json`) and `/data/apps/<id>/data/` (its own files,
  kept over an update of the program).
- On offer: `Apps/<folder>/manifest.json` on Internal Storage or the SD card. `app install` copies the folder, since
  both storages are mounted noexec.
- The chosen home: `/data/system/platform/home.json`. An older release ignores it and starts Reborn.

## Who owns what

The platform owns Power, idle screen-off, sleep, shutdown and Back-to-leave for every program except a home from the
image that says `"power": "program"` (Reborn, whose own rules stay as they are).

## The player always comes back

1. While an update waits for its health check the default home runs, whatever is chosen.
2. Back held while the player starts: the default home runs, for this start only.
3. A chosen home that ends three times within a minute each, or draws nothing for 30 s: the default home runs until
   the next start.
4. The default home keeps the old budget (five), the Couldn't Start screen, its report and its power-off.

## Limits of the first version

Programs run as root: the kernel has no cgroups and no seccomp, and the storages are mounted for root only. The
developer guide says: install only what you trust. Nothing downloads programs.

## Done when

An image without Reborn starts, draws, sleeps, shuts down and confirms an update; the gate's coupling count
(`tools/development/reborn-couplings.py`) only falls.

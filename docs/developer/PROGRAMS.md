# Writing a program for Y2Linux

<!-- knowledge-base-scope: source-contract -->
> **Source-contract scope.** How a program is packed, installed, started and ended (program interface 1). The design
> and its reasons: [PROGRAMS-PLAN.md](../planning/PROGRAMS-PLAN.md). Code: `platform/crates/y2p-contract/src/programs.rs`,
> `platform/crates/y2-platform/src/commands/session/`.

Reborn is one program on Y2Linux, and yours is another. An **app** is opened from the home and ends again; a **home**
starts with the player and can replace Reborn. One program is in front at a time and has the screen, the buttons and
the sound to itself.

The owner's side, adding and using apps: [Apps](../APPS.md). Programs need a Y2Linux newer than Beta 9.3.73.

> **Programs run as root and can use everything on the player.** Install only what you trust.

## The shortest way: C and the SDK

[`sdk/`](../../sdk) holds a small library (`c/y2program.h`: screen, buttons, text, sleep), a starter
([`hello`](../../sdk/hello/hello.c), one page) and a complete home ([`launcher`](../../sdk/launcher/launcher.c)).
Build with the toolchain of a [Y2Linux build](../BUILDING.md), or any ARMv7 hard-float glibc one with libdrm:

```sh
make -C sdk hello CC=out/build/buildroot/host/bin/arm-linux-gcc \
  CFLAGS="-Os -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard" DRM_INCLUDE=<libdrm headers>
```

Any language works that makes an ARMv7 hard-float Linux program; without the library, use DRM/KMS, evdev and the
session socket below.

## Install it

1. Make a folder with the program and its `manifest.json`, and copy it into **Apps** on Internal Storage or the SD
   card: `Apps/hello/hello`, `Apps/hello/manifest.json`.
2. On the player: **Home > Apps**, choose it, **Install** (in the launcher: **Install Hello**).

The player copies the folder to its own storage (at most 128 MB and 2 000 files). A new version installs over the
old one and keeps what the program saved; Remove deletes both. From a shell:

```sh
y2-platform app list
y2-platform app install --from /media/sd/Apps/hello
y2-platform app open --id hello
y2-platform app close
y2-platform app remove --id hello
y2-platform app home --id launcher     # starts with the player from now on; --id reborn goes back
```

## manifest.json

```json
{ "schema": 1, "id": "hello", "name": "Hello", "version": "1", "api": 1, "role": "app", "exec": "hello" }
```

| Field | Meaning |
|---|---|
| `schema`, `api` | 1 and 1. A manifest asking for a newer `api` than the player has is refused. |
| `id` | Lowercase letters, digits, `-` and `.`. Its folder and its data keep this name. |
| `name`, `version`, `description` | What the player shows; `description` may be left out. |
| `role` | `app` or `home`. |
| `exec`, `args` | The program inside its folder, and its arguments (may be left out). |

An unknown field is refused, so a typing mistake shows at once. `default`, `power`, `control`, `splash_handoff`,
`directories` and `logs` are for programs of the image.

## What a program is given

Its folder is the working directory. `Y2_PROGRAM_DATA` (also `HOME`) is the folder for its own files,
`Y2_PROGRAM_ID` its id and `Y2_SESSION_SOCKET` the session socket. What it writes to stderr is kept in
`/data/logs/session/<id>/startup-last.jsonl`.

## The session socket

JSON lines over a Unix stream socket. The SDK does all of this.

| Direction | Line | Meaning |
|---|---|---|
| program | `{"op":"ready"}` | The first picture is on the screen. A home must say it within 30 seconds. |
| player | `{"event":"screen_off"}` | Release the display (`drmModeSetCrtc` with no buffer) and stop drawing. |
| program | `{"op":"screen_is_off"}` | It has. |
| player | `{"event":"screen_on"}` | Show the picture again. |
| program | `{"op":"keep_awake","on":true}` | Dark, but do not sleep: it plays or copies something. |

**SIGTERM means: end now.** Save, close the display and exit; after five seconds the player ends the program.

The player owns Power, the idle screen, sleep, low battery and shutdown, and holding Back leaves an app. Do not act
on Power. Everything else about the player comes from `y2-platform` as JSON ([inventory](../../platform/CONTRACT.md)).

## The player's own devices

`/run/y2/hardware/` holds links with the same names on every player, so a program names no chip. A device the player
does not have has no link.

| Link | What it is |
|---|---|
| `headphone-switch`, `headphone-state` | The jack's input device (`SW_HEADPHONE_INSERT`); `state=-1` until it was read once |
| `dac-hold` | Write 1 to keep the headphone DAC powered, 0 to let it rest |
| `vibration` | The motor's force-feedback input device |
| `fm`, `fm-firmware-*` | The tuner (`power`, `frequency`, `signal`, `scan`, `state`); each firmware link points at a file the owner must bring |

The display, the buttons and the sound card are found the usual Linux way (DRM, evdev, ALSA).

## When a program fails

An app that ends returns to the home. A home that ends three times within a minute each, or shows nothing for 30
seconds, is replaced by Reborn until the next start. Holding Back while the player starts also starts Reborn, and an
update always confirms itself with Reborn first. No program can lock its owner out of the player.

## An image without Reborn

```sh
python3 tools/production/build.py --without-reborn --public --output out/platform-build
```

builds the platform alone, without a Y2Reborn checkout beside it: the launcher (`BR2_PACKAGE_Y2_HOME`) takes Reborn's
place as the only home. `release.py` and its signed packages are the Reborn edition; another edition signs its own.
To ship your own home, install it with a file in
`/usr/share/y2linux/programs/` that says `"default": true`.

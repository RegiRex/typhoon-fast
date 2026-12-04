# typhoon-fast

The fast track of Project Typhoon: **The Last Story** (Wii, 2011) running
as a native program, on Linux first, then Android (AYN Thor).

It builds on the open-source PC port
[vs-sr-dev/pc-thelaststory](https://github.com/vs-sr-dev/pc-thelaststory)
and its toolkit [vs-sr-dev/wiikit](https://github.com/vs-sr-dev/wiikit)
(both MIT; `scripts/build-linux.sh` fetches them, pinned by commit, into `upstream/`), with the
decompilation [TheSoraHD/TheLastStoryDecomp](https://github.com/TheSoraHD/TheLastStoryDecomp)
(CC0) as the map of the game's code.

**Bring your own disc.** This repository holds scripts and notes only. No
game files, nothing extracted from a disc, ever.

## Status

| Date | What |
|---|---|
| 2026-12-02 | Boots on Linux from a North American disc (SLSEXJ) into Chapter 1's cave and its tutorials, with no changes to the port. See `docs/na-vs-pal.md` for why the North American disc works, `docs/logs/linux-runs.csv` for each run. |

Next: play it by hand on Linux; then the Android build (OpenGL 4.5 on the
desktop today; the Thor wants Vulkan or GLES).

## How it works, in short

The Wii's processor runs PowerPC code. Instead of emulating that processor
instruction by instruction (what Dolphin does), the recompiler translates
the game's whole executable into C++ once, ahead of time, and a normal
compiler turns that into a native program. A runtime library stands in for
the Wii's hardware: graphics become OpenGL, sound goes to the PC's audio,
a gamepad acts as the Classic Controller.

## Build and run (Arch / Omarchy)

    sudo pacman -S --needed python cmake clang sdl3 pkgconf
    git clone https://github.com/RegiRex/typhoon-fast
    cd typhoon-fast
    scripts/build-linux.sh "/path/to/Last Story.wbfs"   # ~5 minutes; keep the .wbfs where it is, the game reads from it
    scripts/run-linux.sh

Later rebuilds: `scripts/build-linux.sh` with no argument. Keys: a gamepad
is the Classic Controller; the keyboard map is written to
`upstream/pc-thelaststory/build/keys.txt` on first run; F11 fullscreen.

## Settings menu

`scripts/run-linux.sh` opens a menu first: internal resolution, graphics card,
full screen, anisotropic filtering, and the game's own focus blur, motion blur
and glow. Keyboard, mouse or gamepad. The choices are kept; `MENU=0` skips the
menu and uses them. Pandora's Tower opens the same menu.

**Every game built here gets this menu.** It is one copy, in `menu/`. For a new game:

1. Start from the wiikit in `pandora-tower/` (its patch has the menu's hooks in `wiiboot.cpp`, frame generation and
   shader preparing), and link `menu/menu.cpp` and `menu/menu.h` into `wiikit/runtime/` as `pandora-tower/build.sh` does.
2. Have its run script start `wiiboot ... --menu` (`--settings` to skip the menu).
3. Add the game's own settings with `MenuAdd`, and its name with `MenuName` (see `pandora.cpp`).

The Wii's deflicker filter (the soft look of its video output) is never applied:
the game asks for it on every frame and the renderer ignores the request.

Scripted test, Chapter 1, 30 fps game, 2026-12-03 (the renderer has 33 ms a frame):

| Graphics card | Resolution | Speed | Renderer's work a frame |
|---|---|---|---|
| Built-in AMD | 2x | 30 fps | 14 ms |
| Built-in AMD | 4x | 30 fps | 33 ms (no room left) |
| NVIDIA RTX 3080 | 4x | 30 fps | 10 ms |

## Recorded sessions

`scripts/run-linux.sh` records each run in `sessions/<date_time>/` (local
only, not in git): a log with the speed every second and every late frame,
a picture of the game's window about every 10 seconds, and a copy of the
save. `RECORD=0 scripts/run-linux.sh` plays without recording.

## Layout

    scripts/   build-linux.sh, run-linux.sh
    tools/     dol_id.py (which release a main.dol is), na_vs_pal.py
    docs/      notes; docs/logs/ one row per test run
    upstream/  (not in git) pc-thelaststory with wiikit inside, and the build

## Android

    scripts/build-android.sh                  # The Last Story, after scripts/build-linux.sh
    scripts/build-android.sh pandora-tower    # Pandora's Tower, after pandora-tower/build.sh

Each gives `build/android/<game>.apk`, drawing with the device's own graphics driver: Pandora's Tower
with Vulkan (OpenGL ES in its settings, `vulkan/README.md`), The Last Story with OpenGL ES for now.
The app finds the .wbfs on the device or its SD card by the disc's own ID and reads it directly.
The APK contains code made from the disc, so it is for your own devices and is never uploaded.
One app for both games: `android/app/` is shared (the disc search, the settings screen, the game's start),
and `android/games/<game>/Game.java` holds each game's name, disc ID and settings. Each game installs as
its own app, so both can be on a device at once:

| Game | App id | Saves and `game.log` on the device |
|---|---|---|
| The Last Story | io.github.regirex.typhoon | `Android/data/io.github.regirex.typhoon/files/` |
| Pandora's Tower | io.github.regirex.typhoon.pandora | `Android/data/io.github.regirex.typhoon.pandora/files/` |

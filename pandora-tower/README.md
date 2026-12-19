# Pandora's Tower on Linux and Android

Built with wiikit, the same tool as The Last Story, straight from the .wbfs
(no ISO conversion). `pandora-tower/build.sh "<disc>.wbfs"`, then `pandora-tower/run.sh`.

**Vulkan** is how it draws, on Linux and Android, since 2026-12-04 (`vulkan/README.md`). OpenGL (OpenGL ES on
Android) is still there: the setting "Graphics" in the menu and in the Android app, or `WIIKIT_RENDERER=gl`.
Should Vulkan not start on a device, the game says why in its log and draws with OpenGL.
`wiikit-pandora-vulkan.patch` is the renderer's side of it (which one draws, the window, the swap).

**Android** (Vulkan or OpenGL ES, the device's own driver): after the Linux build,
`scripts/build-android.sh pandora-tower` gives `build/android/pandora-tower.apk`. Its settings screen
has the Linux menu's settings that fit a handheld: graphics (Vulkan or OpenGL ES), internal resolution, Unlock Frame Cap (60, 90, 120),
frame generation, preparing all shaders, sharper slanted textures, and The Last Story's face-button
exchange and drawing choice. `wiikit-pandora-android.patch` brings the Android changes The Last Story's
runtime had after this game's wiikit was made (draw pieces batched and uniforms streamed on OpenGL ES, a
larger sound buffer, the face buttons); it changes nothing on Linux. Not on Android: the background
shader linking (it runs helper programs, which Android does not allow; shaders link on the game's
thread, as in The Last Story) and the graphics card and screen pixels settings.
`WIIKIT_RENDERER=gl WIIKIT_GLES=1 pandora-tower/run.sh` draws through the same OpenGL ES layer on the PC, a quick check
before a device.

Runs at 60 fps (the Wii drew 30; the game always updated 60 times a second, so
its speed is the same). Measured 2026-12-03 at 1080p with the hero running
around the Observatory for 40 s, no window and no sound: 59.5 fps on an RTX
3080 Laptop, 58.4 on the Ryzen 5900HX's built-in graphics. `PANDORA_FPS=30` is the
Wii's rate.

**Prepare every shader before playing:** `pandora-tower/run.sh --prepare-shaders`
makes all the shaders in `shaderlist.txt` before the game starts, with a progress
bar: 37 s the first time, about 10 s once the graphics driver has them stored. Same
scripted visit to a tower, empty caches, 1080p, one run each: 2.3 s lost to late
frames with the old list and no preparing, none with the new list and preparing.
The list (1,571) holds the ones met so far, since the Wii has no finished list: all 25
areas and 211 story scenes and boss fights, each played for about a minute or less. A boss
fight's start, same test: 2 late frames with the list before those scenes, none after.

**120 pictures a second:** `pandora-tower/run.sh --smooth --fullscreen`. The game still
runs at 60; the renderer keeps each frame's drawing commands and draws them again
with everything halfway between the last frame and this one. Costs 5 to 7 ms of
processor time a frame and 8 ms more delay between a button and the picture.
When both pictures would take over 13 ms of a frame, the one in between is left out, so the
game keeps its speed (`WIIKIT_SMOOTH_BUDGET=ms`, 0 for no limit). Measured without a
screen at 1080p, 2026-12-03: 118 to 120 pictures a second in a tower. Checked over all
the areas: a frame replayed as it was gives the same picture back. Particles, fades
and things that just appeared are not put in between.
`WIIKIT_SMOOTH_CHECK=N` does the check every N frames.

**The shader tour** finds them with no one playing (the runner is `tour/`, which any game can use; this
game's plug-in is `PandoraTour` in `pandora.cpp`). The game's own script commands
load each of its 25 areas and put the hero at points all over them. `tour_points.py`
makes the stops from the disc (its output is game data: do not commit it). Then set
`PANDORA_TOUR=50 PANDORA_TOUR_STOPS=FILE` on a copy of the saves. A line `event N` starts a scene or a
boss fight, and `scan` logs which numbers the area has. Use a fresh game for
every 8 stops or so: on long tours the hero gets stuck on the travel map. New shaders
are written to `shaderlist.txt` next to the folder the game runs in, and `tour-report.tsv` beside it
says how many each stop found. While the tour runs, B and A are pressed every 2 s (out of the travel map, past messages). It runs with no window and
no sound (`PANDORA_TOUR_WINDOW=1` shows it).

- `names.tsv`: where Nintendo's library functions are in this executable (names
  and addresses only). Made by `kin_names.py`, which matched them against The
  Last Story and Xenoblade Chronicles (names from xbret/xenoblade, CC0).
- `pandora.cpp`: reports a Classic Controller, draws at 60 fps, and sets the disc speed.
- `wiikit-pandora.patch`, fixes to wiikit (MIT):
  - Movies played at 2 fps: the movie player sends sound straight to the audio
    output, and wiikit waited 50 ms per block for a mix that never came.
  - Crash when an area loads: a fixed 12.5 MB memory pool of the game's was full.
    The game now gets 128 MB of second memory and bigger pools (`pandora.cpp`).
    The crash entering the first tower with instant disc reads was in the same
    function. It did not come back in 2 runs that loaded that tower by command.
    Reads still take a real drive's time: `WIIKIT_DISC_SPEED` (MB/s, default 8).
  - Frame drops in play: settings the Wii's graphics chip was not using still made
    a new shader each time. 4143 listed shaders were 554 different ones.
  - Pauses when something new appears: new shaders are linked in two helper
    processes, and one shader that can do anything the Wii's chip can (slower, but
    exact) draws with it until they are ready. A 75 s run with no shader known,
    once each: frames waited 5.7 s for linking before, not at all after. Threads did not help,
    because NVIDIA's driver holds up drawing while another thread links.
    `WIIKIT_LINK_LATER=0` turns it off.

  - The game's side took 10.5 ms of a 16.7 ms frame, most of it wiikit reading the
    game's drawing commands (about 12,000 small draws a frame): the vertex format was
    worked out again for every draw, the timer of `WIIKIT_PERF` cost as much as a draw,
    and a texture that is a copy of the screen was hashed at every use. Now 7.4 ms in
    the same place. With retraces sped up (`WIIKIT_HZ=480`, a test: the game then runs
    too fast) it reaches about 190 frames a second at the first tower's entrance where
    it reached 80, and 105 to 120 in a heavier room. `WIIKIT_VTXCHECK=1` compares every
    draw's vertices with the plain decoder: none of 66 million differed.
  - Stutter at a steady 60 fps: the renderer showed a picture at the retrace, but the
    game says which one just after it. About 5 pictures a second were shown twice and the
    next skipped. Now it waits for that (3 ms at most): none in the same run.
    `WIIKIT_NO_FLIP_WAIT=1` turns it off.

Not used: RecompPort/pandora-tower-pc. Its repo holds only a README, and the
source comes in release archives. The README says MIT, but there is no licence
file in the repo. The 1.2 and 1.3 Linux archives do not match the checksums
published with them.

## Discs (fingerprints of main.dol, SHA-1)

| Game | ID | main.dol |
|---|---|---|
| Pandora's Tower (NA, rev 0) | SX3EXJ | bdbd1e9153220a3a0b092f8319127f59093d3c16 |
| Xenoblade Chronicles (US, rev 0) | SX4E01 | 214b15173fa3bad23a067476d58d3933ad7037b7, equal to xbret/xenoblade's `us` |

## Frame rate apart from game speed (work in progress)

The aim is the "Unlock Frame Cap" setting: more real game steps a second at the same game speed.
Nothing here changes the game unless one of these is given.

- `run.sh --fps N` steps the game N times a second instead of 60 (wiikit: `rt_set_step_rate`), and
  the game layer sets the engine's own clock, the one the game uses for slow motion, to the measured
  length of a step over 1/60 s (`rt_step_scale`). A computer that cannot reach N plays at the right
  speed at the rate it does reach. The hero runs 4.7 to 4.9 units a second at 90, 108 and 145 steps
  a second, as at 60 (7.7 at 120 without the clock). Step counters and whatever else ignores the
  clock still run faster: not yet put right. Below 60 the game slows down, as before.
- Scenes do not follow the clock (their speech is recorded): while the scripts' manager has a script
  running the rate is held at 60 (`rt_step_hold`). `PANDORA_SCENES=fast` leaves them fast, to test.
- `run.sh` opens the settings menu every game shares (`menu/` in typhoon-fast), with these choices among
  them. `MENU=0 run.sh` skips it. Options given to `run.sh` win over the menu's.
- The window now asks for every pixel of a screen the desktop scales (a 4K panel at 2x was drawn at
  1080 lines and blown up), and the automatic resolution goes up to 5x for it.
- The menu's "Screen pixels" (`--pixels full|middle|desktop`), and the cap that finds its own level.
  On a laptop whose screen hangs off the built-in graphics card, each picture the NVIDIA card draws
  is passed across, and only so many pixels pass a second. Asked for more, showing a picture
  stalls: at 3840 x 2160 and 120 asked, 17 ms each and 37 frames a second shown. Now the renderer
  times the hand-over (`pace` in video.cpp) and brings the cap down a tenth a second until it does
  not stall (`rt_step_limit`), then tries a little more now and then. Measured on that laptop, 120
  asked, internal resolution 3x: every pixel settles at 72 to 75 (up to 97 in a light place); three
  quarters (2880 x 1620, through the window's `wl_egl_window` and `wp_viewport`, Wayland only) at
  83 to 90; the desktop's size (1920 x 1080, enlarged by the desktop) at about 105, the game's limit.
- The game has a second clock, for its scripts: `PandoraFrameTime` (8000C9CC, hooked through
  `hooks.txt`) notes a frame's length as 16 ms every frame, and a script's wait counts that down. With
  the cap raised it now notes the step's real length: a 2.40 s wait in the opening scene takes 2.40 s
  at 60 and at 89 steps a second (1.80 s before). Scenes are not right yet, so they still hold 60: the
  next wait in that scene is for a window's animation (the loading window closing), which advances a
  frame a step: 1.05 s at 60, 0.78 s at 89. `PANDORA_SCRIPT=1` logs the running script's states
  with the time, to compare.
- `WIIKIT_HZ=N` is the same step rate as a variable; `PANDORA_SPEED=X` sets the clock by hand.
- `PANDORA_WHERE=1` logs the hero's place twice a second; `tools/speed.py LOG` gives his speed.
- `PANDORA_WATCH=OFFSET,SIZE,FILE[,body]` lists the code that writes part of the hero's object (or of
  the scene node his place is kept in), with `rt_watch` (wiikit, watch.cpp); `tools/chains.py
  PROGRAM FILE` names the functions.
- `PANDORA_RATES=FILE` measures how fast every word of memory changes (`rt_rates`). Two runs at 60
  and one at 120 go to `tools/rates.py A A2 B`, which lists what changes twice as fast at 120.

What was found: every character moves in `f_803E8900`, by its speed times 1/60 times the clock's
speed. The clock is the object at `*(r13-0x5DA0)`: its own speed at +4, the seconds a step at +0x14.

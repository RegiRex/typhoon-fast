# The shader tour

A recompiled game only compiles a shader when it first draws with it, and that compile is a stutter.
The renderer can record every shader it meets to a list and compile the list up front ("Prepare all
shaders"), but someone has to drive the game to all the places first. The tour does that with no one
playing: it loads every area, moves the player around inside it, and starts each scene, while the
renderer records what it sees.

Pandora's Tower's list (1,571 shaders, all 25 areas and 211 scenes) was made this way.

## The parts

| File | What it is | Tied to |
|---|---|---|
| `tour.h`, `tour.cpp` | The runner: reads a stop file, steps through it a frame at a time, retries, keeps the player alive, logs, writes a report of what each stop added | nothing (C++17, standard library) |
| `wii/guest_call.h` | Calls a function of the recompiled game from host code | wiikit (PowerPC) |
| `test/` | The runner's tests, with a pretend game: `test/run.sh` | nothing |
| `../pandora-tower/pandora.cpp` (`PandoraTour`) | Pandora's Tower's plug-in, the worked example | wiikit, that game |

The runner knows nothing about consoles or games. Each game supplies a `tour::Game`:

| Function | Needed | Pandora's Tower |
|---|---|---|
| `ready()` | yes | the area manager exists |
| `current_area()` | yes | a field of the area manager |
| `load_area(n)` | yes | script command `FieldChange` |
| `place(x, y, z, yaw)` | for positions | script command `CharaSetStartPosRot` |
| `keep_alive()` | if the player can die | script command `CharaSetHp`, every 0.5 s |
| `start_event(n)` | for scenes | the script manager's event function |
| `has_event(n)` | for `scan` | the same function |

Finding these in a new game is the only reverse-engineering work. Good places to look: a script or
event system (commands like "change map" or "warp"), leftover debug menus or level selects, and the
code that loads a save, which already knows how to put the player in an area at a position.

## Using it in a game

1. Write the plug-in (a `tour::Game`).
2. Call `Runner::frame(seconds)` once per frame from a hook that runs on the game's thread, at a point
   where it is safe for the game to run one of its own functions. Pandora's Tower uses its controller
   read.
3. While `Runner::active()`, press whatever buttons get past maps and message boxes, in the same hook.
4. Give `Options::shader_count` something that counts the shaders recorded so far (the list's lines:
   `tour::count_file_lines`), and `Options::report_path` a file. The report says how many new shaders
   each stop found, so stops that find nothing can be dropped.
5. Call `tour::request_background()` before SDL starts, so the tour runs with no window (below).
6. Run it on a copy of the saves. Long tours can get stuck; split the stop file into runs of a few
   areas from a fresh save.

Pandora's Tower: `MENU=0 PANDORA_TOUR=50 PANDORA_TOUR_STOPS=stops.txt pandora-tower/run.sh` starts after 50 s, in the background;
`pandora-tower/tour_points.py` makes the stops from the disc's own spawn tables (game data: never commit
its output). `PANDORA_TOUR_REPORT` and `PANDORA_TOUR_LIST` change where the report goes and which list is counted.

## It runs in the background

A tour opens no window, plays no sound and takes no input from the person at the computer. The game
still renders on the real GPU, into an image nobody sees, because the renderer has to generate each
shader for the list to record it.

- `tour::request_background()` asks SDL for this (`SDL_VIDEO_DRIVER=offscreen`, `SDL_AUDIO_DRIVER=dummy`,
  unless already set). Call it before the program starts SDL. A static initializer does that:

  ```cpp
  const bool tour_hidden = std::getenv("MY_GAME_TOUR") && (tour::request_background(), true);
  ```

- Pandora's Tower does this whenever `PANDORA_TOUR` is set; `PANDORA_TOUR_WINDOW=1` shows the window
  for debugging.
- A runtime that doesn't use SDL needs the same two things its own way: a window that is never shown
  (or an offscreen surface) with a working GPU context, and a silent audio output that still consumes
  samples at the normal rate, so a game that waits on audio keeps running.
- Everything the tour reports goes to files: the log, the report TSV and the shader list.

## Stop files

One stop per line; `#` starts a comment.

```
# area 3: its entrance, two places in it, a scene
3
3 120.50 4.00 -88.25
3 40.00 0.00 12.00 90      # with the player facing 90 degrees
event 41
scan                       # log every event number area 3 answers to
scan 100 200               # only these
wait 10
```

Default waits: 18 s after an area loads, 3 s after a place, 25 s after an event, 3 s after a scan
(`tour::Options`). A place in the wrong area (a door, a cutscene moved the player) reloads the area up to
3 times, then the stop is skipped and marked so in the report.

## Calling the game from host code

In a static recompilation every guest function is a host function that takes the guest's registers.
To call one: copy the registers the game had at the hook, move its stack pointer down to make room,
put the arguments where the guest's calling convention wants them, call, read the answer.
`wii/guest_call.h` does this for PowerPC (whole numbers and pointers in r3 to r10, floating point in
f1 to f8, answer in r3).

```cpp
tour::wii::GuestCall c(*wpad_context_get());
uint32_t v = c.scratch(16);                       // guest memory for an argument struct
st32(v, (1u << 24) | 0x0400); st32(v + 4, area);
c.arg(v).arg(v + 8).call(0x800B592Cu);            // FieldChange
```

For another CPU the same class is a page of code. On the 3DS's ARM11: arguments in r0 to r3, the rest on
the stack, stack pointer r13 kept 8-byte aligned, answer in r0; floating point arguments depend on the
game's ABI (soft-float passes them in core registers).

## Status

- The runner and its tests: done (`test/run.sh`, runs anywhere with a C++17 compiler).
- Pandora's Tower uses it; it compiles against the game's wiikit. The tour itself was last run end to
  end before this refactor; the plug-in makes the same calls in the same order.
- The Last Story has no plug-in yet.
- No licence has been chosen for this repository.

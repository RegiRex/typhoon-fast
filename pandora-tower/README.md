# Pandora's Tower on Linux

Built with wiikit, the same tool as The Last Story, straight from the .wbfs
(no ISO conversion). `pandora-tower/build.sh "<disc>.wbfs"`, then `pandora-tower/run.sh`.

Runs at 60 fps (the Wii drew 30; the game always updated 60 times a second, so
its speed is the same). Measured 2026-12-03 at 1080p with the hero running
around the Observatory for 40 s, no window and no sound: 59.5 fps on an RTX
3080 Laptop, 58.4 on the Ryzen 5900HX's built-in graphics. `PANDORA_FPS=30` is the
Wii's rate. Places not visited before can still pause briefly while their
shaders are made; `shaderlist.txt` has the ones met so far.

- `names.tsv`: where Nintendo's library functions are in this executable (names
  and addresses only). Made by `kin_names.py`, which matched them against The
  Last Story and Xenoblade Chronicles (names from xbret/xenoblade, CC0).
- `pandora.cpp`: reports a Classic Controller, draws at 60 fps, and sets the disc speed.
- `wiikit-pandora.patch`, fixes to wiikit (MIT):
  - Movies played at 2 fps: the movie player sends sound straight to the audio
    output, and wiikit waited 50 ms per block for a mix that never came.
  - Crash entering the first tower when disc reads are instant (2 of 2 runs).
    With reads taking a real drive's time it did not happen (3 of 3 runs). The
    cause inside the game is not known. `WIIKIT_DISC_SPEED` (MB/s, default 8).
  - Frame drops in play: settings the Wii's graphics chip was not using still made
    a new shader each time. 4143 listed shaders were 554 different ones.
  - Pauses when something new appears: new shaders are linked in two helper
    processes, and the most similar shader stands in until they are ready. Threads
    did not help, because NVIDIA's driver holds up drawing while another thread
    links. `WIIKIT_LINK_LATER=0` turns it off. Same 85 s run with a fifth of the
    known shaders withheld, once each: 4.4 s lost to late frames before, 3.4 s
    after (about 1.8 s of both is loading).

Not used: RecompPort/pandora-tower-pc. Its repo holds only a README, and the
source comes in release archives. The README says MIT, but there is no licence
file in the repo. The 1.2 and 1.3 Linux archives do not match the checksums
published with them.

## Discs (fingerprints of main.dol, SHA-1)

| Game | ID | main.dol |
|---|---|---|
| Pandora's Tower (NA, rev 0) | SX3EXJ | bdbd1e9153220a3a0b092f8319127f59093d3c16 |
| Xenoblade Chronicles (US, rev 0) | SX4E01 | 214b15173fa3bad23a067476d58d3933ad7037b7, equal to xbret/xenoblade's `us` |

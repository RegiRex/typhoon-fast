# Pandora's Tower on Linux

Built with wiikit, the same tool as The Last Story, straight from the .wbfs
(no ISO conversion). `pandora-tower/build.sh "<disc>.wbfs"`, then `pandora-tower/run.sh`.

Tested 2026-12-02 (AMD renoir, Mesa, x2 resolution), muted, with scripted
button presses: title, menus, saving and loading, the opening movie and the
first tower, mostly at 30 fps. Played by hand the same evening: it works,
but gameplay has many dropped frames.

- `names.tsv`: where Nintendo's library functions are in this executable (names
  and addresses only). Made by `kin_names.py`, which matched them against The
  Last Story and Xenoblade Chronicles (names from xbret/xenoblade, CC0).
- `pandora.cpp`: reports a Classic Controller, and sets the disc speed.
- `wiikit-sound-and-disc.patch`, two fixes to wiikit (MIT):
  - Movies played at 2 fps: the movie player sends sound straight to the audio
    output, and wiikit waited 50 ms per block for a mix that never came.
  - Crash entering the first tower when disc reads are instant (2 of 2 runs).
    With reads taking a real drive's time it did not happen (3 of 3 runs). The
    cause inside the game is not known. `WIIKIT_DISC_SPEED` (MB/s, default 8).

Not used: RecompPort/pandora-tower-pc. Its repo holds only a README, and the
source comes in release archives. The README says MIT, but there is no licence
file in the repo. The 1.2 and 1.3 Linux archives do not match the checksums
published with them.

## Discs (fingerprints of main.dol, SHA-1)

| Game | ID | main.dol |
|---|---|---|
| Pandora's Tower (NA, rev 0) | SX3EXJ | bdbd1e9153220a3a0b092f8319127f59093d3c16 |
| Xenoblade Chronicles (US, rev 0) | SX4E01 | 214b15173fa3bad23a067476d58d3933ad7037b7, equal to xbret/xenoblade's `us` |

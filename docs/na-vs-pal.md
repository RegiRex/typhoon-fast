# The North American executable against the European one

The PC port (`upstream/pc-thelaststory`) and the decompilation
([TheSoraHD/TheLastStoryDecomp](https://github.com/TheSoraHD/TheLastStoryDecomp))
were both made on the European disc (SLSP01). Tanner's disc is North
American (disc ID SLSEXJ). The port finds the functions it replaces by
address, so the first question was: are they at the same addresses?

## How it was checked

The decompilation's `config/SLSP01/symbols.txt` gives the start and size of
all 18 102 functions of the European executable. For each one,
`tools/na_vs_pal.py` looks at the last instruction at that spot in the
North American executable: a real function ends in a return or a jump.

    python3 tools/na_vs_pal.py <NA main.dol> <decomp>/config/SLSP01/symbols.txt

## Result (2026-12-02)

| | |
|---|---|
| North American `main.dol` SHA-1 | `ed4f97b86dcca0634e9b6ff33e8648f2a779f1c5` |
| Section layout | identical to the European one (same starts, same sizes) |
| Functions that end where the European map says | 15 914 of 18 102 |
| Where the rest are | all between `804D0328` and `805BFAC0`, the online/multiplayer code (`MP::Manager`, `atn::net`, `atn/PacketPack.cpp` onward) up to the Nintendo SDK's ES library, plus two hand-written assembly routines the check cannot read |

So the North American release is the European code with one block of
network code changed and the rest at the same addresses. Everything the
port names or replaces is outside that block:

* the engine's frame pacing and texture functions (`8007xxxx`, `800Cxxxx`, `800Dxxxx`)
* the 62 hand-named SDK functions (`805EAA10` onward)
* the ring buffer and OS calls in `tools/tls.cpp` (`807C6F68`, `805F1E80`...)

The naming step agrees: on the North American executable it finds the same
907 names (62 by hand, 11 from the export table, 26 from strings, 808 from
signatures) as the port's docs report for the European one, and the
recompiler finds the same 18 382 functions.

## What is left

* The decompilation's names and sources inside `804D0328-805BFAC0` do not
  apply to North America. That block is online play the game never uses
  offline; it matters only if we rebuild from the decompilation's source.
* Text, voices and the menus' languages come from the disc's files, not
  the executable, so they need nothing from us.

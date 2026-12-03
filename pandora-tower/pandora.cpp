// Pandora's Tower: the game's own layer on top of wiikit.
#include "rt.h"
#include "video.h"
#include <cstdlib>

namespace {
// The game refuses to start with a bare Wii Remote. Report a Classic
// Controller, which a gamepad or the keyboard plays (build/keys.txt).
void install() {
    wpad_set_classic(true);
    // Disc reads take a real drive's time (MB/s): with instant reads the game
    // crashes entering the first tower. An explicit setting wins.
    if (!std::getenv("WIIKIT_DISC_SPEED")) setenv("WIIKIT_DISC_SPEED", "8", 1);
}
RtGameLayer layer("Pandora's Tower", install);
}  // namespace

// Pandora's Tower: the game's own layer on top of wiikit.
#include "rt.h"
#include "video.h"
#include "ppc.h"
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace {
// The game updates 60 times a second and draws every second update: its main
// object (pointer at 0x807F2058) holds the frames drawn a second at +0x438.
// 60 there draws every update, at the same game speed. PANDORA_FPS=30: as on
// the Wii.
void frame_rate() {
    static const char* e = std::getenv("PANDORA_FPS");
    static const bool original = e && !std::strcmp(e, "30");
    uint32_t o = ld32(0x807F2058u);
    if (o && !original && ld32(o + 0x438) == 30) st32(o + 0x438, 60);
}
// PANDORA_WALK=SECONDS: from then on the hero runs in a slowly turning circle,
// swinging now and then: the same moving test every time, with no one playing.
void controls(int chan, ClassicState& s) {
    if (chan) return;
    frame_rate();                                      // the game reads its controller once an update
    static const char* walk = std::getenv("PANDORA_WALK");
    if (!walk) return;
    static const double from = std::atof(walk);
    static const auto t0 = std::chrono::steady_clock::now();
    double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() - from;
    if (t < 0) return;
    s.lx = (float)std::sin(t * 0.7);
    s.ly = (float)std::cos(t * 0.7);
    s.rx = (float)std::sin(t * 0.2) * 0.7f;
    if (std::fmod(t, 5.0) > 4.7) s.buttons |= 0x0020;  // Y
}
void install() {
    // The game refuses to start with a bare Wii Remote. Report a Classic
    // Controller, which a gamepad or the keyboard plays (build/keys.txt).
    wpad_set_classic(true);
    wpad_set_classic_filter(controls);
    // Disc reads take a real drive's time (MB/s): with instant reads the game
    // crashes entering the first tower. An explicit setting wins.
    if (!std::getenv("WIIKIT_DISC_SPEED")) setenv("WIIKIT_DISC_SPEED", "8", 1);
    // New shaders link in the background instead of holding up the game (video.cpp).
    if (!std::getenv("WIIKIT_LINK_LATER")) setenv("WIIKIT_LINK_LATER", "1", 1);
}
RtGameLayer layer("Pandora's Tower", install);
}  // namespace

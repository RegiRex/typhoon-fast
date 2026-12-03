// Pandora's Tower: the game's own layer on top of wiikit.
#include "rt.h"
#include "video.h"
#include "ppc.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <utility>
#include <vector>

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
void tour();
void controls(int chan, ClassicState& s) {
    if (chan) return;
    tour();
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
    if (std::getenv("PANDORA_TOUR")) {                 // out of the travel map (B), past a message (A)
        double u = std::fmod(t, 2.0);
        if (u > 0.9 && u < 1.0) s.buttons |= 0x0040;
        if (u > 1.7 && u < 1.8) s.buttons |= 0x0010;
    }
}
// The shader tour, to meet the game's shaders with no one playing. From PANDORA_TOUR
// seconds on, the hero goes through the stops in PANDORA_TOUR_STOPS (tour_points.py):
// "area" loads one of the game's 25 areas, "area x y z" puts him there, "event N"
// starts one of the area's scenes and "scan" logs which numbers N it has. The first two are
// commands of the game's own scripts, whose values are a type (1 whole, 2 real) and a word.
// Run it on a copy of the saves.
void script(uint32_t command, std::initializer_list<std::pair<int, uint32_t>> values) {
    PPCContext c = *wpad_context_get();
    uint32_t back = c.r[1];
    c.r[1] = (c.r[1] - 0x200) & ~15u;
    st32(c.r[1], back);
    uint32_t v = c.r[1] + 0x100;
    c.r[3] = v;
    c.r[4] = v + 8;
    for (auto [type, word] : values) { st32(v, (uint32_t)type << 24 | 0x0400); st32(v + 4, word); v += 8; }
    ppc_call_indirect(c, command);
}
void tour() {
    static const char* from = std::getenv("PANDORA_TOUR");
    static const char* path = std::getenv("PANDORA_TOUR_STOPS");
    if (!from || !path || !wpad_context_get()) return;
    struct Stop { int area, n; float p[3]; int event; };
    static std::vector<Stop> stops;
    static size_t at = 0;
    static const auto t0 = std::chrono::steady_clock::now();
    static double next = std::atof(from);
    if (stops.empty()) {
        char line[128];
        FILE* f = std::fopen(path, "r");
        while (f && std::fgets(line, sizeof line, f)) {
            Stop s{};
            s.n = std::sscanf(line, "%d %f %f %f", &s.area, &s.p[0], &s.p[1], &s.p[2]);
            if (std::sscanf(line, "event %d", &s.event) == 1) s.n = 9;
            if (!std::strncmp(line, "scan", 4)) { s.event = -1; s.n = 9; }
            if (s.n == 1 || s.n == 4 || s.n == 9) stops.push_back(s);
        }
        if (f) std::fclose(f);
        if (stops.empty()) { from = nullptr; return; }
    }
    double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    uint32_t mgr = ld32(0x807F79C0u - 0x68CC);                       // the area manager
    static double cure = 0;
    if (t > std::atof(from) && t > cure && mgr) {                      // he must not die: CharaSetHp
        cure = t + 0.5;
        script(0x800B473Cu, {{2, 0x447A0000u}});
    }
    if (t < next || at == stops.size() || !mgr) return;
    int here = (int)ld32(mgr + 0x230);
    static int again = 0;
    if (stops[at].n == 4 && here != stops[at].area && again++ < 3) {   // he left the area: back
        rt_log("tour: back to area %d (from %d)", stops[at].area, here);
        script(0x800B592Cu, {{1, (uint32_t)stops[at].area}, {1, 0}});
        next = t + 18;
        return;
    }
    again = 0;
    const Stop& s = stops[at++];
    if (s.n == 9) {
        static int id = 0;
        int last = s.event < 0 ? 32768 : s.event + 1;
        if (s.event >= 0) { id = s.event; rt_log("tour: %zu of %zu, event %d in area %d", at, stops.size(), id, here); }
        PPCContext base = *wpad_context_get();
        uint32_t back = base.r[1];
        base.r[1] = (base.r[1] - 0x400) & ~15u;
        st32(base.r[1], back);
        for (int k = 0; k < 400 && id < last; ++k, ++id) {               // a few at a time: a scan takes a second
            PPCContext c = base;
            c.r[3] = ld32(0x807F79C0u - 0x684C);                       // the scripts' manager
            c.r[4] = (uint32_t)id;
            c.r[5] = c.r[6] = c.r[7] = 0;
            ppc_call_indirect(c, 0x800AB7D0u);
            if (c.r[3]) rt_log("tour: area %d answers event %d", here, id);
        }
        if (id < last) { --at; return; }
        id = 0;
        next = t + (s.event < 0 ? 3 : 25);
    } else if (s.n == 1) {
        rt_log("tour: %zu of %zu, area %d (from %d)", at, stops.size(), s.area, here);
        script(0x800B592Cu, {{1, (uint32_t)s.area}, {1, 0}});          // FieldChange
        next = t + 18;
    } else if (here == s.area) {
        uint32_t w[4];
        const float v[4] = {s.p[0], s.p[1] + 0.5f, s.p[2], 0};
        std::memcpy(w, v, sizeof w);
        script(0x800B32FCu, {{2, w[0]}, {2, w[1]}, {2, w[2]}, {2, w[3]}});   // CharaSetStartPosRot
        next = t + 3;
    }
    if (at == stops.size()) rt_log("tour: done");
}
void install() {
    // The game refuses to start with a bare Wii Remote. Report a Classic
    // Controller, which a gamepad or the keyboard plays (build/keys.txt).
    wpad_set_classic(true);
    wpad_set_classic_filter(controls);
    // Disc reads take a real drive's time (MB/s): with instant reads the game
    // crashed entering the first tower, before its pools were bigger. An explicit setting wins.
    if (!std::getenv("WIIKIT_DISC_SPEED")) setenv("WIIKIT_DISC_SPEED", "8", 1);
    // With 100 MB or more of MEM2 the game still makes its pools as for 56: a limit
    // (the only use of this constant) it never reaches lets them grow.
    st32(0x807F2F48u, 0x7F000000u);
    // The two pools areas load into, in MB: 10.8 and 12.5 on the Wii. The second was
    // full when an area loaded faster than the old one was released, and the game crashed.
    st32(0x807F2FD4u, 0x41C00000u);                    // 24
    st32(0x807F2FD8u, 0x42200000u);                    // 40
    // New shaders link in the background instead of holding up the game (video.cpp).
    if (!std::getenv("WIIKIT_LINK_LATER")) setenv("WIIKIT_LINK_LATER", "1", 1);
}
// Read before install() runs. Areas load into memory faster than the old ones leave it: more of it.
const bool more_memory = std::getenv("WIIKIT_MEM2") || !setenv("WIIKIT_MEM2", "128", 1);
RtGameLayer layer("Pandora's Tower", install);
}  // namespace

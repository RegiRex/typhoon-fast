// Pandora's Tower: the game's own layer on top of wiikit.
#include "menu.h"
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
MenuName m_name("Pandora's Tower");
MenuAdd m_fps({"fps", "Unlock Frame Cap", "Real game frames a second. Scenes with speech stay at 60. Some timers and effects may still run fast above 60.",
               {{"0", "60 (normal)"}, {"90", "90"}, {"120", "120"}, {"144", "144"}, {"165", "165"}, {"240", "240"}}, "0"});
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
// Speed tests. PANDORA_WHERE=1 logs the hero's place twice a second. PANDORA_WATCH=OFFSET,SIZE,FILE
// (hex, in the hero's object; with ,abs an address; with ,body in his scene node) lists the code that writes there, from when the walk starts.
void where() {
    static const char* log = std::getenv("PANDORA_WHERE");
    static const char* watch = std::getenv("PANDORA_WATCH");
    static const char* walk = std::getenv("PANDORA_WALK");
    if (!log && !watch) return;
    static const auto t0 = std::chrono::steady_clock::now();
    static double next = 0, report = 0;
    static uint32_t watched = 0;
    static unsigned long steps = 0;
    ++steps;
    double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (t < next) return;
    next = t + 0.5;
    if (watch && std::strstr(watch, "abs")) {          // an address: needs no hero
        if (t < (walk ? std::atof(walk) : 0)) return;
        unsigned off = 0, size = 0; char file[256] = "watch.txt";
        std::sscanf(watch, "%x,%x,%255[^,]", &off, &size, file);
        if (watched != off) { watched = off; rt_watch(off, size); report = t + 6; }
        if (t > report) { report = t + 6; rt_watch_report(file); }
        return;
    }
    PPCContext c = *wpad_context_get();
    uint32_t back = c.r[1];
    c.r[1] = (c.r[1] - 0x200) & ~15u;
    st32(c.r[1], back);
    uint32_t mgr = ld32(0x807F79C0u - 0x5E00);
    if (!mgr) return;
    c.r[3] = mgr; c.r[4] = 1; c.r[5] = 0;
    ppc_call_indirect(c, 0x803E2678u);
    uint32_t h = c.r[3];
    if (!h) return;
    float p[3];
    for (int i = 0; i < 3; ++i) { uint32_t w = ld32(h + 0x114 + i * 4); std::memcpy(&p[i], &w, 4); }
    if (log) rt_log("where: %.2f steps %lu obj %08X pos %.3f %.3f %.3f", t, steps, h, p[0], p[1], p[2]);
    if (!watch || t < (walk ? std::atof(walk) : 0)) return;
    unsigned off = 0, size = 0; char file[256] = "watch.txt";
    std::sscanf(watch, "%x,%x,%255[^,]", &off, &size, file);
    uint32_t target = h + off;
    if (std::strstr(watch, "body")) {                  // where the game copies his place from
        uint32_t o = ld32(h + 0x128), a = o ? ld32(ld32(o) + 0x4C) : 0;
        if (!a) return;
        PPCContext d = c;
        d.r[3] = a;
        ppc_call_indirect(d, ld32(ld32(a + 4) + 0x50));       // his matrix: place at +0xC, +0x1C, +0x2C
        target = d.r[3] + off;
        if (log) rt_log("where: body %08X of %08X by %08X", d.r[3], a, ld32(ld32(a + 4) + 0x50));
    }
    if (std::strstr(watch, "abs")) target = off;       // an address, not a place in his object
    if (watched != target) { watched = target; rt_watch(target, size); report = t + 10; }
    if (t > report) { report = t + 10; rt_watch_report(file); }
}
// The length of a step now over the 1/60 s the game takes it to be: 1 unless the frame cap is raised.
float step_share = 1;
// The game has a second clock, for its scripts: once a frame PandoraFrameTime (8000C9CC) notes the
// length of a frame as 16 ms (r13-0x6B00), 16666 millionths (-0x6B04), 16.67 ms (-0x6AF4) and 1/60 s
// (-0x6AF0), always. A script's wait takes the 16 off its count every step, so scenes ran ahead of
// their speech with the cap raised. Here they become the step's real length; what is lost in
// whole milliseconds is carried to the next step.
PPCFunc frame_time_orig;
void frame_time(PPCContext& c) {
    frame_time_orig(c);
    if (step_share == 1) return;
    const uint32_t r13 = 0x807F79C0u;
    static double carry = 0;
    carry += 16.0 * step_share;
    uint32_t ms = (uint32_t)carry;
    carry -= ms;
    st32(r13 - 0x6B00, ms);
    st32(r13 - 0x6B04, (uint32_t)(16666.0 * step_share));
    float f[2] = {16.666666f * step_share, step_share / 60};
    uint32_t w[2]; std::memcpy(w, f, 8);
    st32(r13 - 0x6AF4, w[0]);
    st32(r13 - 0x6AF0, w[1]);
}
// Unlock Frame Cap. The engine has its own clock (pointer at r13-0x5DA0), the one it slows for slow
// motion: +4 is its speed, 1 as shipped, which the game multiplies into each step's length (1/60 s);
// bit 0 of +0x20 asks it to work the rest out again. With --fps N the game steps N times a second
// and the clock runs at the real length of a step over 1/60 s, so the game keeps its speed.
// PANDORA_SPEED=X: that speed instead (a test).
void game_speed() {
    static const char* e = std::getenv("PANDORA_SPEED");
    if (!e && rt_step_rate_asked() <= 0) return;
    // Scenes play to recorded speech and do not follow the clock: 60 steps a second through them.
    // One is on while the scripts' manager (r13-0x684C) has a script running, at +0x68; that is so
    // through loading and short moments in play as well. PANDORA_SCENES=fast: no such hold.
    static const char* scenes = std::getenv("PANDORA_SCENES");
    uint32_t mgr = ld32(0x807F79C0u - 0x684C);
    rt_step_hold(mgr && ld32(mgr + 0x68) && !(scenes && !std::strcmp(scenes, "fast")));
    uint32_t clock = ld32(0x807F79C0u - 0x5DA0);
    if (!clock) return;
    // The game sets this speed too (slow motion): what is there and is not ours is the game's.
    static uint32_t ours = 0;
    static float games = 1;
    uint32_t w = ld32(clock + 4);
    if (w != ours) std::memcpy(&games, &w, 4);
    step_share = e ? (float)std::atof(e) : (float)rt_step_scale(60);
    float want = games * step_share;
    std::memcpy(&w, &want, 4);
    if (w == ours && ld32(clock + 4) == w) return;
    ours = w;
    st32(clock + 4, w);
    st32(clock + 0x20, ld32(clock + 0x20) | 1);
}
void peek() {
    static const char* e = std::getenv("PANDORA_PEEK");
    if (!e) return;
    static const auto t0 = std::chrono::steady_clock::now();
    static double next = 0;
    double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (t < next) return;
    next = t + 2;
    char* rest = nullptr;                              // R13 OFFSET[,OFFSET]: one more pointer to follow
    uint32_t m = ld32(0x807F79C0u + (uint32_t)std::strtol(e, &rest, 0));
    if (m && *rest == ',') m = ld32(m + (uint32_t)std::strtol(rest + 1, nullptr, 0));
    if (m < 0x80000000u || m >= 0x98000000u) return;
    char line[0x200 * 2 + 1];
    for (int i = 0; i < 0x200; ++i) std::snprintf(line + i * 2, 3, "%02X", ld8(m + i));
    rt_log("peek: %.0f %08X %s", t, m, line);
}
// PANDORA_SCRIPT=1 logs each change in the running script (the scripts' manager's +0x68): which
// one, and four words of its state. With the time, for comparing a scene at two step rates.
void script_log() {
    static const char* e = std::getenv("PANDORA_SCRIPT");
    if (!e) return;
    static const auto t0 = std::chrono::steady_clock::now();
    static uint32_t was[5];
    uint32_t mgr = ld32(0x807F79C0u - 0x684C), p = mgr ? ld32(mgr + 0x68) : 0;
    uint32_t now[5] = {p, 0, 0, 0, 0};
    if (p >= 0x80000000u && p < 0x98000000u) { now[1] = ld32(p + 0xEC); now[2] = ld32(p + 0xF0); now[3] = ld32(p + 0x1C4); now[4] = ld32(p + 0x1CC); }
    if (!std::memcmp(was, now, sizeof now)) return;
    std::memcpy(was, now, sizeof now);
    rt_log("script: %.2f %08X %d %d %d %d", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(),
           now[0], (int)now[1], (int)now[2], (int)now[3], (int)now[4]);
}
void controls(int chan, ClassicState& s) {
    if (chan) return;
    script_log();
    peek();
    tour();
    where();
    static const char* rates = std::getenv("PANDORA_RATES");   // a file: see rt_rates
    if (rates) rt_rates(rates, 46, 16);
    game_speed();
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
    frame_time_orig = ppc_hook("PandoraFrameTime", frame_time);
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

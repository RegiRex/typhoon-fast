// A check of the renderer without a game: GX records made here by hand (one scene each: colours,
// depth, culling, blending, logic ops, textures, EFB copies, every primitive, clearing some
// channels only) are drawn, and what the game would read back (the EFB's colour and depth, an
// EFB copy) is written to files. Run once with OpenGL and once with Vulkan, and compare.
//
//   scenes OUT_DIR gl|vulkan [scale]
//
// Built against video.cpp and what it needs (vulkan/test/build.sh); the rest of the runtime is stubbed.
#include "rt.h"
#include "video.h"
#include <SDL3/SDL.h>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

// ---- the rest of the runtime, stubbed ----------------------------------------------------------------
std::atomic<uint32_t> g_ppc_pending{0};
thread_local PPCContext* t_ppc = nullptr;
void ppc_poll(PPCContext&) {}
void rt_log(const char* f, ...) {
    va_list ap;
    va_start(ap, f);
    std::vfprintf(stderr, f, ap);
    va_end(ap);
    std::fputc('\n', stderr);
}
void rt_die(const char* f, ...) {
    va_list ap;
    va_start(ap, f);
    std::vfprintf(stderr, f, ap);
    va_end(ap);
    std::fputc('\n', stderr);
    std::_Exit(3);
}
std::atomic<int> draw_done{0};
void gx_draw_done_reached() { ++draw_done; }
void gx_report() {}
void gx_trace_next_frame() {}
double rt_step_rate() { return 60; }
double rt_step_rate_asked() { return 0; }
void rt_step_limit(double) {}

// ---- records ------------------------------------------------------------------------------------------
struct Rec {
    std::vector<uint8_t> d;
    template <class T> void put(T v) { d.insert(d.end(), (uint8_t*)&v, (uint8_t*)&v + sizeof v); }
    void bp(uint32_t reg, uint32_t v) { put<uint8_t>(VC_BP); put<uint32_t>(reg << 24 | (v & 0xFFFFFF)); }
    void xf(uint16_t a, std::initializer_list<uint32_t> v) {
        put<uint8_t>(VC_XF); put<uint16_t>(a); put<uint16_t>((uint16_t)v.size());
        for (uint32_t x : v) put(x);
    }
    void xff(uint16_t a, std::initializer_list<float> v) {
        put<uint8_t>(VC_XF); put<uint16_t>(a); put<uint16_t>((uint16_t)v.size());
        for (float x : v) put(x);
    }
    // pieces of vertices
    void draw(uint8_t prim, uint8_t flags, const std::vector<std::vector<GVtx>>& pieces) {
        put<uint8_t>(VC_DRAW); put<uint8_t>(prim); put<uint8_t>(flags); put<uint32_t>((uint32_t)pieces.size());
        for (auto& p : pieces) {
            put<uint32_t>((uint32_t)p.size());
            for (const GVtx& v : p) put(v);
        }
    }
    void tex(uint8_t map, uint32_t id, int w, int h, const std::vector<uint8_t>& rgba) {
        put<uint8_t>(VC_TEXUP); put<uint8_t>(map); put<uint32_t>(id); put<uint16_t>((uint16_t)w); put<uint16_t>((uint16_t)h); put<uint8_t>(1);
        d.insert(d.end(), rgba.begin(), rgba.end());
    }
    void texefb(uint8_t map, uint32_t addr) { put<uint8_t>(VC_TEXEFB); put<uint8_t>(map); put<uint32_t>(addr); }
};

GVtx vtx(float x, float y, float z, uint32_t rgba, float s = 0, float t = 0) {
    GVtx v{};
    v.pos[0] = x; v.pos[1] = y; v.pos[2] = z;
    v.col[0][0] = rgba >> 24; v.col[0][1] = rgba >> 16 & 255; v.col[0][2] = rgba >> 8 & 255; v.col[0][3] = rgba & 255;
    std::memcpy(v.col[1], v.col[0], 4);
    v.tc[0][0] = s; v.tc[0][1] = t;
    v.mtx[0] = 0;                                     // position matrix 0
    v.mtx[1] = 3;                                     // texture matrix 0 at XF 12
    return v;
}

constexpr uint32_t XFB = 0x00800000, COPY = 0x00900000;

// GX set up for 2D: 640 x 528 pixels, z from -1 (near) to 0 (far), colours from the vertices
void setup(Rec& r) {
    r.xff(0, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0});                       // position matrix 0: identity
    r.xff(12, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0});                      // texture matrix (index 3)
    r.xff(0x101A, {320, -264, 16777215, 320, 264, 16777215});              // viewport
    r.xff(0x1020, {2.0f / 640, -1, -2.0f / 528, 1, 1, 0});                 // orthographic projection
    r.xf(0x1026, {1});
    r.xf(0x1009, {0});                                                     // colours: the vertices'
    r.xf(0x103F, {1});                                                     // one texture coordinate
    r.xf(0x1040, {5u << 7});                                               // from the vertices' first
    r.bp(0x00, 1 | 0 << 10);                                               // one texgen, one TEV stage, no culling
    r.bp(0x28, 0);                                                         // stage 0: colour 0, no texture
    r.bp(0xC0, 10 | 15 << 4 | 15 << 8 | 15 << 12 | 1 << 19);               // colour: rasterized
    r.bp(0xC1, 5 << 4 | 7 << 7 | 7 << 10 | 7 << 13 | 1 << 19);             // alpha: rasterized
    r.bp(0xF6, 0 | 1 << 2); r.bp(0xF7, 2 | 3 << 2);                         // swap table 0: rgba
    r.bp(0xF3, 7 << 16 | 7 << 19);                                         // alpha test: always
    r.bp(0x40, 1 | 3 << 1 | 1 << 4);                                       // depth: LEQUAL, written
    r.bp(0x41, 1 << 3 | 1 << 4);                                           // colour and alpha written, no blending
    r.bp(0x43, 1);                                                         // RGBA6_Z24: the EFB has alpha
    r.bp(0x20, 0); r.bp(0x21, 527 | 639 << 12);                            // scissor: all
    r.bp(0x59, 0);
    r.bp(0x88, 63 | 63 << 10);                                             // map 0: 64 x 64
    r.bp(0x30, 63); r.bp(0x31, 63);                                        // coordinates 0..1 over it
    r.bp(0x80, 1 | 1 << 2 | 1 << 4 | 4 << 5);                              // repeat, linear
    r.bp(0x84, 0);
}

void clear(Rec& r, uint32_t argb, uint32_t z) {
    r.bp(0x4F, argb >> 16); r.bp(0x50, argb & 0xFFFF); r.bp(0x51, z);
    r.bp(0x49, 0); r.bp(0x4A, 639 | 527 << 10); r.bp(0x4B, 0x00F00000 >> 5);
    r.bp(0x52, 1 << 14 | 1 << 11);                                         // to an XFB nobody shows, clearing
}

void quad(Rec& r, float x, float y, float w, float h, float z, uint32_t c, uint8_t prim = 0x80) {
    r.draw(prim, 0, {{vtx(x, y, z, c, 0, 0), vtx(x + w, y, z, c, 1, 0), vtx(x + w, y + h, z, c, 1, 1), vtx(x, y + h, z, c, 0, 1)}});
}

std::vector<uint8_t> checker(int w, int h) {
    std::vector<uint8_t> px((size_t)w * h * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t* p = &px[((size_t)y * w + x) * 4];
            bool on = ((x / 8) ^ (y / 8)) & 1;
            p[0] = on ? 240 : (uint8_t)(x * 4); p[1] = on ? 200 : (uint8_t)(y * 4); p[2] = on ? 40 : 128; p[3] = (uint8_t)(255 - x * 2);
        }
    return px;
}

using Scene = void (*)(Rec&);
struct Named { const char* name; Scene f; };

const Named SCENES[] = {
    {"colours", [](Rec& r) {
        r.draw(0x90, 0, {{vtx(40, 40, -0.5f, 0xFF0000FF), vtx(600, 60, -0.5f, 0x00FF00FF), vtx(300, 480, -0.5f, 0x0000FFFF)}});
     }},
    {"depth", [](Rec& r) {
        quad(r, 100, 100, 300, 300, -0.2f, 0xFF8000FF);                    // far
        quad(r, 200, 200, 300, 300, -0.8f, 0x0080FFFF);                    // near: in front
        quad(r, 50, 250, 500, 100, -0.1f, 0x00FF00FF);                     // farther: behind both
     }},
    {"culling", [](Rec& r) {
        r.bp(0x00, 1 | 1 << 14);                                           // cull back faces
        r.draw(0x90, 0, {{vtx(50, 50, -0.5f, 0xFF0000FF), vtx(250, 50, -0.5f, 0xFF0000FF), vtx(50, 250, -0.5f, 0xFF0000FF)}});
        r.draw(0x90, 0, {{vtx(350, 50, -0.5f, 0x00FF00FF), vtx(350, 250, -0.5f, 0x00FF00FF), vtx(550, 50, -0.5f, 0x00FF00FF)}});
        r.bp(0x00, 1 | 2 << 14);                                           // cull front faces
        r.draw(0x90, 0, {{vtx(50, 300, -0.5f, 0x0000FFFF), vtx(250, 300, -0.5f, 0x0000FFFF), vtx(50, 500, -0.5f, 0x0000FFFF)}});
        r.draw(0x90, 0, {{vtx(350, 300, -0.5f, 0xFFFF00FF), vtx(350, 500, -0.5f, 0xFFFF00FF), vtx(550, 300, -0.5f, 0xFFFF00FF)}});
     }},
    {"blending", [](Rec& r) {
        quad(r, 100, 100, 300, 300, -0.5f, 0xFF0000FF);
        r.bp(0x41, 1 | 1 << 3 | 1 << 4 | 5 << 5 | 4 << 8);                // source alpha, 1 - source alpha
        quad(r, 200, 200, 300, 300, -0.6f, 0x00FF0080);
        r.bp(0x41, 1 | 1 << 3 | 1 << 4 | 1 << 5 | 1 << 8 | 1 << 11);      // subtract
        quad(r, 50, 50, 100, 400, -0.7f, 0x40404040);
        r.bp(0x41, 1 | 1 << 3 | 1 << 4 | 1 << 5 | 2 << 8);                // destination colour, one
        quad(r, 450, 50, 150, 400, -0.7f, 0x808080FF);
     }},
    {"logic_ops", [](Rec& r) {
        quad(r, 100, 100, 400, 300, -0.5f, 0xF0F0F0FF);
        r.bp(0x41, 2 | 1 << 3 | 1 << 4 | 6 << 12);                         // xor
        quad(r, 200, 150, 200, 200, -0.6f, 0xFF00FFFF);
        r.bp(0x41, 2 | 1 << 3 | 1 << 4 | 1 << 12);                         // and
        quad(r, 50, 50, 200, 100, -0.6f, 0x00FF00FF);
     }},
    {"texture", [](Rec& r) {
        r.tex(0, 7, 64, 64, checker(64, 64));
        r.bp(0x28, 0x40);                                                  // stage 0: map 0, coordinate 0
        r.bp(0xC0, 8 | 15 << 4 | 15 << 8 | 15 << 12 | 1 << 19);            // colour: the texture's
        r.bp(0xC1, 4 << 4 | 7 << 7 | 7 << 10 | 7 << 13 | 1 << 19);
        quad(r, 40, 40, 256, 256, -0.5f, 0xFFFFFFFF);
        r.bp(0x80, 0 | 0 << 2 | 0 << 4 | 0 << 5);                          // clamped, nearest
        r.draw(0x80, 0, {{vtx(320, 40, -0.5f, 0xFFFFFFFF, -0.5f, -0.5f), vtx(600, 40, -0.5f, 0xFFFFFFFF, 2.5f, -0.5f),
                          vtx(600, 320, -0.5f, 0xFFFFFFFF, 2.5f, 2.5f), vtx(320, 320, -0.5f, 0xFFFFFFFF, -0.5f, 2.5f)}});
        r.bp(0x80, 2 | 2 << 2 | 1 << 4 | 4 << 5);                          // mirrored, linear
        r.draw(0x80, 0, {{vtx(40, 340, -0.5f, 0xFFFFFFFF, 0, 0), vtx(600, 340, -0.5f, 0xFFFFFFFF, 4, 0),
                          vtx(600, 500, -0.5f, 0xFFFFFFFF, 4, 1), vtx(40, 500, -0.5f, 0xFFFFFFFF, 0, 1)}});
     }},
    {"efb_copy", [](Rec& r) {
        quad(r, 0, 0, 320, 264, -0.5f, 0xFF0000FF);
        quad(r, 320, 0, 320, 264, -0.5f, 0x00FF00FF);
        quad(r, 0, 264, 320, 264, -0.5f, 0x0000FFFF);
        quad(r, 320, 264, 320, 264, -0.5f, 0xFFFFFF80);
        r.bp(0x49, 160 | 132 << 10); r.bp(0x4A, 319 | 263 << 10); r.bp(0x4B, COPY >> 5);
        r.bp(0x52, 12 << 3 | 1 << 9);                                      // RGBA8, halved, to a texture
        r.texefb(0, COPY);
        r.bp(0x88, 159 | 131 << 10);
        r.bp(0x30, 159); r.bp(0x31, 131);
        r.bp(0x80, 0 | 0 << 2 | 0 << 4 | 0 << 5);
        r.bp(0x28, 0x40);
        r.bp(0xC0, 8 | 15 << 4 | 15 << 8 | 15 << 12 | 1 << 19);
        r.bp(0xC1, 4 << 4 | 7 << 7 | 7 << 10 | 7 << 13 | 1 << 19);
        quad(r, 400, 300, 200, 200, -0.9f, 0xFFFFFFFF);                     // the copy, drawn back
     }},
    {"primitives", [](Rec& r) {
        r.draw(0x98, 0, {{vtx(20, 20, -0.5f, 0xFF0000FF), vtx(20, 120, -0.5f, 0xFF0000FF), vtx(120, 20, -0.5f, 0x00FF00FF),
                          vtx(120, 120, -0.5f, 0x00FF00FF), vtx(220, 20, -0.5f, 0x0000FFFF)},
                         {vtx(300, 20, -0.5f, 0xFFFF00FF), vtx(300, 120, -0.5f, 0xFFFF00FF), vtx(400, 20, -0.5f, 0xFF00FFFF)}});
        r.draw(0xA0, 0, {{vtx(150, 300, -0.5f, 0xFFFFFFFF), vtx(250, 300, -0.5f, 0xFF0000FF), vtx(220, 380, -0.5f, 0x00FF00FF),
                          vtx(150, 400, -0.5f, 0x0000FFFF), vtx(80, 380, -0.5f, 0xFFFF00FF)}});
        r.draw(0xA8, 0, {{vtx(300, 200, -0.5f, 0xFFFFFFFF), vtx(600, 260, -0.5f, 0xFFFFFFFF), vtx(300, 280, -0.5f, 0xFF8000FF),
                          vtx(600, 220, -0.5f, 0xFF8000FF)}});
        r.draw(0xB0, 0, {{vtx(300, 300, -0.5f, 0x00FFFFFF), vtx(400, 450, -0.5f, 0x00FFFFFF), vtx(500, 300, -0.5f, 0x00FFFFFF),
                          vtx(600, 450, -0.5f, 0x00FFFFFF)}});
        std::vector<GVtx> pts;
        for (int i = 0; i < 40; ++i) pts.push_back(vtx(20.5f + i * 6, 480.5f, -0.5f, 0xFFFFFFFF));
        r.draw(0xB8, 0, {pts});
        // quads in several pieces, and triangles in several pieces: one draw each
        r.draw(0x80, 0, {{vtx(450, 20, -0.5f, 0x808080FF), vtx(500, 20, -0.5f, 0x808080FF), vtx(500, 70, -0.5f, 0x808080FF), vtx(450, 70, -0.5f, 0x808080FF)},
                         {vtx(520, 20, -0.5f, 0xC0C0C0FF), vtx(570, 20, -0.5f, 0xC0C0C0FF), vtx(570, 70, -0.5f, 0xC0C0C0FF), vtx(520, 70, -0.5f, 0xC0C0C0FF)}});
        r.draw(0x90, 0, {{vtx(450, 100, -0.5f, 0xFF0000FF), vtx(500, 100, -0.5f, 0xFF0000FF), vtx(450, 150, -0.5f, 0xFF0000FF)},
                         {vtx(520, 100, -0.5f, 0x00FF00FF), vtx(570, 100, -0.5f, 0x00FF00FF), vtx(520, 150, -0.5f, 0x00FF00FF)}});
     }},
    {"masks_and_clears", [](Rec& r) {
        quad(r, 0, 0, 640, 528, -0.5f, 0x804020C0);
        r.bp(0x41, 1 << 3);                                                // colour only, no alpha
        quad(r, 100, 100, 200, 200, -0.6f, 0x00FF0010);
        r.bp(0x41, 1 << 4);                                                // alpha only
        quad(r, 300, 100, 200, 200, -0.6f, 0x00FF0010);
        r.bp(0x41, 1 << 3 | 1 << 4);
        // a clear of a rectangle, alpha only (a draw on Vulkan: no clear takes a channel mask)
        r.bp(0x41, 1 << 4);
        r.bp(0x40, 0);
        r.bp(0x4F, 0x33 << 8 | 0x11); r.bp(0x50, 0x2233); r.bp(0x51, 0x400000);
        r.bp(0x49, 100 | 350 << 10); r.bp(0x4A, 199 | 99 << 10); r.bp(0x4B, 0x00F00000 >> 5);
        r.bp(0x52, 1 << 14 | 1 << 11);
        // and one of colour and depth
        r.bp(0x41, 1 << 3 | 1 << 4); r.bp(0x40, 1 | 3 << 1 | 1 << 4);
        r.bp(0x49, 350 | 350 << 10);
        r.bp(0x52, 1 << 14 | 1 << 11);
        r.bp(0x41, 1 << 3 | 1 << 4);
     }},
    {"many_draws", [](Rec& r) {
        // 6 000 draws, each with its own matrix: more uniform data than a batch holds (Vulkan
        // submits in the middle of the frame and goes on)
        r.tex(0, 9, 64, 64, checker(64, 64));
        for (int i = 0; i < 6000; ++i) {
            float x = (float)(i % 100) * 6.4f, y = (float)(i / 100) * 8.8f;
            r.xff(0, {1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, 0});
            if (i % 500 == 0) r.bp(0x28, (i / 500) & 1 ? 0x40 : 0);     // with the texture and without
            if (i % 500 == 0) r.bp(0xC0, ((i / 500) & 1 ? 8 : 10) | 15 << 4 | 15 << 8 | 15 << 12 | 1 << 19);
            quad(r, 0, 0, 6, 8, -0.5f, 0xFF000000u | (uint32_t)(i * 2654435761u >> 8 & 0xFFFF00) | 0xFF);
        }
        r.xff(0, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0});
     }},
    {"scissor_and_viewport", [](Rec& r) {
        r.bp(0x20, 100 | 100 << 12); r.bp(0x21, 400 | 500 << 12);         // scissor
        quad(r, 0, 0, 640, 528, -0.5f, 0xFF00FFFF);
        r.bp(0x20, 0); r.bp(0x21, 527 | 639 << 12);
        r.xff(0x101A, {160, -132, 16777215, 480, 132, 16777215});          // a quarter of the screen, top right
        quad(r, 0, 0, 640, 528, -0.5f, 0x00FFFFFF);
        r.xff(0x101A, {320, -264, 16777215, 320, 264, 16777215});
     }},
};

std::string out_dir;
std::atomic<bool> finished{false};

void save(const std::string& name, int w, int h, const std::vector<uint8_t>& rgba) { write_png(out_dir + "/" + name + ".png", w, h, rgba.data()); }

void game() {
    SDL_Delay(500);
    uint32_t xfb = XFB;
    for (const Named& s : SCENES) {
        Rec r;
        setup(r);
        clear(r, 0xFF202020, 0xFFFFFF);
        s.f(r);
        r.put<uint8_t>(VC_DRAWDONE);
        video_submit(r.d, 0);
        // what the game would read: the EFB (colour and depth), and an EFB copy
        std::vector<uint32_t> argb, z;
        if (!video_efb_read(argb, z)) rt_die("no EFB read-back");
        std::vector<uint8_t> px(argb.size() * 4), zp(z.size() * 4);
        for (size_t i = 0; i < argb.size(); ++i) {
            px[4 * i] = argb[i] >> 16 & 255; px[4 * i + 1] = argb[i] >> 8 & 255; px[4 * i + 2] = argb[i] & 255; px[4 * i + 3] = argb[i] >> 24;
            zp[4 * i] = z[i] >> 16 & 255; zp[4 * i + 1] = z[i] >> 8 & 255; zp[4 * i + 2] = z[i] & 255; zp[4 * i + 3] = 255;
        }
        save(std::string(s.name) + "_efb", 640, 528, px);
        save(std::string(s.name) + "_z", 640, 528, zp);
        Rec c;
        c.bp(0x49, 0); c.bp(0x4A, 639 | 527 << 10); c.bp(0x4B, (COPY + 0x100000) >> 5);
        c.bp(0x52, 12 << 3);                                                // the whole EFB to a texture, RGBA8
        c.bp(0x4B, xfb >> 5);
        c.bp(0x52, 1 << 14);                                                // and to the XFB
        c.put<uint8_t>(VC_FRAME);
        video_submit(c.d, 1);
        std::vector<uint8_t> copy;
        if (!video_copy_read(COPY + 0x100000, 640, 528, copy)) rt_die("no copy read-back");
        save(std::string(s.name) + "_copy", 640, 528, copy);
        video_retrace();
        video_set_xfb(xfb);
        SDL_Delay(100);
        xfb ^= 0x00100000;
        if (std::getenv("SCENES_RESIZE") && &s == &SCENES[3]) {    // the window's size changes: the picture follows
            int n = 0;
            if (SDL_Window** w = SDL_GetWindows(&n)) { if (n) SDL_SetWindowSize(w[0], 800, 600); SDL_free(w); }
            SDL_Delay(300);
        }
        std::fprintf(stderr, "scene %s done\n", s.name);
    }
    finished = true;
    video_retrace();
}

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "usage: scenes OUT_DIR gl|vulkan [scale]\n"); return 2; }
    out_dir = argv[1];
    VideoOptions o;
    o.renderer = argv[2];
    o.scale = argc > 3 ? std::atoi(argv[3]) : 1;
    o.window_w = 640;
    o.window_h = 480;
    o.quit_after = 8;
    o.dump_dir = argc > 4 ? argv[4] : nullptr;
    o.dump_every = 1;
    // SCENES_SHADER_LIST=FILE: first every program of a game's shader list, made and drawn with
    // once (--prepare-shaders), to see that each one builds
    if (const char* l = std::getenv("SCENES_SHADER_LIST")) {
        o.shader_lists.push_back(l);
        o.prepare_shaders = true;
        o.shader_cache = out_dir + "/shadercache";
        o.quit_after = 600;
    }
    o.smooth = std::getenv("SCENES_SMOOTH") != nullptr;   // frames in between: only that nothing breaks
    o.fullscreen = std::getenv("SCENES_FULLSCREEN") != nullptr;
    video_configure(o);
    std::thread(game).detach();
    std::thread([] {
        while (!finished) SDL_Delay(10);
        SDL_Delay(300);
        std::fprintf(stderr, "all scenes done\n");
        std::_Exit(0);
    }).detach();
    video_run("scenes");
    return 0;
}

// wiikit runtime: the settings menu shown before a game starts (menu.h).
//
// Drawn with SDL alone, so it is the same on every system: keyboard, mouse or
// touch, or a gamepad. The letters are the console's Western system font, the
// free one from Dolphin that the games need anyway, enlarged and sharpened.
#include "menu.h"
#include "rt.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#if defined(__linux__) && !defined(__ANDROID__)
#include <filesystem>
#include <unistd.h>
#define WIIKIT_PICK_GPU 1
#endif

namespace {
std::vector<MenuOption>& added() { static std::vector<MenuOption> v; return v; }   // filled during static init
std::string& name() { static std::string s; return s; }
std::map<std::string, std::string> values;
std::string file;

std::vector<MenuOption> options() {
    std::vector<MenuOption> v = {
        {"resolution", "Internal resolution", "How finely the game is drawn. The Wii drew 480 lines. Higher is sharper and needs more from the graphics card.",
         {{"0", "Match the window"}, {"1", "480 lines (Wii)"}, {"2", "960 lines (2x)"}, {"3", "1440 lines (3x)"},
          {"4", "1920 lines (4x)"}, {"5", "2400 lines (5x)"}, {"6", "2880 lines (6x)"}}, "0"},
        {"screen", "Screen", "F11 switches between the two while playing.",
         {{"window", "Window"}, {"full", "Full screen"}}, "window"},
        {"aniso", "Sharper slanted textures", "Keeps floors and walls detailed when seen at an angle (anisotropic filtering).",
         {{"1", "Off (Wii)"}, {"4", "4x"}, {"16", "16x"}}, "1"},
    };
#ifdef WIIKIT_PICK_GPU
    std::error_code ec;
    if (!std::filesystem::is_empty("/proc/driver/nvidia/gpus", ec) && !ec)
        v.insert(v.begin() + 1, {"gpu", "Graphics card", "The NVIDIA card is the one for high resolutions. The built-in one uses less power.",
                                 {{"default", "Built-in"}, {"nvidia", "NVIDIA"}}, "nvidia"});
#endif
    for (const MenuOption& o : added()) v.push_back(o);
    return v;
}

int choice(const MenuOption& o) {
    for (const std::string& want : {values.count(o.key) ? values[o.key] : o.def, o.def})
        for (size_t i = 0; i < o.choices.size(); ++i)
            if (o.choices[i].first == want) return (int)i;
    return 0;
}

void save() {
    std::ofstream f(file);
    for (auto& [k, v] : values) f << k << " = " << v << "\n";
    if (!f.flush()) rt_log("menu: cannot write %s", file.c_str());
}

// ---- the font: Yay0-compressed, 2 bits a pixel in 8 x 8 tiles ----------------------------------
struct Font {
    static constexpr int K = 4;                        // enlarged this much
    SDL_Texture* tex = nullptr;
    std::vector<uint8_t> d;
    uint32_t be(size_t o, int n) const { uint32_t v = 0; while (n--) v = v << 8 | (o < d.size() ? d[o] : 0), ++o; return v; }
    int first = 0, cell = 0, cols = 1;
    size_t widths = 0;

    bool load(SDL_Renderer* r, const std::string& path) {
        std::ifstream f(path, std::ios::binary);
        std::vector<uint8_t> z((std::istreambuf_iterator<char>(f)), {});
        if (z.size() < 16 || std::string(z.begin(), z.begin() + 4) != "Yay0") return false;
        auto rd = [&](size_t o, int n) { uint32_t v = 0; while (n--) v = v << 8 | (o < z.size() ? z[o] : 0), ++o; return v; };
        size_t size = rd(4, 4), link = rd(8, 4), lit = rd(12, 4), m = 16;
        if (size > 1u << 20) return false;
        uint32_t mask = 0;
        for (int bits = 0; d.size() < size; mask <<= 1, --bits) {
            if (!bits) { mask = rd(m, 4); m += 4; bits = 32; }
            if (mask >> 31) { d.push_back((uint8_t)rd(lit++, 1)); continue; }
            uint32_t v = rd(link, 2); link += 2;
            size_t back = (v & 0xFFF) + 1, n = v >> 12 ? (v >> 12) + 2 : rd(lit++, 1) + 18;
            if (back > d.size()) return false;
            while (n--) d.push_back(d[d.size() - back]);
        }
        first = (int)be(2, 2); cell = (int)be(0x10, 2); cols = std::max(1, (int)be(0x1A, 2)); widths = be(0x22, 2);
        int w = (int)be(0x1E, 2), h = std::min((int)be(0x20, 2), cell * 5);   // ASCII is in the first rows
        size_t img = be(0x24, 4);
        if (!cell || !w || w > 1024 || h <= 0) return false;
        auto px = [&](int x, int y) -> float {
            if (x < 0 || y < 0 || x >= w || y >= h) return 0;
            size_t o = img + (size_t)(y / 8 * (w / 8) + x / 8) * 16 + (y & 7) * 2 + (x & 7) / 4;
            return (float)(be(o, 1) >> (6 - 2 * (x & 3)) & 3) / 3.0f;
        };
        SDL_Surface* s = SDL_CreateSurface(w * K, h * K, SDL_PIXELFORMAT_RGBA32);
        if (!s) return false;
        for (int y = 0; y < h * K; ++y)
            for (int x = 0; x < w * K; ++x) {
                float fx = (x + 0.5f) / K - 0.5f, fy = (y + 0.5f) / K - 0.5f;
                int ix = (int)std::floor(fx), iy = (int)std::floor(fy);
                fx -= ix; fy -= iy;
                float a = (px(ix, iy) * (1 - fx) + px(ix + 1, iy) * fx) * (1 - fy) + (px(ix, iy + 1) * (1 - fx) + px(ix + 1, iy + 1) * fx) * fy;
                a = std::clamp((a - 0.5f) * 3 + 0.5f, 0.0f, 1.0f);                  // the edge made steep again
                uint8_t* p = (uint8_t*)s->pixels + y * s->pitch + x * 4;
                p[0] = p[1] = p[2] = 255; p[3] = (uint8_t)(a * 255);
            }
        tex = SDL_CreateTextureFromSurface(r, s);
        SDL_DestroySurface(s);
        return tex != nullptr;
    }
    float advance(int i, float px) const { return (float)be(widths + i, 1) / cell * px; }
    float width(const std::string& t, float px) const {
        float w = 0;
        for (unsigned char c : t) w += tex ? advance(std::clamp(c - first, 0, 94), px) : px / 2;
        return w;
    }
    void draw(SDL_Renderer* r, float x, float y, float px, SDL_Color c, const std::string& t) const {
        if (!tex) {                                        // no font file: SDL's own letters
            SDL_SetRenderDrawColor(r, c.r, c.g, c.b, 255);
            SDL_SetRenderScale(r, px / 16, px / 16);
            SDL_RenderDebugText(r, x / (px / 16), (y + px / 4) / (px / 16), t.c_str());
            SDL_SetRenderScale(r, 1, 1);
            return;
        }
        SDL_SetTextureColorMod(tex, c.r, c.g, c.b);
        for (unsigned char ch : t) {
            int i = std::clamp(ch - first, 0, 94);
            float a = advance(i, px), n = (float)(cell * K);
            SDL_FRect s = {i % cols * n, i / cols * n, a / px * n, n}, o = {x, y, a, px};
            SDL_RenderTexture(r, tex, &s, &o);
            x += a;
        }
    }
};
}  // namespace

MenuAdd::MenuAdd(MenuOption o) { added().push_back(std::move(o)); }

MenuName::MenuName(const char* n) { name() = n; }

void menu_load(const std::string& path) {
    file = path;
    std::ifstream f(path);
    for (std::string k, eq, v; f >> k >> eq >> v;) values[k] = v;
    for (const MenuOption& o : options()) values[o.key] = o.choices[(size_t)choice(o)].first;
}

std::string menu_value(const char* key) { auto i = values.find(key); return i == values.end() ? "" : i->second; }

bool menu_run(const std::string& disc_name, const std::string& fonts_dir) {
    const std::string title = name().empty() ? disc_name : name();
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) rt_die("menu: SDL_Init: %s", SDL_GetError());
    const std::vector<MenuOption> opts = options();
    const int rows = (int)opts.size() + 1;                 // the last row starts the game
    constexpr float W = 1280, H = 720, X = 200, RW = 880;
    const float step = std::min(64.0f, 440.0f / (float)rows), top = 150, text = std::min(30.0f, step * 0.55f);
    SDL_Window* win = SDL_CreateWindow((title + ": settings").c_str(), (int)W, (int)H, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    SDL_Renderer* r = win ? SDL_CreateRenderer(win, nullptr) : nullptr;
    if (!r) rt_die("menu: %s", SDL_GetError());
    SDL_SetRenderVSync(r, 1);
    SDL_SetRenderLogicalPresentation(r, (int)W, (int)H, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    Font font;
    if (!font.load(r, fonts_dir + "/font_western.bin")) rt_log("menu: no font in %s", fonts_dir.c_str());
    std::vector<SDL_Gamepad*> pads;
    const char* shot = std::getenv("WIIKIT_MENUSHOT");     // debugging: a picture of the menu, then start the game

    int at = rows - 1, pushed = 0;                         // the stick: one step a push
    enum { ASK, START, CLOSE } state = ASK;
    auto turn = [&](int i, int by) {
        if (i == rows - 1) return;
        const MenuOption& o = opts[(size_t)i];
        int n = (int)o.choices.size();
        values[o.key] = o.choices[(size_t)((choice(o) + by + n) % n)].first;
    };
    auto press = [&] { if (at == rows - 1) state = START; else turn(at, 1); };
    while (state == ASK) {
        SDL_Event e;
        for (bool got = SDL_WaitEventTimeout(&e, 100); got && state == ASK; got = SDL_PollEvent(&e)) {
            SDL_ConvertEventToRenderCoordinates(r, &e);
            int dy = 0, dx = 0;
            switch (e.type) {
            case SDL_EVENT_QUIT: state = CLOSE; break;
            case SDL_EVENT_GAMEPAD_ADDED: if (SDL_Gamepad* g = SDL_OpenGamepad(e.gdevice.which)) pads.push_back(g); break;
            case SDL_EVENT_KEY_DOWN:
                switch (e.key.scancode) {
                case SDL_SCANCODE_UP: case SDL_SCANCODE_W: dy = -1; break;
                case SDL_SCANCODE_DOWN: case SDL_SCANCODE_S: dy = 1; break;
                case SDL_SCANCODE_LEFT: case SDL_SCANCODE_A: dx = -1; break;
                case SDL_SCANCODE_RIGHT: case SDL_SCANCODE_D: dx = 1; break;
                case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE: if (!e.key.repeat) press(); break;
                case SDL_SCANCODE_ESCAPE: state = CLOSE; break;
                default: break;
                }
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                switch (e.gbutton.button) {
                case SDL_GAMEPAD_BUTTON_DPAD_UP: dy = -1; break;
                case SDL_GAMEPAD_BUTTON_DPAD_DOWN: dy = 1; break;
                case SDL_GAMEPAD_BUTTON_DPAD_LEFT: dx = -1; break;
                case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: dx = 1; break;
                case SDL_GAMEPAD_BUTTON_SOUTH: case SDL_GAMEPAD_BUTTON_EAST: press(); break;
                case SDL_GAMEPAD_BUTTON_START: state = START; break;
                default: break;
                }
                break;
            case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
                if (e.gaxis.axis > SDL_GAMEPAD_AXIS_LEFTY) break;
                int v = e.gaxis.value > 20000 ? 1 : e.gaxis.value < -20000 ? -1 : 0, bit = 1 << e.gaxis.axis;
                if (v && !(pushed & bit)) (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX ? dx : dy) = v;
                if (v) pushed |= bit; else if (std::abs(e.gaxis.value) < 12000) pushed &= ~bit;
                break;
            }
            case SDL_EVENT_MOUSE_MOTION: case SDL_EVENT_MOUSE_BUTTON_DOWN: {      // a touch comes as a mouse too
                bool down = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                float mx = down ? e.button.x : e.motion.x, my = down ? e.button.y : e.motion.y;
                int i = (int)std::floor((my - top) / step);
                if (i < 0 || i >= rows || mx < X || mx > X + RW) break;
                at = i;
                if (down && i == rows - 1) state = START;
                else if (down) turn(i, e.button.button == SDL_BUTTON_RIGHT || (mx > X + 400 && mx < X + 460) ? -1 : 1);
                break;
            }
            default: break;
            }
            at = (at + dy + rows) % rows;
            if (dx) turn(at, dx);
        }
        const SDL_Color bright = {240, 236, 225, 255}, dim = {150, 148, 142, 255}, gold = {224, 184, 104, 255};
        SDL_SetRenderDrawColor(r, 18, 20, 24, 255);
        SDL_RenderClear(r);
        font.draw(r, X, 70, 44, bright, title);
        for (int i = 0; i < rows; ++i) {
            float y = top + (float)i * step, ty = y + (step - text) / 2;
            if (i == at) {
                SDL_SetRenderDrawColor(r, 44, 48, 56, 255);
                SDL_FRect b = {X - 20, y + 2, RW + 40, step - 4};
                SDL_RenderFillRect(r, &b);
            }
            if (i == rows - 1) { font.draw(r, X, ty, text, i == at ? gold : bright, "Start game"); continue; }
            const MenuOption& o = opts[(size_t)i];
            const std::string& v = o.choices[(size_t)choice(o)].second;
            font.draw(r, X, ty, text, i == at ? bright : dim, o.label);
            font.draw(r, X + 430, ty, text, i == at ? gold : dim, "<");
            font.draw(r, X + 665 - font.width(v, text) / 2, ty, text, i == at ? gold : bright, v);
            font.draw(r, X + RW - 15, ty, text, i == at ? gold : dim, ">");
        }
        // the chosen row's explanation, in lines that fit
        std::string help = at == rows - 1 ? "The settings are kept for the next time." : opts[(size_t)at].help, line;
        float hy = top + (float)rows * step + 20;
        for (size_t p = 0; p < help.size();) {
            size_t q = std::min(help.find(' ', p), help.size());
            std::string word = help.substr(p, q - p);
            if (!line.empty() && font.width(line + " " + word, 24) > RW) { font.draw(r, X, hy, 24, dim, line); hy += 30; line.clear(); }
            line += (line.empty() ? "" : " ") + word;
            p = q + 1;
        }
        font.draw(r, X, hy, 24, dim, line);
        if (shot) {
            if (SDL_Surface* s = SDL_RenderReadPixels(r, nullptr)) { SDL_SaveBMP(s, shot); SDL_DestroySurface(s); }
            state = START;
        }
        SDL_RenderPresent(r);
    }
    if (state == START) save();
    for (SDL_Gamepad* g : pads) SDL_CloseGamepad(g);
    if (font.tex) SDL_DestroyTexture(font.tex);
    SDL_DestroyRenderer(r);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return state == START;
}

void menu_pick_gpu(char** argv) {
#ifdef WIIKIT_PICK_GPU
    if (menu_value("gpu") != "nvidia" || std::getenv("__NV_PRIME_RENDER_OFFLOAD")) return;
    setenv("__NV_PRIME_RENDER_OFFLOAD", "1", 1);           // Wayland and X11 through EGL
    setenv("__GLX_VENDOR_LIBRARY_NAME", "nvidia", 1);      // X11 through GLX
    setenv("__GL_THREADED_OPTIMIZATIONS", "1", 0);         // The Last Story: 10 ms of work a frame, not 22
    for (char** a = argv; *a; ++a)
        if (std::string(*a) == "--menu") *a = const_cast<char*>("--settings");   // asked already
    execv("/proc/self/exe", argv);
    rt_log("menu: cannot start again on the NVIDIA card: going on with the built-in one");
#else
    (void)argv;
#endif
}

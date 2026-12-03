// Every file of an extracted disc, read again through the runtime's image reader and compared.
//   image_test GAME.wbfs PREPARED_DIR EXTRACTED_DIR
#include "disc.h"
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
void rt_log(const char* f, ...) { va_list a; va_start(a, f); vprintf(f, a); puts(""); }
[[noreturn]] void rt_die(const char* f, ...) { va_list a; va_start(a, f); vprintf(f, a); puts(""); exit(1); }
static uint32_t be(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
int main(int, char** v) {
    disc_set_image(v[1]);
    if (!disc_open(v[2])) return 1;
    const uint8_t* f = disc_fst().data();
    uint32_t total = be(f + 8), bad = 0, n = 0;
    const char* names = (const char*)f + total * 12;
    std::vector<std::pair<uint32_t, std::string>> st{{total, ""}};
    std::vector<uint8_t> a(4 << 20), b(4 << 20);
    uint64_t bytes = 0; double secs = 0;
    for (uint32_t i = 1; i < total; ++i) {
        const uint8_t* e = f + i * 12;
        while (i >= st.back().first) st.pop_back();
        std::string name = names + (be(e) & 0xFFFFFF);
        if (e[0]) { st.push_back({be(e + 8), st.back().second + name + "/"}); continue; }
        FILE* x = fopen((std::string(v[3]) + "/files/" + st.back().second + name).c_str(), "rb");
        uint64_t off = (uint64_t)be(e + 4) << 2, left = be(e + 8);
        bool ok = x;
        while (ok && left) {
            size_t k = left < a.size() ? left : a.size();
            auto t = std::chrono::steady_clock::now();
            disc_read(off, a.data(), k);
            secs += std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
            ok = fread(b.data(), 1, k, x) == k && !memcmp(a.data(), b.data(), k);
            off += k; left -= k; bytes += k;
        }
        if (x) fclose(x);
        ++n;
        if (!ok && ++bad < 10) printf("DIFFERENT %s%s\n", st.back().second.c_str(), name.c_str());
    }
    printf("%u files, %.0f MB, %u different, %.0f MB/s\n", n, bytes / 1e6, bad, bytes / 1e6 / secs);
    return bad != 0;
}

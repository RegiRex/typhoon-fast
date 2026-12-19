// Tests for the tour runner with a pretend game: tour/test/run.sh
#include "tour.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

// A game whose areas each hold a few "shaders": entering an area or starting an event adds some.
struct Fake : tour::Game {
    bool up = true;
    int area = 0, alive = 0, kick_out_times = 0;
    size_t shaders = 0;
    std::vector<std::string> calls;
    bool ready() override { return up; }
    int current_area() override { return area; }
    void load_area(int a) override { calls.push_back("load " + std::to_string(a)); area = a; shaders += 10; }
    bool place(const float p[3], float, bool) override {
        calls.push_back("place " + std::to_string((int)p[0]));
        if (kick_out_times > 0) { --kick_out_times; area = 99; }       // a door sends him elsewhere
        shaders += 1;
        return true;
    }
    void keep_alive() override { ++alive; }
    bool start_event(int e) override { calls.push_back("event " + std::to_string(e)); shaders += 5; return e == 7; }
    bool has_event(int e) override { return e == 3 || e == 7 || e == 1500; }
    int scan_limit() override { return 2000; }
};

tour::Options opts(Fake& g, std::vector<std::string>* log) {
    tour::Options o;
    o.area_wait = 2; o.place_wait = 1; o.event_wait = 3; o.scan_wait = 1; o.keep_alive_every = 0.5;
    o.shader_count = [&g] { return g.shaders; };
    if (log) o.log = [log](const std::string& s) { log->push_back(s); };
    return o;
}
void run(tour::Runner& r, double seconds, double step = 1.0 / 60) {
    for (double t = 100; t < 100 + seconds && !r.done(); t += step) r.frame(t);
}

void parse() {
    std::vector<tour::Stop> s;
    std::string err;
    tour::parse_stops_text("# comment\n\n3\n3 1.5 -2 4.25\n3 1 2 3 90\nevent 12\nscan\nscan 10 20\nwait 2.5\n"
                           "bogus\n3 1\nevent\nscan 5\n4 # trailing comment\n", s, &err);
    CHECK(s.size() == 8);
    CHECK(s[0].kind == tour::Stop::Area && s[0].area == 3 && s[0].line == 3);
    CHECK(s[1].kind == tour::Stop::Place && s[1].pos[2] == 4.25f && !s[1].has_yaw);
    CHECK(s[2].has_yaw && s[2].yaw == 90);
    CHECK(s[3].kind == tour::Stop::Event && s[3].event == 12);
    CHECK(s[4].kind == tour::Stop::Scan && s[4].scan_to == -1);
    CHECK(s[5].scan_from == 10 && s[5].scan_to == 20);
    CHECK(s[6].kind == tour::Stop::Wait && s[6].seconds == 2.5);
    CHECK(s[7].kind == tour::Stop::Area && s[7].area == 4);
    int bad = 0;
    for (char c : err) bad += c == '\n';
    CHECK(bad == 4);                                            // bogus, "3 1", "event", "scan 5"
}

void whole_tour() {
    Fake g;
    std::vector<tour::Stop> s;
    tour::parse_stops_text("1\n1 10 0 0\n1 20 0 0\nevent 7\n2\nscan\n", s);
    std::vector<std::string> log;
    tour::Runner r(g, s, opts(g, &log));
    run(r, 60);
    CHECK(r.done());
    std::vector<std::string> want = {"load 1", "place 10", "place 20", "event 7", "load 2"};
    CHECK(g.calls == want);
    CHECK((r.events_found() == std::vector<int>{3, 7, 1500}));
    CHECK(r.results().size() == 6);
    CHECK(r.results()[0].shaders_after - r.results()[0].shaders_before == 10);
    CHECK(r.results()[3].shaders_after - r.results()[3].shaders_before == 5);
    CHECK(r.results()[0].seconds >= 2 && r.results()[0].seconds < 2.1);
    CHECK(g.alive > 10);
    CHECK(!log.empty() && log.back() == "tour: done");
}

void waits_for_start_and_ready() {
    Fake g;
    g.up = false;
    std::vector<tour::Stop> s;
    tour::parse_stops_text("5\n", s);
    tour::Options o = opts(g, nullptr);
    o.start_after = 10;
    tour::Runner r(g, s, o);
    r.frame(0);
    r.frame(11);
    CHECK(g.calls.empty() && !r.started());                     // not ready
    g.up = true;
    r.frame(5);                                                 // too early (time from the first frame)
    CHECK(g.calls.empty());
    r.frame(12);
    CHECK(g.calls.size() == 1 && r.active());
    r.frame(13);
    CHECK(!r.done());                                           // the area's wait
    r.frame(14.5);
    CHECK(r.done() && !r.active());
}

void retries_then_skips() {
    Fake g;
    g.kick_out_times = 1;                                       // the first place sends him to area 99
    std::vector<tour::Stop> s;
    tour::parse_stops_text("1\n1 10 0 0\n1 20 0 0\n", s);
    tour::Runner r(g, s, opts(g, nullptr));
    run(r, 60);
    std::vector<std::string> want = {"load 1", "place 10", "load 1", "place 20"};
    CHECK(g.calls == want);

    Fake h;                                                     // never gets there: skipped after the retries
    h.area = 99;
    struct Stuck : Fake { void load_area(int a) override { calls.push_back("load " + std::to_string(a)); } } st;
    st.area = 99;
    std::vector<tour::Stop> s2;
    tour::parse_stops_text("1 10 0 0\n", s2);
    tour::Options o = opts(st, nullptr);
    o.retries = 2;
    tour::Runner r2(st, s2, o);
    run(r2, 60);
    CHECK(r2.done());
    CHECK(st.calls.size() == 2);
    CHECK(r2.results().size() == 1 && r2.results()[0].skipped);
}

void report_file() {
    Fake g;
    std::vector<tour::Stop> s;
    tour::parse_stops_text("1\nevent 7\n", s);
    tour::Options o = opts(g, nullptr);
    o.report_path = "tour-test-report.tsv";
    tour::Runner r(g, s, o);
    run(r, 60);
    CHECK(tour::count_file_lines(o.report_path) == 3);
    CHECK(tour::count_file_lines("no such file") == 0);
    std::remove(o.report_path.c_str());
}
void background() {
    unsetenv("SDL_VIDEO_DRIVER");
    setenv("SDL_AUDIO_DRIVER", "pipewire", 1);                  // one already chosen stays
    tour::request_background();
    CHECK(std::string(std::getenv("SDL_VIDEO_DRIVER")) == "offscreen");
    CHECK(std::string(std::getenv("SDL_AUDIO_DRIVER")) == "pipewire");
}
}  // namespace

int main() {
    background();
    parse();
    whole_tour();
    waits_for_start_and_ready();
    retries_then_skips();
    report_file();
    std::printf(failures ? "%d failed\n" : "all passed\n", failures);
    return failures != 0;
}

// The shader tour: drives a recompiled game through its areas and scenes with no one
// playing, so the renderer meets (and records) every shader the game uses.
//
// This file and tour.cpp know nothing about any console or game. A game supplies a
// tour::Game (load an area, place the player, keep them alive, start a scene); the
// runtime calls Runner::frame() once per game frame from a hook that runs on the
// game's thread (a controller read, a frame-end function). See README.md.
//
// C++17, standard library only.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace tour {

// One line of a stop file.
//   AREA                 load area AREA (its entrance)
//   AREA X Y Z [YAW]     put the player at X Y Z in AREA (YAW in degrees, optional)
//   event N              start scene / event N in the current area
//   scan [FROM TO]       ask the game which event numbers the current area answers to (logged)
//   wait SECONDS         do nothing for a while (let something play out)
//   # ...                a comment; blank lines are skipped
struct Stop {
    enum Kind { Area, Place, Event, Scan, Wait } kind = Area;
    int area = -1;
    float pos[3] = {0, 0, 0};
    float yaw = 0;
    bool has_yaw = false;
    int event = -1;
    int scan_from = 0, scan_to = -1;     // scan_to -1: the game's scan_limit()
    double seconds = 0;                  // wait
    int line = 0;                        // in the stop file, for the log and the report
    std::string text;                    // the line as written
};

// Reads a stop file. False if it cannot be opened; bad lines are reported through
// `error` (one message per line) and skipped.
bool parse_stops(const std::string& path, std::vector<Stop>& out, std::string* error = nullptr);
bool parse_stops_text(const std::string& text, std::vector<Stop>& out, std::string* error = nullptr);

// What a game must answer. Every call comes from Runner::frame(), on the game's
// thread. Only ready(), current_area() and load_area() are needed for an
// area-by-area tour; the rest default to "not supported".
struct Game {
    virtual ~Game() = default;
    // The game can take commands now (loaded, a player exists, not in a loading screen).
    virtual bool ready() = 0;
    // The area the player is in, in the numbering the stop file uses; -1 if unknown.
    virtual int current_area() = 0;
    virtual void load_area(int area) = 0;
    // Put the player at a position in the current area. False: not supported.
    virtual bool place(const float pos[3], float yaw_degrees, bool has_yaw) { (void)pos; (void)yaw_degrees; (void)has_yaw; return false; }
    // Refill health or the like. Called every Options::keep_alive_every seconds during the tour.
    virtual void keep_alive() {}
    // Start a scene or event. False: not supported, or the area has no such event.
    virtual bool start_event(int event) { (void)event; return false; }
    // Whether the current area knows this event number (for `scan`). Called many times a frame.
    virtual bool has_event(int event) { (void)event; return false; }
    virtual int scan_limit() { return 32768; }
};

struct Options {
    double start_after = 0;         // seconds after the first frame() before the first stop
    double area_wait = 18;          // after loading an area
    double place_wait = 3;          // after placing the player
    double event_wait = 25;         // after starting an event
    double scan_wait = 3;           // after a scan
    double keep_alive_every = 0.5;  // 0: never
    int retries = 3;                // a Place stop in the wrong area: reload the area this many times
    int scan_per_frame = 400;       // event numbers asked per frame during a scan
    // Shaders known so far (lines of the shader list, say). Optional: without it the
    // report has no shader counts.
    std::function<size_t()> shader_count;
    std::function<void(const std::string&)> log;   // optional
    std::string report_path;                        // optional: a TSV written as the tour goes
};

class Runner {
public:
    Runner(Game& game, std::vector<Stop> stops, Options options);
    // Once per game frame. `now` is seconds on any steady clock.
    void frame(double now);
    bool started() const { return started_; }
    bool done() const { return at_ >= stops_.size() && !in_stop_ && !scanning_; }
    // True from the first stop until done: a game can press buttons meanwhile
    // (close maps, skip messages) in its own input hook.
    bool active() const { return started_ && !done(); }
    size_t at() const { return at_; }
    size_t count() const { return stops_.size(); }
    const std::vector<int>& events_found() const { return found_; }   // by the last scan

    // What each stop added: for the report, and to prune stops that add nothing.
    struct Result { size_t stop; size_t shaders_before = 0, shaders_after = 0; double seconds = 0; bool skipped = false; };
    const std::vector<Result>& results() const { return results_; }

private:
    void say(const std::string& s);
    void begin_stop(double now);
    void end_stop(double now, bool skipped);
    void write_report();

    Game& game_;
    std::vector<Stop> stops_;
    Options opt_;
    size_t at_ = 0;
    bool first_ = true, started_ = false, in_stop_ = false;
    double t0_ = 0, next_ = 0, next_alive_ = 0, stop_t0_ = 0;
    int retries_left_ = 0;
    int scan_id_ = 0, scan_end_ = 0;
    bool scanning_ = false;
    std::vector<int> found_;
    std::vector<Result> results_;
    size_t shaders_at_stop_ = 0;
};

// Asks for no window and no sound: sets SDL_VIDEO_DRIVER=offscreen and SDL_AUDIO_DRIVER=dummy
// unless they are already set. Call it before the program starts SDL (a static initializer
// does: see README.md). The game still renders, offscreen on the real GPU, so its shaders are
// still generated and recorded; nothing appears on screen and nothing takes input from the
// person at the computer. A runtime that does not use SDL needs its own equivalent.
void request_background();

// Lines in a file (the shader list, for Options::shader_count); 0 if it is not there.
size_t count_file_lines(const std::string& path);

}  // namespace tour

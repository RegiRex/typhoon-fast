// The shader tour's runner: see tour.h and README.md.
#include "tour.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <utility>

namespace tour {

namespace {
std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}
std::string fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
std::string fmt(const char* f, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, f);
    std::vsnprintf(buf, sizeof buf, f, ap);
    va_end(ap);
    return buf;
}
}  // namespace

bool parse_stops_text(const std::string& text, std::vector<Stop>& out, std::string* error) {
    std::istringstream in(text);
    std::string raw;
    int n = 0;
    auto bad = [&](const std::string& why) {
        if (error) *error += fmt("stop file line %d: %s: \"%s\"\n", n, why.c_str(), trim(raw).c_str());
    };
    while (std::getline(in, raw)) {
        ++n;
        std::string line = trim(raw);
        if (line.empty() || line[0] == '#') continue;
        Stop s;
        s.line = n;
        s.text = line;
        std::istringstream w(line);
        std::string word;
        w >> word;
        if (word == "event") {
            s.kind = Stop::Event;
            if (!(w >> s.event) || s.event < 0) { bad("event needs a number"); continue; }
        } else if (word == "scan") {
            s.kind = Stop::Scan;
            if (w >> s.scan_from) {
                if (!(w >> s.scan_to) || s.scan_to < s.scan_from || s.scan_from < 0) { bad("scan takes FROM TO"); continue; }
            } else s.scan_from = 0;
        } else if (word == "wait") {
            s.kind = Stop::Wait;
            if (!(w >> s.seconds) || s.seconds < 0) { bad("wait needs seconds"); continue; }
        } else {
            char* end = nullptr;
            long a = std::strtol(word.c_str(), &end, 10);
            if (!end || *end || a < 0) { bad("not a stop"); continue; }
            s.area = (int)a;
            float v[4];
            int k = 0;
            while (k < 4 && (w >> v[k])) ++k;
            if (k == 0) s.kind = Stop::Area;
            else if (k >= 3) {
                s.kind = Stop::Place;
                std::memcpy(s.pos, v, sizeof s.pos);
                if (k == 4) { s.yaw = v[3]; s.has_yaw = true; }
            } else { bad("a place needs X Y Z"); continue; }
        }
        std::string rest;
        if (w >> rest && rest[0] != '#') { bad("extra words"); continue; }
        out.push_back(s);
    }
    return true;
}

bool parse_stops(const std::string& path, std::vector<Stop>& out, std::string* error) {
    std::ifstream f(path);
    if (!f) {
        if (error) *error += "cannot open " + path + "\n";
        return false;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    return parse_stops_text(ss.str(), out, error);
}

void request_background() {
    for (auto [name, value] : {std::pair<const char*, const char*>{"SDL_VIDEO_DRIVER", "offscreen"}, {"SDL_AUDIO_DRIVER", "dummy"}}) {
        if (std::getenv(name)) continue;
#ifdef _WIN32
        _putenv_s(name, value);
#else
        setenv(name, value, 0);
#endif
    }
}

size_t count_file_lines(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return 0;
    size_t n = 0;
    char buf[65536];
    for (size_t k; (k = std::fread(buf, 1, sizeof buf, f)) > 0;)
        for (size_t i = 0; i < k; ++i) n += buf[i] == '\n';
    std::fclose(f);
    return n;
}

Runner::Runner(Game& game, std::vector<Stop> stops, Options options)
    : game_(game), stops_(std::move(stops)), opt_(std::move(options)), retries_left_(opt_.retries) {}

void Runner::say(const std::string& s) {
    if (opt_.log) opt_.log("tour: " + s);
}

void Runner::begin_stop(double now) {
    Result r;
    r.stop = at_;
    r.shaders_before = opt_.shader_count ? opt_.shader_count() : 0;
    results_.push_back(r);
    stop_t0_ = now;
    in_stop_ = true;
}

void Runner::end_stop(double now, bool skipped) {
    if (!in_stop_ || results_.empty()) return;
    Result& r = results_.back();
    r.shaders_after = opt_.shader_count ? opt_.shader_count() : 0;
    r.seconds = now - stop_t0_;
    r.skipped = skipped;
    in_stop_ = false;
    if (opt_.shader_count)
        say(fmt("stop %zu (line %d) added %zu shaders", r.stop + 1, stops_[r.stop].line, r.shaders_after - r.shaders_before));
    write_report();
}

void Runner::write_report() {
    if (opt_.report_path.empty()) return;
    std::ofstream f(opt_.report_path, std::ios::trunc);
    if (!f) return;
    f << "stop\tline\twhat\tnew_shaders\tseconds\tskipped\n";
    for (const Result& r : results_) {
        const Stop& s = stops_[r.stop];
        f << r.stop + 1 << '\t' << s.line << '\t' << s.text << '\t'
          << (opt_.shader_count ? std::to_string(r.shaders_after - r.shaders_before) : std::string("-")) << '\t'
          << fmt("%.1f", r.seconds) << '\t' << (r.skipped ? "yes" : "no") << '\n';
    }
}

void Runner::frame(double now) {
    if (first_) {
        first_ = false;
        t0_ = now;
        next_ = now + opt_.start_after;
        if (stops_.empty()) say("no stops");
    }
    if (done() || now < t0_ + opt_.start_after || !game_.ready()) return;
    if (!started_) {
        started_ = true;
        say(fmt("starting: %zu stops", stops_.size()));
    }
    if (opt_.keep_alive_every > 0 && now >= next_alive_) {
        game_.keep_alive();
        next_alive_ = now + opt_.keep_alive_every;
    }
    if (scanning_) {                                   // a few hundred numbers a frame
        for (int k = 0; k < opt_.scan_per_frame && scan_id_ < scan_end_; ++k, ++scan_id_)
            if (game_.has_event(scan_id_)) {
                found_.push_back(scan_id_);
                say(fmt("area %d answers event %d", game_.current_area(), scan_id_));
            }
        if (scan_id_ < scan_end_) return;
        scanning_ = false;
        say(fmt("scan done: %zu events", found_.size()));
        next_ = now + opt_.scan_wait;
        return;
    }
    if (now < next_) return;
    end_stop(now, false);
    if (at_ >= stops_.size()) {
        say("done");
        return;
    }
    const Stop& s = stops_[at_];
    const int here = game_.current_area();
    if (s.kind == Stop::Place && here >= 0 && here != s.area) {   // left the area (or never got there)
        if (retries_left_-- > 0) {
            say(fmt("back to area %d (in %d)", s.area, here));
            game_.load_area(s.area);
            next_ = now + opt_.area_wait;
            return;
        }
        say(fmt("skipping line %d: still in area %d", s.line, here));
        begin_stop(now);
        end_stop(now, true);
        ++at_;
        retries_left_ = opt_.retries;
        if (at_ >= stops_.size()) say("done");
        return;
    }
    say(fmt("%zu of %zu: %s (area %d)", at_ + 1, stops_.size(), s.text.c_str(), here));
    begin_stop(now);
    switch (s.kind) {
    case Stop::Area:
        game_.load_area(s.area);
        next_ = now + opt_.area_wait;
        break;
    case Stop::Place:
        if (!game_.place(s.pos, s.yaw, s.has_yaw)) say("this game cannot place the player");
        next_ = now + opt_.place_wait;
        break;
    case Stop::Event:
        if (!game_.start_event(s.event)) say(fmt("event %d did not start", s.event));
        next_ = now + opt_.event_wait;
        break;
    case Stop::Scan:
        scanning_ = true;
        found_.clear();
        scan_id_ = s.scan_from;
        scan_end_ = s.scan_to >= 0 ? s.scan_to + 1 : game_.scan_limit();
        next_ = now;
        break;
    case Stop::Wait:
        next_ = now + s.seconds;
        break;
    }
    ++at_;
    retries_left_ = opt_.retries;
}

}  // namespace tour

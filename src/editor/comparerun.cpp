// Versions of a project built and tested in trees of their own (comparerun.hpp).
#include "comparerun.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <system_error>
#include <utility>

#include "cxxtext.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "tests.hpp"
#include "threads.hpp"
#include "trust.hpp"

namespace blit {

namespace {

constexpr u64 kLogMost = 32u << 20;     // of a step's output, from its start ...
constexpr size_t kLogEnd = 256u << 10;  // ... and its end, where there is more
constexpr size_t kLast = 12;            // lines of it kept with how it went
constexpr size_t kLastLong = 400;       // (each at most so long)
constexpr size_t kFailedMost = 2000;    // failed tests kept by name
constexpr u64 kReportMost = 64u << 20;

std::string count(size_t n, const std::string& one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); }

// A step's output, as it comes, in a file that stays a readable size.
class Log {
public:
    explicit Log(const std::string& path) : file_(std::fopen(path.c_str(), "wb")) {}
    ~Log() {
        if (!file_) return;
        if (left_ > end_.size()) std::fprintf(file_, "[%llu bytes left out here]\n", static_cast<unsigned long long>(left_ - end_.size()));
        std::fwrite(end_.data(), 1, end_.size(), file_);
        std::fclose(file_);
    }
    Log(const Log&) = delete;
    Log& operator=(const Log&) = delete;
    void line(std::string_view l) {
        if (!str_trim(l).empty()) last_.emplace_back(l.substr(0, kLastLong));
        if (last_.size() > kLast) last_.erase(last_.begin());
        if (!file_) return;
        if (had_ + l.size() < kLogMost && !left_) {
            std::fwrite(l.data(), 1, l.size(), file_), std::fputc('\n', file_);
            had_ += l.size() + 1;
            return;
        }
        left_ += l.size() + 1;
        end_.append(l) += '\n';
        if (end_.size() > 2 * kLogEnd) end_.erase(0, end_.size() - kLogEnd);
    }
    bool open() const { return file_ != nullptr; }
    std::vector<std::string> last() { return std::move(last_); }

private:
    std::FILE* file_;
    u64 had_ = 0, left_ = 0;
    std::string end_;
    std::vector<std::string> last_;
};

std::string filled(std::string text, std::string_view what, const std::string& with) {
    for (size_t at = 0; (at = text.find(what, at)) != std::string::npos; at += with.size()) text.replace(at, what.size(), with);
    return text;
}

constexpr const char* kEnds[] = {"going", "not made", "not built", "not tested", "tests failed", "too long", "stopped", "well"};

const char* end_word(SideEnd e) { return kEnds[static_cast<size_t>(e)]; }
SideEnd end_read(std::string_view w) {
    for (size_t i = 0; i < std::size(kEnds); ++i)
        if (w == kEnds[i]) return static_cast<SideEnd>(i);
    return SideEnd::kGoing;
}

const StepRun* tests_of(const SideRun& s) {
    for (const StepRun& r : s.steps)
        if (r.test && r.state == StepRun::kDone && r.counted) return &r;
    return nullptr;
}

std::string took(double seconds) {
    char b[32];
    if (seconds < 60) std::snprintf(b, sizeof b, "%.1f s", seconds);
    else std::snprintf(b, sizeof b, "%d:%02d", static_cast<int>(seconds) / 60, static_cast<int>(seconds) % 60);
    return b;
}

// How a tests' step that ended by itself went.
SideEnd tests_end(const SideStep& step, const std::string& report, StepRun* r, std::string* why) {
    std::vector<TestOutcome> all;
    std::string xml;
    const bool asked = step.command.contains("{junit}"), wrote = asked && fs_read(report, &xml, kReportMost);
    if (wrote) all = parse_junit(xml);
    r->counted = wrote;
    for (const TestOutcome& o : all) {
        if (o.result == TestCase::kFailed && r->failed.size() < kFailedMost) r->failed.push_back(o.classname.empty() || o.classname == o.name ? o.name : o.classname + "." + o.name);
        r->passed += o.result == TestCase::kPassed, r->skipped += o.result == TestCase::kSkipped;
    }
    switch (test_run_end(r->code, asked, wrote ? &all : nullptr)) {
        case TestRunEnd::kPassed: return SideEnd::kWell;
        case TestRunEnd::kFailed: return SideEnd::kTestsFailed;
        case TestRunEnd::kNone: *why = r->skipped ? "every test was skipped" : "no test ran"; break;
        case TestRunEnd::kBroken:
            *why = asked && !wrote ? "the command wrote no report" : wrote && r->skipped ? "no test failed, but " + count(r->skipped, "test") + " could not be run" : "the command could not run the tests";
            *why += " (exit status " + std::to_string(r->code) + ")";
            break;
    }
    return SideEnd::kNotTested;
}

}  // namespace

std::vector<std::string> sides_env(const std::vector<std::string>& env, const std::string& top, const std::string& tree) {
    std::vector<std::string> out;
    for (const std::string& e : env) {
        const size_t eq = e.find('=');
        if (eq == std::string::npos) continue;
        std::string value;
        bool first = true;
        for (const std::string_view part : str_split(std::string_view(e).substr(eq + 1), ':')) {
            std::string p(part);
            if (p == top || p.starts_with(top + "/"))
                if (std::error_code ec; std::filesystem::exists(tree + p.substr(top.size()), ec)) p = tree + p.substr(top.size());
            if (!std::exchange(first, false)) value += ':';
            value += p;
        }
        out.push_back(e.substr(0, eq + 1) + value);
    }
    return out;
}

SidesState sides_run(Disposable& run, const SidesAsk& ask, const std::stop_token& stop, const std::function<void(const SidesState&)>& tell) {
    SidesState s;
    for (const TreeInput& t : ask.sides) {
        SideRun side;
        side.name = t.name;
        for (const SideStep& c : ask.steps) side.steps.emplace_back().test = c.test;
        s.sides.push_back(std::move(side));
    }
    // (A record that cannot be written stops nothing that runs already: the
    // folders are in it from before they were made.)
    std::string unsaid;
    const auto say = [&](const std::string& doing) {
        s.doing = doing;
        (void)run.keep(sides_json(ask, s), &unsaid);
        if (tell) tell(s);
    };
    const auto over = [&] {
        s.over = true, s.stopped = stop.stop_requested();
        for (SideRun& side : s.sides)
            if (side.end == SideEnd::kGoing) side.end = SideEnd::kStopped;
        say({});
        return s;
    };
    const std::string& top = run.record().top;
    if (folder_held_back(top)) {
        s.why = top + " is not trusted, so nothing of it is built or run (\"Trust this folder\")";
        return over();
    }
    say("getting ready");
    if (!run.can_confine(ask.blit, stop, &s.why) || !run.pin(ask.sides, stop, &s.why)) return over();
    // All of the trees first: the checkout may be worked in from then on.
    for (SideRun& side : s.sides) {
        say("copying the sources of " + side.name);
        if (stop.stop_requested()) return over();
        if (!run.set_up(side.name, stop, &side.why)) {
            if (stop.stop_requested()) return over();
            side.end = SideEnd::kNotMade;
        }
    }
    const u32 jobs = ask.jobs ? ask.jobs : std::max(1u, cores() / 2);
    for (SideRun& side : s.sides) {
        if (side.end != SideEnd::kGoing) continue;
        const std::string at = run.record().path(side.name), out = at + "-out";
        for (size_t i = 0; i < ask.steps.size() && side.end == SideEnd::kGoing; ++i) {
            const SideStep& step = ask.steps[i];
            StepRun& r = side.steps[i];
            say((step.test ? "testing " : "building ") + side.name);
            if (stop.stop_requested()) return over();
            const std::string report = out + "/" + std::to_string(i + 1) + "-junit.xml";
            r.log = out + "/" + std::to_string(i + 1) + (step.test ? "-test.log" : "-build.log");
            std::string line = filled(step.command, "{build}", sh_word(at + "-build"));
            line = filled(filled(std::move(line), "{junit}", sh_word(report)), "{jobs}", std::to_string(jobs));
            Disposable::Program how;
            how.dir = ask.dir, how.outside = ask.outside, how.blit = ask.blit;
            how.timeout_ms = static_cast<u32>(std::min<u64>(u64{step.seconds} * 1000, ~u32{0}));
            how.env = sides_env(ask.env, top, at);
            for (const char* v : {"CMAKE_BUILD_PARALLEL_LEVEL", "CTEST_PARALLEL_LEVEL", "CARGO_BUILD_JOBS"}) how.env.push_back(std::string(v) + "=" + std::to_string(jobs));
            how.env.push_back("MAKEFLAGS=-j" + std::to_string(jobs));
            EngineSpec spec;
            // (Trust asked again: it may have been taken back.)
            if (!run.program(side.name, line, how, &spec, &side.why)) {
                side.end = step.test ? SideEnd::kNotTested : SideEnd::kNotBuilt;
                break;
            }
            r.state = StepRun::kRunning;
            if (tell) tell(s);
            auto log = std::make_unique<Log>(r.log);
            const u64 began = now_ns();
            const EngineSaid said = engine_say(std::move(spec), stop, {.most = 0, .together = true, .heard = [&](std::string_view l, Engine::Stream) { log->line(l); }});
            r.seconds = static_cast<double>(now_ns() - began) / 1e9;
            r.state = StepRun::kDone, r.code = said.exit.code;
            std::vector<std::string> last = log->last();
            log.reset();
            if (stop.stop_requested()) side.end = SideEnd::kStopped;
            else if (said.exit.timed_out) side.end = SideEnd::kTooLong;
            else if (!said.exit.started) side.end = step.test ? SideEnd::kNotTested : SideEnd::kNotBuilt, side.why = said.why();
            else if (step.test) side.end = tests_end(step, report, &r, &side.why);
            else side.end = r.code == 0 ? SideEnd::kWell : SideEnd::kNotBuilt;
            if (side.end != SideEnd::kWell && r.failed.empty()) r.last = std::move(last);  // (tests known by name say enough)
            if (side.end == SideEnd::kWell && i + 1 < ask.steps.size()) side.end = SideEnd::kGoing;
        }
        if (stop.stop_requested()) return over();
        if (side.end == SideEnd::kGoing) side.end = SideEnd::kWell;  // (nothing to run: its tree is made)
    }
    return over();
}

std::string sides_json(const SidesAsk& ask, const SidesState& s) {
    json::Writer w;
    w.begin_object().member("kind", "compare").member("dir", ask.dir).member("jobs", ask.jobs).member("outside", ask.outside);
    w.key("steps").begin_array();
    for (const SideStep& c : ask.steps) w.begin_object().member("test", c.test).member("command", c.command).member("seconds", c.seconds).end_object();
    w.end_array().member("doing", s.doing).member("why", s.why).member("over", s.over).member("stopped", s.stopped);
    w.key("sides").begin_array();
    for (const SideRun& side : s.sides) {
        w.begin_object().member("name", side.name).member("end", end_word(side.end)).member("why", side.why).key("steps").begin_array();
        for (const StepRun& r : side.steps) {
            w.begin_object().member("test", r.test).member("state", static_cast<int>(r.state)).member("code", r.code).member("seconds", r.seconds).member("counted", r.counted);
            w.member("passed", r.passed).member("skipped", r.skipped).member("log", r.log).key("failed").begin_array();
            for (const std::string& f : r.failed) w.value(f);
            w.end_array().key("last").begin_array();
            for (const std::string& l : r.last) w.value(l);
            w.end_array().end_object();
        }
        w.end_array().end_object();
    }
    w.end_array().end_object();
    return std::move(w.out);
}

bool sides_read(const DisposableRecord& r, SidesAsk* ask, SidesState* s) {
    *ask = {}, *s = {};
    json::Doc d;
    if (r.facts.empty() || !d.parse(r.facts)) return false;
    const json::Value v = d.root();
    if (v["kind"].str() != "compare") return false;
    const auto whole = [](json::Value n) { return static_cast<u32>(std::clamp<i64>(n.integer(), 0, ~u32{0})); };
    ask->dir = v["dir"].str(), ask->jobs = whole(v["jobs"]), ask->outside = v["outside"].boolean();
    for (const json::Value c : v["steps"]) ask->steps.push_back({c["test"].boolean(), std::string(c["command"].str()), whole(c["seconds"])});
    s->doing = v["doing"].str(), s->why = v["why"].str(), s->over = v["over"].boolean(), s->stopped = v["stopped"].boolean();
    for (const json::Value o : v["sides"]) {
        SideRun side;
        side.name = o["name"].str(), side.end = end_read(o["end"].str()), side.why = o["why"].str();
        for (const json::Value t : o["steps"]) {
            StepRun step;
            step.test = t["test"].boolean(), step.state = static_cast<StepRun::State>(std::min(whole(t["state"]), 2u)), step.code = static_cast<int>(t["code"].integer());
            step.seconds = t["seconds"].number(), step.counted = t["counted"].boolean(), step.passed = whole(t["passed"]), step.skipped = whole(t["skipped"]);
            step.log = t["log"].str();
            for (const json::Value f : t["failed"]) step.failed.emplace_back(f.str());
            for (const json::Value l : t["last"]) step.last.emplace_back(l.str());
            side.steps.push_back(std::move(step));
        }
        s->sides.push_back(std::move(side));
    }
    for (const DisposableTree& t : r.trees) ask->sides.push_back({.name = t.name, .rev = t.asked, .changed = t.changed});
    // Nobody has it, and it does not say that it ended: blit did, in the middle of it.
    if (!s->over && !r.running) {
        s->over = s->stopped = true;
        for (SideRun& side : s->sides)
            if (side.end == SideEnd::kGoing) side.end = SideEnd::kStopped;
    }
    return true;
}

std::string side_words(const SideRun& s) {
    const StepRun* const t = tests_of(s);
    const size_t ran = t ? t->passed + t->failed.size() : 0;
    switch (s.end) {
        case SideEnd::kGoing: return "not done yet";
        case SideEnd::kNotMade: return "could not be copied: " + s.why;
        case SideEnd::kNotBuilt: return "does not build";
        case SideEnd::kNotTested: return "could not be tested: " + s.why;
        case SideEnd::kTestsFailed: return t ? std::to_string(t->failed.size()) + " of " + count(ran, "test") + " failed" : "its tests failed";
        case SideEnd::kTooLong: return "took too long";
        case SideEnd::kStopped: return "stopped";
        case SideEnd::kWell: break;
    }
    if (std::ranges::none_of(s.steps, &StepRun::test)) return s.steps.empty() ? "copied" : "builds";
    return t ? count(t->passed, "test") + " passed" + (t->skipped ? ", " + std::to_string(t->skipped) + " skipped" : "") : "its tests passed";
}

std::string sides_sum(const SidesState& s) {
    if (!s.why.empty()) return s.why;
    std::string out;
    for (const SideRun& side : s.sides) out += (out.empty() ? "" : "; ") + side.name + ": " + side_words(side);
    return out;
}

std::vector<std::string> sides_new_failures(const SidesState& s) {
    std::vector<std::string> out;
    if (s.sides.size() < 2) return out;
    const StepRun *const was = tests_of(s.sides.front()), *const now = tests_of(s.sides.back());
    if (!was || !now) return out;
    for (const std::string& f : now->failed)
        if (std::ranges::find(was->failed, f) == was->failed.end()) out.push_back(f);
    return out;
}

SidesCommands sides_commands(const std::string& root) {
    const auto there = [&](const char* name) { return fs_kind(root + "/" + name) == 1; };
    if (there("CMakeLists.txt")) {
        // As the newest build folder of the project was configured.
        std::string options, best;
        i64 newest = 0;
        for (const FsEntry& e : fs_list(root))
            if (const std::string cache = root + "/" + e.name + "/CMakeCache.txt"; fs_kind(cache) == 1)
                if (const i64 at = file_stamp(cache); at > newest) newest = at, best = cache;
        if (std::string text; !best.empty() && fs_read(best, &text, 16u << 20)) {
            for (const CacheEntry& e : read_cmake_cache(text)) {
                std::string value = e.value;
                if (value.starts_with(root + "/")) value = value.substr(root.size() + 1);  // (the tree's own)
                if (value.empty()) continue;
                if (e.name == "CMAKE_GENERATOR") options = " -G " + sh_word(value) + options;
                for (const char* n : {"CMAKE_BUILD_TYPE", "CMAKE_C_COMPILER", "CMAKE_CXX_COMPILER", "CMAKE_TOOLCHAIN_FILE", "CMAKE_PREFIX_PATH"})
                    if (e.name == n) options += " " + sh_word("-D" + e.name + "=" + value, "=");
            }
        }
        return {"cmake -S . -B {build}" + options + " && cmake --build {build} --parallel {jobs}", "ctest --test-dir {build} --output-on-failure --output-junit {junit} -j {jobs}"};
    }
    // (Each builds its tests in the first, so that one that does not compile is no failed test.)
    if (there("Cargo.toml")) return {"cargo test --no-run --target-dir {build}", "cargo test --target-dir {build}"};
    if (there("go.mod")) return {"go build ./... && go test -run '^$' ./...", "go test ./..."};
    if (there("meson.build")) return {"meson setup {build} && meson compile -C {build} -j {jobs}", "meson test -C {build}"};
    for (const char* name : {"GNUmakefile", "Makefile", "makefile"}) {
        std::string text;
        if (!there(name) || !fs_read(root + "/" + name, &text)) continue;
        text.insert(0, "\n");
        return {"make -j {jobs}", text.contains("\ntest:") ? "make test" : text.contains("\ncheck:") ? "make check" : ""};
    }
    for (const char* name : {"pytest.ini", "pyproject.toml", "setup.py"})
        if (there(name)) return {"", "python3 -m pytest -q --junitxml {junit}"};
    return {};
}

SidesPage sides_page(const DisposableRecord& r, const SidesAsk& ask, const SidesState& s) {
    SidesPage p;
    enum : u8 { kPlain, kGood, kBad, kAccent, kQuiet };
    const auto put = [&](std::string_view text, u8 style = kPlain) {
        if (text.empty()) return;
        if (p.style.empty() || p.style.back() != style) p.off.push_back(static_cast<u32>(p.text.size())), p.style.push_back(style);
        p.text += text;
    };
    const auto end = [&](const std::string& log = {}) { p.text += '\n', p.logs.push_back(log); };
    const auto plain = [&](const std::string& text, u8 style = kPlain) { put(text, style), end(); };
    plain(r.what, kAccent);
    if (!s.over) plain("Now " + s.doing + "\xE2\x80\xA6");
    else plain(sides_sum(s), !s.why.empty() || std::ranges::any_of(s.sides, [](const SideRun& o) { return o.end != SideEnd::kWell; }) ? kBad : kGood);
    if (const std::vector<std::string> fresh = sides_new_failures(s); s.over && !fresh.empty()) {
        std::string names;
        for (size_t i = 0; i < fresh.size() && i < 20; ++i) names += (i ? ", " : "") + fresh[i];
        plain("Fails in " + s.sides.back().name + " and not in " + s.sides.front().name + ": " + names + (fresh.size() > 20 ? " and " + std::to_string(fresh.size() - 20) + " more" : ""), kBad);
    }
    end();
    for (const SideRun& side : s.sides) {
        const DisposableTree* const t = r.tree(side.name);
        put(side.name, kAccent);
        if (t) {
            put("  " + (t->working() ? "the files as they were, on " : t->commit.starts_with(t->asked) || t->asked.starts_with(t->commit) ? std::string() : t->asked + " at ") + t->commit.substr(0, 10), kQuiet);
            if (t->working() && t->ready()) put(t->files ? ", " + count(t->files, "file") + " changed or new" : ", nothing changed", kQuiet);
            if (!t->changed.empty()) put(", " + t->changed, kQuiet);
        }
        end();
        if (t && !t->left.empty()) {
            std::string names;
            for (size_t i = 0; i < t->left.size() && i < 5; ++i) names += (i ? ", " : "") + t->left[i];
            plain("  not copied: " + names + (t->left.size() > 5 ? " and " + std::to_string(t->left.size() - 5) + " more" : ""), kBad);
        }
        if (side.end == SideEnd::kNotMade) plain("  not copied: " + side.why, kBad);
        for (size_t i = 0; i < side.steps.size() && i < ask.steps.size(); ++i) {
            const StepRun& o = side.steps[i];
            const bool last = o.state == StepRun::kDone && !o.last.empty();  // (where it ended)
            put(o.test ? "  test   " : "  build  ");
            if (o.state == StepRun::kWaiting) {
                plain(s.over ? "not run" : "waiting", kQuiet);
                if (s.over && !side.why.empty() && side.end != SideEnd::kNotMade && side.end != SideEnd::kNotTested) plain("    " + side.why, kBad);
                continue;
            }
            if (o.state == StepRun::kRunning) put(s.over ? "cut short" : "running", kQuiet);
            else if (last && side.end == SideEnd::kTooLong) put("stopped: over its " + count(ask.steps[i].seconds, "second"), kBad);
            else if (side.end == SideEnd::kStopped && o.code != 0) put("stopped", kBad);
            else if (o.test && side.end == SideEnd::kNotTested) put("could not be run: " + side.why, kBad);
            else if (o.test && o.counted) put(side_words(side), o.failed.empty() ? kGood : kBad);
            else put(o.code == 0 ? "ok" : "failed, exit status " + std::to_string(o.code), o.code == 0 ? kGood : kBad);
            if (o.state == StepRun::kDone) put("  " + took(o.seconds), kQuiet);
            put("  " + ask.steps[i].command, kQuiet), end(o.log);
            for (const std::string& f : o.failed) put("    " + f, kBad), end(o.log);
            for (const std::string& l : o.last) put("    " + filled(l, r.folder + "/", {}), kQuiet), end(o.log);  // (candidate/main.c: where it is, without where the copies are)
        }
        end();
    }
    plain(!s.over ? "Enter opens an output \xC2\xB7 x stops it" : "Enter opens an output \xC2\xB7 r runs it again \xC2\xB7 d takes its copies away", kQuiet);
    put((ask.outside ? "Let reach the network and boards. Its copies: " : "Kept from the network and from boards. Its copies: ") + r.folder, kQuiet);
    return p;
}

}  // namespace blit

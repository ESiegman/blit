// A recorded run held against its specification: which steps file and which
// run, from what is in front; the run read, and the checker asked about it
// until the first thing that does not fit is found (SpecFollower), on the
// specification's thread. And from a step to where it was recorded.
#include <algorithm>
#include <filesystem>
#include <map>
#include <mutex>
#include <shared_mutex>
#include <stop_token>
#include <utility>

#include "appspec.hpp"
#include "appspecrun.hpp"
#include "doc.hpp"
#include "engine.hpp"
#include "finder.hpp"
#include "finishedruns.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "specrun.hpp"
#include "strutil.hpp"
#include "syntax.hpp"
#include "timebus.hpp"
#include "traceindex.hpp"
#include "tracereaders.hpp"
#include "wave.hpp"
#include "wavedump.hpp"
#include "wavetabs.hpp"

namespace blit {

namespace {

constexpr u64 kMostLog = u64{2} << 30;
constexpr size_t kMostFiles = 200;  // the steps files looked through
constexpr size_t kMostRuns = 20;    // of one recording: its last ones
constexpr size_t kEventsBefore = 6; // on show before the one gone to, as a dump opens

std::string leaf(std::string_view path) { return std::string(path_base(path)); }
std::string whole(const std::string& path) { return path.empty() || is_remote(path) ? path : full_path(path); }

// A file named in another, from that one's folder, with no ".." in it (as a document's path is).
std::string beside(const std::string& file, const std::string& name) {
    if (name.empty()) return name;
    std::string host, there;
    const std::string path = name.starts_with('/') || name.starts_with('~') ? name : whole(parent_of(file)) + "/" + name;
    if (!split_remote(path, &host, &there)) there = path;
    there = std::filesystem::path(there).lexically_normal().string();
    return host.empty() ? there : remote_path(host, there);
}

// The endings of what is a run and nothing else, and of a text that may be one.
bool is_log(std::string_view path) {
    return std::ranges::any_of(std::initializer_list<std::string_view>{".log", ".jsonl", ".ndjson"}, [&](std::string_view e) { return path.ends_with(e); });
}

// A recording read as events. False, and why; what is wrong with the rules
// for it (a signal the dump has not) in `wrong`.
bool read_run(const std::string& path, const SpecSteps& steps, const char* language, std::stop_token stop, SpecRecorded* out, std::vector<BuildProblem>* wrong, std::string* why) {
    out->file = path;
    if (WaveTabs::is_wave_path(path)) {
        const std::shared_ptr<const Wave> w = wave_dump_read(path, stop, why);
        if (!w) return false;
        const std::shared_lock lock(w->mu);
        return spec_run_wave(steps, language, *w, out, wrong);
    }
    const bool folder = fs_kind(path) == 2;
    if (!is_log(path)) {
        TraceIndex ix;
        TraceAbout about;
        if (read_trace_file(path, stop, &ix, &about, why)) return why->clear(), spec_run_trace(steps, language, ix, about.wall_clock, out);
        if (folder || is_trace_path(path)) return false;
        why->clear();  // (no trace: a log, whatever it is called)
    }
    std::string text;
    if (!fs_read_whole(path, &text, why, kMostLog, stop)) return false;
    if (std::string_view(text).substr(0, 4096).contains('\0')) return *why = leaf(path) + " is no log, no trace and no waveform dump that blit reads", false;
    return spec_run_log(steps, language, text, out);
}

}  // namespace

struct SpecRunFeature::Steps {
    std::string path, spec, run;  // (as blit names them; run "": it names none)
    std::string text;
};

struct SpecRunFeature::Asked {
    Steps steps;
    std::string run, language, host;
    SpecSteps read;
    SpecAsk ask;  // (its paths as the specification's machine has them)
    const SpecChecker* checker = nullptr;
    u64 tab = 0;
};

struct SpecRunFeature::Data {
    std::shared_ptr<bool> here = std::make_shared<bool>(true);  // (gone with the feature)
    // A dump or a trace gone to, until its tab has been read.
    std::string go;
    bool span = false;
    u64 at = 0, until = 0;
    u64 from = 0, to = 0;  // the stretch a dump is opened at (0, 0: it was open)
    std::map<std::string, std::string> chosen;  // the run a steps file was last checked with, where the user chose one
};

SpecRunFeature::SpecRunFeature(SpecFeature& specs, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, HdlAccess& hdl_tools, PerfAccess& perf, ViewAccess& views)
    : specs_(specs), docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), hdl_tools_(hdl_tools), perf_(perf), views_(views), d_(std::make_unique<Data>()) {
    finished_runs().maker("specrun", {.again = [this](const FeedRun& r) {
        json::Doc ask;
        if (!ask.parse(r.ask) || ask.root()["v"].integer() != 1) return status_.notify("How " + r.name + " was made was kept by another blit: start it from the specification", 1);
        begin({std::string(ask.root()["steps"].str()), std::string(ask.root()["spec"].str()), {}, {}}, std::string(ask.root()["run"].str()));
    }});
}
SpecRunFeature::~SpecRunFeature() = default;

// ---- which run, and which steps file

std::string SpecRunFeature::recording(bool front, bool* sure) {
    const auto of = [&](const Doc& d) -> std::string {
        *sure = true;
        if (d.wave) return whole(WaveTabs::path(*d.wave));
        if (d.trace) return whole(perf_.trace_file(d.id));
        if (d.ed.path.empty()) return {};
        if (is_log(d.ed.path)) return whole(d.ed.path);
        *sure = false;
        return whole(d.ed.path);
    };
    const Doc* doc = docs_.front_doc();
    if (front) return doc ? of(*doc) : std::string();
    std::string last;
    for (const Doc* d : docs_.open_docs())
        if (const std::string path = of(*d); *sure && !path.empty()) last = path;
    *sure = !last.empty();
    return last;
}

void SpecRunFeature::check(bool choose) {
    if (!specs_.free()) return;
    if (!choose && specs_.in_front() && specs_.again()) return specs_.again()();
    const Doc* doc = docs_.front_doc();
    std::string front = specs_.in_front() ? specs_.front() : doc ? whole(doc->ed.path) : std::string();
    if (doc && doc->ed.modified() && (front.ends_with(kSpecStepsEnd) || spec_language(docs_.doc_language(*doc))) && !docs_.front_save()) return;
    if (front.ends_with(".cfg")) front = front.substr(0, front.size() - 4) + ".tla";
    const bool spec = specs_.in_front() || (doc && spec_language(docs_.doc_language(*doc)));
    bool sure = false;
    const std::string run = spec || front.ends_with(kSpecStepsEnd) ? std::string() : recording(true, &sure);
    const std::string root = workspace_.work_root();
    // The steps files there are: the one in front, else those of the project
    // and of the folder of what is in front.
    tasks_.job([this, front, spec, sure, run, root, choose, here = std::weak_ptr<bool>(d_->here)](std::stop_token stop) -> std::function<void()> {
        std::vector<std::string> paths;
        if (front.ends_with(kSpecStepsEnd)) {
            paths = {front};
        } else {
            if (is_remote(root)) {
                std::string names;
                if (fs_run(root, "find . -maxdepth 8 -type f -name '*" + std::string(kSpecStepsEnd) + "' -not -path '*/.*' | sort | head -n " + std::to_string(kMostFiles), &names, 20'000))
                    for (const std::string_view n : str_split(names, '\n'))
                        if (n.starts_with("./")) paths.push_back(root + "/" + std::string(n.substr(2)));
            } else if (!root.empty()) {
                paths = files_under(root, {kSpecStepsEnd}, 8, kMostFiles);
            }
            if (const std::string& near = run.empty() ? front : run; !near.empty())
                for (const FsEntry& e : fs_list(parent_of(near)))
                    if (e.name.ends_with(kSpecStepsEnd)) paths.push_back(whole(parent_of(near) + "/" + e.name));
            std::ranges::sort(paths);
            paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
        }
        std::vector<Steps> all, of_front, of_run;
        for (const std::string& p : paths) {
            if (stop.stop_requested()) return {};
            Steps s;
            s.path = p;
            if (!fs_read(p, &s.text)) continue;
            SpecSteps read;
            std::vector<BuildProblem> wrong;
            spec_steps_read(s.text, &read, &wrong);  // (one that is written wrong is said to be when it is used)
            s.spec = beside(p, read.spec.text), s.run = beside(p, read.run.text);
            if (spec && s.spec == front) of_front.push_back(s);
            if (!run.empty() && s.run == run) of_run.push_back(s);
            all.push_back(std::move(s));
        }
        // (A recording no steps file names may still be a run of any of them;
        // a file that is none of all this in front says nothing.)
        const std::string given = !of_run.empty() || sure ? run : std::string();
        std::vector<Steps> use = spec ? of_front : !of_run.empty() ? of_run : all;
        return [this, here, use = std::move(use), given, spec, front, choose] {
            if (!here.lock()) return;
            if (use.empty() && spec) return status_.notify_act("No steps file says what in a recorded run is a step of " + leaf(front), 1, "Write one", [this, front] {
                if (docs_.open_file(front)) write_steps();
            });
            if (use.empty()) return status_.notify("No steps file (NAME" + std::string(kSpecStepsEnd) + ") says what in a recorded run is a step: \"Write a steps file for this specification\" begins one, in the specification", 1);
            if (use.size() == 1) return with(use[0], given, choose);
            std::vector<std::string> rows;
            for (const Steps& s : use) rows.push_back(leaf(s.path) + "  \xC2\xB7 " + (s.spec.empty() ? "names no specification" : leaf(s.spec)) + (s.run.empty() ? "" : ", " + leaf(s.run)));
            status_.choose("Check the run as which steps file says?", std::move(rows), [this, use, given, choose](int i) {
                if (i >= 0) with(use[static_cast<size_t>(i)], given, choose);
            });
        };
    });
}

void SpecRunFeature::with(const Steps& s, const std::string& run, bool choose) {
    if (choose) return pick_run(s);
    const auto last = d_->chosen.find(s.path);
    const std::string of = !run.empty() ? run : last != d_->chosen.end() ? last->second : s.run;
    if (of.empty()) return pick_run(s);
    begin(s, of);
}

void SpecRunFeature::pick_run(const Steps& s) {
    std::vector<std::string> runs;
    const auto add = [&](const std::string& path) {
        if (!path.empty() && std::ranges::find(runs, path) == runs.end()) runs.push_back(path);
    };
    add(s.run);
    for (const Doc* d : docs_.open_docs()) {
        if (d->wave) add(whole(WaveTabs::path(*d->wave)));
        else if (d->trace) add(whole(perf_.trace_file(d->id)));
        else if (is_log(d->ed.path)) add(whole(d->ed.path));
    }
    const auto file = [this, s] {
        status_.ask_file("A log, a trace or a waveform dump to check against " + leaf(s.spec), parent_of(s.path) + "/", [this, s](const std::string& path) {
            if (!path.empty()) d_->chosen[s.path] = whole(path), begin(s, whole(path));
        });
    };
    if (runs.empty()) return file();
    std::vector<std::string> rows;
    for (const std::string& r : runs) rows.push_back(leaf(r) + "  \xC2\xB7 " + parent_of(r));
    rows.emplace_back("Another file\xE2\x80\xA6");
    status_.choose("Which run, against " + leaf(s.spec) + "?", std::move(rows), [this, s, runs, file](int i) {
        if (i < 0) return;
        if (static_cast<size_t>(i) >= runs.size()) return file();
        d_->chosen[s.path] = runs[static_cast<size_t>(i)];
        begin(s, runs[static_cast<size_t>(i)]);
    });
}

void SpecRunFeature::write_steps() {
    const Doc* doc = docs_.front_doc();
    const std::string language = doc ? docs_.doc_language(*doc) : std::string();
    if (!doc || !spec_language(language) || doc->ed.path.empty() || doc->ed.path.ends_with(".cfg")) return status_.notify("No specification in front: open the Quint, TLA+ or Alloy file to write a steps file for");
    const std::string spec = whole(doc->ed.path), dir = parent_of(spec), name = leaf(spec);
    bool sure = false;
    std::string run = recording(false, &sure);
    if (!sure) run.clear();
    else if (run.starts_with(dir + "/")) run = run.substr(dir.size() + 1);
    const std::string first = spec_steps_first(language, docs_.front_text(), name, run), path = dir + "/" + name.substr(0, name.rfind('.')) + std::string(kSpecStepsEnd);
    if (first.empty()) return status_.notify(name + " defines no step of its own: nothing in it could be seen in a run", 1);
    if (!docs_.open_file(path)) return;
    if (!docs_.front_text().empty()) return status_.notify(leaf(path) + " is there already");
    docs_.front_edit(0, 0, first);
    status_.notify("Say in each `text` how the run writes that step, save it, and check a log, trace or waves against the specification");
}

// ---- the check

void SpecRunFeature::begin(const Steps& steps, const std::string& run) {
    if (!specs_.free()) return;
    for (const Doc* o : docs_.open_docs())
        if (o->ed.modified() && !o->ed.path.empty())
            if (const std::string p = whole(o->ed.path); p == steps.path || p == steps.spec) status_.notify(leaf(p) + " has changes that are not saved: it is read as it was saved");
    Asked a;
    a.steps = steps, a.run = run, a.tab = docs_.front_id();
    tasks_.job([this, a = std::move(a), here = std::weak_ptr<bool>(d_->here)](std::stop_token) mutable -> std::function<void()> {
        std::string why;
        std::vector<BuildProblem> wrong;
        const auto fault = [&](u32 line, std::string message) {
            BuildProblem& p = wrong.emplace_back();
            p.line = line, p.message = std::move(message);
        };
        if (!fs_read(a.steps.path, &a.steps.text)) why = "Could not read " + leaf(a.steps.path);
        const bool good = why.empty() && spec_steps_read(a.steps.text, &a.read, &wrong);
        // (The file's own run is the one it names now: it may name another since it was found.)
        const bool own = a.run == a.steps.run;
        a.steps.spec = beside(a.steps.path, a.read.spec.text), a.steps.run = beside(a.steps.path, a.read.run.text);
        if (own && !a.steps.run.empty()) a.run = a.steps.run;
        if (good && a.read.spec.text.empty()) fault(1, "it does not say which specification it is for: spec = \"NAME.qnt\"");
        else if (good && !fs_read(a.steps.spec, &a.ask.text)) fault(std::max(1u, a.read.spec.line), "could not read " + a.steps.spec);
        a.language = Syntax::language_for(a.steps.spec, a.ask.text);
        if (good && wrong.empty() && !spec_language(a.language)) fault(std::max(1u, a.read.spec.line), leaf(a.steps.spec) + " is not a Quint, TLA+ or Alloy file");
        for (BuildProblem& p : wrong) p.path = a.steps.path;
        std::string there;
        a.ask.file = split_remote(a.steps.spec, &a.host, &there) ? there : a.steps.spec;
        if (a.language == kSpecTlc.language && a.steps.spec.ends_with(".tla")) {
            const std::string config = a.steps.spec.substr(0, a.steps.spec.size() - 4) + ".cfg";
            if (fs_read(config, &a.ask.config_text)) a.ask.config = split_remote(config, &there, &there) ? there : config;
        }
        const bool bad = std::ranges::any_of(wrong, [](const BuildProblem& p) { return p.severity == 1; });
        return [this, a = std::move(a), wrong = std::move(wrong), why, bad, here]() mutable {
            if (!here.lock()) return;
            if (!why.empty()) return status_.notify(why, 1);
            if (bad) {
                // (Nothing was asked of a checker: the file's errors, and to the first of them.)
                SpecReport r;
                r.file = a.steps.path, r.checker = "The steps file", r.faults = std::move(wrong);
                return specs_.take({.front = a.steps.spec, .language = a.language, .tab = a.tab, .faults = a.steps.path, .again = [this, s = a.steps, run = a.run] { begin(s, run); }, .go = {}}, std::move(r), {});
            }
            const std::string host = a.host;
            specs_.tools(host, [this, a = std::move(a)](const std::map<std::string, SpecTool>& found) mutable {
                const SpecChecker* other = nullptr;
                for (const SpecChecker& c : spec_checkers()) {
                    if (a.language != c.language) continue;
                    const auto t = found.find(c.id);
                    if (!c.path) other = t == found.end() ? other : &c;
                    else if (t != found.end() && !a.checker) a.checker = &c, a.ask.run = t->second.run, a.ask.read = t->second.read;
                }
                if (a.checker) return follow(a);
                for (const SpecChecker& c : spec_checkers())
                    if (other && c.path && a.language == c.language) return status_.notify(std::string(other->name) + " cannot be asked about a recorded run, and " + c.name + " can: " + c.home, 1);
                specs_.missing(a.language, a.host);
            });
        };
    });
}

void SpecRunFeature::follow(const Asked& asked) {
    if (!specs_.free()) return;
    const std::string checker = asked.checker->name;
    FeedRun kept;
    kept.maker = "specrun", kept.name = leaf(asked.run) + " against " + leaf(asked.steps.spec) + " (" + checker + ")", kept.cmd = asked.ask.run + " " + sh_word(asked.ask.file);
    kept.ask = "{\"v\":1,\"steps\":" + json::quoted(asked.steps.path) + ",\"spec\":" + json::quoted(asked.steps.spec) + ",\"run\":" + json::quoted(asked.run) + "}";
    specs_.work("Checking " + leaf(asked.run) + " against " + leaf(asked.steps.spec) + " with " + checker + "\xE2\x80\xA6", asked.host, parent_of(asked.steps.path), std::move(kept), [this, a = asked, checker](std::stop_token stop, const SpecFeature::Doing& doing) -> std::function<void()> {
        doing("reading " + leaf(a.run));
        const auto report = std::make_shared<SpecReport>();
        SpecRecorded got;
        std::string why;
        std::vector<BuildProblem> wrong;
        const auto shown = [&](std::string said) -> std::function<void()> {
            for (BuildProblem& p : wrong) p.path = a.steps.path, report->faults.push_back(std::move(p));
            report->checker = checker;
            if (report->file.empty()) report->file = a.steps.spec;
            return [this, a, report, said = std::move(said)] {
                specs_.take({.front = a.steps.spec, .language = a.language, .tab = a.tab, .faults = a.steps.path, .again = [this, s = a.steps, run = a.run] { begin(s, run); }, .go = [this](const SpecReport& of, size_t event) { go(of, event); }}, std::move(*report), said);
            };
        };
        if (!read_run(a.run, a.read, a.checker->language, stop, &got, &wrong, &why)) {
            if (stop.stop_requested()) return {};
            if (!wrong.empty()) report->file = a.steps.path;
            return shown(why);
        }
        std::vector<std::vector<SpecEvent>> runs = spec_runs(a.read, std::move(got.events));
        if (runs.empty()) return shown("nothing in " + leaf(a.run) + " (" + std::to_string(got.looked) + " " + got.what + ") is what " + leaf(a.steps.path) + " calls a step");
        const size_t before = runs.size() > kMostRuns ? runs.size() - kMostRuns : 0;
        runs.erase(runs.begin(), runs.begin() + static_cast<std::ptrdiff_t>(before));
        std::vector<SpecRunResult> done;
        for (size_t n = 0; n < runs.size(); ++n) {
            SpecRunResult r;
            r.events = std::move(runs[n]);
            // (As many steps as the checker can be given, and what was seen up to the next.)
            size_t steps = 0;
            const auto past = std::ranges::find_if(r.events, [&](const SpecEvent& e) { return !e.is.does.empty() && ++steps > a.checker->path->most; });
            r.left_out = static_cast<size_t>(r.events.end() - past);
            r.events.erase(past, r.events.end());
            r.followed = std::make_unique<SpecFollower>(*a.checker->path, a.ask, spec_path(a.read, got, r.events));
            for (SpecQuestion q; r.followed->next(&q);) {
                doing((runs.size() > 1 ? "run " + std::to_string(n + 1) + " of " + std::to_string(runs.size()) + ", " : "") + "question " + std::to_string(r.followed->asked()));
                std::string out;
                const bool ran = engine_script(a.host, {}, q.script, q.input, stop, [&](std::string_view line) {
                    if (out.size() < (size_t{64} << 20)) out.append(line).push_back('\n');
                }, &why);
                if (stop.stop_requested()) return {};
                if (!ran) return [this, why, checker] { specs_.could_not(checker + " could not be run: " + why); };
                r.followed->heard(out);
            }
            const bool faults = !r.followed->checked();
            if (faults) why = r.followed->why;
            done.push_back(std::move(r));
            if (faults) break;  // (what is wrong is wrong in all of them)
        }
        *report = spec_run_report(*a.checker, a.read, a.steps.spec, a.steps.path, a.ask.text, got, std::move(done), before);
        if (!a.host.empty())
            for (BuildProblem& p : report->faults)
                if (!is_remote(p.path) && p.path != a.steps.path) p.path = remote_path(a.host, p.path);
        return shown(why);
    });
}

// ---- to where it was recorded

void SpecRunFeature::go(const SpecReport& of, size_t event) {
    const SpecRecord& r = of.events[event];
    if (r.kind == SpecRecord::kLine) {
        docs_.go_to(r.file, static_cast<u32>(r.at), 1);
        if (r.unix_ns) views_.time_bus().set_bus_cursor(r.unix_ns);  // (the traces and the waves of the same time follow)
        return;
    }
    Data& d = *d_;
    d.go = r.file, d.at = r.at, d.span = r.kind == SpecRecord::kSpan, d.until = now_ns() + 60'000'000'000ull;
    if (WaveTabs::is_wave_path(r.file)) {
        // (A dump not open yet opens at the last few events before this one.)
        const bool open = std::ranges::any_of(hdl_tools_.wave_views(false), [&](const WaveView* v) { return whole(WaveTabs::path(*v)) == r.file; });
        const u64 from = of.events[event < kEventsBefore ? 0 : event - kEventsBefore].at, to = of.events[std::min(event + 2, of.events.size() - 1)].at;
        d.from = d.to = 0;
        if (const u64 room = std::max<u64>(1, (std::max(to, r.at) - std::min(from, r.at)) / 8); !open) d.from = std::min(from, r.at) - std::min(std::min(from, r.at), room), d.to = std::max(to, r.at) + room;
        return panels_.show_waves(r.file, true, false);
    }
    for (const Doc* o : docs_.open_docs())
        if (o->trace && whole(perf_.trace_file(o->id)) == r.file) return sync();
    panels_.open_trace(r.file);
}

void SpecRunFeature::sync() {
    Data& d = *d_;
    if (d.go.empty()) return;
    if (now_ns() > d.until) return d.go.clear();
    bool there = false;
    if (WaveTabs::is_wave_path(d.go)) {
        for (WaveView* v : hdl_tools_.wave_views(false)) {
            if (there || whole(WaveTabs::path(*v)) != d.go || !WaveTabs::shown(*v) || !WaveTabs::set_cursor_time(*v, d.at)) continue;
            there = true;
            if (d.to) WaveTabs::first_stretch(*v, static_cast<double>(d.from), static_cast<double>(d.to));
        }
    } else {
        for (const Doc* o : docs_.open_docs())
            if (!there && o->trace && whole(perf_.trace_file(o->id)) == d.go) there = d.span ? perf_.trace_span_go(o->id, static_cast<u32>(d.at)) : perf_.trace_time_go(o->id, d.at);
    }
    if (there) d.go.clear(), status_.redraw();
}

}  // namespace blit

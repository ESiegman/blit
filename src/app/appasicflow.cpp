// The ASIC flow tab (appasicflow.hpp). A run is read on a worker, again
// every two seconds while it goes on and the tab is open. Its stages, a line
// each; the one that failed is open, its cause under it. Its keys: Enter on
// a stage opens what it measured and its files, on the one that failed or
// its cause goes there, on a file opens it; f its layout, c its congestion,
// t its timing paths, o its log; [ ] the runs before and after; F8 the next
// stage with something wrong; r reads it again.
#include "appasicflow.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

#include "appfloorplan.hpp"
#include "appfpgaresults.hpp"
#include "asicflow.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "look.hpp"
#include "strutil.hpp"
#include "textbox.hpp"
#include "timingpaths.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr auto kAgain = std::chrono::seconds(2);
constexpr i64 kStale = 600;  // (a run nothing was written of for so long, in seconds, was stopped)

i64 wall_now() { return static_cast<i64>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count()); }

const char* mark(const FlowStage& s) {
    switch (s.state) {
        case FlowState::kDone: return "\xE2\x9C\x93";
        case FlowState::kFailed: return "\xE2\x9C\x97";
        case FlowState::kOpen: return "\xE2\x80\xA6";
        case FlowState::kNotRun: return "\xC2\xB7";
    }
    return " ";
}

}  // namespace

struct AsicFlowFeature::Ui {
    struct Ask {
        std::string root;
        FlowPlace place;   // (flow -1: the newest)
        i64 since = 0;     // the newest, once it is no older than this: a run that has just begun
        bool again = false;  // (not asked for by a key: the run followed)
    };
    struct Read {
        std::shared_ptr<const FlowRun> run;
        std::vector<FlowPlace> places;
        FlowPlace place;
        bool again = false;
    };
    mutable std::mutex mu;
    std::condition_variable_any cv;
    std::optional<Ask> ask;     // (mu)
    std::vector<Read> read;     // (mu)
    bool reading = false;       // (mu) one asked for by a key, or that has ended
    std::optional<Ask> follow;  // (mu) the run followed: read every kAgain

    u64 doc = 0;
    std::string root;
    std::shared_ptr<const FlowRun> run;
    std::vector<FlowPlace> places;  // the project's runs, the newest first
    FlowPlace place;                // the one shown
    Then then = Then::kNothing;
    std::vector<bool> open;  // (by stage)
    struct Row {
        int stage = -1;
        bool cause = false;
        std::string file;
    };
    std::vector<Row> rows;
    bool g = false;
    u64 flows = 0;  // (of those blit ran, the last seen)
    std::jthread worker;  // (last: it stops first)

    Ui() {
        worker = std::jthread([this](std::stop_token st) {
            for (;;) {
                Ask a;
                {
                    std::unique_lock lock(mu);
                    if (follow) cv.wait_for(lock, st, kAgain, [&] { return ask.has_value(); });
                    else cv.wait(lock, st, [&] { return ask || follow; });
                    if (st.stop_requested()) return;
                    if (ask) a = *std::exchange(ask, {});
                    else if (follow) a = *follow;
                    else continue;
                }
                Read r;
                r.again = a.again;
                if (a.place.flow < 0) {
                    r.places = asic_runs(a.root);
                    if (!r.places.empty() && r.places.front().when >= a.since) a.place = r.places.front();
                }
                r.place = a.place;
                if (a.place.flow >= 0) r.run = std::make_shared<FlowRun>(asic_run_read(a.place, a.root));
                {
                    std::lock_guard lock(mu);
                    if (!a.again) reading = false;
                    if (a.again && !r.run) continue;  // (it has written nothing yet)
                    read.push_back(std::move(r));
                }
                post_wake(Wake::kResults);
            }
        });
    }
    ~Ui() {
        worker.request_stop();
        cv.notify_all();
    }
    void put(Ask a) {
        {
            std::lock_guard lock(mu);
            reading = true;
            ask = std::move(a);
        }
        cv.notify_all();
    }
    void set_follow(std::optional<Ask> a) {
        {
            std::lock_guard lock(mu);
            follow = std::move(a);
            if (follow) follow->again = true;
        }
        cv.notify_all();
    }
};

AsicFlowFeature::~AsicFlowFeature() = default;

AsicFlowFeature::Ui& AsicFlowFeature::ui() {
    if (!ui_) ui_ = std::make_shared<Ui>();
    return *ui_;
}

void AsicFlowFeature::ask(Then then) {
    const std::string root = workspace_.build_root();
    if (root.empty()) return status_.notify("No folder open to look for a chip flow's run in", 1);
    Ui& u = ui();
    u.root = root, u.then = then;
    u.put({root, {}, 0, false});
}

void AsicFlowFeature::show() { ask(Then::kShow); }
void AsicFlowFeature::show_cause() { ask(Then::kCause); }

void AsicFlowFeature::began(const std::string& cmd, const std::string& dir, i64 started) {
    if (asic_flow_tool(cmd).empty() || !ui_ || !panels_.tab_open(ui_->doc)) return;
    ui_->root = dir;
    ui_->set_follow(Ui::Ask{dir, {}, started, true});
}

void AsicFlowFeature::done() {
    // One blit ran has ended: shown where the tab or its output is what is
    // in front, for a failed one with its cause; else said.
    u64 flows = 0, term = 0;
    const std::shared_ptr<const FlowRun> last = runs_.flow(&flows, &term);
    if (last && flows != (ui_ ? ui_->flows : 0)) {
        Ui& u = ui();
        u.flows = flows;
        u.set_follow({});
        const bool open = u.doc && panels_.tab_open(u.doc), watched = panels_.tab_in_front(term) || (open && panels_.tab_in_front(u.doc));
        if (open || (last->failed && watched)) {
            u.root = last->root;
            u.place = asic_run_of(last->stages.empty() || last->stages.front().log.empty() ? last->dir + "/flow.log" : last->stages.front().log);
            u.open.clear();
            const bool front = watched && last->failed;
            if (front) {
                Doc* const d = panels_.view_open(&u.doc, "ASIC flow");
                d->no_numbers = true;
            }
            taken(last);
        }
        if (last->failed && !watched) status_.notify_act(last->flow + " " + flow_run_words(*last), 1, "Show why", [this] { show_cause(); });
    }
    if (!ui_) return;
    Ui& u = *ui_;
    std::vector<Ui::Read> got;
    {
        std::lock_guard lock(u.mu);
        got.swap(u.read);
    }
    for (Ui::Read& r : got) {
        if (r.again && !panels_.tab_open(u.doc)) {
            u.set_follow({});
            continue;
        }
        const Then then = r.again ? Then::kNothing : std::exchange(u.then, Then::kNothing);
        if (!r.places.empty()) u.places = std::move(r.places);
        if (!r.run || r.run->empty()) {
            status_.notify("No chip flow's run here: run LibreLane (its runs/ folder) or OpenROAD-flow-scripts (its logs/) from the Build tab", 1);
            continue;
        }
        if (!(r.place == u.place)) u.open.clear();
        u.place = r.place;
        if (then == Then::kCause) {
            u.run = std::move(r.run);
            if (!u.run->failed) status_.notify(u.run->flow + "'s last run did not fail: " + flow_run_words(*u.run));
            else cause();
            continue;
        }
        if (then == Then::kShow) panels_.view_open(&u.doc, "ASIC flow")->no_numbers = true;
        const bool goes_on = !r.run->over && wall_now() - r.run->when < kStale;
        u.set_follow(goes_on ? std::optional(Ui::Ask{u.root, u.place, 0, true}) : std::nullopt);
        taken(std::move(r.run));
    }
}

// A run to show: the tab made again, on the line it was on, or for one not shown yet on the stage that failed.
void AsicFlowFeature::taken(std::shared_ptr<const FlowRun> run) {
    Ui& u = *ui_;
    const bool fresh = u.open.empty();
    u.run = std::move(run);
    u.open.resize(u.run->stages.size());
    const int failed = u.run->failed_stage();
    if (failed >= 0) u.open[static_cast<size_t>(failed)] = u.open[static_cast<size_t>(failed)] || fresh;
    fill(-1);
    if (!fresh) return;
    for (size_t l = 0; l < u.rows.size(); ++l)
        if (failed >= 0 ? u.rows[l].cause : u.rows[l].stage >= 0) return fill(static_cast<i64>(l));
}

void AsicFlowFeature::fill(i64 line) {
    Ui& u = *ui_;
    Doc* const d = docs_.find_doc(u.doc);
    if (!d || !u.run) return;
    const FlowRun& r = *u.run;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto add = [&](std::string_view s, u8 st) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += s;
    };
    auto row = [&](Ui::Row w) {
        add("\n", 0);
        u.rows.push_back(std::move(w));
    };
    auto pad = [](std::string_view s, u32 cols) {
        std::string out = width_of(s) > cols ? fit_text(s, cols) : std::string(s);
        const u32 w = width_of(out);
        return w < cols ? out + std::string(cols - w, ' ') : out;
    };
    u.rows.clear();
    d->title = "ASIC flow: " + r.design;
    add(r.flow, 3);
    add(" \xC2\xB7 " + r.design + (r.process.empty() ? "" : " on " + r.process) + " \xC2\xB7 run " + r.id, 0);
    if (u.places.size() > 1)
        if (const auto at = std::ranges::find(u.places, u.place); at != u.places.end()) add(" (" + std::to_string(at - u.places.begin() + 1) + " of " + std::to_string(u.places.size()) + ")", 4);
    row({});
    add(flow_run_words(r), r.failed ? 2 : 0);
    row({});
    add("Enter opens a stage \xC2\xB7 f layout \xC2\xB7 c congestion \xC2\xB7 t timing \xC2\xB7 o log \xC2\xB7 [ ] other runs \xC2\xB7 F8 next fault", 4);
    row({});
    row({});
    u32 name_w = 5, tool_w = 4, number_w = 2;
    for (const FlowStage& s : r.stages) name_w = std::max(name_w, width_of(s.name)), tool_w = std::max(tool_w, width_of(s.tool)), number_w = std::max(number_w, width_of(s.number));
    name_w = std::min<u32>(name_w, 30);
    add("     " + pad("", number_w) + pad("Stage", name_w + 2) + pad("Tool", tool_w + 2) + pad("Time", 12) + "Result", 4);
    row({});
    for (size_t i = 0; i < r.stages.size(); ++i) {
        const FlowStage& s = r.stages[i];
        const bool failed = s.state == FlowState::kFailed, out = s.state == FlowState::kNotRun;
        const bool more = failed || !s.metrics.empty() || !s.log.empty() || !s.design.empty();
        const u8 ink = failed ? 2 : out ? 4 : 0;
        add(!more ? "  " : u.open[i] ? "\xE2\x96\xBE " : "\xE2\x96\xB8 ", 4);
        add(std::string(mark(s)) + " ", failed ? 2 : out ? 4 : 3);
        add(pad(s.number, number_w + 1), 4);
        add(pad(s.name, name_w + 2), ink);
        add(pad(s.tool, tool_w + 2) + pad(s.state == FlowState::kOpen ? "not over" : flow_seconds(s.seconds), 12), 4);
        add(out && s.said.empty() ? "not reached" : flow_stage_words(s, r.to_ns), out ? 4 : flow_stage_bad(s) ? 2 : 0);
        row({static_cast<int>(i), false, {}});
        if (!u.open[i]) continue;
        const std::string in = "       ";
        if (failed && r.cause.show != FlowShow::kNothing && static_cast<int>(i) == r.failed_stage()) {
            const FlowCause& c = r.cause;
            const auto shorter = [&](const std::string& f) { return f.starts_with(r.root + "/") ? f.substr(r.root.size() + 1) : f; };
            add(in + c.text, 2);
            row({static_cast<int>(i), true, {}});
            std::string where = c.show == FlowShow::kSetup       ? "the paths that fail setup"
                                : c.show == FlowShow::kHold      ? "the paths that fail hold"
                                : c.show == FlowShow::kCongestion ? "the tiles with no room for their wires"
                                                                 : shorter(c.file) + (c.line ? ":" + std::to_string(c.line) : std::string());
            if (c.stage >= 0 && c.stage != static_cast<int>(i)) where += ", found by " + r.stages[static_cast<size_t>(c.stage)].number + " " + r.stages[static_cast<size_t>(c.stage)].name;
            add(in + "Enter: ", 4);
            add(where, 3);
            row({static_cast<int>(i), true, {}});
        }
        const auto file = [&](const char* what, const std::string& path) {
            if (path.empty()) return;
            add(in + pad(what, 12), 4);
            add(path.starts_with(r.dir + "/") ? path.substr(r.dir.size() + 1) : path, 0);
            row({static_cast<int>(i), false, path});
        };
        file("log", s.log), file("layout", s.design), file("router's plan", s.guides);
        constexpr size_t kMostFiles = 16, kMostMetrics = 40;
        for (size_t n = 0; n < s.reports.size() && n < kMostFiles; ++n) file(n ? "" : "reports", s.reports[n]);
        if (s.reports.size() > kMostFiles) add(in + pad("", 12) + "and " + std::to_string(s.reports.size() - kMostFiles) + " more", 4), row({static_cast<int>(i), false, {}});
        size_t n = 0;
        for (const auto& [name, v] : s.metrics) {
            if (name.find(':') != std::string::npos || ++n > kMostMetrics) continue;  // (by corner, layer, kind of cell: in its log)
            char b[40];
            std::snprintf(b, sizeof b, "%.6g", v);
            add(in + pad(n == 1 ? "measured" : "", 12), 4);
            add(pad(b, 12), 0);
            add(name, 4);
            row({static_cast<int>(i), false, {}});
        }
    }
    d->style_bits[2] = kInkDiagnostic << kCellInkShift;
    text.pop_back();  // (no empty line after the last)
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), line, 2);
}

// Where what made the run fail is to be seen.
void AsicFlowFeature::cause() {
    const FlowRun& r = *ui_->run;
    const FlowCause& c = r.cause;
    switch (c.show) {
        case FlowShow::kNothing: return status_.notify(r.flow + " " + flow_run_words(r), 1);
        case FlowShow::kSetup:
        case FlowShow::kHold: return timing(c.stage, c.show == FlowShow::kSetup);
        case FlowShow::kCongestion: return layout(c.stage, true);
        case FlowShow::kFile: break;
    }
    if (docs_.go_to(c.file, std::max(1u, c.line), std::max(1u, c.col))) status_.notify(c.text, 1);
}

// A stage's layout, else the last before it.
void AsicFlowFeature::layout(int stage, bool congestion) {
    const FlowRun& r = *ui_->run;
    for (int i = stage; i >= 0; --i) {
        const FlowStage& s = r.stages[static_cast<size_t>(i)];
        if (!s.design.empty()) return floorplan_.show_design(s.design, r.root, congestion);
    }
    status_.notify("No layout by then: the first is the floorplan's", 1);
}

// Its timing paths, else those of the last timed before it (setup: 1 the worst of setup's, 0 of hold's, -1 as they come).
void AsicFlowFeature::timing(int stage, int setup) {
    const FlowRun& r = *ui_->run;
    for (int i = stage; i >= 0; --i) {
        const FlowStage& s = r.stages[static_cast<size_t>(i)];
        if (s.timing.empty()) continue;
        std::vector<TimingPath> paths = flow_paths(r, i);
        if (paths.empty()) continue;
        runs_.timing_set(std::move(paths), r.design + ", " + s.number + " " + s.name, r.root, false, flow_design(r, i));
        if (setup >= 0) runs_.timing_worst(setup == 1);
        return;
    }
    status_.notify("No timing report by then", 1);
}

void AsicFlowFeature::other_run(int by) {
    Ui& u = *ui_;
    const auto at = std::ranges::find(u.places, u.place);
    if (at == u.places.end()) return ask(Then::kShow);
    const std::ptrdiff_t to = at - u.places.begin() + by;
    if (to < 0 || to >= std::ssize(u.places)) return status_.notify(by > 0 ? "No run before this one" : "This is the newest run");
    u.then = Then::kShow;
    u.put({u.root, u.places[static_cast<size_t>(to)], 0, false});
}

bool AsicFlowFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->run || !ui_->doc || !docs_.front_doc() || docs_.front_doc()->id != ui_->doc) return false;
    if ((k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) || !panels_.view_keys()) return false;
    Ui& u = *ui_;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    Editor& ed = docs_.front_doc()->ed;
    const u64 line = ed.buf.line_of(ed.cursor());
    const Ui::Row row = line < u.rows.size() ? u.rows[line] : Ui::Row{};
    const auto take = [&] { panels_.key_taken(); };
    const auto on = [&](int stage) {  // (the cursor on a stage's line)
        for (size_t l = 0; l < u.rows.size(); ++l)
            if (u.rows[l].stage == stage) return fill(static_cast<i64>(l));
    };
    if (std::exchange(u.g, false)) {
        take();
        if (k.key == SDLK_G && !shift) ed.move_to(0, false), docs_.cursor_shown();
        if (k.key == SDLK_D && !shift && u.run->failed) cause();
        return true;
    }
    if (k.key == SDLK_F8) {
        take();
        const int n = static_cast<int>(u.run->stages.size());
        for (int step = 1; step <= n; ++step) {
            const int i = (((row.stage < 0 ? (shift ? n : -1) : row.stage) + (shift ? -step : step)) % n + n) % n;
            const FlowStage& s = u.run->stages[static_cast<size_t>(i)];
            if (s.state != FlowState::kFailed && !flow_stage_bad(s)) continue;
            u.open[static_cast<size_t>(i)] = true;
            return fill(-1), on(i), true;
        }
        return status_.notify("Nothing wrong in any stage"), true;
    }
    if (shift) return false;
    switch (k.key) {
        case SDLK_G: return take(), u.g = true, true;
        case SDLK_LEFTBRACKET: return take(), other_run(1), true;
        case SDLK_RIGHTBRACKET: return take(), other_run(-1), true;
        case SDLK_R:
            take();
            u.then = Then::kShow;
            u.put({u.root, u.place, 0, false});
            return true;
        case SDLK_F:
        case SDLK_C:
        case SDLK_T:
        case SDLK_O: {
            take();
            // (On no stage: the last there is, which for f, c and t is the run's own.)
            const int stage = row.stage >= 0 ? row.stage : static_cast<int>(u.run->stages.size()) - 1;
            if (k.key == SDLK_T) return timing(stage, -1), true;
            if (k.key != SDLK_O) return layout(stage, k.key == SDLK_C), true;
            const std::string& log = u.run->stages[static_cast<size_t>(stage)].log;
            if (log.empty()) status_.notify(row.stage < 0 ? "Put the cursor on a stage: o opens its log" : "This stage kept no log", 1);
            else docs_.open_file(log, true);
            return true;
        }
        case SDLK_RIGHT:
        case SDLK_L:
        case SDLK_LEFT:
        case SDLK_H: {
            const bool open = k.key == SDLK_RIGHT || k.key == SDLK_L;
            if (row.stage < 0 || (open && (u.open[static_cast<size_t>(row.stage)] || row.cause))) return false;  // (along the line, as anywhere)
            take();
            u.open[static_cast<size_t>(row.stage)] = open;
            return fill(-1), on(row.stage), true;
        }
        case SDLK_RETURN:
        case SDLK_KP_ENTER: break;
        default: return false;
    }
    take();
    if (!row.file.empty()) {
        if (row.file == u.run->stages[static_cast<size_t>(row.stage)].design) floorplan_.show_design(row.file, u.run->root, false);
        else docs_.open_file(row.file, true);
        return true;
    }
    if (row.stage < 0) return true;
    if (row.cause || (u.run->stages[static_cast<size_t>(row.stage)].state == FlowState::kFailed && row.stage == u.run->failed_stage() && u.run->cause.show != FlowShow::kNothing)) return cause(), true;
    u.open[static_cast<size_t>(row.stage)] = !u.open[static_cast<size_t>(row.stage)];
    return fill(-1), on(row.stage), true;
}

bool AsicFlowFeature::busy() const {
    if (!ui_) return false;
    std::lock_guard lock(ui_->mu);
    return ui_->reading || !ui_->read.empty();
}

std::string AsicFlowFeature::dump() const {
    if (!ui_ || !ui_->run) return "no flow";
    const Doc* const d = docs_.find_doc(ui_->doc);
    if (!d) return "no tab";
    std::string t = d->title + " | " + d->ed.buf.text(0, d->ed.buf.size());
    for (size_t at = 0; (at = t.find('\n', at)) != std::string::npos;) t.replace(at, 1, " | ");
    return t;
}

}  // namespace blit

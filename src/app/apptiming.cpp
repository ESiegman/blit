// The Timing tab (native-fpga.md 6.3): an FPGA design's worst paths
// (timingpaths.hpp), from the timing report or nextpnr's --report JSON in
// front, else from what the last FPGA build wrote (appfpgaresults.cpp
// keeps them). Setup's paths, then hold's, worst first, a line each: its
// slack (in the error ink when it fails), its logic levels, how its delay
// is split between logic and routing, where it starts and ends, and its
// clock. Enter on a path opens its hops (and closes them); Enter on a hop,
// or gd on any line, goes to its place in the sources (yosys's src where
// nextpnr gives it, else the HDL path map's place for the cell or net); g w
// adds the path's registers to the waves; g s shows the schematic's gate
// view as a cone back from where the path ends; g f draws the path on the
// floorplan (appfloorplan.cpp); g v draws it from the netlist the vendor's
// tool made (appnetlist.cpp). A chip flow's cells are only numbered
// (_1310_): each is shown and followed by the signal it holds, where that
// is known (asicflow.hpp).
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

#include "appfpgaresults.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "hdlindex.hpp"
#include "look.hpp"
#include "netlist.hpp"
#include "textbox.hpp"
#include "timingpaths.hpp"
#include "vim.hpp"

namespace blit {

namespace {

std::string ns(double v, bool sign) {
    char b[32];
    std::snprintf(b, sizeof b, sign ? "%+.3f" : "%.3f", v);
    return b;
}

// A name as the sources would have it: a bus's bit off ("n[1]" is n).
std::string unbit(std::string s) {
    if (s.starts_with('\\')) s.erase(0, 1);
    if (const size_t b = s.find('['); b != std::string::npos && b > 0) s.resize(b);
    return s;
}

// A path's end as it is shown: its signal first, where its cell only has a number.
std::string shown(const std::string& pin, const std::string& signal) {
    if (signal.empty() || pin.find("$_") != std::string::npos) return signal.empty() ? pin : signal;
    return signal + " (" + pin + ")";
}
// What it is in the sources.
std::string sought(const std::string& pin, const std::string& signal) { return signal.empty() ? timing_cell(pin) : signal; }

}  // namespace

struct FpgaResultsFeature::TimingUi {
    u64 doc = 0;
    std::string source;  // what they were read from ("timing.rpt", "the last run of Implement")
    std::string dir;     // where its sources' names are from
    std::string design;  // the layout they are of (a chip flow's stage's; "": the last build's)
    bool from_run = false;
    std::vector<TimingPath> paths;
    std::vector<bool> open;
    struct Row {
        i32 path = -1, hop = -1;  // (-1 -1: a heading)
    };
    std::vector<Row> rows;
    bool g = false;
};

// "Show the timing paths": the report in front's, else the last FPGA build's.
void FpgaResultsFeature::timing_show() {
    Doc* d = docs_.front_doc();
    if (d && !d->term && !d->ed.path.empty() && !(timingui_ && d->id == timingui_->doc)) {
        const std::string text = d->ed.buf.text(0, std::min<u64>(d->ed.buf.size(), 64u << 20));
        std::vector<TimingPath> paths = timing_paths(text);
        if (!paths.empty()) {
            const std::string path = full_path(d->ed.path);
            return timing_set(std::move(paths), path.substr(path.rfind('/') + 1), path.substr(0, path.rfind('/')), false);
        }
    }
    std::string name, dir;
    std::vector<TimingPath> paths;
    if (last_paths(&paths, &name, &dir)) return timing_set(std::move(paths), "the last run of " + name, dir, true);
    // (A build blit did not run itself, as the FPGA template's make bit:
    // the timing report it wrote, the newest of build/'s and a Vivado
    // project's routed run's. Here or on another machine.)
    if (const std::string* root = workspace_.open_folder()) {
        std::vector<std::string> reports;
        auto look = [&](const std::string& folder, auto want) {
            for (const FsEntry& e : fs_list(folder))
                if (!e.dir && want(e.name)) reports.push_back(folder + "/" + e.name);
        };
        look(*root + "/build", [](const std::string& n) { return n.ends_with(".rpt") && n.find("timing") != std::string::npos; });
        for (const FsEntry& e : fs_list(*root))
            if (e.dir && e.name.ends_with(".runs")) look(*root + "/" + e.name + "/impl_1", [](const std::string& n) { return n.ends_with("_timing_summary_routed.rpt"); });
        // (Of those the last build wrote, within two minutes of the newest, the
        // summary first: report_timing_summary's has the worst paths.)
        std::vector<std::pair<i64, std::string>> by_time;
        for (std::string& r : reports) by_time.emplace_back(fs_stamp(r), std::move(r));
        std::ranges::stable_sort(by_time, std::ranges::greater{}, &std::pair<i64, std::string>::first);
        const auto older = std::ranges::find_if(by_time, [&](const auto& r) { return r.first < by_time.front().first - 120'000'000'000; });
        std::stable_partition(by_time.begin(), older, [](const auto& r) { return r.second.find("summary", r.second.rfind('/')) != std::string::npos; });
        reports.clear();
        for (auto& [when, r] : by_time) reports.push_back(std::move(r));
        for (const std::string& r : reports) {
            std::string text;
            if (!fs_read(r, &text, 64u << 20)) continue;
            std::vector<TimingPath> found = timing_paths(text);
            if (found.empty()) continue;
            return timing_set(std::move(found), r.substr(r.rfind('/') + 1), r.substr(0, r.rfind('/')), false);
        }
    }
    status_.notify("No timing paths: open a timing report (report_timing, report_checks, nextpnr's --report JSON), or run the build", 1);
}

void FpgaResultsFeature::timing_set(std::vector<TimingPath> paths, const std::string& source, const std::string& dir, bool from_run, const std::string& design) {
    if (!timingui_) timingui_ = std::make_shared<TimingUi>();
    TimingUi& u = *timingui_;
    u.paths = std::move(paths);
    u.open.assign(u.paths.size(), false);
    u.source = source, u.dir = dir, u.design = design, u.from_run = from_run;
    u.g = false;
    Doc* d = panels_.view_open(&u.doc, "Timing");
    d->no_numbers = true;
    timing_fill(0);
}

// A new FPGA build's paths: the tab, if it shows a run's, shows these.
void FpgaResultsFeature::timing_run_ended() {
    if (!timingui_ || !timingui_->from_run || !panels_.tab_open(timingui_->doc)) return;
    std::string name, dir;
    std::vector<TimingPath> paths;
    if (!last_paths(&paths, &name, &dir)) return;
    TimingUi& u = *timingui_;
    u.paths = std::move(paths);
    u.open.assign(u.paths.size(), false);
    u.source = "the last run of " + name, u.dir = dir;
    timing_fill(-1);
}

void FpgaResultsFeature::timing_fill(i64 line) {
    TimingUi& u = *timingui_;
    Doc* d = docs_.find_doc(u.doc);
    if (!d) return;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto add = [&](std::string_view s, u8 st) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += s;
    };
    u.rows.clear();
    d->title = "Timing: " + u.source;
    // (Columns: the start and end points as wide as the widest, to 40
    // cells, a longer name cut in its middle; a heading over them, the
    // bar's legend after it.)
    u32 from_w = 4, to_w = 2;
    for (const TimingPath& p : u.paths) from_w = std::max(from_w, width_of(shown(p.from, p.from_signal))), to_w = std::max(to_w, width_of(shown(p.to, p.to_signal)));
    from_w = std::min<u32>(from_w, 40), to_w = std::min<u32>(to_w, 40);
    auto fit = [](std::string_view s, u32 cols) {  // (cut in its middle, padded to cols)
        std::string out(s);
        if (width_of(s) > cols && cols >= 5) {
            out = fit_text(s, cols - cols / 2);
            out.resize(out.size() - 3);  // (its ellipsis: one put in the middle)
            out += fit_text(s, cols / 2 + 1, true);
        }
        const u32 w = width_of(out);
        return w < cols ? out + std::string(cols - w, ' ') : out;
    };
    if (!u.paths.empty()) {
        add(fit("  Slack", 15) + fit("Logic/Route", 12) + " Logic  Route  Delay  Needs  " + fit("Levels", 11) + fit("From", from_w + 3) + fit("To", to_w + 2) + "Clock", 4);
        add("    (\xE2\x96\x88 logic \xE2\x96\x91 routing, in ns)\n", 4);
        u.rows.push_back({});
    }
    enum { kSetup, kHold, kUntimed };
    const auto group_of = [](const TimingPath& p) { return !p.timed ? kUntimed : p.setup ? kSetup : kHold; };
    for (const auto group : {kSetup, kHold, kUntimed}) {
        size_t n = 0, failing = 0;
        for (const TimingPath& p : u.paths)
            if (group_of(p) == group) n += 1, failing += p.has_slack && p.slack < 0;
        if (n == 0) continue;
        if (u.rows.size() > 1) add("\n", 0), u.rows.push_back({});
        add(group == kSetup ? "Setup" : group == kHold ? "Hold" : "Not constrained", 3);
        add(" \xC2\xB7 " + std::to_string(n) + (n == 1 ? " path" : " paths") + (failing ? ", " + std::to_string(failing) + " failing" : std::string()) + (group == kUntimed ? ", with a delay but none to keep to" : "") + "\n", 4);
        u.rows.push_back({});
        for (size_t i = 0; i < u.paths.size(); ++i) {
            const TimingPath& p = u.paths[i];
            if (group_of(p) != group) continue;
            add(u.open[i] ? "\xE2\x96\xBE " : "\xE2\x96\xB8 ", 4);
            const std::string slack = p.has_slack ? ns(p.slack, true) : p.timed ? "?" : "-";
            // (the clock it is timed by; one with none, its delay)
            const std::string last = p.timed ? p.group : (p.setup ? "at most " : "at least ") + ns(p.delay, false) + " ns";
            add(std::string(std::max<size_t>(0, 8 - std::min<size_t>(8, slack.size())), ' ') + slack, p.has_slack && p.slack < 0 ? 2 : 0);
            add(" ns  ", 4);
            // (its delay as logic and routing: ten cells, the logic's share solid)
            const double all = p.logic + p.route;
            const int solid = all > 0 ? static_cast<int>(std::lround(10 * p.logic / all)) : 0;
            std::string bar;
            for (int k = 0; k < 10; ++k) bar += k < solid ? "\xE2\x96\x88" : "\xE2\x96\x91";
            add(bar, 3);
            // (the same in ns, then the whole delay, and the time the path may take)
            const auto cell = [&](bool known, double v) { const std::string s = known ? ns(v, false) : "-"; return std::string(s.size() < 7 ? 7 - s.size() : 1, ' ') + s; };
            const bool split = all > 0 || p.delay > 0;
            add(" " + cell(split, p.logic) + cell(split, p.route) + cell(split, p.delay > 0 ? p.delay : all) + cell(p.has_requirement, p.requirement), 0);
            add("  " + fit((p.levels < 10 ? " " : "") + std::to_string(p.levels) + (p.levels == 1 ? " level" : " levels"), 9) + "  ", 4);
            std::string to = fit(shown(p.to, p.to_signal), to_w);
            if (last.empty())
                while (to.ends_with(' ')) to.pop_back();
            add(fit(shown(p.from, p.from_signal), from_w) + " \xE2\x86\x92 " + to, 0);
            if (!last.empty()) add("  " + last, 4);
            add("\n", 0);
            u.rows.push_back({static_cast<i32>(i), -1});
            if (!u.open[i]) continue;
            for (size_t h = 0; h < p.hops.size(); ++h) {
                const TimingHop& hp = p.hops[h];
                add("      " + ns(hp.incr, true) + "  ", 0);
                add(ns(hp.at, false) + "  ", 4);
                add(hp.name, hp.net ? 4 : 0);
                if (!hp.signal.empty() && hp.name.find(hp.signal) == std::string::npos) add("  " + hp.signal, 0);
                if (!hp.type.empty()) add("  " + hp.type, 4);
                if (!hp.source.empty()) add("  " + hp.source, 4);
                add("\n", 0);
                u.rows.push_back({static_cast<i32>(i), static_cast<i32>(h)});
            }
        }
    }
    if (u.rows.empty()) {
        add("No paths", 4);
        u.rows.push_back({});
    }
    d->style_bits[2] = kInkDiagnostic << kCellInkShift;
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), line, 2);
}

void FpgaResultsFeature::timing_worst(bool setup, const std::string& clock) {
    if (!timingui_) return;
    TimingUi& u = *timingui_;
    const i32 which = timing_worst_of(u.paths, setup, clock);
    if (which < 0) return;
    u.open[static_cast<size_t>(which)] = true;
    timing_fill(-1);
    for (size_t l = 0; l < u.rows.size(); ++l)
        if (u.rows[l].path == which && u.rows[l].hop < 0) return timing_fill(static_cast<i64>(l));
}

bool FpgaResultsFeature::timing_doc(const Doc& d) const { return timingui_ && timingui_->doc && d.id == timingui_->doc; }

// The sources' place of a path's line (its end) or of a hop.
void FpgaResultsFeature::timing_go(i32 path, i32 hop) {
    TimingUi& u = *timingui_;
    const TimingPath& p = u.paths[static_cast<size_t>(path)];
    const TimingHop* h = hop >= 0 ? &p.hops[static_cast<size_t>(hop)] : nullptr;
    if (!h)  // (the path: where it ends, by the last hop the tool gave a place for, else its end's cell)
        for (auto it = p.hops.rbegin(); it != p.hops.rend(); ++it)
            if (!it->source.empty()) {
                h = &*it;
                break;
            }
    std::string file;
    u32 line = 0, col = 0;
    if (h && !h->source.empty() && netlist_src(h->source, &file, &line, &col)) {
        if (!file.starts_with('/')) file = u.dir + "/" + file;
        docs_.go_to(file, line, col);
        return;
    }
    if (h) return hdl_tools_.hdl_go_path(h->net ? unbit(h->name) : h->signal.empty() ? timing_cell(h->name) : unbit(h->signal));
    hdl_tools_.hdl_go_path(p.to_signal.empty() ? timing_cell(p.to) : unbit(p.to_signal));
}

// The registers a path's line (or a hop) names, added to the waves.
void FpgaResultsFeature::timing_waves(i32 path, i32 hop) {
    timing_waves(timingui_->paths[static_cast<size_t>(path)], hop);
}

// (The path itself: other paths may be in the tab by the time the design is read.)
void FpgaResultsFeature::timing_waves(const TimingPath& p, i32 hop) {
    if (hdl_tools_.hdl_wait_far([this, p, hop] { timing_waves(p, hop); })) return;
    std::vector<std::string> names;
    if (hop >= 0) {
        const TimingHop& h = p.hops[static_cast<size_t>(hop)];
        names.push_back(h.net ? h.name : sought(h.name, h.signal));
    } else {
        names = {sought(p.from, p.from_signal), sought(p.to, p.to_signal)};
        for (const TimingHop& h : p.hops)  // (nextpnr's: the nets the sources name)
            if (h.net && !h.source.empty()) names.push_back(h.name);
    }
    const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
    if (!ix) return status_.notify("No Verilog sources found: no file list (files.f) in the working folder", 1);
    std::vector<std::pair<std::string, std::string>> added;
    for (const std::string& n : names) {
        HdlPlace at;
        HdlPathSignal sig;
        if (!hdl_path_place(*ix, unbit(n), &at, nullptr, &sig) || sig.name.empty()) continue;
        std::pair<std::string, std::string> s{std::move(sig.module), std::move(sig.name)};
        if (std::ranges::find(added, s) != added.end()) continue;
        added.push_back(s);
        hdl_tools_.hdl_wave_add(s.first, s.second);
    }
    if (added.empty()) status_.notify("No register of the path is a signal of the sources", 1);
}

// The gate view of the schematic, a cone back from where the path (or the hop) is.
void FpgaResultsFeature::timing_schematic(i32 path, i32 hop) {
    TimingUi& u = *timingui_;
    const TimingPath& p = u.paths[static_cast<size_t>(path)];
    std::string at;
    if (hop >= 0) {
        const TimingHop& h = p.hops[static_cast<size_t>(hop)];
        at = h.net ? h.name : sought(h.name, h.signal);
    } else {
        at = sought(p.to, p.to_signal);
        for (auto it = p.hops.rbegin(); it != p.hops.rend(); ++it)  // (nextpnr's cells are its own: the last net the sources name)
            if (it->net && !it->source.empty()) {
                at = it->name;
                break;
            }
    }
    hdl_tools_.schematic_open(false, unbit(at));
}

// Keys in the tab: Enter opens a path or goes to a hop's place; gd, g w, g s.
bool FpgaResultsFeature::timing_key(const SDL_KeyboardEvent& k) {
    if (!docs_.front_doc() || !timing_doc(*docs_.front_doc()) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT))) return false;
    if (!panels_.view_keys()) return false;
    TimingUi& u = *timingui_;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    Editor& ed = docs_.front_doc()->ed;
    const u64 line = ed.buf.line_of(ed.cursor());
    const TimingUi::Row row = line < u.rows.size() ? u.rows[line] : TimingUi::Row{};
    if (u.g) {
        u.g = false;
        panels_.key_taken();
        if (shift) return true;
        if (k.key == SDLK_G) {  // (gg: the top, as anywhere)
            ed.move_to(0, false);
            docs_.cursor_shown();
        }
        if (row.path < 0) return true;
        if (k.key == SDLK_D) timing_go(row.path, row.hop);
        if (k.key == SDLK_W) timing_waves(row.path, row.hop);
        if (k.key == SDLK_S) timing_schematic(row.path, row.hop);
        if (k.key == SDLK_F) hdl_tools_.floorplan_path(static_cast<size_t>(row.path));
        if (k.key == SDLK_V) hdl_tools_.netlist_path(static_cast<size_t>(row.path));
        return true;
    }
    if (k.key == SDLK_G && !shift) {
        u.g = true;
        panels_.key_taken();
        return true;
    }
    // F8 (Shift+F8 back): the next path that fails, opened, the cursor on it.
    if (k.key == SDLK_F8) {
        panels_.key_taken();
        const i32 n = static_cast<i32>(u.paths.size());
        const i32 from = row.path >= 0 ? row.path : shift ? n : -1;
        for (i32 step = 1; step <= n; ++step) {
            const i32 p = ((from + (shift ? -step : step)) % n + n) % n;
            const TimingPath& tp = u.paths[static_cast<size_t>(p)];
            if (!tp.has_slack || tp.slack >= 0) continue;
            u.open[static_cast<size_t>(p)] = true;
            timing_fill(-1);
            for (size_t l = 0; l < u.rows.size(); ++l)
                if (u.rows[l].path == p && u.rows[l].hop < 0) {
                    ed.move_to(ed.buf.line_start(l), false);
                    docs_.cursor_shown();
                    break;
                }
            return true;
        }
        status_.notify("No path fails timing");
        return true;
    }
    // Right (l) opens a path's hops, Left (h) closes them, the cursor on the path.
    if (!shift && row.path >= 0 && (k.key == SDLK_RIGHT || k.key == SDLK_L || k.key == SDLK_LEFT || k.key == SDLK_H)) {
        const bool open = k.key == SDLK_RIGHT || k.key == SDLK_L;
        const size_t p = static_cast<size_t>(row.path);
        if (open && (row.hop >= 0 || u.open[p])) return false;  // (along the line, as anywhere)
        panels_.key_taken();
        u.open[p] = open;
        timing_fill(-1);
        for (size_t l = 0; l < u.rows.size(); ++l)
            if (u.rows[l].path == row.path && u.rows[l].hop < 0) {
                ed.move_to(ed.buf.line_start(l), false);
                docs_.cursor_shown();
                break;
            }
        return true;
    }
    if ((k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) || shift || row.path < 0) return false;
    panels_.key_taken();
    if (row.hop >= 0) {
        timing_go(row.path, row.hop);
        return true;
    }
    u.open[static_cast<size_t>(row.path)] = !u.open[static_cast<size_t>(row.path)];
    timing_fill(static_cast<i64>(line));
    return true;
}

std::string FpgaResultsFeature::timing_design(std::string* dir) const {
    if (!timingui_ || !panels_.tab_open(timingui_->doc)) return {};
    *dir = timingui_->dir;
    return timingui_->design;
}

std::vector<TimingPath> FpgaResultsFeature::timing_now() const {
    if (timingui_ && panels_.tab_open(timingui_->doc)) return timingui_->paths;
    std::string name, dir;
    std::vector<TimingPath> paths;
    (void)last_paths(&paths, &name, &dir);  // (none: none)
    return paths;
}

std::string FpgaResultsFeature::timing_dump() {
    if (!timingui_) return "no paths";
    const Doc* d = docs_.find_doc(timingui_->doc);
    if (!d) return "no tab";
    std::string t = d->title + " | " + d->ed.buf.text(0, d->ed.buf.size());
    for (size_t at = 0; (at = t.find('\n', at)) != std::string::npos;) t.replace(at, 1, " | ");
    return t;
}

}  // namespace blit

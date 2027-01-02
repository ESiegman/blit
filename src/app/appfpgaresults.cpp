// What an FPGA build came to (native-fpga.md 6.2). A task whose run is an
// FPGA build (its kind "synthesis", a command that runs Vivado, yosys,
// nextpnr, Radiant or Diamond, or output that gave a design's timing) has,
// as it ends, its output and the reports it wrote (here, or on the
// project's machine by its find: .rpt, .twr, .mrp, nextpnr's --report
// JSON, yosys's stat) read on a worker (fpgaresults.hpp): its timing and
// the resources it used, set against the task's run before, go on its
// row ("WNS +0.412 ns (+0.100), ... · LUT 41% (+120), FF 18%"), and "Show
// the run's results" shows them whole in the Docs tab. What each task's
// last run came to is kept in blit's cache, so the first run after a start
// is set against the last one before it; and each run's numbers, with what
// each module used (the files that say it: moduleuse.hpp), are kept in the
// project's state.db at the commit of the sources it read, as they were
// when it began (appfpgakeep.hpp), for "Show utilization by module" and
// "Show utilization and timing by commit" (appfpgause.cpp).
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#include "appfpgakeep.hpp"
#include "appfpgaresults.hpp"
#include "asicflow.hpp"
#include "doc.hpp"
#include "floorplan.hpp"
#include "fpgaresults.hpp"
#include "fsio.hpp"
#include "accepted.hpp"
#include "moduleuse.hpp"
#include "remote.hpp"
#include "reportrows.hpp"
#include "rowtable.hpp"
#include "runfeed.hpp"
#include "simrun.hpp"
#include "termtabs.hpp"
#include "threadstart.hpp"
#include "timingpaths.hpp"
#include "wake.hpp"

namespace blit {

// A Results page: its text, the rows of each table in it, and where in the
// reports, in the folder `dir`, each row was read; and what its entries
// open: the run's worst paths (said to be from `source`, with the layout
// `design` where that is known), its terminal (its problems'), and whether
// each module's use of a kind is known.
struct FpgaPage {
    std::string text, dir;
    std::vector<ReportTable> tables;
    std::map<std::string, FpgaPlace> places;
    std::vector<TimingPath> paths;
    std::string source, design;
    u64 term = 0;  // (0: no run of blit's)
    std::array<bool, kUseKinds> modules{};
};

namespace {

i64 wall_now() { return static_cast<i64>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count()); }

// A run whose results are to be read: its terminal, its task (key and
// name), where it ran and when it started, its problems, and its output.
struct FpgaLook {
    u64 term = 0;
    std::string key, name, dir;
    std::string root;  // (the project's: its numbers kept at its commit, runfeed.hpp)
    i64 started = 0;
    u32 errors = 0, warnings = 0;
    std::string output;
    bool begins = false;  // (it has begun, not ended: its sources read as they are, and kept for its end)
};

struct FpgaRead {
    u64 term = 0;
    std::string key, name, dir, words;
    FpgaPage page;
    std::vector<TimingPath> paths;  // (the worst paths of the newest report that had them)
    std::string placed, routed;     // (nextpnr's pictures of the design placed and routed, as kept in blit's cache)
    std::string design;             // (the placed design itself, where the tool wrote one: floorplan.hpp)
    bool run_kept = false;       // (in the project's state.db)
    std::shared_ptr<const FlowRun> flow;  // (a chip flow's run: asicflow.hpp)
};

bool is_svg(std::string_view name) { return name.ends_with(".svg"); }

// What of the page has something to open. (Good while `p` is.)
FpgaOpens opens_of(const FpgaPage& p) {
    return [&p](std::string_view what) {
        const size_t colon = std::min(what.find(':'), what.size());
        const std::string_view kind = what.substr(0, colon), of = what.substr(std::min(colon + 1, what.size()));
        if (kind == "setup" || kind == "hold") return timing_worst_of(p.paths, kind == "setup", of) >= 0;
        if (kind == "rule") return p.places.contains(std::string(what)) || p.places.contains(std::string(of));
        if (kind == "module") return true;  // (the sources are asked when it is opened)
        if (kind == "errors" || kind == "warnings") return p.term != 0;
        for (size_t k = 0; kind == "use" && k < kUseKinds; ++k)
            if (use_kind_name(static_cast<UseKind>(k)) == of) return p.modules[k];
        return false;
    };
}

constexpr size_t kMostFiles = 64;  // the newest of those written, read at most

// Where a task's last results are kept (and the ones before them).
std::string kept_path(const FpgaLook& l) { return cache_dir() + "/results/" + std::to_string(std::hash<std::string>{}(l.dir + "\n" + l.key)) + ".json"; }

// A worker's call: the run's output and the files it wrote read, set against what was kept, and kept in their place.
FpgaRead read_results(const FpgaLook& l, SourceState sources) {
    FpgaRead out;
    out.term = l.term, out.key = l.key, out.name = l.name, out.dir = l.dir, out.page.dir = l.dir, out.page.term = l.term;
    FpgaResults r;
    r.errors = l.errors, r.warnings = l.warnings;
    r.when = wall_now();
    const bool said = !l.output.empty() && fpga_results_take({}, l.output, &r);
    ModuleUse modules;
    modules_take(l.output, &modules);
    const i64 ago = std::max<i64>(0, wall_now() - l.started);
    std::string host, there;
    std::vector<SimDump> found;
    if (split_remote(l.dir, &host, &there)) {
        std::string listed;
        if (fs_run(l.dir, files_written_command(ago, {"*.rpt", "*.twr", "*.mrp", "*.json", "*.txt", "*.summary", "*.log", "*.stat", "*.utilization", "*.floorplan"}), &listed, 20'000))
            found = sim_find_read(listed, ago);
    } else {
        found = files_written_here(l.dir, l.started - 2, fpga_results_file);
    }
    // (A chip flow's run: its own stages and reports, not whichever files are newest.)
    if (const std::vector<FlowPlace> flows = asic_runs_in(l.dir, found); !flows.empty()) {
        auto run = std::make_shared<FlowRun>(asic_run_read(flows.front(), l.root.empty() ? l.dir : l.root));
        r = {};
        r.errors = l.errors, r.warnings = l.warnings;
        flow_results(*run, &r);
        r.when = wall_now();
        out.paths = flow_paths(*run);
        out.design = flow_design(*run);
        out.flow = std::move(run);
        found.clear();
    }
    if (found.size() > kMostFiles) found.resize(kMostFiles);
    // (oldest first: of two of the same stage, the newer's taken)
    for (auto it = found.rbegin(); it != found.rend(); ++it) {
        std::string text;
        // (A placed design may be far larger than a report: told by its start.)
        std::string why;
        if (fs_read_range(l.dir + "/" + it->path, 0, 64 << 10, 64 << 10, &text, &why, {}) && floorplan_file(it->path, text)) {
            out.design = l.dir + "/" + it->path;
            continue;
        }
        if (!fs_read(l.dir + "/" + it->path, &text, kNetlistBytes)) continue;
        if (modules_take(text, &modules) && it->path.ends_with(".json") && yosys_netlist_is(text)) continue;  // (a netlist: nothing else in it)
        if (text.size() > (64u << 20)) continue;
        if (fpga_results_take(it->path, text, &r)) fpga_results_places(it->path, text, r, &out.page.places);
        if (std::vector<TimingPath> p = timing_paths(text); !p.empty()) out.paths = std::move(p);
    }
    // (nextpnr's --placed-svg and --routed-svg, the newest of each: copied into blit's cache, to be shown as pictures)
    {
        std::vector<SimDump> svgs;
        if (split_remote(l.dir, &host, &there)) {
            std::string listed;
            if (fs_run(l.dir, files_written_command(ago, {"*.svg"}), &listed, 20'000)) svgs = sim_find_read(listed, ago);
        } else {
            svgs = files_written_here(l.dir, l.started - 2, is_svg);
        }
        const std::string base = cache_dir() + "/fpga/" + std::to_string(std::hash<std::string>{}(l.dir + "\n" + l.key));
        for (const SimDump& s : svgs) {
            const std::string leaf = s.path.substr(s.path.rfind('/') + 1);
            const bool routed = leaf.find("rout") != std::string::npos;
            std::string& into = routed ? out.routed : out.placed;
            std::string text, err;
            if (!into.empty() || !fs_read(l.dir + "/" + s.path, &text, 256u << 20) || text.find("<svg") == std::string::npos) continue;
            const std::string kept = base + (routed ? "-routed.svg" : "-placed.svg");
            if (fs_mkdirs(cache_dir() + "/fpga", &err) && fs_write(kept, text, &err)) into = kept;
        }
    }
    if (!is_remote(l.root)) out.run_kept = fpga_run_keep(l.root, l.name, std::move(sources), r, modules);
    if (out.flow) out.words = out.flow->failed ? flow_run_words(*out.flow) : std::string();
    if (r.empty()) return out;
    if (said && !out.flow) r.from.insert(r.from.begin(), "the run's output");
    const std::string kept = kept_path(l);
    std::string was_text, err;
    FpgaResults was;
    const bool before = fs_read(kept, &was_text) && fpga_results_parse(was_text, &was) && !was.empty();
    if (fs_mkdirs(cache_dir() + "/results", &err)) {
        if (before) (void)fs_write(kept.substr(0, kept.size() - 5) + ".before.json", was_text, &err);  // (a cache, as below)
        (void)fs_write(kept, fpga_results_json(r), &err);  // (a cache, for "what changed since": the results are shown either way)
    }
    feed_keep_metrics(l.root, fpga_results_metrics(r, l.name));  // (its numbers at the commit: "what changed")
    if (out.words.empty()) out.words = fpga_results_words(r, before ? &was : nullptr);  // (a flow that failed: where)
    out.page.paths = out.paths, out.page.source = "the last run of " + l.name;
    if (out.run_kept && !modules.empty()) out.page.modules = modules.has;
    out.page.text = fpga_results_markdown(r, before ? &was : nullptr, "Results: " + l.name, &out.page.tables, opens_of(out.page));
    return out;
}

}  // namespace

struct FpgaResultsFeature::FpgaUi {
    std::mutex mu;
    std::condition_variable_any cv;
    std::deque<FpgaLook> looks;  // (mu)
    std::vector<FpgaRead> read;  // (mu)
    bool busy = false;       // (mu) a run's being read
    std::vector<FpgaLook> ended;  // runs ended, their output still to be taken from their terminals
    std::map<std::string, std::pair<std::string, FpgaPage>> pages;  // each task's last results: its name, and the page
    std::pair<std::string, FpgaPage> found;  // (the page of the reports in the project, shown last: as those)
    struct Paths {
        std::string name, dir;
        std::vector<TimingPath> paths;
    };
    std::map<std::string, Paths> paths;  // each task's last worst paths
    struct Pictures {
        std::string name, placed, routed;
    };
    std::map<std::string, Pictures> pictures;  // each task's last placed and routed pictures (kept copies)
    std::map<std::string, std::pair<std::string, std::string>> designs;  // each task's last placed design, and the folder it ran in
    u64 builds = 0;    // those ended
    std::shared_ptr<const FlowRun> flow;  // the last chip flow's
    u64 flows = 0, flow_term = 0;         // (how many there were, and its terminal)
    std::string last;  // the task whose results came last
    std::string open;  // the task whose next results are opened as they come (open_when_read)
    u64 kept = 0;  // (runs_kept)
    std::jthread worker;  // (last: it stops first)

    FpgaUi() {
        worker = jthread_start([this](std::stop_token st) {
            std::map<u64, std::pair<i64, SourceState>> began;  // (by its terminal: when, and its sources then)
            for (;;) {
                FpgaLook l;
                {
                    std::unique_lock lock(mu);
                    cv.wait(lock, st, [&] { return !looks.empty(); });
                    if (st.stop_requested()) return;
                    l = std::move(looks.front());
                    looks.pop_front();
                    busy = true;
                }
                if (l.begins) {
                    began[l.term] = {l.started, run_sources(l.dir, l.started, st)};
                    std::lock_guard lock(mu);
                    busy = false;
                    continue;
                }
                // (Not seen as it began, as a make that turned out to be an
                // FPGA build: its sources now, where nothing changed since.)
                const auto b = began.find(l.term);
                const bool seen = b != began.end() && b->second.first == l.started;
                SourceState sources = seen ? std::move(b->second.second) : run_sources(l.dir, l.started, st);
                if (b != began.end()) began.erase(b);
                FpgaRead r = read_results(l, std::move(sources));
                {
                    std::lock_guard lock(mu);
                    read.push_back(std::move(r));
                    busy = false;
                }
                post_wake(Wake::kResults);
            }
        });
    }
    ~FpgaUi() {
        worker.request_stop();
        cv.notify_all();
    }
    void ask(FpgaLook l) {
        {
            std::lock_guard lock(mu);
            looks.push_back(std::move(l));
        }
        cv.notify_all();
    }
};

// A task's run has begun: if it is an FPGA build (said, seen from its
// command, or its last run's results are kept), its sources are noted.
void FpgaResultsFeature::began(u64 term, const std::string& key, const std::string& kind, const std::string& cmd, const std::string& dir, i64 started) {
    if (is_remote(dir) || !(kind == "synthesis" || kind.empty())) return;
    FpgaLook l;
    l.term = term, l.key = key, l.dir = dir, l.started = started, l.begins = true;
    if (kind.empty() && fpga_tool(cmd).empty() && asic_flow_tool(cmd).empty() && fs_kind(kept_path(l)) != 1) return;
    if (!fpgaui_) fpgaui_ = std::make_shared<FpgaUi>();
    fpgaui_->ask(std::move(l));
}

u64 FpgaResultsFeature::runs_kept() const { return fpgaui_ ? fpgaui_->kept : 0; }

// An FPGA build has ended (build_ended): read once what its terminal says
// can be taken (fpga_sync, on the loop's next turn).
void FpgaResultsFeature::ended(u64 term, const std::string& key, const std::string& name, const std::string& dir, i64 started, u32 errors, u32 warnings) {
    accepted_looks().over("Vivado", errors == 0);  // (what it said is all there is: appfpgamsg.cpp)
    if (!fpgaui_) fpgaui_ = std::make_shared<FpgaUi>();
    FpgaLook l;
    l.term = term, l.key = key, l.name = name, l.dir = dir, l.started = started, l.errors = errors, l.warnings = warnings;
    l.root = feed_root(dir, workspace_.open_folder());
    fpgaui_->ended.push_back(std::move(l));
    post_wake(Wake::kResults);
}

// The runs that ended handed to the worker with their output; what it read put on their rows.
void FpgaResultsFeature::sync() {
    if (!fpgaui_) return;
    for (FpgaLook& l : std::exchange(fpgaui_->ended, {})) {
        TermLines lines;
        if (const Doc* d = docs_.find_doc(l.term); d && d->term && panels_.term_lines(*d, &lines)) l.output = std::move(lines.text);
        fpgaui_->ask(std::move(l));
    }
    std::vector<FpgaRead> got;
    {
        std::lock_guard lock(fpgaui_->mu);
        got.swap(fpgaui_->read);
    }
    for (FpgaRead& r : got) {
        fpgaui_->kept += r.run_kept;
        if (!r.placed.empty() || !r.routed.empty()) {
            FpgaUi::Pictures& p = fpgaui_->pictures[r.key];
            p.name = r.name;
            if (!r.placed.empty()) p.placed = r.placed;
            if (!r.routed.empty()) p.routed = r.routed;
            fpgaui_->last = r.key;
        }
        ++fpgaui_->builds;
        if (r.flow) fpgaui_->flow = r.flow, fpgaui_->flow_term = r.term, ++fpgaui_->flows;
        if (!r.design.empty()) fpgaui_->designs[r.key] = {r.design, r.dir}, fpgaui_->last = r.key;
        const bool open = !fpgaui_->open.empty() && fpgaui_->open == r.name;
        if (open) fpgaui_->open.clear();
        if (!r.paths.empty()) {  // (a run may write a timing report and nothing else)
            fpgaui_->paths[r.key] = {r.name, r.dir, std::move(r.paths)};
            fpgaui_->last = r.key;
            timing_run_ended();
        }
        if (r.words.empty()) continue;
        const std::string title = "Results: " + r.name;
        const PageTables tables = tables_of(title, r.page);
        if (open) panels_.open_page_tables(title, r.page.text, tables);
        build_.build_results(r.term, r.words);
        if (r.page.text.empty()) continue;  // (a flow that failed before it measured anything)
        if (fpgaui_->found.first == r.name) fpgaui_->found = {};
        pages_.docs_replace(title, r.page.text, tables);  // (its page, where it is open, made again)
        fpgaui_->pages[r.key] = {r.name, std::move(r.page)};
        fpgaui_->last = r.key;
    }
}

bool FpgaResultsFeature::last_paths(std::vector<TimingPath>* paths, std::string* name, std::string* dir) const {
    if (!fpgaui_) return false;
    auto it = fpgaui_->paths.find(build_.build_chosen());
    if (it == fpgaui_->paths.end()) it = fpgaui_->paths.find(fpgaui_->last);
    if (it == fpgaui_->paths.end()) return false;
    *paths = it->second.paths, *name = it->second.name, *dir = it->second.dir;
    return true;
}

std::string FpgaResultsFeature::design(std::string* dir, u64* builds) const {
    if (builds) *builds = fpgaui_ ? fpgaui_->builds : 0;
    if (!fpgaui_) return {};
    auto it = fpgaui_->designs.find(build_.build_chosen());
    if (it == fpgaui_->designs.end()) it = fpgaui_->designs.find(fpgaui_->last);
    if (it == fpgaui_->designs.end()) return {};
    *dir = it->second.second;
    return it->second.first;
}

void FpgaResultsFeature::open_when_read(const std::string& task) {
    if (!fpgaui_) fpgaui_ = std::make_shared<FpgaUi>();
    fpgaui_->open = task;
}

std::shared_ptr<const FlowRun> FpgaResultsFeature::flow(u64* flows, u64* term) const {
    *flows = fpgaui_ ? fpgaui_->flows : 0, *term = fpgaui_ ? fpgaui_->flow_term : 0;
    return fpgaui_ ? fpgaui_->flow : nullptr;
}

// The rows of a page's tables for the table tab. Enter on one: a clock or an
// instance where the design declares it, else the line of the report that has
// what the row says.
PageTables FpgaResultsFeature::tables_of(const std::string& title, const FpgaPage& page) {
    auto out = std::make_shared<std::vector<TableRows>>();
    const auto places = std::make_shared<const std::map<std::string, FpgaPlace>>(page.places);
    for (const ReportTable& of : page.tables) {
        TableRows t = rows_of(of, title + " \xC2\xB7 " + of.name);
        if (of.header.front() == "Of") t.sort.clear();  // (one row, and its change)
        const bool design = of.header.front() == "Clock" || of.header.front() == "Instance";
        const std::string changed = of.header.front() == "Of" ? of.rows.front().front() : std::string();
        t.enter = [this, places, design, changed, dir = page.dir](u64, u32, const std::vector<std::string>& cells) {
            const auto at = places->find(changed.empty() ? cells[0] : changed);  // (its change: where the figure is)
            const std::string file = at == places->end() ? std::string() : dir + "/" + at->second.file;
            const u32 line = at == places->end() ? 0 : at->second.line;
            if (design) return hdl_tools_.hdl_go_path(cells[0], file, line);
            if (!line) return status_.notify(cells[0] + ": read from the run's output, or the run before had it, so no report here has its line", 1);
            docs_.go_to(file, line, 1);
        };
        out->push_back(std::move(t));
    }
    return out;
}

void FpgaResultsFeature::open_entry(const std::string& page, const std::string& link) {
    const FpgaPage* p = nullptr;
    if (fpgaui_) {
        for (const auto& [key, named] : fpgaui_->pages)
            if ("Results: " + named.first == page && (!p || key == fpgaui_->last)) p = &named.second;
        if ("Results: " + fpgaui_->found.first == page && !fpgaui_->found.second.text.empty()) p = &fpgaui_->found.second;
    }
    // (A newer run may have taken the page's place behind an older one gone back to.)
    const std::string what = p ? fpga_entry_named(link, p->tables) : std::string();
    if (what.empty() || !opens_of(*p)(what)) return status_.notify("That is from an older run: \"Show the run's results\" shows the last one's", 1);
    const size_t colon = std::min(what.find(':'), what.size());
    const std::string kind = what.substr(0, colon), of = what.substr(std::min(colon + 1, what.size()));
    const auto report = [&](const std::string& key, std::string* file) {
        const auto at = p->places.find(key);
        if (at == p->places.end()) return u32{0};
        *file = p->dir + "/" + at->second.file;
        return at->second.line;
    };
    std::string file;
    if (kind == "setup" || kind == "hold") {
        timing_set(p->paths, p->source, p->dir, p->term != 0, p->design);
        timing_worst(kind == "setup", of);
    } else if (kind == "rule") {
        u32 line = report(what, &file);
        if (!line) line = report(of, &file);
        docs_.go_to(file, line, 1);
    } else if (kind == "module") {
        const u32 line = report(of, &file);
        hdl_tools_.hdl_go_path(of, file, line);
    } else if (kind == "use") {
        hdl_tools_.fpga_modules(of);
    } else {
        const std::vector<BuildProblem>& all = build_.build_problems();
        for (size_t i = 0; i < all.size(); ++i)
            if (all[i].severity == (kind == "errors" ? 1 : 2) && build_.build_problem_doc(i) == p->term) {
                panels_.panel_show_problems();
                return panels_.panel_problem_seen(i);
            }
        status_.notify("Its " + kind + " are not in the Problems tab any more: run it again", 1);
    }
}

// "Show the run's results": the Run button's task's last results, else the last FPGA build's, in the Docs tab.
void FpgaResultsFeature::show_results() {
    const auto show = [this](const std::string& name, const FpgaPage& page) { panels_.open_page_tables("Results: " + name, page.text, tables_of("Results: " + name, page)); };
    if (!fpgaui_) fpgaui_ = std::make_shared<FpgaUi>();
    {
        auto it = fpgaui_->pages.find(build_.build_chosen());
        if (it == fpgaui_->pages.end()) it = fpgaui_->pages.find(fpgaui_->last);
        if (it != fpgaui_->pages.end()) return fpgaui_->found = {}, show(it->second.first, it->second.second);
    }
    FpgaPage page;
    const auto keep = [&](const std::string& name) {
        fpgaui_->found = {name, std::move(page)};
        show(name, fpgaui_->found.second);
    };
    // (None blit ran: a chip flow's newest run; else the reports a build left in the project, by make in
    // a terminal or a source at the Tcl console: build/'s, else a Vivado
    // project's runs', the newest of each kind.)
    const std::string root = workspace_.build_root();
    if (const std::vector<FlowPlace> flows = root.empty() ? std::vector<FlowPlace>() : asic_runs(root); !flows.empty()) {
        const FlowRun run = asic_run_read(flows.front(), root);
        FpgaResults r;
        flow_results(run, &r);
        if (!r.empty()) {
            page.dir = root, page.paths = flow_paths(run), page.design = flow_design(run), page.source = run.design + ", run " + run.id;
            page.text = fpga_results_markdown(r, nullptr, "Results: " + run.design + " (" + run.flow + "'s run " + run.id + ")", &page.tables, opens_of(page));
            return keep(run.design);
        }
    }
    if (!root.empty() && !is_remote(root)) {
        std::vector<SimDump> found = files_written_here(root, 0, fpga_results_file);
        std::erase_if(found, [](const SimDump& f) { return !(f.path.ends_with(".rpt") || f.path.ends_with(".twr") || f.path.ends_with(".mrp")) || f.path.find("/.") != std::string::npos; });
        if (found.size() > kMostFiles) found.resize(kMostFiles);
        FpgaResults r;
        ModuleUse modules;
        for (auto it = found.rbegin(); it != found.rend(); ++it) {  // (oldest first: of two of the same stage, the newer's taken)
            std::string text;
            if (!fs_read(root + "/" + it->path, &text, 64u << 20)) continue;
            modules_take(text, &modules);
            if (fpga_results_take(it->path, text, &r)) fpga_results_places(it->path, text, r, &page.places);
            if (std::vector<TimingPath> p = timing_paths(text); !p.empty()) page.paths = std::move(p), page.source = it->path;
        }
        if (!modules.empty()) page.modules = modules.has;
        if (!r.empty()) {
            r.when = found.front().when;
            const std::string name = root.substr(root.rfind('/') + 1);
            page.dir = root;
            page.text = fpga_results_markdown(r, nullptr, "Results: " + name + " (from the reports in the project)", &page.tables, opens_of(page));
            return keep(name);
        }
    }
    status_.notify("No FPGA build's results yet: run its synthesis or place and route", 1);
}

// "Show the placed design", "Show the routed design": nextpnr's picture of
// it from the Run button's task's last run (else the last FPGA build's), in
// a tab of its own (drawn again as the next run writes it).
void FpgaResultsFeature::picture(bool routed) {
    const FpgaUi::Pictures* p = nullptr;
    if (fpgaui_) {
        auto it = fpgaui_->pictures.find(build_.build_chosen());
        if (it == fpgaui_->pictures.end() || (routed ? it->second.routed : it->second.placed).empty()) it = fpgaui_->pictures.find(fpgaui_->last);
        if (it != fpgaui_->pictures.end() && !(routed ? it->second.routed : it->second.placed).empty()) p = &it->second;
    }
    if (!p) return status_.notify(routed ? "No routed design yet: run nextpnr with --routed-svg FILE" : "No placed design yet: run nextpnr with --placed-svg FILE", 1);
    const std::string& path = routed ? p->routed : p->placed;
    const std::string title = (routed ? "Routed: " : "Placed: ") + p->name;
    views_.picture_tab(title, path);
}

bool FpgaResultsFeature::busy() const {
    if (!fpgaui_) return false;
    if (!fpgaui_->ended.empty()) return true;
    std::lock_guard lock(fpgaui_->mu);
    return fpgaui_->busy || !fpgaui_->looks.empty() || !fpgaui_->read.empty();
}

}  // namespace blit

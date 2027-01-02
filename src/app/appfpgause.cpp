// What each module of an FPGA design uses, and since which commit.
//
// "Show utilization by module": the report or netlist in front, else what
// was written last, the last build kept (appfpgakeep.hpp) or a file that
// says it in the project (yosys's stat or write_json, Vivado's
// report_utilization -hierarchical: moduleuse.hpp), as a tree in the
// Utilization tab, each module's LUTs, registers, block RAM and DSPs, and
// beside it the chosen kind as a treemap. Set against another build, each
// number has its change and the treemap shows what grew.
//
// "Show utilization and timing by commit": every build kept, in the order
// of the project's history (fpgahistory.hpp), in the Trend tab and as
// graphs beside it: each number's worst step, the commit that made it, and
// the modules that grew in it. Enter on a commit sets its modules against
// those before it.
//
// Everything is read and painted on one worker; what it came to is a
// function run on the main thread (done).
#include "appfpgause.hpp"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "appfpgakeep.hpp"
#include "blitstate.hpp"
#include "doc.hpp"
#include "fpgahistory.hpp"
#include "fpgaresults.hpp"
#include "fpgatrenddraw.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "imagetabs.hpp"
#include "look.hpp"
#include "moduleuse.hpp"
#include "remote.hpp"
#include "runfeed.hpp"
#include "simrun.hpp"
#include "strutil.hpp"
#include "threadstart.hpp"
#include "treemapdraw.hpp"
#include "wake.hpp"

namespace blit {

void md_ink_colours(const ThemeColors& tc, const float* bg, float (*ink)[3]);  // (appmarkdown.cpp)

// The modules of one build, and where they were read.
struct FpgaUseFeature::Read {
    std::string why;  // ("": read)
    std::shared_ptr<const ModuleUse> use;
    std::string from;     // "synth at 1a2b3c4d Widen the MAC", "build/hierarchy.rpt"
    std::string dir;      // (its sources' paths are from here)
    i64 run = 0;          // (a build kept: its number)
    std::shared_ptr<const ModuleUse> before;  // (set against)
    std::string against;
    UseKind kind = UseKind::kLut;
    bool kind_said = false;
};

struct FpgaUseFeature::Ui {
    using Then = std::function<void()>;
    using Job = std::function<Then(std::stop_token)>;
    std::mutex mu;
    std::condition_variable_any cv;
    std::deque<Job> jobs;    // (mu)
    std::vector<Then> came;  // (mu)
    int busy = 0;            // (jobs given whose Then has not run: the main thread's)

    // The modules.
    std::shared_ptr<const ModuleUse> plain;  // (as read)
    std::shared_ptr<ModuleUse> use;          // (as shown: sorted, and set against another's)
    UseView view;
    std::string dir;
    i64 run = 0;
    u64 doc = 0, map_doc = 0, map_gen = 0;
    u32 zoom = 0;  // (the node whose modules the treemap shows)
    std::vector<u32> lines;
    std::string map_boxes;  // (map_dump)

    // The trend.
    TrendRead trend;
    u64 trend_doc = 0, graph_doc = 0, graph_gen = 0;
    std::vector<u32> points;
    std::vector<std::string> commits;
    u64 kept = 0;
    u64 theme = 0;

    std::jthread worker;  // (last: it stops first)

    Ui() {
        worker = jthread_start([this](std::stop_token stop) {
            for (;;) {
                Job job;
                {
                    std::unique_lock lock(mu);
                    if (!cv.wait(lock, stop, [&] { return !jobs.empty(); })) return;
                    job = std::move(jobs.front());
                    jobs.pop_front();
                }
                Then then = job(stop);
                {
                    std::lock_guard lock(mu);
                    came.push_back(std::move(then));
                }
                post_wake(Wake::kFpgaUse);
            }
        });
    }
};

namespace {

constexpr const char* kReading = "Reading the design's utilization\xE2\x80\xA6";
constexpr const char* kNothing =
    "No utilization by module here yet: run a synthesis that writes it (yosys's stat or write_json, Vivado's report_utilization -hierarchical), or open such a report";

std::string leaf(const std::string& p) { return std::string(path_base(p)); }

// The newest file in the project that says what each module uses (of those
// written in the same hour, the one that says it best).
std::string newest_modules(const std::string& root, i64 since, ModuleUse* use, std::stop_token stop) {
    std::vector<SimDump> found;
    std::string host, there;
    if (split_remote(root, &host, &there)) {
        constexpr i64 kYear = i64{365} * 24 * 3600;
        std::string listed;
        if (fs_run(root, files_written_command(kYear, {"*.rpt", "*.json", "*.stat", "*.txt", "*.log"}), &listed, 20'000, stop)) found = sim_find_read(listed, kYear);
    } else {
        found = files_written_here(root, since, fpga_results_file);
    }
    std::erase_if(found, [](const SimDump& f) { return f.path.starts_with(".") || f.path.find("/.") != std::string::npos; });
    if (found.size() > 64) found.resize(64);
    std::string from;
    i64 when = 0;
    for (const SimDump& f : found) {
        if (stop.stop_requested() || (when && f.when < when - 3600)) break;
        std::string text;
        ModuleUse m;
        if (!fs_read(root + "/" + f.path, &text, kNetlistBytes) || !modules_take(text, &m)) continue;
        if (!from.empty() && m.rank <= use->rank) continue;
        *use = std::move(m);
        from = f.path;
        if (!when) when = f.when;
    }
    return from;
}

PictureStyle picture_style(const DiagramFont& font, float size, float density, const DiagramPalette& pal) { return {&font, size, density, pal}; }

}  // namespace

FpgaUseFeature::Ui& FpgaUseFeature::ui() {
    if (!ui_) ui_ = std::make_shared<Ui>();
    return *ui_;
}

void FpgaUseFeature::ask(std::function<std::function<void()>(std::stop_token)> job) {
    Ui& u = ui();
    ++u.busy;
    {
        std::lock_guard lock(u.mu);
        u.jobs.push_back(std::move(job));
    }
    u.cv.notify_all();
}

void FpgaUseFeature::done() {
    if (!ui_) return;
    std::vector<Ui::Then> came;
    {
        std::lock_guard lock(ui_->mu);
        came.swap(ui_->came);
    }
    for (const Ui::Then& then : came) {
        --ui_->busy;
        if (then) then();
    }
}

bool FpgaUseFeature::busy() const { return ui_ && ui_->busy > 0; }

// The project the builds of this window are kept with (appfpgaresults.cpp keeps them there).
std::string FpgaUseFeature::project() const { return feed_root(workspace_.build_root(), workspace_.open_folder()); }

// The Run button's task's name: its builds are shown first.
std::string FpgaUseFeature::task_chosen() {
    const std::string key = build_.build_chosen();  // (its system, a tab, its name)
    return key.substr(key.find('\t') + 1);
}

// ---------------------------------------------------------------- the modules

void FpgaUseFeature::modules(const std::string& kind) {
    Read asked;
    for (size_t k = 0; k < kUseKinds; ++k)
        if (use_kind_name(static_cast<UseKind>(k)) == kind) asked.kind = static_cast<UseKind>(k), asked.kind_said = true;
    // (The report or netlist in front, as it is there.)
    Doc* d = docs_.front_doc();
    if (d && !d->term && !d->ed.path.empty() && fpga_results_file(d->ed.path)) {
        const std::string path = full_path(d->ed.path);
        const u64 size = d->ed.buf.size();
        if (module_use_is(d->ed.buf.text(0, std::min<u64>(size, 64u << 10))) || (size <= (64u << 20) && module_use_is(d->ed.buf.text(0, size)))) {
            status_.notify(kReading);
            return ask([this, path, text = d->ed.buf.text(0, std::min(size, kNetlistBytes))](std::stop_token) -> Ui::Then {
                Read r;
                auto m = std::make_shared<ModuleUse>();
                if (!module_use_read(text, m.get(), &r.why) && r.why.empty()) r.why = "it says nothing of any module";
                if (!r.why.empty()) r.why = leaf(path) + ": " + r.why;
                r.use = std::move(m), r.from = leaf(path), r.dir = parent_of(path);
                return [this, r] { show(r); };
            });
        }
    }
    const std::string root = project();
    if (root.empty()) return status_.notify(kNothing, 1);
    status_.notify(kReading);
    ask([this, root, task = task_chosen(), asked](std::stop_token stop) -> Ui::Then {
        Read r = asked;
        r.dir = root;
        auto m = std::make_shared<ModuleUse>();
        FpgaRun run;
        std::vector<HistoryCommit> history;
        const std::shared_ptr<StateDb> db = project_state_db(root);
        if (db) {
            for (const FpgaRun& x : fpga_runs_settled(*db, git_of(repository_of(root), stop), &history))
                if (x.modules && (x.task == task || run.task != task)) run = x;
        }
        // (A report made since, by make in a terminal or at a Tcl console.)
        r.from = newest_modules(root, run.id ? run.at + 1 : 0, m.get(), stop);
        if (r.from.empty() && run.id && fpga_run_modules(*db, run.id, m.get())) r.run = run.id, r.from = run.task + " at " + fpga_run_where(run, history);
        if (r.from.empty()) r.why = kNothing;
        r.use = std::move(m);
        return [this, r] { show(r); };
    });
}

// What was read, in the Utilization tab, its treemap behind it.
void FpgaUseFeature::show(Read r) {
    Ui& u = ui();
    status_.unnotify(kReading);
    if (!r.why.empty()) return status_.notify(r.why, 1);
    u.plain = r.use;
    u.use = std::make_shared<ModuleUse>(*r.use);
    u.view.from = r.from, u.view.against = r.against, u.view.filter.clear();
    u.dir = r.dir, u.run = r.run;
    if (r.before) module_use_compare(u.use.get(), *r.before);
    if (r.kind_said) u.view.kind = r.kind;
    if (!u.use->has[static_cast<size_t>(u.view.kind)])
        for (size_t k = kUseKinds; k-- > 0;)
            if (u.use->has[k]) u.view.kind = static_cast<UseKind>(k);
    module_use_sort(u.use.get(), u.view.kind);
    // (Open: the top, down to where it divides; and what grew most.)
    u.view.open.clear();
    u.zoom = 0;
    for (u32 n = 0;; n = u.use->nodes[n].kids[0]) {
        u.view.open.insert(n);
        if (u.use->nodes[n].kids.size() != 1) break;
    }
    if (u.use->compared) {
        const size_t k = static_cast<size_t>(u.view.kind);
        std::vector<u32> by(u.use->nodes.size());
        for (u32 i = 0; i < by.size(); ++i) by[i] = i;
        auto grew = [&](u32 n) { return u.use->nodes[n].own[k] - u.use->nodes[n].own_before[k]; };
        std::ranges::stable_sort(by, [&](u32 a, u32 b) { return grew(a) > grew(b); });
        for (size_t i = 0; i < std::min<size_t>(by.size(), 3) && grew(by[i]) > 0; ++i)
            for (u32 up = by[i]; up; up = u.use->nodes[up].parent) u.view.open.insert(u.use->nodes[up].parent);
    }
    panels_.view_open(&u.doc, "Utilization");
    fill(0);
    picture(&u.map_doc, "Utilization map");
    paint();
}

// A picture tab behind the one in front, made where it is not open.
void FpgaUseFeature::picture(u64* doc, const char* title) {
    if (*doc && panels_.tab_open(*doc)) return;
    panels_.new_doc_behind([&](Doc& p) {
        p.title = title;
        p.read_only = true;
        *doc = p.id;
        const std::string name = "utilization:" + std::to_string(p.id) + ":0";
        static const u8 kClear[4] = {0, 0, 0, 0};
        panels_.picture_made(name, kClear, 1, 1);
        p.image = panels_.picture_view(name);
    });
}

void FpgaUseFeature::fill(i64 at) {
    Ui& u = ui();
    Doc* d = u.doc ? docs_.find_doc(u.doc) : nullptr;
    if (!d || !u.use) return;
    UseText t = module_use_text(*u.use, u.view);
    d->style_bits[1] = kInkAdded << kCellInkShift, d->style_bits[2] = kInkDiagnostic << kCellInkShift;
    u.lines = std::move(t.node);
    if (at == 0)
        for (size_t i = 0; i < u.lines.size() && at == 0; ++i)
            if (u.lines[i] != kNoModule) at = static_cast<i64>(i);
    panels_.view_fill(d->id, std::move(t.text), std::move(t.off), std::move(t.style), at, 0);
}

// The treemap of what is in the module zoomed to.
void FpgaUseFeature::paint() {
    Ui& u = ui();
    if (!u.use || !u.map_doc || !panels_.tab_open(u.map_doc)) return;
    const TabLooks lk = panels_.tab_looks();
    u.theme = lk.theme_gen;
    DiagramPalette pal;
    md_ink_colours(*lk.colours, lk.theme->bg, pal.ink);
    std::copy(lk.theme->bg, lk.theme->bg + 3, pal.bg);
    const float density = std::max(1.0f, lk.density), size = lk.font->px() / density;
    const u64 gen = ++u.map_gen;
    ask([this, gen, pal, density, size, font_path = lk.font->path(), font_index = lk.font->index(), fallbacks = font_fallbacks(), use = std::shared_ptr<const ModuleUse>(u.use), zoom = u.zoom,
         kind = u.view.kind, against = u.view.against](std::stop_token) -> Ui::Then {
        const size_t k = static_cast<size_t>(kind);
        const ModuleNode& z = use->nodes[zoom];
        std::string head = use->path(zoom) + "  " + use_words(z.all[k]) + " " + std::string(use_kind_name(kind));
        if (use->compared && z.all[k] != z.all_before[k]) head += " (" + use_change(z.all[k] - z.all_before[k]) + ")";
        if (use->compared) head += "  against " + against;
        const float w = 960, h = 600;
        std::vector<TreemapBox> boxes;
        std::string said;
        const std::vector<ModuleBox> laid = module_treemap(*use, zoom, kind, w, h, 2);
        for (size_t i = 0; i < laid.size(); ++i) {
            const ModuleBox& b = laid[i];
            const ModuleNode& n = use->nodes[b.node];
            const double now = (b.own ? n.own : n.all)[k], was = (b.own ? n.own_before : n.all_before)[k];
            TreemapBox t;
            t.x = b.x, t.y = b.y, t.w = b.w, t.h = b.h, t.level = b.level;
            t.nested = i + 1 < laid.size() && laid[i + 1].level > b.level;
            t.name = b.own ? (n.kids.empty() ? n.name : "(itself)") : n.name;
            t.amount = use_words(now);
            if (use->compared) {
                t.change = now > was ? TreemapBox::kGrew : now < was ? TreemapBox::kShrank : TreemapBox::kSame;
                t.by = static_cast<float>(std::abs(now - was) / std::max(1.0, std::max(now, was)));
                if (now != was) t.amount += " " + use_change(now - was);
            }
            said += " | " + std::string(static_cast<size_t>(b.level - 1), '>') + t.name + " " + t.amount;
            boxes.push_back(std::move(t));
        }
        DiagramFont font;
        font.open(font_path, font_index, fallbacks);
        const PictureStyle style = picture_style(font, size, density, pal);
        auto pic = std::make_shared<Picture>(drawing_picture(treemap_draw(head, boxes, w, h, style), style));
        return [this, gen, pic, head, said] {
            Ui& v = ui();
            if (gen != v.map_gen || !panels_.tab_open(v.map_doc)) return;
            Doc* d = docs_.find_doc(v.map_doc);
            const std::string name = "utilization:" + std::to_string(v.map_doc) + ":" + std::to_string(gen) + "/" + d->title;
            panels_.picture_made(name, pic->rgba.data(), pic->w, pic->h, true);
            v.map_boxes = head + said;
            if (d->image) {
                ImageTabs::repoint(*d->image, name);
                ImageTabs::footer(*d->image, head, {{"Enter", "into one (Utilization tab)"}, {"Backspace", "out"}, {"r", "LUT, FF, ..."}});
            }
            status_.redraw();
        };
    });
}

// "Compare utilization by module with…": the other builds kept, and a report.
void FpgaUseFeature::compare_pick() {
    if (!ui_ || !ui_->use) return modules();  // (nothing shown yet to set against another: that first)
    const std::string root = project();
    ask([this, root, shown = ui_->run](std::stop_token stop) -> Ui::Then {
        std::vector<HistoryCommit> history;
        std::vector<FpgaRun> runs;
        if (const std::shared_ptr<StateDb> db = project_state_db(root)) runs = fpga_runs_settled(*db, git_of(repository_of(root), stop), &history);
        std::erase_if(runs, [&](const FpgaRun& r) { return !r.modules || r.id == shown; });
        std::ranges::reverse(runs);
        if (runs.size() > 200) runs.resize(200);
        std::vector<std::string> rows, called;
        std::vector<i64> ids;
        for (const FpgaRun& r : runs) {
            called.push_back(r.task + " at " + fpga_run_where(r, history));
            std::string row = fpga_run_where(r, history) + "  \xC2\xB7 " + r.task;
            for (const FeedMetric& m : r.numbers)
                if (m.name == "LUT") row += ", " + use_words(m.value) + " LUT";
            rows.push_back(std::move(row)), ids.push_back(r.id);
        }
        rows.push_back("A report or netlist\xE2\x80\xA6");
        return [this, rows, called, ids] {
            status_.choose("Set the modules against those of", rows, [this, called, ids](int i) {
                if (i < 0) return;
                const size_t n = static_cast<size_t>(i);
                if (n < ids.size()) return compare(ids[n], {}, called[n]);
                status_.ask_file("Set the modules against those of: a report or netlist", project(), [this](const std::string& typed) {
                    if (typed.empty()) return;
                    const std::string path = typed[0] == '/' || is_remote(typed) ? typed : project() + "/" + typed;
                    compare(0, path, leaf(path));
                });
            });
        };
    });
}

void FpgaUseFeature::compare(i64 run, const std::string& file, const std::string& called) {
    Ui& u = ui();
    if (!u.plain) return;
    status_.notify(kReading);
    Read r;
    r.use = u.plain, r.from = u.view.from, r.dir = u.dir, r.run = u.run, r.against = called;
    ask([this, r, run, file, root = project()](std::stop_token) mutable -> Ui::Then {
        auto before = std::make_shared<ModuleUse>();
        if (run) {
            const std::shared_ptr<StateDb> db = project_state_db(root);
            if (!db || !fpga_run_modules(*db, run, before.get())) r.why = r.against + ": what its modules used is no longer kept";
        } else {
            std::string text;
            if (!fs_read(file, &text, kNetlistBytes)) r.why = file + " could not be read";
            else if (!module_use_is(text)) r.why = r.against + " does not say what each module uses (yosys's stat or write_json, Vivado's report_utilization -hierarchical do)";
            else if (std::string why; !module_use_read(text, before.get(), &why)) r.why = r.against + ": " + why;
        }
        r.before = std::move(before);
        return [this, r] { show(r); };
    });
}

// A module's source: where the tool said it is, else where the design's sources declare it.
void FpgaUseFeature::to_source(u32 node) {
    Ui& u = ui();
    const ModuleNode& n = u.use->nodes[node];
    if (!n.file.empty()) {
        for (const std::string& p : {n.file[0] == '/' ? n.file : u.dir + "/" + n.file, project() + "/" + n.file})
            if (fs_kind(p) == 1) {
                docs_.go_to(p, std::max<u32>(n.line, 1), 1);
                return;
            }
    }
    if (u.use->by_type) return hdl_tools_.hdl_go_path(n.type.empty() ? n.name : n.type);
    hdl_tools_.hdl_go_path(node ? u.use->nodes[0].name + "/" + u.use->path(node) : n.name);
}

// ---------------------------------------------------------------- the trend

void FpgaUseFeature::trend(const std::string& given) {
    const std::string root = project();
    if (root.empty()) return status_.notify("No trend by commit: open the project's folder first", 1);
    if (is_remote(root)) return status_.notify("No trend by commit: builds are kept by commit for projects on this machine only", 1);
    const bool refresh = ui_ && ui_->trend_doc && panels_.tab_open(ui_->trend_doc) && !given.empty() && given == ui_->trend.trend.task;
    const std::string task = given.empty() ? task_chosen() : given;
    ask([this, root, task, refresh](std::stop_token stop) -> Ui::Then {
        const std::shared_ptr<StateDb> db = project_state_db(root);
        auto r = std::make_shared<TrendRead>();
        if (db) *r = fpga_trend_read(*db, git_of(repository_of(root), stop), task);
        else r->why = "No trend by commit: the project's .blit folder cannot be written";
        return [this, r, refresh] {
            if (!r->why.empty()) {
                if (!refresh) status_.notify(r->why, 1);
                return;
            }
            Ui& u = ui();
            if (refresh && !panels_.tab_open(u.trend_doc)) return;
            u.trend = std::move(*r);
            TrendText t = fpga_trend_text(u.trend.trend, u.trend.history, u.trend.grown, u.trend.tasks.size());
            u.points = std::move(t.point), u.commits = std::move(t.commit);
            Doc* d = refresh ? docs_.find_doc(u.trend_doc) : panels_.view_open(&u.trend_doc, "Trend");
            if (!d) return;
            d->style_bits[1] = kInkAdded << kCellInkShift, d->style_bits[2] = kInkDiagnostic << kCellInkShift;
            i64 at = 0;
            for (size_t i = 0; i < u.points.size() && !at; ++i)
                if (u.points[i] != kTrendNone) at = static_cast<i64>(i);
            panels_.view_fill(d->id, std::move(t.text), std::move(t.off), std::move(t.style), refresh ? -1 : at, 0);
            if (!refresh) picture(&u.graph_doc, "Trend graph");
            paint_trend();
        };
    });
}

void FpgaUseFeature::runs_kept(u64 count) {
    if (!count || (ui_ && ui_->kept == count)) return;
    Ui& u = ui();
    u.kept = count;
    if (u.trend_doc && panels_.tab_open(u.trend_doc)) trend(u.trend.trend.task);
}

void FpgaUseFeature::paint_trend() {
    Ui& u = ui();
    if (!u.graph_doc || !panels_.tab_open(u.graph_doc)) return;
    const TabLooks lk = panels_.tab_looks();
    u.theme = lk.theme_gen;
    DiagramPalette pal;
    md_ink_colours(*lk.colours, lk.theme->bg, pal.ink);
    std::copy(lk.theme->bg, lk.theme->bg + 3, pal.bg);
    const float density = std::max(1.0f, lk.density), size = lk.font->px() / density;
    const u64 gen = ++u.graph_gen;
    ask([this, gen, pal, density, size, font_path = lk.font->path(), font_index = lk.font->index(), fallbacks = font_fallbacks(), t = u.trend.trend](std::stop_token) -> Ui::Then {
        DiagramFont font;
        font.open(font_path, font_index, fallbacks);
        const PictureStyle style = picture_style(font, size, density, pal);
        auto pic = std::make_shared<Picture>(drawing_picture(fpga_trend_draw(t, style), style));
        return [this, gen, pic, task = t.task] {
            Ui& v = ui();
            if (gen != v.graph_gen || !panels_.tab_open(v.graph_doc)) return;
            Doc* d = docs_.find_doc(v.graph_doc);
            const std::string name = "utilization:" + std::to_string(v.graph_doc) + ":" + std::to_string(gen) + "/" + d->title;
            panels_.picture_made(name, pic->rgba.data(), pic->w, pic->h, true);
            if (d->image) {
                ImageTabs::repoint(*d->image, name);
                ImageTabs::footer(*d->image, task + " by commit", {{"+ - 0", "zoom"}});
            }
            status_.redraw();
        };
    });
}

void FpgaUseFeature::sync() {
    if (!ui_ || (!ui_->map_doc && !ui_->graph_doc) || panels_.tab_looks().theme_gen == ui_->theme) return;
    ui_->theme = panels_.tab_looks().theme_gen;
    paint();
    paint_trend();
}

// The modules at a point of the trend, set against those at the one before it.
void FpgaUseFeature::at_point(u32 point) {
    Ui& u = ui();
    const FpgaTrend& t = u.trend.trend;
    const TrendPoint& p = t.points[point];
    Read r;
    auto called = [&](const TrendPoint& x) { return t.task + " at " + (x.commit.empty() ? "what is not committed yet" : x.commit.substr(0, 8) + " " + x.subject); };
    r.from = called(p), r.run = p.run, r.dir = project();
    i64 before = 0;
    if (!p.before.empty()) before = t.points[p.before[0]].run, r.against = called(t.points[p.before[0]]);
    // (Of the kind that got worse there, where one did.)
    for (const TrendStep& s : t.worse)
        if (s.point == point && t.metrics[s.metric].resource && !r.kind_said) {
            r.kind = t.metrics[s.metric].kind, r.kind_said = true;
            before = t.points[s.from].run, r.against = called(t.points[s.from]);
        }
    status_.notify(kReading);
    ask([this, r, before, root = r.dir](std::stop_token) mutable -> Ui::Then {
        const std::shared_ptr<StateDb> db = project_state_db(root);
        auto now = std::make_shared<ModuleUse>(), was = std::make_shared<ModuleUse>();
        if (!db || !fpga_run_modules(*db, r.run, now.get())) r.why = r.from + ": that build wrote nothing of what each module uses (yosys's stat or write_json, Vivado's report_utilization -hierarchical do)";
        else if (before && fpga_run_modules(*db, before, was.get()) && was->by_type == now->by_type) r.before = std::move(was);
        else r.against.clear();
        r.use = std::move(now);
        return [this, r] { show(r); };
    });
}

// ---------------------------------------------------------------- the keys

// In the Utilization tab: Enter opens or shuts a module, and the treemap
// shows what is in it (one with none in it: its source); o goes to any
// module's source; Backspace shows its parent's in the treemap; r counts
// the next kind of resource (R the one before); c sets it against another
// build; t shows the trend; / filters by name.
// In the Trend tab: Enter shows the modules at a commit against those
// before it; o the commit itself; t the next task's builds.
bool FpgaUseFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    if (ui_->doc && ui_->use && panels_.tab_in_front(ui_->doc)) return panels_.view_keys() && modules_key(k);
    if (ui_->trend_doc && panels_.tab_in_front(ui_->trend_doc)) return panels_.view_keys() && trend_key(k);
    return false;
}

bool FpgaUseFeature::modules_key(const SDL_KeyboardEvent& k) {
    Ui& u = *ui_;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const u64 line = docs_.front_cursor_line();
    const u32 n = line < u.lines.size() ? u.lines[line] : kNoModule;
    auto refill = [&] {
        i64 at = static_cast<i64>(line);
        const UseText t = module_use_text(*u.use, u.view);
        for (size_t i = 0; i < t.node.size(); ++i)
            if (n != kNoModule && t.node[i] == n) {
                at = static_cast<i64>(i);
                break;
            }
        fill(at);
    };
    if ((k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !shift) {
        panels_.key_taken();
        if (n == kNoModule) return true;
        const ModuleNode& x = u.use->nodes[n];
        if (x.kids.empty()) return to_source(n), true;
        if (!u.view.open.erase(n)) u.view.open.insert(n), u.zoom = n;
        else u.zoom = x.parent;
        refill();
        paint();
        return true;
    }
    if (k.key == SDLK_O && !shift) {
        panels_.key_taken();
        if (n != kNoModule) to_source(n);
        return true;
    }
    if (k.key == SDLK_BACKSPACE && !shift) {
        panels_.key_taken();
        if (u.zoom) u.zoom = u.use->nodes[u.zoom].parent, paint();
        return true;
    }
    if (k.key == SDLK_R) {
        panels_.key_taken();
        size_t kind = static_cast<size_t>(u.view.kind);
        do kind = (kind + (shift ? kUseKinds - 1 : 1)) % kUseKinds;
        while (!u.use->has[kind] && kind != static_cast<size_t>(u.view.kind));
        u.view.kind = static_cast<UseKind>(kind);
        // (Sorted anew: a copy, for the worker may be painting the one shown.)
        u.use = std::make_shared<ModuleUse>(*u.use);
        module_use_sort(u.use.get(), u.view.kind);
        refill();
        paint();
        return true;
    }
    if (k.key == SDLK_C && !shift) return panels_.key_taken(), compare_pick(), true;
    if (k.key == SDLK_T && !shift) return panels_.key_taken(), trend(), true;
    if (k.key == SDLK_SLASH) {
        panels_.key_taken();
        status_.ask("Filter the modules by name (nothing: all)", u.view.filter, [this](const std::string& typed) {
            ui().view.filter = typed;
            fill(0);
        });
        return true;
    }
    return false;
}

bool FpgaUseFeature::trend_key(const SDL_KeyboardEvent& k) {
    Ui& u = *ui_;
    if (k.mod & SDL_KMOD_SHIFT) return false;
    const u64 line = docs_.front_cursor_line();
    const u32 p = line < u.points.size() ? u.points[line] : kTrendNone;
    if (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) {
        panels_.key_taken();
        if (p != kTrendNone) at_point(p);
        return true;
    }
    if (k.key == SDLK_O) {
        panels_.key_taken();
        if (p == kTrendNone) return true;
        const std::string& said = u.commits[line];
        const std::string commit = said.empty() ? u.trend.trend.points[p].commit : said;
        if (commit.empty()) git_.git_open_text({"diff", "--stat", "--patch", "--no-ext-diff", "HEAD"}, "Not committed yet");
        else git_.git_open_text({"show", "--stat", "--patch", "--no-ext-diff", commit}, "Commit " + commit.substr(0, 8));
        return true;
    }
    if (k.key == SDLK_T) {
        panels_.key_taken();
        const std::vector<std::string>& tasks = u.trend.tasks;
        const auto it = std::ranges::find(tasks, u.trend.trend.task);
        if (tasks.size() < 2 || it == tasks.end()) return status_.notify("No other task's builds are kept"), true;
        trend(it + 1 == tasks.end() ? tasks[0] : *(it + 1));
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- for the tests

namespace {
std::string joined(std::string s) {
    std::ranges::replace(s, '\n', '|');
    return s;
}
}  // namespace

std::string FpgaUseFeature::dump() { return ui_ && ui_->doc && panels_.tab_open(ui_->doc) ? joined(panels_.tab_text(ui_->doc)) : "no utilization"; }
std::string FpgaUseFeature::map_dump() { return ui_ && !ui_->map_boxes.empty() ? ui_->map_boxes : "no treemap"; }
std::string FpgaUseFeature::trend_dump() { return ui_ && ui_->trend_doc && panels_.tab_open(ui_->trend_doc) ? joined(panels_.tab_text(ui_->trend_doc)) : "no trend"; }

}  // namespace blit

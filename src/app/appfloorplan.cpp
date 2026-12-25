// The floorplan tab (appfloorplan.hpp). The design is read on a thread
// (nextpnr's JSON may be a hundred megabytes) and painted on another each
// time what it shows changes; the picture is the picture tab's, with its
// zoom and its moving about. Its keys: h j k l to the next tile with cells,
// that way (on the congestion, to the next tile); Tab through a tile's
// cells; Enter (gd) to the chosen one's source; c from the modules to the
// congestion, then across it, then up and down; [ ] modules less or more
// deep; m the chosen cell's module alone in colour; n N the timing paths;
// b the fullest tiles in turn; / a cell by its name; r read again; Esc
// lets go of a path, a module lit, then what is chosen.
#include "appfloorplan.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <mutex>
#include <thread>

#include "appfpgaresults.hpp"
#include "apptcl.hpp"
#include "asicflow.hpp"
#include "doc.hpp"
#include "floorplan.hpp"
#include "floorplandraw.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "imagetabs.hpp"
#include "look.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "tclsession.hpp"
#include "timingpaths.hpp"
#include "wake.hpp"

namespace blit {

void md_ink_colours(const ThemeColors& tc, const float* bg, float (*ink)[3]);  // (appmarkdown.cpp)

namespace {

constexpr u64 kMostDesign = u64{1} << 30;
constexpr const char* kReading = "Reading the floorplan\xE2\x80\xA6";
constexpr const char* kAsking = "Vivado is writing its floorplan\xE2\x80\xA6";

std::string leaf(const std::string& path) { return std::string(path_base(path)); }

std::string slack_words(const TimingPath& p) {
    if (!p.has_slack) return {};
    char b[48];
    std::snprintf(b, sizeof b, "%+.3f ns%s", p.slack, p.slack < 0 ? ", fails" : "");
    return b;
}

}  // namespace

struct FloorplanFeature::Ui {
    struct Done {
        std::shared_ptr<const Floorplan> plan;  // (read)
        std::string why;
        u64 gen = 0;  // (each reading's, or each painting's, number)
        bool painted = false;
        std::vector<u8> rgba;
        int w = 0, h = 0;
        FloorplanAt at;
    };
    mutable std::mutex mu;
    std::vector<Done> done;  // (mu)
    int busy = 0;            // readings and paintings not taken in yet
    bool asking = false;     // Vivado has been asked for its design
    u64 doc = 0;
    u64 read_gen = 0, paint_gen = 0;
    std::shared_ptr<const Floorplan> plan;
    std::string file, dir;  // what it was read from, and where its sources' names are from
    bool vivado = false;
    u64 builds = 0;  // (those ended when it was read)
    bool behind = false;  // (read as a build ended: its tab left where it is)
    bool again = false;  // the same design read anew: as it was shown
    FloorplanShown shown;
    FloorplanAt at;  // (as last painted)
    int w = 0, h = 0;
    bool to_view = false;   // what is chosen, or the path, brought into view once painted
    int wanted_path = -1;   // a timing path to draw once the design is read
    bool wanted_congestion = false;
    std::vector<TimingPath> paths;
    int path = -1;  // the one drawn
    u32 missing = 0;
    size_t fullest = 0;  // (b: how many have been gone to)
    bool g = false;
    std::string picture;
    u64 theme = 0;
    float px = 0;
    bool reading = false;  // (the last reading asked for is not in yet)
    std::deque<std::pair<std::shared_ptr<bool>, std::jthread>> workers;  // readings and paintings (whether each is over: mu)
};

FloorplanFeature::~FloorplanFeature() {
    if (!ui_) return;
    ui_->workers.clear();  // (stopped and joined, here)
}

FloorplanFeature::Ui& FloorplanFeature::ui() {
    if (!ui_) ui_ = std::make_shared<Ui>();
    return *ui_;
}

// The newest placed design the project's folder, or its build/, holds.
std::string FloorplanFeature::newest_design(const std::string& root) const {
    std::string best;
    i64 when = -1;
    for (const std::string& dir : {root, root + "/build", root + "/.blit/floorplan"})
        for (const FsEntry& e : fs_list(dir)) {
            if (e.dir || !std::ranges::any_of(floorplan_formats(), [&](const FloorplanFormat& f) { return e.name.ends_with(f.extension); })) continue;
            const std::string path = dir + "/" + e.name;
            struct stat st{};
            const i64 at = !is_remote(path) && ::stat(path.c_str(), &st) == 0 ? static_cast<i64>(st.st_mtime) : 0;
            if (at <= when) continue;
            std::string head, why;
            if (!fs_read_range(path, 0, 64 << 10, 64 << 10, &head, &why, {}) || !floorplan_file(path, head)) continue;
            best = path, when = at;
        }
    if (!best.empty()) return best;
    // (A chip flow's run, wherever under the folder it keeps them.)
    const std::vector<FlowPlace> runs = asic_runs(root);
    constexpr size_t kMostRuns = 8;  // (the newest may have failed before it had one)
    for (size_t i = 0; i < std::min(runs.size(), kMostRuns) && best.empty(); ++i) best = flow_design(asic_run_read(runs[i], root));
    return best;
}

namespace {

// A design's text, and what is beside it: a chip flow's layout has its
// process's cells and its router's plan in other files, and OpenROAD's own
// database is written out as text by OpenROAD.
bool design_text(const std::string& file, std::string* text, FloorplanBeside* beside, std::string* why, std::stop_token stop) {
    if (asic_run_of(file).flow >= 0) flow_beside(file, beside);
    if (!file.ends_with(".odb")) return fs_read_whole(file, text, why, kMostDesign, stop);
    std::string host, there;
    if (!split_remote(file, &host, &there)) there = file;
    if (fs_run(parent_of(file), odb_to_def_command(there), text, 300'000, stop)) return true;
    const std::string_view said = str_trim(*text);
    *why = said == "openroad: not found" ? "it is OpenROAD's own database, and OpenROAD, which reads it, is not on " + machine_name(host) + " (not on the PATH, nor in OPENROAD_EXE)"
                                         : "OpenROAD could not read it: " + std::string(said.substr(said.rfind('\n') + 1));
    return false;
}

}  // namespace

// A chip flow's stage's layout.
void FloorplanFeature::show_design(const std::string& file, const std::string& dir, bool congestion) {
    ui().wanted_congestion = congestion;
    if (ui_->plan && ui_->file == file && panels_.tab_open(ui_->doc) && !ui_->reading) {
        docs_.show_doc(ui_->doc);
        ui_->shown.show = congestion ? FpShow::kCongestion : FpShow::kModules;
        ui_->fullest = 0;
        footer();
        return paint();
    }
    read(file, dir, false);
}

// "Show the floorplan", "Show the routing congestion".
void FloorplanFeature::show(bool congestion) {
    Ui& u = ui();
    u.wanted_congestion = congestion;
    const Doc* const d = docs_.front_doc();
    if (d && !d->term && !d->ed.path.empty() && d->id != u.doc && floorplan_file(d->ed.path, d->ed.buf.text(0, std::min<u64>(d->ed.buf.size(), 64 << 10)))) {
        const std::string path = full_path(d->ed.path);
        return read(path, parent_of(path), false);
    }
    std::string dir;
    u64 builds = 0;
    const std::string design = runs_.design(&dir, &builds);
    // (Its tab open, and no build of another design since: that, as it is asked for now.)
    if (u.plan && panels_.tab_open(u.doc) && (design.empty() || design == u.file || builds == u.builds)) {
        docs_.show_doc(u.doc);
        if ((u.shown.show == FpShow::kModules) == congestion) {
            u.shown.show = congestion ? FpShow::kCongestion : FpShow::kModules;
            u.fullest = 0;
            footer();
            paint();
        }
        return;
    }
    if (!design.empty()) return read(design, dir, false);
    const std::string root = workspace_.build_root();
    if (root.empty()) return status_.notify("No folder open to look for a placed design in", 1);
    if (const std::string found = newest_design(root); !found.empty()) return read(found, root, false);
    if (hdl_tools_.tcl_vivado_there() || !routed_checkpoint(root).empty()) return from_vivado();
    status_.notify("No placed design found: run nextpnr with --write build/top.json, build with Vivado (its routed checkpoint is read), or run a chip flow (" + asic_flow_names() + ")", 1);
}

// "Read the floorplan from Vivado": its session asked to write the design
// open in it, else the build's routed checkpoint, which is closed again.
void FloorplanFeature::from_vivado() {
    Ui& u = ui();
    const std::string root = workspace_.build_root();
    if (root.empty()) return status_.notify("No folder open: Vivado's session runs in the project's", 1);
    if (u.asking) return status_.notify(kAsking);
    const std::string dir = root + "/.blit/floorplan", checkpoint = routed_checkpoint(root);
    std::string err;
    if (!fs_mkdirs(dir, &err) || !fs_write(dir + "/blit_floorplan.tcl", std::string(floorplan_vivado_tcl()), &err)) return status_.notify(err, 1);
    if (!hdl_tools_.tcl_vivado()) return;
    const std::string open = checkpoint.empty() ? "error {no design is open, and the project has no routed checkpoint (build/post_route.dcp, or a run's *_routed.dcp)}"
                                                : "open_checkpoint " + tcl_quote(checkpoint.starts_with(root + "/") ? checkpoint.substr(root.size() + 1) : checkpoint) + "; set ::blit_opened 1";
    u.asking = true;
    status_.notify(kAsking);
    hdl_tools_.tcl_send("source .blit/floorplan/blit_floorplan.tcl; set ::blit_opened 0; "
                        "if {[catch {current_design} ::blit_d] || $::blit_d eq {}} {" + open + "}; "
                        "set ::blit_r [catch {blit_floorplan .blit/floorplan/vivado.floorplan} ::blit_e]; "
                        "if {$::blit_opened} {close_design}; if {$::blit_r} {error $::blit_e}; set ::blit_e",
                        [this, dir, root](const TclEvent& e) {
                            if (!ui_) return;
                            ui_->asking = false;
                            status_.unnotify(kAsking);
                            if (!e.ok) return status_.notify("Vivado could not write its floorplan: " + e.result, 1);
                            read(dir + "/vivado.floorplan", root, true);
                        });
}

// One of the Timing tab's paths, drawn on the design it is of.
void FloorplanFeature::show_path(size_t which) {
    Ui& u = ui();
    u.wanted_path = static_cast<int>(which);
    // (The design read already, and no build since: the path at once.)
    std::string dir;
    const std::string own = runs_.timing_design(&dir), design = own.empty() ? runs_.design(&dir) : own;
    if (u.plan && panels_.tab_open(u.doc) && ((own.empty() && (u.vivado || design.empty())) || design == u.file) && !u.reading) {
        docs_.show_doc(u.doc);
        u.shown.show = FpShow::kModules;
        u.path = -1;
        u.paths = runs_.timing_now();
        return path_step(0);
    }
    if (!own.empty()) {
        u.wanted_congestion = false;
        return read(own, dir, false);
    }
    show(false);
    if (!u.busy && !u.asking) u.wanted_path = -1;  // (nothing to read: said)
}

void FloorplanFeature::read(const std::string& file, const std::string& dir, bool vivado) {
    Ui& u = ui();
    u.again = u.plan && u.file == file && panels_.tab_open(u.doc);
    if (u.again) u.wanted_congestion = u.shown.show != FpShow::kModules;
    u.file = file, u.dir = dir, u.vivado = vivado;
    std::string at;
    (void)runs_.design(&at, &u.builds);
    const u64 gen = ++u.read_gen;
    ++u.busy;
    status_.notify(kReading);
    std::weak_ptr<Ui> weak = ui_;
    for (auto& [over, thread] : u.workers) thread.request_stop();  // (an earlier reading, not wanted now)
    u.reading = true;
    auto over = std::make_shared<bool>(false);
    std::jthread reader([weak, file, gen, over](std::stop_token stop) {
        Ui::Done r;
        r.gen = gen;
        std::string text;
        FloorplanBeside beside;
        if (design_text(file, &text, &beside, &r.why, stop)) {
            auto plan = std::make_shared<Floorplan>();
            if (floorplan_read(text, plan.get(), &r.why, beside)) r.plan = std::move(plan);
        }
        if (!r.plan && r.why.empty()) r.why = "it could not be read";
        if (const std::shared_ptr<Ui> owner = weak.lock()) {
            std::lock_guard l(owner->mu);
            owner->done.push_back(std::move(r));
            *over = true;
        }
        post_wake(Wake::kFloorplan);
    });
    u.workers.emplace_back(std::move(over), std::move(reader));
}

void FloorplanFeature::done() {
    if (!ui_) return;
    Ui& u = *ui_;
    std::vector<Ui::Done> got;
    {
        std::lock_guard l(u.mu);
        got.swap(u.done);
        std::erase_if(u.workers, [](const auto& p) { return *p.first; });
    }
    for (Ui::Done& r : got) {
        --u.busy;
        if (r.painted) {
            Doc* const d = docs_.find_doc(u.doc);
            if (r.gen != u.paint_gen || !d || !d->image) continue;
            u.picture = "floorplan:" + std::to_string(r.gen) + "/" + d->title;  // (the picture tab's bottom row shows what is after the slash)
            panels_.picture_made(u.picture, r.rgba.data(), r.w, r.h, true);
            ImageTabs::repoint(*d->image, u.picture);
            u.at = r.at, u.w = r.w, u.h = r.h;
            ImageTabs::drawn(*d->image, static_cast<double>(r.at.scale), 0);
            if (std::exchange(u.to_view, false)) reveal();
            views_.pictures_unmade([&](const std::string& n) { return !n.starts_with("floorplan:") || n == u.picture; });
            continue;
        }
        if (r.gen != u.read_gen) continue;
        u.reading = false;
        status_.unnotify(kReading);
        if (!r.plan) {
            u.wanted_path = -1;
            status_.notify(leaf(u.file) + ": " + r.why, 1);
            continue;
        }
        u.plan = std::move(r.plan);
        const FloorplanShown was = std::exchange(u.shown, {});
        u.shown.show = u.wanted_congestion ? FpShow::kCongestion : FpShow::kModules;
        u.shown.depth = floorplan_first_depth(*u.plan);
        if (u.again) u.shown.depth = std::clamp(was.depth, 1u, std::max(1u, floorplan_depth(*u.plan)));
        if (u.again && u.wanted_congestion) u.shown.show = was.show == FpShow::kModules ? FpShow::kCongestion : was.show;
        u.path = -1, u.fullest = 0;
        const std::string title = "Floorplan: " + leaf(u.file);
        if (!u.doc || !panels_.tab_open(u.doc)) {
            Doc* const d = docs_.new_doc();
            d->read_only = true;
            u.doc = d->id;
            u.picture = "floorplan:0";
            static const u8 kClear[4] = {0, 0, 0, 0};
            panels_.picture_made(u.picture, kClear, 1, 1);
            d->image = panels_.picture_view(u.picture);
        }
        docs_.find_doc(u.doc)->title = title;
        if (!std::exchange(u.behind, false)) docs_.show_doc(u.doc);
        if (const int which = std::exchange(u.wanted_path, -1); which >= 0) {
            u.paths = runs_.timing_now();
            u.path = -1;
            u.wanted_path = which;
            path_step(0);
        } else {
            footer();
            paint();
        }
    }
    status_.redraw();
}

void FloorplanFeature::sync() {
    if (!ui_ || !ui_->plan || !panels_.tab_open(ui_->doc)) return;
    // (A build has written the design it shows anew.)
    Ui& u = *ui_;
    std::string dir;
    u64 builds = 0;
    if (const std::string design = runs_.design(&dir, &builds); builds != u.builds) {
        u.builds = builds;
        if (design == u.file && !u.reading) {
            u.behind = !panels_.tab_in_front(u.doc);
            read(design, dir, false);
        }
    }
    const TabLooks lk = panels_.tab_looks();
    if (ui_->theme != lk.theme_gen || ui_->px != lk.font->px()) paint();
}

bool FloorplanFeature::busy() const { return ui_ && (ui_->busy > 0 || ui_->asking); }

// The picture made again, on a thread, as the tab now stands.
void FloorplanFeature::paint() {
    Ui& u = *ui_;
    if (!u.plan || !panels_.tab_open(u.doc)) return;
    const TabLooks lk = panels_.tab_looks();
    u.theme = lk.theme_gen, u.px = lk.font->px();
    FloorplanStyle st;
    md_ink_colours(*lk.colours, lk.theme->bg, st.palette.ink);
    std::copy(lk.theme->bg, lk.theme->bg + 3, st.palette.bg);
    st.density = std::max(1.0f, lk.density);
    st.size = lk.font->px() / st.density;
    const u64 gen = ++u.paint_gen;
    ++u.busy;
    auto over = std::make_shared<bool>(false);
    std::weak_ptr<Ui> weak = ui_;
    std::jthread painter([weak, over, gen, st, plan = u.plan, shown = u.shown, path = lk.font->path(), index = lk.font->index(), fallbacks = font_fallbacks()]() mutable {
        DiagramFont font;
        font.open(path, index, fallbacks);
        st.font = &font;
        Ui::Done r;
        r.painted = true, r.gen = gen;
        RasterImage img = floorplan_draw(*plan, shown, st, &r.at);
        r.w = img.w(), r.h = img.h();
        r.rgba = std::move(img.pixels());
        if (const std::shared_ptr<Ui> owner = weak.lock()) {
            std::lock_guard l(owner->mu);
            owner->done.push_back(std::move(r));
            *over = true;
        }
        post_wake(Wake::kFloorplan);
    });
    u.workers.emplace_back(std::move(over), std::move(painter));
}

// The bottom row: what is chosen, else the path drawn, else what it is; and its keys.
void FloorplanFeature::footer() {
    Ui& u = *ui_;
    const Doc* const d = docs_.find_doc(u.doc);
    if (!d || !d->image || !u.plan) return;
    const Floorplan& p = *u.plan;
    const bool modules = u.shown.show == FpShow::kModules;
    std::string info;
    if (u.shown.tile != kFpNone && !modules) info = floorplan_tile_words(p, u.shown.tile, u.shown.show);
    else if (u.shown.cell != kFpNone) info = floorplan_cell_words(p, u.shown.cell);
    else if (u.path >= 0) {
        const TimingPath& t = u.paths[static_cast<size_t>(u.path)];
        info = "path " + std::to_string(u.path + 1) + " of " + std::to_string(u.paths.size()) + " \xC2\xB7 " + timing_cell(t.from) + " \xE2\x86\x92 " + timing_cell(t.to);
        if (const std::string s = slack_words(t); !s.empty()) info += " \xC2\xB7 " + s;
        if (u.missing) info += " \xC2\xB7 " + std::to_string(u.missing) + " of its cells not in this design";
    } else {
        info = p.device + " \xC2\xB7 " + std::to_string(floorplan_cells(p)) + " cells";
    }
    std::vector<std::pair<std::string, std::string>> keys{{"h j k l", "move"}};
    if (u.shown.cell != kFpNone) keys.push_back({"Enter", "its source"});
    keys.push_back({"c", modules ? "congestion" : "next view"});
    if (modules) keys.push_back({"[ ]", "deeper"}), keys.push_back({"m", "one module"});
    else keys.push_back({"b", "fullest"});
    keys.push_back({"n", "timing path"}), keys.push_back({"/", "find"}), keys.push_back({"+ - 0", "zoom"});
    ImageTabs::footer(*d->image, info, std::move(keys));
}

// What is chosen (or the path's start) brought into view, where a zoom has it out.
void FloorplanFeature::reveal() {
    const Ui& u = *ui_;
    const Doc* const d = docs_.find_doc(u.doc);
    if (!d || !d->image || u.w <= 0 || u.h <= 0) return;
    u32 tile = u.shown.tile, cell = u.shown.cell;
    if (tile == kFpNone && !u.shown.path.empty()) cell = u.shown.path.front(), tile = u.plan->cells[cell].tile;
    if (tile == kFpNone) return;
    const RasterPoint m = floorplan_middle(*u.plan, u.at, tile, cell);
    ImageTabs::reveal(*d->image, static_cast<double>(m.x / u.at.w), static_cast<double>(m.y / u.at.h));
}

void FloorplanFeature::choose(u32 tile, u32 cell) {
    Ui& u = *ui_;
    if (tile != kFpNone && cell == kFpNone && !u.plan->tiles[tile].cells.empty()) cell = u.plan->tiles[tile].cells.front();
    u.shown.tile = tile, u.shown.cell = cell;
    u.to_view = tile != kFpNone;
    footer();
    paint();
    status_.redraw();
}

// The path `by` on from the one drawn (0: the one wanted).
void FloorplanFeature::path_step(int by) {
    Ui& u = *ui_;
    if (by || u.paths.empty()) u.paths = runs_.timing_now();
    const int n = static_cast<int>(u.paths.size()), want = std::exchange(u.wanted_path, -1);
    if (!n) {
        footer(), paint();
        return status_.notify("No timing paths: run the build with its timing report (nextpnr's --report FILE.json, report_timing)", 1);
    }
    u.path = by == 0 ? std::clamp(want, 0, n - 1) : u.path < 0 ? (by > 0 ? 0 : n - 1) : ((u.path + by) % n + n) % n;
    const TimingPath& t = u.paths[static_cast<size_t>(u.path)];
    u.shown.path = floorplan_path(*u.plan, t, &u.missing);
    const std::string slack = slack_words(t);
    u.shown.path_name = std::to_string(u.path + 1) + " of " + std::to_string(n) + (t.setup ? "" : ", hold") + (slack.empty() ? "" : " \xC2\xB7 " + slack);
    u.shown.tile = u.shown.cell = kFpNone;
    u.to_view = true;
    if (u.shown.path.empty()) status_.notify("None of the path's cells is in " + leaf(u.file) + ": they are from different builds", 1);
    footer();
    paint();
    status_.redraw();
}

// The chosen cell's source: where the tool says, else where the design's index finds its name.
void FloorplanFeature::source() {
    const Ui& u = *ui_;
    if (u.shown.cell == kFpNone) return status_.notify("Choose a cell first: h j k l, or a click");
    const FpCell& c = u.plan->cells[u.shown.cell];
    if (c.file.empty()) {
        const std::string& in = u.plan->modules[c.module].path;
        return hdl_tools_.hdl_go_path(c.near.empty() ? c.name : in.empty() ? c.near : in + "." + c.near);
    }
    std::string file = c.file;
    u32 line = c.line;
    if (!flow_source(u.file, &file, &line) && !file.starts_with('/')) {
        // (As the tool was given it: from where it ran, the design's folder or one above it.)
        std::string dir = u.dir;
        for (int up = 0; up < 4 && dir.size() > 1; ++up, dir = parent_of(dir))
            if (fs_kind(dir + "/" + c.file) == 1) {
                file = dir + "/" + c.file;
                break;
            }
        if (file == c.file) file = u.dir + "/" + c.file;
    }
    if (fs_kind(file) != 1) return status_.notify(c.file + ", which the design was made from, is not here", 1);
    docs_.go_to(file, line, c.col);
}

void FloorplanFeature::click(Doc& d, float px, float py) {
    if (!ui_ || !ui_->plan || d.id != ui_->doc || !d.image) return;
    double ix = 0, iy = 0;
    if (!ImageTabs::picture_at(*d.image, px, py, &ix, &iy)) return;
    const FloorplanAt& at = ui_->at;
    u32 cell = kFpNone;
    const u32 tile = floorplan_hit(*ui_->plan, at, static_cast<float>(ix) / at.scale, static_cast<float>(iy) / at.scale, &cell);
    if (tile == kFpNone || ui_->plan->tiles[tile].kind == FpKind::kNone) return;
    choose(tile, cell);
    ui_->to_view = false;  // (it is where the mouse is)
}

bool FloorplanFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->plan || !ui_->doc || !panels_.tab_in_front(ui_->doc)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    Ui& u = *ui_;
    const Floorplan& p = *u.plan;
    const bool shift = k.mod & SDL_KMOD_SHIFT, modules = u.shown.show == FpShow::kModules;
    const auto take = [&] { panels_.key_taken(); };
    if (std::exchange(u.g, false) && k.key == SDLK_D && !shift) return take(), source(), true;
    int dx = 0, dy = 0;
    if (k.key == SDLK_LEFT || k.key == SDLK_H) dx = -1;
    else if (k.key == SDLK_RIGHT || k.key == SDLK_L) dx = 1;
    else if (k.key == SDLK_UP || k.key == SDLK_K) dy = -1;
    else if (k.key == SDLK_DOWN || k.key == SDLK_J) dy = 1;
    if ((dx || dy) && !shift) {
        take();
        if (u.shown.tile == kFpNone) {  // (the first: the path's start, the fullest tile, else the cell nearest the chip's middle)
            u32 at = p.at(p.w / 2, p.h / 2);
            if (!u.shown.path.empty()) return choose(p.cells[u.shown.path.front()].tile, u.shown.path.front()), true;
            if (const std::vector<u32> f = floorplan_fullest(p, u.shown.show, 1); !modules && !f.empty()) return choose(f[0], kFpNone), true;
            if (p.tiles[at].cells.empty())
                for (const auto& [x, y] : {std::pair{-1, 0}, {1, 0}, {0, 1}, {0, -1}})
                    if (const u32 n = floorplan_next(p, at, x, y); n != kFpNone) {
                        at = n;
                        break;
                    }
            return choose(at, kFpNone), true;
        }
        if (modules) {
            if (const u32 n = floorplan_next(p, u.shown.tile, dx, dy); n != kFpNone) choose(n, kFpNone);
            return true;
        }
        // (The congestion: tile by tile, over what has no place.)
        int x = static_cast<int>(p.tile_x(u.shown.tile)), y = static_cast<int>(p.tile_y(u.shown.tile));
        for (;;) {
            x += dx, y += p.y_up ? -dy : dy;
            if (x < 0 || y < 0 || x >= static_cast<int>(p.w) || y >= static_cast<int>(p.h)) return true;
            const u32 n = p.at(static_cast<u32>(x), static_cast<u32>(y));
            if (p.tiles[n].kind != FpKind::kNone) return choose(n, kFpNone), true;
        }
    }
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: return take(), source(), true;
        case SDLK_G:
            if (shift) return false;
            u.g = true;
            return take(), true;
        case SDLK_TAB: {
            take();
            if (u.shown.tile == kFpNone) return true;
            const std::vector<u32>& c = p.tiles[u.shown.tile].cells;
            const auto at = std::ranges::find(c, u.shown.cell);
            if (c.empty()) return true;
            const size_t i = at == c.end() ? 0 : static_cast<size_t>(at - c.begin());
            choose(u.shown.tile, c[(i + (shift ? c.size() - 1 : 1)) % c.size()]);
            return true;
        }
        case SDLK_C:
            take();
            u.shown.show = static_cast<FpShow>((static_cast<int>(u.shown.show) + (shift ? 3 : 1)) % 4);
            u.fullest = 0;
            break;
        case SDLK_LEFTBRACKET:
        case SDLK_RIGHTBRACKET: {
            take();
            if (!modules) return true;
            const u32 deepest = std::max(1u, floorplan_depth(p));
            const u32 now = k.key == SDLK_RIGHTBRACKET ? std::min(deepest, u.shown.depth + 1) : std::max(1u, u.shown.depth - 1);
            if (now == u.shown.depth) return true;
            u.shown.depth = now;
            break;
        }
        case SDLK_M: {
            take();
            if (!modules) return true;
            if (u.shown.lit != kFpNone) u.shown.lit = kFpNone;
            else if (u.shown.cell == kFpNone) return status_.notify("Choose a cell first: its module is lit alone"), true;
            else u.shown.lit = floorplan_group_of(p, p.cells[u.shown.cell].module, u.shown.depth);
            break;
        }
        case SDLK_N: return take(), path_step(shift ? -1 : 1), true;
        case SDLK_B: {
            take();
            const std::vector<u32> f = floorplan_fullest(p, modules ? FpShow::kCongestion : u.shown.show, 20);
            if (f.empty()) return status_.notify("The design is not routed yet", 1), true;
            if (modules) u.shown.show = FpShow::kCongestion, u.fullest = 0;
            choose(f[u.fullest++ % f.size()], kFpNone);
            return true;
        }
        case SDLK_SLASH:
            take();
            status_.ask("Find a cell by its name or its module's", {}, [this](const std::string& typed) {
                if (!ui_ || !ui_->plan || typed.empty()) return;
                const u32 c = floorplan_find(*ui_->plan, typed, ui_->shown.cell);
                if (c == kFpNone) return status_.notify("No cell placed has \"" + typed + "\" in its name", 1);
                ui_->shown.show = FpShow::kModules;
                choose(ui_->plan->cells[c].tile, c);
            });
            return true;
        case SDLK_R:
            take();
            if (u.vivado) from_vivado();
            else read(u.file, u.dir, false);
            return true;
        case SDLK_ESCAPE:
            if (!u.shown.path.empty() || u.path >= 0) u.shown.path.clear(), u.path = -1;
            else if (u.shown.lit != kFpNone) u.shown.lit = kFpNone;
            else if (u.shown.tile != kFpNone) u.shown.tile = u.shown.cell = kFpNone;
            else return false;
            take();
            break;
        default: return false;
    }
    footer();
    paint();
    status_.redraw();
    return true;
}

std::string FloorplanFeature::dump() const {
    if (!ui_ || !ui_->plan) return "no floorplan";
    const Ui& u = *ui_;
    const Doc* const d = docs_.find_doc(u.doc);
    if (!d) return "no tab";
    const Floorplan& p = *u.plan;
    static constexpr const char* kShows[] = {"modules", "congestion", "across", "up"};
    std::string out = d->title + " | " + p.tool + " " + p.device + " " + std::to_string(p.w) + "x" + std::to_string(p.h) + " | " + kShows[static_cast<size_t>(u.shown.show)];
    for (const FpGroup& g : floorplan_groups(p, u.shown.depth)) out += " | " + (g.module ? p.modules[g.module].path : std::string("top")) + " " + std::to_string(g.cells);
    if (u.shown.lit != kFpNone) out += " | lit " + p.modules[u.shown.lit].path;
    if (u.shown.tile != kFpNone) out += " | tile " + floorplan_tile_words(p, u.shown.tile, FpShow::kCongestion);
    if (u.shown.cell != kFpNone) out += " | cell " + floorplan_cell_words(p, u.shown.cell);
    if (u.path >= 0) {
        out += " | path " + u.shown.path_name + ":";
        for (const u32 c : u.shown.path) out += " " + p.cells[c].name;
        if (u.missing) out += " (" + std::to_string(u.missing) + " missing)";
    }
    return out;
}

bool FloorplanFeature::window_at(const std::string& cell, float* px, float* py) const {
    if (!ui_ || !ui_->plan) return false;
    const Doc* const d = docs_.find_doc(ui_->doc);
    const auto it = ui_->plan->by_name.find(cell);
    if (!d || !d->image || it == ui_->plan->by_name.end()) return false;
    const RasterPoint m = floorplan_middle(*ui_->plan, ui_->at, ui_->plan->cells[it->second].tile, it->second);
    return ImageTabs::window_at(*d->image, static_cast<double>(m.x * ui_->at.scale), static_cast<double>(m.y * ui_->at.scale), px, py);
}

}  // namespace blit

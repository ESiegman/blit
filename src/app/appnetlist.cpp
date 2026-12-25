// The vendor's schematic tab (appnetlist.hpp). The netlist is read on a
// thread, and a part of it at a time taken out, laid out and painted on
// another: a module, a timing path's cells, or what is around a cell. A
// module of more cells than kWhole is not drawn whole: its cells back from
// its outputs are, to go on from. The picture is the picture tab's, with
// its zoom and its moving about. Its keys: h j k l to the next cell that
// way; Enter into a module's instance, or to a cell's source (gd: the
// source of either); Backspace to what was shown before; a what is around
// the chosen cell; < and > what drives it and what it drives, drawn too;
// t the worst timing path it is on; n N the timing paths; m its module;
// / a cell by its name; r read again; Esc lets go of what is chosen.
#include "appnetlist.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <mutex>
#include <thread>

#include "appfpgaresults.hpp"
#include "diagram.hpp"
#include "diagramtab.hpp"
#include "doc.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "imagetabs.hpp"
#include "look.hpp"
#include "netview.hpp"
#include "remote.hpp"
#include "schematic.hpp"
#include "strutil.hpp"
#include "tclsession.hpp"
#include "timingpaths.hpp"
#include "vendornet.hpp"
#include "wake.hpp"

namespace blit {

void md_ink_colours(const ThemeColors& tc, const float* bg, float (*ink)[3]);  // (appmarkdown.cpp)

namespace {

constexpr u64 kMostNetlist = u64{2} << 30;
constexpr float kSide = 4096;       // pixels a picture may have on a side
constexpr size_t kWhole = 200;      // the cells a module may have to be drawn whole
constexpr size_t kPart = 40;        // those drawn of a larger one, and around a cell at most
constexpr size_t kMostDrawn = 400;  // what < and > may bring a drawing to
constexpr const char* kReading = "Reading the netlist\xE2\x80\xA6";
constexpr const char* kAsking = "Vivado is writing its netlist\xE2\x80\xA6";
constexpr const char* kDot = " \xC2\xB7 ";

std::string leaf(const std::string& path) { return std::string(path_base(path)); }

std::string count(u64 n, const char* one) {
    std::string s = std::to_string(n);
    for (size_t at = s.size(); at > 3; at -= 3) s.insert(at - 3, ",");
    return s + " " + one + (n == 1 ? "" : "s");
}

std::string ns(double v, bool sign) {
    char b[48];
    std::snprintf(b, sizeof b, sign ? "%+.3f ns" : "%.3f ns", v);
    return b;
}

i64 changed_at(const std::string& path) {
    struct stat st{};
    return !is_remote(path) && ::stat(path.c_str(), &st) == 0 ? static_cast<i64>(st.st_mtime) : 0;
}

}  // namespace

struct NetlistFeature::View {
    enum Kind : u8 { kModule, kPath, kAround } kind = kModule;
    NetShown what;
    int path = -1;               // kPath: which
    std::vector<NetCell> order;  // the path's cells
    NetCell about;               // kAround
    bool some = false;           // (a large module's: not all of it)
};

struct NetlistFeature::Ui {
    struct Done {
        std::shared_ptr<NetView> net;  // (read)
        u64 cells = 0;
        std::string why;
        bool closed = false;
        u64 gen = 0;
        bool painted = false;
        std::shared_ptr<const Schematic> sch;
        std::shared_ptr<const std::vector<NetCell>> at;  // (each cell of the part drawn: where it is in the design)
        std::shared_ptr<const Drawing> drawn;  // (what it was painted from)
        std::vector<u8> rgba;
        int w = 0, h = 0;
        SchPlace place;
    };
    mutable std::mutex mu;
    std::vector<Done> done;  // (mu)
    int busy = 0;
    bool asking = false, reading = false;
    u64 doc = 0, read_gen = 0, paint_gen = 0, builds = 0;
    std::shared_ptr<NetView> net;
    u64 cells = 0;
    std::string file, dir;  // what it was read from, and where its sources' names are from
    std::string from;       // (the checkpoint Vivado wrote it from; "": none, the design open there)
    i64 changed = 0;
    View view;
    std::vector<View> before;  // (Backspace)
    std::shared_ptr<const Schematic> sch;
    std::shared_ptr<const std::vector<NetCell>> at;
    SchPlace place;
    int w = 0, h = 0;
    int lit = -1;
    std::optional<NetCell> wanted;  // chosen once it is drawn
    bool fresh = false;             // (another part than was shown)
    int wanted_path = -1;           // a timing path to draw once the design is read
    std::vector<TimingPath> paths;
    u32 missing = 0;
    std::string said;  // (the bottom row)
    bool g = false, behind = false;
    u64 theme = 0;
    float px = 0;
    std::string picture;
    std::deque<std::pair<std::shared_ptr<bool>, std::jthread>> readers, painters;  // (whether each is over: mu)
};

NetlistFeature::~NetlistFeature() {
    if (ui_) ui_->readers.clear(), ui_->painters.clear();  // (stopped and joined, here)
}

NetlistFeature::Ui& NetlistFeature::ui() {
    if (!ui_) ui_ = std::make_shared<Ui>();
    return *ui_;
}

// The newest netlist (or checkpoint) the project's folder holds.
std::string NetlistFeature::newest(const std::string& root, bool checkpoints) const {
    std::vector<std::string> files;
    if (is_remote(root)) {
        for (const std::string& dir : {root, root + "/build"})
            for (const FsEntry& e : fs_list(dir))
                if (!e.dir) files.push_back(dir + "/" + e.name);
    } else {
        files = files_under(root, {".dcp", ".edf", ".edif", ".edn", ".edi", ".vm", ".vg", ".vo", ".vqm", ".v", ".json"}, 4, 2000);
    }
    std::vector<std::pair<i64, std::string>> by_age;
    for (std::string& f : files)
        if (vendor_netlist_name(f) && f.ends_with(".dcp") >= checkpoints) by_age.emplace_back(changed_at(f), std::move(f));
    std::ranges::stable_sort(by_age, [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& [when, path] : by_age) {
        std::string head, why;
        if (fs_read_range(path, 0, 64 << 10, 64 << 10, &head, &why, {}) && vendor_netlist_file(path, head)) return path;
    }
    return {};
}

// "Show the vendor's schematic".
void NetlistFeature::show() {
    Ui& u = ui();
    const Doc* const d = docs_.front_doc();
    if (d && !d->term && !d->ed.path.empty() && d->id != u.doc && vendor_netlist_name(d->ed.path)) {
        const std::string path = full_path(d->ed.path);
        std::string head, why;
        if (fs_read_range(path, 0, 64 << 10, 64 << 10, &head, &why, {}) && vendor_netlist_file(path, head)) return read(path, parent_of(path));
    }
    if (u.net && panels_.tab_open(u.doc)) {
        docs_.show_doc(u.doc);
        if (u.wanted_path >= 0) open_path(std::exchange(u.wanted_path, -1));
        return;
    }
    const std::string root = workspace_.build_root();
    if (root.empty()) return status_.notify("No folder open to look for a netlist in", 1);
    if (const std::string found = newest(root, false); !found.empty()) return read(found, root);
    if (hdl_tools_.tcl_vivado_there()) return ask_vivado({}, false);
    status_.notify("No netlist found: have the build write one (Vivado's write_checkpoint or write_edif, Synplify's .edi or .vm, Radiant's or Diamond's _prim.v)", 1);
}

// "Read the schematic from Vivado".
void NetlistFeature::from_vivado() {
    const std::string root = workspace_.build_root();
    if (root.empty()) return status_.notify("No folder open: Vivado's session runs in the project's", 1);
    ask_vivado(newest(root, true), false);
}

// Vivado's session asked to write the netlist of the design open in it, or
// (none is, or `only`) of a checkpoint, which is closed again.
void NetlistFeature::ask_vivado(const std::string& checkpoint, bool only) {
    Ui& u = ui();
    if (u.asking) return status_.notify(kAsking);
    const std::string root = workspace_.build_root(), dir = root + "/.blit/netlist";
    std::string err;
    if (!fs_mkdirs(dir, &err) || !fs_write(dir + "/blit_netlist.tcl", std::string(vendor_vivado_tcl()), &err)) return status_.notify(err, 1);
    if (!hdl_tools_.tcl_vivado()) return;
    const std::string open = checkpoint.empty() ? "error {no design is open, and the project has no checkpoint (.dcp)}"
                                                : "open_checkpoint " + tcl_quote(checkpoint.starts_with(root + "/") ? checkpoint.substr(root.size() + 1) : checkpoint) + "; set ::blit_opened 1";
    u.asking = true;
    status_.notify(kAsking);
    hdl_tools_.tcl_send("source .blit/netlist/blit_netlist.tcl; set ::blit_opened 0; "
                        "if {" + std::string(only ? "1 || " : "") + "[catch {current_design} ::blit_d] || $::blit_d eq {}} {" + open + "}; "
                        "set ::blit_r [catch {blit_netlist .blit/netlist/vivado.edf} ::blit_e]; "
                        "if {$::blit_opened} {close_design}; if {$::blit_r} {error $::blit_e}; set ::blit_e",
                        [this, dir, root, checkpoint](const TclEvent& e) {
                            if (!ui_) return;
                            ui_->asking = false;
                            status_.unnotify(kAsking);
                            if (!e.ok) {
                                ui_->wanted_path = -1;
                                return status_.notify("Vivado could not write its netlist: " + e.result, 1);
                            }
                            read(dir + "/vivado.edf", root);
                            ui_->from = checkpoint;
                        });
}

void NetlistFeature::read(const std::string& file, const std::string& dir) {
    Ui& u = ui();
    if (u.file != file) u.from.clear();
    u.file = file, u.dir = dir;
    u.changed = changed_at(file);
    std::string at;
    (void)runs_.design(&at, &u.builds);
    const u64 gen = ++u.read_gen;
    ++u.busy;
    u.reading = true;
    status_.notify(kReading);
    for (auto& [over, thread] : u.readers) thread.request_stop();  // (an earlier reading, not wanted now)
    std::weak_ptr<Ui> weak = ui_;
    auto over = std::make_shared<bool>(false);
    std::jthread reader([weak, file, gen, over](std::stop_token stop) {
        Ui::Done r;
        r.gen = gen;
        std::string bytes, places, none;
        if (fs_read_whole(file, &bytes, &r.why, kMostNetlist, stop)) {
            auto nl = std::make_shared<Netlist>();
            if (vendor_netlist_read(std::move(bytes), file, nl.get(), &r.why, &r.closed)) {
                const std::string beside = file.substr(0, file.rfind('.')) + ".places";
                if (fs_kind(beside) == 1) (void)fs_read_whole(beside, &places, &none, kMostNetlist, stop);
                r.net = std::make_shared<NetView>(std::move(nl), vendor_places(places));
                r.cells = r.net->total();
            }
        }
        if (!r.net && r.why.empty()) r.why = "it could not be read";
        if (const std::shared_ptr<Ui> owner = weak.lock()) {
            std::lock_guard l(owner->mu);
            owner->done.push_back(std::move(r));
            *over = true;
        }
        post_wake(Wake::kNetlist);
    });
    u.readers.emplace_back(std::move(over), std::move(reader));
}

void NetlistFeature::done() {
    if (!ui_) return;
    Ui& u = *ui_;
    std::vector<Ui::Done> got;
    {
        std::lock_guard l(u.mu);
        got.swap(u.done);
        for (auto* all : {&u.readers, &u.painters}) std::erase_if(*all, [](const auto& p) { return *p.first; });
    }
    for (Ui::Done& r : got) {
        --u.busy;
        if (r.painted) {
            Doc* const d = docs_.find_doc(u.doc);
            if (r.gen != u.paint_gen || !d || !d->image) continue;
            if (!r.why.empty()) {
                status_.notify("It could not be drawn: " + r.why, 1);
                continue;
            }
            u.sch = std::move(r.sch), u.at = std::move(r.at), d->drawn = std::move(r.drawn);
            u.place = r.place, u.w = r.w, u.h = r.h;
            u.picture = "netlist:" + std::to_string(r.gen) + "/" + d->title;  // (the picture tab's bottom row shows what is after the slash)
            panels_.picture_made(u.picture, r.rgba.data(), r.w, r.h, true);
            ImageTabs::repoint(*d->image, u.picture);
            views_.pictures_unmade([&](const std::string& n) { return !n.starts_with("netlist:") || n == u.picture; });
            const bool fresh = std::exchange(u.fresh, false);
            if (fresh) ImageTabs::drawn(*d->image, static_cast<double>(u.place.scale), 0.6);
            if (const std::optional<NetCell> want = std::exchange(u.wanted, std::nullopt)) {
                int node = -1;
                for (size_t i = 0; i < u.sch->nodes.size() && node < 0; ++i) {
                    const SchNode& n = u.sch->nodes[i];
                    if (n.sym != SchNode::kPort && (*u.at)[static_cast<size_t>(n.index)] == *want) node = static_cast<int>(i);
                }
                if (node >= 0) {
                    choose(node);
                    continue;
                }
            }
            footer();
            if (fresh && u.view.kind == View::kPath)  // (one longer than the tab: from its start)
                for (size_t i = 0; i < u.sch->nodes.size(); ++i)
                    if (u.sch->nodes[i].on_path == 0) reveal(static_cast<int>(i));
            continue;
        }
        if (r.gen != u.read_gen) continue;
        u.reading = false;
        status_.unnotify(kReading);
        if (!r.net) {
            const bool vivado = r.closed && (hdl_tools_.tcl_vivado_there() || hdl_tools_.tcl_vivado());
            if (vivado) {  // (a checkpoint only Vivado can read: it is asked)
                ask_vivado(u.file, true);
                continue;
            }
            u.wanted_path = -1;
            status_.notify(leaf(u.file) + ": " + r.why, 1);
            continue;
        }
        // (The same tab as it was, where that is still in the design.)
        View was = std::move(u.view);
        std::string was_in, was_about;
        const bool again = u.net && panels_.tab_open(u.doc);
        if (again) was_in = u.net->path(was.what.inst), was_about = was.kind == View::kAround ? u.net->name(was.about) : std::string();
        u.net = std::move(r.net), u.cells = r.cells;
        u.before.clear(), u.sch.reset(), u.at.reset(), u.wanted.reset();
        u.lit = -1, u.view = {};
        if (!u.doc || !panels_.tab_open(u.doc)) {
            Doc* const d = docs_.new_doc();
            d->read_only = true;
            u.doc = d->id;
            u.picture = "netlist:0";
            static const u8 kClear[4] = {0, 0, 0, 0};
            panels_.picture_made(u.picture, kClear, 1, 1);
            d->image = panels_.picture_view(u.picture);
        }
        docs_.find_doc(u.doc)->title = "Netlist: " + leaf(u.from.empty() ? u.file : u.from);
        if (!std::exchange(u.behind, false)) docs_.show_doc(u.doc);
        if (const int which = std::exchange(u.wanted_path, -1); which >= 0) {
            open_path(which);
        } else if (again && was.kind == View::kPath) {
            open_path(was.path);
        } else if (const std::optional<NetCell> c = was_about.empty() ? std::nullopt : u.net->find(was_about)) {
            open_around(*c);
        } else {
            const std::optional<NetCell> in = was_in.empty() ? std::nullopt : u.net->find(was_in);
            const std::optional<u32> inst = in ? u.net->into(*in) : std::nullopt;
            open_module(inst.value_or(0), nullptr);
        }
    }
    status_.redraw();
}

void NetlistFeature::sync() {
    if (!ui_ || !ui_->net || !panels_.tab_open(ui_->doc)) return;
    Ui& u = *ui_;
    // (A build has ended: its netlist, where it wrote that anew.)
    std::string dir;
    u64 builds = 0;
    (void)runs_.design(&dir, &builds);
    if (builds != u.builds && !u.reading) {
        u.builds = builds;
        if (u.from.empty() && changed_at(u.file) != u.changed && fs_kind(u.file) == 1) {
            u.behind = !panels_.tab_in_front(u.doc);
            read(u.file, u.dir);
        }
    }
    const TabLooks lk = panels_.tab_looks();
    if (u.sch && (u.theme != lk.theme_gen || u.px != lk.font->px())) paint(u.px != lk.font->px());
}

bool NetlistFeature::busy() const { return ui_ && (ui_->busy > 0 || ui_->asking); }

// ---------------------------------------------------------------- what is shown

void NetlistFeature::open(View v) {
    Ui& u = *ui_;
    if (u.sch || u.busy) {
        u.before.push_back(std::move(u.view));
        if (u.before.size() > 100) u.before.erase(u.before.begin());
    }
    u.view = std::move(v);
    u.lit = -1;
    u.fresh = true;
    paint(true);
    status_.redraw();
}

void NetlistFeature::open_module(u32 inst, const NetCell* chosen) {
    Ui& u = *ui_;
    View v;
    v.what.inst = inst;
    if (chosen && u.sch && u.view.kind == View::kModule && !u.view.some && u.view.what.inst == inst)  // (there already)
        for (size_t i = 0; i < u.sch->nodes.size(); ++i)
            if (const SchNode& n = u.sch->nodes[i]; n.sym != SchNode::kPort && n.index >= 0 && (*u.at)[static_cast<size_t>(n.index)] == *chosen) return choose(static_cast<int>(i));
    if (chosen) u.wanted = *chosen;
    if (u.net->module(inst).cells.size() > kWhole) {
        v.some = true;
        if (chosen) {  // (what is by the chosen cell, of this module)
            for (const NetCell& c : u.net->around(*chosen, 4, kPart))
                if (c.inst == inst) v.what.cells.push_back(c);
        } else {
            v.what.cells = u.net->back(inst, kPart);
        }
    }
    open(std::move(v));
}

void NetlistFeature::open_path(int which) {
    Ui& u = *ui_;
    u.paths = runs_.timing_now();
    const int n = static_cast<int>(u.paths.size());
    auto none = [&](const std::string& why) {
        if (!u.sch && !u.busy) open_module(0, nullptr);  // (something of it)
        status_.notify(why, 1);
    };
    if (!n) return none("No timing paths: run the build with its timing report (report_timing, nextpnr's --report FILE.json), or open one and Show the timing paths");
    View v;
    v.kind = View::kPath;
    v.path = std::clamp(which, 0, n - 1);
    v.order = u.net->path_cells(u.paths[static_cast<size_t>(v.path)], &u.missing);
    if (v.order.empty()) return none("None of the path's cells is in " + leaf(u.file) + ": they are from different builds, or named by another tool");
    v.what.flat = true;
    v.what.cells = v.order;
    // (From one path to another: Backspace goes to what was before them.)
    if (u.view.kind == View::kPath && u.sch) {
        u.view = std::move(v);
        u.lit = -1, u.fresh = true;
        paint(true);
        return status_.redraw();
    }
    open(std::move(v));
}

void NetlistFeature::open_around(const NetCell& c) {
    Ui& u = *ui_;
    View v;
    v.kind = View::kAround;
    v.about = c;
    v.what.flat = true;
    v.what.cells = u.net->around(c, 1, kPart);
    u.wanted = c;
    open(std::move(v));
}

// The cell chosen (false: none, or a port).
bool NetlistFeature::chosen(NetCell* c) const {
    const Ui& u = *ui_;
    if (!u.sch || u.lit < 0 || static_cast<size_t>(u.lit) >= u.sch->nodes.size()) return false;
    const SchNode& n = u.sch->nodes[static_cast<size_t>(u.lit)];
    if (n.sym == SchNode::kPort || n.index < 0 || static_cast<size_t>(n.index) >= u.at->size()) return false;
    *c = (*u.at)[static_cast<size_t>(n.index)];
    return true;
}

void NetlistFeature::grow(bool drivers) {
    Ui& u = *ui_;
    NetCell c;
    if (!chosen(&c)) return status_.notify("Choose a cell first: h j k l, or a click");
    if (!u.view.what.flat && u.view.what.cells.empty()) return status_.notify("The whole module is drawn: a shows what is around the cell, in other modules too");
    std::vector<NetCell> more = drivers ? u.net->drivers(c) : u.net->loads(c);
    const bool any = !more.empty();
    std::erase_if(more, [&](const NetCell& x) { return (!u.view.what.flat && x.inst != u.view.what.inst) || std::ranges::find(u.view.what.cells, x) != u.view.what.cells.end(); });
    if (more.empty()) {
        const std::string what = drivers ? "What drives it" : "What it drives";
        return status_.notify(any ? what + " is drawn already, or in another module (a draws those too)" : what + " is only ports, and nets of many cells such as clocks");
    }
    if (u.view.what.cells.size() + more.size() > kMostDrawn) return status_.notify("That is too much to draw at once: a starts again from the chosen cell", 1);
    u.view.what.cells.insert(u.view.what.cells.end(), more.begin(), more.end());
    u.wanted = c;
    paint(true);
}

void NetlistFeature::path_through() {
    Ui& u = *ui_;
    NetCell c;
    if (!chosen(&c)) return status_.notify("Choose a cell first: h j k l, or a click");
    const std::vector<TimingPath> paths = runs_.timing_now();
    if (paths.empty()) return open_path(0);
    for (size_t i = 0; i < paths.size(); ++i) {
        u32 missing = 0;
        const std::vector<NetCell> cells = u.net->path_cells(paths[i], &missing);
        if (std::ranges::find(cells, c) == cells.end()) continue;
        u.wanted = c;
        return open_path(static_cast<int>(i));
    }
    status_.notify("On none of the " + count(paths.size(), "timing path") + " the report has: " + u.net->name(c));
}

void NetlistFeature::show_path(size_t which) {
    Ui& u = ui();
    u.wanted_path = static_cast<int>(which);
    show();
    if (!u.busy && !u.asking) u.wanted_path = -1;  // (nothing to read: said)
}

// The picture made again, on a thread: laid out anew, or as it is with another cell lit.
void NetlistFeature::paint(bool relayout) {
    Ui& u = *ui_;
    if (!u.net || !panels_.tab_open(u.doc)) return;
    const TabLooks lk = panels_.tab_looks();
    u.theme = lk.theme_gen, u.px = lk.font->px();
    DiagramPalette pal;
    md_ink_colours(*lk.colours, lk.theme->bg, pal.ink);
    std::copy(lk.theme->bg, lk.theme->bg + 3, pal.bg);
    const float density = std::max(1.0f, lk.density), size = lk.font->px() / density;
    const u64 gen = ++u.paint_gen;
    ++u.busy;
    if (relayout) u.sch.reset();
    if (relayout)
        for (auto& [over, thread] : u.painters) thread.request_stop();  // (an earlier part, not wanted now)
    auto over = std::make_shared<bool>(false);
    std::weak_ptr<Ui> weak = ui_;
    std::jthread painter([weak, over, gen, pal, density, size, net = u.net, what = u.view.what, order = u.view.order, had = u.sch, at = u.at, lit = u.lit, path = lk.font->path(), index = lk.font->index(),
                          fallbacks = font_fallbacks()](std::stop_token stop) {
        DiagramFont font;
        font.open(path, index, fallbacks);
        DiagramStyle st;
        st.font = &font;
        st.size = size;
        st.room = 1e6f;
        st.palette = pal;
        st.stop = stop;
        Ui::Done r;
        r.painted = true, r.gen = gen;
        r.sch = had, r.at = at;
        if (!r.sch) {
            NetPart part = net->part(what);
            auto s = std::make_shared<Schematic>();
            SchOptions opt;
            if (std::ranges::find(part.drawn, false) != part.drawn.end()) opt.cells = &part.drawn;
            if (part.netlist.modules[0].cells.empty() && part.netlist.modules[0].ports.empty()) r.why = "there is nothing in it";
            else if (!schematic_build(part.netlist, part.netlist.modules[0], opt, st, s.get(), &r.why)) r.why = r.why.empty() ? "it could not be laid out" : r.why;
            for (SchNode& n : s->nodes)
                if (n.sym != SchNode::kPort && n.index >= 0)
                    if (const auto it = std::ranges::find(order, part.cells[static_cast<size_t>(n.index)]); it != order.end()) n.on_path = static_cast<i32>(it - order.begin());
            r.at = std::make_shared<const std::vector<NetCell>>(std::move(part.cells));
            r.sch = std::move(s);
        }
        if (r.why.empty()) {
            Drawing dr;
            schematic_draw(*r.sch, st, lit, &dr);
            r.place = schematic_place(*r.sch, size, density, kSide);
            RasterImage img(std::max(1, static_cast<int>(std::ceil(dr.w * r.place.scale))), std::max(1, static_cast<int>(std::ceil(dr.h * r.place.scale))));
            diagram_paint(dr, r.place.scale, font, &img);
            diagram_opaque(img, pal);
            r.w = img.w(), r.h = img.h();
            r.rgba = std::move(img.pixels());
            r.drawn = std::make_shared<const Drawing>(std::move(dr));
        }
        if (const std::shared_ptr<Ui> owner = weak.lock()) {
            std::lock_guard l(owner->mu);
            owner->done.push_back(std::move(r));
            *over = true;
        }
        post_wake(Wake::kNetlist);
    });
    u.painters.emplace_back(std::move(over), std::move(painter));
}

// The bottom row: what is chosen, else what is shown; and its keys.
void NetlistFeature::footer() {
    Ui& u = *ui_;
    const Doc* const d = docs_.find_doc(u.doc);
    if (!d || !d->image || !u.net) return;
    std::string info;
    NetCell c;
    const bool cell = chosen(&c);
    bool sub = false;
    if (cell) {
        const NlCell& n = u.net->cell(c);
        sub = n.submodule;
        info = n.type + " " + u.net->name(c);
        for (const auto& [key, value] : n.params)
            if ((key == "INIT" || key == "init") && value.size() <= 24) info += kDot + key + " " + value;
        if (u.view.kind == View::kPath)
            if (const std::vector<TimingHop>& hops = u.paths[static_cast<size_t>(u.view.path)].hops; !hops.empty()) {
                // (when the path leaves it: the last of its hops)
                double when = 0;
                for (const TimingHop& h : hops)
                    if (!h.net && h.at > 0)
                        if (const std::optional<NetCell> x = u.net->find(timing_cell(h.name)); x && *x == c) when = h.at;
                if (when > 0) info += kDot + ("at " + ns(when, false));
            }
    } else if (u.sch && u.lit >= 0) {
        info = "port " + u.sch->nodes[static_cast<size_t>(u.lit)].name;
    } else if (u.view.kind == View::kPath) {
        const TimingPath& p = u.paths[static_cast<size_t>(u.view.path)];
        info = "path " + std::to_string(u.view.path + 1) + " of " + std::to_string(u.paths.size()) + kDot + timing_cell(p.from) + " \xE2\x86\x92 " + timing_cell(p.to);
        if (p.has_slack) info += kDot + ns(p.slack, true) + (p.slack < 0 ? ", fails" : "");
        if (u.missing) info += kDot + std::to_string(u.missing) + " of its cells not in this netlist";
    } else if (u.view.kind == View::kAround) {
        info = "around " + u.net->name(u.view.about);
    } else {
        const NlModule& m = u.net->module(u.view.what.inst);
        const std::string in = u.net->path(u.view.what.inst);
        info = (in.empty() ? "" : in + " (") + m.shown + (in.empty() ? "" : ")") + kDot;
        info += u.view.some ? std::to_string(u.view.what.cells.size()) + " of its " + count(m.cells.size(), "cell") : count(m.cells.size(), "cell");
        if (u.cells != m.cells.size()) info += kDot + count(u.cells, "primitive") + " in the design";
        if (!u.net->netlist().creator.empty()) info += kDot + u.net->netlist().creator;
    }
    std::vector<std::pair<std::string, std::string>> keys{{"h j k l", "move"}};
    if (cell) keys.push_back({"Enter", sub ? "into" : "its source"});
    if (!u.before.empty()) keys.push_back({"Backspace", "back"});
    if (cell && !sub) keys.push_back({"a", "around it"}), keys.push_back({"t", "its timing path"});
    if (cell && !sub && (u.view.what.flat || u.view.some)) keys.push_back({"< >", "more"});
    keys.push_back({"n", "timing paths"}), keys.push_back({"/", "find"}), keys.push_back({"+ - 0", "zoom"});
    u.said = info;
    ImageTabs::footer(*d->image, std::move(info), std::move(keys));
}

void NetlistFeature::choose(int node) {
    Ui& u = *ui_;
    u.lit = node;
    footer();
    paint(false);
    reveal(node);
    status_.redraw();
}

void NetlistFeature::reveal(int node) {
    const Ui& u = *ui_;
    const Doc* const d = docs_.find_doc(u.doc);
    if (!d || !d->image || !u.sch || node < 0) return;
    const SchNode& n = u.sch->nodes[static_cast<size_t>(node)];
    const float w = u.sch->w + 2 * u.place.margin, h = u.sch->h + 2 * u.place.margin;
    ImageTabs::reveal(*d->image, static_cast<double>((n.x + n.w / 2 + u.place.margin) / w), static_cast<double>((n.y + n.h / 2 + u.place.margin) / h));
}

// The chosen cell's source: where the tool says, else where the design's index finds its name.
void NetlistFeature::source() {
    const Ui& u = *ui_;
    NetCell c;
    if (!chosen(&c)) {
        if (u.sch && u.lit >= 0) return hdl_tools_.hdl_go_path((u.net->path(u.view.what.inst).empty() ? "" : u.net->path(u.view.what.inst) + "/") + u.sch->nodes[static_cast<size_t>(u.lit)].name);
        return status_.notify("Choose a cell first: h j k l, or a click");
    }
    std::string said, file;
    u32 line = 0, col = 0;
    if (!netlist_src(u.net->source(c), &said, &line, &col)) return hdl_tools_.hdl_go_path(u.net->name(c));
    // (As the tool was given it, from where it ran: the design's folder or
    // one above it. Written on another machine, or the design moved since:
    // by as much of its path's end as is here.)
    if (said.starts_with('/') && fs_kind(said) == 1) file = said;
    for (std::string end = said; file.empty() && !end.empty();) {
        std::string dir = u.dir;
        for (int up = 0; up < 4 && dir.size() > 1 && file.empty(); ++up, dir = parent_of(dir))
            for (const char* in : {"/", "/rtl/", "/src/", "/hdl/"})
                if (file.empty() && fs_kind(dir + in + end) == 1) file = dir + in + end;
        const size_t cut = end.find('/');
        end = cut == std::string::npos ? std::string() : end.substr(cut + 1);
    }
    if (file.empty()) return status_.notify(said + ", which the netlist was made from, is not here", 1);
    docs_.go_to(file, line, col);
}

bool NetlistFeature::click(Doc& d, float px, float py) {
    if (!ui_ || !ui_->sch || d.id != ui_->doc || !d.image) return false;
    double ix = 0, iy = 0;
    if (!ImageTabs::picture_at(*d.image, px, py, &ix, &iy)) return false;
    const SchPlace& at = ui_->place;
    const int node = schematic_hit(*ui_->sch, static_cast<float>(ix) / at.scale - at.margin, static_cast<float>(iy) / at.scale - at.margin);
    if (node < 0) return false;
    if (node != ui_->lit) {
        ui_->lit = node;
        footer();
        paint(false);
    }
    return true;
}

bool NetlistFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->net || !ui_->doc || !panels_.tab_in_front(ui_->doc)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    Ui& u = *ui_;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const auto take = [&] { panels_.key_taken(); };
    NetCell c;
    if (std::exchange(u.g, false) && k.key == SDLK_D && !shift) return take(), source(), true;
    int dx = 0, dy = 0;
    if (k.key == SDLK_LEFT || k.key == SDLK_H) dx = -1;
    else if (k.key == SDLK_RIGHT || k.key == SDLK_L) dx = 1;
    else if (k.key == SDLK_UP || k.key == SDLK_K) dy = -1;
    else if (k.key == SDLK_DOWN || k.key == SDLK_J) dy = 1;
    if ((dx || dy) && !shift) {
        take();
        if (!u.sch) return true;
        int to = schematic_step(*u.sch, u.lit, dx, dy);
        if (u.lit < 0 && !u.view.order.empty())  // (a path's: its start first)
            for (size_t i = 0; i < u.sch->nodes.size(); ++i)
                if (u.sch->nodes[i].on_path == 0) to = static_cast<int>(i);
        if (to >= 0 && to != u.lit) choose(to);
        return true;
    }
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            take();
            if (chosen(&c))
                if (const std::optional<u32> in = u.net->into(c)) return open_module(*in, nullptr), true;
            return source(), true;
        case SDLK_BACKSPACE:
            take();
            if (u.before.empty()) {  // (none: out of the module)
                if (u.view.what.flat || !u.view.what.inst) return true;
                const u32 inst = u.view.what.inst;
                open_module(u.net->parent(inst), nullptr);
                u.before.clear();
                return true;
            }
            u.view = std::move(u.before.back());
            u.before.pop_back();
            u.lit = -1, u.fresh = true;
            if (u.view.kind == View::kPath) (void)u.net->path_cells(u.paths[static_cast<size_t>(u.view.path)], &u.missing);
            paint(true);
            status_.redraw();
            return true;
        case SDLK_G:
            if (shift) return false;
            u.g = true;
            return take(), true;
        case SDLK_A:
            if (shift) return false;
            take();
            if (!chosen(&c)) return status_.notify("Choose a cell first: h j k l, or a click"), true;
            if (u.net->into(c)) return status_.notify("That is a module: Enter goes into it"), true;
            return open_around(c), true;
        case SDLK_LESS:
        case SDLK_GREATER: return take(), grow(k.key == SDLK_LESS), true;
        case SDLK_COMMA:
        case SDLK_PERIOD:
            if (!shift) return false;
            return take(), grow(k.key == SDLK_COMMA), true;
        case SDLK_T: return take(), path_through(), true;
        case SDLK_N: {
            take();
            const int n = std::max(1, static_cast<int>(runs_.timing_now().size()));
            open_path(u.view.kind != View::kPath ? (shift ? n - 1 : 0) : (u.view.path + (shift ? n - 1 : 1)) % n);
            return true;
        }
        case SDLK_M:
            take();
            if (chosen(&c)) open_module(c.inst, &c);
            else open_module(u.view.what.inst, nullptr);
            return true;
        case SDLK_SLASH:
            take();
            status_.ask("Find a cell by its name", {}, [this](const std::string& typed) {
                if (!ui_ || !ui_->net || typed.empty()) return;
                NetCell now;
                const std::optional<NetCell> found = ui_->net->search(typed, chosen(&now) ? std::optional(now) : std::nullopt);
                if (!found) return status_.notify("No cell of the netlist has \"" + typed + "\" in its name", 1);
                open_module(found->inst, &*found);
            });
            return true;
        case SDLK_R:
            take();
            if (u.file.ends_with("/.blit/netlist/vivado.edf")) ask_vivado(u.from, !u.from.empty());
            else read(u.file, u.dir);
            return true;
        case SDLK_ESCAPE:
            if (u.lit < 0) return false;
            take();
            choose(-1);
            return true;
        default: return false;
    }
}

std::string NetlistFeature::dump() const {
    if (!ui_ || !ui_->net) return "no netlist";
    const Ui& u = *ui_;
    const Doc* const d = docs_.find_doc(u.doc);
    if (!d) return "no tab";
    std::string out = d->title + " | " + u.net->netlist().creator + " | ";
    if (u.view.kind == View::kPath) out += "path " + std::to_string(u.view.path + 1) + " of " + std::to_string(u.paths.size());
    else if (u.view.kind == View::kAround) out += "around " + u.net->name(u.view.about);
    else out += "module " + (u.view.what.inst ? u.net->path(u.view.what.inst) : std::string("top")) + (u.view.some ? ", some of it" : "");
    out += " | " + std::to_string(u.cells) + " in the design | back " + std::to_string(u.before.size()) + " | ";
    if (!u.sch) return out + "nothing drawn";
    out += u.lit < 0 ? "none chosen" : "chosen " + u.sch->nodes[static_cast<size_t>(u.lit)].name;
    if (u.view.kind == View::kPath) {
        std::vector<std::string> on(u.view.order.size());
        for (const SchNode& n : u.sch->nodes)
            if (n.on_path >= 0) on[static_cast<size_t>(n.on_path)] = n.name;
        out += " | on it";
        for (const std::string& n : on) out += " " + n;
        if (u.missing) out += " (" + std::to_string(u.missing) + " missing)";
    }
    return out + "\nbottom row: " + u.said + "\n" + schematic_dump(*u.sch);
}

bool NetlistFeature::window_at(const std::string& cell, float* px, float* py) const {
    if (!ui_ || !ui_->sch) return false;
    const Doc* const d = docs_.find_doc(ui_->doc);
    if (!d || !d->image) return false;
    const SchPlace& at = ui_->place;
    for (const SchNode& n : ui_->sch->nodes)
        if (n.name == cell) return ImageTabs::window_at(*d->image, static_cast<double>((n.x + n.w / 2 + at.margin) * at.scale), static_cast<double>((n.y + n.h / 2 + at.margin) * at.scale), px, py);
    return false;
}

}  // namespace blit

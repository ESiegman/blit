// The diagram tabs: each a page of a feature's diagrams (diagrampage.hpp),
// laid out and painted on a thread of its own (diagramtab.hpp, then the
// diagrams' rasterizer), the picture shown as the picture tabs show theirs.
// A Graphviz file's (.dot, .gv), a block design's (.bd), a memory map's
// (.memmap, a linker script's) or a diagram language's (.puml, .d2,
// .mmd...) tab beside its text follows it: painted
// again as it is edited.
#include "appdiagramview.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "blockdesign.hpp"
#include "diagramlang.hpp"
#include "diagramsave.hpp"
#include "pngwrite.hpp"
#include "diagramtab.hpp"
#include "doc.hpp"
#include "docsaccess.hpp"
#include "dot.hpp"
#include "fsio.hpp"
#include "gpugraph.hpp"
#include "imagetabs.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "sysblocks.hpp"
#include "timingcheck.hpp"
#include "uipaint.hpp"
#include "look.hpp"
#include "memmap.hpp"
#include "queuemodel.hpp"
#include "frame.hpp"
#include "wake.hpp"

namespace blit {

constexpr float kDiagramSide = 4096;  // pixels a diagram's picture may have on a side

// A diagram tab's state (Doc::diagram).
struct DiagramView {
    DiagramPage page;
    size_t part = 0;           // the diagram shown
    std::vector<size_t> back;  // those gone into from (Backspace)
    int chosen = -1;           // a node of the page, or -1
    bool from_top = false;     // (the first after a page that said to wait)
    bool centre = false;       // (chosen as it opened: brought into view once it is drawn)
    bool turned = false;       // (another diagram of the page, no node chosen: from its top left once it is drawn)
    u64 follows = 0;           // the file's tab it is the picture of (0: none)
    u64 follows_rev = ~0ull;   // (its text as last drawn)
    u64 gen = 0;               // each painting's number
    u64 look = 0;              // what it was painted in (the theme, the font, the density)
    bool painting = false;
    std::string picture;  // the picture shown
    std::shared_ptr<DiagramKept> kept = std::make_shared<DiagramKept>();  // (its last layouts: another node lit is drawn in the same places)
    std::vector<DiagramPlaced> placed;
    float scale = 1;  // its picture's pixels to a point
    int w = 0, h = 0;  // its picture's size
    u64 tables = 0;    // its tables' tab (t), or 0
    std::vector<std::string> table_links;  // (each of that tab's lines' place, Enter's)
    std::string why;  // (it could not be drawn)
    DiagramGeometry geo;  // the diagram's own (a canvas's grid; the tests: DiagramGeometry::dump)
    std::string next;  // the node to choose once its file is read again (choose_next)
    bool next_set = false;
};

struct DiagramViewFeature::Ui {
    struct Done {
        u64 doc = 0, gen = 0;
        int w = 0, h = 0;
        std::vector<u8> rgba;
        std::vector<DiagramPlaced> placed;
        float scale = 1;
        std::string why;
        DiagramGeometry geo;
    };
    struct Job {
        u64 doc = 0;
        std::jthread thread;
        std::shared_ptr<std::atomic<bool>> over;
    };
    std::mutex mu;
    std::vector<Done> done;
    std::vector<Job> jobs;
    int busy = 0;  // paintings not yet taken in
    std::vector<GridDeco> decos[kMaxViews];
    u64 lit_tab = 0;    // the diagram tab whose node's lines were lit last,
    std::string lit;    // the node, by its diagram and its lines,
    std::string shown;  // and (for the tests) each split's lines lit
};

DiagramViewFeature::~DiagramViewFeature() {
    if (!ui_) return;
    std::vector<Ui::Job> jobs;
    {
        std::lock_guard l(ui_->mu);
        jobs.swap(ui_->jobs);
    }
    jobs.clear();  // (each asked to stop and joined, here, before the state they put results in goes)
}

DiagramViewFeature::Ui& DiagramViewFeature::ui() {
    if (!ui_) ui_ = std::make_shared<Ui>();
    return *ui_;
}

namespace {

std::string leaf(const std::string& path) { return std::string(path_base(path)); }

// A file drawn as a diagram: its page, from its text.
DiagramPage file_page(const std::string& path, const std::string& text) {
    DiagramPage p;
    const std::string name = leaf(path);
    p.title = "Diagram: " + (name.empty() ? std::string("untitled") : name);
    if (path.ends_with(".bd")) {
        std::string why;
        p = bd_page(text, &why);
        p.title = "Block design: " + name;
        if (p.diagrams.empty()) p.heading = name, p.diagrams.push_back({"", "", why, {}});
        return p;
    }
    if (memmap_file(path)) {
        if (memmap_script(path)) {  // (a linker script: as the map it says)
            const MemMap m = memmap_from_ld(text, nullptr);
            return memmap_page(m, memmap_text(m), path);
        }
        p = memmap_page(memmap_parse(text), text, path);
        p.keys = {{"a", "section"}, {"r", "region"}, {"c", "change"}, {"x", "take out"}, {"J K", "move"}, {"w", "write .ld and .h"}};
        return p;
    }
    const DiagramLanguage* language = diagram_file_language(path);
    if (language && language == diagram_fence("wavedrom")) {  // (its constraints as its nodes)
        p = timing_page(name, text, path, 1);
        p.title = "Diagram: " + name;
        return p;
    }
    if (sys_file(path)) return sys_page(name, text, path);  // (its ports and wires as nodes too, with a canvas's keys)
    if (queue_file(path)) return queue_page_wait(name);  // (worked out on a worker: appqueues.cpp)
    p.heading = name;
    if (language) {
        for (DiagramSaid& d : language->read(text)) {
            // (what it has that is not drawn, each at its line, under its name)
            std::string about;
            for (const std::string& left : d.left_out) about += (about.empty() ? "" : "\n") + left;
            for (DiagramSaidNode& n : d.nodes) p.nodes.push_back({p.diagrams.size(), std::move(n.id), std::move(n.about), path, n.line, -1});
            p.diagrams.push_back({std::move(d.name), std::move(d.mermaid), std::move(d.why), std::move(about), -1, std::move(d.lines)});
        }
        return p;
    }
    std::string why;
    if (GpuGraph g; gpu_graph_dot(text, &g, &why) || !why.empty()) {  // (what CUDA, HIP or SYCL printed of a graph for a GPU)
        if (why.empty()) p = gpu_graph_page(g, path, 0, name);
        else p.diagrams.push_back({"", "", why, {}});
        p.title = "Diagram: " + name;
        return p;
    }
    std::vector<DotNode> nodes;
    std::string chart = dot_to_mermaid(text, &why, &nodes);
    p.diagrams.push_back({"", std::move(chart), why, {}});
    for (size_t i = 0; i < nodes.size(); ++i)  // (each its own: the flowchart's nK, the line DOT first names it on)
        p.nodes.push_back({0, "n" + std::to_string(i), nodes[i].id + (nodes[i].label.empty() ? "" : " \xC2\xB7 " + nodes[i].label), path, nodes[i].line, -1});
    return p;
}

// The face a diagram tab's words are in: the UI's (an application's
// drawing, not code), else the code font's.
const std::string& diagram_face() {
    static const std::string face = ui_face_file();  // (the same while blit runs)
    return face;
}

u64 look_of(const TabLooks& lk) {
    u64 h = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n) {
        for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const u8*>(p)[i]) * 1099511628211ull;
    };
    mix(&lk.theme_gen, sizeof lk.theme_gen);
    if (lk.font) {
        const std::string path = lk.font->path();
        const float px = lk.font->px();
        mix(path.data(), path.size()), mix(&px, sizeof px);
    }
    mix(&lk.density, sizeof lk.density);
    return h;
}

}  // namespace

namespace {

// The chosen node brought into view, where it is out of sight.
void to_view(Doc& d, const DiagramView& v) {
    for (const DiagramPlaced& p : v.placed)
        if (p.node == v.chosen && v.w > 0 && v.h > 0) return ImageTabs::reveal(*d.image, (p.x + p.w / 2) * v.scale / v.w, (p.y + p.h / 2) * v.scale / v.h);
}

// The page a view opens on: the diagram of the node it has chosen, else its first.
void take_page(DiagramView& v, DiagramPage page) {
    v.page = std::move(page);
    v.back.clear();
    v.chosen = v.page.chosen >= 0 && static_cast<size_t>(v.page.chosen) < v.page.nodes.size() ? v.page.chosen : -1;
    v.part = v.chosen >= 0 ? v.page.nodes[static_cast<size_t>(v.chosen)].diagram : 0;
    v.centre = v.chosen >= 0;
}

// The page a view shows from now, as what it is of changed: the diagram on
// show and the node chosen (by its id) are kept, or the one asked for.
void page_again(DiagramView& v, DiagramPage page) {
    std::string id = v.chosen >= 0 && static_cast<size_t>(v.chosen) < v.page.nodes.size() ? v.page.nodes[static_cast<size_t>(v.chosen)].id : std::string();
    if (v.next_set) id = std::exchange(v.next, {}), v.next_set = false, v.centre = !id.empty();
    v.from_top = v.page.waiting && !page.waiting;
    v.page = std::move(page);
    v.chosen = -1;
    const size_t n = v.page.diagrams.size();
    if (v.part >= n) v.part = 0, v.back.clear();
    std::erase_if(v.back, [&](size_t p) { return p >= n; });
    for (size_t k = 0; k < v.page.nodes.size() && !id.empty(); ++k)
        if (v.page.nodes[k].diagram == v.part && v.page.nodes[k].id == id) v.chosen = static_cast<int>(k);
}

}  // namespace

u64 DiagramViewFeature::open(DiagramPage page) {
    for (Doc* dp : docs_.open_docs())
        if (dp->diagram && !dp->diagram->follows && dp->title == page.title) {  // (shown again: the same tab, its page from now)
            const u64 id = dp->id;
            take_page(*dp->diagram, std::move(page));
            docs_.show_doc(id);
            paint(*dp);
            return id;
        }
    auto v = std::make_shared<DiagramView>();
    take_page(*v, std::move(page));
    Doc* d = docs_.new_doc();
    d->title = v->page.title;
    d->read_only = true;
    d->diagram = v;
    v->picture = "diagram:" + std::to_string(d->id) + ":0";
    static const u8 kClear[4] = {0, 0, 0, 0};
    panels_.picture_made(v->picture, kClear, 1, 1);
    d->image = panels_.picture_view(v->picture);
    const u64 id = d->id;
    docs_.show_doc(id);
    paint(*d);
    return id;
}

void DiagramViewFeature::again(u64 tab, DiagramPage page) {
    Doc* const d = docs_.find_doc(tab);
    if (!d || !d->diagram) return;
    DiagramView& v = *d->diagram;
    page_again(v, std::move(page));
    d->title = v.page.title;
    tables_again(v);
    paint(*d);
    status_.redraw();
}

// Its tables, where they are open: made again, where they are.
void DiagramViewFeature::tables_again(DiagramView& v) {
    if (!v.tables || !panels_.tab_open(v.tables)) return;
    DiagramText t = diagram_tables(v.page.details);
    v.table_links = std::move(t.links);
    panels_.view_fill(v.tables, std::move(t.text), std::move(t.off), std::move(t.style), -1, 0);
}

u64 DiagramViewFeature::beside() {
    Doc* const front = docs_.front_doc();
    if (!front) return 0;
    if (front->diagram && front->diagram->follows) {  // (its picture: back to its text)
        Pane* p = nullptr;
        size_t at = 0;
        if (layout_.tab_find(front->diagram->follows, &p, &at)) layout_.tab_focus_at(p, at);
        return 0;
    }
    if (!diagram_file(front->ed.path)) return status_.notify("Not a file drawn as a diagram (.dot, .puml, .d2, .mmd, .c4, .blocks, .queues, .wavedrom, .bd, .memmap, .ld)", 1), 0;
    const u64 id = front->id;
    for (Doc* dp : docs_.open_docs())
        if (!layout_.preview_here() && dp->diagram && dp->diagram->follows == id) {
            layout_.tab_to_front(dp->id);
            status_.redraw();
            return dp->id;
        }
    Pane* const editing = input_.keys_split();
    Pane* into = layout_.split_beside(editing);
    if (!into) into = editing;
    Doc* d = layout_.new_doc_in(into);
    auto v = std::make_shared<DiagramView>();
    v->follows = id;
    v->follows_rev = front->ed.revision();
    v->page = file_page(front->ed.path, front->ed.buf.text(0, front->ed.buf.size()));
    d->title = v->page.title;
    d->read_only = true;
    d->diagram = v;
    v->picture = "diagram:" + std::to_string(d->id) + ":0";
    static const u8 kClear[4] = {0, 0, 0, 0};
    panels_.picture_made(v->picture, kClear, 1, 1);
    d->image = panels_.picture_view(v->picture);
    const u64 made = d->id;
    paint(*d);
    input_.keys_back(editing);
    status_.redraw();
    return made;
}

// What a diagram tab is drawn in, now.
DiagramViewFeature::Look DiagramViewFeature::look_now() {
    const TabLooks lk = panels_.tab_looks();
    Look out;
    DiagramPalette& pal = out.palette;
    md_ink_colours(*lk.colours, lk.theme->bg, pal.ink);
    std::copy(lk.theme->bg, lk.theme->bg + 3, pal.bg);
    // (Boxes in a neutral grey, their words in the UI face: the chosen one,
    // lit in the accent, is what stands out.)
    std::copy(pal.ink[kMdMuted], pal.ink[kMdMuted] + 3, pal.ink[kMdBorder]);
    out.font_path = diagram_face().empty() ? lk.font->path() : diagram_face();
    out.font_index = diagram_face().empty() ? lk.font->index() : 0;
    out.density = std::max(1.0f, lk.density);
    out.size = lk.font->px() / out.density;
    out.fallbacks = font_fallbacks();
    return out;
}

u64 DiagramViewFeature::follows(std::string* node) {
    const Doc* const d = docs_.front_doc();
    node->clear();
    if (!d || !d->diagram) return 0;
    const DiagramView& v = *d->diagram;
    if (v.chosen >= 0 && static_cast<size_t>(v.chosen) < v.page.nodes.size()) *node = v.page.nodes[static_cast<size_t>(v.chosen)].id;
    return v.follows;
}

// The tab's diagram laid out and painted on a thread, its chosen node lit;
// the picture comes back as Wake::kDiagram.
void DiagramViewFeature::paint(Doc& d) {
    DiagramView& v = *d.diagram;
    Ui& u = ui();
    v.look = look_of(panels_.tab_looks());
    v.painting = true;
    const u64 gen = ++v.gen;
    Look look = look_now();
    auto over = std::make_shared<std::atomic<bool>>(false);
    std::lock_guard l(u.mu);
    ++u.busy;
    // (the threads that are over let go of: joined, as they are done)
    std::erase_if(u.jobs, [](const Ui::Job& j) { return j.over->load(); });
    // (An earlier painting of this tab, whose picture would be dropped, gives up.)
    for (Ui::Job& j : u.jobs)
        if (j.doc == d.id) j.thread.request_stop();
    std::weak_ptr<Ui> weak = ui_;
    u.jobs.push_back({d.id, std::jthread([weak, over, id = d.id, gen, page = v.page, part = v.part, chosen = v.chosen, kept = v.kept, look = std::move(look)](std::stop_token stop) {
                          Ui::Done r;
                          r.doc = id, r.gen = gen;
                          DiagramFont font;
                          font.open(look.font_path, look.font_index, look.fallbacks);
                          DiagramStyle st;
                          st.font = &font;
                          st.size = look.size;
                          st.room = 1e6f;  // (as wide as it is: the tab zooms)
                          st.palette = look.palette;
                          st.stop = stop;
                          st.today = diagram_today();
                          st.canvas = true;
                          st.kept = kept;
                          Drawing dr;
                          (void)diagram_tab_draw(page, part, chosen, st, &dr, &r.placed, &r.why, &r.geo);
                          if (!stop.stop_requested()) {  // (stopped: only said to be over, as its number is not the last)
                              // (at the display's density, no side more than a picture may have)
                              const float scale = std::min({look.density, kDiagramSide / std::max(1.0f, dr.w), kDiagramSide / std::max(1.0f, dr.h)});
                              RasterImage img(std::max(1, static_cast<int>(std::ceil(dr.w * scale))), std::max(1, static_cast<int>(std::ceil(dr.h * scale))));
                              diagram_paint(dr, scale, font, &img);
                              diagram_opaque(img, look.palette);
                              r.w = img.w(), r.h = img.h(), r.scale = scale;
                              r.rgba = std::move(img.pixels());
                          }
                          if (const std::shared_ptr<Ui> owner = weak.lock()) {
                              std::lock_guard held(owner->mu);
                              owner->done.push_back(std::move(r));
                          }
                          over->store(true);
                          post_wake(Wake::kDiagram);
                      }),
                      over});
}

void DiagramViewFeature::done() {
    if (!ui_) return;
    std::vector<Ui::Done> got;
    {
        std::lock_guard l(ui_->mu);
        got.swap(ui_->done);
        ui_->busy -= static_cast<int>(got.size());
    }
    for (Ui::Done& r : got) {
        Doc* d = docs_.find_doc(r.doc);
        if (!d || !d->diagram || !d->image) continue;
        DiagramView& v = *d->diagram;
        if (r.gen != v.gen) continue;  // (another since)
        v.painting = false;
        // (A canvas that grew to its left or its top: what it shows stays where it is.)
        const auto grid = [](const DiagramGeometry& g, float s) { return std::pair{(g.off_x + g.at_x) * s, (g.off_y + g.at_y) * s}; };
        const bool held = v.geo.cell > 0 && r.geo.cell > 0 && v.w > 0 && v.h > 0;
        const auto was = grid(v.geo, v.scale), now = grid(r.geo, r.scale);
        if (held) ImageTabs::resized(*d->image, v.w, v.h, r.w, r.h, static_cast<double>(now.first - was.first), static_cast<double>(now.second - was.second));
        v.placed = std::move(r.placed), v.scale = r.scale, v.why = std::move(r.why), v.geo = std::move(r.geo);
        v.w = r.w, v.h = r.h;
        v.picture = "diagram:" + std::to_string(d->id) + ":" + std::to_string(r.gen) + "/" + d->title;  // (the picture tab's bottom row shows what is after the slash)
        panels_.picture_made(v.picture, r.rgba.data(), r.w, r.h, true);
        ImageTabs::repoint(*d->image, v.picture);
        // (fitted to the tab, but no smaller than 70% of the size its words
        // are drawn at: a wide diagram in a narrow split is moved about, not
        // shrunk past reading; plots are read by their shape, whole)
        ImageTabs::drawn(*d->image, v.scale, v.part < v.page.diagrams.size() && v.page.diagrams[v.part].plots ? 0.4 : 0.7);
        if (std::exchange(v.turned, false)) ImageTabs::resized(*d->image, 0, 0, r.w, r.h, 0, 0);
        footer(*d);
        if (std::exchange(v.from_top, false)) ImageTabs::reveal(*d->image, 0, 0);
        if (std::exchange(v.centre, false)) to_view(*d, v);
        views_.pictures_unmade([&](const std::string& n) { return !n.starts_with("diagram:" + std::to_string(d->id) + ":") || n == v.picture; });
    }
    status_.redraw();
}

void DiagramViewFeature::sync() {
    if (!ui_) return;
    const u64 look = look_of(panels_.tab_looks());
    for (Doc* dp : docs_.open_docs()) {
        if (!dp->diagram) continue;
        DiagramView& v = *dp->diagram;
        bool again = v.look != look;
        if (v.follows)
            if (const Doc* src = docs_.find_doc(v.follows); src && !src->loading && src->ed.revision() != v.follows_rev && !queue_file(src->ed.path)) {
                v.follows_rev = src->ed.revision();
                page_again(v, file_page(src->ed.path, src->ed.buf.text(0, src->ed.buf.size())));
                tables_again(v);
                again = true;
            }
        if (again) paint(*dp);
    }
}

// Its tables (t), in a view tab beside it: their columns lined up, as text.
void DiagramViewFeature::tables(Doc& d) {
    DiagramView& v = *d.diagram;
    const std::string title = v.page.title + ": tables";
    if (!panels_.view_open(&v.tables, title.c_str())) return;
    DiagramText t = diagram_tables(v.page.details);
    v.table_links = std::move(t.links);
    panels_.view_fill(v.tables, std::move(t.text), std::move(t.off), std::move(t.style), 0, 0);
    status_.redraw();
}

// Its bottom row: the node chosen (else what the page is), and its keys.
void DiagramViewFeature::footer(Doc& d) {
    DiagramView& v = *d.diagram;
    std::string info;
    const DiagramNode* n = v.chosen >= 0 && static_cast<size_t>(v.chosen) < v.page.nodes.size() ? &v.page.nodes[static_cast<size_t>(v.chosen)] : nullptr;
    if (n) {
        info = n->about.empty() ? n->id : n->about;
    } else if (!v.why.empty()) {
        info = v.why;
    } else if (!v.page.said.empty()) {
        info = v.page.said;
    } else {
        if (v.page.diagrams.size() > 1) info = v.page.diagrams[v.part].name + " \xC2\xB7 " + std::to_string(v.part + 1) + " of " + std::to_string(v.page.diagrams.size());
        if (!v.placed.empty()) info += (info.empty() ? "" : " \xC2\xB7 ") + std::to_string(v.placed.size()) + (v.placed.size() == 1 ? " node" : " nodes");
    }
    if (v.page.own_keys) return ImageTabs::footer(*d.image, info, n && !n->keys.empty() ? n->keys : v.page.keys);
    std::vector<std::pair<std::string, std::string>> hints = v.page.keys;
    if (!v.placed.empty()) hints.push_back({"j k", "choose"});
    if (n && n->into >= 0) hints.push_back({"Enter", "into"});
    if (n && n->into < 0 && !n->lines.empty()) hints.push_back({"Enter", n->lines.front().span >= 0 ? "its call" : "its lines"});
    if (n && !n->code.empty()) hints.push_back({n->into >= 0 || !n->lines.empty() ? "s" : "Enter", "its generated code"});
    else if (n && !n->file.empty()) hints.push_back({n->into >= 0 || !n->lines.empty() ? "s" : "Enter", "its source"});
    if (!v.back.empty() || (v.part < v.page.diagrams.size() && v.page.diagrams[v.part].up >= 0)) hints.push_back({"Backspace", "back"});
    if (v.page.diagrams.size() > 1) hints.push_back({"] [", "diagrams"});
    if (!v.page.details.empty()) hints.push_back({"t", "tables"});
    hints.push_back({"+ - 0", "zoom"});
    ImageTabs::footer(*d.image, info, std::move(hints));
}

void DiagramViewFeature::choose(Doc& d, int node, bool show) {
    DiagramView& v = *d.diagram;
    if (node == v.chosen) return;
    v.chosen = node;
    paint(d);
    footer(d);
    if (show && node >= 0 && d.image) to_view(d, v);
}

// To the first of a node's lines, in their tab (false: it has none in an open one).
bool DiagramViewFeature::to_lines(const DiagramNode& n) {
    for (const DiagramPlace& l : n.lines) {
        if (l.span >= 0) {
            if (perf_.trace_span_go(l.tab, static_cast<u32>(l.span))) return true;
            continue;
        }
        const Doc* const d = docs_.find_doc(l.tab);
        if (!d || !l.from || l.from > d->ed.buf.line_count()) continue;
        input_.jump_record();
        layout_.tab_focus(l.tab);
        Doc* const now = docs_.front_doc();
        if (!now || now->id != l.tab) continue;
        now->ed.move_to(now->ed.buf.line_start(l.from - 1), false);
        layout_.cursor_shown_jump();
        return true;
    }
    return false;
}

// To a node's lines in files (which, where there are several); false: it has none.
bool DiagramViewFeature::to_code(const DiagramNode& n) {
    if (n.code.empty()) return false;
    auto go = [this](const DiagramCode& c) {
        if (!docs_.open_place(c.file, c.from, 0)) status_.notify("Could not open " + c.file, 1);
    };
    if (n.code.size() == 1) return go(n.code[0]), true;
    std::vector<std::string> items;
    for (const DiagramCode& c : n.code) items.push_back(leaf(c.file) + ":" + std::to_string(c.from) + (c.said.empty() ? "" : "  " + c.said));
    status_.choose("Its generated code", std::move(items), [go, code = n.code](int i) {
        if (i >= 0 && static_cast<size_t>(i) < code.size()) go(code[static_cast<size_t>(i)]);
    });
    return true;
}

// Another of the page's diagrams shown (a node of it chosen, or none: -1).
void DiagramViewFeature::to_part(Doc& d, size_t part, int chosen) {
    DiagramView& v = *d.diagram;
    v.part = part, v.chosen = chosen;
    v.centre = chosen >= 0, v.turned = chosen < 0;
    paint(d);
    footer(d);
}

// The chosen node's lines lit in each split that shows one of their tabs,
// the first of them brought into view there as another node is chosen.
void DiagramViewFeature::marks(FrameDesc& fd) {
    const Doc* const front = docs_.front_doc();
    if (!ui_) return;
    Ui& u = *ui_;
    u.shown.clear();
    if (!front || !front->diagram) return;
    const DiagramView& v = *front->diagram;
    if (v.chosen < 0 || static_cast<size_t>(v.chosen) >= v.page.nodes.size()) return void(u.lit_tab = 0);
    std::vector<DiagramPlace> lines = v.page.nodes[static_cast<size_t>(v.chosen)].lines;
    if (const std::vector<DiagramCode>& code = v.page.nodes[static_cast<size_t>(v.chosen)].code; !code.empty())  // (in whichever tab shows the file)
        for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi)
            if (const Doc* const d = docs_.find_doc(fd.views[vi].grid.doc); d && d != front && !d->ed.path.empty() && std::ranges::none_of(lines, [&](const DiagramPlace& l) { return l.tab == d->id; }))
                for (const DiagramCode& c : code)
                    if (full_path(d->ed.path) == c.file) lines.push_back({d->id, c.from, c.to});
    std::string key = std::to_string(v.part) + "/" + std::to_string(v.chosen);
    for (const DiagramPlace& l : lines) key += " " + std::to_string(l.tab) + ":" + std::to_string(l.from) + "-" + std::to_string(l.to);
    const bool moved = u.lit_tab != front->id || u.lit != key;
    u.lit_tab = front->id, u.lit = std::move(key);
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        const Doc* const d = docs_.find_doc(g.doc);
        if (!d || d == front) continue;
        std::vector<GridDeco>& out = u.decos[vi];
        out.assign(g.decos.begin(), g.decos.end());
        const u64 count = d->ed.buf.line_count();
        u64 first = ~0ull;
        for (const DiagramPlace& l : lines) {
            if (l.tab != d->id || !l.from || l.from > count) continue;
            first = std::min<u64>(first, l.from - 1);
            u.shown += (u.shown.empty() ? "" : ", ") + std::to_string(l.from) + "-" + std::to_string(l.to) + " of " + (d->title.empty() ? leaf(d->ed.path) : d->title);
            for (u64 k = std::max<u64>(l.from - 1, g.top_line); k < std::min<u64>({l.to, g.bottom(), count}); ++k) {
                const u64 start = d->ed.buf.line_start(k);
                const std::string text = d->ed.buf.text(start, std::min<u64>(d->ed.line_end(k) - start, 4096));
                const size_t from = text.find_first_not_of(" \t");
                if (from != std::string::npos) out.push_back({k, d->ed.col_between(start, start + from), d->ed.col_between(start, d->ed.line_end(k)), kDecoMatch});
            }
        }
        if (first == ~0ull) continue;
        g.decos = out;
        fd.views[vi].match_radius = panels_.tab_looks().look.sel;
        if (!moved || (first >= g.top_line && first < g.bottom())) continue;
        perf_.line_shown_beside(d->id, first);
        status_.redraw();
    }
}

// Enter in a diagram's tables (t): the place its line names.
bool DiagramViewFeature::tables_key(const SDL_KeyboardEvent& k) {
    Doc* d = docs_.front_doc();
    if (d && !d->diagram && k.key == SDLK_RETURN && !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT)))
        for (Doc* dp : docs_.open_docs())  // (a diagram's tables in front: Enter goes to the place its line names)
            if (dp->diagram && dp->diagram->tables == d->id) {
                const std::vector<std::string>& links = dp->diagram->table_links;
                const u64 l = d->ed.buf.line_of(d->ed.cursor());
                const std::string url = l < links.size() ? links[l] : std::string();
                const size_t hash = url.rfind("#L");
                if (url.empty() || url[0] != '/') return false;
                const std::string file = hash == std::string::npos ? url : url.substr(0, hash);
                const u32 line = hash == std::string::npos ? 1 : static_cast<u32>(std::max(1, std::atoi(url.c_str() + hash + 2)));
                if (!docs_.open_place(file, line, 0)) status_.notify("Could not open " + file, 1);
                return true;
            }
    return false;
}

bool DiagramViewFeature::key(const SDL_KeyboardEvent& k) {
    Doc* d = docs_.front_doc();
    if (!d || !d->diagram || !d->image || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT))) return false;
    DiagramView& v = *d->diagram;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    auto part = [&](size_t to) { to_part(*d, to, -1); };
    switch (k.key) {
        case SDLK_J:
        case SDLK_K:
        case SDLK_TAB: {
            if (v.placed.empty()) return k.key == SDLK_TAB;
            const int by = k.key == SDLK_K || (k.key == SDLK_TAB && shift) ? -1 : 1;
            choose(*d, diagram_tab_step(v.placed, v.chosen, by), true);
            return true;
        }
        case SDLK_ESCAPE:
            if (v.chosen < 0) return false;
            choose(*d, -1, false);
            return true;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: {
            if (v.chosen < 0 || static_cast<size_t>(v.chosen) >= v.page.nodes.size()) return true;
            const DiagramNode& n = v.page.nodes[static_cast<size_t>(v.chosen)];
            if (n.into >= 0 && static_cast<size_t>(n.into) < v.page.diagrams.size()) {
                v.back.push_back(v.part);
                part(static_cast<size_t>(n.into));
            } else if (to_lines(n) || to_code(n)) {
                return true;
            } else if (!n.file.empty()) {
                if (!docs_.open_place(n.file, n.line, 0)) status_.notify("Could not open " + n.file, 1);
            } else if (!n.lines.empty() && n.lines.front().span >= 0) {
                status_.notify("The trace it is from is closed", 1);
            } else {
                status_.notify("No source for " + (n.about.empty() ? n.id : n.about), 1);
            }
            return true;
        }
        case SDLK_BACKSPACE:
            {
                const int up = v.part < v.page.diagrams.size() ? v.page.diagrams[v.part].up : -1;
                if (v.back.empty() && up < 0) return false;
                const size_t from = v.part, to = v.back.empty() ? static_cast<size_t>(up) : v.back.back();
                if (!v.back.empty()) v.back.pop_back();
                // (Chosen there: the node that is this diagram.)
                int node = -1;
                for (size_t i = 0; i < v.page.nodes.size() && node < 0; ++i)
                    if (v.page.nodes[i].diagram == to && v.page.nodes[i].into == static_cast<int>(from)) node = static_cast<int>(i);
                to_part(*d, to, node);
            }
            return true;
        case SDLK_RIGHTBRACKET:
        case SDLK_LEFTBRACKET: {
            const size_t n = v.page.diagrams.size();
            if (n < 2) return false;
            v.back.clear();
            part(k.key == SDLK_RIGHTBRACKET ? (v.part + 1) % n : (v.part + n - 1) % n);
            return true;
        }
        case SDLK_S: {  // (a node that has a diagram to go into: its source)
            if (shift || v.chosen < 0 || static_cast<size_t>(v.chosen) >= v.page.nodes.size()) return false;
            const DiagramNode& n = v.page.nodes[static_cast<size_t>(v.chosen)];
            if (to_code(n)) return true;
            if (n.file.empty()) return false;
            if (!docs_.open_place(n.file, n.line, 0)) status_.notify("Could not open " + n.file, 1);
            return true;
        }
        case SDLK_T:
            if (v.page.details.empty() || shift) return false;
            tables(*d);
            return true;
        default: return false;
    }
}

bool DiagramViewFeature::click(Doc& d, float px, float py) {
    if (!d.diagram || !d.image) return false;
    DiagramView& v = *d.diagram;
    double ix = 0, iy = 0;
    if (!ImageTabs::picture_at(*d.image, px, py, &ix, &iy) || v.scale <= 0) return false;
    const int node = diagram_tab_at(v.placed, static_cast<float>(ix / v.scale), static_cast<float>(iy / v.scale));
    if (node < 0) return false;
    choose(d, node, false);
    return true;
}

// ---------------------------------------------------------------- for a feature that edits what a tab shows

u64 DiagramViewFeature::follows(const Doc& d) const { return d.diagram ? d.diagram->follows : 0; }

std::string DiagramViewFeature::chosen(const Doc& d) const {
    const DiagramView& v = *d.diagram;
    return v.chosen >= 0 && static_cast<size_t>(v.chosen) < v.page.nodes.size() ? v.page.nodes[static_cast<size_t>(v.chosen)].id : std::string();
}

void DiagramViewFeature::choose_id(Doc& d, const std::string& id, bool show) {
    const DiagramView& v = *d.diagram;
    int node = -1;
    for (size_t k = 0; k < v.page.nodes.size() && !id.empty() && node < 0; ++k)
        if (v.page.nodes[k].diagram == v.part && v.page.nodes[k].id == id) node = static_cast<int>(k);
    choose(d, node, show);
}

void DiagramViewFeature::choose_next(Doc& d, std::string id) {
    // (An edit that changed nothing: its file is not read again.)
    if (const Doc* src = docs_.find_doc(d.diagram->follows); src && src->ed.revision() == d.diagram->follows_rev) return choose_id(d, id, true);
    d.diagram->next = std::move(id), d.diagram->next_set = true;
}

bool DiagramViewFeature::painting(const Doc& d) const { return d.diagram && d.diagram->painting; }

bool DiagramViewFeature::grid_at(const Doc& d, float px, float py, float* x, float* y) const {
    if (!d.diagram || !d.image) return false;
    const DiagramView& v = *d.diagram;
    double ix = 0, iy = 0;
    if (v.geo.cell <= 0 || v.scale <= 0 || !ImageTabs::picture_at(*d.image, px, py, &ix, &iy)) return false;
    *x = (static_cast<float>(ix) / v.scale - v.geo.off_x - v.geo.at_x) / v.geo.cell;
    *y = (static_cast<float>(iy) / v.scale - v.geo.off_y - v.geo.at_y) / v.geo.cell;
    return true;
}

bool DiagramViewFeature::grid_shown(const Doc& d, int* x0, int* y0, int* x1, int* y1) const {
    if (!d.diagram || d.diagram->geo.cell <= 0) return false;
    const DiagramGeometry& g = d.diagram->geo;
    *x0 = g.grid[0], *y0 = g.grid[1], *x1 = g.grid[2], *y1 = g.grid[3];
    return true;
}

int DiagramViewFeature::line_at(const Doc& d, float px, float py) const {
    float x = 0, y = 0;
    if (!grid_at(d, px, py, &x, &y)) return -1;
    const DiagramGeometry& g = d.diagram->geo;
    const float at_x = x * g.cell + g.at_x, at_y = y * g.cell + g.at_y;
    int best = -1;
    float least = g.cell * 0.8f;
    for (size_t k = 0; k < g.lines.size(); ++k)
        for (size_t i = 1; i < g.lines[k].pts.size(); ++i) {
            const RasterPoint a = g.lines[k].pts[i - 1], b = g.lines[k].pts[i];
            const float len = (b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y);
            const float t = len > 0 ? std::clamp(((at_x - a.x) * (b.x - a.x) + (at_y - a.y) * (b.y - a.y)) / len, 0.0f, 1.0f) : 0.0f;
            const float far = std::hypot(a.x + (b.x - a.x) * t - at_x, a.y + (b.y - a.y) * t - at_y);
            if (far < least) least = far, best = static_cast<int>(k);
        }
    return best;
}

// ---------------------------------------------------------------- saved as a picture

// "Save the diagram as a picture or text…": the diagram on show, whole, as
// a PNG (two pixels to a point) or an SVG, laid out and written on a worker;
// or its Mermaid text, to edit: a file of its own (.mmd), or a fence at the
// end of a Markdown file (.md); by the name it is given.
void DiagramViewFeature::save() {
    const Doc* const d = docs_.front_doc();
    if (d && d->drawn) return save_schematic();
    if (!d || !d->diagram) return status_.notify("No diagram tab in front (Preview beside the file opens a diagram file's)", 1);
    const DiagramView& v = *d->diagram;
    if (v.part >= v.page.diagrams.size() || (v.page.diagrams[v.part].source.empty() && !v.page.diagrams[v.part].plots) || !v.why.empty()) return status_.notify("The diagram is not drawn: nothing to save", 1);
    std::string start;
    if (const Doc* src = v.follows ? docs_.find_doc(v.follows) : nullptr; src && !is_remote(src->ed.path)) {
        const std::string full = full_path(src->ed.path);
        start = full.substr(0, full.find_last_of('.'));
    } else {
        std::string name = d->title;
        for (char& c : name)
            if (c == '/' || c == ':' || c == ' ') c = '-';
        start = workspace_.work_root() + "/" + name;
    }
    if (v.page.diagrams.size() > 1) start += "-" + std::to_string(v.part + 1);
    status_.ask("Save the diagram as (.png, .svg, .mmd: its text, .md: its text at the end)", start + ".png", [this, id = d->id](const std::string& typed) {
        const Doc* const now = docs_.find_doc(id);
        if (typed.empty() || !now || !now->diagram) return;
        const DiagramView& view = *now->diagram;
        std::string path = full_path(typed);
        const bool svg = path.ends_with(".svg");
        if (path.ends_with(".mmd") || path.ends_with(".md")) return save_text(path, view.page.diagrams[view.part].source);
        if (!svg && !path.ends_with(".png")) path += ".png";
        if (fs_kind(path) == 2) return status_.notify(path + " is a folder", 1);
        if (fs_kind(path) == 1 && !status_.confirm(leaf(path) + " is there: write over it?", "Write over it")) return;
        DiagramPage page = view.page;
        if (view.follows) page.heading.clear(), page.diagrams[view.part].about.clear(), page.diagrams[view.part].name.clear();  // (a file's: the diagram alone)
        if (view.follows && page.diagrams.size() > 1) {
            page.diagrams = {page.diagrams[view.part]};
            page.nodes.clear(), page.badges.clear();
        }
        const size_t part = view.follows ? 0 : view.part;
        save_drawing(path, [page = std::move(page), part](const DiagramStyle& st, Drawing* dr, std::string* why) { return diagram_tab_draw(page, part, -1, st, dr, nullptr, why); });
    });
}

// "Save the schematic as a picture…": what a schematic's or a netlist's tab shows, as it was last drawn.
void DiagramViewFeature::save_schematic() {
    const Doc* const d = docs_.front_doc();
    if (!d || !d->drawn) return status_.notify("No schematic in front, or it is not drawn yet", 1);
    std::string name = d->title;
    for (char& c : name)
        if (c == '/' || c == ':' || c == ' ') c = '-';
    status_.ask("Save the schematic as (.png, .svg)", workspace_.work_root() + "/" + name + ".svg", [this, drawn = d->drawn](const std::string& typed) {
        std::string path = typed.empty() ? typed : full_path(typed);
        if (path.empty()) return;
        if (!path.ends_with(".svg") && !path.ends_with(".png")) path += ".svg";
        if (fs_kind(path) == 2) return status_.notify(path + " is a folder", 1);
        if (fs_kind(path) == 1 && !status_.confirm(leaf(path) + " is there: write over it?", "Write over it")) return;
        save_drawing(path, [drawn](const DiagramStyle&, Drawing* dr, std::string*) { return *dr = *drawn, true; });
    });
}

void DiagramViewFeature::save_drawing(std::string path, std::function<bool(const DiagramStyle&, Drawing*, std::string*)> draw) {
    tasks_.job([this, look = look_now(), path = std::move(path), draw = std::move(draw)](std::stop_token stop) -> std::function<void()> {
        DiagramFont font;
        font.open(look.font_path, look.font_index, look.fallbacks);
        DiagramStyle st;
        st.font = &font, st.size = look.size, st.room = 1e6f, st.palette = look.palette, st.stop = stop, st.today = diagram_today();
        Drawing dr;
        std::string why, bytes, size;
        if (draw(st, &dr, &why)) {
            if (path.ends_with(".svg")) {
                bytes = svg_text(dr, font, look.palette);
            } else {
                constexpr float kMost = 8192;  // (pixels on a side)
                const float scale = std::min({2.0f, kMost / std::max(1.0f, dr.w), kMost / std::max(1.0f, dr.h)});
                RasterImage img(std::max(1, static_cast<int>(std::ceil(dr.w * scale))), std::max(1, static_cast<int>(std::ceil(dr.h * scale))));
                diagram_paint(dr, scale, font, &img);
                diagram_opaque(img, look.palette);
                bytes = png_write(img.pixels().data(), img.w(), img.h());
                size = " (" + std::to_string(img.w()) + " x " + std::to_string(img.h()) + ")";
            }
            if (bytes.empty()) why = "it could not be packed";
            else if (!fs_write(path, bytes, &why) && why.empty()) why = "it could not be written";
        } else if (why.empty()) {
            why = "it could not be drawn";
        }
        return [this, path, why, size] {
            if (why.empty()) status_.notify("Saved " + leaf(path) + size, 0, path);
            else status_.notify("Not saved: " + why, 1);
        };
    });
}

void DiagramViewFeature::save_text(const std::string& path, std::string source) {
    if (source.empty() || sys_is_source(source) || memmap_source(source) || hls_schedule_source(source) || wavedrom_source(source))
        return status_.notify("This diagram has no Mermaid text: save it as a picture (.png or .svg)", 1);
    if (source.back() != '\n') source += '\n';
    const bool markdown = path.ends_with(".md");
    const int there = fs_kind(path);
    if (there == 2) return status_.notify(path + " is a folder", 1);
    if (there == 1) {
        for (const Doc* d : docs_.open_docs())
            if (!d->ed.path.empty() && full_path(d->ed.path) == path && d->ed.modified()) return status_.notify(leaf(path) + " has changes not saved: save it first", 1);
        if (!status_.confirm(markdown ? "Add the diagram at the end of " + leaf(path) + "?" : leaf(path) + " is there: write over it?", markdown ? "Add it" : "Write over it")) return;
    }
    std::string text, why;
    if (markdown) {
        if (there == 1 && !fs_read_whole(path, &text, &why, 64u << 20, {})) return status_.notify("Not saved: " + why, 1);
        if (!text.empty()) text += text.back() == '\n' ? "\n" : "\n\n";
        text += "```mermaid\n" + source + "```\n";
    } else {
        text = std::move(source);
    }
    if (!fs_write(path, text, &why)) return status_.notify("Not saved: " + (why.empty() ? path + " could not be written" : why), 1);
    status_.notify_act((there == 1 && markdown ? "Added to " : "Saved ") + leaf(path), 0, "Open", [this, path] {
        if (!docs_.open_place(path, 1, 0)) status_.notify("Could not open " + path, 1);
    });
}

bool DiagramViewFeature::busy() const {
    if (!ui_) return false;
    std::lock_guard l(ui_->mu);
    return ui_->busy > 0;
}

std::string DiagramViewFeature::dump() {
    Doc* d = docs_.front_doc();
    if (!d || !d->diagram) return "no diagram tab\n";
    const DiagramView& v = *d->diagram;
    std::string out = "tab " + d->title + "\n";
    if (v.follows) out += "follows its file\n";
    out += "diagram " + std::to_string(v.part + 1) + " of " + std::to_string(v.page.diagrams.size());
    if (v.part < v.page.diagrams.size() && !v.page.diagrams[v.part].name.empty()) out += " " + v.page.diagrams[v.part].name;
    out += "\n";
    if (v.part < v.page.diagrams.size() && !v.page.diagrams[v.part].about.empty()) out += "about " + v.page.diagrams[v.part].about + "\n";
    if (!v.why.empty()) out += "why " + v.why + "\n";
    out += "nodes " + std::to_string(v.placed.size()) + "\n";
    for (const DiagramPlaced& p : v.placed) {
        const DiagramNode& n = v.page.nodes[static_cast<size_t>(p.node)];
        out += std::string(p.node == v.chosen ? "> " : "  ") + n.id + (n.about.empty() ? "" : ": " + n.about) +
               (n.code.empty() ? "" : " (" + std::to_string(n.code.size()) + " generated, first " + leaf(n.code[0].file) + ":" + std::to_string(n.code[0].from) + "-" + std::to_string(n.code[0].to) + ")") +
               (n.into >= 0 ? " (into " + std::to_string(n.into + 1) + ")" : n.file.empty() ? "" : " (" + leaf(n.file) + ":" + std::to_string(n.line) + ")") + "\n";
    }
    if (!v.page.details.empty()) out += "tables\n";
    if (!v.page.said.empty()) out += "said " + v.page.said + "\n";
    for (const auto& [key, what] : v.page.keys) out += "key " + key + " " + what + "\n";
    if (v.part < v.page.diagrams.size())  // (its source, each line after "| ")
        for (size_t at = 0; at < v.page.diagrams[v.part].source.size();) {
            const std::string& src = v.page.diagrams[v.part].source;
            const size_t nl = std::min(src.find('\n', at), src.size());
            out += "| " + src.substr(at, nl - at) + "\n";
            at = nl + 1;
        }
    if (ui_ && !ui_->shown.empty()) out += "lit " + ui_->shown + "\n";
    if (v.geo.cell > 0 && d->image) {  // (a canvas's grid in the window, in points: 0 0, and a cell)
        float x = 0, y = 0, x1 = 0, y1 = 0;
        const double ox = static_cast<double>((v.geo.off_x + v.geo.at_x) * v.scale), oy = static_cast<double>((v.geo.off_y + v.geo.at_y) * v.scale), cell = static_cast<double>(v.geo.cell * v.scale);
        if (ImageTabs::window_at(*d->image, ox, oy, &x, &y) && ImageTabs::window_at(*d->image, ox + cell * 100, oy, &x1, &y1)) {
            const float density = std::max(1.0f, panels_.tab_looks().density);
            char b[96];
            std::snprintf(b, sizeof b, "grid %.2f %.2f %.4f\n", static_cast<double>(x / density), static_cast<double>(y / density), static_cast<double>((x1 - x) / density / 100));
            out += b;
        }
    }
    out += v.geo.dump();
    if (d->image) out += ImageTabs::path(*d->image).substr(0, ImageTabs::path(*d->image).find(':')) + (v.painting ? " painting" : " painted") + "\n";
    return out;
}

}  // namespace blit

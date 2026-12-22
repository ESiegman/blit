// The diagram tabs: each a page of a feature's diagrams (diagrampage.hpp),
// laid out and painted on a thread of its own (diagramtab.hpp, then the
// diagrams' rasterizer), the picture shown as the picture tabs show theirs.
// A Graphviz file's (.dot, .gv) or a block design's (.bd) tab beside its
// text follows it: painted again as it is edited.
#include "appdiagramview.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>

#include "blockdesign.hpp"
#include "diagramtab.hpp"
#include "doc.hpp"
#include "docsaccess.hpp"
#include "dot.hpp"
#include "imagetabs.hpp"
#include "timingcheck.hpp"
#include "uipaint.hpp"
#include "look.hpp"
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
    u64 follows = 0;           // the file's tab it is the picture of (0: none)
    u64 follows_rev = ~0ull;   // (its text as last drawn)
    u64 gen = 0;               // each painting's number
    u64 look = 0;              // what it was painted in (the theme, the font, the density)
    bool painting = false;
    std::string picture;  // the picture shown
    std::vector<DiagramPlaced> placed;
    float scale = 1;  // its picture's pixels to a point
    int w = 0, h = 0;  // its picture's size
    u64 tables = 0;    // its tables' tab (t), or 0
    std::vector<std::string> table_links;  // (each of that tab's lines' place, Enter's)
    std::string why;  // (it could not be drawn)
    std::string layout;  // (the diagram's own, for the tests: DiagramGeometry::dump)
};

struct DiagramViewFeature::Ui {
    struct Done {
        u64 doc = 0, gen = 0;
        int w = 0, h = 0;
        std::vector<u8> rgba;
        std::vector<DiagramPlaced> placed;
        float scale = 1;
        std::string why, layout;
    };
    struct Job {
        std::jthread thread;
        std::shared_ptr<std::atomic<bool>> over;
    };
    std::mutex mu;
    std::vector<Done> done;
    std::vector<Job> jobs;
    int busy = 0;  // paintings not yet taken in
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

std::string leaf(const std::string& path) { return path.substr(path.find_last_of('/') + 1); }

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
    if (diagram_source_file(path)) {
        if (path.ends_with(".wavedrom") || path.ends_with(".wavejson")) {  // (its constraints as its nodes)
            p = timing_page(name, text, path, 1);
            p.title = "Diagram: " + name;
            return p;
        }
        p.heading = name;
        p.diagrams.push_back({"", text, "Nothing in it", {}});
        return p;
    }
    p.heading = name;
    std::string why;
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

u64 DiagramViewFeature::open(DiagramPage page) {
    for (Doc* dp : docs_.open_docs())
        if (dp->diagram && !dp->diagram->follows && dp->title == page.title) {  // (shown again: the same tab, its page from now)
            DiagramView& v = *dp->diagram;
            v.page = std::move(page);
            v.part = 0, v.back.clear(), v.chosen = -1;
            const u64 id = dp->id;
            docs_.show_doc(id);
            paint(*dp);
            return id;
        }
    auto v = std::make_shared<DiagramView>();
    v->page = std::move(page);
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
    const std::string id = v.chosen >= 0 && static_cast<size_t>(v.chosen) < v.page.nodes.size() ? v.page.nodes[static_cast<size_t>(v.chosen)].id : std::string();
    v.page = std::move(page);
    v.chosen = -1;
    const size_t n = v.page.diagrams.size();
    if (v.part >= n) v.part = 0, v.back.clear();
    std::erase_if(v.back, [&](size_t p) { return p >= n; });
    for (size_t k = 0; k < v.page.nodes.size() && !id.empty(); ++k)
        if (v.page.nodes[k].diagram == v.part && v.page.nodes[k].id == id) v.chosen = static_cast<int>(k);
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

void DiagramViewFeature::beside() {
    Doc* const front = docs_.front_doc();
    if (!front) return;
    if (front->diagram && front->diagram->follows) {  // (its picture: back to its text)
        Pane* p = nullptr;
        size_t at = 0;
        if (layout_.tab_find(front->diagram->follows, &p, &at)) layout_.tab_focus_at(p, at);
        return;
    }
    if (!diagram_file(front->ed.path)) return status_.notify("Not a file drawn as a diagram (.dot, .gv, .bd, .mmd, .wavedrom)", 1);
    const u64 id = front->id;
    for (Doc* dp : docs_.open_docs())
        if (!layout_.preview_here() && dp->diagram && dp->diagram->follows == id) {
            layout_.tab_to_front(dp->id);
            status_.redraw();
            return;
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
    paint(*d);
    input_.keys_back(editing);
    status_.redraw();
}

// The tab's diagram laid out and painted on a thread, its chosen node lit;
// the picture comes back as Wake::kDiagram.
void DiagramViewFeature::paint(Doc& d) {
    DiagramView& v = *d.diagram;
    Ui& u = ui();
    const TabLooks lk = panels_.tab_looks();
    v.look = look_of(lk);
    v.painting = true;
    const u64 gen = ++v.gen;
    DiagramPalette pal;
    md_ink_colours(*lk.colours, lk.theme->bg, pal.ink);
    std::copy(lk.theme->bg, lk.theme->bg + 3, pal.bg);
    // (Boxes in a neutral grey, their words in the UI face: the chosen one,
    // lit in the accent, is what stands out.)
    std::copy(pal.ink[kMdMuted], pal.ink[kMdMuted] + 3, pal.ink[kMdBorder]);
    const std::string font_path = diagram_face().empty() ? lk.font->path() : diagram_face();
    const int font_index = diagram_face().empty() ? lk.font->index() : 0;
    const float density = std::max(1.0f, lk.density);
    const float size = lk.font->px() / density;
    std::vector<FontFile> fallbacks = font_fallbacks();
    auto over = std::make_shared<std::atomic<bool>>(false);
    std::lock_guard l(u.mu);
    ++u.busy;
    // (the threads that are over let go of: joined, as they are done)
    std::erase_if(u.jobs, [](const Ui::Job& j) { return j.over->load(); });
    std::weak_ptr<Ui> weak = ui_;
    u.jobs.push_back({std::jthread([weak, over, id = d.id, gen, page = v.page, part = v.part, chosen = v.chosen, pal, font_path, font_index, size, density,
                                    fallbacks = std::move(fallbacks)](std::stop_token stop) {
                          Ui::Done r;
                          r.doc = id, r.gen = gen;
                          DiagramFont font;
                          font.open(font_path, font_index, fallbacks);
                          DiagramStyle st;
                          st.font = &font;
                          st.size = size;
                          st.room = 1e6f;  // (as wide as it is: the tab zooms)
                          st.palette = pal;
                          st.stop = stop;
                          st.today = diagram_today();
                          Drawing dr;
                          DiagramGeometry geo;
                          (void)diagram_tab_draw(page, part, chosen, st, &dr, &r.placed, &r.why, &geo);
                          r.layout = geo.dump();
                          // (at the display's density, no side more than a picture may have)
                          const float scale = std::min({density, kDiagramSide / std::max(1.0f, dr.w), kDiagramSide / std::max(1.0f, dr.h)});
                          RasterImage img(std::max(1, static_cast<int>(std::ceil(dr.w * scale))), std::max(1, static_cast<int>(std::ceil(dr.h * scale))));
                          diagram_paint(dr, scale, font, &img);
                          diagram_opaque(img, pal);
                          r.w = img.w(), r.h = img.h(), r.scale = scale;
                          r.rgba = std::move(img.pixels());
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
        v.placed = std::move(r.placed), v.scale = r.scale, v.why = std::move(r.why), v.layout = std::move(r.layout);
        v.w = r.w, v.h = r.h;
        v.picture = "diagram:" + std::to_string(d->id) + ":" + std::to_string(r.gen) + "/" + d->title;  // (the picture tab's bottom row shows what is after the slash)
        panels_.picture_made(v.picture, r.rgba.data(), r.w, r.h, true);
        ImageTabs::repoint(*d->image, v.picture);
        // (fitted to the tab, but no smaller than 70% of the size its words
        // are drawn at: a wide diagram in a narrow split is moved about, not
        // shrunk past reading)
        ImageTabs::drawn(*d->image, v.scale, 0.7);
        footer(*d);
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
            if (const Doc* src = docs_.find_doc(v.follows); src && !src->loading && src->ed.revision() != v.follows_rev) {
                v.follows_rev = src->ed.revision();
                v.page = file_page(src->ed.path, src->ed.buf.text(0, src->ed.buf.size()));
                v.part = std::min(v.part, v.page.diagrams.empty() ? 0 : v.page.diagrams.size() - 1);
                if (v.chosen >= static_cast<int>(v.page.nodes.size())) v.chosen = -1;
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
    std::vector<std::pair<std::string, std::string>> hints = v.page.keys;
    if (!v.placed.empty()) hints.push_back({"j k", "choose"});
    if (n && n->into >= 0) hints.push_back({"Enter", "into"});
    if (n && !n->file.empty()) hints.push_back({n->into >= 0 ? "s" : "Enter", "its source"});
    if (!v.back.empty()) hints.push_back({"Backspace", "back"});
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
    if (!show || node < 0 || !d.image) return;
    // (a node out of sight: the picture centred on it)
    for (const DiagramPlaced& p : v.placed)
        if (p.node == node) {
            float wx = 0, wy = 0;
            const double ix = (p.x + p.w / 2) * v.scale, iy = (p.y + p.h / 2) * v.scale;
            if (ImageTabs::window_at(*d.image, ix, iy, &wx, &wy) && ImageTabs::hit(*d.image, static_cast<int>(wx), static_cast<int>(wy))) break;
            if (v.w > 0 && v.h > 0) ImageTabs::center(*d.image, ix / v.w, iy / v.h, 0);
            break;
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
    auto part = [&](size_t to) {
        v.part = to, v.chosen = -1;
        paint(*d);
        footer(*d);
    };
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
            } else if (!n.file.empty()) {
                if (!docs_.open_place(n.file, n.line, 0)) status_.notify("Could not open " + n.file, 1);
            } else {
                status_.notify("No source for " + (n.about.empty() ? n.id : n.about), 1);
            }
            return true;
        }
        case SDLK_BACKSPACE:
            if (v.back.empty()) return false;
            {
                const size_t to = v.back.back();
                v.back.pop_back();
                part(to);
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
    out += v.layout;
    if (d->image) out += ImageTabs::path(*d->image).substr(0, ImageTabs::path(*d->image).find(':')) + (v.painting ? " painting" : " painted") + "\n";
    return out;
}

}  // namespace blit

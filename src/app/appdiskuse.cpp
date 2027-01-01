// "Show the disk use": the project folder walked on a worker (diskuse.hpp:
// its symbolic links not followed, other disks mounted in it passed over,
// what .gitignore leaves out counted too, since build folders are what fill
// a disk), then a tab of it: at the top the folder shown as a squarified
// treemap, each box a file or folder (folders with their own children
// inside), painted over blank lines of the tab; under it the same children
// as a list, largest first. Hovering over a box says its path and size;
// clicking a folder's box shows that folder, a file's opens the file, and
// a right click shows it in the file tree. In the list, Enter does what a
// click does, Backspace (or -) goes up, r shows the line's file or folder
// in the file tree, d moves it to the Trash (asked first), g walks the
// folder again, and Escape stops a walk.
#include "appdiskuse.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stop_token>

#include "amount.hpp"
#include "diskuse.hpp"
#include "doc.hpp"
#include "frame.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "tree.hpp"
#include "uipaint.hpp"

namespace blit {

namespace {

constexpr u32 kNone = ~0u - 1;  // (no node: DiskBox::kRest is ~0u)
constexpr u32 kMapLine = 3;     // (the treemap's first line, and how many it takes)
constexpr u32 kMapRows = 22;
constexpr size_t kListed = 200;  // (children listed; the rest in one line)

std::string count_words(u64 n, const char* one, const char* many) {
    std::string d = std::to_string(n);
    for (int at = static_cast<int>(d.size()) - 3; at > 0; at -= 3) d.insert(static_cast<size_t>(at), ",");
    return d + " " + (n == 1 ? one : many);
}

std::string share(u64 part, u64 whole) {
    if (!whole) return "";
    char b[16];
    std::snprintf(b, sizeof b, "%5.1f%%", 100.0 * static_cast<double>(part) / static_cast<double>(whole));
    return b;
}

}  // namespace

struct DiskFeature::DiskUi {
    u64 doc = 0;
    std::string root;
    std::shared_ptr<DiskTree> tree;
    std::string why;
    bool scanning = false;
    u64 scans = 0;  // (walks finished, for the tests)
    std::stop_source stop;
    u32 zoom = 0;
    u32 hovered = kNone;
    std::vector<u32> lines;  // (each line's node: kNone none)
    // The boxes as last painted, in pixels, deepest last (for the mouse).
    struct Hit {
        u32 node = 0;
        int x = 0, y = 0, w = 0, h = 0;
    };
    std::vector<Hit> hits;
    int map_x = 0, map_y = 0, map_w = 0, map_h = 0;
};

void DiskFeature::open() {
    if (!ui_) ui_ = std::make_shared<DiskUi>();
    DiskUi& ui = *ui_;
    std::string root = workspace_.work_root();
    if (const std::string* f = workspace_.open_folder()) root = *f;
    if (root.empty()) return status_.notify("No folder open: the disk use is of the project's folder");
    if (is_remote(root)) return status_.notify("The disk use is of a folder on this machine: " + root + " is on another", 1);
    const bool again = ui.root != root || !ui.tree;
    const u64 was = ui.doc;
    Doc* d = panels_.view_open(&ui.doc, "Disk use");
    if (!d) return;
    if (!again && !ui.scanning) {
        if (ui.doc != was) fill(0);  // (a new tab: what the last walk found)
        return;
    }
    if (ui.root != root) ui.tree.reset(), ui.hits.clear();  // (another folder's sizes are not shown as this one's)
    ui.root = root;
    ui.zoom = 0, ui.hovered = kNone;
    scan();
}

// The folder walked on a worker (the last walk stopped first).
void DiskFeature::scan() {
    DiskUi& ui = *ui_;
    ui.stop.request_stop();
    ui.stop = std::stop_source();
    ui.scanning = true;
    ui.why.clear();
    fill(0);
    std::shared_ptr<DiskUi> keep = ui_;
    tasks_.job(JobFacts{.name = "Disk use of " + std::string(path_base(ui.root)), .kind = "scan", .key = "disk use", .stop = [this] { stop(); }, .waits = {"disk use"}}, [this, keep, root = ui.root, own = ui.stop.get_token()](std::stop_token closing) -> std::function<void()> {
        std::stop_source both;
        std::stop_callback a(own, [&] { both.request_stop(); });
        std::stop_callback b(closing, [&] { both.request_stop(); });
        auto tree = std::make_shared<DiskTree>();
        std::string why;
        const bool ok = disk_scan(root, both.get_token(), tree.get(), &why);
        if (own.stop_requested()) return [this, keep, root, why] {  // (stopped: Escape, or another walk began)
            if (keep->root == root && keep->scanning && keep->stop.stop_requested()) {
                keep->scanning = false, keep->why = why;
                fill(-1);
                status_.redraw();
            }
        };
        return [this, keep, root, ok, tree, why] {
            if (keep->root != root) return;
            keep->scanning = false;
            ++keep->scans;
            if (ok) {
                keep->zoom = keep->tree ? tree->folder_at(keep->tree->rel(keep->zoom)) : 0;  // (the nodes are numbered anew)
                keep->tree = tree, keep->hits.clear(), keep->hovered = kNone, keep->why.clear();
            } else {
                keep->why = why;
            }
            fill(-1);  // (what the walk found, in the tab)
            status_.redraw();
        };
    });
}

// The tab's lines: what it is of and how much, the folder shown (as a
// trail of names), what the mouse is over, the treemap's blank lines, and
// the folder's children listed.
void DiskFeature::fill(i64 at) {
    DiskUi& ui = *ui_;
    if (!ui.doc || !panels_.tab_open(ui.doc)) return;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    ui.lines.clear();
    auto put = [&](const std::string& line, u8 st, u32 node = kNone) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += line + "\n";
        ui.lines.push_back(node);
    };
    const DiskTree* t = ui.tree.get();
    std::string head = "Disk use of " + ui.root;
    if (t) head += "  \xC2\xB7 " + size_text(t->nodes[0].size) + " in " + count_words(t->nodes[0].files, "file", "files");
    if (ui.scanning) head += "  \xC2\xB7 walking the folder\xE2\x80\xA6 (Escape stops)";
    else if (!ui.why.empty()) head += "  \xC2\xB7 " + ui.why;
    if (t && t->unread) head += "  \xC2\xB7 " + count_words(t->unread, "folder", "folders") + " not readable";
    if (t && t->cut) head += "  \xC2\xB7 stopped at " + count_words(t->nodes.size(), "entry", "entries");
    put(head, 3);
    if (!t) {
        for (u32 i = 1; i < kMapLine + kMapRows; ++i) put("", 0);
        panels_.view_fill(ui.doc, std::move(text), std::move(off), std::move(style), at, 0);
        return;
    }
    // (The trail: the root's name, then each folder down to the one shown.)
    std::vector<u32> trail;
    for (u32 n = ui.zoom; n != 0; n = t->nodes[n].parent) trail.push_back(n);
    std::string crumbs = std::string(path_base(ui.root));
    for (size_t i = trail.size(); i-- > 0;) crumbs += " \xE2\x80\xBA " + t->nodes[trail[i]].name;
    const DiskNode& z = t->nodes[ui.zoom];
    put(crumbs + "  " + size_text(z.size) + ", " + count_words(z.files, "file", "files") + (ui.zoom ? "  \xC2\xB7 Backspace goes up" : ""), 4, ui.zoom);
    if (ui.hovered == DiskBox::kRest) put("\xE2\x96\xB8 the rest of " + (ui.zoom ? t->rel(ui.zoom) : std::string(".")), 0);
    else if (ui.hovered != kNone && ui.hovered < t->nodes.size())
        put("\xE2\x96\xB8 " + t->rel(ui.hovered) + (t->nodes[ui.hovered].dir ? "/" : "") + "  " + size_text(t->nodes[ui.hovered].size) +
                (t->nodes[ui.hovered].dir ? ", " + count_words(t->nodes[ui.hovered].files, "file", "files") : std::string()),
            0, ui.hovered);
    else put("", 0);
    for (u32 i = 0; i < kMapRows; ++i) put("", 0);
    put("", 0);
    size_t n = 0;
    u64 rest = 0, rest_n = 0;
    for (const u32 k : z.kids) {
        const DiskNode& x = t->nodes[k];
        if (n++ >= kListed) {
            rest += x.size, ++rest_n;
            continue;
        }
        char b[64];
        std::snprintf(b, sizeof b, "%10s  %s  ", size_text(x.size).c_str(), share(x.size, z.size).c_str());
        put(b + x.name + (x.dir ? "/  (" + count_words(x.files, "file", "files") + ")" : std::string()), 0, k);
    }
    if (rest_n) put("            and " + count_words(rest_n, "more", "more") + ", " + size_text(rest) + " in all", 4);
    if (z.kids.empty()) put("            (empty)", 4);
    put("", 0);
    put("Enter: a folder shown, a file opened \xC2\xB7 Backspace: up \xC2\xB7 r: in the file tree \xC2\xB7 d: to the Trash \xC2\xB7 g: walk again \xC2\xB7 the mouse: the same on the treemap", 4);
    panels_.view_fill(ui.doc, std::move(text), std::move(off), std::move(style), at, 0);
}

void DiskFeature::zoom_to(u32 node) {
    DiskUi& ui = *ui_;
    ui.zoom = node, ui.hovered = kNone, ui.hits.clear();
    fill(static_cast<i64>(kMapLine + kMapRows + 1));
    status_.redraw();
}

// A folder shown; a file opened.
void DiskFeature::act(u32 node) {
    DiskUi& ui = *ui_;
    if (!ui.tree || node >= ui.tree->nodes.size()) return;
    const DiskNode& x = ui.tree->nodes[node];
    if (x.dir) return zoom_to(node);
    docs_.open_file(ui.tree->path(node), true);
}

// The line's file or folder to the Trash, asked first; "Undo the last
// change to files" takes it back. The tree goes on without it, no walk
// needed (a walk under way, which may have seen it, begins again).
void DiskFeature::trash(u32 node) {
    DiskUi& ui = *ui_;
    const std::shared_ptr<DiskTree> tree = ui.tree;
    const std::string path = ui.tree->path(node), rel = ui.tree->rel(node), size = size_text(ui.tree->nodes[node].size);
    const bool bin = FileTree::has_trash(), dir = ui.tree->nodes[node].dir;
    const std::string what = (bin ? "Move " : "Delete ") + rel + (dir ? "/ and all in it" : "") + " (" + size + ")" + (bin ? " to the Trash?" : "? This cannot be undone.");
    if (!status_.confirm(what, bin ? "Move to Trash" : "Delete")) return;
    FilesChange c;
    c.tx.what = "the move to the Trash from the disk use list";
    c.tx.steps.push_back({FileStep::kTrash, path, {}, {}, {}});
    if (!session_.files_apply(c)) return status_.notify("Not moved to the Trash, " + c.why, 1);
    const u64 line = docs_.front_cursor_line();
    tree->take_out(node);  // (of a walk that ended while it was asked: see below)
    ui.hits.clear(), ui.hovered = kNone;
    panels_.panel_refresh();
    status_.notify((bin ? "Moved " : "Deleted ") + rel + (bin ? " to the Trash" : "") + ", " + size + (bin ? " (the room is free once the Trash is emptied)" : ""));
    if (ui.scanning || ui.tree != tree) scan();
    fill(static_cast<i64>(line));
    status_.redraw();
}

void DiskFeature::hover(u32 node) {
    DiskUi& ui = *ui_;
    if (ui.hovered == node) return;
    ui.hovered = node;
    fill(-1);
    status_.redraw();
}

bool DiskFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->doc || !panels_.tab_in_front(ui_->doc)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    if (!panels_.view_keys()) return false;
    DiskUi& ui = *ui_;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    if (k.key == SDLK_ESCAPE && ui.scanning) {
        panels_.key_taken();
        stop();
        return true;
    }
    if (k.key == SDLK_G && !shift) {
        panels_.key_taken();
        scan();
        return true;
    }
    if (!ui.tree) return false;
    const u64 line = docs_.front_cursor_line();
    const u32 n = line < ui.lines.size() ? ui.lines[line] : kNone;
    if ((k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !shift) {
        panels_.key_taken();
        if (n != kNone && n != ui.zoom) act(n);
        return true;
    }
    if ((k.key == SDLK_BACKSPACE || k.key == SDLK_MINUS) && !shift) {
        panels_.key_taken();
        if (ui.zoom) zoom_to(ui.tree->nodes[ui.zoom].parent);
        return true;
    }
    if ((k.key == SDLK_D || k.key == SDLK_DELETE) && !shift) {  // (Delete, as in the files panel)
        panels_.key_taken();
        if (n != kNone && n != ui.zoom) trash(n);
        return true;
    }
    if (k.key == SDLK_R && !shift) {
        panels_.key_taken();
        panels_.tree_reveal(ui.tree->path(n != kNone ? n : ui.zoom));
        return true;
    }
    return false;
}

bool DiskFeature::mouse_down(const SDL_MouseButtonEvent& b) {
    if (!ui_ || !ui_->tree || ui_->hits.empty() || !panels_.on_show(ui_->doc)) return false;
    DiskUi& ui = *ui_;
    const float density = frame_.density();
    const int x = static_cast<int>(b.x * density), y = static_cast<int>(b.y * density);
    if (x < ui.map_x || y < ui.map_y || x >= ui.map_x + ui.map_w || y >= ui.map_y + ui.map_h) return false;
    u32 node = kNone;
    for (const DiskUi::Hit& h : ui.hits)
        if (x >= h.x && y >= h.y && x < h.x + h.w && y < h.y + h.h) node = h.node;  // (the deepest: the last)
    if (node == kNone) return true;
    if (node == DiskBox::kRest) {
        status_.notify("The smallest of the folder's children, as one box: the list under the treemap has them");
        return true;
    }
    if (b.button == SDL_BUTTON_RIGHT) panels_.tree_reveal(ui.tree->path(node));
    else if (b.button == SDL_BUTTON_LEFT) act(node);
    return true;
}

bool DiskFeature::mouse_motion(const SDL_MouseMotionEvent& m) {
    if (!ui_ || !ui_->tree || ui_->hits.empty() || !panels_.on_show(ui_->doc)) return false;
    DiskUi& ui = *ui_;
    const float density = frame_.density();
    const int x = static_cast<int>(m.x * density), y = static_cast<int>(m.y * density);
    u32 node = kNone;
    if (x >= ui.map_x && y >= ui.map_y && x < ui.map_x + ui.map_w && y < ui.map_y + ui.map_h)
        for (const DiskUi::Hit& h : ui.hits)
            if (x >= h.x && y >= h.y && x < h.x + h.w && y < h.y + h.h) node = h.node;
    hover(node);
    return false;  // (the text under it still sees the mouse: its pointer)
}

void DiskFeature::stop() {
    if (!busy()) return;
    ui_->stop.request_stop();
    ui_->scanning = false, ui_->why = "stopped";
    fill(-1);
}

bool DiskFeature::busy() const { return ui_ && ui_->scanning; }

// (The tests: until the walk is done, or stopped; 30 s at most.)
void DiskFeature::wait() {
    tasks_.settle_until([&] { return !ui_ || !ui_->scanning; }, 30'000);
}

// (The tests: the tab's lines; boxes: the treemap's first level in a
// 1200 x 600 box; go:NAME the cursor on that child's line; hover:NAME,
// click:NAME, reveal:NAME as the mouse would do them on its box; up.)
std::string DiskFeature::dump(const std::string& arg) {
    if (!ui_ || !ui_->doc || !panels_.tab_open(ui_->doc)) return "no disk use";
    DiskUi& ui = *ui_;
    auto named = [&](const std::string& name) -> u32 {
        if (!ui.tree) return kNone;
        for (const u32 k : ui.tree->nodes[ui.zoom].kids)
            if (ui.tree->nodes[k].name == name) return k;
        return kNone;
    };
    if (arg == "boxes") {
        if (!ui.tree) return "no tree";
        std::string out;
        for (const DiskBox& b : disk_treemap(*ui.tree, ui.zoom, 0, 0, 1200, 600, 1, 0, 0)) {
            char s[128];
            std::snprintf(s, sizeof s, "%s%s %.0fx%.0f", out.empty() ? "" : " | ", b.node == DiskBox::kRest ? "(rest)" : ui.tree->nodes[b.node].name.c_str(), b.w, b.h);
            out += s;
        }
        return out;
    }
    if (arg == "up") {
        if (ui.tree && ui.zoom) zoom_to(ui.tree->nodes[ui.zoom].parent);
        return "up";
    }
    for (const char* verb : {"go:", "hover:", "click:", "reveal:"})
        if (arg.starts_with(verb)) {
            const u32 n = named(arg.substr(std::strlen(verb)));
            if (n == kNone) return "no " + arg.substr(std::strlen(verb));
            if (verb[0] == 'g') {
                for (size_t i = 0; i < ui.lines.size(); ++i)
                    if (ui.lines[i] == n) {
                        Doc* d = docs_.find_doc(ui.doc);
                        if (d) d->ed.move_to(d->ed.buf.line_start(i), false);
                        return "on " + ui.tree->nodes[n].name;
                    }
                return "no line for " + ui.tree->nodes[n].name;
            }
            if (verb[0] == 'h') hover(n);
            else if (verb[0] == 'c') act(n);
            else panels_.tree_reveal(ui.tree->path(n));
            return std::string(verb) + ui.tree->nodes[n].name;
        }
    std::string out = panels_.tab_text(ui.doc);
    while (!out.empty() && out.back() == '\n') out.pop_back();
    std::string flat;
    for (size_t i = 0; i < out.size(); ++i) {
        if (out[i] != '\n') flat += out[i];
        else if (i + 1 < out.size() && out[i + 1] != '\n' && !flat.ends_with(" | ")) flat += " | ";
        else if (!flat.ends_with(" | ")) flat += " | ";
    }
    while (flat.find("  ") != std::string::npos) flat.replace(flat.find("  "), 2, " ");
    return flat;
}

// The treemap of the folder shown, over its blank lines: each child a
// box tinted by its place (folders with theirs inside, a level down), its
// name and size where they fit; the one under the mouse ringed.
void DiskFeature::marks(FrameDesc& fd, UiPaint& ui_paint, const Theme& theme, const Font& font, float scale) {
    if (!ui_ || !ui_->tree || !ui_->doc) return;
    DiskUi& ui = *ui_;
    const DiskTree& t = *ui.tree;
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        const TextView& v = fd.views[vi];
        if (v.grid.doc != ui.doc) continue;
        const Font& f = v.font ? *v.font : font;
        const int cw = f.cell_w(), ch = f.cell_h();
        const int x0 = v.x - static_cast<int>(v.origin[0]) + static_cast<int>(v.grid.lead) * cw;
        const int top = v.y - static_cast<int>(v.origin[1]) + (static_cast<int>(kMapLine) - static_cast<int>(v.grid.top_line)) * ch;
        const int w = v.x + v.w - x0 - cw, h = static_cast<int>(kMapRows) * ch - ch / 2;
        if (w < 8 * cw || top + h < v.y || top > v.y + v.h) {
            ui.hits.clear();
            continue;
        }
        const int px = std::max(1, static_cast<int>(std::lround(scale)));
        const float label_pt = std::clamp(f.px() / std::max(scale, 0.5f) * 0.82f, 9.0f, 14.0f);
        const int label_h = static_cast<int>(std::lround(label_pt * scale * 1.5f));
        ui_paint.after(fd.popup_count);
        ui_paint.clip(v.x, v.y, v.x + v.w, v.y + v.h);
        ui.map_x = x0, ui.map_y = top, ui.map_w = w, ui.map_h = h;
        ui.hits.clear();
        const float* tints[] = {theme.palette[kInkAccent], theme.palette[kInkAdded], theme.palette[kInkChanged], theme.palette[kInkDiagnostic + 1], theme.palette[kInkMuted]};
        const float* fg = theme.fg;
        int next = 0;
        std::vector<std::pair<u32, int>> first_tint;  // (a first-level box's tint, for its children)
        const std::vector<DiskBox> boxes = disk_treemap(t, ui.zoom, static_cast<float>(x0), static_cast<float>(top), static_cast<float>(w), static_cast<float>(h), 2,
                                                        static_cast<float>(3 * px), static_cast<float>(label_h));
        size_t hot = ~size_t{0};
        for (const DiskBox& b : boxes) {
            int tint = 4;
            if (b.node == DiskBox::kRest) {
            } else if (b.level == 1) tint = next++ % 4, first_tint.push_back({b.node, tint});
            else
                for (const auto& [n, k] : first_tint)
                    if (n == b.parent) tint = k;
            const int bx = static_cast<int>(std::lround(b.x)), by = static_cast<int>(std::lround(b.y));
            const int bw = std::max(1, static_cast<int>(std::lround(b.x + b.w)) - bx - px), bh = std::max(1, static_cast<int>(std::lround(b.y + b.h)) - by - px);
            ui_paint.rect(bx, by, bw, bh, tints[tint], 2.0f * scale, b.level == 1 ? 0.30f : 0.45f);
            ui.hits.push_back({b.node, bx, by, bw, bh});
            if (b.node == ui.hovered) hot = ui.hits.size() - 1;
            // (Its name and size where they fit: a folder with boxes in it at its top, others in their middle.)
            if (bw < 5 * cw || bh < label_h) continue;
            const std::string name = b.node == DiskBox::kRest ? "\xE2\x80\xA6" : t.nodes[b.node].name + (t.nodes[b.node].dir ? "/" : "");
            const std::string label = b.level == 1 ? name + "  " + size_text(b.size) : name;  // (inside a folder: its name; the pointer says its size)
            const bool nested = b.node != DiskBox::kRest && b.level == 1 && t.nodes[b.node].dir && bh > 3 * label_h;
            const int ly = nested || bh < 2 * label_h ? by : by + (bh - label_h) / 2;
            ui_paint.text(bx + 4 * px, ly, label_h, label, label_pt, fg, b.level == 1, bw - 8 * px);
        }
        if (hot < ui.hits.size()) {
            const DiskUi::Hit& o = ui.hits[hot];
            const int ring = 2 * px;
            ui_paint.rect(o.x - ring, o.y - ring, o.w + 2 * ring, ring, fg);
            ui_paint.rect(o.x - ring, o.y + o.h, o.w + 2 * ring, ring, fg);
            ui_paint.rect(o.x - ring, o.y, ring, o.h, fg);
            ui_paint.rect(o.x + o.w, o.y, ring, o.h, fg);
        }
        ui_paint.unclip();
    }
}

}  // namespace blit

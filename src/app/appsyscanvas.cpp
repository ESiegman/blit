#include "appsyscanvas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

#include "appdiagramview.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "keymods.hpp"
#include "paths.hpp"
#include "strutil.hpp"
#include "sysblocks.hpp"

namespace blit {

// A text as last read, and where its blocks are.
struct SysCanvasFeature::Read {
    u64 doc = 0, rev = ~0ull;
    SysDesign design;
    SysPlan plan;
};

// What the mouse holds: a block, or a wire pulled from a port.
struct SysCanvasFeature::Drag {
    u64 canvas = 0, text = 0, rev = 0;
    bool pull = false, stale = false, shown = false;
    int block = -1;
    SysEnd from;
    float x0 = 0, y0 = 0, x = 0, y = 0;  // (in cells)
    SysHeld held;
    int dx() const { return static_cast<int>(std::lround(x - x0)); }
    int dy() const { return static_cast<int>(std::lround(y - y0)); }
};

namespace {

std::string text_in(const Doc& d) { return d.ed.buf.text(0, d.ed.buf.size()); }
std::string leaf(const std::string& path) { return std::string(path_base(path)); }

}  // namespace

SysCanvasFeature::SysCanvasFeature(DiagramViewFeature& tabs, BufferAccess& docs, PanelHost& panels, Status& status, LayoutAccess& layout, Workspace& workspace)
    : tabs_(tabs), docs_(docs), panels_(panels), status_(status), layout_(layout), workspace_(workspace) {}
SysCanvasFeature::~SysCanvasFeature() = default;

// The file a canvas is of (null: the tab is no canvas, or its file is closed).
Doc* SysCanvasFeature::text_of(const Doc& canvas) {
    Doc* const d = docs_.find_doc(tabs_.follows(canvas));
    return d && sys_file(d->ed.path) ? d : nullptr;
}

const SysCanvasFeature::Read& SysCanvasFeature::read(const Doc& text) {
    if (!read_) read_ = std::make_unique<Read>();
    if (read_->doc != text.id || read_->rev != text.ed.revision()) {
        read_->doc = text.id, read_->rev = text.ed.revision();
        read_->design = sys_read(text_in(text));
        read_->plan = sys_plan(read_->design, false);
    }
    return *read_;
}

void SysCanvasFeature::open() {
    const Doc* const front = docs_.front_doc();
    if (front && front->diagram && text_of(*front)) return (void)tabs_.beside();  // (from the canvas, back to its text)
    auto show = [this] {
        if (const u64 canvas = tabs_.beside()) layout_.tab_focus(canvas);
    };
    if (front && front->has_own_text() && sys_file(front->ed.path)) return show();
    status_.ask("Draw a system in", "system.blocks", [this, show](const std::string& typed) {
        if (typed.empty()) return;
        std::string path = typed;
        if (path[0] == '~') path = from_tilde(path);
        else if (path[0] != '/') path = workspace_.work_root() + "/" + path;
        if (!sys_file(path)) path += ".blocks";
        if (docs_.open_file(path)) show();
    });
}

// An edit made to the canvas's file, as one undo step.
void SysCanvasFeature::make(u64 canvas, const SysEdit& e) {
    Doc* const c = docs_.find_doc(canvas);
    Doc* const d = c ? text_of(*c) : nullptr;
    if (!d) return status_.notify("The canvas's file is closed: open it to go on", 1);
    if (!e.why.empty()) return status_.refuse(e.why);
    if (d->read_only || d->loading || d->vendor_locked()) return status_.notify(leaf(d->ed.path) + " is read-only", 1);
    if (!e.changes.empty()) {
        Editor& ed = d->ed;
        ed.clear_carets();
        ed.begin_group();
        for (size_t k = e.changes.size(); k-- > 0;) ed.replace(e.changes[k].at, e.changes[k].to, e.changes[k].with);
        ed.end_group();
    }
    tabs_.choose_next(*c, e.chosen);
    status_.redraw();
}

void SysCanvasFeature::add_block(u64 canvas, int x, int y) {
    status_.ask("New block (cam \"Image sensor\")", "", [this, canvas, x, y](const std::string& typed) {
        const Doc* const c = docs_.find_doc(canvas);
        const Doc* const d = c ? text_of(*c) : nullptr;
        if (!typed.empty()) make(canvas, d ? sys_add_block(text_in(*d), typed, x, y) : SysEdit{});
    });
}

void SysCanvasFeature::add_port(u64 canvas, const std::string& block) {
    status_.ask("New port of " + block + " (out video axis[24])", "", [this, canvas, block](const std::string& typed) {
        const Doc* const c = docs_.find_doc(canvas);
        const Doc* const d = c ? text_of(*c) : nullptr;
        if (!typed.empty()) make(canvas, d ? sys_add_port(text_in(*d), block, typed) : SysEdit{});
    });
}

// What is chosen, typed anew (nothing: the title).
void SysCanvasFeature::change(u64 canvas, const std::string& id) {
    const Doc* const c = docs_.find_doc(canvas);
    const Doc* const d = c ? text_of(*c) : nullptr;
    if (!d) return;
    const SysDesign& now = read(*d).design;
    const SysPick p = sys_pick(now, id);
    const std::string what = p.kind == SysPick::kBlock ? "Block (name \"label\")" : p.kind == SysPick::kPort ? "Port (in, out or io, name, type[width])" : p.kind == SysPick::kWire ? "The wire's label" : "The system's title";
    status_.ask(what, sys_typed(now, p), [this, canvas, id](const std::string& typed) -> std::string {
        const Doc* const c2 = docs_.find_doc(canvas);
        const Doc* const d2 = c2 ? text_of(*c2) : nullptr;
        if (!d2) return make(canvas, {}), std::string();
        const SysPick to = sys_pick(read(*d2).design, id);
        if (to.kind == SysPick::kNone && !id.empty()) return status_.notify("It is not there any more", 1), std::string();
        make(canvas, sys_retype(text_in(*d2), to, typed));
        return {};
    });
}

// A wire from a port (or a block: any of its ports) to one chosen from a
// list (to_block: only that block's), those that go together first.
void SysCanvasFeature::wire(u64 canvas, SysEnd from, int to_block) {
    const Doc* const c = docs_.find_doc(canvas);
    const Doc* const d = c ? text_of(*c) : nullptr;
    if (!d) return;
    const SysDesign& now = read(*d).design;
    std::vector<SysChoice> all = sys_choices(now, from);
    if (to_block >= 0) std::erase_if(all, [&](const SysChoice& w) { return w.from.block != to_block && w.to.block != to_block; });
    const std::string name = now.name(from);
    if (all.empty()) return status_.notify("Nothing to wire " + name + " to: a wire goes from an out port to an in port, or between io ports", 1);
    // (In columns: the wire, its types, what is wrong with it.)
    std::vector<std::pair<std::string, std::string>> ends;
    std::vector<std::array<std::string, 3>> rows;
    std::array<size_t, 2> wide{};
    const auto cells = [](const std::string& s) { return static_cast<size_t>(std::ranges::count_if(s, [](char ch) { return (ch & 0xC0) != 0x80; })); };
    for (const SysChoice& w : all) {
        const std::string &a = now.port(w.from).type, &b = now.port(w.to).type;
        ends.emplace_back(now.name(w.from), now.name(w.to));
        rows.push_back({ends.back().first + " \xE2\x86\x92 " + ends.back().second, a == b ? a : (a.empty() ? "?" : a) + " \xE2\x86\x92 " + (b.empty() ? "?" : b), w.wrong.empty() ? "" : "(" + w.wrong + ")"});
        for (size_t k = 0; k < wide.size(); ++k) wide[k] = std::max(wide[k], cells(rows.back()[k]));
    }
    std::vector<std::string> items;
    for (const std::array<std::string, 3>& r : rows) {
        std::string line = r[0];
        if (!r[1].empty() || !r[2].empty()) line += std::string(wide[0] - cells(r[0]) + 2, ' ') + r[1];
        if (!r[2].empty()) line += std::string(wide[1] - cells(r[1]) + 2, ' ') + r[2];
        items.push_back(std::move(line));
    }
    status_.choose("Wire " + name, std::move(items), [this, canvas, ends = std::move(ends)](int k) {
        if (k < 0 || static_cast<size_t>(k) >= ends.size()) return;
        const Doc* const c2 = docs_.find_doc(canvas);
        const Doc* const d2 = c2 ? text_of(*c2) : nullptr;
        if (!d2) return make(canvas, {});
        const SysDesign& then = read(*d2).design;
        const SysEnd a = then.end(ends[static_cast<size_t>(k)].first), b = then.end(ends[static_cast<size_t>(k)].second);
        if (a.port < 0 || b.port < 0) return status_.notify("It is not there any more", 1);
        make(canvas, sys_add_wire(text_in(*d2), a, b));
    });
}

bool SysCanvasFeature::key(const SDL_KeyboardEvent& k) {
    Doc* const c = docs_.front_doc();
    if (!c || !c->diagram || !c->image) return false;
    Doc* const d = text_of(*c);
    if (!d) return false;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    const u64 canvas = c->id;
    auto undo = [&](bool again) {
        panels_.key_taken();
        if (d->read_only || d->loading) return true;
        if (!(again ? d->ed.redo() : d->ed.undo())) status_.notify(again ? "Nothing to redo" : "Nothing to undo");
        status_.redraw();
        return true;
    };
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) {
        const bool alone = !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT) & ~kPrimaryMod);
        if (alone && k.key == SDLK_Z) return undo(shift);
        if (alone && k.key == SDLK_Y && !shift) return undo(true);
        if (k.key == SDLK_R && !shift && !(k.mod & (SDL_KMOD_GUI | SDL_KMOD_ALT))) return undo(true);  // (Vim's)
        return false;
    }
    const Read& r = read(*d);
    const SysDesign& now = r.design;
    const std::string id = tabs_.chosen(*c);
    const SysPick p = sys_pick(now, id);
    auto choose = [&](const std::string& to) {
        panels_.key_taken();
        tabs_.choose_id(*c, to);
        status_.redraw();
        return true;
    };
    auto say = [&](const std::string& what) {
        panels_.key_taken();
        status_.notify(what);
        return true;
    };
    auto step = [](int at, int by, size_t n) { return static_cast<size_t>((at + by + static_cast<int>(n)) % static_cast<int>(n)); };
    // The next block, port or wire, of the kind chosen (none: a block).
    auto next = [&](int by) {
        if (now.blocks.empty()) return say("No blocks yet: a adds one");
        if (p.kind == SysPick::kWire) return choose(sys_wire_id(step(p.wire, by, now.wires.size())));
        if (p.kind == SysPick::kPort) return choose(now.name({p.at.block, static_cast<int>(step(p.at.port, by, now.blocks[static_cast<size_t>(p.at.block)].ports.size()))}));
        return choose(now.blocks[p.kind == SysPick::kNone ? (by > 0 ? 0 : now.blocks.size() - 1) : step(p.at.block, by, now.blocks.size())].name);
    };
    auto toward = [&](int dx, int dy) {
        if (shift) {
            if (p.at.block < 0) return say("Choose a block to move (h j k l)");
            make(canvas, sys_move(text_in(*d), p.at.block, dx, dy));
            if (p.kind == SysPick::kPort) tabs_.choose_next(*c, id);
            panels_.key_taken();
            return true;
        }
        if (p.kind == SysPick::kNone) return next(1);
        if (p.kind == SysPick::kWire) return dx ? choose(now.name(dx < 0 ? now.wires[static_cast<size_t>(p.wire)].from : now.wires[static_cast<size_t>(p.wire)].to)) : next(dy);
        if (p.kind == SysPick::kPort && dy) return next(dy);
        if (p.kind == SysPick::kPort) {  // (across to the nearest port on the other side)
            const std::vector<SysPin>& pins = r.plan.pins[static_cast<size_t>(p.at.block)];
            const SysPin& me = pins[static_cast<size_t>(p.at.port)];
            int best = -1;
            for (size_t i = 0; i < pins.size() && me.right != (dx > 0); ++i)
                if (pins[i].right == (dx > 0) && (best < 0 || std::abs(pins[i].y - me.y) < std::abs(pins[static_cast<size_t>(best)].y - me.y))) best = static_cast<int>(i);
            if (best >= 0) return choose(now.name({p.at.block, best}));
        }
        const int to = sys_toward(r.plan, p.at.block, dx, dy);
        return choose(to < 0 ? now.blocks[static_cast<size_t>(p.at.block)].name : now.blocks[static_cast<size_t>(to)].name);
    };
    switch (k.key) {
        case SDLK_H:
        case SDLK_LEFT: return toward(-1, 0);
        case SDLK_L:
        case SDLK_RIGHT: return toward(1, 0);
        case SDLK_K:
        case SDLK_UP: return toward(0, -1);
        case SDLK_J:
        case SDLK_DOWN: return toward(0, 1);
        case SDLK_TAB: return next(shift ? -1 : 1);
        case SDLK_ESCAPE:
            if (p.kind == SysPick::kNone) return false;
            if (p.kind == SysPick::kBlock) return choose({});
            if (p.kind == SysPick::kPort) return choose(now.blocks[static_cast<size_t>(p.at.block)].name);
            {
                const SysWire& w = now.wires[static_cast<size_t>(p.wire)];
                return choose(now.name(now.end(from_) == w.to ? w.to : w.from));
            }
        case SDLK_RETURN:
        case SDLK_KP_ENTER: {
            if (p.kind == SysPick::kNone) return next(1);
            if (p.kind == SysPick::kBlock) {
                const SysBlock& b = now.blocks[static_cast<size_t>(p.at.block)];
                return b.ports.empty() ? say(b.name + " has no ports yet: p adds one") : choose(now.name({p.at.block, 0}));
            }
            if (p.kind == SysPick::kPort) {
                for (size_t w = 0; w < now.wires.size(); ++w)
                    if (now.wires[w].from == p.at || now.wires[w].to == p.at) return from_ = id, choose(sys_wire_id(w));
                return say(id + " is not wired: w wires it");
            }
            const SysWire& w = now.wires[static_cast<size_t>(p.wire)];
            return choose(now.name(now.end(from_) == w.to ? w.from : w.to));
        }
        case SDLK_RIGHTBRACKET:
        case SDLK_LEFTBRACKET: {
            const int by = k.key == SDLK_RIGHTBRACKET ? 1 : -1, n = static_cast<int>(now.wires.size());
            for (int i = 1, at = p.kind == SysPick::kWire ? p.wire : by > 0 ? -1 : 0; i <= n; ++i) {
                const auto w = static_cast<size_t>(((at + by * i) % n + n) % n);
                if (!now.wires[w].wrong.empty()) return choose(sys_wire_id(w));
            }
            return say("Every wire's ends match");
        }
        case SDLK_A: {
            // Beside the block chosen (none: the last).
            int x = 0, y = 0;
            if (!r.plan.boxes.empty()) {
                const SysBox& b = r.plan.boxes[p.at.block >= 0 ? static_cast<size_t>(p.at.block) : r.plan.boxes.size() - 1];
                x = b.x + b.w + 10, y = b.y;
            }
            add_block(canvas, x, y);
            break;
        }
        case SDLK_P:
            if (p.at.block < 0) return say("Choose the block the port is of (h j k l)");
            add_port(canvas, now.blocks[static_cast<size_t>(p.at.block)].name);
            break;
        case SDLK_W:
            if (p.at.block < 0) return say("Choose the block or the port the wire is from (h j k l)");
            wire(canvas, p.at, -1);
            break;
        case SDLK_E: change(canvas, id); break;
        case SDLK_X:
        case SDLK_DELETE:
        case SDLK_BACKSPACE:
            if (p.kind == SysPick::kNone) return say("Nothing is chosen");
            make(canvas, sys_remove(text_in(*d), p));
            break;
        case SDLK_O: make(canvas, sys_arrange(text_in(*d))); break;
        case SDLK_U: return undo(shift);
        default: return false;  // (s, its text; + - 0, the zoom: the tab's own)
    }
    panels_.key_taken();
    return true;
}

bool SysCanvasFeature::down(Doc& c, float px, float py, int clicks) {
    drag_.reset();
    Doc* const d = c.diagram ? text_of(c) : nullptr;
    float x = 0, y = 0;
    if (!d || !tabs_.grid_at(c, px, py, &x, &y)) return false;
    const Read& r = read(*d);
    const SysEnd e = sys_at(r.plan, x, y);
    if (e.block < 0) {
        if (const int w = tabs_.line_at(c, px, py); w >= 0) {
            const std::string id = sys_wire_id(static_cast<size_t>(w));
            tabs_.choose_id(c, id);
            if (clicks == 2) change(c.id, id);
            return true;
        }
        tabs_.choose_id(c, {});
        if (clicks == 2) return add_block(c.id, static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y))), true;
        return false;  // (the picture moved, as any is)
    }
    const std::string id = r.design.name(e);
    tabs_.choose_id(c, id, false);
    if (clicks == 2) return change(c.id, id), true;
    Drag g;
    g.canvas = c.id, g.text = d->id, g.rev = d->ed.revision();
    g.block = e.block, g.from = e;
    g.x0 = g.x = x, g.y0 = g.y = y;
    // (From the pin: a wire. From its words, or anywhere on the block: the block.)
    g.pull = e.port >= 0 && std::abs(x - static_cast<float>(r.plan.pins[static_cast<size_t>(e.block)][static_cast<size_t>(e.port)].x)) <= 1.2f;
    g.held.on = tabs_.grid_shown(c, &g.held.x0, &g.held.y0, &g.held.x1, &g.held.y1);
    if (g.held.on && !d->read_only && !d->loading) drag_ = std::make_unique<Drag>(std::move(g));
    return true;
}

bool SysCanvasFeature::motion(float px, float py) {
    if (!drag_) return false;
    const Doc* const c = docs_.find_doc(drag_->canvas);
    float x = 0, y = 0;
    if (!c || !tabs_.grid_at(*c, px, py, &x, &y)) return true;
    const int dx = drag_->dx(), dy = drag_->dy();
    drag_->x = x, drag_->y = y;
    if (drag_->pull || drag_->dx() != dx || drag_->dy() != dy) drag_->stale = true;
    hold();
    return true;
}

// What is held drawn where it is now, once the last drawing of it is done.
void SysCanvasFeature::hold() {
    if (!drag_ || !drag_->stale) return;
    Doc* const c = docs_.find_doc(drag_->canvas);
    const Doc* const d = docs_.find_doc(drag_->text);
    if (!c || !d || d->ed.revision() != drag_->rev) return drag_.reset();  // (its text changed under it)
    if (tabs_.painting(*c)) return;
    std::string text = text_in(*d);
    SysHeld held = drag_->held;
    if (drag_->pull) held.pull = read(*d).design.name(drag_->from), held.px = drag_->x, held.py = drag_->y;
    else text = apply_changes(text, sys_move(text, drag_->block, drag_->dx(), drag_->dy()).changes);
    drag_->stale = false, drag_->shown = true;
    tabs_.again(c->id, sys_page(leaf(d->ed.path), text, d->ed.path, held));
}

void SysCanvasFeature::sync() { hold(); }

bool SysCanvasFeature::up() {
    if (!drag_) return false;
    const Drag g = std::move(*drag_);
    drag_.reset();
    const Doc* const c = docs_.find_doc(g.canvas);
    const Doc* const d = docs_.find_doc(g.text);
    if (!c || !d || d->ed.revision() != g.rev || !g.shown) return true;
    const std::string text = text_in(*d);
    // (As the text has it, until the edit is made.)
    tabs_.again(g.canvas, sys_page(leaf(d->ed.path), text, d->ed.path));
    if (!g.pull) {
        if (g.dx() || g.dy()) make(g.canvas, sys_move(text, g.block, g.dx(), g.dy()));
        return true;
    }
    const SysEnd to = sys_at(read(*d).plan, g.x, g.y);
    if (to.port >= 0 && !(to == g.from)) make(g.canvas, sys_add_wire(text, g.from, to));
    else if (to.block >= 0 && to.block != g.from.block) wire(g.canvas, g.from, to.block);
    return true;
}

}  // namespace blit

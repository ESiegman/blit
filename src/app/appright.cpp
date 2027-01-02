// The right strip's tool windows, docked as the Inspector is (apptargets.cpp):
//
// - Outline: the symbols of the file in front, from its language server
//   (or, without one, the syntax tree's definitions, a Markdown file's
//   headings, a report's sections), nested by depth, each with its kind in
//   one of the theme's colours. The symbol the cursor is in is marked and
//   kept in view as the cursor moves; a click (or Enter) goes there. Asked
//   again a little after each edit, and when another file comes in front.
// - History: the file's past as one list by time (apphistory.cpp): what its
//   local history kept, its undo states and its discarded recovered text,
//   the one chosen as a diff against the text now; Compare opens that diff
//   in a tab, Restore puts the text back.
// - Messages: everything blit has said (applua.cpp's keep_message), live,
//   newest at the foot, by level (all, errors, warnings, the rest), each at
//   its time; over them what is under way now (the status bar's progress
//   opened out: appstatus.cpp's progress_items).
//
// "Show the file's outline", ":messages" and "Show the file's local
// history" stay as they were (their popups): the strip's buttons are these.
#include <SDL3/SDL.h>

#include <algorithm>
#include <ctime>
#include <set>
#include <string>
#include <vector>

#include "amount.hpp"
#include "app.hpp"
#include "appplugins.hpp"
#include "applsp.hpp"
#include "appdocs.hpp"
#include "apphistory.hpp"
#include "appreport.hpp"
#include "fnv.hpp"
#include "scripthooks.hpp"
#include "git.hpp"
#include "filepast.hpp"
#include "lsp.hpp"
#include "paintnote.hpp"
#include "symbolfilter.hpp"
#include "uipaint.hpp"
#include "utf8.hpp"

namespace blit {

struct App::RightUi {
    int tool = 0;           // kRight*: the one on show (0 none; the Inspector is apptargets.cpp's)
    bool focus = false;     // it has the keyboard
    int scroll = 0;         // the list's, in pixels
    bool follow = true;     // (Messages: kept at the newest as they come)
    int sel = -1;           // the row chosen (History, Messages)
    int hover = -1;         // the spot under the mouse
    struct Spot {
        int x0, y0, x1, y1;
        int kind;  // 0 a row (arg its index), 1 hide, 2 a level (arg), 3 Compare, 4 Restore, 5 Clear
        int arg;
    };
    std::vector<Spot> spots;
    int list_y0 = 0, list_y1 = 0, row_h = 0, rows = 0;
    // Where each row starts, and the last ends, in the list (empty: every row row_h tall).
    std::vector<int> row_at;
    int top_of(int i) const { return row_at.empty() ? i * row_h : row_at[std::min(static_cast<size_t>(std::max(i, 0)), row_at.size() - 1)]; }
    int tall(int i) const { return row_at.empty() ? row_h : top_of(i + 1) - top_of(i); }
    // Outline.
    std::vector<LspSymbol> syms;
    std::string from;  // what gave them ("clangd", "the syntax tree")
    u64 doc = 0, rev = ~0ull, seen_rev = ~0ull, change_ns = 0, asked_doc = 0;
    bool waiting = false;
    int cur = -1, cur_shown = -2;
    std::set<std::string> folded;  // the symbols folded (by their names from the top), their children not on show
    std::vector<int> vis;          // the symbols on show, in order (rows); made each frame
    std::vector<u8> kept;          // what the outline's filter does with each (symbols_kept), made for `kept_for`
    SymbolFilter kept_for;
    bool kept_made = false;
    std::string key_of(size_t i) const {  // (a symbol's names from the top: what a fold is kept by, as the outline is asked again)
        std::string k = syms[i].name;
        u32 depth = syms[i].depth;
        for (size_t j = i; j-- > 0 && depth > 0;)
            if (syms[j].depth < depth) depth = syms[j].depth, k = syms[j].name + '\x1f' + k;
        return k;
    }
    bool parent(size_t i) const { return i + 1 < syms.size() && syms[i + 1].depth > syms[i].depth; }
    void show() {  // vis made again, folded symbols' children left out
        vis.clear();
        u32 skip = ~0u;
        for (size_t i = 0; i < syms.size(); ++i) {
            if (skip != ~0u && syms[i].depth > skip) continue;
            skip = ~0u;
            if (i < kept.size() && !kept[i]) continue;  // (filtered out)
            vis.push_back(static_cast<int>(i));
            if (parent(i) && folded.contains(key_of(i))) skip = syms[i].depth;
        }
    }
    // The row a symbol is on: its own, or that of the one it is in (which is
    // folded, or the filter leaves it out); -1: none of those is on show.
    int row_of(int i) const {
        while (i >= 0) {
            const auto it = std::ranges::lower_bound(vis, i);
            if (it != vis.end() && *it == i) return static_cast<int>(it - vis.begin());
            const u32 depth = syms[static_cast<size_t>(i)].depth;
            while (--i >= 0 && syms[static_cast<size_t>(i)].depth >= depth) {}
        }
        return -1;
    }
    // The last row at or before a symbol (-1: it is before them all).
    int row_before(int i) const { return static_cast<int>(std::ranges::upper_bound(vis, i) - vis.begin()) - 1; }
    // History.
    u64 hist_doc = 0, hist_serial = 0;  // (the file listed, and history().docked_serial() as it was then)
    std::string hist_key;   // the row chosen by hand ("": none was), found again as the list changes
    int pv_for = -1;
    std::string pv_text;
    std::vector<u32> pv_off;
    std::vector<u8> pv_style;
    // Messages.
    int level = -1;  // -1 every one; else that level only
    u64 seen = 0;
    u64 doing_key = 0;  // (what was under way when last drawn, as one number)
};

namespace {

constexpr u64 kAskAfterNs = 400'000'000ull;  // (an edit's outline: asked once typing pauses this long)

// A symbol kind's letter, and the theme's syntax capture its colour is.
struct KindLook {
    const char* letter;
    const char* capture;
};
KindLook kind_look(u8 k) {
    switch (k) {
        case 2:
        case 3:
        case 4: return {"N", "module"};             // module, namespace, package
        case 5: return {"C", "type"};               // class
        case 6: return {"m", "function.method"};    // method
        case 7:
        case 8: return {"p", "property"};           // property, field
        case 9: return {"c", "constructor"};        // constructor
        case 10: return {"E", "type"};              // enum
        case 11: return {"I", "type"};              // interface
        case 12: return {"f", "function"};          // function
        case 13: return {"v", "variable"};          // variable
        case 14: return {"k", "constant"};          // constant
        case 22: return {"e", "constant"};          // enum member
        case 23: return {"S", "type"};              // struct
        case 26: return {"T", "type"};              // type parameter
        case 15: return {"s", "string"};            // string (a heading's section)
        default: return {"\xC2\xB7", "keyword"};
    }
}

bool texty(const Doc& d) { return d.has_own_text() || d.md; }  // (a Markdown preview's: its file's)

std::string clock_of(i64 ms) {
    const std::time_t t = static_cast<std::time_t>(ms / 1000);
    std::tm tm{};
    localtime_r(&t, &tm);
    char b[16];
    std::strftime(b, sizeof b, "%H:%M:%S", &tm);
    return b;
}

}  // namespace

// ---------------------------------------------------------------- on show

int App::right_tool() const { return right_ ? right_->tool : 0; }

void App::right_toggle(int tool) {
    if (!right_) right_ = std::make_shared<RightUi>();
    RightUi& r = *right_;
    if (lab_inspector_on()) lab_toggle_inspector();  // (one tool window there at a time)
    r.tool = r.tool == tool ? 0 : tool;
    r.focus = false;
    r.scroll = 0;
    r.sel = -1;
    r.hover = -1;
    r.follow = true;
    r.rev = ~0ull, r.doc = 0, r.cur_shown = -2;  // (asked afresh)
    r.hist_doc = 0;
    history().docked_tick(nullptr);
    dirty_ = true;
}

void App::right_close() {
    if (right_ && right_->tool) right_->tool = 0, right_->focus = false, dirty_ = true;
}

// A plugin's tool window (blit.panel with side = "right") on show.
void App::right_show_script(const std::string& id) {
    if (!right_) right_ = std::make_shared<RightUi>();
    if (right_->tool != kRightScript) right_toggle(kRightScript);
    right_script_id_ = id;
    right_->scroll = 0;
    dirty_ = true;
}

bool App::right_has_keyboard() const { return right_ && right_->tool && right_->focus; }

void App::right_focus(bool on) {
    if (!right_ || !right_->tool) return;
    right_->focus = on;
    if (on) panel_focus(false);
    dirty_ = true;
}

// ---------------------------------------------------------------- the outline's symbols

// The outline of the file in front, as it is now: asked of its server (the
// answer comes to right_outline_take), else made here.
void App::right_outline_ask() {
    RightUi& r = *right_;
    Doc& d = *pane_->doc;
    r.rev = d.ed.revision();
    r.doc = d.id;
    r.asked_doc = d.id;
    if (lsp_->ready() && lsp().followed() == pane_->doc && lsp_->can_outline()) {
        r.waiting = true;
        lsp().lsp_outline_dock();
        return;
    }
    outline_dock_ask_ = true;  // (outline_show hands what it is given here)
    const bool made = fpga_reports().outline() || docs().markdown_outline();
    outline_dock_ask_ = false;
    if (made) return;
    SyntaxStructure all;
    if (d.syntax.active() && d.syntax.all_soon(d.ed.buf, &all)) {
        r.from = "the syntax tree";
        r.syms = lsp().tree_symbols(d, all);
        r.kept_made = false;
        outline_keep(d, r.syms);
    } else if (d.syntax.active()) {
        r.rev = ~0ull, r.change_ns = now_ns();  // (the tree is not there yet: asked again in a moment)
    } else {
        r.syms.clear();
        r.from.clear();
        r.kept_made = false;
        outline_keep(d, {});
    }
    r.cur_shown = -2;
    dirty_ = true;
}

void App::right_outline_take(std::vector<LspSymbol> symbols, bool server) {
    if (!right_) return;
    RightUi& r = *right_;
    r.waiting = false;
    if (pane_->doc->id != r.asked_doc) {  // (another file came in front meanwhile: its own asked)
        r.rev = ~0ull;
        return;
    }
    r.syms = std::move(symbols);
    r.kept_made = false;
    outline_keep(*pane_->doc, r.syms);
    r.from = server ? lsp_->server_name() : r.from.empty() ? std::string("the file") : r.from;
    r.cur_shown = -2;
    dirty_ = true;
}

bool App::outline_wanted() const {
    if (right_ && right_->tool == kRightOutline) return true;
    return const_cast<App*>(this)->lsp().outline_filter().on() && pane_->doc && minimap_on(*pane_);
}

void App::outline_keep(Doc& d, std::vector<LspSymbol> symbols) {
    if (!d.outline) d.outline = std::make_shared<DocOutline>();
    d.outline->rev = d.ed.revision();
    d.outline->syms = std::move(symbols);
    d.outline->have = false;
    dirty_ = true;
}

// (The language servers follow the file in front alone, so these are the
// tree's; one that has been in front keeps its server's until it changes.)
void App::outline_others() {
    if (!lsp().outline_filter().on()) return;
    const u64 now = now_ns();
    if (outline_due_ns_ && now < outline_due_ns_) return;
    outline_due_ns_ = 0;
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (!p->doc || p->doc == pane_->doc || !minimap_on(*p)) continue;
        Doc& d = *p->doc;
        if (!d.syntax.active() || (d.outline && d.outline->rev == d.ed.revision())) continue;
        SyntaxStructure all;
        if (d.syntax.all_soon(d.ed.buf, &all)) outline_keep(d, lsp().tree_symbols(d, all));
        else outline_due_ns_ = now + kAskAfterNs;
    }
}

const std::vector<std::pair<u64, u64>>* App::outline_lit(Doc& d) {
    if (!lsp().outline_filter().on() || !d.outline || d.outline->syms.empty()) return nullptr;
    DocOutline& o = *d.outline;
    const SymbolFilter& f = lsp().outline_filter();
    if (!o.have || !(o.made == f)) {
        o.lit = kept_lines(o.syms, symbols_kept(f, o.syms, lsp().visibility_of(d, o.syms)), d.ed.buf.line_count());
        o.made = f;
        o.have = true;
        o.key = kFnvStart;
        for (const auto& [a, b] : o.lit) o.key = fnv1a_step(fnv1a_step(o.key, a), b);
    }
    return &o.lit;
}

// Each frame: the outline asked again when the file in front or its text
// has changed (a pause after an edit); the history follows it too.
void App::right_tick() {
    // (An outline asked of a server that has gone, or is no longer the one of
    // the file in front, is not answered: not waited for, whatever is on show.
    // One started again may be ready before this has seen it gone.)
    if (right_ && right_->waiting && (!pane_->doc || pane_->doc->id != right_->asked_doc || !lsp_->ready() || !lsp_->outline_asked() || lsp().followed() != pane_->doc)) {
        right_->waiting = false;
        right_->rev = ~0ull;
    }
    if (!right_ || right_->tool != kRightHistory || start_shown() || !pane_->doc) history().docked_tick(nullptr);
    if (start_shown() || !pane_->doc) return;
    const bool wanted = outline_wanted();
    if (wanted && !right_) right_ = std::make_shared<RightUi>();
    outline_others();
    if (!right_ || (!right_->tool && !wanted)) return;
    RightUi& r = *right_;
    Doc& d = *pane_->doc;
    const u64 now = now_ns();
    if (wanted && texty(d)) {
        const u64 rev = d.ed.revision();
        if (rev != r.seen_rev || d.id != r.doc) r.seen_rev = rev, r.change_ns = d.id != r.doc ? 0 : now;
        if (!r.waiting && (d.id != r.doc || rev != r.rev || right_outline_late()) && now >= r.change_ns + kAskAfterNs) right_outline_ask();
        if (const int cur = right_cursor_symbol(); cur != r.cur) r.cur = cur, dirty_ = true;
    }
    if (r.tool == kRightHistory) {  // (an image, a table: no text of its own, so no past, and not the last file's)
        history().docked_tick(texty(d) ? &d : nullptr);
        if (history().docked_doc() != r.hist_doc || history().docked_serial() != r.hist_serial) {
            const std::vector<PastText>& hist = history().docked();
            if (history().docked_doc() != r.hist_doc) r.hist_key.clear(), r.scroll = 0;
            r.hist_doc = history().docked_doc(), r.hist_serial = history().docked_serial();
            const auto same = r.hist_key.empty() ? hist.end() : std::ranges::find(hist, r.hist_key, past_key);
            if (same == hist.end()) r.hist_key.clear();
            r.sel = same != hist.end() ? static_cast<int>(same - hist.begin()) : hist.empty() ? -1 : hist.size() > 1 ? 1 : 0;  // (the newest is most often the text as it is: the one before it chosen)
            r.pv_for = -1;
            dirty_ = true;
        }
    }
    if (r.tool == kRightMessages && script_ && script_->messages_said != r.seen) {
        r.seen = script_->messages_said;
        dirty_ = true;
    }
    // (And what is under way, at its top: drawn again as that changes.)
    if (r.tool == kRightMessages) {
        u64 h = kFnvStart;
        for (const std::string& what : progress_items()) h = fnv1a_step(h, std::hash<std::string>{}(what));
        if (h != r.doing_key) r.doing_key = h, dirty_ = true;
    }
}

// The symbol the cursor is in: the last one whose line starts before it.
int App::right_cursor_symbol() const {
    const RightUi& r = *right_;
    const Doc& d = *pane_->doc;
    const u64 at = d.ed.cursor(), size = d.ed.buf.size();
    int cur = -1;
    for (size_t i = 0; i < r.syms.size(); ++i)
        if (r.syms[i].offset != ~0ull && d.ed.buf.line_start(d.ed.buf.line_of(std::min(r.syms[i].offset, size))) <= at) cur = static_cast<int>(i);
    return cur;
}

// The tree's symbols are on show (or none, for want of a grammar), and its server has come up since.
bool App::right_outline_late() const {
    return (right_->from == "the syntax tree" || right_->from.empty()) && lsp_->ready() && const_cast<App*>(this)->lsp().followed() == pane_->doc && lsp_->can_outline();
}

// (The tests: the Outline on show has the file in front's symbols as its
// text is now, asked and answered, and marks the cursor's.)
bool App::right_outline_ready() const {
    if (!right_ || right_->tool != kRightOutline || !pane_->doc) return false;
    const RightUi& r = *right_;
    const Doc& d = *pane_->doc;
    return !r.waiting && !right_outline_late() && r.doc == d.id && r.asked_doc == d.id && r.rev == d.ed.revision() && (!r.syms.empty() || !r.from.empty()) && r.cur == right_cursor_symbol();
}

int App::right_wait_ms() const {
    const u64 now = now_ns();
    auto until = [now](u64 due) { return now >= due ? 0 : static_cast<int>((due - now) / 1'000'000) + 1; };
    int others = outline_due_ns_ && const_cast<App*>(this)->lsp().outline_filter().on() ? until(outline_due_ns_) : -1;
    if (const int list = const_cast<App*>(this)->history().docked_wait_ms(); list >= 0) others = others >= 0 ? std::min(list, others) : list;
    if (!right_ || const_cast<App*>(this)->start_shown() || !outline_wanted()) return others;
    const RightUi& r = *right_;
    if (texty(*pane_->doc) && !r.waiting && r.seen_rev != r.rev) {
        const int own = until(r.change_ns + kAskAfterNs);
        return others >= 0 ? std::min(own, others) : own;
    }
    return others;
}

// ---------------------------------------------------------------- drawing

void App::right_layout(int w, int h, FrameDesc& fd) {
    if (!right_ || !right_->tool || lab_inspector_on()) return;
    const int width = inspector_px();
    if (!width || !ui_ || !ui_->ok() || fd.popup_count + 1 >= std::size(fd.popups)) return;
    RightUi& r = *right_;
    UiPaint& ui = *ui_;
    const Chrome c = chrome();
    const ThemeColors& tc = cfg_.theme(dark());
    const int x0 = w - rstrip_px() - width, y0 = toolbar_px(), y1 = h - status_px();
    static constexpr u32 kNone = 0;
    Popup& p = fd.popups[fd.popup_count++];
    p = Popup{};
    p.x = x0, p.y = y0, p.w = width, p.h = y1 - y0;
    p.cols = p.rows = 1;
    p.cells = &kNone;
    p.pad_x = p.w;
    p.border_px = 0;
    ui.over_popups();
    ui.unclip();
    ui.rect(x0, y0, width, y1 - y0, c.chrome);
    ui.rect(x0, y0, std::max(1, pt(1)), y1 - y0, r.focus ? c.accent : c.line);
    r.spots.clear();
    paint_ground(fd, PaintPart::kRight, {x0, y0, x0 + width, y1}, "tool window");
    const int hh = head_px();
    auto hot = [&](int kind, int arg) {
        return r.hover >= 0 && static_cast<size_t>(r.hover) < r.spots.size() && r.spots[static_cast<size_t>(r.hover)].kind == kind && r.spots[static_cast<size_t>(r.hover)].arg == arg;
    };
    // Its header: its name, what it is of, and the button that hides it.
    ScriptUi::Panel* sp = r.tool == kRightScript && script_ ? script_->panel(right_script_id_) : nullptr;
    if (r.tool == kRightScript && !sp) {  // (its plugin took it away)
        r.tool = 0;
        return;
    }
    const std::string title = sp ? sp->title : r.tool == kRightOutline ? "Outline" : r.tool == kRightHistory ? "History" : "Messages";
    const Doc& d = *pane_->doc;
    {
        const int tw = ui.text(x0 + pt(14), y0, hh, title, 12.5f, c.text, true);
        std::string of;
        if (r.tool != kRightMessages && r.tool != kRightScript) of = !d.ed.path.empty() ? std::string(base_name(d.ed.path)) : d.table ? d.title : std::string();
        if (sp) of = sp->subtitle;
        if (!of.empty()) ui.text(x0 + pt(14) + tw + pt(8), y0, hh, of, 11.5f, c.muted, false, width - tw - pt(70));
        const int b = pt(22), bx = x0 + width - pt(8) - b, by = y0 + (hh - b) / 2;
        r.spots.push_back({bx, by, bx + b, by + b, 1, 0});
        paint_hit(fd, PaintPart::kRight, {bx, by, bx + b, by + b}, "button", "Hide");
        if (hot(1, 0)) ui.rect(bx, by, b, b, c.hover, static_cast<float>(pt(3)));
        ui.icon(UiIcon::kMinus, bx + (b - pt(14)) / 2, by + (b - pt(14)) / 2, pt(14), c.muted);
        // A plugin's own buttons, left of that one.
        if (sp)
            for (size_t i = 0, ax = static_cast<size_t>(bx); i < sp->actions.size(); ++i) {
                ax -= static_cast<size_t>(b + pt(2));
                const int axi = static_cast<int>(ax);
                r.spots.push_back({axi, by, axi + b, by + b, 11, static_cast<int>(i)});
                paint_hit(fd, PaintPart::kRight, {axi, by, axi + b, by + b}, "button", sp->actions[i].icon);
                if (hot(11, static_cast<int>(i))) ui.rect(axi, by, b, b, c.hover, static_cast<float>(pt(3)));
                const int icon = ui_icon_named(sp->actions[i].icon);
                if (icon >= 0) ui.icon(static_cast<UiIcon>(icon), axi + (b - pt(14)) / 2, by + (b - pt(14)) / 2, pt(14), c.muted);
                else ui.text_mid(axi + b / 2, by, b, sp->actions[i].icon.empty() ? std::string("?") : sp->actions[i].icon, 11.5f, c.muted);
            }
        ui.rect(x0, y0 + hh - 1, width, 1, c.line);
    }
    const int lx = x0 + pt(10), lr = x0 + width - pt(10);
    int top = y0 + hh;
    // A row of small buttons under the header (Messages' levels; History's actions).
    auto chip = [&](int& x, int y, const std::string& label, bool on, int kind, int arg, PaintSite at = PaintSite::current()) {
        const int bw = ui.text_w(label, 11, on) + pt(14), bh = pt(20);
        r.spots.push_back({x, y, x + bw, y + bh, kind, arg});
        paint_hit(fd, PaintPart::kRight, {x, y, x + bw, y + bh}, "button", label, {}, at);
        if (on) ui.rect(x, y, bw, bh, c.accent, static_cast<float>(pt(3)));
        else ui.frame(x, y, bw, bh, c.line, hot(kind, arg) ? c.hover : c.chrome, static_cast<float>(pt(3)), std::max(1, pt(1)));
        ui.text_mid(x + bw / 2, y, bh, label, 11, on ? c.on_accent : c.text, on, at);
        x += bw + pt(5);
    };
    if (r.tool == kRightMessages) {
        int x = lx;
        const int y = top + pt(8);
        chip(x, y, "All", r.level == -1, 2, -1);
        chip(x, y, "Errors", r.level == kError, 2, kError);
        chip(x, y, "Warnings", r.level == kWarn, 2, kWarn);
        chip(x, y, "Info", r.level == kInfo, 2, kInfo);
        int cx = lr - ui.text_w("Clear", 11) - pt(14);
        chip(cx, y, "Clear", false, 5, 0);
        // (The message chosen: its kind muted, kept out of the boxes from now on: notify.muted.)
        if (script_ && r.sel >= 0 && static_cast<size_t>(r.sel) < script_->messages.size()) {
            int mx = cx - ui.text_w("Mute", 11) - pt(14) - pt(5);
            chip(mx, y, "Mute", false, 12, r.sel);
        }
        top = y + pt(20) + pt(8);
        ui.rect(x0, top, width, 1, c.line);
        // What is under way now (the status bar's progress opened out): a
        // row each, over everything said.
        if (const std::vector<std::string> doing = progress_items(); !doing.empty()) {
            const int rh = pt(20);
            ui.text(lx + pt(4), top + pt(4), rh, "Under way", 11, c.muted, true);
            int ry = top + pt(4) + rh;
            for (const std::string& what : doing) {
                ui.text(lx + pt(18), ry, rh, what, 11.5f, c.text, false, lr - lx - pt(18));
                ry += rh;
            }
            top = ry + pt(4);
            ui.rect(x0, top, width, 1, c.line);
        }
    }
    if (r.tool == kRightOutline) {
        // The filter: a button for each kind and each visibility, lit while
        // they are on show (two rows of them where the strip is narrow).
        const SymbolFilter& f = lsp().outline_filter();
        int x = lx, y = top + pt(8);
        auto one = [&](const char* label, bool lit, int kind, int bit, PaintSite at = PaintSite::current()) {
            if (x > lx && x + ui.text_w(label, 11, lit) + pt(14) > lr) x = lx, y += pt(20) + pt(5);
            chip(x, y, label, lit, kind, bit, at);
        };
        one("Types", f.groups & kGroupTypes, 14, kGroupTypes);
        one("Functions", f.groups & kGroupFunctions, 14, kGroupFunctions);
        one("Variables", f.groups & kGroupVariables, 14, kGroupVariables);
        one("Other", f.groups & kGroupOther, 14, kGroupOther);
        if (visibility_known(doc_language(d))) {
            x = lx, y += pt(20) + pt(5);
            one("Public", f.vis & kVisPublic, 15, kVisPublic);
            one("Protected", f.vis & kVisProtected, 15, kVisProtected);
            one("Private", f.vis & kVisPrivate, 15, kVisPrivate);
        }
        if (f.on()) one("Show everything", false, 16, 0);
        top = y + pt(20) + pt(8);
        ui.rect(x0, top, width, 1, c.line);
    }
    // The list, and (History, Messages) what the row chosen is, under it.
    const int detail_h = r.tool == kRightOutline || r.tool == kRightScript ? 0 : std::min((y1 - top) / 2, pt(260));
    r.list_y0 = top + pt(4);
    r.list_y1 = y1 - detail_h;
    r.row_h = pt(r.tool == kRightHistory ? 38 : 22);
    r.row_at.clear();
    ui.clip(x0 + pt(1), r.list_y0, x0 + width, r.list_y1);
    auto plot_alone = [&](int i) { return static_cast<size_t>(i) < sp->rows.size() && !sp->rows[static_cast<size_t>(i)].text_lines(); };
    auto row_box = [&](int i, int y, bool chosen, PaintSite at = PaintSite::current()) {
        const int rx = x0 + pt(4), rw = width - pt(8);
        const int tall = r.tall(i);
        const bool plot = sp && tall > r.row_h && plot_alone(i);
        r.spots.push_back({rx, y, rx + rw, y + tall, 0, i});
        paint_hit(fd, PaintPart::kRight, {rx, y, rx + rw, y + tall}, "row", {}, {}, at);
        if (chosen) {
            // (A plot is not laid on a chosen row's colour, which its lines would be hard to read on.)
            ui.rect(rx, y, rw, plot ? tall : r.row_h, plot ? c.hover : c.sel, static_cast<float>(pt(3)));
            ui.rect(rx, y + pt(3), pt(2), tall - pt(6), c.accent);
        } else if (hot(0, i)) {
            ui.rect(rx, y, rw, plot ? tall : r.row_h, c.hover, static_cast<float>(pt(3)));
        }
    };
    auto keep_in_view = [&](int i) {
        const int span = r.list_y1 - r.list_y0;
        const int ry = r.top_of(i);
        if (ry < r.scroll) r.scroll = ry;
        else if (ry + r.tall(i) > r.scroll + span) r.scroll = ry + r.tall(i) - span;
    };
    if (r.tool == kRightOutline) {
        right_filter();
        r.show();
        r.rows = static_cast<int>(r.vis.size());
        const int cur_row = r.cur >= 0 ? r.row_of(r.cur) : -1;  // (inside a folded one: that one lit)
        if (r.cur != r.cur_shown && cur_row >= 0) keep_in_view(cur_row);  // (the cursor's symbol kept in view as it moves)
        r.cur_shown = r.cur;
        if (r.syms.empty()) {
            ui.text(lx + pt(4), r.list_y0 + pt(6), pt(20), r.waiting ? "Asking for the symbols\xE2\x80\xA6" : texty(d) ? "No symbols in this file" : "No outline for this tab", 12, c.muted);
        } else if (r.vis.empty()) {
            ui.text(lx + pt(4), r.list_y0 + pt(6), pt(20), "The filter keeps no symbol of this file", 12, c.muted);
        }
        for (int row = 0; row < r.rows; ++row) {
            const int y = r.list_y0 + row * r.row_h - r.scroll;
            if (y + r.row_h < r.list_y0 || y > r.list_y1) continue;
            const int i = r.vis[static_cast<size_t>(row)];
            const LspSymbol& s = r.syms[static_cast<size_t>(i)];
            row_box(i, y, row == cur_row);
            // Nested by depth; one with children has a chevron that folds it.
            const int ix = lx + pt(14) + static_cast<int>(std::min<u32>(s.depth, 8)) * pt(14);
            if (r.parent(static_cast<size_t>(i))) {
                const bool shut = r.folded.contains(r.key_of(static_cast<size_t>(i)));
                const int cs = pt(12), cx = ix - pt(15), cy = y + (r.row_h - cs) / 2;
                r.spots.push_back({cx - pt(2), y, cx + cs + pt(2), y + r.row_h, 6, i});  // (before the row's: found first)
                std::rotate(r.spots.rbegin(), r.spots.rbegin() + 1, r.spots.rend());
                paint_hit(fd, PaintPart::kRightFirst, {cx - pt(2), y, cx + cs + pt(2), y + r.row_h}, "fold", s.name);
                ui.icon(shut ? UiIcon::kChevronRight : UiIcon::kChevronDown, cx, cy, cs, hot(6, i) ? c.text : c.muted);
            }
            const KindLook kl = kind_look(s.kind);
            const Rgb hue = tc.syntax_color(kl.capture);
            const float ink[4] = {hue.r, hue.g, hue.b, 1};
            float tile[4];
            for (int k = 0; k < 3; ++k) tile[k] = c.chrome[k] + (ink[k] - c.chrome[k]) * 0.2f;
            tile[3] = 1;
            const int ts = pt(16), ty = y + (r.row_h - ts) / 2;
            ui.rect(ix, ty, ts, ts, tile, static_cast<float>(pt(3)));
            ui.text_mid(ix + ts / 2, ty, ts, kl.letter, 10, ink, true);
            const int nx = ix + ts + pt(7);
            const bool holds = static_cast<size_t>(i) < r.kept.size() && r.kept[static_cast<size_t>(i)] == 1;  // (there for what is in it: quieter)
            const int nw = ui.text(nx, y, r.row_h, s.name, 12, holds ? c.muted : c.text, row == cur_row, lr - nx);
            if (!s.detail.empty() && nx + nw + pt(30) < lr)
                ui.text(nx + nw + pt(6), y, r.row_h, s.detail, 11, c.muted, false, lr - nx - nw - pt(6));
        }
    } else if (sp) {
        // A plugin's rows: each indented, an icon, its text (or its pieces),
        // what more there is at the right; the chosen one lit.
        // Under a row's text, or alone, its plot: so many lines of text more.
        r.rows = static_cast<int>(sp->rows.size());
        const int line_h = r.row_h;
        r.row_at.assign(1, 0);
        for (const ScriptUi::PanelRow& row : sp->rows) r.row_at.push_back(r.row_at.back() + static_cast<int>(row.lines()) * line_h);
        if (sp->rows.empty()) ui.text(lx + pt(4), r.list_y0 + pt(6), pt(20), sp->empty.empty() ? std::string("Nothing here") : sp->empty, 12, c.muted);
        if (!sp->rows.empty() && (sp->sel >= sp->rows.size() || sp->rows[sp->sel].heading)) {
            u32 k = std::min<u32>(sp->sel, static_cast<u32>(sp->rows.size()) - 1);
            while (k + 1 < sp->rows.size() && sp->rows[k].heading) ++k;
            sp->sel = k;
        }
        auto ink_of = [&](u32 ink) -> const float* {
            if (ink == kInkMuted) return c.muted;
            if (ink == kInkAccent) return c.accent;
            if (ink == kInkDiagnostic) return c.red;
            if (ink == kInkDiagnostic + 1) return c.amber;
            if (ink == kInkDiagnostic + 2) return c.blue;
            if (ink == kInkDiagnostic + 3) return c.purple;
            if (ink == kInkAdded) return c.green;
            if (ink == kInkChanged) return c.amber;
            return c.text;
        };
        if (static_cast<int>(sp->sel) != r.sel && r.focus) keep_in_view(static_cast<int>(sp->sel));
        r.sel = static_cast<int>(sp->sel);
        for (int i = 0; i < r.rows; ++i) {
            const int y = r.list_y0 + r.top_of(i) - r.scroll, tall = r.tall(i);
            if (y + tall < r.list_y0 || y > r.list_y1) continue;
            const ScriptUi::PanelRow& row = sp->rows[static_cast<size_t>(i)];
            if (!row.heading) row_box(i, y, i == static_cast<int>(sp->sel));
            if (row.plot_lines) {
                const int px = lx + pt(4) + static_cast<int>(std::min<u32>(row.indent, 8)) * pt(12), py = y + static_cast<int>(row.text_lines()) * line_h + pt(2);
                const int clip[4] = {x0 + pt(1), r.list_y0, x0 + width, r.list_y1};
                std::string said;
                if (!plugins().script_panel_plot(sp->id, static_cast<u32>(i), fd, px, py, lr - px, static_cast<int>(row.plot_lines) * line_h - pt(4), clip, &said))
                    ui.text(px, py, line_h, said, 11.5f, c.muted, false, lr - px);
                if (!row.text_lines()) continue;
            }
            int x = lx + pt(4) + static_cast<int>(std::min<u32>(row.indent, 8)) * pt(12);
            if (!row.icon.empty()) {
                const int icon = ui_icon_named(row.icon);
                const float* ii = ink_of(row.icon_ink ? row.icon_ink : row.ink);
                if (icon >= 0) ui.icon(static_cast<UiIcon>(icon), x, y + (r.row_h - pt(13)) / 2, pt(13), ii);
                else ui.text_mid(x + pt(7), y, r.row_h, row.icon, 11.5f, ii);
                x += pt(18);
            }
            const int dw = row.detail.empty() ? 0 : ui.text_w(row.detail, 11);
            const int room = lr - x - (dw ? dw + pt(10) : 0);
            if (!row.spans.empty()) {
                int tx = x;
                for (const auto& [text, in] : row.spans) {
                    if (tx >= x + room) break;
                    tx += ui.text(tx, y, r.row_h, text, 12, ink_of(in.first), (in.second & Font::kBold) != 0, x + room - tx);
                }
            } else {
                ui.text(x, y, r.row_h, row.text, row.heading ? 11 : 12, ink_of(row.ink), (row.style & Font::kBold) != 0 || row.heading, room);
            }
            if (dw && room > pt(40)) ui.text_end(lr, y, r.row_h, row.detail, 11, ink_of(row.detail_ink));
        }
    } else if (r.tool == kRightHistory) {
        const std::vector<PastText>& hist = history().docked();
        r.rows = static_cast<int>(hist.size());
        if (hist.empty())
            ui.text(lx + pt(4), r.list_y0 + pt(6), pt(20), d.ed.path.empty() ? (d.read_only ? "This tab is not a saved file" : "Nothing has been changed here yet") : "No local history of this file yet", 12, c.muted);
        const i64 now_s = static_cast<i64>(std::time(nullptr));
        int first = r.rows, last = 0;
        for (int i = 0; i < r.rows; ++i) {
            const int y = r.list_y0 + i * r.row_h - r.scroll;
            if (y + r.row_h < r.list_y0 || y > r.list_y1) continue;
            first = std::min(first, i), last = i + 1;
            const PastText& e = hist[static_cast<size_t>(i)];
            row_box(i, y, i == r.sel);
            const float* lamp = e.kind == PastText::kSaved ? c.green : e.kind == PastText::kTyped ? c.blue : e.kind == PastText::kDiscarded ? c.amber : c.faint;
            ui.rect(lx + pt(4), y + pt(9), pt(7), pt(7), lamp);
            const std::string clock = past_clock(e), change = past_change(e);
            const int cw = change.empty() ? 0 : ui.text_w(change, 11) + pt(8);
            ui.text(lx + pt(18), y + pt(2), pt(18), past_what(e), 12, c.text, i == r.sel, lr - lx - pt(18) - cw);
            if (cw) ui.text_end(lr, y + pt(2), pt(18), change, 11, c.muted);
            ui.text(lx + pt(18), y + pt(18), pt(16), clock.empty() ? "before the first step" : clock + " \xC2\xB7 " + ago_text(now_s - e.when_ms / 1000), 11, c.muted, false, lr - lx - pt(18));
        }
        history().docked_shown(static_cast<size_t>(std::min(first, last)), static_cast<size_t>(last));
    } else {
        // (Messages: the kept ones of the level chosen, the newest last.)
        const std::vector<int> shown = messages_shown(r.level);
        r.rows = static_cast<int>(shown.size());
        const int span = r.list_y1 - r.list_y0;
        if (r.follow) r.scroll = std::max(0, r.rows * r.row_h - span);
        if (shown.empty()) ui.text(lx + pt(4), r.list_y0 + pt(6), pt(20), "Nothing said yet", 12, c.muted);
        for (int k = 0; k < r.rows; ++k) {
            const int y = r.list_y0 + k * r.row_h - r.scroll;
            if (y + r.row_h < r.list_y0 || y > r.list_y1) continue;
            const size_t i = static_cast<size_t>(shown[static_cast<size_t>(k)]);
            const int lv = i < script_->message_levels.size() ? script_->message_levels[i] : kInfo;
            row_box(static_cast<int>(i), y, static_cast<int>(i) == r.sel);
            ui.rect(lx + pt(4), y + (r.row_h - pt(7)) / 2, pt(7), pt(7), lv == kError ? c.red : lv == kWarn ? c.amber : c.blue);
            const std::string& m = script_->messages[i];
            const std::string first = m.substr(0, m.find('\n'));
            const std::string when = i < script_->message_times.size() ? clock_of(script_->message_times[i]) : std::string();
            const int ww = when.empty() ? 0 : ui.text_w(when, 10.5f);
            ui.text(lx + pt(18), y, r.row_h, first, 11.5f, lv == kError ? c.red : c.text, false, lr - lx - pt(18) - ww - pt(8));
            if (ww) ui.text_end(lr, y, r.row_h, when, 10.5f, c.faint);
        }
    }
    ui.unclip();
    if (!detail_h) return;
    // The row chosen, whole: a version's diff against now, a message's lines.
    const int dy = y1 - detail_h;
    ui.rect(x0, dy, width, 1, c.line);
    ui.clip(x0 + pt(1), dy + 1, x0 + width, y1);
    int y = dy + pt(8);
    if (r.tool == kRightHistory && r.sel >= 0 && static_cast<size_t>(r.sel) < history().docked().size()) {
        int x = lx;
        chip(x, y, "Compare", true, 3, r.sel);
        chip(x, y, "Restore", false, 4, r.sel);
        y += pt(28);
        if (r.pv_for != r.sel) {
            r.pv_for = r.sel;
            std::string was;
            r.pv_text.clear(), r.pv_off.clear(), r.pv_style.clear();
            i64 first = 0;
            if (!history().past_read(d, history().docked()[static_cast<size_t>(r.sel)], &was)) r.pv_text = "(this text cannot be read, or is not kept any more)", r.pv_off = {0}, r.pv_style = {4};
            else diff_text(was, d.ed.buf.text(0, d.ed.buf.size()), &r.pv_text, &r.pv_off, &r.pv_style, &first);
        }
        const int lh = pt(16);
        size_t at = 0, span = 0;
        while (at < r.pv_text.size() && y + lh <= y1) {
            const size_t nl = std::min(r.pv_text.find('\n', at), r.pv_text.size());
            while (span + 1 < r.pv_off.size() && r.pv_off[span + 1] <= at) ++span;
            const u8 st = span < r.pv_style.size() ? r.pv_style[span] : 0;
            const float* ink = st == 1 ? c.green : st == 2 ? c.red : st == 3 ? c.purple : c.muted;
            if (st == 1 || st == 2) {
                float wash[4];
                for (int k = 0; k < 3; ++k) wash[k] = c.chrome[k] + (ink[k] - c.chrome[k]) * 0.12f;
                wash[3] = 1;
                ui.rect(x0 + pt(1), y, width - pt(1), lh, wash);
            }
            ui.text(lx, y, lh, r.pv_text.substr(at, nl - at), 10.5f, ink, false, lr - lx);
            y += lh;
            at = nl + 1;
        }
    } else if (r.tool == kRightMessages && script_ && r.sel >= 0 && static_cast<size_t>(r.sel) < script_->messages.size()) {
        const int lh = pt(17);
        // (An offer its box made and that went untaken: its button, here still.)
        if (const std::string offer = toast_offer(script_->messages[static_cast<size_t>(r.sel)]); !offer.empty()) {
            int x = lx;
            chip(x, y, offer, true, 13, r.sel);
            y += pt(28);
        }
        for (const std::string& l : split_lines(script_->messages[static_cast<size_t>(r.sel)])) {
            if (y + lh > y1) break;
            ui.text(lx, y, lh, l, 11.5f, c.text, false, lr - lx);
            y += lh;
        }
    } else {
        ui.text(lx, y, pt(18), r.tool == kRightHistory ? "Choose a version to see what it changes" : "Choose a message to read it whole", 11.5f, c.faint);
    }
    ui.unclip();
}

// ---------------------------------------------------------------- the mouse and the keys

bool App::right_in(int px, int py) const {
    if (!right_ || !right_->tool || lab_inspector_on()) return false;
    const int iw = const_cast<App*>(this)->inspector_px();
    return iw && px >= px_w_ - rstrip_px() - iw && px < px_w_ - rstrip_px() && py >= toolbar_px() && py < px_h_ - status_px();
}

bool App::right_hover(int px, int py) {
    if (!right_ || !right_->tool) return false;
    RightUi& r = *right_;
    int hit = -1;
    if (right_in(px, py))
        for (size_t i = 0; i < r.spots.size(); ++i) {
            const RightUi::Spot& s = r.spots[i];
            if (px >= s.x0 && px < s.x1 && py >= s.y0 && py < s.y1) hit = static_cast<int>(i);
        }
    if (hit == r.hover) return false;
    r.hover = hit;
    dirty_ = true;
    return true;
}

// What the filter does with each of the outline's symbols, made again when
// either changes.
void App::right_filter() {
    RightUi& r = *right_;
    const SymbolFilter& f = lsp().outline_filter();
    if (r.kept_made && r.kept_for == f) return;
    r.kept = f.on() ? symbols_kept(f, r.syms, f.vis != kVisAll && pane_->doc->id == r.doc ? lsp().visibility_of(*pane_->doc, r.syms) : std::vector<u8>()) : std::vector<u8>();
    r.kept_for = f;
    r.kept_made = true;
}

// An outline's symbol folded (how 1), opened (0) or the other (-1).
void App::right_fold(int i, int how) {
    RightUi& r = *right_;
    if (i < 0 || static_cast<size_t>(i) >= r.syms.size() || !r.parent(static_cast<size_t>(i))) return;
    const std::string k = r.key_of(static_cast<size_t>(i));
    const bool shut = how < 0 ? !r.folded.contains(k) : how > 0;
    if (shut) r.folded.insert(k);
    else r.folded.erase(k);
    r.show();
    dirty_ = true;
}

void App::right_fold_named(std::string_view name) {
    if (!right_ || right_->tool != kRightOutline) return;
    for (size_t i = 0; i < right_->syms.size(); ++i)
        if (right_->syms[i].name == name) return right_fold(static_cast<int>(i), -1);
}

// Going to an outline's symbol: the cursor there, the view on it.
void App::right_go(int i) {
    RightUi& r = *right_;
    if (i < 0 || static_cast<size_t>(i) >= r.syms.size() || r.syms[static_cast<size_t>(i)].offset == ~0ull) return;
    lsp().remember_place();
    Editor& ed = pane_->doc->ed;
    ed.move_to(std::min(r.syms[static_cast<size_t>(i)].offset, ed.buf.size()), false);
    scroll_to_cursor();
    r.cur = i;
    dirty_ = true;
}

void App::right_act(int kind, int arg, int clicks) {
    RightUi& r = *right_;
    switch (kind) {
        case 0:
            if (r.tool == kRightScript) {
                plugins().script_panel_pick(right_script_id_, static_cast<u32>(arg), clicks >= 2 ? 1 : 0);
                break;
            }
            if (r.tool == kRightOutline) right_go(arg);
            else r.sel = arg, r.follow = r.tool == kRightMessages && arg + 1 == static_cast<int>(script_ ? script_->messages.size() : 0);
            if (r.tool == kRightHistory && arg >= 0 && static_cast<size_t>(arg) < history().docked().size()) r.hist_key = past_key(history().docked()[static_cast<size_t>(arg)]);
            if (r.tool == kRightHistory && clicks >= 2 && pane_->doc->id == r.hist_doc) history().compare(pane_->doc->id, history().docked(), arg);
            break;
        case 1: right_close(); break;
        case 2: r.level = arg, r.sel = -1, r.follow = true; break;
        case 3:  // (the list is the last frame's: of the file in front then)
            if (pane_->doc->id == r.hist_doc) history().compare(pane_->doc->id, history().docked(), arg);
            break;
        case 4:
            if (pane_->doc->id == r.hist_doc) history().restore(pane_->doc->id, history().docked(), arg);
            break;
        case 6: right_fold(arg, -1); break;
        case 14:
        case 15:
        case 16: {  // (the Outline's filter: a kind, a visibility, everything)
            SymbolFilter f = lsp().outline_filter();
            if (kind == 14) f.groups ^= static_cast<u8>(arg);
            else if (kind == 15) f.vis ^= static_cast<u8>(arg);
            else f = {};
            lsp().outline_filter_set(f);
            break;
        }
        case 10: plugins().script_panel_pick(right_script_id_, static_cast<u32>(arg), clicks >= 2 ? 1 : 0); break;
        case 11: plugins().script_panel_act(right_script_id_, arg); break;
        case 12:
            if (script_ && arg >= 0 && static_cast<size_t>(arg) < script_->messages.size()) notify_mute(notify_kind(script_->messages[static_cast<size_t>(arg)]), true);
            break;
        case 13:  // (a message's offer, kept: done)
            if (script_ && arg >= 0 && static_cast<size_t>(arg) < script_->messages.size()) toast_offer_take(script_->messages[static_cast<size_t>(arg)]);
            break;
        case 5:
            if (script_) script_->messages.clear(), script_->message_levels.clear(), script_->message_times.clear();
            r.sel = -1, r.seen = 0;
            break;
        default: break;
    }
    dirty_ = true;
}

bool App::right_mouse_down(int px, int py, int clicks) {
    if (!right_ || !right_->tool) return false;
    RightUi& r = *right_;
    if (!right_in(px, py)) {
        if (r.focus) r.focus = false, dirty_ = true;  // (a click elsewhere takes the keyboard back)
        return false;
    }
    r.focus = true;
    panel_focus(false);
    for (const RightUi::Spot& s : r.spots)
        if (px >= s.x0 && px < s.x1 && py >= s.y0 && py < s.y1) {
            right_act(s.kind, s.arg, clicks);
            break;
        }
    dirty_ = true;
    return true;
}

bool App::right_wheel(const SDL_MouseWheelEvent& w) {
    if (!right_ || !right_->tool) return false;
    const int px = static_cast<int>(mouse_x_ * density_), py = static_cast<int>(mouse_y_ * density_);
    if (!right_in(px, py)) return false;
    RightUi& r = *right_;
    const int span = r.list_y1 - r.list_y0;
    r.scroll = std::clamp(r.scroll - static_cast<int>(w.y * static_cast<float>(r.row_h) * 2), 0, std::max(0, r.top_of(r.rows) - span));
    r.follow = r.scroll >= r.top_of(r.rows) - span;
    dirty_ = true;
    return true;
}

// With the keyboard: j k (or the arrows) move, Return goes (or opens), r puts
// back History's chosen text, Esc gives it back.
bool App::right_key(const SDL_KeyboardEvent& k) {
    if (!right_ || !right_->tool || !right_->focus) return false;
    RightUi& r = *right_;
    if (r.tool == kRightScript) {  // a plugin's: its keys, j and k as Down and Up, Esc gives the keyboard back
        if (k.key == SDLK_ESCAPE && !(k.mod & (SDL_KMOD_GUI | SDL_KMOD_CTRL | SDL_KMOD_ALT))) {
            r.focus = false;
            dirty_ = true;
            return true;
        }
        SDL_KeyboardEvent to = k;
        if (!(k.mod & (SDL_KMOD_GUI | SDL_KMOD_CTRL | SDL_KMOD_ALT)) && (k.key == SDLK_J || k.key == SDLK_K)) to.key = k.key == SDLK_J ? SDLK_DOWN : SDLK_UP, to.mod = 0;
        const bool used = plugins().script_panel_key(right_script_id_, to);
        dirty_ = true;
        return used || !(k.mod & (SDL_KMOD_GUI | SDL_KMOD_CTRL));
    }
    if (k.mod & (SDL_KMOD_GUI | SDL_KMOD_CTRL | SDL_KMOD_ALT)) return false;
    if (r.tool == kRightOutline) {
        // Up and down the rows on show; h (Left) folds the symbol (or goes
        // to the one it is in), l (Right) opens it; f chooses the filter.
        right_filter();
        r.show();
        const int n = static_cast<int>(r.vis.size());
        const int row = r.cur >= 0 ? r.row_before(r.cur) : -1;
        const int lit = r.cur >= 0 ? r.row_of(r.cur) : -1;
        const int sym = lit >= 0 ? r.vis[static_cast<size_t>(lit)] : -1;
        switch (k.key) {
            case SDLK_J:
            case SDLK_DOWN:
                if (n) right_go(r.vis[static_cast<size_t>(std::min(n - 1, row + 1))]);
                break;
            case SDLK_K:
            case SDLK_UP:
                if (n) right_go(r.vis[static_cast<size_t>(std::max(0, row - 1))]);
                break;
            case SDLK_H:
            case SDLK_LEFT:
                if (sym >= 0 && r.parent(static_cast<size_t>(sym)) && !r.folded.contains(r.key_of(static_cast<size_t>(sym)))) {
                    right_fold(sym, 1);
                } else if (sym >= 0) {
                    for (int j = sym; j-- > 0;)
                        if (r.syms[static_cast<size_t>(j)].depth < r.syms[static_cast<size_t>(sym)].depth) {
                            right_go(j);
                            break;
                        }
                }
                break;
            case SDLK_L:
            case SDLK_RIGHT: right_fold(sym, 0); break;
            case SDLK_F: lsp().outline_filter_choose(); break;
            case SDLK_RETURN:
            case SDLK_KP_ENTER: right_go(sym), r.focus = false; break;
            case SDLK_ESCAPE: r.focus = false; break;
            default: break;
        }
        r.cur_shown = -2;
        dirty_ = true;
        return true;
    }
    // (Messages: of those the level chosen shows, `row` in them; `at` the message's own number.)
    const std::vector<int> shown = r.tool == kRightMessages ? messages_shown(r.level) : std::vector<int>();
    const int n = r.tool == kRightMessages ? static_cast<int>(shown.size()) : static_cast<int>(history().docked().size());
    int& at = r.sel;
    int row = at;
    if (r.tool == kRightMessages) {
        const auto it = std::ranges::find(shown, at);
        row = it == shown.end() ? -1 : static_cast<int>(it - shown.begin());
        if (row < 0) at = -1;  // (none that is on show is chosen)
    }
    auto go = [&](int to) {
        if (!n) return;
        row = std::clamp(to, 0, n - 1);
        at = r.tool == kRightMessages ? shown[static_cast<size_t>(row)] : row;
        if (r.tool == kRightHistory) r.hist_key = past_key(history().docked()[static_cast<size_t>(row)]);
    };
    switch (k.key) {
        case SDLK_J:
        case SDLK_DOWN: go(row + 1); break;
        case SDLK_K:
        case SDLK_UP: go(row - 1); break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (r.tool == kRightHistory && pane_->doc->id == r.hist_doc) history().compare(pane_->doc->id, history().docked(), at);
            else if (r.tool == kRightMessages && script_ && at >= 0 && static_cast<size_t>(at) < script_->messages.size()) toast_offer_take(script_->messages[static_cast<size_t>(at)]);
            break;
        case SDLK_R:  // (History: the chosen text put back, as Restore does)
            if (r.tool == kRightHistory && pane_->doc->id == r.hist_doc) right_act(4, at, 1);
            break;
        case SDLK_M:  // (Messages: the chosen one's kind muted)
            if (r.tool == kRightMessages && script_ && at >= 0 && static_cast<size_t>(at) < script_->messages.size()) notify_mute(notify_kind(script_->messages[static_cast<size_t>(at)]), true);
            break;
        case SDLK_ESCAPE: r.focus = false; break;
        default: break;
    }
    if (row >= 0) {
        const int span = r.list_y1 - r.list_y0;
        if (row * r.row_h < r.scroll) r.scroll = row * r.row_h;
        else if ((row + 1) * r.row_h > r.scroll + span) r.scroll = (row + 1) * r.row_h - span;
        r.follow = false;
    }
    dirty_ = true;
    return true;
}

// The kept messages of a level (-1: every one), by their numbers.
std::vector<int> App::messages_shown(int level) const {
    std::vector<int> out;
    for (size_t i = 0; script_ && i < script_->messages.size(); ++i)
        if (level < 0 || (i < script_->message_levels.size() ? script_->message_levels[i] : kInfo) == level) out.push_back(static_cast<int>(i));
    return out;
}

bool App::right_text(std::string_view text) {
    if (!right_ || !right_->tool || !right_->focus) return false;
    if (right_->tool == kRightScript && text != "j" && text != "k") plugins().script_panel_text(right_script_id_, text);
    return true;
}

std::string App::right_dump() {
    if (!right_ || !right_->tool) return "right: none";
    const RightUi& r = *right_;
    if (r.tool == kRightScript) return "right: " + plugins().script_panel_dump(right_script_id_);
    std::string out = std::string("right: ") + (r.tool == kRightOutline ? "outline" : r.tool == kRightHistory ? "history" : "messages");
    if (r.tool == kRightOutline) {
        out += " (" + r.from + ")";
        RightUi& m = *right_;
        right_filter();
        m.show();
        if (lsp().outline_filter().on()) out += " [" + filter_words(lsp().outline_filter()) + "]";
        const int cur_row = r.cur >= 0 ? r.row_of(r.cur) : -1;
        for (size_t row = 0; row < r.vis.size(); ++row) {
            const size_t i = static_cast<size_t>(r.vis[row]);
            out += std::string("\n") + (static_cast<int>(row) == cur_row ? "> " : "  ") + std::string(2 * r.syms[i].depth, ' ') + (i < r.kept.size() && r.kept[i] == 1 ? "(" + r.syms[i].name + ")" : r.syms[i].name);
            if (r.parent(i) && r.folded.contains(r.key_of(i))) out += " +";
        }
    } else if (r.tool == kRightHistory) {
        // (Each row: what it is, its lines gone in and out since; the chosen one's diff after them.)
        const std::vector<PastText>& hist = history().docked();
        out += " " + std::to_string(hist.size());
        for (size_t i = 0; i < hist.size(); ++i) out += std::string("\n") + (static_cast<int>(i) == r.sel ? "> " : "  ") + past_what(hist[i]) + " | " + past_clock(hist[i]) + " | " + (hist[i].counted ? past_change(hist[i]) : "not counted");
        if (r.sel >= 0 && r.pv_for == r.sel) {
            std::string diff = r.pv_text;
            for (size_t at = 0; (at = diff.find('\n', at)) != std::string::npos; at += 3) diff.replace(at, 1, " / ");
            out += "\n= " + diff;
        }
    } else {
        out += " " + std::to_string(script_ ? script_->messages.size() : 0);
        if (r.level >= 0) out += " (" + std::to_string(messages_shown(r.level).size()) + " shown)";
        if (script_ && r.sel >= 0 && static_cast<size_t>(r.sel) < script_->messages.size()) out += " | >" + script_->messages[static_cast<size_t>(r.sel)];
    }
    return out;
}

}  // namespace blit

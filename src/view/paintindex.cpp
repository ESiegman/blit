#include "paintindex.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <utility>

#include "fnv.hpp"
#include "grid.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

u64 mix(u64 h, const auto& v) { return fnv1a_value(v, h); }
u64 mix_from(u64 h, const std::source_location& at) { return mix(fnv1a(at.file_name(), h), at.line()); }

bool blank(const PaintCell& c) {
    const u32 slot = c.cell & 0xFFFF;
    return slot == 0 || (c.shows & 0x1FFFFF) == ' ';
}

// Of the parts whose clicks look through their regions from the first on;
// the others take the last laid out, which is drawn on top.
bool first_wins(PaintPart p) {
    return p == PaintPart::kInspector || p == PaintPart::kRight || p == PaintPart::kSerialDock || p == PaintPart::kPanelCards;
}

std::string rect_text(const PaintRect& r) {
    char b[80];
    if (r.empty()) return "nothing";
    std::snprintf(b, sizeof b, "%d,%d %dx%d", r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0);
    return b;
}

std::string ink_text(const float c[4]) {
    char b[24];
    auto byte = [](float v) { return static_cast<unsigned>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); };
    if (c[3] < 1) std::snprintf(b, sizeof b, "#%02x%02x%02x%02x", byte(c[0]), byte(c[1]), byte(c[2]), byte(c[3]));
    else std::snprintf(b, sizeof b, "#%02x%02x%02x", byte(c[0]), byte(c[1]), byte(c[2]));
    return b;
}

std::string short_text(std::string_view s) {
    constexpr size_t kMost = 48;
    if (s.size() <= kMost) return std::string(s);
    size_t n = kMost;
    while (n > 0 && is_cont(static_cast<u8>(s[n]))) --n;
    return std::string(s.substr(0, n)) + "\xE2\x80\xA6";
}

}  // namespace

PaintRect PaintRect::cut(const PaintRect& r) const {
    const PaintRect out{std::max(x0, r.x0), std::max(y0, r.y0), std::min(x1, r.x1), std::min(y1, r.y1)};
    return out.empty() ? PaintRect{} : out;
}

const char* paint_kind_name(PaintKind k) {
    switch (k) {
    case PaintKind::kView: return "text view";
    case PaintKind::kBox: return "box";
    case PaintKind::kWords: return "words";
    case PaintKind::kLabel: return "label";
    case PaintKind::kIcon: return "icon";
    case PaintKind::kFill: return "fill";
    case PaintKind::kPicture: return "picture";
    }
    return "";
}

const char* paint_part_name(PaintPart p) {
    switch (p) {
    case PaintPart::kMenu: return "context menu";
    case PaintPart::kPicker: return "colour picker";
    case PaintPart::kLeader: return "command menu";
    case PaintPart::kFinder: return "find box";
    case PaintPart::kToasts: return "messages";
    case PaintPart::kStatus: return "status bar";
    case PaintPart::kChooser: return "chooser";
    case PaintPart::kInspector: return "Inspector";
    case PaintPart::kRightFirst:
    case PaintPart::kRight: return "right strip";
    case PaintPart::kSerialDock: return "serial picker";
    case PaintPart::kFrame: return "window frame";
    case PaintPart::kPanelCards: return "panel card";
    case PaintPart::kPanel: return "side panel";
    case PaintPart::kDrawer: return "drawer";
    case PaintPart::kStart: return "start screen";
    case PaintPart::kRunButton: return "run button";
    case PaintPart::kContent: return "tab";
    case PaintPart::kDivider: return "divider";
    case PaintPart::kTabBar: return "tab bar";
    case PaintPart::kCrumbs: return "breadcrumbs";
    case PaintPart::kSticky: return "pinned lines";
    case PaintPart::kMinimap: return "minimap";
    case PaintPart::kScrollBar: return "scroll bar";
    case PaintPart::kText: return "text";
    }
    return "";
}

const char* hit_state_name(HitState s) {
    switch (s) {
    case HitState::kSeen: return "seen";
    case HitState::kUndrawn: return "nothing drawn there";
    case HitState::kCovered: return "covered";
    case HitState::kCutOff: return "outside the window";
    case HitState::kArea: return "area";
    }
    return "";
}

// ---------------------------------------------------------------- made

void PaintIndex::begin(int w, int h) {
    w_ = w, h_ = h;
    own_popups_ = own_pictures_ = ~0u;
    ops_.clear();
    draws_.clear();
    hits_.clear();
    cells_.clear();
    labels_.clear();
    was_.clear();
    keys_.clear();
    signature_ = 0;
    any_changed_ = false;
}

void PaintIndex::label(u32 picture, PaintLabel l) { labels_.insert_or_assign(picture, std::move(l)); }

const PaintLabel* PaintIndex::label_of(u32 picture) const {
    const auto it = labels_.find(picture);
    return it == labels_.end() ? nullptr : &it->second;
}

void PaintIndex::hit(PaintHit h) {
    if (h.bounds.empty()) return;
    h.shown = (h.shown.empty() ? h.bounds : h.bounds.cut(h.shown)).cut({0, 0, w_, h_});
    hits_.push_back(std::move(h));
}

int PaintIndex::add(PaintOp op) {
    op.shown = op.bounds.cut(op.clip).cut({0, 0, w_, h_});
    u64 c = fnv1a(op.text, kFnvStart);
    c = mix(c, op.ink);
    c = mix(c, op.opacity);
    op.content = mix(c, op.picture);
    ops_.push_back(std::move(op));
    return static_cast<int>(ops_.size()) - 1;
}

// The box's words: a run goes on through single blanks while the ink, the
// weight and the line that wrote it are the same.
void PaintIndex::kept_cells(int at, const std::source_location* sites, const float* inks) {
    const PaintOp box = ops_[static_cast<size_t>(at)];  // (a copy: its words are added to the same list)
    if (const size_t n = static_cast<size_t>(box.cols) * box.rows; n) {
        u64 c = box.content;
        for (size_t i = 0; i < n; ++i) c = mix(c, cells_[box.first_cell + i].cell);
        ops_[static_cast<size_t>(at)].content = c;
    }
    if (box.kind != PaintKind::kBox) return;
    auto from = [&](size_t i) { return sites && sites[i].line() ? sites[i] : box.at; };
    for (u32 r = 0; r < box.rows; ++r) {
        const size_t row = static_cast<size_t>(r) * box.cols;
        const PaintCell* const line = cells_.data() + box.first_cell + row;
        for (u32 c = 0; c < box.cols;) {
            if (blank(line[c])) {
                ++c;
                continue;
            }
            const u32 ink = (line[c].cell >> kCellInkShift) & 31, style = (line[c].shows >> 21) & 15;
            const std::source_location src = from(row + c);
            u32 last = c, k = c;
            std::string text;
            for (; k < box.cols; ++k) {
                const u32 shows = line[k].shows;
                if (blank(line[k])) {
                    if (k + 1 >= box.cols || blank(line[k + 1])) break;
                    continue;
                }
                const std::source_location at_k = from(row + k);
                if (((line[k].cell >> kCellInkShift) & 31) != ink || at_k.line() != src.line() || std::strcmp(at_k.file_name(), src.file_name()) != 0) break;
                const bool right = (shows & (1u << 28)) != 0;  // (Font::kRightHalf)
                if (!right && shows && ((shows >> 21) & 15) != style) break;
                if (k > last + 1) text += ' ';
                if (!right) append_utf8(&text, shows & 0x1FFFFF ? shows & 0x1FFFFF : 0xFFFD);
                last = k;
            }
            PaintOp w;
            w.kind = PaintKind::kWords;
            w.at = src;
            w.parent = at;
            w.layer = box.layer;
            w.bounds = {box.grid_x + static_cast<int>(c) * box.cell_w, box.grid_y + static_cast<int>(r) * box.cell_h, box.grid_x + static_cast<int>(last + 1) * box.cell_w,
                        box.grid_y + static_cast<int>(r + 1) * box.cell_h};
            w.clip = box.clip.cut(box.bounds);
            w.text = std::move(text);
            w.font = box.font, w.font_px = box.font_px, w.code = true;
            w.bold = (style & 2) != 0;  // (Font::kBold)
            w.opacity = box.opacity;
            w.ink_slot = static_cast<int>(ink);
            if (inks) std::memcpy(w.ink, inks + static_cast<size_t>(ink) * 4, sizeof w.ink);
            add(std::move(w));
            c = last + 1;
        }
    }
}

void PaintIndex::drawn(int op, const char* pipe, const PaintRect& cut) {
    if (op < 0 || static_cast<size_t>(op) >= ops_.size()) return;
    PaintOp& o = ops_[static_cast<size_t>(op)];
    if (!o.draws++) o.first_draw = static_cast<u32>(draws_.size()), o.pipe = pipe;
    draws_.push_back({pipe, cut, op});
}

u64 PaintIndex::key(const PaintOp& op) const { return mix(mix(mix_from(kFnvStart, op.at), op.kind), op.bounds); }

void PaintIndex::end(const PaintIndex* before) {
    for (PaintOp& o : ops_)
        if (o.parent >= 0) {
            const PaintOp& box = ops_[static_cast<size_t>(o.parent)];
            o.first_draw = box.first_draw, o.draws = box.draws, o.pipe = box.pipe;
        }
    const bool first = !before || before->ops_.empty() || before->w_ != w_ || before->h_ != h_;
    keys_.reserve(ops_.size());
    u64 sig = mix(mix(kFnvStart, w_), h_);
    for (PaintOp& o : ops_) {
        // (Two alike from one line in one place: told apart by which they are.)
        u64 k = key(o);
        while (was_.contains(k)) k = k * 1000003 + 1;
        Was now{o.content, 0};
        if (!first) {
            const auto it = before->was_.find(k);
            o.changed = it == before->was_.end() || it->second.content != o.content;
            now.changes = (it == before->was_.end() ? 0 : it->second.changes) + (o.changed ? 1 : 0);
        }
        any_changed_ = any_changed_ || o.changed;
        was_.emplace(k, now);
        keys_.push_back(k);
        sig = mix(mix(sig, k), o.content);
    }
    if (!first && before->ops_.size() != ops_.size()) any_changed_ = true;
    for (const PaintHit& h : hits_) sig = mix(fnv1a(h.detail, mix_from(sig, h.at)), h.bounds);
    signature_ = sig;
}

// ---------------------------------------------------------------- asked

bool PaintIndex::above(int a, int b) const {
    const PaintOp &p = ops_[static_cast<size_t>(a)], &q = ops_[static_cast<size_t>(b)];
    if (p.first_draw != q.first_draw) return p.first_draw > q.first_draw;
    return a > b;  // (a box's words come after it)
}

std::vector<int> PaintIndex::stack(int x, int y) const {
    std::vector<int> out;
    for (size_t i = 0; i < ops_.size(); ++i)
        if (ops_[i].draws && ops_[i].opacity > 0 && ops_[i].shown.has(x, y)) out.push_back(static_cast<int>(i));
    std::ranges::sort(out, [this](int a, int b) { return above(a, b); });
    return out;
}

int PaintIndex::visible(int x, int y) const {
    int best = -1;
    for (size_t i = 0; i < ops_.size(); ++i)
        if (ops_[i].draws && ops_[i].opacity > 0 && ops_[i].shown.has(x, y) && (best < 0 || above(static_cast<int>(i), best))) best = static_cast<int>(i);
    return best;
}

int PaintIndex::click(int x, int y) const {
    int best = -1;
    for (size_t i = 0; i < hits_.size(); ++i) {
        const PaintHit& h = hits_[i];
        if (!h.shown.has(x, y)) continue;
        if (best >= 0) {
            const PaintHit& b = hits_[static_cast<size_t>(best)];
            if (h.part > b.part) continue;
            if (h.part == b.part) {  // (a control before the ground it is on)
                if (h.area != b.area ? h.area : first_wins(h.part)) continue;
            }
        }
        best = static_cast<int>(i);
    }
    return best;
}

int PaintIndex::container(int op) const {
    const PaintOp& o = ops_[static_cast<size_t>(op)];
    if (o.parent >= 0) return o.parent;
    int best = -1;
    i64 room = 0;
    for (size_t i = 0; i < ops_.size(); ++i) {
        const PaintOp& p = ops_[i];
        const int n = static_cast<int>(i);
        if (n == op || !p.draws || p.kind == PaintKind::kWords || p.kind == PaintKind::kLabel || p.kind == PaintKind::kIcon || !p.bounds.holds(o.bounds) || p.bounds == o.bounds || !above(op, n)) continue;
        const i64 size = static_cast<i64>(p.bounds.x1 - p.bounds.x0) * (p.bounds.y1 - p.bounds.y0);
        if (best < 0 || size <= room) best = n, room = size;
    }
    return best;
}

const PaintCell* PaintIndex::cell_at(const PaintOp& op, int x, int y, u32* col, u32* row) const {
    if (!op.cell_w || !op.cell_h || x < op.grid_x || y < op.grid_y) return nullptr;
    const u32 c = static_cast<u32>((x - op.grid_x) / op.cell_w), r = static_cast<u32>((y - op.grid_y) / op.cell_h);
    if (c >= op.cols || r >= op.rows) return nullptr;
    if (col) *col = c;
    if (row) *row = r;
    return &cells_[op.first_cell + static_cast<size_t>(r) * op.cols + c];
}

HitState PaintIndex::state(const PaintHit& h) const {
    if (h.area) return HitState::kArea;
    if (h.shown.empty()) return HitState::kCutOff;
    bool any = false;
    const PaintRect near = h.bounds.grown(std::max(2, (h.bounds.y1 - h.bounds.y0) / 4));
    // (What lies on a box added after the region was told of is that box's, not the region's.)
    auto on_later = [&](int op, int x, int y) {
        return std::ranges::any_of(ops_, [&](const PaintOp& o) {
            return o.kind == PaintKind::kBox && o.layer >= h.layer && o.solid && o.draws && o.shown.has(x, y) && !near.holds(o.bounds) && above(op, static_cast<int>(&o - ops_.data()));
        });
    };
    // Whether a thing drawn there is on top at a pixel, and at any of a few pixels of a part of it.
    auto seen = [&](int op, int x, int y) {
        if (on_later(op, x, y)) return false;
        any = true;
        for (size_t i = 0; i < ops_.size(); ++i)
            if (ops_[i].solid && ops_[i].draws && ops_[i].parent != op && ops_[i].shown.has(x, y) && above(static_cast<int>(i), op) && !near.holds(ops_[i].bounds)) return false;
        return true;
    };
    auto some = [&](int op, const PaintRect& r) {
        const int w = r.x1 - r.x0, t = r.y1 - r.y0;
        for (const int y : {r.y0 + t / 2, r.y0 + t / 8, r.y1 - 1 - t / 8})
            for (const int x : {r.x0 + w / 2, r.x0 + w / 8, r.x1 - 1 - w / 8})
                if (seen(op, x, y)) return true;
        return false;
    };
    for (size_t i = 0; i < ops_.size(); ++i) {
        const PaintOp& o = ops_[i];
        if (!o.draws || o.opacity <= 0) continue;
        const PaintRect both = o.shown.cut(h.shown);
        if (both.empty()) continue;
        switch (o.kind) {
        case PaintKind::kView:  // (a character in it)
            for (int y = both.y0 + o.cell_h / 2; y < both.y1 + o.cell_h / 2; y += std::max(1, o.cell_h))
                for (int x = both.x0; x < both.x1; x += std::max(1, o.cell_w))
                    if (const PaintCell* c = cell_at(o, x, std::min(y, both.y1 - 1)); c && !blank(*c) && seen(static_cast<int>(i), x, std::min(y, both.y1 - 1))) return HitState::kSeen;
            break;
        case PaintKind::kBox:
        case PaintKind::kFill:
            if (near.holds(o.bounds) && some(static_cast<int>(i), both)) return HitState::kSeen;
            break;
        case PaintKind::kWords:
        case PaintKind::kLabel:
        case PaintKind::kIcon:
        case PaintKind::kPicture:
            if (some(static_cast<int>(i), both)) return HitState::kSeen;
            break;
        }
    }
    return any ? HitState::kCovered : HitState::kUndrawn;
}

std::vector<PaintGuide> PaintIndex::guides(int op, int near) const {
    std::vector<PaintGuide> out;
    const PaintOp& o = ops_[static_cast<size_t>(op)];
    const int in = container(op);
    const PaintRect room = in >= 0 ? ops_[static_cast<size_t>(in)].bounds : PaintRect{0, 0, w_, h_};
    // (Edge: 0 left, 1 right, 2 top, 3 bottom; by how far off.)
    std::map<std::pair<int, int>, PaintGuide> found;
    auto edge = [](const PaintRect& r, int e) { return e == 0 ? r.x0 : e == 1 ? r.x1 : e == 2 ? r.y0 : r.y1; };
    for (size_t i = 0; i < ops_.size(); ++i) {
        const PaintOp& s = ops_[i];
        if (static_cast<int>(i) == op || !s.draws || s.shown.empty() || !room.holds(s.bounds) || s.bounds == room || s.bounds.holds(o.bounds) || o.bounds.holds(s.bounds)) continue;
        for (int e = 0; e < 4; ++e) {
            const int at = edge(s.bounds, e), off = at - edge(o.bounds, e);
            if (std::abs(off) > near) continue;
            PaintGuide& g = found[{e, off}];
            const bool down = e < 2;
            const int a = down ? std::min(s.bounds.y0, o.bounds.y0) : std::min(s.bounds.x0, o.bounds.x0), b = down ? std::max(s.bounds.y1, o.bounds.y1) : std::max(s.bounds.x1, o.bounds.x1);
            if (!g.count) g.from = a, g.to = b;
            g.down = down, g.at = at, g.off = off, g.from = std::min(g.from, a), g.to = std::max(g.to, b);
            ++g.count;
        }
    }
    for (auto& [k, g] : found) out.push_back(g);
    return out;
}

u32 PaintIndex::overdraw(int x, int y) const {
    return static_cast<u32>(std::ranges::count_if(draws_, [&](const PaintDraw& d) { return d.cut.has(x, y); }));
}

std::vector<PaintTile> PaintIndex::overdraw_tiles(int tile) const {
    tile = std::max(tile, 1);
    const size_t cols = static_cast<size_t>((w_ + tile - 1) / tile), rows = static_cast<size_t>((h_ + tile - 1) / tile);
    // (Each tile by its middle pixel.)
    std::vector<u32> over(cols * rows, 0);
    auto first = [&](int v) { return static_cast<size_t>(std::max(0, (v - tile / 2 + tile - 1) / tile)); };
    for (const PaintDraw& d : draws_)
        for (size_t r = first(d.cut.y0); r < std::min(rows, first(d.cut.y1)); ++r)
            for (size_t c = first(d.cut.x0); c < std::min(cols, first(d.cut.x1)); ++c) ++over[r * cols + c];
    std::vector<PaintTile> out;
    std::vector<size_t> row_above, row_now;  // (runs of the row above, to go on down)
    for (size_t r = 0; r < rows; ++r) {
        row_now.clear();
        const int y0 = static_cast<int>(r) * tile, y1 = std::min(y0 + tile, h_);
        for (size_t c = 0; c < cols;) {
            size_t e = c + 1;
            while (e < cols && over[r * cols + e] == over[r * cols + c]) ++e;
            if (over[r * cols + c] >= 2) {
                const PaintRect at{static_cast<int>(c) * tile, y0, std::min(static_cast<int>(e) * tile, w_), y1};
                const auto up = std::ranges::find_if(row_above, [&](size_t i) { return out[i].at.x0 == at.x0 && out[i].at.x1 == at.x1 && out[i].count == over[r * cols + c]; });
                if (up != row_above.end()) {
                    out[*up].at.y1 = y1;
                    row_now.push_back(*up);
                } else {
                    row_now.push_back(out.size());
                    out.push_back({at, over[r * cols + c]});
                }
            }
            c = e;
        }
        row_above.swap(row_now);
    }
    return out;
}

u32 PaintIndex::changes(const PaintOp& op) const {
    const size_t i = static_cast<size_t>(&op - ops_.data());
    if (i >= keys_.size()) return 0;
    const auto it = was_.find(keys_[i]);
    return it == was_.end() ? 0 : it->second.changes;
}

size_t PaintIndex::bytes() const {
    return ops_.capacity() * sizeof(PaintOp) + draws_.capacity() * sizeof(PaintDraw) + hits_.capacity() * sizeof(PaintHit) + cells_.capacity() * sizeof(PaintCell) + labels_.size() * sizeof(PaintLabel) +
           was_.size() * (sizeof(u64) + sizeof(Was)) + keys_.capacity() * sizeof(u64);
}

// ---------------------------------------------------------------- said

std::string PaintIndex::say_op(int at, int x, int y, std::span<const PaintRole> roles) const {
    const PaintOp& o = ops_[static_cast<size_t>(at)];
    std::string out = std::string(paint_kind_name(o.kind)) + (o.text.empty() ? "" : " \"" + short_text(o.text) + "\"") + "  " + paint_from(o.at) + "\n";
    out += "  bounds " + rect_text(o.bounds) + ", shown " + (o.shown == o.bounds ? "whole" : rect_text(o.shown)) + "\n";
    if (const int in = container(at); in >= 0) {
        const PaintOp& p = ops_[static_cast<size_t>(in)];
        out += "  in a " + std::string(paint_kind_name(p.kind)) + " of " + paint_from(p.at) + "\n    " + std::to_string(o.bounds.x0 - p.bounds.x0) + " from its left, " + std::to_string(o.bounds.y0 - p.bounds.y0) +
               " top, " + std::to_string(p.bounds.x1 - o.bounds.x1) + " right, " + std::to_string(p.bounds.y1 - o.bounds.y1) + " bottom\n";
    }
    if (o.kind == PaintKind::kBox && (o.pad_x || o.pad_y)) out += "  padding " + std::to_string(o.pad_x) + " across, " + std::to_string(o.pad_y) + " down\n";
    // The font and what the pixel's cell shows.
    const PaintOp& grid = o.parent >= 0 ? ops_[static_cast<size_t>(o.parent)] : o;
    u32 col = 0, row = 0;
    if (const PaintCell* c = cell_at(grid, x, y, &col, &row)) {
        char b[96];
        const u32 cp = c->shows & 0x1FFFFF;
        std::string glyph;
        if (cp >= 0x21) append_utf8(&glyph, cp);
        std::snprintf(b, sizeof b, "  cell row %u, column %u: slot %u ", row, col, c->cell & 0xFFFF);
        out += b;
        if (blank(*c)) out += "(blank)";
        else if (!cp) out += "(a slice of a ligature, a mark or an icon)";
        else std::snprintf(b, sizeof b, " U+%04X", cp), out += "'" + glyph + "'" + b;
        const u32 ink = (c->cell >> kCellInkShift) & 31;
        out += ", ink " + std::to_string(ink) + " (" + paint_ink_name(ink) + ")";
        if (c->cell & kCellSelected) out += ", selected";
        out += "\n";
    }
    if (!o.font.empty()) {
        char b[48];
        std::snprintf(b, sizeof b, " %.4g px%s", static_cast<double>(o.font_px), o.bold ? " bold" : "");
        out += "  font " + o.font.substr(o.font.find_last_of('/') + 1) + b + "\n";
    }
    if (o.ink[3] > 0) {
        const std::string_view role = paint_role(roles, o.ink);
        out += "  colour " + ink_text(o.ink) + (role.empty() ? "" : " (" + std::string(role) + ")");
        if (o.opacity < 1) {
            char b[32];
            std::snprintf(b, sizeof b, ", opacity %.2f", static_cast<double>(o.opacity));
            out += b;
        }
        out += "\n";
    }
    out += "  pipeline " + std::string(o.pipe) + ", draw " + std::to_string(o.first_draw + 1) + (o.draws > 1 ? " to " + std::to_string(o.first_draw + o.draws) : "") + " of " + std::to_string(draws_.size()) + ", over " +
           std::to_string(o.layer) + (o.layer == 1 ? " box" : " boxes");
    if (const u32 n = changes(o)) out += ", changed " + std::to_string(n) + (n == 1 ? " time" : " times");
    return out + "\n";
}

std::string PaintIndex::say_hit(int at) const {
    const PaintHit& h = hits_[static_cast<size_t>(at)];
    std::string out = std::string(paint_part_name(h.part)) + ": " + h.name + (h.detail.empty() ? "" : " \"" + short_text(h.detail) + "\"") + "  " + paint_from(h.at) + "\n";
    out += "  bounds " + rect_text(h.bounds) + ", shown " + (h.shown == h.bounds ? "whole" : rect_text(h.shown));
    if (const HitState s = state(h); s != HitState::kSeen && s != HitState::kArea) out += std::string(", ") + hit_state_name(s);
    return out + "\n";
}

std::string PaintIndex::say(int x, int y, std::span<const PaintRole> roles, size_t depth) const {
    std::string out = "at " + std::to_string(x) + "," + std::to_string(y) + "\n";
    const std::vector<int> all = stack(x, y);
    out += "drawn: " + (all.empty() ? std::string("nothing\n") : say_op(all[std::min(depth, all.size() - 1)], x, y, roles));
    depth = all.empty() ? 0 : std::min(depth, all.size() - 1);
    const int hit = click(x, y);
    out += "click: " + (hit < 0 ? std::string("nothing\n") : say_hit(hit));
    for (size_t i = 0; i < all.size(); ++i) {
        if (i == depth) continue;
        const PaintOp& o = ops_[static_cast<size_t>(all[i])];
        out += (i < depth ? "over: " : "under: ") + std::string(paint_kind_name(o.kind)) + (o.text.empty() ? "" : " \"" + short_text(o.text) + "\"") + "  " + paint_from(o.at) + "\n";
    }
    out += "draws here: " + std::to_string(overdraw(x, y)) + "\n";
    return out;
}

void PaintLog::finish() {
    now_.end(frames_ ? &last_ : nullptr);
    std::swap(now_, last_);
    ++frames_;
    if (!last_.any_changed()) return;
    changed_.clear();
    for (const PaintOp& o : last_.ops())
        if (o.changed && !o.shown.empty() && o.draws) changed_.push_back({o.shown, last_.changes(o), o.at});
}

std::string_view paint_file(std::string_view path) {
    // (The last "/src/" or "/tests/": a clone may itself be in a folder of that name.)
    for (const std::string_view dir : {"/src/", "/tests/"})
        if (const size_t at = path.rfind(dir); at != std::string_view::npos) return path.substr(at + 1);
    return path;
}

std::string paint_function(std::string_view signature) {
    const bool lambda = signature.find("lambda") != std::string_view::npos;
    std::string s(signature);
    for (const std::string_view anon : {"(anonymous namespace)::", "{anonymous}::", "<unnamed>::"})
        for (size_t at; (at = s.find(anon)) != std::string::npos;) s.erase(at, anon.size());
    // The word before the arguments, template arguments left out.
    std::string name;
    int angle = 0;
    for (const char c : s) {
        if (c == '<') ++angle;
        if (!angle) {
            if (c == '(') break;
            if (c == ' ' || c == '*' || c == '&') name.clear();
            else name += c;
        }
        if (c == '>' && angle) --angle;
    }
    if (name.starts_with("blit::")) name.erase(0, 6);
    return name + (lambda ? " (a lambda)" : "");
}

std::string paint_from(const std::source_location& at) {
    if (!at.line()) return "?";
    const std::string fn = paint_function(at.function_name());
    return std::string(paint_file(at.file_name())) + ":" + std::to_string(at.line()) + (fn.empty() ? "" : " " + fn);
}

std::string paint_ink_name(u32 ink) {
    if (ink == 0) return "text";
    if (ink < kInkSyntaxEnd) return "syntax " + std::to_string(ink);
    if (ink < kInkGuide + kInkGuides) return "indent line " + std::to_string(ink - kInkGuide + 1);
    switch (ink) {
    case kInkDiagnostic: return "error";
    case kInkDiagnostic + 1: return "warning";
    case kInkDiagnostic + 2: return "information";
    case kInkDiagnostic + 3: return "hint";
    case kInkMuted: return "muted";
    case kInkAccent: return "accent";
    case kInkAdded: return "added";
    case kInkChanged: return "changed";
    default: return "?";
    }
}

std::string_view paint_role(std::span<const PaintRole> roles, const float rgba[4]) {
    for (const PaintRole& r : roles) {
        bool same = true;
        for (int i = 0; i < 4; ++i) same = same && std::fabs(r.rgba[i] - rgba[i]) < 0.002f;
        if (same) return r.name;
    }
    return {};
}

}  // namespace blit

// The minimap: down the right of a split wide enough for it, the file's
// lines at a couple of pixels each, each character a pixel in its colour
// (its syntax colour where the colours are in, else the text's), over the
// ends of long lines. Drawn in tiles of lines, each a picture on the GPU,
// made again when its lines or their colours change and it is on show.
// The view's place on it is a lighter box; a click or a drag there
// scrolls the view to it. While the outline is filtered (symbolfilter.hpp),
// the lines of the symbols it keeps are as they were and the rest faint.
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <map>

#include "app.hpp"
#include "applsp.hpp"
#include "fnv.hpp"
#include "paintnote.hpp"
#include "render.hpp"
#include "symbolfilter.hpp"

namespace blit {

namespace {

constexpr u64 kTileLines = 1024;  // (one or two on show: a draw each)
constexpr u32 kColumns = 100;  // characters of a line drawn
constexpr size_t kFarTiles = 12;  // (tiles kept of a file, far from the view drawn)

}  // namespace

struct Minimap {
    struct Tile {
        u32 image = 0;
        u64 made = ~0ull;      // the state it was made for (see key)
        u64 used_ns = 0;       // when it was last drawn
        std::vector<u8> rgba;  // (what it was made of: one made again the same is not sent to the GPU again)
    };
    std::map<u64, Tile> tiles;  // by the number of its first line / kTileLines
    u64 rev = ~0ull, hl = ~0ull, theme = 0;
    u64 theme_gen = ~0ull, colours = 0;  // (the colours it is drawn in, as of that setting of the theme's)
    u64 low_line = 0;  // lines from here on changed since the tiles past it were made
    u64 gen = 1;       // what a tile made now is made for; tiles before low_line keep theirs
    std::map<u64, u64> gen_of;  // (the generation each tile index must have to be current)
    // A change seen and not yet acted on: the tiles from `from` on (all, for
    // other colours) made again once typing pauses, at `due`.
    u64 due_ns = 0, from = ~0ull;
    u32 device_gen = 0;  // (the renderer's device its tiles are on)
};

namespace {

// The sizes on screen: pixels a line and a character, and the column's width.
void sizes(double scale, int* lp, int* cp, int* width) {
    *lp = std::max(1, static_cast<int>(std::lround(scale)));
    *cp = std::max(1, static_cast<int>(std::lround(scale / 2)));
    *width = *cp * static_cast<int>(kColumns) + static_cast<int>(std::lround(6 * scale));
}

// The column is in the file's lines and a view scrolls by rows, which
// differ when lines are wrapped or folded away. The line at a place down a
// split's rows (with the fraction of the way through it: through a wrapped
// line's rows, or a fold's lines), and the row at a place down the lines.
double line_at_row(const Pane& p, double row) {
    const Doc& d = *p.doc;
    const Wrap* w = p.wrap && p.wrap->doc() == d.id ? p.wrap.get() : nullptr;
    const Folds* f = d.folds.empty() ? nullptr : &d.folds;
    if ((!w && !f) || row <= 0) return row;
    const u64 lines = d.ed.buf.line_count();
    if (f) f->sync(d.ed.buf, d.ed.revision());
    const u64 rows = w ? w->rows() : f->rows(lines);
    if (row >= static_cast<double>(rows)) return static_cast<double>(lines) + (row - static_cast<double>(rows));  // (past the end)
    const u64 r = static_cast<u64>(row);
    const u64 line = w ? w->line_at(r) : f->line_at(r);
    const u64 first = w ? w->row_of(line) : r, n = w ? std::max<u32>(1, w->rows_of(line)) : 1;
    const u64 next = first + n < rows ? (w ? w->line_at(first + n) : f->line_at(first + n)) : lines;
    return static_cast<double>(line) + (static_cast<double>(r - first) + (row - static_cast<double>(r))) / static_cast<double>(n) * static_cast<double>(next - line);
}

double row_at_line(const Pane& p, double line) {
    const Doc& d = *p.doc;
    const Wrap* w = p.wrap && p.wrap->doc() == d.id ? p.wrap.get() : nullptr;
    const Folds* f = d.folds.empty() ? nullptr : &d.folds;
    const u64 lines = d.ed.buf.line_count();
    if ((!w && !f) || line <= 0 || !lines) return line;
    if (f) f->sync(d.ed.buf, d.ed.revision());
    const u64 l = std::min<u64>(static_cast<u64>(line), lines - 1);
    if (!w) return static_cast<double>(f->row_of(l));  // (a line folded away: its fold's row)
    return static_cast<double>(w->row_of(l)) + (line - static_cast<double>(l)) * w->rows_of(l);  // (one folded away has no rows: its fold's)
}

}  // namespace

bool App::minimap_on(const Pane& p) const {
    if (!cfg_.minimap || opt_.notes || focus_mode_ || !p.doc || p.doc->drawn_over() || p.doc->settings || p.doc->no_minimap || p.floating || !font_) return false;
    int lp = 0, cp = 0, w = 0;
    sizes(scale_, &lp, &cp, &w);
    return p.x1 - p.text_x >= 80 * pane_font(p).cell_w() + w;  // (only where the text keeps its room)
}

// How much of a split's width the column takes (0: it has none).
int App::minimap_px(const Pane& p) const {
    if (!minimap_on(p)) return 0;
    int lp = 0, cp = 0, w = 0;
    sizes(scale_, &lp, &cp, &w);
    return w;
}

// The column's place in a split, and where the file's lines are on it.
bool App::minimap_place(const Pane& p, int* x0, int* y0, int* x1, int* y1, double* top_line, int* lp) const {
    if (!minimap_on(p)) return false;
    int cp = 0, w = 0;
    sizes(scale_, lp, &cp, &w);
    *x1 = p.x1;  // (over the scroll bar's strip: its box is where the view is, and dragging it scrolls)
    *x0 = *x1 - w;
    *y0 = p.text_y;
    *y1 = p.y1;
    const double lines = static_cast<double>(p.doc->ed.buf.line_count()), shown = static_cast<double>(*y1 - *y0) / *lp;
    // All of it, if it fits; else as far down it as the view is down the file.
    const double ch = pane_font(p).cell_h(), view_rows = static_cast<double>(p.y1 - p.text_y) / ch;
    const double first = line_at_row(p, p.scroll_y / ch), view_lines = line_at_row(p, p.scroll_y / ch + view_rows) - first;
    const double most = std::max(1.0, lines - view_lines), frac = std::clamp(first / most, 0.0, 1.0);
    *top_line = lines <= shown ? 0.0 : frac * (lines - shown);
    return true;
}

// A tile's picture: its lines, each character a pixel (or more) in its colour.
void App::minimap_tile(Doc& d, u64 index, std::vector<u8>& rgba) {
    int lp = 0, cp = 0, w = 0;
    sizes(scale_, &lp, &cp, &w);
    const int pw = w, ph = lp * static_cast<int>(kTileLines);  // (the column's width: its margins too)
    const int inset = static_cast<int>(std::lround(3 * scale_));
    // On the text's background (each tile opaque: nothing under it is drawn).
    const u8 bg[4] = {static_cast<u8>(theme_.bg[0] * 255), static_cast<u8>(theme_.bg[1] * 255), static_cast<u8>(theme_.bg[2] * 255), 255};
    const size_t row_bytes = static_cast<size_t>(pw) * 4;
    rgba.resize(row_bytes * static_cast<size_t>(ph));
    // (Held, not asked of the vector at each pixel: a byte stored through it
    // may be the vector's own pointer as far as the compiler knows.)
    u8* const px = rgba.data();
    for (size_t k = 0; k < row_bytes; k += 4) std::memcpy(px + k, bg, 4);
    for (size_t k = row_bytes; k < rgba.size(); k += row_bytes) std::memcpy(px + k, px, row_bytes);  // (the first row, again and again)
    const Buffer& b = d.ed.buf;
    static const Highlights kNone;  // (not a temporary: with one, the file's highlights were copied for each tile)
    const Highlights& hl = d.syntax.active() ? d.syntax.highlights() : kNone;
    // Each ink's colour, a little softer than the text's; and faint, for
    // the lines the outline's filter leaves out.
    u8 inks[2][32][3];
    for (u32 ink = 0; ink < 32; ++ink) {
        const float* rgb = theme_.palette[ink];
        for (int faint = 0; faint < 2; ++faint) {
            const float a = faint ? 0.18f : 0.8f;
            for (int ch = 0; ch < 3; ++ch) inks[faint][ink][ch] = static_cast<u8>((rgb[ch] * a + theme_.bg[ch] * (1 - a)) * 255);
        }
    }
    const std::vector<std::pair<u64, u64>>* const lit = outline_lit(d);
    size_t part = 0;  // (the first of them that ends past the line looked at)
    const u64 first = index * kTileLines, last = std::min<u64>(b.line_count(), first + kTileLines);
    // The lines are read one after another; the rest of a long one is not
    // read through but stepped over (the next line looked up).
    constexpr size_t kRead = 4 * kColumns;
    std::string text;
    text.reserve(kRead + 1);
    u64 s = 0;  // where line l starts
    Buffer::Reader rd = b.line_reader(first, &s);
    for (u64 l = first; l < last; ++l) {
        // Its first kRead bytes, without its line break (or a CR before that).
        text.clear();
        bool ended = false;  // (its line break read: the reader is at the next line)
        u64 next = s;
        while (text.size() <= kRead) {
            const std::string_view c = rd.chunk();
            if (c.empty()) break;
            const size_t want = std::min(c.size(), kRead + 1 - text.size());
            const char* nl = static_cast<const char*>(std::memchr(c.data(), '\n', want));
            const size_t n = nl ? static_cast<size_t>(nl - c.data()) : want;
            text.append(c.data(), n);
            rd.advance(static_cast<u32>(nl ? n + 1 : n));
            next += nl ? n + 1 : n;
            if (nl) {
                ended = true;
                break;
            }
        }
        if (ended && !text.empty() && text.back() == '\r') text.pop_back();
        if (text.size() > kRead) text.resize(kRead);
        while (lit && part < lit->size() && (*lit)[part].second <= l) ++part;
        const int faint = lit && !(part < lit->size() && (*lit)[part].first <= l);
        u32 col = 0;
        size_t m = hl.empty() ? 0 : hl.upper(s);
        u8 st = m ? hl.style[m - 1] : 0;
        u64 change = m < hl.size() ? hl.at(m) : ~0ull;  // (where the next mark is)
        for (size_t i = 0; i < text.size() && col < kColumns; ++i) {
            const unsigned char c = static_cast<unsigned char>(text[i]);
            if (s + i >= change) {
                while (m < hl.size() && hl.at(m) <= s + i) st = hl.style[m++];
                change = m < hl.size() ? hl.at(m) : ~0ull;
            }
            if (c == '\t') {
                col = (col / d.ed.tab_width + 1) * d.ed.tab_width;
                continue;
            }
            if ((c & 0xC0) == 0x80) continue;  // (a character's later bytes)
            if (c == ' ' || c == '\r') {
                ++col;
                continue;
            }
            const u8* rgb = inks[faint][st ? (d.style_bits[st] >> kCellInkShift) & 31 : 0];
            for (int y = 0; y < lp; ++y) {
                u8* const at = px + ((static_cast<size_t>(l - first) * lp + y) * pw + inset + col * cp) * 4;
                for (int x = 0; x < cp; ++x) std::memcpy(at + static_cast<size_t>(x) * 4, rgb, 3);
            }
            ++col;
        }
        if (l + 1 < last) {
            if (!ended) rd = b.line_reader(l + 1, &next);
            s = next;
        }
    }
}

// Each frame: the column of each split that has one, its tiles on show
// made if they are not current, and the view's box over them.
void App::minimap_layout(FrameDesc& fd) {
    minimap_due_ns_ = 0;
    if (minimap_device_ != gpu_->device_generation()) {  // (the GPU's device made again: every picture is of the one gone)
        minimap_device_ = gpu_->device_generation();
        minimap_bg_ = minimap_box_ = 0;
    }
    for (const std::unique_ptr<Pane>& pp : panes_) {
        Pane& p = *pp;
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0, lp = 0;
        double top = 0;
        if (!minimap_place(p, &x0, &y0, &x1, &y1, &top, &lp)) continue;
        paint_hit(fd, &p == drawer_pane() ? PaintPart::kDrawer : PaintPart::kMinimap, {x0, y0, x1, y1}, "minimap");
        Doc& d = *p.doc;
        if (!d.minimap) d.minimap = std::make_shared<Minimap>();
        Minimap& m = *d.minimap;
        if (m.device_gen != gpu_->device_generation()) {  // (its tiles made again, on the new device)
            m.device_gen = gpu_->device_generation();
            m.tiles.clear();
        }
        // The colours the tiles are drawn in, worked out again whenever the
        // theme's are set (which a switch of tab does too, mostly to the
        // same ones): the background and each syntax style's.
        if (m.theme_gen != theme_gen_) {
            m.theme_gen = theme_gen_;
            u64 h = kFnvStart;
            auto mix = [&](float v) { h = fnv1a_step(h, std::bit_cast<u32>(v)); };
            for (int c = 0; c < 3; ++c) mix(theme_.bg[c]);
            for (const u32 bits : d.style_bits)
                for (int c = 0; c < 3; ++c) mix(theme_.palette[(bits >> kCellInkShift) & 31][c]);
            m.colours = h;
        }
        u64 theme = (m.colours * 1000003 + static_cast<u64>(scale_ * 100)) * 1000003 + d.ed.tab_width;  // (and the size, and how wide a tab is)
        if (outline_lit(d)) theme = theme * 1000003 + d.outline->key;  // (and the lines the outline's filter keeps)
        const u64 now = now_ns();
        if (m.theme != theme) {  // (another theme, size or tab width: every tile, now)
            m.theme = theme;
            m.from = 0;
            m.due_ns = now;
        }
        if (m.hl != d.hl_gen) {  // (other colours: every tile, once typing pauses)
            m.hl = d.hl_gen;
            m.from = 0;
            m.due_ns = now + 150'000'000ull;
        }
        if (m.rev != d.ed.revision()) {  // (the text changed: the tiles from where it did)
            const u64 low = d.ed.edit_log().changed_since(m.rev, d.ed.revision());
            m.rev = d.ed.revision();
            m.from = std::min(m.from, d.ed.buf.line_of(std::min(low, d.ed.buf.size())) / kTileLines);
            m.due_ns = now + 150'000'000ull;
        }
        if (m.from != ~0ull && now >= m.due_ns) {
            ++m.gen;
            for (auto it = m.gen_of.lower_bound(m.from); it != m.gen_of.end();) it = m.gen_of.erase(it);
            m.from = ~0ull;
            m.due_ns = 0;
        }
        if (m.due_ns && (!minimap_due_ns_ || m.due_ns < minimap_due_ns_)) minimap_due_ns_ = m.due_ns;
        // The background (the text's, over what is under it), then the tiles on show.
        if (fd.picture_count + 8 >= kMaxPictures) continue;
        const u8 bg[4] = {static_cast<u8>(theme_.bg[0] * 255), static_cast<u8>(theme_.bg[1] * 255), static_cast<u8>(theme_.bg[2] * 255), 255};
        const u32 bg_key = (static_cast<u32>(bg[0]) << 16) | (static_cast<u32>(bg[1]) << 8) | bg[2];
        if (!minimap_bg_ || minimap_bg_key_ != bg_key) {
            if (minimap_bg_) gpu_->image_drop(minimap_bg_);
            minimap_bg_ = gpu_->image_add(bg, 1, 1);
            minimap_bg_key_ = bg_key;
        }
        const u64 lines = d.ed.buf.line_count();
        const u64 t0 = static_cast<u64>(top) / kTileLines, t1 = std::min<u64>((lines + kTileLines - 1) / kTileLines, (static_cast<u64>(top) + static_cast<u64>((y1 - y0) / lp) + 1) / kTileLines + 1);
        int cp = 0, w = 0;
        sizes(scale_, &lp, &cp, &w);
        for (u64 t = t0; t < t1 && fd.picture_count + 2 < kMaxPictures; ++t) {
            Minimap::Tile& tile = m.tiles[t];
            const auto want = m.gen_of.find(t);
            if (!tile.image || want == m.gen_of.end() || tile.made != want->second) {
                minimap_tile(d, t, minimap_rgba_);
                if (!tile.image || minimap_rgba_ != tile.rgba) {
                    if (tile.image) gpu_->image_drop(tile.image);
                    int lp2 = 0, cp2 = 0, w2 = 0;
                    sizes(scale_, &lp2, &cp2, &w2);
                    tile.image = gpu_->image_add(minimap_rgba_.data(), w2, lp2 * static_cast<int>(kTileLines));
                    tile.rgba.swap(minimap_rgba_);
                }
                tile.made = m.gen;
                m.gen_of[t] = m.gen;
            }
            if (!tile.image) continue;
            tile.used_ns = now;
            PictureDraw& pd = fd.pictures[fd.picture_count++];
            pd = {};
            pd.image = tile.image;
            const double ty = y0 + (static_cast<double>(t * kTileLines) - top) * lp;
            pd.rect[0] = static_cast<float>(x0);
            pd.rect[1] = static_cast<float>(ty);
            pd.rect[2] = static_cast<float>(x1);
            pd.rect[3] = static_cast<float>(ty + static_cast<double>(lp) * kTileLines);
            pd.clip[0] = x0, pd.clip[1] = y0, pd.clip[2] = x1, pd.clip[3] = y1;
            pd.sharp = true;
        }
        // (Below the last tile, if the column goes on past it: the background.)
        const double tiles_end = y0 + (static_cast<double>(t1 * kTileLines) - top) * lp;
        if (minimap_bg_ && tiles_end < y1 && fd.picture_count < kMaxPictures) {
            PictureDraw& pd = fd.pictures[fd.picture_count++];
            pd = {};
            pd.image = minimap_bg_;
            pd.rect[0] = static_cast<float>(x0), pd.rect[1] = static_cast<float>(std::max<double>(y0, tiles_end)), pd.rect[2] = static_cast<float>(x1), pd.rect[3] = static_cast<float>(y1);
            pd.clip[0] = x0, pd.clip[1] = y0, pd.clip[2] = x1, pd.clip[3] = y1;
        }
        // (Tiles far from the view let go of, but for those drawn last: the
        // file may be in other splits and windows too, each at its own place.)
        std::vector<std::pair<u64, u64>> far;  // (when each was drawn, its number)
        for (const auto& [t, tile] : m.tiles)
            if (t + 8 < t0 || t > t1 + 8) far.emplace_back(tile.used_ns, t);
        if (far.size() > kFarTiles) {
            std::ranges::sort(far, std::greater{});
            for (size_t i = kFarTiles; i < far.size(); ++i) {
                const auto it = m.tiles.find(far[i].second);
                if (it->second.image) gpu_->image_drop(it->second.image);
                m.tiles.erase(it);
            }
        }
        // The view's place: a lighter box across the column.
        if (!minimap_box_) {
            const u8 white[4] = {255, 255, 255, 255};
            minimap_box_ = gpu_->image_add(white, 1, 1);
        }
        if (minimap_box_ && fd.picture_count < kMaxPictures) {
            const double ch = pane_font(p).cell_h(), row = p.scroll_y / ch, view = static_cast<double>(p.y1 - p.text_y) / ch;
            PictureDraw& pd = fd.pictures[fd.picture_count++];
            pd = {};
            pd.image = minimap_box_;
            pd.rect[0] = static_cast<float>(x0);
            pd.rect[1] = static_cast<float>(y0 + (line_at_row(p, row) - top) * lp);
            pd.rect[2] = static_cast<float>(x1);
            pd.rect[3] = static_cast<float>(y0 + (line_at_row(p, row + view) - top) * lp);
            pd.clip[0] = x0, pd.clip[1] = y0, pd.clip[2] = x1, pd.clip[3] = y1;
            pd.opacity = minimap_drag_ == p.id ? 0.16f : 0.08f;
            pd.radius = static_cast<float>(2 * scale_);
            pd.clear = true;
        }
    }
}

// A click on a split's column: the view goes to that place (its middle
// there), and follows the mouse while the button is held.
bool App::minimap_mouse(float x, float y, bool down) {
    const int px = static_cast<int>(x * density_), py = static_cast<int>(y * density_);
    Pane* p = nullptr;
    if (down) {
        p = pane_at(px, py);
    } else {
        for (const std::unique_ptr<Pane>& q : panes_)
            if (q->id == minimap_drag_) p = q.get();
    }
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0, lp = 0;
    double top = 0;
    if (!p || !minimap_place(*p, &x0, &y0, &x1, &y1, &top, &lp)) return false;
    if (down && (px < x0 || px >= x1 || py < y0 || py >= y1)) return false;
    if (down) {
        focus_pane(p);
        minimap_drag_ = p->id;
    }
    const double ch = pane_font(*p).cell_h(), view = static_cast<double>(p->y1 - p->text_y) / ch;
    const double line = top + static_cast<double>(std::clamp(py, y0, y1) - y0) / lp;
    Pane* const keep = pane_;
    pane_ = p;
    p->target_y = std::clamp((row_at_line(*p, line) - view / 2) * ch, 0.0, std::max(0.0, max_scroll_y()));
    p->scroll_y = p->target_y;
    pane_ = keep;
    dirty_ = true;
    return true;
}

// How long the event loop may wait before a minimap is due to be made
// again (-1: none is).
int App::minimap_wait_ms() const {
    if (!minimap_due_ns_) return -1;
    const u64 now = now_ns();
    return minimap_due_ns_ <= now ? 0 : static_cast<int>((minimap_due_ns_ - now) / 1'000'000 + 1);
}

// A document that goes: its tiles let go of.
void App::minimap_forget(const Doc& d) {
    if (!d.minimap) return;
    for (auto& [i, t] : d.minimap->tiles)
        if (t.image) gpu_->image_drop(t.image);
    d.minimap->tiles.clear();
}

// For the tests: each split's column (its place, its tiles), or none.
std::string App::minimap_dump() {
    std::string out;
    for (const std::unique_ptr<Pane>& p : panes_) {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0, lp = 0;
        double top = 0;
        if (!minimap_place(*p, &x0, &y0, &x1, &y1, &top, &lp)) {
            out += (out.empty() ? "" : " | ") + std::string("none");
            continue;
        }
        size_t tiles = p->doc->minimap ? p->doc->minimap->tiles.size() : 0;
        // (And the lines the view's box spans, [from, to).)
        const double ch = pane_font(*p).cell_h(), row = p->scroll_y / ch, view = static_cast<double>(p->y1 - p->text_y) / ch;
        out += (out.empty() ? "" : " | ") + std::string("top ") + std::to_string(static_cast<u64>(top)) + " tiles " + std::to_string(tiles) + " box " +
               std::to_string(std::llround(line_at_row(*p, row))) + "-" + std::to_string(std::llround(line_at_row(*p, row + view)));
        // (And, while the outline is filtered, the lines it keeps, from 1.)
        if (const std::vector<std::pair<u64, u64>>* lit = outline_lit(*p->doc)) {
            out += " lit";
            for (const auto& [a, b] : *lit) out += " " + std::to_string(a + 1) + "-" + std::to_string(b);
            if (lit->empty()) out += " none";
        }
    }
    return out;
}

}  // namespace blit

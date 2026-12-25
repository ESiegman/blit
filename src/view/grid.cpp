#include "grid.hpp"

#include <algorithm>
#include <cstring>

#include "editor.hpp"
#include "scan.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr u32 kNoEnd = ~0u;

// Records anchors while a row skips over the part of a long line that lies
// left of the window.
struct Recorder {
    AnchorCache* cache = nullptr;
    LineAnchors* la = nullptr;
    u64 line = 0;
    const Buffer* buf = nullptr;
    u32 next = LineAnchors::kStep;  // column where the next anchor is due

    void hit(u32 col, u64 off) {
        if (!la) {
            la = &cache->claim(line);
            la->start = buf->line_start(line);
        }
        la->cols.push_back(col);
        la->offs.push_back(off);
        next = (col / LineAnchors::kStep + 1) * LineAnchors::kStep;
    }
};

// The slot of a character outside ASCII in italic or bold text. Rare enough
// to stay out of the row loop: it decodes the character a second time.
[[gnu::noinline, gnu::cold]] u32 styled_slot(Font& font, const u8* p, size_t n, u32 bits, u32 slot) {
    const Decoded d = decode_utf8(p, n);
    if (d.cp == 0xFFFD && d.len == 1) return slot;  // not a character: the box it already is
    return font.glyph(d.cp, (bits & Font::kStyleMask) >> Font::kStyleShift) & (Font::kWide - 1);
}

// What a row remembers of the characters before, for one that may make one
// with them (see Joiner, and Font::kJoin). The place is a byte offset, so
// that nothing has to be forgotten when an ASCII character comes between:
// the place is then not the one remembered.
struct Cluster {
    u64 join = ~0ull;  // just after a joiner, or a regional indicator with no pair yet
    bool regional = false;  // (which of the two)
    // Where a full row stopped: byte i of the chunk p (n bytes), `at` in
    // the text, at column `col`. (Marks there are drawn after the row is
    // made, by marks_at_end(): the row's loop is the hot path.)
    const u8* p = nullptr;
    size_t n = 0, i = 0;
    u64 at = 0;
    u32 col = 0;
    bool pict = false;  // a pictograph was in the row (see GridSpec::pict_rows)
    // An emoji sequence under way: its code points so far, the column of its
    // first character's cell, and the byte just past it (the next of it must
    // come there). See Font::sequence_glyph.
    u32 seq[12] = {};
    u32 seq_n = 0, seq_col = 0;
    u64 seq_end = ~0ull;
    u32 end = 0;  // one past the row's last column (what is drawn over a cell stays in the row)
    // Whether what has no cell at byte base_end goes over a character two
    // cells wide: kept by what has no cell (for what follows it), and where
    // a chunk of the text ends (for a mark in the next, typed after a wide
    // character in a piece of its own).
    u64 base_end = ~0ull;
    bool base_wide = false;
};
// The glyph bits that send a character to no_cell().
constexpr u32 kAttention = Font::kJoin | Font::kPict;

// Whether the character with cells that byte i of a chunk (`at` in the
// text) comes after, past what has no cell, is two cells wide: as the one
// before said, if it had no cell either; else the character before. (An
// emoji joined to what is before it has no cell: what it joined decides.)
// At the chunk's start, as the chunk before ended; not known there, no.
bool wide_before(Font& font, const Cluster& cl, const u8* p, size_t i, u64 at) {
    if (at == cl.base_end) return cl.base_wide;
    if (i == 0) return false;
    size_t s = i - 1;
    while (s > 0 && i - s < 4 && is_cont(p[s])) --s;
    const Decoded d = decode_utf8(p + s, i - s);
    return d.len == i - s && (font.cell_glyph(d.cp) & Font::kWide);
}

// A character that may make one with the one before it (byte `i` of the
// chunk `p`, `at` in the text): an emoji after a joiner, or the second
// regional indicator of a flag, is not drawn (the cluster shows as its
// first); a mark is drawn over the cell before it, or over both cells of a
// wide character; a joiner or a selector is not drawn. True when it takes
// no cell; false for an ordinary character after all.
[[gnu::noinline]] bool no_cell(Font& font, Cluster& cl, u32 cp, u32 g, u64 at, u32 len, const u8* p, size_t i, u32* row, u32 col,
                               u32 first_col) {
    cl.pict |= (g & Font::kPict) != 0;
    // (Each that has no cell says, for what follows it, what it goes over.)
    auto none = [&](bool wide) {
        cl.base_end = at + len;
        cl.base_wide = wide;
        return true;
    };
    const bool after = at == cl.join;
    cl.join = ~0ull;
    // An emoji sequence: its first character takes the cells; each of the
    // rest is added to it, and once there is more than a joiner the colour
    // font's one picture of all of it (if it has one) goes in those cells.
    const bool going = at == cl.seq_end && cl.seq_n > 0;
    auto start = [&] {
        cl.seq[0] = cp;
        cl.seq_n = 1;
        cl.seq_col = col;
        cl.seq_end = at + len;
    };
    auto add = [&](bool draw) {
        if (!going || cl.seq_n >= std::size(cl.seq)) return;
        cl.seq[cl.seq_n++] = cp;
        cl.seq_end = at + len;
        if (!draw) return;
        const u32 slot = font.sequence_glyph(cl.seq, cl.seq_n);
        if (!slot) return;
        cl.pict = true;  // (a flag's letters are not pictographs: the row has one now)
        for (u32 k = 0; k < 2; ++k)
            if (cl.seq_col + k >= first_col && cl.seq_col + k < cl.end) {
                u32& cell = row[cl.seq_col + k - first_col];
                cell = (cell & ~0xFFFFu) | (slot + k);
            }
    };
    if (!going) cl.seq_n = 0;
    if ((g & (Font::kWide | Font::kJoin)) == (Font::kWide | Font::kJoin)) {  // a regional indicator
        if (after && cl.regional) {
            add(true);  // (the second of a flag)
            return none(wide_before(font, cl, p, i, at));
        }
        cl.join = at + len;
        cl.regional = true;
        start();
        return false;
    }
    if (after && !cl.regional && (g & Font::kPict)) {
        add(true);  // (an emoji after a joiner)
        return none(wide_before(font, cl, p, i, at));
    }
    if (!(g & Font::kJoin)) {
        if ((g & Font::kPict) && (g & Font::kWide)) start();  // (an emoji that takes cells: a sequence may follow)
        return false;
    }
    if (cp == 0x200D) {
        cl.join = at + len;
        cl.regional = false;
        add(false);
        return none(wide_before(font, cl, p, i, at));
    }
    if (cp - 0xFE00 < 16) {  // a variation selector: an emoji's, mostly, with nothing to draw
        add(false);
        return none(wide_before(font, cl, p, i, at));
    }
    if (cp - 0x1F3FB < 5) {  // a skin tone: the emoji before it in that tone
        add(true);
        return none(wide_before(font, cl, p, i, at));
    }
    auto over = [&](u32 c, u32 half) {
        if (c < first_col + 1 || c > cl.end) return;  // (the cell before is out of view)
        u32& cell = row[c - 1 - first_col];
        cell = (cell & ~0xFFFFu) | font.mark(cell, cp, half);
    };
    const bool wide = wide_before(font, cl, p, i, at);
    if (wide) {
        over(col - 1, 1);
        over(col, 2);
    } else {
        over(col, 0);
    }
    return none(wide);
}

// A row is full: what has no cell of its own right after its last cell
// (byte i of the chunk on) is still drawn over that cell.
[[gnu::noinline, gnu::cold]] void marks_at_end(Font& font, Cluster& cl, const u8* p, size_t n, size_t i, u64 at, u32* row, u32 col, u32 first_col) {
    while (i < n && p[i] >= 0x80) {
        const Decoded d = decode_utf8(p + i, n - i);
        const u32 g = font.cell_glyph(d.cp);
        if (!(g & kAttention) || !no_cell(font, cl, d.cp, g, at, d.len, p, i, row, col, first_col)) return;
        i += d.len;
        at += d.len;
    }
}

// A chunk of the text ends (n bytes from `off`) in a character outside
// ASCII: whether what has no cell at the next one's start goes over a wide
// character.
[[gnu::noinline, gnu::cold]] void chunk_end(Font& font, Cluster& cl, const u8* p, size_t n, u64 off) {
    cl.base_wide = wide_before(font, cl, p, n, off + n);
    cl.base_end = off + n;
}

// True when the CR that ends the reader's chunk is followed by a newline, or
// by nothing: the next piece is looked at, so a CRLF cut in two still counts.
bool cr_ends_line(const Buffer::Reader& rd, size_t n) {
    Buffer::Reader next = rd;
    next.advance(static_cast<u32>(n));
    const std::string_view c = next.chunk();
    return c.empty() || c[0] == '\n';
}

// Fills one grid row. The reader sits on the line at display column `col`
// and byte offset `off`, which is left at the start of the next line when
// the row reaches it. With a style cursor, each cell also gets its colour
// and its italic or bold (see StyleCursor: the bits to or into a cell).
// Returns the display column where the line ended, or kNoEnd if the row was
// full before the line was. `at_next` reports whether the reader was left at
// the start of the next line. (Inlined into its two callers, as the compiler
// did by itself before it grew: a frame's time is spent in this loop.)
[[gnu::always_inline]] inline
u32 fill_row(Buffer::Reader& rd, Font& font, u32 first_col, u32 cols, u32* row, bool* at_next, u32 col, u64& off,
             Recorder* rec, u32 tab_width, StyleCursor* sc, Cluster& cl) {
    const u32 end_col = first_col + cols;
    *at_next = false;
    for (;;) {
        std::string_view ch = rd.chunk();
        if (ch.empty()) {  // end of text
            *at_next = true;
            break;
        }
        const u8* p = reinterpret_cast<const u8*>(ch.data());
        const size_t n = ch.size();
        size_t i = 0;
        bool done = false;
        while (i < n) {
            if (col >= end_col) {
                cl.p = p, cl.n = n, cl.i = i, cl.at = off + i, cl.col = col;
                rd.advance(static_cast<u32>(i));
                return kNoEnd;
            }
            const u8 b = p[i];
            if (static_cast<u8>(b - 0x20) < 0x5F) {
                // Printable ASCII: the byte is the glyph slot.
                if (col < first_col) {
                    size_t lim = std::min<size_t>(n - i, first_col - col);
                    if (rec && rec->next > col) lim = std::min<size_t>(lim, rec->next - col);
                    size_t run = ascii_run(p + i, lim);
                    col += static_cast<u32>(run);
                    i += run;
                    if (rec && col >= rec->next) rec->hit(col, off + i);
                } else {
                    size_t run = ascii_run(p + i, std::min<size_t>(n - i, end_col - col));
                    u32* dst = row + (col - first_col);
                    if (!sc) {
                        for (size_t k = 0; k < run; ++k) dst[k] = p[i + k];
                    } else {
                        // Same copy, one style run at a time.
                        const u64 pos = off + i;
                        for (size_t copied = 0; copied < run;) {
                            sc->advance(pos + copied);
                            const size_t seg = static_cast<size_t>(std::min<u64>(run - copied, sc->next - (pos + copied)));
                            const u32 bits = sc->bits;
                            const u8* src = p + i + copied;
                            u32* d = dst + copied;
                            if (bits & Font::kLineBits) [[unlikely]] {  // (a line under or through: each character's slot looked up)
                                const u32 style = (bits & Font::kStyleMask) >> Font::kStyleShift, rest = bits & ~Font::kStyleMask;
                                for (size_t k = 0; k < seg; ++k) d[k] = (font.glyph(src[k], style) & (Font::kPict - 1)) | rest;
                            } else {
                                for (size_t k = 0; k < seg; ++k) d[k] = src[k] | bits;
                            }
                            copied += seg;
                        }
                    }
                    col += static_cast<u32>(run);
                    i += run;
                }
                continue;
            }
            if (b == '\n') {
                ++i;
                *at_next = true;
                done = true;
                break;
            }
            u32 w = 1, len = 1, slot = Font::kTofu;
            if (b == '\t') {
                w = (col / tab_width + 1) * tab_width - col;
                slot = ' ';
            } else if (b == '\r' && (i + 1 < n ? p[i + 1] == '\n' : cr_ends_line(rd, n))) {
                ++i;  // the CR of a CRLF takes no space
                continue;
            } else if (b >= 0x80) {
                Decoded d = decode_utf8(p + i, n - i);
                len = d.len;
                if (d.cp != 0xFFFD || len != 1) {
                    const u32 g = font.cell_glyph(d.cp);
                    if ((g & kAttention) && no_cell(font, cl, d.cp, g, off + i, len, p, i, row, col, first_col)) [[unlikely]] {
                        i += len;
                        continue;
                    }
                    slot = g & (Font::kPict - 1);
                    w = g & Font::kWide ? 2 : 1;
                }
            }
            u32 bits = 0;
            if (sc && col + w > first_col) {
                sc->advance(off + i);
                bits = sc->bits;
                // Outside ASCII the style is not part of the slot number:
                // the font is asked for the glyph in that style.
                if (bits & Font::kStyleMask) [[unlikely]] {
                    if (b >= 0x80) slot = styled_slot(font, p + i, n - i, bits, slot);
                    bits &= ~Font::kStyleMask;
                }
            }
            if (b == '\t') {
                for (u32 k = 0; k < w; ++k)
                    if (col + k >= first_col && col + k < end_col) row[col + k - first_col] = slot | bits;
            } else {
                for (u32 k = 0; k < w; ++k)
                    if (col + k >= first_col && col + k < end_col) row[col + k - first_col] = (slot + k) | bits;
            }
            col += w;
            i += len;
            if (rec && col >= rec->next && col <= first_col && off + i != cl.join) rec->hit(col, off + i);
        }
        if (!done && p[n - 1] >= 0x80) [[unlikely]] chunk_end(font, cl, p, n, off);
        rd.advance(static_cast<u32>(i));
        off += i;
        if (done) break;
    }
    return col;
}

}  // namespace

void AnchorCache::sync(u64 doc, u64 revision, u32 tab_width, const EditLog* edits) {
    if (revision == revision_ && doc == doc_ && tab_width == tab_width_) return;
    const bool same = doc == doc_ && tab_width == tab_width_ && revision_ != ~0ull && revision > revision_;
    const u64 from = same && edits ? edits->changed_since(revision_, revision) : 0;
    revision_ = revision;
    doc_ = doc;
    tab_width_ = tab_width;
    for (LineAnchors& l : lines_) {
        if (from == 0 || l.line == ~0ull || l.start >= from) {
            l = LineAnchors{};
            continue;
        }
        size_t keep = 0;
        while (keep < l.offs.size() && l.offs[keep] < from) ++keep;
        l.cols.resize(keep);
        l.offs.resize(keep);
    }
}

LineAnchors* AnchorCache::find(u64 line) {
    for (LineAnchors& l : lines_)
        if (l.line == line) {
            l.used = ++clock_;
            return &l;
        }
    return nullptr;
}

LineAnchors& AnchorCache::claim(u64 line) {
    if (LineAnchors* l = find(line)) return *l;
    LineAnchors* oldest = &lines_[0];
    for (LineAnchors& l : lines_)
        if (l.used < oldest->used) oldest = &l;
    *oldest = LineAnchors{};
    oldest->line = line;
    oldest->used = ++clock_;
    return *oldest;
}

void fill_grid(const Buffer& buf, Font& font, const GridSpec& g, u32* cells, AnchorCache* anchors) {
    const u64 lines = buf.line_count();
    const u32 lead = std::min(g.lead, g.cols);
    const u32 cols = g.cols - lead;  // columns that show text
    const u32 tab = std::max<u32>(1, g.tab_width);
    if (anchors) anchors->sync(g.doc, g.revision, tab, g.edits);

    // With ligatures a row is filled a little wider than the window, so a
    // ligature that straddles the window edge is shaped whole, then the
    // visible part is copied out.
    const bool lig = font.ligatures();
    constexpr u32 kMargin = 16;
    static thread_local std::vector<u32> scratch;
    if (lig && scratch.size() < cols + 2 * kMargin) scratch.resize(cols + 2 * kMargin);

    StyleCursor style(g.highlights, g.style_bits);
    StyleCursor* sc = style.active() ? &style : nullptr;
    // (Kept from row to row: what it remembers is a place, which a later
    // row never comes back to.)
    Cluster cl;

    Buffer::Reader rd;
    bool positioned = false;
    u64 off = 0;  // byte offset of the reader
    u64 prev = ~0ull, prev_line = ~0ull;
    for (u32 r = 0; r < g.rows; ++r) {
        u32* row = cells + static_cast<size_t>(r) * g.cols;
        const u64 line = g.line_at(r);
        if (line != prev + 1) positioned = false;  // (past folded lines: the reader is not at this one)
        prev = line;
        if (line >= lines) {
            std::memset(row, 0, static_cast<size_t>(g.rows - r) * g.cols * sizeof(u32));
            break;
        }
        for (u32 k = 0; k < lead; ++k) row[k] = 0;
        row += lead;
        u32* dst = lig ? scratch.data() : row;
        // Where this row starts in its line (a wrapped line's later rows
        // further in), and how many of its columns are its part of the line.
        const u32 row_col = g.col_at(r);
        const u32 back = lig ? std::min(row_col, kMargin) : 0;
        const u32 first_col = row_col - back;
        const u32 wide = cols + back + (lig ? kMargin : 0);
        const u64 row_end = g.end_at(r);
        const u32 part = row_end == ~0ull ? cols : static_cast<u32>(std::min<u64>(cols, row_end > row_col ? row_end - row_col : 0));
        const bool far = anchors && row_col >= LineAnchors::kStep;
        cl.end = first_col + wide;
        if (g.row_cols && line == prev_line) positioned = false;  // (the same line again: read from its start)
        prev_line = line;

        u32 end;
        if (!far) {
            if (!positioned) rd = buf.line_reader(line, &off);
            end = fill_row(rd, font, first_col, wide, dst, &positioned, 0, off, nullptr, tab, sc, cl);
        } else {
            // Scrolled far to the right: resume from the nearest anchor.
            Recorder rec{anchors, anchors->find(line), line, &buf};
            u32 col = 0;
            u64 anchor = 0;
            if (rec.la && !rec.la->cols.empty()) {
                const auto& ac = rec.la->cols;
                rec.next = (ac.back() / LineAnchors::kStep + 1) * LineAnchors::kStep;
                const auto it = std::upper_bound(ac.begin(), ac.end(), first_col);
                if (it != ac.begin()) {
                    const size_t k = static_cast<size_t>(it - ac.begin()) - 1;
                    col = ac[k];
                    anchor = rec.la->offs[k];
                }
            }
            if (col > 0) {
                off = anchor;
                rd = buf.reader(off);
            } else if (!positioned) {
                rd = buf.line_reader(line, &off);
            }
            end = fill_row(rd, font, first_col, wide, dst, &positioned, col, off, &rec, tab, sc, cl);
        }
        // Cells holding text; everything past the end of the line is blank.
        u32 filled;
        if (end == kNoEnd) {
            filled = wide;
            // (Marks right after the last cell of a full row are drawn over it.)
            if (cl.p[cl.i] >= 0x80) [[unlikely]]
                marks_at_end(font, cl, cl.p, cl.n, cl.i, cl.at, dst, cl.col, first_col);
        } else {
            filled = end > first_col ? std::min(end - first_col, wide) : 0;
        }
        if (lig) {
            font.ligate(dst, filled);
            filled = filled > back ? std::min(filled - back, part) : 0;
            std::memcpy(row, dst + back, static_cast<size_t>(filled) * sizeof(u32));
        } else {
            filled = std::min(filled, part);  // (a wrapped row: its part, and what follows on the next row not here)
        }
        std::memset(row + filled, 0, static_cast<size_t>(cols - filled) * sizeof(u32));

        if (cl.pict) {
            if (g.pict_rows) g.pict_rows[r] = 1;
            cl.pict = false;
        }
        if (g.has_sel && line >= g.sel_line0 && line <= g.sel_line1) {
            // Past the last character, one extra cell stands for the newline
            // (on a wrapped line's last row).
            u64 c0 = line == g.sel_line0 ? g.sel_col0 : 0;
            u64 c1 = line == g.sel_line1 ? g.sel_col1 : (row_end != ~0ull ? row_end : end == kNoEnd ? ~0ull : u64(end) + 1);
            u64 lo = std::max<u64>(c0, row_col), hi = std::min<u64>({c1, u64(row_col) + cols, row_end});
            for (u64 c = lo; c < hi; ++c) row[c - row_col] |= kCellSelected;
        }
    }
}

namespace {

// Columns of white space a line starts with; -1 if it holds nothing else.
i32 line_indent(const Buffer& buf, u64 line, u32 tab, u64* start = nullptr) {
    if (line >= buf.line_count()) return -1;
    Buffer::Reader rd = buf.line_reader(line, start);
    u32 col = 0;
    for (;;) {
        const std::string_view c = rd.chunk();
        if (c.empty()) return -1;
        for (const char b : c) {
            if (b == ' ') ++col;
            else if (b == '\t') col = (col / tab + 1) * tab;
            else if (b == '\n') return -1;
            else if (b != '\r') return static_cast<i32>(col);
            if (col > 4096) return static_cast<i32>(col);
        }
        rd.advance(static_cast<u32>(c.size()));
    }
}

}  // namespace

// Spaces and tabs shown. Each row's line is read from its start (columns
// go by tabs and wide characters) up to the row's last column; a cell is
// changed only if it holds the blank the fill put there.
void whitespace_grid(const Buffer& buf, Font& font, const GridSpec& g, u32* cells) {
    if (!g.whitespace || !g.rows) return;
    const u32 lead = std::min(g.lead, g.cols), cols = g.cols - lead;
    const u32 tab = std::max<u32>(1, g.tab_width);
    const u32 dot = font.cell_glyph(0xB7) & (Font::kPict - 1), arrow = font.cell_glyph(0x2192) & (Font::kPict - 1);
    const u64 lines = buf.line_count();
    constexpr u32 kInkMask = 31u << kCellInkShift;
    for (u32 r = 0; r < g.rows; ++r) {
        const u64 line = g.line_at(r);
        if (line >= lines) continue;
        const u32 from = g.col_at(r);
        const u64 to = std::min<u64>(g.end_at(r), u64(from) + cols);
        u32* row = cells + static_cast<size_t>(r) * g.cols + lead;
        Buffer::Reader rd = buf.line_reader(line);
        u64 col = 0, read = 0;
        bool done = false;
        while (!done && col < to && read < (1u << 22)) {
            const std::string_view c = rd.chunk();
            if (c.empty()) break;
            for (size_t i = 0; i < c.size() && col < to; ++i) {
                const u8 b = static_cast<u8>(c[i]);
                u32 w = 1;
                if (b == '\n') {
                    done = true;
                    break;
                }
                if (b == '\r' && (i + 1 == c.size() || c[i + 1] == '\n')) continue;
                if (b == '\t') w = static_cast<u32>((col / tab + 1) * tab - col);
                else if (b >= 0x80 && b < 0xC0) continue;  // (a character's later bytes take no column)
                else if (b >= 0x80) {
                    const Decoded d = decode_utf8(reinterpret_cast<const u8*>(c.data()) + i, c.size() - i);
                    const u32 gl = font.cell_glyph(d.cp);
                    w = gl & Font::kJoin && !(gl & Font::kWide) ? 0 : gl & Font::kWide ? 2 : 1;
                }
                if ((b == ' ' || b == '\t') && col >= from) {
                    u32& cell = row[col - from];
                    const bool guide = (cell & kCellDecoMask) == kDecoGuide << kCellDecoShift;  // (an indent line's cell keeps its ink: the line is drawn in it)
                    if ((cell & 0xFFFFu) == ' ') cell = (cell & ~(0xFFFFu | (guide ? 0 : kInkMask))) | (b == ' ' ? dot : arrow) | (guide ? 0 : kInkMuted << kCellInkShift);
                }
                col += w;
            }
            read += c.size();
            rd.advance(static_cast<u32>(c.size()));
        }
    }
}

void mask_grid(const Buffer& buf, Font& font, const GridSpec& g, u32* cells, AnchorCache* anchors) {
    if (g.masks.empty() || !g.rows) return;
    const u32 lead = std::min(g.lead, g.cols), cols = g.cols - lead;
    const u32 tab = std::max<u32>(1, g.tab_width);
    const u32 dot = font.cell_glyph(0x2022) & (Font::kPict - 1);
    const u64 lines = buf.line_count();
    for (u32 r = 0; r < g.rows; ++r) {
        const u64 line = g.line_at(r);
        if (line >= lines) continue;
        auto m = std::lower_bound(g.masks.begin(), g.masks.end(), line, [](const GridDeco& d, u64 l) { return d.line < l; });
        if (m == g.masks.end() || m->line != line) continue;
        const u32 from = g.col_at(r);
        const u64 to = std::min<u64>(g.end_at(r), u64(from) + cols);
        u32* row = cells + static_cast<size_t>(r) * g.cols + lead;
        u64 start = 0;
        Buffer::Reader rd = buf.line_reader(line, &start);
        u64 col = 0, read = 0, byte = 0;
        // (Far along a long line: from the nearest place fill_grid keeps.)
        if (const LineAnchors* const la = anchors && from >= LineAnchors::kStep ? anchors->find(line) : nullptr)
            if (const auto it = std::upper_bound(la->cols.begin(), la->cols.end(), from); it != la->cols.begin()) {
                const size_t k = static_cast<size_t>(it - la->cols.begin()) - 1;
                col = la->cols[k], byte = la->offs[k] - start;
                rd = buf.reader(la->offs[k]);
            }
        bool done = false;
        while (!done && col < to && read < (1u << 22) && m != g.masks.end() && m->line == line) {
            const std::string_view c = rd.chunk();
            if (c.empty()) break;
            for (size_t i = 0; i < c.size() && col < to; ++i, ++byte) {
                const u8 b = static_cast<u8>(c[i]);
                u32 w = 1;
                if (b == '\n') {
                    done = true;
                    break;
                }
                if (b == '\r' && (i + 1 == c.size() || c[i + 1] == '\n')) continue;
                if (b == '\t') w = static_cast<u32>((col / tab + 1) * tab - col);
                else if (b >= 0x80 && b < 0xC0) continue;  // (a character's later bytes take no column)
                else if (b >= 0x80) {
                    const Decoded d = decode_utf8(reinterpret_cast<const u8*>(c.data()) + i, c.size() - i);
                    const u32 gl = font.cell_glyph(d.cp);
                    w = gl & Font::kJoin && !(gl & Font::kWide) ? 0 : gl & Font::kWide ? 2 : 1;
                }
                while (m != g.masks.end() && m->line == line && byte >= m->col1) ++m;
                if (m == g.masks.end() || m->line != line) break;
                if (byte >= m->col0)
                    for (u64 k = col; k < col + w; ++k)
                        if (k >= from && k < to) {
                            u32& cell = row[k - from];
                            cell = (cell & ~0xFFFFu) | dot;
                        }
                col += w;
            }
            read += c.size();
            rd.advance(static_cast<u32>(c.size()));
        }
    }
}

// Indent lines. A line gets one for every level it is indented by; a blank
// line gets those of the lines around it, so that the lines of a block run
// through the gaps in it. How far each row is indented is read off the cells
// fill_grid() just made (leading spaces are cells holding a space, and past
// the end of a line a cell is 0); only when the view is scrolled sideways,
// and that part of the line is not in the cells, is the text itself read.
void guide_grid(const Buffer& buf, const GridSpec& g, u32* cells, GuideCache& gc) {
    if (!g.guide_step || !g.guide_inks || !g.rows) return;
    const u32 lead = std::min(g.lead, g.cols), cols = g.cols - lead;
    const u32 tab = std::max<u32>(1, g.tab_width);
    const u64 lines = buf.line_count();
    const bool same_view = gc.doc == g.doc && gc.top_line == g.top_line && gc.rows == g.rows && gc.tab_width == tab && gc.rows_key == g.rows_key;
    if (!same_view || gc.revision != g.revision) {
        // Scrolled sideways, where each row worked out reads the text, the
        // rows whose lines end before where an edit began keep what they had
        // (they are the same lines, unchanged). With lines wrapped or folded,
        // every row is worked out again.
        u32 keep = 0;
        if (same_view && g.first_col > 0 && !g.row_lines && g.edits && gc.revision < g.revision) {
            const u64 from = g.edits->changed_since(gc.revision, g.revision);
            while (keep + 1 < g.rows && gc.starts[keep + 1] <= from) ++keep;  // (the next row's line starts before it)
        }
        gc.doc = g.doc;
        gc.revision = g.revision;
        gc.top_line = g.top_line;
        gc.rows_key = g.rows_key;
        gc.rows = g.rows;
        gc.tab_width = tab;
        gc.indent.resize(g.rows);
        gc.next.resize(g.rows);
        gc.starts.resize(g.rows);
        for (u32 r = keep; r < g.rows; ++r) {
            const u64 line = g.line_at(r);
            gc.starts[r] = ~0ull;  // (known only where the line is read from the text)
            if (line >= lines) {
                gc.indent[r] = -1;
            } else if (g.row_ends && g.col_at(r) > 0) {  // (a wrapped line's later row: its line's indent, and no lines drawn on it)
                gc.indent[r] = r > 0 ? gc.indent[r - 1] : line_indent(buf, line, tab);
            } else if (g.first_col == 0) {
                const u32* row = cells + static_cast<size_t>(r) * g.cols + lead;
                u32 n = 0;
                while (n < cols && (row[n] & 0xFFFFu) == ' ') ++n;
                gc.indent[r] = n < cols && (row[n] & 0xFFFFu) == 0 ? -1 : static_cast<i32>(n);
            } else {
                gc.indent[r] = line_indent(buf, line, tab, &gc.starts[r]);
            }
        }
        // A blank row at an edge takes after lines that are off screen.
        constexpr u64 kLook = 200;
        gc.above = gc.below = -1;
        if (gc.indent[0] < 0)
            for (u64 l = g.top_line, n = 0; l > 0 && n < kLook && gc.above < 0; --l, ++n) gc.above = line_indent(buf, l - 1, tab);
        if (gc.indent[g.rows - 1] < 0)
            for (u64 l = g.bottom(), n = 0; l < lines && n < kLook && gc.below < 0; ++l, ++n) gc.below = line_indent(buf, l, tab);
        i32 below = gc.below;
        for (u32 r = g.rows; r-- > 0;) {
            gc.next[r] = below;
            if (gc.indent[r] >= 0) below = gc.indent[r];
        }
    }
    const u32 step = g.guide_step;
    i32 above = gc.above;
    for (u32 r = 0; r < g.rows && g.line_at(r) < lines; ++r) {
        const i32 own = gc.indent[r];
        u32 levels = 0;
        if (own >= 0) {
            levels = (static_cast<u32>(own) + step - 1) / step;
            above = own;
        } else if (above >= 0 && gc.next[r] >= 0) {
            const u32 a = static_cast<u32>(above), b = static_cast<u32>(gc.next[r]);
            levels = a == b ? (a + step - 1) / step : 1 + std::min(a, b) / step;
            if (a == 0 && b == 0) levels = 0;
        }
        u32* row = cells + static_cast<size_t>(r) * g.cols + lead;
        if (g.row_ends && g.row_cols[r] > 0) continue;
        const u32 from = g.col_at(r);  // (first_col, or for a row past inlay hints, where it starts)
        for (u32 k = 0; k < levels; ++k) {
            const u64 col = u64(k) * step;
            if (col < from) continue;
            if (col - from >= cols) break;
            u32& cell = row[col - from];
            cell = (cell & ~((31u << kCellInkShift) | kCellDecoMask)) | ((kInkGuide + k % g.guide_inks) << kCellInkShift) |
                   (kDecoGuide << kCellDecoShift) | kCellOverlay;
        }
    }
}

// Kept out of fill_grid() so that a frame with nothing to decorate, which is
// nearly every frame, pays nothing for the possibility.
void decorate_grid(const GridSpec& g, u32* cells) {
    const u32 lead = std::min(g.lead, g.cols);
    const u64 cols = g.cols - lead;
    // Each row of a line (one; a wrapped line's several): its cells, the
    // column it starts at, and where its part of the line ends.
    auto each_row = [&](u64 line, auto&& fn) {
        const i64 r0 = g.row_of(line);
        if (r0 < 0) return;
        for (u32 r = static_cast<u32>(r0); r < g.rows && g.line_at(r) == line; ++r) {
            const u64 s = g.col_at(r);
            fn(cells + static_cast<size_t>(r) * g.cols + lead, s, std::min<u64>(s + cols, g.end_at(r)));
            if (!g.row_cols) break;
        }
    };
    // Selections that are no run of text (a rectangle) come first. They
    // cover a line's text and no more, and the text ends where the cells
    // stop holding glyphs: only the notes below put any after it.
    for (const GridDeco& d : g.decos) {
        if (d.kind != kDecoSelect) continue;
        each_row(d.line, [&](u32* row, u64 s, u64 e) {
            const u64 lo = std::max<u64>(d.col0, s);
            u64 hi = std::min<u64>(d.col1, e);
            while (hi > lo && (row[hi - 1 - s] & 0xFFFFu) == 0) --hi;
            for (u64 c = lo; c < hi; ++c) row[c - s] |= kCellSelected;
        });
    }
    for (const GridNote& n : g.notes) {
        if (n.row >= 0) {
            if (static_cast<u32>(n.row) >= g.rows) continue;
            u32* row = cells + static_cast<size_t>(n.row) * g.cols + lead;
            for (u32 k = 0; k < n.count; ++k)
                if (u64(n.col) + k < cols) row[n.col + k] = (row[n.col + k] & kCellSelected) | n.cells[k];
            continue;
        }
        u32* last = nullptr;  // (after the line: on its last row)
        u64 at = 0;
        each_row(n.line, [&](u32* row, u64 s, u64) { last = row, at = s; });
        if (!last) continue;
        // (A note past the view's right edge, after a long line: moved
        // back to be read, as far as a cell after the text on the row, and
        // never over it; what still does not fit is cut at the edge, and
        // after a line that runs past the edge it is not on show.)
        u64 from = n.col;
        if (from + n.count > at + cols) {
            u64 text = cols;  // (the row's cells that hold its text)
            while (text > 0 && (last[text - 1] & 0xFFFFu) == 0) --text;
            from = std::min<u64>(n.col, std::max<u64>(at + text + 1, at + cols > n.count ? at + cols - n.count : at));
        }
        for (u32 k = 0; k < n.count; ++k) {
            const u64 c = from + k;
            if (c >= at && c < at + cols) last[c - at] = (last[c - at] & kCellSelected) | n.cells[k];
        }
    }
    for (const GridDeco& d : g.decos) {
        if (d.kind == kDecoSelect) continue;
        each_row(d.line, [&](u32* row, u64 s, u64 e) {
            if (d.kind == kDecoCaret) {  // (over anything else there)
                if (d.col0 >= s && d.col0 < e) row[d.col0 - s] = (row[d.col0 - s] & ~kCellDecoMask) | (7u << kCellDecoShift) | kCellOverlay;
                return;
            }
            const u64 lo = std::max<u64>(d.col0, s), hi = std::min<u64>(d.col1, e);
            for (u64 c = lo; c < hi; ++c) {
                u32& cell = row[c - s];
                // Where two overlap, the more serious one shows.
                const u32 have = (cell & kCellDecoMask) >> kCellDecoShift;
                if (!have || d.kind < have) cell = (cell & ~kCellDecoMask) | (d.kind << kCellDecoShift) | kCellOverlay;
            }
        });
    }
}

void round_selection(const GridSpec& g, u32* cells) {
    const u32 lead = std::min(g.lead, g.cols), cols = g.cols - lead;
    if (!cols || !g.rows) return;
    // The run of selected cells on each row: [a, b) in the row's cells, or
    // none. Found from where the selection says it starts on that row, by
    // walking along it.
    struct Run {
        u32 a = 0, b = 0;
    };
    static thread_local std::vector<Run> runs;
    runs.assign(g.rows, Run{});
    auto find_in = [&](u32 r, u64 col) {
        const u32* row = cells + static_cast<size_t>(r) * g.cols + lead;
        const bool shown = !g.shown.empty() && std::ranges::any_of(g.shown, [&](const GridShown& x) { return x.row == r; });
        const u64 first = shown ? 0 : g.col_at(r);  // (one that shows something else than its text: looked along from its start)
        if (shown) col = 0;
        u32 a = col > first ? static_cast<u32>(std::min<u64>(col - first, cols)) : 0;
        while (a < cols && !(row[a] & kCellSelected)) ++a;  // (a block starts at the line's text, which may be further in)
        u32 b = a;
        while (b < cols && (row[b] & kCellSelected)) ++b;
        if (b > a) runs[r] = {a, b};
    };
    auto find = [&](u64 line, u64 col) {  // (each row of the line: a wrapped one's several)
        const i64 at = g.row_of(line);
        if (at < 0) return;
        for (u32 r = static_cast<u32>(at); r < g.rows && g.line_at(r) == line; ++r) {
            find_in(r, col);
            if (!g.row_cols) break;
        }
    };
    if (g.has_sel)
        for (u32 r = 0; r < g.rows; ++r)
            if (const u64 line = g.line_at(r); line >= g.sel_line0 && line <= g.sel_line1) find_in(r, line == g.sel_line0 ? g.sel_col0 : 0);
    for (const GridDeco& d : g.decos)
        if (d.kind == kDecoSelect) find(d.line, d.col0);

    auto covers = [&](i64 r, u32 c) { return r >= 0 && r < static_cast<i64>(g.rows) && c >= runs[static_cast<size_t>(r)].a && c < runs[static_cast<size_t>(r)].b; };
    constexpr u32 kTopLeft = 1u << kCellCornerShift, kTopRight = 2u << kCellCornerShift, kBottomLeft = 4u << kCellCornerShift, kBottomRight = 8u << kCellCornerShift;
    for (u32 r = 0; r < g.rows; ++r) {
        const Run run = runs[r];
        if (run.b <= run.a) continue;
        u32* row = cells + static_cast<size_t>(r) * g.cols + lead;
        const i64 up = static_cast<i64>(r) - 1, down = static_cast<i64>(r) + 1;
        // (A run cut off by the edge of the view goes on out of sight: no corner there.)
        const bool starts = run.a > 0 || g.col_at(r) == 0, ends = run.b < cols;
        // Its own end cells: a corner is rounded off where the row above (or below) is not selected there.
        if (starts) row[run.a] |= (covers(up, run.a) ? 0 : kTopLeft) | (covers(down, run.a) ? 0 : kBottomLeft);
        if (ends) row[run.b - 1] |= (covers(up, run.b - 1) ? 0 : kTopRight) | (covers(down, run.b - 1) ? 0 : kBottomRight);
        // The cells just past its ends: a corner is filled in where the row above (or below) is selected there.
        if (run.a > 0) row[run.a - 1] |= (covers(up, run.a - 1) ? kTopRight : 0) | (covers(down, run.a - 1) ? kBottomRight : 0);
        if (ends) row[run.b] |= (covers(up, run.b) ? kTopLeft : 0) | (covers(down, run.b) ? kBottomLeft : 0);
    }
}

void mark_runs(u32* cells, u32 cols, u32 rows) {
    constexpr u32 kLit = kCellSelected | kCellHover;
    for (u32 r = 0; r < rows; ++r) {
        u32* row = cells + static_cast<size_t>(r) * cols;
        u32 before = 0;
        for (u32 c = 0; c < cols; ++c) {
            // (A lit cell that names another tone, see Popup::tones, starts a run of that tone.)
            const u32 lit = row[c] & kLit ? row[c] & (kLit | kCellDecoMask) : 0;
            if (lit) {
                if (lit != before) row[c] |= kCellRunStart;
                if (c + 1 == cols || (row[c + 1] & kLit ? row[c + 1] & (kLit | kCellDecoMask) : 0) != lit) row[c] |= kCellRunEnd;
            }
            before = lit;
        }
    }
}

}  // namespace blit

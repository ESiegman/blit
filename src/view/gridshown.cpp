// Rows of the view that show something else than their part of their line's
// text (GridSpec::shown), laid over the cells of it, with what is selected
// and marked of the line marked in them where they stand for it.
#include <algorithm>
#include <cstring>

#include "grid.hpp"

namespace blit {

void shown_grid(const GridSpec& g, u32* cells) {
    const u32 lead = std::min(g.lead, g.cols), cols = g.cols - lead;
    for (const GridShown& s : g.shown) {
        if (s.row >= g.rows) continue;
        u32* const row = cells + static_cast<size_t>(s.row) * g.cols + lead;
        const u32 n = std::min(s.count, cols);
        if (g.pict_rows) g.pict_rows[s.row] = 1;  // (it may have a pictograph in colour: looked for)
        if (n) std::memcpy(row, s.cells, static_cast<size_t>(n) * sizeof(u32));  // (none: there may be no cells to point at)
        std::memset(row + n, 0, static_cast<size_t>(cols - n) * sizeof(u32));
        // The cells that stand for [from, to) of the line.
        const auto each = [&](u64 from, u64 to, auto&& fn) {
            for (u32 k = 0; k < n; ++k)
                if (s.cols[k] != ~0u && s.cols[k] >= from && s.cols[k] < to) fn(row[k]);
        };
        if (g.has_sel && s.line <= g.sel_line1 && s.line_end > g.sel_line0) {
            const bool ends = g.sel_line1 == s.line && !s.block;
            if (s.block) {
                for (u32 k = 0; k < n; ++k) row[k] |= kCellSelected;
            } else {
                each(s.line == g.sel_line0 ? g.sel_col0 : 0, ends ? g.sel_col1 : ~0ull, [](u32& c) { c |= kCellSelected; });
                if (!ends && s.last && n < cols) row[n] |= kCellSelected;  // (its line break)
            }
        }
        if (s.block) continue;  // (of its lines, none has a place of its own there)
        for (const GridDeco& d : g.decos) {
            if (d.line != s.line) continue;
            if (d.kind == kDecoSelect) {
                each(d.col0, d.col1, [](u32& c) { c |= kCellSelected; });
            } else if (d.kind == kDecoCaret) {
                u32 at = 0;
                while (at < n && (s.cols[at] == ~0u || s.cols[at] < d.col0)) ++at;
                if (at < cols && (at < n || s.last)) row[at] = (row[at] & ~kCellDecoMask) | (7u << kCellDecoShift) | kCellOverlay;
            } else {
                each(d.col0, d.col1, [&](u32& c) {
                    const u32 have = (c & kCellDecoMask) >> kCellDecoShift;
                    if (!have || d.kind < have) c = (c & ~kCellDecoMask) | (d.kind << kCellDecoShift) | kCellOverlay;
                });
            }
        }
        if (!s.last) continue;
        // What is said after the line, as far apart as it was, from two cells after what is shown.
        u32 first = ~0u;
        for (const GridNote& note : g.notes)
            if (note.row < 0 && note.line == s.line) first = std::min(first, note.col);
        for (const GridNote& note : g.notes) {
            if (note.row >= 0 || note.line != s.line) continue;
            const u64 at = u64(n) + 2 + (note.col - first);
            for (u32 k = 0; k < note.count && at + k < cols; ++k) row[at + k] = (row[at + k] & kCellSelected) | note.cells[k];
        }
    }
}

}  // namespace blit

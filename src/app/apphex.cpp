// The hex editor: "Open the file as hex" shows a file's bytes in a tab of
// their own, sixteen to a row (offset, the bytes in hex, the same as text),
// and the bytes are edited where they are: the hex digits overtyped (Vim's
// r and R), a byte added or taken out with its digits; saving writes the
// bytes back to the file (the text column is not read, and is made again).
// "Go to offset…" goes to a byte (0x1f0, 496, an expression), and "Lay a
// struct over the bytes…" reads the bytes at the cursor as a C struct, one
// typed (struct { u32 magic; u16 ver; }) or one the project declares (its
// name), and lists each field's offset, type and value in a tab beside; and
// draws its fields over the bytes themselves: each field's bytes (its hex
// digits and its characters in the text column) in an ink of their own, the
// fields taking turns, every other one on a tint; and after each row, the
// fields that start on it with their values, in the same inks, a column
// beside the rows. "Take the struct off the bytes" stops drawing it.
// Another tab's bytes of it are lit in the same way (hex_light: a message's
// values, appmessages.cpp).
#include <map>

#include "app.hpp"
#include "appbinary.hpp"
#include "appcommands.hpp"
#include "appterm.hpp"
#include "apphexdiff.hpp"
#include "scripthooks.hpp"
#include "calc.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "hexfind.hpp"
#include "hexrows.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "textbox.hpp"
#include "vim.hpp"

namespace blit {

struct HexEdit {
    std::string path;
    u64 struct_tab = 0;  // the tab the struct's fields are listed in
    std::string last_struct;
    // "Find bytes": what was typed last, its pattern (n and N go on with it
    // until another search is begun), the bytes the rows had at a revision.
    std::string last_find;
    HexPattern find;
    bool finding = false;
    std::string searched;  // (the text's own last search then: another since, and n is that one's)
    std::shared_ptr<const std::string> parsed;
    u64 parsed_rev = ~0ull;
    // The struct laid over the bytes (no fields: none), at which byte; and
    // what is drawn of it, worked out for a revision of the text and a font.
    StructLayout laid;
    u64 laid_at = 0;
    u64 laid_rev = ~0ull, laid_font = ~0ull;
    Highlights inks;              // each field's bytes in its ink
    u32 style_bits[4] = {};
    std::vector<GridDeco> tints;  // every other field's bytes on a tint (a run on each row it is on)
    struct Note {
        u64 line = 0;
        std::vector<u32> cells;
        std::string text;  // (the tests')
    };
    std::vector<Note> notes;      // after a row: the fields that start on it, name=value
    std::vector<GridDeco> view_decos[kMaxViews];
    std::vector<GridNote> view_notes[kMaxViews];
    // The bytes lit for another tab, and what is drawn of them in each view.
    HexLit lit;
    std::vector<u32> lit_cells;
    u64 lit_font = ~0ull;
    Highlights lit_inks[kMaxViews];
    // The first byte of each row: sixteen to a row as hex_rows makes them (at
    // the revision of the text that it made), else as they are counted.
    u64 made_rev = ~0ull, firsts_rev = ~0ull;
    std::vector<u64> firsts;  // (one more than there are lines: the bytes there are)
    u64 first(const Editor& ed, u64 line);
    u64 row_of(const Editor& ed, u64 byte);  // (a line past the last: it has no such byte)
};

namespace {

constexpr u64 kHexOpenMost = 64u << 20;
constexpr u64 kHexAtOnce = 1u << 20;  // (a file of this machine's no larger is read as it is opened: a few milliseconds)

// The byte the cursor is on: its row's first, and in the row by its column.
u64 hex_cursor_byte(HexEdit& h, const Editor& ed) {
    const u64 cur = ed.cursor(), line = ed.buf.line_of(cur), col = cur - ed.buf.line_start(line);
    u64 in = 0;
    while (in < 15 && hex_column(static_cast<size_t>(in + 1)) <= col) ++in;
    // (In the text column: the byte its character is of.)
    const std::string row = ed.buf.text(ed.buf.line_start(line), ed.line_end(line) - ed.buf.line_start(line));
    if (const size_t bar = row.find('|', hex_column(0)); bar != std::string::npos && col > bar) in = std::min<u64>(col - bar - 1, 15);
    return h.first(ed, line) + in;
}

// The cells of a row that its bytes [from, to) are in, in hex and in the text column.
struct HexCells {
    u32 hex0 = 0, hex1 = 0, text0 = 0, text1 = 0;  // (text1 0: the row has no text column)
};
HexCells hex_cells(std::string_view row, size_t from, size_t to) {
    HexCells c;
    c.hex0 = static_cast<u32>(hex_column(from)), c.hex1 = static_cast<u32>(hex_column(to - 1) + 2);
    if (const size_t bar = row.find('|', hex_column(0)); bar != std::string_view::npos) c.text0 = static_cast<u32>(bar + 1 + from), c.text1 = static_cast<u32>(bar + 1 + to);
    return c;
}

// The bytes lit, on the rows from `top` to `bottom`: each a run of cells,
// `value` false for those of its head.
struct LitRun {
    u64 line;
    HexCells cells;
    bool value;
};
std::vector<LitRun> hex_lit(HexEdit& h, const Editor& ed, u64 top, u64 bottom) {
    std::vector<LitRun> out;
    if (!h.lit.len) return out;
    const u64 end = h.lit.from + h.lit.len, value = h.lit.from + h.lit.head;
    for (u64 l = std::max(top, h.row_of(ed, h.lit.from)); l < bottom && l < ed.buf.line_count(); ++l) {
        const u64 first = h.first(ed, l), next = h.first(ed, l + 1);
        if (first >= end) break;
        const std::string row = ed.buf.text(ed.buf.line_start(l), ed.line_end(l) - ed.buf.line_start(l));
        for (const bool in_value : {false, true}) {
            const u64 lo = std::max(first, in_value ? value : h.lit.from), hi = std::min(next, in_value ? end : value);
            if (lo < hi) out.push_back({l, hex_cells(row, static_cast<size_t>(lo - first), static_cast<size_t>(hi - first)), in_value});
        }
    }
    return out;
}

// The struct laid over the hex view's bytes, as drawn: the rows read (as
// far as the struct goes) for where each of its bytes is, its fields' inks
// and tints there, and the notes after the rows.
void hex_lay(HexEdit& h, const Editor& ed, Font& font) {
    h.inks.clear();
    h.tints.clear();
    h.notes.clear();
    if (h.laid.fields.empty()) return;
    const u64 end = h.laid_at + h.laid.size;
    struct Row {
        u64 line, start, first;  // the line, where its text starts, its first byte
        size_t count;            // its bytes
        size_t bar;              // the text column's "|" (npos: none)
    };
    std::vector<Row> rows;
    std::string bytes, row;  // (the bytes up to the struct's end, for the values)
    u64 seen = 0;
    for (u64 l = 0; l < ed.buf.line_count() && seen < end; ++l) {
        const u64 ls = ed.buf.line_start(l);
        const std::string text = ed.buf.text(ls, ed.line_end(l) - ls);
        row.clear();
        if (!hex_parse_row(text, &row)) continue;
        if (seen + row.size() > h.laid_at) rows.push_back({l, ls, seen, row.size(), text.find('|', hex_column(0))});
        bytes += row;
        seen += row.size();
    }
    // Each field's runs: (start, end, ink) in the text, in order.
    struct Run {
        u64 from, to;
        u8 style;
    };
    std::vector<Run> runs;
    for (size_t i = 0; i < h.laid.fields.size(); ++i) {
        const StructField& f = h.laid.fields[i];
        const u64 a = h.laid_at + f.offset, b = a + static_cast<u64>(f.size) * f.count;
        const u8 style = static_cast<u8>(1 + i % 2);
        for (const Row& r : rows) {
            const u64 lo = std::max(a, r.first), hi = std::min(b, r.first + r.count);
            if (lo >= hi) continue;
            const size_t j0 = static_cast<size_t>(lo - r.first), j1 = static_cast<size_t>(hi - r.first);
            const u32 c0 = static_cast<u32>(hex_column(j0)), c1 = static_cast<u32>(hex_column(j1 - 1) + 2);
            runs.push_back({r.start + c0, r.start + c1, style});
            if (i % 2 == 0) h.tints.push_back({r.line, c0, c1, kDecoMatch});
            if (r.bar != std::string::npos) {
                const u32 t0 = static_cast<u32>(r.bar + 1 + j0), t1 = static_cast<u32>(r.bar + 1 + j1);
                runs.push_back({r.start + t0, r.start + t1, style});
                if (i % 2 == 0) h.tints.push_back({r.line, t0, t1, kDecoMatch});
            }
        }
        // (Its name and value after the row it starts on.)
        const auto on = std::ranges::find_if(rows, [&](const Row& r) { return a >= r.first && a < r.first + r.count; });
        if (on == rows.end()) continue;
        std::string said = f.name + "=" + (b > bytes.size() ? std::string("(past the end)") : struct_value(f, reinterpret_cast<const u8*>(bytes.data()) + a, h.laid.big_endian));
        // (0x2a, not 0x2a (42): the list beside has both; an array's {0x46, 0x00, …} so too)
        for (size_t cut = said.find(" ("); cut != std::string::npos; cut = said.find(" (", cut)) {
            const size_t close = said.find(')', cut);
            if (close == std::string::npos) break;
            const std::string_view in = std::string_view(said).substr(cut + 2, close - cut - 2);
            if (!in.empty() && in.find_first_not_of("-0123456789.e+") == std::string_view::npos) said.erase(cut, close + 1 - cut);
            else cut = close;
        }
        if (h.notes.empty() || h.notes.back().line != on->line) h.notes.push_back({on->line, {}, {}});
        HexEdit::Note& n = h.notes.back();
        const u32 ink = i % 2 == 0 ? kInkAccent : kInkAdded;
        TextBox box;
        box.resize(static_cast<u32>(said.size()) + (n.cells.empty() ? 0 : 2), 1);
        box.put(font, 0, n.cells.empty() ? 0 : 2, said, ink);
        n.cells.insert(n.cells.end(), box.cells.begin(), box.cells.end());
        n.text += (n.text.empty() ? "" : "  ") + said;
    }
    std::ranges::sort(runs, {}, &Run::from);
    if (runs.empty()) return;
    h.inks.base = 0;
    h.inks.end = ed.buf.size();
    for (const Run& r : runs) {
        if (!h.inks.off.empty() && h.inks.off.back() == r.from) h.inks.off.pop_back(), h.inks.style.pop_back();
        h.inks.off.push_back(static_cast<u32>(r.from));
        h.inks.style.push_back(r.style);
        h.inks.off.push_back(static_cast<u32>(r.to));
        h.inks.style.push_back(0);
    }
    h.inks.seal();
    h.style_bits[1] = kInkAccent << kCellInkShift;
    h.style_bits[2] = kInkAdded << kCellInkShift;
}

}  // namespace

u64 HexEdit::first(const Editor& ed, u64 line) {
    if (ed.revision() == made_rev) {
        if (line < ed.buf.line_count()) return line * 16;
        const u64 last = ed.buf.line_count() - 1;
        std::string row;
        hex_parse_row(ed.buf.text(ed.buf.line_start(last), ed.line_end(last) - ed.buf.line_start(last)), &row);
        return last * 16 + row.size();
    }
    if (ed.revision() != firsts_rev) {
        firsts_rev = ed.revision();
        firsts.assign(1, 0);
        std::string row;
        for (u64 l = 0; l < ed.buf.line_count(); ++l) {
            row.clear();
            const u64 ls = ed.buf.line_start(l);
            hex_parse_row(ed.buf.text(ls, ed.line_end(l) - ls), &row);
            firsts.push_back(firsts.back() + row.size());
        }
    }
    return firsts[std::min<size_t>(line, firsts.size() - 1)];
}

u64 HexEdit::row_of(const Editor& ed, u64 byte) {
    const u64 lines = ed.buf.line_count();
    if (byte >= first(ed, lines)) return lines;
    if (ed.revision() == made_rev) return byte / 16;
    return static_cast<u64>(std::ranges::upper_bound(firsts, byte) - firsts.begin()) - 1;
}

// Each hex view on show with a struct laid over it: its fields drawn over
// the bytes, and the notes after the rows.
void App::hex_marks(FrameDesc& fd) {
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        Doc* d = find_doc(g.doc);
        if (!d || !d->hex || (d->hex->laid.fields.empty() && !d->hex->lit.len)) continue;
        HexEdit& h = *d->hex;
        if (h.laid_rev != d->ed.revision() || h.laid_font != font_->generation()) {
            hex_lay(h, d->ed, *font_);
            h.laid_rev = d->ed.revision();
            h.laid_font = font_->generation();
        }
        if (!h.inks.empty() && !g.highlights) {
            g.highlights = &h.inks;
            g.style_bits = h.style_bits;
        }
        std::vector<GridDeco>& decos = h.view_decos[vi];
        decos.assign(g.decos.begin(), g.decos.end());
        for (const GridDeco& t : h.tints)
            if (t.line >= g.top_line && t.line < g.bottom()) decos.push_back(t);
        const std::vector<LitRun> lit = hex_lit(h, d->ed, g.top_line, g.bottom());
        for (const LitRun& r : lit) {
            decos.push_back({r.line, r.cells.hex0, r.cells.hex1, kDecoMatch});
            if (r.cells.text1) decos.push_back({r.line, r.cells.text0, r.cells.text1, kDecoMatch});
        }
        g.decos = decos;
        if (!lit.empty() && !g.highlights) {
            Highlights& inks = h.lit_inks[vi];
            inks.clear();
            inks.end = d->ed.buf.size();
            auto ink = [&](u64 from, u64 to) {
                inks.off.push_back(static_cast<u32>(from)), inks.style.push_back(1);
                inks.off.push_back(static_cast<u32>(to)), inks.style.push_back(0);
            };
            for (const LitRun& r : lit) {
                if (!r.value) continue;
                const u64 start = d->ed.buf.line_start(r.line);
                ink(start + r.cells.hex0, start + r.cells.hex1);
                if (r.cells.text1) ink(start + r.cells.text0, start + r.cells.text1);
            }
            inks.seal();
            h.style_bits[1] = kInkAccent << kCellInkShift;
            if (!inks.empty()) g.highlights = &inks, g.style_bits = h.style_bits;
        }
        fd.views[vi].match_radius = look().match;
        std::vector<GridNote>& notes = h.view_notes[vi];
        notes.assign(g.notes.begin(), g.notes.end());
        if (h.lit.len && !h.lit.note.empty()) {
            if (h.lit_font != font_->generation()) {
                h.lit_font = font_->generation();
                TextBox box;
                box.resize(static_cast<u32>(h.lit.note.size()), 1);
                box.put(*font_, 0, 0, h.lit.note, kInkMuted);
                h.lit_cells = box.cells;
            }
            const u64 l = h.row_of(d->ed, h.lit.from);
            if (l >= g.top_line && l < g.bottom() && l < d->ed.buf.line_count() && std::ranges::none_of(h.notes, [&](const HexEdit::Note& n) { return n.line == l; }))
                notes.push_back({l, d->ed.col_between(d->ed.buf.line_start(l), d->ed.line_end(l)) + 2, h.lit_cells.data(), static_cast<u32>(h.lit_cells.size())});
        }
        for (const HexEdit::Note& n : h.notes) {
            if (n.line < g.top_line || n.line >= g.bottom() || n.line >= d->ed.buf.line_count()) continue;
            const u64 start = d->ed.buf.line_start(n.line), stop = d->ed.line_end(n.line);
            notes.push_back({n.line, d->ed.col_between(start, stop) + 2, n.cells.data(), static_cast<u32>(n.cells.size())});
        }
        g.notes = notes;
    }
}

// For the tests: the struct drawn over the hex view in front, a row at a
// time: "LINE: name@COL0-COL1 ..." (tinted ones starred), then the note; and
// the bytes lit for another tab: "lit LINE:COL0-COL1/TEXT0-TEXT1" a row (a
// head's in brackets), then the note.
std::string App::hex_overlay_dump() {
    Doc* d = pane_->doc;
    if (!d->hex) return "not a hex view";
    HexEdit& h = *d->hex;
    if (h.lit.len) {
        std::string out = "lit";
        for (const LitRun& r : hex_lit(h, d->ed, 0, d->ed.buf.line_count())) {
            const std::string run = std::to_string(r.line + 1) + ":" + std::to_string(r.cells.hex0) + "-" + std::to_string(r.cells.hex1) + "/" + std::to_string(r.cells.text0) + "-" + std::to_string(r.cells.text1);
            out += r.value ? " " + run : " (" + run + ")";
        }
        return out + " :: " + h.lit.note;
    }
    if (h.laid.fields.empty()) return "no struct laid over it";
    hex_lay(h, d->ed, *font_);
    h.laid_rev = d->ed.revision();
    h.laid_font = font_->generation();
    std::string out;
    std::map<u64, std::string> lines;
    for (size_t i = 0; i < h.inks.size(); ++i) {
        if (!h.inks.style[i]) continue;
        const u64 at = h.inks.at(i), to = i + 1 < h.inks.size() ? h.inks.at(i + 1) : d->ed.buf.size();
        const u64 line = d->ed.buf.line_of(at), ls = d->ed.buf.line_start(line);
        const bool tinted = std::ranges::any_of(h.tints, [&](const GridDeco& t) { return t.line == line && t.col0 == at - ls; });
        lines[line] += " " + std::to_string(h.inks.style[i]) + "@" + std::to_string(at - ls) + "-" + std::to_string(to - ls) + (tinted ? "*" : "");
    }
    for (const HexEdit::Note& n : h.notes) lines[n.line] += " :: " + n.text;
    for (const auto& [line, text] : lines) out += (out.empty() ? "" : " | ") + std::to_string(line + 1) + ":" + text;
    return out;
}

void App::hex_unlay() {
    Doc& d = *pane_->doc;
    if (!d.hex || d.hex->laid.fields.empty()) return notify("No struct laid over the bytes here");
    d.hex->laid = {};
    d.hex->laid_rev = ~0ull;
    d.hex->inks.clear();
    d.hex->tints.clear();
    d.hex->notes.clear();
    dirty_ = true;
}

App::HexRead App::hex_read(const std::string& path, std::stop_token stop) {
    HexRead r;
    std::string bytes;
    r.stamp = hex_stamp(path);  // (before its bytes: written since, it is seen to have changed)
    if (!fs_read_whole(path, &bytes, &r.why, kHexOpenMost, stop)) return r;
    r.rows = hex_rows(bytes);
    if (!r.rows.empty() && r.rows.back() == '\n') r.rows.pop_back();
    r.read = true;
    return r;
}

void App::hex_fill(Doc& d, const std::string& path, const HexRead& r) {
    d.hex = std::make_shared<HexEdit>();
    d.hex->path = path;
    d.ed.open_bytes({}, r.rows);
    d.ed.mark_saved();
    d.hex->made_rev = d.ed.revision();
    d.ed.move_to(hex_column(0), false);
    d.no_numbers = true;
    d.lang = "-";
    d.disk_stamp = r.stamp;
    d.read_only = false;
    dirty_ = true;
}

void App::hex_open(const std::string& want, i64 offset, std::function<void(bool)> then) {
    std::string path = want.empty() ? pane_->doc->ed.path : want;
    if (path.empty() && pane_->doc->hex) path = pane_->doc->hex->path;
    if (path.empty()) return notify("Open as hex: the tab in front has no file");
    path = plain_path(full_path(path));
    const auto show = [this](u64 id) {
        Pane* where = nullptr;
        size_t at = 0;
        if (!find_doc(id, &where, &at)) return false;
        focus_pane(where);
        tab_show(at);
        return true;
    };
    if (const Doc* open = hex_doc(path)) {  // (open already: to its tab)
        show(open->id);
        if (offset >= 0) hex_to(static_cast<u64>(offset));
        if (then) then(true);
        return;
    }
    const auto coming = std::ranges::find(hex_coming_, path, &HexComing::path);
    if (coming != hex_coming_.end() && show(coming->doc)) {  // (on its way: its tab)
        if (offset >= 0) coming->offset = offset;
        if (then) coming->then.push_back(std::move(then));
        return;
    }
    const auto cannot = [path](const std::string& why) { return "Cannot read " + path + (why.empty() ? "" : ": " + why); };
    const auto add = [this, path] {
        Doc* d = add_doc(pane_->tab + 1);
        d->title = "Hex: " + std::string(base_name(path));
        return d;
    };
    SDL_PathInfo info;
    if (!is_remote(path) && (!SDL_GetPathInfo(path.c_str(), &info) || info.size <= kHexAtOnce)) {
        const HexRead r = hex_read(path, {});
        if (!r.read) {
            notify(cannot(r.why), 1);
            if (then) then(false);
            return;
        }
        hex_fill(*add(), path, r);
        tab_show(pane_->tab + 1);
        if (cfg_.modal) vim_attach();
        if (offset >= 0) hex_to(static_cast<u64>(offset));
        if (then) then(true);
        return;
    }
    // (No hex view until its bytes are here: what is saved then is them.)
    Doc* d = add();
    d->ed.open_bytes({}, "Reading " + std::string(base_name(path)) + "\u2026");
    d->ed.mark_saved();
    d->read_only = d->no_numbers = true;
    d->lang = "-";
    HexComing& now = hex_coming_.emplace_back();
    now.path = path, now.doc = d->id, now.offset = offset;
    if (then) now.then.push_back(std::move(then));
    tab_show(pane_->tab + 1);
    dirty_ = true;
    cpp_job([path, cannot, id = d->id](std::stop_token stop) -> std::function<void(App&)> {
        return [path, cannot, id, r = std::make_shared<const HexRead>(hex_read(path, stop))](App& a) {
            const auto it = std::ranges::find(a.hex_coming_, id, &HexComing::doc);
            if (it == a.hex_coming_.end()) return;
            const HexComing asked = std::move(*it);
            a.hex_coming_.erase(it);
            Pane* where = nullptr;
            size_t at = 0;
            Doc* tab = a.find_doc(id, &where, &at);
            if (tab && r->read) {
                a.hex_fill(*tab, path, *r);
                const bool front = a.pane_ == where && a.pane_->doc == tab;
                if (front && a.cfg_.modal) a.vim_attach();
                if (front) {
                    if (asked.offset >= 0) a.hex_to(static_cast<u64>(asked.offset));
                } else if (asked.offset >= 0) {  // (another tab in front meanwhile, which stays there)
                    const u64 line = std::min(tab->hex->row_of(tab->ed, static_cast<u64>(asked.offset)), tab->ed.buf.line_count() - 1);
                    tab->ed.move_to(tab->ed.buf.line_start(line) + hex_column(static_cast<size_t>(static_cast<u64>(asked.offset) % 16)), false);
                }
            } else if (tab) {
                a.notify(cannot(r->why), 1);
                Pane* const keys = a.pane_;
                a.pane_ = where;
                a.tab_close(at, true);
                if (std::ranges::any_of(a.panes_, [&](const std::unique_ptr<Pane>& q) { return q.get() == keys; })) a.pane_ = keys;
            }
            for (const auto& told : asked.then) told(tab && r->read);
        };
    });
}

// (A hex view writes the file it was opened from.)
const std::string& App::file_of(const Doc& d) { return d.hex ? d.hex->path : d.address(); }
std::string App::asked_name(const Doc& d) { return d.given.empty() && has_file(d) ? std::string(base_name(file_of(d))) : d.title; }

i64 App::hex_stamp(const std::string& path) {
    if (is_remote(path)) {
        std::string there;
        RemoteStat st;
        const std::shared_ptr<Remote> r = remote_for(path, &there);
        return r && r->stat(there, &st) && st.kind == 1 ? st.modified_ns : 0;
    }
    SDL_PathInfo info;
    return SDL_GetPathInfo(path.c_str(), &info) ? static_cast<i64>(info.modify_time) : 0;
}

// Its rows made of the file as it is now (one step, to undo).
void App::hex_reread(Doc& d) {
    std::string bytes, why;
    if (!fs_read_whole(d.hex->path, &bytes, &why, kHexOpenMost, {})) return notify("Cannot read " + d.hex->path + (why.empty() ? "" : ": " + why), 1);
    std::string rows = hex_rows(bytes);
    if (!rows.empty() && rows.back() == '\n') rows.pop_back();
    const Editor::Caret was = d.ed.caret();
    d.ed.begin_group();
    d.ed.replace(0, d.ed.buf.size(), rows);
    d.ed.end_group();
    d.ed.set_caret(was);
    d.ed.mark_saved();
    d.disk_moved = false;
    dirty_ = true;
}

bool App::hex_save(Doc& d, std::string* err) {
    std::string bytes;
    if (!hex_parse(d.ed.buf.text(0, d.ed.buf.size()), &bytes, err)) return false;
    if (!fs_write(d.hex->path, bytes, err)) {
        if (!is_remote(d.hex->path)) *err = "cannot save: " + d.hex->path + " (" + *err + ")";
        return false;
    }
    // The rows made again where they differ (offsets after a byte added or
    // taken out, the text column), as a step of their own to undo.
    std::string rows = hex_rows(bytes);
    if (!rows.empty() && rows.back() == '\n') rows.pop_back();
    if (rows != d.ed.buf.text(0, d.ed.buf.size())) {
        const Editor::Caret was = d.ed.caret();
        d.ed.begin_group();
        d.ed.replace(0, d.ed.buf.size(), rows);
        d.ed.end_group();
        d.ed.set_caret(was);
    }
    d.ed.mark_saved();
    d.hex->made_rev = d.ed.revision();
    d.disk_stamp = hex_stamp(d.hex->path);
    d.disk_moved = d.gone = false;
    // (A tab with the file's text open: read again, as a change on disk is.)
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& o : p->docs)
            if (!o->hex && !o->ed.path.empty() && full_path(o->ed.path) == d.hex->path && !o->ed.modified()) {
                reread(*p, *o, nullptr);
                if (!is_remote(o->ed.path)) o->disk_stamp = d.disk_stamp;
            }
    return true;
}

void App::hex_goto() {
    if (!pane_->doc->hex) return notify("Go to offset: the tab in front is not a hex view (Open the file as hex)");
    const u64 id = pane_->doc->id;
    find_choose(kFindInput, "Go to offset", {}, [this, id](const std::string& typed) {
        Doc* d = find_doc(id);
        if (!d) return;
        CalcValue v;
        std::string why;
        if (!calc_eval(typed, &v, &why) || v.is_float || v.i < 0) return notify("Go to offset: " + (why.empty() ? "an offset is a whole number" : why), 1);
        Pane* where = nullptr;
        size_t at = 0;
        find_doc(id, &where, &at);
        focus_pane(where);
        tab_show(at);
        hex_to(static_cast<u64>(v.i));
    });
}

// The cursor put on a byte of the hex view in front.
void App::hex_to(u64 want) {
    Editor& ed = pane_->doc->ed;
    HexEdit& h = *pane_->doc->hex;
    const u64 line = h.row_of(ed, want);
    if (line >= ed.buf.line_count()) return notify("Go to offset: the file has " + std::to_string(h.first(ed, line)) + " bytes", 1);
    ed.move_to(ed.buf.line_start(line) + hex_column(static_cast<size_t>(want - h.first(ed, line))), false);
    if (cfg_.modal) vim_attach();
    scroll_to_cursor();
    dirty_ = true;
}

// "Find bytes in the hex view…": what hexfind.hpp reads, looked for in the
// bytes themselves (so across the rows, as the text's own search is not).
void App::hex_find() {
    Doc& d = *pane_->doc;
    if (!d.hex) return notify("Find bytes: the tab in front is not a hex view (Open the file as hex)");
    find_choose(kFindInput, "Find bytes (7f 45 ?? 46, or \"text\")", d.hex->last_find, [this, id = d.id](const std::string& typed) {
        Pane* where = nullptr;
        size_t at = 0;
        const Doc* const now = find_doc(id, &where, &at);
        if (!now || !now->hex || typed.empty()) return;
        HexPattern p;
        std::string why;
        if (!hex_pattern_parse(typed, &p, &why)) return notify("Find bytes: " + why, 1);
        focus_pane(where);
        tab_show(at);
        now->hex->last_find = typed, now->hex->find = std::move(p);
        hex_find_go(id, false, true);
    });
}

void App::hex_find_again(bool back) {
    const Doc& d = *pane_->doc;
    if (!d.hex) return notify("Find bytes: the tab in front is not a hex view (Open the file as hex)");
    if (d.hex->last_find.empty()) return hex_find();
    hex_find_go(d.id, back, false);
}

// The next place (from the cursor's byte itself for a new search), its bytes
// read from the rows on a worker where they have changed since the last time.
void App::hex_find_go(u64 id, bool back, bool fresh) {
    Doc* const d = find_doc(id);
    if (!d || !d->hex) return;
    HexEdit& h = *d->hex;
    h.finding = true, h.searched = vim_->searched().text;
    if (h.parsed && h.parsed_rev == d->ed.revision()) return hex_found(id, back, fresh);
    cpp_job([id, back, fresh, rev = d->ed.revision(), rows = d->ed.buf.text(0, d->ed.buf.size())](std::stop_token) -> std::function<void(App&)> {
        auto bytes = std::make_shared<std::string>();
        std::string why;
        const bool ok = hex_parse(rows, bytes.get(), &why);
        return [id, back, fresh, rev, bytes, ok, why](App& app) {
            Doc* const now = app.find_doc(id);
            if (!now || !now->hex) return;
            if (!ok) return app.notify("Find bytes: " + why, 1);
            if (now->ed.revision() != rev) return app.hex_find_go(id, back, fresh);  // (edited since)
            now->hex->parsed = bytes, now->hex->parsed_rev = rev;
            app.hex_found(id, back, fresh);
        };
    });
}

void App::hex_found(u64 id, bool back, bool fresh) {
    Doc* const d = find_doc(id);
    HexEdit& h = *d->hex;
    const std::string& in = *h.parsed;
    const u64 at = hex_cursor_byte(h, d->ed);
    bool around = false;
    // (Asked again for what the cursor is on already: the next one.)
    const bool on_it = h.lit.len == h.find.bytes.size() && h.lit.from == at;
    u64 found = fresh && !on_it ? hex_pattern_find(in, h.find, at) : ~0ull;
    if (found == ~0ull) found = hex_pattern_next(in, h.find, at, back, &around);
    if (found == ~0ull) return notify("Not found: " + h.last_find, 1);
    hex_light(id, {found, h.find.bytes.size(), 0, {}}, true);
    char where[32];
    std::snprintf(where, sizeof where, "0x%llx", static_cast<unsigned long long>(found));
    notify("Found at " + std::string(where) + (!around ? "" : back ? " (searched on from the end)" : " (searched on from the start)"));
}

// n and N after "Find bytes": the next and the one before, until a search of
// the text itself is begun (/ ? * #), whose they then are again.
bool App::hex_key(const SDL_KeyboardEvent& k) {
    const Doc& d = *pane_->doc;
    if (!d.hex || !d.hex->finding || !cfg_.modal || vim_->mode() != Vim::kNormal || vim_->pending() || !vim_->showcmd().empty() || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    if (k.key == SDLK_SLASH || (shift && (k.key == SDLK_8 || k.key == SDLK_3))) return d.hex->finding = false;
    if (k.key != SDLK_N) return false;
    if (vim_->searched().text != d.hex->searched) return d.hex->finding = false;
    hex_find_again(shift);
    terms().drop_text();
    return true;
}

Doc* App::hex_doc(const std::string& path) {
    const std::string full = full_path(path);
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs)
            if (d->hex && d->hex->path == full) return d.get();
    return nullptr;
}
std::string App::hex_file(u64 doc) {
    const Doc* d = find_doc(doc);
    return d && d->hex ? d->hex->path : std::string();
}
u64 App::hex_cursor(u64 doc) {
    const Doc* d = find_doc(doc);
    return d && d->hex ? hex_cursor_byte(*d->hex, d->ed) : 0;
}

void App::hex_light(u64 doc, const HexLit& lit, bool go) {
    Pane* where = nullptr;
    Doc* d = find_doc(doc, &where);
    if (!d || !d->hex) return;
    HexEdit& h = *d->hex;
    h.lit = lit;
    h.lit_font = ~0ull;
    dirty_ = true;
    const u64 line = h.row_of(d->ed, lit.from);
    if (!go || !lit.len || line >= d->ed.buf.line_count()) return;
    d->ed.move_to(d->ed.buf.line_start(line) + hex_column(static_cast<size_t>(lit.from - h.first(d->ed, line))), false);
    if (where->doc != d) return;
    Pane* const keep = pane_;
    pane_ = where;
    scroll_to_cursor();
    pane_ = keep;
}

// A struct typed ("struct { u32 magic; u16 ver; }", or a name, "big" after
// either to read it big-endian) laid out: a name is looked for in the tabs
// open, then the project's sources (or `near`'s folder with no project).
// `then` is given it at once, or once a worker has looked through the project.
void App::struct_layout(const std::string& spec, const std::string& near, std::function<void(const StructLayout* s, const std::string& why)> then) {
    const auto parsed = [then](const std::string& decl) {
        StructLayout s;
        std::string why;
        if (struct_parse(decl, &s, &why)) then(&s, {});
        else then(nullptr, "The struct: " + why);
    };
    if (spec.find('{') != std::string::npos) return parsed(spec);
    // A name: where the project (or a tab open) declares it.
    std::string name = spec;
    while (!name.empty() && name.back() == ' ') name.pop_back();
    const std::string big = name.ends_with(" big") ? " big" : "";  // ("hdr big": read big-endian)
    name.resize(name.size() - big.size());
    if (name.starts_with("struct ")) name.erase(0, 7);
    while (!name.empty() && name.back() == ' ') name.pop_back();
    const std::string none = "No struct " + name + " in the project or the tabs open";
    if (name.empty()) return then(nullptr, none);
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& o : p->docs)
            if (!o->hex && !o->ed.path.empty() && o->ed.buf.size() < (4u << 20)) {
                const std::string text = o->ed.buf.text(0, o->ed.buf.size());
                if (const std::string_view found = struct_find(text, name); !found.empty()) return parsed(std::string(found) + big);
            }
    // (then the project's sources, or the folder of the file when there is no project)
    const std::string* root = panel_root();
    const std::string where = root ? *root : near;
    if (where.empty()) return then(nullptr, none);
    cpp_job([where, name, big, none, parsed, then](std::stop_token stop) -> std::function<void(App&)> {
        std::string found;
        for (const std::string& f : files_under_with(where, {".h", ".hpp", ".hh", ".c", ".cpp", ".cc"}, 8, 4000, struct_find_regex(name))) {
            std::string text;
            if (stop.stop_requested()) return {};
            if (!fs_read(f, &text, 2u << 20) || text.find(name) == std::string::npos) continue;
            found = std::string(struct_find(text, name));
            if (!found.empty()) break;
        }
        return [found, big, none, parsed, then](App&) {
            if (found.empty()) then(nullptr, none);
            else parsed(found + big);
        };
    });
}

void App::hex_struct(const std::string& spec) {
    Doc& d = *pane_->doc;
    if (!d.hex) return notify("Lay a struct over the bytes: the tab in front is not a hex view (Open the file as hex)");
    if (spec.empty()) {
        const u64 id = d.id;
        return find_choose(kFindInput, "Struct (its name, or struct { u32 magic; u16 ver; })", d.hex->last_struct, [this, id](const std::string& typed) {
            Pane* where = nullptr;
            size_t at = 0;
            if (!find_doc(id, &where, &at) || typed.empty()) return;
            focus_pane(where);
            tab_show(at);
            hex_struct(typed);
        });
    }
    d.hex->last_struct = spec;
    struct_layout(spec, parent_of(d.hex->path), [this, id = d.id, at = hex_cursor_byte(*d.hex, d.ed)](const StructLayout* s, const std::string& why) {
        if (!s) return notify(why, 1);
        hex_struct_lay(id, at, *s);
    });
}

// The struct laid over a hex view's bytes from one of them, and its fields in a tab beside.
void App::hex_struct_lay(u64 doc, u64 at, const StructLayout& s) {
    Pane* hex_pane = nullptr;
    Doc* const found = find_doc(doc, &hex_pane);
    if (!found || !found->hex) return;  // (closed while the struct was looked for)
    Doc& d = *found;
    std::string bytes, why;
    if (!hex_parse(d.ed.buf.text(0, d.ed.buf.size()), &bytes, &why)) return notify(why, 1);
    std::string text;
    char head[160];
    std::snprintf(head, sizeof head, "%s at 0x%llx (%llu bytes%s%s)\n", s.name.empty() ? "struct" : ("struct " + s.name).c_str(), static_cast<unsigned long long>(at),
                  static_cast<unsigned long long>(s.size), s.packed ? ", packed" : "", s.big_endian ? ", big-endian" : "");
    text += head;
    std::vector<u32> off{0};
    std::vector<u8> style{3};
    size_t name_w = 4, type_w = 4;
    for (const StructField& f : s.fields) name_w = std::max(name_w, f.name.size()), type_w = std::max(type_w, f.type.size());
    for (const StructField& f : s.fields) {
        const u64 where = at + f.offset, len = static_cast<u64>(f.size) * f.count;
        std::snprintf(head, sizeof head, "+0x%04llx  %-*s  %-*s  ", static_cast<unsigned long long>(f.offset), static_cast<int>(type_w), f.type.c_str(), static_cast<int>(name_w), f.name.c_str());
        std::string line = head;
        if (where + len > bytes.size()) line += "(past the end of the file)";
        else line += struct_value(f, reinterpret_cast<const u8*>(bytes.data()) + where, s.big_endian);
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(4);
        off.push_back(static_cast<u32>(text.size() + 9));
        style.push_back(0);
        text += line + "\n";
    }
    // Drawn over the bytes too, from that byte, as the text changes.
    d.hex->laid = s;
    d.hex->laid_at = at;
    d.hex->laid_rev = ~0ull;
    // In a tab beside the hex view: the one it had, or a split to the right.
    const bool front = pane_ == hex_pane;  // (else another pane has been gone to since: it keeps the focus)
    Doc* tab = d.hex->struct_tab ? find_doc(d.hex->struct_tab) : nullptr;
    if (!tab) {
        Pane* side = split_pane(hex_pane, kEdgeRight);
        if (!side) side = hex_pane;
        Pane* const keep = pane_;
        pane_ = side;
        tab = add_doc(side->docs.empty() ? 0 : side->tab + 1);
        tab->title = "Struct over " + std::string(base_name(d.hex->path));
        tab->read_only = true;
        d.hex->struct_tab = tab->id;
        size_t i = 0;
        find_doc(tab->id, nullptr, &i);
        tab_show(i);
        pane_ = keep;
    }
    view_tab_fill(*tab, std::move(text), std::move(off), std::move(style), 0, 0);
    if (front) focus_pane(hex_pane);
    pick_theme();
    dirty_ = true;
}

BLIT_COMMANDS(Hex, 560) {
    cmds.own("Compare the bytes with another file\xE2\x80\xA6", {}, [this] { hexdiffs().pick(true); });
    cmds.own("Compare with another file\xE2\x80\xA6", {}, [this] { hexdiffs().pick(false); });
    cmds.own("Open the file as hex", {}, [this] {
        if (!binary().hex()) hex_open({});  // (a program's, a library's: the binary inspector's Hex tab, whose e leads here)
    });
    cmds.own("Go to an offset in the hex view\xE2\x80\xA6", {}, [this] {
        if (!binary().hex_go()) hex_goto();
    }).needs |= kNeedHex;
    cmds.own("Find bytes in the hex view\xE2\x80\xA6", {}, [this] {
        if (!binary().hex_find('f')) hex_find();
    }).needs |= kNeedHex;
    cmds.own("Find the next bytes in the hex view", {}, [this] {
        if (!binary().hex_find('.')) hex_find_again(false);
    }).needs |= kNeedHex;
    cmds.own("Find the previous bytes in the hex view", {}, [this] {
        if (!binary().hex_find(',')) hex_find_again(true);
    }).needs |= kNeedHex;
    cmds.own("Lay a C struct over the bytes\xE2\x80\xA6", {}, [this] {
        if (!binary().hex_lay()) hex_struct({});
    }).needs |= kNeedHex;
    cmds.own("Take the struct off the bytes", {}, [this] {
        if (!binary().hex_unlay()) hex_unlay();
    }).needs |= kNeedHex;
}

}  // namespace blit

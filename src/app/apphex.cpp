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
// What a struct's fields and the bytes are as values is bytevalues.hpp's,
// as in the binary inspector: the hover over a byte has the numbers and the
// time it begins, and ~ reads all of it in the other byte order.
// Another tab's bytes of it are lit in the same way (hex_light: a message's
// values, appmessages.cpp).
#include <map>

#include "app.hpp"
#include "appbinary.hpp"
#include "appcommands.hpp"
#include "appdebugdata.hpp"
#include "appfloats.hpp"
#include "applsp.hpp"
#include "appterm.hpp"
#include "apphex.hpp"
#include "apphexdiff.hpp"
#include "bytevalues.hpp"
#include "scripthooks.hpp"
#include "calc.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "hexfind.hpp"
#include "hexindex.hpp"
#include "hexrows.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "strutil.hpp"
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
    u64 laid_at = 0, laid_most = ~0ull;  // (and how many bytes from there it reads: a selection's are not the whole file's)
    bool big = false;                    // the order the bytes are read in (the struct's too)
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
    HexRowIndex rows;  // (which byte each row starts at, as the rows are edited)
};

namespace {

constexpr u64 kHexOpenMost = 64u << 20;
constexpr u64 kHexAtOnce = 1u << 20;  // (a file of this machine's no larger is read as it is opened: a few milliseconds)

// The byte a place in the text is of: its row's first, and in the row by its
// column. `on`: it is on the byte's own digits or character.
u64 hex_byte_at(HexEdit& h, const Editor& ed, u64 off, bool* on = nullptr) {
    const u64 line = ed.buf.line_of(off), col = off - ed.buf.line_start(line);
    u64 in = 0;
    while (in < 15 && hex_column(static_cast<size_t>(in + 1)) <= col) ++in;
    // (In the text column: the byte its character is of.)
    const std::string row = ed.buf.text(ed.buf.line_start(line), ed.line_end(line) - ed.buf.line_start(line));
    const size_t bar = row.find('|', hex_column(0));
    const bool text = bar != std::string::npos && col > bar;
    if (text) in = std::min<u64>(col - bar - 1, 15);
    if (on) *on = text ? col - bar - 1 == in : col >= hex_column(static_cast<size_t>(in)) && col < hex_column(static_cast<size_t>(in)) + 2;
    return h.rows.first(ed.buf, line) + in;
}
u64 hex_cursor_byte(HexEdit& h, const Editor& ed) { return hex_byte_at(h, ed, ed.cursor()); }

// As many of the bytes [at, at + most) as the rows have.
std::string hex_bytes_from(HexEdit& h, const Editor& ed, u64 at, u64 most) {
    std::string bytes;
    u64 line = h.rows.row_of(ed.buf, at);
    if (line >= ed.buf.line_count()) return bytes;
    const u64 skip = at - h.rows.first(ed.buf, line);
    for (; line < ed.buf.line_count() && bytes.size() < skip + most; ++line)
        if (const u64 start = ed.buf.line_start(line); !hex_parse_row(ed.buf.text(start, ed.line_end(line) - start), &bytes)) break;
    if (skip >= bytes.size()) return {};
    return bytes.substr(static_cast<size_t>(skip), static_cast<size_t>(most));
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
    for (u64 l = std::max(top, h.rows.row_of(ed.buf, h.lit.from)); l < bottom && l < ed.buf.line_count(); ++l) {
        const u64 first = h.rows.first(ed.buf, l), next = h.rows.first(ed.buf, l + 1);
        if (first >= end) break;
        const std::string row = ed.buf.text(ed.buf.line_start(l), ed.line_end(l) - ed.buf.line_start(l));
        for (const bool in_value : {false, true}) {
            const u64 lo = std::max(first, in_value ? value : h.lit.from), hi = std::min(next, in_value ? end : value);
            if (lo < hi) out.push_back({l, hex_cells(row, static_cast<size_t>(lo - first), static_cast<size_t>(hi - first)), in_value});
        }
    }
    return out;
}

// The struct laid over the hex view's bytes, as drawn: the rows it is on
// read for where each of its bytes is, its fields' inks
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
    std::string bytes, row;  // (theirs, for the values)
    const u64 top = h.rows.row_of(ed.buf, h.laid_at), base = h.rows.first(ed.buf, top);
    for (u64 l = top; l < ed.buf.line_count() && base + bytes.size() < end; ++l) {
        const u64 ls = ed.buf.line_start(l);
        const std::string text = ed.buf.text(ls, ed.line_end(l) - ls);
        row.clear();
        hex_parse_row(text, &row);  // (one half typed: the bytes before what is wrong, as h.rows counts them)
        rows.push_back({l, ls, base + bytes.size(), row.size(), text.find('|', hex_column(0))});
        bytes += row;
    }
    const std::string_view under = h.laid_at - base > bytes.size() ? std::string_view() : std::string_view(bytes).substr(static_cast<size_t>(h.laid_at - base)).substr(0, static_cast<size_t>(h.laid_most));
    // The fields' runs: (start, end, ink) in the text; and after a row, what starts on it.
    struct Run {
        u64 from, to;
        u8 style;
    };
    std::vector<Run> runs;
    for (const Row& r : rows) {
        const i64 from = static_cast<i64>(r.first) - static_cast<i64>(h.laid_at);
        if (from >= static_cast<i64>(under.size())) break;
        const StructRow over = struct_row(h.laid, under, from, static_cast<u32>(std::min<i64>(static_cast<i64>(r.count), static_cast<i64>(under.size()) - from)));
        for (const StructRow::Run& x : over.runs) {
            const u8 style = static_cast<u8>(1 + x.field % 2);
            const auto mark = [&](u32 c0, u32 c1) {
                runs.push_back({r.start + c0, r.start + c1, style});
                if (x.field % 2 == 0) h.tints.push_back({r.line, c0, c1, kDecoMatch});
            };
            mark(static_cast<u32>(hex_column(x.from)), static_cast<u32>(hex_column(x.to - 1) + 2));
            if (r.bar != std::string::npos) mark(static_cast<u32>(r.bar + 1 + x.from), static_cast<u32>(r.bar + 1 + x.to));
        }
        if (over.notes.empty()) continue;
        HexEdit::Note& n = h.notes.emplace_back(HexEdit::Note{r.line, {}, {}});
        for (const auto& [field, said] : over.notes) {
            TextBox box;
            box.resize(static_cast<u32>(said.size()) + (n.cells.empty() ? 0 : 2), 1);
            box.put(font, 0, n.cells.empty() ? 0 : 2, said, field % 2 == 0 ? kInkAccent : kInkAdded);
            n.cells.insert(n.cells.end(), box.cells.begin(), box.cells.end());
            n.text += (n.text.empty() ? "" : "  ") + said;
        }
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
            const u64 l = h.rows.row_of(d->ed.buf, h.lit.from);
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
    r.stamp = fs_stamp(path);  // (before its bytes: written since, it is seen to have changed)
    if (!fs_read_whole(path, &bytes, &r.why, kHexOpenMost, stop)) return r;
    r.rows = hex_rows(bytes);
    if (!r.rows.empty() && r.rows.back() == '\n') r.rows.pop_back();
    r.read = true;
    return r;
}

void App::hex_fill(Doc& d, const std::string& path, const HexRead& r) {
    if (d.hex) d.ed.unlisten(&d.hex->rows);
    d.hex = std::make_shared<HexEdit>();
    d.hex->path = path;
    d.ed.open_bytes({}, r.rows);
    d.ed.mark_saved();
    d.hex->rows.made(d.ed.buf);
    d.ed.listen(&d.hex->rows);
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
                    const u64 line = std::min(tab->hex->rows.row_of(tab->ed.buf, static_cast<u64>(asked.offset)), tab->ed.buf.line_count() - 1);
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
    d.hex->rows.made(d.ed.buf);
    d.disk_stamp = fs_stamp(d.hex->path);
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
    find_choose(kFindInput, "Go to offset", {}, [this, id](const std::string& typed) -> std::string {
        Doc* d = find_doc(id);
        if (!d) return {};
        CalcValue v;
        std::string why;
        if (!calc_eval(typed, &v, &why) || v.is_float || v.i < 0) return "Go to offset: " + (why.empty() ? "an offset is a whole number" : why);
        Pane* where = nullptr;
        size_t at = 0;
        find_doc(id, &where, &at);
        focus_pane(where);
        tab_show(at);
        hex_to(static_cast<u64>(v.i));
        return {};
    });
}

// The cursor put on a byte of the hex view in front.
void App::hex_to(u64 want) {
    Editor& ed = pane_->doc->ed;
    HexEdit& h = *pane_->doc->hex;
    const u64 line = h.rows.row_of(ed.buf, want);
    if (line >= ed.buf.line_count()) return notify("Go to offset: the file has " + std::to_string(h.rows.first(ed.buf, line)) + " bytes", 1);
    ed.move_to(ed.buf.line_start(line) + hex_column(static_cast<size_t>(want - h.rows.first(ed.buf, line))), false);
    if (cfg_.modal) vim_attach();
    scroll_to_cursor();
    dirty_ = true;
}

// "Find bytes in the hex view…": what hexfind.hpp reads, looked for in the
// bytes themselves (so across the rows, as the text's own search is not).
void App::hex_find() {
    Doc& d = *pane_->doc;
    if (!d.hex) return notify("Find bytes: the tab in front is not a hex view (Open the file as hex)");
    find_choose(kFindInput, "Find bytes (7f 45 ?? 46, or \"text\")", d.hex->last_find, [this, id = d.id](const std::string& typed) -> std::string {
        Pane* where = nullptr;
        size_t at = 0;
        const Doc* const now = find_doc(id, &where, &at);
        if (!now || !now->hex || typed.empty()) return {};
        HexPattern p;
        std::string why;
        if (!hex_pattern_parse(typed, &p, &why)) return "Find bytes: " + why;
        focus_pane(where);
        tab_show(at);
        now->hex->last_find = typed, now->hex->find = std::move(p);
        hex_find_go(id, false, true);
        return {};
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
// And ~, wherever bytes are read as values: the other byte order.
bool App::hex_key(const SDL_KeyboardEvent& k) {
    const Doc& d = *pane_->doc;
    if ((k.key == SDLK_TILDE || (k.key == SDLK_GRAVE && (k.mod & SDL_KMOD_SHIFT))) && !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) && (d.hex || d.fields || binary().hex_in_front()) &&
        (!cfg_.modal || (vim_->mode() == Vim::kNormal && !vim_->pending() && vim_->showcmd().empty()))) {
        bytes_swap();
        terms().drop_text();
        return true;
    }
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
    const u64 line = h.rows.row_of(d->ed.buf, lit.from);
    if (!go || !lit.len || line >= d->ed.buf.line_count()) return;
    d->ed.move_to(d->ed.buf.line_start(line) + hex_column(static_cast<size_t>(lit.from - h.rows.first(d->ed.buf, line))), false);
    if (where->doc != d) return;
    Pane* const keep = pane_;
    pane_ = where;
    scroll_to_cursor();
    pane_ = keep;
}

// A struct typed ("struct { u32 magic; u16 ver; }", or a name, "big" after
// either to read it big-endian, "32" for a 32-bit machine's sizes; `abi`: those
// with no such word) laid out: a name is looked for in the tabs
// open, then the project's sources (or `near`'s folder with no project).
// `then` is given it at once, or once a worker has looked through the project.
void App::struct_layout(const std::string& spec, const std::string& near, const StructAbi& abi, std::function<void(const StructLayout* s, const std::string& why)> then) {
    const auto parsed = [then, abi](const std::string& decl) {
        StructLayout s;
        std::string why;
        if (struct_parse(decl, &s, &why, abi)) then(&s, {});
        else then(nullptr, "The struct: " + why);
    };
    if (spec.find('{') != std::string::npos) return parsed(spec);
    // A name: where the project (or a tab open) declares it.
    std::string name = spec;
    const std::string said = struct_words(&name);
    if (name.starts_with("struct ")) name.erase(0, 7);
    while (!name.empty() && name.back() == ' ') name.pop_back();
    const std::string none = "No struct " + name + " in the project or the tabs open";
    if (name.empty()) return then(nullptr, none);
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& o : p->docs)
            if (!o->hex && !o->ed.path.empty() && o->ed.buf.size() < (4u << 20)) {
                const std::string text = o->ed.buf.text(0, o->ed.buf.size());
                if (const std::string_view found = struct_find(text, name); !found.empty()) return parsed(std::string(found) + said);
            }
    // (then the project's sources, or the folder of the file when there is no project)
    const std::string* root = panel_root();
    const std::string where = root ? *root : near;
    if (where.empty()) return then(nullptr, none);
    cpp_job([where, name, said, none, parsed, then](std::stop_token stop) -> std::function<void(App&)> {
        std::string found;
        for (const std::string& f : files_under_with(where, {".h", ".hpp", ".hh", ".c", ".cpp", ".cc"}, 8, 4000, struct_find_regex(name))) {
            std::string text;
            if (stop.stop_requested()) return {};
            if (!fs_read(f, &text, 2u << 20) || text.find(name) == std::string::npos) continue;
            found = std::string(struct_find(text, name));
            if (!found.empty()) break;
        }
        return [found, said, none, parsed, then](App&) {
            if (found.empty()) then(nullptr, none);
            else parsed(found + said);
        };
    });
}

void App::hex_struct(const std::string& spec) {
    Doc& d = *pane_->doc;
    if (!d.hex) return notify("Lay a struct over the bytes: the tab in front is not a hex view (Open the file as hex)");
    if (spec.empty()) {
        const u64 id = d.id;
        return find_choose(kFindInput, "Struct (its name, or struct { u32 magic; u16 ver; }; after it: big, 32, 64)", d.hex->last_struct, [this, id](const std::string& typed) {
            Pane* where = nullptr;
            size_t at = 0;
            if (!find_doc(id, &where, &at) || typed.empty()) return;
            focus_pane(where);
            tab_show(at);
            hex_struct(typed);
        });
    }
    d.hex->last_struct = spec;
    struct_layout(spec, parent_of(d.hex->path), hex_abi(d), [this, refuse = find_ask_again(), id = d.id, at = hex_cursor_byte(*d.hex, d.ed)](const StructLayout* s, const std::string& why) {
        if (!s) return refuse(why);
        hex_struct_lay(id, at, *s);
    });
}

// The sizes of the machine a hex view's file is for, by its first two rows.
StructAbi App::hex_abi(const Doc& d) {
    std::string head, unread;
    const Buffer& rows = d.ed.buf;
    if (d.hex->rows.first(rows, 0) != 0 || !hex_parse(rows.text(0, rows.line_count() > 2 ? rows.line_start(2) : rows.size()), &head, &unread)) head.clear();
    return struct_abi(head);
}

// The struct laid over a hex view's bytes from one of them (reading no more
// than `most`), and its fields in a tab beside.
void App::hex_struct_lay(u64 doc, u64 at, const StructLayout& s, u64 most) {
    Pane* hex_pane = nullptr;
    Doc* const found = find_doc(doc, &hex_pane);
    if (!found || !found->hex) return;  // (closed while the struct was looked for)
    Doc& d = *found;
    std::string bytes, why;
    if (!hex_parse(d.ed.buf.text(0, d.ed.buf.size()), &bytes, &why)) return notify(why, 1);
    // Drawn over the bytes, from that byte, as the text changes.
    d.hex->laid = s;
    d.hex->big = s.big_endian;
    d.hex->laid_at = at;
    d.hex->laid_most = most;
    d.hex->laid_rev = ~0ull;
    // In a tab beside the hex view: the one it had, or a split to the right.
    const bool front = pane_ == hex_pane;  // (else another pane has been gone to since: it keeps the focus)
    if (!d.hex->struct_tab || !find_doc(d.hex->struct_tab)) {
        Pane* side = split_pane(hex_pane, kEdgeRight);
        if (!side) side = hex_pane;
        Pane* const keep = pane_;
        pane_ = side;
        Doc* const tab = add_doc(side->docs.empty() ? 0 : side->tab + 1);
        tab->title = "Struct over " + std::string(base_name(d.hex->path));
        tab->read_only = true;
        tab->fields = std::make_shared<StructTab>();
        tab->fields->hex = d.id;
        d.hex->struct_tab = tab->id;
        size_t i = 0;
        find_doc(tab->id, nullptr, &i);
        tab_show(i);
        pane_ = keep;
    }
    hex_struct_list(d, 0);
    if (front) focus_pane(hex_pane);
    pick_theme();
    dirty_ = true;
}

// The fields of the struct laid over a hex view, in their tab if it is open
// (the cursor on `line` of it; -1: where it is).
void App::hex_struct_list(Doc& d, i64 line) {
    HexEdit& h = *d.hex;
    Doc* const tab = h.struct_tab ? find_doc(h.struct_tab) : nullptr;
    if (!tab || h.laid.fields.empty()) return;
    StructPage p = struct_page(h.laid, "at " + hex_u64(h.laid_at), hex_bytes_from(h, d.ed, h.laid_at, std::min(h.laid.size, h.laid_most)));
    view_tab_fill(*tab, std::move(p.text), std::move(p.off), std::move(p.style), line, 0);
}

// The bytes selected in a hex view, as they were read from its text at
// `off`, with a struct over them where they are. False: they are not there
// as read (the selection began inside a byte, or they have changed).
bool App::hex_struct_over(u64 doc, u64 off, const std::string& bytes, const StructLayout& s) {
    Doc* const d = find_doc(doc);
    if (!d || !d->hex || bytes.empty() || off > d->ed.buf.size()) return false;
    const u64 at = hex_byte_at(*d->hex, d->ed, off);
    if (hex_bytes_from(*d->hex, d->ed, at, bytes.size()) != bytes) return false;
    hex_struct_lay(doc, at, s, bytes.size());
    return true;
}

// The other byte order, where bytes are read: the struct over them and its
// list, and with none the numbers at the cursor, shown.
void App::bytes_swap() {
    Doc& d = *pane_->doc;
    const auto said = [this](bool big) { notify(big ? "Read big-endian" : "Read little-endian"); };
    BytesHere here;
    bool on = false;
    if (binary().hex_swap()) {
        // (No bytes at the cursor, on the lines above them: the order is swapped all the same.)
        if (!binary().bytes_at(d.ed.cursor(), &here, &on)) return notify("The byte order is swapped");
        if (here.laid) lsp().lsp_close(LspFeature::kPopHover);
        else lsp().show_hover(d.ed.cursor(), true);
        return said(here.big);
    }
    if (d.fields && !d.fields->hex) {  // (a selection's own bytes)
        d.fields->layout.big_endian = !d.fields->layout.big_endian;
        pipe_struct_list(d, -1);
        return said(d.fields->layout.big_endian);
    }
    Doc* const of = d.hex ? &d : d.fields ? find_doc(d.fields->hex) : nullptr;
    if (!of || !of->hex) return notify("Swap the byte order: no bytes are in front (Open the file as hex)");
    HexEdit& h = *of->hex;
    h.big = !h.big;
    if (!h.laid.fields.empty()) {
        h.laid.big_endian = h.big;
        h.laid_rev = ~0ull;
        hex_struct_list(*of, -1);
        lsp().lsp_close(LspFeature::kPopHover);
    } else if (of == &d) {
        lsp().show_hover(d.ed.cursor(), true);
    }
    said(h.big);
    dirty_ = true;
}

// The bytes at a place of the hex view, or of the binary inspector's (none:
// it is on none; `on`: on their own digits). False: the tab in front shows no bytes.
bool App::bytes_here(u64 off, BytesHere* out, bool* on) {
    const Doc& d = *pane_->doc;
    *on = false;
    if (!d.hex) {
        if (!binary().hex_in_front()) return false;
        (void)binary().bytes_at(off, out, on);
        return true;
    }
    HexEdit& h = *d.hex;
    out->at = hex_byte_at(h, d.ed, off, on);
    out->bytes = hex_bytes_from(h, d.ed, out->at, 8);
    out->big = h.big;
    return true;
}

// The value at the cursor, looked at closely: where the tab has its bytes,
// by those, else what floats() finds itself.
void App::float_look() {
    FloatLook l;
    BytesHere here;
    bool on = false;
    if (bytes_here(pane_->doc->ed.cursor(), &here, &on)) {
        l.bytes = std::move(here.bytes), l.big = here.big, l.memory = true;
        l.format.bits = 0;
        l.from = "at " + hex_u64(here.at, 1);
        return floats().look(std::move(l));
    }
    if (debug_data().lane_look(pane_->doc->ed.cursor(), &l)) return floats().look(std::move(l));
    floats().look();
}

// The hover over a byte: the numbers and the time that begin there. False:
// the tab in front shows none.
bool App::bytes_hover(u64 off, bool mouse, ValueHover* out) {
    BytesHere here;
    bool on = false;
    if (!bytes_here(off, &here, &on)) return false;
    if (here.bytes.empty() || (mouse && !on)) return true;  // (beside the bytes: the offsets, the notes)
    for (ValueRow& r : byte_values(here)) out->rows.push_back({std::move(r.text), -2, r.muted});
    return true;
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
    cmds.own("Swap the byte order the bytes are read in", {}, [this] { bytes_swap(); }).needs |= kNeedHex;
}

}  // namespace blit

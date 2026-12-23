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
#include <map>

#include "app.hpp"
#include "appbinary.hpp"
#include "appcommands.hpp"
#include "apphexdiff.hpp"
#include "scripthooks.hpp"
#include "calc.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "hexrows.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "textbox.hpp"

namespace blit {

struct HexEdit {
    std::string path;
    u64 struct_tab = 0;  // the tab the struct's fields are listed in
    std::string last_struct;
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
};

namespace {

constexpr u64 kHexOpenMost = 64u << 20;

// The byte the cursor is on: its row's bytes counted before it, and in the row by its column.
u64 hex_cursor_byte(const Editor& ed) {
    const u64 cur = ed.cursor(), line = ed.buf.line_of(cur);
    u64 before = 0;
    std::string row;
    for (u64 l = 0; l < line; ++l) {
        row.clear();
        const u64 ls = ed.buf.line_start(l);
        if (hex_parse_row(ed.buf.text(ls, ed.line_end(l) - ls), &row)) before += row.size();
    }
    const u64 col = cur - ed.buf.line_start(line);
    u64 in = 0;
    while (in < 15 && hex_column(static_cast<size_t>(in + 1)) <= col) ++in;
    return before + in;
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

// Each hex view on show with a struct laid over it: its fields drawn over
// the bytes, and the notes after the rows.
void App::hex_marks(FrameDesc& fd) {
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        Doc* d = find_doc(g.doc);
        if (!d || !d->hex || d->hex->laid.fields.empty()) continue;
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
        g.decos = decos;
        fd.views[vi].match_radius = look().match;
        std::vector<GridNote>& notes = h.view_notes[vi];
        notes.assign(g.notes.begin(), g.notes.end());
        for (const HexEdit::Note& n : h.notes) {
            if (n.line < g.top_line || n.line >= g.bottom() || n.line >= d->ed.buf.line_count()) continue;
            const u64 start = d->ed.buf.line_start(n.line), stop = d->ed.line_end(n.line);
            notes.push_back({n.line, d->ed.col_between(start, stop) + 2, n.cells.data(), static_cast<u32>(n.cells.size())});
        }
        g.notes = notes;
    }
}

// For the tests: the struct drawn over the hex view in front, a row at a
// time: "LINE: name@COL0-COL1 ..." (tinted ones starred), then the note.
std::string App::hex_overlay_dump() {
    Doc* d = pane_->doc;
    if (!d->hex) return "not a hex view";
    HexEdit& h = *d->hex;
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

void App::hex_open(const std::string& want, i64 offset) {
    std::string path = want.empty() ? pane_->doc->ed.path : want;
    if (path.empty() && pane_->doc->hex) path = pane_->doc->hex->path;
    if (path.empty()) return notify("Open as hex: the tab in front has no file");
    path = full_path(path);
    for (const std::unique_ptr<Pane>& p : panes_)  // (open already: to its tab)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->hex && p->docs[i]->hex->path == path) {
                focus_pane(p.get());
                tab_show(i);
                if (offset >= 0) hex_to(static_cast<u64>(offset));
                return;
            }
    std::string bytes, why;
    if (!fs_read_whole(path, &bytes, &why, kHexOpenMost, {})) return notify("Cannot read " + path + (why.empty() ? "" : ": " + why), 1);
    Doc* d = add_doc(pane_->tab + 1);
    d->title = "Hex: " + std::string(base_name(path));
    d->hex = std::make_shared<HexEdit>();
    d->hex->path = path;
    std::string rows = hex_rows(bytes);
    if (!rows.empty() && rows.back() == '\n') rows.pop_back();
    d->ed.open_bytes({}, rows);
    d->ed.mark_saved();
    d->ed.move_to(hex_column(0), false);
    d->no_numbers = true;
    d->lang = "-";
    d->disk_stamp = hex_stamp(path);
    tab_show(pane_->tab + 1);
    if (cfg_.modal) vim_attach();
    if (offset >= 0) hex_to(static_cast<u64>(offset));
    dirty_ = true;
}

// (A hex view writes the file it was opened from.)
const std::string& App::file_of(const Doc& d) { return d.hex ? d.hex->path : d.ed.path; }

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
    u64 seen = 0;
    std::string row;
    for (u64 l = 0; l < ed.buf.line_count(); ++l) {
        row.clear();
        const u64 ls = ed.buf.line_start(l);
        if (!hex_parse_row(ed.buf.text(ls, ed.line_end(l) - ls), &row)) continue;
        if (want < seen + row.size()) {
            ed.move_to(ls + hex_column(static_cast<size_t>(want - seen)), false);
            if (cfg_.modal) vim_attach();
            scroll_to_cursor();
            dirty_ = true;
            return;
        }
        seen += row.size();
    }
    notify("Go to offset: the file has " + std::to_string(seen) + " bytes", 1);
}

// A struct typed ("struct { u32 magic; u16 ver; }", or a name, "big" after
// either to read it big-endian) laid out: a name is looked for in the tabs
// open, then the project's sources (or `near`'s folder with no project).
bool App::struct_layout(const std::string& spec, const std::string& near, StructLayout* out, std::string* why) {
    std::string decl = spec;
    if (spec.find('{') == std::string::npos) {
        // A name: where the project (or a tab open) declares it.
        std::string name = spec;
        while (!name.empty() && name.back() == ' ') name.pop_back();
        const bool big = name.ends_with(" big");  // ("hdr big": read big-endian)
        if (big) name.resize(name.size() - 4);
        if (name.starts_with("struct ")) name.erase(0, 7);
        while (!name.empty() && name.back() == ' ') name.pop_back();
        std::string found;
        for (const std::unique_ptr<Pane>& p : panes_)
            for (const std::shared_ptr<Doc>& o : p->docs)
                if (found.empty() && !o->hex && !o->ed.path.empty() && o->ed.buf.size() < (4u << 20)) found = std::string(struct_find(o->ed.buf.text(0, o->ed.buf.size()), name));
        // (then the project's sources, or the folder of the file when there is no project)
        const std::string* root = panel_root();
        const std::string where = root ? *root : near;
        if (found.empty() && !where.empty())
            for (const std::string& f : files_under(where, {".h", ".hpp", ".hh", ".c", ".cpp", ".cc"}, 8, 4000)) {
                std::string text;
                if (!fs_read(f, &text, 2u << 20) || text.find(name) == std::string::npos) continue;
                found = std::string(struct_find(text, name));
                if (!found.empty()) break;
            }
        if (found.empty()) {
            *why = "No struct " + name + " in the project or the tabs open";
            return false;
        }
        decl = found + (big ? " big" : "");
    }
    if (!struct_parse(decl, out, why)) {
        *why = "The struct: " + *why;
        return false;
    }
    return true;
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
    StructLayout s;
    std::string why;
    if (!struct_layout(spec, parent_of(d.hex->path), &s, &why)) return notify(why, 1);
    std::string bytes;
    if (!hex_parse(d.ed.buf.text(0, d.ed.buf.size()), &bytes, &why)) return notify(why, 1);
    const u64 at = hex_cursor_byte(d.ed);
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
    Pane* const hex_pane = pane_;
    Doc* tab = d.hex->struct_tab ? find_doc(d.hex->struct_tab) : nullptr;
    if (!tab) {
        Pane* side = split_pane(pane_, kEdgeRight);
        if (!side) side = pane_;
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
    focus_pane(hex_pane);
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
    cmds.own("Lay a C struct over the bytes\xE2\x80\xA6", {}, [this] {
        if (!binary().hex_lay()) hex_struct({});
    }).needs |= kNeedHex;
    cmds.own("Take the struct off the bytes", {}, [this] {
        if (!binary().hex_unlay()) hex_unlay();
    }).needs |= kNeedHex;
}

}  // namespace blit

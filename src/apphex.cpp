// The hex editor: "Open the file as hex" shows a file's bytes in a tab of
// their own, sixteen to a row (offset, the bytes in hex, the same as text),
// and the bytes are edited where they are: the hex digits overtyped (Vim's
// r and R), a byte added or taken out with its digits; saving writes the
// bytes back to the file (the text column is not read, and is made again).
// "Go to offset…" goes to a byte (0x1f0, 496, an expression), and "Lay a
// struct over the bytes…" reads the bytes at the cursor as a C struct, one
// typed (struct { u32 magic; u16 ver; }) or one the project declares (its
// name), and lists each field's offset, type and value in a tab beside.
#include "app.hpp"
#include "applua.hpp"
#include "calc.hpp"
#include "fsio.hpp"
#include "hexrows.hpp"

namespace blit {

struct HexEdit {
    std::string path;
    u64 struct_tab = 0;  // the tab the struct's fields are listed in
    std::string last_struct;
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

}  // namespace

void App::hex_open(const std::string& want) {
    std::string path = want.empty() ? pane_->doc->ed.path : want;
    if (path.empty() && pane_->doc->hex) path = pane_->doc->hex->path;
    if (path.empty()) return notify("Open as hex: the tab in front has no file");
    path = full_path(path);
    for (const std::unique_ptr<Pane>& p : panes_)  // (open already: to its tab)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->hex && p->docs[i]->hex->path == path) {
                focus_pane(p.get());
                tab_show(i);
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
    tab_show(pane_->tab + 1);
    if (cfg_.modal) vim_attach();
    dirty_ = true;
}

bool App::hex_save(Doc& d, std::string* err) {
    std::string bytes;
    if (!hex_parse(d.ed.buf.text(0, d.ed.buf.size()), &bytes, err)) return false;
    if (!fs_write(d.hex->path, bytes, err)) return false;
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
    // (A tab with the file's text open: read again, as a change on disk is.)
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& o : p->docs)
            if (!o->hex && !o->ed.path.empty() && full_path(o->ed.path) == d.hex->path && !o->ed.modified()) reread(*p, *o, nullptr);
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
        u64 want = static_cast<u64>(v.i), seen = 0;
        Editor& ed = d->ed;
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
        const std::string where = root ? *root : parent_of(d.hex->path);
        if (found.empty() && !where.empty())
            for (const std::string& f : files_under(where, {".h", ".hpp", ".hh", ".c", ".cpp", ".cc"}, 8, 4000)) {
                std::string text;
                if (!fs_read(f, &text, 2u << 20) || text.find(name) == std::string::npos) continue;
                found = std::string(struct_find(text, name));
                if (!found.empty()) break;
            }
        if (found.empty()) return notify("No struct " + name + " in the project or the tabs open", 1);
        decl = found + (big ? " big" : "");
    }
    StructLayout s;
    std::string why;
    if (!struct_parse(decl, &s, &why)) return notify("The struct: " + why, 1);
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
    debug_tab_fill(*tab, std::move(text), std::move(off), std::move(style), 0, 0);
    focus_pane(hex_pane);
    pick_theme();
    dirty_ = true;
}

}  // namespace blit

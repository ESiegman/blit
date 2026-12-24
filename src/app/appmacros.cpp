// "Edit a macro…": the macros recorded with q, listed by name with their
// keys; the one chosen opens in a tab as text, its keys in Vim's notation
// (<Esc>, <CR>, <C-a>), broken into lines after each <Esc> and <CR>, which
// changes nothing: line breaks are no keys. Saved (Cmd+S, :w), the text is
// the macro, played by @ and kept with the session as one recorded is; with
// no text left the macro is forgotten. (The keys read and written:
// Vim::macros and Vim::set_macro.)
#include "appmacros.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "vim.hpp"

namespace blit {

namespace {

std::string in_lines(const std::string& keys) {
    std::string out;
    for (size_t i = 0; i < keys.size(); ++i) {
        out += keys[i];
        if (keys[i] == '>' && (out.ends_with("<Esc>") || out.ends_with("<CR>"))) out += '\n';
    }
    if (!out.ends_with('\n')) out += '\n';
    return out;
}

}  // namespace

void MacrosFeature::pick() {
    if (!workspace_.config().modal) return status_.notify("Macros are recorded with Vim's q: they need modal editing (blit.opt.editor.modal = true)", 1);
    const auto all = input_.vim_engine().macros();
    if (all.empty()) return status_.notify("No macro is recorded: qa starts recording one named a, and q ends it");
    std::vector<std::string> rows;
    for (const auto& [name, keys] : all) rows.push_back(std::string("@") + name + "   " + keys);
    status_.choose("Edit which macro?", std::move(rows), [this, all](int i) {
        if (i >= 0 && static_cast<size_t>(i) < all.size()) open(all[static_cast<size_t>(i)].first, all[static_cast<size_t>(i)].second);
    });
}

void MacrosFeature::open(char name, const std::string& keys) {
    Doc* d = nullptr;
    for (Doc* o : docs_.open_docs())
        if (o->macro == name) d = o;
    if (d && d->ed.modified()) return docs_.show_doc(d->id);  // (being edited: as it was left)
    if (!d) d = docs_.new_doc();
    d->title = std::string("Macro @") + name;
    d->macro = name;
    d->ed.open_bytes({}, in_lines(keys));
    d->ed.mark_saved();
    docs_.show_doc(d->id);
    status_.notify("A key each, as Vim writes them (<Esc>, <CR>, <C-a>, <lt> for a \"<\"); line breaks are no keys. Save to keep the macro");
}

bool MacrosFeature::apply(Doc& d) {
    const char name = d.macro;
    const std::string text = d.ed.buf.text(0, d.ed.buf.size());
    std::string why;
    if (!input_.vim_engine().set_macro(name, text, &why)) {
        status_.notify(std::string("Macro @") + name + " is as it was: " + why, 2);
        return false;
    }
    d.ed.mark_saved();
    const bool gone = text.find_first_not_of("\r\n") == std::string::npos;
    status_.notify(std::string("Macro @") + name + (gone ? " is forgotten" : std::string(" is saved: @") + name + " plays it"));
    return true;
}

}  // namespace blit

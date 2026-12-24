// "Insert a symbol by name…": a list of the characters Unicode and Nerd
// Fonts name (symbolnames.hpp), found as their names are typed, with
// Option+S going on to another set (all, Unicode, math, Nerd Fonts). TeX's
// name finds one too (\rightarrow). Each row says whether the font has the
// character, and Enter puts it in at the carets. With nothing typed, the ones
// put in last come first. In a tab with no text to edit it is copied.
#include "appsymbols.hpp"

#include <SDL3/SDL_keycode.h>

#include <algorithm>
#include <cstdio>

#include "doc.hpp"
#include "font.hpp"
#include "markdown.hpp"
#include "symbolnames.hpp"
#include "keymap.hpp"
#include "keymods.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr size_t kMostRows = 200;
constexpr size_t kMostRecent = 24;

bool mark(u32 cp) { return cp_width(cp) == 0; }

// The character as a row shows it, two cells wide (a mark that combines, on a dotted circle).
std::string shown(u32 cp) {
    std::string out;
    if (mark(cp)) append_utf8(&out, 0x25CC);
    append_utf8(&out, cp);
    return out + (cp_width(cp) >= 2 ? "" : " ");
}

}  // namespace

void SymbolsFeature::pick(SymbolSet set) {
    set_ = set;
    std::string prompt = set == SymbolSet::kAll ? "Insert a symbol" : set == SymbolSet::kMath ? "Insert a math symbol" : set == SymbolSet::kNerd ? "Insert a Nerd Font icon" : "Insert a Unicode character";
    status_.find_live_rows(prompt, [this](const std::string& typed) { list(typed); }, [this](int i) {
        if (i >= 0) insert(static_cast<size_t>(i));
    });
    status_.find_ask_footer(std::string(kPrimaryMod == SDL_KMOD_CTRL ? "Alt" : "Option") + "+S: other sets");
    input_.find_on_alt([this](u32 key) {
        if (key != SDLK_S) return false;
        const std::string typed = input_.find_typed_text();
        input_.find_close(false);
        pick(static_cast<SymbolSet>((static_cast<size_t>(set_) + 1) % kSymbolSets));
        if (!typed.empty()) input_.find_typed(typed.c_str());
        return true;
    });
}

void SymbolsFeature::list(const std::string& typed) {
    rows_.clear();
    if (typed.empty()) {
        for (const Symbol* s : recent_)
            if (set_ == SymbolSet::kAll || (set_ == SymbolSet::kNerd ? s->nerd : set_ == SymbolSet::kMath ? s->math : !s->nerd)) rows_.push_back(s);
    } else if (typed.starts_with('\\') && typed.size() > 1) {  // (TeX's name: as the Markdown preview reads it)
        const std::string is = md_math_text(typed);
        if (!is.empty()) {
            const Decoded d = decode_utf8(reinterpret_cast<const u8*>(is.data()), is.size());
            if (d.len == is.size() && d.cp > ' ')
                if (const Symbol* s = symbol_of(d.cp)) rows_.push_back(s);
        }
    }
    for (const Symbol* s : symbols_find(typed.starts_with('\\') ? std::string_view(typed).substr(1) : std::string_view(typed), set_, kMostRows))
        if (std::ranges::none_of(rows_, [&](const Symbol* r) { return r == s; })) rows_.push_back(s);
    Font& font = frame_.font();
    std::vector<std::string> rows, notes;
    for (const Symbol* s : rows_) {
        rows.push_back(shown(s->cp) + "  " + std::string(s->name));
        char code[16];
        std::snprintf(code, sizeof code, "U+%04X", s->cp);
        notes.push_back((font.has(s->cp) ? "" : font.can_draw(s->cp) ? "not in the font \xC2\xB7 " : "no font has it \xC2\xB7 ") + std::string(code));
    }
    status_.find_set_items(std::move(rows));
    status_.find_notes(std::move(notes));
}

void SymbolsFeature::insert(size_t row) {
    if (row >= rows_.size()) return;
    const Symbol* const s = rows_[row];
    std::erase(recent_, s);
    recent_.insert(recent_.begin(), s);
    if (recent_.size() > kMostRecent) recent_.pop_back();
    std::string text;
    append_utf8(&text, s->cp);
    const Doc* d = docs_.front_doc();
    if (!d || !d->has_own_text() || d->read_only || d->loading) {
        input_.clip_set(text);
        return status_.notify("Copied " + text + " (" + std::string(s->name) + "): the tab in front is not one to edit");
    }
    docs_.paste(text);
    if (!frame_.font().can_draw(s->cp)) status_.notify("No font here has " + std::string(s->name) + ": it is in the text all the same", 1);
    status_.redraw();
}

}  // namespace blit

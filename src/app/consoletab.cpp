// A console's tab: its lines, and the line typed on (consoletab.hpp).
#include "consoletab.hpp"

#include <algorithm>
#include <utility>

#include "doc.hpp"
#include "grid.hpp"
#include "keymods.hpp"
#include "utf8.hpp"
#include "vim.hpp"

namespace blit {

namespace {

constexpr size_t kMostLines = 20000;

size_t char_before(const std::string& s, size_t at) {
    while (at > 0 && is_cont(static_cast<u8>(s[--at]))) {
    }
    return at;
}

size_t char_after(const std::string& s, size_t at) {
    if (at < s.size()) ++at;
    while (at < s.size() && is_cont(static_cast<u8>(s[at]))) ++at;
    return at;
}

size_t word_before(const std::string& s, size_t at) {
    while (at > 0 && s[at - 1] == ' ') --at;
    while (at > 0 && s[at - 1] != ' ') --at;
    return at;
}

}  // namespace

void ConsoleTab::put_text(std::string_view text, u8 style, const std::string& link) {
    for (size_t at = 0; at <= text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        put(std::string(text.substr(at, nl - at)), style, link);
        at = nl + 1;
    }
}

bool ConsoleTab::is(const Doc& d) const { return doc && d.id == doc; }

void ConsoleTab::open(const std::string& title) {
    layout_.dock_tab(&doc, title);
    typing_ = true;
}

// What is new is put after the lines the tab has (filled_), or, with none, all of it.
void ConsoleTab::fill(const std::string& prompt, bool to_input) {
    prompt_ = prompt;
    if (lines.size() > kMostLines + kMostLines / 4) {  // (now and then, as all of it is made again)
        lines.erase(lines.begin(), lines.end() - static_cast<std::ptrdiff_t>(kMostLines));
        filled_ = 0;
    }
    Doc* d = doc ? docs_.find_doc(doc) : nullptr;
    if (!d) return;
    const bool on_line = d->ed.buf.line_of(d->ed.cursor()) + 1 >= d->ed.buf.line_count();
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto add = [&](std::string_view s, u8 st) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += s;
    };
    auto from = [&](size_t first) {
        for (size_t i = first; i < lines.size(); ++i) {
            add(lines[i].text, lines[i].style);
            add("\n", 0);
        }
        add(prompt_, 3);
        add(typed_, 0);
    };
    d->style_bits[2] = kInkDiagnostic << kCellInkShift;
    const i64 line = to_input || on_line ? static_cast<i64>(lines.size()) : -1;
    const size_t had = std::exchange(filled_, lines.size());
    if (had && had <= lines.size()) {
        from(had);
        if (panels_.view_tail(d->id, had, text, off, style, line, prompt_.size() + at_)) return;
        text.clear(), off.clear(), style.clear();
    }
    from(0);
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), line, prompt_.size() + at_);
}

void ConsoleTab::show_line() {
    Doc* d = doc ? docs_.find_doc(doc) : nullptr;
    if (!d) return;
    Editor& ed = d->ed;
    if (ed.buf.line_count() != lines.size() + 1) return fill(prompt_, true);
    const u64 start = ed.buf.line_start(ed.buf.line_count() - 1) + prompt_.size();
    if (start > ed.buf.size()) return fill(prompt_, true);
    ed.replace(start, ed.buf.size(), typed_);
    ed.mark_saved();
    if (d->marks) d->marks->end = ed.buf.size();
    ed.move_to(start + at_, false);
    layout_.tab_cursor_shown(d->id);
    status_.redraw();
}

std::string ConsoleTab::take() {
    at_ = 0;
    draft_.clear();
    return std::exchange(typed_, {});
}

bool ConsoleTab::sent(const std::string& line, size_t most) {
    const bool fresh = history_.empty() || history_.back() != line;
    if (fresh) history_.push_back(line);
    if (history_.size() > most) history_.erase(history_.begin());
    recalled_ = history_.size();
    return fresh;
}

void ConsoleTab::replace(size_t from, const std::string& text) {
    typed_.replace(from, at_ - from, text);
    at_ = from + text.size();
    show_line();
}

void ConsoleTab::offer(size_t from, const std::vector<std::string>& all, const std::string& after) {
    if (all.empty() || from > at_) return;
    if (all.size() == 1) return replace(from, all[0] + after);
    std::string common = all[0];
    for (const std::string& c : all)
        while (!c.starts_with(common)) common.pop_back();
    if (common.size() > at_ - from) return replace(from, common);
    status_.choose("Complete", all, [this, all, from](int i) {
        if (i >= 0 && static_cast<size_t>(i) < all.size() && from <= at_) replace(from, all[static_cast<size_t>(i)]);
    });
}

void ConsoleTab::insert(const std::string& text) {
    typed_.insert(at_, text);
    at_ += text.size();
    edited();
    show_line();
}

// (With kPrefix, what is typed now is what the next Up looks for.)
void ConsoleTab::edited() {
    if (recall_ == Recall::kPrefix) recalled_ = history_.size();
}

// False: there is none earlier, and the line stays.
bool ConsoleTab::recall(bool up) {
    auto fits = [&](size_t i) { return recall_ == Recall::kAll || history_[i].starts_with(draft_); };
    if (recalled_ >= history_.size()) draft_ = typed_;
    size_t i = recalled_;
    if (up) {
        while (i > 0 && !fits(i - 1)) --i;
        if (i == 0) return false;
        --i;
    } else {
        ++i;
        while (i < history_.size() && !fits(i)) ++i;
        i = std::min(i, history_.size());
    }
    recalled_ = i;
    typed_ = i < history_.size() ? history_[i] : draft_;
    return true;
}

ConsoleTab::Key ConsoleTab::key(const SDL_KeyboardEvent& k, bool modal) {
    if (!docs_.front_doc() || !is(*docs_.front_doc())) return Key::kNotMine;
    const Editor& ed = docs_.front_doc()->ed;
    const bool primary = k.mod & kPrimaryMod, ctrl = k.mod & SDL_KMOD_CTRL, alt = k.mod & SDL_KMOD_ALT, shift = k.mod & SDL_KMOD_SHIFT;
    if ((k.key >= SDLK_F1 && k.key <= SDLK_F12) || (k.key >= SDLK_F13 && k.key <= SDLK_F24)) return Key::kNotMine;
    // Ctrl+C: what runs interrupted (a selection is copied, as anywhere).
    if (ctrl && !alt && !shift && k.key == SDLK_C && !ed.has_selection()) return Key::kInterrupt;
    if (k.key == SDLK_ESCAPE) {
        if (modal) typing_ = false;
        return Key::kNotMine;
    }
    const u64 line = ed.buf.line_of(ed.cursor());
    const bool on_line = line + 1 >= ed.buf.line_count() && !ed.has_selection();
    if (primary && !alt && !shift && k.key == SDLK_V) {  // pasted on the line, its lines kept (sent as one)
        typing_ = true;
        insert(input_.clip_get());
        return Key::kDone;
    }
    if (primary || ctrl) return Key::kNotMine;
    const bool enter = k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER;
    if (enter && !on_line && line < lines.size() && !lines[line].link.empty()) {
        link_ = line;
        return Key::kLink;
    }
    if (modal && !typing_) {
        if (!enter) return Key::kNotMine;
        typing_ = true;
        show_line();
        return Key::kDone;
    }
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: return Key::kEnter;
        case SDLK_UP:
        case SDLK_DOWN:
            if (shift || !on_line) return Key::kNotMine;
            if (!recall(k.key == SDLK_UP)) return Key::kDone;
            at_ = typed_.size();
            break;
        case SDLK_LEFT:
        case SDLK_RIGHT:
        case SDLK_HOME:
        case SDLK_END:
            if (shift || !on_line) return Key::kNotMine;
            at_ = k.key == SDLK_HOME ? 0 : k.key == SDLK_END ? typed_.size() : k.key == SDLK_RIGHT ? char_after(typed_, at_) : alt ? word_before(typed_, at_) : char_before(typed_, at_);
            break;
        case SDLK_BACKSPACE: {
            const size_t from = alt ? word_before(typed_, at_) : char_before(typed_, at_);
            typed_.erase(from, at_ - from);
            at_ = from;
            edited();
            break;
        }
        case SDLK_DELETE:
            typed_.erase(at_, char_after(typed_, at_) - at_);
            edited();
            break;
        case SDLK_TAB: return Key::kTab;
        case SDLK_PAGEUP:
        case SDLK_PAGEDOWN: return Key::kNotMine;
        default: return !alt || kPrimaryMod == SDL_KMOD_GUI ? Key::kDone : Key::kNotMine;
    }
    show_line();
    return Key::kDone;
}

bool ConsoleTab::text(const char* text, bool modal) {
    if (!docs_.front_doc() || !is(*docs_.front_doc())) return false;
    std::string s(text);
    if (modal && !typing_) {
        if (!(s == "i" || s == "a" || s == "A" || s == "I") || !input_.vim_idle()) return false;
        typing_ = true;
        if (s == "I") at_ = 0;
        if (s == "A") at_ = typed_.size();
        show_line();
        return true;
    }
    for (char& c : s)
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    insert(s);
    return true;
}

}  // namespace blit

// Editing comforts: lines moved up and down and copied, brackets and
// quotes closed as they are typed, and more carets than one.
#include <algorithm>
#include <cctype>

#include "app.hpp"
#include "appnotelive.hpp"
#include "appcommands.hpp"
#include "appbitfields.hpp"
#include "appdoccomment.hpp"
#include "appcolumns.hpp"
#include "appdatagen.hpp"
#include "appcolour.hpp"
#include "appnumber.hpp"
#include "appsymbols.hpp"
#include "appscratchpad.hpp"
#include "symbolnames.hpp"
#include "appsnippet.hpp"
#include "apptransform.hpp"
#include "applsp.hpp"
#include "vim.hpp"

namespace blit {

namespace {

// The lines the cursor or the selection is on: a selection that ends at a
// line's start leaves that line out.
void chosen_lines(const Editor& ed, u64 lo, u64 hi, u64* l0, u64* l1) {
    *l0 = ed.buf.line_of(lo);
    *l1 = ed.buf.line_of(hi);
    if (*l1 > *l0 && hi == ed.buf.line_start(*l1)) --*l1;
}

}  // namespace

// The chosen lines go up (dir -1) or down (+1) past the line beside them,
// as one undo step; what is selected moves with them.
void App::lines_move(int dir) {
    Doc& d = *pane_->doc;
    Editor& ed = d.ed;
    if (d.read_only || vendor_refuse(d)) return;
    u64 vlo = 0, vhi = 0;
    const bool vim = vim_selection(&vlo, &vhi);
    const u64 lo = vim ? vlo : ed.sel_min(), hi = vim ? vhi : ed.sel_max();
    u64 l0 = 0, l1 = 0;
    chosen_lines(ed, lo, hi, &l0, &l1);
    const u64 lines = ed.buf.line_count();
    if (dir < 0 ? l0 == 0 : l1 + 1 >= lines) return;
    // The lines from the one passed over to the last chosen, as text without
    // their ends, put back in the other order.
    const u64 a = dir < 0 ? l0 - 1 : l0, b = dir < 0 ? l1 : l1 + 1;
    const u64 from = ed.buf.line_start(a), to = ed.line_end(b);
    const u64 other = dir < 0 ? a : b;  // the line passed over
    const std::string passed = ed.buf.text(ed.buf.line_start(other), ed.line_end(other) - ed.buf.line_start(other));
    const u64 block_from = ed.buf.line_start(l0), block_to = ed.line_end(l1);
    const std::string block = ed.buf.text(block_from, block_to - block_from);
    // (The line break between them, as it is there: "\r\n" in a file with those.)
    const u64 upper_end = ed.line_end(dir < 0 ? a : l1);
    const std::string nl = ed.buf.text(upper_end, ed.buf.line_start((dir < 0 ? a : l1) + 1) - upper_end);
    const std::string moved = dir < 0 ? block + nl + passed : passed + nl + block;
    const u64 shift = passed.size() + nl.size();
    const u64 cursor = ed.cursor(), anchor = ed.anchor();
    ed.begin_group();
    ed.replace(from, to, moved);
    ed.end_group();
    auto moved_by = [&](u64 off) { return dir < 0 ? off - shift : off + shift; };
    if (vim) {
        const u64 nlo = moved_by(lo), nhi = moved_by(hi);
        const bool forward = cursor >= anchor;
        ed.move_to(forward ? nlo : nhi, false);
        ed.move_to(forward ? nhi : nlo, true);
        vim_->adopt_selection(ed);
    } else {
        ed.move_to(moved_by(anchor), false);
        if (anchor != cursor) ed.move_to(moved_by(cursor), true);
    }
    scroll_to_cursor();
    dirty_ = true;
}

// A copy of the chosen lines below them (dir +1: the cursor goes with the
// copy) or above them (-1: it stays with the lines it was on).
void App::lines_copy(int dir) {
    Doc& d = *pane_->doc;
    Editor& ed = d.ed;
    if (d.read_only || vendor_refuse(d)) return;
    u64 vlo = 0, vhi = 0;
    const bool vim = vim_selection(&vlo, &vhi);
    const u64 lo = vim ? vlo : ed.sel_min(), hi = vim ? vhi : ed.sel_max();
    u64 l0 = 0, l1 = 0;
    chosen_lines(ed, lo, hi, &l0, &l1);
    const u64 block_from = ed.buf.line_start(l0), block_to = ed.line_end(l1);
    const std::string block = ed.buf.text(block_from, block_to - block_from);
    const u64 cursor = ed.cursor(), anchor = ed.anchor();
    ed.begin_group();
    const std::string nl = ed.crlf() ? "\r\n" : "\n";
    ed.replace(block_to, block_to, nl + block);
    ed.end_group();
    const u64 shift = dir > 0 ? nl.size() + block.size() : 0;
    if (vim) {
        const bool forward = cursor >= anchor;
        ed.move_to((forward ? lo : hi) + shift, false);
        ed.move_to((forward ? hi : lo) + shift, true);
        vim_->adopt_selection(ed);
    } else {
        ed.move_to(anchor + shift, false);
        if (anchor != cursor) ed.move_to(cursor + shift, true);
    }
    scroll_to_cursor();
    dirty_ = true;
}

// ---------------------------------------------------------------- pairs

namespace {

char closer_of(char c) {
    switch (c) {
        case '(': return ')';
        case '[': return ']';
        case '{': return '}';
        case '"': case '\'': case '`': return c;
        default: return 0;
    }
}

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80; }

char char_at(const Editor& ed, u64 at) {
    char c = 0;
    return at < ed.buf.size() && ed.buf.read(at, &c, 1) == 1 ? c : 0;
}

// In a string or a comment, as the colours have it (just before `at`).
bool in_text(const Doc& d, u64 at) {
    if (!d.syntax.active() || at == 0) return false;
    const Highlights& hl = d.syntax.highlights();
    const u64 p = at - 1;
    if (p < hl.base || p >= hl.end) return false;
    const size_t k = hl.upper(p);
    if (k == 0) return false;
    const std::string& name = d.syntax.style_names()[hl.style[k - 1]];
    return name.starts_with("string") || name.starts_with("comment");
}

}  // namespace

// A character typed: an opening bracket or quote puts its closer after the
// cursor (before nothing, a space or another closer; a quote not after a
// word; neither in a string or a comment); with a selection, the two go
// round it. A closer typed where one was put in steps over it.
bool App::pair_text(const char* text) {
    if (!cfg_.close_pairs || !text[0] || text[1]) return false;
    Doc& d = *pane_->doc;
    Editor& ed = d.ed;
    if (d.read_only || d.term || d.vendor_locked()) return false;
    const char c = text[0];
    if (pair_doc_ != d.id || pair_rev_ != ed.revision()) pair_closers_.clear();
    const u64 cur = ed.cursor();
    // A closer typed on a line of blanks, where the next thing after it
    // (over blank lines alone) is the same closer that Enter between a pair
    // put on a line of its own: that one, on its line as it was (its
    // indent the opener's); the blank line typed on goes. (Not a second
    // closer left over, as typing a block's lines one by one would leave.)
    if (!ed.has_selection() && (c == ')' || c == ']' || c == '}') && !d.closers.at.empty()) {
        const u64 start = ed.buf.line_start(ed.buf.line_of(cur));
        bool blank = true;
        for (u64 at = start; at < cur && blank; ++at) blank = char_at(ed, at) == ' ' || char_at(ed, at) == '\t';
        u64 p = cur;
        for (char n = char_at(ed, p); blank && (n == ' ' || n == '\t' || n == '\r' || n == '\n'); n = char_at(ed, ++p)) {}
        if (blank && p > cur && char_at(ed, p) == c && std::ranges::find(d.closers.at, p) != d.closers.at.end() && ed.buf.line_of(p) > ed.buf.line_of(cur)) {
            std::erase(d.closers.at, p);
            // (The lines from the one typed on to the closer's own, which is
            // kept with its indent.)
            const u64 keep = ed.buf.line_start(ed.buf.line_of(p));
            ed.replace(start, keep, "");
            ed.move_to(start + (p - keep) + 1, false);  // (after it)
            pair_rev_ = ed.revision();
            scroll_to_cursor();
            dirty_ = true;
            return true;
        }
    }
    // Over a closer it put in.
    if (!ed.has_selection() && char_at(ed, cur) == c && std::ranges::find(pair_closers_, cur) != pair_closers_.end()) {
        std::erase(pair_closers_, cur);
        ed.move_to(cur + 1, false);
        pair_rev_ = ed.revision();
        scroll_to_cursor();
        return true;
    }
    const char close = closer_of(c);
    if (!close) return false;
    const bool quote = close == c;
    if (ed.has_selection() && !(cfg_.modal && vim_->mode() != Vim::kInsert)) {  // round what is selected
        const u64 lo = ed.sel_min(), hi = ed.sel_max();
        ed.begin_group();
        ed.replace(hi, hi, std::string(1, close));
        ed.replace(lo, lo, std::string(1, c));
        ed.end_group();
        ed.move_to(lo + 1, false);
        ed.move_to(hi + 1, true);
        scroll_to_cursor();
        return true;
    }
    const char next = char_at(ed, cur), prev = cur > 0 ? char_at(ed, cur - 1) : 0;
    const bool room = next == 0 || next == ' ' || next == '\t' || next == '\n' || next == '\r' || next == ')' || next == ']' || next == '}' || next == ',' || next == ';';
    if (!room || in_text(d, cur)) return false;
    if (quote && (word_char(prev) || prev == c)) return false;
    ed.insert(std::string{c, close});
    ed.move_to(cur + 1, false);
    for (u64& p : pair_closers_)
        if (p >= cur) p += 2;
    pair_closers_.push_back(cur + 1);
    pair_doc_ = d.id;
    pair_rev_ = ed.revision();
    scroll_to_cursor();
    lsp().lsp_typed(text);
    return true;
}

// Backspace between a pair it put in takes both; Enter between brackets
// opens an indented line between them.
bool App::pair_key(const SDL_KeyboardEvent& k) {
    if (!cfg_.close_pairs || (k.key != SDLK_BACKSPACE && k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) return false;
    if (cfg_.modal && vim_->mode() != Vim::kInsert) return false;
    Doc& d = *pane_->doc;
    Editor& ed = d.ed;
    if (d.read_only || d.vendor_locked() || d.drawn_over() || ed.has_selection() || ed.multi()) return false;
    const u64 cur = ed.cursor();
    if (cur == 0) return false;
    const char prev = char_at(ed, cur - 1), next = char_at(ed, cur);
    if (closer_of(prev) == 0 || closer_of(prev) != next) return false;
    if (pair_doc_ != d.id || pair_rev_ != ed.revision()) pair_closers_.clear();
    if (k.key == SDLK_BACKSPACE) {
        if (std::ranges::find(pair_closers_, cur) == pair_closers_.end()) return false;
        std::erase(pair_closers_, cur);
        ed.replace(cur - 1, cur + 1, "");
        for (u64& p : pair_closers_)
            if (p > cur) p -= 2;
        pair_rev_ = ed.revision();
    } else {
        if (prev == '"' || prev == '\'' || prev == '`') return false;
        const u64 line = ed.buf.line_of(cur), start = ed.buf.line_start(line);
        std::string indent;
        for (u64 at = start; at < cur; ++at) {
            const char c = char_at(ed, at);
            if (c != ' ' && c != '\t') break;
            indent += c;
        }
        const std::string unit = d.indent_tabs ? std::string("\t") : std::string(std::max<u32>(1, indent_step()), ' ');
        const std::string nl = ed.crlf() ? "\r\n" : "\n";
        ed.replace(cur, cur, nl + indent + unit + nl + indent);
        ed.move_to(cur + nl.size() + indent.size() + unit.size(), false);
        pair_closers_.clear();
        // (The closer, now on a line of its own below: typed again on a
        // blank line above, it is that one.)
        if (!d.closers.on) d.ed.listen(&d.closers), d.closers.on = true;
        d.closers.at.push_back(cur + 2 * nl.size() + 2 * indent.size() + unit.size());
    }
    scroll_to_cursor();
    dirty_ = true;
    return true;
}

// After what was typed went in as it would anyway: the closers put in
// after it move along by as much.
void App::pairs_follow(u64 cursor_before, u64 size_before, u64 rev_before) {
    const Editor& ed = pane_->doc->ed;
    if (pair_closers_.empty() || pair_doc_ != pane_->doc->id || pair_rev_ != rev_before) return;
    const u64 size = ed.buf.size();
    if (size > size_before && ed.cursor() == cursor_before + (size - size_before)) {
        for (u64& p : pair_closers_)
            if (p >= cursor_before) p += size - size_before;
        pair_rev_ = ed.revision();
    } else if (ed.revision() != rev_before) {
        pair_closers_.clear();
    }
}

// ---------------------------------------------------------------- indentation without Vim

namespace {

// Where the blanks from `at` on end, before `limit`. (A mark on the last
// blank makes a character of it that is not one.)
u64 past_blanks(const Editor& ed, u64 at, u64 limit) {
    const u64 from = at;
    for (char c = char_at(ed, at); at < limit && (c == ' ' || c == '\t'); c = char_at(ed, ++at)) {}
    if (at > from && at < limit && static_cast<unsigned char>(char_at(ed, at)) >= 0x80) at = std::max(from, ed.prev_char(ed.next_char(at)));
    return at;
}

}  // namespace

// Enter at a caret: a new line as far in as this one, at the text after
// the caret (blanks before that go), what is selected replaced. By the
// language's rules (Vim's), a level further in after a line that opens one,
// this line a level out first if it starts with a closer ("end" typed, then
// Enter), and the new one too if what goes down to it does. A caret in a
// line's leading blanks takes them along: no line is left holding only
// blanks. One undo step.
void App::enter_indent() {
    Editor& ed = pane_->doc->ed;
    if (u64 from = 0; note_live().enter(ed, &from)) return;  // (a Markdown list's next item, a quote's next line)
    vim_language();
    const IndentRules* rules = vim_->indent_rules;
    const std::string unit = rules ? indent_unit() : std::string(), &marker = vim_->comment_left;
    const u64 lo = ed.sel_min(), hi = ed.sel_max(), line = ed.buf.line_of(lo), start = ed.buf.line_start(line);
    const u64 text = past_blanks(ed, start, lo), from = text == lo ? start : lo;
    const u64 skip = past_blanks(ed, hi, ed.line_end(ed.buf.line_of(hi)));
    std::string indent = ed.buf.text(start, text - start), out;
    const bool code = rules && text < lo;  // (code before the caret, staying on this line)
    const bool closer = code && closer_indent(*rules, ed, line, unit, marker, &out);
    if (closer) indent = out;
    if (code) indent = indent_after(*rules, ed, line, lo, std::move(indent), unit, marker);
    const std::string nl = ed.crlf() ? "\r\n" : "\n";
    ed.begin_group();
    ed.replace(from, skip, nl + indent);
    u64 at = from + nl.size() + indent.size();
    if (closer) {  // (after: the place of the line break stays as it was worked out)
        ed.replace(start, text, out);
        at = at - (text - start) + out.size();
    }
    ed.move_to(at, false);
    if (rules && at < ed.line_end(ed.buf.line_of(at))) indent_closer(*rules, ed, ed.buf.line_of(at), unit, marker);
    ed.end_group();
}

// A character about to be typed at the caret, without Vim: whether it makes
// a closer of the start of its line ("}", or "end" with the sign or blank
// after it), by the language's rules. (Letters, most of what is typed, go
// no further than a look at the character.)
bool App::closer_coming(const char* text) {
    const char c = text[0];
    if (!c || text[1] || static_cast<unsigned char>(c) >= 0x80 || word_char(c)) return false;
    vim_language();
    return vim_->indent_rules && closer_typed(*vim_->indent_rules, pane_->doc->ed, pane_->doc->ed.sel_min(), static_cast<u8>(c));
}

// And once it is in: the line a level out, if it is not out that far.
void App::closer_out(u64 line) { indent_closer(*vim_->indent_rules, pane_->doc->ed, line, indent_unit(), vim_->comment_left); }

// ---------------------------------------------------------------- more carets than one

// The other carets of the split with the keyboard, drawn: each a bar in the
// cursor's colour, and what each has selected (Visual mode's, with Vim: the
// character under it too) as a selection is.
void App::caret_marks(FrameDesc& fd) {
    if (focus_view_ >= fd.view_count) return;
    const Editor& ed = pane_->doc->ed;
    const u64 placed = cfg_.modal ? vim_->placed() : ~0ull;  // (a cursor Q put where the primary still is)
    if (!ed.multi() && placed == ~0ull) return;
    GridSpec& g = fd.views[focus_view_].grid;
    caret_decos_.assign(g.decos.begin(), g.decos.end());
    if (placed != ~0ull && placed <= ed.buf.size()) {
        const u64 line = ed.buf.line_of(placed);
        if (line >= g.top_line && line < g.bottom()) {
            const u32 col = ed.col_between(ed.buf.line_start(line), placed);
            caret_decos_.push_back({line, col, col + 1, kDecoCaret});
        }
    }
    const Buffer& b = ed.buf;
    const bool visual = cfg_.modal && vim_->visual();
    for (const Editor::Caret& c : ed.carets()) {
        u64 lo = std::min(c.cursor, c.anchor), hi = std::max(c.cursor, c.anchor);
        if (visual) hi = std::min(ed.next_char(hi), b.size());
        if (hi > lo) {
            const u64 l0 = b.line_of(lo), l1 = b.line_of(hi);
            for (u64 l = std::max(l0, g.top_line); l <= l1 && l < g.bottom(); ++l) {
                const u32 c0 = l == l0 ? ed.col_between(b.line_start(l), lo) : 0;
                const u32 c1 = l == l1 ? ed.col_between(b.line_start(l), hi) : ~0u;
                caret_decos_.push_back({l, c0, c1, kDecoSelect});
            }
            fd.views[focus_view_].sel_radius = look().sel;
        }
        const u64 line = b.line_of(c.cursor);
        if (line < g.top_line || line >= g.bottom()) continue;
        const u32 col = ed.col_between(b.line_start(line), c.cursor);
        caret_decos_.push_back({line, col, col + 1, kDecoCaret});
    }
    g.decos = caret_decos_;
}

// Cmd+D: the word at the cursor selected; then, each time, the next place
// the selection's text is found (after the last caret, round past the end)
// gets a caret of its own, selected, the view going to it. A word taken
// from the cursor so is looked for as a whole word. (every: all of them at
// once; skip: the next instead of the one the primary has, which goes.)
void App::caret_add_match(bool every, bool skip) {
    Doc& d = *pane_->doc;
    Editor& ed = d.ed;
    if (cfg_.modal) vim_attach();  // (first: taken up, Vim puts the selection away)
    if (cfg_.modal && vim_->visual()) carets_from_visual();  // (Visual mode's selections, as the editor's)
    if (!ed.has_selection()) {
        ed.select_word(ed.cursor());
        caret_word_ = ed.selection_text();
        caret_history_.clear();
        if (!every) {
            if (cfg_.modal) carets_to_visual();
            scroll_to_cursor();
            dirty_ = true;
            return;
        }
    }
    const std::string what = ed.selection_text();
    if (what.empty()) return;
    const bool whole = what == caret_word_;
    // (Looked for in the buffer where it is, not a copy of all of it.)
    const u64 size = ed.buf.size();
    const Vim::Pattern pat{what, false, false, nullptr, {}};
    auto byte_at = [&](u64 at) {
        char c = 0;
        ed.buf.read(at, &c, 1);
        return c;
    };
    auto word_char = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80; };
    // (A whole word's edges only where it has a word's letter: "->" taken
    // from the cursor is found after "r", as Vim's * finds it.)
    auto fits = [&](u64 at) {
        if (!whole) return true;
        return (at == 0 || !word_char(what.front()) || !word_char(byte_at(at - 1))) &&
               (at + what.size() >= size || !word_char(what.back()) || !word_char(byte_at(at + what.size())));
    };
    constexpr size_t npos = std::string::npos;
    auto next = [&](u64 from) -> size_t {
        if (from >= size) return npos;
        const u64 at = Vim::each_match(ed.buf, pat, from, size, [&](u64 a) { return fits(a); });
        return at == ~0ull ? npos : static_cast<size_t>(at);
    };
    // (The carets there are, by where each starts: looked up by halving.)
    std::vector<u64> starts;
    for (const Editor::Caret& c : ed.all_carets()) starts.push_back(std::min(c.cursor, c.anchor));
    std::ranges::sort(starts);
    auto taken = [&](u64 at) { return std::ranges::binary_search(starts, at); };
    if (every) {
        // (Every one found first, then added at once: carets merged once.)
        std::vector<Editor::Caret> made;
        u64 free_from = 0;
        Vim::each_match(ed.buf, pat, 0, size, [&](u64 at) {
            if (at < free_from || !fits(at)) return false;
            free_from = at + what.size();
            if (!taken(at)) made.push_back({at + what.size(), at, ~0u});
            return false;
        });
        ed.add_carets(made);
    } else {
        u64 last = 0;
        for (const Editor::Caret& c : ed.all_carets()) last = std::max(last, std::max(c.cursor, c.anchor));
        size_t at = next(last);
        if (at == std::string::npos || taken(at)) at = next(0);
        while (at != std::string::npos && taken(at)) at = next(at + 1);
        if (at == std::string::npos) {
            if (cfg_.modal) carets_to_visual();
            return notify("No more of it to find");
        }
        if (skip) {
            ed.set_caret({at + what.size(), at, ~0u});
        } else {
            caret_history_.push_back(ed.caret());
            ed.add_primary({at + what.size(), at, ~0u});
        }
    }
    if (cfg_.modal) carets_to_visual();  // (selected carets are Visual mode's to go on with)
    scroll_to_cursor();
    dirty_ = true;
}

// Cmd+U: the caret Cmd+D added last goes, the one before it the primary again.
void App::caret_pop() {
    Editor& ed = pane_->doc->ed;
    if (cfg_.modal) vim_attach();
    if (!ed.multi()) return;
    const bool visual = cfg_.modal && vim_->visual();
    if (visual) carets_from_visual();
    Editor::Caret back;
    bool found = false;
    while (!caret_history_.empty() && !found) {
        back = caret_history_.back();
        caret_history_.pop_back();
        for (const Editor::Caret& c : ed.carets())
            if (std::min(c.cursor, c.anchor) == std::min(back.cursor, back.anchor)) {
                back = c;
                found = true;
            }
    }
    if (!found) back = ed.carets().back();  // (none kept: the last of the others)
    std::vector<Editor::Caret> keep;
    for (const Editor::Caret& c : ed.carets())
        if (c.cursor != back.cursor || c.anchor != back.anchor) keep.push_back(c);
    ed.clear_carets();
    ed.set_caret(back);
    ed.add_carets(keep);
    if (visual) carets_to_visual();
    scroll_to_cursor();
    dirty_ = true;
}

// A caret at the end of each line what is selected is on (the primary on
// the last), each selection's lines alike; with Vim on each line's last
// character, in Normal mode.
void App::carets_per_line() {
    Editor& ed = pane_->doc->ed;
    if (cfg_.modal) vim_attach();
    if (cfg_.modal && vim_->visual()) carets_from_visual();
    std::vector<Editor::Caret> made;
    for (const Editor::Caret& c : ed.all_carets()) {
        const u64 lo = std::min(c.cursor, c.anchor), hi = std::max(c.cursor, c.anchor);
        const u64 l0 = ed.buf.line_of(lo);
        u64 l1 = ed.buf.line_of(hi);
        if (hi > lo && l1 > l0 && hi == ed.buf.line_start(l1)) --l1;  // (up to the start of a line: not that one)
        for (u64 l = l0; l <= l1; ++l) {
            u64 at = ed.line_end(l);
            if (cfg_.modal && at > ed.buf.line_start(l)) at = ed.prev_char(at);
            made.push_back({at, at, ~0u});
        }
    }
    if (made.empty()) return;
    ed.clear_carets();
    ed.set_caret(made.back());
    made.pop_back();
    ed.add_carets(made);
    if (cfg_.modal) vim_after(Vim::kHandled);
    dirty_ = true;
}

// The matches of a pattern (Vim's kind, as :s takes) in each selection,
// each selected with a caret of its own; split: the text between them.
void App::carets_by_pattern(bool split) {
    if (cfg_.modal) vim_attach();
    if (cfg_.modal && vim_->visual()) carets_from_visual();
    Editor& ed = pane_->doc->ed;
    if (!ed.has_selection() && !ed.multi()) return notify("Select the text to look in first");
    find_choose(kFindInput, split ? "Split by" : "Select", "", [this, split](const std::string& typed) -> std::string {
        if (typed.empty() || !pane_ || !pane_->doc) return {};
        Editor& e = pane_->doc->ed;
        const Vim::Pattern p = Vim::parse_pattern(typed);
        if (!p.error.empty()) return p.error;
        std::vector<Editor::Caret> made;
        for (const Editor::Caret& c : e.all_carets()) {
            const u64 lo = std::min(c.cursor, c.anchor), hi = std::max(c.cursor, c.anchor);
            u64 from = lo;
            Vim::each_whole(e.buf, p, lo, hi, false, [&](const RegexMatch& m) {
                if (m.end > hi) return false;
                if (split) {
                    if (m.start > from) made.push_back({m.start, from, ~0u});
                    from = m.end;
                } else if (m.end > m.start) {
                    made.push_back({m.end, m.start, ~0u});
                }
                return true;
            });
            if (split && hi > from) made.push_back({hi, from, ~0u});
        }
        if (made.empty()) return split ? "Nothing left between its matches" : "No match in what is selected";
        e.clear_carets();
        e.set_caret(made.back());
        made.pop_back();
        e.add_carets(made);
        if (cfg_.modal) carets_to_visual();
        dirty_ = true;
        return {};
    });
}

// Blanks before each line's first caret until every one is in the column
// of the one furthest right (the other carets on a line move with it).
void App::carets_align() {
    if (cfg_.modal) vim_attach();
    Editor& ed = pane_->doc->ed;
    if (!ed.multi()) return;
    std::vector<std::pair<u64, u32>> firsts;  // (each line's first caret: where, and its column)
    u32 most = 0;
    for (const Editor::Caret& c : ed.all_carets()) {
        const u64 at = std::min(c.cursor, c.anchor), line = ed.buf.line_of(at);
        if (!firsts.empty() && ed.buf.line_of(firsts.back().first) == line) continue;
        const u32 col = ed.col_between(ed.buf.line_start(line), at);
        firsts.push_back({at, col});
        most = std::max(most, col);
    }
    // (Each caret after the blanks put in before it: worked out here, the
    // edits' own moving of carets at the very place being either way.)
    size_t primary = 0;
    std::vector<Editor::Caret> all = ed.all_carets(&primary);
    auto moved = [&](u64 at) {
        u64 by = 0;
        for (const auto& [where, col] : firsts)
            if (where <= at) by += most - col;
        return at + by;
    };
    for (Editor::Caret& c : all) c.cursor = moved(c.cursor), c.anchor = moved(c.anchor);
    ed.begin_group();
    for (size_t i = firsts.size(); i-- > 0;)
        if (firsts[i].second < most) ed.replace(firsts[i].first, firsts[i].first, std::string(most - firsts[i].second, ' '));
    ed.end_group();
    ed.clear_carets();
    ed.set_caret(all[primary]);
    all.erase(all.begin() + static_cast<std::ptrdiff_t>(primary));
    ed.add_carets(all);
    if (cfg_.modal) vim_after(Vim::kHandled);
    dirty_ = true;
}

// With Vim: what the carets have selected becomes Visual mode's, each
// caret's anchor where its Visual mode begins and its cursor on the last
// character selected (as Vim has them); and back, the editor's selections.
void App::carets_to_visual() {
    Editor& ed = pane_->doc->ed;
    vim_attach();
    std::vector<Editor::Caret> others = ed.carets();
    ed.clear_carets();
    vim_->adopt_selection(ed);
    Editor::Caret primary = ed.caret();
    primary.anchor = vim_->visual() ? vim_->visual_start() : primary.cursor;
    ed.set_caret(primary);
    for (Editor::Caret& c : others) {
        const u64 lo = std::min(c.cursor, c.anchor), hi = std::max(c.cursor, c.anchor);
        c.anchor = lo;
        c.cursor = hi > lo ? ed.prev_char(hi) : lo;
    }
    ed.add_carets(others);
    vim_after(Vim::kHandled);
}

void App::carets_from_visual() {
    Editor& ed = pane_->doc->ed;
    std::vector<Editor::Caret> all = ed.all_carets();
    u64 plo = 0, phi = 0;
    const bool primary_sel = vim_selection(&plo, &phi);
    vim_->keys(ed, "<Esc>");
    vim_after(Vim::kHandled);
    ed.clear_carets();
    const u64 size = ed.buf.size();
    for (Editor::Caret c : all) {
        const u64 lo = std::min(c.cursor, c.anchor), hi = std::min(std::max(c.cursor, c.anchor) < size ? ed.next_char(std::max(c.cursor, c.anchor)) : size, size);
        if (primary_sel && lo == plo) continue;  // (the primary's, below)
        ed.add_caret({hi, lo, ~0u});
    }
    if (primary_sel) {
        ed.move_to(plo, false);
        ed.move_to(phi, true);
    }
}

// A caret on the line above the highest (dir -1) or below the lowest, at
// the column the primary keeps.
void App::caret_add_line(int dir) {
    Editor& ed = pane_->doc->ed;
    const std::vector<Editor::Caret> all = ed.all_carets();
    const Editor::Caret& edge = dir < 0 ? all.front() : all.back();
    // (From the selection's own edge: a line inside it would only be merged into it.)
    const u64 line = ed.buf.line_of(dir < 0 ? std::min(edge.cursor, edge.anchor) : std::max(edge.cursor, edge.anchor));
    if (dir < 0 ? line == 0 : line + 1 >= ed.buf.line_count()) return;
    const u32 col = ed.caret().want_col != ~0u ? ed.caret().want_col : ed.col_between(ed.buf.line_start(ed.buf.line_of(ed.cursor())), ed.cursor());
    const u64 at = ed.off_at(dir < 0 ? line - 1 : line + 1, col);
    Editor::Caret primary = ed.caret();
    primary.want_col = col;
    ed.add_caret({at, at, col});
    ed.set_caret(primary);
    dirty_ = true;
}

// Alt+click: a caret there, or (on one) that one gone. Alt+drag after it:
// a caret on each line between, selecting the columns between.
void App::caret_click(float x, float y, bool drag) {
    Editor& ed = pane_->doc->ed;
    u64 line = 0;
    u32 col = 0;
    point_line_col(x, y, &line, &col);
    if (!drag) {
        const u64 off = ed.off_at(line, col);
        column_from_line_ = line, column_from_col_ = col;
        std::vector<Editor::Caret> keep;
        bool removed = false;
        for (const Editor::Caret& c : ed.carets()) {
            if (c.cursor == off && c.anchor == off) removed = true;
            else keep.push_back(c);
        }
        if (!removed && ed.multi() && ed.cursor() == off && !ed.has_selection()) {  // (the primary itself: the last other one takes its place)
            ed.set_caret(keep.back());
            keep.pop_back();
            removed = true;
        }
        if (removed) {
            ed.clear_carets();
            ed.add_carets(keep);
        } else if (ed.cursor() != off || ed.has_selection()) {
            ed.add_primary({off, off, ~0u});
        }
        column_keep_ = ed.carets();
        dirty_ = true;
        return;
    }
    // (The carets there were before the press stay; the column's take the place of the one it made.)
    const u64 l0 = std::min(column_from_line_, line), l1 = std::max(column_from_line_, line);
    const u32 c0 = std::min(column_from_col_, col), c1 = std::max(column_from_col_, col);
    ed.clear_carets();
    auto at_line = [&](u64 l) { return Editor::Caret{ed.off_at(l, c1), ed.off_at(l, c0), c1}; };
    ed.set_caret(at_line(line));  // (the primary first: the one on the mouse's line)
    std::vector<Editor::Caret> all = column_keep_;  // (put in at once: each addition by itself goes over them all)
    for (u64 l = l0; l <= l1; ++l)
        if (l != line) all.push_back(at_line(l));
    ed.add_carets(all);
    dirty_ = true;
}

// Copied with more carets than one: what each has selected (`pieces`), and
// that as one text, a line each (an empty one for a caret with nothing
// selected, so that each line goes back to its own; no line break more after
// whole lines). False: none has anything selected, and nothing is copied.
bool App::carets_text(std::string* out, std::vector<std::string>* pieces) const {
    const Editor& ed = pane_->doc->ed;
    out->clear();
    pieces->clear();
    bool any = false;
    for (const Editor::Caret& c : ed.all_carets()) {
        const u64 lo = std::min(c.cursor, c.anchor), hi = std::max(c.cursor, c.anchor);
        if (!pieces->empty() && !pieces->back().ends_with('\n')) *out += '\n';
        *out += pieces->emplace_back(ed.buf.text(lo, hi - lo));
        any = any || hi > lo;
    }
    return any;
}

// With nothing selected at any caret, Copy and Cut take the lines they are
// on: each once, with its end (one put after the file's last line where it
// has none). False: something is selected, or the tab has no text of its own.
bool App::carets_lines_text(std::string* out, std::vector<std::string>* pieces) const {
    const Editor& ed = pane_->doc->ed;
    out->clear();
    pieces->clear();
    if (!pane_->doc->has_own_text() || ed.buf.size() == 0) return false;
    std::vector<u64> lines;
    for (const Editor::Caret& c : ed.all_carets()) {
        if (c.cursor != c.anchor) return false;
        lines.push_back(ed.buf.line_of(c.cursor));
    }
    std::ranges::sort(lines);
    lines.erase(std::ranges::unique(lines).begin(), lines.end());
    for (const u64 l : lines) {
        const u64 from = ed.buf.line_start(l), to = l + 1 < ed.buf.line_count() ? ed.buf.line_start(l + 1) : ed.buf.size();
        std::string text = ed.buf.text(from, to - from);
        if (!text.ends_with('\n')) text += '\n';
        *out += pieces->emplace_back(std::move(text));
    }
    if (pieces->size() == 1) pieces->clear();
    return true;
}

// "Delete the lines": those the carets (and what each has selected) are on,
// as one undo step. Each caret goes to the line that follows, in its
// column; after the last line of the file, to the one before.
void App::lines_delete() {
    Doc& d = *pane_->doc;
    if (d.drawn_over()) return;
    const Editor& ed = d.ed;
    struct Run {
        u64 l0, l1;
        u32 col;
    };
    std::vector<Run> runs;
    for (const auto& [lo, hi] : carets_chosen()) {
        Run r{0, 0, 0};
        chosen_lines(ed, lo, hi, &r.l0, &r.l1);
        const u64 at = lo == hi ? lo : std::clamp(ed.cursor(), lo, hi);
        r.col = ed.col_between(ed.buf.line_start(ed.buf.line_of(at)), at);
        runs.push_back(r);
    }
    std::ranges::sort(runs, {}, &Run::l0);
    std::vector<Run> joined;  // (lines beside each other are taken out as one)
    for (const Run& r : runs) {
        if (!joined.empty() && r.l0 <= joined.back().l1 + 1) joined.back().l1 = std::max(joined.back().l1, r.l1);
        else joined.push_back(r);
    }
    std::vector<TextChange> changes;
    std::vector<u64> carets;
    u64 gone = 0;  // (bytes taken out before)
    for (const Run& r : joined) {
        const bool last = r.l1 + 1 >= ed.buf.line_count();
        const u64 from = last && r.l0 > 0 ? ed.line_end(r.l0 - 1) : ed.buf.line_start(r.l0);
        const u64 to = last ? ed.buf.size() : ed.buf.line_start(r.l1 + 1);
        if (last) carets.push_back(r.l0 > 0 ? ed.off_at(r.l0 - 1, r.col) - gone : 0);
        else carets.push_back(ed.off_at(r.l1 + 1, r.col) - gone - (to - from));
        gone += to - from;
        if (to > from) changes.push_back({from, to, {}});
    }
    if (!changes.empty()) (void)text_changes(changes, carets);
}

// (A line pasted as a line: App::paste_text.)
void App::paste_line(Editor& ed, std::string line) {
    if (!line.ends_with('\n')) line += '\n';
    const u64 at = ed.cursor(), size = ed.buf.size();
    const u64 start = ed.buf.line_start(ed.buf.line_of(at));
    if (ed.replace(start, start, line)) ed.move_to(at + (ed.buf.size() - size), false);
}

// Pasted with more carets than one: copied from as many, each has its own
// back; as many lines as carets, a line each; else all of it at each. What
// is pasted at each as one caret's is (App::paste_prepare): its prompts off,
// its lines moved to where that caret is indented, where the settings say so
// (or `fit`).
void App::carets_paste(const ClipEntry& e, bool fit) {
    const Doc& d = *pane_->doc;
    Editor& ed = pane_->doc->ed;
    std::string text = e.text;
    const size_t carets = ed.carets().size() + 1;
    std::vector<std::string> lines;
    if (e.pieces.size() == carets) {
        lines = e.pieces;
        for (std::string& l : lines) paste_clean(d, &l);
    } else {
        paste_clean(d, &text);
        for (size_t at = 0; at <= text.size();) {
            const size_t nl = std::min(text.find('\n', at), text.size());
            lines.push_back(text.substr(at, nl - at));
            at = nl + 1;
        }
        if (text.ends_with('\n') && lines.size() != carets) lines.pop_back();  // (whole lines copied: no last empty one)
    }
    const bool spread = lines.size() == carets;
    size_t k = 0;
    ed.each_caret([&] {
        std::string here = spread ? lines[k++] : text;
        const bool line = e.whole && !ed.has_selection();
        if (line && !here.ends_with('\n')) here += '\n';
        paste_fit(d, &here, line ? ed.buf.line_start(ed.buf.line_of(ed.cursor())) : ed.sel_min(), fit);
        if (line) paste_line(ed, std::move(here));
        else ed.insert(here);
    });
}

std::vector<std::pair<u64, u64>> App::carets_chosen() {
    if (cfg_.modal) vim_attach();
    const Editor& ed = pane_->doc->ed;
    std::vector<std::pair<u64, u64>> out;
    u64 l0 = 0, l1 = 0;
    u32 c0 = 0, c1 = 0;
    if (cfg_.modal && vim_->block(ed, &l0, &l1, &c0, &c1)) {
        for (u64 l = l0; l <= l1; ++l)  // (a line that ends before the block has no part in it)
            if (const u64 at = ed.off_at(l, c0); ed.col_between(ed.buf.line_start(l), at) >= c0) out.emplace_back(at, ed.off_at(l, c1));
        return out;
    }
    u64 plo = 0, phi = 0;
    const bool vim = cfg_.modal && vim_selection(&plo, &phi);
    size_t primary = 0;
    const std::vector<Editor::Caret> all = ed.all_carets(&primary);
    const u64 size = ed.buf.size();
    for (size_t i = 0; i < all.size(); ++i) {
        u64 lo = std::min(all[i].cursor, all[i].anchor), hi = std::max(all[i].cursor, all[i].anchor);
        if (vim && i == primary) lo = plo, hi = phi;
        else if (vim && hi < size) hi = ed.next_char(hi);  // (Visual mode's last character is in it)
        else if (cfg_.modal && !vim) lo = hi = all[i].cursor;
        out.emplace_back(lo, hi);
    }
    return out;
}

bool App::text_changes(const std::vector<TextChange>& changes, const std::vector<u64>& carets) {
    Doc& d = *pane_->doc;
    if (d.read_only || vendor_refuse(d)) return false;
    Editor& ed = d.ed;
    if (cfg_.modal && vim_->visual()) {
        vim_->keys(ed, "<Esc>");
        vim_after(Vim::kHandled);
    }
    ed.clear_carets();
    ed.begin_group();
    for (size_t i = changes.size(); i-- > 0;) ed.replace(changes[i].at, changes[i].to, changes[i].with);
    ed.end_group();
    std::vector<Editor::Caret> at;
    for (u64 off : carets) {
        // (Vim's Normal mode is on a character, never past the line's last.)
        if (const u64 line = ed.buf.line_of(off); cfg_.modal && vim_->mode() == Vim::kNormal && off == ed.line_end(line) && off > ed.buf.line_start(line)) off = ed.prev_char(off);
        at.push_back({off, off, ~0u});
    }
    if (!at.empty()) {
        ed.set_caret(at[0]);
        ed.add_carets(std::span(at).subspan(1));
    }
    if (cfg_.modal) {
        vim_attach();
        vim_after(Vim::kHandled);
    }
    scroll_to_cursor();
    dirty_ = true;
    return true;
}

// Every caret, for the tests: line:column (from 1) of each, its selection's
// other end after a dash when it has one; the primary starred.
std::string App::caret_dump() const {
    const Editor& ed = pane_->doc->ed;
    size_t primary = 0;
    const std::vector<Editor::Caret> all = ed.all_carets(&primary);
    auto place = [&](u64 off) {
        const u64 l = ed.buf.line_of(off);
        return std::to_string(l + 1) + ":" + std::to_string(ed.col_between(ed.buf.line_start(l), off) + 1);
    };
    std::string out;
    for (size_t i = 0; i < all.size(); ++i) {
        out += (i ? " " : "") + std::string(i == primary ? "*" : "") + place(all[i].cursor);
        if (all[i].anchor != all[i].cursor) out += "-" + place(all[i].anchor);
    }
    return out;
}

BLIT_COMMANDS(Editing, 400) {
    // Comments, without Vim's gc: the lines the selection is on, or the cursor's.
    cmds.own("Comment or uncomment the lines", {key(SDLK_SLASH, kP)}, [this] { comment_lines(); });
    cmds.own("Move the lines up", {key(SDLK_UP, kA)}, [this] { lines_move(-1); });
    cmds.own("Move the lines down", {key(SDLK_DOWN, kA)}, [this] { lines_move(1); });
    cmds.own("Delete the lines", {}, [this] { lines_delete(); }).needs |= kNeedText;
    cmds.own("Copy the lines down", {key(SDLK_DOWN, kA | kS)}, [this] { lines_copy(1); });
    cmds.own("Copy the lines up", {key(SDLK_UP, kA | kS)}, [this] { lines_copy(-1); });
    cmds.own("Calculator\xE2\x80\xA6", {}, [this] { scratchpad().open(); });
    cmds.own("Add a calculation (divider, filter, trace, power)\xE2\x80\xA6", {}, [this] { scratchpad().add(); });
    cmds.own("Put the scratchpad line's answer in the code\xE2\x80\xA6", {}, [this] { scratchpad().answer(); });
    cmds.own("Change the number's base (hex, decimal, binary, octal)", {}, [this] { number_tools().cycle(); });
    cmds.own("Change the value here in any form\xE2\x80\xA6", {}, [this] { number_tools().edit(); });
    cmds.own("Pick a colour\xE2\x80\xA6", {}, [this] { colours().pick(); }).needs |= kNeedText;
    cmds.own("Insert a symbol by name\xE2\x80\xA6", {}, [this] { symbols().pick(SymbolSet::kAll); });
    cmds.own("Insert a math symbol by name\xE2\x80\xA6", {}, [this] { symbols().pick(SymbolSet::kMath); });
    cmds.own("Insert a Nerd Font icon by name\xE2\x80\xA6", {}, [this] { symbols().pick(SymbolSet::kNerd); });
    cmds.own("Change the name's case (snake, camel, Pascal, kebab, upper)", {}, [this] { transforms().cycle(); });
    cmds.own("Transform the text\xE2\x80\xA6", {}, [this] { transforms().pick(); });
    cmds.own("Show the floating-point value here bit by bit", {}, [this] { float_look(); });
    cmds.own("Show the bit fields of the number at the cursor", {}, [this] { bit_fields().show(); });
    // (Vim has Ctrl+D and Ctrl+U in every mode: Alt with them too where Ctrl is shared.)
    cmds.own("Add the next match to the carets", also({key(SDLK_D, kP)}, {key(SDLK_D, kA)}), [this] { caret_add_match(false); });
    cmds.own("Add carets to every match", {key(SDLK_L, kP | kS)}, [this] { caret_add_match(true); });
    cmds.own("Skip this match for the next", {key(SDLK_D, kP | kA | kS)}, [this] { caret_add_match(false, true); });
    cmds.own("Take back the last caret added", also({key(SDLK_U, kP)}, {key(SDLK_U, kA)}), [this] { caret_pop(); });
    cmds.own("Add a caret at the end of each line selected", {key(SDLK_I, kA | kS)}, [this] { carets_per_line(); });
    cmds.own("Select each match of a pattern\xE2\x80\xA6", {}, [this] { carets_by_pattern(false); });
    cmds.own("Split the selection by a pattern\xE2\x80\xA6", {}, [this] { carets_by_pattern(true); });
    cmds.own("Line the carets up", {}, [this] { carets_align(); });
    // (Ctrl+Shift's arrows select by words where Ctrl is the editor's: Ctrl+Alt+K and J there.)
    cmds.own("Add a caret on the line above", {mac_keys() ? key(SDLK_UP, kC | kS) : key(SDLK_K, kP | kA)}, [this] { caret_add_line(-1); });
    cmds.own("Add a caret on the line below", {mac_keys() ? key(SDLK_DOWN, kC | kS) : key(SDLK_J, kP | kA)}, [this] { caret_add_line(1); });
    // Text in columns (appcolumns.cpp).
    cmds.own("Align the lines on\xE2\x80\xA6", {}, [this] { column_tools().align(false); }).needs |= kNeedText;
    cmds.own("Align the lines on every match of\xE2\x80\xA6", {}, [this] { column_tools().align(true); }).needs |= kNeedText;
    cmds.own("Fill the carets with a sequence\xE2\x80\xA6", {}, [this] { column_tools().sequence(); }).needs |= kNeedText;
    cmds.own("Add to the numbers selected\xE2\x80\xA6", {}, [this] { column_tools().arithmetic(false); }).needs |= kNeedText;
    cmds.own("Multiply the numbers selected\xE2\x80\xA6", {}, [this] { column_tools().arithmetic(true); }).needs |= kNeedText;
    cmds.own("Sum the numbers selected", {}, [this] { column_tools().sum(); }).needs |= kNeedText;
    // Lookup tables, bit sequences, random numbers and UUIDs (appdatagen.cpp).
    cmds.own("Generate a table or test data\xE2\x80\xA6", {}, [this] { datagen().open(); });
    cmds.own("Generate the file's data again", {}, [this] { datagen().again(); }).needs |= kNeedText;
    // The Markdown table or the matrix literal at the cursor.
    auto table = [&](const char* title, TableEdit edit) { cmds.own(title, {}, [this, edit] { column_tools().table(edit); }).needs |= kNeedText; };
    table("Move the table's column left", {TableOp::kMove, true, false});
    table("Move the table's column right", {TableOp::kMove, true, true});
    table("Move the table's row up", {TableOp::kMove, false, false});
    table("Move the table's row down", {TableOp::kMove, false, true});
    table("Insert a table column on the left", {TableOp::kInsert, true, false});
    table("Insert a table column on the right", {TableOp::kInsert, true, true});
    table("Insert a table row above", {TableOp::kInsert, false, false});
    table("Insert a table row below", {TableOp::kInsert, false, true});
    table("Delete the table's column", {TableOp::kDelete, true, false});
    table("Delete the table's row", {TableOp::kDelete, false, false});
    cmds.own("Insert a snippet\xE2\x80\xA6", {}, [this] { snippets().pick(); });
    cmds.own("Document the function (Doxygen, docstring or help block)", {}, [this] { doc_comments().insert(); });
    cmds.own("Leave one caret", {}, [this] {
        if (cfg_.modal) vim_->end_carets(pane_->doc->ed);
        pane_->doc->ed.clear_carets();
        dirty_ = true;
    });
}

}  // namespace blit

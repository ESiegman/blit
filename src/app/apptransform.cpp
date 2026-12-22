// "Change the name's case": the name at each caret (or the names selected)
// taken on through snake, camel, Pascal, kebab and upper case, all to the
// same, and back to how it was written. "Transform the text…": one list of
// what texttransform.hpp does to text, each row with what it makes, the
// choice tried out as a diff in a tab beside the file (as local history
// shows a version), Enter doing it in one undo step. What they are of is
// each caret's selection; with nothing selected, the name, the word or the
// line at each caret, and for the ones on lines the whole file (or, with
// several carets, their lines).
#include <algorithm>

#include "apptransform.hpp"
#include "doc.hpp"
#include "scripthooks.hpp"
#include "texttransform.hpp"
#include "utf8.hpp"
#include "vim.hpp"

namespace blit {

void diff_text(std::string_view was, std::string_view now, std::string* text, std::vector<u32>* off, std::vector<u8>* style, i64* first);

namespace {

constexpr u64 kPreviewMost = 4 << 20;  // the largest file whose diff is made as the choice moves
constexpr size_t kUnderList = 16;      // blank lines before the diff: the list, over the top of the tab, hides as many
constexpr u64 kNotesMost = 256 << 10;  // the most text every row's note is made from

// Languages whose names have a - in them (no language too: a word is one there).
bool hyphen_names(std::string_view lang) {
    static constexpr std::string_view kThem[] = {"", "css", "scss", "html", "xml", "yaml", "toml", "json", "markdown", "devicetree", "clojure", "scheme", "commonlisp", "elisp"};
    return std::ranges::find(kThem, lang) != std::end(kThem);
}

// The lines a run is on, their breaks with them: a run that ends at a line's
// start leaves that line out.
template <class S>
S lines_around(const Editor& ed, S s) {
    const u64 l0 = ed.buf.line_of(s.lo);
    u64 l1 = ed.buf.line_of(s.hi);
    if (l1 > l0 && s.hi == ed.buf.line_start(l1)) --l1;
    return {ed.buf.line_start(l0), l1 + 1 < ed.buf.line_count() ? ed.buf.line_start(l1 + 1) : ed.buf.size()};
}

}  // namespace

bool TransformFeature::editable() {
    const Doc* d = docs_.front_doc();
    if (!d || !d->has_own_text() || d->read_only || d->loading) return status_.notify("The tab in front is not one to edit"), false;
    if (d->vendor_locked()) return status_.notify("Not changed: this file is vendored, generated or binary. \"Allow editing this vendored file\" lets you change it", 1), false;
    return true;
}

TransformFeature::Carets TransformFeature::carets() {
    const Editor& ed = docs_.front_doc()->ed;
    Carets out;
    size_t primary = 0;
    const std::vector<Editor::Caret> all = ed.all_carets(&primary);
    const bool modal = workspace_.config().modal;
    if (modal) docs_.vim_attach();
    const Vim* const vim = modal ? &input_.vim_engine() : nullptr;
    u64 line0 = 0, line1 = 0;
    u32 col0 = 0, col1 = 0;
    if (vim && vim->block(ed, &line0, &line1, &col0, &col1)) {  // (a rectangle: its part of each line)
        for (u64 l = line0; l <= line1; ++l) {
            const Span s{ed.off_at(l, col0), ed.off_at(l, col1)};
            if (s.hi > s.lo) out.at.push_back(s);
        }
        out.selected = !out.at.empty();
        if (out.at.empty()) out.at.push_back({ed.cursor(), ed.cursor()});
        return out;
    }
    const bool visual = vim && vim->visual(), whole = visual && vim->mode() == Vim::kVisualLine;
    for (size_t i = 0; i < all.size(); ++i) {
        Span s{std::min(all[i].cursor, all[i].anchor), std::max(all[i].cursor, all[i].anchor)};
        if (visual) {
            if (i != primary || !input_.vim_selected(&s.lo, &s.hi)) s.hi = s.hi < ed.buf.size() ? ed.next_char(s.hi) : s.hi;
            if (whole) {  // (whole lines: without the last one's break)
                s = lines_around(ed, s);
                s.hi = ed.line_end(ed.buf.line_of(s.hi > s.lo ? s.hi - 1 : s.hi));
            }
        } else if (modal) {
            s.lo = s.hi = all[i].cursor;  // (Normal mode's anchor is no selection)
        }
        if (i == primary) out.primary = out.at.size(), out.forward = all[i].cursor >= all[i].anchor;
        out.selected = out.selected || s.hi > s.lo;
        out.at.push_back(s);
    }
    return out;
}

// The runs a transform of that kind is of. *items: they are lines (or parts
// of lines) of several carets, transformed among themselves. For whole
// lines, *c becomes those lines.
std::vector<TransformFeature::Span> TransformFeature::places(const Editor& ed, Carets* c, TransformOn on, bool* items) const {
    std::vector<Span> out;
    *items = false;
    auto add = [&](Span s) {
        if (s.hi > s.lo && (out.empty() || s.lo >= out.back().hi)) out.push_back(s);
    };
    if (on == TransformOn::kLines) {
        if (!c->selected && c->at.size() == 1) return {{0, ed.buf.size()}};
        const bool blocks = c->at.size() == 1 || std::ranges::any_of(c->at, [&](const Span& s) { return ed.buf.line_of(s.lo) != ed.buf.line_of(s.hi); });
        if (!blocks) {
            *items = true;
            for (const Span& s : c->at) {
                if (c->selected) add(s);
                else if (const u64 l = ed.buf.line_of(s.lo); out.empty() || ed.buf.line_of(out.back().lo) != l) out.push_back({ed.buf.line_start(l), ed.line_end(l)});
            }
            return out;
        }
        size_t primary = 0;
        for (size_t i = 0; i < c->at.size(); ++i) {
            const Span s = lines_around(ed, c->at[i]);
            if (!out.empty() && s.lo < out.back().hi) out.back().hi = std::max(out.back().hi, s.hi);
            else out.push_back(s);
            if (i == c->primary) primary = out.size() - 1;
        }
        c->at = out, c->primary = primary, c->selected = true;
        return out;
    }
    for (const Span& s : c->at) {
        if (s.hi > s.lo) {
            add(s);
            continue;
        }
        if (c->selected) continue;
        const u64 line = ed.buf.line_of(s.lo), from = ed.buf.line_start(line);
        const std::string text = ed.buf.text(from, ed.line_end(line) - from);
        size_t a = 0, b = text.size();
        if (on == TransformOn::kText) a = std::min(text.find_first_not_of(" \t"), text.size());
        else if (!name_at(text, static_cast<size_t>(s.lo - from), on == TransformOn::kNames && hyphen_names(docs_.doc_language(*docs_.front_doc())), &a, &b)) continue;
        add({from + a, from + b});
    }
    return out;
}

// The edits a transform makes, in the text's order (none: nothing to change).
bool TransformFeature::plan(const Editor& ed, size_t which, Carets* c, std::vector<Edit>* edits, std::string* why) const {
    const TransformOn on = text_transforms()[which].on;
    bool items = false;
    const std::vector<Span> at = places(ed, c, on, &items);
    if (at.empty()) return *why = on == TransformOn::kNames ? "no name at the cursor" : on == TransformOn::kWord ? "no word at the cursor" : "no text here", false;
    std::vector<std::string> was;
    for (const Span& s : at) was.push_back(ed.buf.text(s.lo, s.hi - s.lo));
    if (!items) {
        for (size_t i = 0; i < at.size(); ++i) {
            std::string out;
            if (!transform_text(which, was[i], &out, why)) return false;
            if (out != was[i]) edits->push_back({at[i].lo, at[i].hi, std::move(out)});
        }
        return true;
    }
    TransformItems made = transform_items(which, was);
    for (size_t i = 0; i < at.size(); ++i) {
        if (made.kept[i]) {
            if (made.text[i] != was[i]) edits->push_back({at[i].lo, at[i].hi, std::move(made.text[i])});
            continue;
        }
        Edit gone{at[i].lo, at[i].hi, {}};
        if (!c->selected) {  // (a whole line, its break with it: the one before, for the last)
            const u64 l = ed.buf.line_of(at[i].lo);
            if (l + 1 < ed.buf.line_count()) gone.hi = ed.buf.line_start(l + 1);
            else if (l > 0) gone.lo = ed.line_end(l - 1);
        }
        if (!edits->empty() && gone.lo < edits->back().hi) edits->back().hi = gone.hi;  // (the line before goes too)
        else if (gone.hi > gone.lo) edits->push_back(std::move(gone));
    }
    return true;
}

// The edits made, as one undo step, and each caret where its text is then:
// what was selected still is (with Vim, its start).
void TransformFeature::apply(Editor& ed, const std::vector<Edit>& edits, const Carets& c) {
    const bool modal = workspace_.config().modal;
    if (modal) input_.vim_visual_end();
    std::vector<i64> shift{0};  // what the edits before each add
    for (const Edit& e : edits) shift.push_back(shift.back() + static_cast<i64>(e.text.size()) - static_cast<i64>(e.hi - e.lo));
    auto moved = [&](u64 at) {
        const size_t i = static_cast<size_t>(std::ranges::partition_point(edits, [&](const Edit& e) { return e.hi <= at; }) - edits.begin());
        auto by = [&](u64 off) { return static_cast<u64>(static_cast<i64>(off) + shift[i]); };
        if (i == edits.size() || at <= edits[i].lo) return by(at);
        const std::string& text = edits[i].text;
        size_t in = std::min<size_t>(static_cast<size_t>(at - edits[i].lo), modal && !text.empty() ? text.size() - 1 : text.size());
        while (in > 0 && in < text.size() && is_cont(static_cast<u8>(text[in]))) --in;
        return by(edits[i].lo) + in;
    };
    ed.clear_carets();
    ed.begin_group();
    for (size_t i = edits.size(); i-- > 0;) ed.replace(edits[i].lo, edits[i].hi, edits[i].text);
    ed.end_group();
    std::vector<Editor::Caret> all;
    for (const Span& s : c.at) {
        const u64 lo = moved(s.lo), hi = modal || s.hi == s.lo ? lo : moved(s.hi);
        all.push_back(c.forward ? Editor::Caret{hi, lo, ~0u} : Editor::Caret{lo, hi, ~0u});
    }
    ed.set_caret(all[c.primary]);
    all.erase(all.begin() + static_cast<std::ptrdiff_t>(c.primary));
    ed.add_carets(all);
    if (modal) {
        docs_.vim_attach();
        input_.vim_after(Vim::kHandled);
    }
    docs_.cursor_shown();
    status_.redraw();
}

// ---------------------------------------------------------------- the name's case

void TransformFeature::cycle() {
    if (!editable()) return;
    Doc& d = *docs_.front_doc();
    Editor& ed = d.ed;
    const Carets c = carets();
    auto same = [](const Span& a, const Span& b) { return a.lo == b.lo && a.hi == b.hi; };
    // (Again, with nothing moved or typed since: on from there, from the names as they were.)
    if (cycled_.doc != d.id || cycled_.revision != ed.revision() || !std::ranges::equal(cycled_.carets, c.at, same)) {
        cycled_ = {};
        Carets at = c;
        bool items = false;
        for (const Span& s : places(ed, &at, TransformOn::kNames, &items)) {
            const std::string text = ed.buf.text(s.lo, s.hi - s.lo);
            for (const auto& [from, to] : c.selected ? names_in(text) : std::vector<std::pair<size_t, size_t>>{{0, text.size()}}) {
                cycled_.at.push_back({s.lo + from, s.lo + to});
                cycled_.first.push_back(text.substr(from, to - from));
            }
        }
        if (cycled_.at.empty()) return status_.notify(c.selected ? "No name in what is selected" : "No name at the cursor");
        cycled_.began = cycled_.now = names_case_of(cycled_.first);
    }
    const std::vector<std::string> made = names_next(cycled_.first, cycled_.began, &cycled_.now);
    std::vector<Edit> edits;
    i64 shift = 0;
    for (size_t i = 0; i < made.size(); ++i) {
        Span& s = cycled_.at[i];
        if (ed.buf.text(s.lo, s.hi - s.lo) != made[i]) edits.push_back({s.lo, s.hi, made[i]});
        const u64 lo = static_cast<u64>(static_cast<i64>(s.lo) + shift);
        shift += static_cast<i64>(made[i].size()) - static_cast<i64>(s.hi - s.lo);
        s = {lo, lo + made[i].size()};
    }
    if (edits.empty()) return status_.notify("That name is the same in every case");
    apply(ed, edits, c);
    cycled_.doc = d.id, cycled_.revision = ed.revision(), cycled_.carets = carets().at;
}

// ---------------------------------------------------------------- the list

// What each transform makes of the first of its texts, for its row.
std::vector<std::string> TransformFeature::notes(const Editor& ed) const {
    std::vector<std::string> out;
    for (size_t i = 0; i < text_transforms().size(); ++i) {
        const TransformOn on = text_transforms()[i].on;
        Carets c = picking_.carets;
        bool items = false;
        const std::vector<Span> at = places(ed, &c, on, &items);
        std::string text;
        u64 bytes = 0;
        for (size_t k = 0; k < (items ? at.size() : std::min<size_t>(at.size(), 1)); ++k) {
            bytes += at[k].hi - at[k].lo;
            if (bytes > kNotesMost) break;
            text += (k ? "\n" : "") + ed.buf.text(at[k].lo, at[k].hi - at[k].lo);
        }
        out.push_back(at.empty() ? "nothing here" : bytes > kNotesMost ? std::string() : transform_note(i, text));
    }
    return out;
}

void TransformFeature::pick() {
    if (!editable()) return;
    Doc& d = *docs_.front_doc();
    if (d.ed.buf.size() == 0) return status_.notify("There is no text to transform");
    picking_ = {};
    picking_.doc = d.id, picking_.revision = d.ed.revision();
    picking_.carets = carets();
    picking_.visual = workspace_.config().modal && input_.vim_engine().visual();
    for (const Editor::Caret& o : d.ed.carets()) picking_.others.emplace_back(o.cursor, o.anchor);
    picking_.preview = d.ed.buf.size() <= kPreviewMost;
    std::vector<std::string> rows;
    for (const TextTransform& t : text_transforms()) rows.emplace_back(t.name);
    std::vector<std::string> made = notes(d.ed);
    const size_t n = picking_.carets.at.size();
    const bool sel = picking_.carets.selected;
    status_.find_preview_item(n > 1 ? "Transform at " + std::to_string(n) + (sel ? " selections" : " carets") : sel ? "Transform the selection" : "Transform (nothing is selected)", std::move(rows), last_,
                              [this](int i) { show(i); }, [this](int i) { chosen(i); }, [this] { cancelled(); });
    status_.find_notes(std::move(made));
    show(static_cast<int>(last_));
}

// A transform tried out: what it changes, as a diff in the tab beside the file.
void TransformFeature::show(int which) {
    const Doc* src = docs_.find_doc(picking_.doc);
    if (!src || !picking_.preview || which < 0 || static_cast<size_t>(which) >= text_transforms().size() || src->ed.revision() != picking_.revision) return;
    Carets c = picking_.carets;
    std::vector<Edit> edits;
    std::string why, text;
    std::vector<u32> off{0};
    std::vector<u8> style{4};
    i64 first = 0;
    if (!plan(src->ed, static_cast<size_t>(which), &c, &edits, &why)) {
        text = "(cannot be done: " + why + ")";
    } else if (edits.empty()) {
        text = "(nothing changes)";
    } else {
        const std::string was = src->ed.buf.text(0, src->ed.buf.size());
        std::string now;
        u64 at = 0;
        for (const Edit& e : edits) {
            now.append(was, at, e.lo - at);
            now += e.text;
            at = e.hi;
        }
        now.append(was, at);
        off.clear(), style.clear();
        diff_text(was, now, &text, &off, &style, &first);
    }
    text.insert(0, kUnderList, '\n');
    for (u32& o : off) o += static_cast<u32>(kUnderList);
    Doc* tab = picking_.tab ? docs_.find_doc(picking_.tab) : nullptr;
    if (!tab) {
        tab = layout_.new_doc_after(picking_.doc);
        if (!tab) return;
        tab->title = "Transform: " + (src->ed.path.empty() ? std::string("untitled") : base_name(src->ed.path));
        tab->read_only = true;
        picking_.tab = tab->id;
    }
    panels_.view_fill(tab->id, std::move(text), std::move(off), std::move(style), std::max<i64>(0, first) + static_cast<i64>(kUnderList), 0);
    layout_.tab_revealed(picking_.tab);
    frame_.theme_pick();
    status_.redraw();
}

// The diff's tab goes, and the file is in front again.
void TransformFeature::close_tab() {
    if (picking_.tab) {
        docs_.close_tab(picking_.tab);
        picking_.tab = 0;
        layout_.tab_revealed(picking_.doc);
    }
    status_.redraw();
}

void TransformFeature::chosen(int which) {
    if (which < 0 || static_cast<size_t>(which) >= text_transforms().size()) return cancelled();
    last_ = static_cast<size_t>(which);
    close_tab();
    Doc* d = docs_.front_doc();
    if (!d || d->id != picking_.doc) return;
    if (d->ed.revision() != picking_.revision) return status_.notify("The text has changed since: nothing transformed", 1);
    Carets c = picking_.carets;
    std::vector<Edit> edits;
    std::string why;
    if (!plan(d->ed, last_, &c, &edits, &why)) return cancelled(), status_.notify(std::string(text_transforms()[last_].name) + ": " + why, 1);
    if (edits.empty()) return cancelled(), status_.notify(std::string(text_transforms()[last_].name) + ": nothing to change");
    apply(d->ed, edits, c);
}

// Nothing done: with Vim, what was selected is selected again (its Visual
// mode ended as the diff came to the front).
void TransformFeature::cancelled() {
    close_tab();
    Doc* d = docs_.front_doc();
    if (!picking_.visual || !d || d->id != picking_.doc || d->ed.revision() != picking_.revision) return;
    docs_.vim_attach();
    Vim& vim = input_.vim_engine();
    if (vim.visual()) return;
    d->ed.clear_carets();
    vim.keys(d->ed, "gv");
    for (const auto& [cursor, anchor] : picking_.others) d->ed.add_caret({cursor, anchor, ~0u});
    input_.vim_after(Vim::kHandled);
}

}  // namespace blit

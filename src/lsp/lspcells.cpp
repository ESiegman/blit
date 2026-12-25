// A note's cells as the files their language servers see, and what the
// servers say of those files as places and edits in the note (lspcells.hpp).
#include "lspcells.hpp"

#include <algorithm>

#include "lsp.hpp"

namespace blit {

const LspCell* cell_at(std::span<const LspCell> cells, u32 line, std::string_view language) {
    const auto after = std::ranges::upper_bound(cells, line, {}, &LspCell::line);
    if (after == cells.begin()) return nullptr;
    const LspCell& c = *std::prev(after);
    return line < c.end() && (language.empty() || c.language == language) ? &c : nullptr;
}

std::string cells_code(std::string_view text, std::span<const LspCell> cells, std::string_view language) {
    std::string out;
    size_t at = 0;
    auto cell = cells.begin();
    for (u32 line = 0;; ++line) {
        const size_t nl = text.find('\n', at);
        while (cell != cells.end() && line >= cell->end()) ++cell;
        if (cell != cells.end() && line >= cell->line && cell->language == language && !std::ranges::binary_search(cell->held, line - cell->line)) {
            const std::string_view l = text.substr(at, nl == std::string_view::npos ? nl : nl - at);
            out += l.substr(std::min<size_t>(cell->cut[line - cell->line], l.size()));
        }
        if (nl == std::string_view::npos) return out;
        out += '\n';
        at = nl + 1;
    }
}

bool code_change(std::string_view was, std::string_view now, bool utf16, CodeChange* out) {
    const size_t least = std::min(was.size(), now.size());
    size_t head = static_cast<size_t>(std::ranges::mismatch(was.substr(0, least), now.substr(0, least)).in1 - was.begin());
    if (head == least && was.size() == now.size()) return false;
    size_t tail = 0;
    while (tail < least - head && was[was.size() - 1 - tail] == now[now.size() - 1 - tail]) ++tail;
    // (No character is cut in two.)
    auto inside = [](std::string_view s, size_t at) { return at < s.size() && (static_cast<u8>(s[at]) & 0xC0) == 0x80; };
    while (head > 0 && (inside(was, head) || inside(now, head))) --head;
    while (tail > 0 && (inside(was, was.size() - tail) || inside(now, now.size() - tail))) --tail;
    auto place = [&](size_t at, u32* line, u32* col) {
        const std::string_view before = was.substr(0, at);
        const size_t nl = before.rfind('\n');
        const std::string_view on = nl == std::string_view::npos ? before : before.substr(nl + 1);
        *line = static_cast<u32>(std::ranges::count(before, '\n'));
        *col = utf16 ? Lsp::utf16_units(on) : static_cast<u32>(on.size());
    };
    place(head, &out->l0, &out->c0);
    place(was.size() - tail, &out->l1, &out->c1);
    out->from = head;
    out->to = now.size() - tail;
    return true;
}

namespace {

constexpr u32 kLineEnd = 1u << 30;  // (a column past any line's end: its end)

const LspCell* first_after(std::span<const LspCell> cells, std::string_view language, u32 line) {
    for (const LspCell& c : cells)
        if (c.line >= line && c.language == language && !c.cut.empty()) return &c;
    return nullptr;
}
const LspCell* last_before(std::span<const LspCell> cells, std::string_view language, u32 line) {
    const LspCell* found = nullptr;
    for (const LspCell& c : cells)
        if (c.line < line && c.language == language && !c.cut.empty()) found = &c;
    return found;
}

}  // namespace

void cells_range(std::span<const LspCell> cells, std::string_view language, u32* l0, u32* c0, u32* l1, u32* c1) {
    const u32 from = *l0, to = *l1;
    const bool wide = to > from || *c1 > *c0;
    bool moved = false;
    if (const LspCell* c = cell_at(cells, from, language)) {
        *c0 += c->cut[from - c->line];
    } else if (const LspCell* next = first_after(cells, language, from)) {
        *l0 = next->line, *c0 = next->cut[0], moved = true;
    } else if (const LspCell* last = last_before(cells, language, from)) {
        *l0 = last->end() - 1, *c0 = kLineEnd, moved = true;
    }
    if (const LspCell* c = cell_at(cells, to, language)) {
        *c1 += c->cut[to - c->line];
    } else if (const LspCell* last = last_before(cells, language, to); last && last->end() > *l0 && !moved) {
        *l1 = last->end() - 1, *c1 = kLineEnd;
    } else {  // (all of it off the code: a mark on the line it was put on)
        *l1 = *l0, *c1 = wide ? kLineEnd : *c0;
    }
}

CellEdit cells_edit(std::span<const LspCell> cells, std::string_view language, u32 lines, const std::function<std::string(u32 line, u32 bytes)>& lead, LspTextEdit* e) {
    std::string& text = e->text;
    const LspCell* in = nullptr;
    u32 touched = 0;
    for (const LspCell& c : cells) {
        if (c.language != language || c.cut.empty() || c.line > e->l1 || c.end() <= e->l0) continue;
        if (c.line == e->l1 && e->c1 == 0 && e->l1 > e->l0) continue;  // (up to its start)
        in = &c;
        if (++touched > 1) return CellEdit::kOutside;
        for (const u32 h : c.held) {
            const u32 at = c.line + h;
            const bool joins = e->l0 < at && e->l1 == at && !text.ends_with('\n') && (e->c0 || !text.empty());
            if ((e->l0 <= at && e->l1 > at) || joins) return CellEdit::kOutside;
        }
    }
    auto drop_front = [&] { text.erase(0, std::min(text.find_first_not_of("\r\n"), text.size())); };
    auto drop_back = [&] { text.resize(text.find_last_not_of(" \t\r\n") + 1); };
    bool at_end = false;  // (it starts after its cell's last line)
    bool from_line_start = e->c0 == 0;
    if (!in) {
        drop_front();
        if (text.find_first_not_of(" \t\r\n") == std::string::npos) return CellEdit::kNothing;
        const LspCell* before = last_before(cells, language, e->l0 + 1);
        const LspCell* after = first_after(cells, language, e->l0);
        in = before && (before->end() == e->l0 || !after) ? before : after;
        if (!in) return CellEdit::kNothing;
        at_end = in == before;
        if (!text.ends_with('\n')) text += '\n';
        e->l0 = e->l1 = at_end ? in->end() : in->line;
        e->c0 = e->c1 = at_end ? 0 : in->cut[0];
    } else {
        const bool past = e->l1 >= in->end();
        if (e->l0 < in->line) {
            drop_front();
            e->l0 = in->line;
            e->c0 = in->cut[0];
            from_line_start = true;
        } else {
            e->c0 += in->cut[e->l0 - in->line];
        }
        if (past) {
            if (e->l1 > in->end()) drop_back();
            e->l1 = in->end();
            e->c1 = 0;
            // (What is after the cell, its closing fence, stays on a line of its own.)
            if (text.empty() ? !from_line_start : !text.ends_with('\n')) text += '\n';
            if (text.empty()) e->c0 = 0;  // (whole lines gone, with what was in front of them)
        } else {
            e->c1 += in->cut[e->l1 - in->line];
        }
    }
    // What the cell's lines have in front of them, in front of the new ones.
    const u32 like = at_end ? in->end() - 1 : e->l0;
    const std::string front = in->cut[like - in->line] ? lead(like, in->cut[like - in->line]) : std::string();
    if (!front.empty()) {
        const bool blank = front.find_first_not_of(" \t") == std::string::npos, to_end = e->l1 >= in->end();
        std::string out = at_end ? front : std::string();
        for (size_t i = 0; i < text.size(); ++i) {
            out += text[i];
            if (text[i] != '\n') continue;
            const bool last = i + 1 == text.size();
            if (last ? !to_end : !(blank && text[i + 1] == '\n')) out += front;
        }
        text = std::move(out);
    }
    if (at_end && in->end() >= lines) {  // (a cell the text ends in: there is no line after it)
        e->l0 = e->l1 = lines - 1;
        e->c0 = e->c1 = kLineEnd;
        text.insert(0, 1, '\n');
        text.pop_back();
    }
    return CellEdit::kMade;
}

}  // namespace blit

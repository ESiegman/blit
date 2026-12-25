// A Markdown text's lists and quotes by the keys (notelists.hpp).
#include "notelists.hpp"

#include <algorithm>
#include <cctype>

#include "notemd.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u32 kTab = 4;  // (as Markdown counts them)

bool digit(char c) { return c >= '0' && c <= '9'; }

u32 width_of_blanks(std::string_view s) {
    u32 n = 0;
    for (const char c : s) n += c == '\t' ? kTab - n % kTab : 1;
    return n;
}

// The lines of the list the cursor is in, each taken apart: what quotes it,
// its indentation, its item's mark, and the rest.
struct Line {
    std::string quote;   // "> "
    u32 indent = 0;      // columns
    bool tabs = false;   // (made with tabs)
    std::string mark;    // "-", "12.", "" none: a line that goes on
    std::string rest;    // after the mark, its space with it
    NoteLine is;
    u32 was = 0;         // which line of the text it is (~0u: a new one)
    // As it was in the text: a line nothing of has changed stays as it was
    // written (blanks at its end, tabs after spaces).
    struct Before {
        std::string whole, mark, rest;
        u32 indent = 0;
        bool tabs = false;
    } before{};
    bool blank() const { return is.kind == NoteLine::kBlank; }
    bool ordered() const { return !mark.empty() && digit(mark[0]); }
    // The columns what it says starts after its indentation at.
    u32 inside() const {
        size_t gap = 0;
        while (gap < rest.size() && rest[gap] == ' ') ++gap;
        return static_cast<u32>(mark.size() + (gap == 0 || gap > 4 || gap == rest.size() ? 1 : gap));
    }
    bool same() const { return was != ~0u && indent == before.indent && tabs == before.tabs && mark == before.mark && rest == before.rest; }
    std::string text() const { return same() ? before.whole : quote + (blank() ? std::string() : (tabs ? std::string(indent / kTab, '\t') + std::string(indent % kTab, ' ') : std::string(indent, ' '))) + mark + rest; }
};

struct List {
    std::vector<Line> lines;
    bool one_number = false;  // every item of a list has its first's number
    size_t end_of(size_t i) const {  // one past an item's last line (the blank ones after it are not its)
        const u8 deep = lines[i].is.depth;
        size_t end = i + 1;
        for (size_t k = i + 1; k < lines.size(); ++k) {
            if (lines[k].blank()) continue;
            if (lines[k].is.item ? lines[k].is.depth <= deep : lines[k].is.depth < deep) break;
            end = k + 1;
        }
        return end;
    }
    // The item before one in the same list, or after it; ~0: none.
    size_t before(size_t i) const {
        for (size_t k = i; k-- > 0;)
            if (lines[k].is.item && lines[k].is.depth <= lines[i].is.depth) return lines[k].is.depth == lines[i].is.depth ? k : ~size_t{0};
        return ~size_t{0};
    }
    size_t after(size_t i) const {
        for (size_t k = end_of(i); k < lines.size(); ++k)
            if (lines[k].is.item) return lines[k].is.depth == lines[i].is.depth ? k : ~size_t{0};
        return ~size_t{0};
    }
    size_t under(size_t i) const {  // the item it is under
        for (size_t k = i; k-- > 0;)
            if (lines[k].is.item && lines[k].is.depth < lines[i].is.depth) return k;
        return ~size_t{0};
    }
    void shift(size_t from, size_t end, i64 by) {
        for (size_t k = from; k < end; ++k) lines[k].indent = static_cast<u32>(std::max<i64>(0, static_cast<i64>(lines[k].indent) + by));
    }
    static u64 number_of(const Line& l) {
        u64 n = 0;
        for (const char c : l.mark)
            if (digit(c)) n = n * 10 + static_cast<u64>(c - '0');
        return n;
    }
    // Whether the lists here write one number for all their items, as many
    // do so that a new item changes no other line.
    bool writes_one_number() const {
        bool any = false;
        for (size_t k = 0; k < lines.size(); ++k) {
            if (!lines[k].is.item || !lines[k].ordered()) continue;
            const size_t b = before(k);
            if (b == ~size_t{0} || !lines[b].ordered()) continue;
            if (number_of(lines[b]) != number_of(lines[k])) return false;
            any = true;
        }
        return any;
    }
    // Numbers counted again from each list's first, what is under an item
    // moved with it as its number grows.
    void number() {
        std::vector<std::pair<u8, u64>> open;  // (each list open: how deep, and its next number)
        for (size_t k = 0; k < lines.size(); ++k) {
            Line& l = lines[k];
            if (!l.is.item) continue;
            while (!open.empty() && open.back().first > l.is.depth) open.pop_back();
            const bool first = open.empty() || open.back().first < l.is.depth;
            if (!l.ordered()) {
                if (first) open.emplace_back(l.is.depth, 0);
                else open.back().second = 0;
                continue;
            }
            u64 n = number_of(l);
            if (first) open.emplace_back(l.is.depth, n);
            else if (open.back().second) n = open.back().second;
            open.back().second = one_number ? n : n + 1;
            const std::string mark = std::to_string(n) + l.mark.back();
            if (mark == l.mark || mark.size() > 10) continue;
            const i64 by = static_cast<i64>(mark.size()) - static_cast<i64>(l.mark.size());
            l.mark = mark;
            if (!l.tabs) shift(k + 1, end_of(k), by);
        }
    }
};

// Enter in a quote's text, outside its lists: the next line starts with the
// same >s, and as far in after them. From a line with nothing after them,
// out of the innermost quote (but a quoted cell's or formula's empty line is its own).
NoteListResult quote_enter(std::string_view line, u64 start, u64 cursor, const NoteLine& is, std::string_view nl) {
    NoteListResult out;
    size_t i = 0, last = 0;
    u32 seen = 0;
    for (; i < line.size() && seen < is.quote; ++i) {
        if (line[i] == '>') ++seen, last = i;
        else if (line[i] != ' ' && line[i] != '\t') return out;  // (a paragraph going on with no > of its own)
    }
    if (seen < is.quote || cursor < start + i) return out;
    const size_t body = std::min(line.find_first_not_of(" \t", i), line.size());
    const std::string prefix(line.substr(0, body));
    const bool own = is.kind == NoteLine::kCode || is.kind == NoteLine::kMath || is.kind == NoteLine::kHtml;
    if (body == line.size() && !own) {
        const std::string left = seen > 1 ? std::string(str_trim_right(line.substr(0, last))) + " " : std::string();
        out.changes.push_back({start + left.size(), start + line.size(), {}});
        if (line.substr(0, left.size()) != left) out.changes.back() = {start, start + line.size(), left};
        out.cursor = start + left.size();
    } else {
        const size_t at = std::max(static_cast<size_t>(cursor - start), body);
        const size_t skip = std::min(line.find_first_not_of(" \t", at), line.size());
        out.changes.push_back({start + at, start + skip, std::string(nl) + prefix});
        out.cursor = start + at + nl.size() + prefix.size();
    }
    out.found = true;
    return out;
}

}  // namespace

NoteListResult note_list_key(std::string_view text, u64 cursor, NoteListKey key, bool tabs) {
    NoteListResult out;
    if (text.size() >= (u64{1} << 31) || cursor > text.size()) return out;
    const std::vector<NoteLine> is = note_lines(text, nullptr);
    std::vector<size_t> starts{0};
    for (size_t nl = text.find('\n'); nl != std::string_view::npos; nl = text.find('\n', nl + 1)) starts.push_back(nl + 1);
    if (is.size() != starts.size()) return out;
    const auto text_of = [&](size_t k) {
        std::string_view s = text.substr(starts[k], (k + 1 < starts.size() ? starts[k + 1] - 1 : text.size()) - starts[k]);
        if (s.ends_with('\r')) s.remove_suffix(1);
        return s;
    };
    const size_t here = static_cast<size_t>(std::upper_bound(starts.begin(), starts.end(), cursor) - starts.begin()) - 1;
    cursor = std::min<u64>(cursor, starts[here] + text_of(here).size());  // (one between a line's \r and its \n is at the line's end)
    const std::string nl = starts.size() > 1 && starts[1] > 1 && text[starts[1] - 2] == '\r' ? "\r\n" : "\n";
    if (key == NoteListKey::kEnter && is[here].quote && !is[here].item) return quote_enter(text_of(here), starts[here], cursor, is[here], nl);
    if (is[here].kind == NoteLine::kBlank || !is[here].depth) return out;
    if (key == NoteListKey::kEnter && !is[here].item) return out;
    // All of the list: the lines round this one in the same quote that are in an item, and the blank ones between.
    const auto in = [&](size_t k) { return is[k].quote == is[here].quote && (is[k].kind == NoteLine::kBlank || is[k].depth); };
    size_t first = here, last = here;
    while (first > 0 && in(first - 1)) --first;
    while (last + 1 < is.size() && in(last + 1)) ++last;
    while (is[first].kind == NoteLine::kBlank || !is[first].item) {
        if (first == here) return out;
        ++first;
    }
    while (is[last].kind == NoteLine::kBlank) --last;
    List list;
    size_t at = 0;
    for (size_t k = first; k <= last; ++k) {
        Line l;
        l.is = is[k];
        l.was = static_cast<u32>(k);
        const std::string_view s = text_of(k);
        if (k == here) at = list.lines.size();
        size_t i = 0;
        for (u32 q = 0; q < l.is.quote && i < s.size(); ++i)
            if (s[i] == '>') ++q;
        if (l.is.quote && i < s.size() && s[i] == ' ') ++i;
        l.quote = s.substr(0, i);
        size_t body = std::min(s.find_first_not_of(" \t", i), s.size());
        if (l.is.item) {
            // (An item started on its item's own line, "- - a": the outer one's mark is this one's too.)
            size_t n = body;
            while (n < s.size() && (digit(s[n]) || std::string_view("-*+.)").contains(s[n])) && s[n] != ' ') ++n;
            l.mark = s.substr(body, n - body);
            if (l.mark.empty()) return out;  // (after a blank of another kind, a stray \r: left as it is)
            l.rest = s.substr(n);
        } else {
            l.rest = s.substr(body);
        }
        const std::string_view blanks = s.substr(i, body - i);
        l.indent = width_of_blanks(blanks), l.tabs = blanks.contains('\t');
        l.before = {std::string(s), l.mark, l.rest, l.indent, l.tabs};
        list.lines.push_back(std::move(l));
    }
    std::vector<Line>& ls = list.lines;
    // The item: this line's, or the one the line goes on.
    size_t item = at;
    while (!ls[item].is.item || ls[item].is.depth > ls[at].is.depth) {
        if (item == 0) return out;
        --item;
    }
    out.found = true;
    list.one_number = list.writes_one_number();
    const std::string_view line = text_of(here);
    size_t from_end = line.size() - std::min(line.size(), static_cast<size_t>(cursor) - starts[here]);  // (the cursor, from its line's end)
    const size_t end = list.end_of(item);
    const bool by_tabs = tabs || std::ranges::any_of(ls, &Line::tabs);
    const auto as_neighbour = [&](size_t of) {  // (one that joins a list has its marks)
        if (of == ~size_t{0} || ls[of].ordered() == ls[item].ordered()) {
            if (of != ~size_t{0} && !ls[of].mark.empty()) ls[item].mark.back() = ls[of].mark.back();
            return;
        }
        const i64 was = static_cast<i64>(ls[item].mark.size());
        ls[item].mark = ls[of].ordered() ? "1" + ls[of].mark.substr(ls[of].mark.size() - 1) : ls[of].mark;
        if (!by_tabs) list.shift(item + 1, end, static_cast<i64>(ls[item].mark.size()) - was);
    };
    const auto deeper = [&](i64 by) {
        for (size_t k = item; k < end; ++k)
            if (!ls[k].blank()) ls[k].is.depth = static_cast<u8>(ls[k].is.depth + by);
    };
    switch (key) {
        case NoteListKey::kIn: {
            const size_t over = list.before(item);
            if (over == ~size_t{0}) return out.why = "It is the first item of its list: there is none before it to put it under", out;
            // (With those under that one already, else where what it says starts.)
            size_t mate = ~size_t{0};
            for (size_t k = over + 1; k < item; ++k)
                if (ls[k].is.item && ls[k].is.depth == ls[item].is.depth + 1) mate = k;
            const u32 to = mate != ~size_t{0} ? ls[mate].indent : by_tabs ? (ls[over].indent / kTab + 1) * kTab : ls[over].indent + ls[over].inside();
            list.shift(item, end, static_cast<i64>(to) - ls[item].indent);
            if (by_tabs)
                for (size_t k = item; k < end; ++k) ls[k].tabs = true;
            deeper(1);
            if (mate != ~size_t{0}) as_neighbour(mate);
            else if (ls[item].ordered()) ls[item].mark = "1" + ls[item].mark.substr(ls[item].mark.size() - 1);
            break;
        }
        case NoteListKey::kOut: {
            const size_t over = list.under(item);
            if (over == ~size_t{0}) return out.why = "It is not under another item", out;
            list.shift(item, end, static_cast<i64>(ls[over].indent) - ls[item].indent);
            deeper(-1);
            as_neighbour(over);
            break;
        }
        case NoteListKey::kUp:
        case NoteListKey::kDown: {
            const bool up = key == NoteListKey::kUp;
            const size_t other = up ? list.before(item) : list.after(item);
            if (other == ~size_t{0}) return out.why = up ? "It is the first item of its list" : "It is the last item of its list", out;
            const size_t a = up ? other : item, b = up ? item : other, a_end = list.end_of(a), b_end = list.end_of(b);
            // (The list's first number stays its first.)
            if (ls[a].ordered() && ls[b].ordered() && list.before(a) == ~size_t{0}) std::swap(ls[a].mark, ls[b].mark);
            std::vector<Line> now(ls.begin() + static_cast<std::ptrdiff_t>(b), ls.begin() + static_cast<std::ptrdiff_t>(b_end));
            now.insert(now.end(), ls.begin() + static_cast<std::ptrdiff_t>(a_end), ls.begin() + static_cast<std::ptrdiff_t>(b));
            now.insert(now.end(), ls.begin() + static_cast<std::ptrdiff_t>(a), ls.begin() + static_cast<std::ptrdiff_t>(a_end));
            std::ranges::move(now, ls.begin() + static_cast<std::ptrdiff_t>(a));
            break;
        }
        case NoteListKey::kEnter: {
            Line& l = ls[item];
            if (cursor < starts[here] + l.is.text && !str_trim(line.substr(std::min<size_t>(l.is.text, line.size()))).empty()) return out.found = false, out;  // (in its mark: a line break is meant)
            if (str_trim(line.substr(std::min<size_t>(l.is.text, line.size()))).empty()) {  // (nothing in it: out a level, or the list's end)
                if (end > item + 1) return out.found = false, out;
                if (const size_t over = list.under(item); over != ~size_t{0}) {
                    l.indent = ls[over].indent;
                    deeper(-1);
                    as_neighbour(over);
                } else {
                    l.mark.clear(), l.rest.clear(), l.indent = 0;
                    l.is.item = false, l.is.depth = 0;
                }
                from_end = 0;
                break;
            }
            Line next = l;
            const size_t cut = l.rest.size() - std::min(l.rest.size(), from_end);
            std::string moved(str_trim_left(std::string_view(l.rest).substr(cut)));
            l.rest = str_trim_right(std::string_view(l.rest).substr(0, cut));
            size_t gap = 0;
            while (gap < next.rest.size() && next.rest[gap] == ' ') ++gap;
            next.rest = std::string(std::max<size_t>(1, gap), ' ') + (l.is.box != ~0u ? "[ ] " : "") + moved;
            if (l.rest.empty() || (l.is.box != ~0u && l.rest.size() <= gap + 3)) l.rest += " ";  // (cut at its start: an empty one before it)
            next.was = ~0u;
            from_end = moved.size();
            if (next.ordered() && !list.one_number) next.mark = std::to_string(std::strtoull(next.mark.c_str(), nullptr, 10) + 1) + next.mark.back();
            ls.insert(ls.begin() + static_cast<std::ptrdiff_t>(item) + 1, std::move(next));
            break;
        }
    }
    list.number();
    // The lines as they are now, and what of them is another.
    std::string now;
    for (size_t k = 0; k < ls.size(); ++k) {
        if (k) now += nl;
        const std::string s = ls[k].text();
        if (key == NoteListKey::kEnter ? (ls[k].was == ~0u || (ls.size() == last - first + 1 && ls[k].was == here)) : ls[k].was == here) out.cursor = starts[first] + now.size() + s.size() - std::min(s.size(), from_end);
        now += s;
    }
    const std::string_view old = text.substr(starts[first], starts[last] + text_of(last).size() - starts[first]);
    size_t a = 0, z = 0;
    while (a < std::min(old.size(), now.size()) && old[a] == now[a]) ++a;
    while (z < std::min(old.size(), now.size()) - a && old[old.size() - 1 - z] == now[now.size() - 1 - z]) ++z;
    // (Never in the middle of a character.)
    while (a > 0 && a < old.size() && (static_cast<u8>(old[a]) & 0xC0) == 0x80) --a;
    while (z > 0 && (static_cast<u8>(old[old.size() - z]) & 0xC0) == 0x80) --z;
    if (old.size() != now.size() || a + z < old.size()) out.changes.push_back({starts[first] + a, starts[first] + old.size() - z, now.substr(a, now.size() - a - z)});
    return out;
}

}  // namespace blit

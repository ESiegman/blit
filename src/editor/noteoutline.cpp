// Headings with properties of their own (noteoutline.hpp).
#include "noteoutline.hpp"

#include <algorithm>
#include <optional>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;
constexpr std::string_view kOpen = "---\n", kShut = "\n---\n";
constexpr size_t kLongest = 40;  // (a longer name is a sentence with a colon in it)

struct Lines {
    explicit Lines(std::string_view t) : text(t) {
        for (size_t nl = t.find('\n'); nl != kNone; nl = t.find('\n', nl + 1)) starts.push_back(static_cast<u32>(nl + 1));
    }
    u32 count() const { return static_cast<u32>(starts.size()); }
    u32 start(size_t k) const { return k < starts.size() ? starts[k] : static_cast<u32>(text.size()); }
    // (The first without a byte order mark before it, which would hide a heading's #.)
    std::string_view line(size_t k) const {
        const std::string_view l = str_trim_right(text.substr(start(k), start(k + 1) - start(k)), "\r\n");
        return !k && l.starts_with("\xEF\xBB\xBF") ? l.substr(3) : l;
    }
    std::string_view text;
    std::vector<u32> starts{0};
};

// Where the name of a line "- name: value" starts in it; none: it is no such line.
std::optional<size_t> item(std::string_view l) {
    const size_t in = l.find_first_not_of(' ');
    if (in == kNone || in > 3 || in + 2 >= l.size() || !std::string_view("-*+").contains(l[in]) || l[in + 1] != ' ') return std::nullopt;
    const size_t at = l.find_first_not_of(' ', in + 1), colon = l.find(':');
    if (at == kNone || colon == kNone || colon <= at || (colon + 1 < l.size() && l[colon + 1] != ' ')) return std::nullopt;
    const std::string_view name = l.substr(at, colon - at);
    if (!note_outline_name_wrong(name).empty()) return std::nullopt;
    return at;
}

// Whether a heading is one by its #s, not by the line under it.
bool hashed(std::string_view l) {
    const size_t after = l.find_first_not_of('#');
    return after == kNone ? !l.empty() && l.size() <= 6 : after && after <= 6 && (l[after] == ' ' || l[after] == '\t');
}

// The line under a heading that makes it one (not an item just started, "- ").
bool underline(std::string_view l) {
    const std::string_view s = str_trim(l);
    return !s.empty() && (s[0] == '=' || s[0] == '-') && s.find_first_not_of(s[0]) == kNone && !(s == "-" && l.back() != '-');
}

// The line as front matter by itself, which reads and writes its value.
std::string alone(std::string_view line, size_t name) { return std::string(kOpen) + std::string(line.substr(name)) + std::string(kShut); }

const NoteProp* named(const NoteOutlineRow& row, std::string_view name) {
    const std::string key = str_lower(str_trim(name));
    const auto it = std::ranges::find_if(row.props, [&](const NoteProp& p) { return str_lower(p.name) == key; });
    return it == row.props.end() ? nullptr : &*it;
}

// Whether a heading's line is the note's own, not one in a list or a quote.
bool own(std::string_view l) {
    if (l.empty() || std::string_view(" \t\r>").contains(l[0])) return false;
    size_t mark = 0;
    while (mark < l.size() && l[mark] >= '0' && l[mark] <= '9') ++mark;
    const bool item = mark ? mark < l.size() && (l[mark] == '.' || l[mark] == ')') : std::string_view("-*+").contains(l[0]);
    return !item || (mark + 1 < l.size() && l[mark + 1] != ' ' && l[mark + 1] != '\t');
}

}  // namespace

std::string note_outline_name_wrong(std::string_view name) {
    if (name.size() > kLongest) return "A heading's property has a name of 40 letters at most";
    if (name.find_first_of("`*") != kNone) return "A heading's property has no ` or * in its name";
    return note_prop_name_wrong(name);
}

std::vector<NoteOutlineRow> note_outline(std::string_view text) {
    std::vector<NoteOutlineRow> out;
    const Lines l(text);
    for (NoteHeading& h : note_read(text).headings) {
        if (!own(l.line(h.line))) continue;
        NoteOutlineRow row;
        u32 at = h.line + 1;
        // (One underlined with === or --- ends with that line.)
        if (!hashed(l.line(h.line)))
            for (++at; at < l.count() && !str_trim(l.line(at - 1)).empty() && !underline(l.line(at - 1));) ++at;
        row.under = at;
        if (at < l.count() && str_trim(l.line(at)).empty()) ++at;
        u32 end = at;
        while (end < l.count() && item(l.line(end))) ++end;
        // (With more of a list or of a paragraph after it, it is no list of properties.)
        if (end == l.count() || str_trim(l.line(end)).empty() || str_trim(l.line(end)).starts_with('#'))
            for (u32 k = at; k < end; ++k) {
                const size_t name = *item(l.line(k));
                std::vector<NoteProp> one = note_read(alone(l.line(k), name)).front.props;
                if (one.size() != 1) continue;
                NoteProp& p = one[0];
                const u32 by = l.start(k) + static_cast<u32>(name);
                p.line = k, p.end = k + 1;
                if (p.to > p.from) p.from += by - static_cast<u32>(kOpen.size()), p.to += by - static_cast<u32>(kOpen.size());
                row.props.push_back(std::move(p));
            }
        row.heading = std::move(h);
        out.push_back(std::move(row));
    }
    return out;
}

i32 note_outline_find(const std::vector<NoteOutlineRow>& rows, const NoteHeading& was) {
    const auto away = [&](size_t k) { return rows[k].heading.line > was.line ? rows[k].heading.line - was.line : was.line - rows[k].heading.line; };
    i32 best = -1;
    for (size_t k = 0; k < rows.size(); ++k)
        if (rows[k].heading.text == was.text && rows[k].heading.level == was.level && (best < 0 || away(k) < away(static_cast<size_t>(best)))) best = static_cast<i32>(k);
    return best;
}

NotePropEdit note_outline_put(std::string_view text, const NoteOutlineRow& row, std::string_view name, const std::vector<std::string>& values, bool list) {
    const Lines l(text);
    if (const NoteProp* const p = named(row, name)) {
        const std::string_view line = l.line(p->line);
        const size_t at = *item(line);
        NotePropEdit e = note_prop_put(alone(line, at), name, values, list);
        const u32 by = l.start(p->line) + static_cast<u32>(at) - static_cast<u32>(kOpen.size());
        e.from += by, e.to += by;
        return e;
    }
    // A line of its own, after those it has or under the heading, as front matter would have it.
    const std::string nl = text.find("\r\n") != kNone && text.find("\r\n") < text.find('\n') ? "\r\n" : "\n";
    const std::string made = note_prop_put("---\n---\n", name, values, list).put;
    const u32 line = row.props.empty() ? row.under : row.props.back().end, at = l.start(line);
    std::string put = "- " + std::string(str_trim_right(made)) + nl;
    if (at > 0 && text[at - 1] != '\n') put.insert(0, nl);
    if (row.props.empty() && line < l.count() && !str_trim(l.line(line)).empty()) put += nl;  // (what is under the heading stays by itself)
    return {at, at, put};
}

NotePropEdit note_outline_drop(std::string_view text, const NoteOutlineRow& row, std::string_view name) {
    const NoteProp* const p = named(row, name);
    if (!p) return {};
    const Lines l(text);
    return {l.start(p->line), l.start(p->end), {}};
}

}  // namespace blit

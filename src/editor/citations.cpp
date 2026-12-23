// Citations found in Markdown, and written out (citations.hpp).
#include "citations.hpp"

#include <algorithm>
#include <cctype>
#include <set>

#include "markdown.hpp"
#include "notemd.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<u8>(c) >= 0x80; }
bool inner_char(char c) { return std::string_view(":.#$%&-+?<>~/").contains(c); }

// The key at i (just after its @): where it ends, i if there is none. A
// mark ends it unless a letter or a digit comes after ("@a." is a, "@a.b" a.b).
size_t key_end(std::string_view s, size_t i) {
    if (i >= s.size() || !word_char(s[i])) return i;
    while (i < s.size() && (word_char(s[i]) || (inner_char(s[i]) && i + 1 < s.size() && word_char(s[i + 1])))) ++i;
    return i;
}

// Whether an @ at i can start a citation: not an address's (a@b.c), nor a
// web page's (/@name), nor escaped.
bool at_starts(std::string_view s, size_t i) { return i == 0 || (!word_char(s[i - 1]) && !std::string_view("@/\\.").contains(s[i - 1])); }

std::string_view gap_trim(std::string_view s) { return str_trim(s, " \t\r\n"); }

// The key at an @, "{key}" too: its end (past a brace), and what it is.
size_t key_at(std::string_view s, size_t at, std::string* key) {
    size_t i = at + 1;
    if (i < s.size() && s[i] == '{') {
        const size_t close = s.find_first_of("}\n", i);
        if (close == kNone || s[close] == '\n' || close == i + 1) return at;
        *key = s.substr(i + 1, close - i - 1);
        return close + 1;
    }
    const size_t end = key_end(s, i);
    if (end == i) return at;
    *key = s.substr(i, end - i);
    return end;
}

struct Written {
    std::string text;
    std::vector<u32> lines{0};
    void copy(std::string_view chunk, u32* line) {  // (the source's own, which is at *line)
        for (const char c : chunk) {
            text += c;
            if (c == '\n') lines.push_back(++*line);
        }
    }
    void say(std::string_view s, u32 line) {
        for (const char c : s) {
            text += c;
            if (c == '\n') lines.push_back(line);
        }
    }
};

bool list_heading(std::string_view h) {
    std::string t = str_lower(gap_trim(h));
    while (!t.empty() && (t.back() == '#' || t.back() == ' ' || t.back() == ':')) t.pop_back();
    return t == "references" || t == "bibliography" || t == "works cited" || t == "literature";
}

}  // namespace

FrontMatter front_matter(std::string_view text) {
    FrontMatter out;
    if (!text.starts_with("---\n") && !text.starts_with("---\r\n")) return out;
    const auto value = [](std::string_view v) {
        v = gap_trim(v);
        if (v.size() >= 2 && (v[0] == '"' || v[0] == '\'') && v.back() == v[0]) return std::string(v.substr(1, v.size() - 2));
        if (const size_t note = v.find(" #"); note != kNone) v = gap_trim(v.substr(0, note));
        return std::string(v);
    };
    std::string key;
    FrontMatter read;
    for (size_t at = text.find('\n') + 1; at < text.size();) {
        const size_t nl = text.find('\n', at);
        const std::string_view raw = text.substr(at, nl == kNone ? kNone : nl - at), l = gap_trim(raw);
        at = nl == kNone ? text.size() : nl + 1;
        if (l == "---" || l == "...") return read;
        if (l.empty() || l[0] == '#') continue;
        if (l.starts_with("- ")) {
            if (!key.empty()) read[key].push_back(value(l.substr(2)));
            continue;
        }
        const size_t colon = l.find(':');
        if (raw[0] == ' ' || raw[0] == '\t' || colon == kNone) continue;  // (what is under a key is not looked into)
        key = str_lower(gap_trim(l.substr(0, colon)));
        std::string_view v = gap_trim(l.substr(colon + 1));
        std::vector<std::string>& to = read[key];
        if (v.starts_with('[') && v.ends_with(']')) {
            v = v.substr(1, v.size() - 2);
            while (!v.empty()) {
                const size_t comma = v.find(',');
                if (std::string one = value(v.substr(0, comma)); !one.empty()) to.push_back(std::move(one));
                v = comma == kNone ? std::string_view() : v.substr(comma + 1);
            }
        } else if (!v.empty()) {
            to.push_back(value(v));
        }
    }
    return out;  // (not closed: no front matter)
}

std::vector<Citation> citations_find(std::string_view text) {
    std::vector<Citation> out;
    if (text.find('@') == kNone) return out;
    // What is not text: code, comments, math, links and the front matter.
    const Note note = note_read(text);
    std::vector<std::pair<u32, u32>> not_text = note.verbatim;
    for (const NoteMath& m : note.math) not_text.emplace_back(m.from, m.to);
    for (const NoteLink& l : note.links) not_text.emplace_back(l.from, l.to);
    std::vector<std::pair<u32, u32>> lines;  // (in lines, for those said so)
    for (const NoteCell& c : note.cells) lines.emplace_back(c.line, c.end);
    if (note.front.lines) lines.emplace_back(0, note.front.lines);
    if (!lines.empty()) {
        std::ranges::sort(lines);
        u32 line = 0;
        size_t k = 0;
        for (size_t at = 0; at < text.size() && k < lines.size(); ++line) {
            const size_t nl = text.find('\n', at), next = nl == kNone ? text.size() : nl + 1;
            while (k < lines.size() && line >= lines[k].second) ++k;
            if (k < lines.size() && line >= lines[k].first) not_text.emplace_back(static_cast<u32>(at), static_cast<u32>(next));
            at = next;
        }
    }
    std::ranges::sort(not_text);
    size_t next = 0;
    // The end of what is not text at i, i if it is text (i only goes up).
    const auto past = [&](size_t i) {
        size_t end = i;
        while (next < not_text.size() && not_text[next].first <= i) end = std::max<size_t>(end, not_text[next++].second);
        return end;
    };
    const auto clear = [&](size_t from, size_t to) { return next >= not_text.size() || not_text[next].first >= to || from >= to; };
    for (size_t i = 0; i < text.size();) {
        if (const size_t end = past(i); end > i) {
            i = end;
            continue;
        }
        const char c = text[i];
        if (c == '\\') {
            i += 2;
            continue;
        }
        if (c == '[') {
            // [see @a, p. 3; @b]: every part has its one key.
            size_t close = i + 1;
            for (int depth = 0; close < text.size() && close - i < 2000; ++close) {
                if (text[close] == '\\') {
                    ++close;
                    continue;
                }
                if (text[close] == '[') ++depth;
                if (text[close] == ']' && depth-- == 0) break;
                if (text[close] == '\n' && close + 1 < text.size() && gap_trim(text.substr(close + 1, text.find('\n', close + 1) - close - 1)).empty()) close = text.size();
            }
            const bool closed = close < text.size() && text[close] == ']';
            const char after = closed && close + 1 < text.size() ? text[close + 1] : ' ';
            if (closed && after != '(' && clear(i, close)) {
                Citation cite;
                cite.from = static_cast<u32>(i), cite.to = static_cast<u32>(close + 1);
                bool all = true;
                for (size_t from = i + 1; all && from <= close;) {
                    size_t to = from;
                    while (to < close && text[to] != ';') ++to;
                    const std::string_view part = text.substr(from, to - from);
                    size_t at = part.find('@');
                    while (at != kNone && !at_starts(part, at)) at = part.find('@', at + 1);
                    CiteItem item;
                    const size_t end = at == kNone ? 0 : key_at(part, at, &item.key);
                    if (at == kNone || end == at) {
                        all = false;
                        break;
                    }
                    std::string_view before = part.substr(0, at), rest = part.substr(end);
                    if (before.ends_with('-') && (before.size() == 1 || before[before.size() - 2] == ' ')) item.no_names = true, before.remove_suffix(1);
                    rest = gap_trim(rest);
                    if (rest.starts_with(',')) rest = gap_trim(rest.substr(1));
                    item.prefix = gap_trim(before), item.suffix = rest;
                    std::ranges::replace(item.prefix, '\n', ' '), std::ranges::replace(item.suffix, '\n', ' ');
                    item.from = static_cast<u32>(from + at), item.to = static_cast<u32>(from + end);
                    cite.items.push_back(std::move(item));
                    from = to + 1;
                }
                if (all && !cite.items.empty()) {
                    out.push_back(std::move(cite));
                    i = close + 1;
                    continue;
                }
            }
        } else if (c == '@' && at_starts(text, i)) {
            CiteItem item;
            const size_t end = key_at(text, i, &item.key);
            if (end > i) {
                Citation cite;
                cite.in_text = true;
                item.from = static_cast<u32>(i), item.to = static_cast<u32>(end);
                cite.from = item.from;
                size_t to = end;
                // (@a [p. 3]: where in it, in brackets after it)
                if (text.substr(end).starts_with(" [")) {
                    const size_t close = text.find_first_of("[]@\n", end + 2);
                    const bool link = close != kNone && close + 1 < text.size() && std::string_view("([").contains(text[close + 1]);
                    if (close != kNone && text[close] == ']' && close > end + 2 && !link && clear(end, close) && text[end + 2] != '^' && text[end + 2] != ' ')
                        item.suffix = text.substr(end + 2, close - end - 2), to = close + 1;
                }
                cite.to = static_cast<u32>(to);
                cite.items.push_back(std::move(item));
                out.push_back(std::move(cite));
                i = to;
                continue;
            }
        }
        ++i;
    }
    return out;
}

void CiteBook::add(const std::string& path, BibFile&& file) {
    const u32 n = static_cast<u32>(files.size());
    files.push_back(path);
    const std::string name = path.substr(path.find_last_of('/') + 1);
    for (const BibFile::Mistake& m : file.mistakes) wrong.push_back(name + ":" + std::to_string(m.line + 1) + ": " + m.what);
    for (BibEntry& e : file.entries) {
        if (!by_key.emplace(e.key, static_cast<u32>(entries.size())).second) continue;
        e.file = n;
        entries.push_back(std::move(e));
    }
}

const BibEntry* CiteBook::find(std::string_view key) const {
    const auto it = by_key.find(key);
    return it == by_key.end() ? nullptr : &entries[it->second];
}

std::string cite_id(std::string_view key) {
    std::string out = "ref-";
    for (const char c : key) out += word_char(c) || c == '-' || c == '.' || c == ':' ? c : '-';
    return out;
}

bool citations_write(std::string_view text, const CiteBook& book, BibStyle style, CitedText* out) {
    *out = {};
    std::vector<Citation> all = citations_find(text);
    if (book.files.empty()) return false;
    // (@name in a sentence that no file has is a name, not a citation.)
    std::erase_if(all, [&](const Citation& c) { return c.in_text && !book.find(c.items[0].key); });
    if (all.empty()) return false;

    struct Cited {
        const BibEntry* e = nullptr;
        u32 number = 0;
        char letter = 0;
    };
    std::vector<Cited> cited;
    std::map<std::string, size_t, std::less<>> at;
    for (const Citation& c : all)
        for (const CiteItem& i : c.items) {
            const BibEntry* e = book.find(i.key);
            if (!e) {
                if (std::ranges::find(out->unknown, i.key) == out->unknown.end()) out->unknown.push_back(i.key);
            } else if (at.emplace(i.key, cited.size()).second) {
                cited.push_back({e, static_cast<u32>(cited.size() + 1), 0});
            }
        }
    if (style == BibStyle::kAuthorYear) {  // the list by names, year and title; a letter where names and year are another's too
        const auto names = [](const BibEntry& e) {
            std::string s;
            for (const BibName& n : e.authors.empty() ? e.editors : e.authors) s += str_lower(n.leading() + " " + n.first) + "\x01";
            return s.empty() ? str_lower(bib_short_names(e)) : s;
        };
        std::ranges::stable_sort(cited, {}, [&](const Cited& c) { return names(*c.e) + "\x02" + c.e->year() + "\x02" + str_lower(c.e->field("title")); });
        std::map<std::string, std::vector<size_t>> same;
        for (size_t k = 0; k < cited.size(); ++k) same[bib_short_names(*cited[k].e) + "\x01" + cited[k].e->year()].push_back(k);
        for (const auto& [k, those] : same)
            for (size_t n = 0; those.size() > 1 && n < those.size() && n < 26; ++n) cited[those[n]].letter = static_cast<char>('a' + n);
        for (size_t k = 0; k < cited.size(); ++k) at[cited[k].e->key] = k;
    }

    const auto written = [&](const Citation& c) {
        const auto link = [](std::string_view said, const BibEntry& e) { return "[" + std::string(said) + "](#" + cite_id(e.key) + ")"; };
        const auto unknown = [](const CiteItem& i) { return "**" + md_escape("[" + i.key + "?]") + "**"; };
        const auto year_of = [&](const Cited& x) { return md_escape(x.e->year().empty() ? "n.d." : x.e->year()) + (x.letter ? std::string(1, x.letter) : ""); };
        std::string s;
        if (c.in_text) {
            const CiteItem& i = c.items[0];
            const Cited& x = cited[at.find(i.key)->second];
            const std::string where = i.suffix.empty() ? "" : ", " + i.suffix, names = md_escape(bib_short_names(*x.e));
            if (style == BibStyle::kNumbers) return names + " " + (where.empty() ? link("\\[" + std::to_string(x.number) + "\\]", *x.e) : "\\[" + link(std::to_string(x.number), *x.e) + where + "\\]");
            return where.empty() ? link(names + " (" + year_of(x) + ")", *x.e) : link(names, *x.e) + " (" + year_of(x) + where + ")";
        }
        for (const CiteItem& i : c.items) {
            if (!s.empty()) s += style == BibStyle::kNumbers ? ", " : "; ";
            if (!i.prefix.empty()) s += i.prefix + " ";
            const auto it = at.find(i.key);
            const std::string where = i.suffix.empty() ? "" : ", " + i.suffix;
            if (it == at.end()) {
                s += unknown(i) + where;
                continue;
            }
            const Cited& x = cited[it->second];
            if (style == BibStyle::kNumbers) s += where.empty() ? link("\\[" + std::to_string(x.number) + "\\]", *x.e) : "\\[" + link(std::to_string(x.number), *x.e) + where + "\\]";
            else s += link(i.no_names ? year_of(x) : md_escape(bib_short_names(*x.e)) + ", " + year_of(x), *x.e) + where;
        }
        return style == BibStyle::kNumbers ? s : "(" + s + ")";
    };

    // Where the list goes: under a heading of the text's own for it, with nothing under it.
    const Note note = note_read(text);
    std::vector<size_t> starts{0};
    for (size_t nl = text.find('\n'); nl != kNone; nl = text.find('\n', nl + 1)) starts.push_back(nl + 1);
    const auto line_text = [&](size_t l) { return l < starts.size() ? text.substr(starts[l], (l + 1 < starts.size() ? starts[l + 1] : text.size()) - starts[l]) : std::string_view(); };
    size_t list_at = kNone;
    u32 tops = 0;
    for (size_t h = 0; h < note.headings.size(); ++h) {
        tops += note.headings[h].level == 1;
        if (!list_heading(note.headings[h].text)) continue;
        size_t l = note.headings[h].line + 1;
        if (!str_trim_left(line_text(l - 1), " >").starts_with('#')) ++l;  // (underlined)
        const size_t first = l;
        while (l < starts.size() && gap_trim(line_text(l)).empty()) ++l;
        const size_t next = h + 1 < note.headings.size() ? note.headings[h + 1].line : starts.size();
        if (l >= next) list_at = first < starts.size() ? starts[first] : text.size();
    }
    Written w;
    const auto list = [&](u32 line) {
        const bool own = list_at == kNone;
        if (!w.text.empty() && !w.text.ends_with('\n')) w.say("\n", line);
        w.say("\n", line);
        if (own) w.say(tops > 1 ? "# References\n\n" : "## References\n\n", line);
        for (const Cited& c : cited)
            w.say("<a id=\"" + cite_id(c.e->key) + "\"></a>" + (style == BibStyle::kNumbers ? "\\[" + std::to_string(c.number) + "\\] " : "") + bib_reference(*c.e, style, c.letter) + "\n\n", line);
    };
    if (cited.empty()) list_at = kNone;
    u32 line = 0;
    size_t from = 0;
    bool listed = cited.empty();
    const auto copy_to = [&](size_t to) {
        if (!listed && list_at != kNone && list_at >= from && list_at <= to) {
            w.copy(text.substr(from, list_at - from), &line);
            list(line);
            listed = true;
            from = list_at;
        }
        w.copy(text.substr(from, to - from), &line);
        from = to;
    };
    for (const Citation& c : all) {
        copy_to(c.from);
        w.say(written(c), line);
        line += static_cast<u32>(std::ranges::count(text.substr(c.from, c.to - c.from), '\n'));  // (over two lines: the rest is the second's)
        from = c.to;
    }
    copy_to(text.size());
    if (!listed) list(line);
    out->text = std::move(w.text), out->lines = std::move(w.lines);
    out->cited = static_cast<u32>(cited.size());
    return true;
}

bool cite_typing(std::string_view line, size_t at, size_t* from, size_t* tail) {
    at = std::min(at, line.size());
    size_t i = at;
    while (i > 0 && (word_char(line[i - 1]) || inner_char(line[i - 1]))) --i;
    if (i > 0 && line[i - 1] == '{') --i;
    if (i == 0 || line[i - 1] != '@' || !at_starts(line, i - 1)) return false;
    if (i < at && line[i] == '{') ++i;
    size_t end = at;
    while (end < line.size() && word_char(line[end])) ++end;
    *from = i, *tail = end - at;
    return true;
}

std::vector<u32> cite_complete(const CiteBook& book, std::string_view typed, size_t most) {
    const std::string want = str_lower(typed);
    std::vector<u32> out, inside, about;
    for (u32 k = 0; k < book.entries.size(); ++k) {
        const std::string key = str_lower(book.entries[k].key);
        if (key.starts_with(want)) out.push_back(k);
        else if (key.find(want) != kNone) inside.push_back(k);
        else if (str_lower(bib_line(book.entries[k])).find(want) != kNone) about.push_back(k);
    }
    const auto by_key = [&](u32 a, u32 b) { return book.entries[a].key < book.entries[b].key; };
    std::ranges::sort(out, by_key), std::ranges::sort(inside, by_key), std::ranges::sort(about, by_key);
    out.insert(out.end(), inside.begin(), inside.end());
    out.insert(out.end(), about.begin(), about.end());
    if (out.size() > most) out.resize(most);
    return out;
}

}  // namespace blit

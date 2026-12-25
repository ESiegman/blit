// The properties of notes (noteprops.hpp).
#include "noteprops.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <optional>

#include "notetemplate.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;
using Type = NotePropType;

struct Word {
    const char* word;
    Type::Kind kind;
    bool many;
};
// (The first of a kind is the one written.)
constexpr Word kWords[] = {
    {"text", Type::kText, false},     {"list", Type::kText, true},      {"texts", Type::kText, true},   {"number", Type::kNumber, false}, {"numbers", Type::kNumber, true},
    {"date", Type::kDate, false},     {"dates", Type::kDate, true},     {"yes/no", Type::kYesNo, false}, {"yes or no", Type::kYesNo, false}, {"checkbox", Type::kYesNo, false},
    {"choice", Type::kChoice, false}, {"choices", Type::kChoice, true}, {"link", Type::kLink, false},   {"links", Type::kLink, true},
};

std::string quoted(std::string_view s) { return "\xE2\x80\x9C" + std::string(s) + "\xE2\x80\x9D"; }

bool digits(std::string_view s) { return !s.empty() && std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; }); }
int number(std::string_view s) {
    int v = 0;
    std::from_chars(s.data(), s.data() + s.size(), v);
    return v;
}

std::optional<double> number_of(std::string_view s) {
    if (s.starts_with('+')) s.remove_prefix(1);
    double v = 0;
    const auto [end, err] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (s.empty() || err != std::errc() || end != s.data() + s.size() || !std::isfinite(v)) return std::nullopt;
    return v;
}

// A date, or one with a time of day ("2026-01-20T14:00", "2026-01-20 14:00").
std::optional<double> date_of(std::string_view s) {
    if (s.size() < 10 || !note_date(s.substr(0, 10))) return std::nullopt;
    const double day = note_days_between("1970-01-01", s.substr(0, 10));
    const std::string_view time = s.substr(10);
    if (time.empty()) return day;
    if (time.size() < 6 || (time[0] != 'T' && time[0] != ' ') || !digits(time.substr(1, 2)) || time[3] != ':' || !digits(time.substr(4, 2))) return std::nullopt;
    const int h = number(time.substr(1, 2)), m = number(time.substr(4, 2));
    if (h > 23 || m > 59) return std::nullopt;
    if (time.size() > 6 && (time.size() != 9 || time[6] != ':' || !digits(time.substr(7, 2)))) return std::nullopt;
    return day + (h * 60 + m) / 1440.0;
}

std::optional<bool> yes_no(std::string_view s) {
    const std::string low = str_lower(s);
    for (const char* w : {"yes", "true", "on"})
        if (low == w) return true;
    for (const char* w : {"no", "false", "off"})
        if (low == w) return false;
    return std::nullopt;
}

// [[Groups]], [[Groups#Order|the order]]: the note it names.
std::optional<std::string> link_of(std::string_view s) {
    if (s.size() < 5 || !s.starts_with("[[") || !s.ends_with("]]")) return std::nullopt;
    s = s.substr(2, s.size() - 4);
    if (s.find("]]") != kNone || s.find("[[") != kNone) return std::nullopt;
    s = str_trim(s.substr(0, s.find('|')));
    if (s.empty()) return std::nullopt;
    return std::string(s);
}

// "a, b": what is between the commas, a choice's or a list's.
std::vector<std::string> parts(std::string_view s) {
    std::vector<std::string> out;
    for (const std::string_view p : str_split(s, ','))
        if (const std::string_view one = str_trim(p); !one.empty() && std::ranges::find(out, one) == out.end()) out.emplace_back(one);
    return out;
}

// One line of Properties.md: its name, and where the type starts.
bool item(std::string_view line, std::string_view* name, std::string_view* type) {
    std::string_view s = str_trim(line);
    if (!s.starts_with("- ") && !s.starts_with("* ") && !s.starts_with("+ ")) return false;
    s = str_trim(s.substr(2));
    const size_t colon = s.find(':');
    if (colon == kNone || colon == 0) return false;
    *name = str_trim(str_trim(s.substr(0, colon)), "`*");
    *type = str_trim(s.substr(colon + 1));
    return !name->empty();
}

bool type_of(std::string_view s, Type* out, std::string* why) {
    const size_t open = s.find('(');
    const std::string word = str_lower(str_trim(s.substr(0, open)));
    const auto it = std::ranges::find_if(kWords, [&](const Word& w) { return word == w.word; });
    if (it == std::end(kWords)) return *why = (word.empty() ? std::string("it says no type") : quoted(word) + " is no type") + ": one of text, list, number, date, yes/no, choice (a, b, c), link, links", false;
    out->kind = it->kind, out->many = it->many;
    if (it->kind != Type::kChoice) return true;
    out->choices = open == kNone ? std::vector<std::string>() : parts(s.substr(open + 1, std::min(s.rfind(')'), s.size()) - std::min(open + 1, std::min(s.rfind(')'), s.size()))));
    if (out->choices.empty()) return *why = "a choice needs what there is to choose from: choice (to read, reading, done)", false;
    return true;
}

// A value as front matter has it: in quotes where it would mean something else without.
std::string written(std::string_view v, bool in_list) {
    if (link_of(v) && !(in_list && v.find(',') != kNone)) return std::string(v);
    const bool plain = !v.empty() && str_trim(v) == v && !std::strchr("[]{}\"'#&*!|>%@`,?", v[0]) && !v.starts_with("- ") && v != "-" && v.find(" #") == kNone && v.find(": ") == kNone && !v.ends_with(':') &&
                       !(in_list && v.find_first_of(",[]") != kNone);
    if (plain) return std::string(v);
    std::string out = "\"";
    for (const char c : v) {
        if (c == '"' || c == '\\') out += '\\';
        out += c == '\n' || c == '\r' ? ' ' : c;
    }
    return out + "\"";
}

const NoteProp* prop_of(const Note& n, std::string_view name) {
    const std::string key = str_lower(str_trim(name));
    for (const NoteProp& p : n.front.props)
        if (str_lower(p.name) == key) return &p;
    return nullptr;
}

struct Lines {
    explicit Lines(std::string_view t) : text(t) {
        for (size_t nl = t.find('\n'); nl != kNone; nl = t.find('\n', nl + 1)) starts.push_back(static_cast<u32>(nl + 1));
    }
    u32 start(size_t line) const { return line < starts.size() ? starts[line] : static_cast<u32>(text.size()); }
    std::string_view line(size_t k) const {
        const std::string_view s = text.substr(start(k), start(k + 1) - start(k));
        return str_trim_right(s, "\r\n");
    }
    std::string_view text;
    std::vector<u32> starts{0};
};

}  // namespace

// ---------------------------------------------------------------- types

NotePropTypes note_prop_types(std::string_view text, std::vector<NotePropMistake>* mistakes) {
    NotePropTypes out;
    const Lines l(text);
    for (u32 k = 0; k < l.starts.size(); ++k) {
        std::string_view name, type;
        if (!item(l.line(k), &name, &type)) continue;
        Type t;
        std::string why;
        if (type_of(type, &t, &why)) {
            if (!out.emplace(str_lower(name), std::move(t)).second) why = std::string(name) + " has a type above";
        }
        if (!why.empty() && mistakes) mistakes->push_back({k, std::move(why)});
    }
    return out;
}

std::string note_prop_type_text(const NotePropType& t) {
    std::string out = "text";
    for (const Word& w : kWords)
        if (w.kind == t.kind && w.many == t.many) {
            out = w.word;
            break;
        }
    if (t.kind == Type::kYesNo) out = "yes/no";
    if (t.kind != Type::kChoice) return out;
    out += " (";
    for (size_t k = 0; k < t.choices.size(); ++k) out += (k ? ", " : "") + t.choices[k];
    return out + ")";
}

std::string note_prop_types_put(std::string_view text, std::string_view name, const NotePropType& t) {
    const std::string line = "- " + std::string(name) + ": " + note_prop_type_text(t), key = str_lower(name);
    if (str_trim(text).empty())
        return "# Properties\n\nWhat the properties of the notes in this folder are: text, list, number, date, yes/no,\nchoice (one, another), link or links.\n\n" + line + "\n";
    const Lines l(text);
    std::string out(text);
    size_t last = kNone;
    for (size_t k = 0; k < l.starts.size(); ++k) {
        std::string_view was, type;
        if (!item(l.line(k), &was, &type)) continue;
        last = k;
        if (str_lower(was) != key) continue;
        const size_t at = static_cast<size_t>(was.data() - text.data()), end = l.start(k) + l.line(k).size();
        return out.replace(at, end - at, std::string(was) + ": " + note_prop_type_text(t));
    }
    const std::string_view nl = text.find("\r\n") != kNone ? "\r\n" : "\n";
    const size_t at = last == kNone ? text.size() : l.start(last + 1);
    std::string put = line + std::string(nl);
    if (at > 0 && out[at - 1] != '\n') put.insert(0, nl);
    if (last == kNone) put.insert(0, nl);
    return out.insert(at, put);
}

// ---------------------------------------------------------------- values

NoteValue note_value(std::string_view s, NotePropType::Kind as) {
    s = str_trim(s);
    NoteValue v;
    v.text = s;
    const auto is = [&](Type::Kind k) { return as == k || as == Type::kAny; };
    if (is(Type::kNumber))
        if (const auto n = number_of(s)) return v.kind = Type::kNumber, v.num = *n, v;
    if (is(Type::kDate))
        if (const auto d = date_of(s)) return v.kind = Type::kDate, v.num = *d, v;
    if (is(Type::kYesNo))
        if (const auto b = yes_no(s)) return v.kind = Type::kYesNo, v.num = *b ? 1 : 0, v;
    if (is(Type::kLink))
        if (auto l = link_of(s)) return v.kind = Type::kLink, v.text = std::move(*l), v;
    return v;
}

std::string note_prop_wrong(const NoteProp& p, const NotePropType& t) {
    if (p.nested) return t.kind == Type::kAny ? std::string() : "It is no value nor a list of them";
    if (t.kind == Type::kAny) return {};
    if (!t.many && p.values.size() > 1) return "It has one value, not " + std::to_string(p.values.size()) + " (" + note_prop_type_text(t) + ")";
    for (const std::string& v : p.values) {
        if (t.kind == Type::kText) continue;
        if (t.kind == Type::kChoice) {
            if (std::ranges::any_of(t.choices, [&](const std::string& c) { return str_lower(c) == str_lower(v); })) continue;
            std::string of;
            for (size_t k = 0; k < t.choices.size(); ++k) of += (k == 0 ? "" : k + 1 == t.choices.size() ? " or " : ", ") + t.choices[k];
            return quoted(v) + " is not one to choose: " + of;
        }
        if (note_value(v, t.kind).kind == t.kind) continue;
        return quoted(v) + (t.kind == Type::kNumber ? " is no number" : t.kind == Type::kDate ? " is no date (2026-01-20)" : t.kind == Type::kYesNo ? " is neither yes nor no" : " is no link to a note ([[Its name]])");
    }
    return {};
}

std::string note_months_after(std::string_view day, int months) {
    if (!note_date(day)) return {};
    const int all = number(day.substr(0, 4)) * 12 + number(day.substr(5, 2)) - 1 + months, y = all / 12, m = all % 12 + 1;
    if (all < 0 || y > 9999) return {};
    const auto two = [](int n) { return std::string(n < 10 ? "0" : "") + std::to_string(n); };
    const std::string year = std::to_string(y), head = std::string(4 - std::min<size_t>(year.size(), 4), '0') + year + "-" + two(m) + "-";
    for (int d = number(day.substr(8, 2)); d > 0; --d)
        if (std::string out = head + two(d); note_date(out)) return out;
    return {};
}

std::string note_day_said(std::string_view typed, std::string_view today) {
    const std::string s = str_lower(str_trim(typed));
    if (note_date(s)) return s;
    for (const auto& [word, days] : {std::pair("today", 0), std::pair("tomorrow", 1), std::pair("yesterday", -1)})
        if (s.size() >= 3 && std::string_view(word).starts_with(s)) return note_day_plus(today, days);
    if (s.size() < 2) return {};
    if (s[0] == '+' || s[0] == '-') {  // (+3, +3d, -2w, +1m, +1y)
        const size_t n = std::min(s.find_first_not_of("0123456789", 1), s.size());
        if (n == 1 || n > 6) return {};
        const int many = number(std::string_view(s).substr(1, n - 1)) * (s[0] == '-' ? -1 : 1);
        const std::string_view unit = str_trim(std::string_view(s).substr(n));
        const auto of = [&](std::string_view name) { return !unit.empty() && (name.starts_with(unit) || unit == std::string(name) + "s"); };
        if (unit.empty() || of("day")) return note_day_plus(today, many);
        if (of("week")) return note_day_plus(today, many * 7);
        if (of("month")) return note_months_after(today, many);
        if (of("year")) return note_months_after(today, many * 12);
        return {};
    }
    if (s.size() >= 3)
        for (int k = 1; k <= 7; ++k)
            if (std::string day = note_day_plus(today, k); str_lower(note_weekday(day)).starts_with(s)) return day;
    // (jan 20, 20 jan, jan 20 2027)
    static constexpr std::string_view kMonths[] = {"january", "february", "march", "april", "may", "june", "july", "august", "september", "october", "november", "december"};
    int month = 0, day = 0, year = 0;
    for (std::string_view w : str_split(s, ' ')) {
        w = str_trim(w, ",");
        if (w.empty()) continue;
        if (digits(w)) {
            if (w.size() == 4 && !year) year = number(w);
            else if (w.size() <= 2 && !day) day = number(w);
            else return {};
        } else {
            const auto it = w.size() < 3 || month ? std::end(kMonths) : std::ranges::find_if(kMonths, [&](std::string_view m) { return m.starts_with(w); });
            if (it == std::end(kMonths)) return {};
            month = static_cast<int>(it - std::begin(kMonths)) + 1;
        }
    }
    if (!month || !day || today.size() < 10) return {};
    const auto two = [](int n) { return std::string(n < 10 ? "0" : "") + std::to_string(n); };
    std::string out = (year ? std::to_string(year) : std::string(today.substr(0, 4))) + "-" + two(month) + "-" + two(day);
    return note_date(out) ? out : std::string();
}

bool note_prop_typed(std::string_view typed, const NotePropType& t, std::string_view today, std::string* out, std::string* why) {
    const std::string_view s = str_trim(typed);
    *out = s;
    if (s.empty()) return true;
    switch (t.kind) {
        case Type::kAny:
        case Type::kText: return true;
        case Type::kNumber:
            if (note_value(s, t.kind).kind == t.kind) return true;
            return *why = quoted(s) + " is no number", false;
        case Type::kDate:
            if (note_value(s, t.kind).kind == t.kind) return true;
            if (*out = note_day_said(s, today); !out->empty()) return true;
            return *why = quoted(s) + " is no date: 2026-01-20, today, fri, +3d or jan 20", false;
        case Type::kYesNo:
            if (const auto b = yes_no(s)) return *out = *b ? "yes" : "no", true;
            if (str_lower(s) == "y" || str_lower(s) == "n") return *out = str_lower(s) == "y" ? "yes" : "no", true;
            return *why = quoted(s) + " is neither yes nor no", false;
        case Type::kChoice: {
            const std::string low = str_lower(s);
            const std::string* found = nullptr;
            for (const std::string& c : t.choices) {
                if (str_lower(c) == low) return *out = c, true;
                if (str_lower(c).starts_with(low)) {
                    if (found) return *why = quoted(s) + " is the start of more than one: " + *found + ", " + c, false;
                    found = &c;
                }
            }
            if (found) return *out = *found, true;
            NoteProp p;
            p.values = {std::string(s)};
            return *why = note_prop_wrong(p, {t.kind, true, t.choices}), false;
        }
        case Type::kLink:
            if (!link_of(s)) *out = "[[" + std::string(str_trim(s, "[] \t")) + "]]";
            if (link_of(*out)) return true;
            return *why = quoted(s) + " names no note", false;
    }
    return true;
}

// ---------------------------------------------------------------- written

std::string note_prop_name_wrong(std::string_view name) {
    const std::string_view s = str_trim(name);
    if (s.empty()) return "A property needs a name";
    if (s.size() > 80) return "That is too long for a property's name";
    if (s.find_first_of(":\n\r[]{}\"") != kNone || std::strchr("#-'&*!|>%@`,?", s[0]) || s.back() == '\'') return "A property's name is a word or a few, without : [ ] { } or quotes";
    return {};
}

NotePropEdit note_prop_put(std::string_view text, std::string_view name, const std::vector<std::string>& values, bool list) {
    const Note n = note_read(text);
    const std::string nl = text.find("\r\n") != kNone && text.find("\r\n") < text.find('\n') ? "\r\n" : "\n";
    const Lines l(text);
    const NoteProp* const p = prop_of(n, name);
    const bool several = values.size() > 1 || (list && !values.empty());
    // (A tag, an alias: "tags: a" is one of them as it stands, but a list is what there will be more in.)
    const auto flow = [&] {
        std::string out;
        if (!several) return values.empty() ? out : written(values[0], false);
        for (size_t k = 0; k < values.size(); ++k) out += (k ? ", " : "") + written(values[k], true);
        return "[" + out + "]";
    };
    if (!p) {
        const std::string said = flow(), line = std::string(str_trim(name)) + ":" + (said.empty() ? "" : " " + said) + nl;
        if (n.front.lines) {
            const u32 at = l.start(n.front.lines - 1);
            return {at, at, line};
        }
        const u32 at = text.starts_with("\xEF\xBB\xBF") ? 3 : 0;
        return {at, at, "---" + nl + line + "---" + nl + (at < text.size() && !str_trim(l.line(0)).empty() ? nl : "")};
    }
    const std::string_view head = l.line(p->line);
    const u32 colon = l.start(p->line) + static_cast<u32>(head.find(':')) + 1;
    const u32 end = l.start(p->line) + static_cast<u32>(head.size());
    // Lines "- a" under it stay such lines.
    if (p->list && p->end > p->line + 1 && !p->nested && !values.empty()) {
        std::string_view first;
        for (u32 k = p->line + 1; k < p->end && first.empty(); ++k)
            if (str_trim(l.line(k)).starts_with('-')) first = l.line(k);
        const std::string in(first.substr(0, first.find('-')));
        std::string put;
        for (const std::string& v : values) put += in + "- " + written(v, false) + nl;
        const u32 a = l.start(p->line + 1), b = l.start(p->end);
        return {a, b, put};
    }
    if (p->end > p->line + 1) {
        const std::string said = flow();
        return {colon, l.start(p->end), (said.empty() ? "" : " " + said) + nl};
    }
    // (What is after the value, a comment, stays.)
    std::string said = flow();
    const bool had = p->to > p->from;
    if (had && !said.empty()) return {p->from, p->to, said};
    return {colon, had ? p->to : colon + static_cast<u32>(text.substr(colon, end - colon).find_first_not_of(" \t") == kNone ? end - colon : 0), said.empty() ? "" : " " + said};
}

NotePropEdit note_prop_drop(std::string_view text, std::string_view name) {
    const Note n = note_read(text);
    const NoteProp* const p = prop_of(n, name);
    if (!p) return {};
    const Lines l(text);
    if (n.front.props.size() > 1) return {l.start(p->line), l.start(p->end), {}};
    // (The last one: the front matter with it, unless it has something else to say.)
    for (u32 k = 1; k + 1 < n.front.lines; ++k)
        if ((k < p->line || k >= p->end) && !str_trim(l.line(k)).empty()) return {l.start(p->line), l.start(p->end), {}};
    u32 end = n.front.lines;
    if (end < l.starts.size() && str_trim(l.line(end)).empty()) ++end;
    return {l.start(0) + (text.starts_with("\xEF\xBB\xBF") ? 3u : 0u), l.start(end), {}};
}

}  // namespace blit

// Text made into other text (texttransform.hpp): names by their words, then
// the transforms, a row of the table each.
#include "texttransform.hpp"

#include <algorithm>
#include <array>
#include <set>

#include "base64.hpp"
#include "casemap.hpp"
#include "keymap.hpp"
#include "shell.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

struct Char {
    u32 cp;
    size_t at, len;
};

// The characters of a text (a stray byte is one, kept as it is by its place).
std::vector<Char> chars_of(std::string_view s) {
    std::vector<Char> out;
    out.reserve(s.size());
    for (size_t at = 0; at < s.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + at, s.size() - at);
        out.push_back({d.cp, at, d.len});
        at += d.len;
    }
    return out;
}

bool is_digit(u32 c) { return c >= '0' && c <= '9'; }
bool is_upper(u32 c) { return case_lower(c) != c; }
bool is_lower(u32 c) { return case_upper(c) != c; }
// (Past ASCII all is a letter, as names have it.)
bool is_word(u32 c) { return is_digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 0x80; }

// A character's bytes with its case changed; one with none, or a stray byte, as it is.
void put_cased(std::string* out, std::string_view s, const Char& c, bool upper) {
    const u32 to = upper ? case_upper(c.cp) : case_lower(c.cp);
    if (to == c.cp) out->append(s.substr(c.at, c.len));
    else append_utf8(out, to);
}

std::string all_cased(std::string_view s, bool upper) {
    std::string out;
    for (const Char& c : chars_of(s)) put_cased(&out, s, c, upper);
    return out;
}

// The first character a capital, the rest as they are.
std::string capital(std::string_view word) {
    if (word.empty()) return {};
    const Decoded d = decode_utf8(reinterpret_cast<const u8*>(word.data()), word.size());
    std::string out;
    put_cased(&out, word, {d.cp, 0, d.len}, true);
    out += word.substr(d.len);
    return out;
}

// What of a name is its words, less what is at its ends.
void name_core(std::string_view name, size_t* from, size_t* to) {
    *from = 0, *to = name.size();
    while (*from < *to && !is_word(static_cast<u8>(name[*from]))) ++*from;
    while (*to > *from && !is_word(static_cast<u8>(name[*to - 1]))) --*to;
}

}  // namespace

// ---------------------------------------------------------------- names

std::vector<std::string> name_words(std::string_view name) {
    const std::vector<Char> c = chars_of(name);
    std::vector<std::string> out;
    std::string word;
    auto end = [&] {
        if (!word.empty()) out.push_back(std::move(word));
        word.clear();
    };
    for (size_t i = 0; i < c.size(); ++i) {
        if (!is_word(c[i].cp)) {
            end();
            continue;
        }
        if (i > 0 && is_upper(c[i].cp)) {
            const u32 before = c[i - 1].cp, after = i + 1 < c.size() ? c[i + 1].cp : 0;
            // (A plural's s is no word's start: the "IDs" of "userIDs".)
            const bool plural = after == 's' && (i + 2 >= c.size() || !is_lower(c[i + 2].cp));
            if (is_lower(before) || is_digit(before) || (is_upper(before) && is_lower(after) && !plural)) end();
        }
        put_cased(&word, name, c[i], false);
    }
    end();
    return out;
}

NameCase name_case_of(std::string_view name) {
    size_t from = 0, to = 0;
    name_core(name, &from, &to);
    name = name.substr(from, to - from);
    bool upper = false, lower = false;
    const std::vector<Char> c = chars_of(name);
    for (const Char& ch : c) upper = upper || is_upper(ch.cp), lower = lower || is_lower(ch.cp);
    if (upper && !lower) return NameCase::kUpper;
    if (name.find('-') != std::string_view::npos) return NameCase::kKebab;
    if (name.find('_') != std::string_view::npos) {
        // ("Vec_3" and "vecA_3": the _ is there for the digit.)
        bool only_digits = true;
        for (size_t i = 0; i + 1 < name.size(); ++i) only_digits = only_digits && (name[i] != '_' || is_digit(static_cast<u8>(name[i + 1])));
        if (!only_digits || !upper) return NameCase::kSnake;
    }
    if (!upper) return NameCase::kSnake;
    return is_upper(c[0].cp) ? NameCase::kPascal : NameCase::kCamel;
}

std::string name_in_case(std::string_view name, NameCase to) {
    size_t from = 0, end = 0;
    name_core(name, &from, &end);
    std::string out(name.substr(0, from));
    const std::vector<std::string> words = name_words(name.substr(from, end - from));
    for (size_t i = 0; i < words.size(); ++i) {
        const std::string& w = words[i];
        switch (to) {
            case NameCase::kSnake: out += (i ? "_" : "") + w; break;
            case NameCase::kKebab: out += (i ? "-" : "") + w; break;
            case NameCase::kUpper: out += (i ? "_" : "") + all_cased(w, true); break;
            case NameCase::kCamel:
            case NameCase::kPascal:
                if (i && is_digit(static_cast<u8>(w[0]))) out += '_';
                out += i || to == NameCase::kPascal ? capital(w) : w;
                break;
        }
    }
    out += name.substr(end);
    return out;
}

std::vector<std::pair<size_t, size_t>> names_in(std::string_view text) {
    bool one = !text.empty(), letter = false;
    for (const char ch : text) {
        const u8 b = static_cast<u8>(ch);
        one = one && (is_word(b) || ch == '_' || ch == '-');
        letter = letter || (is_word(b) && !is_digit(b));
    }
    if (one && letter && !is_digit(static_cast<u8>(text[0]))) return {{0, text.size()}};
    std::vector<std::pair<size_t, size_t>> out;
    for (size_t at = 0; at < text.size();) {
        size_t to = at;
        letter = false;
        while (to < text.size() && (is_word(static_cast<u8>(text[to])) || text[to] == '_')) letter = letter || (text[to] != '_' && !is_digit(static_cast<u8>(text[to]))), ++to;
        if (to == at) {
            ++at;
            continue;
        }
        if (letter && !is_digit(static_cast<u8>(text[at]))) out.emplace_back(at, to);
        at = to;
    }
    return out;
}

bool name_at(std::string_view line, size_t at, bool hyphens, size_t* from, size_t* to) {
    at = std::min(at, line.size());
    auto part = [&](size_t i) {
        if (i >= line.size()) return false;
        if (is_word(static_cast<u8>(line[i])) || line[i] == '_') return true;
        return hyphens && line[i] == '-' && i > 0 && i + 1 < line.size() && is_word(static_cast<u8>(line[i - 1])) && is_word(static_cast<u8>(line[i + 1]));
    };
    size_t a = at, b = at;
    while (a > 0 && part(a - 1)) --a;
    while (part(b)) ++b;
    if (a == b || is_digit(static_cast<u8>(line[a])) || name_words(line.substr(a, b - a)).empty()) return false;
    *from = a, *to = b;
    return true;
}

NameCase names_case_of(const std::vector<std::string>& names) {
    for (const std::string& n : names)
        if (name_words(n).size() > 1) return name_case_of(n);
    return names.empty() ? NameCase::kSnake : name_case_of(names[0]);
}

std::vector<std::string> names_next(const std::vector<std::string>& first, NameCase began, NameCase* at) {
    const bool single = std::ranges::all_of(first, [](const std::string& n) { return name_words(n).size() < 2; });
    auto all = [&](NameCase to) {
        std::vector<std::string> out;
        for (const std::string& n : first) out.push_back(to == began ? n : name_in_case(n, to));
        return out;
    };
    const std::vector<std::string> now = all(*at);
    for (int k = 0; k < 5; ++k) {
        *at = static_cast<NameCase>((static_cast<int>(*at) + 1) % 5);
        // (One word alone is the same in snake, camel and kebab case: count, Count, COUNT.)
        if (single && (*at == NameCase::kCamel || *at == NameCase::kKebab) && *at != began) continue;
        std::vector<std::string> made = all(*at);
        if (made != now) return made;
    }
    return now;
}

// ---------------------------------------------------------------- lines

namespace {

using Order = bool (*)(const std::string&, const std::string&);

bool by_text(const std::string& a, const std::string& b) { return a < b; }
bool by_text_back(const std::string& a, const std::string& b) { return b < a; }
bool by_length(const std::string& a, const std::string& b) {
    return chars_of(a).size() < chars_of(b).size();
}

// Runs of digits by the number they are: "img9" before "img10".
bool by_number(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (is_digit(static_cast<u8>(a[i])) && is_digit(static_cast<u8>(b[j]))) {
            auto run = [](const std::string& s, size_t* at) {
                while (*at < s.size() && s[*at] == '0') ++*at;
                const size_t from = *at;
                while (*at < s.size() && is_digit(static_cast<u8>(s[*at]))) ++*at;
                return std::string_view(s).substr(from, *at - from);
            };
            const std::string_view x = run(a, &i), y = run(b, &j);
            if (x.size() != y.size()) return x.size() < y.size();
            if (x != y) return x < y;
            continue;
        }
        if (a[i] != b[j]) return static_cast<u8>(a[i]) < static_cast<u8>(b[j]);
        ++i, ++j;
    }
    return a.size() - i < b.size() - j;
}

void sort_items(TransformItems* t, Order before) { std::ranges::stable_sort(t->text, before); }

void sort_folded(TransformItems* t) {
    std::vector<std::pair<std::string, std::string>> keyed;
    for (std::string& s : t->text) keyed.emplace_back(all_cased(s, false), std::move(s));
    std::ranges::stable_sort(keyed, [](const auto& a, const auto& b) { return a.first < b.first; });
    for (size_t i = 0; i < keyed.size(); ++i) t->text[i] = std::move(keyed[i].second);
}

void drop_repeats(TransformItems* t) {
    std::set<std::string_view> seen;
    for (size_t i = 0; i < t->text.size(); ++i) t->kept[i] = seen.insert(t->text[i]).second;
}

bool blank(std::string_view s) { return s.find_first_not_of(" \t") == std::string_view::npos; }

void drop_blank(TransformItems* t) {
    for (size_t i = 0; i < t->text.size(); ++i) t->kept[i] = !blank(t->text[i]);
}

void squeeze_blank(TransformItems* t) {
    for (size_t i = 1; i < t->text.size(); ++i) t->kept[i] = !blank(t->text[i]) || !blank(t->text[i - 1]);
}

void trim_ends(TransformItems* t) {
    for (std::string& s : t->text) s.resize(s.find_last_not_of(" \t") + 1);
}

void trim_both(TransformItems* t) {
    trim_ends(t);
    for (std::string& s : t->text) s.erase(0, std::min(s.find_first_not_of(" \t"), s.size()));
}

// ---------------------------------------------------------------- text

using Text = bool (*)(std::string_view, std::string*, std::string*);

template <NameCase to>
bool names_to(std::string_view in, std::string* out, std::string*) {
    size_t at = 0;
    for (const auto& [from, end] : names_in(in)) {
        *out += in.substr(at, from - at);
        *out += name_in_case(in.substr(from, end - from), to);
        at = end;
    }
    *out += in.substr(at);
    return true;
}

bool to_upper(std::string_view in, std::string* out, std::string*) { return *out = all_cased(in, true), true; }
bool to_lower(std::string_view in, std::string* out, std::string*) { return *out = all_cased(in, false), true; }

bool to_title(std::string_view in, std::string* out, std::string*) {
    bool inside = false;
    const std::vector<Char> c = chars_of(in);
    for (size_t i = 0; i < c.size(); ++i) {
        put_cased(out, in, c[i], !inside);
        // (An apostrophe in a word does not end it: "don't".)
        const bool within = (c[i].cp == '\'' || c[i].cp == 0x2019) && inside && i + 1 < c.size() && is_word(c[i + 1].cp);
        inside = (is_word(c[i].cp) && c[i].cp != 0x2019 && !(c[i].cp >= 0x2010 && c[i].cp <= 0x2015)) || within;
    }
    return true;
}

bool swap_case(std::string_view in, std::string* out, std::string*) {
    for (const Char& c : chars_of(in)) put_cased(out, in, c, !is_upper(c.cp));
    return true;
}

// The characters from the last to the first, the marks on a letter staying on it.
bool reverse_chars(std::string_view in, std::string* out, std::string*) {
    const std::vector<Char> c = chars_of(in);
    for (size_t end = c.size(); end > 0;) {
        size_t from = end - 1;
        while (from > 0 && ((c[from].cp >= 0x300 && c[from].cp < 0x370) || c[from].cp == 0xFE0F || c[from].cp == 0x200D || c[from - 1].cp == 0x200D ||
                            (c[from].cp >= 0x1F3FB && c[from].cp <= 0x1F3FF) || (c[from].cp == '\n' && c[from - 1].cp == '\r')))
            --from;
        *out += in.substr(c[from].at, c[end - 1].at + c[end - 1].len - c[from].at);
        end = from;
    }
    return true;
}

constexpr char kHex[] = "0123456789abcdef";
int hex_value(char ch) { return ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1; }

// What was decoded, if it is text: whole UTF-8 with no NUL in it.
bool is_text(const std::string& s, std::string* why) {
    for (const Char& c : chars_of(s))
        if (c.cp == 0 || (c.cp == 0xFFFD && c.len == 1)) return *why = "not text once decoded", false;
    return true;
}

void escape_control(char ch, bool c_string, std::string* out) {
    const u8 b = static_cast<u8>(ch);
    if (ch == '\n') *out += "\\n";
    else if (ch == '\t') *out += "\\t";
    else if (ch == '\r') *out += "\\r";
    else if (ch == '"' || ch == '\\') (*out += '\\') += ch;
    else if (b >= 0x20 && b != 0x7F) *out += ch;
    else if (c_string) (((*out += '\\') += static_cast<char>('0' + (b >> 6))) += static_cast<char>('0' + ((b >> 3) & 7))) += static_cast<char>('0' + (b & 7));
    else ((*out += "\\u00") += kHex[b >> 4]) += kHex[b & 15];
}

bool escape_json(std::string_view in, std::string* out, std::string*) {
    for (const char ch : in) escape_control(ch, false, out);
    return true;
}

bool escape_c(std::string_view in, std::string* out, std::string*) {
    for (const char ch : in) escape_control(ch, true, out);
    return true;
}

// C's escapes and JSON's.
bool unescape(std::string_view in, std::string* out, std::string* why) {
    auto hex = [&](size_t at, size_t n, u32* v) {
        *v = 0;
        for (size_t i = at; i < at + n; ++i) {
            const int d = i < in.size() ? hex_value(in[i]) : -1;
            if (d < 0) return false;
            *v = *v << 4 | static_cast<u32>(d);
        }
        return true;
    };
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] != '\\') {
            *out += in[i];
            continue;
        }
        if (++i == in.size()) return *why = "a \\ at its end escapes nothing", false;
        const char ch = in[i];
        static constexpr std::string_view kFrom = "ntrbfvae", kTo = "\n\t\r\b\f\v\a\x1b";
        u32 v = 0;
        if (const size_t k = kFrom.find(ch); k != std::string_view::npos) *out += kTo[k];
        else if (ch == '"' || ch == '\'' || ch == '\\' || ch == '/' || ch == '?') *out += ch;
        else if (ch >= '0' && ch <= '7') {
            size_t n = 0;
            while (n < 3 && i + n < in.size() && in[i + n] >= '0' && in[i + n] <= '7') v = v * 8 + static_cast<u32>(in[i + n++] - '0');
            *out += static_cast<char>(v);
            i += n - 1;
        } else if (ch == 'x') {
            if (!hex(i + 1, 2, &v)) return *why = "\\x wants two hex digits", false;
            *out += static_cast<char>(v);
            i += 2;
        } else if (ch == 'u' || ch == 'U') {
            const size_t n = ch == 'u' ? 4 : 8;
            if (!hex(i + 1, n, &v)) return *why = std::string("\\") + ch + " wants " + std::to_string(n) + " hex digits", false;
            i += n;
            u32 low = 0;  // (JSON writes what is past U+FFFF as two)
            if (v >= 0xD800 && v < 0xDC00 && in.substr(i + 1, 2) == "\\u" && hex(i + 3, 4, &low) && low >= 0xDC00 && low < 0xE000) v = 0x10000 + ((v - 0xD800) << 10) + (low - 0xDC00), i += 6;
            if (v > 0x10FFFF || (v >= 0xD800 && v < 0xE000)) return *why = "an escape in it is no character", false;
            append_utf8(out, v);
        } else {
            return *why = std::string("\\") + ch + " is no escape", false;
        }
    }
    return is_text(*out, why);
}

bool escape_xml(std::string_view in, std::string* out, std::string*) {
    for (const char ch : in) {
        if (ch == '&') *out += "&amp;";
        else if (ch == '<') *out += "&lt;";
        else if (ch == '>') *out += "&gt;";
        else if (ch == '"') *out += "&quot;";
        else if (ch == '\'') *out += "&#39;";
        else *out += ch;
    }
    return true;
}

// (An entity not known here stays as it is written.)
bool unescape_xml(std::string_view in, std::string* out, std::string*) {
    static constexpr std::pair<std::string_view, std::string_view> kNamed[] = {{"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""}, {"apos", "'"}, {"nbsp", "\xC2\xA0"}};
    for (size_t i = 0; i < in.size(); ++i) {
        const size_t semi = in[i] == '&' ? in.substr(i, 12).find(';') : std::string_view::npos;
        if (semi == std::string_view::npos) {
            *out += in[i];
            continue;
        }
        const std::string_view name = in.substr(i + 1, semi - 1);
        const size_t was = out->size();
        for (const auto& [from, to] : kNamed)
            if (name == from) *out += to;
        if (name.size() > 1 && name[0] == '#') {
            const bool hex = name[1] == 'x' || name[1] == 'X';
            u32 v = 0;
            bool good = name.size() > (hex ? 2u : 1u);
            for (const char ch : name.substr(hex ? 2 : 1)) {
                const int d = hex_value(ch);
                good = good && d >= 0 && (hex || d < 10) && v < 0x110000;
                v = v * (hex ? 16 : 10) + static_cast<u32>(std::max(d, 0));
            }
            if (good && v > 0 && v <= 0x10FFFF && !(v >= 0xD800 && v < 0xE000)) append_utf8(out, v);
        }
        if (out->size() == was) *out += in[i];
        else i += semi;
    }
    return true;
}

bool escape_regex(std::string_view in, std::string* out, std::string*) {
    for (const char ch : in) {
        if (std::string_view("\\^$.|?*+()[]{}").find(ch) != std::string_view::npos) *out += '\\';
        *out += ch;
    }
    return true;
}

bool quote_shell(std::string_view in, std::string* out, std::string*) { return *out = sh_quote(in), true; }

bool encode_base64(std::string_view in, std::string* out, std::string*) { return *out = to_base64(in), true; }

// (The URL kind too, - and _ for + and /; blanks and line breaks in it passed over.)
bool decode_base64(std::string_view in, std::string* out, std::string* why) {
    std::string plain;
    size_t pad = 0;
    for (const char ch : in) {
        if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') continue;
        if (ch == '=') {
            ++pad;
            continue;
        }
        const u8 b = static_cast<u8>(ch);
        if (pad || b >= 0x80 || !(is_word(b) || ch == '+' || ch == '/' || ch == '-' || ch == '_')) return *why = "not Base64", false;
        plain += ch == '-' ? '+' : ch == '_' ? '/' : ch;
    }
    if (plain.empty() || plain.size() % 4 == 1 || pad > 2 || (pad && (plain.size() + pad) % 4)) return *why = "not Base64", false;
    *out = from_base64(plain);
    return is_text(*out, why);
}

bool encode_url(std::string_view in, std::string* out, std::string*) {
    for (const char ch : in) {
        const u8 b = static_cast<u8>(ch);
        if (b < 0x80 && (is_word(b) || ch == '-' || ch == '.' || ch == '_' || ch == '~')) *out += ch;
        else ((*out += '%') += "0123456789ABCDEF"[b >> 4]) += "0123456789ABCDEF"[b & 15];
    }
    return true;
}

bool decode_url(std::string_view in, std::string* out, std::string* why) {
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] != '%') {
            *out += in[i];
            continue;
        }
        const int hi = i + 1 < in.size() ? hex_value(in[i + 1]) : -1, lo = i + 2 < in.size() ? hex_value(in[i + 2]) : -1;
        if (hi < 0 || lo < 0) return *why = "a % in it has no two hex digits after it", false;
        *out += static_cast<char>(hi << 4 | lo);
        i += 2;
    }
    return is_text(*out, why);
}

bool encode_hex(std::string_view in, std::string* out, std::string*) {
    for (const char ch : in) (*out += kHex[static_cast<u8>(ch) >> 4]) += kHex[static_cast<u8>(ch) & 15];
    return true;
}

bool decode_hex(std::string_view in, std::string* out, std::string* why) {
    int high = -1;
    for (size_t i = 0; i < in.size(); ++i) {
        const char ch = in[i];
        if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == ',' || ch == ':') continue;
        if (high < 0 && ch == '0' && i + 1 < in.size() && (in[i + 1] == 'x' || in[i + 1] == 'X')) {
            ++i;
            continue;
        }
        const int d = hex_value(ch);
        if (d < 0) return *why = "not hex", false;
        if (high < 0) high = d;
        else *out += static_cast<char>(high << 4 | d), high = -1;
    }
    if (high >= 0 || out->empty()) return *why = high >= 0 ? "an odd number of hex digits" : "not hex", false;
    return is_text(*out, why);
}

struct Row {
    TextTransform is;
    Text text;                      // (null: one on lines)
    void (*lines)(TransformItems*);
};

constexpr TransformOn kNames = TransformOn::kNames, kWord = TransformOn::kWord, kText = TransformOn::kText, kLines = TransformOn::kLines;

constexpr Row kRows[] = {
    {{"Sort lines: A to Z", kLines}, nullptr, [](TransformItems* t) { sort_items(t, by_text); }},
    {{"Sort lines: backwards, Z to A", kLines}, nullptr, [](TransformItems* t) { sort_items(t, by_text_back); }},
    {{"Sort lines: A to Z, case ignored", kLines}, nullptr, sort_folded},
    {{"Sort lines: by the numbers in them", kLines}, nullptr, [](TransformItems* t) { sort_items(t, by_number); }},
    {{"Sort lines: shortest first", kLines}, nullptr, [](TransformItems* t) { sort_items(t, by_length); }},
    {{"Unique lines: only the first of each kept", kLines}, nullptr, drop_repeats},
    {{"Reverse the order of the lines", kLines}, nullptr, [](TransformItems* t) { std::ranges::reverse(t->text); }},
    {{"Trim the blanks at the ends of lines", kLines}, nullptr, trim_ends},
    {{"Trim the blanks at both ends of lines", kLines}, nullptr, trim_both},
    {{"Remove blank lines", kLines}, nullptr, drop_blank},
    {{"Make several blank lines one", kLines}, nullptr, squeeze_blank},
    {{"Name: snake_case", kNames}, names_to<NameCase::kSnake>, nullptr},
    {{"Name: camelCase", kNames}, names_to<NameCase::kCamel>, nullptr},
    {{"Name: PascalCase", kNames}, names_to<NameCase::kPascal>, nullptr},
    {{"Name: kebab-case", kNames}, names_to<NameCase::kKebab>, nullptr},
    {{"Name: UPPER_CASE", kNames}, names_to<NameCase::kUpper>, nullptr},
    {{"Letters: ALL CAPITALS", kWord}, to_upper, nullptr},
    {{"Letters: all small", kWord}, to_lower, nullptr},
    {{"Letters: Each Word With A Capital", kWord}, to_title, nullptr},
    {{"Letters: capitals and small letters swapped", kWord}, swap_case, nullptr},
    {{"Reverse the characters", kText}, reverse_chars, nullptr},
    {{"Escape for a JSON string", kText}, escape_json, nullptr},
    {{"Escape for a C string", kText}, escape_c, nullptr},
    {{"Unescape a JSON or C string", kText}, unescape, nullptr},
    {{"Escape for HTML or XML", kText}, escape_xml, nullptr},
    {{"Unescape HTML or XML", kText}, unescape_xml, nullptr},
    {{"Escape for a regular expression", kText}, escape_regex, nullptr},
    {{"Quote for the shell", kText}, quote_shell, nullptr},
    {{"Encode as Base64", kText}, encode_base64, nullptr},
    {{"Decode Base64", kText}, decode_base64, nullptr},
    {{"Encode for a URL (%20)", kText}, encode_url, nullptr},
    {{"Decode a URL's %20s", kText}, decode_url, nullptr},
    {{"Encode as hex", kText}, encode_hex, nullptr},
    {{"Decode hex", kText}, decode_hex, nullptr},
};

constexpr auto kList = [] {
    std::array<TextTransform, std::size(kRows)> out{};
    for (size_t i = 0; i < out.size(); ++i) out[i] = kRows[i].is;
    return out;
}();

}  // namespace

std::span<const TextTransform> text_transforms() { return kList; }

TransformItems transform_items(size_t which, const std::vector<std::string>& items) {
    TransformItems t{items, std::vector<bool>(items.size(), true)};
    if (which < std::size(kRows) && kRows[which].lines) kRows[which].lines(&t);
    return t;
}

bool transform_text(size_t which, std::string_view in, std::string* out, std::string* why) {
    out->clear();
    if (which >= std::size(kRows)) return *why = "no such transform", false;
    if (kRows[which].text) return kRows[which].text(in, out, why);
    const size_t first = in.find('\n');
    const bool crlf = first != std::string_view::npos && first > 0 && in[first - 1] == '\r';
    std::vector<std::string> lines;
    for (size_t at = 0;;) {
        const size_t nl = in.find('\n', at);
        std::string_view line = in.substr(at, nl == std::string_view::npos ? nl : nl - at);
        if (crlf && nl != std::string_view::npos && line.ends_with('\r')) line.remove_suffix(1);
        lines.emplace_back(line);
        if (nl == std::string_view::npos) break;
        at = nl + 1;
    }
    // (A line break at the end ends the last line: there is no empty one after it.)
    const bool ended = lines.size() > 1 && lines.back().empty();
    if (ended) lines.pop_back();
    const TransformItems t = transform_items(which, lines);
    bool any = false;
    for (size_t i = 0; i < t.text.size(); ++i) {
        if (!t.kept[i]) continue;
        if (any) *out += crlf ? "\r\n" : "\n";
        *out += t.text[i];
        any = true;
    }
    if (ended && any) *out += crlf ? "\r\n" : "\n";
    return true;
}

std::string transform_note(size_t which, std::string_view in) {
    std::string out, why;
    if (!transform_text(which, in, &out, &why)) return why;
    if (out == in) return "no change";
    if (which < std::size(kRows) && kRows[which].lines) {
        const auto lines = [](std::string_view s) { return s.empty() ? 0 : std::ranges::count(s, '\n') + (s.back() == '\n' ? 0 : 1); };
        if (const auto was = lines(in), now = lines(out); was != now) return std::to_string(was) + " \xE2\x86\x92 " + std::to_string(now) + (now == 1 ? " line" : " lines");
    }
    std::string note;
    size_t n = 0;
    for (const Char& c : chars_of(std::string_view(out).substr(0, 400))) {
        if (c.cp == '\r') continue;
        if (++n > 24) return note + "\xE2\x80\xA6";
        if (c.cp == '\n') note += "\xE2\x86\xB5";
        else if (c.cp < 0x20) note += ' ';
        else append_utf8(&note, c.cp);
    }
    return note;
}

}  // namespace blit

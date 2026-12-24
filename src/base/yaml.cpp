#include "yaml.hpp"

#include <algorithm>
#include <cctype>
#include <vector>

#include "common.hpp"
#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

struct YLine {
    u32 indent = 0;
    std::string text;
    u32 number = 0;  // (from 1)
};

constexpr int kDeepest = 100;

// Whether a quote at s[i] begins a quoted scalar (one inside a word is an
// apostrophe).
bool quote_opens(std::string_view s, size_t i) {
    if (s[i] != '"' && s[i] != '\'') return false;
    const size_t before = i == 0 ? std::string_view::npos : s.find_last_not_of(" \t", i - 1);
    if (before == std::string_view::npos) return true;
    const char c = s[before];
    return c == '[' || c == '{' || c == ',' || ((c == ':' || c == '-') && before + 1 < i);
}

// Where the quoted scalar that starts at s[i] ends: its closing quote (npos: it has none).
size_t quote_end(std::string_view s, size_t i) {
    const char q = s[i];
    for (size_t j = i + 1; j < s.size(); ++j) {
        if (q == '"' && s[j] == '\\') ++j;
        else if (s[j] == q && q == '\'' && j + 1 < s.size() && s[j + 1] == q) ++j;
        else if (s[j] == q) return j;
    }
    return std::string_view::npos;
}

std::string_view strip_comment(std::string_view s) {
    for (size_t i = 0; i < s.size(); ++i) {
        if (quote_opens(s, i)) {
            i = quote_end(s, i);
            if (i == std::string_view::npos) return s;
        } else if (s[i] == '#' && (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t')) {
            return s.substr(0, i);
        }
    }
    return s;
}

std::string trim(std::string_view s) { return std::string(str_trim(s, " \t\r")); }

// Where a "key: value" line's colon is (outside quotes and brackets), or npos.
size_t key_colon(std::string_view s) {
    int depth = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (quote_opens(s, i)) {
            i = quote_end(s, i);
            if (i == std::string_view::npos) return i;
        } else if (c == '[' || c == '{') {
            ++depth;
        } else if (c == ']' || c == '}') {
            --depth;
        } else if (c == ':' && depth == 0 && (i + 1 == s.size() || s[i + 1] == ' ' || s[i + 1] == '\t')) {
            return i;
        }
    }
    return std::string_view::npos;
}

// Brackets opened and not closed in a text, outside quotes (quote: it ends inside one).
int brackets_open(std::string_view s, bool* quote) {
    int depth = 0;
    *quote = false;
    for (size_t i = 0; i < s.size(); ++i) {
        if (quote_opens(s, i)) {
            i = quote_end(s, i);
            if (i == std::string_view::npos) return *quote = true, depth;
        } else if (s[i] == '[' || s[i] == '{') {
            ++depth;
        } else if (s[i] == ']' || s[i] == '}') {
            --depth;
        }
    }
    return depth;
}

// A number JSON writes the same way.
bool is_number(std::string_view s) {
    if (s.starts_with('-')) s.remove_prefix(1);
    const size_t whole = std::min(s.find_first_not_of("0123456789"), s.size());
    if (!whole || (whole > 1 && s[0] == '0')) return false;
    if (whole == s.size()) return true;
    return s[whole] == '.' && whole + 1 < s.size() && s.find_first_not_of("0123456789", whole + 1) == std::string_view::npos;
}

void put_utf8(std::string& out, u32 c) {
    if (c < 0x80) {
        out += static_cast<char>(c);
    } else if (c < 0x800) {
        out += static_cast<char>(0xC0 | (c >> 6));
        out += static_cast<char>(0x80 | (c & 63));
    } else {
        out += static_cast<char>(0xE0 | ((c >> 12) & 15));
        out += static_cast<char>(0x80 | ((c >> 6) & 63));
        out += static_cast<char>(0x80 | (c & 63));
    }
}

std::string unquoted(std::string_view s) {
    if (s.size() < 2 || (s[0] != '"' && s[0] != '\'') || s.back() != s[0]) return std::string(s);
    const std::string_view body = s.substr(1, s.size() - 2);
    std::string u;
    for (size_t i = 0; i < body.size(); ++i) {
        if (s[0] == '\'') {
            u += body[i];
            if (body[i] == '\'' && i + 1 < body.size()) ++i;  // ('' is one ')
            continue;
        }
        if (body[i] != '\\' || i + 1 >= body.size()) {
            u += body[i];
            continue;
        }
        const char n = body[++i];
        const size_t digits = n == 'x' ? 2 : n == 'u' ? 4 : 0;
        if (digits && i + digits < body.size() && body.substr(i + 1, digits).find_first_not_of("0123456789abcdefABCDEF") == std::string_view::npos) {
            u32 c = 0;
            for (const char d : body.substr(i + 1, digits)) c = c * 16 + static_cast<u32>(d <= '9' ? d - '0' : (d | 32) - 'a' + 10);
            put_utf8(u, c);
            i += digits;
            continue;
        }
        static constexpr std::string_view kFrom = "ntr0abefv", kTo("\n\t\r\0\a\b\x1b\f\v", 9);
        const size_t k = kFrom.find(n);
        u += k == std::string_view::npos ? n : kTo[k];
    }
    return u;
}

void scalar_json(std::string_view raw, std::string& out) {
    const std::string s = trim(raw);
    if (s.size() >= 2 && (s[0] == '"' || s[0] == '\'') && s.back() == s[0]) json::quote(out, unquoted(s));
    else if (s == "true" || s == "false" || s == "null") out += s;
    else if (s == "~" || s.empty()) out += "null";
    else if (is_number(s)) out += s;
    else json::quote(out, s);
}

struct Yaml {
    std::vector<std::string_view> raw;  // every line as it is
    std::vector<YLine> lines;           // those with something on them, their comments left off
    std::string why;
    int deep = 0;

    bool fail(const YLine& l, std::string what) {
        if (why.empty()) why = "line " + std::to_string(l.number) + ": " + std::move(what);
        return false;
    }

    // [a, b] and {k: v}, in a line.
    bool flow(std::string_view s, size_t& i, std::string& out, const YLine& l) {
        auto skip = [&] {
            while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
        };
        skip();
        if (i >= s.size()) return fail(l, "a value is missing");
        if (s[i] == '[' || s[i] == '{') {
            if (++deep > kDeepest) return fail(l, "nested too deep");
            const char close = s[i] == '[' ? ']' : '}';
            const bool map = s[i] == '{';
            out += s[i++];
            bool first = true;
            for (;;) {
                skip();
                if (i < s.size() && s[i] == close) {
                    ++i;
                    break;
                }
                if (!first) {
                    if (i >= s.size() || s[i] != ',') return fail(l, "a , or a closing bracket is missing");
                    ++i;
                    skip();
                    if (i < s.size() && s[i] == close) {  // (a comma before the close)
                        ++i;
                        break;
                    }
                }
                if (!first) out += ',';
                first = false;
                if (map) {
                    size_t from = i;
                    if (i < s.size() && (s[i] == '"' || s[i] == '\'')) from = quote_end(s, i);
                    const size_t colon = from == std::string_view::npos ? from : s.find(':', from);
                    if (colon == std::string_view::npos) return fail(l, "a key without its value");
                    json::quote(out, unquoted(trim(s.substr(i, colon - i))));
                    out += ':';
                    i = colon + 1;
                }
                if (!flow(s, i, out, l)) return false;
            }
            out += close;
            --deep;
            return true;
        }
        // (a scalar: to the next , ] or } outside quotes)
        const size_t start = i;
        if (s[i] == '"' || s[i] == '\'') i = std::min(quote_end(s, i), s.size());
        while (i < s.size() && s[i] != ',' && s[i] != ']' && s[i] != '}') ++i;
        scalar_json(s.substr(start, i - start), out);
        return true;
    }

    // A block of text (`|` its lines, `>` them joined), its lines those
    // indented more than `in` after the line it is said on.
    void text_block(std::string_view how, u32 in, size_t& i, const YLine& l, std::string& out) {
        const bool fold = how[0] == '>', keep = how.find('+') != std::string_view::npos, strip = how.find('-') != std::string_view::npos;
        std::vector<std::string_view> body;
        size_t indent = std::string_view::npos;
        size_t n = l.number;  // (the raw line after it, from 0)
        for (; n < raw.size(); ++n) {
            const std::string_view r = str_trim_right(raw[n], "\r");
            const size_t at = r.find_first_not_of(' ');
            if (at == std::string_view::npos) {
                body.emplace_back();
                continue;
            }
            if (at <= in) break;
            if (indent == std::string_view::npos) indent = at;
            body.push_back(r.substr(std::min(at, indent)));
        }
        size_t blank = 0;
        while (!body.empty() && body.back().empty()) body.pop_back(), ++blank;
        std::string text;
        for (size_t k = 0; k < body.size(); ++k) {
            text += body[k];
            if (k + 1 == body.size()) break;
            if (!fold || body[k].empty()) text += '\n';
            else if (!body[k + 1].empty()) text += ' ';
        }
        if (!body.empty() && !strip) text += '\n';
        if (keep) text.append(blank, '\n');
        json::quote(out, text);
        while (i < lines.size() && lines[i].number <= n) ++i;
    }

    // What follows a "key:" or a "- " on its line, lines after it that go on
    // with it (indented more than `in`) with it; i: the line after `l`.
    bool value(std::string v, u32 in, size_t& i, std::string& out, const YLine& l) {
        if ((v[0] == '|' || v[0] == '>') && v.find_first_not_of("|>+-0123456789") == std::string::npos) return text_block(v, in, i, l, out), true;
        const bool flows = v[0] == '[' || v[0] == '{';
        bool quote = false;
        int open = brackets_open(v, &quote);
        if (!flows && !quote_opens(v, 0)) quote = false;
        while (i < lines.size() && ((flows && open > 0) || quote)) {  // (a bracket or a quote closed further down)
            v += ' ' + lines[i++].text;
            open = brackets_open(v, &quote);
        }
        if (flows) {
            size_t at = 0;
            if (!flow(v, at, out, l)) return false;
            if (!trim(std::string_view(v).substr(at)).empty()) return fail(l, "more after the closing bracket");
            return true;
        }
        if (v[0] != '"' && v[0] != '\'')
            while (i < lines.size() && lines[i].indent > in && key_colon(lines[i].text) == std::string_view::npos) v += ' ' + lines[i++].text;
        scalar_json(v, out);
        return true;
    }

    static bool item(std::string_view text) { return text == "-" || text.starts_with("- "); }

    // The block from line i, at the indent of line i.
    bool block(size_t& i, std::string& out) {
        if (i >= lines.size()) {
            out += "null";
            return true;
        }
        if (++deep > kDeepest) return fail(lines[i], "nested too deep");
        const u32 in = lines[i].indent;
        const bool list = item(lines[i].text);
        out += list ? '[' : '{';
        for (bool first = true; i < lines.size() && lines[i].indent == in && item(lines[i].text) == list; first = false) {
            YLine& l = lines[i];
            if (l.text[0] == '\t') return fail(l, "indented with a tab (YAML takes spaces)");
            if (!first) out += ',';
            size_t after = 2;
            if (!list) {
                const size_t colon = key_colon(l.text);
                if (colon == std::string::npos) return fail(l, "not a \"key: value\"");
                json::quote(out, unquoted(trim(std::string_view(l.text).substr(0, colon))));
                out += ':';
                after = colon + 1;
            }
            const std::string rest = after < l.text.size() ? trim(std::string_view(l.text).substr(after)) : std::string();
            if (list && !rest.empty() && (item(rest) || (rest[0] != '[' && rest[0] != '{' && key_colon(rest) != std::string::npos))) {
                // (- key: value: a map whose keys are where "key" is; - - a: a list)
                l.indent = in + static_cast<u32>(l.text.find_first_not_of(' ', 1));
                l.text = rest;
                if (!block(i, out)) return false;
                continue;
            }
            const YLine at = l;
            ++i;
            if (!rest.empty()) {
                if (!value(rest, in, i, out, at)) return false;
            } else if (i < lines.size() && lines[i].text[0] == '\t') {
                return fail(lines[i], "indented with a tab (YAML takes spaces)");
            } else if (i < lines.size() && (lines[i].indent > in || (!list && lines[i].indent == in && item(lines[i].text)))) {
                if (!block(i, out)) return false;
            } else {
                out += "null";
            }
        }
        out += list ? ']' : '}';
        --deep;
        if (i < lines.size() && lines[i].indent > in) return fail(lines[i], "indented more than the line above it");
        return true;
    }
};

}  // namespace

bool yaml_json(std::string_view yaml, std::string* json, std::string* why) {
    Yaml y;
    if (yaml.starts_with("\xEF\xBB\xBF")) yaml.remove_prefix(3);
    y.raw = str_split(yaml, '\n');
    for (u32 n = 0; n < y.raw.size(); ++n) {
        if (y.raw[n].starts_with("---") || y.raw[n].starts_with("...")) continue;
        const std::string_view text = str_trim_right(strip_comment(y.raw[n]), " \t\r");
        if (text.empty()) continue;
        YLine l;
        l.indent = static_cast<u32>(text.find_first_not_of(' '));
        l.text = text.substr(l.indent);
        l.number = n + 1;
        y.lines.push_back(std::move(l));
    }
    json->clear();
    size_t i = 0;
    if (!y.block(i, *json)) {
        *why = y.why;
        return false;
    }
    if (i < y.lines.size()) {
        *why = "line " + std::to_string(y.lines[i].number) + ": " + (y.lines[i].text[0] == '\t' ? "indented with a tab (YAML takes spaces)" : "indented less than the first");
        return false;
    }
    return true;
}

}  // namespace blit

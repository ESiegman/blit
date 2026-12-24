#include "tomllines.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace blit {

const TomlValue* TomlValue::find(std::string_view key) const {
    if (kind != kTable) return nullptr;
    const auto it = std::ranges::find(keys, key);
    return it == keys.end() ? nullptr : &items[static_cast<size_t>(it - keys.begin())];
}

std::vector<std::string> TomlValue::strings() const {
    std::vector<std::string> out;
    if (kind == kString) out.push_back(text);
    if (kind == kArray)
        for (const TomlValue& v : items)
            if (v.kind == kString) out.push_back(v.text);
    return out;
}

namespace {

void put_utf8(std::string* out, u32 cp) {
    if (cp < 0x80) {
        *out += static_cast<char>(cp);
        return;
    }
    const int more = cp < 0x800 ? 1 : cp < 0x10000 ? 2 : 3;
    *out += static_cast<char>((0xF0 << (3 - more)) | (cp >> (6 * more)));
    for (int k = more; k-- > 0;) *out += static_cast<char>(0x80 | ((cp >> (6 * k)) & 0x3F));
}

struct Reader {
    std::string_view s;
    size_t i = 0;
    u32 line = 1;
    std::string why;

    bool fail(std::string w) {
        if (why.empty()) why = std::move(w);
        return false;
    }
    char at(size_t k = 0) const { return i + k < s.size() ? s[i + k] : '\0'; }
    bool end() const { return i >= s.size(); }
    void next() {
        if (at() == '\n') ++line;
        ++i;
    }
    void blanks() {
        while (at() == ' ' || at() == '\t') ++i;
    }
    void comment() {
        blanks();
        if (at() == '#')
            while (!end() && at() != '\n') ++i;
    }
    // Blanks, comments and line ends (inside an array).
    void space() {
        for (;;) {
            comment();
            if (at() == '\n' || at() == '\r') next();
            else return;
        }
    }
    bool line_end() {
        comment();
        if (at() == '\r' && at(1) == '\n') ++i;
        if (end()) return true;
        if (at() != '\n') return fail("Something after the value that is no comment");
        next();
        return true;
    }

    bool escape(std::string* out) {
        const char c = at();
        next();
        switch (c) {
            case 'b': *out += '\b'; return true;
            case 't': *out += '\t'; return true;
            case 'n': *out += '\n'; return true;
            case 'f': *out += '\f'; return true;
            case 'r': *out += '\r'; return true;
            case '"': *out += '"'; return true;
            case '\\': *out += '\\'; return true;
            case 'u':
            case 'U': {
                u32 cp = 0;
                for (int k = 0; k < (c == 'u' ? 4 : 8); ++k, ++i) {
                    if (!std::isxdigit(static_cast<unsigned char>(at()))) return fail("\\u needs its hexadecimal digits");
                    const char h = static_cast<char>(std::tolower(static_cast<unsigned char>(at())));
                    cp = cp * 16 + static_cast<u32>(h <= '9' ? h - '0' : h - 'a' + 10);
                }
                if (cp > 0x10FFFF || (cp >= 0xD800 && cp < 0xE000)) return fail("No such character");
                put_utf8(out, cp);
                return true;
            }
            default: return fail("A backslash that is no escape (a path's is written \\\\, or the string in '...')");
        }
    }

    bool string(std::string* out) {
        const char q = at();
        const bool basic = q == '"';
        if (at(1) == q && at(2) == q) {
            i += 3;
            if (at() == '\r' && at(1) == '\n') ++i;
            if (at() == '\n') next();
            while (!end()) {
                if (at() == q && at(1) == q && at(2) == q) {
                    i += 3;
                    while (at() == q) *out += q, ++i;  // (one or two more are the text's)
                    return true;
                }
                if (basic && at() == '\\') {
                    ++i;
                    size_t k = i;
                    while (k < s.size() && (s[k] == ' ' || s[k] == '\t' || s[k] == '\r')) ++k;
                    if (k < s.size() && s[k] == '\n') {  // (a line continued: up to the next text)
                        while (!end() && std::isspace(static_cast<unsigned char>(at()))) next();
                        continue;
                    }
                    if (!escape(out)) return false;
                    continue;
                }
                *out += at();
                next();
            }
            return fail("A string that is not closed");
        }
        ++i;
        while (!end() && at() != '\n') {
            if (at() == q) return ++i, true;
            if (basic && at() == '\\') {
                ++i;
                if (!escape(out)) return false;
                continue;
            }
            *out += at();
            ++i;
        }
        return fail("A string that is not closed");
    }

    bool key(std::vector<std::string>* out) {
        for (;;) {
            blanks();
            std::string k;
            if (at() == '"' || at() == '\'') {
                if (!string(&k)) return false;
            } else {
                while (std::isalnum(static_cast<unsigned char>(at())) || at() == '_' || at() == '-') k += at(), ++i;
                if (k.empty()) return fail("A name expected here");
            }
            out->push_back(std::move(k));
            blanks();
            if (at() != '.') return true;
            ++i;
        }
    }

    bool value(TomlValue* out, int depth) {
        if (depth > 64) return fail("Nested too deep");
        out->line = line;
        const char c = at();
        if (c == '"' || c == '\'') {
            out->kind = TomlValue::kString;
            return string(&out->text);
        }
        if (c == '[') {
            out->kind = TomlValue::kArray, out->closed = true;
            ++i;
            for (;;) {
                space();
                if (at() == ']') return ++i, true;
                if (end()) return fail("An array that is not closed");
                TomlValue v;
                if (!value(&v, depth + 1)) return false;
                out->items.push_back(std::move(v));
                space();
                if (at() == ',') ++i;
                else if (!end() && at() != ']') return fail("A comma or ] expected in the array");
            }
        }
        if (c == '{') {
            out->kind = TomlValue::kTable;
            ++i;
            blanks();
            if (at() == '}') return ++i, out->closed = true;
            for (;;) {
                if (!pair(out, depth + 1)) return false;
                blanks();
                if (at() == '}') return ++i, out->closed = true;
                if (at() != ',') return fail("A comma or } expected in the table");
                ++i;
            }
        }
        std::string w;
        while (std::isalnum(static_cast<unsigned char>(at())) || at() == '+' || at() == '-' || at() == '.' || at() == '_' || at() == ':') w += at(), ++i;
        if (w.empty()) return fail("A value expected here");
        out->text = w;
        if (w == "true" || w == "false") {
            out->kind = TomlValue::kBool, out->number = w == "true";
            return true;
        }
        const bool digits = std::isdigit(static_cast<unsigned char>(w[0]));
        if (digits && w.size() >= 5 && (w[2] == ':' || (w[4] == '-' && w.size() >= 10))) {
            if (at() == ' ' && std::isdigit(static_cast<unsigned char>(at(1))) && at(3) == ':') {  // (a date, a blank and its time)
                out->text += ' ', ++i;
                while (std::isalnum(static_cast<unsigned char>(at())) || at() == '+' || at() == '-' || at() == '.' || at() == ':') out->text += at(), ++i;
            }
            out->kind = TomlValue::kDate;
            return true;
        }
        std::erase(w, '_');
        out->kind = TomlValue::kNumber;
        const std::string_view plain = std::string_view(w).substr(w[0] == '+' || w[0] == '-' ? 1 : 0);
        if (plain == "inf" || plain == "nan") {
            out->number = plain == "inf" ? std::numeric_limits<double>::infinity() : std::numeric_limits<double>::quiet_NaN();
            if (w[0] == '-') out->number = -out->number;
            return true;
        }
        char* stop = nullptr;
        if (w.starts_with("0x") || w.starts_with("0o") || w.starts_with("0b")) out->number = static_cast<double>(std::strtoull(w.c_str() + 2, &stop, w[1] == 'x' ? 16 : w[1] == 'o' ? 8 : 2));
        else out->number = std::strtod(w.c_str(), &stop);
        if (*stop || !(std::isdigit(static_cast<unsigned char>(w[0])) || w[0] == '+' || w[0] == '-')) return fail("\"" + out->text + "\" is no value (a string is written in quotes)");
        return true;
    }

    // The table a name says in another, made if it is not there; an array of tables': its last.
    TomlValue* into(TomlValue* t, const std::string& k) {
        if (const TomlValue* had = t->find(k)) {
            TomlValue* v = &t->items[static_cast<size_t>(had - t->items.data())];
            if (v->closed) return fail("\"" + k + "\" is written whole already"), nullptr;
            if (v->kind == TomlValue::kArray && !v->items.empty()) v = &v->items.back();
            if (v->kind != TomlValue::kTable) return fail("\"" + k + "\" is a value already, not a table"), nullptr;
            return v;
        }
        TomlValue v;
        v.kind = TomlValue::kTable, v.line = line;
        t->keys.push_back(k), t->items.push_back(std::move(v));
        return &t->items.back();
    }

    bool pair(TomlValue* t, int depth) {
        std::vector<std::string> k;
        if (!key(&k)) return false;
        if (at() != '=') return fail("= expected after " + k.back());
        ++i;
        blanks();
        for (size_t n = 0; n + 1 < k.size(); ++n)
            if (!(t = into(t, k[n]))) return false;
        if (t->find(k.back())) return fail("\"" + k.back() + "\" is given twice");
        TomlValue v;
        if (!value(&v, depth)) return false;
        t->keys.push_back(k.back()), t->items.push_back(std::move(v));
        return true;
    }
};

}  // namespace

bool toml_read(std::string_view text, TomlValue* out, std::string* why, u32* at_line) {
    *out = {};
    out->kind = TomlValue::kTable, out->line = 1;
    Reader r;
    r.s = text;
    if (text.starts_with("\xEF\xBB\xBF")) r.i = 3;
    TomlValue* t = out;
    std::vector<std::vector<std::string>> said;  // (the [tables] given, once each)
    auto read = [&] {
        for (;;) {
            r.space();
            if (r.end()) return true;
            if (r.at() != '[') {
                if (!r.pair(t, 0) || !r.line_end()) return false;
                continue;
            }
            const bool many = r.at(1) == '[';
            r.i += many ? 2 : 1;
            std::vector<std::string> k;
            if (!r.key(&k)) return false;
            if (r.at() != ']' || (many && r.at(1) != ']')) return r.fail(many ? "]] expected" : "] expected");
            r.i += many ? 2 : 1;
            t = out;
            for (size_t n = 0; n + 1 < k.size(); ++n)
                if (!(t = r.into(t, k[n]))) return false;
            if (many) {
                const TomlValue* had = t->find(k.back());
                if (had && (had->kind != TomlValue::kArray || had->closed)) return r.fail("\"" + k.back() + "\" is no array of tables");
                if (!had) {
                    TomlValue a;
                    a.kind = TomlValue::kArray, a.line = r.line;
                    t->keys.push_back(k.back()), t->items.push_back(std::move(a));
                    had = &t->items.back();
                }
                TomlValue& a = t->items[static_cast<size_t>(had - t->items.data())];
                a.items.emplace_back();
                a.items.back().kind = TomlValue::kTable, a.items.back().line = r.line;
                t = &a.items.back();
                std::erase_if(said, [&](const auto& s) { return s.size() > k.size() && std::equal(k.begin(), k.end(), s.begin()); });  // (each of them has its own tables)
            } else {
                if (std::ranges::find(said, k) != said.end()) return r.fail("[" + k.back() + "] is given twice");
                if (!(t = r.into(t, k.back()))) return false;
                said.push_back(k);
            }
            if (!r.line_end()) return false;
        }
    };
    if (read()) return true;
    if (why) *why = r.why;
    if (at_line) *at_line = r.line;
    return false;
}

}  // namespace blit

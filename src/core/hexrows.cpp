#include "hexrows.hpp"

#include <cstdio>
#include <cstring>

namespace blit {

namespace {

int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

}  // namespace

std::string hex_row(std::string_view bytes, u64 offset) {
    char head[24];
    std::snprintf(head, sizeof head, "%08llx ", static_cast<unsigned long long>(offset));
    std::string out = head;
    static const char* const digits = "0123456789abcdef";
    for (size_t i = 0; i < 16; ++i) {
        if (i == 8) out += ' ';
        if (i < bytes.size()) {
            const u8 b = static_cast<u8>(bytes[i]);
            out += ' ';
            out += digits[b >> 4];
            out += digits[b & 15];
        } else {
            out += "   ";
        }
    }
    out += "  |";
    for (const char c : bytes) out += c >= 32 && c < 127 ? c : '.';
    out += '|';
    return out;
}

std::string hex_rows(std::string_view bytes, u64 base) {
    std::string out;
    out.reserve(bytes.size() / 16 * 78 + 80);
    for (size_t i = 0; i < bytes.size() || i == 0; i += 16) {
        out += hex_row(bytes.substr(i, std::min<size_t>(16, bytes.size() - std::min(i, bytes.size()))), base + i);
        out += '\n';
        if (bytes.empty()) break;
    }
    return out;
}

size_t hex_column(size_t i) { return 10 + 3 * i + (i >= 8 ? 1 : 0); }

bool hex_parse_row(std::string_view row, std::string* bytes) {
    size_t i = 0;
    while (i < row.size() && row[i] == ' ') ++i;
    const size_t from = i;
    while (i < row.size() && hexval(row[i]) >= 0) ++i;  // (its offset: four digits or more)
    if (i - from < 4) i = from;
    else if (i < row.size() && row[i] == ':') ++i;
    for (;;) {
        while (i < row.size() && (row[i] == ' ' || row[i] == '\t' || row[i] == '\r')) ++i;
        if (i >= row.size() || row[i] == '|') return true;
        if (i + 1 < row.size() && hexval(row[i]) >= 0 && hexval(row[i + 1]) >= 0 && (i + 2 >= row.size() || row[i + 2] == ' ' || row[i + 2] == '|' || row[i + 2] == '\r')) {
            *bytes += static_cast<char>(hexval(row[i]) * 16 + hexval(row[i + 1]));
            i += 2;
            continue;
        }
        return false;
    }
}

bool hex_parse(std::string_view rows, std::string* bytes, std::string* why) {
    bytes->clear();
    size_t line = 1;
    for (size_t i = 0; i < rows.size(); ++line) {
        const size_t e = rows.find('\n', i);
        const std::string_view row = rows.substr(i, e == std::string_view::npos ? std::string_view::npos : e - i);
        if (!hex_parse_row(row, bytes)) {
            if (why) *why = "row " + std::to_string(line) + " has something that is not a byte (two hex digits) before its \"|\"";
            return false;
        }
        if (e == std::string_view::npos) break;
        i = e + 1;
    }
    return true;
}

// ---------------------------------------------------------------- structs

namespace {

std::string strip_comments(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s.substr(i).starts_with("//")) {
            while (i < s.size() && s[i] != '\n') ++i;
            out += '\n';
        } else if (s.substr(i).starts_with("/*")) {
            const size_t e = s.find("*/", i + 2);
            i = e == std::string_view::npos ? s.size() : e + 1;
            out += ' ';
        } else {
            out += s[i];
        }
    }
    return out;
}

bool ident_char(char c) { return std::isalnum(static_cast<u8>(c)) || c == '_'; }

struct TypeInfo {
    const char* name;
    u32 size;
    char kind;
};
constexpr TypeInfo kTypes[] = {
    {"u8", 1, 'u'}, {"uint8_t", 1, 'u'}, {"unsigned char", 1, 'u'}, {"uchar", 1, 'u'}, {"byte", 1, 'u'}, {"bool", 1, 'u'}, {"_Bool", 1, 'u'},
    {"i8", 1, 'i'}, {"s8", 1, 'i'}, {"int8_t", 1, 'i'}, {"signed char", 1, 'i'}, {"char", 1, 'c'},
    {"u16", 2, 'u'}, {"uint16_t", 2, 'u'}, {"unsigned short", 2, 'u'}, {"unsigned short int", 2, 'u'}, {"ushort", 2, 'u'},
    {"i16", 2, 'i'}, {"s16", 2, 'i'}, {"int16_t", 2, 'i'}, {"short", 2, 'i'}, {"short int", 2, 'i'}, {"signed short", 2, 'i'},
    {"u32", 4, 'u'}, {"uint32_t", 4, 'u'}, {"unsigned", 4, 'u'}, {"unsigned int", 4, 'u'}, {"uint", 4, 'u'},
    {"i32", 4, 'i'}, {"s32", 4, 'i'}, {"int32_t", 4, 'i'}, {"int", 4, 'i'}, {"signed", 4, 'i'}, {"signed int", 4, 'i'},
    {"float", 4, 'f'}, {"f32", 4, 'f'},
    {"u64", 8, 'u'}, {"uint64_t", 8, 'u'}, {"unsigned long", 8, 'u'}, {"unsigned long long", 8, 'u'}, {"size_t", 8, 'u'}, {"uintptr_t", 8, 'u'},
    {"i64", 8, 'i'}, {"s64", 8, 'i'}, {"int64_t", 8, 'i'}, {"long", 8, 'i'}, {"long long", 8, 'i'}, {"signed long", 8, 'i'}, {"ssize_t", 8, 'i'}, {"intptr_t", 8, 'i'},
    {"double", 8, 'f'}, {"f64", 8, 'f'},
};

}  // namespace

std::string struct_find_regex(std::string_view name) {
    std::string n;
    for (const char c : name) {
        if (std::string_view(".[\\()*+?{|^$").contains(c)) n += '\\';
        n += c;
    }
    // ("struct NAME {" and "} NAME;", either over two lines or three.)
    return "(^|struct[[:space:]])[[:space:]]*" + n + "[[:space:]]*(\\{|$)|(^|\\})[[:space:]]*" + n + "[[:space:]]*(;|$)";
}

std::string_view struct_find(std::string_view text, std::string_view name) {
    // "struct NAME {" ... "};"
    for (size_t at = text.find(name); at != std::string_view::npos; at = text.find(name, at + 1)) {
        if ((at > 0 && ident_char(text[at - 1])) || (at + name.size() < text.size() && ident_char(text[at + name.size()]))) continue;
        // Before it, "struct"?
        size_t b = at;
        while (b > 0 && std::isspace(static_cast<u8>(text[b - 1]))) --b;
        size_t a = b;
        while (a > 0 && ident_char(text[a - 1])) --a;
        size_t after = at + name.size();
        while (after < text.size() && std::isspace(static_cast<u8>(text[after]))) ++after;
        if (text.substr(a, b - a) == "struct" && after < text.size() && text[after] == '{') {
            // (to its closing brace, and the ";" after what may follow it: "} __attribute__((packed));")
            int depth = 0;
            size_t close = after;
            for (; close < text.size(); ++close) {
                if (text[close] == '{') ++depth;
                else if (text[close] == '}' && --depth == 0) break;
            }
            if (close >= text.size()) continue;
            const size_t end = text.find(';', close);
            if (end == std::string_view::npos || end - close > 120) continue;
            return text.substr(a, end + 1 - a);
        }
        // "typedef struct [tag] { ... } NAME;"
        if (b > 0 && text[b - 1] == '}' && after < text.size() && text[after] == ';') {
            int depth = 0;
            size_t k = b;
            while (k-- > 0) {
                if (text[k] == '}') ++depth;
                else if (text[k] == '{' && --depth == 0) break;
            }
            if (k == static_cast<size_t>(-1)) continue;
            const size_t start = text.rfind("typedef", k);
            if (start == std::string_view::npos || k - start > 200) continue;
            return text.substr(start, after + 1 - start);
        }
    }
    return {};
}

bool struct_parse(std::string_view text, StructLayout* out, std::string* why) {
    *out = {};
    const std::string s = strip_comments(text);
    const size_t open = s.find('{'), close = s.rfind('}');
    if (open == std::string::npos || close == std::string::npos || close < open) return *why = "no { } with the fields in it", false;
    out->packed = s.find("packed") != std::string::npos || s.find("pack(1)") != std::string::npos;
    const std::string after = s.substr(close + 1);
    out->big_endian = after.find("big") != std::string::npos;
    // Its name: after "struct" before "{", or after "}" (a typedef's).
    {
        std::string head = s.substr(0, open), tail = after;
        auto last_word = [](const std::string& t) {
            std::string w, cur;
            for (const char c : t) {
                if (ident_char(c)) cur += c;
                else if (!cur.empty()) w = cur, cur.clear();
            }
            return cur.empty() ? w : cur;
        };
        std::string name;
        for (const char c : tail) {
            if (ident_char(c)) name += c;
            else if (!name.empty()) break;
        }
        if (name == "big" || name == "packed" || name == "__attribute__") name.clear();
        if (name.empty()) name = last_word(head);
        if (name == "struct" || name == "typedef" || name == "packed") name.clear();
        out->name = name;
    }
    const std::string body = s.substr(open + 1, close - open - 1);
    u64 off = 0, align = 1;
    size_t i = 0;
    while (i < body.size()) {
        const size_t semi = body.find(';', i);
        std::string decl = body.substr(i, semi == std::string::npos ? std::string::npos : semi - i);
        i = semi == std::string::npos ? body.size() : semi + 1;
        // (words, with "*" and [N] kept apart)
        std::vector<std::string> words;
        std::string cur;
        auto flush = [&] {
            if (!cur.empty()) words.push_back(cur), cur.clear();
        };
        for (size_t k = 0; k < decl.size(); ++k) {
            const char c = decl[k];
            if (ident_char(c)) {
                cur += c;
            } else if (c == '*' || c == ',' ) {
                flush();
                words.push_back(std::string(1, c));
            } else if (c == '[') {
                flush();
                const size_t e = decl.find(']', k);
                words.push_back(decl.substr(k, (e == std::string::npos ? decl.size() : e + 1) - k));
                k = e == std::string::npos ? decl.size() : e;
            } else if (c == ':') {
                return *why = "bit-fields are not laid out here", false;
            } else {
                flush();
            }
        }
        flush();
        std::erase_if(words, [](const std::string& w) { return w == "const" || w == "volatile" || w == "struct" || w == "__attribute__" || w == "packed" || w == "aligned"; });
        if (words.empty()) continue;
        // The type: the longest run of words at the front that names one.
        const TypeInfo* type = nullptr;
        size_t used = 0;
        for (size_t n = std::min<size_t>(4, words.size()); n > 0 && !type; --n) {
            std::string t;
            for (size_t k = 0; k < n; ++k) t += (k ? " " : "") + words[k];
            for (const TypeInfo& ti : kTypes)
                if (t == ti.name) type = &ti, used = n;
        }
        if (!type) return *why = "\"" + words[0] + "\" is not a type known here (u8 to u64, i8 to i64, the C types, float, double)", false;
        std::string type_name;
        for (size_t k = 0; k < used; ++k) type_name += (k ? " " : "") + words[k];
        // Each declarator: [*] name [N] [N] ..., between commas.
        for (size_t k = used; k < words.size();) {
            bool pointer = false;
            while (k < words.size() && words[k] == "*") pointer = true, ++k;
            if (k >= words.size()) break;
            StructField f;
            f.name = words[k++];
            f.type = type_name + (pointer ? " *" : "");
            f.size = pointer ? 8 : type->size;
            f.kind = pointer ? 'p' : type->kind;
            while (k < words.size() && words[k].front() == '[') {
                const u64 n = std::strtoull(words[k].c_str() + 1, nullptr, 0);
                if (n == 0) return *why = "the array " + f.name + "'s size is not a number", false;
                f.count = static_cast<u32>(std::min<u64>(f.count * n, 1u << 24));
                f.type += words[k];
                ++k;
            }
            if (!out->packed) {
                off = (off + f.size - 1) / f.size * f.size;
                align = std::max<u64>(align, f.size);
            }
            f.offset = off;
            off += static_cast<u64>(f.size) * f.count;
            out->fields.push_back(std::move(f));
            if (k < words.size() && words[k] == ",") ++k;
        }
    }
    if (out->fields.empty()) return *why = "no fields", false;
    out->size = out->packed ? off : (off + align - 1) / align * align;
    return true;
}

std::string struct_value(const StructField& f, const u8* p, bool big) {
    auto one = [&](const u8* q) {
        u64 v = 0;
        for (u32 k = 0; k < f.size; ++k) v |= static_cast<u64>(q[big ? f.size - 1 - k : k]) << (8 * k);
        char b[96];
        if (f.kind == 'f') {
            if (f.size == 4) {
                const u32 bits = static_cast<u32>(v);
                float x;
                std::memcpy(&x, &bits, 4);
                std::snprintf(b, sizeof b, "%g", static_cast<double>(x));
            } else {
                double x;
                std::memcpy(&x, &v, 8);
                std::snprintf(b, sizeof b, "%g", x);
            }
            return std::string(b);
        }
        if (f.kind == 'i') {
            const u32 bits = f.size * 8;
            const i64 sv = bits == 64 ? static_cast<i64>(v) : (v & (1ull << (bits - 1))) ? static_cast<i64>(v) - static_cast<i64>(1ull << bits) : static_cast<i64>(v);
            std::snprintf(b, sizeof b, "%lld (0x%0*llx)", static_cast<long long>(sv), static_cast<int>(f.size * 2), static_cast<unsigned long long>(v));
            return std::string(b);
        }
        if (f.kind == 'c') {
            if (v >= 32 && v < 127) std::snprintf(b, sizeof b, "'%c' (0x%02llx)", static_cast<char>(v), static_cast<unsigned long long>(v));
            else std::snprintf(b, sizeof b, "0x%02llx", static_cast<unsigned long long>(v));
            return std::string(b);
        }
        std::snprintf(b, sizeof b, "0x%0*llx (%llu)", static_cast<int>(f.size * 2), static_cast<unsigned long long>(v), static_cast<unsigned long long>(v));
        return std::string(b);
    };
    if (f.count == 1) return one(p);
    if (f.kind == 'c') {  // a char array: as a string, up to its first NUL
        std::string out = "\"";
        for (u32 k = 0; k < f.count && p[k]; ++k) out += p[k] >= 32 && p[k] < 127 ? static_cast<char>(p[k]) : '.';
        return out + "\"";
    }
    std::string out = "{";
    for (u32 k = 0; k < f.count && k < 8; ++k) out += (k ? ", " : "") + one(p + static_cast<u64>(k) * f.size);
    return out + (f.count > 8 ? ", \xE2\x80\xA6}" : "}");
}

}  // namespace blit

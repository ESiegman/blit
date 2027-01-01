#include "hexrows.hpp"
#include "codetext.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <iterator>

#include "amount.hpp"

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

bool ident_char(char c) { return std::isalnum(static_cast<u8>(c)) || c == '_'; }

struct TypeInfo {
    const char* name;
    u32 size;  // (kInt, kWord: the machine's int's, and its pointer's)
    char kind;
};
constexpr u32 kInt = 100, kWord = 101;
constexpr TypeInfo kTypes[] = {
    {"u8", 1, 'u'}, {"uint8_t", 1, 'u'}, {"uchar", 1, 'u'}, {"byte", 1, 'u'}, {"bool", 1, 'u'}, {"_Bool", 1, 'u'},
    {"i8", 1, 'i'}, {"s8", 1, 'i'}, {"int8_t", 1, 'i'},
    {"u16", 2, 'u'}, {"uint16_t", 2, 'u'}, {"ushort", 2, 'u'},
    {"i16", 2, 'i'}, {"s16", 2, 'i'}, {"int16_t", 2, 'i'},
    {"u32", 4, 'u'}, {"uint32_t", 4, 'u'}, {"uint", kInt, 'u'},
    {"i32", 4, 'i'}, {"s32", 4, 'i'}, {"int32_t", 4, 'i'},
    {"float", 4, 'f'}, {"f32", 4, 'f'},
    {"u64", 8, 'u'}, {"uint64_t", 8, 'u'}, {"size_t", kWord, 'u'}, {"uintptr_t", kWord, 'u'},
    {"i64", 8, 'i'}, {"s64", 8, 'i'}, {"int64_t", 8, 'i'}, {"ssize_t", kWord, 'i'}, {"intptr_t", kWord, 'i'},
    {"f64", 8, 'f'},
};

// A type at the front of a declaration's words: one of kTypes, or C's own
// words in any order they may be written in ("unsigned long int", "long
// unsigned int"). How many words it is; 0: none known here.
size_t type_words(const std::vector<std::string>& words, const StructAbi& abi, TypeInfo* type) {
    for (const TypeInfo& t : kTypes)
        if (words[0] == t.name) {
            *type = t;
            if (t.size == kInt) type->size = abi.integer;
            if (t.size == kWord) type->size = abi.pointer;
            return 1;
        }
    size_t n = 0;
    int longs = 0;
    bool is_unsigned = false, is_signed = false, is_short = false, is_char = false, is_double = false;
    for (; n < words.size(); ++n) {
        const std::string& w = words[n];
        if (w == "unsigned") is_unsigned = true;
        else if (w == "signed") is_signed = true;
        else if (w == "long") ++longs;
        else if (w == "short") is_short = true;
        else if (w == "char") is_char = true;
        else if (w == "double") is_double = true;
        else if (w != "int") break;
    }
    if (is_double && longs) return 0;  // (a long double: as many bytes as the machine likes)
    const char kind = is_unsigned ? 'u' : 'i';
    if (is_double) *type = {"double", abi.real, 'f'};
    else if (is_char) *type = {"char", 1, is_unsigned || is_signed ? kind : 'c'};
    else *type = {"int", is_short ? 2u : longs > 1 ? 8u : longs ? abi.longs : abi.integer, kind};
    return n;
}

// "__attribute__((...))" and "__packed" taken out of a declaration: whether
// they say it is packed.
bool take_attributes(std::string* s) {
    bool packed = false;
    std::string out;
    for (size_t i = 0; i < s->size();) {
        if (!ident_char((*s)[i])) {
            out += (*s)[i++];
            continue;
        }
        size_t e = i;
        while (e < s->size() && ident_char((*s)[e])) ++e;
        const std::string word = s->substr(i, e - i);
        i = e;
        if (word == "__packed") {
            packed = true;
        } else if (word == "__attribute__" || word == "__attribute") {
            while (e < s->size() && std::isspace(static_cast<u8>((*s)[e]))) ++e;
            if (e >= s->size() || (*s)[e] != '(') continue;
            int depth = 0;
            for (i = e; i < s->size();) {
                const char c = (*s)[i++];
                if (c == '(') ++depth;
                else if (c == ')' && --depth == 0) break;
            }
            for (const char* p : {"(packed", "__packed__", ",packed", " packed"})
                if (s->substr(e, i - e).find(p) != std::string::npos) packed = true;
            out += ' ';
        } else {
            out += word;
        }
    }
    *s = std::move(out);
    return packed;
}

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

StructAbi struct_abi(std::string_view head) {
    if (head.size() < 20 || !head.starts_with("\x7f" "ELF")) return {};
    const auto at = [&](size_t i) { return static_cast<unsigned>(static_cast<u8>(head[i])); };
    const unsigned machine = at(5) == 2 ? at(18) << 8 | at(19) : at(19) << 8 | at(18);
    if (at(4) != 1) return {};
    switch (machine) {
        case 3: return {4, 4, 4, 8, 4};    // i386: System V's ABI aligns a double and a long long to 4
        case 83: return {2, 4, 2, 4, 1};   // AVR
        case 105: return {2, 4, 2, 8, 2};  // MSP430
        default: return {4, 4, 4, 8, 8};
    }
}

std::string struct_words(std::string* name) {
    std::string out;
    const auto trimmed = [&] {
        while (!name->empty() && name->back() == ' ') name->pop_back();
    };
    trimmed();
    for (bool more = true; more;) {
        more = false;
        for (const std::string_view w : {" big", " packed", " 32", " 64"})
            if (name->ends_with(w)) {
                name->resize(name->size() - w.size());
                trimmed();
                out += w;
                more = true;
            }
    }
    return out;
}

std::string StructLayout::said() const { return std::to_string(size) + " bytes" + (packed ? ", packed" : "") + (big_endian ? ", big-endian" : "") + (bits != 64 ? ", " + std::to_string(bits) + "-bit" : ""); }

bool struct_parse(std::string_view text, StructLayout* out, std::string* why, StructAbi abi) {
    *out = {};
    const std::string s = code_uncommented(text, code_style("cpp"));
    const size_t open = s.find('{'), close = s.rfind('}');
    if (open == std::string::npos || close == std::string::npos || close < open) return *why = "no { } with the fields in it", false;
    // What is said of it, before its "{" and after its "}" (never a field's
    // name): "packed", "big", "32" and "64" are words of their own there,
    // after the name that a typedef gives it.
    std::string head = s.substr(0, open), tail = s.substr(close + 1);
    const bool said_before = take_attributes(&head), said_after = take_attributes(&tail);
    out->packed = said_before || said_after || head.find("pack(1)") != std::string::npos || tail.find("pack(1)") != std::string::npos;
    std::string typedef_name;
    {
        const auto words_of = [](const std::string& t) {
            std::vector<std::string> words(1);
            for (const char c : t) {
                if (ident_char(c)) words.back() += c;
                else if (!words.back().empty()) words.emplace_back();
            }
            if (words.back().empty()) words.pop_back();
            return words;
        };
        const std::vector<std::string> before = words_of(head), after = words_of(tail);
        out->packed = out->packed || (!before.empty() && before.back() == "packed");  // ("struct packed { ... }")
        const size_t named = std::ranges::contains(before, std::string("typedef")) && !after.empty() ? 1 : 0;
        if (named) typedef_name = after.front();
        for (size_t k = named; k < after.size(); ++k) {
            if (after[k] == "big") out->big_endian = true;
            if (after[k] == "packed") out->packed = true;
            if (after[k] == "32" && abi.pointer != 4) abi = {4, 4, 4, 8, 8};
            if (after[k] == "64") abi = {};
        }
    }
    // Its name: after "struct" before "{", or after "}" (a typedef's).
    {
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
        if (typedef_name.empty() && (name == "big" || name == "packed" || name == "32" || name == "64")) name.clear();
        if (name.empty()) name = last_word(head);
        if (name == "struct" || name == "typedef" || name == "packed") name.clear();
        out->name = name;
    }
    out->bits = abi.pointer * 8;
    const std::string body = s.substr(open + 1, close - open - 1);
    u64 off = 0, align = 1;  // (off in bits: a bit-field may end inside a byte)
    size_t i = 0;
    while (i < body.size()) {
        const size_t semi = body.find(';', i);
        std::string decl = body.substr(i, semi == std::string::npos ? std::string::npos : semi - i);
        i = semi == std::string::npos ? body.size() : semi + 1;
        const bool packed = take_attributes(&decl) || out->packed;  // (a field may be, on its own)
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
            } else if (c == '*' || c == ',' || c == ':') {
                flush();
                words.push_back(std::string(1, c));
            } else if (c == '[') {
                flush();
                const size_t e = decl.find(']', k);
                words.push_back(decl.substr(k, (e == std::string::npos ? decl.size() : e + 1) - k));
                k = e == std::string::npos ? decl.size() : e;
            } else {
                flush();
            }
        }
        flush();
        std::erase_if(words, [](const std::string& w) { return w == "const" || w == "volatile" || w == "struct"; });
        if (words.empty()) continue;
        // The type: the words at the front that name one.
        TypeInfo type{};
        const size_t used = type_words(words, abi, &type);
        if (!used) return *why = "\"" + words[0] + "\" is not a type known here (u8 to u64, i8 to i64, the C types, float, double)", false;
        std::string type_name;
        for (size_t k = 0; k < used; ++k) type_name += (k ? " " : "") + words[k];
        // Each declarator: [*] name [N] [N] ..., between commas.
        for (size_t k = used; k < words.size();) {
            bool pointer = false;
            while (k < words.size() && words[k] == "*") pointer = true, ++k;
            if (k >= words.size()) break;
            StructField f;
            if (words[k] != ":") f.name = words[k++];
            if (k < words.size() && words[k] == ":") {
                if (pointer || type.kind == 'f') return *why = "the bit-field " + f.name + " is not of an integer type", false;
                const std::string wide = ++k < words.size() ? words[k++] : std::string();
                char* end = nullptr;
                const u64 n = std::strtoull(wide.c_str(), &end, 0);
                if (wide.empty() || *end) return *why = "the bit-field " + f.name + "'s width is not a number", false;
                if (n > type.size * 8 || (n == 0 && !f.name.empty())) return *why = "the bit-field " + f.name + " cannot have " + wide + " bits", false;
                // (Packed: right after the one before. Else in no more units of
                // its type's alignment than the type has; one of no bits ends
                // the unit. One with no name takes room and aligns nothing.)
                const u64 unit = u64{std::min(type.size, abi.align)} * 8;
                if (n == 0 || (!packed && (off % unit + n + unit - 1) / unit > type.size * 8 / unit)) off = (off + unit - 1) / unit * unit;
                if (!f.name.empty()) {
                    if (!packed) align = std::max(align, unit / 8);
                    f.type = type_name + ":" + wide;
                    f.size = type.size, f.kind = type.kind;
                    f.offset = off / 8, f.bit = static_cast<u32>(off % 8), f.bits = static_cast<u32>(n);
                    out->fields.push_back(std::move(f));
                }
                off += n;
                if (k < words.size() && words[k] == ",") ++k;
                continue;
            }
            f.type = type_name + (pointer ? " *" : "");
            f.size = pointer ? abi.pointer : type.size;
            f.kind = pointer ? 'p' : type.kind;
            while (k < words.size() && words[k].front() == '[') {
                const u64 n = std::strtoull(words[k].c_str() + 1, nullptr, 0);
                if (n == 0) return *why = "the array " + f.name + "'s size is not a number", false;
                f.count = static_cast<u32>(std::min<u64>(f.count * n, 1u << 24));
                f.type += words[k];
                ++k;
            }
            u64 at = (off + 7) / 8;
            if (!packed) {
                const u64 to = std::min(f.size, abi.align);
                at = (at + to - 1) / to * to;
                align = std::max(align, to);
            }
            f.offset = at;
            off = (at + f.bytes()) * 8;
            out->fields.push_back(std::move(f));
            if (k < words.size() && words[k] == ",") ++k;
        }
    }
    if (out->fields.empty()) return *why = "no fields", false;
    out->size = (off + 7) / 8;
    if (!out->packed) out->size = (out->size + align - 1) / align * align;
    return true;
}

std::string struct_value(const StructField& f, const u8* p, bool big) {
    const u32 wide = f.bits ? f.bits : f.size * 8;
    const int digits = static_cast<int>((wide + 3) / 4);
    auto one = [&](const u8* q) {
        u64 v = 0;
        if (f.bits)
            for (u32 k = 0; k < f.bits; ++k) {
                const u32 b = f.bit + k;
                if (big) v = v << 1 | (q[b / 8] >> (7 - b % 8) & 1u);
                else v |= static_cast<u64>(q[b / 8] >> (b % 8) & 1u) << k;
            }
        else
            for (u32 k = 0; k < f.size; ++k) v |= static_cast<u64>(q[big ? f.size - 1 - k : k]) << (8 * k);
        char b[96];
        if (f.kind == 'f') {
            if (f.size == 4) {
                const u32 bits = static_cast<u32>(v);
                float x;
                std::memcpy(&x, &bits, 4);
                return shortest_text(x);
            }
            double x;
            std::memcpy(&x, &v, 8);
            return shortest_text(x);
        }
        if (f.kind == 'i') {
            const u32 bits = wide;
            const i64 sv = bits == 64 ? static_cast<i64>(v) : (v & (1ull << (bits - 1))) ? static_cast<i64>(v) - static_cast<i64>(1ull << bits) : static_cast<i64>(v);
            std::snprintf(b, sizeof b, "%lld (0x%0*llx)", static_cast<long long>(sv), digits, static_cast<unsigned long long>(v));
            return std::string(b);
        }
        if (f.kind == 'c') {
            if (v >= 32 && v < 127) std::snprintf(b, sizeof b, "'%c' (0x%02llx)", static_cast<char>(v), static_cast<unsigned long long>(v));
            else std::snprintf(b, sizeof b, "0x%02llx", static_cast<unsigned long long>(v));
            return std::string(b);
        }
        std::snprintf(b, sizeof b, "0x%0*llx (%llu)", digits, static_cast<unsigned long long>(v), static_cast<unsigned long long>(v));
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

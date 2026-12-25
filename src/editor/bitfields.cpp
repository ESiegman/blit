#include "bitfields.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <map>

#include "calc.hpp"
#include "strutil.hpp"
#include "svd.hpp"

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '\''; }

int digit_of(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Digits in a base, separators (sep) passed over: false where one is not a digit of it, or there are none.
bool read_digits(std::string_view s, int base, char sep, u64* value, size_t* count, bool* upper, bool* grouped) {
    u64 v = 0;
    size_t n = 0;
    for (const char c : s) {
        if (c == sep) {
            *grouped = true;
            continue;
        }
        const int d = digit_of(c);
        if (d < 0 || d >= base) return false;
        if (c >= 'A' && c <= 'F') *upper = true;
        v = v * static_cast<u64>(base) + static_cast<u64>(d);
        ++n;
    }
    *value = v;
    *count = n;
    return n > 0;
}

std::string_view trim(std::string_view s) { return str_trim(s, kIsSpace); }

// All of s as a decimal number (false: something else in it, or too large).
bool plain_number(std::string_view s, u32* out) {
    const auto [end, err] = std::from_chars(s.data(), s.data() + s.size(), *out);
    return err == std::errc{} && end == s.data() + s.size();
}

bool ident_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// The identifier that ends s (after trailing spaces), and s before it.
std::string_view last_ident(std::string_view s, std::string_view* rest) {
    s = trim(s);
    size_t i = s.size();
    while (i > 0 && ident_char(s[i - 1])) --i;
    if (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) return *rest = s, std::string_view{};
    *rest = s.substr(0, i);
    return s.substr(i);
}

// "A->B" or "A.B" ending s: A and B.
bool member_at_end(std::string_view s, std::string* a, std::string* b) {
    std::string_view rest;
    const std::string_view reg = last_ident(s, &rest);
    if (reg.empty()) return false;
    rest = trim(rest);
    if (rest.ends_with("->")) rest.remove_suffix(2);
    else if (rest.ends_with(".")) rest.remove_suffix(1);
    else return false;
    const std::string_view periph = last_ident(rest, &rest);
    if (periph.empty()) return false;
    *a = std::string(periph);
    *b = std::string(reg);
    return true;
}

}  // namespace

bool literal_at(std::string_view line, size_t col, bool verilog, Literal* out) {
    col = std::min(col, line.size());
    if ((col == line.size() || !word_char(line[col])) && col > 0 && word_char(line[col - 1])) --col;  // (just after it)
    if (col >= line.size() || !word_char(line[col])) return false;
    size_t a = col, z = col;
    while (a > 0 && word_char(line[a - 1])) --a;
    while (z < line.size() && word_char(line[z])) ++z;
    // (C's char literal 'x' and Verilog's '{...} are no numbers: a quote alone at the start of C's is not one.)
    std::string_view tok = line.substr(a, z - a);
    Literal l;
    l.begin = a, l.end = z;
    l.verilog = verilog;
    bool upper = false, grouped = false;
    if (verilog) {
        const size_t q = tok.find('\'');
        if (q == std::string_view::npos) {
            if (!std::isdigit(static_cast<unsigned char>(tok[0]))) return false;
            l.base = 10;
            if (!read_digits(tok, 10, '_', &l.value, &l.digits, &upper, &grouped)) return false;
        } else {
            std::string_view size = tok.substr(0, q), rest = tok.substr(q + 1);
            if (!size.empty() && !plain_number(size, &l.size)) return false;
            std::string pre(tok.substr(0, q + 1));
            if (!rest.empty() && (rest[0] == 's' || rest[0] == 'S')) pre += rest[0], rest.remove_prefix(1);
            if (rest.empty()) return false;
            const char b = static_cast<char>(std::tolower(static_cast<unsigned char>(rest[0])));
            l.base = b == 'h' ? 16 : b == 'b' ? 2 : b == 'd' ? 10 : b == 'o' ? 8 : 0;
            if (!l.base) return false;
            pre += rest[0];
            l.prefix = pre;
            if (!read_digits(rest.substr(1), l.base, '_', &l.value, &l.digits, &upper, &grouped)) return false;
        }
    } else {
        if (!std::isdigit(static_cast<unsigned char>(tok[0]))) return false;
        size_t s = tok.size();
        while (s > 0 && (tok[s - 1] == 'u' || tok[s - 1] == 'U' || tok[s - 1] == 'l' || tok[s - 1] == 'L')) --s;
        l.suffix = std::string(tok.substr(s));
        std::string_view body = tok.substr(0, s);
        if (body.size() > 2 && body[0] == '0' && (body[1] == 'x' || body[1] == 'X')) {
            l.base = 16, l.prefix = std::string(body.substr(0, 2));
            upper = body[1] == 'X';
            body.remove_prefix(2);
        } else if (body.size() > 2 && body[0] == '0' && (body[1] == 'b' || body[1] == 'B')) {
            l.base = 2, l.prefix = std::string(body.substr(0, 2));
            body.remove_prefix(2);
        } else if (body.size() > 1 && body[0] == '0') {
            l.base = 8, l.prefix = "0";
            body.remove_prefix(1);
        } else {
            l.base = 10;
        }
        if (!read_digits(body, l.base, '\'', &l.value, &l.digits, &upper, &grouped)) return false;
    }
    l.upper = upper;
    l.grouped = grouped;
    *out = std::move(l);
    return true;
}

std::string literal_text(const Literal& lit, u64 value) {
    static const char kLow[] = "0123456789abcdef", kHigh[] = "0123456789ABCDEF";
    const char* dig = lit.upper ? kHigh : kLow;
    std::string d;
    if (value == 0) d = "0";
    for (u64 v = value; v; v /= static_cast<u64>(lit.base)) d.insert(d.begin(), dig[v % static_cast<u64>(lit.base)]);
    if (lit.base != 10 && d.size() < lit.digits) d.insert(0, lit.digits - d.size(), '0');
    if (lit.grouped && lit.base != 10) {  // (in fours from the right, with its separator)
        const char sep = lit.verilog ? '_' : '\'';
        std::string g;
        for (size_t i = 0; i < d.size(); ++i) {
            if (i && (d.size() - i) % 4 == 0) g += sep;
            g += d[i];
        }
        d = g;
    }
    if (lit.base == 8 && !lit.verilog) return "0" + d + lit.suffix;
    return lit.prefix + d + lit.suffix;
}

bool c_register_target(std::string_view before, std::string* periph, std::string* reg) {
    std::string_view s = trim(before);
    if (s.ends_with("=") && !s.ends_with("==") && !s.ends_with("<=") && !s.ends_with(">=") && !s.ends_with("!=")) {
        s.remove_suffix(1);
        if (!s.empty() && (s.back() == '|' || s.back() == '&' || s.back() == '^')) s.remove_suffix(1);
        return member_at_end(s, periph, reg);
    }
    if (s.ends_with(",") || s.ends_with("(")) {
        // (WRITE_REG(P->R, x), SET_BIT, CLEAR_BIT, MODIFY_REG(P->R, clear, set): the register is the first argument.)
        const size_t open = s.rfind('(');
        if (open == std::string_view::npos) return false;
        std::string_view rest;
        const std::string_view macro = last_ident(s.substr(0, open), &rest);
        if (macro != "WRITE_REG" && macro != "SET_BIT" && macro != "CLEAR_BIT" && macro != "MODIFY_REG") return false;
        const std::string_view args = s.substr(open + 1);
        const size_t comma = args.find(',');
        if (comma == std::string_view::npos) return false;
        return member_at_end(args.substr(0, comma), periph, reg);
    }
    return false;
}

bool svd_fields(const Svd& svd, const std::string& periph, const std::string& reg, std::vector<BitField>* out, u32* size, std::string* why) {
    if (!svd.peripheral(periph)) return *why = "The SVD (" + svd.device + ") has no peripheral " + periph, false;
    const SvdRegister* r = svd.reg(periph, reg);
    if (!r) return *why = periph + " has no register " + reg + " in the SVD", false;
    if (r->fields.empty()) return *why = periph + "->" + reg + " has no fields in the SVD", false;
    out->clear();
    for (const SvdField& f : r->fields) {
        BitField b;
        b.name = f.name;
        b.description = f.description;
        b.lsb = f.lsb;
        b.width = f.width;
        for (const SvdValue& v : f.values) b.values.emplace_back(v.name, v.value);
        out->push_back(std::move(b));
    }
    std::ranges::sort(*out, [](const BitField& x, const BitField& y) { return x.lsb > y.lsb; });
    *size = r->size;
    return true;
}

namespace {

// The text without its comments.
std::string uncommented(std::string_view t) {
    std::string out;
    out.reserve(t.size());
    for (size_t i = 0; i < t.size();) {
        if (t.compare(i, 2, "//") == 0) {
            while (i < t.size() && t[i] != '\n') ++i;
        } else if (t.compare(i, 2, "/*") == 0) {
            const size_t e = t.find("*/", i + 2);
            i = e == std::string_view::npos ? t.size() : e + 2;
            out += ' ';
        } else {
            out += t[i++];
        }
    }
    return out;
}

constexpr u32 kWidest = 1u << 20;  // (a range past this is a mistake, or meant to overflow)

// "[A:B]" at the start of s (spaces before it passed): its width; 0 if not plain numbers. s moved past it.
u32 range_width(std::string_view& s, bool* plain) {
    s = trim(s);
    *plain = true;
    if (s.empty() || s[0] != '[') return 1;
    const size_t close = s.find(']');
    if (close == std::string_view::npos) return *plain = false, 0;
    const std::string_view in = s.substr(1, close - 1);
    s.remove_prefix(close + 1);
    const size_t colon = in.find(':');
    if (colon == std::string_view::npos) return *plain = false, 0;
    const std::string_view hi = trim(in.substr(0, colon)), lo = trim(in.substr(colon + 1));
    u32 a = 0, b = 0;
    if (!plain_number(hi, &a) || !plain_number(lo, &b) || std::max(a, b) >= kWidest) return *plain = false, 0;
    return (a > b ? a - b : b - a) + 1;
}

// A built-in type's width with no range after it (0: not one).
u32 type_width(std::string_view type) {
    static constexpr std::pair<std::string_view, u32> kTypes[] = {{"logic", 1}, {"bit", 1}, {"reg", 1}, {"byte", 8}, {"shortint", 16}, {"int", 32}, {"integer", 32}, {"longint", 64}, {"time", 64}};
    for (const auto& [name, width] : kTypes)
        if (type == name) return width;
    return 0;
}

// Its word at the front, taken off (none: "").
std::string_view first_word(std::string_view& s) {
    s = trim(s);
    size_t n = 0;
    while (n < s.size() && ident_char(s[n])) ++n;
    const std::string_view word = s.substr(0, n);
    s.remove_prefix(n);
    return word;
}

// "signed" or "unsigned" at the front taken off.
void pass_sign(std::string_view& s) {
    std::string_view rest = s;
    if (const std::string_view w = first_word(rest); w == "signed" || w == "unsigned") s = rest;
}

std::vector<std::string_view> words(std::string_view s) {
    std::vector<std::string_view> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && !ident_char(s[i])) ++i;
        const size_t a = i;
        while (i < s.size() && ident_char(s[i])) ++i;
        if (i > a) out.push_back(s.substr(a, i - a));
    }
    return out;
}

}  // namespace

std::vector<PackedStruct> packed_structs(std::string_view text) {
    const std::string t = uncommented(text);
    std::vector<PackedStruct> out;
    struct Known {
        u32 width;
        std::vector<std::pair<std::string, u64>> values;
    };
    std::map<std::string, Known, std::less<>> known;  // (types declared before: their width, an enum's values)
    for (size_t at = t.find("typedef"); at != std::string::npos; at = t.find("typedef", at + 7)) {
        if (at > 0 && ident_char(t[at - 1])) continue;
        const size_t open = t.find('{', at), close = open == std::string::npos ? open : t.find('}', open);
        const size_t semi = close == std::string::npos ? close : t.find(';', close);
        if (semi == std::string::npos) break;
        const std::string_view head = std::string_view(t).substr(at + 7, open - at - 7), body = std::string_view(t).substr(open + 1, close - open - 1);
        const std::string_view name = trim(std::string_view(t).substr(close + 1, semi - close - 1));
        if (name.empty() || !std::ranges::all_of(name, ident_char)) continue;
        const std::vector<std::string_view> hw = words(head);
        if (!hw.empty() && hw[0] == "enum") {  // typedef enum logic [N:0] { A, B = 2, ... } NAME;
            std::string_view r = head.substr(head.find("enum") + 4);
            const std::string_view type = first_word(r);  // (none: an int, or as wide as its range says)
            const auto named = known.find(type);
            u32 width = type.empty() ? 32 : named != known.end() ? named->second.width : type_width(type);
            if (!width) continue;  // (a type not seen: its width is not known)
            pass_sign(r);
            if (r = trim(r); r.starts_with("[")) {
                bool plain = true;
                width = range_width(r, &plain);
                if (!plain) continue;
            }
            Known k{width, {}};
            // (A value that cannot be worked out here, a parameter's say: its
            // name is left out, and those counted on from it.)
            u64 next = 0;
            bool counted = true;
            CalcScope before;
            const u64 mask = width >= 64 ? ~u64{0} : (u64{1} << width) - 1;
            size_t i = 0;
            while (i <= body.size()) {
                const size_t comma = std::min(body.find(',', i), body.size());
                const std::string_view item = trim(body.substr(i, comma - i));
                i = comma + 1;
                if (item.empty()) continue;
                const size_t eq = item.find('=');
                std::string_view nm = trim(item.substr(0, eq));
                if (eq != std::string_view::npos) {
                    CalcValue v;
                    std::string why;
                    counted = calc_eval(trim(item.substr(eq + 1)), &v, &why, &before) && !v.is_float;
                    if (counted) next = static_cast<u64>(v.i) & mask;
                }
                if (!std::ranges::all_of(nm, ident_char)) counted = false;  // (NAME[4]: four names)
                if (!counted) continue;
                before.names.emplace_back(nm, CalcValue{false, static_cast<i64>(next), 0});
                k.values.emplace_back(std::string(nm), next++ & mask);
            }
            known[std::string(name)] = std::move(k);
            continue;
        }
        if (hw.size() < 2 || hw[0] != "struct" || hw[1] != "packed") continue;
        PackedStruct ps;
        ps.name = std::string(name);
        bool ok = true;
        struct Decl {
            std::string name;
            u32 width;
            const Known* type;
        };
        std::vector<Decl> decls;
        size_t i = 0;
        while (ok && i < body.size()) {
            const size_t end = std::min(body.find(';', i), body.size());
            std::string_view d = trim(body.substr(i, end - i));
            i = end + 1;
            if (d.empty()) continue;
            size_t tw = 0;
            while (tw < d.size() && ident_char(d[tw])) ++tw;
            const std::string_view type = d.substr(0, tw);
            d.remove_prefix(tw);
            pass_sign(d);
            u32 each = 1;
            const Known* k = nullptr;
            if (type == "logic" || type == "bit" || type == "reg") {
                bool plain = true;
                each = range_width(d, &plain);
                ok = plain;
            } else if (const u32 whole = type_width(type)) {
                each = whole;
                if (trim(d).starts_with("[")) ok = false;  // (an array of them: not taken apart)
            } else if (const auto it = known.find(type); it != known.end()) {
                k = &it->second;
                each = k->width;
                if (trim(d).starts_with("[")) ok = false;  // (an array of them: not taken apart)
            } else {
                ok = false;
            }
            for (const std::string_view n : words(d)) decls.push_back({std::string(n), each, k});
        }
        if (!ok || decls.empty()) continue;
        u64 sum = 0;
        for (const Decl& d : decls) sum += d.width;
        if (sum > 64) continue;
        const u32 total = static_cast<u32>(sum);
        u32 lsb = total;
        for (const Decl& d : decls) {
            lsb -= d.width;
            BitField f;
            f.name = d.name;
            f.lsb = lsb;
            f.width = d.width;
            if (d.type) f.values = d.type->values;
            ps.fields.push_back(std::move(f));
        }
        ps.width = total;
        known[ps.name] = Known{total, {}};
        out.push_back(std::move(ps));
    }
    return out;
}

std::string verilog_target(std::string_view before) {
    std::string_view s = trim(before);
    std::string_view rest;
    if (s.ends_with("'(")) return std::string(last_ident(s.substr(0, s.size() - 2), &rest));
    if (!s.ends_with("=") || s.ends_with("==") || s.ends_with("<=") || s.ends_with(">=") || s.ends_with("!=")) return {};
    s.remove_suffix(1);
    const std::string_view var = last_ident(s, &rest);
    if (var.empty()) return {};
    const std::string_view type = last_ident(rest, &rest);
    if (type.empty() || type == "assign" || type == "localparam" || type == "parameter" || type == "logic" || type == "wire" || type == "reg" || type == "bit") return {};
    return std::string(type);
}

std::vector<std::string> field_rows(const std::vector<BitField>& fields, u64 value) {
    std::vector<std::string> out;
    for (const BitField& f : fields) {
        const u64 v = f.get(value);
        std::string row = f.name + " [" + (f.width == 1 ? std::to_string(f.lsb) : std::to_string(f.lsb + f.width - 1) + ":" + std::to_string(f.lsb)) + "] = ";
        char buf[32];
        std::snprintf(buf, sizeof buf, f.width >= 5 ? "0x%llX" : "%llu", static_cast<unsigned long long>(v));
        row += buf;
        for (const auto& [n, nv] : f.values)
            if (nv == v) {
                row += " (" + n + ")";
                break;
            }
        std::string desc = f.description.substr(0, f.description.find('\n'));
        if (desc.size() > 60) desc = desc.substr(0, 57) + "...";
        if (!desc.empty()) row += "  " + desc;
        out.push_back(std::move(row));
    }
    return out;
}

}  // namespace blit

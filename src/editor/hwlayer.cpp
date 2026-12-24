#include "hwlayer.hpp"

#include <algorithm>
#include <cctype>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <set>
#include <utility>

#include "strutil.hpp"

namespace blit {

bool HwType::operator==(const HwType& o) const { return kind == o.kind && names == o.names && fields == o.fields; }
bool HwParam::operator==(const HwParam& o) const { return name == o.name && type == o.type && way == o.way && many == o.many; }

namespace {

// ---------------------------------------------------------------- C, as the preprocessor leaves it

struct Token {
    enum Kind : u8 { kName, kNumber, kString, kMark, kEnd };
    Kind kind = kEnd;
    std::string_view text;
    u32 file = 0, line = 0;
};

bool ident(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }

std::vector<Token> tokens_of(std::string_view s, std::vector<std::string>* files) {
    std::vector<Token> out;
    files->assign(1, "");
    u32 file = 0, line = 1;
    bool fresh = true;  // (nothing on the line yet)
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == '\n') {
            ++line, ++i, fresh = true;
        } else if (std::isspace(static_cast<unsigned char>(c)) || c == '\\') {
            ++i;
        } else if (c == '#' && fresh) {  // (# 12 "path" 1 3, #line 12 "path", #pragma)
            const size_t end = std::min(s.find('\n', i), s.size());
            std::string_view l = str_trim(s.substr(i + 1, end - i - 1));
            if (l.starts_with("line")) l = str_trim(l.substr(4));
            if (!l.empty() && std::isdigit(static_cast<unsigned char>(l[0]))) {
                line = static_cast<u32>(std::strtoul(std::string(l.substr(0, 12)).c_str(), nullptr, 10)) - 1;  // (the next line's)
                const size_t a = l.find('"'), b = l.rfind('"');
                if (a != std::string_view::npos && b > a) {
                    const std::string name(l.substr(a + 1, b - a - 1));
                    const auto at = std::ranges::find(*files, name);
                    file = static_cast<u32>(at - files->begin());
                    if (at == files->end()) files->push_back(name);
                }
            }
            i = end;
        } else if (s.substr(i, 2) == "//") {
            i = std::min(s.find('\n', i), s.size());
        } else if (s.substr(i, 2) == "/*") {
            const size_t end = std::min(s.find("*/", i + 2), s.size());
            line += static_cast<u32>(std::ranges::count(s.substr(i, end - i), '\n'));
            i = std::min(end + 2, s.size());
        } else {
            fresh = false;
            Token t{Token::kMark, {}, file, line};
            size_t n = 1;
            if (c == '"' || c == '\'') {
                while (i + n < s.size() && s[i + n] != c && s[i + n] != '\n') n += s[i + n] == '\\' ? 2 : 1;
                ++n, t.kind = Token::kString;
            } else if (std::isdigit(static_cast<unsigned char>(c))) {
                while (i + n < s.size() && (ident(s[i + n]) || s[i + n] == '.' || s[i + n] == '\'')) ++n;
                t.kind = Token::kNumber;
            } else if (ident(c)) {
                while (i + n < s.size() && ident(s[i + n])) ++n;
                t.kind = Token::kName;
            } else if (s.substr(i, 3) == "...") {
                n = 3;
            } else if (const std::string_view two = s.substr(i, 2); two == "::" || two == "<<" || two == ">>" || two == "&&" || two == "||" || two == "[[" || two == "]]") {
                n = 2;
            }
            n = std::min(n, s.size() - i);
            t.text = s.substr(i, n);
            out.push_back(t);
            i += n;
        }
    }
    out.push_back({Token::kEnd, {}, file, line});
    return out;
}

// A type as a declaration builds it: what the names say, then the pointers
// to it (each: whether what it points to is const) and an array's sizes.
struct Declared {
    HwType base;
    std::vector<bool> pointers;
    bool is_const = false;
    std::vector<std::optional<u32>> dims;
    bool function = false, callback = false, reference = false;
    bool hidden = false;  // a struct whose members are not told
    bool pointer_name = false;  // (a typedef that is a pointer itself)
    bool registers = false;     // volatile, or a struct with volatile members: a peripheral, known by its address
    std::string why;      // it cannot be carried
};

struct Reader {
    std::vector<Token> t;
    std::vector<std::string> files;
    size_t at = 0;
    std::map<std::string, Declared, std::less<>> types, tags;
    std::map<std::string, i64, std::less<>> numbers;  // the enums' names

    const Token& now(size_t ahead = 0) const { return t[std::min(at + ahead, t.size() - 1)]; }
    bool is(std::string_view what, size_t ahead = 0) const { return now(ahead).kind != Token::kEnd && now(ahead).text == what && now(ahead).kind != Token::kString; }
    bool take(std::string_view what) { return is(what) && (++at, true); }
    bool end() const { return at + 1 >= t.size(); }
    // Past the bracket that closes the one here.
    void past() {
        int depth = 0;
        do {
            const std::string_view s = now().kind == Token::kMark ? now().text : std::string_view();
            if (s == "(" || s == "{" || s == "[") ++depth;
            else if (s == "[[") depth += 2;
            else if (s == ")" || s == "}" || s == "]") --depth;
            else if (s == "]]") depth -= 2;
            ++at;
        } while (depth > 0 && !end());
    }
    // Words with nothing to say about how a value is carried.
    bool pass() {
        static const std::set<std::string_view> plain = {"extern", "inline", "__inline", "__inline__", "register", "__extension__", "constexpr", "_Noreturn",
                                                         "noreturn", "restrict", "__restrict", "__restrict__", "_Nullable", "_Nonnull", "_Null_unspecified", "__signed_char__", "virtual", "explicit", "mutable", "typename"};
        static const std::set<std::string_view> called = {"__attribute__", "__attribute", "__declspec", "_Alignas", "alignas", "__asm__", "__asm", "asm", "__nonnull", "noexcept"};
        if (is("[[")) return past(), true;
        if (now().kind != Token::kName) return false;
        if (plain.contains(now().text)) return ++at, true;
        if (!called.contains(now().text)) return false;
        ++at;
        if (is("(")) past();
        return true;
    }

    bool is_volatile() { return take("volatile") || take("__volatile__") || take("__volatile"); }

    // ---- numbers: an array's size, an enum's value
    std::optional<i64> primary() {
        if (take("-")) return minus(primary());
        if (take("+")) return primary();
        if (take("~")) {
            const std::optional<i64> v = primary();
            return v ? std::optional<i64>(~*v) : v;
        }
        if (take("(")) {
            const std::optional<i64> v = number(0);
            return take(")") ? v : std::nullopt;
        }
        const Token& n = now();
        if (n.kind == Token::kNumber) {
            ++at;
            std::string s;
            for (const char c : n.text)
                if (c != '\'') s += c;
            char* rest = nullptr;
            const bool two = s.size() > 2 && s[0] == '0' && (s[1] | 0x20) == 'b';
            const u64 v = two ? std::strtoull(s.c_str() + 2, &rest, 2) : std::strtoull(s.c_str(), &rest, 0);
            for (; *rest; ++rest)
                if (!std::strchr("uUlLzZ", *rest)) return std::nullopt;
            return static_cast<i64>(v);
        }
        if (n.kind == Token::kString && n.text.size() == 3) return ++at, static_cast<i64>(n.text[1]);
        if (n.kind == Token::kName)
            if (const auto it = numbers.find(n.text); it != numbers.end()) return ++at, it->second;
        return std::nullopt;
    }
    static std::optional<i64> minus(std::optional<i64> v) { return v ? std::optional<i64>(static_cast<i64>(0 - static_cast<u64>(*v))) : v; }
    std::optional<i64> number(int least) {
        static constexpr std::pair<std::string_view, int> kOps[] = {{"|", 1}, {"^", 2}, {"&", 3}, {"<<", 4}, {">>", 4}, {"+", 5}, {"-", 5}, {"*", 6}, {"/", 6}, {"%", 6}};
        std::optional<i64> a = primary();
        while (a) {
            const auto op = std::ranges::find_if(kOps, [&](const auto& o) { return is(o.first); });
            if (op == std::end(kOps) || op->second <= least) break;
            ++at;
            const std::optional<i64> b = number(op->second);
            if (!b) return b;
            const u64 x = static_cast<u64>(*a), y = static_cast<u64>(*b);
            switch (op->first[0]) {
                case '|': a = static_cast<i64>(x | y); break;
                case '^': a = static_cast<i64>(x ^ y); break;
                case '&': a = static_cast<i64>(x & y); break;
                case '<': a = static_cast<i64>(x << (y & 63)); break;
                case '>': a = static_cast<i64>(x >> (y & 63)); break;
                case '+': a = static_cast<i64>(x + y); break;
                case '-': a = static_cast<i64>(x - y); break;
                case '*': a = static_cast<i64>(x * y); break;
                default:
                    if (!*b || (*b == -1 && op->first[0] != '*')) return std::nullopt;
                    a = op->first[0] == '/' ? *a / *b : *a % *b;
            }
        }
        return a;
    }

    // ---- types
    void enumeration(Declared* d) {
        ++at;
        while (pass()) {}
        if (is("class") || is("struct")) ++at;
        std::string tag;
        if (now().kind == Token::kName) tag = now().text, ++at;
        if (take(":"))
            while (!end() && !is("{") && !is(";")) ++at;
        d->base.kind = HwType::kEnum;
        d->base.spelled = tag.empty() ? "" : "enum " + tag;
        if (!take("{")) {
            if (const auto it = tags.find("enum " + tag); it != tags.end()) *d = it->second;
            return;
        }
        std::optional<i64> next = 0;
        while (!end() && !is("}")) {
            if (now().kind != Token::kName) {
                ++at;
                continue;
            }
            const std::string name(now().text);
            ++at;
            while (pass()) {}
            if (take("=")) next = number(0);
            while (!end() && !is(",") && !is("}")) is("(") ? past() : void(++at);
            if (next) d->base.names.emplace_back(name, *next), numbers[name] = *next, ++*next;
            take(",");
        }
        take("}");
        if (!tag.empty()) tags["enum " + tag] = *d;
    }

    void structure(Declared* d) {
        const std::string what(now().text);  // struct, union, class
        ++at;
        while (pass()) {}
        std::string tag;
        if (now().kind == Token::kName) tag = now().text, ++at;
        d->base.kind = HwType::kStruct;
        d->base.spelled = tag.empty() ? "" : what + " " + tag;
        const std::string whole = "struct " + tag;
        if (is(":"))
            while (!end() && !is("{") && !is(";")) ++at;
        if (!take("{")) {
            if (const auto it = tags.find(whole); it != tags.end()) *d = it->second;
            else d->hidden = true;
            return;
        }
        const std::string called = tag.empty() ? "a " + what + " of it" : what + " " + tag;
        if (what == "union") d->why = called + " is a union: which of its members holds is not known";
        while (!end() && !is("}")) {
            if (take(";")) continue;
            if (now().kind == Token::kName && is(":", 1)) {  // (public:)
                at += 2;
                continue;
            }
            const size_t before = at;
            bool skip = false, fixed = false;
            const Declared of = specifiers(&skip, &fixed);
            for (bool more = true; more && !end();) {
                Declared m = of;
                std::string name;
                size_t from = 0;
                declarator(&m, &name, &from);
                if (take(":")) (void)number(0);  // (a bit-field: a number like another)
                while (pass()) {}
                const bool made = m.function && is("{");
                if (made) past();
                if (!m.function && !fixed) {
                    HwField f;
                    f.name = name, f.type = m.base;
                    std::string why = m.why;
                    if (name.empty()) why = called + " has a member with no name";
                    else if (m.callback || !m.pointers.empty()) why = called + " has a pointer in it (" + name + ")";
                    else if (m.hidden) why = "what is in " + m.base.spelled + " is not told";
                    else if (m.dims.size() > 1 || (m.dims.size() == 1 && !m.dims[0])) why = called + "'s " + name + " is an array blit cannot count";
                    else if (m.dims.size() == 1) f.count = *m.dims[0];
                    if (d->why.empty()) d->why = why;
                    d->registers = d->registers || m.registers;
                    d->base.fields.push_back(std::move(f));
                }
                more = !made && take(",");
                if (!more && !made && !is(";") && !is("}"))  // (what blit does not know: to its end)
                    while (!end() && !is(";") && !is("}")) is("(") || is("{") ? past() : void(++at);
            }
            if (at == before) ++at;
        }
        take("}");
        if (!tag.empty()) tags[whole] = *d;
    }

    // "static const unsigned int", "struct sample", "uint8_t".
    Declared specifiers(bool* is_typedef, bool* is_static) {
        Declared d;
        bool found = false, is_unsigned = false, is_signed = false, is_const = false;
        int longs = 0;
        std::string word;  // int, char, short, float, double, void, bool
        std::string spelled;
        const auto say = [&](std::string_view w) { spelled += (spelled.empty() ? "" : " ") + std::string(w); };
        for (; !end();) {
            const std::string_view s = now().text;
            if (now().kind != Token::kName) {
                if (is("[[")) {
                    past();
                    continue;
                }
                break;
            }
            if (s == "typedef") *is_typedef = true, ++at;
            else if (s == "static") *is_static = true, ++at;
            else if (s == "const" || s == "__const" || s == "__const__") is_const = true, ++at;
            else if (is_volatile()) d.registers = true;
            else if (pass()) continue;
            else if (s == "unsigned") is_unsigned = true, say(s), ++at;
            else if (s == "signed" || s == "__signed__" || s == "__signed") is_signed = true, say("signed"), ++at;
            else if (s == "long") ++longs, say(s), ++at;
            else if (s == "int" || s == "char" || s == "short" || s == "float" || s == "double" || s == "void" || s == "bool" || s == "_Bool") {
                if (word.empty() || word == "int") word = s;  // ("short int", "int short")
                say(s), ++at;
            } else if (s == "struct" || s == "union" || s == "class") {
                structure(&d);
                found = true, spelled = d.base.spelled;
            } else if (s == "enum") {
                enumeration(&d);
                found = true, spelled = d.base.spelled;
            } else if (!found && word.empty() && !longs && !is_unsigned && !is_signed) {
                const bool registers = d.registers;
                if (const auto it = types.find(s); it != types.end()) d = it->second;
                else if (const auto tag = tags.find("struct " + std::string(s)); tag != tags.end()) d = tag->second;  // (C++)
                else if (const auto en = tags.find("enum " + std::string(s)); en != tags.end()) d = en->second;
                else d.why = "what " + std::string(s) + " is, is not known";
                d.registers = d.registers || registers;
                spelled = s, found = true, ++at;
            } else break;
        }
        if (!found) {
            HwType& b = d.base;
            if (word == "void") b.kind = HwType::kVoid;
            else if (word == "bool" || word == "_Bool") b.kind = HwType::kBool;
            else if (word == "float") b.kind = HwType::kF32;
            else if (word == "double") b.kind = longs ? HwType::kVoid : HwType::kF64, d.why = longs ? "a long double is not the same on both machines" : "";
            else if (word == "char") b.kind = is_unsigned ? HwType::kU8 : is_signed ? HwType::kI8 : HwType::kChar;
            else if (word == "short") b.kind = is_unsigned ? HwType::kU16 : HwType::kI16;
            else if (longs) b.kind = is_unsigned ? HwType::kU64 : HwType::kI64;
            else if (word == "int" || is_unsigned || is_signed) b.kind = is_unsigned ? HwType::kU32 : HwType::kI32;
            else d.why = "it has no type";
        }
        d.base.spelled = spelled;
        d.is_const = d.is_const || is_const;
        return d;
    }

    // "*name(…)", "name[4]", "(*name)(…)": *params where its parameters begin (past the parenthesis).
    void declarator(Declared* d, std::string* name, size_t* params) {
        for (bool pointee = d->is_const; !end();) {
            if (take("*")) d->pointers.push_back(pointee), pointee = false;
            else if (is("&") || is("&&")) ++at, d->reference = true;
            else if (is("const")) ++at, pointee = true;
            else if (!is_volatile() && !pass()) break;
        }
        if (is("(") && now(1).kind == Token::kName && is(")", 2) && !types.contains(now(1).text)) {  // ("int (getc)(void)")
            *name = now(1).text;
            at += 3;
        } else if (is("(") && (is("*", 1) || is("^", 1))) {
            const size_t open = at;
            past();
            const size_t close = at;
            for (size_t i = open; i < close; ++i)
                if (t[i].kind == Token::kName && name->empty() && t[i].text != "const" && t[i].text != "volatile") *name = t[i].text;
            d->callback = true;
        } else if (now().kind == Token::kName) {
            *name = now().text;
            ++at;
            while (is("::") && now(1).kind == Token::kName) *name += "::" + std::string(now(1).text), at += 2;
        }
        for (;;) {
            if (is("(")) {
                if (!d->callback) d->function = true, *params = at + 1;
                past();
            } else if (take("[")) {
                while (pass() || is("static") || is("const")) if (is("static") || is("const")) ++at;
                const std::optional<i64> n = is("]") ? std::nullopt : number(0);
                const bool whole = is("]") && n && *n > 0 && *n < (1 << 20);
                d->dims.push_back(whole ? std::optional<u32>(static_cast<u32>(*n)) : std::nullopt);
                while (!end() && !is("]")) is("[") || is("(") ? past() : void(++at);
                take("]");
            } else if (is("const")) {
                ++at;
            } else if (!pass()) {
                break;
            }
        }
    }

    std::string words(size_t from, size_t to) const {
        std::string out;
        for (size_t i = from; i < to; ++i) {
            const std::string_view s = t[i].text;
            const bool tight = s == "," || s == ")" || s == "[" || s == "]" || s == "(" || (!out.empty() && (out.back() == '(' || out.back() == '[')) || (s == "*" && !out.empty());
            if (!out.empty() && !tight) out += ' ';
            out += s;
        }
        return out;
    }
};

// ---------------------------------------------------------------- how it is carried

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool says_length(std::string_view name) {
    const std::string n = lower(name);
    if (n == "n" || n == "sz" || n == "cb") return true;
    for (const std::string_view w : {"len", "size", "count", "num", "bytes", "words", "samples", "cnt"})
        if (n.find(w) != std::string::npos) return true;
    return false;
}
bool whole_number(const HwType& t) { return t.kind >= HwType::kChar && t.kind <= HwType::kI64; }

// The functions that only fill what they are given, by their names.
bool says_filled(std::string_view function, std::string_view param) {
    for (const std::string& n : {lower(function), lower(param)})
        for (const std::string_view w : {"read", "recv", "receive", "get", "rx", "sample", "fetch", "out", "result", "dest", "dst"})
            if (n.find(w) != std::string::npos) return true;
    return false;
}

// "out", "in[2 * n]", "handle".
bool said_read(std::string_view said, HwParam* p) {
    std::string_view s = str_trim(said);
    const size_t open = s.find('[');
    const std::string_view way = str_trim(s.substr(0, open));
    if (way == "handle") return p->way = HwParam::kValue, p->many = false, p->count.clear(), p->type.kind = HwType::kHandle, p->type.fields.clear(), p->type.names.clear(), true;
    if (way == "in") p->way = HwParam::kIn;
    else if (way == "out") p->way = HwParam::kOut;
    else if (way == "inout") p->way = HwParam::kInOut;
    else return false;
    if (open == std::string_view::npos) return true;
    if (!s.ends_with("]")) return false;
    p->count = str_trim(s.substr(open + 1, s.size() - open - 2));
    p->many = true;
    if (p->type.kind == HwType::kText) p->type.kind = HwType::kChar;
    return !p->count.empty();
}

struct Param {
    HwParam p;
    Declared d;
    bool unsure = false;  // several or one: its length is not told
    std::string why;      // it cannot be carried
};

// The type a handle is passed as: "struct device*".
std::string handle_spelled(const Declared& d) { return d.base.spelled + (d.pointer_name || (d.pointers.empty() && d.dims.empty()) ? "" : "*"); }

// How a parameter is carried, but for how many there are.
std::string carried(Param* x, const std::string& function) {
    HwParam& p = x->p;
    const Declared& d = x->d;
    p.type = d.base;
    if (d.reference) return p.name + " is a reference: only a value or an address can be carried";
    if (d.callback || (d.function && d.pointers.empty())) return p.name + " is a function: the board cannot call the logic";
    if (d.pointer_name) {  // (a name for a pointer: the board's own business)
        if (!d.dims.empty() || d.pointers.size() > 1) return p.name + " is a pointer to a pointer";
        return p.type.kind = HwType::kHandle, p.type.fields.clear(), p.type.names.clear(), std::string();
    }
    const size_t deep = d.pointers.size() + d.dims.size();
    if (deep == 0) {
        if (!d.why.empty()) return d.why;
        if (d.hidden) return "what is in " + d.base.spelled + " is not told";
        return {};
    }
    const bool hidden = d.hidden || d.registers;
    if (!hidden && !d.why.empty()) return d.why;
    if (deep == 1) {
        const bool fixed = d.pointers.empty() ? d.is_const : d.pointers[0];
        if (hidden || (d.base.kind == HwType::kStruct && d.base.fields.empty())) {  // (a struct only the board knows, or a peripheral: its address alone)
            p.type.kind = HwType::kHandle, p.type.spelled += "*", p.type.fields.clear();
            return {};
        }
        p.way = fixed ? HwParam::kIn : says_filled(function, p.name) ? HwParam::kOut : HwParam::kInOut;
        if (d.base.kind == HwType::kVoid) p.type.kind = HwType::kU8, p.type.spelled = "unsigned char";
        if (!d.dims.empty() && d.dims[0]) p.many = true, p.count = std::to_string(*d.dims[0]);
        else if (fixed && d.base.kind == HwType::kChar) p.type.kind = HwType::kText, p.way = HwParam::kValue, x->unsure = true;
        else x->unsure = true;
        return {};
    }
    if (deep == 2 && d.dims.empty() && (hidden || d.base.kind == HwType::kVoid)) {  // (a handle given back through its address)
        p.type.kind = HwType::kHandle, p.type.spelled += "*", p.type.fields.clear();
        p.way = HwParam::kOut;
        return {};
    }
    return p.name + " is a pointer to a pointer";
}

std::string type_text(const HwType& t) {
    static constexpr std::string_view kNames[] = {"void", "bool", "char", "u8", "i8", "u16", "i16", "u32", "i32", "u64", "i64", "f32", "f64", "enum", "handle", "text", "struct"};
    if (t.kind == HwType::kEnum) {
        std::string s = "enum<";
        for (const auto& [name, v] : t.names) s += (s.back() == '<' ? "" : ",") + name + "=" + std::to_string(v);
        return s + ">";
    }
    if (t.kind == HwType::kStruct) {
        std::string s = "{";
        for (const HwField& f : t.fields) s += (s.back() == '{' ? "" : ",") + f.name + ":" + type_text(f.type) + (f.count ? "[" + std::to_string(f.count) + "]" : "");
        return s + "}";
    }
    return std::string(kNames[t.kind]);
}

}  // namespace

std::string HwFunction::text() const {
    std::string s = name + "(";
    for (const HwParam& p : params) {
        s += (s.back() == '(' ? "" : ",") + p.name + ":";
        if (p.way != HwParam::kValue) s += p.way == HwParam::kIn ? "in " : p.way == HwParam::kOut ? "out " : "inout ";
        s += type_text(p.type) + (p.way == HwParam::kValue ? "" : p.many ? "[]" : "*");
    }
    return s + ")->" + type_text(returns);
}

u32 HwLayer::number() const {
    u32 h = 2166136261u;
    for (const HwFunction& f : calls)
        for (const char c : f.text() + "\n") h = (h ^ static_cast<u8>(c)) * 16777619u;
    return h ? h : 1;
}

HwLayer hw_layer(std::string_view text, const std::vector<std::string>& headers, const std::map<std::string, HwSaid>& said) {
    HwLayer out;
    Reader r;
    r.t = tokens_of(text, &r.files);
    // (What <stdint.h> gives, for a text without it.)
    for (const auto& [name, kind] : {std::pair<const char*, HwType::Kind>{"uint8_t", HwType::kU8}, {"int8_t", HwType::kI8}, {"uint16_t", HwType::kU16}, {"int16_t", HwType::kI16}, {"uint32_t", HwType::kU32},
                                     {"int32_t", HwType::kI32}, {"uint64_t", HwType::kU64}, {"int64_t", HwType::kI64}, {"size_t", HwType::kU64}, {"uintptr_t", HwType::kU64}, {"bool", HwType::kBool}}) {
        r.types[name].base.kind = kind;
        r.types[name].base.spelled = name;
    }
    std::vector<bool> asked;  // (by the file's number)
    for (const std::string& f : r.files)
        asked.push_back(std::ranges::any_of(headers, [&](const std::string& h) { return f == h || f.ends_with("/" + h) || h.ends_with("/" + f); }));
    std::set<std::string> seen;
    int inside = 0;  // extern "C" {
    while (!r.end()) {
        const size_t began = r.at;
        if (r.take(";")) continue;
        if (r.is("}") && inside) {
            --inside, ++r.at;
            continue;
        }
        if (r.is("extern") && r.now(1).kind == Token::kString) {
            r.at += 2;
            if (r.take("{")) ++inside;
            continue;
        }
        if (r.is("namespace") || r.is("template") || r.is("using") || r.is("_Static_assert") || r.is("static_assert")) {
            while (!r.end() && !r.is(";") && !r.is("{")) r.is("(") ? r.past() : void(++r.at);
            if (r.is("{")) r.past();
            continue;
        }
        bool is_typedef = false, is_static = false;
        const size_t from = r.at;
        const Declared of = r.specifiers(&is_typedef, &is_static);
        const size_t specified = r.at;
        for (bool more = true; more && !r.end();) {
            Declared d = of;
            std::string name;
            size_t params = 0;
            const Token& first = r.t[from];
            const size_t stars = r.at;
            r.declarator(&d, &name, &params);
            while (r.pass()) {}
            const bool body = d.function && r.is("{");
            if (is_typedef && !name.empty()) {
                Declared n = d;
                n.pointer_name = n.pointer_name || !n.pointers.empty();
                if (n.pointer_name) n.pointers.clear();
                if (n.function) n.callback = true;
                n.base.spelled = name;
                r.types[name] = std::move(n);
            } else if (d.function && !is_typedef && !is_static && !body && !name.empty() && asked[first.file] && !seen.contains(name)) {
                const auto own = said.find(name);
                seen.insert(name);
                if (own == said.end() || !own->second.here) {
                    HwFunction f;
                    f.name = name;
                    f.file = r.files[first.file];
                    const size_t end = r.at;
                    // (Where its name is: a declaration over several lines.)
                    f.line = first.line;
                    for (size_t i = from; i < end; ++i)
                        if (r.t[i].text == name && r.t[i].kind == Token::kName) {
                            f.line = r.t[i].line;
                            break;
                        }
                    // What it gives, as it is written: its words but those that are the declaration's.
                    {
                        std::string s;
                        for (size_t i = from; i < params; ++i) {
                            if (r.t[i].text == name) break;
                            if (i >= specified && i < stars) continue;
                            const size_t was = r.at;
                            r.at = i;
                            const bool passed = !r.is("volatile") && r.pass();
                            const size_t next = r.at;
                            r.at = was;
                            if (passed) {
                                i = next - 1;
                                continue;
                            }
                            if (r.t[i].text == "(") break;
                            s += (s.empty() || r.t[i].text == "*" ? "" : " ") + std::string(r.t[i].text);
                        }
                        f.returns_declared = s;
                    }
                    f.returns = d.base;
                    if (d.reference || name.find("::") != std::string::npos) f.why = "it is C++'s own: only what C has can be carried";
                    else if (d.pointer_name || !d.pointers.empty()) {
                        if (!d.pointer_name && d.pointers.size() == 1 && d.base.kind == HwType::kChar && d.pointers[0]) f.returns.kind = HwType::kText;
                        else if (d.pointer_name || (d.pointers.size() == 1 && (d.hidden || d.base.kind == HwType::kVoid))) f.returns.kind = HwType::kHandle, f.returns.fields.clear(), f.returns.spelled = handle_spelled(d);
                        else f.why = "it gives an address in the board's memory";
                    } else if (!d.why.empty()) f.why = d.why;
                    else if (d.hidden) f.why = "what is in " + d.base.spelled + " is not told";
                    // Its parameters.
                    r.at = params;
                    std::vector<Param> list;
                    if (r.is("void") && r.is(")", 1)) ++r.at;
                    while (!r.end() && !r.is(")")) {
                        if (r.is("...")) {
                            if (f.why.empty()) f.why = "it takes a variable number of arguments";
                            ++r.at;
                            continue;
                        }
                        bool a = false, b = false;
                        const size_t begins = r.at;
                        Param x;
                        x.d = r.specifiers(&a, &b);
                        size_t none = 0;
                        std::string called;
                        r.declarator(&x.d, &called, &none);
                        if (x.d.is_const && !x.d.pointers.empty()) x.d.pointers[0] = true;
                        const size_t past = r.at;
                        x.p.name = called.empty() ? "a" + std::to_string(list.size() + 1) : called;
                        x.p.declared = r.words(begins, past);
                        if (called.empty()) {
                            const size_t bracket = x.p.declared.find('[');
                            x.p.declared.insert(std::min(bracket, x.p.declared.size()), " " + x.p.name);
                        }
                        if (r.is("="))  // (a default of C++'s)
                            while (!r.end() && !r.is(",") && !r.is(")")) r.is("(") || r.is("{") ? r.past() : void(++r.at);
                        x.why = carried(&x, name);
                        list.push_back(std::move(x));
                        if (!r.take(",") && !r.is(")")) {
                            if (f.why.empty()) f.why = "its parameters could not be read";
                            break;
                        }
                    }
                    r.at = end;
                    // How many there are of what is given by its address: the
                    // number after it that says so by its name, or before it.
                    for (size_t i = 0; i < list.size(); ++i) {
                        Param& x = list[i];
                        if (own != said.end())
                            if (const auto it = own->second.params.find(x.p.name); it != own->second.params.end()) {
                                if (!said_read(it->second, &x.p)) x.why = x.p.name + " is said to be \"" + it->second + "\": in, out or inout, with [how many], or handle";
                                else if (x.p.type.kind == HwType::kHandle && x.p.way == HwParam::kValue) x.why.clear(), x.p.type.spelled = handle_spelled(x.d);
                                x.unsure = false;
                                continue;
                            }
                        if (!x.unsure) continue;
                        const auto is_length = [&](size_t n) { return n < list.size() && list[n].p.way == HwParam::kValue && whole_number(list[n].p.type) && list[n].d.pointers.empty() && says_length(list[n].p.name); };
                        const size_t by = is_length(i + 1) ? i + 1 : i && is_length(i - 1) ? i - 1 : i;
                        if (by != i) {
                            x.p.many = true, x.p.count = list[by].p.name;
                            if (x.p.type.kind == HwType::kText) x.p.type.kind = HwType::kChar, x.p.way = HwParam::kIn;
                        } else if (x.p.type.kind == HwType::kText) {
                        } else if (x.p.type.bytes()) {
                            x.why = "how many bytes " + x.p.name + " has is not told: say it in \"calls\" (\"" + x.p.name + "\": \"" + (x.p.way == HwParam::kIn ? "in" : "out") + "[6]\")";
                        } else if (x.p.way == HwParam::kInOut && x.p.type.kind != HwType::kStruct) {
                            x.p.way = HwParam::kOut;  // (one number by its address: where the answer goes)
                        }
                    }
                    for (Param& x : list) {
                        if (f.why.empty()) f.why = x.why;
                        f.params.push_back(std::move(x.p));
                    }
                    (f.why.empty() ? out.calls : out.left_out).push_back(std::move(f));
                }
            }
            if (body) {
                r.past();
                more = false;
            } else {
                if (r.is("=") || r.is(":"))
                    while (!r.end() && !r.is(",") && !r.is(";")) r.is("(") || r.is("{") || r.is("[") ? r.past() : void(++r.at);
                more = r.take(",");
                if (!more && !r.take(";")) {  // (what blit does not know: to its end)
                    while (!r.end() && !r.is(";") && !r.is("{") && !(r.is("}") && inside)) r.is("(") ? r.past() : void(++r.at);
                    if (r.is("{")) r.past();
                }
            }
        }
        if (r.at == began) ++r.at;
    }
    return out;
}

// ---------------------------------------------------------------- the two sources

namespace {

struct Code {
    std::string out;
    int depth = 1;
    int loops = 0;
    void line(const std::string& s) { out += std::string(static_cast<size_t>(depth) * 4, ' ') + s + "\n"; }
    std::string loop() { return "blit_i" + std::to_string(loops); }

    void put(const std::string& w, const HwType& t, const std::string& x) {
        switch (t.kind) {
            case HwType::kVoid: break;
            case HwType::kBool: line("blit_put_u(" + w + ", " + x + " ? 1 : 0);"); break;
            case HwType::kChar: case HwType::kU8: case HwType::kI8: line("blit_put_u8(" + w + ", (uint8_t)" + x + ");"); break;
            case HwType::kF32: line("blit_put_f32(" + w + ", " + x + ");"); break;
            case HwType::kF64: line("blit_put_f64(" + w + ", " + x + ");"); break;
            case HwType::kHandle: line("blit_put_u(" + w + ", (uint64_t)(uintptr_t)" + x + ");"); break;
            case HwType::kText: break;
            case HwType::kStruct:
                for (const HwField& f : t.fields) array(w, f, x + "." + f.name, true);
                break;
            default: line(t.is_signed() ? "blit_put_i(" + w + ", (int64_t)" + x + ");" : "blit_put_u(" + w + ", (uint64_t)" + x + ");");
        }
    }
    void get(const std::string& w, const HwType& t, const std::string& x) {
        switch (t.kind) {
            case HwType::kVoid: break;
            case HwType::kBool: line(x + " = blit_get_u(" + w + ") != 0;"); break;
            case HwType::kChar: case HwType::kU8: case HwType::kI8: line(x + " = (" + t.spelled + ")blit_get_u8(" + w + ");"); break;
            case HwType::kF32: line(x + " = blit_get_f32(" + w + ");"); break;
            case HwType::kF64: line(x + " = blit_get_f64(" + w + ");"); break;
            case HwType::kHandle:
                line("{");
                line("    uintptr_t blit_address;");
                line("    BLIT_GET_U(" + w + ", blit_address, uintptr_t);");
                line("    " + x + " = (" + t.spelled + ")blit_address;");
                line("}");
                break;
            case HwType::kText: break;
            case HwType::kStruct:
                for (const HwField& f : t.fields) array(w, f, x + "." + f.name, false);
                break;
            default: line(std::string(t.is_signed() ? "BLIT_GET_I(" : "BLIT_GET_U(") + w + ", " + x + ", " + t.spelled + ");");
        }
    }
    void array(const std::string& w, const HwField& f, const std::string& x, bool putting) {
        if (f.count) return many(w, f.type, x, std::to_string(f.count), putting);
        putting ? put(w, f.type, x) : get(w, f.type, x);
    }
    void many(const std::string& w, const HwType& t, const std::string& x, const std::string& n, bool putting) {
        if (t.bytes()) return line(std::string(putting ? "blit_put_bytes(" : "blit_get_bytes(") + w + ", " + x + ", " + n + ");");
        const std::string i = loop();
        ++loops;
        line("{");
        ++depth;
        line("size_t " + i + ";");
        line("for (" + i + " = 0; " + i + " < " + n + "; ++" + i + ") {");
        ++depth;
        putting ? put(w, t, x + "[" + i + "]") : get(w, t, x + "[" + i + "]");
        --depth;
        line("}");
        --depth;
        line("}");
        --loops;
    }
};

std::string head(const HwLayer& l, const std::string& what, const std::vector<std::string>& include, const std::string& ours) {
    std::string s = "/* " + what + "\n * (blit writes this file from the headers below: it is made again when they change).\n";
    for (const HwFunction& f : l.left_out) {
        std::string why = f.why;
        for (size_t i = 0; (i = why.find("*/", i)) != std::string::npos;) why.replace(i, 2, "* /");
        s += " *\n * Not carried: " + f.name + ", as " + why + ".\n";
    }
    s += " */\n#include \"" + ours + "\"\n\n";
    for (const std::string& i : include) s += "#include \"" + i + "\"\n";
    return s;
}

std::string hex8(u32 v) {
    char b[16];
    std::snprintf(b, sizeof b, "0x%08xu", v);
    return b;
}

std::string c_string(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        char b[8];
        if (c == '"' || c == '\\') out += '\\', out += c;
        else if (static_cast<u8>(c) < 32 || c == '?') std::snprintf(b, sizeof b, "\\%03o", static_cast<unsigned>(static_cast<u8>(c))), out += b;
        else out += c;
    }
    return out + "\"";
}

}  // namespace

std::string hw_host_source(const HwLayer& l, const std::vector<std::string>& include, const std::string& folder) {
    std::string s = head(l, "The hardware layer as the logic calls it on this machine: each call is made on the board.", include, "blit_host.h");
    s += "\nconst uint32_t blit_layer = " + hex8(l.number()) + ";\nconst char blit_folder[] = " + c_string(folder) + ";\n";
    for (size_t k = 0; k < l.calls.size(); ++k) {
        const HwFunction& f = l.calls[k];
        std::string params;
        for (const HwParam& p : f.params) params += (params.empty() ? "" : ", ") + p.declared;
        s += "\n" + f.returns_declared + (f.returns_declared.ends_with("*") ? "" : " ") + f.name + "(" + (params.empty() ? "void" : params) + ") {\n";
        Code c;
        const std::string w = "blit_w";
        c.line("struct blit_wire* blit_w = blit_begin();");
        const bool text = f.returns.kind == HwType::kText;
        if (text) c.line("static char blit_kept[256];"), c.line("size_t blit_n;");
        else if (f.returns.kind != HwType::kVoid) c.line(f.returns_declared.ends_with("*") ? f.returns_declared + " blit_r;" : f.returns.spelled + " blit_r;");
        for (size_t i = 0; i < f.params.size(); ++i) {
            const HwParam& p = f.params[i];
            const std::string n = "blit_n" + std::to_string(i), a = "blit_a" + std::to_string(i);
            if (p.type.kind == HwType::kText) {
                c.line("const size_t " + n + " = " + p.name + " ? strlen(" + p.name + ") : 0;");
            } else if (p.way != HwParam::kValue) {
                c.line("const size_t " + n + " = " + p.name + " ? (size_t)(" + (p.many ? p.count : "1") + ") : 0;");
                c.line((p.way == HwParam::kIn ? "const " : "") + p.type.spelled + "* const " + a + " = (" + (p.way == HwParam::kIn ? "const " : "") + p.type.spelled + "*)" + p.name + ";");
            }
        }
        for (size_t i = 0; i < f.params.size(); ++i) {
            const HwParam& p = f.params[i];
            const std::string n = "blit_n" + std::to_string(i), a = "blit_a" + std::to_string(i);
            if (p.type.kind == HwType::kText) {
                c.line("blit_put_count(blit_w, " + p.name + ", " + n + ");");
                c.line("blit_put_bytes(blit_w, " + p.name + ", " + n + ");");
            } else if (p.way == HwParam::kValue) {
                c.put(w, p.type, p.name);
            } else {
                c.line("blit_put_count(blit_w, " + a + ", " + n + ");");
                if (p.way != HwParam::kOut) c.many(w, p.type, a, n, true);
            }
        }
        const std::string name = "\"" + f.name + "\"";
        c.line("blit_w = blit_ask(" + std::to_string(k + 1) + ", " + name + ");");
        if (text) {
            c.line("blit_n = blit_get_count(blit_w);");
            c.line("if (blit_n) {");
            c.line("    const size_t blit_most = blit_n - 1 < sizeof blit_kept - 1 ? blit_n - 1 : sizeof blit_kept - 1;");
            c.line("    blit_get_bytes(blit_w, blit_kept, blit_most);");
            c.line("    blit_kept[blit_most] = 0;");
            c.line("}");
        } else {
            c.get(w, f.returns, "blit_r");
        }
        for (size_t i = 0; i < f.params.size(); ++i) {
            const HwParam& p = f.params[i];
            if (p.way == HwParam::kOut || p.way == HwParam::kInOut) c.many(w, p.type, "blit_a" + std::to_string(i), "blit_n" + std::to_string(i), false);
        }
        c.line("(void)blit_w;");
        c.line("blit_end(" + name + ");");
        if (text) c.line("return blit_n ? blit_kept : 0;");
        else if (f.returns.kind != HwType::kVoid) c.line("return blit_r;");
        s += c.out + "}\n";
    }
    return s;
}

std::string hw_board_source(const HwLayer& l, const std::vector<std::string>& include) {
    std::string s = head(l, "The hardware layer's calls, made on the board for the logic that runs on another machine.", include, "blit_board.h");
    s += "\nconst uint32_t blit_board_layer = " + hex8(l.number()) + ";\n";
    std::string cases;
    for (size_t k = 0; k < l.calls.size(); ++k) {
        const HwFunction& f = l.calls[k];
        const std::string own = "call_" + f.name;
        cases += "        case " + std::to_string(k) + ": " + own + "(in, out); break;\n";
        s += "\nstatic void " + own + "(struct blit_wire* in, struct blit_wire* out) {\n";
        Code c;
        std::string given;
        for (size_t i = 0; i < f.params.size(); ++i) {
            const HwParam& p = f.params[i];
            const std::string n = "blit_n" + std::to_string(i), a = "blit_a" + std::to_string(i);
            given += (given.empty() ? "" : ", ") + a;
            if (p.type.kind == HwType::kText) {  // (a zero after it: there is room for one more)
                c.line("const size_t " + n + " = blit_get_count(in);");
                c.line("char* const " + a + " = " + n + " ? (char*)blit_room(in, " + n + ", 1) : 0;");
                c.line("if (" + a + ") blit_get_bytes(in, " + a + ", " + n + " - 1);");
            } else if (p.way == HwParam::kValue) {
                c.line(p.type.spelled + " " + a + ";");
                c.get("in", p.type, a);
            } else {
                c.line("const size_t " + n + " = blit_get_count(in);");
                c.line(p.type.spelled + "* const " + a + " = " + n + " ? (" + p.type.spelled + "*)blit_room(in, " + n + " - 1, sizeof(" + p.type.spelled + ")) : 0;");
                if (p.way != HwParam::kOut) {
                    c.line("if (" + a + ") {");
                    ++c.depth;
                    c.many("in", p.type, a, n + " - 1", false);
                    --c.depth;
                    c.line("}");
                }
            }
        }
        c.line("(void)out;");
        c.line("if (in->wrong) return;");
        c.line("{");
        ++c.depth;
        const std::string call = f.name + "(" + given + ");";
        if (f.returns.kind == HwType::kVoid) {
            c.line(call);
        } else if (f.returns.kind == HwType::kText) {
            c.line("const char* const blit_r = " + call);
            c.line("size_t blit_n = 0;");
            c.line("while (blit_r && blit_n < 255 && blit_r[blit_n]) ++blit_n;");
            c.line("blit_put_count(out, blit_r, blit_n);");
            c.line("blit_put_bytes(out, blit_r, blit_n);");
        } else {
            c.line("const " + (f.returns.kind == HwType::kHandle ? "uintptr_t blit_r = (uintptr_t)" : f.returns.spelled + " blit_r = ") + call);
            c.put("out", f.returns, "blit_r");
        }
        for (size_t i = 0; i < f.params.size(); ++i) {
            const HwParam& p = f.params[i];
            if (p.way != HwParam::kOut && p.way != HwParam::kInOut) continue;
            const std::string a = "blit_a" + std::to_string(i);
            c.line("if (" + a + ") {");
            ++c.depth;
            c.many("out", p.type, a, "blit_n" + std::to_string(i) + " - 1", true);
            --c.depth;
            c.line("}");
        }
        --c.depth;
        c.line("}");
        s += c.out + "}\n";
    }
    return s + "\nvoid blit_board_call(uint32_t call, struct blit_wire* in, struct blit_wire* out) {\n    switch (call) {\n" + cases + "        default: in->wrong = BLIT_NO_SUCH_CALL; (void)out;\n    }\n}\n";
}

// ---------------------------------------------------------------- its line of text

namespace {

struct LineReader {
    std::string_view s;
    size_t at = 0;
    bool ok = true;
    bool take(std::string_view w) { return s.substr(at).starts_with(w) && (at += w.size(), true); }
    void need(std::string_view w) { ok = take(w) && ok; }
    std::string word() {
        const size_t from = at;
        while (at < s.size() && ident(s[at])) ++at;
        ok = ok && at > from;
        return std::string(s.substr(from, at - from));
    }
    i64 number() {
        const size_t from = at;
        if (at < s.size() && s[at] == '-') ++at;
        while (at < s.size() && std::isdigit(static_cast<unsigned char>(s[at]))) ++at;
        ok = ok && at > from;
        return std::strtoll(std::string(s.substr(from, at - from)).c_str(), nullptr, 10);
    }
    HwType type(int depth = 0) {
        HwType t;
        if (depth > 16) return ok = false, t;
        if (take("{")) {
            t.kind = HwType::kStruct;
            while (ok && !take("}")) {
                if (!t.fields.empty()) need(",");
                HwField f;
                f.name = word();
                need(":");
                f.type = type(depth + 1);
                if (take("[")) f.count = static_cast<u32>(number()), need("]");
                t.fields.push_back(std::move(f));
            }
            return t;
        }
        const std::string w = word();
        for (int k = HwType::kVoid; k < HwType::kStruct; ++k)
            if (HwType n; n.kind = static_cast<HwType::Kind>(k), k != HwType::kEnum && type_text(n) == w) return n;
        if (w != "enum") return ok = false, t;
        t.kind = HwType::kEnum;
        need("<");
        while (ok && !take(">")) {
            if (!t.names.empty()) need(",");
            std::string name = word();
            need("=");
            t.names.emplace_back(std::move(name), number());
        }
        return t;
    }
};

std::string hex_of(std::string_view b) {
    std::string out;
    char x[4];
    for (const char c : b) std::snprintf(x, sizeof x, out.empty() ? "%02x" : " %02x", static_cast<u8>(c)), out += x;
    return out;
}

constexpr size_t kShown = 24;  // of several, said

struct ValueReader {
    std::string_view b;
    size_t at = 0;
    bool ok = true;
    u64 u() {
        u64 v = 0;
        ok = hw_get_u(b, &at, &v) && ok;
        return v;
    }
    std::string_view raw(size_t n) {
        if (b.size() - at < n) return ok = false, std::string_view();
        at += n;
        return b.substr(at - n, n);
    }
    std::string value(const HwType& t) {
        char x[64];
        switch (t.kind) {
            case HwType::kVoid: return {};
            case HwType::kBool: return u() ? "true" : "false";
            case HwType::kChar: {
                const std::string_view c = raw(1);
                if (c.empty()) return {};
                if (c[0] >= 32 && c[0] < 127) return "'" + std::string(c) + "'";
                return std::to_string(static_cast<int>(c[0]));
            }
            case HwType::kU8: case HwType::kI8: {
                const std::string_view c = raw(1);
                if (c.empty()) return {};
                return std::to_string(t.kind == HwType::kU8 ? static_cast<int>(static_cast<u8>(c[0])) : static_cast<int>(static_cast<signed char>(c[0])));
            }
            case HwType::kF32: {
                const std::string_view c = raw(4);
                if (!ok) return {};
                float v;
                u32 n = 0;
                for (unsigned i = 0; i < 4; ++i) n |= static_cast<u32>(static_cast<u8>(c[i])) << (8 * i);
                std::memcpy(&v, &n, 4);
                std::snprintf(x, sizeof x, "%.7g", static_cast<double>(v));
                return x;
            }
            case HwType::kF64: {
                const std::string_view c = raw(8);
                if (!ok) return {};
                double v;
                u64 n = 0;
                for (unsigned i = 0; i < 8; ++i) n |= static_cast<u64>(static_cast<u8>(c[i])) << (8 * i);
                std::memcpy(&v, &n, 8);
                std::snprintf(x, sizeof x, "%.15g", v);
                return x;
            }
            case HwType::kHandle: std::snprintf(x, sizeof x, "0x%llx", static_cast<unsigned long long>(u())); return x;
            case HwType::kText: {
                const u64 n = u();
                if (!n) return "null";
                return "\"" + quoted(raw(static_cast<size_t>(n - 1))) + "\"";
            }
            case HwType::kStruct: {
                std::string s = "{";
                for (const HwField& f : t.fields) s += (s.size() > 1 ? ", " : "") + f.name + ": " + (f.count ? many(f.type, f.count) : value(f.type));
                return s + "}";
            }
            default: break;
        }
        const u64 v = u();
        if (!t.is_signed()) return std::to_string(v);
        const i64 n = static_cast<i64>(v & 1 ? ~(v >> 1) : v >> 1);
        for (const auto& [name, is] : t.names)
            if (is == n) return name;
        return std::to_string(n);
    }
    static std::string quoted(std::string_view s) {
        std::string out;
        char x[8];
        for (const char c : s) {
            if (c == '"' || c == '\\') out += '\\', out += c;
            else if (c == '\n') out += "\\n";
            else if (c == '\r') out += "\\r";
            else if (c == '\t') out += "\\t";
            else if (static_cast<u8>(c) < 32 || c == 127) std::snprintf(x, sizeof x, "\\x%02x", static_cast<u8>(c)), out += x;
            else out += c;
        }
        return out;
    }
    std::string many(const HwType& t, size_t n) {
        const auto more = [&](size_t of) { return of > kShown ? " \xE2\x80\xA6 (" + std::to_string(of) + ")" : std::string(); };
        if (t.bytes()) {
            std::string_view all = raw(n);
            if (t.kind != HwType::kChar) return "[" + hex_of(all.substr(0, kShown)) + more(all.size()) + "]";
            while (!all.empty() && all.back() == 0) all.remove_suffix(1);
            return "\"" + quoted(all.substr(0, 4 * kShown)) + "\"" + (all.size() > 4 * kShown ? "\xE2\x80\xA6" : "");
        }
        if (n > b.size()) return ok = false, std::string();  // (each takes a byte at least)
        std::string s = "[";
        for (size_t i = 0; i < n && ok; ++i) {
            const std::string v = value(t);
            if (i < kShown) s += (i ? ", " : "") + v;
        }
        return s + more(n) + "]";
    }
};

}  // namespace

bool hw_function_read(std::string_view text, HwFunction* out) {
    *out = {};
    LineReader r{text};
    out->name = r.word();
    r.need("(");
    while (r.ok && !r.take(")")) {
        if (!out->params.empty()) r.need(",");
        HwParam p;
        p.name = r.word();
        r.need(":");
        if (r.take("in ")) p.way = HwParam::kIn;
        else if (r.take("out ")) p.way = HwParam::kOut;
        else if (r.take("inout ")) p.way = HwParam::kInOut;
        p.type = r.type();
        if (p.way != HwParam::kValue && !(p.many = r.take("[]"))) r.need("*");
        out->params.push_back(std::move(p));
    }
    r.need("->");
    out->returns = r.type();
    return r.ok && r.at == text.size();
}

std::string hw_asked_text(const HwFunction& f, std::string_view asked) {
    ValueReader r{asked};
    std::string s;
    for (const HwParam& p : f.params) {
        std::string v;
        if (p.way == HwParam::kValue) {
            v = r.value(p.type);
        } else {
            const u64 n = r.u();
            if (!n) v = "null";
            else if (p.way != HwParam::kOut) v = p.many ? r.many(p.type, static_cast<size_t>(n - 1)) : r.value(p.type);
            else continue;  // (where the answer goes: nothing is given)
        }
        s += (s.empty() ? "" : ", ") + p.name + ": " + v;
    }
    return r.ok && r.at == asked.size() ? s : "? " + hex_of(asked);
}

std::string hw_told_text(const HwFunction& f, std::string_view asked, std::string_view told) {
    std::vector<u64> counts;
    {
        ValueReader r{asked};
        for (const HwParam& p : f.params) {
            if (p.way == HwParam::kValue) {
                (void)r.value(p.type);
                continue;
            }
            const u64 n = r.u();
            if (p.way != HwParam::kIn) counts.push_back(n);
            if (n && p.way != HwParam::kOut) (void)(p.many ? r.many(p.type, static_cast<size_t>(n - 1)) : r.value(p.type));
        }
        if (!r.ok) return "? " + hex_of(told);
    }
    ValueReader r{told};
    std::string s = r.value(f.returns);
    size_t i = 0;
    for (const HwParam& p : f.params) {
        if (p.way != HwParam::kOut && p.way != HwParam::kInOut) continue;
        if (const u64 n = counts[i++]) s += (s.empty() ? "" : ", ") + p.name + ": " + (p.many ? r.many(p.type, static_cast<size_t>(n - 1)) : r.value(p.type));
    }
    return r.ok && r.at == told.size() ? s : "? " + hex_of(told);
}

void hw_put_u(std::string* out, u64 v) {
    for (; v > 127; v >>= 7) *out += static_cast<char>(v | 128);
    *out += static_cast<char>(v);
}

bool hw_get_u(std::string_view in, size_t* at, u64* v) {
    *v = 0;
    for (unsigned shift = 0; shift < 70 && *at < in.size(); shift += 7) {
        const u8 b = static_cast<u8>(in[(*at)++]);
        if (shift < 64) *v |= static_cast<u64>(b & 127) << shift;
        if (!(b & 128)) return true;
    }
    return false;
}

size_t hw_header_rank(std::string_view path) {
    static constexpr std::string_view kWords[] = {"hal", "bsp", "hardware", "hw", "driver", "peripheral", "platform", "port", "board"};
    const std::string n = lower(path);
    size_t best = std::size(kWords);
    for (size_t at = 0; at < n.size();) {
        size_t end = at;
        while (end < n.size() && std::isalpha(static_cast<unsigned char>(n[end]))) ++end;
        const std::string_view word = std::string_view(n).substr(at, end - at);
        at = end + 1;
        for (size_t k = 0; k < best; ++k) {
            const std::string_view w = kWords[k];
            if (word == w || (word.size() == w.size() + 1 && word.starts_with(w) && word.back() == 's') || (k < 2 && word.ends_with(w))) best = k;
        }
    }
    return best;
}

}  // namespace blit

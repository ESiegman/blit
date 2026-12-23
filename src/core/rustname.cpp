// Rust's v0 names (the reference's "Symbol Mangling"): a path or a type
// written with a letter before each part, and places earlier in the name
// to go back to.
#include "rustname.hpp"

#include <utility>

#include "common.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u32 kDeep = 200;          // (parts in parts)
constexpr size_t kLongest = 65536;  // (going back can make a short name huge)

const char* basic(char c) {
    switch (c) {
    case 'a': return "i8";
    case 'b': return "bool";
    case 'c': return "char";
    case 'd': return "f64";
    case 'e': return "str";
    case 'f': return "f32";
    case 'h': return "u8";
    case 'i': return "isize";
    case 'j': return "usize";
    case 'l': return "i32";
    case 'm': return "u32";
    case 'n': return "i128";
    case 'o': return "u128";
    case 'p': return "_";
    case 's': return "i16";
    case 't': return "u16";
    case 'u': return "()";
    case 'v': return "...";
    case 'x': return "i64";
    case 'y': return "u64";
    case 'z': return "!";
    default: return nullptr;
    }
}

void put_utf8(std::string* out, u32 c) {
    if (c < 0x80) {
        *out += static_cast<char>(c);
    } else if (c < 0x800) {
        *out += static_cast<char>(0xc0 | c >> 6), *out += static_cast<char>(0x80 | (c & 63));
    } else if (c < 0x10000) {
        *out += static_cast<char>(0xe0 | c >> 12), *out += static_cast<char>(0x80 | (c >> 6 & 63)), *out += static_cast<char>(0x80 | (c & 63));
    } else {
        *out += static_cast<char>(0xf0 | c >> 18), *out += static_cast<char>(0x80 | (c >> 12 & 63)), *out += static_cast<char>(0x80 | (c >> 6 & 63)), *out += static_cast<char>(0x80 | (c & 63));
    }
}

// Punycode (RFC 3492), its delimiter an underscore; empty: it is not.
std::string unpuny(std::string_view s) {
    std::u32string text;
    const size_t cut = s.rfind('_');
    if (cut != std::string_view::npos)
        for (const char c : s.substr(0, cut)) text += static_cast<char32_t>(static_cast<unsigned char>(c));
    u64 n = 128, i = 0, bias = 72;
    bool first = true;
    for (size_t at = cut == std::string_view::npos ? 0 : cut + 1; at < s.size();) {
        const u64 old = i;
        for (u64 w = 1, k = 36;; k += 36) {
            if (at >= s.size()) return {};
            const char c = s[at++];
            const u64 digit = c >= 'a' && c <= 'z' ? static_cast<u64>(c - 'a') : c >= '0' && c <= '9' ? static_cast<u64>(c - '0') + 26 : 36;
            if (digit == 36) return {};
            i += digit * w;
            const u64 t = k <= bias ? 1 : k >= bias + 26 ? 26 : k - bias;
            if (digit < t) break;
            w *= 36 - t;
            if (i > 0xffffffff || w > 0xffffffff) return {};
        }
        const u64 many = text.size() + 1;
        u64 delta = (i - old) / (first ? 700 : 2), k = 0;
        first = false;
        for (delta += delta / many; delta > 455; k += 36) delta /= 35;
        bias = k + 36 * delta / (delta + 38);
        n += i / many, i %= many;
        if (n > 0x10ffff) return {};
        text.insert(text.begin() + static_cast<std::ptrdiff_t>(i++), static_cast<char32_t>(n));
    }
    std::string out;
    for (const char32_t c : text) put_utf8(&out, c);
    return out;
}

struct Name {
    std::string_view s;  // (after "_R")
    size_t at = 0;
    bool ok = true;
    std::string out = {};
    u32 deep = 0, bound = 0;  // (lifetimes the for<> it is in name)
    bool quiet = false;       // (read past, not written)

    char peek() const { return at < s.size() ? s[at] : '\0'; }
    bool eat(char c) { return peek() == c && (++at, true); }
    char take() { return at < s.size() ? s[at++] : (ok = false, '\0'); }
    void put(std::string_view t) {
        if (quiet) return;
        if (out.size() + t.size() > kLongest) ok = false;
        else out += t;
    }

    u64 base62() {
        if (eat('_')) return 0;
        u64 n = 0;
        while (ok) {
            const char c = take();
            if (c == '_') return n + 1;
            const u64 d = c >= '0' && c <= '9' ? static_cast<u64>(c - '0') : c >= 'a' && c <= 'z' ? static_cast<u64>(c - 'a') + 10 : c >= 'A' && c <= 'Z' ? static_cast<u64>(c - 'A') + 36 : 62;
            if (d == 62 || n > (~u64{0} - d) / 62) return ok = false, 0;
            n = n * 62 + d;
        }
        return 0;
    }
    u64 number(char tag) { return eat(tag) ? base62() + 1 : 0; }

    std::string word() {
        const bool puny = eat('u');
        if (peek() < '0' || peek() > '9') return ok = false, std::string();
        size_t n = 0;
        if (!eat('0'))
            while (peek() >= '0' && peek() <= '9' && n < s.size()) n = n * 10 + static_cast<size_t>(take() - '0');
        eat('_');
        if (n > s.size() - at) return ok = false, std::string();
        const std::string_view w = s.substr(at, n);
        at += n;
        if (!puny) return std::string(w);
        std::string u = unpuny(w);
        if (u.empty()) ok = false;
        return u;
    }

    // `what` read again where an earlier part is.
    template <class F>
    void back(size_t from, F what) {
        const u64 to = base62();
        if (!ok || to >= from) return ok = false, void();
        if (quiet) return;
        const size_t here = at;
        at = static_cast<size_t>(to);
        what();
        at = here;
    }

    struct Deeper {
        Name& n;
        explicit Deeper(Name& name) : n(name) {
            if (++n.deep > kDeep) n.ok = false;
        }
        ~Deeper() { --n.deep; }
    };

    // `value`: in an expression, where generic arguments have :: before them.
    // `open`: its last < is left open, for more to go in it.
    bool path(bool value, bool open = false) {
        const Deeper d(*this);
        if (!ok) return false;
        const size_t from = at;
        switch (const char c = take()) {
        case 'C': number('s'), put(word()); break;
        case 'M':
        case 'X':
        case 'Y': {
            if (c != 'Y') {  // (which impl it is, by where it is written)
                number('s');
                const bool was = std::exchange(quiet, true);
                path(false);
                quiet = was;
            }
            put("<"), type();
            if (c != 'M') put(" as "), path(false);
            put(">");
            break;
        }
        case 'N': {
            const char space = take();
            if (!((space >= 'a' && space <= 'z') || (space >= 'A' && space <= 'Z'))) return ok = false;
            path(value);
            const u64 which = number('s');
            const std::string w = word();
            if (space >= 'a') {
                if (!w.empty()) put("::"), put(w);
                break;
            }
            put("::{");
            space == 'C' ? put("closure") : space == 'S' ? put("shim") : put({&space, 1});
            if (!w.empty()) put(":"), put(w);
            put("#"), put(std::to_string(which)), put("}");
            break;
        }
        case 'I': {
            path(value);
            put(value ? "::<" : "<");
            for (bool more = false; ok && !eat('E'); more = true) {
                if (more) put(", ");
                if (eat('L')) lifetime(base62());
                else if (eat('K')) constant();
                else type();
            }
            if (open) return ok;
            put(">");
            break;
        }
        case 'B': {
            bool left = false;
            back(from, [&] { left = path(value, open); });
            return left;
        }
        default: ok = false;
        }
        return false;
    }

    void lifetime(u64 n) {
        put("'");
        if (!n) return put("_");
        if (n > bound) return ok = false, void();
        const u64 i = bound - n;
        const char c = static_cast<char>('a' + i % 26);
        put({&c, 1});
        if (i >= 26) put(std::to_string(i / 26));
    }

    // for<'a, 'b>, around what `what` writes.
    template <class F>
    void binder(F what) {
        const u64 n = number('G');
        if (n > 1000) return ok = false, void();
        const u32 was = bound;
        if (n) {
            put("for<");
            for (u64 i = 0; i < n; ++i) {
                if (i) put(", ");
                ++bound, lifetime(1);
            }
            put("> ");
        }
        what();
        bound = was;
    }

    void type() {
        const Deeper d(*this);
        if (!ok) return;
        const size_t from = at;
        const char c = take();
        if (const char* b = basic(c)) return put(b);
        switch (c) {
        case 'A': put("["), type(), put("; "), constant(), put("]"); break;
        case 'S': put("["), type(), put("]"); break;
        case 'T': {
            put("(");
            size_t n = 0;
            for (; ok && !eat('E'); ++n) put(n ? ", " : ""), type();
            put(n == 1 ? ",)" : ")");
            break;
        }
        case 'R':
        case 'Q':
            put("&");
            if (eat('L'))
                if (const u64 n = base62()) lifetime(n), put(" ");
            if (c == 'Q') put("mut ");
            type();
            break;
        case 'P': put("*const "), type(); break;
        case 'O': put("*mut "), type(); break;
        case 'F':
            binder([&] {
                if (eat('U')) put("unsafe ");
                if (eat('K')) {
                    std::string abi = eat('C') ? "C" : word();
                    for (char& x : abi)
                        if (x == '_') x = '-';
                    put("extern \""), put(abi), put("\" ");
                }
                put("fn(");
                for (bool more = false; ok && !eat('E'); more = true) put(more ? ", " : ""), type();
                put(")");
                if (!eat('u')) put(" -> "), type();
            });
            break;
        case 'D':
            put("dyn ");
            binder([&] {
                for (bool more = false; ok && !eat('E'); more = true) {
                    if (more) put(" + ");
                    bool open = path(false, true);
                    while (ok && eat('p')) {
                        put(open ? ", " : "<"), open = true;
                        put(word()), put(" = "), type();
                    }
                    if (open) put(">");
                }
            });
            if (!eat('L')) return ok = false, void();
            if (const u64 n = base62()) put(" + "), lifetime(n);
            break;
        case 'W':  // (a type of only some values)
            type(), put(" is "), pattern();
            break;
        case 'B': back(from, [&] { type(); }); break;
        default: at = from, path(false);
        }
    }

    void pattern() {
        const Deeper d(*this);
        if (!ok) return;
        switch (take()) {
        case 'R': constant(), put("..="), constant(); break;
        case 'N': put("!null"); break;
        case 'O':
            for (bool more = false; ok && !eat('E'); more = true) put(more ? " | " : ""), pattern();
            break;
        default: ok = false;
        }
    }

    // A number's digits, in 16s.
    std::string_view hex() {
        const size_t from = at;
        while (ok) {
            const char c = take();
            if (c == '_') return s.substr(from, at - from - 1);
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) ok = false;
        }
        return {};
    }
    static u64 value(std::string_view digits) {
        u64 n = 0;
        for (const char c : digits) n = n << 4 | static_cast<u64>(c <= '9' ? c - '0' : c - 'a' + 10);
        return n;
    }

    // `outer`: not in another, so an expression of its own has braces.
    void constant(bool outer = true) {
        const Deeper d(*this);
        if (!ok) return;
        const size_t from = at;
        const char c = take();
        const auto braced = [&](auto what) {
            if (outer) put("{");
            what();
            if (outer) put("}");
        };
        const auto several = [&] {
            size_t n = 0;
            for (; ok && !eat('E'); ++n) put(n ? ", " : ""), constant(false);
            return n;
        };
        switch (c) {
        case 'p': put("_"); break;
        case 'a': case 'i': case 'l': case 'n': case 's': case 'x':
        case 'h': case 'j': case 'm': case 'o': case 't': case 'y': {
            if (eat('n')) put("-");
            const std::string_view h = hex();
            if (h.size() > 16) put("0x"), put(h);
            else put(std::to_string(value(h)));
            break;
        }
        case 'b': {
            const std::string_view h = hex();
            if (h == "0") put("false");
            else if (h == "1") put("true");
            else ok = false;
            break;
        }
        case 'c': {
            const u64 v = value(hex());
            std::string t = "'";
            if (v == '\t') t += "\\t";
            else if (v == '\n') t += "\\n";
            else if (v == '\r') t += "\\r";
            else if (v == '\'' || v == '\\') t += '\\', t += static_cast<char>(v);
            else if (v < 32 || v == 127) t += "\\u{" + hex_u64(v).substr(2) + "}";
            else if (v <= 0x10ffff) put_utf8(&t, static_cast<u32>(v));
            else ok = false;
            put(t + "'");
            break;
        }
        case 'e': braced([&] { put("*"), text(); }); break;
        case 'R':
            if (eat('e')) text();
            else braced([&] { put("&"), constant(false); });
            break;
        case 'Q': braced([&] { put("&mut "), constant(false); }); break;
        case 'A': braced([&] { put("["), several(), put("]"); }); break;
        case 'T': braced([&] { put("("), several() == 1 ? put(",)") : put(")"); }); break;
        case 'V':
            braced([&] {
                path(true);
                switch (take()) {
                case 'U': break;
                case 'T': put("("), several(), put(")"); break;
                case 'S':
                    put(" { ");
                    for (bool more = false; ok && !eat('E'); more = true) put(more ? ", " : ""), number('s'), put(word()), put(": "), constant(false);
                    put(" }");
                    break;
                default: ok = false;
                }
            });
            break;
        case 'B': back(from, [&] { constant(outer); }); break;
        default: ok = false;
        }
    }

    // A string's bytes, two digits each.
    void text() {
        const std::string_view h = hex();
        if (h.size() % 2) return ok = false, void();
        std::string t = "\"";
        for (size_t i = 0; i < h.size(); i += 2) {
            const char c = static_cast<char>(value(h.substr(i, 2)));
            if (c == '"' || c == '\\') t += '\\', t += c;
            else if (c == '\n') t += "\\n";
            else if (c == '\t') t += "\\t";
            else t += c;
        }
        put(t + "\"");
    }
};

}  // namespace

std::string rust_demangled(std::string_view name) {
    if (!name.starts_with("_R")) return {};
    // (What LLVM or the linker adds after it, ".llvm.1234".)
    const size_t dot = name.find_first_of(".$");
    Name n{name.substr(2, dot == std::string_view::npos ? dot : dot - 2)};
    if (n.peek() < 'A' || n.peek() > 'Z') return {};
    n.path(true);
    // (Then the crate that had it made, which its name does not say.)
    if (n.ok && n.at < n.s.size()) n.quiet = true, n.path(false);
    if (!n.ok || n.at != n.s.size()) return {};
    return std::move(n.out);
}

}  // namespace blit

// Kaitai Struct's expressions parsed (ksyfile.hpp).
#include <cctype>
#include <cstdlib>

#include "ksyfile.hpp"

namespace blit {

namespace {

constexpr int kDeepest = 100;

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

struct Parser {
    std::string_view s;
    size_t i = 0;
    int deep = 0;
    std::string why;

    bool fail(std::string what) {
        if (why.empty()) why = std::move(what) + " in \"" + std::string(s.substr(0, 80)) + "\"";
        return false;
    }
    void space() {
        while (i < s.size() && static_cast<unsigned char>(s[i]) <= ' ') ++i;
    }
    char at(size_t k = 0) const { return i + k < s.size() ? s[i + k] : '\0'; }
    bool take(std::string_view what) {
        space();
        if (!s.substr(i).starts_with(what)) return false;
        const bool word = std::isalpha(static_cast<unsigned char>(what[0])) != 0;
        if (word && (std::isalnum(static_cast<unsigned char>(at(what.size()))) || at(what.size()) == '_')) return false;
        i += what.size();
        return true;
    }
    static bool first(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
    std::string word() {
        const size_t from = i;
        while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_')) ++i;
        return std::string(s.substr(from, i - from));
    }

    static KsExpr two(KsExpr::Op op, KsExpr a, KsExpr b) {
        KsExpr e;
        e.op = op;
        e.args.push_back(std::move(a));
        e.args.push_back(std::move(b));
        return e;
    }
    static KsExpr one(KsExpr::Op op, KsExpr a) {
        KsExpr e;
        e.op = op;
        e.args.push_back(std::move(a));
        return e;
    }

    bool pick(KsExpr* out) {
        if (++deep > kDeepest) return fail("nested too deep");
        if (!level(0, out)) return false;
        if (take("?")) {
            KsExpr e, a, b;
            if (!pick(&a)) return false;
            if (!take(":")) return fail(": expected");
            if (!pick(&b)) return false;
            e.op = KsExpr::kPick;
            e.args.push_back(std::move(*out));
            e.args.push_back(std::move(a));
            e.args.push_back(std::move(b));
            *out = std::move(e);
        }
        --deep;
        return true;
    }

    // The operators that take two, the loosest first.
    struct Op {
        std::string_view text;
        KsExpr::Op op;
    };
    bool level(int n, KsExpr* out) {
        static constexpr Op kOps[][6] = {
            {{"or", KsExpr::kEither}},
            {{"and", KsExpr::kBoth}},
            {},  // (not)
            {{"<=", KsExpr::kLessEq}, {">=", KsExpr::kMoreEq}, {"==", KsExpr::kEq}, {"!=", KsExpr::kNotEq}, {"<", KsExpr::kLess}, {">", KsExpr::kMore}},
            {{"|", KsExpr::kOr}},
            {{"^", KsExpr::kXor}},
            {{"&", KsExpr::kAnd}},
            {{"<<", KsExpr::kShl}, {">>", KsExpr::kShr}},
            {{"+", KsExpr::kAdd}, {"-", KsExpr::kSub}},
            {{"*", KsExpr::kMul}, {"/", KsExpr::kDiv}, {"%", KsExpr::kMod}},
        };
        if (n == 10) return unary(out);
        if (n == 2) {
            if (take("not")) {
                KsExpr a;
                if (++deep > kDeepest) return fail("nested too deep");
                if (!level(2, &a)) return false;
                --deep;
                *out = one(KsExpr::kNot, std::move(a));
                return true;
            }
            return level(3, out);
        }
        if (!level(n + 1, out)) return false;
        for (;;) {
            space();
            const Op* found = nullptr;
            for (const Op& o : kOps[n]) {
                if (o.text.empty()) break;
                // (< is not <<.)
                if (n == 3 && o.text.size() == 1 && at(1) == o.text[0]) continue;
                if (take(o.text)) {
                    found = &o;
                    break;
                }
            }
            if (!found) return true;
            KsExpr b;
            if (!level(n + 1, &b)) return false;
            *out = two(found->op, std::move(*out), std::move(b));
        }
    }

    bool unary(KsExpr* out) {
        space();
        if (at() == '-' || at() == '~') {
            const char c = s[i++];
            KsExpr a;
            if (++deep > kDeepest) return fail("nested too deep");
            if (!unary(&a)) return false;
            --deep;
            *out = one(c == '-' ? KsExpr::kMinus : KsExpr::kInvert, std::move(a));
            return true;
        }
        if (at() == '+') ++i;
        if (!atom(out)) return false;
        for (;;) {
            space();
            if (at() == '[') {
                ++i;
                KsExpr b;
                if (!pick(&b)) return false;
                if (!take("]")) return fail("] expected");
                *out = two(KsExpr::kIndex, std::move(*out), std::move(b));
            } else if (at() == '.' ) {
                ++i;
                space();
                if (!first(at())) return fail("a name expected after .");
                KsExpr e = one(KsExpr::kMember, std::move(*out));
                e.name = word();
                if (e.name == "as" && take("<")) {
                    e.op = KsExpr::kCast;
                    if (!type_name(&e.name)) return false;
                } else if (at() == '(') {
                    ++i;
                    e.op = KsExpr::kCall;
                    if (!list(")", &e.args)) return false;
                }
                *out = std::move(e);
            } else {
                return true;
            }
        }
    }

    // "a::b[]>": to the >.
    bool type_name(std::string* name) {
        const size_t end = s.find('>', i);
        if (end == std::string_view::npos) return fail("> expected");
        name->clear();
        for (const char c : s.substr(i, end - i))
            if (c != ' ') *name += c;
        i = end + 1;
        return true;
    }

    bool list(std::string_view close, std::vector<KsExpr>* out) {
        while (!take(close)) {
            KsExpr e;
            if (!pick(&e)) return false;
            out->push_back(std::move(e));
            if (!take(",") && (space(), at() != close[0])) return fail(std::string(close) + " expected");
        }
        return true;
    }

    // A text in quotes: 'as it is', or "with escapes"; f"with {parts}" where `parts` is given.
    bool quoted(std::string* out, std::vector<KsExpr>* parts) {
        const char q = s[i++];
        auto flush = [&] {
            KsExpr e;
            e.op = KsExpr::kText;
            e.text = std::move(*out);
            out->clear();
            if (!e.text.empty()) parts->push_back(std::move(e));
        };
        for (; i < s.size() && s[i] != q; ++i) {
            if (parts && s[i] == '{') {
                flush();
                ++i;
                KsExpr e;
                if (!pick(&e)) return false;
                space();
                if (at() == ':') i = std::min(s.find('}', i), s.size());  // (how it is written: passed over)
                if (at() != '}') return fail("} expected");
                parts->push_back(std::move(e));
                continue;
            }
            if (s[i] != '\\' || q == '\'' || i + 1 >= s.size()) {
                *out += s[i];
                continue;
            }
            const char c = s[++i];
            if (c == 'u' && i + 4 < s.size()) {
                put_utf8(*out, static_cast<u32>(std::strtoul(std::string(s.substr(i + 1, 4)).c_str(), nullptr, 16)));
                i += 4;
            } else if (c >= '0' && c <= '7') {
                u32 v = 0;
                size_t n = 0;
                for (; n < 3 && at(n) >= '0' && at(n) <= '7'; ++n) v = v * 8 + static_cast<u32>(at(n) - '0');
                i += n - 1;
                put_utf8(*out, v);
            } else {
                static constexpr std::string_view kFrom = "abtnvfre", kTo = "\a\b\t\n\v\f\r\x1b";
                const size_t k = kFrom.find(c);
                *out += k == std::string_view::npos ? c : kTo[k];
            }
        }
        if (i >= s.size()) return fail("a quote that is not closed");
        ++i;
        if (parts) flush();
        return true;
    }

    bool number(KsExpr* out) {
        std::string d;
        const size_t from = i;
        int base = 10;
        if (at() == '0' && (at(1) == 'x' || at(1) == 'X')) base = 16, i += 2;
        else if (at() == '0' && (at(1) == 'b' || at(1) == 'B')) base = 2, i += 2;
        else if (at() == '0' && (at(1) == 'o' || at(1) == 'O')) base = 8, i += 2;
        auto digits = [&] {
            for (; i < s.size() && (s[i] == '_' || (base == 16 ? std::isxdigit(static_cast<unsigned char>(s[i])) != 0 : std::isdigit(static_cast<unsigned char>(s[i])) != 0)); ++i)
                if (s[i] != '_') d += s[i];
        };
        digits();
        bool real = false;
        // (1.5, 1e3; not 1.to_s)
        if (base == 10 && at() == '.' && std::isdigit(static_cast<unsigned char>(at(1)))) real = true, d += s[i++], digits();
        if (base == 10 && (at() == 'e' || at() == 'E') && (std::isdigit(static_cast<unsigned char>(at(1))) || ((at(1) == '-' || at(1) == '+') && std::isdigit(static_cast<unsigned char>(at(2)))))) {
            real = true;
            d += s[i++];
            if (!std::isdigit(static_cast<unsigned char>(at()))) d += s[i++];
            digits();
        }
        if (d.empty()) return fail("a number expected at " + std::string(s.substr(from, 8)));
        if (real) return out->op = KsExpr::kFloat, out->real = std::strtod(d.c_str(), nullptr), true;
        out->op = KsExpr::kInt;
        const u64 v = std::strtoull(d.c_str(), nullptr, base);
        out->number = static_cast<i64>(v);
        out->past = v >> 63;
        return true;
    }

    bool atom(KsExpr* out) {
        space();
        const char c = at();
        if (std::isdigit(static_cast<unsigned char>(c))) return number(out);
        if (c == '(') {
            ++i;
            return pick(out) && (take(")") || fail(") expected"));
        }
        if (c == '[') {
            ++i;
            out->op = KsExpr::kArray;
            return list("]", &out->args);
        }
        if (c == 'f' && at(1) == '"') {
            ++i;
            out->op = KsExpr::kJoin;
            return quoted(&out->text, &out->args);
        }
        if (c == '"' || c == '\'') {
            out->op = KsExpr::kText;
            if (!quoted(&out->text, nullptr)) return false;
            for (space(); at() == '"' || at() == '\''; space())  // (one after another: one text)
                if (!quoted(&out->text, nullptr)) return false;
            return true;
        }
        if (!first(c)) return fail(c ? "a value expected at \"" + std::string(s.substr(i, 8)) + "\"" : "a value expected at the end");
        std::string w = word();
        if (w == "true" || w == "false") return out->op = KsExpr::kBool, out->number = w == "true", true;
        if ((w == "sizeof" || w == "bitsizeof") && take("<")) {
            out->op = w == "sizeof" ? KsExpr::kSizeOf : KsExpr::kBitSizeOf;
            return type_name(&out->name);
        }
        if (at() == ':' && at(1) == ':') {
            std::vector<std::string> parts{std::move(w)};
            while (at() == ':' && at(1) == ':') {
                i += 2;
                if (!first(at())) return fail("a name expected after ::");
                parts.push_back(word());
            }
            out->op = KsExpr::kEnum;
            out->text = std::move(parts.back());
            parts.pop_back();
            for (const std::string& p : parts) out->name += (out->name.empty() ? "" : "::") + p;
            return true;
        }
        out->op = KsExpr::kName;
        out->name = std::move(w);
        return true;
    }
};

}  // namespace

bool ks_expr(std::string_view text, KsExpr* out, std::string* why) {
    Parser p{text, 0, 0, {}};
    *out = {};
    bool good = p.pick(out);
    if (good) {
        p.space();
        if (p.i < text.size()) good = p.fail("not expected: \"" + std::string(text.substr(p.i, 12)) + "\"");
    }
    if (!good) *why = p.why;
    return good;
}

}  // namespace blit

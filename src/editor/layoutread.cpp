#include "layoutread.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <optional>
#include <set>
#include <utility>

#include "codetokens.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = CodeTokens::kNone;

using Words = std::vector<std::string>;
bool has(const Words& all, std::string_view w) { return std::ranges::find(all, w) != all.end(); }

bool word_byte(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<u8>(c) >= 0x80; }

// Whether a text has a name in it as a whole word.
bool mentions(std::string_view text, std::string_view word) {
    for (size_t at = text.find(word); at != std::string_view::npos; at = text.find(word, at + 1))
        if ((!at || !word_byte(text[at - 1])) && (at + word.size() == text.size() || !word_byte(text[at + word.size()]))) return true;
    return false;
}

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

// ---------------------------------------------------------------- the struct

class StructReader : CodeTokens {
public:
    explicit StructReader(std::string_view text) : CodeTokens(text, sig_tokens(text, {0, text.size()})) {}

    // The struct so named, or (no name) the innermost one with byte `at` in it.
    bool find(std::string_view name, u64 at, LayoutText* out) {
        size_t best = kNone;
        for (size_t i = 0; i < k_.size(); ++i) {
            if (w(i) != "struct" && w(i) != "class") continue;
            if (i && w(i - 1) == "enum") continue;
            const size_t open = opens(i);
            if (open == kNone) continue;
            const size_t past = closed(open, k_.size());
            if (name.empty()) {
                if (k_[i].a <= at && at <= k_[past - 1].b) best = i;  // (a later one is further in)
                continue;
            }
            const Words names = called(i, open, past);
            if (has(names, name)) {
                best = i;
                break;
            }
        }
        if (best == kNone) return false;
        read(best, out);
        return true;
    }

private:
    // The "{" of the struct whose keyword is at i (kNone: it has none here).
    size_t opens(size_t i) const {
        bool based = false;
        for (size_t j = i + 1; j < k_.size() && j < i + 200; ++j) {
            const std::string_view x = w(j);
            if (x == "{") return j;
            if (x == ":") based = true;
            else if (x == "[" && w(j + 1) == "[") j = closed(j, k_.size()) - 1;
            else if (x == "(" && j > i + 1 && (w(j - 1) == "alignas" || w(j - 1) == "_Alignas" || w(j - 1) == "__attribute__" || w(j - 1) == "__declspec")) j = closed(j, k_.size()) - 1;
            else if (x == "<" && j > i + 1) {
                const size_t e = angles(j, k_.size());
                if (e == j) return kNone;
                j = e - 1;
            } else if (!name(j) && x != "::" && !(based && x == ",")) return kNone;
        }
        return kNone;
    }
    // What it is called: its own name, and those a typedef gives it.
    Words called(size_t i, size_t open, size_t past) const {
        Words out;
        size_t last = kNone;
        for (size_t j = i + 1; j < open && w(j) != ":"; ++j) {
            if (w(j) == "(" || (w(j) == "[" && w(j + 1) == "[")) j = closed(j, open) - 1;
            else if (w(j) == "<") j = angles(j, open) - 1;
            else if (name(j) && w(j) != "final" && w(j + 1) != "(") last = j;
        }
        if (last != kNone) out.emplace_back(w(last));
        if (!i || w(i - 1) != "typedef") return out;
        for (size_t j = past; j < k_.size() && w(j) != ";"; ++j) {
            if (name(j) && w(j - 1) != "*" && w(j + 1) != "(" && w(j + 1) != "[" && w(j) != "__attribute__") out.emplace_back(w(j));
            else if (w(j) == "(") j = closed(j, k_.size()) - 1;
        }
        return out;
    }

    void read(size_t i, LayoutText* out) {
        const size_t open = opens(i), past = closed(open, k_.size());
        out->names = called(i, open, past);
        out->name = out->names.empty() ? std::string() : out->names[0];
        size_t at = i;
        for (size_t j = i; j < open; ++j)
            if (w(j) == out->name) at = j;
        out->line = layout_line_of(t_, k_[at].a);
        out->body = {k_[open].b, k_[past - 1].a};
        size_t semi = past;
        while (semi < k_.size() && w(semi) != ";") ++semi;
        out->end = semi < k_.size() ? k_[semi].b : k_[past - 1].b;
        size_t first = i;
        while (first && (w(first - 1) == "typedef" || w(first - 1) == "static" || w(first - 1) == "extern")) --first;
        const size_t nl = k_[first].a ? t_.rfind('\n', k_[first].a - 1) : std::string_view::npos;
        const u64 from = nl == std::string_view::npos ? 0 : nl + 1;
        for (u64 j = from; j < k_[first].a && (t_[j] == ' ' || t_[j] == '\t'); ++j) out->indent += t_[j];
        out->templated = i && w(i - 1) == ">";
        for (size_t j = i; j < open; ++j) out->derived = out->derived || w(j) == ":";
        const std::string_view body = t_.substr(out->body.a, out->body.b - out->body.a);
        for (size_t nl2 = 0; nl2 != std::string_view::npos; nl2 = body.find('\n', nl2 + 1))
            if (trimmed(body.substr(nl2, body.find('\n', nl2 + 1) - nl2)).starts_with("#")) out->conditional = true;
        members(open + 1, past - 1, w(i) == "class", out);
        lines(out);
    }

    void members(size_t i, size_t end, bool hidden, LayoutText* out) {
        u32 part = 0;
        while (i < end) {
            const std::string_view x = w(i);
            if (x == ";") {
                ++i;
                continue;
            }
            if ((x == "public" || x == "private" || x == "protected") && w(i + 1) == ":") {
                hidden = x != "public";
                ++part;
                i += 2;
                continue;
            }
            // To the ";" that ends it, or past the body of a function.
            size_t j = i, brace = kNone;
            bool function = false, pointed = false;
            const bool group = x == "union" || x == "struct" || x == "class" || x == "enum";
            for (; j < end && w(j) != ";"; ++j) {
                const std::string_view y = w(j);
                if (y == "<" && j > i && name(j - 1)) {
                    if (const size_t e = angles(j, end); e != j) j = e - 1;
                } else if (y == "(") {
                    const bool pointer = w(j + 1) == "*" && w(j - 1) != "operator";
                    const bool attribute = j > i && (w(j - 1) == "alignas" || w(j - 1) == "_Alignas" || w(j - 1) == "__attribute__" || w(j - 1) == "decltype" || w(j - 1) == "__declspec");
                    const bool takes = std::exchange(pointed, pointer);  // (`void (*done)(int)`: what it is called with)
                    if (!pointer && !takes && !attribute && brace == kNone && j > i) {
                        function = true;
                        out->constructed = out->constructed || (w(j - 1) == out->name && w(j - 2) != "~");
                    }
                    j = closed(j, end) - 1;
                } else if (y == "[") {
                    j = closed(j, end) - 1;
                } else if (y == "{") {
                    if (brace == kNone) brace = j;
                    j = closed(j, end) - 1;
                    if (function) {
                        ++j;
                        break;
                    }
                } else if (y == "=" && !function) {
                    // (a value: to its end)
                    while (j < end && w(j) != ";" && w(j) != ",") j = w(j) == "(" || w(j) == "[" || w(j) == "{" ? closed(j, end) : w(j) == "<" ? std::max(j + 1, angles(j, end)) : j + 1;
                    --j;
                }
            }
            const bool says_none = x == "using" || x == "typedef" || x == "friend" || x == "static" || x == "static_assert" || x == "_Static_assert" || x == "template" || x == "operator" || x == "explicit" || x == "virtual" || x == "constexpr" || x == "inline";
            const bool declares = group && brace != kNone && brace + 1 < end && closed(brace, end) >= j;  // (`struct Inner {...};`)
            const bool unnamed = declares && (x == "union" || x == "struct") && brace == i + 1;
            if (!function && !says_none && j < end && (!declares || unnamed)) {
                LayoutDecl d;
                d.code = {k_[i].a, k_[j].b};
                d.part = part;
                if (unnamed) d.nameless = true;
                else field(i, j, brace != kNone && group ? closed(brace, j) : i, &d, out);
                if (d.nameless || !d.names.empty()) {
                    out->hidden = out->hidden || hidden;
                    keep(std::move(d), i, out);
                }
            }
            i = std::max(i + 1, function && w(j) != ";" ? j : j + 1);
        }
    }

    // A declaration's fields, each its own; bit fields one after another are one.
    void keep(LayoutDecl d, size_t i, LayoutText* out) const {
        LayoutDecl* const last = out->decls.empty() ? nullptr : &out->decls.back();
        if (d.bits && last && last->bits && last->part == d.part && i && last->code.b == k_[i - 1].b) {
            last->code.b = d.code.b;
            for (LayoutDeclarator& n : d.names) last->names.push_back(std::move(n));
            return;
        }
        d.statement = last ? last->statement + 1 : 0;
        if (d.bits || d.names.size() < 2) return void(out->decls.push_back(std::move(d)));
        for (LayoutDeclarator& n : d.names) {
            LayoutDecl one = d;
            one.names = {std::move(n)};
            out->decls.push_back(std::move(one));
        }
    }

    // The names a field's declaration [i, e) declares; its type's own body ends at `from`.
    void field(size_t i, size_t e, size_t from, LayoutDecl* d, LayoutText* out) const {
        // The type: to the first mark that is a declarator's.
        size_t j = from, type_end = kNone;
        const auto text = [&](size_t a, size_t b) { return a < b ? std::string(t_.substr(k_[a].a, k_[b - 1].b - k_[a].a)) : std::string(); };
        size_t name_at = kNone;
        for (; j < e; ++j) {
            const std::string_view x = w(j);
            if (x == "<") {
                j = std::max(j + 1, angles(j, e)) - 1;
            } else if (x == "[" && w(j + 1) == "[") {
                j = closed(j, e) - 1;
            } else if (x == "(") {
                if (w(j + 1) == "*") {  // void (*done)(int)
                    type_end = j;
                    for (size_t n = j + 1; n < closed(j, e); ++n)
                        if (name(n)) {
                            name_at = n;
                            break;
                        }
                    break;
                }
                j = closed(j, e) - 1;
            } else if (x == "*" || x == "&" || x == "&&") {
                if (type_end == kNone) type_end = j;
            } else if (name(j)) {
                name_at = j;
            } else if (x != "::") {
                break;
            }
        }
        if (name_at == kNone || name_at == i) return;
        if (type_end == kNone) type_end = name_at;
        d->type = text(i, type_end);
        size_t first = type_end;
        while (first < e) {
            LayoutDeclarator n;
            if (first != type_end) {
                name_at = kNone;
                for (size_t k = first; k < e && w(k) != "," && w(k) != "="; ++k)
                    if (name(k) && w(k) != "const" && w(k) != "volatile" && w(k) != "restrict") {
                        name_at = k;
                        break;
                    }
                if (name_at == kNone) return;
            }
            n.name = w(name_at);
            n.before = text(first, name_at);
            size_t k = name_at + 1;
            while (k < e && w(k) != "," && w(k) != "=" && w(k) != "{") {
                d->bits = d->bits || w(k) == ":";
                k = w(k) == "(" || w(k) == "[" ? closed(k, e) : k + 1;
            }
            n.after = text(name_at + 1, k);
            const size_t value = k;
            while (k < e && w(k) != ",") k = w(k) == "(" || w(k) == "[" || w(k) == "{" ? closed(k, e) : w(k) == "<" ? std::max(k + 1, angles(k, e)) : k + 1;
            n.value = text(value, k);
            const bool pointer = n.before.find('*') != std::string::npos;
            bool constant = false;
            for (size_t c = i; c < type_end; ++c) constant = constant || (w(c) == "const" && (c == i || w(c - 1) != "<"));
            if (n.before.find('&') != std::string::npos || (constant && !pointer) || trimmed(n.before).ends_with("const")) out->locked = true;
            d->names.push_back(std::move(n));
            first = k + 1;
        }
    }

    // Each declaration's own lines, with the comments above it and after it.
    void lines(LayoutText* out) const {
        const auto line_start = [&](u64 at) {
            const size_t nl = at ? t_.rfind('\n', at - 1) : std::string_view::npos;
            return nl == std::string_view::npos ? u64{0} : static_cast<u64>(nl + 1);
        };
        for (LayoutDecl& d : out->decls) {
            u64 a = line_start(d.code.a);
            if (!trimmed(t_.substr(a, d.code.a - a)).empty() || a < out->body.a) continue;
            const size_t nl = t_.find('\n', d.code.b);
            const u64 b = nl == std::string_view::npos ? t_.size() : nl + 1;
            const std::string_view rest = trimmed(t_.substr(d.code.b, b - d.code.b));
            if (b > out->body.b || !(rest.empty() || rest.starts_with("//") || (rest.starts_with("/*") && rest.find("*/") == rest.size() - 2))) continue;
            while (a > out->body.a) {
                const u64 up = line_start(a - 1);
                if (up < out->body.a) break;
                const std::string_view l = trimmed(t_.substr(up, a - up));
                if (l.starts_with("//")) {
                    a = up;
                } else if (l.ends_with("*/")) {
                    const size_t from = t_.rfind("/*", a);
                    if (from == std::string_view::npos || from < out->body.a) break;
                    const u64 top = line_start(from);
                    if (top < out->body.a || !trimmed(t_.substr(top, from - top)).empty()) break;
                    a = top;
                } else {
                    break;
                }
            }
            d.lines = {a, b};
        }
    }
};

// ---------------------------------------------------------------- the code

// Arrays that lie in one piece, but for std::vector, which is an array of its own kind here.
constexpr std::string_view kInOnePiece[] = {"array", "span", "basic_string_view", "valarray", "initializer_list", "static_vector", "inplace_vector", "small_vector", "SmallVector", "SmallVectorImpl", "ArrayRef", "MutableArrayRef", "QVector", "QList", "deque"};
// Pointers to one of what they are of.
constexpr std::string_view kSmart[] = {"unique_ptr", "shared_ptr", "weak_ptr", "optional", "atomic", "reference_wrapper", "not_null"};
// Functions that take what they are given as bytes.
constexpr std::string_view kBytes[] = {"fwrite", "fread", "memcpy", "memmove", "memcmp", "read", "write", "pread", "pwrite", "send", "sendto", "recv", "recvfrom", "bit_cast"};
constexpr std::string_view kIndexNames[] = {"i", "j", "k", "n", "at", "idx", "index", "item"};

struct Classed {
    enum Kind : u8 { kNothing, kElement, kArray } what = kNothing;
    LayoutArray::Kind kind = LayoutArray::kOther;
    bool plain = true;
    size_t word = kNone;            // the struct's name among the tokens
    bool alias = false;
};

class Scan {
public:
    Scan(const std::vector<LayoutSource>& files, const LayoutText& s, LayoutCode* out) : files_(files), s_(s), out_(*out), names_(s.names) {
        for (size_t i = 0; i < s.decls.size(); ++i)
            for (const LayoutDeclarator& n : s.decls[i].names) fields_.emplace(n.name, i);
    }

    void run() {
        if (names_.empty()) return;
        parsed_.resize(files_.size());
        // The struct's other names, first: files are read with all of them.
        for (size_t f = 0; f < files_.size(); ++f)
            if (names_in(files_[f].text)) aliases(f);
        for (size_t f = 0; f < files_.size(); ++f)
            if (names_in(files_[f].text)) outside(f);
        for (size_t f = 0; f < files_.size(); ++f) {
            const std::string_view t = files_[f].text;
            if (!parsed_[f].read && !std::ranges::any_of(outer_, [&](const auto& o) { return o.second.arr != kNone && mentions(t, o.first); })) continue;
            if (!parsed_[f].read) outside(f);
            functions(f);
        }
        settle();
    }

private:
    struct Stream {
        LayoutLoop loop;
        std::set<size_t> used, written;
    };
    struct Element {                // one of the struct's, in hand
        size_t stream = kNone;      // the array's loop it came by
        size_t param = kNone;       // the function's parameter it is
        bool self = false;          // *this
        size_t taken = kNone;
    };
    struct Var {
        Words words;                // of its type
        size_t arr = kNone;         // of out_.arrays
        std::optional<Element> element;
        std::string over;           // (a pointer into an array: what of)
        size_t param = kNone;
        size_t init_a = 0, init_b = 0, at = 0;  // the tokens it was made from; where
    };
    struct Outer {
        std::string holder;
        Words words;
        size_t arr = kNone;
        bool element = false;
    };
    struct Loop {
        size_t from = 0, to = 0, body = 0;  // (its header at from, its body from `body` on)
        u32 line = 0;
        std::map<std::string, i64, std::less<>> steps;  // (0: to a place that is not known)
        std::set<std::string, std::less<>> changed;
    };
    struct Order {
        size_t loop = kNone;
        bool in_order = true;
        u64 step = 1;
    };
    struct Given {                  // an element given to a function
        std::string name, scope;
        size_t arg = kNone;         // (kNone: the function is called on it)
        size_t args = 0;
        Element element;
        size_t function = 0;        // by whom
    };
    struct Function {
        std::string name, scope;
        std::vector<Classed::Kind> params;
        bool returns = false;       // one of the struct's
        bool reference = false;     // or a reference
        std::map<size_t, std::set<size_t>> used, written;  // by parameter
        std::set<size_t> self_used, self_written;
        size_t given_a = 0, given_b = 0;  // of given_
    };
    struct Lent {                   // `f(ps[i])`
        size_t use = 0;             // of out_.uses
        std::string name;
        size_t arg = 0, args = 0;
    };
    struct Braces {                 // `f(1, {2, 3})`
        std::string name;
        size_t arg = 0, args = 0, file = 0;
        SigRange at;
    };
    struct File {
        bool read = false;
        SigFile sig;
    };

    // ---- What its words say.

    class File_ : public CodeTokens {  // (the tokens in hand)
    public:
        using CodeTokens::CodeTokens;
        const std::vector<SigToken>& all() const { return k_; }
        SigRange range(size_t a, size_t b) const { return b > a && a < k_.size() ? SigRange{k_[a].a, k_[std::min(b, k_.size()) - 1].b} : SigRange{}; }
        std::string_view text(size_t a, size_t b) const {
            const SigRange r = range(a, b);
            return t_.substr(r.a, r.b - r.a);
        }
    };

    bool names_in(std::string_view text) const {
        return std::ranges::any_of(names_, [&](const std::string& n) { return mentions(text, n); }) || std::ranges::any_of(alias_, [&](const auto& a) { return mentions(text, a.first); });
    }

    // What a declaration's type says: its tokens [i, at), its name at `at`.
    Classed classify(const File_& c, size_t i, size_t at) const {
        Classed r;
        size_t t = kNone;
        for (size_t j = i; j < at; ++j)
            if (c.name(j) && c.w(j + 1) != "::") {
                if (has(names_, c.w(j))) t = j;
                else if (alias_.contains(c.w(j))) t = j, r.alias = true;
                if (t != kNone) break;
            }
        if (t == kNone) return r;
        r.word = t;
        std::vector<size_t> open;  // each "<" around it
        for (size_t j = i; j < t; ++j) {
            if (c.w(j) == "<") open.push_back(j);
            else if (c.w(j) == ">" && !open.empty()) open.pop_back();
        }
        size_t stars = 0;
        for (size_t j = t + 1; j < at; ++j) stars += c.w(j) == "*";
        r.what = Classed::kArray;
        if (r.alias) {
            r.kind = alias_.find(c.w(t))->second;
            r.plain = open.empty() && !stars;
            if (!open.empty() || stars) r.kind = LayoutArray::kOther;
            return r;
        }
        if (open.empty()) {
            const bool many = c.w(at + 1) == "[";
            if (!stars && !many) r.what = Classed::kElement;
            r.kind = stars > 1 || (stars && many) ? LayoutArray::kPointers : stars ? LayoutArray::kPointer : LayoutArray::kFixed;
            return r;
        }
        const std::string_view of = open.back() ? c.w(open.back() - 1) : std::string_view();
        const bool pointers = c.w(t + 1) == "*" || (one_of(of, kSmart) && open.size() > 1);
        if (pointers) return r.kind = LayoutArray::kPointers, r;
        if (one_of(of, kSmart)) {
            r.what = c.w(t + 1) == "[" ? Classed::kArray : Classed::kElement;
            r.kind = LayoutArray::kOther;
            return r;
        }
        if (of == "vector" && open.size() == 1 && c.w(t + 1) == ">") {
            r.kind = LayoutArray::kVector;
            r.plain = !stars;
            return r;
        }
        r.kind = one_of(of, kInOnePiece) || of == "vector" ? LayoutArray::kOther : LayoutArray::kPointers;
        return r;
    }

    static Words words_of(const File_& c, size_t i, size_t at) {
        Words out;
        for (size_t j = i; j < at; ++j)
            if (c.name(j) && !plain_word(c.w(j)) && c.w(j + 1) != "::" && !has(out, c.w(j))) out.emplace_back(c.w(j));
        return out;
    }

    // ---- Outside the functions.

    void aliases(size_t f) {
        const File_ c(files_[f].text, sig_tokens(files_[f].text, {0, files_[f].text.size()}));
        for (size_t i = 0; i < c.all().size(); ++i) {
            const bool is = c.w(i) == "using" && c.name(i + 1) && c.w(i + 2) == "=";
            if (!is && (c.w(i) != "typedef" || c.w(i + 1) == "union" || c.w(i + 1) == "enum")) continue;
            size_t end = i + 1;
            while (end < c.all().size() && c.w(end) != ";" && c.w(end) != "{") ++end;
            if (c.w(end) != ";") continue;
            const size_t name = is ? i + 1 : end - 1, from = is ? i + 3 : i + 1, to = is ? end : end - 1;
            const Classed r = classify(c, from, to);
            if (r.what == Classed::kNothing || !c.name(name)) continue;
            const std::string called(c.w(name));
            if (r.what == Classed::kElement && r.word + 1 == to) {
                if (!has(names_, called)) names_.push_back(called);
            } else if (r.what == Classed::kArray && !(r.kind == LayoutArray::kFixed)) {
                alias_[called] = r.plain ? r.kind : LayoutArray::kOther;
            }
        }
    }

    // A name's place in the classes and functions of the file: its class.
    static std::string holder_of(const SigFile& s, u64 at) {
        std::string out;
        u64 least = ~u64{0};
        for (const SigScope& x : s.scopes)
            if (x.is_class && x.inside.a <= at && at < x.inside.b && x.inside.b - x.inside.a < least) least = x.inside.b - x.inside.a, out = code_last_word(x.name);
        return out;
    }

    void outside(size_t f) {
        const std::string_view text = files_[f].text;
        parsed_[f].read = true;
        parsed_[f].sig = sig_read(text);
        const SigFile& sig = parsed_[f].sig;
        std::vector<std::pair<u64, u64>> bodies;
        for (const Signature& s : sig.sigs)
            if (s.defined && s.brace && s.body.b > s.brace) bodies.emplace_back(s.brace, s.body.b);
        std::ranges::sort(bodies);
        const std::vector<SigToken> all = sig_tokens(text, {0, text.size()});
        everywhere(f, File_(text, all));
        std::vector<SigToken> kept;
        u64 past = 0;
        for (size_t i = 0, b = 0; i < all.size(); ++i) {
            while (b < bodies.size() && bodies[b].second <= all[i].a) ++b;
            if (all[i].a < past) continue;
            if (b < bodies.size() && all[i].a >= bodies[b].first) {
                past = bodies[b].second;
                kept.push_back({all[i].a, all[i].a, SigToken::kMark});
                continue;
            }
            kept.push_back(all[i]);
        }
        const File_ c(text, std::move(kept));
        for (size_t i = 0; i < c.all().size(); ++i) {
            const std::string_view before = i ? c.w(i - 1) : std::string_view(";");
            if (!before.empty() && before != ";" && before != "{" && before != "}" && before != ":") continue;
            Words types;
            const size_t at = c.declared(i, c.all().size(), &types);
            if (at == kNone || c.w(at + 1) == "(" || types.empty()) continue;
            if (file_is_struct(f, c.all()[at].a)) continue;
            declare(f, c, i, at, holder_of(sig, c.all()[at].a), nullptr);
        }
        for (const Signature& s : sig.sigs) {
            if (code_last_word(s.scope) == s_.name && code_last_word(s.name) == s_.name) made_from(f, s);
        }
    }
    // (Whether a place is in the struct's own body: its fields are not arrays of the project's.)
    bool file_is_struct(size_t f, u64 at) const { return f == s_.file && at >= s_.body.a && at < s_.body.b && std::ranges::any_of(s_.decls, [&](const LayoutDecl& d) { return d.code.a <= at && at < d.code.b; }); }

    // The arrays one declaration declares, outside a function or (`locals`) in one.
    void declare(size_t f, const File_& c, size_t i, size_t at, const std::string& holder, std::map<std::string, Var, std::less<>>* locals) {
        const Classed r = classify(c, i, at);
        const Words words = words_of(c, i, at);
        size_t end = at;
        std::vector<size_t> names{at};
        while (end < c.all().size() && c.w(end) != ";" && c.w(end) != "}" && c.w(end) != ")") {
            if (c.w(end) == "(" || c.w(end) == "[" || c.w(end) == "{") {
                end = c.closed(end, c.all().size());
                continue;
            }
            if (c.w(end) == ",") {
                size_t n = end + 1;
                while (c.w(n) == "*" || c.w(n) == "&") ++n;
                if (c.name(n)) names.push_back(n);
            }
            ++end;
        }
        for (const size_t n : names) {
            // (`Particle a, b[4]`: each says for itself whether it is several.)
            Classed own = r;
            if (n != at && r.what != Classed::kNothing && r.kind != LayoutArray::kVector && r.kind != LayoutArray::kOther && !r.alias) {
                const bool star = c.w(n - 1) == "*", many = c.w(n + 1) == "[";
                own.what = star || many ? Classed::kArray : Classed::kElement;
                own.kind = star && many ? LayoutArray::kPointers : star ? LayoutArray::kPointer : LayoutArray::kFixed;
            }
            Var v;
            v.words = words, v.at = n;
            if (own.what == Classed::kElement) v.element = Element{};
            if (own.what == Classed::kArray) v.arr = array(f, c, i, n, holder, own, names.size() == 1, locals != nullptr);
            if (locals) (*locals)[std::string(c.w(n))] = std::move(v);
            else outer_.emplace(std::string(c.w(n)), Outer{holder, words, v.arr, own.what == Classed::kElement});
        }
    }
    size_t array(size_t f, const File_& c, size_t i, size_t n, const std::string& holder, const Classed& r, bool alone, bool local) {
        LayoutArray a;
        a.kind = r.kind, a.name = c.w(n), a.holder = holder, a.file = f;
        a.alone = alone, a.plain = r.plain, a.local = local;
        for (size_t j = i; j < n; ++j) a.away = a.away || c.w(j) == "extern";
        size_t e = n + 1;
        if (r.kind == LayoutArray::kFixed && c.w(e) == "[") {
            const size_t past = c.closed(e, c.all().size());
            const size_t word = r.word && (c.w(r.word - 1) == "struct" || c.w(r.word - 1) == "class") ? r.word - 1 : r.word;
            a.type = c.range(word, past);
            a.type_word = c.range(word, r.word + 1);
            a.count = c.range(e + 1, past - 1);
            if (c.w(past) == "[" || r.word + 1 != n) a.plain = false;  // (rows of them)
            e = past;
        }
        if (c.w(e) == "=" || c.w(e) == "{" || c.w(e) == "(") {
            size_t to = e;
            while (to < c.all().size() && c.w(to) != ";" && c.w(to) != "," && c.w(to) != ")") to = c.w(to) == "(" || c.w(to) == "[" || c.w(to) == "{" ? c.closed(to, c.all().size()) : c.w(to) == "<" ? std::max(to + 1, c.angles(to, c.all().size())) : to + 1;
            a.value = c.range(e, to);
        }
        out_.arrays.push_back(std::move(a));
        return out_.arrays.size() - 1;
    }

    // Places anywhere in a file that say something of the struct whole.
    void everywhere(size_t f, const File_& c) {
        const size_t end = c.all().size();
        const auto place = [&](std::vector<LayoutPlace>& to, size_t i, std::string why) { to.push_back({f, c.all()[i].a, std::move(why)}); };
        for (size_t i = 0; i < end; ++i) {
            if (!c.name(i)) continue;
            const std::string_view x = c.w(i);
            if (one_of(x, kBytes) && (c.w(i + 1) == "(" || c.w(i + 1) == "<")) {
                size_t open = i + 1;
                if (c.w(open) == "<") open = std::max(open, c.angles(open, end));
                for (size_t j = i + 1, e = c.w(open) == "(" ? c.closed(open, end) : open; j < e; ++j)
                    if (has(names_, c.w(j)) && (x == "bit_cast" || c.w(j - 1) == "(" || c.w(j - 1) == "struct")) {
                        place(out_.bytes, i, std::string(x) + "() takes it as bytes");
                        break;
                    }
            }
            if (x == "reinterpret_cast" && c.w(i + 1) == "<")
                for (size_t j = i + 1, e = c.angles(i + 1, end); j < e; ++j)
                    if (has(names_, c.w(j))) place(out_.bytes, i, "bytes are taken for it"), j = e;
            if (x == "offsetof" && (has(names_, c.w(i + 2)) || has(names_, c.w(i + 3)))) place(out_.bytes, i, "a field's place in it is asked for");
            if (!has(names_, x)) continue;
            // Another struct so called.
            if (i && (c.w(i - 1) == "struct" || c.w(i - 1) == "class") && (c.w(i + 1) == "{" || c.w(i + 1) == ":") && !(f == s_.file && layout_line_of(files_[f].text, c.all()[i].a) == s_.line) && x == s_.name) {
                place(out_.others, i, "another struct is called " + s_.name);
                continue;
            }
            if (f == s_.file && c.all()[i].a < s_.body.a && layout_line_of(files_[f].text, c.all()[i].a) == s_.line) continue;
            vector_at(f, c, i);
            // Values by their places: S{1, 2}, (struct S){1, 2}, S p = {1, 2}, S ps[] = {{1, 2}, {3, 4}}, vector<S> ps{{1, 2}}.
            if (c.w(i + 1) == "{") {
                if (!(i && (c.w(i - 1) == "struct" || c.w(i - 1) == "class"))) init(f, c, i + 1);
                continue;
            }
            if (c.w(i + 1) == ")" && c.w(i + 2) == "{" && (c.w(i - 1) == "(" || (c.w(i - 1) == "struct" && c.w(i - 2) == "("))) {
                init(f, c, i + 2);
                continue;
            }
            size_t j = i + 1;
            bool several = false;
            if (c.w(j) == "[" || c.w(j) == "," || c.w(j) == ">") {  // (in a container's arguments)
                while (j < end && c.w(j) != ">" && c.w(j) != ";" && c.w(j) != "(" && c.w(j) != "{") ++j;
                if (c.w(j) != ">") continue;
                several = true;
                ++j;
            }
            while (c.w(j) == "const" || c.w(j) == "&") ++j;
            if (!several && c.w(j) == "*") continue;
            if (several && c.w(j) == "{") {  // std::vector<S>{{1, 2}}
                each(f, c, j);
                continue;
            }
            while (c.name(j)) {
                ++j;
                bool rows = several;
                while (c.w(j) == "[") rows = true, j = c.closed(j, end);
                if (c.w(j) == "=" && c.w(j + 1) == "{") ++j;
                if (c.w(j) == "{") {
                    if (rows) each(f, c, j);
                    else init(f, c, j);
                    j = c.closed(j, end);
                }
                while (j < end && c.w(j) != "," && c.w(j) != ";" && c.w(j) != ")" && c.w(j) != "{") j = c.w(j) == "(" || c.w(j) == "[" ? c.closed(j, end) : j + 1;
                if (c.w(j) != "," || !c.name(j + 1) || c.name(j + 2)) break;
                ++j;
            }
        }
    }
    // "std::vector<S>" with the struct's name at i.
    void vector_at(size_t f, const File_& c, size_t i) {
        size_t a = i;
        while (a >= 2 && c.w(a - 1) == "::" && c.name(a - 2)) a -= 2;  // (its namespace)
        if (a && (c.w(a - 1) == "struct" || c.w(a - 1) == "class")) --a;
        if (a < 2 || c.w(a - 1) != "<" || c.w(a - 2) != "vector" || (c.w(i + 1) != ">" && c.w(i + 1) != ",")) return;
        a -= 2;
        if (a >= 2 && c.w(a - 1) == "::" && c.w(a - 2) == "std") a -= 2;
        LayoutVector v;
        v.file = f;
        size_t past = i + 2;
        if (c.w(i + 1) == ",") {
            v.why = "it has an allocator of its own";
            past = std::max(past, c.angles(i, c.all().size()));
        }
        v.at = c.range(a, past);
        if (a && (c.w(a - 1) == "<" || c.w(a - 1) == ",") && c.w(past) != "&" && !c.name(past)) v.why = "it is inside another type";
        if (c.w(past) == "*") v.why = "it is behind a pointer";
        if (c.w(past) == "::") v.why = "a type of the vector's own is named";
        if (f == s_.file && c.all()[i].a > s_.body.a && c.all()[i].a < s_.body.b) v.why = "it is in " + s_.name + " itself";
        if ((c.w(past) == "{" && c.w(past + 1) != "}") || (c.w(past) == "(" && split(c, past).size() > 1)) v.why = "it is made from a list of values";
        out_.vectors.push_back(std::move(v));
    }
    static std::vector<std::pair<size_t, size_t>> split(const File_& c, size_t open) {
        const size_t end = c.closed(open, c.all().size()) - 1;
        std::vector<std::pair<size_t, size_t>> out;
        size_t from = open + 1;
        for (size_t j = open + 1; j <= end; ++j) {
            const std::string_view x = c.w(j);
            if (j < end && (x == "(" || x == "[" || x == "{")) {
                j = c.closed(j, end) - 1;
            } else if (j < end && x == "<" && j && c.name(j - 1)) {
                if (const size_t e = c.angles(j, end); e != j) j = e - 1;
            } else if (j == end || x == ",") {
                if (j > from) out.emplace_back(from, j);
                from = j + 1;
            }
        }
        return out;
    }
    void init(size_t f, const File_& c, size_t open) {
        LayoutInit n;
        n.file = f;
        n.braces = c.range(open, c.closed(open, c.all().size()));
        for (const auto& [a, b] : split(c, open)) {
            n.values.push_back(c.range(a, b));
            n.names.emplace_back(c.w(a) == "." && c.name(a + 1) ? c.w(a + 1) : std::string_view());
        }
        if (n.values.empty() || std::ranges::contains(out_.inits, n.braces.a, [&](const LayoutInit& o) { return o.file == f ? o.braces.a : ~u64{0}; })) return;
        out_.inits.push_back(std::move(n));
    }
    void each(size_t f, const File_& c, size_t open) {
        const auto items = split(c, open);
        // ({{ {1, 2}, {3, 4} }}: std::array's own braces.)
        if (items.size() == 1 && c.w(items[0].first) == "{") {
            const auto inner = split(c, items[0].first);
            if (!inner.empty() && std::ranges::all_of(inner, [&](const auto& x) { return c.w(x.first) == "{"; }) && s_.decls.size() != inner.size()) return each(f, c, items[0].first);
        }
        for (const auto& [a, b] : items) {
            size_t at = a;
            if (c.w(at) == "[") {  // [3] = {...}
                at = c.closed(at, b);
                if (c.w(at) == "=") ++at;
            }
            if (c.w(at) == "{") init(f, c, at);
            else if (!(items.size() == 1 && c.w(a) == "0") && c.w(at + 1) != "{" && c.w(at) != "(") out_.order.push_back({f, c.all()[a].a, "values for several of it without braces of their own"});
        }
    }

    // A constructor's list of what each field is made from.
    void made_from(size_t f, const Signature& s) {
        if (!s.brace || s.body.a >= s.brace) return;
        const File_ c(files_[f].text, sig_tokens(files_[f].text, {s.body.a, s.brace}));
        for (size_t i = 0; i < c.all().size(); ++i) {
            if (c.w(i) != "(" && c.w(i) != "{") continue;
            const size_t e = c.closed(i, c.all().size());
            for (size_t j = i + 1; j + 1 < e; ++j)
                if (c.name(j) && c.w(j - 1) != "." && c.w(j - 1) != "->" && fields_.contains(c.w(j)) && std::ranges::none_of(s.params, [&](const SigParam& p) { return p.called == c.w(j); }))
                    out_.order.push_back({f, c.all()[j].a, std::string(c.w(i - 1)) + " is made from " + std::string(c.w(j)) + ", which must come before it"});
            i = e - 1;
        }
    }

    // ---- In a function.

    void functions(size_t f) {
        const std::string_view text = files_[f].text;
        for (const Signature& s : parsed_[f].sig.sigs) {
            std::vector<bool>& refs = refs_.emplace(std::string(code_last_word(s.name)), std::vector<bool>())->second;
            for (const SigParam& p : s.params) {
                const std::string_view d = text.substr(p.decl.a, p.decl.b - p.decl.a);
                refs.push_back(d.find('&') != std::string_view::npos && d.find("&&") == std::string_view::npos && !mentions(d, "const"));
            }
            if (!s.defined || !s.brace || s.body.b <= s.brace) continue;
            fn_ = {};
            fn_.reference = has(s.returns_words, "&");
            fn_.name = code_last_word(s.name), fn_.scope = code_last_word(s.scope);
            fn_.returns = std::ranges::any_of(names_, [&](const std::string& n) { return has(s.returns_words, n); }) && !has(s.returns_words, "<") && !has(s.returns_words, "*");
            file_ = f;
            locals_.clear(), loops_.clear(), streams_.clear(), all_names_.clear();
            on_self_ = has(names_, fn_.scope);
            for (size_t p = 0; p < s.params.size(); ++p) {
                const File_ c(text, sig_tokens(text, {s.params[p].decl.a, s.params[p].decl.b}));
                size_t at = kNone;
                for (size_t j = 0; j < c.all().size(); ++j)
                    if (s.params[p].name.a == c.all()[j].a) at = j;
                Classed r = classify(c, 0, at == kNone ? c.all().size() : at);
                if (at == kNone && r.what == Classed::kArray && r.kind == LayoutArray::kFixed) r.what = Classed::kElement;
                fn_.params.push_back(r.what == Classed::kArray && r.kind == LayoutArray::kPointer ? Classed::kElement : r.what);
                if (at == kNone) continue;
                Var v;
                v.words = words_of(c, 0, at);
                v.param = p;
                if (r.what == Classed::kElement) v.element = Element{.param = p};
                if (r.what == Classed::kArray) {
                    if (r.kind == LayoutArray::kFixed) r.kind = LayoutArray::kPointer;
                    v.arr = array(f, c, 0, at, {}, r, true, true);
                    out_.arrays[v.arr].parameter = true;
                }
                locals_[std::string(c.w(at))] = std::move(v);
            }
            const File_ c(text, sig_tokens(text, {s.brace, s.body.b}));
            for (size_t i = 0; i < c.all().size(); ++i)
                if (c.name(i)) all_names_.emplace(c.w(i));
            c_ = &c;
            fn_.given_a = given_.size();
            walk();
            fn_.given_b = given_.size();
            c_ = nullptr;
            // Its loops, each a stream of its own from here on.
            const size_t from = all_streams_.size();
            for (size_t g = fn_.given_a; g < given_.size(); ++g)
                if (given_[g].element.stream != kNone) given_[g].element.stream += from;
            for (Stream& x : streams_) all_streams_.push_back(std::move(x));
            functions_.push_back(std::move(fn_));
        }
    }

    size_t function_at() const { return functions_.size(); }

    void walk() {
        const File_& c = *c_;
        const size_t end = c.all().size();
        for (size_t i = 0; i < end; ++i) {
            const std::string_view x = c.w(i);
            while (!loops_.empty() && loops_.back().to <= i) loops_.pop_back();
            if (x == "{" && i && c.w(i - 1) == "return" && fn_.returns) braces_here(i);
            if (!c.name(i)) continue;
            if (x == "for" || x == "while" || x == "do") {
                i = loop(i, end);
                continue;
            }
            const std::string_view before = i ? c.w(i - 1) : std::string_view();
            const bool begins = !i || before == ";" || before == "{" || before == "}" || before == ")" || before == ":" || before == "else" || before == "do" ||
                                (before == "(" && i >= 2 && (c.w(i - 2) == "for" || c.w(i - 2) == "if" || c.w(i - 2) == "while" || c.w(i - 2) == "switch"));
            if (x == "auto" || (begins && x == "const" && c.w(i + 1) == "auto")) binding(i, end);
            if (begins || (!locals_.empty() && before == ",")) {
                const size_t at = begins ? c.declared(i, end, &(words_ = {})) : kNone;
                if (at != kNone && !(c.w(i) == "return")) {
                    i = local(i, at, end);
                    continue;
                }
            }
            if (before == "." || before == "->" || c.w(i + 1) == "::" || (not_type_word(x) && x != "this")) continue;
            chain(i, end, true);
        }
    }

    // `auto [x, y] = ps[i];`: by the fields' places.
    void binding(size_t i, size_t end) {
        const File_& c = *c_;
        size_t j = i;
        while (c.w(j) == "auto" || c.w(j) == "const" || c.w(j) == "&" || c.w(j) == "&&") ++j;
        if (c.w(j) != "[") return;
        const size_t from = c.closed(j, end);
        if (c.w(from) != "=" && c.w(from) != ":") return;
        for (size_t k = from + 1; k < end && c.w(k) != ";" && c.w(k) != ")"; ++k) {
            if (!c.name(k) || (k > from + 1 && (c.w(k - 1) == "." || c.w(k - 1) == "->"))) continue;
            const Got g = follow(k, end, false);
            const bool returns = c.w(k + 1) == "(" && std::ranges::any_of(functions_, [&](const Function& fn) { return fn.returns && fn.name == c.w(k); });
            if (g.element || g.arr != kNone || returns || has(names_, c.w(k))) {
                out_.order.push_back({file_, c.all()[i].a, "its fields are taken by their places"});
                return;
            }
        }
    }

    // A loop's header read; where to go on from (its header is walked too).
    size_t loop(size_t i, size_t end) {
        const File_& c = *c_;
        const std::string_view x = c.w(i);
        size_t open = i + 1;
        if (x != "do") {
            while (c.name(open)) ++open;
            if (c.w(open) != "(") return i;
        }
        const size_t past = x == "do" ? open : c.closed(open, end);
        size_t to = past;
        while (to < end && c.w(to) != ";" && c.w(to) != "{") to = c.w(to) == "(" || c.w(to) == "[" ? c.closed(to, end) : to + 1;
        to = c.w(to) == "{" ? c.closed(to, end) : to + 1;
        if (x == "while" && c.w(past) == ";") return i;  // (do ... while (x);)
        Loop l;
        l.from = i, l.to = std::min(to, end), l.body = past;
        l.line = layout_line_of(files_[file_].text, c.all()[i].a);
        // What each time round changes.
        const auto step = [&](std::string_view n, i64 by) {
            const auto [it, fresh] = l.steps.emplace(n, by);
            if (!fresh && it->second != by) it->second = it->second && by ? std::max(std::abs(it->second), std::abs(by)) : 0;
        };
        size_t colon = kNone, first = kNone;
        if (x == "for")
            for (size_t j = open + 1; j + 1 < past; ++j) {
                if (c.w(j) == "(" || c.w(j) == "[" || c.w(j) == "{") j = c.closed(j, past) - 1;
                else if (c.w(j) == ";" && first == kNone) first = j;
                else if (c.w(j) == ":" && first == kNone && colon == kNone) colon = j;
                else if (c.w(j) == "?") break;
            }
        if (first != kNone) colon = kNone;
        for (size_t j = first != kNone ? first : i; j < l.to; ++j) {
            if (!c.name(j) || c.w(j - 1) == "." || c.w(j - 1) == "->") continue;
            const std::string_view n = c.w(j);
            if (c.steps(j + 1)) {
                if (c.w(j + 2) == "=") {
                    const std::string number(c.w(j + 3));
                    step(n, std::isdigit(static_cast<unsigned char>(number.empty() ? 'x' : number[0])) ? std::max(1ll, std::atoll(number.c_str())) : 0);
                } else {
                    step(n, 1);
                }
            } else if (j >= 2 && c.steps(j - 2) && c.w(j - 1) == c.w(j - 2)) {
                step(n, 1);
            } else if (c.w(j + 1) == "=" && !(j >= 1 && (c.name(j - 1) || c.w(j - 1) == "*" || c.w(j - 1) == "&") && c.w(j - 1) != "else" && c.w(j - 1) != "do")) {
                // `p = p->next`, `i = next[i]`; `i = i + 2` is a step.
                if (c.w(j + 2) == n && (c.w(j + 3) == "+" || c.w(j + 3) == "-") && c.w(j + 5) != "[") step(n, std::max(1ll, std::atoll(std::string(c.w(j + 4)).c_str())));
                else l.changed.emplace(n);
            }
        }
        for (const std::string& n : l.changed)
            if (l.steps.contains(n)) l.steps[n] = 0;
        if (colon == kNone) {
            loops_.push_back(std::move(l));
            return x == "do" ? i : open;
        }
        // for (S& p : ps)
        size_t at = colon - 1;
        const std::string called(c.name(at) ? c.w(at) : std::string_view());
        const Classed r = classify(c, open + 1, at);
        const bool ref = c.w(at - 1) == "&" || c.w(at - 1) == "&&", star = c.w(at - 1) == "*";
        size_t from = colon + 1;
        Got g = c.name(from) ? follow(from, past, false) : Got{};
        const size_t line_loop = loops_.size();
        bool counts = false;
        for (size_t j = from; j + 1 < past; ++j) counts = counts || c.w(j) == "iota";
        if (!called.empty()) l.steps[called] = counts ? 1 : 0;
        l.steps[" "] = 1;  // (the range's own)
        loops_.push_back(std::move(l));
        if (c.w(open + 1) == "auto" || c.w(open + 1) == "const") binding(open + 1, past);
        // (What its range is made of is code too: rows[i].)
        if (g.arr == kNone || g.end + 1 != past || called.empty()) {
            if (!called.empty()) {
                Var v;
                v.words = words_of(c, open + 1, at);
                if (r.what == Classed::kElement) v.element = Element{};
                if (v.words.empty()) v.words = g.words;
                locals_[called] = std::move(v);
            }
            return colon;
        }
        const LayoutArray::Kind kind = out_.arrays[g.arr].kind;
        const std::string over(c.text(from, g.end));
        Element e;
        e.stream = stream({line_loop, kind != LayoutArray::kPointers, 1}, over);
        LayoutTaken t;
        t.file = file_, t.array = g.arr, t.name = called, t.loop = true;
        t.copy = !ref && !star;
        for (size_t j = open + 1; j < at; ++j) t.constant = t.constant || c.w(j) == "const";
        t.header = c.range(open + 1, past - 1);
        t.of = c.range(from, g.end);
        for (size_t j = from; j < g.end; ++j)
            if (c.w(j) == "(") t.why = "what it goes through is worked out by a call";
        for (const std::string_view n : kIndexNames)
            if (!all_names_.contains(n)) {
                t.free_index = n;
                all_names_.emplace(n);
                break;
            }
        if (t.free_index.empty()) t.why = "no short name is left for its index";
        e.taken = out_.taken.size();
        out_.taken.push_back(std::move(t));
        Var v;
        v.words = {s_.name};
        v.element = e;
        locals_[called] = std::move(v);
        return past - 1;
    }

    // A local variable; where to go on from.
    size_t local(size_t i, size_t at, size_t end) {
        const File_& c = *c_;
        const std::string called(c.w(at));
        size_t open = at + 1;
        while (c.w(open) == "[") open = c.closed(open, end);
        size_t to = open;
        while (to < end && c.w(to) != ";" && c.w(to) != "," && c.w(to) != ")" && !(c.w(to) == ":" && to > open)) to = c.w(to) == "(" || c.w(to) == "[" || c.w(to) == "{" ? c.closed(to, end) : c.w(to) == "<" ? std::max(to + 1, c.angles(to, end)) : to + 1;
        const bool ref = c.w(at - 1) == "&" || c.w(at - 1) == "&&", star = c.w(at - 1) == "*";
        const Classed r = classify(c, i, at);
        const bool given = c.w(open) == "=" || c.w(open) == "(" || c.w(open) == "{";
        // What it is made from, if that is one of ours.
        Got g;
        bool address = false;
        size_t from = open + 1;
        const size_t stop = c.w(open) == "=" ? to : to - 1;
        const bool autos = r.what == Classed::kNothing && words_.empty();
        if (given && (autos || r.what == Classed::kElement || (r.what == Classed::kArray && r.kind == LayoutArray::kPointer))) {
            if (c.w(from) == "&") address = true, ++from;
            if (c.name(from) || c.w(from) == "*") {
                if (c.w(from) == "*" && c.name(from + 1)) ++from, g = follow(from, end, false, true);
                else if (c.name(from)) g = follow(from, end, false);
                if (g.end != stop) {
                    Words words = std::move(g.words);
                    g = {};
                    g.words = std::move(words);
                }
            }
        }
        if (g.element && !(address && !star && !autos)) {
            Var v;
            v.words = {s_.name};
            v.at = at;
            v.element = *g.element;
            const bool held = ref || address || (star && !address);
            if (held && (g.element->stream != kNone || g.array != kNone) && g.array != kNone) {
                LayoutTaken t;
                t.file = file_, t.array = g.array, t.name = called;
                t.pointer = address || star;
                for (size_t j = i; j < at; ++j) t.constant = t.constant || c.w(j) == "const";
                t.header = c.range(i, to + 1);
                t.of = c.range(from, g.array_end), t.index = c.range(g.index_a, g.index_b);
                if (c.w(to) != ";") t.why = "it is declared beside another";
                if (g.index_a == g.index_b) t.why = "its element has no index";
                else unchanged(g.index_a, g.index_b, to, &t);
                for (size_t j = from; j < g.array_end; ++j)
                    if (c.w(j) == "(") t.why = "its array is worked out by a call";
                v.element->taken = out_.taken.size();
                out_.taken.push_back(std::move(t));
                locals_[called] = std::move(v);
                return g.end - 1;
            }
            v.element->taken = kNone;
            if (!held) {  // a copy: what is used of it is what is read, but its code needs all
                out_.uses.push_back(use(from, g, LayoutUse::kElement));
                locals_[called] = std::move(v);
                return g.end - 1;
            }
            locals_[called] = std::move(v);
            return at;
        }
        if (g.arr != kNone && (autos || star)) {
            Var v;
            v.words = {s_.name};
            v.at = at;
            v.over = c.text(from, g.end);
            if (ref) {
                v.arr = g.arr;  // (another name for it)
                locals_[called] = std::move(v);
                return at;
            }
            LayoutArray a;
            a.kind = out_.arrays[g.arr].kind == LayoutArray::kPointers ? LayoutArray::kPointers : LayoutArray::kPointer;
            if (autos && !star && !address && out_.arrays[g.arr].kind != LayoutArray::kFixed && out_.arrays[g.arr].kind != LayoutArray::kPointer && !g.iterator) a.kind = out_.arrays[g.arr].kind;
            a.name = called, a.file = file_, a.local = true;
            v.arr = out_.arrays.size();
            out_.arrays.push_back(std::move(a));
            locals_[called] = std::move(v);
            return at;
        }
        if (r.what != Classed::kNothing) {
            declare(file_, c, i, at, {}, &locals_);
            if (Var& v = locals_[called]; v.arr != kNone && star && given) v.over = {};
            return at;
        }
        // (Every name it declares: another's of the same name is not meant from here on.)
        Var v;
        v.words = autos ? g.words : words_;
        v.at = at, v.init_a = given ? from : 0, v.init_b = given ? stop : 0;
        locals_[called] = v;
        for (size_t j = to; c.w(j) == ",";) {
            size_t n = j + 1;
            while (c.w(n) == "*" || c.w(n) == "&") ++n;
            if (!c.name(n) || c.w(j - 1) == "(") break;
            if (c.w(n + 1) != "=" && c.w(n + 1) != ";" && c.w(n + 1) != "," && c.w(n + 1) != "[") break;
            v.at = n, v.init_a = v.init_b = 0;
            size_t e = n + 1;
            while (e < end && c.w(e) != ";" && c.w(e) != "," && c.w(e) != ")") e = c.w(e) == "(" || c.w(e) == "[" || c.w(e) == "{" ? c.closed(e, end) : e + 1;
            if (c.w(n + 1) == "=") v.init_a = n + 2, v.init_b = e;
            locals_[std::string(c.w(n))] = v;
            j = e;
        }
        return at;
    }

    // Whether an index says the same from here to its block's end.
    void unchanged(size_t a, size_t b, size_t from, LayoutTaken* t) const {
        const File_& c = *c_;
        i64 deep = 0;
        size_t end = from;
        for (; end < c.all().size(); ++end) {
            if (c.w(end) == "{") ++deep;
            else if (c.w(end) == "}" && --deep < 0) break;
        }
        for (size_t j = a; j < b; ++j) {
            if (c.w(j) == "(" || c.w(j) == "=" || c.steps(j)) return void(t->why = "its index is worked out where it is taken");
            if (!c.name(j)) continue;
            for (size_t k = from; k < end; ++k)
                if (c.w(k) == c.w(j) && (c.steps(k + 1) || c.w(k + 1) == "=" || (k >= 2 && c.steps(k - 2) && c.w(k - 1) == c.w(k - 2)) || (c.w(k - 1) == "&" && !c.name(k - 2)))) return void(t->why = std::string(c.w(j)) + " changes while it is in use");
        }
    }

    // ---- An expression that begins with a name.

    struct Got {
        std::optional<Element> element;  // it is one of the struct's
        size_t arr = kNone;              // it is an array of them
        size_t field = kNone;            // it is a field of one
        size_t end = 0;                  // the token after it
        size_t array = kNone, array_end = 0, index_a = 0, index_b = 0;  // where its element is of
        std::string method;              // how it was asked for one: "at", "back"
        size_t field_at = kNone;         // the field's token
        bool iterator = false;
        bool called = false;             // a function of an element, or of an array, was called
        size_t method_at = kNone;
        Words words;
    };

    const Outer* outer(std::string_view name, const Words& owner, bool member) const {
        const auto [a, b] = outer_.equal_range(name);
        const Outer *only = nullptr, *any = nullptr;
        size_t ours = 0, others = 0;
        for (auto it = a; it != b; ++it) {
            const Outer& o = it->second;
            if (!o.holder.empty() && has(owner, o.holder)) return &o;
            if (o.holder.empty() && !member) only = &o;
            if (o.arr != kNone || o.element) ++ours, any = &o;
            else ++others;
        }
        if (only) return only;
        // (Whose member it is cannot be told: ours, if no other class has one so called.)
        return member && ours && !others ? any : nullptr;
    }

    Element pointed(const Var* v, std::string_view name, size_t at) {
        Element e;
        for (size_t l = loops_.size(); l-- > 0;) {
            const auto it = loops_[l].steps.find(name);
            const bool moved = loops_[l].changed.contains(name);
            if (it == loops_[l].steps.end() && !moved) continue;
            const bool in_order = !moved && it->second;
            e.stream = stream({l, in_order, in_order ? static_cast<u64>(std::abs(it->second)) : 1}, v && !v->over.empty() ? v->over : std::string(name));
            return e;
        }
        if (v) e.param = v->param;
        // (Taken from a table of pointers in a loop: `S* p = list[i];`)
        if (v && e.param == kNone && !loops_.empty() && v->at >= loops_.back().body && v->at < at) e.stream = stream({loops_.size() - 1, false, 1}, std::string(name));
        return e;
    }

    // Follows what a name and what comes after it lead to. `says`: its uses are kept.
    Got follow(size_t i, size_t end, bool says, bool deref = false) {
        const File_& c = *c_;
        Got g;
        g.end = i + 1;
        const std::string_view x = c.w(i);
        const Var* var = nullptr;
        if (x == "this") {
            if (on_self_) g.element = Element{.self = true};
            else g.words = {fn_.scope};
        } else if (const auto it = locals_.find(x); it != locals_.end()) {
            var = &it->second;
            g.words = var->words, g.arr = var->arr, g.element = var->element;
        } else if (const auto f = fields_.find(x); on_self_ && f != fields_.end()) {
            g.field = f->second, g.field_at = i;
            g.element = Element{.self = true};
        } else if (const Outer* const o = outer(x, {fn_.scope}, false)) {
            g.words = o->words, g.arr = o->arr;
            if (o->element) g.element = Element{};
        }
        if (g.arr != kNone && out_.arrays[g.arr].kind == LayoutArray::kPointer && deref) {
            g.element = pointed(var, x, i);
            g.arr = kNone;
            if (c.w(g.end) == ")") ++g.end;
        } else if (deref && c.w(g.end) == ")") {
            ++g.end;
        }
        for (size_t j = g.end; j < end; j = g.end) {
            const std::string_view t = c.w(j);
            if (t == "[") {
                const size_t past = c.closed(j, end);
                if (g.arr != kNone) take(&g, i, j, j + 1, past - 1, {});
                g.end = past;
                continue;
            }
            if (t == "(" && g.field == kNone) {
                g.end = c.closed(j, end);
                const auto fn = std::ranges::find_if(functions_, [&](const Function& k) { return k.name == c.w(j - 1); });
                g.words = {}, g.arr = kNone, g.element.reset();
                if (fn != functions_.end() && fn->returns) g.words = {s_.name};
                continue;
            }
            if (t != "." && t != "->") break;
            size_t m = j + 1;
            if (c.w(m) == "template") ++m;
            if (!c.name(m)) break;
            const std::string_view n = c.w(m);
            const bool call = c.w(m + 1) == "(";
            const size_t past = call ? c.closed(m + 1, end) : m + 1;
            if (g.field != kNone) {  // (a field's own parts)
                g.end = past;
                continue;
            }
            if (g.arr != kNone && !g.element && out_.arrays[g.arr].kind == LayoutArray::kPointer) {
                g.element = pointed(j == i + 1 ? var : nullptr, x, i);
                g.array = kNone;
                g.arr = kNone;
            }
            if (g.element) {
                if (const auto f = fields_.find(n); f != fields_.end()) {
                    g.field = f->second, g.field_at = m;
                    g.end = m + 1;
                    if (call) g.end = past;
                    continue;
                }
                if (call && says) give(*g.element, std::string(n), s_.name, kNone, 0);
                g.called = true, g.method_at = m;
                g.end = past;
                g.element.reset(), g.words = {};
                continue;
            }
            if (g.arr != kNone) {
                if (call && n == "at") {
                    take(&g, i, j, m + 2, past - 1, "at");
                } else if (call && (n == "front" || n == "back")) {
                    take(&g, i, j, m, m, std::string(n));
                } else if (call) {
                    g.iterator = n == "begin" || n == "cbegin" || n == "data" || n == "rbegin";
                    g.method = n, g.method_at = m;
                    g.array = g.arr, g.array_end = j;
                    g.called = true;
                    g.end = past;
                    if (!g.iterator || c.w(past) == "." || c.w(past) == "->") {
                        g.arr = kNone, g.words = {};
                        return g;
                    }
                    return g;
                }
                g.end = past;
                continue;
            }
            const Outer* const o = outer(n, g.words, true);
            g.words = o && !call ? o->words : Words{};
            if (o && !call) {
                g.arr = o->arr;
                if (o->element) g.element = Element{};
            }
            g.end = past;
        }
        return g;
    }
    // An element taken out of the array in hand.
    void take(Got* g, size_t from, size_t array_end, size_t a, size_t b, std::string method) {
        const File_& c = *c_;
        g->array = g->arr, g->array_end = array_end, g->index_a = a, g->index_b = b, g->method = std::move(method);
        Element e;
        if (a < b) {
            const Order o = order(a, b, from, 0);
            const bool pointers = out_.arrays[g->arr].kind == LayoutArray::kPointers;
            if (o.loop != kNone) e.stream = stream({o.loop, o.in_order && !pointers, o.step}, std::string(c.text(from, array_end)));
        }
        g->arr = kNone;
        g->element = e;
    }

    // Which loop an index goes round with, and how.
    Order order(size_t a, size_t b, size_t at, u32 deep) {
        const File_& c = *c_;
        for (size_t l = loops_.size(); l-- > 0;) {
            const Loop& loop = loops_[l];
            if (at < loop.from || at >= loop.to) continue;
            for (size_t j = a; j < b; ++j) {
                if (!c.name(j) || (j > a && (c.w(j - 1) == "." || c.w(j - 1) == "->"))) continue;
                const std::string_view n = c.w(j);
                // (Inside another array's brackets, or a call's: it is looked up.)
                bool looked = false, scaled = false;
                for (size_t k = a; k < j; ++k)
                    if ((c.w(k) == "[" || (c.w(k) == "(" && k > a && c.name(k - 1))) && c.closed(k, b) > j) looked = looked || !(c.w(k) == "(" && (c.w(k - 1) == "size_t" || c.w(k - 1) == "int" || c.w(k - 1) == "static_cast"));
                u64 by = 1;
                const std::string_view before = j > a ? c.w(j - 1) : std::string_view(), after = j + 1 < b ? c.w(j + 1) : std::string_view();
                const auto number = [&](size_t k) { return k >= a && k < b && c.all()[k].kind == SigToken::kNumber ? static_cast<u64>(std::max(1ll, std::atoll(std::string(c.w(k)).c_str()))) : u64{0}; };
                if (after == "*" || before == "*") {
                    by = number(after == "*" ? j + 2 : j - 2);
                    scaled = !by;
                } else if (after == "<<") {
                    by = number(j + 2) && number(j + 2) < 32 ? u64{1} << number(j + 2) : 0;
                    scaled = !by;
                } else if (after == "/" || (after == ">" && j + 2 < b && c.w(j + 2) == ">") || after == "^" || before == "^") {
                    looked = true;
                }
                const auto it = loop.steps.find(n);
                if (it != loop.steps.end()) {
                    if (looked || scaled || !it->second) return {l, false, 1};
                    return {l, true, by * static_cast<u64>(std::abs(it->second))};
                }
                if (loop.changed.contains(n)) return {l, false, 1};
                if (const auto v = locals_.find(n); v != locals_.end() && v->second.at >= loop.body && v->second.at < loop.to && v->second.init_b > v->second.init_a && deep < 4) {
                    Order o = order(v->second.init_a, v->second.init_b, at, deep + 1);
                    if (o.loop != kNone) {
                        if (looked || scaled) o.in_order = false, o.step = 1;
                        else if (o.in_order) o.step *= by;
                        return o;
                    }
                    for (size_t k = v->second.init_a; k < v->second.init_b; ++k)
                        if (c.w(k) == "(" && c.name(k - 1)) return {l, false, 1};  // (rand())
                }
            }
            for (size_t j = a; j < b; ++j)
                if (c.w(j) == "(" && j > a && c.name(j - 1)) return {l, false, 1};
        }
        return {};
    }

    size_t stream(const Order& o, const std::string& over) {
        const Loop& l = loops_[o.loop];
        for (size_t i = 0; i < streams_.size(); ++i) {
            const LayoutLoop& x = streams_[i].loop;
            if (x.line == l.line && x.over == over && x.in_order == o.in_order && x.step == o.step) return i;
        }
        Stream s;
        s.loop.path = files_[file_].path, s.loop.function = fn_.name, s.loop.line = l.line;
        s.loop.over = over, s.loop.in_order = o.in_order, s.loop.step = std::max<u64>(1, o.step);
        streams_.push_back(std::move(s));
        return streams_.size() - 1;
    }

    void touch(const Element& e, size_t field, bool write) {
        if (e.stream != kNone) {
            streams_[e.stream].used.insert(field);
            if (write) streams_[e.stream].written.insert(field);
        }
        if (e.param != kNone) {
            fn_.used[e.param].insert(field);
            if (write) fn_.written[e.param].insert(field);
        }
        if (e.self) {
            fn_.self_used.insert(field);
            if (write) fn_.self_written.insert(field);
        }
    }
    void whole(const Element& e, bool write) {
        for (size_t f = 0; f < s_.decls.size(); ++f) touch(e, f, write);
    }
    void give(const Element& e, std::string name, std::string scope, size_t arg, size_t args) {
        if (e.stream == kNone && e.param == kNone && !e.self) return;
        given_.push_back({std::move(name), std::move(scope), arg, args, e, function_at()});
    }

    LayoutUse use(size_t from, const Got& g, LayoutUse::What what) const {
        const File_& c = *c_;
        LayoutUse u;
        u.what = what, u.file = file_, u.array = g.array, u.all = c.range(from, g.end);
        if (g.array != kNone) u.of = c.range(from, g.array_end), u.index = c.range(g.index_a, g.index_b), u.method = g.method;
        if (g.element) u.taken = g.element->taken;
        if (g.field != kNone) {
            u.field = g.field, u.name = c.w(g.field_at);
            u.all = c.range(from, g.field_at + 1);
        }
        return u;
    }

    // The call that [a, b) is an argument of: its name's token, which one it is, of how many.
    bool argument(size_t a, size_t b, size_t* name, size_t* arg, size_t* args) const {
        const File_& c = *c_;
        const std::string_view before = a ? c.w(a - 1) : std::string_view(), after = c.w(b);
        if ((before != "(" && before != ",") || (after != ")" && after != ",")) return false;
        size_t j = a - 1, n = 0;
        while (j && c.w(j) != "(") {
            if (c.w(j) == ")" || c.w(j) == "]" || c.w(j) == "}") {
                j = c.opened(j, 0);
                if (!j) return false;
            } else if (c.w(j) == ",") {
                ++n;
            } else if (c.w(j) == ";" || c.w(j) == "{" || c.w(j) == "[") {
                return false;
            }
            --j;
        }
        if (!j || c.w(j) != "(") return false;
        *args = split(c, j).size();
        if (c.w(j - 1) == ">") {
            size_t k = j - 1;
            for (i64 deep = 0; k; --k) {
                if (c.w(k) == ">") ++deep;
                else if (c.w(k) == "<" && --deep == 0) break;
            }
            j = k;
        }
        if (!j || !c.name(j - 1) || not_type_word(c.w(j - 1))) return false;
        *name = j - 1, *arg = n;
        return true;
    }

    // Values in braces for one of the struct's, where nothing by them says so.
    void braces_here(size_t open) { init(file_, *c_, open); }

    void chain(size_t i, size_t end, bool says) {
        const File_& c = *c_;
        const std::string_view x = c.w(i);
        // (Values in braces given to a function that takes one of the struct's.)
        if (c.w(i + 1) == "(") {
            const auto args = split(c, i + 1);
            for (size_t a = 0; a < args.size(); ++a)
                if (c.w(args[a].first) == "{") braces_.push_back({std::string(x), a, args.size(), file_, c.range(args[a].first, args[a].second)});
        }
        const bool deref = i && c.w(i - 1) == "*" && (i < 2 || !(c.name(i - 2) || c.w(i - 2) == ")" || c.w(i - 2) == "]") || c.w(i - 2) == "return") && !(c.all()[i - 1].kind != SigToken::kMark);
        const bool bracketed = deref && i >= 2 && c.w(i - 2) == "(" && c.w(i + 1) == ")";
        const Got g = follow(i, end, says, deref && (bracketed || (c.w(i + 1) != "." && c.w(i + 1) != "->" && c.w(i + 1) != "[")));
        const size_t from = bracketed ? i - 2 : i;
        const size_t e = g.end;
        const std::string_view before = from ? c.w(from - 1) : std::string_view(), after = c.w(e);
        const bool touching = e + 1 < c.all().size() && c.all()[e].b == c.all()[e + 1].a;
        const std::string_view next = c.w(e + 1);
        const bool sets = after == "=";
        const bool steps = (touching && after.size() == 1 && std::string_view("+-*/%&|^").find(after[0]) != std::string_view::npos && (next == "=" || (next == after && (after == "+" || after == "-")))) || (after == "<<" && next == "=" && touching) ||
                           (from >= 2 && c.steps(from - 2) && c.w(from - 1) == c.w(from - 2));
        size_t name = 0, arg = 0, args = 0;
        if (g.field != kNone) {
            const bool address = before == "&" && from >= 2 && (c.w(from - 2) == "(" || c.w(from - 2) == "," || c.w(from - 2) == "=");
            const bool write = sets || steps || address;
            touch(*g.element, g.field, write);
            LayoutUse u = use(i, g, LayoutUse::kField);
            u.written = write;
            if (says && (u.array != kNone || u.taken != kNone)) out_.uses.push_back(std::move(u));
            return;
        }
        if (g.called && g.array == kNone) {  // a function of an element's
            if (g.method_at == kNone) return;
            // Which element: followed again up to it.
            const Got of = follow(i, g.method_at - 1, false, deref);
            if (!of.element || (of.array == kNone && of.element->taken == kNone)) return;
            LayoutUse u = use(i, of, LayoutUse::kOther);
            u.method = c.w(g.method_at);
            u.all = c.range(i, g.method_at + 1);
            out_.uses.push_back(std::move(u));
            return;
        }
        if (g.called) {  // a function of an array's
            LayoutUse u = use(i, g, LayoutUse::kCall);
            u.index = {};
            if (g.iterator) u.what = LayoutUse::kOther;
            out_.uses.push_back(u);
            const size_t open = g.method_at + 1;
            const auto values = split(c, open);
            if (g.method == "push_back" || g.method == "insert" || g.method == "assign" || g.method == "push_front" || g.method == "resize")
                for (const auto& [a, b] : values)
                    if (c.w(a) == "{" && !(g.method == "insert" && a == values[0].first)) init(file_, c, a);
            return;
        }
        if (g.element) {
            const Element& el = *g.element;
            const bool ours = g.array != kNone || el.taken != kNone;
            if (sets) {
                whole(el, true);
                LayoutUse u = use(i, g, LayoutUse::kAssigned);
                size_t to = e + 1;
                while (to < end && c.w(to) != ";" && c.w(to) != ")" && c.w(to) != ",") to = c.w(to) == "(" || c.w(to) == "[" || c.w(to) == "{" ? c.closed(to, end) : to + 1;
                u.value = c.range(e + 1, to);
                if (c.w(e + 1) == "{") init(file_, c, e + 1);
                const bool statement = before == ";" || before == "{" || before == "}" || before == ")" || before == "else" || before == ":";
                if (!statement || c.w(to) != ";" || g.method == "back" || g.method == "front") u.what = LayoutUse::kOther;
                if (ours) out_.uses.push_back(std::move(u));
                return;
            }
            const bool address = before == "&" && from >= 2 && !(c.name(from - 2) && c.w(from - 2) != "return") && c.w(from - 2) != ")" && c.w(from - 2) != "]";
            // (A pointer to one that is a name of ours: p, not &p.)
            if (argument(address ? from - 1 : from, e, &name, &arg, &args)) give(el, std::string(c.w(name)), {}, arg, args);
            else if (!address) whole(el, false);
            if (ours) {
                // (`return ps[i];` and `auto& [x, y] = ps[i];` want the one that is there.)
                const bool bound = before == "=" && from >= 2 && c.w(from - 2) == "]" && c.opened(from - 2, 0) && c.w(c.opened(from - 2, 0) - 1) == "&";
                if (name) lent_.push_back({out_.uses.size(), std::string(c.w(name)), arg, args});
                LayoutUse u = use(i, g, address || bound || (before == "return" && fn_.reference) || after == "?" || before == "sizeof" || (before == "(" && from >= 2 && c.w(from - 2) == "sizeof") ? LayoutUse::kOther : LayoutUse::kElement);
                out_.uses.push_back(std::move(u));
            }
            return;
        }
        if (g.arr != kNone && says) {
            if (out_.arrays[g.arr].kind == LayoutArray::kPointer) {
                const Var* const v = locals_.contains(x) ? &locals_.find(x)->second : nullptr;
                if (v && argument(from, e, &name, &arg, &args) && e == i + 1) give(pointed(v, x, i), std::string(c.w(name)), {}, arg, args);
            }
            LayoutUse u;
            u.what = LayoutUse::kWhole, u.file = file_, u.array = g.arr, u.all = u.of = c.range(i, e);
            if (before == "&" || before == "*") u.what = LayoutUse::kOther;
            // What it is given to must take the same.
            if (argument(from, e, &name, &arg, &args)) u.method = c.w(name), u.field = arg;
            out_.uses.push_back(std::move(u));
        }
    }

    // ---- After all of them.

    struct Used {
        std::set<size_t> used, written;
        bool known = false;
    };
    Used used_by(const Given& g, std::set<std::string>* seen) {
        Used out;
        const std::string key = g.name + "/" + std::to_string(g.arg) + "/" + std::to_string(g.args);
        if (!seen->insert(key).second) return out.known = true, out;
        const auto [a, b] = by_name_.equal_range(g.name);
        for (auto it = a; it != b; ++it) {
            const Function& f = functions_[it->second];
            if (g.arg == kNone ? !has(names_, f.scope) : f.params.size() < g.args || g.arg >= f.params.size() || f.params[g.arg] != Classed::kElement) continue;
            out.known = true;
            const auto take = [&](const std::set<size_t>& u, const std::set<size_t>& w) { out.used.insert(u.begin(), u.end()), out.written.insert(w.begin(), w.end()); };
            if (g.arg == kNone) take(f.self_used, f.self_written);
            else {
                const auto u = f.used.find(g.arg), w = f.written.find(g.arg);
                take(u == f.used.end() ? std::set<size_t>{} : u->second, w == f.written.end() ? std::set<size_t>{} : w->second);
            }
            // And what it gives it to.
            for (size_t n = f.given_a; n < f.given_b; ++n) {
                const Given& x = given_[n];
                if (g.arg == kNone ? !x.element.self : x.element.param != g.arg) continue;
                const Used more = used_by(x, seen);
                if (more.known) take(more.used, more.written);
                else for (size_t d = 0; d < s_.decls.size(); ++d) out.used.insert(d);
            }
        }
        return out;
    }

    void settle() {
        for (size_t i = 0; i < functions_.size(); ++i) by_name_.emplace(functions_[i].name, i);
        for (const Given& g : given_) {
            if (g.element.stream == kNone) continue;
            std::set<std::string> seen;
            const Used u = used_by(g, &seen);
            Stream& s = all_streams_[g.element.stream];
            s.used.insert(u.used.begin(), u.used.end());
            s.written.insert(u.written.begin(), u.written.end());
            if (!u.known && g.arg != kNone)
                for (size_t d = 0; d < s_.decls.size(); ++d) s.used.insert(d);
        }
        for (const Braces& b : braces_) {
            const auto [x, y] = by_name_.equal_range(b.name);
            for (auto it = x; it != y; ++it) {
                const Function& f = functions_[it->second];
                if (b.arg >= f.params.size() || f.params[b.arg] != Classed::kElement) continue;
                const File_ c(files_[b.file].text, sig_tokens(files_[b.file].text, b.at));
                init(b.file, c, 0);
                break;
            }
        }
        for (Stream& s : all_streams_) {
            if (s.used.empty()) continue;
            s.loop.used.assign(s.used.begin(), s.used.end());
            s.loop.written.assign(s.written.begin(), s.written.end());
            out_.loops.push_back(std::move(s.loop));
        }
        // An element given to what takes a reference it may write to.
        for (const Lent& l : lent_) {
            const auto [x, y] = refs_.equal_range(l.name);
            for (auto it = x; it != y; ++it)
                if (it->second.size() >= l.args && l.arg < it->second.size() && it->second[l.arg] && out_.uses[l.use].what == LayoutUse::kElement) out_.uses[l.use].what = LayoutUse::kOther;
        }
        // Whether each function an array is given to takes one is the edits' to say.
        for (LayoutUse& u : out_.uses) {
            if (u.what != LayoutUse::kWhole || u.method.empty()) continue;
            const auto [x, y] = by_name_.equal_range(u.method);
            bool takes = false;
            for (auto it = x; it != y; ++it) takes = takes || (u.field < functions_[it->second].params.size() && functions_[it->second].params[u.field] == Classed::kArray);
            if (takes) u.method.clear();
        }
        for (size_t i = 0; i < s_.decls.size(); ++i) {
            const LayoutDecl& d = s_.decls[i];
            for (const LayoutDeclarator& n : d.names) {
                const File_ c(n.value, sig_tokens(n.value, {0, n.value.size()}));
                for (size_t j = 0; j < c.all().size(); ++j)
                    if (c.name(j) && fields_.contains(c.w(j)) && std::ranges::none_of(d.names, [&](const LayoutDeclarator& o) { return o.name == c.w(j); }))
                        out_.order.push_back({s_.file, d.code.a, n.name + " is made from " + std::string(c.w(j)) + ", which must come before it"});
            }
        }
    }

    const std::vector<LayoutSource>& files_;
    const LayoutText& s_;
    LayoutCode& out_;
    Words names_;
    std::map<std::string, size_t, std::less<>> fields_;                    // a field's name: its declaration
    std::map<std::string, LayoutArray::Kind, std::less<>> alias_;
    std::multimap<std::string, Outer, std::less<>> outer_;                 // variables and members, by name
    std::vector<File> parsed_;
    std::vector<Function> functions_;
    std::multimap<std::string, size_t> by_name_;
    std::vector<Given> given_;
    std::vector<Braces> braces_;
    std::vector<Lent> lent_;
    std::multimap<std::string, std::vector<bool>> refs_;  // by a function's name: which arguments it may write to
    std::vector<Stream> all_streams_;

    // The function in hand.
    const File_* c_ = nullptr;
    size_t file_ = 0;
    Function fn_;
    bool on_self_ = false;
    std::map<std::string, Var, std::less<>> locals_;
    std::set<std::string, std::less<>> all_names_;
    std::vector<Loop> loops_;
    std::vector<Stream> streams_;
    Words words_;
};

}  // namespace

u32 layout_line_of(std::string_view text, u64 at) { return 1 + static_cast<u32>(std::count(text.begin(), text.begin() + static_cast<i64>(std::min<u64>(at, text.size())), '\n')); }

bool layout_text(const std::vector<LayoutSource>& files, size_t front, u64 at, LayoutText* out, std::string* why) {
    const std::string_view text = files[front].text;
    size_t a = std::min<size_t>(at, text.size()), b = a;
    while (a && word_byte(text[a - 1])) --a;
    while (b < text.size() && word_byte(text[b])) ++b;
    const std::string word(text.substr(a, b - a));
    const auto found = [&](size_t file) {
        out->file = file;
        out->c = std::ranges::none_of(files, [](const LayoutSource& s) { return s.path.ends_with(".cpp") || s.path.ends_with(".cc") || s.path.ends_with(".cxx") || s.path.ends_with(".hpp") || s.path.ends_with(".hh") || s.path.ends_with(".cppm") || s.path.ends_with(".cu"); });
        if (out->decls.empty()) *why = (out->name.empty() ? "The struct" : out->name) + " has no fields";
        return !out->decls.empty();
    };
    if (!word.empty() && code_name(word) && !not_type_word(word) && !plain_word(word)) {
        if (StructReader(text).find(word, at, out)) return found(front);
        for (size_t f = 0; f < files.size(); ++f)
            if (f != front && mentions(files[f].text, word) && StructReader(files[f].text).find(word, 0, out)) return found(f);
    }
    if (StructReader(text).find({}, at, out)) return found(front);
    *why = "No struct at the cursor: on its name, or in its body";
    return false;
}

LayoutCode layout_code(const std::vector<LayoutSource>& files, const LayoutText& s) {
    LayoutCode out;
    Scan(files, s, &out).run();
    return out;
}

}  // namespace blit

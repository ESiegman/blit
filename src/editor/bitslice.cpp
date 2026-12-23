#include "bitslice.hpp"

#include <algorithm>
#include <cctype>
#include <memory>

#include "utf8.hpp"

namespace blit {

const BitLanguage& bits_language(std::string_view path) { return vhdl_source_name(path) ? bits_vhdl() : bits_verilog(); }

namespace {

using Op = BitExpr::Op;
using Step = BitStep::Kind;
using Kind = BitsLine::Kind;

constexpr size_t kMostPieces = 1024;
constexpr u32 kMostDrawnBits = 24;  // (a constant of more: in hex)
constexpr const char* kDot = " \xC2\xB7 ";

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

u32 width_of(std::string_view s) {  // (in cells)
    u32 w = 0;
    Joiner j;
    for (size_t i = 0; i < s.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + i, s.size() - i);
        w += j.width(d.cp), i += d.len;
    }
    return w;
}

std::string count(u64 n) { return std::to_string(n) + (n == 1 ? " bit" : " bits"); }

// The first `most` cells of a text, "…" where it was longer.
std::string cut(const std::string& s, u32 most) {
    if (width_of(s) <= most) return s;
    std::string out;
    for (size_t i = 0; i < s.size() && width_of(out) + 1 < most;) {
        size_t n = 1;
        while (i + n < s.size() && (static_cast<u8>(s[i + n]) & 0xC0) == 0x80) ++n;
        out += s.substr(i, n), i += n;
    }
    return out + "\xE2\x80\xA6";
}

// A stretch of the whole's bits.
struct Piece {
    u64 lsb = 0, width = 1;
    std::string name;   // the field it is of ("" none)
    std::string item;   // (a concatenation's) what is there
    std::string bits;   // the constant there ("" none)
    bool on = false;    // what was asked about
    u64 of = 0, from = 0;  // the field's bits, and where in it this starts
};

// A shape's fields, each a piece: a struct's, an array of vectors' elements.
void pieces_of(const RtlShape& s, const std::string& at, u64 lsb, size_t dim, std::vector<Piece>* out) {
    if (out->size() > kMostPieces) return;
    const bool last = dim + 1 >= s.packed.size();
    if (dim < s.packed.size() && (!last || !s.fields.empty())) {
        u64 each = s.element();
        for (size_t d = dim + 1; d < s.packed.size(); ++d) each *= s.packed[d].count();
        for (u64 i = s.packed[dim].count(); i-- > 0 && out->size() <= kMostPieces;)
            pieces_of(s, at + "[" + std::to_string(s.packed[dim].at(i)) + "]", lsb + i * each, dim + 1, out);
        return;
    }
    if (s.fields.empty()) {
        const u64 n = dim < s.packed.size() ? s.packed[dim].count() : 1;
        out->push_back({lsb, n, at, {}, {}, false, n, 0});
        return;
    }
    const RtlMember* same = nullptr;  // (a union: the first of its names with parts of its own, else the first)
    if (s.fields.size() > 1 && s.fields.front().lsb == 0) {
        for (const RtlMember& f : s.fields)
            if (!same && !f.shape.fields.empty()) same = &f;
        if (!same) same = &s.fields.front();
    }
    for (const RtlMember& f : s.fields)
        if (!same || same == &f) pieces_of(f.shape, at + (at.empty() ? "" : ".") + f.name, lsb + f.lsb, 0, out);
}

// Cut in two at a bit of the whole, where one goes over it.
void split_at(std::vector<Piece>* p, u64 bit) {
    for (size_t i = 0; i < p->size(); ++i) {
        Piece& x = (*p)[i];
        if (bit <= x.lsb || bit >= x.lsb + x.width) continue;
        Piece low = x;
        const u64 n = bit - x.lsb;
        low.width = n;
        x.lsb = bit, x.width -= n, x.from += n;
        if (!x.bits.empty()) low.bits = x.bits.substr(x.bits.size() - static_cast<size_t>(n)), x.bits.resize(x.bits.size() - static_cast<size_t>(n));
        p->insert(p->begin() + static_cast<std::ptrdiff_t>(i) + 1, std::move(low));
        return;
    }
}

// A part of a signal, worked out.
struct Part {
    bool known = false;          // the signal's declaration is read
    std::optional<u64> width;
    std::string whole;           // what it is a part of: "data", "mem[3]", "r.data"
    std::optional<RtlShape> of;  // and its shape (no array left)
    std::optional<u64> lsb;      // its place in it
    std::string why;             // what is not known, or is wrong
    bool wrong = false;          // it is outside the signal
};

struct Worker {
    const BitLanguage& lang;
    const HdlIndex& ix;
    const HdlModule* m;    // (null: outside any)
    const RtlModule* rtl;
    const RtlTypes& types;
    const std::map<std::string, RtlConst>& constants;
    const std::map<std::string, u64>& values;    // the instance's parameters
    const std::map<std::string, u64>& packages;  // the packages' constants
    const std::vector<std::pair<std::string, RegMap>>* maps;
    u32 cols;

    HdlExpr::Lookup lookup() const {
        return [this](const std::string& n, u64* v) {
            const auto it = values.find(n);
            return it != values.end() ? (*v = it->second, true) : rtl_constant(packages, n, v);
        };
    }

    // ---------------------------------------------------------- the names

    std::optional<RtlWidth> declared(const std::string& name) const {
        if (rtl) {
            if (const auto it = rtl->locals.find(name); it != rtl->locals.end()) return it->second;
            if (const auto it = rtl->widths.find(name); it != rtl->widths.end()) return it->second;
        }
        if (m) {
            const auto p = std::ranges::find(m->ports, name, &HdlPort::name);  // (an entity's port, its architecture in another file)
            if (p != m->ports.end()) {
                RtlWidth w;
                const auto type = m->signal_types.find(name);
                w.type = !p->type.empty() ? p->type : type != m->signal_types.end() ? type->second : std::string();
                if (w.type.empty() && m->vhdl) return std::nullopt;
                if (p->range.size() > 2) w.packed.push_back(p->range.substr(1, p->range.size() - 2));
                return w;
            }
        }
        if (const auto c = constants.find(name); c != constants.end()) return c->second.width;
        return std::nullopt;
    }

    std::optional<RtlShape> shape(const RtlWidth& w) const { return rtl_shape(w, types, lookup()); }

    // A number as written, 'length and the like of a signal put in.
    std::optional<i64> number(const std::string& text) const {
        std::string s = text;
        for (size_t q = s.find('\''); q != std::string::npos; q = s.find('\'', q + 1)) {
            size_t a = q, b = q + 1;
            while (a > 0 && (std::isalnum(static_cast<unsigned char>(s[a - 1])) || s[a - 1] == '_')) --a;
            while (b < s.size() && std::isalpha(static_cast<unsigned char>(s[b]))) ++b;
            const std::string what = s.substr(q + 1, b - q - 1);
            if (a == q || (what != "length" && what != "high" && what != "low" && what != "left" && what != "right")) continue;
            const std::optional<RtlWidth> w = declared(s.substr(a, q - a));
            const std::optional<RtlShape> of = w ? shape(*w) : std::nullopt;
            if (!of || (of->array.empty() && of->packed.empty())) return std::nullopt;
            const RtlRange r = of->array.empty() ? of->packed[0] : of->array[0];
            const i64 v = what == "length" ? static_cast<i64>(r.count()) : what == "left" ? r.left : what == "right" ? r.right : what == "high" ? std::max(r.left, r.right) : std::min(r.left, r.right);
            const std::string is = "(" + std::to_string(v) + ")";
            s.replace(a, b - a, is);
            q = a + is.size() - 1;
        }
        return rtl_number(s, types, lookup());
    }

    // Why a number is not known: the first name in it with no value.
    std::string unknown(const std::string& text) const {
        HdlExpr e;
        std::string why;
        if (e.parse(rtl_unscoped(text), &why))
            for (const std::string& n : e.names()) {
                u64 v = 0;
                if (lookup()(n, &v)) continue;
                const bool moves = rtl ? rtl->signals.contains(n) : m && m->signals.contains(n) && std::ranges::find(m->params, n, &HdlParam::name) == m->params.end();
                return moves ? "it follows " + n + " as the design runs" : "the value of " + n + " isn't known here";
            }
        return cut(text, 24) + " can't be worked out here";
    }

    // ---------------------------------------------------- a part of a signal

    static Part fail(Part p, std::string why, bool wrong = false) {
        p.width = std::nullopt, p.lsb = std::nullopt;
        p.why = std::move(why), p.wrong = wrong;
        return p;
    }

    std::string range(const RtlRange& r) const { return lang.range(r.left, r.right, r.left >= r.right); }

    Part part(const BitExpr& e) const {
        Part p;
        p.whole = e.text;
        const std::optional<RtlWidth> w = declared(e.text);
        if (!w) return fail(p, "blit finds no declaration of " + e.text);
        p.known = true;
        std::optional<RtlShape> cur = w->type == "?" ? std::nullopt : shape(*w);
        if (!cur) return fail(p, w->type == "?" ? e.text + " is declared more than once here, each its own width" : "the width " + e.text + " is declared with can't be worked out here" + of_type(*w));
        p.of = cur;
        p.lsb = 0;
        std::string where;  // (why its place is not known)
        for (const BitStep& s : e.steps) {
            const std::string name = p.whole;
            const std::string written = lang.any_case ? "(" + s.a + ")" : "[" + s.a + "]";
            if (s.kind == Step::kField) {
                if (!cur->array.empty() || !cur->packed.empty()) return fail(p, name + " is an array: a field is of one of its elements", true);
                const auto f = std::ranges::find(cur->fields, s.a, &RtlMember::name);
                if (f == cur->fields.end()) return fail(p, "blit knows no field " + s.a + " of " + name);
                const bool bits = cur->side_by_side;
                RtlShape next = f->shape;
                if (bits) {
                    if (p.lsb) *p.lsb += f->lsb;
                } else {
                    p.whole += "." + s.a, p.of = next, p.lsb = 0, where.clear();
                }
                cur = std::move(next);
                continue;
            }
            if (!cur->array.empty()) {
                if (s.kind != Step::kIndex) return fail(p, "it is a part of the array " + name + ", more than one of its elements");
                if (const std::optional<i64> v = number(s.a); v && !cur->array[0].holds(*v)) return fail(p, name + " has no element " + std::to_string(*v) + ": it is " + range(cur->array[0]), true);
                cur->array.erase(cur->array.begin());
                p.whole += written, p.of = cur, p.lsb = 0;
                continue;
            }
            if (cur->packed.empty() && cur->side_by_side) {  // (a packed struct is a vector of its bits too)
                cur->packed.push_back({static_cast<i64>(cur->element()) - 1, 0});
                cur->fields.clear();
            }
            if (cur->packed.empty()) return fail(p, name + (cur->fields.empty() ? " is one bit" : " is a struct") + ": it has no range to choose from", true);
            const RtlRange r = cur->packed[0];
            u64 each = cur->element();
            for (size_t d = 1; d < cur->packed.size(); ++d) each *= cur->packed[d].count();
            const std::optional<i64> a = number(s.a), b = s.kind == Step::kIndex ? a : number(s.b);
            std::optional<i64> low = a, high = b;  // (the two ends of it, whichever is which)
            u64 n = 1;
            if (s.kind == Step::kRange) {
                if (!a || !b) return fail(p, unknown(a ? s.b : s.a));
                n = static_cast<u64>(*a < *b ? *b - *a : *a - *b) + 1;
                if (*a != *b && (*a > *b) != (r.left >= r.right)) return fail(p, "it runs the other way than " + name + " is declared: " + range(r), true);
            } else if (s.kind != Step::kIndex) {
                if (!b || *b < 1) return fail(p, b ? "a part of no bits" : unknown(s.b), b.has_value());
                n = static_cast<u64>(*b);
                if (a) high = s.kind == Step::kUp ? *a + *b - 1 : *a - *b + 1;
                else high = std::nullopt;
            }
            p.width = n * each;
            if (low && high) {
                for (const i64 v : {*low, *high})
                    if (!r.holds(v)) return fail(p, name + " has no bit " + std::to_string(v) + ": it is " + range(r), true);
                if (p.lsb) *p.lsb += std::min(r.above(*low), r.above(*high)) * each;
            } else {
                if (n > r.count()) return fail(p, name + " has only " + count(r.count() * each), true);
                p.lsb = std::nullopt, where = unknown(s.a);
            }
            if (s.kind == Step::kIndex) cur->packed.erase(cur->packed.begin());
            else cur->packed[0] = {static_cast<i64>(n) - 1, 0};
        }
        p.width = cur->array.empty() ? std::optional(cur->bits()) : std::nullopt;
        if (!p.width) return fail(p, p.whole + " is an array: its elements are " + count(cur->bits()) + " each");
        p.why = where;
        return p;
    }

    std::string of_type(const RtlWidth& w) const {
        return w.type.empty() || types.contains(w.type) || w.type == "struct" ? std::string() : " (its type is " + w.type + ")";
    }

    // --------------------------------------------------------- expressions

    // The value of a constant by its name, as bits ("" it is none).
    std::string constant(const std::string& name, std::optional<u64> want) const {
        std::string text;
        std::optional<u64> v;
        u64 x = 0;
        if (m)
            if (const auto p = std::ranges::find(m->params, name, &HdlParam::name); p != m->params.end() && p->local) text = p->value;
        if (const auto c = constants.find(name); text.empty() && c != constants.end()) text = c->second.value;
        const std::optional<RtlWidth> w = declared(name);
        std::optional<RtlShape> s = w && w->type != "?" && !(w->type.empty() && w->packed.empty()) ? shape(*w) : std::nullopt;
        if (!s && !text.empty()) {  // (as wide as the number it is given)
            const std::string only = literal(text);
            if (!only.empty()) return only;
        }
        if (lookup()(name, &x)) v = x;
        if (!v && s && !text.empty())
            if (const std::string all = sized(literal(text), s->all()); !all.empty()) return all;
        if (!v) {  // (an enumeration's)
            auto among = [&](const std::map<std::string, HdlEnum>& all, const std::string& type) {
                const auto it = all.find(type);
                if (it == all.end()) return false;
                for (const auto& [value, n] : it->second)
                    if (n == name || (lang.any_case && lower(n) == name)) v = value;
                return v.has_value();
            };
            std::string type;
            if (m) {
                if (const auto it = m->values.find(name); it != m->values.end() && among(m->enums, it->second)) type = it->second;
                for (const auto& [t, all] : m->enums)
                    if (type.empty() && among(m->enums, t)) type = t;
            }
            for (const auto& [t, all] : ix.enums)
                if (type.empty() && among(ix.enums, t)) type = t;
            if (type.empty() || lang.any_case) return {};  // (VHDL's: the synthesizer's to choose)
            const auto t = types.find(type);
            s = t != types.end() ? shape(t->second) : std::nullopt;
        }
        if (!v) return {};
        const std::optional<u64> n = s && s->array.empty() ? std::optional(s->bits()) : want;
        if (!n || *n > 4096) return {};
        if (*n > 64 && !text.empty())
            if (const std::string all = sized(literal(text), *n); !all.empty()) return all;
        std::string bits;
        for (u64 b = *n; b-- > 0;) bits += b < 64 && (*v >> b & 1) ? '1' : '0';
        return bits;
    }

    static std::string sized(const std::string& bits, u64 n) {
        if (bits.empty() || n > 4096) return {};
        const size_t w = static_cast<size_t>(n);
        return bits.size() >= w ? bits.substr(bits.size() - w) : std::string(w - bits.size(), '0') + bits;
    }

    // A constant's value that is one sized number: its bits.
    std::string literal(const std::string& text) const {
        const std::string src = lang.any_case ? "x <= " + text + " & '0';" : "x = {" + text + "};";
        const std::optional<BitsAt> e = lang.at(src, lang.any_case ? static_cast<u32>(src.size() - 6) : 4, [](const std::string&, const std::string&) { return false; });
        return e && !e->what.kids.empty() && e->what.kids[0].op == Op::kBits ? e->what.kids[0].text : std::string();
    }

    // How wide an expression is; *why: what is not known.
    std::optional<u64> width(const BitExpr& e, std::string* why, int depth = 0) const {
        auto say = [&](std::string s) { return why->empty() ? *why = std::move(s), std::nullopt : std::optional<u64>(); };
        if (depth > 64) return say("it is too deep");
        switch (e.op) {
            case Op::kBits: return e.text.size();
            case Op::kOne: return 1;
            case Op::kSame: return e.kids.empty() ? say(cut(e.shown, 24) + " can't be worked out here") : width(e.kids[0], why, depth + 1);
            case Op::kWidest: {
                u64 n = 0;
                for (const BitExpr& k : e.kids) {
                    if (k.op == Op::kFill || k.op == Op::kNumber) continue;
                    const std::optional<u64> w = width(k, why, depth + 1);
                    if (!w) return w;
                    n = std::max(n, *w);
                }
                return n ? std::optional(n) : say(cut(e.shown, 24) + " says no width");
            }
            case Op::kSized: {
                if (const auto t = types.find(lang.any_case ? lower(e.text) : e.text); t != types.end())
                    if (const std::optional<RtlShape> s = shape(t->second)) return s->all();
                const std::optional<i64> n = number(e.text);
                return n && *n > 0 ? std::optional(static_cast<u64>(*n)) : say(unknown(e.text));
            }
            case Op::kJoin:
            case Op::kRepeat: {
                u64 n = 0;
                for (const BitExpr& k : e.kids) {
                    const std::optional<u64> w = width(k, why, depth + 1);
                    if (!w) return w;
                    n += *w;
                }
                if (e.op == Op::kJoin) return n;
                const std::optional<i64> times = number(e.text);
                return times && *times >= 0 && *times < 1 << 20 ? std::optional(n * static_cast<u64>(*times)) : say(unknown(e.text));
            }
            case Op::kRef: {
                if (e.steps.empty())
                    if (const std::string c = constant(e.text, std::nullopt); !c.empty()) return c.size();
                const bool plain = [&] {  // (a parameter with no width of its own)
                    u64 v = 0;
                    const std::optional<RtlWidth> w = declared(e.text);
                    return e.steps.empty() && lookup()(e.text, &v) && (!w || (w->type.empty() && w->packed.empty()));
                }();
                if (plain) return say(e.text + " is a number with no width of its own");
                const Part p = part(e);
                return p.width ? p.width : say(p.why);
            }
            case Op::kNumber:
            case Op::kFill: return say(cut(e.shown, 24) + " has no width of its own");
            case Op::kUnknown: break;
        }
        return say(e.shown.empty() ? "a piece of it can't be read" : "the width of " + cut(e.shown, 24) + " isn't known here");
    }

    // The bits of a constant `n` wide ("" not one).
    std::string bits_of(const BitExpr& e, u64 n) const {
        if (n > 4096) return {};
        if (e.op == Op::kBits) return sized(e.text, n);
        if (e.op == Op::kFill) return std::string(static_cast<size_t>(n), e.text[0]);
        if (e.op == Op::kNumber) {
            u64 v = 0;
            if (!HdlExpr::literal(e.text, &v)) return {};
            std::string s;
            for (u64 b = n; b-- > 0;) s += b < 64 && (v >> b & 1) ? '1' : '0';
            return s;
        }
        if (e.op == Op::kRef && e.steps.empty()) return sized(constant(e.text, n), n);
        return {};
    }

    // A concatenation's kids as pieces from `lsb` up, a nested one's own kids each.
    void lay(const BitExpr& e, u64 lsb, u32 off, bool on, std::vector<Piece>* out) const {
        std::string why;
        const u64 n = width(e, &why).value_or(0);
        if (!n) return;
        if (e.op == Op::kJoin) {
            u64 up = lsb + n;
            for (const BitExpr& k : e.kids) {
                up -= width(k, &why).value_or(0);
                lay(k, up, off, on || (off >= k.off && off < k.end), out);
            }
            return;
        }
        Piece p{lsb, n, {}, cut(e.shown, 22), bits_of(e, n), on, 0, 0};
        if (e.op == Op::kRepeat) {
            std::string inner;
            for (const BitExpr& k : e.kids) inner += (inner.empty() ? "" : ", ") + k.shown;
            const u64 each = n / std::max<u64>(1, static_cast<u64>(number(e.text).value_or(1)));
            p.item = cut(inner, 14) + " \xC3\x97 " + std::to_string(n / std::max<u64>(each, 1));
            std::string one;
            for (const BitExpr& k : e.kids) {
                const std::string b = bits_of(k, width(k, &why).value_or(0));
                if (b.empty()) {
                    one.clear();
                    break;
                }
                one += b;
            }
            if (!one.empty() && n <= 4096)
                while (p.bits.size() < n) p.bits += one;
        }
        out->push_back(std::move(p));
    }

    // -------------------------------------------------------------- drawn

    // The pieces of a whole: a struct's fields, a register's, else all of it.
    std::vector<Piece> whole_pieces(const std::string& name, const RtlShape& s, std::string* reg) const {
        std::vector<Piece> out;
        pieces_of(s, "", 0, 0, &out);
        if (out.size() > kMostPieces) out.assign(1, {0, s.bits(), {}, {}, {}, false, s.bits(), 0});
        if (out.size() != 1 || !out[0].name.empty()) return out;
        std::string from;
        const Reg* r = maps ? bits_register(*maps, name, s.bits(), &from) : nullptr;
        if (!r) return out;
        *reg = r->name + " in " + from;
        const u64 n = s.bits();
        for (const RegField& f : r->fields) split_at(&out, f.lsb), split_at(&out, u64{f.lsb} + f.width);
        for (Piece& p : out) {
            p.of = p.width, p.from = 0;
            for (const RegField& f : r->fields)
                if (p.lsb >= f.lsb && p.lsb < u64{f.lsb} + f.width && p.lsb < n) p.name = f.name, p.of = f.width, p.from = p.lsb - f.lsb;
        }
        return out;
    }

    static std::string drawn_bits(const std::string& bits) {
        if (bits.size() <= kMostDrawnBits || bits.find_first_not_of("01") != std::string::npos) return cut(bits, kMostDrawnBits + 8);
        std::string hex;
        for (size_t end = bits.size(); end > 0; end = end > 4 ? end - 4 : 0) {
            const size_t a = end > 4 ? end - 4 : 0;
            int v = 0;
            for (size_t i = a; i < end; ++i) v = v * 2 + (bits[i] == '1');
            hex.insert(hex.begin(), "0123456789abcdef"[v]);
        }
        return cut("0x" + hex, kMostDrawnBits + 8);
    }

    // The pieces in a row, the highest first: bit numbers (`label`: a bit's
    // as the source counts), names, constants, and a line under what was
    // asked about; in more rows where one is too wide.
    void draw(std::vector<Piece> p, const std::function<i64(u64)>& label, std::vector<BitsLine>* out) const {
        struct Cell {
            std::string top_left, top_right, item, name, bits;
            bool on = false;
            u32 w = 1;
        };
        const bool some_on = std::ranges::any_of(p, &Piece::on) && !std::ranges::all_of(p, &Piece::on);
        auto cells_of = [&] {
            std::vector<Cell> cells;
            for (const Piece& x : p) {
                Cell c;
                c.top_left = std::to_string(label(x.lsb + x.width - 1));
                if (x.width > 1) c.top_right = std::to_string(label(x.lsb));
                c.item = x.item, c.bits = drawn_bits(x.bits), c.on = x.on;
                c.name = cut(x.name, 28);
                c.w = std::max({static_cast<u32>(c.top_left.size() + (x.width > 1 ? c.top_right.size() + 1 : 0)), width_of(c.item), width_of(c.name), width_of(c.bits)});
                cells.push_back(std::move(c));
            }
            return cells;
        };
        auto wide = [&](const std::vector<Cell>& cells) {
            u32 w = 1;
            for (const Cell& c : cells) w += c.w + 1;
            return w;
        };
        std::vector<Cell> cells = cells_of();
        if (some_on && wide(cells) > cols) {  // (what is far from it put together)
            size_t a = 0, b = p.size();
            while (!p[a].on) ++a;
            while (!p[b - 1].on) --b;
            auto together = [&](size_t from, size_t to) {
                if (to < from + 2) return;
                Piece x = p[to - 1];
                x.width = 0, x.name = "\xE2\x80\xA6", x.item.clear(), x.bits.clear();
                for (size_t i = from; i < to; ++i) x.width += p[i].width;
                p[from] = std::move(x);
                p.erase(p.begin() + static_cast<std::ptrdiff_t>(from) + 1, p.begin() + static_cast<std::ptrdiff_t>(to));
            };
            if (b + 1 < p.size()) together(b + 1, p.size());
            if (a > 1) together(0, a - 1);
            cells = cells_of();
        }
        const std::string bar = "\xE2\x94\x82";
        for (size_t from = 0; from < cells.size();) {
            u32 w = 1;
            size_t to = from;
            while (to < cells.size() && (to == from || w + cells[to].w + 1 <= cols)) w += cells[to++].w + 1;
            auto row = [&](const std::function<std::string(const Cell&)>& text, Kind kind, bool numbers) {
                BitsLine l;
                l.kind = kind;
                bool any = false, begun = false;
                for (size_t i = from; i < to; ++i) {
                    const Cell& c = cells[i];
                    std::string s = numbers ? c.top_left : text(c);
                    any |= !s.empty();
                    if (numbers) s += std::string(c.w - c.top_left.size() - c.top_right.size(), ' ') + c.top_right;
                    l.text += bar;
                    if (c.on && some_on && !begun) l.from = static_cast<u32>(l.text.size()), begun = true;
                    l.text += s + std::string(c.w - width_of(s), ' ');
                    if (c.on && some_on) l.to = static_cast<u32>(l.text.size());
                }
                l.text += bar;
                if (any) out->push_back(std::move(l));
            };
            out->push_back({{}, Kind::kBlank, 0, 0});
            row([](const Cell&) { return std::string(); }, Kind::kMuted, true);
            row([](const Cell& c) { return c.item; }, Kind::kRow, false);
            row([](const Cell& c) { return c.name; }, Kind::kRow, false);
            row([](const Cell& c) { return c.bits; }, Kind::kRow, false);
            BitsLine mark;
            mark.kind = Kind::kMark;
            bool any = false;
            for (size_t i = from; i < to; ++i) {
                const bool on = cells[i].on && some_on, joined = on && i > from && cells[i - 1].on;
                mark.text += joined ? "\xE2\x94\x81" : " ";
                for (u32 k = 0; k < cells[i].w; ++k) mark.text += on ? "\xE2\x94\x81" : " ";
                any |= on;
            }
            while (!mark.text.empty() && mark.text.back() == ' ') mark.text.pop_back();
            if (any) out->push_back(std::move(mark));
            from = to;
        }
    }

    // "len (all 8 bits), op (bits 3:2 of 4)", of the pieces asked about.
    std::string covered(const std::vector<Piece>& p) const {
        std::vector<std::string> said;
        for (const Piece& x : p) {
            if (!x.on || x.name.empty()) continue;
            const std::string low = std::to_string(x.from), high = std::to_string(x.from + x.width - 1);
            const bool all = x.width == x.of;
            said.push_back(x.name + (all ? (x.of == 1 ? " (its one bit)" : " (all " + count(x.of) + ")")
                                         : " (" + (x.width == 1 ? "bit " + low : "bits " + lang.range(static_cast<i64>(x.from + x.width) - 1, static_cast<i64>(x.from), true)) + " of its " + std::to_string(x.of) + ")"));
        }
        std::string out;
        for (size_t i = 0; i < said.size() && i < 4; ++i) out += (i ? ", " : "") + said[i];
        return said.size() > 4 ? out + " and " + std::to_string(said.size() - 4) + " more" : out;
    }

    // ---------------------------------------------------------- what is said

    void say_part(const BitsAt& at, std::vector<BitsLine>* out) const {
        const BitExpr& e = at.what;
        Part p = part(e);
        const std::string shown = cut(e.shown, 44);
        if (!p.width) {
            out->push_back({shown + kDot + (p.wrong ? "not a part of it" : "width not known"), Kind::kTitle, 0, 0});
            out->push_back({"Because " + p.why + ".", Kind::kPlain, 0, 0});
            return;
        }
        out->push_back({shown + kDot + count(*p.width), Kind::kTitle, 0, 0});
        const RtlShape& s = *p.of;
        const u64 all = s.bits();
        if (!p.lsb) {
            out->push_back({"Its place in " + p.whole + " (" + count(all) + ") isn't known: " + p.why + ".", Kind::kPlain, 0, 0});
            return;
        }
        const u64 low = *p.lsb, high = low + *p.width - 1;
        // The bits as the source counts them, where it has one count for all.
        const bool plain = s.fields.empty() && s.packed.size() == 1;
        const RtlRange r = plain ? s.packed[0] : RtlRange{static_cast<i64>(all) - 1, 0};
        auto label = [r](u64 up) { return r.at(up); };
        const bool down = r.left >= r.right;
        auto bits = [&](u64 a, u64 b, bool as_declared) {
            const i64 x = as_declared ? label(b) : static_cast<i64>(b), y = as_declared ? label(a) : static_cast<i64>(a);
            return a == b ? "bit " + std::to_string(x) : "bits " + lang.range(x, y, !as_declared || down);
        };
        if (*p.width == all) {
            out->push_back({"All of " + p.whole + ".", Kind::kPlain, 0, 0});
        } else {
            std::string line = bits(low, high, true) + " of " + p.whole + ", which has " + std::to_string(all) + (plain ? " (" + range(r) + ")" : "") + ".";
            line[0] = 'B';
            out->push_back({std::move(line), Kind::kPlain, 0, 0});
        }
        if (plain && r.right != 0) out->push_back({"Counted from its lowest, 0: " + bits(low, high, false) + ".", Kind::kPlain, 0, 0});

        std::string reg;
        std::vector<Piece> pieces = whole_pieces(p.whole, s, &reg);
        split_at(&pieces, low), split_at(&pieces, high + 1);
        for (Piece& x : pieces) x.on = x.lsb >= low && x.lsb <= high;
        if (!reg.empty()) out->push_back({"Register " + reg + ".", Kind::kPlain, 0, 0});
        if (const std::string c = covered(pieces); !c.empty()) out->push_back({(reg.empty() ? "Covers " : "Its fields: ") + c + ".", Kind::kPlain, 0, 0});
        // What is there: the signal's own value, a constant, or the one beside it.
        auto put = [&](const std::string& all_bits, u64 lsb, u64 n) {
            for (Piece& x : pieces)
                if (x.lsb >= lsb && x.lsb + x.width <= lsb + n) x.bits = all_bits.substr(static_cast<size_t>(lsb + n - x.lsb - x.width), static_cast<size_t>(x.width));
        };
        const bool own = p.whole == e.text;
        if (const std::string v = own ? constant(e.text, std::nullopt) : std::string(); v.size() == all) put(v, 0, all);
        else if (at.other)
            if (const std::string v2 = bits_of(*at.other, *p.width); !v2.empty()) put(v2, low, *p.width);
        draw(std::move(pieces), label, out);
    }

    void say_join(const BitsAt& at, u32 off, std::vector<BitsLine>* out) const {
        const BitExpr& e = at.what;
        const std::string shown = cut(e.shown, 44);
        std::string why;
        const std::optional<u64> n = width(e, &why);
        if (!n || !*n) {
            out->push_back({shown + kDot + "width not known", Kind::kTitle, 0, 0});
            out->push_back({"Because " + (n ? "it has no bits" : why) + ".", Kind::kPlain, 0, 0});
            return;
        }
        out->push_back({shown + kDot + count(*n), Kind::kTitle, 0, 0});
        std::vector<Piece> pieces;
        lay(e, 0, off, false, &pieces);
        std::ranges::stable_sort(pieces, std::greater<>{}, &Piece::lsb);
        // The item at the place, and where it lands.
        u64 low = ~0ull, high = 0;
        for (const Piece& x : pieces)
            if (x.on) low = std::min(low, x.lsb), high = std::max(high, x.lsb + x.width - 1);
        const bool some = low != ~0ull && high - low + 1 < *n;
        if (some) {
            std::string item;
            for (const BitExpr& k : e.kids)
                if (off >= k.off && off < k.end) item = cut(k.shown, 30);
            out->push_back({item + ": " + (low == high ? "bit " + std::to_string(low) : "bits " + lang.range(static_cast<i64>(high), static_cast<i64>(low), true)) + " of it.", Kind::kPlain, 0, 0});
        }
        if (at.other) say_target(*at.other, *n, &pieces, some, out);
        draw(std::move(pieces), [](u64 up) { return static_cast<i64>(up); }, out);
    }

    // The signal a concatenation is given to: how the two fit, and its fields.
    void say_target(const BitExpr& to, u64 n, std::vector<Piece>* pieces, bool some, std::vector<BitsLine>* out) const {
        const Part p = part(to);
        if (!p.width) return;
        const u64 has = *p.width;
        const std::string name = cut(to.shown, 30);
        if (has != n) {
            const u64 over = has > n ? has - n : n - has;
            const std::string fit = lang.any_case ? "it does not fit" : has > n ? (over == 1 ? "the highest bit is 0" : "the highest " + std::to_string(over) + " are 0") : (over == 1 ? "its highest bit is dropped" : "its highest " + std::to_string(over) + " bits are dropped");
            out->push_back({"Given to " + name + ", which has " + std::to_string(has) + ": " + fit + ".", Kind::kPlain, 0, 0});
        }
        if (!p.lsb || !p.of) return;
        std::string reg;
        std::vector<Piece> fields = whole_pieces(p.whole, *p.of, &reg);
        if (fields.size() == 1 && fields[0].name.empty()) return;
        const u64 low = *p.lsb;
        for (const Piece& f : fields)
            for (const u64 edge : {f.lsb, f.lsb + f.width})
                if (edge > low) split_at(pieces, edge - low);
        for (Piece& x : *pieces)
            for (const Piece& f : fields)
                if (x.lsb + low >= f.lsb && x.lsb + low < f.lsb + f.width) x.name = f.name, x.of = f.of, x.from = f.from + (x.lsb + low - f.lsb);
        std::vector<Piece> asked = *pieces;
        if (!some)
            for (Piece& x : asked) x.on = true;
        // (Two items in one field: the field once.)
        std::vector<Piece> once;
        for (Piece& x : asked) {
            if (!once.empty() && once.back().name == x.name && once.back().on == x.on && once.back().lsb == x.lsb + x.width) once.back().width += x.width, once.back().lsb = x.lsb, once.back().from = x.from;
            else once.push_back(std::move(x));
        }
        const std::string c = covered(once);
        out->push_back({"Given to " + (reg.empty() ? name + "'s " : name + ", register " + reg + ": ") + c + ".", Kind::kPlain, 0, 0});
        for (Piece& x : *pieces)
            if (!x.name.empty()) x.name = "\xE2\x86\x92 " + x.name;
    }
};

}  // namespace

const Reg* bits_register(const std::vector<std::pair<std::string, RegMap>>& maps, std::string_view signal, u64 width, std::string* from) {
    // (A signal named for a register: its own name, or with what says it is one.)
    std::vector<std::string> names{lower(signal.substr(signal.rfind('.') == std::string_view::npos ? 0 : signal.rfind('.') + 1))};
    for (size_t i = 0; i < names.size() && names.size() < 32; ++i) {
        const std::string n = names[i];
        for (const std::string_view end : {"_q", "_d", "_r", "_reg", "_ff", "_next", "_nxt", "_i", "_o"})
            if (n.size() > end.size() && n.ends_with(end)) names.push_back(n.substr(0, n.size() - end.size()));
        for (const std::string_view start : {"r_", "reg_", "s_"})
            if (n.size() > start.size() && n.starts_with(start)) names.push_back(n.substr(start.size()));
    }
    auto alike = [](const Reg& a, const Reg& b) {
        return std::ranges::equal(a.fields, b.fields, [](const RegField& x, const RegField& y) { return x.name == y.name && x.lsb == y.lsb && x.width == y.width; });
    };
    for (const std::string& want : names) {
        const Reg* found = nullptr;
        for (const auto& [name, map] : maps)
            for (const RegBlock& b : map.blocks)
                for (const Reg& r : b.regs) {
                    std::string last = lower(r.name.substr(r.name.rfind('.') == std::string::npos ? 0 : r.name.rfind('.') + 1));
                    if (const size_t open = last.find('['); open != std::string::npos) last.resize(open);
                    if (last != want || r.width != width || r.fields.empty()) continue;
                    if (found && !alike(*found, r)) return nullptr;
                    if (!found) found = &r, *from = name;
                }
        if (found) return found;
    }
    return nullptr;
}

std::vector<BitsLine> bits_hover(const BitsDesign& design, const std::string& path, std::string_view text, u32 off, u32 cols) {
    const BitLanguage& lang = bits_language(path);
    BitsDesign d = design;
    // A source the design does not have, or an older text of it: read by itself.
    HdlIndex own_ix;
    CdcSources own_read;
    std::vector<CdcSourceFile> own_files;
    const bool has = d.index && d.files && d.read && std::ranges::any_of(*d.files, [&](const CdcSourceFile& f) { return f.path == path && f.rtl; });
    if (!has) {
        own_ix = hdl_index({{path, std::string(text)}});
        own_files.push_back({path, std::make_shared<const RtlFile>(lang.any_case ? rtl_read_vhdl(text, &own_ix) : rtl_read_verilog(text))});
        own_read = cdc_sources(own_ix, own_files);
        d.index = &own_ix, d.files = &own_files, d.read = &own_read;
    }
    auto module = [&](const std::string& name) -> const HdlModule* {
        const auto it = d.index->modules.find(name);
        return it == d.index->modules.end() ? nullptr : &it->second;
    };
    const RtlModule* rtl = nullptr;
    auto logic = [&](const std::string& name) {
        rtl = nullptr;
        for (const CdcSourceFile& f : *d.files)
            if (f.rtl)
                for (const RtlModule& m : f.rtl->modules)
                    if (m.name == name && (!rtl || f.path == path)) rtl = &m;
    };
    const std::optional<BitsAt> at = lang.at(text, off, [&](const std::string& name, const std::string& signal) {
        const HdlModule* m = module(name);
        if (m && m->signals.contains(signal)) return true;
        if (!rtl || rtl->name != name) logic(name);
        return rtl && rtl->locals.contains(signal);
    });
    if (!at) return {};
    const HdlModule* m = module(at->module);
    logic(at->module);
    const BitExpr& e = at->what;
    if (e.op == Op::kRef) {
        if (m)  // (its declaration's own ranges are no part of it)
            if (const auto s = m->signals.find(e.text); s != m->signals.end() && s->second.line == e.line && s->second.col == e.col) return {};
        // (u_rx.state, an interface's: another module's, not this one's fields)
        const bool only_names = std::ranges::all_of(e.steps, [](const BitStep& s) { return s.kind == Step::kField; });
        const bool ours = (m && m->signals.contains(e.text)) || (rtl && rtl->locals.contains(e.text));
        if (only_names && !ours) return {};
    }
    RtlTypes types;
    std::map<std::string, RtlConst> constants;
    for (const bool here : {true, false})  // (its own file's before another's of the name)
        for (const CdcSourceFile& f : *d.files)
            if (f.rtl && (f.path == path) == here) types.insert(f.rtl->types.begin(), f.rtl->types.end()), constants.insert(f.rtl->constants.begin(), f.rtl->constants.end());
    if (e.op == Op::kRef && types.contains(e.text)) return {};  // (state_t [1:0] s: a type with its range)

    // Once for each set of values its module's instances have.
    static const std::vector<std::map<std::string, u64>> kNone{{}};
    const auto params = d.read->params.find(at->module);
    const std::vector<std::map<std::string, u64>>& sets = params == d.read->params.end() || params->second.empty() ? kNone : params->second;
    std::vector<std::pair<std::string, std::vector<BitsLine>>> said;
    for (const std::map<std::string, u64>& values : sets) {
        const Worker w{lang, *d.index, m, rtl, types, constants, values, d.read->constants, d.maps, cols};
        std::vector<BitsLine> lines;
        if (e.op == Op::kRef) w.say_part(*at, &lines);
        else w.say_join(*at, off, &lines);
        auto same = [](const BitsLine& a, const BitsLine& b) { return a.text == b.text; };
        if (std::ranges::any_of(said, [&](const auto& s) { return std::ranges::equal(s.second, lines, same); })) continue;
        std::string with;
        for (const auto& [name, v] : values) {
            const bool differs = std::ranges::any_of(sets, [&](const auto& o) { return !o.contains(name) || o.at(name) != v; });
            const bool given = m && std::ranges::any_of(m->params, [&](const HdlParam& p) { return p.name == name && !p.local; });
            if (differs && given) with += (with.empty() ? "" : ", ") + name + " = " + std::to_string(v);
        }
        said.emplace_back(with, std::move(lines));
    }
    std::vector<BitsLine> out;
    constexpr size_t kMostSets = 3;
    for (size_t i = 0; i < said.size() && i < kMostSets; ++i) {
        if (said.size() > 1) {
            if (i) out.push_back({{}, Kind::kBlank, 0, 0});
            out.push_back({"Where " + cut(said[i].first, 56) + ":", Kind::kMuted, 0, 0});
        }
        std::ranges::move(said[i].second, std::back_inserter(out));
    }
    if (said.size() > kMostSets) out.push_back({"and " + std::to_string(said.size() - kMostSets) + " more, by its instances' parameters", Kind::kMuted, 0, 0});
    return out;
}

}  // namespace blit

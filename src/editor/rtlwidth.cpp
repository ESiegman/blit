#include "rtlwidth.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <memory>

namespace blit {

namespace {

constexpr u64 kMost = 1ull << 40;  // (more than any signal has: a range worked out wrong)

// Whether an operand is missing (`WIDTH-1 with its macro left out by the
// reader is -1): not a number to work out.
bool lacks_operand(std::string_view s) {
    char before = '(';
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == ' ') continue;
        if (c == '*' && i > 0 && s[i - 1] == '*' && before == '*') continue;  // (**)
        if ((c == '-' || c == '+' || c == '*' || c == '/') && std::string_view("(+-*/<>:?,").find(before) != std::string_view::npos) return true;
        before = c;
    }
    return false;
}

std::optional<RtlShape> shape_of(const RtlWidth& w, const RtlTypes& types, const HdlExpr::Lookup& value, int depth);

// `text` with each $bits(TYPE) as its number, and its names without their packages.
std::string plain(std::string_view text, const RtlTypes& types, const HdlExpr::Lookup& value, int depth) {
    std::string s = rtl_unscoped(text);
    for (size_t at = s.find("$bits("); at != std::string::npos; at = s.find("$bits(", at + 1)) {
        const size_t close = s.find(')', at);
        if (close == std::string::npos) break;
        const auto t = types.find(s.substr(at + 6, close - at - 6));
        if (t == types.end()) continue;
        const std::optional<RtlShape> of = shape_of(t->second, types, value, depth + 1);
        if (of) s.replace(at, close + 1 - at, std::to_string(of->all()));
    }
    return s;
}

std::optional<i64> number(std::string_view text, const HdlExpr::Lookup& value) {
    HdlExpr e;
    std::string why;
    u64 v = 0;
    if (lacks_operand(text) || !e.parse(text, &why) || !e.eval(value, &v)) return std::nullopt;
    return static_cast<i64>(v);  // ([-1:0], a width of 0: two's complement)
}

std::optional<RtlRange> range_of(std::string_view text, const RtlTypes& types, const HdlExpr::Lookup& value, int depth) {
    const std::string range = plain(text, types, value, depth);
    size_t cut = std::string::npos, len = 0;
    int in = 0, asked = 0;
    for (size_t i = 0; i < range.size() && cut == std::string::npos; ++i) {
        const char c = range[i];
        if (c == '(' || c == '[' || c == '{') ++in;
        else if (c == ')' || c == ']' || c == '}') --in;
        else if (in == 0 && c == '?') ++asked;
        else if (in == 0 && c == ':' && asked) --asked;
        else if (in == 0 && c == ':') cut = i, len = 1;
        else if (in == 0 && range.compare(i, 8, " downto ") == 0) cut = i, len = 8;
        else if (in == 0 && range.compare(i, 4, " to ") == 0) cut = i, len = 4;
    }
    RtlRange r;
    if (cut == std::string::npos) {
        const std::optional<i64> n = number(range, value);
        if (!n || *n < 1) return std::nullopt;
        r.right = *n - 1;
        // ([16]: 0 to 15)
    } else {
        const std::optional<i64> a = number(std::string_view(range).substr(0, cut), value), b = number(std::string_view(range).substr(cut + len), value);
        if (!a || !b) return std::nullopt;
        r.left = *a, r.right = *b;
        if ((len == 8 && r.left < r.right) || (len == 4 && r.left > r.right)) return std::nullopt;  // (VHDL's -1 downto 0: nothing)
    }
    constexpr i64 kFar = static_cast<i64>(kMost);
    if (r.left > kFar || r.left < -kFar || r.right > kFar || r.right < -kFar || r.count() > kMost) return std::nullopt;
    return r;
}

std::optional<RtlShape> shape_of(const RtlWidth& w, const RtlTypes& types, const HdlExpr::Lookup& value, int depth) {
    if (depth > 16) return std::nullopt;
    RtlShape out;
    std::vector<std::string> ranges = w.packed;
    if (!w.fields.empty()) {
        out.side_by_side = w.side_by_side;
        for (const RtlWidth& f : w.fields) {
            std::optional<RtlShape> s = shape_of(f, types, value, depth + 1);
            if (!s) return std::nullopt;
            out.fields.push_back({f.name, 0, std::move(*s)});
        }
        u64 up = 0;
        for (size_t i = out.fields.size(); i-- > 0;) {
            if (!w.either) out.fields[i].lsb = up;
            up += out.fields[i].shape.all();
        }
    } else if (!w.type.empty()) {
        static const std::map<std::string, i64, std::less<>> kOwn = {
            {"logic", 1}, {"reg", 1}, {"bit", 1}, {"byte", 8}, {"shortint", 16}, {"int", 32}, {"integer", 32}, {"longint", 64}, {"time", 64},
            {"std_logic", 1}, {"std_ulogic", 1}, {"boolean", 1}};
        // (VHDL's vectors: as many as the range says, and nothing without one)
        static constexpr std::string_view kVectors[] = {"std_logic_vector", "std_ulogic_vector", "unsigned", "signed", "u_unsigned", "u_signed", "bit_vector"};
        if (const auto t = types.find(w.type); t != types.end()) {
            RtlWidth of = t->second;
            if (!of.array.empty() && of.array[0].find("<>") != std::string::npos) {  // (array (natural range <>), its range given here)
                if (ranges.empty()) return std::nullopt;
                of.array[0] = ranges.front();
                ranges.erase(ranges.begin());
            }
            std::optional<RtlShape> s = shape_of(of, types, value, depth + 1);
            if (!s) return std::nullopt;
            out = std::move(*s);
        } else if (const auto own = kOwn.find(w.type); own != kOwn.end()) {
            if (own->second > 1) out.packed.push_back({own->second - 1, 0});
        } else if (std::ranges::find(kVectors, w.type) == std::end(kVectors) || w.packed.empty()) {
            return std::nullopt;
        }
    }
    std::vector<RtlRange> packed, array;
    for (const std::string& r : ranges) {
        const std::optional<RtlRange> n = range_of(r, types, value, depth);
        if (!n) return std::nullopt;
        packed.push_back(*n);
    }
    for (const std::string& r : w.array) {
        const std::optional<RtlRange> n = range_of(r, types, value, depth);
        if (!n) return std::nullopt;
        array.push_back(*n);
    }
    out.packed.insert(out.packed.begin(), packed.begin(), packed.end());
    out.array.insert(out.array.begin(), array.begin(), array.end());
    return out.bits() > kMost ? std::nullopt : std::optional(std::move(out));
}

u64 times(u64 a, u64 b) { return b && a > kMost * 2 / b ? kMost * 2 : a * b; }

}  // namespace

u64 RtlShape::element() const {
    if (fields.empty()) return 1;
    u64 n = 0;
    for (const RtlMember& f : fields) n = std::min(std::max(n, f.lsb + f.shape.all()), kMost * 2);
    return n;
}

u64 RtlShape::bits() const {
    u64 n = element();
    for (const RtlRange& r : packed) n = times(n, r.count());
    return n;
}

u64 RtlShape::all() const {
    u64 n = bits();
    for (const RtlRange& r : array) n = times(n, r.count());
    return n;
}

std::optional<RtlShape> rtl_shape(const RtlWidth& w, const RtlTypes& types, const HdlExpr::Lookup& value) { return shape_of(w, types, value, 0); }

std::optional<RtlBits> rtl_bits(const RtlWidth& w, const RtlTypes& types, const HdlExpr::Lookup& value) {
    const std::optional<RtlShape> s = rtl_shape(w, types, value);
    if (!s) return std::nullopt;
    RtlBits out{s->bits(), {}};
    for (const RtlRange& r : s->array) out.array.push_back(r.count());
    return out;
}

std::optional<i64> rtl_number(std::string_view text, const RtlTypes& types, const HdlExpr::Lookup& value) { return number(plain(text, types, value, 0), value); }
std::optional<RtlRange> rtl_range(std::string_view text, const RtlTypes& types, const HdlExpr::Lookup& value) { return range_of(text, types, value, 0); }

std::string rtl_unscoped(std::string_view text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == ':' && i + 1 < text.size() && text[i + 1] == ':') {
            while (!out.empty() && out.back() == ' ') out.pop_back();
            while (!out.empty() && (std::isalnum(static_cast<unsigned char>(out.back())) || out.back() == '_')) out.pop_back();
            for (++i; i + 1 < text.size() && text[i + 1] == ' ';) ++i;
            continue;
        }
        out += text[i];
    }
    return out;
}

std::map<std::string, u64> rtl_constants(const std::vector<const RtlFile*>& files) {
    std::map<std::string, u64> known;
    std::map<std::string, std::vector<const RtlConst*>> all;
    RtlTypes types;
    for (const RtlFile* f : files) {
        for (const auto& [name, c] : f->constants) all[name].push_back(&c);
        if (!f->constants.empty()) types.insert(f->types.begin(), f->types.end());
    }
    const HdlExpr::Lookup value = [&](const std::string& n, u64* v) { return rtl_constant(known, n, v); };
    // (One made from others waits for them.)
    for (bool more = !all.empty(); more;) {
        more = false;
        for (auto it = all.begin(); it != all.end();) {
            std::optional<i64> v;
            bool same = true;
            for (const RtlConst* c : it->second) {
                const std::optional<i64> x = rtl_number(c->value, types, value);
                same &= x && (!v || *v == *x);
                if (x) v = x;
            }
            if (!v || !same) {
                ++it;
                continue;
            }
            known.emplace(it->first, static_cast<u64>(*v)), more = true;
            it = all.erase(it);
        }
    }
    return known;
}

bool rtl_constant(const std::map<std::string, u64>& all, const std::string& name, u64* value) {
    const size_t dot = name.rfind('.');
    const auto it = all.find(dot == std::string::npos ? name : name.substr(dot + 1));
    if (it == all.end()) return false;
    *value = it->second;
    return true;
}

std::string rtl_bits_text(const RtlBits& b) {
    std::string out;
    for (const u64 n : b.array) out += std::to_string(n) + " \xC3\x97 ";
    return out + std::to_string(b.bits) + (b.bits == 1 ? " bit" : " bits");
}

HdlExpr::Lookup hdl_param_defaults(const HdlModule& m) {
    // (one's default may be written with another: `deep` stops two that name each other)
    auto look = std::make_shared<std::function<bool(const std::string&, u64*, int)>>();
    *look = [&m, self = std::weak_ptr(look)](const std::string& name, u64* v, int deep) {
        if (deep > 16) return false;
        for (const HdlParam& q : m.params) {
            if (q.name != name) continue;
            HdlExpr e;
            std::string why;
            const auto next = self.lock();
            return next && e.parse(q.value, &why) && e.eval([&](const std::string& n, u64* x) { return (*next)(n, x, deep + 1); }, v);
        }
        return false;
    };
    return [look](const std::string& name, u64* v) { return (*look)(name, v, 0); };
}

std::optional<u32> hdl_port_bits(const HdlModule& m, const HdlPort& p) {
    if (!p.array.empty()) return std::nullopt;
    if (!p.type.empty() && p.type != "logic" && p.type != "wire" && p.type != "reg" && p.type != "bit") return std::nullopt;
    if (p.range.empty()) return p.ranged ? static_cast<u32>(std::abs(p.msb - p.lsb)) + 1 : 1;
    const HdlExpr::Lookup value = hdl_param_defaults(m);
    const std::string_view all = p.written.empty() ? std::string_view(p.range) : std::string_view(p.written);
    u64 bits = 1;
    int depth = 0;
    size_t from = 0;
    for (size_t i = 0; i < all.size(); ++i) {
        if (all[i] == '[' && depth++ == 0) from = i + 1;
        if (all[i] != ']' || depth == 0 || --depth != 0) continue;
        const std::optional<RtlRange> r = rtl_range(all.substr(from, i - from), {}, value);
        if (!r || r->count() > 1u << 16 || (bits *= r->count()) > 1u << 16) return std::nullopt;
    }
    return static_cast<u32>(bits);
}

}  // namespace blit

#include "datagen.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kNote = "blit: generate ", kEnd = "blit: end";

// ---------------------------------------------------------------- the recipe

// The sequences known by name (ITU-T O.150 and IEEE 802.3's): the register's
// bits, and the powers of x in its polynomial.
struct Prbs {
    std::string_view name;
    std::string_view polynomial;
};
constexpr Prbs kPrbs[] = {
    {"prbs7", "x^7+x^6+1"},
    {"prbs9", "x^9+x^5+1"},
    {"prbs11", "x^11+x^9+1"},
    {"prbs13", "x^13+x^12+x^2+x+1"},
    {"prbs15", "x^15+x^14+1"},
    {"prbs20", "x^20+x^3+1"},
    {"prbs23", "x^23+x^18+1"},
    {"prbs29", "x^29+x^27+1"},
    {"prbs31", "x^31+x^28+1"},
};

// The forms the data is written in: a row each.
struct Form {
    std::string_view name;
    GenAs as;
    std::string_view comment;
};
constexpr Form kForms[] = {{"c", GenAs::kC, "// "}, {"mem", GenAs::kMem, "// "}, {"plain", GenAs::kPlain, "# "}};

const Form& form_of(GenAs as) { return *std::ranges::find(kForms, as, &Form::as); }

constexpr u32 bit(GenKind k) { return 1u << static_cast<u32>(k); }
constexpr u32 kEvery = ~0u;

bool blank(char c) { return c == ' ' || c == '\t'; }

bool integer(std::string_view s, i64 least, i64 most, i64* v, std::string* why) {
    CalcValue c;
    if (!calc_eval(s, &c, why)) return false;
    if (c.is_float || c.i < least || c.i > most) return *why = "takes a whole number from " + std::to_string(least) + " to " + std::to_string(most), false;
    return *v = c.i, true;
}

bool polynomial(std::string_view s, GenRecipe* r, std::string* why) {
    bool one = false;
    for (std::string_view term : str_split(s, '+')) {
        term = str_trim(term);
        u32 power = 1;
        if (term == "1") {
            one = true;
            continue;
        }
        bool good = term == "x";
        if (term.starts_with("x^")) {
            const auto e = std::from_chars(term.data() + 2, term.data() + term.size(), power);
            good = e.ec == std::errc() && e.ptr == term.data() + term.size() && power >= 1 && power <= 64;
        }
        if (!good) return *why = "\"" + std::string(s) + "\" is no polynomial such as x^7+x^6+1 (up to x^64), nor prbs7, 9, 11, 13, 15, 20, 23, 29 or 31", false;
        r->taps ^= 1ull << (power - 1);
        r->degree = std::max(r->degree, power);
    }
    if (!one || r->degree < 2) return *why = "a sequence's polynomial ends in +1 and has x^2 or more: x^7+x^6+1", false;
    return true;
}

bool x_range(std::string_view v, GenRecipe* r, std::string* why) {
    const size_t dots = v.find("..");
    if (dots == std::string_view::npos) return *why = "is written 0..1 (its end left out) or 0..=1 (with its end)", false;
    std::string_view to = v.substr(dots + 2);
    r->x_closed = to.starts_with('=');
    if (r->x_closed) to.remove_prefix(1);
    return calc_eval(v.substr(0, dots), &r->x_from, why) && calc_eval(to, &r->x_to, why);
}

template <class T>
bool one_of(std::string_view v, std::initializer_list<std::pair<std::string_view, T>> list, T* out, std::string* why) {
    std::string names;
    for (const auto& [name, value] : list) {
        if (name == v) return *out = value, true;
        names += (names.empty() ? "" : ", ") + std::string(name);
    }
    return *why = "is one of " + names, false;
}

bool c_name(std::string_view v) {
    auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
    return !v.empty() && letter(v[0]) && std::ranges::all_of(v, [&](char c) { return letter(c) || (c >= '0' && c <= '9'); });
}

// What a recipe says after its kind: each key, the kinds it is for, and how
// it is read. (`why` goes on from "KEY ".)
struct Key {
    std::string_view name;
    u32 kinds;
    bool (*read)(std::string_view v, GenRecipe* r, std::string* why);
};
constexpr u32 kNumbers = bit(GenKind::kTable) | bit(GenKind::kPrbs) | bit(GenKind::kRandom);
constexpr u32 kSeeded = bit(GenKind::kPrbs) | bit(GenKind::kRandom) | bit(GenKind::kUuid);
constexpr Key kKeys[] = {
    {"n", kEvery, [](std::string_view v, GenRecipe* r, std::string* why) {
         i64 n = 0;
         return integer(v, 1, static_cast<i64>(kGenMost), &n, why) && (r->n = static_cast<u64>(n), true);
     }},
    {"x", bit(GenKind::kTable), x_range},
    {"format", kNumbers, [](std::string_view v, GenRecipe* r, std::string* why) { return num_format_parse(v, &r->format, why); }},
    {"round", bit(GenKind::kTable), [](std::string_view v, GenRecipe* r, std::string* why) {
         return one_of<NumRound>(v, {{"nearest", NumRound::kNearest}, {"floor", NumRound::kFloor}, {"zero", NumRound::kZero}}, &r->round, why);
     }},
    {"overflow", bit(GenKind::kTable), [](std::string_view v, GenRecipe* r, std::string* why) {
         return one_of<NumOverflow>(v, {{"saturate", NumOverflow::kSaturate}, {"wrap", NumOverflow::kWrap}, {"error", NumOverflow::kError}}, &r->overflow, why);
     }},
    {"seed", kSeeded, [](std::string_view v, GenRecipe* r, std::string* why) {
         CalcValue c;
         if (!calc_eval(v, &c, why)) return false;
         if (c.is_float) return *why = "is a whole number", false;
         return r->seed = static_cast<u64>(c.i), true;
     }},
    {"from", bit(GenKind::kRandom), [](std::string_view v, GenRecipe* r, std::string* why) { return calc_eval(v, &r->from.emplace(), why); }},
    {"to", bit(GenKind::kRandom), [](std::string_view v, GenRecipe* r, std::string* why) { return calc_eval(v, &r->to.emplace(), why); }},
    {"order", bit(GenKind::kPrbs), [](std::string_view v, GenRecipe* r, std::string* why) { return one_of<bool>(v, {{"msb", false}, {"lsb", true}}, &r->lsb_first, why); }},
    {"invert", bit(GenKind::kPrbs), [](std::string_view v, GenRecipe* r, std::string* why) { return one_of<bool>(v, {{"yes", true}, {"no", false}}, &r->invert, why); }},
    {"name", kEvery, [](std::string_view v, GenRecipe* r, std::string* why) {
         if (!c_name(v)) return *why = "is letters, digits and _, no digit first", false;
         return r->name = v, true;
     }},
    {"base", kNumbers, [](std::string_view v, GenRecipe* r, std::string* why) { return one_of<int>(v, {{"dec", 10}, {"hex", 16}, {"bin", 2}}, &r->base, why); }},
    {"at", kEvery, [](std::string_view v, GenRecipe* r, std::string* why) {
         i64 at = 0;
         return integer(v, 0, INT64_MAX, &at, why) && (r->at = static_cast<u64>(at), true);
     }},
    {"note", kEvery, [](std::string_view v, GenRecipe* r, std::string* why) { return one_of<bool>(v, {{"yes", true}, {"no", false}}, &r->note, why); }},
    {"as", kEvery, [](std::string_view v, GenRecipe* r, std::string* why) { return one_of<GenAs>(v, {{"c", GenAs::kC}, {"mem", GenAs::kMem}, {"plain", GenAs::kPlain}}, &r->as, why); }},
};

const Key* key_of(std::string_view name) {
    const auto* k = std::ranges::find(kKeys, name, &Key::name);
    return k == std::end(kKeys) ? nullptr : k;
}

// Where the first KEY= is, a blank before it: the end of the formula.
size_t keys_start(std::string_view s) {
    for (size_t i = 1; i < s.size(); ++i) {
        if (!blank(s[i - 1]) || blank(s[i])) continue;
        const size_t eq = s.find_first_of("= \t", i);
        if (eq != std::string_view::npos && s[eq] == '=' && key_of(s.substr(i, eq - i))) return i;
    }
    return s.size();
}

}  // namespace

bool gen_parse(std::string_view recipe, GenAs as, u64 fresh, GenRecipe* out, std::string* why) {
    GenRecipe r;
    r.as = as;
    recipe = str_trim(recipe);
    const size_t keys = keys_start(recipe);
    std::string_view head = str_trim(recipe.substr(0, keys));
    const std::string_view kind = head.substr(0, std::min(head.find_first_of(" \t"), head.size()));
    const std::string_view rest = str_trim(head.substr(kind.size()));
    if (kind == "table") {
        r.kind = GenKind::kTable;
        r.formula = rest;
        r.x_to = {false, 1, 0};
        r.format = {NumFormat::kSigned, 32, 0};
        if (rest.empty()) return *why = "a table needs a formula: table sin(2*pi*i/n) n=256 format=Q1.15", false;
    } else if (kind.starts_with("prbs")) {
        r.kind = GenKind::kPrbs;
        const auto* known = std::ranges::find(kPrbs, kind, &Prbs::name);
        if (known != std::end(kPrbs) && !rest.empty()) return *why = std::string(kind) + " has its polynomial already", false;
        if (!polynomial(known != std::end(kPrbs) ? known->polynomial : kind == "prbs" ? rest : kind, &r, why)) return false;
    } else if (kind == "random" || kind == "uuid") {
        r.kind = kind == "random" ? GenKind::kRandom : GenKind::kUuid;
        if (r.kind == GenKind::kRandom) r.format = {NumFormat::kUnsigned, 32, 0};
        if (!rest.empty()) return *why = "\"" + std::string(rest) + "\" is not KEY=VALUE", false;
    } else {
        return *why = kind.empty() ? "table FORMULA, prbs7, random or uuid" : "\"" + std::string(kind) + "\" is not table, prbs7, random or uuid", false;
    }

    u32 had = 0;
    for (std::string_view left = str_trim(recipe.substr(keys)); !left.empty();) {
        const std::string_view word = left.substr(0, std::min(left.find_first_of(" \t"), left.size()));
        left = str_trim(left.substr(word.size()));
        const size_t eq = word.find('=');
        const Key* k = eq == std::string_view::npos ? nullptr : key_of(word.substr(0, eq));
        if (!k) return *why = "\"" + std::string(word) + "\" is not understood (n, x, format, seed, name, as ...: KEY=VALUE, no blanks in it)", false;
        const std::string name(k->name);
        const u32 one = 1u << (k - kKeys);
        if (had & one) return *why = name + " is there twice", false;
        had |= one;
        if (!(k->kinds & bit(r.kind))) return *why = std::string(kind) + " takes no " + name, false;
        if (!k->read(word.substr(eq + 1), &r, why)) return *why = name + ": " + *why, false;
    }
    auto has = [&](std::string_view name) { return (had & 1u << (key_of(name) - kKeys)) != 0; };
    const bool whole = r.format.kind != NumFormat::kFloat;

    if (!has("n")) return *why = "how many? n=256", false;
    if (r.kind == GenKind::kPrbs) {
        if (r.format.kind != NumFormat::kUnsigned || r.format.frac) return *why = "a bit sequence is written in words: format=u1 to u64", false;
        const u64 most = r.degree >= 64 ? ~0ull : (1ull << r.degree) - 1;
        if (!has("seed")) r.seed = most;
        if (r.seed == 0 || r.seed > most) return *why = "seed: the register's " + std::to_string(r.degree) + " bits, not all 0: 1 to " + hex_u64(most), false;
    } else if (r.kind != GenKind::kTable && !has("seed")) {
        r.seed = fresh;
    }
    if (!whole && r.kind == GenKind::kTable && has("round")) return *why = "round: a floating-point value is rounded to the nearest always", false;
    if (!whole && r.overflow == NumOverflow::kWrap) return *why = "overflow: a floating-point value does not wrap", false;
    if (has("at") && r.as != GenAs::kMem) return *why = "at: an address is for as=mem", false;
    if (r.as == GenAs::kMem) {
        if (has("base") && r.base == 10) return *why = "base: a .mem file is hex or bin", false;
        if (!has("base")) r.base = 16;
    } else if (has("base") && r.base != 10 && !whole) {
        return *why = "base: a floating-point number is written in decimal", false;
    } else if (!has("base") && r.as == GenAs::kC && r.format.kind == NumFormat::kUnsigned && r.kind != GenKind::kTable) {
        r.base = 16;
    }
    if (!has("note")) r.note = r.as != GenAs::kPlain;
    if (r.name.empty()) r.name = r.kind == GenKind::kTable ? "table" : r.kind == GenKind::kPrbs ? "prbs" : r.kind == GenKind::kRandom ? "samples" : "ids";
    r.text = recipe;
    if (r.kind != GenKind::kTable && !has("seed")) r.text += " seed=" + (r.kind == GenKind::kPrbs ? hex_u64(r.seed) : std::to_string(r.seed));
    if (!has("as")) r.text += " as=" + std::string(form_of(r.as).name);
    *out = std::move(r);
    return true;
}

// ---------------------------------------------------------------- the values

namespace {

// splitmix64 (Steele, Lea and Flood): each 64 bits from a counter.
struct Random {
    u64 state;
    u64 next() {
        u64 z = state += 0x9e3779b97f4a7c15ull;
        z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ z >> 27) * 0x94d049bb133111ebull;
        return z ^ z >> 31;
    }
    // One of `count`, each as likely (0: any 64 bits).
    u64 below(u64 count) {
        if (!count) return next();
        const u64 over = (~0ull % count + 1) % count;  // (2^64 mod count: the last draws, taken again)
        u64 v = next();
        while (v > ~0ull - over) v = next();
        return v % count;
    }
};

bool table_values(const GenRecipe& r, std::vector<u64>* out, u64* clipped, std::string* why) {
    const double x0 = r.x_from.is_float ? r.x_from.f : static_cast<double>(r.x_from.i), x1 = r.x_to.is_float ? r.x_to.f : static_cast<double>(r.x_to.i);
    const u64 steps = r.x_closed ? std::max<u64>(1, r.n - 1) : r.n;
    CalcScope scope{{{"i", {}}, {"n", {false, static_cast<i64>(r.n), 0}}, {"x", {true, 0, 0}}}, true};
    for (u64 i = 0; i < r.n; ++i) {
        scope.names[0].second.i = static_cast<i64>(i);
        scope.names[2].second.f = r.x_closed && i == steps ? x1 : x0 + (x1 - x0) * static_cast<double>(i) / static_cast<double>(steps);
        const auto at = [&] { return " (at i = " + std::to_string(i) + ")"; };
        CalcValue v;
        if (!calc_eval(r.formula, &v, why, &scope)) return *why += i ? at() : "", false;
        u64 raw = 0;
        bool fits = true;
        if (!num_encode(v, r.format, r.round, r.overflow == NumOverflow::kWrap, &raw, &fits)) return *why = "the formula gives no finite number" + at(), false;
        if (!fits && r.overflow == NumOverflow::kError) return *why = calc_rows(v)[0] + " does not fit in " + r.format.text() + at(), false;
        *clipped += !fits;
        out->push_back(raw);
    }
    return true;
}

void prbs_values(const GenRecipe& r, std::vector<u64>* out) {
    // (A Fibonacci register shifted left: the bit shifted in is the sequence's next.)
    u64 state = r.seed;
    for (u64 i = 0; i < r.n; ++i) {
        u64 word = 0;
        for (u32 k = 0; k < r.format.bits; ++k) {
            const u64 next = static_cast<u64>(std::popcount(state & r.taps)) & 1;
            state = state << 1 | next;
            word |= (next ^ (r.invert ? 1 : 0)) << (r.lsb_first ? k : r.format.bits - 1 - k);
        }
        out->push_back(word);
    }
}

bool random_values(const GenRecipe& r, std::vector<u64>* out, std::string* why) {
    Random random{r.seed};
    const NumFormat& f = r.format;
    if (f.kind == NumFormat::kFloat) {
        auto real = [](const CalcValue& v) { return v.is_float ? v.f : static_cast<double>(v.i); };
        const double lo = r.from ? real(*r.from) : 0, hi = r.to ? real(*r.to) : 1;
        if (!(lo <= hi)) return *why = "from is more than to", false;
        for (u64 i = 0; i < r.n; ++i) {
            u64 raw = 0;
            bool fits = true;
            const double unit = static_cast<double>(random.next() >> 11) * 0x1p-53;
            if (!num_encode({true, 0, lo + (hi - lo) * unit}, f, NumRound::kNearest, false, &raw, &fits) || !fits) return *why = "from and to do not fit in " + f.text(), false;
            out->push_back(raw);
        }
        return true;
    }
    const bool is_signed = f.kind == NumFormat::kSigned;
    u64 lo = is_signed ? f.mask() / 2 + 1 : 0, hi = is_signed ? f.mask() / 2 : f.mask();
    for (const auto& [v, raw, name] : {std::tuple{&r.from, &lo, "from"}, std::tuple{&r.to, &hi, "to"}}) {
        bool fits = true;
        if (*v && (!num_encode(**v, f, NumRound::kNearest, false, raw, &fits) || !fits)) return *why = std::string(name) + " does not fit in " + f.text(), false;
    }
    const u64 a = static_cast<u64>(num_signed(lo, f)), b = static_cast<u64>(num_signed(hi, f));
    if (is_signed ? static_cast<i64>(a) > static_cast<i64>(b) : a > b) return *why = "from is more than to", false;
    for (u64 i = 0; i < r.n; ++i) out->push_back((a + random.below(b - a + 1)) & f.mask());
    return true;
}

// ---------------------------------------------------------------- written

std::string digits(u64 v, int base, u32 width) {
    char b[64];
    const auto e = std::to_chars(b, b + sizeof b, v, base);
    std::string s(b, e.ptr);
    return s.size() < width ? std::string(width - s.size(), '0') + s : s;
}

// A floating-point value, the shortest that reads back the same.
std::string real_text(u64 raw, const NumFormat& f) {
    char b[64];
    const double v = num_value(raw, f);
    const auto e = f.bits == 64 ? std::to_chars(b, b + sizeof b, v) : std::to_chars(b, b + sizeof b, static_cast<float>(v));
    return std::string(b, e.ptr);
}

u32 digits_for(const NumFormat& f, int base) { return base == 16 ? (f.bits + 3) / 4 : f.bits; }

std::string number_text(u64 raw, const NumFormat& f, int base) {
    const i64 s = num_signed(raw, f);
    const bool minus = f.kind == NumFormat::kSigned && s < 0;
    const u64 v = minus ? 0 - static_cast<u64>(s) : raw;
    if (base == 10) return (minus ? "-" : "") + std::to_string(v);
    return std::string(minus ? "-" : "") + (base == 16 ? "0x" : "0b") + digits(v, base, digits_for(f, base));
}

// An element of the C array.
std::string c_text(u64 raw, const GenRecipe& r) {
    const NumFormat& f = r.format;
    if (f.kind == NumFormat::kFloat) {
        if (f.bits <= 16) return "0x" + digits(raw, 16, f.bits / 4);
        std::string s = real_text(raw, f);
        if (s.find_first_of(".e") == std::string::npos) s += ".0";
        return f.bits == 32 ? s + "f" : s;
    }
    // (The least of 64 bits has no literal of its own: its digits alone are too large for a long long.)
    if (f.kind == NumFormat::kSigned && f.bits == 64 && raw == 1ull << 63) return number_text(raw + 1, f, r.base) + " - 1";
    std::string s = number_text(raw, f, r.base);
    if (f.kind == NumFormat::kUnsigned && raw > static_cast<u64>(INT64_MAX)) s += "u";
    return s;
}

std::string c_type(const NumFormat& f) {
    if (f.kind == NumFormat::kFloat && f.bits > 16) return f.bits == 32 ? "float" : "double";
    return (f.kind == NumFormat::kSigned ? "int" : "uint") + std::to_string(std::bit_ceil(std::max(8u, f.bits))) + "_t";
}

std::string c_array(const GenRecipe& r, const std::vector<u64>& values) {
    std::vector<std::string> all;
    size_t widest = 0;
    for (const u64 v : values) {
        all.push_back(c_text(v, r));
        widest = std::max(widest, all.back().size());
    }
    size_t row = 16;  // as many as fit in 100 columns
    while (row > 1 && 3 + row * (widest + 2) > 100) row /= 2;
    std::string out = "static const " + c_type(r.format) + " " + r.name + "[" + std::to_string(r.n) + "] = {\n";
    for (size_t i = 0; i < all.size(); ++i) {
        out += i % row ? " " : "    ";
        out.append(widest - all[i].size(), ' ');
        out += all[i];
        out += i + 1 == all.size() ? "\n" : (i + 1) % row ? "," : ",\n";
    }
    return out + "};\n";
}

// RFC 9562's version 4: 122 random bits.
struct Uuid {
    u64 high, low;
    std::string text() const {
        const std::string h = digits(high, 16, 16), l = digits(low, 16, 16);
        return h.substr(0, 8) + "-" + h.substr(8, 4) + "-" + h.substr(12) + "-" + l.substr(0, 4) + "-" + l.substr(4);
    }
};

std::string uuids(const GenRecipe& r) {
    Random random{r.seed};
    std::string out;
    if (r.as == GenAs::kC) out = "static const uint8_t " + r.name + "[" + std::to_string(r.n) + "][16] = {\n";
    for (u64 i = 0; i < r.n; ++i) {
        Uuid u{random.next(), random.next()};
        u.high = (u.high & ~0xf000ull) | 0x4000;
        u.low = (u.low & ~0ull >> 2) | 1ull << 63;
        if (r.as == GenAs::kPlain) out += u.text();
        if (r.as == GenAs::kMem) out += digits(u.high, 16, 16) + digits(u.low, 16, 16);
        if (r.as == GenAs::kC) {
            out += "    {";
            for (int k = 0; k < 16; ++k) out += (k ? ", 0x" : "0x") + digits((k < 8 ? u.high : u.low) >> (56 - k % 8 * 8) & 0xff, 16, 2);
            out += "},  // " + u.text();
        }
        out += '\n';
    }
    return r.as == GenAs::kC ? out + "};\n" : out;
}

}  // namespace

bool gen_make(const GenRecipe& r, GenMade* out, std::string* why) {
    *out = {};
    std::string body;
    const std::string count = std::to_string(r.n);
    if (r.kind == GenKind::kUuid) {
        body = uuids(r);
        out->said = count + (r.n == 1 ? " UUID" : " UUIDs");
    } else {
        std::vector<u64> values;
        values.reserve(r.n);
        if (r.kind == GenKind::kTable && !table_values(r, &values, &out->clipped, why)) return false;
        if (r.kind == GenKind::kRandom && !random_values(r, &values, why)) return false;
        if (r.kind == GenKind::kPrbs) prbs_values(r, &values);
        const NumFormat& f = r.format;
        if (r.as == GenAs::kC) {
            body = c_array(r, values);
        } else {
            for (const u64 v : values) {
                body += r.as == GenAs::kMem ? digits(v, r.base, digits_for(f, r.base)) : f.kind == NumFormat::kFloat ? real_text(v, f) : number_text(v, f, r.base);
                body += '\n';
            }
        }
        out->said = count + (r.n == 1 ? " value" : " values") + " of " + f.text();
        if (r.kind != GenKind::kPrbs) {
            auto less = [&](u64 a, u64 b) {
                if (f.kind == NumFormat::kFloat) return num_value(a, f) < num_value(b, f);
                return f.kind == NumFormat::kSigned ? num_signed(a, f) < num_signed(b, f) : a < b;
            };
            auto shown = [&](u64 v) {
                if (f.kind != NumFormat::kFloat && !f.frac) return number_text(v, f, 10);
                char b[32];
                const auto e = std::to_chars(b, b + sizeof b, num_value(v, f), std::chars_format::general, 6);
                return std::string(b, e.ptr);
            };
            const auto [lo, hi] = std::ranges::minmax_element(values, less);
            out->said += ", from " + shown(*lo) + " to " + shown(*hi);
        }
        if (out->clipped) out->said += "; " + std::to_string(out->clipped) + (r.overflow == NumOverflow::kWrap ? " wrapped round" : " held at its limit");
    }
    if (r.at) body.insert(0, "@" + digits(*r.at, 16, 0) + "\n");
    const std::string comment(form_of(r.as).comment);
    out->text = r.note ? comment + std::string(kNote) + r.text + "\n" + body + comment + std::string(kEnd) + "\n" : body;
    return true;
}

// ---------------------------------------------------------------- in a text

std::vector<GenBlock> gen_blocks(std::string_view text, GenAs slashes) {
    std::vector<GenBlock> out;
    bool open = false;  // the last one's end is not found yet
    for (size_t at = 0; at < text.size();) {
        const size_t nl = text.find('\n', at), end = nl == std::string_view::npos ? text.size() : nl;
        const std::string_view line = text.substr(at, end - at), s = str_trim(line);
        for (const Form& f : kForms) {
            if (f.as == GenAs::kMem || !s.starts_with(f.comment)) continue;  // (a .mem file's comment is C's)
            const std::string_view said = s.substr(f.comment.size());
            const size_t stop = end - (line.ends_with('\r') ? 1 : 0);
            if (said.starts_with(kNote)) {
                out.push_back({at, stop, std::string(said.substr(kNote.size())), f.as == GenAs::kC ? slashes : f.as, std::string(line.substr(0, line.find_first_not_of(" \t")))});
                open = true;
            } else if (open && said == kEnd) {
                out.back().to = stop;
                open = false;
            }
        }
        at = end + 1;
    }
    return out;
}

std::string gen_placed(std::string_view lines, std::string_view indent, bool crlf) {
    std::string out;
    for (size_t at = 0; at < lines.size();) {
        const size_t nl = std::min(lines.find('\n', at), lines.size());
        out += indent;
        out += lines.substr(at, nl - at);
        if (nl < lines.size()) out += crlf ? "\r\n" : "\n";
        at = nl + 1;
    }
    return out;
}

bool gen_again(std::string_view text, GenAs slashes, bool crlf, u64 fresh, GenAgain* out, std::string* why) {
    *out = {};
    for (const GenBlock& b : gen_blocks(text, slashes)) {
        GenRecipe r;
        GenMade made;
        if (!gen_parse(b.recipe, b.as, fresh + out->blocks, &r, why) || !gen_make(r, &made, why)) {
            *why = "line " + std::to_string(std::ranges::count(text.substr(0, b.at), '\n') + 1) + ": " + *why;
            return false;
        }
        ++out->blocks;
        out->clipped += made.clipped;
        made.text.pop_back();  // (the last line's end stays the text's)
        std::string now = gen_placed(made.text, b.indent, crlf);
        if (now != text.substr(b.at, b.to - b.at)) out->changes.push_back({b.at, b.to, std::move(now)});
    }
    return true;
}

std::vector<GenPreset> gen_presets(u64 seed) {
    const std::string s = " seed=" + std::to_string(seed);
    return {
        {"Lookup table", "table sin(2*pi*i/n) n=256 format=Q1.15 name=sine"},
        {"Table over a range of x", "table exp(-x*x/2) x=-4..=4 n=65 format=UQ1.15 name=bell"},
        {"Pseudo-random bits (PRBS)", "prbs7 n=16 format=u8 seed=0x7f"},
        {"Bits by a polynomial", "prbs x^16+x^14+x^13+x^11+1 n=64 format=u16 seed=0xace1"},
        {"Random numbers", "random n=64 format=i16 from=-1000 to=1000" + s},
        {"UUIDs", "uuid n=4" + s},
        {"Walking ones", "table 1<<(i%8) n=8 format=u8 base=hex name=walking_ones"},
        {"Checkerboard", "table 0x55<<(i%2) n=16 format=u8 base=hex name=checkerboard"},
        {"Gray code", "table i^(i>>1) n=16 format=u4 name=gray"},
    };
}

}  // namespace blit

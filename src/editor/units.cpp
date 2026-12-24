#include "units.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <numbers>

namespace blit {

namespace {

// The dimensions, by what they are in.
constexpr UnitDim dim(int m, int kg, int s, int a, int k = 0, int mol = 0, int cd = 0, int bit = 0) {
    const auto p = [](int v) { return static_cast<i32>(v * kUnitPower); };
    return {{p(m), p(kg), p(s), p(a), p(k), p(mol), p(cd), p(bit)}};
}
constexpr UnitDim kNone{}, kLength = dim(1, 0, 0, 0), kMass = dim(0, 1, 0, 0), kTime = dim(0, 0, 1, 0), kCurrent = dim(0, 0, 0, 1), kTemperature = dim(0, 0, 0, 0, 1),
                  kPerTime = dim(0, 0, -1, 0), kVoltage = dim(2, 1, -3, -1), kResistance = dim(2, 1, -3, -2), kConductance = dim(-2, -1, 3, 2), kPower = dim(2, 1, -3, 0),
                  kEnergy = dim(2, 1, -2, 0), kCharge = dim(0, 0, 1, 1), kCapacitance = dim(-2, -1, 4, 2), kInductance = dim(2, 1, -2, -2), kFlux = dim(2, 1, -2, -1),
                  kFluxDensity = dim(0, 1, -2, -1), kForce = dim(1, 1, -2, 0), kPressure = dim(-1, 1, -2, 0), kData = dim(0, 0, 0, 0, 0, 0, 0, 1),
                  kDataRate = dim(0, 0, -1, 0, 0, 0, 0, 1), kVolume = dim(3, 0, 0, 0);
constexpr UnitDim kRootHertz{{0, 0, -kUnitPower / 2, 0, 0, 0, 0, 0}};

// How a unit takes prefixes: SI's (and is SI's), a byte's (and Ki, Mi), or none.
enum class Takes : u8 { kPrefix, kBinary, kNothing };
struct Unit {
    std::string_view name;   // as typed
    std::string_view shown;  // as written ("": the same)
    UnitDim of;
    double scale;
    Takes takes;
    double offset = 0;
};
constexpr double kInch = 0.0254, kPound = 0.45359237;
constexpr Unit kUnits[] = {
    {"m", "", kLength, 1, Takes::kPrefix},
    {"g", "", kMass, 1e-3, Takes::kPrefix},
    {"s", "", kTime, 1, Takes::kPrefix},
    {"A", "", kCurrent, 1, Takes::kPrefix},
    {"K", "", kTemperature, 1, Takes::kPrefix},
    {"mol", "", dim(0, 0, 0, 0, 0, 1), 1, Takes::kPrefix},
    {"cd", "", dim(0, 0, 0, 0, 0, 0, 1), 1, Takes::kPrefix},
    {"V", "", kVoltage, 1, Takes::kPrefix},
    {"ohm", "\xCE\xA9", kResistance, 1, Takes::kPrefix},
    {"ohms", "\xCE\xA9", kResistance, 1, Takes::kPrefix},
    {"Ohm", "\xCE\xA9", kResistance, 1, Takes::kPrefix},
    {"\xCE\xA9", "", kResistance, 1, Takes::kPrefix},
    {"\xE2\x84\xA6", "\xCE\xA9", kResistance, 1, Takes::kPrefix},  // (the ohm sign, not the letter)
    {"S", "", kConductance, 1, Takes::kPrefix},
    {"W", "", kPower, 1, Takes::kPrefix},
    {"VA", "", kPower, 1, Takes::kPrefix},
    {"J", "", kEnergy, 1, Takes::kPrefix},
    {"C", "", kCharge, 1, Takes::kPrefix},
    {"F", "", kCapacitance, 1, Takes::kPrefix},
    {"H", "", kInductance, 1, Takes::kPrefix},
    {"Wb", "", kFlux, 1, Takes::kPrefix},
    {"T", "", kFluxDensity, 1, Takes::kPrefix},
    {"Hz", "", kPerTime, 1, Takes::kPrefix},
    {"Bq", "", kPerTime, 1, Takes::kPrefix},
    {"rtHz", "\xE2\x88\x9AHz", kRootHertz, 1, Takes::kNothing},
    {"\xE2\x88\x9AHz", "", kRootHertz, 1, Takes::kNothing},
    {"N", "", kForce, 1, Takes::kPrefix},
    {"Pa", "", kPressure, 1, Takes::kPrefix},
    {"bar", "", kPressure, 1e5, Takes::kPrefix},
    {"psi", "", kPressure, 6894.757293168361, Takes::kNothing},
    {"L", "", kVolume, 1e-3, Takes::kPrefix},
    {"eV", "", kEnergy, 1.602176634e-19, Takes::kPrefix},
    {"Wh", "", kEnergy, 3600, Takes::kPrefix},
    {"Ah", "", kCharge, 3600, Takes::kPrefix},
    {"bit", "", kData, 1, Takes::kBinary},
    {"bits", "bit", kData, 1, Takes::kBinary},
    {"B", "", kData, 8, Takes::kBinary},
    {"byte", "B", kData, 8, Takes::kNothing},
    {"bytes", "B", kData, 8, Takes::kNothing},
    {"bps", "bit/s", kDataRate, 1, Takes::kPrefix},
    {"baud", "bit/s", kDataRate, 1, Takes::kNothing},
    {"min", "", kTime, 60, Takes::kNothing},
    {"h", "", kTime, 3600, Takes::kNothing},
    {"hr", "h", kTime, 3600, Takes::kNothing},
    {"day", "days", kTime, 86400, Takes::kNothing},
    {"days", "", kTime, 86400, Takes::kNothing},
    {"year", "years", kTime, 365.25 * 86400, Takes::kNothing},
    {"years", "", kTime, 365.25 * 86400, Takes::kNothing},
    {"in", "", kLength, kInch, Takes::kNothing},
    {"inch", "in", kLength, kInch, Takes::kNothing},
    {"mil", "", kLength, kInch / 1000, Takes::kNothing},
    {"mils", "mil", kLength, kInch / 1000, Takes::kNothing},
    {"thou", "mil", kLength, kInch / 1000, Takes::kNothing},
    {"ft", "", kLength, 12 * kInch, Takes::kNothing},
    {"yd", "", kLength, 36 * kInch, Takes::kNothing},
    {"mi", "", kLength, 63360 * kInch, Takes::kNothing},
    {"ozcu", "oz Cu", kLength, 34.79e-6, Takes::kNothing},  // (a board's copper: an ounce of it over a square foot)
    {"lb", "", kMass, kPound, Takes::kNothing},
    {"oz", "", kMass, kPound / 16, Takes::kNothing},
    {"degC", "\xC2\xB0" "C", kTemperature, 1, Takes::kNothing, 273.15},
    {"\xC2\xB0" "C", "", kTemperature, 1, Takes::kNothing, 273.15},
    {"degF", "\xC2\xB0" "F", kTemperature, 5.0 / 9, Takes::kNothing, 459.67 * 5 / 9},
    {"\xC2\xB0" "F", "", kTemperature, 5.0 / 9, Takes::kNothing, 459.67 * 5 / 9},
    {"rad", "", kNone, 1, Takes::kPrefix},
    {"deg", "\xC2\xB0", kNone, std::numbers::pi / 180, Takes::kNothing},
    {"\xC2\xB0", "", kNone, std::numbers::pi / 180, Takes::kNothing},
    {"ppm", "", kNone, 1e-6, Takes::kNothing},
    {"ppb", "", kNone, 1e-9, Takes::kNothing},
    {"rpm", "", kPerTime, 1.0 / 60, Takes::kNothing},
};

struct Prefix {
    std::string_view name;   // as typed
    std::string_view shown;
    double by;
    bool binary = false;     // (of bytes and bits)
};
constexpr Prefix kPrefixes[] = {
    {"Ki", "Ki", 1024, true},
    {"Mi", "Mi", 1048576, true},
    {"Gi", "Gi", 1073741824, true},
    {"Ti", "Ti", 1099511627776, true},
    {"f", "f", 1e-15},
    {"p", "p", 1e-12},
    {"n", "n", 1e-9},
    {"u", "\xC2\xB5", 1e-6},
    {"\xC2\xB5", "\xC2\xB5", 1e-6},  // (micro)
    {"\xCE\xBC", "\xC2\xB5", 1e-6},  // (mu, as a keyboard has it)
    {"m", "m", 1e-3},
    {"c", "c", 1e-2},
    {"d", "d", 1e-1},
    {"k", "k", 1e3},
    {"K", "k", 1e3, true},  // (KB; not Km, KV)
    {"M", "M", 1e6},
    {"G", "G", 1e9},
    {"T", "T", 1e12},
    {"P", "P", 1e15},
};

// What a value of a dimension is shown in, and what the dimension is
// called; `most`: the largest prefix it is given.
struct Shown {
    std::string_view unit;
    std::string_view what;
    double most = 1e12;
};
constexpr Shown kShown[] = {
    {"V", "a voltage"},
    {"A", "a current"},
    {"\xCE\xA9", "a resistance"},
    {"W", "a power"},
    {"F", "a capacitance"},
    {"H", "an inductance"},
    {"s", "a time", 1},
    {"Hz", "a frequency"},
    {"m", "a length", 1e3},
    {"K", "a temperature", 1},
    {"J", "an energy"},
    {"C", "a charge"},
    {"S", "a conductance"},
    {"g", "a mass", 1e3},
    {"N", "a force"},
    {"Pa", "a pressure"},
    {"T", "a flux density"},
    {"Wb", "a magnetic flux"},
    {"bit", "an amount of data"},
    {"bit/s", "a data rate"},
    {"mol", "an amount of substance", 1},
    {"cd", "a luminous intensity", 1},
    {"m/s", "a speed", 1},
    {"m/s\xC2\xB2", "an acceleration", 1},
    {"V/m", "a field strength"},
    {"\xCE\xA9\xC2\xB7m", "a resistivity"},
    {"A\xC2\xB2\xC2\xB7s", "a fuse's I\xC2\xB2t", 1},
    {"V/\xE2\x88\x9AHz", "a noise density", 1},
    {"A/\xE2\x88\x9AHz", "a noise density", 1},
};
// Areas and volumes: a prefix goes up by its square and its cube.
constexpr struct {
    std::string_view unit, what;
    double scale;
    UnitDim of;
} kPowers[] = {
    {"m\xC2\xB2", "an area", 1, dim(2, 0, 0, 0)},
    {"mm\xC2\xB2", "an area", 1e-6, dim(2, 0, 0, 0)},
    {"\xC2\xB5m\xC2\xB2", "an area", 1e-12, dim(2, 0, 0, 0)},
    {"m\xC2\xB3", "a volume", 1, kVolume},
    {"mm\xC2\xB3", "a volume", 1e-9, kVolume},
    {"\xC2\xB5m\xC2\xB3", "a volume", 1e-18, kVolume},
};

bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool number(char c) { return c >= '0' && c <= '9'; }

// "²", as "^2" says it; 0 for none.
int raised(std::string_view s) { return s.starts_with("\xC2\xB2") ? 2 : s.starts_with("\xC2\xB3") ? 3 : 0; }
bool starts_mark(std::string_view s) {
    for (const std::string_view m : {"\xC2\xB2", "\xC2\xB3", "\xC2\xB7", "\xC3\x97", "\xC3\xB7", "\xE2\x88\x92", "\xE2\x8B\x85"})
        if (s.starts_with(m)) return true;
    return false;
}

// The power after a unit's word at `i` (passed): ^2, ^-1, ², ³; 1 for none,
// 0 where what follows ^ is not one.
int power_at(std::string_view s, size_t* i) {
    if (const int r = raised(s.substr(*i))) return *i += 2, r;
    if (*i >= s.size() || s[*i] != '^') return 1;
    size_t k = *i + 1;
    const bool minus = k < s.size() && s[k] == '-';
    k += minus;
    if (k >= s.size() || !number(s[k]) || (k + 1 < s.size() && number(s[k + 1]))) return 0;
    const int p = s[k] - '0';
    *i = k + 1;
    return minus ? -p : p;
}

std::string power_text(int p) { return p == 1 ? "" : p == 2 ? "\xC2\xB2" : p == 3 ? "\xC2\xB3" : "^" + std::to_string(p); }

UnitSaid powered(UnitSaid u, int p) {
    if (p == 1) return u;
    u.dim = unit_times({}, u.dim, p);
    u.scale = std::pow(u.scale, p);
    u.offset = 0;
    u.text += power_text(p);
    return u;
}

struct Reading {
    std::string_view s;
    bool (*taken)(std::string_view, const void*);
    const void* of;

    // One word and its power, or units in brackets.
    std::optional<UnitSaid> part(size_t* i, int depth, bool blank) const {
        if (*i < s.size() && s[*i] == '(' && depth > 0 && depth < 4) {
            size_t k = *i + 1;
            std::optional<UnitSaid> in = all(&k, depth + 1);
            if (!in || k >= s.size() || s[k] != ')') return std::nullopt;
            *i = k + 1;
            in->text = "(" + in->text + ")";
            return in;
        }
        const std::string_view w = unit_name_at(s, *i);
        if (w.empty() || (blank && taken && taken(w, of))) return std::nullopt;
        std::optional<UnitSaid> u = unit_word(w);
        if (!u) return std::nullopt;
        size_t k = *i + w.size();
        const int p = power_at(s, &k);
        if (p == 0) return std::nullopt;
        *i = k;
        return powered(std::move(*u), p);
    }
    std::optional<UnitSaid> all(size_t* i, int depth) const {
        std::optional<UnitSaid> u = part(i, depth, false);
        while (u) {
            size_t k = *i;
            while (k < s.size() && s[k] == ' ') ++k;
            bool blank = k != *i;
            const std::string_view rest = s.substr(k);
            const size_t mark = rest.starts_with("/") || (rest.starts_with("*") && !rest.starts_with("**")) ? 1 : rest.starts_with("\xC2\xB7") ? 2 : rest.starts_with("\xE2\x8B\x85") ? 3 : 0;
            if (!mark) break;
            const bool over = rest[0] == '/';
            k += mark;
            while (k < s.size() && s[k] == ' ') ++k, blank = true;
            const std::optional<UnitSaid> next = part(&k, depth + 1, blank);
            if (!next) break;
            u->dim = unit_times(u->dim, next->dim, over ? -1 : 1);
            u->scale = over ? u->scale / next->scale : u->scale * next->scale;
            u->offset = 0;  // (a °C in W/°C is a kelvin's step)
            u->si = u->si && next->si;
            u->text += (over ? "/" : "\xC2\xB7") + next->text;
            *i = k;
        }
        return u;
    }
};

// The prefix that has a value read 1 to 1000 in a unit of that scale.
std::string_view prefix_for(double value, double scale, double most, double* by) {
    static constexpr struct {
        std::string_view name;
        double by;
    } kSteps[] = {{"T", 1e12}, {"G", 1e9}, {"M", 1e6}, {"k", 1e3}, {"", 1}, {"m", 1e-3}, {"\xC2\xB5", 1e-6}, {"n", 1e-9}, {"p", 1e-12}, {"f", 1e-15}};
    const double v = std::fabs(value / scale);
    if (v != 0 && std::isfinite(v))
        for (const auto& s : kSteps)
            if (s.by <= most && v / s.by >= 0.9999995) return *by = s.by, s.name;  // (999.9999 of the one below is 1 of this one, as it is written)
    if (v == 0 || !std::isfinite(v)) return *by = 1, "";
    return *by = 1e-15, "f";
}

// What is shown for a dimension, its unit with no prefix.
struct Suits {
    UnitSaid unit;
    std::string what;
    double most = 1e12;
};
Suits suits(const UnitDim& d) {
    static const std::vector<Suits> named = [] {
        std::vector<Suits> all;
        for (const Shown& s : kShown) {
            size_t end = 0;
            all.push_back({*unit_read(s.unit, 0, &end), std::string(s.what), s.most});
        }
        return all;
    }();
    for (const Suits& s : named)
        if (s.unit.dim == d) return s;
    // One of those with a step of another: K/W, V/s, A²·s is C·A.
    for (const int p : {-1, 1, -2, 2})
        for (const char* by : {"s", "W", "A", "V", "K", "m", "Hz", "\xCE\xA9", "bit"})
            for (const Suits& s : named) {
                const UnitSaid b = *unit_word(by);
                if (s.unit.dim == b.dim || s.unit.text.contains("/") || s.unit.text.contains("\xC2\xB7") || unit_times(s.unit.dim, b.dim, p) != d) continue;
                UnitSaid u = s.unit;
                u.dim = d;
                u.text += (p < 0 ? "/" : "\xC2\xB7") + b.text + power_text(std::abs(p));
                return {u, "a value in " + u.text, s.most};
            }
    // SI's own units, each with its power.
    static constexpr std::string_view kBase[] = {"m", "kg", "s", "A", "K", "mol", "cd", "bit"};
    UnitSaid u;
    u.dim = d;
    std::string under;
    for (size_t i = 0; i < std::size(kBase); ++i) {
        const int p = d.power[i];
        if (!p) continue;
        std::string one(kBase[i]);
        if (const int a = std::abs(p); a % kUnitPower == 0) {
            one += power_text(a / kUnitPower);
        } else {
            char b[16];
            std::snprintf(b, sizeof b, "^%.3g", static_cast<double>(a) / kUnitPower);
            one += b;
        }
        std::string& to = p > 0 ? u.text : under;
        to += (to.empty() ? "" : "\xC2\xB7") + one;
    }
    if (!under.empty()) u.text = (u.text.empty() ? "1" : u.text) + (under.contains("\xC2\xB7") ? "/(" + under + ")" : "/" + under);
    return {u, "a value in " + u.text, 0};  // (no prefix: kg's, or a power's)
}

}  // namespace

UnitDim unit_times(const UnitDim& a, const UnitDim& b, int by) {
    UnitDim out = a;
    for (size_t i = 0; i < out.power.size(); ++i) out.power[i] = static_cast<i32>(std::clamp(out.power[i] + b.power[i] * by, -30000, 30000));
    return out;
}

std::optional<UnitDim> unit_power(const UnitDim& a, double p) {
    UnitDim out;
    for (size_t i = 0; i < out.power.size(); ++i) {
        const double to = a.power[i] * p, whole = std::round(to);
        if (!(std::fabs(to - whole) < 1e-6) || std::fabs(whole) > 30000) return std::nullopt;
        out.power[i] = static_cast<i32>(whole);
    }
    return out;
}

std::string_view unit_name_at(std::string_view s, size_t at) {
    size_t i = at;
    while (i < s.size()) {
        if (letter(s[i]) || (i > at && number(s[i]))) ++i;
        else if (static_cast<u8>(s[i]) >= 0x80 && !starts_mark(s.substr(i))) {
            ++i;
            while (i < s.size() && (static_cast<u8>(s[i]) & 0xC0) == 0x80) ++i;
        } else {
            break;
        }
    }
    return s.substr(std::min(at, s.size()), i - std::min(at, s.size()));
}

std::optional<UnitSaid> unit_word(std::string_view w) {
    const auto said = [](const Unit& u, const Prefix* p) {
        const std::string_view shown = u.shown.empty() ? u.name : u.shown;
        return UnitSaid{u.of, u.scale * (p ? p->by : 1), u.offset, (p ? std::string(p->shown) : "") + std::string(shown), u.takes != Takes::kNothing && !(p && p->binary) && u.name != "Wh" && u.name != "Ah" && u.name != "B" && u.name != "eV" && u.name != "bar" && u.name != "L"};
    };
    for (const Unit& u : kUnits)
        if (u.name == w) return said(u, nullptr);
    for (const Unit& u : kUnits) {
        if (u.takes == Takes::kNothing || !w.ends_with(u.name)) continue;
        for (const Prefix& p : kPrefixes)
            if (p.name.size() + u.name.size() == w.size() && w.starts_with(p.name) && (u.takes == Takes::kBinary ? p.by > 1 : !p.binary)) return said(u, &p);  // (no dB: a tenth of a byte is not what is meant)
    }
    // mm2, m3
    if (w.size() > 1 && (w.back() == '2' || w.back() == '3'))
        if (std::optional<UnitSaid> u = unit_word(w.substr(0, w.size() - 1)); u && !number(w[w.size() - 2])) return powered(std::move(*u), w.back() - '0');
    return std::nullopt;
}

std::optional<UnitSaid> unit_read(std::string_view s, size_t at, size_t* end, bool (*taken)(std::string_view, const void*), const void* of) {
    const Reading r{s, taken, of};
    size_t i = at;
    std::optional<UnitSaid> u = r.all(&i, 0);
    if (u) *end = i;
    return u;
}

UnitSaid unit_for(const UnitDim& d, double value) {
    if (d.plain()) return {};
    const auto* best = std::begin(kPowers);
    bool power = false;
    for (const auto& p : kPowers) {
        if (p.of != d) continue;
        if (!power || std::fabs(value) < best->scale) best = &p;  // (the largest first)
        power = true;
    }
    if (power) return {d, best->scale, 0, std::string(best->unit), true};
    const Suits s = suits(d);
    UnitSaid u = s.unit;
    if (s.most > 0) {
        double by = 1;
        const std::string_view p = prefix_for(value, u.scale, s.most, &by);
        u.text.insert(0, p);
        u.scale *= by;
    }
    return u;
}

std::string unit_plain(const UnitDim& d) {
    for (const auto& p : kPowers)
        if (p.of == d) return std::string(p.unit);
    return d.plain() ? "" : suits(d).unit.text;
}

std::string unit_what(const UnitDim& d) {
    if (d.plain()) return "a plain number";
    for (const auto& p : kPowers)
        if (p.of == d) return std::string(p.what);
    return suits(d).what;
}

}  // namespace blit

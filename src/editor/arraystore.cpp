// The model of a file of arrays (arraystore.hpp): the formats' table, the
// tree's order, and cells as text and numbers.
#include "arraystore.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <set>

#include "fsio.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

template <class T>
T read_as(const char* p, bool swap) {
    T v;
    std::memcpy(&v, p, sizeof v);
    if (swap) {
        auto* b = reinterpret_cast<unsigned char*>(&v);
        std::reverse(b, b + sizeof v);
    }
    return v;
}

template <class T>
std::string shortest(T v) {
    if (std::isnan(v)) return "nan";
    if (std::isinf(v)) return v > 0 ? "inf" : "-inf";
    char b[64];
    const auto e = std::to_chars(b, b + sizeof b, v);
    return std::string(b, e.ptr);
}

// A half-precision float's value.
float half_value(u16 h) {
    const u32 sign = (h >> 15) & 1, exp = (h >> 10) & 0x1f, man = h & 0x3ff;
    float v;
    if (exp == 0) v = std::ldexp(static_cast<float>(man), -24);
    else if (exp == 31) v = man ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
    else v = std::ldexp(static_cast<float>(man | 0x400), static_cast<int>(exp) - 25);
    return sign ? -v : v;
}

i64 whole(const ArrayType& t, const char* p) {
    switch (t.size) {
        case 1: return static_cast<signed char>(*p);
        case 2: return read_as<std::int16_t>(p, t.swap);
        case 4: return read_as<i32>(p, t.swap);
        default: return read_as<i64>(p, t.swap);
    }
}

u64 whole_u(const ArrayType& t, const char* p) {
    switch (t.size) {
        case 1: return static_cast<u8>(*p);
        case 2: return read_as<u16>(p, t.swap);
        case 4: return read_as<u32>(p, t.swap);
        default: return read_as<u64>(p, t.swap);
    }
}

// NumPy's units of time, in nanoseconds (a week the longest that is a length of its own).
struct TimeUnit {
    std::string_view name;
    i64 ns;
};
constexpr TimeUnit kUnits[] = {{"ns", 1},        {"us", 1000},          {"ms", 1'000'000},          {"s", 1'000'000'000},
                               {"m", 60'000'000'000}, {"h", 3'600'000'000'000}, {"D", 86'400'000'000'000}, {"W", 604'800'000'000'000}};

// A date counted in `unit`s from 1970, as ISO 8601 writes it (no more of it than the unit has).
std::string date_text(i64 v, std::string_view unit) {
    if (v == std::numeric_limits<i64>::min()) return "NaT";
    const TimeUnit* u = std::ranges::find(kUnits, unit, &TimeUnit::name);
    if (u == std::end(kUnits)) return std::to_string(v) + " " + std::string(unit);
    // (Days, and the nanoseconds of the day: a day counted in anything is whole.)
    const i64 day_ns = 86'400'000'000'000;
    i64 days, rest;
    if (u->ns >= day_ns) days = v * (u->ns / day_ns), rest = 0;
    else {
        const i64 per = day_ns / u->ns;
        days = v / per, rest = v % per;
        if (rest < 0) rest += per, --days;
        rest *= u->ns;
    }
    if (days > 10'000'000 || days < -10'000'000) return std::to_string(v) + " " + std::string(unit);  // (tens of thousands of years off: not a date)
    const std::chrono::year_month_day ymd{std::chrono::sys_days(std::chrono::days(days))};
    char b[48];
    std::snprintf(b, sizeof b, "%04d-%02u-%02u", static_cast<int>(ymd.year()), static_cast<unsigned>(ymd.month()), static_cast<unsigned>(ymd.day()));
    std::string out = b;
    if (u->ns >= day_ns) return out;
    const i64 s = rest / 1'000'000'000, ns = rest % 1'000'000'000;
    std::snprintf(b, sizeof b, "T%02d:%02d:%02d", static_cast<int>(s / 3600), static_cast<int>(s / 60 % 60), static_cast<int>(s % 60));
    out += b;
    if (ns) {
        std::snprintf(b, sizeof b, ".%09d", static_cast<int>(ns));
        out += b;
        while (out.back() == '0') out.pop_back();
    }
    return out;
}

void utf8_add(std::string& s, u32 cp) {
    if (cp < 0x80) s += static_cast<char>(cp);
    else if (cp < 0x800) s += static_cast<char>(0xC0 | cp >> 6), s += static_cast<char>(0x80 | (cp & 0x3f));
    else if (cp < 0x10000) s += static_cast<char>(0xE0 | cp >> 12), s += static_cast<char>(0x80 | ((cp >> 6) & 0x3f)), s += static_cast<char>(0x80 | (cp & 0x3f));
    else if (cp < 0x110000) s += static_cast<char>(0xF0 | cp >> 18), s += static_cast<char>(0x80 | ((cp >> 12) & 0x3f)), s += static_cast<char>(0x80 | ((cp >> 6) & 0x3f)), s += static_cast<char>(0x80 | (cp & 0x3f));
    else s += "\xEF\xBF\xBD";
}

}  // namespace

// ---------------------------------------------------------------- types

ArrayType array_type(std::string_view d) {
    ArrayType t;
    if (d.size() < 2) return t;
    size_t at = 0;
    char order = '|';
    if (d[0] == '<' || d[0] == '>' || d[0] == '|' || d[0] == '=') order = d[0], at = 1;
    const char kind = d[at];
    const std::string rest(d.substr(at + 1));
    char* end = nullptr;
    const unsigned long n = std::strtoul(rest.c_str(), &end, 10);
    if (n > (1u << 24)) return t;
    t.size = static_cast<u32>(n);
    const bool little = std::endian::native == std::endian::little;
    t.swap = (order == '>' && little) || (order == '<' && !little);
    const std::string bits = std::to_string(static_cast<u64>(t.size) * 8);
    switch (kind) {
        case 'f':
            if (t.size == 2 || t.size == 4 || t.size == 8) t.kind = 'f', t.name = "float" + bits;
            break;
        case 'i':
        case 'u':
            if (t.size == 1 || t.size == 2 || t.size == 4 || t.size == 8) t.kind = kind, t.name = (kind == 'i' ? "int" : "uint") + bits;
            break;
        case 'b':
            if (t.size == 1) t.kind = 'b', t.name = "bool";
            break;
        case 'c':
            if (t.size == 8 || t.size == 16) t.kind = 'c', t.name = "complex" + bits;
            break;
        case 'S': t.kind = 'S', t.name = "text of " + std::to_string(t.size) + " bytes"; break;
        case 'U':
            t.kind = 'U', t.name = "text of " + std::to_string(t.size) + " characters";
            t.size *= 4;  // (UCS-4: a character's four bytes)
            break;
        case 'M':
        case 'm':
            if (t.size == 8 && *end == '[') {
                t.unit = end + 1;
                if (!t.unit.empty() && t.unit.back() == ']') t.unit.pop_back();
                t.kind = kind, t.name = (kind == 'M' ? "datetime64[" : "timedelta64[") + t.unit + "]";
            }
            break;
        default: break;
    }
    if (!t.kind) t.name = d;
    return t;
}

std::string array_number_text(double v) { return shortest(v); }

std::string array_value_text(const ArrayType& t, const char* p) {
    switch (t.kind) {
        case 'f':
            if (t.size == 2) return shortest(half_value(read_as<u16>(p, t.swap)));
            if (t.size == 4) return shortest(read_as<float>(p, t.swap));
            return shortest(read_as<double>(p, t.swap));
        case 'i': return std::to_string(whole(t, p));
        case 'u': return std::to_string(whole_u(t, p));
        case 'b': return *p ? "True" : "False";
        case 'c': {
            auto pair = [](auto re, auto im) { return shortest(re) + (std::signbit(im) ? "-" : "+") + shortest(std::fabs(im)) + "j"; };
            if (t.size == 8) return pair(read_as<float>(p, t.swap), read_as<float>(p + 4, t.swap));
            return pair(read_as<double>(p, t.swap), read_as<double>(p + 8, t.swap));
        }
        case 'M': return date_text(whole(t, p), t.unit);
        case 'm': {
            const i64 v = whole(t, p);
            return v == std::numeric_limits<i64>::min() ? std::string("NaT") : std::to_string(v) + " " + t.unit;
        }
        case 'S': return std::string(p, ::strnlen(p, t.size));
        case 'U': {
            std::string s;
            for (u32 i = 0; i < t.size / 4; ++i) {
                const u32 cp = read_as<u32>(p + 4 * i, t.swap);
                if (!cp) break;
                utf8_add(s, cp);
            }
            return s;
        }
        default: return {};
    }
}

bool array_value_number(const ArrayType& t, const char* p, double* out) {
    switch (t.kind) {
        case 'f': *out = t.size == 2 ? half_value(read_as<u16>(p, t.swap)) : t.size == 4 ? static_cast<double>(read_as<float>(p, t.swap)) : read_as<double>(p, t.swap); return true;
        case 'i': *out = static_cast<double>(whole(t, p)); return true;
        case 'u': *out = static_cast<double>(whole_u(t, p)); return true;
        case 'b': *out = *p ? 1 : 0; return true;
        default: return false;
    }
}

// ---------------------------------------------------------------- the model

std::string ArrayStorage::filters_text() const {
    std::string s;
    for (const ArrayFilter& f : filters) s += (s.empty() ? "" : ", ") + f.text();
    return s.empty() ? "none" : s;
}

const std::string* ArrayNode::attr(std::string_view n) const {
    for (const auto& [k, v] : attrs)
        if (k == n) return &v;
    return nullptr;
}

u64 array_product(const std::vector<u64>& shape, u64 size) {
    u64 n = size;
    if (std::ranges::find(shape, 0ull) != shape.end()) return 0;
    for (const u64 d : shape)
        if (__builtin_mul_overflow(n, d, &n)) return ~0ull;
    return n;
}

u64 ArrayNode::cells() const { return array_product(shape); }
u64 ArrayBox::cells() const { return array_product(count); }

std::string ArrayNode::shape_text() const {
    std::string s = "(";
    for (size_t i = 0; i < shape.size(); ++i) s += (i ? ", " : "") + std::to_string(shape[i]);
    return s + (shape.size() == 1 ? ",)" : ")");
}

std::string ArrayNode::dims_text() const {
    if (std::ranges::all_of(dims, [](const std::string& d) { return d.empty(); })) return {};
    std::string s;
    for (size_t i = 0; i < dims.size(); ++i) s += (i ? ", " : "") + (dims[i].empty() ? std::string("-") : dims[i]) + (i < grows.size() && grows[i] ? " (grows)" : "");
    return s;
}

std::string ArrayNode::axis(size_t k) const { return k < dims.size() && !dims[k].empty() ? dims[k] : "axis " + std::to_string(k); }

std::string ArrayNode::name() const { return path == "/" ? path : path.substr(path.find_last_of('/') + 1); }

std::string ArrayCells::cell(u64 i, u32 field) const {
    if (type.kind == 'T' || !text.empty()) {
        const u64 at = i * std::max<u64>(1, type.fields.size()) + field;
        return at < text.size() ? text[at] : std::string();
    }
    if (!type.size || (i + 1) * type.size > bytes.size()) return {};
    const char* p = bytes.data() + i * type.size;
    if (type.kind != 'V') return array_value_text(type, p);
    if (field >= type.fields.size()) return {};
    return array_value_text(type.fields[field].type, p + type.fields[field].at);
}

bool ArrayCells::number(u64 i, double* out) const {
    return text.empty() && type.size && (i + 1) * type.size <= bytes.size() && array_value_number(type, bytes.data() + i * type.size, out);
}

void ArrayStore::nodes_done() {
    std::set<std::string> there;
    for (const ArrayNode& n : nodes_) there.insert(n.path);
    auto group = [&](const std::string& path) {
        if (!there.insert(path).second) return;
        ArrayNode g;
        g.kind = ArrayNode::kGroup;
        g.path = path;
        nodes_.push_back(std::move(g));
    };
    group("/");
    for (size_t i = 0, n = nodes_.size(); i < n; ++i) {
        const std::string path = nodes_[i].path;
        for (size_t at = path.find('/', 1); at != std::string::npos; at = path.find('/', at + 1)) group(path.substr(0, at));
    }
    // (Parents first, then by name, a part at a time: "/a/b" before "/a-b".)
    std::ranges::stable_sort(nodes_, [](const ArrayNode& a, const ArrayNode& b) {
        return std::ranges::lexicographical_compare(a.path == "/" ? std::string_view() : std::string_view(a.path), b.path == "/" ? std::string_view() : std::string_view(b.path),
                                                    [](char x, char y) { return (x == '/' ? 0 : static_cast<u8>(x)) < (y == '/' ? 0 : static_cast<u8>(y)); });
    });
    for (ArrayNode& n : nodes_) {
        if (n.kind != ArrayNode::kArray || !n.type.number()) continue;
        auto number = [&](std::string_view name, double* out) {
            const std::string* s = n.attr(name);
            if (!s || s->empty()) return false;
            char* end = nullptr;
            const double v = std::strtod(s->c_str(), &end);
            if (*end) return false;
            *out = v;
            return true;
        };
        double v = 0;
        if (number("scale_factor", &v)) n.scale = v, n.packed = true;
        if (number("add_offset", &v)) n.offset = v, n.packed = true;
        // (Zarr keeps _FillValue as the array's own fill value: it stands
        // for none only where the array is packed, as xarray writes one.)
        if (number("_FillValue", &v) || number("missing_value", &v)) n.missing = v;
        else if (n.packed && !n.fill.empty() && n.fill != "0") {
            char* end = nullptr;
            v = std::strtod(n.fill.c_str(), &end);
            if (!*end) n.missing = v;
        }
        if (n.missing && n.type.kind == 'f' && n.type.size == 4) n.missing = static_cast<float>(*n.missing);
    }
}

// ---------------------------------------------------------------- boxes

std::vector<i64> array_steps(const std::vector<u64>& shape, size_t size) {
    std::vector<i64> s(shape.size());
    i64 by = static_cast<i64>(size);
    for (size_t k = shape.size(); k-- > 0;) s[k] = by, by *= static_cast<i64>(shape[k]);
    return s;
}

void array_copy(const char* from, const std::vector<i64>& fs, char* to, const std::vector<i64>& ts, const std::vector<u64>& count, size_t size) {
    // (The axes at the end that both keep one after another go as one piece.)
    size_t nd = count.size(), run = size;
    while (nd && fs[nd - 1] == static_cast<i64>(run) && ts[nd - 1] == static_cast<i64>(run)) run *= count[--nd];
    if (!run || std::ranges::find(count, 0ull) != count.end()) return;
    if (!nd) return void(std::memcpy(to, from, run));
    std::vector<u64> i(nd, 0);
    const size_t last = nd - 1;
    for (;;) {
        for (u64 k = 0; k < count[last]; ++k) std::memcpy(to + static_cast<i64>(k) * ts[last], from + static_cast<i64>(k) * fs[last], run);
        size_t d = last;
        while (d > 0) {
            --d;
            from += fs[d], to += ts[d];
            if (++i[d] < count[d]) break;
            from -= fs[d] * static_cast<i64>(count[d]), to -= ts[d] * static_cast<i64>(count[d]);
            i[d] = 0;
            if (d == 0) return;
        }
        if (last == 0) return;
    }
}

bool array_file_size(const std::string& path, u64* size) {
    if (is_remote(path)) {
        std::string there;
        const std::shared_ptr<Remote> r = remote_for(path, &there, 30000);
        RemoteStat st;
        if (!r || !r->stat(there, &st) || st.kind != 1) return false;
        *size = st.size;
        return true;
    }
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return false;
    *size = static_cast<u64>(st.st_size);
    return true;
}

// ---------------------------------------------------------------- the formats

const std::vector<ArrayFormat>& array_formats() {
    static const std::vector<ArrayFormat> kFormats = {
        {"netCDF", [](std::string_view h, bool folder) { return !folder && h.size() >= 4 && h.starts_with("CDF") && (h[3] == 1 || h[3] == 2 || h[3] == 5); }, netcdf_open, {}},
        {"HDF5",
         [](std::string_view h, bool folder) {  // (its first bytes, or after a block of the user's own of 512 bytes, 1024, 2048)
             constexpr std::string_view kSign("\x89HDF\r\n\x1a\n", 8);
             if (folder) return false;
             for (size_t at = 0; at < h.size(); at = at ? at * 2 : 512)
                 if (h.substr(at).starts_with(kSign)) return true;
             return false;
         },
         hdf_open, {}},
        {"Zarr", [](std::string_view h, bool folder) { return folder || h.starts_with("PK\x03\x04"); }, zarr_open, {"zarr.json", ".zgroup", ".zarray"}},
    };
    return kFormats;
}

const ArrayFormat* array_format_of(std::string_view head, bool folder) {
    for (const ArrayFormat& f : array_formats())
        if (f.is(head, folder)) return &f;
    return nullptr;
}

std::shared_ptr<ArrayStore> array_store_open(const ArrayAsk& ask, std::stop_token stop, std::string* why) {
    std::string head;
    const bool folder = fs_kind(ask.path) == 2;
    if (!folder && !fs_read_range(ask.path, 0, kArrayHead, kArrayHead, &head, why, stop)) return nullptr;
    if (const ArrayFormat* f = array_format_of(head, folder)) {
        std::shared_ptr<ArrayStore> s = f->open(ask, stop, why);
        if (s) why->clear();
        return s;
    }
    std::string names;
    for (const ArrayFormat& f : array_formats()) names += (names.empty() ? "" : &f == &array_formats().back() ? " or " : ", ") + std::string(f.name);
    return *why = "not a file of arrays: its first bytes are not those of " + names, nullptr;
}

}  // namespace blit

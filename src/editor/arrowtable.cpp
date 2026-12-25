#include "arrowtable.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>

#include "arrayvalue.hpp"
#include "mapguard.hpp"

namespace blit {
namespace {

constexpr int kDeepest = 16;  // types inside types, read and written out
constexpr int kPartsMost = 100'000;  // columns, and those inside them

// The number at `at`, or 0 past the end.
template <class T>
T load(std::string_view s, u64 at) {
    T v{};
    if (at <= s.size() && s.size() - at >= sizeof v) std::memcpy(&v, s.data() + at, sizeof v);
    return v;
}

// The i-th of an array of them.
template <class T>
T nth(std::string_view s, u64 i) {
    return i < s.size() / sizeof(T) ? load<T>(s, i * sizeof(T)) : T{};
}

std::string_view part(std::string_view s, u64 at, u64 n) {
    return at <= s.size() ? s.substr(at, n) : std::string_view();
}

// ---------------------------------------------------------------- FlatBuffers

// A table in a FlatBuffers buffer (flatbuffers.dev, "Internals"): its fields
// are found through a table of offsets, and one left out has its default.
struct Flat {
    std::string_view buf;
    u64 at = 0;
    bool there = false;

    static Flat root(std::string_view b) { return at_offset(b, 0); }
    static Flat at_offset(std::string_view b, u64 at) {
        const u32 to = load<u32>(b, at);
        return {b, at + to, to != 0 && at + to + 4 <= b.size()};
    }
    u64 field(int id) const {  // (0: not there)
        if (!there) return 0;
        const i64 v = static_cast<i64>(at) - load<i32>(buf, at);
        if (v < 0 || static_cast<u64>(v) + 4 > buf.size()) return 0;
        const u16 size = load<u16>(buf, static_cast<u64>(v));
        const u64 slot = 4 + 2 * static_cast<u64>(id);
        if (slot + 2 > size) return 0;
        const u16 off = load<u16>(buf, static_cast<u64>(v) + slot);
        return off ? at + off : 0;
    }
    template <class T>
    T number(int id, T otherwise = {}) const {
        const u64 f = field(id);
        return f ? load<T>(buf, f) : otherwise;
    }
    Flat table(int id) const {
        const u64 f = field(id);
        return f ? at_offset(buf, f) : Flat{};
    }
    // A list's first item and how many there are, each `size` bytes.
    u64 list(int id, u64 size, u64* n) const {
        *n = 0;
        const u64 f = field(id);
        if (!f) return 0;
        const u64 to = f + load<u32>(buf, f);
        if (to + 4 > buf.size()) return 0;
        *n = std::min<u64>(load<u32>(buf, to), (buf.size() - to - 4) / size);
        return to + 4;
    }
    std::string text(int id) const {
        u64 n = 0;
        const u64 a = list(id, 1, &n);
        return std::string(part(buf, a, n));
    }
};

enum Type : u8 {  // (Schema.fbs's union Type)
    kNone, kNull, kInt, kFloating, kBinary, kUtf8, kBool, kDecimal, kDate, kTime, kTimestamp, kInterval, kList, kStruct, kUnion, kFixedBinary,
    kFixedList, kMap, kDuration, kLargeBinary, kLargeUtf8, kLargeList, kRunEnd, kBinaryView, kUtf8View, kListView, kLargeListView, kTypes,
};

const char* unit_name(int16_t unit) {
    static constexpr std::array<const char*, 4> names = {"s", "ms", "us", "ns"};
    return unit >= 0 && unit < 4 ? names[static_cast<size_t>(unit)] : "s";
}

}  // namespace

struct ArrowTable::Field {
    std::string name;
    Type type = kNone;
    u32 bits = 0;       // an integer's, a float's, a decimal's, a time's; a fixed list's items, fixed bytes'
    bool sign = false;
    i32 scale = 0;      // a decimal's
    int16_t unit = 0;       // a time's, a date's, an interval's; a union's (1: dense)
    std::string zone;   // a timestamp's ("" for a clock with none)
    std::vector<i32> ids;  // a union's: the number of each of its types
    bool coded = false;  // its values are places in a dictionary
    i64 dictionary = 0;
    u32 index_bits = 32;
    bool index_sign = true;
    std::vector<Field> inside;

    std::string type_name() const;
};

struct ArrowTable::Array {
    const Field* of = nullptr;
    u64 length = 0;
    std::string_view valid;  // (a bit a value; empty: all are there)
    std::array<std::string_view, 3> data;
    std::vector<std::string_view> more;  // (a view's further buffers)
    std::vector<Array> inside;
};

namespace {

using Field = ArrowTable::Field;
using Array = ArrowTable::Array;

// (*left: how many more columns, and parts of them, are read: a hostile file can name one part many times.)
bool read_field(const Flat& f, int depth, int* left, Field* out, std::string* why) {
    if (!f.there || depth > kDeepest || --*left < 0) return *why = "a column's type cannot be read", false;
    out->name = f.text(0);
    const u8 type = f.number<u8>(2);
    const Flat t = f.table(3);
    if (type == kNone || type >= kTypes) return *why = "a column's type is one blit does not know (" + std::to_string(type) + ")", false;
    out->type = static_cast<Type>(type);
    switch (out->type) {
        case kInt: out->bits = static_cast<u32>(t.number<i32>(0)), out->sign = t.number<u8>(1) != 0; break;
        case kFloating: out->bits = 16u << std::clamp<int>(t.number<int16_t>(0), 0, 2); break;
        case kDecimal: out->bits = static_cast<u32>(t.number<i32>(2, 128)), out->scale = t.number<i32>(1); break;
        case kDate: out->unit = t.number<int16_t>(0, 1), out->bits = out->unit ? 64 : 32; break;
        case kTime: out->unit = t.number<int16_t>(0, 1), out->bits = static_cast<u32>(t.number<i32>(1, 32)); break;
        case kTimestamp: out->unit = t.number<int16_t>(0), out->zone = t.text(1); break;
        case kDuration: out->unit = t.number<int16_t>(0, 1); break;
        case kInterval: out->unit = t.number<int16_t>(0); break;
        case kFixedBinary:
        case kFixedList: out->bits = static_cast<u32>(std::max(0, t.number<i32>(0))); break;
        case kUnion: {
            out->unit = t.number<int16_t>(0);
            u64 n = 0;
            const u64 a = t.list(1, 4, &n);
            for (u64 i = 0; i < std::min<u64>(n, 128); ++i) out->ids.push_back(load<i32>(t.buf, a + 4 * i));
            break;
        }
        default: break;
    }
    auto whole = [&](u32 bits) { return bits == 8 || bits == 16 || bits == 32 || bits == 64 || (*why = "a whole number of " + std::to_string(bits) + " bits", false); };
    if (out->type == kInt && !whole(out->bits)) return false;
    if (const Flat d = f.table(4); d.there) {
        out->coded = true;
        out->dictionary = d.number<i64>(0);
        if (const Flat i = d.table(1); i.there) out->index_bits = static_cast<u32>(i.number<i32>(0)), out->index_sign = i.number<u8>(1) != 0;
        if (!whole(out->index_bits)) return false;
    }
    u64 n = 0;
    const u64 a = f.list(5, 4, &n);
    if (n > 4096) return *why = "a column of too many parts", false;
    out->inside.resize(n);
    for (u64 i = 0; i < n; ++i)
        if (!read_field(Flat::at_offset(f.buf, a + 4 * i), depth + 1, left, &out->inside[i], why)) return false;
    const size_t need = out->type == kList || out->type == kLargeList || out->type == kFixedList || out->type == kMap || out->type == kListView || out->type == kLargeListView ? 1
                        : out->type == kRunEnd                                                                                                                                ? 2
                                                                                                                                                                              : 0;
    if (n < need || (out->type == kRunEnd && out->inside[0].type != kInt)) return *why = "a column's type says too little", false;
    return true;
}

// A batch's arrays, taken in order from its lists of nodes and buffers.
struct Reader {
    Flat batch;
    std::string_view body;
    u64 nodes = 0, node_count = 0, buffers = 0, buffer_count = 0, views = 0, view_count = 0;
    u64 node = 0, buffer = 0, view = 0;

    Reader(const Flat& b, std::string_view of) : batch(b), body(of) {
        nodes = b.list(1, 16, &node_count);
        buffers = b.list(2, 16, &buffer_count);
        views = b.list(4, 8, &view_count);
    }
    std::string_view next() {
        if (buffer >= buffer_count) return {};
        const u64 at = buffers + 16 * buffer++;
        const i64 off = load<i64>(batch.buf, at), n = load<i64>(batch.buf, at + 8);
        return off < 0 || n < 0 ? std::string_view() : part(body, static_cast<u64>(off), static_cast<u64>(n));
    }
    Array take(const Field& f, bool as_codes) {
        Array a;
        a.of = &f;
        u64 nulls = 0;
        if (node < node_count) {
            a.length = static_cast<u64>(std::max<i64>(0, load<i64>(batch.buf, nodes + 16 * node)));
            nulls = static_cast<u64>(load<i64>(batch.buf, nodes + 16 * node + 8));
        }
        ++node;
        if (as_codes && f.coded) {
            a.valid = next(), a.data[0] = next();
            if (!nulls) a.valid = {};
            return a;
        }
        if (f.type != kNull && f.type != kUnion && f.type != kRunEnd) a.valid = next();
        if (!nulls) a.valid = {};
        switch (f.type) {
            case kInt: case kFloating: case kBool: case kDecimal: case kDate: case kTime: case kTimestamp: case kDuration: case kInterval: case kFixedBinary:
            case kList: case kLargeList: case kMap: a.data[0] = next(); break;
            case kBinary: case kUtf8: case kLargeBinary: case kLargeUtf8: case kListView: case kLargeListView: a.data[0] = next(), a.data[1] = next(); break;
            case kBinaryView: case kUtf8View: {
                a.data[0] = next();
                const i64 n = view < view_count ? load<i64>(batch.buf, views + 8 * view) : 0;
                ++view;
                for (i64 i = 0; i < n && buffer < buffer_count; ++i) a.more.push_back(next());
                break;
            }
            case kUnion:
                a.data[0] = next();
                if (f.unit) a.data[1] = next();
                break;
            default: break;
        }
        for (const Field& c : f.inside) a.inside.push_back(take(c, true));
        return a;
    }
};

// ---------------------------------------------------------------- a value as text

// A decimal (two's complement, 32 to 256 bits, little end first) with its point.
std::string decimal_text(std::string_view bytes, i32 scale) {
    std::array<u32, 8> w{};
    const size_t words = std::min<size_t>(bytes.size() / 4, 8);
    for (size_t i = 0; i < words; ++i) w[i] = load<u32>(bytes, 4 * i);
    const bool minus = words && w[words - 1] >> 31;
    if (minus) {
        u64 carry = 1;
        for (size_t i = 0; i < words; ++i) {
            carry += static_cast<u32>(~w[i]);
            w[i] = static_cast<u32>(carry), carry >>= 32;
        }
    }
    std::string digits;  // (the last first)
    while (std::ranges::any_of(w, [](u32 v) { return v != 0; })) {
        u64 rest = 0;
        for (size_t i = w.size(); i-- > 0;) {
            rest = rest << 32 | w[i];
            w[i] = static_cast<u32>(rest / 10), rest %= 10;
        }
        digits += static_cast<char>('0' + rest);
    }
    const size_t after = scale > 0 && scale < 100 ? static_cast<size_t>(scale) : 0;
    while (digits.size() <= after) digits += '0';
    std::ranges::reverse(digits);
    if (after) digits.insert(digits.size() - after, ".");
    if (scale < 0 && scale > -100 && digits != "0") digits.append(static_cast<size_t>(-scale), '0');
    return minus ? "-" + digits : digits;
}

std::string bytes_text(std::string_view b) {  // (as DuckDB writes a blob: what prints, and \x00)
    std::string out;
    for (const char c : b) {
        if (c >= 0x20 && c < 0x7f && c != '\\') out += c;
        else {
            std::array<char, 8> h{};
            std::snprintf(h.data(), h.size(), "\\x%02X", static_cast<unsigned char>(c));
            out += h.data();
        }
    }
    return out;
}

std::string through(char kind, u32 bits, std::string_view data, u64 i, std::string unit = {}) {
    ArrayType t;
    t.kind = kind, t.size = bits / 8, t.unit = std::move(unit);
    const std::string_view at = i < data.size() / std::max(t.size, 1u) ? part(data, i * t.size, t.size) : std::string_view();
    return at.size() == t.size && t.size ? array_value_text(t, at.data()) : std::string();
}

std::string clock_text(i64 v, int16_t unit) {  // (a time of day)
    const std::string s = through('M', 64, std::string_view(reinterpret_cast<const char*>(&v), 8), 0, unit_name(unit));
    const size_t t = s.find('T');
    return t == std::string::npos ? s : s.substr(t + 1);
}

struct Writer {
    const std::map<i64, std::vector<Array>>& dictionaries;
    mutable int left = 2000;  // (values written into one cell)

    static bool null_at(const Array& a, u64 i) {
        if (i >= a.length || a.of->type == kNull) return true;
        return !a.valid.empty() && !(static_cast<u8>(nth<char>(a.valid, i / 8)) >> (i % 8) & 1);
    }

    // Value i of `a`, null as nothing (inside a list, as "null").
    std::string text(const Array& a, u64 i, bool codes, int depth, bool inner) const {
        const Field& f = *a.of;
        if (null_at(a, i)) return inner ? "null" : "";
        if (depth > kDeepest || --left < 0) return "…";
        if (codes && f.coded) {
            const std::string at = through(f.index_sign ? 'i' : 'u', f.index_bits, a.data[0], i);
            const auto d = dictionaries.find(f.dictionary);
            if (at.empty() || at[0] == '-' || d == dictionaries.end()) return {};
            u64 k = std::strtoull(at.c_str(), nullptr, 10);
            for (const Array& piece : d->second) {
                if (k < piece.length) return text(piece, k, false, depth + 1, inner);
                k -= piece.length;
            }
            return {};
        }
        switch (f.type) {
            case kInt: return through(f.sign ? 'i' : 'u', f.bits, a.data[0], i);
            case kFloating: return through('f', f.bits, a.data[0], i);
            case kBool: return static_cast<u8>(nth<char>(a.data[0], i / 8)) >> (i % 8) & 1 ? "true" : "false";
            case kDecimal: return i < a.data[0].size() / std::max(1u, f.bits / 8) ? decimal_text(part(a.data[0], i * (f.bits / 8), f.bits / 8), f.scale) : std::string();
            case kDate:
                if (!f.unit) return through('M', 32, a.data[0], i, "D");
                return through('M', 64, a.data[0], i, "ms").substr(0, 10);
            case kTime: return clock_text(f.bits == 32 ? nth<i32>(a.data[0], i) : nth<i64>(a.data[0], i), f.unit);
            case kTimestamp: {
                std::string s = through('M', 64, a.data[0], i, unit_name(f.unit));
                if (const size_t t = s.find('T'); t != std::string::npos) s[t] = ' ';
                return f.zone.empty() || s.empty() ? s : s + "+00:00";  // (kept in UTC, whatever its zone)
            }
            case kDuration: return through('m', 64, a.data[0], i, unit_name(f.unit));
            case kInterval: return interval(a.data[0], i, f.unit);
            case kUtf8: return std::string(piece<i32>(a, i));
            case kLargeUtf8: return std::string(piece<i64>(a, i));
            case kBinary: return bytes_text(piece<i32>(a, i));
            case kLargeBinary: return bytes_text(piece<i64>(a, i));
            case kUtf8View: return std::string(view(a, i));
            case kBinaryView: return bytes_text(view(a, i));
            case kFixedBinary: return i < a.data[0].size() / std::max(1u, f.bits) ? bytes_text(part(a.data[0], i * f.bits, f.bits)) : std::string();
            case kList: case kMap: return items(a, nth<i32>(a.data[0], i), nth<i32>(a.data[0], i + 1), depth);
            case kLargeList: return items(a, nth<i64>(a.data[0], i), nth<i64>(a.data[0], i + 1), depth);
            case kListView: return items(a, nth<i32>(a.data[0], i), i64{nth<i32>(a.data[0], i)} + nth<i32>(a.data[1], i), depth);
            case kLargeListView: return items(a, nth<i64>(a.data[0], i), add(nth<i64>(a.data[0], i), nth<i64>(a.data[1], i)), depth);
            case kFixedList: return i < std::numeric_limits<u32>::max() ? items(a, static_cast<i64>(i * f.bits), static_cast<i64>((i + 1) * f.bits), depth) : std::string();
            case kStruct: return fields(a, i, depth);
            case kUnion: {
                const int8_t id = nth<int8_t>(a.data[0], i);
                const auto k = f.ids.empty() ? static_cast<size_t>(std::max<int>(id, 0)) : static_cast<size_t>(std::ranges::find(f.ids, i32{id}) - f.ids.begin());
                if (k >= a.inside.size()) return {};
                return text(a.inside[k], f.unit ? static_cast<u64>(std::max(0, nth<i32>(a.data[1], i))) : i, true, depth + 1, inner);
            }
            case kRunEnd: {  // (runs: where each ends, then its value)
                const Array &ends = a.inside[0], &values = a.inside[1];
                u64 lo = 0, hi = ends.length;
                while (lo < hi) {
                    const u64 mid = lo + (hi - lo) / 2;
                    const std::string e = through('i', ends.of->bits, ends.data[0], mid);
                    if (std::strtoll(e.c_str(), nullptr, 10) <= static_cast<i64>(i)) lo = mid + 1;
                    else hi = mid;
                }
                return text(values, lo, true, depth + 1, inner);
            }
            default: return {};
        }
    }

    static i64 add(i64 a, i64 b) { return a < 0 || b < 0 || a > std::numeric_limits<i64>::max() - b ? a : a + b; }

    template <class T>
    static std::string_view piece(const Array& a, u64 i) {
        const i64 from = nth<T>(a.data[0], i), to = nth<T>(a.data[0], i + 1);
        return from < 0 || to < from ? std::string_view() : part(a.data[1], static_cast<u64>(from), static_cast<u64>(to - from));
    }

    static std::string_view view(const Array& a, u64 i) {
        if (i >= a.data[0].size() / 16) return {};
        const i32 n = load<i32>(a.data[0], 16 * i);
        if (n < 0) return {};
        if (n <= 12) return part(a.data[0], 16 * i + 4, static_cast<u64>(n));
        const i32 which = load<i32>(a.data[0], 16 * i + 8), at = load<i32>(a.data[0], 16 * i + 12);
        if (which < 0 || at < 0 || static_cast<size_t>(which) >= a.more.size()) return {};
        return part(a.more[static_cast<size_t>(which)], static_cast<u64>(at), static_cast<u64>(n));
    }

    static std::string interval(std::string_view data, u64 i, int16_t unit) {
        i64 months = 0, days = 0, ns = 0;
        if (unit == 0) months = nth<i32>(data, i);
        else if (unit == 1) days = nth<i32>(data, 2 * i), ns = i64{nth<i32>(data, 2 * i + 1)} * 1'000'000;
        else if (i < data.size() / 16) months = load<i32>(data, 16 * i), days = load<i32>(data, 16 * i + 4), ns = load<i64>(data, 16 * i + 8);
        std::string s;
        auto say = [&](i64 n, const char* what) {
            if (n) s += (s.empty() ? "" : " ") + std::to_string(n) + " " + what + (n == 1 ? "" : "s");
        };
        say(months / 12, "year"), say(months % 12, "month"), say(days, "day");
        if (ns < 0 || ns >= 86'400'000'000'000) say(ns / 1'000'000'000, "second");
        else if (ns || s.empty()) s += (s.empty() ? "" : " ") + clock_text(ns, 3);
        return s;
    }

    static constexpr i64 kItems = 100;  // (of a list, written out)

    std::string items(const Array& a, i64 from, i64 to, int depth) const {
        if (from < 0 || to < from || a.inside.empty()) return "[]";
        const Array& of = a.inside[0];
        const bool map = a.of->type == kMap;
        std::string s = map ? "{" : "[";
        for (i64 k = from; k < to && static_cast<u64>(k) < of.length; ++k) {
            if (k > from) s += ", ";
            if (k - from == kItems) {
                s += "… " + std::to_string(to - k) + " more";
                break;
            }
            if (map && of.inside.size() >= 2) s += text(of.inside[0], static_cast<u64>(k), true, depth + 1, true) + ": " + text(of.inside[1], static_cast<u64>(k), true, depth + 1, true);
            else s += text(of, static_cast<u64>(k), true, depth + 1, true);
        }
        return s + (map ? "}" : "]");
    }

    std::string fields(const Array& a, u64 i, int depth) const {
        std::string s = "{";
        for (const Array& c : a.inside) s += (s.size() > 1 ? ", " : "") + c.of->name + ": " + text(c, i, true, depth + 1, true);
        return s + "}";
    }
};

ColType shown_as(const Field& f) {
    return f.type == kInt || (f.type == kDecimal && f.scale <= 0) ? ColType::kInt : f.type == kFloating || f.type == kDecimal ? ColType::kFloat : ColType::kText;
}

// A message: its length, a FlatBuffers table and, after it, a batch's values.
struct Message {
    Flat head;
    u8 type = 0;  // 1 a schema, 2 a dictionary, 3 a batch
    std::string_view body;
};

Message message_at(std::string_view file, u64 at, u64 body_length) {
    Message m;
    u64 to = at + 4;
    u32 n = load<u32>(file, at);
    if (n == 0xFFFFFFFF) n = load<u32>(file, at + 4), to += 4;
    const Flat root = Flat::root(part(file, to, n));
    m.type = root.number<u8>(1);
    m.head = root.table(2);
    m.body = part(file, to + n, body_length);
    return m;
}

constexpr std::string_view kMagic = "ARROW1";

}  // namespace

std::string ArrowTable::Field::type_name() const {
    auto in = [&](size_t i) { return i < inside.size() ? inside[i].type_name() : std::string("?"); };
    switch (type) {
        case kNull: return "null";
        case kInt: return (sign ? "int" : "uint") + std::to_string(bits);
        case kFloating: return bits == 16 ? "halffloat" : bits == 32 ? "float" : "double";
        case kBinary: case kLargeBinary: case kBinaryView: return "binary";
        case kUtf8: case kLargeUtf8: case kUtf8View: return "string";
        case kBool: return "bool";
        case kDecimal: return "decimal(" + std::to_string(scale) + ")";
        case kDate: return "date";
        case kTime: return "time[" + std::string(unit_name(unit)) + "]";
        case kTimestamp: return "timestamp[" + std::string(unit_name(unit)) + (zone.empty() ? "" : ", " + zone) + "]";
        case kInterval: return "interval";
        case kDuration: return "duration[" + std::string(unit_name(unit)) + "]";
        case kFixedBinary: return "binary[" + std::to_string(bits) + "]";
        case kList: case kLargeList: case kListView: case kLargeListView: case kFixedList: return "list<" + in(0) + ">";
        case kStruct: return "struct";
        case kMap: return "map";
        case kUnion: return "union";
        case kRunEnd: return in(1);
        default: return "?";
    }
}

ArrowTable::ArrowTable() = default;

bool ArrowTable::read(std::string* why) {
    if (file_.starts_with("FEA1")) return *why = "a Feather file of version 1", false;
    if (!file_.starts_with(kMagic) || file_.size() < 24 || !file_.ends_with(kMagic)) return *why = "not an Arrow file", false;
    const u64 end = file_.size() - kMagic.size() - 4;
    const u32 n = load<u32>(file_, end);
    if (n > end - 8) return *why = "an Arrow file cut short", false;
    const Flat footer = Flat::root(part(file_, end - n, n));
    const Flat schema = footer.table(1);
    if (!schema.there) return *why = "an Arrow file cut short", false;
    if (schema.number<int16_t>(0)) return *why = "an Arrow file written on a machine of the other byte order", false;

    u64 count = 0;
    const u64 fields = schema.list(1, 4, &count);
    std::map<i64, const Field*> coded;
    const std::function<void(const Field&)> find_coded = [&](const Field& f) {
        if (f.coded) coded.emplace(f.dictionary, &f);
        for (const Field& c : f.inside) find_coded(c);
    };
    int left = kPartsMost;
    for (u64 i = 0; i < count; ++i) {
        auto f = std::make_shared<Field>();
        if (!read_field(Flat::at_offset(schema.buf, fields + 4 * i), 0, &left, f.get(), why)) return false;
        find_coded(*f);
        TableColumn c;
        c.name = f->name;
        c.type = f->coded ? ColType::kText : shown_as(f->type == kRunEnd ? f->inside[1] : *f);
        cols_.push_back(std::move(c));
        types_.push_back(f->type_name());
        fields_.push_back(std::move(f));
    }

    // Each block: where a message starts, how long it is and its values are.
    auto blocks = [&](int id, const std::function<bool(const Message&)>& each) {
        u64 blocks_n = 0;
        const u64 at = footer.list(id, 24, &blocks_n);
        for (u64 i = 0; i < blocks_n; ++i) {
            const i64 from = load<i64>(footer.buf, at + 24 * i), body = load<i64>(footer.buf, at + 24 * i + 16);
            if (from < 0 || body < 0) return *why = "an Arrow file cut short", false;
            if (!each(message_at(file_, static_cast<u64>(from), static_cast<u64>(body)))) return false;
        }
        return true;
    };
    auto compressed = [&](const Flat& batch) {
        const Flat c = batch.table(3);
        if (c.there) *why = std::string("an Arrow file compressed with ") + (c.number<u8>(0) ? "zstd" : "lz4");
        return c.there;
    };
    const bool dictionaries = blocks(2, [&](const Message& m) {
        if (m.type != 2) return *why = "an Arrow file cut short", false;
        const i64 id = m.head.number<i64>(0);
        const Flat batch = m.head.table(1);
        if (compressed(batch)) return false;
        const auto f = coded.find(id);
        if (f == coded.end()) return true;
        std::vector<Array>& pieces = dictionaries_[id];
        if (!m.head.number<u8>(2)) pieces.clear();
        pieces.push_back(Reader(batch, m.body).take(*f->second, false));
        return true;
    });
    if (!dictionaries) return false;
    if (!blocks(3, [&](const Message& m) {
            if (m.type != 3) return *why = "an Arrow file cut short", false;
            if (compressed(m.head)) return false;
            Batch b;
            b.first = rows_;
            b.rows = static_cast<u64>(std::max<i64>(0, m.head.number<i64>(0)));
            if (b.rows > std::numeric_limits<u32>::max() - rows_) return *why = "an Arrow file of more than four thousand million rows", false;
            Reader r(m.head, m.body);
            for (const auto& f : fields_) b.columns.push_back(r.take(*f, true));
            rows_ += b.rows;
            if (b.rows) batches_.push_back(std::move(b));
            return true;
        }))
        return false;
    std::vector<std::string> cells;
    for (TableColumn& c : cols_) c.width = std::clamp<u32>(static_cast<u32>(c.name.size()), 3, 32);
    for (u64 r = 0; r < std::min<u64>(rows_, 100); ++r) {
        row(r, cells);
        for (size_t c = 0; c < cols_.size(); ++c) cols_[c].width = std::clamp<u32>(static_cast<u32>(cells[c].size()), cols_[c].width, 32);
    }
    return true;
}

std::string ArrowTable::cell(u64 r, u32 c) const {
    if (r >= rows_ || c >= cols_.size()) return {};
    const auto b = std::ranges::upper_bound(batches_, r, {}, &Batch::first) - 1;
    return Writer{dictionaries_}.text(b->columns[c], r - b->first, true, 0, false);
}

void ArrowTable::row(u64 r, std::vector<std::string>& out) const {
    out.resize(cols_.size());
    for (u32 c = 0; c < cols_.size(); ++c) out[c] = cell(r, c);
}

std::unique_ptr<ArrowTable> ArrowTable::open_file(const std::string& path, std::string* why) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    struct stat st{};
    if (fd < 0 || ::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        *why = fd < 0 ? std::strerror(errno) : "not a file";
        if (fd >= 0) ::close(fd);
        return nullptr;
    }
    std::unique_ptr<ArrowTable> t(new ArrowTable());
    const size_t n = static_cast<size_t>(st.st_size);
    void* at = n ? ::mmap(nullptr, n, PROT_READ, MAP_SHARED, fd, 0) : MAP_FAILED;
    ::close(fd);
    if (at == MAP_FAILED) return *why = n ? std::strerror(errno) : "an empty file", nullptr;
    guard_mapping(at, n);
    t->map_ = at, t->mapped_ = n;
    t->file_ = std::string_view(static_cast<const char*>(at), n);
    return t->read(why) ? std::move(t) : nullptr;
}

std::unique_ptr<ArrowTable> ArrowTable::from_bytes(std::string bytes, std::string* why) {
    std::unique_ptr<ArrowTable> t(new ArrowTable());
    t->owned_ = std::move(bytes);
    t->file_ = t->owned_;
    return t->read(why) ? std::move(t) : nullptr;
}

ArrowTable::~ArrowTable() {
    if (!map_) return;
    unguard_mapping(map_);
    ::munmap(const_cast<void*>(map_), mapped_);
}

}  // namespace blit

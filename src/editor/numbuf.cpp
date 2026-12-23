// Typed numbers shared between a script and a plot (numbuf.hpp).
#include "numbuf.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>

namespace blit {

namespace {

constexpr const char* kNames[] = {"f64", "f32", "i8", "i16", "i32", "i64", "u8", "u16", "u32", "u64"};
constexpr size_t kSizes[] = {8, 4, 1, 2, 4, 8, 1, 2, 4, 8};

// f called with a zero of the type t is.
template <class F>
auto with_type(NumType t, F&& f) {
    switch (t) {
        case NumType::kF32: return f(float{});
        case NumType::kI8: return f(std::int8_t{});
        case NumType::kI16: return f(std::int16_t{});
        case NumType::kI32: return f(std::int32_t{});
        case NumType::kI64: return f(std::int64_t{});
        case NumType::kU8: return f(std::uint8_t{});
        case NumType::kU16: return f(std::uint16_t{});
        case NumType::kU32: return f(std::uint32_t{});
        case NumType::kU64: return f(std::uint64_t{});
        case NumType::kF64: break;
    }
    return f(double{});
}

template <class T>
T load(const char* bytes, size_t i) {
    T v;
    std::memcpy(&v, bytes + i * sizeof v, sizeof v);
    return v;
}
template <class T>
void store(char* bytes, size_t i, T v) {
    std::memcpy(bytes + i * sizeof v, &v, sizeof v);
}

template <class T>
std::string digits(T v) {
    char b[64];
    const auto r = std::to_chars(b, b + sizeof b, v);
    return std::string(b, r.ptr);
}

}  // namespace

size_t num_size(NumType t) { return kSizes[static_cast<size_t>(t)]; }
const char* num_name(NumType t) { return kNames[static_cast<size_t>(t)]; }

bool num_type(std::string_view name, NumType* out) {
    for (size_t i = 0; i < std::size(kNames); ++i)
        if (name == kNames[i]) return *out = static_cast<NumType>(i), true;
    return false;
}

double num_at(const char* bytes, NumType t, size_t i) {
    return with_type(t, [&](auto z) { return static_cast<double>(load<decltype(z)>(bytes, i)); });
}

i64 num_whole_at(const char* bytes, NumType t, size_t i) {
    return with_type(t, [&](auto z) -> i64 {
        using T = decltype(z);
        if constexpr (std::is_floating_point_v<T>) return 0;
        else return static_cast<i64>(load<T>(bytes, i));
    });
}

bool num_put(char* bytes, NumType t, size_t i, double v) {
    return with_type(t, [&](auto z) {
        using T = decltype(z);
        if constexpr (std::is_floating_point_v<T>) {
            store(bytes, i, static_cast<T>(v));
            return true;
        } else {
            // (The type's range as doubles: 2^bits is one past its most, and exact.)
            const double lo = static_cast<double>(std::numeric_limits<T>::min()), past = std::ldexp(1.0, std::numeric_limits<T>::digits);
            if (!(v >= lo && v < past) || v != std::floor(v)) return false;
            store(bytes, i, static_cast<T>(v));
            return true;
        }
    });
}

bool num_put(char* bytes, NumType t, size_t i, i64 v) {
    return with_type(t, [&](auto z) {
        using T = decltype(z);
        if constexpr (!std::is_floating_point_v<T> && sizeof(T) < sizeof v)
            if (v < static_cast<i64>(std::numeric_limits<T>::min()) || v > static_cast<i64>(std::numeric_limits<T>::max())) return false;
        store(bytes, i, static_cast<T>(v));  // (a u64's bits, as Lua writes one past the largest i64)
        return true;
    });
}

std::string num_text(const char* bytes, NumType t, size_t i) {
    return with_type(t, [&](auto z) {
        using T = decltype(z);
        const T v = load<T>(bytes, i);
        if constexpr (std::is_floating_point_v<T>) return std::isnan(v) ? std::string() : digits(v);
        else if constexpr (std::is_signed_v<T>) return digits(static_cast<long long>(v));
        else return digits(static_cast<unsigned long long>(v));
    });
}

NumSpan NumSpan::part(size_t from, size_t n) const {
    NumSpan s = *this;
    from = std::min(from, n_);
    if (at_) s.at_ = at_ + from * num_size(type_);
    s.n_ = std::min(n, n_ - from);
    return s;
}

// ---------------------------------------------------------------- a buffer

std::atomic<u64> NumBuf::held_{0};

void NumBuf::Data::count() {
    const u64 now = bytes.capacity();
    held_.fetch_add(now - counted, std::memory_order_relaxed);  // (wraps round for less, as it should)
    counted = now;
}

NumBuf::Data::~Data() { held_.fetch_sub(counted, std::memory_order_relaxed); }

NumBuf::NumBuf(NumType t, size_t n) : data_(std::make_shared<Data>()), type_(t) {
    data_->bytes.resize(n * num_size(t));
    data_->count();
}

NumBuf::NumBuf(NumType t, std::string bytes) : data_(std::make_shared<Data>()), type_(t) {
    data_->bytes = std::move(bytes);
    data_->bytes.resize(data_->bytes.size() / num_size(t) * num_size(t));
    data_->count();
}

void NumBuf::own() {
    if (!read_now()) return;
    auto mine = std::make_shared<Data>();
    mine->bytes = data_->bytes;
    mine->count();
    data_ = std::move(mine);
}

char* NumBuf::write() {
    own();
    return data_->bytes.data();
}

void NumBuf::resize(size_t n) {
    own();
    data_->bytes.resize(n * num_size(type_));
    data_->count();
}

void NumBuf::reserve(size_t n) {
    own();
    data_->bytes.reserve(n * num_size(type_));
    data_->count();
}

NumSpan NumBuf::span(size_t from, size_t n) const {
    // One count for a span and all its copies: the last of them to go, on
    // whatever thread, lets the writer have the bytes again.
    struct Reading {
        std::shared_ptr<Data> of;
        explicit Reading(std::shared_ptr<Data> d) : of(std::move(d)) { of->readers.fetch_add(1, std::memory_order_relaxed); }
        Reading(const Reading&) = delete;
        Reading& operator=(const Reading&) = delete;
        ~Reading() { of->readers.fetch_sub(1, std::memory_order_release); }
    };
    NumSpan s;
    s.held_ = std::make_shared<const Reading>(data_);
    s.type_ = type_;
    s.at_ = data_->bytes.data();
    s.n_ = size();
    return s.part(from, n);
}

NumFigures num_figures(const char* bytes, NumType t, size_t from, size_t n) {
    return with_type(t, [&](auto z) {
        NumFigures f;
        double mean = 0, off = 0;
        f.min = INFINITY, f.max = -INFINITY;
        for (size_t i = from; i < from + n; ++i) {
            const double v = static_cast<double>(load<decltype(z)>(bytes, i));
            if (std::isnan(v)) continue;
            ++f.count;
            f.min = std::min(f.min, v), f.max = std::max(f.max, v), f.sum += v;
            const double d = v - mean;  // (Welford's: a long run far from zero loses nothing)
            mean += d / static_cast<double>(f.count);
            off += d * (v - mean);
        }
        if (!f.count) return NumFigures{};
        f.mean = mean;
        f.sd = f.count > 1 ? std::sqrt(off / static_cast<double>(f.count - 1)) : 0;
        return f;
    });
}

// ---------------------------------------------------------------- as a table

NumTable::NumTable(std::vector<NumColumn> cols) : from_(std::move(cols)) {
    for (const NumColumn& c : from_) {
        if (!c.even) rows_ = std::max<u64>(rows_, c.span.size());
        TableColumn t;
        t.name = c.name;
        t.type = !c.even && num_whole(c.span.type()) ? ColType::kInt : ColType::kFloat;
        cols_.push_back(std::move(t));
    }
}

std::string NumTable::cell(u64 r, u32 c) const {
    if (c >= from_.size() || r >= rows_) return {};
    const NumColumn& f = from_[c];
    if (f.even) {  // (5e-06, where 5 steps of 1e-06 come to 4.9999999999999996e-06)
        char b[64];
        const auto e = std::to_chars(b, b + sizeof b, f.start + f.step * static_cast<double>(r), std::chars_format::general, 14);
        return std::string(b, e.ptr);
    }
    return r < f.span.size() ? f.span.text(r) : std::string();
}

void NumTable::row(u64 r, std::vector<std::string>& out) const {
    out.resize(from_.size());
    for (u32 c = 0; c < from_.size(); ++c) out[c] = cell(r, c);
}

}  // namespace blit

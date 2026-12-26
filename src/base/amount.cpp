#include "amount.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <utility>

namespace blit {

namespace {

// v to `digits` places. One that has no more to it than that keeps no zeros
// at its end (nor does any, with `exact` false).
std::string figures(double v, int digits, bool exact = true) {
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", digits, v);
    std::string s = b;
    const double ten = std::pow(10.0, digits);
    if (digits > 0 && (!exact || std::fabs(std::round(v * ten) / ten - v) <= v * 1e-12)) {  // (a sum of seconds is off in its last digits)
        while (s.back() == '0') s.pop_back();
        if (s.back() == '.') s.pop_back();
    }
    return s;
}

double rounded(double v, int digits) {
    const double ten = std::pow(10.0, digits);
    return std::round(v * ten) / ten;
}

int places(double v) { return v < 9.995 ? 2 : v < 99.95 ? 1 : 0; }  // (of three figures)

constexpr const char* kTimes[] = {" ns", " \xC2\xB5s", " ms", " s"};

std::string two(i64 n, const char* unit, i64 rest, const char* under) {
    std::string s = std::to_string(n) + unit;
    return rest ? s + " " + std::to_string(rest) + under : s;
}

template <class T>
std::string shortest(T v) {
    if (std::isnan(v)) return "nan";
    if (std::isinf(v)) return v > 0 ? "inf" : "-inf";
    char b[64];
    const auto e = std::to_chars(b, b + sizeof b, v);
    return std::string(b, e.ptr);
}

}  // namespace

std::string size_text(u64 bytes, int digits) {
    static constexpr const char* kUnits[] = {" KB", " MB", " GB", " TB", " PB", " EB"};
    if (bytes < 1024) return std::to_string(bytes) + " B";
    double v = static_cast<double>(bytes) / 1024;
    size_t u = 0;
    while (rounded(v, digits) >= 1024 && u + 1 < std::size(kUnits)) v /= 1024, ++u;
    return figures(v, digits) + kUnits[u];
}

std::string time_text(double ns) {
    if (!std::isfinite(ns)) return "?";
    const std::string sign = ns < 0 ? "-" : "";
    double v = std::fabs(ns);
    if (v < 0.005) return "0 s";
    size_t u = 0;
    while (u + 1 < std::size(kTimes) && rounded(v, places(v)) >= 1000) v /= 1000, ++u;
    if (u + 1 < std::size(kTimes) || rounded(v, places(v)) < 60) return sign + figures(v, places(v)) + kTimes[u];
    if (v > 1e15) return sign + figures(v, 0) + " s";  // (more than any clock: not a time)
    const i64 s = std::llround(v), min = std::llround(v / 60), h = std::llround(v / 3600);
    if (s < 3600) return sign + two(s / 60, " min", s % 60, " s");
    if (min < 48 * 60) return sign + two(min / 60, " h", min % 60, " min");
    return sign + two(h / 24, " days", h % 24, " h");
}

std::string moment_text(i64 ns) {
    const std::string sign = ns < 0 ? "-" : "";
    double v = std::fabs(static_cast<double>(ns));
    size_t u = 0;
    while (u + 1 < std::size(kTimes) && rounded(v, 3) >= 1000) v /= 1000, ++u;
    return sign + figures(v, 3, false) + kTimes[u];
}

std::string ago_text(i64 seconds) {
    constexpr i64 kDay = 86400;
    static constexpr std::pair<i64, const char*> kUnits[] = {{365 * kDay, " years ago"}, {30 * kDay, " months ago"}, {7 * kDay, " weeks ago"}, {kDay, " days ago"}, {3600, " h ago"}, {60, " min ago"}};
    for (const auto& [unit, name] : kUnits)
        // (Two of a unit at least, but of the hour and the minute: never "1 days".)
        if (seconds >= (unit > 3600 ? 2 * unit : unit)) return std::to_string(seconds / unit) + name;
    return "just now";
}

std::string bar_text(double share, int cells, std::string_view rest) {
    const int all = cells * 8;
    const int eighths = !(share > 0) ? 0 : share >= 1 ? all : std::clamp(static_cast<int>(std::lround(share * all)), 1, all - 1);
    std::string out;
    for (int i = 0; i < eighths / 8; ++i) out += left_block(8);
    if (eighths % 8) out += left_block(eighths % 8);
    for (int i = (eighths + 7) / 8; i < cells; ++i) out += rest;
    return out;
}

const char* level_block(int eighths) {
    static constexpr const char* kLevel[] = {"\xE2\x96\x81", "\xE2\x96\x82", "\xE2\x96\x83", "\xE2\x96\x84", "\xE2\x96\x85", "\xE2\x96\x86", "\xE2\x96\x87", "\xE2\x96\x88"};
    return kLevel[std::clamp(eighths, 1, 8) - 1];
}

const char* left_block(int eighths) {
    static constexpr const char* kLeft[] = {"\xE2\x96\x8F", "\xE2\x96\x8E", "\xE2\x96\x8D", "\xE2\x96\x8C", "\xE2\x96\x8B", "\xE2\x96\x8A", "\xE2\x96\x89", "\xE2\x96\x88"};
    return kLeft[std::clamp(eighths, 1, 8) - 1];
}

std::string shortest_text(double v) { return shortest(v); }
std::string shortest_text(float v) { return shortest(v); }

}  // namespace blit

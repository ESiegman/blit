#pragma once
// What the lists of things kept running say of each: terminals (appkept.cpp)
// and kernels (appkeptkernels.cpp).
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "common.hpp"

namespace blit {

// How long, in seconds, as it is said: "40 s", "2 h 5 min".
inline std::string span(u64 s) {
    char b[48];
    if (s < 60) std::snprintf(b, sizeof b, "%u s", static_cast<unsigned>(s));
    else if (s < 3600) std::snprintf(b, sizeof b, "%u min", static_cast<unsigned>(s / 60));
    else if (s < 48 * 3600) std::snprintf(b, sizeof b, s / 60 % 60 ? "%u h %u min" : "%u h", static_cast<unsigned>(s / 3600), static_cast<unsigned>(s / 60 % 60));
    else std::snprintf(b, sizeof b, "%u days", static_cast<unsigned>(s / 86400));
    return b;
}

// A folder from ~, where it is in the home folder.
inline std::string home_short(const std::string& path) {
    const char* home = std::getenv("HOME");
    const std::string h = home ? home : "";
    if (h.size() < 2 || !path.starts_with(h) || (path.size() > h.size() && path[h.size()] != '/')) return path;
    return "~" + path.substr(h.size());
}

// A line of `text` a tab's row can have: no line ends, and not the whole of a script.
inline std::string one_line(std::string text) {
    for (char& c : text)
        if (static_cast<unsigned char>(c) < ' ') c = ' ';
    constexpr size_t kMost = 100;
    if (text.size() > kMost) {
        size_t n = kMost;
        while (n && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80) --n;
        text = text.substr(0, n) + "\xE2\x80\xA6";
    }
    return text;
}

// How many columns it takes, a character each.
inline size_t columns_of(const std::string& s) {
    return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

}  // namespace blit

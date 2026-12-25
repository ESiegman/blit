#pragma once
// What the lists of things kept running say of each: terminals (appkept.cpp)
// and kernels (appkeptkernels.cpp).
#include <algorithm>
#include <cstdlib>
#include <string>

#include "amount.hpp"
#include "common.hpp"

namespace blit {

// So many seconds, as it is said.
inline std::string for_text(u64 s) { return time_text(static_cast<double>(s) * 1e9); }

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

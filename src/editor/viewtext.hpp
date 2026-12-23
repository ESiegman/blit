#pragma once
// A view's text put together line by line, coloured in runs, as a tab of a
// feature's own takes it (PanelHost::view_fill: off, style). Styles: 0
// plain, 3 the accent, 4 quiet, 5 a fault's.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct ViewText {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    void put(std::string_view s, u8 st = 0) {
        if (s.empty()) return;
        if (style.empty() || style.back() != st) off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    }
    // In a column of `cells`, to its left or its right.
    void left(std::string_view s, size_t cells, u8 st = 0) {
        put(s, st);
        pad(cells, s);
    }
    void right(std::string_view s, size_t cells, u8 st = 0) {
        pad(cells, s);
        put(s, st);
    }
    void end() { text += '\n'; }

private:
    void pad(size_t cells, std::string_view s) {
        size_t n = 0;
        for (const char c : s) n += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
        if (n < cells) text.append(cells - n, ' ');
    }
};

}  // namespace blit

// What is laid over the text's cells (src/view/grid.hpp) goes by the cells
// fill_grid() made: a mask and the marks for white space are on the cells of
// the characters they are for, whatever is before them on the line (a byte
// that is no character, an emoji of several, a flag, a letter with marks, a
// wide letter, a tab), and as far along a long line as it goes.
#include <cstdio>
#include <string>
#include <vector>

#include "buffer.hpp"
#include "font.hpp"
#include "grid.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

int main() {
    Font font;
    FontSpec spec;
    spec.px = 26, spec.cell_w26 = 16, spec.cell_h26 = 31;
    std::string err;
    if (!font.init(spec, &err)) return std::printf("FAIL: no font: %s\n", err.c_str()), 1;
    const u32 mask_dot = font.cell_glyph(0x2022) & (Font::kPict - 1), dot = font.cell_glyph(0xB7) & (Font::kPict - 1), arrow = font.cell_glyph(0x2192) & (Font::kPict - 1);
    // Each cell: its letter, or * a mask's, . a space's mark, > a tab's, _ blank, ? another glyph.
    const auto seen = [&](const std::vector<u32>& cells) {
        std::string out;
        for (const u32 c : cells) {
            const u32 s = c & (Font::kPict - 1);
            out += s == mask_dot ? '*' : s == dot ? '.' : s == arrow ? '>' : s == 0 || s == ' ' ? '_' : s < 128 ? static_cast<char>(s) : '?';
        }
        while (out.ends_with('_')) out.pop_back();
        return out;
    };
    struct Before {
        const char* what;
        std::string text;
        size_t cells;
    };
    const Before befores[] = {
        {"nothing", "", 0},
        {"a byte that is no character", "\x80", 1},
        {"a character cut short", "\xE2\x82", 2},
        {"a wide letter", "\xE4\xB8\xAD", 2},
        {"a letter with a mark", "e\xCC\x81", 1},
        {"a family of three", "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7", 2},
        {"a flag", "\xF0\x9F\x87\xAB\xF0\x9F\x87\xB7", 2},
        {"an emoji with a skin tone", "\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD", 2},
        {"a CR in the line", "\r", 1},
    };
    for (const Before& b : befores) {
        const std::string text = b.text + "k=SECRET z\tq\r\nnext";
        Buffer buf;
        buf.insert(0, text);
        GridSpec g;
        g.cols = 40, g.rows = 1, g.whitespace = true;
        const u32 at = static_cast<u32>(b.text.size()) + 2;
        const GridDeco mask{.line = 0, .col0 = at, .col1 = at + 6};
        std::vector<u32> cells(g.cols), plain;
        fill_grid(buf, font, g, cells.data());
        plain = cells;
        const std::string drawn = seen(cells);
        const size_t secret = drawn.find("SECRET");
        check(std::string("after ") + b.what + ": where it is drawn", std::to_string(secret), std::to_string(b.cells + 2));
        whitespace_grid(buf, font, g, cells.data());
        g.masks = {&mask, 1};
        mask_grid(buf, font, g, cells.data());
        const size_t tab = b.cells + 10, q = (tab / 4 + 1) * 4;
        check(std::string("after ") + b.what + ": masked, and its white space marked", seen(cells).substr(b.cells), "k=******.z>" + std::string(q - tab - 1, '_') + "q");
        plain.resize(b.cells), cells.resize(b.cells);
        check(std::string("after ") + b.what + ": what is before it is as it was", plain == cells ? "same" : "changed", "same");
    }
    {
        // A line of six million columns, wrapped: the rows past its fifth
        // million, from the places the fill keeps.
        const u64 far = 5'000'000;
        std::string text(6'000'000, 'a');
        text.replace(far, 12, "b SECRET\xE4\xB8\xAD" "c");
        Buffer buf;
        buf.insert(0, text);
        const u32 row_cols[] = {static_cast<u32>(far)}, row_ends[] = {static_cast<u32>(far) + 20};
        const u64 row_lines[] = {0};
        GridSpec g;
        g.cols = 20, g.rows = 1, g.whitespace = true;
        g.row_lines = row_lines, g.row_cols = row_cols, g.row_ends = row_ends;
        const GridDeco mask{.line = 0, .col0 = static_cast<u32>(far) + 2, .col1 = static_cast<u32>(far) + 8};
        g.masks = {&mask, 1};
        AnchorCache anchors;
        std::vector<u32> cells(g.cols);
        fill_grid(buf, font, g, cells.data(), &anchors);
        whitespace_grid(buf, font, g, cells.data(), &anchors);
        mask_grid(buf, font, g, cells.data(), &anchors);
        check("five million columns along", seen(cells), "b.******??caaaaaaaaa");
        std::vector<u32> alone(g.cols);
        fill_grid(buf, font, g, alone.data());
        whitespace_grid(buf, font, g, alone.data());
        mask_grid(buf, font, g, alone.data());
        check("and with no places kept", seen(alone), seen(cells));
    }
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("grid: all passed\n");
    return failed ? 1 : 0;
}

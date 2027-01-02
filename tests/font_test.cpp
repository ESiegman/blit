// The glyph atlas's eviction (src/view/font.hpp, Font::frame_tick): when
// it fills, the rows of glyphs used least recently are let go and the rest
// keep their slots and their pixels; a frame's last try (held) never gives
// a glyph a slot another had in the frame, and lets go of nothing when it
// has not already in the frame; touch() keeps the rows of cells made in an
// earlier frame; and a font no frame draws starts over, as before.
//
// The atlas is a small one (1024 slots, a zoomed split's: FontSpec's
// max_slots), of 64 slots a row: the ASCII blocks and the boxes take the
// first 514 slots, the colour glyphs the last row, and rows 9 to 14 can be
// let go, one at a time (a quarter of six). Characters one cell wide each
// take a slot, drawn by a font or as a box: either does here.
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <ft2build.h>
#include FT_FREETYPE_H

#include "font.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, long long got, long long want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %lld\n    got      %lld\n", what, want, got);
    ++failed;
}

static void check(const char* what, bool ok) {
    if (ok) return;
    std::printf("FAIL: %s\n", what);
    ++failed;
}

static bool open_font(Font& f) {
    FontSpec s;
    s.px = 26;
    s.cell_w26 = 16, s.cell_h26 = 31;
    s.max_slots = 1024;
    s.colour = false;
    std::string err;
    if (!f.init(s, &err)) {
        std::printf("FAIL: no font: %s\n", err.c_str());
        ++failed;
        return false;
    }
    if (f.atlas_cols() != 64 || f.atlas_h() / f.cell_h() != 16) {
        std::printf("FAIL: the atlas is %u slots by %d rows, not 64 by 16\n", f.atlas_cols(), f.atlas_h() / f.cell_h());
        ++failed;
        return false;
    }
    return true;
}

// Characters one cell wide, n of them from `from` on, in Latin, IPA, Greek,
// Cyrillic, Latin Extended Additional, Armenian, Georgian and Cherokee
// (none a combining mark).
static std::vector<u32> chars(size_t from, size_t n) {
    static const std::vector<u32> all = [] {
        std::vector<u32> v;
        auto add = [&](u32 a, u32 b) {
            for (u32 c = a; c <= b; ++c) v.push_back(c);
        };
        add(0x100, 0x24F);
        add(0x250, 0x2AF);
        add(0x391, 0x3A1);
        add(0x3A3, 0x3FF);
        add(0x400, 0x482);
        add(0x48A, 0x52F);
        add(0x1E00, 0x1EFF);
        add(0x531, 0x556);
        add(0x561, 0x587);
        add(0x10A0, 0x10C5);
        add(0x10D0, 0x10FF);
        add(0x13A0, 0x13F5);
        return v;
    }();
    return {all.begin() + static_cast<std::ptrdiff_t>(from), all.begin() + static_cast<std::ptrdiff_t>(from + n)};
}

static std::vector<u32> slots(Font& f, const std::vector<u32>& cps) {
    std::vector<u32> out;
    for (const u32 c : cps) out.push_back(f.glyph(c) & 0x1FFF);
    return out;
}

static std::string pixels(const Font& f, u32 slot) {
    std::string out;
    const int x = static_cast<int>(slot % f.atlas_cols()) * f.cell_w(), y = static_cast<int>(slot / f.atlas_cols()) * f.cell_h();
    for (int r = 0; r < f.cell_h(); ++r) out.append(reinterpret_cast<const char*>(f.pixels()) + static_cast<size_t>(y + r) * static_cast<size_t>(f.atlas_w()) + x, static_cast<size_t>(f.cell_w()));
    return out;
}

static bool shares(const std::vector<u32>& a, const std::vector<u32>& b) {
    const std::set<u32> s(a.begin(), a.end());
    for (const u32 x : b)
        if (s.contains(x)) return true;
    return false;
}

static bool distinct(const std::vector<u32>& a) { return std::set<u32>(a.begin(), a.end()).size() == a.size(); }

#if BLIT_FONTCONFIG
// A copy of a font of this system in the test's own fonts folder, its family
// named `family` and nothing else; "" where it cannot be made. (Its file is
// asked for in a process of its own: fontconfig lists the fonts at its first
// use, and this one is to be among them.)
static std::string renamed_font(std::u16string_view family) {
    int to[2];
    if (::pipe(to)) return {};
    const pid_t pid = ::fork();
    if (pid == 0) {
        Font f;
        const std::string path = open_font(f) ? f.path() : std::string();
        ::_exit(::write(to[1], path.data(), path.size()) == static_cast<ssize_t>(path.size()) ? 0 : 1);
    }
    ::close(to[1]);
    std::string from;
    char buf[4096];
    for (ssize_t n; (n = ::read(to[0], buf, sizeof buf)) > 0;) from.append(buf, static_cast<size_t>(n));
    ::close(to[0]);
    if (pid > 0) ::waitpid(pid, nullptr, 0);
    std::ifstream in(from, std::ios::binary);
    std::string font((std::istreambuf_iterator<char>(in)), {});
    const auto be16 = [&font](size_t at) { return static_cast<u32>(static_cast<u8>(font[at]) << 8 | static_cast<u8>(font[at + 1])); };
    if (font.size() < 12 || font.starts_with("ttcf")) return {};
    // The new "name" table, at the file's end: Windows, Unicode, US English.
    std::string table, texts;
    const auto put16 = [](std::string& s, size_t v) { s += static_cast<char>(v >> 8 & 0xFF), s += static_cast<char>(v & 0xFF); };
    const std::pair<u32, std::u16string_view> names[] = {{1, family}, {2, u"Regular"}, {4, family}, {6, u"BlitTest"}};
    put16(table, 0), put16(table, std::size(names)), put16(table, 6 + 12 * std::size(names));
    for (const auto& [id, text] : names) {
        put16(table, 3), put16(table, 1), put16(table, 0x409), put16(table, id), put16(table, text.size() * 2), put16(table, texts.size());
        for (const char16_t c : text) put16(texts, c);
    }
    table += texts;
    font.resize((font.size() + 3) / 4 * 4);
    bool found = false;
    for (size_t t = 0, at = 12; t < be16(4) && at + 16 <= font.size(); ++t, at += 16) {
        if (font.compare(at, 4, "name") != 0) continue;
        std::string place;
        put16(place, font.size() >> 16), put16(place, font.size() & 0xFFFF), put16(place, table.size() >> 16), put16(place, table.size() & 0xFFFF);
        font.replace(at + 8, 8, place);
        found = true;
    }
    const char* const home = std::getenv("HOME");
    if (!found || !home) return {};
    const std::string dir = std::string(home) + "/.fonts";
    ::mkdir(dir.c_str(), 0755);
    std::ofstream(dir + "/named.ttf", std::ios::binary) << font << table;
    return dir + "/named.ttf";
}
#endif

int main() {
#if BLIT_FONTCONFIG
    // A family named in letters outside ASCII alone is found by that name.
    // (First: see renamed_font.)
    if (const std::string made = renamed_font(u"\u7B49\u5E45"); !made.empty()) {
        const auto file_of = [](const char* family) {
            Font f;
            FontSpec s;
            s.px = 26, s.family = family;
            std::string err, warnings;
            return f.init(s, &err, &warnings) ? f.path() : err;
        };
        check("a family with no ASCII in its name is found", file_of("\xE7\xAD\x89\xE5\xB9\x85") == made);
        check("another such name is not taken for it", file_of("\xE6\x98\x8E\xE6\x9C\x9D") != made);
        std::remove(made.c_str());
    } else {
        std::printf("(no font could be renamed: finding one by such a name not tried)\n");
    }
#endif
    {
        // The families code can be set in: each is found by its name, and its
        // letters are all as wide (asked of FreeType here, at a size, apart
        // from how the list is made). Families known not to be are not in it.
        const std::vector<std::string> mono = mono_families();
        check("some family is monospace", !mono.empty());
        FT_Library lib = nullptr;
        check("FreeType", FT_Init_FreeType(&lib) == 0);
        for (const std::string& family : mono) {
            Font f;
            FontSpec s;
            s.px = 26, s.family = family, s.max_slots = 1024, s.colour = false;
            std::string err, warnings;
            const bool found = f.init(s, &err, &warnings) && warnings.empty() && same_family(f.family(), family);
            check((family + ": found by its name " + warnings + err + " (" + f.family() + ")").c_str(), found);
            FT_Face face = nullptr;
            if (!found || FT_New_Face(lib, f.path().c_str(), f.index(), &face)) continue;
            FT_Set_Pixel_Sizes(face, 0, 1000);
            std::set<long> widths;
            for (char c = '!'; c <= '~'; ++c)
                if (!FT_Load_Char(face, static_cast<FT_ULong>(c), FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP)) widths.insert(face->glyph->metrics.horiAdvance >> 6);
            check((family + ": every letter as wide").c_str(), !widths.empty() && *widths.rbegin() - *widths.begin() <= 1);
            FT_Done_Face(face);
        }
        FT_Done_FreeType(lib);
        for (const char* not_mono : {"Helvetica", "Arial", "Times New Roman", "Georgia", "DejaVu Sans", "Noto Sans", "Liberation Sans"})
            check((std::string(not_mono) + " is not in the list").c_str(), std::ranges::none_of(mono, [&](const std::string& m) { return same_family(m, not_mono); }));
#if defined(__APPLE__)
        check("Menlo is", std::ranges::any_of(mono, [](const std::string& m) { return m == "Menlo"; }));
#endif
        check("names told apart and together", same_family("Victor Mono", "VictorMono") && !same_family("Victor Mono", "Victor"));
    }
    {
        // The oldest rows go; the glyphs of this frame keep their slots.
        Font f;
        if (!open_font(f)) return 1;
        f.frame_tick();
        const std::vector<u32> a = chars(0, 256);  // slots 514 to 769: rows 9 to 11 theirs alone
        slots(f, a);
        f.frame_tick();
        const std::vector<u32> b = chars(256, 128);  // 770 to 897
        slots(f, b);
        f.frame_tick();
        const std::vector<u32> b_slots = slots(f, b);  // (used again in this frame)
        std::vector<std::string> b_px;
        for (const u32 s : b_slots) b_px.push_back(pixels(f, s));
        const u32 gen = f.generation();
        const std::vector<u32> c = slots(f, chars(384, 224));  // 62 slots left, then rows let go
        check("three rows let go, one at a time", f.evictions(), 3);
        check("the generation changed (the frame is made again)", f.generation() != gen);
        check("the glyphs used in this frame keep their slots", slots(f, b) == b_slots);
        bool same_px = true;
        for (size_t i = 0; i < b_slots.size(); ++i) same_px = same_px && pixels(f, b_slots[i]) == b_px[i];
        check("and their pixels", same_px);
        check("no new glyph is given one of their slots", !shares(b_slots, c));
        check("each new glyph a slot of its own", distinct(c));
        check("not the atlas started over", f.glyph(a[0]) & 0x1FFF, 514);
        check("an evicted slot shows its new character", f.slot_char(c.back()) & 0x1FFFFF, static_cast<long long>(chars(384, 224).back()));

        // A frame's last try that has let go of nothing in this frame lets
        // go of nothing (cells kept from before may be in any row): boxes.
        f.frame_tick();
        f.hold_atlas(true);
        const u32 held_gen = f.generation();
        const std::vector<u32> d = chars(608, 120);  // (30 slots are left)
        u32 last = 0;
        for (const u32 cp : d) last = f.glyph(cp);
        check("held: no row let go", f.evictions(), 3);
        check("held: the generation as it was", f.generation() == held_gen);
        check("held: the atlas full", f.full());
        check("held: a box for what did not fit", last, Font::kTofu);
        check("held: the glyphs kept as they were", slots(f, b) == b_slots);
        f.hold_atlas(false);

        // A last try after the frame let go of rows: only rows no glyph of
        // the frame is in.
        f.frame_tick();
        const std::vector<u32> b_again = slots(f, b);
        const u32 before = f.generation();
        const std::vector<u32> e = slots(f, chars(728, 40));  // (no room: the oldest row let go, and these in it)
        check("a row let go in this frame", f.evictions(), 4);
        check("so the generation changed", f.generation() != before);
        f.hold_atlas(true);
        const std::vector<u32> g = slots(f, chars(768, 100));  // (24 slots left, then two rows more)
        check("held after letting go: it may let go of more", f.evictions(), 6);
        check("held: the frame's glyphs keep their slots", slots(f, b) == b_again && slots(f, chars(728, 40)) == e);
        check("held: no glyph given a slot of the frame's", !shares(b_again, g) && !shares(e, g));
        check("held: each a slot of its own", distinct(g) && !f.full());
        f.hold_atlas(false);
    }
    {
        // touch(): the rows of cells kept from an earlier frame, used in
        // this one without asking for their glyphs, are not let go.
        Font f;
        if (!open_font(f)) return 1;
        f.frame_tick();
        const std::vector<u32> a = slots(f, chars(0, 256));  // rows 9 to 11, and two slots of 12
        f.frame_tick();
        const std::vector<u32> b_cps = chars(256, 128);
        const std::vector<u32> b = slots(f, b_cps);  // the rest of row 12, row 13, two slots of 14
        f.frame_tick();
        f.touch(a.data(), a.size());
        const std::vector<u32> c = slots(f, chars(384, 100));  // 62 slots left, then row 13: B's alone, not used in this frame
        check("touched: one row let go", f.evictions(), 1);
        check("touched: those cells keep their slots", slots(f, chars(0, 256)) == a);
        check("the row let go is the one not used in this frame", !shares(a, c));
        const u32 row13 = b[static_cast<size_t>(832 - 770)];
        check("(a slot of row 13)", row13, 832);
        check("its slot shows another character now", (f.slot_char(row13) & 0x1FFFFF) != b_cps[832 - 770]);
    }
    {
        // No frame ever: the atlas starts over when it fills, as before.
        Font f;
        if (!open_font(f)) return 1;
        const u32 gen = f.generation();
        slots(f, chars(0, 500));
        check("no frame: nothing let go row by row", f.evictions(), 0);
        check("no frame: the atlas started over", f.generation() != gen);
    }
    {
        // set_gamma() after the letters are drawn draws them again, those of
        // the ASCII blocks too, which no cell ever asks for.
        Font f;
        if (!open_font(f)) return 1;
        const auto ink = [&f](u32 slot) {
            const size_t sx = slot % f.atlas_cols() * static_cast<size_t>(f.cell_w()), sy = slot / f.atlas_cols() * static_cast<size_t>(f.cell_h()), w = f.atlas_cols() * static_cast<size_t>(f.cell_w());
            long long sum = 0;
            for (size_t y = 0; y < static_cast<size_t>(f.cell_h()); ++y)
                for (size_t x = 0; x < static_cast<size_t>(f.cell_w()); ++x) sum += f.pixels()[(sy + y) * w + sx + x];
            return sum;
        };
        const long long was = ink('g'), was_e = ink(f.glyph(0xE9));
        f.set_gamma(0.6f);
        check("a lower gamma: a letter of ASCII is heavier", ink('g') > was);
        check("and one that is not", ink(f.glyph(0xE9)) > was_e);
        f.set_gamma(1.0f);
        check("and back", ink('g'), was);
    }
    {
        // An underlined character's slot names it (a zoomed split's font draws
        // it again), and an underlined emoji keeps its picture.
        Font f;
        if (!open_font(f)) return 1;
        check("it can be underlined", f.ensure_style(Font::kUnderline));
        const u32 cell = f.glyph(0xE9, Font::kUnderline);
        check("a slot of its own", cell != f.glyph(0xE9));
        check("an underlined letter's slot names it", f.slot_char(cell & 0x1FFF) == (0xE9 | Font::kUnderline << 21));
        Font zoomed;
        if (!open_font(zoomed)) return 1;
        const u32 again = zoomed.translate(f, cell);
        check("drawn again by another size's font", again & 0x1FFF, zoomed.glyph(0xE9, Font::kUnderline) & 0x1FFF);
        check("with its line", zoomed.glyph(0xE9, Font::kUnderline) != zoomed.glyph(0xE9));
        Font c;
        FontSpec s;
        s.px = 26, s.cell_w26 = 16, s.cell_h26 = 31;
        std::string err;
        if (!c.init(s, &err)) return std::printf("FAIL: no font: %s\n", err.c_str()), 1;
        c.ensure_style(Font::kUnderline);
        const u32 plain = c.glyph(0x1F600);
        if (c.colour_mark(plain & 0x1FFF)) {  // (a colour font is there)
            check("an underlined emoji: its picture", c.glyph(0x1F600, Font::kUnderline), plain);
            check("an emoji with a mark over it: its picture", c.mark(plain & 0x1FFF, 0x20E3, 1) & 0x1FFF, plain & 0x1FFF);
        }
    }
    {
        // What blit draws itself (lines, blocks, braille, sextants, the
        // powerline shapes) is the same slot in every style: none of it the
        // bold or italic face's, which need not fill the cell.
        Font f;
        if (!open_font(f)) return 1;
        for (const u32 style : {Font::kBold, Font::kItalic}) {
            if (!f.has_style(style)) continue;
            for (const u32 cp : {0x2500u, 0x259Fu, 0x2801u, 0x28FFu, 0xE0B0u, 0xE0B7u, 0x1FB00u, 0x1FB3Bu})
                check(("U+" + std::to_string(cp) + " in style " + std::to_string(style)).c_str(), f.glyph(cp, style) & 0x1FFF, f.glyph(cp) & 0x1FFF);
        }
    }
    {
        // A zoomed split's font draws the notes made with the window's: an
        // emoji and a pictograph whatever glyph() says beside their slots, a
        // sequence's first, and a letter with its marks.
        Font f, zoomed;
        FontSpec s;
        s.px = 26, s.cell_w26 = 16, s.cell_h26 = 31;
        std::string err;
        if (!f.init(s, &err)) return std::printf("FAIL: no font: %s\n", err.c_str()), 1;
        if (!open_font(zoomed)) return 1;
        const u32 low = Font::kWide - 1, ink = 5u << 20;
        for (const u32 cp : {0x2764u, 0x2708u, 0x1F600u, 0x1F680u}) {
            const std::string name = "U+" + std::to_string(cp);
            const u32 g = f.glyph(cp), want = zoomed.glyph(cp) & 0x1FFF;
            check((name + ": its glyph in the other font").c_str(), zoomed.translate(f, (g & low) | ink), want | ink);
            if (g & Font::kWide) check((name + ": its right half").c_str(), zoomed.translate(f, ((g & low) + 1) | ink), (want + 1) | ink);
        }
        const u32 family[] = {0x1F468, 0x200D, 0x1F469, 0x200D, 0x1F467};
        if (const u32 slot = f.sequence_glyph(family, 5)) check("a family: its first", zoomed.translate(f, slot), zoomed.glyph(0x1F468) & 0x1FFF);
        const u32 once = f.mark(f.glyph('e') & 0x1FFF, 0x301, 0), twice = f.mark(once, 0x323, 0);
        const u32 here = zoomed.mark(zoomed.glyph('e') & 0x1FFF, 0x301, 0);
        check("a mark has a slot of its own", once != 'e' && twice != once);
        check("a letter with a mark", zoomed.translate(f, once | ink), here | ink);
        check("and with two", zoomed.translate(f, twice), zoomed.mark(here, 0x323, 0));
    }
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("font: all passed\n");
    return failed ? 1 : 0;
}

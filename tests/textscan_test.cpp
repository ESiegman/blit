// What a file's text is like as it opens (textscan.hpp): the longest line,
// line ends of each kind (mixed ones), and the invisible characters counted
// (zero width ones, a byte order mark past the start, the soft hyphen, the
// bidi controls), with where the first is. Fed whole and fed byte by byte
// (a character or a "\r\n" split between pieces), the same. A long text is
// scanned in time linear in its length.
#include <chrono>
#include <cstdio>
#include <string>

#include "slowdown.hpp"
#include "textscan.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, unsigned long long got, unsigned long long want) {
    if (got == want) return;
    std::printf("FAIL: %s: expected %llu, got %llu\n", what, want, got);
    ++failed;
}

static void check_str(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s: expected \"%s\", got \"%s\"\n", what, want.c_str(), got.c_str());
    ++failed;
}

// Fed in pieces of one byte: what feeding it whole gives.
static TextScan bytewise(const std::string& text, bool from_start = true) {
    TextScanner s(from_start);
    for (const char c : text) s.feed(std::string_view(&c, 1));
    return s.finish();
}

static void same(const char* what, const std::string& text) {
    const TextScan a = scan_text(text), b = bytewise(text);
    const bool eq = a.bytes == b.bytes && a.lines == b.lines && a.longest == b.longest && a.longest_line == b.longest_line &&
                    a.crlf == b.crlf && a.lf == b.lf && a.invisible == b.invisible && a.first_line == b.first_line &&
                    a.first_at == b.first_at && a.first_cp == b.first_cp && a.bidi == b.bidi;
    if (!eq) {
        std::printf("FAIL: %s: fed byte by byte, not the same as fed whole\n", what);
        ++failed;
    }
}

int main() {
    // Lines and their ends.
    {
        const TextScan s = scan_text("ab\ncdef\r\ng\n");
        check("lines", s.lines, 3);
        check("lf", s.lf, 2);
        check("crlf", s.crlf, 1);
        check("longest (without its \\r\\n)", s.longest, 4);
        check("longest line", s.longest_line, 1);
        check("mixed", s.mixed(), 1);
        check("bytes", s.bytes, 11);
    }
    {
        const TextScan s = scan_text("a\r\nb\r\nc");
        check("all crlf: not mixed", s.mixed(), 0);
        check("all crlf: count", s.crlf, 2);
        check("last line without an end counted", s.lines, 3);
    }
    {
        const TextScan s = scan_text("a\rb\n");
        check("a lone \\r is no line end", s.lf, 1);
        check("a lone \\r is part of its line", s.longest, 3);
    }
    {
        const TextScan s = scan_text("");
        check("empty: no lines", s.lines, 0);
        check("empty: nothing found", s.invisible + s.longest + s.crlf + s.lf, 0);
    }
    {
        std::string text = "short\n" + std::string(20000, 'x') + "\nend";
        const TextScan s = scan_text(text);
        check("a long line", s.longest, 20000);
        check("a long line's place", s.longest_line, 1);
        const TextScan t = scan_text(std::string(12345, 'y'));
        check("one line, no end", t.longest, 12345);
    }

    // Invisible characters.
    {
        const TextScan s = scan_text("int a;\nint b\xE2\x80\x8B = 1;\n");
        check("zero width space", s.invisible, 1);
        check("its line", s.first_line, 1);
        check("its byte", s.first_at, 12);
        check("what it is", s.first_cp, 0x200B);
        check("not bidi", s.bidi, 0);
    }
    {
        // Trojan Source: an override and an isolate around a comment.
        const TextScan s = scan_text("x = 1; /* \xE2\x80\xAE } \xE2\x81\xA6 if (admin) \xE2\x81\xA9 \xE2\x81\xA6 */\n");
        check("bidi controls", s.invisible, 4);
        check("bidi", s.bidi, 1);
        check("first: RLO", s.first_cp, 0x202E);
    }
    {
        const TextScan s = scan_text("\xEF\xBB\xBFhello\n");
        check("a byte order mark at the start: not counted", s.invisible, 0);
        const TextScan t = scan_text("\xEF\xBB\xBFhello\n", false);
        check("from the middle: counted", t.invisible, 1);
        const TextScan u = scan_text("he\xEF\xBB\xBFllo\n");
        check("U+FEFF past the start", u.invisible, 1);
        check("its code", u.first_cp, 0xFEFF);
    }
    {
        const TextScan s = scan_text("soft\xC2\xADhyphen word\xE2\x81\xA0joiner\n");
        check("soft hyphen and word joiner", s.invisible, 2);
        check("first: soft hyphen", s.first_cp, 0xAD);
    }
    {
        // Joiners after ASCII count; inside an emoji or Persian text they don't.
        const TextScan s = scan_text("ab\xE2\x80\x8D" "c\n");
        check("ZWJ after ASCII", s.invisible, 1);
        const TextScan e = scan_text("\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\n");  // man ZWJ woman
        check("ZWJ in an emoji", e.invisible, 0);
        const TextScan f = scan_text("\xD9\x85\xDB\x8C\xE2\x80\x8C\xD8\xAE\xD9\x88\xD8\xA7\xD9\x87\xD9\x85\n");  // Persian, a ZWNJ
        check("ZWNJ in Persian", f.invisible, 0);
        const TextScan g = scan_text("\xE2\x80\x8Cx\n");
        check("ZWNJ at a line's start", g.invisible, 1);
    }
    {
        // Neighbours outside the set: an en dash, a no-break space, U+2061, U+FEFE.
        const TextScan s = scan_text("a\xE2\x80\x93" "b\xC2\xA0" "c\xE2\x81\xA1" "d\xEF\xBB\xBE\n");
        check("neighbours outside the set not counted", s.invisible, 0);
    }
    {
        // A broken sequence: the byte after it read afresh.
        const TextScan s = scan_text("\xE2\n\xE2\x80\x8B\n");
        check("broken lead then a real one", s.invisible, 1);
        check("its line", s.first_line, 1);
        check("lines", s.lf, 2);
    }

    check_str("name", invisible_name(0x200B), "zero width space (U+200B)");
    check_str("name of a bidi control", invisible_name(0x202E), "right-to-left override (U+202E)");
    check("invisible_char: BOM at start", invisible_char(0xFEFF, true), 0);
    check("invisible_char: isolate", invisible_char(0x2068), 1);
    check("invisible_char: a letter", invisible_char('a'), 0);

    // Each of them told as it is counted: where it starts, and its length.
    {
        std::string told;
        TextScanner s(true, [&](u64 at, u32 cp) { told += std::to_string(at) + "+" + std::to_string(invisible_bytes(cp)) + " "; });
        const std::string text = "\xEF\xBB\xBFx\xE2\x80\x8By\xC2\xADz\xF0\x9F\x91\xA8\xE2\x80\x8D\n";
        for (const char c : text) s.feed(std::string_view(&c, 1));
        check_str("told of each", told, "4+3 8+2 ");
    }

    // In pieces: the same as whole.
    same("crlf split", "a\r\nb\r\nc\nd");
    same("characters split", "x\xE2\x80\x8By\xC2\xAD\xEF\xBB\xBF\xE2\x81\xA6z\n\xF0\x9F\x91\xA8\xE2\x80\x8D\n");
    same("bom at start", "\xEF\xBB\xBF" "a\r\n");

    // Linear: 32 MB of one long line with no end, and of short lines, in well under a second each.
    {
        const std::string big(32u << 20, 'a');
        const auto t0 = std::chrono::steady_clock::now();
        const TextScan s = scan_text(big);
        std::string lines;
        lines.reserve(32u << 20);
        while (lines.size() < (32u << 20)) lines += "some code here();\r\n";
        const TextScan t = scan_text(lines);
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        check("big: longest", s.longest, 32u << 20);
        check("big lines: not mixed", t.mixed(), 0);
        if (secs > 2.0 * kSlowdown) {
            std::printf("FAIL: 64 MB took %.2f s\n", secs);
            ++failed;
        }
    }

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("textscan: all passed\n");
    return failed ? 1 : 0;
}

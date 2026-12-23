// Snapshots of memory and two of them compared (memsnap.hpp): what is typed
// for one, the file it is kept as, where two differ, and the comparison's
// text, the rows that are the same folded away.
#include <cstdio>
#include <string>

#include "memsnap.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string asked(const char* typed) {
    std::string e, why;
    u64 n = 0;
    return memsnap_ask(typed, &e, &n, &why) ? e + " | " + std::to_string(n) : "no: " + why;
}

static std::string runs(const MemDiff& d) {
    std::string out = std::to_string(d.differ) + " of " + std::to_string(d.len) + (d.by_address ? ":" : " from the start:");
    for (const MemDiff::Run& r : d.runs) out += " " + std::to_string(r.at) + "+" + std::to_string(r.len);
    return out;
}

// The text with each piece that differs in brackets.
static std::string marked(const MemDiffText& t) {
    std::string out;
    for (size_t i = 0; i < t.off.size(); ++i) {
        if (i == 0) out += t.text.substr(0, t.off[0]);
        const size_t end = i + 1 < t.off.size() ? t.off[i + 1] : t.text.size();
        const std::string piece = t.text.substr(t.off[i], end - t.off[i]);
        out += t.style[i] == 3 ? "[" + piece + "]" : piece;
    }
    return t.off.empty() ? t.text : out;
}

int main() {
    check("a name", asked(" rx_buf "), "rx_buf | 0");
    check("an address and a length", asked("0x20000000, 4K"), "0x20000000 | 4096");
    check("in hex", asked("&_sdata,0x100"), "&_sdata | 256");
    check("an expression with commas of its own", asked("at(1, 2)[3], 16"), "at(1, 2)[3] | 16");
    check("no length", asked("x, y"), "no: \"y\" is no length: 256, 0x100 or 4K");
    check("(nor this)", asked("x, 4Q"), "no: \"4Q\" is no length: 256, 0x100 or 4K");
    check("too long", asked("x, 1000M"), "no: a snapshot holds 16 MB at most");
    check("nothing", asked("  "), "no: an address or an expression, then its length: rx_buf, or 0x20000000, 4K");

    MemSnapshot a{"rx_buf", "2026-12-23 14:02:11", 0x20000008, std::string(72, '\0')};
    a.bytes[0] = 'H', a.bytes[1] = 'i', a.bytes[2] = '\n';
    MemSnapshot back;
    check("kept and read back", memsnap_read(memsnap_text(a), &back) && back.name == a.name && back.when == a.when && back.addr == a.addr && back.bytes == a.bytes ? "ok" : "not", "ok");
    check("one cut short", memsnap_read(memsnap_text(a).substr(0, 140), &back) ? "read" : "not", "not");
    check("another file", memsnap_read("{\"a\":1}\nxyz", &back) ? "read" : "not", "not");
    u64 length = 0, number = 0;
    check("its first line alone", memsnap_head(memsnap_text(a).substr(0, 140), &back, &length) && back.name == a.name ? std::to_string(length) : "not", "72");
    check("a debugger's numbers", memsnap_number("$1 = 0x20000010\n", &number) && number == 0x20000010 && memsnap_number("$2 = 64", &number) && number == 64 && memsnap_number("$3 = 0x8000100 <main>", &number) ? "ok" : "not", "ok");
    check("(not one)", memsnap_number("$1 = {1, 2}", &number) || memsnap_number("No symbol \"x\" in current context.", &number) || memsnap_number("$1 = 12abc", &number) ? "read" : "not", "not");
    check("in a line", memsnap_words(a), "2026-12-23 14:02:11  rx_buf  0x20000008, 72 bytes");

    MemSnapshot b = a;
    b.when = "2026-12-23 14:03:40";
    check("the same", runs(mem_diff(a, b)), "0 of 72:");
    b.bytes[1] = 'o', b.bytes[2] = '!', b.bytes[70] = 1;
    check("where they differ", runs(mem_diff(a, b)), "3 of 72: 1+2 70+1");
    check("the text",
          marked(mem_diff_text(a, b, mem_diff(a, b), false)),
          "3 bytes differ of 72, in 2 places\n"
          "left   2026-12-23 14:02:11  rx_buf  0x20000008, 72 bytes\n"
          "right  2026-12-23 14:03:40  rx_buf  0x20000008, 72 bytes\n"
          "\n"
          "20000000                           48 [69] [0a] 00 00 00 00 00          H[i.].....  \xE2\x94\x82                          48 [6f] [21] 00 00 00 00 00          H[o!].....\n"
          "          \xE2\x80\xA6 48 bytes the same\n"
          "20000040  00 00 00 00 00 00 00 00  00 00 00 00 00 00 [00] 00  ..............[.].  \xE2\x94\x82 00 00 00 00 00 00 00 00  00 00 00 00 00 00 [01] 00  ..............[.].\n");
    const MemDiffText whole = mem_diff_text(a, b, mem_diff(a, b), true);
    check("every row, and those that differ", std::to_string(whole.addrs.size()) + " " + std::to_string(whole.differing.size()) + " " + std::to_string(whole.differing.back()), "9 2 8");

    MemSnapshot c = a;
    c.addr += 64;
    check("two that overlap: address by address", runs(mem_diff(a, c)), "3 of 8: 0+3");
    c.addr += 0x1000, c.bytes.resize(16);
    check("two that do not: from the start", runs(mem_diff(a, c)), "0 of 16 from the start:");
    check("(said, with what is left out)", mem_diff_text(a, c, mem_diff(a, c), false).text.find("Only what both hold is compared (56 bytes of the left and 0 bytes of the right are not)") != std::string::npos ? "said" : "not", "said");

    if (!failed) std::printf("memsnap: ok\n");
    return failed ? 1 : 0;
}

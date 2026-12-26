// TrustZone's images (trustzone.hpp): the SAU as a CMSIS partition header
// sets it up, and the page. (The images themselves, built by Arm's GCC with
// -mcmse, are checked in tests/drive/bench.py's test_trustzone.)
#include <cstdio>
#include <string>

#include "trustzone.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// As STM32CubeMX writes partition_stm32u585xx.h (the Configuration Wizard's comments trimmed).
static const char* kHeader =
    "#ifndef PARTITION_STM32U585XX_H\n"
    "/*\n// <e>Initialize Security Attribution Unit (SAU) CTRL register\n*/\n"
    "#define SAU_INIT_CTRL          1\n"
    "#define SAU_INIT_CTRL_ENABLE   1\n"
    "#define SAU_INIT_CTRL_ALLNS    0\n"
    "#define SAU_REGIONS_MAX   8                 /* Max. number of SAU regions */\n"
    "#define SAU_INIT_REGION0    1\n"
    "#define SAU_INIT_START0     0x0C0FE000      /* start address of SAU region 0 */\n"
    "#define SAU_INIT_END0       0x0C0FFFFF      /* end address of SAU region 0 */\n"
    "#define SAU_INIT_NSC0       1\n"
    "#define SAU_INIT_REGION1    1\n"
    "#define SAU_INIT_START1     0x08100000\n"
    "#define SAU_INIT_END1       0x081FFFFF\n"
    "#define SAU_INIT_NSC1       0\n"
    "  #define SAU_INIT_REGION2  0\n"
    "  #define SAU_INIT_START2   (0x20040000UL)\n"
    "  #define SAU_INIT_END2     (0x200BFFFFUL)\n"
    "  #define SAU_INIT_NSC2     0\n";

int main() {
    TzReport r;
    check("a header with no SAU", tz_sau("#define FOO 1\n", &r) ? "sau" : "none", "none");
    check("the header's SAU", tz_sau(kHeader, &r) ? "sau" : "none", "sau");
    std::string got = std::string(r.sau_enable ? "on" : "off") + (r.sau_allns ? " allns" : "");
    for (const TzSau& s : r.sau) {
        char b[96];
        std::snprintf(b, sizeof b, "; %d %llx-%llx%s%s", s.n, static_cast<unsigned long long>(s.start), static_cast<unsigned long long>(s.end), s.nsc ? " nsc" : "",
                      s.enabled ? "" : " off");
        got += b;
    }
    check("its regions", got, "on; 0 c0fe000-c0fffff nsc; 1 8100000-81fffff; 2 20040000-200bffff off");

    // What lies in regions that adjoin, in one with a gap, past the last.
    TzReport s;
    s.sau = {{1, 0x20000000, 0x2000FFFF, false, true}, {0, 0x20010000, 0x2001FFFF, false, true}, {2, 0x20020020, 0x2002FFFF, false, true}, {3, 0x20030000, 0x2003FFFF, true, true}, {4, 0xFFFFFFFFFFFF0000, ~0ull, false, true}};
    auto in = [&](u64 lo, u64 hi) { return std::string(tz_covered(s, lo, hi, false) ? "yes" : "no"); };
    check("in one region", in(0x20000000, 0x20010000) + in(0x20010010, 0x20020000), "yesyes");
    check("across two that adjoin", in(0x2000F000, 0x20011000) + in(0x20000000, 0x20020000), "yesyes");
    check("across a gap, before the first, past the last", in(0x2001F000, 0x20021000) + in(0x1FFFFFFF, 0x20000010) + in(0x20020020, 0x20050000), "nonono");
    check("across one that is callable", in(0x2002F000, 0x20031000), "no");
    check("to the end of all addresses", in(0xFFFFFFFFFFFF0000, ~0ull) + in(0xFFFFFFFFFFFE0000, ~0ull), "yesno");
    s.sau[1].enabled = false;
    check("one of the two off", in(0x2000F000, 0x20011000), "no");

    TzReport p;
    p.veneers.push_back({"secure_add", 0x0C000000, 0x0C0FE008, true, true, 0x0C0FE000});
    p.secure.push_back({0x0C000000, 0x0C000028, "code"});
    p.problems.push_back("The non-secure image calls secure_add at 0x0C0FE000, but its veneer is at 0x0C0FE008 now.");
    const std::string md = tz_markdown(p, "Secure/build/s.elf", "NonSecure/build/ns.elf", "");
    check("the page: the stale call", md.find("| secure_add | 0x0C0FE008 | yes | 0x0C000000 | 0x0C0FE000 (stale) |") != std::string::npos ? "row" : md, "row");
    check("the page: its problem first", md.substr(0, md.find("\n- ")), "# TrustZone\n\nSecure image: Secure/build/s.elf. Non-secure image: NonSecure/build/ns.elf.\n\n## Problems\n");

    if (failed) {
        std::printf("%d failed\n", failed);
        return 1;
    }
    std::printf("trustzone: all passed\n");
    return 0;
}

#pragma once
// Armv8-M TrustZone's two images (STM32L5, U5, H5; RP2350's Arm cores),
// checked against each other: the secure image's entry functions
// (cmse_nonsecure_entry: __acle_se_NAME) and their veneers (NAME, an SG
// instruction first, in .gnu.sgstubs), the non-secure image's calls to
// them as its import library had them when it was linked (absolute
// symbols: a stale one calls where a veneer no longer is, and faults
// with INVEP), where each image loads (no overlap; STM32's secure alias,
// address bit 26 of flash and bit 28 of SRAM, taken as the same memory), and the SAU's regions as a
// CMSIS partition header sets them up (partition_<device>.h's
// SAU_INIT_*): each veneer in a non-secure callable region, the
// non-secure image in non-secure ones.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "elf.hpp"

namespace blit {

struct TzVeneer {
    std::string name;
    u64 entry = 0;   // __acle_se_NAME's address (the function's body); 0 none
    u64 veneer = 0;  // NAME's; 0 none
    bool sg = false;          // the veneer starts with SG
    bool in_stubs = false;    // in .gnu.sgstubs
    u64 ns_calls = 0;         // where the non-secure image calls it (its absolute symbol); 0 none
};

struct TzRange {
    u64 lo = 0, hi = 0;  // [lo, hi)
    std::string what;    // "flash", "RAM" ...
};

struct TzSau {
    int n = 0;
    u64 start = 0, end = 0;  // (end: the region's last byte, as SAU_INIT_END has it)
    bool nsc = false, enabled = false;
};

struct TzReport {
    std::vector<TzVeneer> veneers;
    std::vector<TzRange> secure, nonsecure;
    bool sau_known = false, sau_enable = false, sau_allns = false;
    std::vector<TzSau> sau;
    std::vector<std::string> problems;  // what is wrong (each a sentence)
};

// Whether an ELF is a secure image (it has entry functions).
bool tz_is_secure(const Elf& e);
// The SAU's set-up from a CMSIS partition header's text: false when it has none.
bool tz_sau(std::string_view header, TzReport* out);
// Whether `lo` up to `hi` (not in it) lies in the enabled regions that are
// non-secure callable, or in those that are not: in one, or in several that adjoin.
bool tz_covered(const TzReport& r, u64 lo, u64 hi, bool nsc);
// The two checked (ns null: the secure one alone); the header's SAU too
// when it has one.
TzReport tz_check(const Elf& secure, const Elf* ns, std::string_view header);
std::string tz_markdown(const TzReport& r, const std::string& secure_name, const std::string& ns_name, const std::string& header_name);

}  // namespace blit

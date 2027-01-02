#pragma once
// Two builds of a program, library, object file or archive compared (two of
// binfile.hpp's models, whatever their formats): the sections, symbols and
// libraries that came, went, changed size, or kept their size with other
// bytes. The one comparison there is: the inspector's Compare tab
// (bincompare.cpp), the hex diff's tables (hexdiff.cpp) and `blit --diff`'s
// report (elfdiff.cpp) each show what it says.
//
// A symbol whose bytes differ only in addresses that moved, because of code
// or data elsewhere, has not changed (binmoved.hpp). Pure: no window, no disk.
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "binfile.hpp"
#include "common.hpp"

namespace blit {

struct BinChange {
    enum Of : u8 { kSection, kSymbol, kLibrary } of = kSection;
    enum How : u8 { kNew, kGone, kSize, kBytes } how = kSize;  // (kBytes: of the same size, and not the same)
    std::string name;          // what it is matched by: symbol_key, bin_section_name
    std::string shown;         // a symbol's as a person writes it
    u64 before = 0, now = 0;   // (its size: those of one name added up; a library's 0)
    u32 was_at = ~0u, at = ~0u;  // its number in each file's list, the first of them (~0u: not there)
    bool loaded = true;        // a section's: it takes room in memory
    BinSymbol::Kind kind = BinSymbol::kLabel;  // a symbol's
    i64 grown() const { return static_cast<i64>(now) - static_cast<i64>(before); }
};

struct BinTotal {
    size_t count = 0;  // (those of one name are one)
    u64 bytes = 0;
};

struct BinDiff {
    std::vector<BinChange> changes;  // sections, then symbols, then libraries, each by name
    BinTotal sections_before, sections_now, symbols_before, symbols_now;
    size_t count(BinChange::Of of) const;
    size_t count(BinChange::Of of, BinChange::How how) const;
};

// `now` against `before`. Stopped, it is cut short: ask `stop` before using it.
BinDiff bin_diff(const BinFile& before, const BinFile& now, std::stop_token stop = {});

// What a symbol is matched by from one build to another: its name, and a
// local one's file too, "helper (uart.c)": two files' static helpers of one
// name are two symbols.
inline std::string symbol_key(std::string_view name, std::string_view local_file) {
    std::string key(name);
    if (!local_file.empty()) key.append(" (").append(local_file).append(")");
    return key;
}

// Bytes read as a program with sections and symbols (an ELF, a Mach-O, an
// archive); null when they are none, or damaged.
std::shared_ptr<const BinFile> bin_program(std::string_view bytes);

}  // namespace blit

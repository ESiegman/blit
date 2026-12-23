#pragma once
// Every byte of a program, library, object or archive given to what it is
// (a section, a source file, a symbol, a template it was made from), so
// that each way to add them up comes to the file's size and to what it
// takes in memory. What the binary inspector's Size tab shows beside the
// memory's regions (sizemap.hpp). Pure: the file and its debug information
// in, trees out.
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "binfile.hpp"
#include "common.hpp"
#include "sizemap.hpp"

namespace blit {

class DebugInfo;

// Its sections and what is between them are where its offsets say (an
// Intel HEX's are not: it is text).
bool bin_breaks(const BinFile& f);

// A run of the file, of memory, or of both, that is one thing's.
struct BinSpan {
    u64 file = 0, memory = 0;  // (bytes)
    u32 section = ~0u;         // (~0u: in none, `extent` says what it is)
    u32 extent = ~0u;          // of BinFile::extents (~0u with no section: between them)
    u32 symbol = ~0u;
    u32 source = 0;            // of BinSpans::sources (0: not known)
};
struct BinSpans {
    std::vector<BinSpan> spans;  // all of the file, in order; what is only in memory with its section
    std::vector<std::string> sources{""};
};
// `info`: its debug information, or null; `objects`: each symbol's object
// as the linker's map says it, or none (bin_map_objects), for those whose
// source is not known.
BinSpans bin_spans(const BinFile& f, const DebugInfo* info, const std::vector<std::string>& objects);

enum class BinBy : u8 { kRegion, kSection, kSource, kSymbol, kTemplate };

// The spans added up one way: the bytes in the file, and the same nodes with
// those in memory; and the symbol each node is (~0u: none).
struct BinTotals {
    std::shared_ptr<SizeTree> file, memory;
    std::vector<u32> symbol;
};
BinTotals bin_totals(const BinFile& f, const BinSpans& s, BinBy by);

// The template a symbol was made from, its arguments left out
// ("std::vector<…>" of "std::vector<int>::push_back(int&&)"), and its own
// name so ("std::vector<…>::push_back"); false: it is from none.
bool bin_template(std::string_view shown, std::string* of, std::string* name);

}  // namespace blit

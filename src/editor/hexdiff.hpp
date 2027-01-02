#pragma once
// Two files' bytes compared (milestone 24's hex diff): where they differ,
// found by anchors (blocks of the first file at even steps, looked for in
// the second with a rolling hash, each match grown back to where the bytes
// part), so that bytes put in or taken out do not make all that follows
// differ; and laid out as a text tab's lines: each change's rows of both
// files in hex and as text, what is the same between them folded to a line,
// for two programs, libraries, object files or archives, tables of the
// sections whose sizes changed and the symbols that changed (bindiff.hpp),
// and, for two ELF files, which section and function each change is in.
//
// Nothing here knows of the app: the tests and a worker thread call it.
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// How two files are compared (apphexdiff.cpp): as bytes, as notebooks, as
// PDFs (their text), or as lines.
enum : u8 { kDiffBytes, kDiffNotebook, kDiffPdf, kDiffText };

struct HexHunk {
    u64 a = 0, an = 0;  // (the first file's bytes from a, an of them)
    u64 b = 0, bn = 0;  // (the second's)
};

// The ranges where they differ, in order (none: the same). Empty too when
// stopped.
std::vector<HexHunk> hex_diff(std::string_view a, std::string_view b, std::stop_token stop = {});

struct HexDiffText {
    std::string text;
    std::vector<u32> off;   // (runs: from off[i] on, style[i]: 0 plain, 3 the accent, 4 quieter)
    std::vector<u8> style;
    std::vector<u64> hunk_lines;  // (each change's first line)
    std::string summary;          // (the tests': one line of what was found)
};

// Laid out (names: how the two are called on the lines). Stopped, it is cut short.
HexDiffText hex_diff_lay(std::string_view a, std::string_view b, const std::vector<HexHunk>& hunks, const std::string& name_a, const std::string& name_b, std::stop_token stop = {});

}  // namespace blit

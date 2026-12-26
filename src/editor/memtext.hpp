#pragma once
// A memory's contents as text, the files an HDL design's block RAM starts
// with: Verilog's $readmemh and $readmemb files (.mem, .hex: words, `@` and
// an address, comments, x and z digits) and Xilinx's .coe (a radix, then a
// vector). Read as words, each with its address and its place in the file;
// a word changed where it is written, so that the rest of the file (its
// comments, its layout, its digits' case) stays as it was; and a program's
// ELF made into such words, as wide as the memory. What a new form needs is
// a MemForm and its reader here. Pure: appbram.cpp shows them as rows,
// bram.cpp gives them to the tools that write a bitstream's block RAM.
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "textchange.hpp"

namespace blit {

class Elf;

enum class MemForm : u8 { kHex, kBinary, kCoe };

struct MemWord {
    u64 address = 0;    // counted in words
    u32 at = 0, len = 0;  // its digits in the file
    std::string value;  // its bytes, the high one first, as many as the memory's words have
    bool unknown = false;  // x or z among its digits (read as 0)
};

struct MemText {
    MemForm form = MemForm::kHex;
    u32 radix = 16;
    u32 bits = 0;  // of a word: the widest's digits (a decimal .coe: 8, 16, 32 or 64)
    std::vector<MemWord> words;  // in the file's order
    u32 bytes() const { return (bits + 7) / 8; }
};

// The most words read (a block RAM is far smaller).
inline constexpr size_t kMemMostWords = 1u << 22;

// The form a file is in, by its name and its text: a .coe; $readmemb's when
// every word has 16 digits or more, all of them 0, 1, x or z; else $readmemh's.
MemForm mem_form(std::string_view name, std::string_view text);
// False, and why ("line 3: ..."), when it is not a file of that form.
bool mem_read(std::string_view text, MemForm form, MemText* out, std::string* why);
// The files a Verilog source reads a memory from: $readmemh("...") and
// $readmemb("...") with the name written there, each once.
std::vector<std::string> mem_named(std::string_view source);

// The word as the file writes it, all its digits (a .coe's in its radix).
std::string mem_digits(const MemText& m, const std::string& value, bool upper = false);
// The changes that put the words typed (in the file's radix, or 0x and hex;
// several, one after another) in place of the file's from `index` on; one
// past the last adds them at the end. False, and why: a word that is no
// number or too wide, or an address the file does not have in between.
bool mem_change(const MemText& m, std::string_view text, size_t index, std::string_view typed, std::vector<TextChange>* changes, std::string* why);

// A memory's words from address 0 on, one a place, those the file leaves
// out 0; at least `words` of them. False, and why, when it is too large.
bool mem_dense(const MemText& m, size_t words, std::vector<std::string>* out, std::string* why);
// Words as a $readmemh file every tool reads: a word a line, no addresses or
// comments; with `at`, `@` and that address first.
std::string mem_hex(const std::vector<std::string>& words, u32 bits, std::optional<u64> at = {});
// Words a design is placed with to be found again: random, so that no two
// parts of the memory are alike (blocks of 256 words, which must differ).
std::vector<std::string> mem_random(u32 bits, size_t count, u64 seed);

// A program in words.
struct MemProgram {
    std::vector<std::string> words;
    u64 base = 0;   // the address its first word is at
    u64 used = 0;   // bytes of it the program has
    std::string left;  // what it loads elsewhere, in words ("" none)
};
// An ELF's loaded bytes (where they are stored: its physical addresses) as
// `count` words of `bits`, in its own byte order, from `base`: else the
// memory's own size rounded down to from the lowest of them. False, and why:
// it does not fit, or (with no base given) it loads bytes outside it.
bool mem_from_elf(const Elf& elf, u32 bits, size_t count, std::optional<u64> base, MemProgram* out, std::string* why);
// That base, for a memory of `size` bytes.
std::optional<u64> mem_base(const Elf& elf, u64 size);
// The whole of a program, for a memory whose size is not known: as many
// words as it takes from `base` (else from where a block RAM that holds it
// would start). False, and why: it loads bytes too far apart for one file.
bool mem_whole_elf(const Elf& elf, u32 bits, std::optional<u64> base, MemProgram* out, std::string* why);

// The words as rows: a heading and the columns' names, then a row a word
// (its number in the file, its address in bytes from `base`, the word, its
// bytes as text, its instructions), a line where addresses jump, and a last
// one that adds words. Coloured in runs (from off[i] on, style[i]: 3 the
// accent, 4 quieter).
struct MemRowsLook {
    std::string name, about;  // the file; and what else its heading says
    u64 base = 0;
    bool little = true;       // the low byte first in memory
    const std::map<u64, std::string>* code = nullptr;  // instructions by their addresses
    size_t most = 1u << 18;   // rows at most
};
struct MemRows {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<i64> words;  // each line's word (-1: none; the count: the line that adds)
};
MemRows mem_rows(const MemText& m, const MemRowsLook& look);
// Its bytes in memory's order, by runs of addresses from `base`.
std::vector<std::pair<u64, std::string>> mem_runs(const MemText& m, u64 base, bool little);

}  // namespace blit

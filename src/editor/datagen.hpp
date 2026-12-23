#pragma once
// Test data and lookup tables made from one line, a recipe:
//
//     table sin(2*pi*i/n) n=256 format=Q1.15 name=sine as=c
//     prbs7 n=32 format=u8 seed=0x7f as=mem
//     random n=64 format=i12 from=-100 to=100 seed=7 as=plain
//     uuid n=4 seed=7 name=ids as=c
//
// written as a C array, a Verilog $readmemh file or plain numbers. The same
// recipe makes the same data on every machine: the random numbers are blit's
// own arithmetic (splitmix64), not a library's. The data stands between a
// comment with its recipe and one that ends it, so that it is found again,
// made again and changed by its recipe. Pure: text in, text out;
// appdatagen.cpp asks for the recipe and puts the text in.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "numformat.hpp"
#include "textchange.hpp"

namespace blit {

enum class GenKind : u8 { kTable, kPrbs, kRandom, kUuid };
enum class GenAs : u8 { kC, kMem, kPlain };

struct GenRecipe {
    GenKind kind = GenKind::kTable;
    GenAs as = GenAs::kPlain;
    std::string text;     // as it is written again: with the seed and the form it was given
    std::string formula;  // kTable: of i (0, 1, 2 ...), n and x
    CalcValue x_from, x_to;
    bool x_closed = false;  // the last x is x_to itself
    u64 n = 0;
    NumFormat format;
    NumRound round = NumRound::kNearest;
    NumOverflow overflow = NumOverflow::kSaturate;
    u64 seed = 0;
    std::optional<CalcValue> from, to;  // kRandom
    u32 degree = 0;       // kPrbs: the shift register's bits,
    u64 taps = 0;         // those its next bit is the parity of,
    bool lsb_first = false, invert = false;  // and how its bits make words
    std::string name;     // the C array's, the file's
    int base = 10;
    std::optional<u64> at;  // kMem: the address the words start at
    bool note = true;     // the comments with the recipe
};

// The most values a recipe makes.
inline constexpr u64 kGenMost = 1u << 18;

// The recipe read. What it leaves out: the form is `as`; a seed, where it
// needs one, `fresh`. False, and why.
bool gen_parse(std::string_view recipe, GenAs as, u64 fresh, GenRecipe* out, std::string* why);

struct GenMade {
    std::string text;  // whole lines
    std::string said;  // "256 values of Q1.15, from -1 to 0.99997"
    u64 clipped = 0;   // values that did not fit in the format (`said` has it too)
};
// Its data as text. False, and why ("i = 0: not a number").
bool gen_make(const GenRecipe& r, GenMade* out, std::string* why);

// Data made before, in a text: its recipe, and the bytes from the start of
// the recipe's line to the end of the line that ends it (the recipe's own
// line, where none does: one written by hand).
struct GenBlock {
    u64 at = 0, to = 0;
    std::string recipe;
    GenAs as = GenAs::kPlain;  // what its comment says, where the recipe does not
    std::string indent;
};
// (`slashes`: the form a // comment stands for, kC or kMem: the file's.)
std::vector<GenBlock> gen_blocks(std::string_view text, GenAs slashes);
// Lines as they go in a text: indented, ended as its lines are.
std::string gen_placed(std::string_view lines, std::string_view indent, bool crlf);

// Every block of the text made again: the changes (none for one that is as
// it was). False, and why, at the first that cannot be.
struct GenAgain {
    std::vector<TextChange> changes;
    size_t blocks = 0;
    u64 clipped = 0;
};
bool gen_again(std::string_view text, GenAs slashes, bool crlf, u64 fresh, GenAgain* out, std::string* why);

// Recipes to start from: what each makes, and its line (`seed` in those that take one).
struct GenPreset {
    std::string title, recipe;
};
std::vector<GenPreset> gen_presets(u64 seed);

}  // namespace blit

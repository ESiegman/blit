#pragma once
// What a compiler made of each loop in a file: whether it does several steps
// at once (vectorized), how many, which steps are left over for one at a time
// (a tail), how many of its loads and stores are not aligned, or why it does
// one step at a time.
//
// The model is every compiler's. What one says is read by its LoopReporter:
// GCC's optimisation record or -fopt-info (its vectorizer's steps), and
// Clang's remarks with the IR it made (irllvm.cpp's reading of it). A new one
// is a row of loop_reporters(). Pure: text in, loops out.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "remarks.hpp"

namespace blit {

struct SourceLoop {
    enum Tail : u8 { kNotSaid, kNone, kSome };
    std::string file;      // as the compiler named it
    u32 line = 0, col = 0;
    std::string function;  // ("" not said)
    bool vectorized = false;
    // How many steps are done at once: `steps`, times what a register of the
    // machine it runs on has room for (`scaled`: SVE's, RVV's length is not
    // known here). 0: not said.
    u32 steps = 0;
    bool scaled = false;
    u32 bytes = 0;       // a vector's bytes (0: not said)
    // The steps after the last whole vector, done one at a time: kSome with
    // how many where the count is known, else at most how many (0: not known).
    Tail tail = kNotSaid;
    u32 left = 0, left_most = 0;
    u32 tail_steps = 0;  // some of what is left goes this many at once, in a second vector loop (0: none)
    u32 unaligned = 0;   // vector loads and stores of memory not known to start where a vector does
    bool copy = false;   // a copy that is not vectorized too, for when its arrays overlap (or it is short)
    std::string why;     // not vectorized: why not, as the compiler says it
    u32 why_line = 0;    // the line of the statement that is why (0: the loop's own)
    u32 copies = 1, slow = 0;  // loops the compiler made of this one (inlined, a template's); how many of them it did not vectorize
};

// The loops remarks are of, in the order of their places, each place once
// (parse_remarks with `steps`, so that GCC's say what is left over). Clang's
// alone never say it: its reporter reads the IR for that.
std::vector<SourceLoop> remark_loops(const std::vector<Remark>& all);

// Something worth marking: it is not vectorized, or not all of it is.
bool loop_marked(const SourceLoop& l);
// In words, for after its line: "8 at a time, the last 5 one by one, 2 unaligned accesses".
std::string loop_words(const SourceLoop& l);

// Leaves out the loops around another of these that are not vectorized
// themselves: a compiler says so of each, and it is the inner one that
// counts. `text` is the file's they are all of.
void drop_outer_loops(std::string_view text, std::vector<SourceLoop>* loops);

// The loops written in a text: each one's first line and last (from 1).
std::vector<std::pair<u32, u32>> source_loops(std::string_view text);

struct LoopReporter {
    std::string name;  // "GCC"
    bool (*makes)(std::string_view version);  // whether a compiler is this one, by its --version
    // A compile command (its outputs left out) made into one that writes the
    // report to its standard output.
    std::vector<std::string> (*command)(std::vector<std::string> compile);
    std::vector<SourceLoop> (*read)(std::string_view output);
};
const std::vector<LoopReporter>& loop_reporters();
const LoopReporter* loop_reporter(std::string_view version);  // null: no compiler known here

// The options a report is asked for with besides the file's own: a build that
// does not optimise (-O0, -Og, -O1 or nothing) says nothing about its loops,
// so it is asked what -O3 would make of them. "": the file's own.
std::string loop_level(const std::vector<std::string>& compile);

}  // namespace blit

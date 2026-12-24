#pragma once
// A shell pipeline read from a text (pure): the one the cursor is on, its
// steps, and of each whether it only reads, so that it may be run again as
// it is typed, or may write, start something or reach another machine, and
// waits to be told to run. What is not known to only read is taken to write
// (pipereads.cpp has the commands known). Run and shown by
// src/app/apppipeline.cpp, over pipepage.hpp.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct PipeStep {
    u64 from = 0, to = 0;     // its bytes in the text (the | after it not among them)
    std::string text;
    bool errors_too = false;  // (|& after it: what it writes as errors goes on to the next step)
    std::string writes;       // why it is run only when told to ("": it only reads)
};

struct PipeChain {
    u64 from = 0, to = 0;     // its bytes in the text
    std::string before;       // the `cd DIR &&` before it on its line, which each step is run after
    std::vector<PipeStep> steps;
    std::string wrong;        // why it cannot be run as it is ("" : it can): a quote not closed, nothing after a |
    size_t step_at(u64 at) const;  // the step a place in the text is in, or nearest
};

struct PipeReads {
    std::vector<std::string> also;  // commands the settings say only read
    bool git = true;                // git's reading commands do (not in a folder not trusted, whose settings may name programs)
};

// The pipeline at `at` (the outermost of more than one step; no steps:
// there is none), of a text of shell commands.
PipeChain pipe_chain_at(std::string_view text, u64 at, const PipeReads& reads = {});

// Why a step is run only when told to; "" for one that only reads.
std::string pipe_step_writes(std::string_view step, const PipeReads& reads = {});

// The shell a script names in its first line ("" for none blit runs steps in).
std::string pipe_shell(std::string_view text);

// ---- between the two files that read it

// A word of a command, its quotes taken off.
struct PipeWord {
    std::string text;
    bool quoted = false;   // (some of it was)
    bool named = false;    // has a $NAME in it
    bool unknown = false;  // has what only the shell can tell: $(...), ${...}, a pattern at its start, {a,b}
    std::string runs;      // why a command inside it may write
};

// What one simple command's words do ("" : only read).
std::string pipe_words_write(const std::vector<PipeWord>& words, const PipeReads& reads);

}  // namespace blit

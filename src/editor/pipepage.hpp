#pragma once
// A pipeline's steps run one at a time and shown (pure): the script that
// runs one step on what the step before it gave, on this machine or
// another, what that script says of it, which steps' results are still good
// after an edit, and the page with each step's output. The pipeline is
// read by pipechain.hpp; apppipeline.cpp runs it.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "pipechain.hpp"

namespace blit {

// A step as it was last run. What it gave is a file on the machine it ran
// on (`file`, in the pipeline's folder there), of which the start is here.
struct PipeResult {
    enum State : u8 { kDue, kWaits, kRuns, kDone };  // (kWaits: until it is told to run)
    State state = kDue;
    std::string step;        // what was run (pipe_key)
    std::string file, path;  // its output's file: its name, and in full there
    int status = 0;
    u64 bytes = 0, lines = 0, took_ns = 0;
    bool cut = false;    // it gave more than blit keeps
    bool late = false;   // it was stopped at the time limit
    bool stopped = false;  // by hand
    bool told = false;   // it was told to run (no time limit)
    std::string shown;   // its output's start
    std::string errors;  // what it wrote as errors, its start
    std::string failed;  // why it could not be run at all
};

inline constexpr u64 kPipeKept = 64u << 20;   // the most of a step's output that goes on
inline constexpr u64 kPipeShown = 128u << 10;  // the most of it that is shown

// What a step's result depends on besides the steps before it.
std::string pipe_key(const PipeChain& c, size_t step, std::string_view shell, std::string_view where);

// The results that stand for these steps: up to the first that differs.
// The rest are made anew: kDue, or kWaits for one that may write. `gone`:
// the files no longer wanted.
void pipe_keep(const PipeChain& c, std::string_view shell, std::string_view where, std::vector<PipeResult>* results, std::vector<std::string>* gone);

// Where a step is run: the pipelines' folder ("" : in the home folder's
// cache there), this one's in it, its shell ("" : bash, else sh).
struct PipePlace {
    std::string base, id, shell;
};
// The program that runs one step (sh and its arguments): `in`, the file of
// the step before ("" for the first), `out` its own; `gone` removed first.
std::vector<std::string> pipe_run_argv(const PipePlace& p, const PipeChain& c, size_t step, const std::string& in, const std::string& out, const std::vector<std::string>& gone);
// What a step stopped before its end had given, said the same way.
std::vector<std::string> pipe_look_argv(const PipePlace& p, const std::string& out);
// The pipeline's folder removed.
std::vector<std::string> pipe_clear_argv(const PipePlace& p);
// Their output read into a result (false: it is not theirs, and `failed` says why).
bool pipe_read_run(const std::string& out, const std::string& err, PipeResult* r);

// The page: each step with the start of its output, the chosen one's longer.
struct PipePage {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;     // (viewtext.hpp's)
    std::vector<int> step_of;  // each line's step (-1: none)
    std::vector<u32> heads;    // each step's first line
};
PipePage pipe_page(const PipeChain& c, const std::vector<PipeResult>& results, size_t chosen, const std::string& where);

}  // namespace blit

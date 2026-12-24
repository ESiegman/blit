#pragma once
// Live values in MATLAB and Octave code: what each line of a script, or of
// a function called as an example says, gave as it ran. Neither has a hook
// for each line that a program can use, so a copy of the file is run with
// calls put into it: after a statement that sets something, one that writes
// down what it set (blit_live, matlivehelper.cpp). Here is what makes that
// copy, line for line, and what reads what was written down.
//
//   matlive_read    a file's functions, and whether it is a script
//   matlive_plan    the copy to run, and which line each of its calls is of
//   matlive_values  what was written down, as the text beside each line
//
// Nothing here runs anything: text in, text out. The run is matliverun.hpp's.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A function of a file that a call can reach (not one nested in another): lines from 0.
struct MatliveFunction {
    std::string name;
    u32 line = 0, last = 0;
    std::vector<std::string> outs;  // what it gives, by name
    bool takes = false;             // it is given something
};

struct MatliveFile {
    bool script = false;     // it has statements outside its functions
    bool classdef = false;   // a class: neither
    std::vector<MatliveFunction> functions;
};
MatliveFile matlive_read(std::string_view text);
// The function a line is in (null: none).
const MatliveFunction* matlive_function_at(const MatliveFile& file, u32 line);
// Whether it is written as only Octave has it (# comments, endif, +=, do).
bool matlive_octave_only(std::string_view text);

struct MatliveAsk {
    std::string path;      // the file's (what mfilename says in the copy)
    std::string run_name;  // the copy's own name, without .m
    std::string function;  // the function called ("": the file is a script)
    std::string example;   // and its call
    bool octave = false;   // Octave runs it (it needs a script's functions before what calls them)
};

// The copy of a file to run, and what its calls are of.
struct MatlivePlan {
    std::string code;
    std::vector<i32> from;  // each of its lines: the file's, from 0 (-1: one of blit's)
    struct Slot {
        u32 line = 0;          // the file's
        bool returned = false; // what the function gave back
    };
    std::vector<Slot> slots;         // by a call's number, from 1 (slots[0] is none)
    std::vector<std::string> names;  // the names the code uses: which of a workspace's variables it may need
};
MatlivePlan matlive_plan(std::string_view text, const MatliveAsk& ask);

// What to show: beside each line what it set, one column for each pass.
struct MatliveValues {
    std::map<u32, std::string> values;
    std::string error;    // why it stopped ("": it ran to its end)
    u32 error_line = 0;
    bool slow = false;    // stopped for taking too long
    bool parse = false;   // not run at all: the code is not finished, or wrong
};
// `record`: what blit_live wrote down. A run stopped from outside ends
// without its last line, and is said to be slow, or with `gone` to have
// ended the program (an `exit`).
MatliveValues matlive_values(const MatlivePlan& plan, std::string_view record, bool gone = false);

// The helper the copy calls, which also answers what blit asks at the
// prompt: blit_live.m (matlivehelper.cpp).
std::string_view matlive_helper();

}  // namespace blit

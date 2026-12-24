#pragma once
// What C++ exceptions add to each function of an object file: the code that
// only runs once something is thrown (what a catch does, the destructors run
// on the way out, the throwing itself), its table of what to do where (the
// language's own, .gcc_except_table) and its entry in the table a stack is
// unwound by. All of it read from the object, so its sizes are the
// compiler's, whichever that is.
//
// The code is found by following it: what is reached from a landing pad and
// not from the function's start. A way an unwinder's table is written is a
// row of kUnwind (excost.cpp): .eh_frame, Arm's .ARM.exidx, Apple's
// __compact_unwind.
#include <string>
#include <utility>
#include <vector>

#include "binfile.hpp"
#include "common.hpp"
#include "objcode.hpp"

namespace blit {

class DebugInfo;

// Where an exception passing through a function lands in it.
struct LandingPad {
    u32 section = 0, line = 0;
    u64 at = 0;
    bool cleanup = false;              // destructors to run, and on it goes
    bool all = false;                  // catch (...)
    bool only = false;                 // an exception specification: anything else ends the program
    bool quits = false;                // it does nothing but end the program
    std::vector<std::string> catches;  // the types it catches
    std::vector<std::pair<u64, u64>> of;  // the code whose exceptions come here
};

struct FunctionCost {
    std::string name;  // demangled, a coroutine's parts by the coroutine's own ("read(int), its body")
    u32 section = 0, line = 0;
    u64 at = 0;
    std::string path;       // its source's ("" not known)
    u64 code = 0;           // all of its code, what is below too
    u64 landing = 0;        // reached only once something is thrown
    u64 throwing = 0;       // that can only end in a throw
    u64 table = 0;          // its part of the table of what to do where
    u64 unwind = 0;         // its entries in the unwinder's table
    std::vector<LandingPad> pads;
    std::vector<std::string> destroys, throws;  // the types destroyed on the way, and thrown here
    bool coroutine = false; // the body of one
    bool ends = false;      // an exception that gets here ends the program (noexcept)
    u64 added(bool unwind_stays) const { return landing + throwing + table + (unwind_stays ? 0 : unwind); }
};

struct ExceptionCost {
    std::vector<FunctionCost> functions;  // by section and address
    u64 shared = 0;         // the unwinder's table's own: no one function's
    std::string unwinder;   // the section it is in (".eh_frame"; "": none)
    std::string no_code;    // why `landing` and `throwing` are not known ("": they are)
};

// `info`: for the lines (null: none).
ExceptionCost exception_cost(const BinFile& f, const ObjectCode& code, const DebugInfo* info);
// Whether an object has anything of an unwinder's table for its functions.
bool object_unwinds(const BinFile& f);
// What a function has it for, in words: "catches Err (line 12); destroys Lock on the way; throws Err".
std::string exception_words(const FunctionCost& c);

}  // namespace blit

#pragma once
// An assembler for the teaching core (rvcore.hpp): RV32I as the GNU
// assembler and compilers write it, its usual short forms (li, la, mv, call,
// ret...), labels, and the directives that lay out data; and the custom
// instructions the project describes (custominsn.hpp), written by their
// syntax. What it cannot assemble is said at its line, and nothing is run.
// Pure: text in, the program's bytes out; no tool is called.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

class InsnBook;

inline constexpr u32 kRvText = 0x1000;    // where the instructions go,
inline constexpr u32 kRvData = 0x4000;    // the data after them,
inline constexpr u32 kRvMemory = 0x10000;  // and the memory's end, where the stack begins

struct RvFault {
    u32 line = 0;  // from 1
    std::string says;
};

struct RvProgram {
    std::string text, data;     // the bytes from kRvText and from kRvData on
    u32 entry = kRvText;        // _start, else main, else the first instruction
    std::vector<u32> lines;     // the line each word of `text` is from (from 1)
    std::vector<std::pair<std::string, u32>> labels;  // in the order of their addresses
    std::vector<RvFault> faults;                      // (with any, there is no program)
    std::string label(u32 at) const;                  // the first at this address ("": none)
    bool find(std::string_view name, u32* at) const;
};
RvProgram rv_assemble(std::string_view text, const InsnBook* book = nullptr);

// A number (0x1f, -3, 'A') or a label, more or less a number ("list + 4").
bool rv_value(std::string_view text, const RvProgram& p, i64* out, std::string* why);

}  // namespace blit

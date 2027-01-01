#pragma once
// An assembly file as it is written (by hand, or a compiler's test), read to
// be given to llvm-mca: its statements, each on its line; the block of them a
// line is in, from one label to the next; the instructions of some of its
// lines, with what in the file they need to be read (its macros, its symbols,
// .option, .intel_syntax); and the CPU it is for, told by its directives,
// registers and instructions. Only text: nothing is assembled or expanded
// (a .S file's #define is not).
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// What an assembly file is for, as far as its own text tells.
struct AsmTarget {
    std::string triple;  // ("": it does not tell)
    std::string name;    // what one calls it: "x86-64", "RISC-V (RV64)"
    std::string cpu;     // the one a .cpu names
    std::string attrs;   // the extensions to allow, where the target alone has few ("+m,+a")
    bool intel = false;  // x86 in Intel's syntax, with no directive that says so
    bool nasm = false;   // NASM's or MASM's: ; starts a comment, directives have no dot
};
AsmTarget asm_target(std::string_view text);

// The extensions in a RISC-V -march= or .attribute ("rv64gc_zba", "rv32i2p1_m2p0") as LLVM's features: "+m,+a,...".
std::string riscv_attrs(std::string_view isa);
// The target of an Arm microcontroller's core ("cortex-m4": thumbv7em-none-eabi).
std::string cortex_m_triple(std::string_view cpu);

struct AsmStatement {
    enum Kind : u8 {
        kLabel,
        kInstruction,
        kMode,    // says how what follows is read: a macro, a symbol's value, .option, .intel_syntax
        kAround,  // repeats or leaves out what is between it and its end: .rept, .if
        kOther,   // a directive the instructions do not need: .globl, .cfi_, data
    };
    u32 line = 0;      // from 0
    Kind kind = kOther;
    std::string text;  // without its comment
};
// (triple: what a comment starts with and whether ; is the end of a statement go by it.)
std::vector<AsmStatement> asm_statements(std::string_view text, std::string_view triple, bool nasm = false);

// The lines of the block that `line` is in, from its label to before the
// next one, both included; where it has no instruction, of the first after it that has.
std::pair<u32, u32> asm_block(std::span<const AsmStatement> all, u32 line);

// The instructions of the lines `from` to `to`, to be given an assembler.
struct AsmPiece {
    std::string input;
    std::vector<u32> line;  // for each line of `input`, the file's (from 0)
    u32 from = 0, to = 0;   // the first and the last with an instruction
    u32 count = 0;          // how many there are (0: none, and no input)
};
AsmPiece asm_piece(std::span<const AsmStatement> all, u32 from, u32 to);

}  // namespace blit

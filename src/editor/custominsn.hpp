#pragma once
// Custom instructions, described once (docs/hdl.md, "Custom instructions"):
// a project's .blit/instructions.json says each one's encoding, as an
// instruction set's manual draws it, and how it is written in assembly.
// From that come its place in every disassembly blit shows, the assembler
// macros and C functions that make it (insnheader.cpp), its uses in a
// program (insnuse.hpp), its cycles in a simulation (coretrace.hpp) and, if
// it says what each does, their part in the teaching core (rvcore.hpp).
//
// What differs by instruction set is data (custominsnsets.cpp: how long an
// instruction is, what its registers are called, what the assembler is
// given), and a project may describe another in the same file. Nothing here
// knows one by name, a window or the disk (but insn_book_of, which reads
// the project's file).
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// Bits of an instruction, some of them fixed ("0000001-----"): those `mask`
// has are `match`'s.
struct InsnBits {
    u32 bits = 0;
    u64 mask = 0, match = 0;
    bool takes(u64 word) const { return (word & mask) == match; }
};

// A register file: its registers' names, by number.
struct InsnRegisters {
    std::vector<std::string> names;
    std::vector<std::pair<std::string, u32>> also;  // (other names the assembler may be given)
    std::string type = "unsigned long", constraint = "r";  // C's
};

struct InsnSetRule {
    std::string id, title;  // "riscv", "RISC-V"
    u16 machine = 0;        // an ELF's e_machine
    // An instruction is made of units of so many bits, each in the
    // machine's byte order, the one that comes first in memory its highest
    // bits or its lowest; how many it has is told by the first.
    u32 unit = 32;
    bool first_high = false;
    std::vector<std::pair<InsnBits, u32>> lengths;  // (a first unit like this: so many bits; the first that fits)
    std::map<std::string, InsnRegisters> files;
    struct Field {
        std::string file;
        bool written = false;
    };
    std::map<std::string, Field> fields;        // the operands' usual names: "rd" is an x register, written
    std::map<u32, std::string> directives;      // by its bits, what gives the assembler one: ".insn 4, {value}"
    std::vector<std::pair<InsnBits, std::string>> spaces;  // where the set leaves room for them
    std::string defined;                        // what C's preprocessor defines for it: "__riscv"

    u32 bits_at(u32 first_unit) const;
    // The instruction at `at` in bytes: how many bits it has (0: not all there).
    u32 read(std::string_view bytes, size_t at, bool little, u64* word) const;
};

struct InsnOperand {
    enum Kind : u8 { kRegister, kUnsigned, kSigned, kPcRelative, kNamed };
    struct Piece {
        u32 at = 0, width = 0, from = 0;  // the instruction's bits from `at` are its own from `from`
    };
    std::string name;
    Kind kind = kUnsigned;
    std::string file;                // a register's
    std::vector<std::string> names;  // kNamed's, by value
    u32 scale = 1;                   // its value is so many times what the bits say,
    i64 plus = 0;                    // and this more
    bool read = true, written = false;
    std::vector<Piece> pieces;       // as the encoding has them
    u32 width = 0;

    u64 bits_of(u64 word) const;     // its bits, put together
    i64 value(u64 word) const;       // what they stand for
};

// What an instruction does, for the teaching core to run it (rvcore.hpp):
// the file's "model", which only the project can say.
struct InsnModel {
    bool there = false;
    std::string gives;  // the written register's new value, an expression of the operands (calc.hpp; "": it writes none)
    u32 cycles = 1;     // the cycles it computes for
};

struct CustomInsn {
    const InsnSetRule* set = nullptr;
    std::string name;      // "fir.step"
    std::string syntax;    // "fir.step {rd}, {rs1}, {rs2}"
    std::string encoding;  // as written
    std::string says;      // what it does, in the project's words
    InsnModel model;       // and as an expression
    InsnBits is;
    std::vector<InsnOperand> operands;  // in the syntax's order, then those it does not name
    u32 line = 0;                       // where the file describes it, from 1

    const InsnOperand* operand(std::string_view n) const;
    // It in assembly, as it is at `pc` ("fir.step a0, a1, a2").
    std::string text(u64 word, u64 pc) const;
};

struct InsnFault {
    u32 line = 0;  // in the file, from 1
    bool error = true;  // (else it is worth a look: outside the room the set leaves)
    std::string says;
};

// Where a simulation shows instructions (coretrace.hpp reads them): the
// file's "watch".
struct InsnWatchText {
    std::string name{}, clock{}, insn{}, pc{}, start{}, start_id{}, done{}, done_id{}, retired{}, enters{}, unless{};
};

class InsnBook {
public:
    InsnBook();
    // A project's description. False when nothing could be read (faults
    // says why); one instruction that is wrong is left out, and said.
    bool read(const std::string& text);

    const std::vector<CustomInsn>& insns() const { return insns_; }
    const std::vector<InsnFault>& faults() const { return faults_; }
    const std::vector<InsnWatchText>& watches() const { return watches_; }
    const std::string& header() const { return header_; }  // the C and assembly header's path, from the project ("": none asked for)
    const std::vector<std::shared_ptr<const InsnSetRule>>& sets() const { return sets_; }
    const InsnSetRule* set_of(u16 machine) const;  // (null: none known)

    // The description a word fits (the narrowest, where one is a case of
    // another); null: none.
    const CustomInsn* find(u16 machine, u64 word, u32 bits) const;
    // The same of a word a simulation's signal has, whose length is not
    // said (machine 0: any set the project describes one of).
    const CustomInsn* find(u16 machine, u64 word) const;
    // The one whose bytes these start with, and the word they are.
    const CustomInsn* find(u16 machine, bool little, std::string_view bytes, u64* word) const;

private:
    std::vector<std::shared_ptr<const InsnSetRule>> sets_;
    std::vector<CustomInsn> insns_;
    std::vector<u32> order_;  // (the narrowest first)
    std::vector<InsnFault> faults_;
    std::vector<InsnWatchText> watches_;
    std::string header_;
};

inline constexpr std::string_view kInsnFile = ".blit/instructions.json";

// The instruction sets blit describes (custominsnsets.cpp), as JSON like a
// project's own.
extern const char* const kInsnSets;

// "0000001 ----- 11": false where it is not that.
bool insn_bits(std::string_view pattern, InsnBits* out);

// A project's description, read again when its file has changed (null: it
// has none).
std::shared_ptr<const InsnBook> insn_book_of(const std::string& root);

// An objdump's output with the custom instructions in it said as they are
// described, in place of what it made of them; `bytes_at` gives the bytes
// from an address on (8 are enough). changed: their addresses.
std::string insn_disassembly(const InsnBook& book, u16 machine, bool little, std::string_view out, const std::function<std::string_view(u64)>& bytes_at, std::vector<u64>* changed = nullptr);

// What a C or assembly source includes to use them: macros for the
// assembler, and a function (a macro, where an operand is a constant) each
// for C (insnheader.cpp).
std::string insn_header(const InsnBook& book);

// A description to begin with, for a program of that machine (0: not known).
std::string insn_first_text(u16 machine);

}  // namespace blit

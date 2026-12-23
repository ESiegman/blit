#pragma once
// Instructions with no program file around them: the words of a memory
// (memtext.hpp) disassembled. Bytes are given to the toolchain's objdump as
// a small ELF made here, its machine, byte order and attributes those of
// the program's own ELF (or of a processor chosen from a list), so that any
// objdump (binutils' for that machine, llvm-objdump) reads them as it reads
// that program, and nothing here knows an instruction set. Pure: the
// command is run by appbram.cpp.
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

class Elf;

// A processor, as an ELF says it.
struct CodeKind {
    std::string name;  // "RISC-V 32-bit"
    u16 machine = 0;   // e_machine
    bool wide = false, little = true;
    bool thumb = false;  // an Arm's 16-bit instruction set (its ELF marks where it starts)
    u32 flags = 0;       // e_flags
    std::string attributes_name, attributes;  // the section that says its extensions (.riscv.attributes, .ARM.attributes), as the program's ELF has it
    bool known() const { return machine != 0; }
};
// The processor of a program.
CodeKind code_kind_of(const Elf& elf);
// Those offered where there is no program (a table: another is a row).
const std::vector<CodeKind>& code_kinds();
// The objdumps to look for, in order: the machine's cross binutils, then
// llvm-objdump and the system's own.
std::vector<std::string> objdumps_for(u16 machine);

// The ELF: each run of bytes, in the order memory has them, in a section
// where it is.
std::string code_elf(const CodeKind& kind, const std::vector<std::pair<u64, std::string>>& runs);
// The command that disassembles it, by the first of those objdumps there is.
std::string code_command(const CodeKind& kind, const std::string& file);
// Its output: each address's instruction ("addi a0,a0,1").
std::map<u64, std::string> code_lines(std::string_view out);

}  // namespace blit

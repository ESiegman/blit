#pragma once
// Where a built program uses the project's custom instructions
// (custominsn.hpp): its code gone through an instruction at a time, by the
// lengths its instruction set's description says, each function (and each
// stretch the assembler marked as code or data) taken from its start.
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "custominsn.hpp"

namespace blit {

class AddrSource;
class Elf;

struct InsnUse {
    u32 insn = 0;  // InsnBook::insns()'s
    u64 addr = 0, word = 0;
    u32 section = 0;       // (an object file's all start at 0)
    std::string function;  // "" not known
    u64 into = 0;          // how far into it
    std::string path;      // its source, where the program says ("" not)
    u32 line = 0;
};

struct InsnUses {
    std::vector<InsnUse> uses;  // by section and address
    u64 count = 0;              // the program's instructions, all of them
    std::string why;            // nothing was looked through, and why
};

InsnUses insn_uses(const InsnBook& book, const Elf& elf, const AddrSource* source);

// A program's code by address, for a simulation that says where it is but
// not what it runs ("" where it has none).
std::string_view insn_code_at(const Elf& elf, u64 addr);

// A built program, here or on another machine, for a worker (null, and why).
std::shared_ptr<const Elf> insn_program(const std::string& path, std::stop_token stop, std::string* why);

}  // namespace blit

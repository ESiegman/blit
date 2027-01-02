#pragma once
// RV32I's instructions, for the teaching core (rvcore.hpp): a table of each
// one's name, form and fixed bits, by which a word is read, said in assembly,
// split into its fields, and made by the assembler (rvasm.hpp). From "The
// RISC-V Instruction Set Manual, Volume I", chapter 2; no extension is here.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "bitfields.hpp"
#include "common.hpp"

namespace blit {

// Where a word has its operands (the manual's "instruction formats"; kShift:
// I with a shift's 5 bits, kFence and kAlone: none that this core looks at).
enum class RvForm : u8 { kR, kI, kShift, kS, kB, kU, kJ, kFence, kAlone };
enum class RvDoes : u8 { kAlu, kLoad, kStore, kBranch, kJump, kJumpTo, kFence, kCall, kBreak };

struct RvOp {
    const char* name;
    RvForm form;
    RvDoes does;
    u32 match, mask;
};
const std::vector<RvOp>& rv_ops();

// A word as one of them (op null: it is none).
struct RvInsn {
    const RvOp* op = nullptr;
    u8 rd = 0, rs1 = 0, rs2 = 0;  // (0 where the form has none: x0, that holds 0)
    i32 imm = 0;
    bool reads_rs1() const { return op && op->form != RvForm::kU && op->form != RvForm::kJ && op->form != RvForm::kFence && op->form != RvForm::kAlone; }
    bool reads_rs2() const { return op && (op->form == RvForm::kR || op->form == RvForm::kS || op->form == RvForm::kB); }
    bool writes_rd() const { return op && op->form != RvForm::kS && op->form != RvForm::kB && op->form != RvForm::kFence && op->form != RvForm::kAlone; }
};
RvInsn rv_read(u32 word);
// The word of one (imm: a branch's or a jump's from its own address, lui's
// and auipc's the whole value). It has to fit: rv_fits.
u32 rv_word(const RvOp& op, u32 rd, u32 rs1, u32 rs2, i32 imm);
bool rv_fits(const RvOp& op, i64 imm, std::string* why);

// The registers' names, by number, as the calling convention has them
// ("a0"), and the number of a name ("a0", "x10", "fp"; -1: none).
const char* rv_register(u32 n);
int rv_register_of(std::string_view name);

// A word in assembly; `label` gives an address's name ("": none).
std::string rv_text(u32 word, u32 pc, const std::function<std::string(u32)>& label);
// Its fields, the highest first, as the manual draws its form (none for a
// word that is no instruction here).
std::vector<BitField> rv_fields(u32 word);
// What a word that is none of these is, as far as it tells: whose it is.
std::string rv_unknown(u32 word);

}  // namespace blit

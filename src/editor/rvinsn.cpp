#include "rvinsn.hpp"

#include <algorithm>
#include <array>
#include <iterator>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr u32 kOpcode = 0x7f, kFunct3 = 0x707f, kFunct7 = 0xfe00707f;

u32 bits(u32 word, u32 at, u32 width) { return word >> at & ((1u << width) - 1); }

i32 signed_bits(u32 v, u32 width) { return static_cast<i32>(v << (32 - width)) >> (32 - width); }

constexpr std::array<const char*, 32> kNames = {"zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0", "a1", "a2", "a3", "a4", "a5",
                                                "a6",   "a7", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"};

// The immediate's bits of each form that scatters them: (from the word's, how
// many, to the value's).
struct Piece {
    u32 at, width, to;
};
constexpr Piece kStore[] = {{25, 7, 5}, {7, 5, 0}};
constexpr Piece kBranch[] = {{31, 1, 12}, {7, 1, 11}, {25, 6, 5}, {8, 4, 1}};
constexpr Piece kJump[] = {{31, 1, 20}, {12, 8, 12}, {20, 1, 11}, {21, 10, 1}};

template <size_t N>
u32 gather(u32 word, const Piece (&pieces)[N]) {
    u32 v = 0;
    for (const Piece& p : pieces) v |= bits(word, p.at, p.width) << p.to;
    return v;
}

template <size_t N>
u32 scatter(u32 v, const Piece (&pieces)[N]) {
    u32 word = 0;
    for (const Piece& p : pieces) word |= bits(v, p.to, p.width) << p.at;
    return word;
}

}  // namespace

const std::vector<RvOp>& rv_ops() {
    using enum RvForm;
    using D = RvDoes;
    static const std::vector<RvOp> kOps = {
        {"lui", kU, D::kAlu, 0x37, kOpcode},
        {"auipc", kU, D::kAlu, 0x17, kOpcode},
        {"jal", kJ, D::kJump, 0x6f, kOpcode},
        {"jalr", kI, D::kJumpTo, 0x67, kFunct3},
        {"beq", kB, D::kBranch, 0x0063, kFunct3},
        {"bne", kB, D::kBranch, 0x1063, kFunct3},
        {"blt", kB, D::kBranch, 0x4063, kFunct3},
        {"bge", kB, D::kBranch, 0x5063, kFunct3},
        {"bltu", kB, D::kBranch, 0x6063, kFunct3},
        {"bgeu", kB, D::kBranch, 0x7063, kFunct3},
        {"lb", kI, D::kLoad, 0x0003, kFunct3},
        {"lh", kI, D::kLoad, 0x1003, kFunct3},
        {"lw", kI, D::kLoad, 0x2003, kFunct3},
        {"lbu", kI, D::kLoad, 0x4003, kFunct3},
        {"lhu", kI, D::kLoad, 0x5003, kFunct3},
        {"sb", kS, D::kStore, 0x0023, kFunct3},
        {"sh", kS, D::kStore, 0x1023, kFunct3},
        {"sw", kS, D::kStore, 0x2023, kFunct3},
        {"addi", kI, D::kAlu, 0x0013, kFunct3},
        {"slti", kI, D::kAlu, 0x2013, kFunct3},
        {"sltiu", kI, D::kAlu, 0x3013, kFunct3},
        {"xori", kI, D::kAlu, 0x4013, kFunct3},
        {"ori", kI, D::kAlu, 0x6013, kFunct3},
        {"andi", kI, D::kAlu, 0x7013, kFunct3},
        {"slli", kShift, D::kAlu, 0x00001013, kFunct7},
        {"srli", kShift, D::kAlu, 0x00005013, kFunct7},
        {"srai", kShift, D::kAlu, 0x40005013, kFunct7},
        {"add", kR, D::kAlu, 0x00000033, kFunct7},
        {"sub", kR, D::kAlu, 0x40000033, kFunct7},
        {"sll", kR, D::kAlu, 0x00001033, kFunct7},
        {"slt", kR, D::kAlu, 0x00002033, kFunct7},
        {"sltu", kR, D::kAlu, 0x00003033, kFunct7},
        {"xor", kR, D::kAlu, 0x00004033, kFunct7},
        {"srl", kR, D::kAlu, 0x00005033, kFunct7},
        {"sra", kR, D::kAlu, 0x40005033, kFunct7},
        {"or", kR, D::kAlu, 0x00006033, kFunct7},
        {"and", kR, D::kAlu, 0x00007033, kFunct7},
        {"fence", RvForm::kFence, D::kFence, 0x000f, kFunct3},
        {"ecall", kAlone, D::kCall, 0x00000073, ~0u},
        {"ebreak", kAlone, D::kBreak, 0x00100073, ~0u},
    };
    return kOps;
}

RvInsn rv_read(u32 word) {
    RvInsn i;
    const std::vector<RvOp>& all = rv_ops();
    const auto op = std::ranges::find_if(all, [&](const RvOp& o) { return (word & o.mask) == o.match; });
    if (op == all.end()) return i;
    i.op = &*op;
    if (i.writes_rd()) i.rd = static_cast<u8>(bits(word, 7, 5));
    if (i.reads_rs1()) i.rs1 = static_cast<u8>(bits(word, 15, 5));
    if (i.reads_rs2()) i.rs2 = static_cast<u8>(bits(word, 20, 5));
    switch (op->form) {
        case RvForm::kI: i.imm = signed_bits(bits(word, 20, 12), 12); break;
        case RvForm::kShift: i.imm = static_cast<i32>(bits(word, 20, 5)); break;
        case RvForm::kS: i.imm = signed_bits(gather(word, kStore), 12); break;
        case RvForm::kB: i.imm = signed_bits(gather(word, kBranch), 13); break;
        case RvForm::kU: i.imm = static_cast<i32>(word & 0xfffff000u); break;
        case RvForm::kJ: i.imm = signed_bits(gather(word, kJump), 21); break;
        case RvForm::kR:
        case RvForm::kFence:
        case RvForm::kAlone: break;
    }
    return i;
}

u32 rv_word(const RvOp& op, u32 rd, u32 rs1, u32 rs2, i32 imm) {
    const u32 v = static_cast<u32>(imm);
    switch (op.form) {
        case RvForm::kR: return op.match | rd << 7 | rs1 << 15 | rs2 << 20;
        case RvForm::kI: return op.match | rd << 7 | rs1 << 15 | bits(v, 0, 12) << 20;
        case RvForm::kShift: return op.match | rd << 7 | rs1 << 15 | bits(v, 0, 5) << 20;
        case RvForm::kS: return op.match | rs1 << 15 | rs2 << 20 | scatter(v, kStore);
        case RvForm::kB: return op.match | rs1 << 15 | rs2 << 20 | scatter(v, kBranch);
        case RvForm::kU: return op.match | rd << 7 | (v & 0xfffff000u);
        case RvForm::kJ: return op.match | rd << 7 | scatter(v, kJump);
        case RvForm::kFence: return op.match | bits(v, 0, 12) << 20;
        case RvForm::kAlone: break;
    }
    return op.match;
}

bool rv_fits(const RvOp& op, i64 imm, std::string* why) {
    i64 low = 0, high = 0;
    u32 each = 1;
    switch (op.form) {
        case RvForm::kI:
        case RvForm::kS: low = -2048, high = 2047; break;
        case RvForm::kShift: high = 31; break;
        case RvForm::kB: low = -4096, high = 4094, each = 4; break;
        case RvForm::kJ: low = -1048576, high = 1048574, each = 4; break;
        case RvForm::kR:
        case RvForm::kU:
        case RvForm::kFence:
        case RvForm::kAlone: return true;
    }
    const std::string name = op.name;
    if (imm < low || imm > high) return *why = each > 1 ? name + " reaches " + std::to_string(high + 2) + " bytes either way: this is " + std::to_string(imm) + " away" : name + " takes " + std::to_string(low) + " to " + std::to_string(high) + ", not " + std::to_string(imm), false;
    if (imm % each) return *why = name + " goes to an instruction's address, a multiple of 4", false;
    return true;
}

const char* rv_register(u32 n) { return n < kNames.size() ? kNames[n] : "?"; }

int rv_register_of(std::string_view name) {
    if (name == "fp") return 8;
    for (size_t i = 0; i < kNames.size(); ++i)
        if (name == kNames[i] || (name.starts_with('x') && name.substr(1) == std::to_string(i))) return static_cast<int>(i);
    return -1;
}

std::string rv_text(u32 word, u32 pc, const std::function<std::string(u32)>& label) {
    const RvInsn i = rv_read(word);
    if (!i.op) return ".word " + hex_u64(word, 8);
    const std::string d = rv_register(i.rd), a = rv_register(i.rs1), b = rv_register(i.rs2), n = std::to_string(i.imm);
    const auto to = [&] {
        const u32 at = pc + static_cast<u32>(i.imm);
        const std::string name = label ? label(at) : std::string();
        return name.empty() ? hex_u64(at) : name;
    };
    std::string name = i.op->name;
    // (The short names the manual has for some of them, as a disassembler says them.)
    if (word == 0x13) return "nop";
    if (word == 0x8067) return "ret";
    if (name == "addi" && !i.rs1) return "li " + d + ", " + n;
    if (name == "addi" && !i.imm) return "mv " + d + ", " + a;
    name += ' ';
    switch (i.op->form) {
        case RvForm::kR: return name + d + ", " + a + ", " + b;
        case RvForm::kI: return i.op->does == RvDoes::kAlu ? name + d + ", " + a + ", " + n : name + d + ", " + n + "(" + a + ")";
        case RvForm::kShift: return name + d + ", " + a + ", " + n;
        case RvForm::kS: return name + b + ", " + n + "(" + a + ")";
        case RvForm::kB: return name + a + ", " + b + ", " + to();
        case RvForm::kU: return name + d + ", " + hex_u64(word >> 12);
        case RvForm::kJ: return i.rd == 0 ? "j " + to() : name + d + ", " + to();
        case RvForm::kFence:
        case RvForm::kAlone: break;
    }
    return i.op->name;
}

std::vector<BitField> rv_fields(u32 word) {
    const RvInsn i = rv_read(word);
    if (!i.op) return {};
    struct Row {
        const char* name;
        u32 lsb, width;
    };
    static constexpr Row kROf[] = {{"funct7", 25, 7}, {"rs2", 20, 5}, {"rs1", 15, 5}, {"funct3", 12, 3}, {"rd", 7, 5}, {"opcode", 0, 7}};
    static constexpr Row kIOf[] = {{"imm[11:0]", 20, 12}, {"rs1", 15, 5}, {"funct3", 12, 3}, {"rd", 7, 5}, {"opcode", 0, 7}};
    static constexpr Row kShiftOf[] = {{"funct7", 25, 7}, {"shamt", 20, 5}, {"rs1", 15, 5}, {"funct3", 12, 3}, {"rd", 7, 5}, {"opcode", 0, 7}};
    static constexpr Row kSOf[] = {{"imm[11:5]", 25, 7}, {"rs2", 20, 5}, {"rs1", 15, 5}, {"funct3", 12, 3}, {"imm[4:0]", 7, 5}, {"opcode", 0, 7}};
    static constexpr Row kBOf[] = {{"imm[12|10:5]", 25, 7}, {"rs2", 20, 5}, {"rs1", 15, 5}, {"funct3", 12, 3}, {"imm[4:1|11]", 7, 5}, {"opcode", 0, 7}};
    static constexpr Row kUOf[] = {{"imm[31:12]", 12, 20}, {"rd", 7, 5}, {"opcode", 0, 7}};
    static constexpr Row kJOf[] = {{"imm[20|10:1|11|19:12]", 12, 20}, {"rd", 7, 5}, {"opcode", 0, 7}};
    std::vector<BitField> out;
    const auto take = [&](const auto& rows) {
        for (const Row& r : rows) {
            BitField f;
            f.name = r.name, f.lsb = r.lsb, f.width = r.width;
            out.push_back(std::move(f));
        }
    };
    switch (i.op->form) {
        case RvForm::kR: take(kROf); break;
        case RvForm::kI:
        case RvForm::kFence:
        case RvForm::kAlone: take(kIOf); break;
        case RvForm::kShift: take(kShiftOf); break;
        case RvForm::kS: take(kSOf); break;
        case RvForm::kB: take(kBOf); break;
        case RvForm::kU: take(kUOf); break;
        case RvForm::kJ: take(kJOf); break;
    }
    return out;
}

std::string rv_unknown(u32 word) {
    if (!word) return "a word of zeros, which is no instruction of any RISC-V";
    if ((word & 3) != 3) return "a 16-bit instruction (the C extension's)";
    const u32 opcode = word & 0x7f, funct3 = bits(word, 12, 3), funct7 = word >> 25;
    switch (opcode) {
        case 0x33: return funct7 == 1 ? "the M extension's (multiply, divide)" : "an extension's";
        case 0x2f: return "the A extension's (atomic)";
        case 0x07:
        case 0x27:
        case 0x43:
        case 0x47:
        case 0x4b:
        case 0x4f:
        case 0x53: return "an F, D or V extension's";
        case 0x73: return funct3 ? "the Zicsr extension's (control registers)" : "the privileged architecture's";
        case 0x0f: return funct3 == 1 ? "the Zifencei extension's" : "an extension's";
        case 0x0b:
        case 0x2b:
        case 0x5b:
        case 0x7b: return "in the room left for custom instructions, and no model of the project's has it";
        case 0x1b:
        case 0x3b: return "RV64I's";
        default: return "an extension's, or no instruction";
    }
}

}  // namespace blit

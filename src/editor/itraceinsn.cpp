// The instruction sets an instruction trace is followed through
// (itrace.hpp): of each instruction, how long it is and where it may go.
#include <bit>

#include "itrace.hpp"

namespace blit {

namespace {

u32 half(std::string_view b, size_t at) { return static_cast<u8>(b[at]) | static_cast<u32>(static_cast<u8>(b[at + 1])) << 8; }
// The low `bits` bits of v, their highest the sign.
i64 signed_of(u64 v, u32 bits) { return static_cast<i64>(v << (64 - bits)) >> (64 - bits); }

void jump(Insn* o, Insn::Kind kind, u64 pc, i64 by) { o->kind = kind, o->target = pc + static_cast<u64>(by); }

// Arm's Thumb (T32), as the Armv6-M to Armv8.1-M manuals encode it.
bool thumb(std::string_view b, size_t at, u64 pc, u32, Insn* o) {
    if (at + 2 > b.size()) return false;
    const u32 h = half(b, at);
    o->size = 2;
    if (h >> 11 < 0x1D) {
        const u32 cond = h >> 8 & 15;
        if (h >> 12 == 0xD && cond < 14) jump(o, Insn::kBranch, pc + 4, signed_of(h & 0xFF, 8) * 2);         // B<c>
        else if (h >> 8 == 0xDF) o->kind = Insn::kTrap;                                                       // SVC
        else if (h >> 11 == 0x1C) jump(o, Insn::kJump, pc + 4, signed_of(h & 0x7FF, 11) * 2);                 // B
        else if ((h & 0xF500) == 0xB100) jump(o, Insn::kBranch, pc + 4, (h >> 2 & 0x3E) | (h >> 3 & 0x40));   // CBZ, CBNZ
        else if (h >> 8 == 0x47) o->kind = Insn::kIndirect, o->call = h & 0x80, o->ret = !o->call && (h >> 3 & 15) == 14;  // BX, BLX
        else if (h >> 8 == 0xBD) o->kind = Insn::kIndirect, o->ret = true;                                    // POP {..., PC}
        else if ((h & 0xFF87) == 0x4687) o->kind = Insn::kIndirect, o->ret = (h >> 3 & 15) == 14;             // MOV PC, Rm
        else if ((h & 0xFF87) == 0x4487) o->kind = Insn::kIndirect;                                           // ADD PC, Rm
        else if (h >> 8 == 0xBF && (h & 15)) o->covers = static_cast<u8>(4 - std::countr_zero(h & 15));       // IT
        return true;
    }
    if (at + 4 > b.size()) return false;
    const u32 l = half(b, at + 2);
    o->size = 4;
    const u32 s = h >> 10 & 1, j1 = l >> 13 & 1, j2 = l >> 11 & 1;
    if ((h & 0xF800) == 0xF000 && (l & 0x8000)) {
        // Armv8.1-M's loops: WLS, WLSTP forward; LE, LETP back.
        const i64 by = static_cast<i64>((l & 0x7FE) << 1 | (l >> 10 & 2));
        if ((l & 0xF001) == 0xC001) {
            if (h == 0xF02F) return jump(o, Insn::kJump, pc + 4, -by), true;                       // LE, uncounted
            if (h == 0xF00F || h == 0xF01F) return jump(o, Insn::kBranch, pc + 4, -by), true;      // LE LR, LETP
            if ((h & 0xFFF0) == 0xF040 || (h & 0xFFC0) == 0xF000) return jump(o, Insn::kBranch, pc + 4, by), true;  // WLS, WLSTP
        }
        const u64 wide = static_cast<u64>(s) << 24 | static_cast<u64>((j1 ^ s ^ 1) & 1) << 23 | static_cast<u64>((j2 ^ s ^ 1) & 1) << 22 | static_cast<u64>(h & 0x3FF) << 12 | static_cast<u64>(l & 0x7FF) << 1;
        if ((l & 0xD000) == 0xD000) return jump(o, Insn::kJump, pc + 4, signed_of(wide, 25)), o->call = true, true;  // BL
        if ((l & 0xD000) == 0x9000) return jump(o, Insn::kJump, pc + 4, signed_of(wide, 25)), true;                   // B.W
        if ((l & 0xD000) == 0x8000 && (h >> 7 & 7) != 7) {                                                            // B<c>.W
            const u64 near = static_cast<u64>(s) << 20 | static_cast<u64>(j2) << 19 | static_cast<u64>(j1) << 18 | static_cast<u64>(h & 0x3F) << 12 | static_cast<u64>(l & 0x7FF) << 1;
            return jump(o, Insn::kBranch, pc + 4, signed_of(near, 21)), true;
        }
        if (h == 0xF3BF && (l & 0xFFF0) == 0x8F60) o->kind = Insn::kBarrier;                       // ISB
        if ((h & 0xFFF0) == 0xF3D0 && (l & 0xFF00) == 0x8F00) o->kind = Insn::kLeave;              // SUBS PC, LR, #n
        return true;
    }
    if ((h & 0xFE50) == 0xE810 && (l & 0x8000)) o->kind = Insn::kIndirect, o->ret = (h & 0xF) == 13;                      // LDM ..., PC (POP.W: from SP)
    else if ((h & 0xFF70) == 0xF850 && l >> 12 == 15) o->kind = Insn::kIndirect, o->ret = (h & 0xF) == 13 && (l & 0x900) == 0x900;  // LDR PC (from SP, after it: a pop)
    else if ((h & 0xFFF0) == 0xE8D0 && (l & 0xFFE0) == 0xF000) o->kind = Insn::kIndirect;                                 // TBB, TBH
    return true;
}

// RISC-V, 32 and 64 bits, with the compressed instructions and those that
// push and pop (Zcmp, Zcmt), as the ISA manual encodes them.
bool riscv(std::string_view b, size_t at, u64 pc, u32 flags, Insn* o) {
    if (at + 2 > b.size()) return false;
    const u32 h = half(b, at);
    const bool wide = flags & ItImage::kWide;
    auto link = [](u32 r) { return r == 1 || r == 5; };
    if ((h & 3) != 3) {
        o->size = 2;
        const u32 f = h >> 13, op = h & 3;
        if (op == 1 && (f == 5 || (f == 1 && !wide))) {  // C.J, C.JAL
            const u32 imm = (h >> 1 & 0x800) | (h >> 7 & 0x10) | (h >> 1 & 0x300) | (h << 2 & 0x400) | (h >> 1 & 0x40) | (h << 1 & 0x80) | (h >> 2 & 0xE) | (h << 3 & 0x20);
            jump(o, Insn::kJump, pc, signed_of(imm, 12)), o->call = f == 1;
        } else if (op == 1 && f >= 6) {  // C.BEQZ, C.BNEZ
            const u32 imm = (h >> 4 & 0x100) | (h >> 7 & 0x18) | (h << 1 & 0xC0) | (h >> 2 & 6) | (h << 3 & 0x20);
            jump(o, Insn::kBranch, pc, signed_of(imm, 9));
        } else if (op == 2 && f == 4 && !(h >> 2 & 31)) {  // C.JR, C.JALR, C.EBREAK
            const u32 rs = h >> 7 & 31;
            if (!rs) o->kind = h >> 12 & 1 ? Insn::kTrap : Insn::kPlain;
            else o->kind = Insn::kIndirect, o->call = h >> 12 & 1, o->ret = !o->call && link(rs);
        } else if (op == 2 && f == 5 && (flags & ItImage::kPushPop)) {
            if ((h >> 8 & 31) == 0x1E || (h >> 8 & 31) == 0x1C) o->kind = Insn::kIndirect, o->ret = true;  // CM.POPRET, CM.POPRETZ
            else if ((h >> 10 & 7) == 0) o->kind = Insn::kIndirect, o->call = (h >> 2 & 0xFF) >= 32;       // CM.JT, CM.JALT
        }
        return true;
    }
    if (at + 4 > b.size()) return false;
    o->size = 4;
    const u32 w = h | half(b, at + 2) << 16, rd = w >> 7 & 31, rs = w >> 15 & 31;
    switch (w & 0x7F) {
        case 0x6F: {  // JAL
            const u32 imm = (w >> 11 & 0x100000) | (w & 0xFF000) | (w >> 9 & 0x800) | (w >> 20 & 0x7FE);
            jump(o, Insn::kJump, pc, signed_of(imm, 21)), o->call = link(rd);
            break;
        }
        case 0x67:  // JALR
            o->kind = Insn::kIndirect, o->call = link(rd), o->ret = !o->call && link(rs);
            if (!rs) jump(o, Insn::kJump, 0, signed_of(w >> 20, 12));
            break;
        case 0x63: {  // BEQ and the rest
            const u32 imm = (w >> 19 & 0x1000) | (w << 4 & 0x800) | (w >> 20 & 0x7E0) | (w >> 7 & 0x1E);
            jump(o, Insn::kBranch, pc, signed_of(imm, 13));
            break;
        }
        case 0x73:
            if (w == 0x00000073 || w == 0x00100073) o->kind = Insn::kTrap;  // ECALL, EBREAK
            else if (w == 0x30200073 || w == 0x10200073 || w == 0x00200073 || w == 0x7B200073 || w == 0x70200073) o->kind = Insn::kLeave;  // MRET, SRET, URET, DRET, MNRET
            break;
        default: break;
    }
    return true;
}

constexpr InsnSet kSets[] = {{"Arm Thumb", 40, thumb}, {"RISC-V", 243, riscv}};

}  // namespace

const InsnSet* insn_set(u16 machine) {
    for (const InsnSet& s : kSets)
        if (s.machine == machine) return &s;
    return nullptr;
}

}  // namespace blit

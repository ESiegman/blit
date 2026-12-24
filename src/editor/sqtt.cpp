// AMD's thread traces (sqtt.hpp): each generation's tokens as rows of a
// table, read by one reader. A row says which low bits name the token, how
// long it is, and where its time and its fields are.
#include "sqtt.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <deque>
#include <vector>

namespace blit {

namespace {

using K = SqttToken::Kind;
using U = SqttOp::Unit;

struct Bits {
    u8 at = 0, n = 0;
    u64 of(u64 v) const { return n ? v >> at & (~u64{0} >> (64 - n)) : 0; }
};

struct Shape {
    K kind = K::kOther;
    u8 bits = 0, code = 0;  // the low bits that name it
    u8 nibbles = 1;         // its length, in 4 bits
    Bits time{};            // since the token before
    Bits wave{}, simd{}, sa{}, cu{}, op{}, mask{}, reg{}, value{};
    // What its time needs besides: a mark has none, a short one is 4 more, a
    // clock's is the time itself.
    enum How : u8 { kPlain, kMayMark, kPlusFour, kAbsolute, kResets } how = kPlain;
    u8 mark = 0;  // (kMayMark: the bit that says so, unless bit 8 is set)
};

struct Shapes {
    std::vector<Shape> rows;
    u8 clocks = 1;  // of one step of time
    std::array<u8, 256> by_byte{};
    explicit Shapes(std::vector<Shape> r, u8 per = 1) : rows(std::move(r)), clocks(per) {
        for (size_t b = 0; b < 256; ++b) {
            int best = -1;
            for (size_t i = 0; i < rows.size(); ++i)
                if ((b & ((1u << rows[i].bits) - 1)) == rows[i].code && (best < 0 || rows[i].bits > rows[static_cast<size_t>(best)].bits)) best = static_cast<int>(i);
            by_byte[b] = static_cast<u8>(best < 0 ? 255 : best);
        }
    }
};

// gfx11 (`four` false) and gfx12.
std::vector<Shape> rdna(bool four) {
    const u8 w = four ? 4 : 3;  // (the WGP's bits)
    return {
        {.kind = K::kVector, .bits = 3, .code = 0b011, .nibbles = 3, .time = {3, 3}, .wave = {7, 5}},
        {.bits = 4, .code = 0b1111, .nibbles = 2, .time = {4, 2}},  // a memory unit busy
        {.bits = 4, .code = 0b1110, .nibbles = 2, .time = {4, 2}},  // an arithmetic unit busy
        {.kind = K::kImmediate, .bits = 4, .code = 0b1101, .nibbles = 3, .time = {4, 3}, .wave = {7, 5}},
        {.kind = K::kImmediate, .bits = 5, .code = 0b00100, .nibbles = 6, .time = {5, 3}, .mask = {8, 16}},
        {.bits = 5, .code = 0b10100, .nibbles = 6, .time = {5, 3}},  // waves ready
        {.bits = 7, .code = 0b0100001, .nibbles = static_cast<u8>(four ? 18 : 16), .time = {8, 3}},
        {.kind = K::kWaveEnd, .bits = 5, .code = 0b10101, .nibbles = 5, .time = {5, 3}, .wave = {15, 5}, .simd = {9, 2}, .sa = {8, 1}, .cu = {11, w}},
        {.kind = K::kWaveStart, .bits = 5, .code = 0b01100, .nibbles = 8, .time = {5, 2}, .wave = {static_cast<u8>(four ? 15 : 13), 5}, .simd = {8, 2}, .sa = {7, 1}, .cu = {10, w}},
        {.bits = 5, .code = 0b11100, .nibbles = static_cast<u8>(four ? 10 : 12), .time = {5, 2}},
        {.bits = 5, .code = 0b00101, .nibbles = static_cast<u8>(four ? 6 : 5), .time = {5, 3}},
        {.bits = 5, .code = 0b00110, .nibbles = static_cast<u8>(four ? 14 : 13), .time = {static_cast<u8>(four ? 7 : 5), 3}},
        {.bits = 5, .code = 0b10110, .nibbles = static_cast<u8>(four ? 8 : 7), .time = {static_cast<u8>(four ? 7 : 5), 3}},  // counters
        {.bits = 7, .code = 0b0110001, .nibbles = 12, .time = {7, 2}},
        {.bits = 4, .code = 0b1000, .nibbles = 2, .time = {4, 4}, .how = Shape::kPlusFour},
        {.bits = 4, .code = 0b0000, .nibbles = 1},
        {.bits = 7, .code = 0b1010001, .nibbles = 6, .time = {7, 9}},
        {.bits = 8, .code = 0b01100001, .nibbles = 6, .time = {8, 3}},
        {.bits = 8, .code = 0b11100001, .nibbles = 8, .time = {8, 3}},
        {.kind = K::kRegister, .bits = 4, .code = 0b1001, .nibbles = 16, .time = {4, 3}, .reg = {16, 16}, .value = {32, 32}},
        {.bits = 7, .code = 0b1110001, .nibbles = 16, .time = {7, 3}},
        {.bits = 7, .code = 0b0000001, .nibbles = static_cast<u8>(four ? 16 : 12), .time = {12, static_cast<u8>(four ? 52 : 36)}, .how = Shape::kMayMark, .mark = static_cast<u8>(four ? 7 : 9)},
        {.kind = K::kHeader, .bits = 7, .code = 0b0010001, .nibbles = 16, .simd = {13, 2}, .op = {7, 6}},
        {.kind = K::kInst, .bits = 3, .code = 0b010, .nibbles = 5, .time = {static_cast<u8>(four ? 3 : 4), 3}, .wave = {static_cast<u8>(four ? 7 : 8), 5}, .op = {static_cast<u8>(four ? 12 : 13), static_cast<u8>(four ? 8 : 7)}},
    };
}

// gfx9's, and the MI series': four bits name each of them.
std::vector<Shape> gfx9() {
    const Bits step{4, 1}, wave{10, 4}, simd{14, 2}, cu{6, 4}, sh{5, 1};
    return {
        {.bits = 4, .code = 0, .nibbles = 4, .time = {4, 8}, .op = {13, 3}, .how = Shape::kResets},
        {.kind = K::kClock, .bits = 4, .code = 1, .nibbles = 16, .how = Shape::kAbsolute},
        {.kind = K::kRegister, .bits = 4, .code = 2, .nibbles = 16, .time = step, .reg = {16, 16}, .value = {32, 32}},
        {.kind = K::kWaveStart, .bits = 4, .code = 3, .nibbles = 8, .time = step, .wave = wave, .simd = simd, .sa = sh, .cu = cu},
        {.bits = 4, .code = 4, .nibbles = 4, .time = step},
        {.bits = 4, .code = 5, .nibbles = 12, .time = step},  // (a compute register: 7 bits of its number)
        {.kind = K::kWaveEnd, .bits = 4, .code = 6, .nibbles = 4, .time = step, .wave = wave, .simd = simd, .sa = sh, .cu = cu},
        {.bits = 4, .code = 7, .nibbles = 4, .time = step},
        {.bits = 4, .code = 8, .nibbles = 4, .time = step},
        {.bits = 4, .code = 9, .nibbles = 4, .time = step},
        {.kind = K::kInst, .bits = 4, .code = 10, .nibbles = 4, .time = step, .wave = {5, 4}, .simd = {9, 2}, .op = {11, 5}},
        {.bits = 4, .code = 11, .nibbles = 16, .time = step},
        {.bits = 4, .code = 12, .nibbles = 12, .time = step},
        {.kind = K::kIssue, .bits = 4, .code = 13, .nibbles = 8, .time = step, .simd = {5, 2}, .mask = {8, 20}},
        {.bits = 4, .code = 14, .nibbles = 16, .time = step},
        {.bits = 4, .code = 15, .nibbles = 12, .time = step},
    };
}

SqttOp in_range(u16 op, u16 from, U unit, u8 clocks, bool other = false) { return {unit, static_cast<u8>(clocks + (op - from)), other}; }

// What both of the newer ones say alike.
bool op_both(u16 op, SqttOp* out) {
    switch (op) {
        case 0x00: case 0x72: *out = {U::kScalar, 1, false}; return true;
        case 0x01: *out = {U::kScalarMemory, 1, false}; return true;
        case 0x03: case 0x04: case 0x05: *out = {U::kBranch, 1, false}; return true;
        case 0x09: *out = {U::kMessage, 1, false}; return true;
        case 0x0b: case 0x0e: *out = {U::kVector, 4, false}; return true;
        case 0x0d: *out = {U::kVector, 2, false}; return true;
        case 0x0f: *out = {U::kVector, 16, false}; return true;
        case 0x12: case 0x73: *out = {U::kVector, 1, false}; return true;
        case 0x13: *out = {U::kBarrier, 1, false}; return true;
        default: break;
    }
    if (op >= 0x1c && op <= 0x20) return *out = in_range(op, 0x1c, U::kFlat, 2), true;
    if (op >= 0x21 && op <= 0x22) return *out = in_range(op, 0x21, U::kMemory, 1), true;
    if (op == 0x29) return *out = {U::kLocal, 1, false}, true;
    if (op >= 0x2a && op <= 0x2e) return *out = in_range(op, 0x2a, U::kLocal, 1), true;
    if (op >= 0x50 && op <= 0x54) return *out = in_range(op, 0x50, U::kLocal, 1, true), true;
    if (op >= 0x55 && op <= 0x59) return *out = in_range(op, 0x55, U::kFlat, 2, true), true;
    return false;
}

SqttOp op_gfx11(u16 op) {
    SqttOp o;
    if (op_both(op, &o)) return o;
    if (op >= 0x24 && op <= 0x28) return in_range(op, 0x24, U::kMemory, 2);
    if (op >= 0x5a && op <= 0x66) return in_range(op, 0x5a, U::kMemory, 1, true);
    return {};
}

SqttOp op_gfx12(u16 op) {
    SqttOp o;
    if (op_both(op, &o)) return o;
    switch (op) {
        case 0x02: return {U::kScalarMemory, 1, false};
        case 0x07: return {U::kScalar, 1, false};
        case 0x6e: case 0x6f: return {U::kLocal, 1, false};
        case 0x74: return {U::kVector, 2, false};
        case 0x77: return {U::kLocal, 6, true};
        case 0x78: return {U::kLocal, 10, true};
        case 0x7a: case 0x8a: return {U::kBarrier, 1, false};
        case 0x8c: return {U::kVector, 8, false};
        case 0x8d: return {U::kVector, 16, false};
        case 0x8e: return {U::kVector, 32, false};
        case 0x8f: return {U::kVector, 64, false};
        case 0x98: return {U::kScalar, 3, false};
        case 0x9b: return {U::kScalar, 2, false};
        case 0x9c: return {U::kScalar, 5, false};
        default: break;
    }
    if (op >= 0x23 && op <= 0x28) return in_range(op, 0x23, U::kMemory, 1);
    if (op >= 0x2f && op <= 0x30) return in_range(op, 0x2f, U::kMemory, 1);
    if (op >= 0x31 && op <= 0x36) return in_range(op, 0x31, U::kMemory, 1);
    if (op >= 0xbc && op <= 0xdd) return in_range(op, 0xbc, U::kMemory, 1, true);
    return {};
}

SqttOp op_gfx9(u16 op) {
    switch (op) {
        case 0: case 16: return {U::kScalarMemory, 4, false};
        case 1: case 17: return {U::kScalar, 4, false};
        case 2: case 3: return {U::kMemory, 4, false};
        case 4: case 14: return {U::kFlat, 4, false};
        case 6: return {U::kLocal, 4, false};
        case 7: case 12: case 13: return {U::kBranch, 4, false};
        case 15: return {U::kMessage, 4, false};
        case 18: return {U::kVector, 8, false};
        default: return {U::kVector, 4, false};
    }
}

const Shapes& shapes_gfx9() {
    static const Shapes s(gfx9(), 4);
    return s;
}
const Shapes& shapes_gfx11() {
    static const Shapes s(rdna(false));
    return s;
}
const Shapes& shapes_gfx12() {
    static const Shapes s(rdna(true));
    return s;
}

struct Version {
    u32 number;
    std::string_view said;
};
constexpr Version kVersions[] = {{5, "2.2 (gfx8)"}, {6, "2.3 (gfx9)"}, {7, "2.4 (gfx10, RDNA 1 and 2)"}, {11, "3.2 (gfx11, RDNA 3)"}, {12, "3.3 (gfx12, RDNA 4)"}};

}  // namespace

std::string_view sqtt_unit(SqttOp::Unit u) {
    constexpr std::string_view kNames[] = {"scalar", "scalar memory", "vector", "memory", "flat memory", "local memory", "branch", "message", "barrier"};
    return u < SqttOp::kUnits ? kNames[u] : "";
}

const SqttLayout* sqtt_layout(u32 version) {
    static const SqttLayout k9{"gfx9", "CU", op_gfx9, &shapes_gfx9()}, k11{"gfx11", "WGP", op_gfx11, &shapes_gfx11()}, k12{"gfx12", "WGP", op_gfx12, &shapes_gfx12()};
    return version == 6 ? &k9 : version == 11 ? &k11 : version == 12 ? &k12 : nullptr;
}

std::string sqtt_version_name(u32 version) {
    for (const Version& v : kVersions)
        if (v.number == version) return std::string(v.said);
    return "number " + std::to_string(version);
}

u64 sqtt_read(std::string_view bytes, const SqttLayout& layout, const std::function<void(const SqttToken&)>& each) {
    const auto& s = *static_cast<const Shapes*>(layout.shapes);
    const u64 end = bytes.size() * 2;  // (in 4 bits)
    const auto at = [&](u64 nibble) {
        u64 v = 0;
        const size_t from = static_cast<size_t>(nibble / 2);
        std::memcpy(&v, bytes.data() + from, std::min<size_t>(8, bytes.size() - from));
        if (nibble & 1) {
            v >>= 4;
            if (from + 8 < bytes.size()) v |= static_cast<u64>(static_cast<u8>(bytes[from + 8]) & 15) << 60;
        }
        return v;
    };
    u64 time = 0, unknown = 0;
    // A clock started again: what comes until the next whole time is only
    // known from there back.
    std::deque<SqttToken> held;
    bool based = false;
    u64 base = 0;
    const auto let_go = [&] {
        for (const SqttToken& t : held) each(t);
        held.clear();
    };
    bool first = true;
    for (u64 pos = 0; pos < end;) {
        const u64 v = at(pos);
        const u8 row = s.by_byte[v & 255];
        if (row == 255) {
            ++unknown, ++pos;
            continue;
        }
        const Shape& p = s.rows[row];
        if (pos + p.nibbles > end) break;
        pos += p.nibbles;
        u64 step = p.time.of(v) * s.clocks;
        SqttToken t;
        t.kind = p.kind;
        switch (p.how) {
            case Shape::kPlain: break;
            case Shape::kMayMark:
                if ((v >> p.mark & 1) && !(v >> 8 & 1)) step = 0;
                break;
            case Shape::kPlusFour: step += 4; break;
            case Shape::kResets:
                if (p.op.of(v) == 1) t.kind = K::kReset;
                break;
            case Shape::kAbsolute:
                step = 0;
                if ((v >> 4 & 0xfff) == 0) {
                    const u64 now = v >> 16;
                    if (!held.empty()) time = held.front().time;
                    if (!based) base = now - time, based = true;
                    else time = ((now - base) & ~u64{3}) - 4;
                    if (!held.empty()) {
                        const u64 by = time - held.front().time;
                        for (SqttToken& h : held) h.time += by;
                        time = held.back().time;
                        let_go();
                    }
                }
                break;
        }
        time += step;
        t.time = time;
        t.wave = static_cast<u8>(p.wave.of(v)), t.simd = static_cast<u8>(p.simd.of(v)), t.sa = static_cast<u8>(p.sa.of(v)), t.cu = static_cast<u8>(p.cu.of(v));
        t.op = static_cast<u16>(p.op.of(v)), t.mask = static_cast<u32>(p.mask.of(v)), t.reg = static_cast<u32>(p.reg.of(v)), t.value = static_cast<u32>(p.value.of(v));
        if (t.kind == K::kImmediate && !p.mask.n) t.mask = 1u << t.wave;
        // (The stream says which of the two it is written in, whatever its file does.)
        if (first && t.kind == K::kHeader && (t.op == 3 || t.op == 4)) {
            const SqttLayout* const other = sqtt_layout(t.op == 3 ? 11 : 12);
            if (other != &layout && s.clocks == 1) return sqtt_read(bytes, *other, each);
        }
        first = false;
        if (t.kind == K::kReset) let_go();
        if (t.kind == K::kReset || !held.empty()) held.push_back(t);
        else each(t);
    }
    let_go();
    return unknown * 4;
}

}  // namespace blit

#pragma once
// AMD's thread traces read (sqtt.cpp): what a GPU's shader engine wrote as
// it ran, a stream of tokens of a few bits each: a wave started, an
// instruction issued, a register written, and the time since the token
// before. Which bits say what is a table a generation, so that another is
// another table. (What the tokens are: tinygrad's reading of them, MIT.)
#include <functional>
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

struct SqttToken {
    enum Kind : u8 {
        kOther,
        kWaveStart,  // sa, cu, simd, wave
        kWaveEnd,    // the same
        kInst,       // simd, wave, op
        kVector,     // a vector instruction of the plain kind: wave
        kImmediate,  // instructions that need no unit (a wait, a branch hint): mask, a bit a wave
        kIssue,      // (gfx9) simd, mask: two bits a wave, 1 held back, 2 issued, 3 one that needs no unit
        kRegister,   // reg, value
        kHeader,     // op: the layout, simd: the one whose instructions are traced
        kReset,      // the clock was
        kClock,      // the time itself was said
    };
    Kind kind = kOther;
    u8 sa = 0, cu = 0, simd = 0, wave = 0;
    u16 op = 0;
    u32 mask = 0, reg = 0, value = 0;
    u64 time = 0;  // clocks, from the stream's start
};

// What an instruction's op says it is.
struct SqttOp {
    enum Unit : u8 { kScalar, kScalarMemory, kVector, kMemory, kFlat, kLocal, kBranch, kMessage, kBarrier, kUnits };
    Unit unit = kVector;
    u8 clocks = 1;       // it takes its unit
    bool other = false;  // (on a SIMD whose instructions are not traced: of no wave)
};
std::string_view sqtt_unit(SqttOp::Unit u);  // "vector", "memory"

struct SqttLayout {
    std::string_view name;  // "gfx11 (RDNA 3)"
    std::string_view compute_unit;  // "WGP", "CU"
    SqttOp (*op)(u16);
    const void* shapes;     // (sqtt.cpp's own)
};
// The one a trace's version says ("2.3", an RGP file's description of the
// stream: its two numbers), null for one not read here.
const SqttLayout* sqtt_layout(u32 version);
std::string sqtt_version_name(u32 version);  // "2.4 (gfx10)"

// The stream's tokens, in order. How many bits were none it knows.
u64 sqtt_read(std::string_view bytes, const SqttLayout& layout, const std::function<void(const SqttToken&)>& each);

}  // namespace blit

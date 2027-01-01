#pragma once
// A CPU's vector registers as lanes of a chosen type. Which registers there
// are, and how wide, is the target's to say: gdb and lldb both have it from
// the target description (a running process's, a simulator's, a board's),
// so nothing here knows an architecture by name. A register is its bytes as
// they are in memory; a lane is as many of them as the chosen type takes.
// Text in, text out: the debugger is asked elsewhere (appdebugdata.cpp).
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "viewtext.hpp"

namespace blit {

struct VecReg {
    std::string name;
    std::string bytes;  // lane 0's first
};
struct VecRegs {
    bool big = false;  // (each lane's first byte is its highest)
    std::vector<VecReg> regs;
};

// What gdb is to run (its Python, as its DAP needs it) for the registers
// whose type in the target description is made of lanes, in the frame
// chosen; and its answer read. False: why.
std::string vec_gdb_python();
bool vec_read_gdb(std::string_view said, VecRegs* out, std::string* why);

// lldb's: `register read --all` (a vector register is bytes in braces), and
// the program counter in hex and as bytes, which together tell the byte order.
inline constexpr const char* kVecLldbAll = "register read --all";
inline constexpr const char* kVecLldbHex = "register read --format hex pc";
inline constexpr const char* kVecLldbBytes = "register read --format bytes pc";
bool vec_read_lldb(std::string_view all, std::string_view pc_hex, std::string_view pc_bytes, VecRegs* out, std::string* why);

// Registers of one name and one width, numbered ("v0" to "v31"). Several
// banks can be of the same registers (the low half of a wider one's, by a
// name of its own): the widest are first
// (one alone after the banks of several; a wide bank's low parts last).
struct VecBank {
    std::string name;  // "v0-v31"
    std::string prefix;
    size_t size = 0;           // bytes shown (a register may have more: its low part)
    std::vector<size_t> regs;  // in VecRegs::regs
};
std::vector<VecBank> vec_banks(const VecRegs& r);

struct LaneType {
    const char* name;  // "f32"
    const char* what;  // "floats"
    size_t size;       // bytes
    char kind;         // f float, b bfloat, i signed, u unsigned, x hex
};
std::span<const LaneType> lane_types();
const LaneType* lane_type(std::string_view name);  // (null: no such type)
// The types whose lanes fill a register of `size` bytes, as they are chosen
// from: "f32 · 8 lanes of floats".
std::vector<const LaneType*> lane_types_for(size_t size);
std::string lane_type_words(const LaneType& t, size_t size);
std::string lane_text(const LaneType& t, std::string_view bytes, bool big);  // one lane's

// The tab: a bank's registers as rows, their lanes as columns; those whose
// value is not what it was in `before` (the last stop's, by the register's
// name) in the accent. `where`: whose they are ("main, worker 2").
// `cells`: where each lane's value is in the text.
struct VecCell {
    u32 from = 0, to = 0;
    size_t reg = 0, lane = 0;  // (reg: in VecRegs::regs)
};
void vec_text(ViewText* out, const VecRegs& r, const VecBank& bank, const LaneType& t, const std::map<std::string, std::string>& before, const std::string& where,
              std::vector<VecCell>* cells = nullptr);

}  // namespace blit

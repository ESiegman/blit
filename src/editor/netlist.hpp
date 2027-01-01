#pragma once
// A yosys netlist (`write_json -compat-int`), as the schematic draws it:
// each module's ports, cells and named nets, connections as bit numbers
// (a number for a bit of a net, else a constant: 0, 1, x or z), and the
// `src` places (`file.sv:12.5-12.20`) that lead back to the source. Read on
// a worker; nothing here knows how it is drawn.
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common.hpp"

namespace blit {

// A bit: a net's (2 and up, as yosys numbers them), or a constant.
inline constexpr i64 kBit0 = -1, kBit1 = -2, kBitX = -3, kBitZ = -4;

enum class NlDir : u8 { kIn, kOut, kInOut };

struct NlPort {
    std::string name;
    NlDir dir = NlDir::kIn;
    std::vector<i64> bits;  // (its least significant first)
    bool upto = false, is_signed = false;
    i64 offset = 0;
};

struct NlConn {
    std::string port;       // the cell's pin ("A", "Y", "CLK", a submodule's port)
    NlDir dir = NlDir::kIn;
    std::vector<i64> bits;
};

struct NlCell {
    std::string name;       // ("u_rx", or yosys's own "$top.sv:59$ternary$11")
    std::string type;       // "$mux", "$dff", a submodule's module name
    bool hidden = false;    // a name yosys made up (hide_name, or one starting with $)
    std::string src;
    std::vector<std::pair<std::string, std::string>> params;  // as written: numbers as decimal, else as the JSON's string
    std::vector<NlConn> conns;
    std::map<std::string, std::string> attrs;  // the rest of its attributes (an $fsm's enum_value_01 = "START")
    bool submodule = false; // its type is a module of the netlist (else a yosys cell or a blackbox)
};

struct NlNet {
    std::string name;
    bool hidden = false;
    std::vector<i64> bits;
    std::string src;
    std::map<std::string, std::string> attrs;  // the rest of its attributes (enum_value_00 = "IDLE", wiretype, ...)
};

struct NlModule {
    std::string name;       // as yosys names it ("$paramod\counter\W=s32'...")
    std::string shown;      // as the source does, its parameters after it ("counter #(W=8)")
    std::string src;
    bool top = false;
    bool blackbox = false;
    std::vector<NlPort> ports;
    std::vector<NlCell> cells;
    std::vector<NlNet> nets;
    const NlNet* net_of(i64 bit) const;  // the named net with this bit (one shown before one hidden; null: none)
};

// A module's net_of, looked up rather than looked for: for what asks it of
// many bits (the module's nets not to change while it is used).
class NlNets {
public:
    explicit NlNets(const NlModule& m);
    const NlNet* of(i64 bit) const {
        const auto it = by_bit_.find(bit);
        return it == by_bit_.end() ? nullptr : it->second;
    }

private:
    std::unordered_map<i64, const NlNet*> by_bit_;
};

struct Netlist {
    std::string creator;
    std::vector<NlModule> modules;
    const NlModule* find(std::string_view name) const;  // by yosys's name, or as shown
};

bool netlist_parse(std::string json, Netlist* out, std::string* why);

// A src attribute ("top.sv:59.18-59.57", several joined by |): the first
// place's file, line and column (from 1).
bool netlist_src(std::string_view src, std::string* file, u32* line, u32* col);

// A cell's src attribute with its statement's place alone: of several joined
// by |, the one that covers the most, and of equals the first. yosys after
// 0.72 puts where a register was declared before the block that sets it.
std::string_view netlist_statement(std::string_view src);

// A parameter's value as written in the source: yosys writes a 32-bit
// binary string for an integer ("00000000000000000000000000001000" is 8).
std::string netlist_param_text(std::string_view value);

}  // namespace blit

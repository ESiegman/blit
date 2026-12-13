#pragma once
// A state machine yosys found in a module (its fsm_detect and fsm_extract
// passes: an $fsm cell in the netlist, netlist.hpp), read back: its states
// by the names of the enum the state signal is (yosys keeps them as
// enum_value_<code> attributes), the reset state, and each transition with
// the condition on the inputs it depends on, an input yosys made (a
// comparison) named by its expression in the source. The input that sends
// every state to the reset state is the reset, drawn as where it starts.
// fsm_mermaid writes it as a Mermaid state diagram, which blit draws
// (flowchart.cpp).
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "netlist.hpp"

namespace blit {

struct FsmState {
    std::string name;  // the enum's ("IDLE"), else its code ("S01")
    std::string code;  // its bits, most significant first ("01")
};

struct FsmTrans {
    int from = 0, to = 0;  // (in states)
    std::string cond;      // "!rx", "n == 3'd7", "rx & !go"; empty: always
};

struct Fsm {
    std::string module;      // as yosys names it
    std::string signal;      // the state register's name ("state")
    std::string src;         // its declaration's place
    std::vector<FsmState> states;
    int reset = 0;           // the reset state
    std::string reset_input; // the input that goes to it from every state ("rst"), if there is one
    std::vector<FsmTrans> trans;  // each pair of states once (their conditions joined), loops left out
};

// The state machines in a module, each $fsm cell's. `source` gives the text
// of a src place ("top.sv:31.24-31.33"), for a condition yosys made from an
// expression ("" if it cannot be read: the cell's type is said instead).
std::vector<Fsm> fsm_from_netlist(const NlModule& m, const std::function<std::string(const std::string& src)>& source);

// Names for states that have only their codes (a front end that keeps no
// enum names: yosys-slang), from the source: the type the state signal is
// declared with (`decl`, the declaration's line) and that type's
// `typedef enum ... { A, B = 2'b10, C } type;` in `text` (the design's
// sources), its values counted as SystemVerilog counts them. False if no
// such enum is found.
bool fsm_names_from_source(Fsm* f, std::string_view decl, std::string_view text);

// The same from names known for the state signal's values (each value and
// its name: the localparams a plain-Verilog `case (state)` is written with,
// as the design's index has them). False if none of the states is named.
bool fsm_names_from_values(Fsm* f, const std::vector<std::pair<u64, std::string>>& names);

// As a Mermaid state diagram, a state lit (-1: none) with a fill and an
// outline ("#rrggbb").
std::string fsm_mermaid(const Fsm& f, int lit, const std::string& lit_fill, const std::string& lit_stroke);

}  // namespace blit

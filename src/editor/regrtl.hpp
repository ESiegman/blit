#pragma once
// A register in the hardware that has it: the signals of a design that are
// named for a register of the project's maps (regspace.hpp), and the
// registers a signal is named for. A design says it only by its names, so
// the match is by them, as people and generators write them: "ctrl_q" and
// "ctrl_en_q" in a module or an instance named for the timer,
// "timer0_ctrl", LiteX's "main_timer0_en_storage". Any HDL the index
// (hdlindex.hpp) reads. Knows no window.
#include <string>
#include <string_view>
#include <vector>

#include "hdlindex.hpp"
#include "regspace.hpp"

namespace blit {

struct RegSignal {
    std::string module, name;
    HdlPlace at;
    const SvdField* field = nullptr;  // (it is one field's: "ctrl_en_q")
    int fit = 0;                      // (how much of the register's name it has)
};
// The signals named for a register, the likeliest first.
std::vector<RegSignal> reg_signals(const HdlIndex& ix, const RegSpace::At& at, size_t most = 32);

// The registers a module's signal is named for. `path`: where in the design
// it is ("tb.dut.u_timer1", "" not known), which tells timer1 from timer0;
// several where nothing does.
std::vector<RegSpace::At> reg_of_signal(const HdlIndex& ix, const RegSpace& space, std::string_view module, std::string_view signal, std::string_view path = {});

}  // namespace blit

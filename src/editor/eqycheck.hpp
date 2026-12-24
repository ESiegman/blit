#pragma once
// Equivalence checks: two versions of a design proved to do the same by EQY
// (YosysHQ's eqy, an .eqy file: its [gold] design, the one known to be good,
// its [gate] one, and the strategies that prove them). eqy cuts the designs
// into partitions, a part of the gold one with the same part of the gate
// one, and proves each. How a run went, read from the folder it writes:
// which partitions differ (each with its trace, and the place in the gate
// design's source of the signal that differs), which were neither proved
// nor disproved, and whether a proof can be trusted. A row of
// formal_tools() (formal.hpp); knows no window.
#include <string>
#include <string_view>

#include "formal.hpp"

namespace blit {

// The folder a run is written in: the file's name without what is neither a
// letter, a digit nor a _ ("pwm-old.eqy": "pwmold"), as eqy makes it.
std::string eqy_workdir(std::string_view file, std::string_view task = {});

SbyOutcome eqy_outcome(const std::string& workdir, const FormalRead& read);

// Where a design as yosys wrote it (RTLIL, gate.il) says a module's net is
// declared: "rtl/pwm.v:5.16-5.19" ("": it does not). A net's bit ("out[0]") is its net.
std::string rtlil_net_place(std::string_view il, std::string_view module, std::string_view net);

// The yosys that wrote gold.il ("0.66"), if a proof of this design by eqy's
// `sat` strategy cannot be trusted with it; else "". Before 0.72, yosys's
// `sat -set-def-formal` asked that every register start defined, and eqy
// asks that the gold design's start undefined: where one has no initial
// value nothing meets both, and anything at all is proved.
std::string eqy_sat_unsound(std::string_view gold_il);

// A partition's trace: the outputs that differ, gold beside gate, at the
// first time they do, the signals inside that differ then, and the inputs.
WaveFirst eqy_difference(const Wave& w);

}  // namespace blit

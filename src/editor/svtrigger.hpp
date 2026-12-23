#pragma once
// Counting what triggers a design's assertions, for a simulator that says
// only which failed (Verilator): beside each assertion in the sources, a
// cover of its own that is hit each time the assertion had something to
// check: the left side of its |-> or |=> (a clock out of reset where it
// has none), or, for an immediate assertion, the statement reached. The
// sources are given as the simulator's preprocessor writes them (macros
// put in, `line directives saying where each line is from), and no line is
// added, so every message still names the line it did. What cannot be told
// apart from its text is left alone: an assertion not counted, never one
// counted wrong. svchecks.cpp reads the counts back.
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

// The covers' labels: blit_t_NAME for an assertion labelled NAME, and
// blit_tn_K_N for the Kth without a label, whose statement goes on N lines
// after its first (a failure is said at the line of its $error).
inline constexpr std::string_view kTriggerLabel = "blit_t_", kTriggerNameless = "blit_tn_";

// The sources with the covers in them; how many were put in.
std::string sva_with_triggers(std::string_view source, u32* covers);

}  // namespace blit

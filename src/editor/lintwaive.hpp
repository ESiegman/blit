#pragma once
// A Verilator warning waived, its reason in the comment before the waiver
// ("// Waived: why": accepted.hpp), without which none is made: in the
// source, the line between
// `// verilator lint_off CODE` and `// verilator lint_on CODE` (indented as
// it is), or in a waiver file (Verilator's configuration, .vlt): a
// `lint_off -rule CODE -file "*PATH" -lines N` line (the path as
// the project has it, any folder before it: Verilator matches the name it
// was given).
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

// Whether a problem is a warning of Verilator's, which these waive: on a
// Verilog file, under a code of its kind (UNUSEDSIGNAL, not GCC's
// -Wunused-variable or Vivado's "Synth 8-3331").
bool lint_waivable(std::string_view path, std::string_view code);

// The comments put around line `line` (from 1) of `text`: what goes before
// and after it (nothing, with no reason).
struct LintAround {
    std::string before, after;
};
LintAround lint_waive_around(std::string_view text, u32 line, const std::string& code, const std::string& reason, const std::string& until = {});
// The waiver file's text with the entry added (the `verilator_config line
// first, in a new one); unchanged if it has it already, or with no reason.
std::string lint_waive_vlt(std::string_view vlt, const std::string& code, const std::string& rel_path, u32 line, const std::string& reason, const std::string& until = {});

}  // namespace blit

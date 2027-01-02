#include "vivadomsgs.hpp"
#include "strutil.hpp"

#include <algorithm>
#include <cctype>
#include <set>

namespace blit {

namespace {

std::vector<VivadoMessage>& table() {
    static std::vector<VivadoMessage> t = {
        {"Synth 8-36", "'x' is not declared", "A name is used that nothing declares where it is used: a typo, a signal declared after it is used, or an include or package not read. Declare it (or read the file that does) before its use."},
        {"Synth 8-87", "always_comb on 'x' did not result in combinational logic", "An always_comb block leaves the variable unassigned on some path, so it holds its value: a latch. Give it a value at the top of the block, or an else and a default for every if and case."},
        {"Synth 8-155", "case statement is not full and has no default", "Some values of the case's expression match no item and there is no default: in combinational logic, what it assigns keeps its value for those, a latch. Add a default."},
        {"Synth 8-251", "message from a $display or $info in the source", "A $display, $info or $warning in the design ran while Vivado elaborated it: its text is the design's own."},
        {"Synth 8-327", "inferring latch for variable 'x'", "A combinational always block (always @* or always_comb) does not assign the variable on every path through it, so the hardware must remember its value: a latch, which FPGAs do badly and timing analysis treats poorly. Assign it a value first in the block, or add the missing else or default."},
        {"Synth 8-439", "module 'x' not found", "An instance names a module none of the sources read has: a file left out of the project (or the file list), a misspelt name, or IP not generated. Add the file with read_verilog or add_files."},
        {"Synth 8-448", "named port connection 'x' does not exist for instance 'u' of module 'm'", "The instance connects a port its module does not have: renamed or removed in the module. blit's Instances' ports problems say the same as you save."},
        {"Synth 8-567", "referenced signal 'x' should be on the sensitivity list", "An always @(a or b) block reads a signal its list leaves out: simulation and the hardware will differ. Use always @* (or always_comb)."},
        {"Synth 8-689", "width of port connection 'x' does not match port width of module", "The signal connected to a port is wider or narrower than the port: Vivado pads or cuts it. Make the widths agree, or select the bits you mean."},
        {"Synth 8-802", "inferred FSM for state register 'x'", "Vivado found a state machine and will re-encode its states (the next message says how). Nothing is wrong."},
        {"Synth 8-2611", "redeclaration of ansi port 'x' is not allowed", "A port declared in the module's header is declared again in its body. Declare it once (in the header, with its type)."},
        {"Synth 8-2715", "syntax error near 'x'", "The source does not parse there: often a missing ; or end, or a SystemVerilog construct in a file read as Verilog (read it with -sv, or name it .sv)."},
        {"Synth 8-3295", "tying undriven pin 'x' to constant 0", "An input of an instance is left unconnected, so Vivado ties it to 0. Connect it, or tie it to the value you mean."},
        {"Synth 8-3331", "design 'm' has unconnected port 'x'", "A port of the module drives nothing inside it, or is driven by nothing: often harmless (a spare input), sometimes a missing connection."},
        {"Synth 8-3332", "sequential element 'x' is unused and will be removed", "A register's output reaches no output of the design, so it is removed. If you meant to keep it (to see it in an ILA), use (* keep = \"true\" *) or mark_debug."},
        {"Synth 8-3354", "encoded FSM with state register 'x' using encoding 'e'", "How Vivado encoded a state machine (one-hot, sequential, gray). Set fsm_encoding on the register to choose another."},
        {"Synth 8-3848", "net 'x' does not have a driver", "A signal is read but nothing assigns it: it becomes a constant. Assign it, or connect it to the output that should drive it."},
        {"Synth 8-3917", "design 'm' has port 'x' driven by constant", "An output of the design is a constant 0 or 1: fine for an LED left off, a sign of missing logic otherwise."},
        {"Synth 8-3936", "found unconnected internal register 'x' and it is trimmed", "Some bits of a register drive nothing, so Vivado narrows it. Usually harmless."},
        {"Synth 8-5546", "ROM 'x' won't be mapped to RAM because it is too sparse", "A case or array of constants is built from LUTs rather than block RAM. Fine for small tables."},
        {"Synth 8-6014", "unused sequential element 'x' was removed", "A register drives nothing and is removed, as 8-3332 says."},
        {"Synth 8-6157", "synthesizing module 'm'", "Elaboration has reached the module. A note, not a problem."},
        {"Synth 8-6859", "multi-driven net 'x'", "Two places drive the same signal (two always blocks, or an assign and an always): the hardware cannot do both. Drive it from one place."},
        {"Synth 8-7023", "instance 'u' of module 'm' has N connections declared, but only M given", "The instance leaves ports out. Connect them (Add the instance's missing ports), or leave them open on purpose with .x()."},
        {"Synth 8-7080", "parallel synthesis criteria is not met", "The design is too small for Vivado to synthesise in parallel. Harmless; hide it."},
        {"Synth 8-7129", "port 'x' in module 'm' is either unconnected or has no load", "As 8-3331: a port that does nothing in that module."},
        {"DRC NSTD-1", "Unspecified I/O Standard", "Some top-level ports have no IOSTANDARD, so write_bitstream stops: the wrong voltage could damage the board. Set IOSTANDARD for every port in the XDC (the Pins tab shows which have none)."},
        {"DRC UCIO-1", "Unconstrained Logical Port", "Some top-level ports have no PACKAGE_PIN, so Vivado would place them anywhere, and write_bitstream stops. Give every port a pin in the XDC."},
        {"DRC BIVC-1", "Bank IO standard Vcc: conflicting Vcc voltages", "Two ports in one bank need different supply voltages (LVCMOS33 and LVCMOS18, say), which one bank cannot give. Move one, or make their standards agree."},
        {"DRC CFGBVS-1", "Missing CFGBVS and CONFIG_VOLTAGE design properties", "The configuration bank's voltage is not said. Add set_property CFGBVS VCCO [current_design] and set_property CONFIG_VOLTAGE 3.3 [current_design] (as the board has it) to the XDC."},
        {"DRC PDRC-153", "Gated clock check", "A clock is made by logic (a LUT output), not by a clock buffer or MMCM: it skews and glitches. Use a clock enable instead, or an MMCM or BUFGCE."},
        {"Place 30-58", "IO placement is infeasible", "The ports cannot all be placed on the package's pins as constrained: more ports than pins, or pins that cannot take them. Look at the Pins tab's checks."},
        {"Place 30-574", "Poor placement for routing between an IO pin and BUFG", "A clock comes in on a pin that is not clock-capable (not an _MRCC or _SRCC pin), so it cannot reach a global buffer well. Move the clock to such a pin, or, for a slow clock on purpose, set CLOCK_DEDICATED_ROUTE FALSE on its net."},
        {"Route 35-39", "The design did not meet timing requirements", "After routing, some paths are slower than the clock allows: the design may misbehave in hardware. Show the timing paths, and pipeline or simplify the worst."},
        {"Timing 38-282", "The design failed to meet the timing requirements", "Some paths have negative slack (WNS below 0): the bitstream may not work at that clock. Show the timing paths, and add registers on the worst, or slow the clock."},
        {"Timing 38-313", "There are no user specified timing constraints", "No create_clock: Vivado has no clock to time the design against, so timing is not checked at all. Add create_clock -period for each input clock to the XDC."},
        {"Vivado 12-180", "No cells matched", "A get_cells in a constraint found nothing: a name that synthesis changed or removed. Use the names report_cells shows, or wildcards."},
        {"Vivado 12-584", "No ports matched 'x'", "A get_ports in the XDC names a port the top does not have: a typo, a port renamed, or the master XDC's line left on. The Pins tab lists such names."},
        {"Vivado 12-627", "No clocks matched", "A get_clocks names a clock no create_clock made (or made under another name)."},
        {"Vivado 12-1411", "Cannot set LOC property of ports", "Two ports are on the same pin, or the pin is not one the part's package has. The Pins tab's checks say which."},
        {"Vivado 12-4739", "No valid object(s) found", "A constraint's object list (create_clock's -objects, set_false_path's -from) is empty: what it names is not in the design."},
        {"Common 17-55", "'set_property' expects at least one object", "A set_property in the XDC got no objects: its get_ports matched nothing (see 12-584 just before it)."},
        {"Common 17-69", "Command failed", "A Tcl command in the script failed; the message after it says why. The build stops there."},
        {"Common 17-3956", "This license doesn't cover the 'x' you selected", "The Vivado licence here is a tier without that feature: with BASIC, create_debug_core has none, but the ILA, VIO and JTAG-to-AXI cores made in the IP catalog and instantiated in the design do. report_license says which licence is in use."},
        {"Common 17-3969", "Vivado cannot be launched because a valid license was not found", "Vivado 2026.2 needs a licence file for every edition, the free one too. Generate one at AMD's licensing site and put it in ~/.Xilinx of the account that runs the build (a CI or a service account has its own), or name it in XILINXD_LICENSE_FILE."},
        {"Constraints 18-5210", "No constraints selected for write", "write_checkpoint found no constraints to write: harmless where the design has none of its own."},
        {"Labtools 27-3241", "Unable to fit compare values for hw_ila 'x'", "The trigger compares a probe in more ways than the ILA has comparators for it. Make the ILA with more (Number of Comparators in the IP's settings, C_PROBEn_MU_CNT), or use fewer different comparisons of that probe."},
        {"Labtools 27-3165", "End of startup status: LOW", "The FPGA was programmed but did not start (DONE stayed low): a bitstream for another part, or a bad configuration. Check the part matches the board."},
        {"Simtcl 6-50", "Simulation engine failed to start", "Vivado's simulator could not start. \"License checkout failure\" above it: Vivado takes the first Vivado_Simulation in the licence file, and refuses one with no License_Tier in its VENDOR_STRING. The free BASIC licence has one that works, but it may come later in the file: move the INCREMENT entries with License_Tier:BASIC to the top of ~/.Xilinx/Xilinx.lic (keep a copy; each entry goes up to the next INCREMENT or PACKAGE)."},
    };
    return t;
}

}  // namespace

const std::vector<VivadoMessage>& vivado_messages() { return table(); }

void vivado_messages_own(const std::vector<VivadoOwn>& own) {
    static const std::vector<VivadoMessage> blits = table();
    static std::set<std::string> kept;  // (the texts the table points into: each once, for good)
    auto keep = [](const std::string& s) { return kept.insert(s).first->c_str(); };
    std::vector<VivadoMessage> all = blits;
    for (const VivadoOwn& o : own) {
        const auto had = std::ranges::find_if(all, [&](const VivadoMessage& m) { return o.id == m.id; });
        if (had != all.end()) had->says = keep(o.says), had->why = keep(o.why);
        else all.push_back({keep(o.id), keep(o.says), keep(o.why)});
    }
    table() = std::move(all);
}

const VivadoMessage* vivado_message(std::string_view id) {
    for (const VivadoMessage& m : vivado_messages())
        if (id == m.id) return &m;
    return nullptr;
}

bool vivado_id(std::string_view code) {
    if (code.starts_with("USF-")) return true;  // (its simulator scripts': USF-XSim-62)
    const size_t space = code.find(' '), dash = code.rfind('-');
    if (space == std::string_view::npos || space == 0 || dash == std::string_view::npos || dash < space + 2 || dash + 1 >= code.size()) return false;
    const auto word = [](std::string_view s) { return std::ranges::all_of(s, [](unsigned char c) { return std::isalnum(c) || c == '_'; }); };
    return word(code.substr(0, space)) && word(code.substr(space + 1, dash - space - 1)) && std::ranges::all_of(code.substr(dash + 1), [](unsigned char c) { return std::isdigit(c) != 0; });
}

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

}  // namespace

std::vector<MessageRule> message_rules(std::string_view text) {
    std::vector<MessageRule> out;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        if (const size_t hash = l.find('#'); hash != std::string_view::npos) l = l.substr(0, hash);
        l = trim(l);
        if (l.empty()) continue;
        MessageRule r;
        if (l.starts_with('[') && l.find(']') != std::string_view::npos) {  // ([Synth 8-327] words, as Vivado writes it)
            r.id = std::string(trim(l.substr(1, l.find(']') - 1)));
            std::string_view rest = trim(l.substr(l.find(']') + 1));
            if (rest.starts_with(':')) rest = trim(rest.substr(1));
            r.words = std::string(rest);
        } else {
            const size_t colon = l.find(':');
            r.id = std::string(trim(l.substr(0, colon)));
            if (colon != std::string_view::npos) r.words = std::string(trim(l.substr(colon + 1)));
        }
        if (!r.id.empty()) out.push_back(std::move(r));
    }
    return out;
}

bool message_hidden(const std::vector<MessageRule>& rules, std::string_view id, std::string_view message) {
    if (id.empty()) return false;
    return std::ranges::any_of(rules, [&](const MessageRule& r) { return r.id == id && (r.words.empty() || message.find(r.words) != std::string_view::npos); });
}

std::string message_rules_tcl(const std::vector<MessageRule>& rules) {
    std::string s = "# Written by blit from .blit/messages.txt: the messages this project hides, as Vivado's own rules.\n";
    auto brace = [](const std::string& w) { return "{" + w + "}"; };
    for (const MessageRule& r : rules) s += "set_msg_config -id " + brace(r.id) + (r.words.empty() ? "" : " -string " + brace(r.words)) + " -suppress\n";
    return s;
}

}  // namespace blit

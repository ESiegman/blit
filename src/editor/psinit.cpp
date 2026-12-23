// ps7_init.tcl's procedures as gdb commands (psinit.hpp). Its form (Vivado's
// own, UG585's register writes):
//
//   proc ps7_pll_init_data_3_0 {} {
//       mwr -force 0XF8000008 0x0000DF0D
//       mask_write 0XF8000110 0x003FFFF0 0x000FA220
//       mask_poll 0XF800010C 0x00000001
//       mask_delay 0XF8F00200 1
//   }
//   proc ps7_init {} { ... picks a version by PS_VERSION, and runs its five }
//   proc ps7_post_config {} { ... }
#include "psinit.hpp"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <map>
#include <vector>

namespace blit {

namespace {

std::vector<std::string_view> words(std::string_view line) {
    std::vector<std::string_view> out;
    for (size_t at = 0; at < line.size();) {
        const size_t from = line.find_first_not_of(" \t\r;", at);
        if (from == std::string_view::npos) break;
        const size_t to = std::min(line.find_first_of(" \t\r;", from), line.size());
        out.push_back(line.substr(from, to - from));
        at = to;
    }
    return out;
}

std::string hex(std::string_view s) { return std::format("0x{:08x}", std::strtoull(std::string(s).c_str(), nullptr, 0)); }

}  // namespace

bool psinit_gdb(std::string_view tcl, std::string* out, std::string* why) {
    // (Each procedure's lines, by its name.)
    std::map<std::string, std::vector<std::vector<std::string_view>>, std::less<>> procs;
    std::vector<std::vector<std::string_view>>* in = nullptr;
    int depth = 0;
    for (size_t at = 0; at < tcl.size();) {
        const size_t end = std::min(tcl.find('\n', at), tcl.size());
        const std::string_view line = tcl.substr(at, end - at);
        at = end + 1;
        const std::vector<std::string_view> w = words(line);
        if (w.empty() || w[0].starts_with('#')) continue;
        if (depth == 0 && w[0] == "proc" && w.size() > 1) in = &procs[std::string(w[1])];
        else if (in && depth > 0) in->push_back(w);
        for (const char c : line) depth += c == '{' ? 1 : c == '}' ? -1 : 0;
        if (depth <= 0) depth = 0, in = nullptr;
    }
    static constexpr std::string_view kSteps[] = {"mio_init", "pll_init", "clock_init", "ddr_init", "peripherals_init", "post_config"};
    static constexpr struct {
        std::string_view name;
        int number;  // (DEVCFG's MCTRL register, PS_VERSION: 0 is silicon 1.0, 1 is 2.0, the later ones 3.x)
    } kVersions[] = {{"_1_0", 0}, {"_2_0", 1}, {"_3_0", 2}};
    std::string text =
        "# The processor system set up as the design has it: Vivado's ps7_init.tcl as gdb's\n"
        "# commands, made by blit from the hardware handoff, which writes this file again.\n"
        "define blit_mask_write\n  set {unsigned int}$arg0 = ({unsigned int}$arg0 & ~$arg1) | ($arg2 & $arg1)\nend\n"
        "define blit_mask_poll\n  set $n = 0\n  while (({unsigned int}$arg0 & $arg1) == 0) && $n < 1000\n    set $n = $n + 1\n  end\n"
        "  if $n == 1000\n    echo The processor system was not set up: a bit never came up at\\n\n    output/x $arg0\n    echo \\n\n  end\nend\n"
        "set $silicon = {unsigned int}0xf8007080 >> 28\n";
    bool any = false;
    for (const auto& v : kVersions) {
        std::string body;
        for (const std::string_view step : kSteps) {
            const std::string base = "ps7_" + std::string(step);
            auto it = procs.find((step == "post_config" ? base : base + "_data") + std::string(v.name));
            if (it == procs.end()) continue;
            for (const std::vector<std::string_view>& w : it->second) {
                if (w[0] == "}") continue;
                if (w[0] == "mwr" || w[0] == "mask_write") {
                    const size_t at = w.size() > 1 && w[1] == "-force" ? 2 : 1;
                    if (w[0] == "mwr" && w.size() == at + 2) {
                        body += "  set {unsigned int}" + hex(w[at]) + " = " + hex(w[at + 1]) + "\n";
                        continue;
                    }
                    if (w[0] == "mask_write" && w.size() == at + 3) {
                        body += "  blit_mask_write " + hex(w[at]) + " " + hex(w[at + 1]) + " " + hex(w[at + 2]) + "\n";
                        continue;
                    }
                } else if (w[0] == "mask_poll" && w.size() == 3) {
                    body += "  blit_mask_poll " + hex(w[1]) + " " + hex(w[2]) + "\n";
                    continue;
                } else if (w[0] == "mask_delay" && w.size() == 3) {
                    body += "  monitor sleep " + std::to_string(std::max(1, std::atoi(std::string(w[2]).c_str()))) + "\n";
                    continue;
                }
                std::string said;
                for (const std::string_view x : w) said += (said.empty() ? "" : " ") + std::string(x);
                return *why = "ps7_init.tcl has a line that is not read: " + said, false;
            }
        }
        if (body.empty()) continue;
        any = true;
        text += std::string("if $silicon ") + (v.number == 2 ? ">=" : "==") + " " + std::to_string(v.number) + "\n" + body + "end\n";
    }
    if (!any) return *why = "it has none of ps7_init.tcl's procedures", false;
    *out = std::move(text);
    return true;
}

}  // namespace blit

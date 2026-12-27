#pragma once
// An ESP-IDF project's ULP programs (the ESP32's FSM coprocessor, the
// S2's and S3's ULP RISC-V, the C6's, C5's and P4's LP core), as its build
// left them: each ulp_embed_binary's folder (build/esp-idf/COMPONENT/NAME)
// with NAME.ld, the variables it shares with the main core (each global
// of the ULP program, `ulp_` before its name, at its address in RTC
// memory), and NAME.elf, its size and each variable's. Checked: the
// program in the memory sdkconfig reserves for it
// (CONFIG_ULP_COPROC_RESERVE_MEM), and, on the FSM ULP, the main core's
// reads of a variable that don't take its low 16 bits (the FSM writes 16
// bits; the high half holds the address of the instruction that wrote it).
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct UlpVar {
    std::string name;  // ulp_counter
    u64 addr = 0, size = 0;  // (size 0: not known; an FSM program's labels have none)
    std::vector<std::string> used;  // where the main core's code names it: "main/main.c:40"
};

struct UlpProgram {
    std::string name, dir;  // ulp_main, its build folder
    std::vector<UlpVar> vars;
    u64 image = 0;  // bytes loaded into RTC memory (its code and data, and its .bss)
    bool image_known = false;
};

struct UlpReport {
    std::string kind;  // "FSM", "RISC-V", "LP core", "" (sdkconfig says none)
    u64 reserved = 0;  // CONFIG_ULP_COPROC_RESERVE_MEM
    std::vector<UlpProgram> programs;
    std::vector<std::string> problems, warnings;
};

// NAME.ld's exports: PROVIDE ( ulp_x = 0x50000060 ); and, since ESP-IDF 6, ulp_x = 0x50000060;
std::vector<std::pair<std::string, u64>> ulp_exports(std::string_view ld);
// The ULP's kind from sdkconfig ("" none: the ULP is off).
std::string ulp_kind(std::string_view sdkconfig);
// A source line's reads of `var` (FSM: those that don't mask it to 16 bits).
bool ulp_unmasked_read(std::string_view line, std::string_view var);
// The checks, given the programs read (each's image and variables) and
// the main core's sources (path, text) for where each variable is used.
void ulp_check(UlpReport* r, const std::vector<std::pair<std::string, std::string>>& sources);
std::string ulp_markdown(const UlpReport& r);

}  // namespace blit

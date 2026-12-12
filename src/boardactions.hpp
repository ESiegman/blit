#pragma once
// Device actions (milestone 18): what a board can have done to it without
// a debug session, each a tool's run (erase, recover a locked chip, reset,
// halt, resume; STM32 option bytes read with STM32CubeProgrammer's CLI and
// written one at a time; an ESP32's eFuses read with espefuse). Actions
// that cannot be undone (read-out protection level 2, an eFuse burnt) are
// refused unless the board's configuration opts in ("actions":
// {"irreversible": true}), and then asked once, their effect in words.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct BoardAction {
    std::string id;       // "erase", "recover", "reset", "halt", "resume", "option-bytes", "efuses", "rdp2", "burn-efuse"
    std::string title;    // as the list shows it
    std::string command;  // run by sh in the project's folder ("" for those that ask first: rdp2, burn-efuse)
    std::string tool;     // the program it needs
    bool irreversible = false;
    std::string effect;   // (irreversible: what it does for good, in words)
    std::string shown;    // the command as it is shown before it runs (without the shell's start)
    bool erases = false;  // it erases the flash (asked first, the command shown)
};

// One row of a table an action reads (option bytes, eFuses): its section,
// name, value and what the tool says it means.
struct BoardValue {
    std::string section, name, value, words;
    bool writable = true;
    // (Read from the flash interface's registers, not STM32CubeProgrammer:
    // where a write goes, for OpenOCD's option_write. reg is the offset of
    // the register written ("_PRG"), mask the field's bits in it, shift its
    // lowest bit. reg < 0: written only by lock and unlock, RDP's.)
    int reg = -1;
    u32 mask = 0, shift = 0;
};

// An STM32's option bytes read without STM32CubeProgrammer, through the
// probe the board is flashed with (probe-rs read, or OpenOCD's mdw): the
// flash interface's option registers, by family. Empty for a chip whose
// registers are not known here.
struct OptionRegister {
    std::string name;  // "OPTSR_CUR"
    u32 addr = 0;
};
struct Stm32Options {
    std::string family;  // OpenOCD's flash driver: "stm32h7x", "stm32f2x", "stm32l4x", "stm32f1x"
    // (The flash interface's registers: where they start, which differs
    // within a driver (an STM32WB's at 0x58004000, an L4's at 0x40022000),
    // and the ones read. OpenOCD's option_write takes an offset from base.)
    u32 base = 0;
    std::vector<OptionRegister> regs;
    // (Where RDP is: the register's index in regs, and its lowest bit. A
    // byte on every family but the F0/F1/F3's, whose register has the
    // level as one or two bits, RDPRT.)
    size_t rdp_reg = 0;
    u32 rdp_shift = 8;
    bool rdp_bits = false;  // (F0/F1/F3: OBR's RDPRT, bit 1 set when protected)
    u32 rdp_mask = 1;       // (with rdp_bits: 1 on the F1, 3 on the F0/F3, whose 3 is level 2)
};
Stm32Options stm32_options(std::string_view chip);
// The lines the read prints, "BLIT-OPT NAME HEX", as the table's rows:
// each field of each register in words. Fields with a reg can be written.
std::vector<BoardValue> decode_option_registers(std::string_view chip, std::string_view out);
// The read: a shell command that prints "BLIT-OPT NAME HEX" for each
// register, through probe-rs (probe: its --chip and --probe options) or,
// with no probe-rs, OpenOCD (openocd: its command up to and with -c init).
std::string option_registers_read(const Stm32Options& o, const std::string& probe_rs, const std::string& openocd);
// The read-out protection level the lines say (0, 1 or 2); -1 when they
// do not say.
int option_rdp_level(std::string_view chip, std::string_view out);
// What a write of an option byte does that can be undone, but only by
// erasing the flash: RDP level 1 (RDP not 0xAA or 0xCC, however written;
// an STM32F1's RDPRT set). "" otherwise. option_byte_question words it so.
std::string option_byte_warning(std::string_view chip, std::string_view name, std::string_view value);

// STM32CubeProgrammer's `-ob displ`: "   Read Out Protection:" sections,
// "     RDP          : 0xAA (Level 0, no protection)" values.
std::vector<BoardValue> parse_option_bytes(std::string_view out);
// espefuse's `summary`: "Config fuses:" sections, "NAME (BLOCK0)  words = value R/W (0x0)" values.
std::vector<BoardValue> parse_efuses(std::string_view out);

// What a tool that failed said, in a line: esptool's and espefuse's "A
// fatal error occurred: ..." or a click "Error: ..." first, else the last
// line with words in it (rich-click's boxes, their borders and the blank
// lines they are padded with left out).
std::string tool_error_line(std::string_view out);

// Whether writing an option byte so cannot be undone, and what it does
// for good ("" when it can be): read-out protection level 2 (0xCC, however
// it is written: 0x00CC, 204), an STM32H7's SECURITY bit set, an STM32H5's
// PRODUCT_STATE moved on.
std::string option_byte_effect(std::string_view chip, std::string_view name, std::string_view value);
// What writing an option byte does, as every write is asked about first
// (where the chip starts, write protection, TrustZone, the watchdogs, read-
// out protection's level 1 and its way back): in words, never "".
std::string option_byte_question(std::string_view chip, std::string_view name, std::string_view value);

}  // namespace blit

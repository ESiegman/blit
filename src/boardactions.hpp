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
};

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

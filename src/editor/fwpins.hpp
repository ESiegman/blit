#pragma once
// The pins a firmware's sources name: a macro or a constant that is a pin
// ("LED_Pin" and "LED_GPIO_Port", "GPIO_NUM_5", "P0.13", "PB5", 25), however
// its vendor's library spells one, as the names a chip's symbol may have
// for that pin ("PA4"; "GPIO25", "IO25"), with the line that says it. Each
// spelling is one rule of the table in fwpins.cpp. Read as text: nothing is
// compiled, and what an #if leaves out is read too. Knows no window.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct FwPin {
    std::string name;                // "LED"
    std::vector<std::string> words;  // the names in the source that mean it: "LED_Pin", "LED_GPIO_Port"
    std::vector<std::string> pins;   // what the chip may call it: "PA4", or "GPIO25", "IO25"
    std::string file;
    u32 line = 0;  // from 1
};

// The named pins of these sources (each a path and its text), in their order.
std::vector<FwPin> fw_pins(const std::vector<std::pair<std::string, std::string>>& files);
// The pin a line of source uses with no name of its own ("GPIOA, GPIO_PIN_5",
// "p.PA5"): the one written nearest byte `col`; name empty: none.
FwPin fw_pin_on_line(std::string_view line, size_t col);
// Whether a chip's pin, named "PA4/ADC_IN4" or "PC14-OSC32_IN" by its symbol, is this one ("PA4").
bool fw_pin_is(std::string_view symbol_pin, std::string_view pin);
bool fw_source_name(std::string_view path);  // (C, C++, Rust, Arduino, a header)

}  // namespace blit

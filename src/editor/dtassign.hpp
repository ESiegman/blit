#pragma once
// A device's signal put on another pin in a devicetree: the pins it could
// be put on, and the source's line with the other one written there. A
// signal set by the pin controller goes to another pinctrl state the tree
// has for it (&usart1_tx_pb6 to &usart1_tx_pa9), where a state is one pin
// and named for it; a GPIO to any pin of the chip's GPIO controllers
// (<&gpiob 0 1> to <&gpioc 5 1>). Knows no window and writes no file.
#include <string>
#include <string_view>
#include <vector>

#include "devicetree.hpp"
#include "dtpins.hpp"

namespace blit {

struct DtPinChoice {
    std::string pin;     // "PA9"
    std::string ref;     // the label to write: "usart1_tx_pa9", "gpioa"
    std::string number;  // and a GPIO's number there ("" for a pinctrl state)
    std::string used;    // who has the pin already: "i2c1 I2C1_SCL" ("" nobody)
    u64 value = 0;       // (the number)
};
struct DtPinMove {
    std::vector<DtPinChoice> choices;  // by pin; none: `why`
    std::string why;
    std::string device, prop, signal;  // "usart1", "pinctrl-0", "USART1_TX"
    // Where the pin is written now: the line, the label, and which of the
    // times it is on the line; and the cell of the property.
    DtPlace at;
    std::string ref;
    size_t nth = 0, cell = 0;
    int node = 0;
};
// For `use`, one of pins.uses.
DtPinMove dt_pin_move(const DtTree& t, const std::vector<const DtPinRule*>& rules, const DtPins& pins, size_t use);

// Its line with the choice written there ("": what was there is not on it).
std::string dt_move_line(std::string_view line, const DtPinMove& m, const DtPinChoice& to);
// The same said over again in an overlay, for a property set in a file
// that is not to be changed (a board of Zephyr's): "&usart1 {\n\t...\n};\n".
std::string dt_move_overlay(const DtTree& t, const DtPinMove& m, const DtPinChoice& to);

}  // namespace blit

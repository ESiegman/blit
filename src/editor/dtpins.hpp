#pragma once
// The chip's pins as a devicetree uses them: each device that is on, with
// the pins of its pinctrl states and those it takes as GPIOs or
// interrupts, over the connectors between (gpio-map), and the pins two of
// them take. How a pin controller writes a pin differs by maker and by
// system (STM32_PINMUX's bits, <bank pin mux config>, a register's offset,
// a name): each is an entry of kBuiltIn in dtpinrules.cpp, JSON of the same
// form a project's own .blit/pins.json has (docs/embedded.md, "Describing
// a pin controller"), its arithmetic chipexpr.hpp's. A controller without
// one is read by the names its sources use, where these name the pin
// (UART0_TX_PA1). Knows no chip and no window.
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "chipexpr.hpp"
#include "devicetree.hpp"

namespace blit {

// ---- the descriptions

// "P{letter n / 16}{n % 16}": text, and expressions said as a number or as
// a letter (0 an A).
struct DtPinName {
    struct Part {
        std::string text;
        ChipExpr value;
        bool letter = false;
    };
    std::vector<Part> parts;
    bool parse(std::string_view text, std::string* why);
};
struct DtPinRule {
    std::string name;
    std::vector<std::string> controllers;  // its `compatible`, * anything
    std::vector<std::pair<std::string, std::string>> with;  // a name for the expressions, the property it is, of the pins' node or the controller's
    struct Read {
        std::string property;
        ChipExpr cells;  // how many each pin takes (none: 1)
        ChipExpr pin;    // its number, of c0, c1...
        ChipExpr none;   // when it is no pin
        ChipExpr gpio;   // when it is the pin's plain GPIO function
        ChipExpr analog;    // when it is the pin's analog one
        ChipExpr function;  // else which of its alternate functions it is ("af")
        bool refs = false;  // each cell names a node, whose property of the same name has the cells
    };
    std::vector<Read> reads;
    DtPinName named;  // of n (no parts: the pins have numbers only, or the sources' names)
    std::vector<std::string> said;  // the name follows this in the sources' ("_IOMUXC_")
    struct Gpio {
        std::vector<std::string> controllers;
        ChipExpr pin;         // the pin's number, of the GPIO's cells c0, c1... and `bank`
        std::string through;  // or the property of the GPIO controller that lists its pins' nodes
    };
    std::vector<Gpio> gpios;
};
bool dt_pin_rules_read(const std::string& json, std::vector<DtPinRule>* out, std::string* why);
const std::vector<DtPinRule>& dt_pin_rules();  // blit's own

// ---- the pins

struct DtPinUse {
    std::string key;   // one a pin, however it was written
    std::string name;  // "PA9", "P0.06", "UART2_RXD"
    int node = 0;      // whose
    std::string by;    // the property that takes it: "pinctrl-0", "reset-gpios"
    std::string state;  // "default", "sleep" (a pinctrl state's name)
    std::string signal;  // what it is for: "UART_TX", "reset"
    bool mux = false;   // set by the pin controller (else taken as a GPIO or an interrupt)
    bool gpio = false;  // as a GPIO
    bool analog = false;  // as an analog pin
    int function = -1;    // by this alternate function of the pin's (-1: not said)
    DtPlace pin, taken, on;  // where the pin is written, where the device takes it, where it was turned on
};
struct DtClash {
    size_t first = 0, second = 0;  // of the uses, the one that came last second
    DtPlace at;                    // the line that made it one
    bool shared = false;           // the same property of two devices: maybe meant
    std::string message;
};
struct DtPins {
    std::vector<DtPinUse> uses;  // by pin, then in the order they were set
    std::vector<DtClash> clashes;
    std::vector<std::string> unread;  // what takes pins no rule can read
};
// `rules`: looked at in their order. `lines`: a file's lines, for what the
// sources call a pin and its signal (null: not to be had).
DtPins dt_pins(const DtTree& t, const std::vector<const DtPinRule*>& rules, const std::function<const std::vector<std::string>*(int file)>& lines);

// Every pin of the GPIO controllers that have a label: what it is called,
// and how a device's `gpios` names it, <&gpiob 6>.
struct DtGpioPin {
    std::string key, name;
    int controller = 0;
    u32 number = 0;
};
std::vector<DtGpioPin> dt_gpio_pins(const DtTree& t, const std::vector<const DtPinRule*>& rules);
// The pin a pinctrl state's label names, and the signal it puts there
// ("usart1_tx_pb6": PB6, USART1_TX); false for one that names none.
bool dt_label_pin(std::string_view label, std::string* pin, std::string* signal);

// A pin's name with its spellings made one ("PTA05" and "PA5", "P0_06" and "P0.6").
std::string dt_pin_key(std::string_view name);
// How a chip's symbol may spell the pin of a key.
std::vector<std::string> dt_pin_spellings(const std::string& key, const std::string& name);
// What a word says of a signal's end: "TX" of "TXD0", "SCK" of "SCLK" ("": nothing).
std::string_view dt_pin_role(std::string_view word);
// The words of a name ("UART0_TX" is UART0 and TX), in capitals.
std::vector<std::string> dt_words(std::string_view s);
bool dt_name_less(std::string_view a, std::string_view b);  // (PA9 before PA10)

}  // namespace blit

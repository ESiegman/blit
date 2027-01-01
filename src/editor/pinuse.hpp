#pragma once
// What a chip's pins are for: one model of a pin, which each thing that
// knows a part of it fills in: a CubeMX project (ioc.hpp), a devicetree
// (dtpins.hpp), the names in the firmware's sources (fwpins.hpp), an FPGA
// design's constraints (pins.hpp), and the GPIO registers of a stopped
// board (embcheck.hpp). Each use of a pin has the project's name for it,
// its signal, the line that sets it, and the mode the pin is to be in, so
// that it can be held against the mode it is in. One pin is one ChipPin
// however each of them spells it. Knows no window and reads no file:
// pinproject.hpp fills one in from a folder, pinlist.hpp shows it.
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "embcheck.hpp"

namespace blit {

class Ioc;
struct DtPins;
struct DtTree;
struct FwPin;
struct PinSetting;

enum class PinMode : u8 { kUnsaid, kInput, kOutput, kEither, kAlternate, kAnalog };  // (kEither: a GPIO, which way is not said)

struct PinUse {
    // What says it. Of two that say the same thing, the first here is believed.
    enum From : u8 { kCubeMx, kDevicetree, kConstraints, kFirmware } from = kFirmware;
    std::string name;    // what the project calls it: "LED", "usart1", "led[3]" ("": nothing of its own)
    std::string signal;  // what the pin is set to: "GPIO_Output", "USART1_TX" ("": only named)
    std::vector<std::string> words;  // the names in the sources that mean it: "LED_Pin", "LED_GPIO_Port"
    PinMode mode = PinMode::kUnsaid;
    int function = -1;  // kAlternate's, where it is said: AF7
    std::string file;   // the line that sets it, or that names it
    u32 line = 0;       // from 1
    size_t index = 0;   // which of the source's own it is (DtPins::uses, Ioc::pins())
};

struct ChipPin {
    std::string key;   // the same for every spelling (dt_pin_key)
    std::string name;  // "PA5", "P0.13", "GPIO25", a ball's "W5"
    std::vector<std::string> spellings;  // what a chip's symbol may call it
    bool fpga = false;  // a pin of an FPGA's package, as its constraints name it
    std::vector<PinUse> uses;  // those that set it first, in the order of PinUse::From
    std::optional<GpioPin> live;  // at the last stop (none: not read)

    const PinUse* set() const;   // the one that sets it, else names it (null: nothing does)
    std::string names() const;   // the project's names for it, each once: "LED, STATUS"
    std::string signals() const;
    // What it is to be, where the project says: "an output", "AF7" ("": it does not).
    std::string wanted() const;
    // Whether it is in another mode than every use of it asks for.
    bool disagrees() const;
};
bool pin_agrees(const PinUse& u, const GpioPin& p);
// The mode a signal takes its pin in, by the name ST gives it: "GPIO_Output",
// "ADC1_IN5", "USART2_TX" (kUnsaid: a name says nothing of it, RCC_OSC_IN).
PinMode pin_signal_mode(std::string_view signal);

struct PinList {
    std::vector<ChipPin> pins;
    std::map<std::string, std::string, std::less<>> ports;  // what is to be said of a port ("Port C": its clock is off)

    ChipPin& at(std::string_view name, bool fpga = false);  // (added, if it is not there)
    const ChipPin* find(std::string_view name, bool fpga = false) const;  // by any spelling (null: none)
    void sort();  // the chip's by port and number, then an FPGA's
    size_t named() const;       // the pins the project uses
    size_t disagreeing() const;
};
// Each source's pins put into a list. `file`: the path the lines are of.
void pins_of_ioc(PinList* out, const Ioc& ioc, const std::string& file);
void pins_of_devicetree(PinList* out, const DtTree& t, const DtPins& pins);
void pins_of_firmware(PinList* out, const std::vector<FwPin>& pins);
void pins_of_constraints(PinList* out, const std::vector<PinSetting>& settings);
// A port's registers as they were read: each of its 16 pins, or why none is known.
void pins_live(PinList* out, char port, const GpioRegs& r);

// The port a pin's name is of, as a list's heading: "Port A", "Port 0", "GPIO".
std::string pin_port(const ChipPin& p);

}  // namespace blit

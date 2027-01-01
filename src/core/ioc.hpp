#pragma once
// An STM32CubeMX project (.ioc, milestone 18): its MCU, its pins'
// assignments and the clocks CubeMX stored, read from the file (Java
// properties, as CubeMX writes them: KEY=VALUE, sorted, `\:` and `\\`
// escaped); a pin's assignment changed and the file written back with the
// rest as it was. And the MCU's pins from ST's pin data (an mcu/NAME.xml
// of STM32_open_pin_data, BSD-3-Clause, the same files as CubeMX's own
// db/mcu): each pin's name, position and the signals it can take; laid out
// as its package is (a QFP's or QFN's four sides, a TSSOP's two, a BGA's
// or WLCSP's grid of balls).
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct IocPin {
    std::string name;    // as the .ioc keys it: "PA5", "PC14-OSC32_IN", "VP_SYS_VS_Systick"
    std::string signal;  // "GPIO_Output", "USART2_TX", "SYS_JTMS-SWDIO"
    std::string label;   // its GPIO_Label
    std::string mode;    // its Mode, if any ("Asynchronous", "Serial_Wire")
    bool virt = false;   // a virtual pin (VP_...: a mode with no pin of its own)
};

struct IocClock {
    std::string name;  // "SYSCLK", "APB1", "HSE" ("...Freq_Value" and "..._VALUE" left off)
    double hz = 0;
};

class Ioc {
public:
    bool read(std::string_view text, std::string* why);
    // The file again: its lines as read, the keys changed in place, those
    // added where CubeMX would put them (sorted), those taken away gone.
    std::string write() const;

    const std::string* get(std::string_view key) const;
    std::string value(std::string_view key) const {
        const std::string* v = get(key);
        return v ? *v : std::string();
    }
    u32 line_of(std::string_view key) const;  // where the file as read has it, from 1 (0: nowhere)
    void set(const std::string& key, const std::string& value);
    void erase(const std::string& key);

    std::string mcu() const { return value("Mcu.Name"); }  // "STM32F103C(8-B)Tx": its pin data's file name
    std::string part() const;                              // "STM32F103C8Tx" (Mcu.UserName, else Mcu.Name)
    std::string package() const { return value("Mcu.Package"); }
    std::vector<IocPin> pins() const;  // Mcu.Pin0 ... in order
    std::vector<std::string> peripherals() const;  // Mcu.IP0 ...
    // The clocks CubeMX stored (RCC.*Freq_Value, RCC.*_VALUE): highest first, then by name.
    std::vector<IocClock> clocks() const;
    // RCC's other settings as stored (sources, multipliers, dividers): "SYSCLKSource RCC_SYSCLKSOURCE_PLLCLK".
    std::vector<std::pair<std::string, std::string>> clock_settings() const;

    // A pin given a signal ("" frees it: its keys gone, out of Mcu.Pin*,
    // and a shared signal's SH.* keys with it), or a label ("" none).
    // Locked, as CubeMX locks a pin assigned by hand. Returns the
    // peripheral the signal is of when the project does not enable it (not
    // in Mcu.IP*: "USART1" for USART1_TX), as CubeMX then drops the pin or
    // generates no code for it until its mode is set there; "" otherwise.
    std::string assign(const std::string& pin, const std::string& signal);
    void label(const std::string& pin, const std::string& label);

private:
    struct Line {
        std::string key, raw;  // (raw: a comment or blank line's text, key empty)
        u32 at = 0;            // its line in the file, from 1
    };
    std::vector<Line> lines_;
    std::map<std::string, std::string, std::less<>> kv_;
    std::vector<std::string> pin_list() const;
    void set_pin_list(const std::vector<std::string>& pins);
};

// The port's pin a CubeMX name is of, "PC14" of "PC14-OSC32_IN" ("" for
// one that is no port's: "VP_SYS_VS_Systick", "NRST").
std::string ioc_port_pin(std::string_view name);

// "72 MHz", "32.768 kHz", "8 MHz", "0 Hz".
std::string hz_words(double hz);

struct McuPin {
    std::string name;      // "PA0-WKUP"
    std::string position;  // "10", or a ball's "A1"
    std::string type;      // "I/O", "Power", "Reset", "Boot", "MonoIO"
    std::vector<std::string> signals;
    bool io() const { return type == "I/O" || type == "MonoIO"; }  // (else it is not to be assigned)
};

struct McuPins {
    std::string ref, package, family;
    std::vector<McuPin> pins;
    bool read(std::string_view xml, std::string* why);
    const McuPin* find(std::string_view name) const;
};

// How many pins the project assigns, of how many there are to assign: the
// package's I/O pins, where its pin data is here (null: not, and `of` is 0).
struct IocCount {
    size_t assigned = 0, of = 0;
};
IocCount ioc_count(const Ioc& ioc, const McuPins* mcu);
std::string ioc_count_words(const IocCount& n);  // "7 of 37 I/O pins assigned", "7 pins assigned"

// Where each pin is drawn, in units of one pin's pitch: the body from 0,0
// to w,h; a pin's box at x,y (w by h), its side (0 left, 1 bottom, 2
// right, 3 top; 4 a ball inside the body).
struct PinPlace {
    u32 pin;  // (index in McuPins::pins)
    float x, y, w, h;
    u8 side;
};
struct PackageLayout {
    enum Kind : u8 { kQuad, kDual, kGrid, kNone };
    Kind kind = kNone;
    float w = 0, h = 0;
    std::vector<PinPlace> places;
};
PackageLayout package_layout(const McuPins& m);
// Whether a pin's position comes before another's: numbers in order, balls
// by row (A ... Z, then AA, AB ...) then column.
bool pin_before(std::string_view a, std::string_view b);

// The clock settings of a .ioc's text: its RCC.KEY=VALUE lines, by KEY.
std::map<std::string, std::string, std::less<>> ioc_rcc_read(std::string_view text);

// CubeMX here: $BLIT_CUBEMX, the PATH's, or where its installers put it ("" for none).
std::string cubemx_program();

}  // namespace blit

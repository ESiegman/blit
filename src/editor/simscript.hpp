#pragma once
// A board script (.simscript): what happens to a simulated board while its
// firmware runs, a line to each thing. Buttons and pins, a sensor's values,
// another device on a serial port, faults (replies dropped, a device
// unplugged, a bit stuck, a brown-out), and what the firmware is to say.
// It names what the devicetree names, and no simulator: the same script
// runs in each that can do what it asks (boardsim.hpp). docs/embedded.md,
// "Simulated boards", has the lines. Reads text and says where it is wrong;
// what the names are is boardplan.hpp's to know.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct SimProblem {
    u32 line = 0;  // from 1 (0: the whole script)
    std::string message;
};

struct BoardStep {
    enum Kind : u8 {
        kPress, kRelease,       // what: a button
        kSet,                   // what: a pin (text: its level) or a sensor (channel, value)
        kRegister,              // what: a sensor; bytes from its register `at` on
        kWrite,                 // what: an address; value
        kFeed,                  // what: a pin, a sensor (channel) or a serial port; a file's rows, one every `every`
        kSend,                  // what: a serial port; text
        kDrop,                  // what: a device; count replies
        kUnplug, kPlug,         // what: a device
        kStickPin, kStickBit,   // what: a pin, an address (bit); high
        kFreePin, kFreeBit, kFreeAll,
        kBrownout,
        kWait, kAt,             // time
        kExpect, kNever,        // text; what: the serial port ("" the console)
        kMonitor,               // text, for the simulator's own monitor
    } kind = kWait;
    u32 line = 0;
    std::string only;           // the simulator it is for alone ("renode: ...")
    std::string what, channel, text, column;
    double value = 0;
    u64 at = 0;                 // a register
    std::string bytes;
    u32 count = 0;
    int bit = 0;
    bool high = false;
    u64 time = 0;               // ns: how long (0: until something else is said), or the wait, or when
    u64 every = 0;
    std::string said;           // the line as written
};

// Another device on a serial port, played by rules: what it hears, what it answers.
struct SimDevice {
    struct Rule {
        std::string when, reply;
        u64 after = 0;  // ns
        u32 line = 0;
    };
    std::string name, uart;
    u32 line = 0;
    std::vector<Rule> rules;
};

struct SimScript {
    std::vector<std::string> board;    // its devicetree: a .dts and overlays, a .dtb, a build folder
    std::string program;               // the ELF
    std::string machine;               // QEMU's, where the board's is not known
    std::string console;               // the serial port the firmware speaks on
    std::vector<std::string> run_on;   // the simulators ("": any there is)
    std::vector<SimDevice> devices;
    std::vector<BoardStep> steps;
    std::vector<SimProblem> problems;
};
SimScript sim_script_read(std::string_view text);

// "250ms", "1.5s", "20us" as ns, false where it is no time; and back.
bool sim_time(std::string_view s, u64* ns);
std::string sim_time_text(u64 ns);
// Text with what cannot be seen written as a script writes it ("OK\r\n").
std::string sim_shown(std::string_view s);

// A .csv's (or a plain list's) values: a column by its name or its number
// from 1 ("": the only one, or the last). False, with why.
bool sim_column(std::string_view text, std::string_view column, std::vector<double>* out, std::string* why);

}  // namespace blit

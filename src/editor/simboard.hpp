#pragma once
// A board's devicetree as a board of Renode's: its processor, memories and
// interrupt controllers, each device that is on and has a model, wired as
// the tree says, in a platform description (.repl). What stands for a
// device is data, not code: kBuiltIn in simmodels.cpp, JSON of the same
// form a project's own .blit/simboard.json has (docs/embedded.md,
// "Describing a simulated part"), whose rows are looked at first. So a new
// chip, processor or sensor is another row. A device with none is a stretch
// of registers that read as zero, and is listed. The rows also say which of
// QEMU's machines a board is, and which of its sensors QEMU has.
// Knows no window and starts nothing: a tree in, text out.
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "devicetree.hpp"

namespace blit {

// ---- the descriptions

// Registers that stand for a device blit has no model of: they keep what is
// written, `ready` bits follow others (a clock that is ready once it is
// turned on), and some start with a value.
struct SimStub {
    struct Follow {
        u64 reg = 0;
        int high = 0, low = 0;
        u64 from = 0;
        int from_high = -1, from_low = 0;  // (from_high -1: `from` itself, "0x14[3] = 1")
        bool operator==(const Follow&) const = default;
    };
    std::vector<Follow> ready;                 // "0x00[17] = 0x00[16]"
    std::map<u64, u64> start, brownout;        // what registers hold at power-on, and after a brown-out
    bool on = false;  // (a row can have one with nothing said: registers that keep what is written)
};
struct SimModel {
    std::vector<std::string> devices;  // its `compatible`, * anything
    std::vector<std::string> chips;    // only on a board one of whose own `compatible` (the root's, the SoC's, the processor's) is one of these
    std::vector<std::pair<std::string, std::string>> when;  // only where a property is this ("riscv,isa": "rv64*"; "size": the first `reg`'s)
    std::string since;                 // only in Renode of this version and later ("1.17")
    std::string type;                  // Renode's ("UART.STM32F7_USART"); "": nothing is put there
    // Its parameters. A value is written as it is, but for: "clock", what the
    // processor runs at; "isa", its RISC-V instruction set; "interrupts", how
    // many it has; "$PROP|N", that property (N without it), "$PROP<M|N" no
    // more than M, "$PROP=N" whether it is N; "&COMPAT" the name of that part, "&COMPAT#1" of the second (none:
    // left out); "'TEXT", in quotes.
    std::vector<std::pair<std::string, std::string>> with;
    enum Irq : u8 { kNone, kNamed, kNumbered, kLines } irq = kNone;  // kNumbered: the i-th interrupt is output i; kLines: a line-ranges' outputs
    std::vector<std::pair<std::string, std::string>> irqs;  // kNamed: the interrupt's name ("": any), Renode's output
    std::vector<std::string> wires;    // written as they are ("[0,1] -> cpu@[3,7]")
    int reg = 0;                       // which of its `reg` it is at
    i64 base = 0;                      // from there
    u64 room = 0;                      // a size said with the address
    std::vector<int> memory;           // which of its `reg` are plain memory
    bool keeps = false;                // that memory holds what it has without a supply (flash)
    std::string cpu;                   // the parameter of the processor's that names it ("nvic")
    // What it is to the board: the processor, a controller whose lines are
    // the processor's own, a controller of its own, a serial port, a GPIO
    // port, a bus its children sit on, a sensor on an I2C bus.
    enum Kind : u8 { kDevice, kProcessor, kCpuLines, kController, kUart, kGpio, kI2c, kSpi, kSensor } kind = kDevice;
    u32 cell = 0;                      // which cell of an interrupt is its number
    u32 pins = 0;                      // a GPIO port's, where no property (ngpios) says
    std::string pins_drive;            // the register whose bit says a pin is an output: some of Renode's models take a level only then
    std::string pins_to;               // each pin to the same line of this device (an EXTI)
    bool by_port = false;              // (that device's: it is told which port a line is of, 0 the one whose label ends with a)
    bool spi = false;                  // a sensor that can sit on an SPI bus too
    SimStub stub;
    // QEMU's device for a sensor, and its channels: the property, and what a value is multiplied by.
    std::string qemu;
    std::map<std::string, std::pair<std::string, double>> channels;
    bool uart() const { return kind == kUart; }
};
struct SimMachine {
    std::vector<std::string> boards;  // the board's `compatible`, or its chip's
    std::vector<std::string> chips;   // and this too, where given (its processor's)
    std::string qemu;                 // -M
};
struct SimModels {
    std::vector<SimModel> models;
    std::vector<SimMachine> machines;
};
// JSON read, added to `out`; false, with why, when it is not such a file.
bool sim_models_read(const std::string& json, SimModels* out, std::string* why);
const SimModels& sim_models();  // blit's own

// ---- a board

struct SimMemory {
    std::string name;
    u64 base = 0, size = 0;
    bool keeps = false;  // what it holds, without its supply
};
struct SimPart {
    int node = 0;
    const SimModel* model = nullptr;  // (null: registers that read as zero)
    std::string name;                 // as the platform calls it: "usart1"
    std::string path;                 // and Renode's monitor: "sysbus.i2c2.temp"
    u64 base = 0, size = 0;           // (0 and 0: on no address, a sensor on a bus)
    int address = -1;                 // on its bus
    int bus = -1;                     // the node of that bus
};
struct SimBoard {
    std::string title;  // the root's model or compatible
    std::string repl;
    std::vector<SimPart> parts;
    std::vector<SimMemory> memories;
    std::vector<std::string> missing;  // the devices that are on and have no model: "adc1 (st,stm32-adc)"
    u64 clock = 0;
    bool wide = false;  // a 64-bit processor
    std::vector<std::string> notes;
    std::string why;  // it cannot be made ("" it can): no processor blit knows
    const SimPart* of(int node) const;
};
// `rows`: looked at in their order. `version`: Renode's, "1.16.0" ("" the newest).
SimBoard sim_board(const DtTree& t, const std::vector<const SimModels*>& rows, std::string_view version);

// The row that fits a node (null: none), whatever the simulator.
const SimModel* sim_model_of(const DtTree& t, int node, const std::vector<const SimModels*>& rows, std::string_view version);
// QEMU's machine for the board ("": none known).
std::string sim_qemu_machine(const DtTree& t, const std::vector<const SimModels*>& rows);

// Where an entry of a node's `reg` is, on the processor's own bus.
struct DtReg {
    u64 base = 0, size = 0;
};
std::vector<DtReg> dt_regs(const DtTree& t, int node);
// The node a user's word names: a label, an alias, a chosen, a path; -1: none.
int dt_named(const DtTree& t, std::string_view word);

// Renode would not have a platform's text: "At FILE:LINE:COLUMN" of what it
// said (0: it names no line), and the text with the entry of that line
// replaced by registers that read as zero; `lost` its name and type, false
// where no such entry can be left out (the processor's).
u32 sim_error_line(std::string_view said);
bool sim_leave_out(std::string* repl, u32 line, std::string* lost);

}  // namespace blit

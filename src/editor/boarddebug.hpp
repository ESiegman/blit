#pragma once
// A board debugged through a preset: its run configuration's board.debug
// (else the one its probe's kind says) turned into what the debug door
// takes (appdebug.cpp): the debugger to start, as a command line for sh
// (the cross gdb, found by the ELF's machine, and the gdb server beside it,
// ended with it), DAP's attach and its arguments, and gdb's commands once
// attached. F5 resets the board (flashed first by its flash tool, or loaded
// by gdb where it has none) and runs to main; "Attach to the running board"
// connects as it is, with no reset and no flash, to look at it.
//
// The presets (kDebugPresets): probe-rs (its gdb server), openocd (started
// by gdb through a pipe), jlink (SEGGER's GDB server), esp (Espressif's
// OpenOCD through a pipe, and its gdb), blackmagic (the probe's own GDB
// port, as extended-remote), pyocd (its gdb server), qemu (the simulator
// started by gdb through a pipe), renode (its GDB server) and wokwi
// (wokwi-cli's GDB server, the simulation paused until gdb attaches), and
// west (Zephyr's: the gdb server of one of the board's runners; for a QEMU
// board, "west-qemu", the build's own QEMU).
#include <string>
#include <string_view>
#include <vector>

#include "build.hpp"
#include "rtt.hpp"

namespace blit {

struct BoardDebug {
    std::string preset;   // its name
    std::string adapter;  // the debugger: a command line for sh
    std::string arguments;            // attach's (a JSON object)
    std::vector<std::string> after;   // gdb's commands once attached
    std::string run_to;    // F5's: where a temporary breakpoint takes it ("main"); "" when attaching
    bool flash = false;    // F5's: the board flashed first (by its flash tool; else `load` is among `after`)
    bool simulator = false;  // the target is a simulator started for the session, ended with it
    std::string why;       // it cannot be debugged so: why
    std::string shown;     // what it starts, in a line: the gdbs looked for, the server, the target (the tests')
    BoardStreams streams;  // its RTT and semihosting, as `streams` asked (rtt.hpp), put into the above
};

// The preset a board is debugged with: its debug, else the one its probe's
// kind says (ST-LINK and CMSIS-DAP: probe-rs, but an ST-LINK board with
// RTT or semihosting on: openocd, which serves them beside gdb; J-Link:
// jlink; Espressif's USB-Serial/JTAG: esp; Black Magic: blackmagic); ""
// when nothing says.
std::string board_preset(const Board& b);
// Whether a preset's target is a simulator: no probe is used.
bool board_simulated(std::string_view preset);

// The QEMU machine a board's firmware runs on (qemu-system-arm -M): its
// debug.machine, else the one QEMU has for its chip (an STM32F405's
// netduinoplus2, an STM32L475's b-l475e-iot01a, an nRF51's microbit; an
// ESP32's own, in Espressif's QEMU, is the chip's name). "" with why
// when QEMU emulates none for it (an STM32H7: debug.machine names one).
std::string qemu_machine(const Board& b, std::string* why);

// The QEMU programs that run an ELF of this processor (its e_machine, and
// whether it is a 64-bit one), the first that is here the one to take.
std::vector<std::string> qemu_programs(int elf_machine, bool wide);
// The same asked by a shell script, of an ELF that may not be built yet:
// $Q set to them, for `elf` (a word already quoted, or a path in "").
std::string qemu_programs_sh(const std::string& elf);

// Where, in gdb's word of a gdb server it started and could not connect to,
// what that server printed begins.
inline constexpr std::string_view kServerSaid = "\nThe gdb server said:\n";

// What a board's preset starts: `elf` the ELF's path as the debugger's
// machine has it; `attach`, the running board as it is (no reset, no
// flash, no run to main); `load`, gdb loads the image itself, for a board
// with no flash tool.
// `streams`: the board's RTT and semihosting (board_streams), put into the
// server's and gdb's command lines and commands.
BoardDebug board_debug(const Board& b, const std::string& elf, bool attach, bool load, const BoardStreams* streams = nullptr);

// A crash dump's session (dumpserver.hpp): gdb, as for the board (its SDK's
// or its own, `b`; else the one for the ELF's machine), attached to what
// `server` serves, a command for sh.
BoardDebug dump_debug(const Board& b, const std::string& elf, const std::string& server);

// The board's other image's symbols (debug.symbols, from `root`) added
// to gdb's once attached: add-symbol-file, at the addresses in its ELF.
void board_add_symbols(const Board& b, const std::string& root, BoardDebug* d);

// The programs a preset's command line may say are missing ("a|b|c": the
// first of those looked for, then the others), as words: "a is not
// installed on lab (nor b, c)".
std::string board_missing(std::string_view names, std::string_view host);

// Whether an ELF here runs on a QEMU machine (its name, or a chip QEMU has
// a machine for): "" when it does, or the machine is not one known; else
// what is wrong, its loaded parts (PT_LOAD, where they are run and where
// they are loaded from) outside the machine's flash and RAM, and the
// machines whose memory has them.
std::string qemu_map_check(const std::string& machine, const std::string& elf);

// An awk program that finds a USB device of these ids (four hex digits
// each) in a Mac's `ioreg -p IOUSB -l`, given to it: exit 0 when it is there.
std::string ioreg_device_awk(const std::string& vid, const std::string& pid);

// Whether a probe is to be found for a board before it is flashed or
// debugged: it names none, and what flashes it needs one.
bool board_wants_probe(const Board& b);

}  // namespace blit

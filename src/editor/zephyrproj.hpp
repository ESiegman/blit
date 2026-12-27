#pragma once
// A Zephyr project as its files say it (all of it pure: text in, facts
// out; buildzephyr.cpp reads the files and makes the tasks): whether a
// CMakeLists.txt is an application's, west's configuration, what a build
// folder was configured for (CMakeCache.txt, sysbuild's domains.yaml), the
// runners its board can be flashed and debugged with (runners.yaml), the
// boards west lists, and which runner goes with a probe.
//
// Zephyr's boards are many and of every vendor: nothing here names a board
// or a chip. What a build folder says of its board is used, and a runner
// is a row of zephyr_runners_known().
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "build.hpp"

namespace blit {

// Whether a CMakeLists.txt is a Zephyr application's: it finds the package
// Zephyr (cmake/app/boilerplate.cmake's way in, since Zephyr 2.4).
bool zephyr_app(std::string_view cmakelists);
// The board target a CMakeLists.txt sets, before it finds Zephyr
// (set(BOARD nrf52840dk/nrf52840)); "" for none, or one from a variable.
std::string zephyr_board_set(std::string_view cmakelists);

// .west/config (an ini file), as "section.key": its value.
std::map<std::string, std::string> west_config(std::string_view text);

// What a build folder was made for (its CMakeCache.txt).
struct ZephyrCache {
    std::string board;  // "nrf52840dk/nrf52840"
    std::string base;   // Zephyr's own folder
    std::string app;    // the application's, sysbuild's own where it is one
    bool sysbuild = false;
    bool qemu = false;  // the board is QEMU's
    std::string preprocessor;            // what reads its devicetree: the C compiler, or one set for it
    std::vector<std::string> dts_flags;  // and what that is told besides
};
ZephyrCache zephyr_cache(std::string_view text);

// build_info.yml, in a build folder: the devicetree sources of the build,
// the board's first, as they are laid over each other.
struct ZephyrTree {
    std::vector<std::string> files;     // all of them
    std::vector<std::string> own;       // those the application gave (its overlays)
    std::vector<std::string> includes;  // the folders their includes are looked for in
};
ZephyrTree zephyr_tree(std::string_view yaml);

// sysbuild's domains.yaml: the images one build makes (the application,
// MCUboot), each with its own build folder, in the order flashed.
struct ZephyrDomains {
    std::string first;                                        // the default one
    std::vector<std::pair<std::string, std::string>> images;  // name, build folder
    std::string dir() const;                                  // the default one's folder ("" none)
};
ZephyrDomains zephyr_domains(std::string_view text);

// runners.yaml, in a build's zephyr folder: what its board.cmake set up.
struct ZephyrRunners {
    std::vector<std::string> all;
    std::string flash, debug, simulate;  // the defaults
    std::map<std::string, std::string> config;             // elf_file, exe_file, gdb...
    std::map<std::string, std::vector<std::string>> args;  // by runner
    // An argument's value: arg("jlink", "--device") of "--device=nRF52840_xxAA".
    std::string arg(std::string_view runner, std::string_view name) const;
};
ZephyrRunners zephyr_runners(std::string_view yaml);

// A runner as blit uses it (scripts/west_commands/runners/NAME.py, v4.4).
struct ZephyrRunner {
    std::string_view name;
    std::string_view probes;  // the kinds of probe it drives (probes.cpp's names), one space between; "" none of them
    enum Id : u8 {
        kNone,      // it takes no probe's name
        kDevId,     // --dev-id SERIAL
        kSerial,    // --serial SERIAL
        kUsbSerial, // --dev-id VID:PID:SERIAL
        kPort,      // the board's serial port, `option` before it
    } id = kNone;
    std::string_view option;  // (kPort's)
    bool server = false;      // `west debugserver` has it serve gdb, on --gdb-port
    std::string_view reset;   // gdb's command that resets the board and halts it, once attached
};
const std::vector<ZephyrRunner>& zephyr_runners_known();
const ZephyrRunner* zephyr_runner(std::string_view name);

// The runner to flash (or debug) a board with: the one it names, else the
// build's default where that drives its probe, else the first of the
// build's that does, else the default; for debugging, only one that serves
// gdb. "" when there is none.
std::string zephyr_runner_for(const Board& b, bool debug);
// What tells a runner which probe or port is the board's, as words for sh
// ("" when nothing has to: no probe was chosen, or it takes none).
std::string zephyr_probe_words(std::string_view runner, const Board& b);
// The chip's name, as a flash tool of blit's takes it: what a runner is
// told, else the SoC in the board's own name.
std::string zephyr_chip(const ZephyrRunners& r, std::string_view board);


}  // namespace blit

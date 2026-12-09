#pragma once
// Wokwi's simulator through wokwi-cli (its "CLI usage" page): a project's
// wokwi.toml ([wokwi] firmware, elf, gdbServerPort) and diagram.json, run
// with its serial port in a terminal, or with a scenario (a YAML file of
// steps) and the logic analyser's capture written as a VCD; and debugged,
// as the board's debug preset "wokwi" (boarddebug.hpp): wokwi-cli's GDB
// server, the simulation paused until gdb is attached. wokwi-cli runs the
// simulation on Wokwi's servers with the token in WOKWI_CLI_TOKEN.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct WokwiToml {
    bool ok = false;  // ([wokwi] with a firmware or an elf)
    std::string firmware, elf;
    int gdb_port = 0;
};
WokwiToml wokwi_toml(std::string_view text);

struct WokwiRun {
    std::string elf;       // "" wokwi.toml's
    std::string scenario;  // "" none: the serial port in the terminal, typed into it too, until stopped
    std::string vcd;       // where the logic analyser's capture goes ("" none)
    int timeout_ms = 0;    // 0 none
};
// The command line (sh), run in the project's folder.
std::string wokwi_command(const WokwiRun& r);
// Whether a YAML file is a Wokwi scenario (its name, version and steps).
bool wokwi_is_scenario(std::string_view yaml);

}  // namespace blit

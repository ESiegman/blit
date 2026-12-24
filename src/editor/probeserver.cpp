#include "probeserver.hpp"

#include <cstdlib>
#include <string_view>

#include "boardcmd.hpp"
#include "build.hpp"
#include "flash.hpp"
#include "shell.hpp"

namespace blit {

namespace {

// The tools that serve a board's memory, a row each: started attached to
// what runs, neither reset nor left halted.
struct ServerTool {
    std::string_view preset, kind, tool;
    std::string (*command)(const Board& b, const std::string& port, std::string* why);
};
const ServerTool kServers[] = {
    {"openocd", "openocd", "openocd",
     [](const Board& b, const std::string& port, std::string* why) {
         const std::string start = openocd_start(b);
         if (start.empty()) return *why = "OpenOCD needs the probe's interface and the chip's target script (flash.interface, flash.target)", std::string();
         return board_run_of("openocd openocd-esp32", "openocd") + " -c 'gdb_port disabled' -c 'telnet_port disabled' -c 'tcl_port " + port + "'" + start;
     }},
    {"esp", "openocd", "openocd-esp32",
     [](const Board& b, const std::string& port, std::string* why) {
         const std::string start = openocd_start(b);
         if (start.empty()) return *why = "OpenOCD needs the board's chip, or flash.interface and flash.target", std::string();
         return board_run_of("openocd-esp32 openocd", "openocd-esp32") + " -c 'gdb_port disabled' -c 'telnet_port disabled' -c 'tcl_port " + port + "'" + start;
     }},
    {"probe-rs", "gdb", "probe-rs",
     [](const Board& b, const std::string& port, std::string* why) {
         if (b.chip.empty()) return *why = "probe-rs needs the board's chip", std::string();
         return board_run_of("probe-rs", "probe-rs") + " gdb" + probe_rs_options(b) + " --non-interactive --gdb-connection-string 127.0.0.1:" + port;
     }},
    {"pyocd", "gdb", "pyocd",
     [](const Board& b, const std::string& port, std::string* why) {
         if (b.chip.empty()) return *why = "pyOCD needs the board's chip (its target type)", std::string();
         return board_run_of("pyocd", "pyocd") + " gdbserver" + pyocd_options(b) + " -M attach --persist -p " + port + " -T 0";
     }},
    {"jlink", "gdb", "JLinkGDBServerCLExe",
     [](const Board& b, const std::string& port, std::string* why) {
         const std::string device = b.flash_device.empty() ? b.chip : b.flash_device;
         if (device.empty()) return *why = "The J-Link GDB Server needs the board's chip (its device), or flash.device", std::string();
         return board_run_of("JLinkGDBServerCLExe JLinkGDBServer", "JLinkGDBServerCLExe") + " -device " + sh_word(device) + " -if SWD -speed 4000 -nohalt -noir -nogui -port " + port +
                (b.probe.empty() ? std::string() : " -select " + sh_word("USB=" + b.probe));
     }},
};

}  // namespace

ProbeServer probe_server(const Board& b, const std::string& preset, u16 free_port) {
    ProbeServer s;
    s.port = free_port;
    if (preset == "qemu" || preset == "renode") {  // (the simulator runs already, with its gdb port open)
        s.kind = "gdb";
        s.port = static_cast<u16>(std::atoi(!b.debug_port.empty() ? b.debug_port.c_str() : preset == "qemu" ? "1234" : "3333"));
        return s;
    }
    for (const ServerTool& t : kServers) {
        if (t.preset != preset) continue;
        s.kind = t.kind, s.tool = t.tool;
        s.command = t.command(b, std::to_string(free_port), &s.why);
        // (The tool in the shell's place, so that it is what ends when it is told to.)
        if (const size_t i = s.command.find("; \"$S\""); i != std::string::npos) s.command.insert(i + 2, "exec ");
        if (s.why.empty()) s.command = board_prelude(b) + s.command;
        return s;
    }
    s.why = (preset.empty() ? std::string("Nothing says which tool the board's probe is reached with (board.debug)") : "blit does not start a server for the " + preset + " preset") +
            ": start one, and say where it is (\"link\": \"gdb:127.0.0.1:3333\", or openocd: and its Tcl port)";
    return s;
}

}  // namespace blit

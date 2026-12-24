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
    std::string_view preset, kind, tool, reset;
    std::string (*command)(const Board& b, const std::string& port, bool gdb, std::string* why);
};
// OpenOCD's ports: the one asked for alone.
std::string openocd_ports(const std::string& port, bool gdb) {
    return " -c 'gdb_port " + (gdb ? port : "disabled") + "' -c 'telnet_port disabled' -c 'tcl_port " + (gdb ? "disabled" : port) + "'";
}
const ServerTool kServers[] = {
    {"openocd", "openocd", "openocd", "reset halt",
     [](const Board& b, const std::string& port, bool gdb, std::string* why) {
         const std::string start = openocd_start(b);
         if (start.empty()) return *why = "OpenOCD needs the probe's interface and the chip's target script (flash.interface, flash.target)", std::string();
         return board_run_of("openocd openocd-esp32", "openocd") + openocd_ports(port, gdb) + start;
     }},
    {"esp", "openocd", "openocd-esp32", "reset halt",
     [](const Board& b, const std::string& port, bool gdb, std::string* why) {
         const std::string start = openocd_start(b);
         if (start.empty()) return *why = "OpenOCD needs the board's chip, or flash.interface and flash.target", std::string();
         return board_run_of("openocd-esp32 openocd", "openocd-esp32") + openocd_ports(port, gdb) + start;
     }},
    {"probe-rs", "gdb", "probe-rs", "reset halt",
     [](const Board& b, const std::string& port, bool, std::string* why) {
         if (b.chip.empty()) return *why = "probe-rs needs the board's chip", std::string();
         return board_run_of("probe-rs", "probe-rs") + " gdb" + probe_rs_options(b) + " --non-interactive --gdb-connection-string 127.0.0.1:" + port;
     }},
    {"pyocd", "gdb", "pyocd", "reset halt",
     [](const Board& b, const std::string& port, bool, std::string* why) {
         if (b.chip.empty()) return *why = "pyOCD needs the board's chip (its target type)", std::string();
         return board_run_of("pyocd", "pyocd") + " gdbserver" + pyocd_options(b) + " -M attach --persist -p " + port + " -T 0";
     }},
    {"jlink", "gdb", "JLinkGDBServerCLExe", "reset",
     [](const Board& b, const std::string& port, bool, std::string* why) {
         const std::string device = b.flash_device.empty() ? b.chip : b.flash_device;
         if (device.empty()) return *why = "The J-Link GDB Server needs the board's chip (its device), or flash.device", std::string();
         return board_run_of("JLinkGDBServerCLExe JLinkGDBServer", "JLinkGDBServerCLExe") + " -device " + sh_word(device) + " -if SWD -speed 4000 -nohalt -noir -nogui -port " + port +
                (b.probe.empty() ? std::string() : " -select " + sh_word("USB=" + b.probe));
     }},
};

ProbeServer server_of(const Board& b, const std::string& preset, u16 free_port, bool gdb, std::string* reset) {
    ProbeServer s;
    s.port = free_port;
    if (preset == "qemu" || preset == "renode") {  // (the simulator runs already, with its gdb port open)
        s.kind = "gdb";
        s.port = static_cast<u16>(std::atoi(!b.debug_port.empty() ? b.debug_port.c_str() : preset == "qemu" ? "1234" : "3333"));
        return s;
    }
    for (const ServerTool& t : kServers) {
        if (t.preset != preset) continue;
        s.kind = gdb ? "gdb" : t.kind, s.tool = t.tool;
        if (reset) *reset = t.reset;
        s.command = t.command(b, std::to_string(free_port), gdb, &s.why);
        // (The tool in the shell's place, so that it is what ends when it is told to.)
        if (const size_t i = s.command.find("; \"$S\""); i != std::string::npos) s.command.insert(i + 2, "exec ");
        if (s.why.empty()) s.command = board_prelude(b) + s.command;
        return s;
    }
    s.why = (preset.empty() ? std::string("Nothing says which tool the board's probe is reached with (board.debug)") : "blit does not start a server for the " + preset + " preset") +
            (gdb ? ": start one, and say where it is (\"gdb:127.0.0.1:3333\")" : ": start one, and say where it is (\"link\": \"gdb:127.0.0.1:3333\", or openocd: and its Tcl port)");
    return s;
}

}  // namespace

ProbeServer probe_server(const Board& b, const std::string& preset, u16 free_port) { return server_of(b, preset, free_port, false, nullptr); }
ProbeServer probe_gdb_server(const Board& b, const std::string& preset, u16 free_port, std::string* reset) {
    reset->clear();
    return server_of(b, preset, free_port, true, reset);
}

}  // namespace blit

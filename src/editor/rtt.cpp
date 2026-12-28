#include "rtt.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "elf.hpp"
#include "flash.hpp"
#include "json.hpp"
#include "missing.hpp"
#include "process.hpp"
#include "strutil.hpp"

extern char** environ;

namespace blit {

namespace {

// A gdb server's port as boarddebug.cpp sets it: the board's, else the
// preset's own.
int gdb_port(const Board& b, const std::string& preset) {
    if (!b.debug_port.empty()) return std::atoi(b.debug_port.c_str());
    return preset == "jlink" ? 2331 : 3333;
}

}  // namespace

RttElf rtt_elf(const Elf& elf) {
    RttElf r;
    r.ptr = elf.address_size();
    // (SEGGER's RTT, and the Rust crates that speak it, defmt-rtt and
    // rtt-target, name the control block `_SEGGER_RTT`: SEGGER_RTT.c, and
    // defmt-rtt 1.3.1 src/lib.rs's #[no_mangle] static.)
    for (const ElfSymbol& s : elf.symbols())
        if (s.name == "_SEGGER_RTT") {
            r.block = true;
            r.addr = s.value;
            r.size = s.size;
            break;
        }
    // (defmt's format strings are the symbols of the section its linker
    // script makes, `.defmt`: defmt 1.x defmt.x.in; defmt-print reads it,
    // decoder/src/elf2table/mod.rs.)
    r.defmt = elf.section(".defmt") != nullptr;
    return r;
}

bool rtt_defmt(std::string_view mode, const RttElf& elf, int channel, std::string_view name) {
    if (mode == "off" || (mode != "on" && !elf.defmt)) return false;
    return name.empty() ? channel == 0 : name == "defmt";
}

BoardStreams board_streams(const Board& b, const std::string& p, const RttElf& elf, const std::function<u16()>& free_port, const std::string& files,
                           bool standalone) {
    BoardStreams s;
    if (!b.rtt && !b.semihosting && !b.swo) return s;
    // (The board's own ports where it names them: channel n at port + n;
    // else a free port for each.)
    const u16 base = b.rtt_port > 0 ? static_cast<u16>(b.rtt_port) : 0;
    auto channel_port = [&](int ch) { return base ? static_cast<u16>(base + ch) : free_port(); };
    auto semi_port = [&] { return b.semihosting_port > 0 ? static_cast<u16>(b.semihosting_port) : free_port(); };
    u64 addr = elf.addr, size = elf.size;
    if (!b.rtt_address.empty()) {
        addr = std::strtoull(b.rtt_address.c_str(), nullptr, 0);
        if (!size) size = 0x400;  // (OpenOCD reads only the header there, and the channels it points to)
    }
    const bool have_addr = addr != 0;
    // The channels a tool is told of up front (those that do not list them:
    // pyOCD, J-Link), else channel 0.
    std::vector<int> chans = b.rtt_channels;
    if (chans.empty()) chans.push_back(0);
    auto channel_tab = [&](int ch, u16 port, std::string greeting) {
        StreamPlan t;
        t.kind = "rtt";
        t.channel = ch;
        t.port = port;
        t.greeting = std::move(greeting);
        t.defmt = rtt_defmt(b.rtt_defmt, elf, ch, {});
        t.name = "RTT " + std::to_string(ch) + (t.defmt ? ": defmt" : "");
        t.input = !t.defmt;
        s.tabs.push_back(std::move(t));
    };
    auto output_tab = [&](u16 port, bool listen) {
        StreamPlan t;
        t.kind = "semihosting";
        t.name = "Board output";
        t.port = port;
        t.listen = listen;
        s.tabs.push_back(std::move(t));
    };
    const bool arm = !esp_chip(b.chip);

    if (p == "openocd" || p == "esp") {
        if (b.rtt) {
            const u16 tcl_port = have_addr ? free_port() : 0;
            if (!have_addr) {
                s.notes.push_back("RTT through OpenOCD needs the control block's address: the ELF has no _SEGGER_RTT symbol (board.rtt.address gives it)");
            } else if (!tcl_port) {
                s.notes.push_back("RTT through OpenOCD needs a free port for its Tcl server, and none could be had");
            } else {
                // (OpenOCD's Tcl server on a port of its own; the RTT driver
                // sets RTT up through it once the board runs, apprtt.cpp.)
                s.tcl_port = tcl_port;
                s.rtt_base = base;
                s.openocd_words = " -c " + sh_word("tcl_port " + std::to_string(tcl_port));
                // (RAM outlives a reset: the last run's control block is
                // still there, its ring written over by the flash loader's
                // code (OpenOCD's work area is at the start of the same
                // RAM), and what it holds would come out as this run's. So
                // the chip is reset and the block zeroed as OpenOCD starts,
                // before its Tcl server answers the driver; the program
                // makes the block anew.)
                const u64 n = addr == elf.addr && elf.size ? elf.size : 16;  // (its name alone, where the ELF does not say)
                if (arm && !standalone && !(addr % 4) && n <= 4096)
                    s.openocd_fresh = " -c init -c " + sh_word("catch {reset halt; mww " + hex_u64(addr) + " 0 " + std::to_string((n + 3) / 4) + "}");
            }
        }
        if (b.semihosting) {
            if (!arm) {
                s.notes.push_back("Semihosting through Espressif's OpenOCD is not one blit reaches: its output goes to OpenOCD's own console");
            } else {
                // (OpenOCD 0.12 src/target/semihosting_common.c lines 2041-2055:
                // `arm semihosting enable`, `arm semihosting_redirect tcp PORT
                // all`, both for a target that runs: after `init`. Its `stdio`
                // alone leaves out SYS_WRITE0 and SYS_WRITEC: an STM32H743's went
                // to OpenOCD's own output.)
                const u16 semi = semi_port();
                const std::string on = "arm semihosting enable", to = "arm semihosting_redirect tcp " + std::to_string(semi) + " all";
                // (A program that printed before this OpenOCD came stands at its
                // `bkpt 0xAB` still, as an STM32H743's did after a reset, and
                // is sent on, its text taken then. One halted anywhere else
                // was halted by someone, and stays so. -force: the pc OpenOCD
                // has at first is 0.)
                const std::string go = "catch {if {[[target current] curstate] eq \"halted\" && [lindex [read_memory [lindex [get_reg -force pc] 1] 16 1] 0] == 0xbeab} resume}";
                if (standalone) s.openocd_words += " -c init -c " + sh_word(on) + " -c " + sh_word(to) + " -c " + sh_word(go);
                else s.after.push_back("monitor " + on), s.after.push_back("monitor " + to);
                output_tab(semi, false);
            }
        }
    } else if (p == "pyocd") {
        if (b.rtt) {
            // (pyOCD 0.46.1 utility/rtt_manager.py, RTTConfig: the `rtt`
            // option, a list of {control-block: {address, size} or
            // {auto-detect}, channel: [{number, mode: server, port}]}; the gdb
            // server looks for the block every 10 ms while the board runs,
            // gdbserver/gdbserver.py lines 299 and 490-500.)
            std::string y = "rtt:\n  - control-block:\n";
            if (have_addr) y += "      address: " + hex_u64(addr) + "\n" + (size ? "      size: " + std::to_string(size) + "\n" : std::string());
            else y += "      auto-detect: true\n";
            y += "    channel:\n";
            for (const int ch : chans) {
                const u16 port = channel_port(ch);
                y += "      - number: " + std::to_string(ch) + "\n        mode: server\n        port: " + std::to_string(port) + "\n";
                channel_tab(ch, port, {});
            }
            s.pyocd_config = std::move(y);
            s.pyocd_path = files + ".yaml";
            s.rtt_base = base;
            s.server_words += " --config " + sh_word(s.pyocd_path);
        }
        if (b.semihosting) {
            // (-S, and its console on the telnet port, -T: v0.46.1
            // subcommands/gdbserver_cmd.py lines 62 and 85, utility/stdio.py's
            // StdioServer for semihost_console_type "telnet", the default.)
            // A debug session gives its own server that port; one started for
            // the board's output alone is told it here.
            const int console = gdb_port(b, p) + 1;
            s.server_words += " -S";
            if (standalone) s.server_words += " -T " + std::to_string(console);
            output_tab(static_cast<u16>(console), false);
        }
    } else if (p == "jlink") {
        if (b.rtt) {
            // (SEGGER's J-Link GDB Server: -RTTTelnetPort, 19021 by default;
            // a channel other than 0 chosen by "$$SEGGER_TELNET_ConfigStr=
            // RTTCh;N$$" sent within 100 ms of connecting (kb.segger.com,
            // "J-Link RTT TELNET Channel"); the block where `SetRTTAddr` says,
            // else looked for in RAM.)
            const u16 telnet = base ? base : free_port();
            s.server_words += " -RTTTelnetPort " + std::to_string(telnet);
            if (have_addr && !standalone) s.after.push_back("monitor exec SetRTTAddr " + hex_u64(addr));
            for (const int ch : chans) channel_tab(ch, telnet, jlink_channel(ch));
        }
        if (b.semihosting) {
            if (standalone) {
                s.notes.push_back("J-Link's semihosting is turned on through gdb: it comes with a debug session");
            } else {
                // (`monitor semihosting enable`, and its output to the telnet
                // client: `monitor semihosting IOClient 1`, on -telnetport.)
                s.after.emplace_back("monitor semihosting enable");
                s.after.emplace_back("monitor semihosting IOClient 1");
                output_tab(static_cast<u16>(gdb_port(b, p) + 2), false);
            }
        }
    } else if (p == "qemu") {
        if (b.rtt) s.notes.push_back("QEMU has no RTT (no probe reads the board's memory); semihosting is its way out");
        // (The machine's first UART, its console on a board, to a tab: QEMU
        // serves it, and the tab connects. With none (-serial none) a UART
        // that waits for its FIFO to drain, as sifive_e's does, never goes on;
        // unconnected, what it writes is dropped.)
        if (!standalone)
            if (const u16 port = free_port()) {
                s.qemu_serial = "tcp:127.0.0.1:" + std::to_string(port) + ",server=on,wait=off";
                StreamPlan t;
                t.kind = "uart";
                t.name = "QEMU UART0";
                t.port = port;
                s.tabs.push_back(std::move(t));
            }
        if (b.semihosting && !standalone) {
            // (QEMU 11.1.3 semihosting/arm-compat-semi.c: a SYS_OPEN of ":tt"
            // is QEMU's own stdout, lines 417-432, and SYS_WRITEC and
            // SYS_WRITE0 go to the -semihosting-config chardev, lines 460-476
            // (else to its stderr: semihosting/console.c line 117). With
            // target=gdb, gdb 18.1's DAP sends none of what the program writes
            // as an event. So QEMU does the calls, beside gdb, its stdout and
            // a file chardev both appending to one file: boarddebug.cpp.)
            s.server_out = files + "-out.txt";
            s.qemu_words = " -semihosting-config enable=on,target=native,chardev=blitsh -chardev " + sh_word("file,id=blitsh,append=on,path=" + s.server_out);
            StreamPlan t;
            t.kind = "semihosting";
            t.name = "Board output";
            t.file = s.server_out;
            t.input = false;
            t.defmt = b.semihosting_defmt == "on";  // (defmt-semihosting's frames)
            s.tabs.push_back(std::move(t));
        }
    } else if (p == "probe-rs") {
        // (probe-rs 0.32.0's gdb server, cmd/gdb_server, has neither: RTT and
        // semihosting are its DAP server's, cmd/dap_server/server/core_data.rs.)
        if (!standalone) {
            if (b.rtt) s.notes.push_back("probe-rs's gdb server has no RTT, and one probe-rs at a time has the probe: RTT opens once the session ends (\"Open the board's RTT\"), or debug through the openocd preset");
            if (b.semihosting) s.notes.push_back("probe-rs's gdb server does not take semihosting: the openocd or pyocd preset does");
        }
    } else {
        if (b.rtt) s.notes.push_back("The " + p + " preset has no RTT blit reaches");
        if (b.semihosting) s.notes.push_back("The " + p + " preset's semihosting goes to gdb's console, not to a tab");
    }
    if (b.swo) {
        if (!arm) {
            s.notes.push_back("SWO is a Cortex-M's: an ESP32 has none");
        } else if (p != "openocd") {
            s.notes.push_back("SWO is reached through OpenOCD (board.debug = \"openocd\"): the " + p + " preset's is not one blit reads yet");
        } else if (!b.swo_cpu_hz) {
            s.notes.push_back("SWO needs the core's clock, which the TPIU divides down to the pin's speed: board.swo.cpu_hz (168000000 for an STM32F407 at full speed)");
        } else if (const u16 port = b.swo_port > 0 ? static_cast<u16>(b.swo_port) : free_port(); !port) {
            s.notes.push_back("SWO needs a free port for OpenOCD to serve the trace on, and none could be had");
        } else {
            if (standalone && s.openocd_words.find(" -c init") == std::string::npos) s.openocd_words += " -c init";  // (semihosting's may have it)
            for (const std::string& c : swo_commands(b, port)) {
                if (standalone) s.openocd_words += " -c " + sh_word(c);
                else s.after.push_back("monitor " + c);
            }
            StreamPlan t;
            t.kind = "swo";
            t.name = "SWO";
            t.port = port;
            t.input = false;
            s.tabs.push_back(std::move(t));
        }
    }
    return s;
}

namespace {
constexpr std::string_view kSwoRefused = "blit-swo: not enabled", kSwoUnclocked = "blit-swo: no trace clock";
}

std::string swo_refused(std::string* said) {
    // (A line of its own: not the command, which gdb or a log may repeat.)
    std::string why;
    for (size_t at = 0; at < said->size();) {
        const size_t nl = said->find('\n', at), end = nl == std::string::npos ? said->size() : nl + 1;
        std::string_view line = std::string_view(*said).substr(at, (nl == std::string::npos ? end : nl) - at);
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (line == kSwoRefused || line == kSwoUnclocked) {
            why = line == kSwoUnclocked ? "SWO has no clock, so its tab stays empty: the core runs from PLL1, whose R output is off. Turn it on in the program (DIVR1EN in RCC_PLLCFGR)"
                                        : "OpenOCD could not set up the chip's SWO output, so the SWO tab stays empty";
            said->erase(at, end - at);
        } else {
            at = end;
        }
    }
    return why;
}

std::vector<std::string> swo_commands(const Board& b, u16 port) {
    // (OpenOCD 0.12's TPIU/SWO objects, src/target/arm_tpiu_swo.c: the
    // target's config makes one (`tpiu create $_CHIPNAME.tpiu`), `tpiu
    // names` lists them; `configure -protocol uart -output :PORT` serves
    // what comes on a TCP port, the formatter off; `enable` once the target
    // is examined (after init). Then the ITM's ports, and what the DWT
    // sends, set up by hand: DEMCR.TRCENA, ITM_LAR's key, ITM_TCR (ITMENA,
    // TSENA, SYNCENA, TXENA, TraceBusID 1), DWT_CTRL (CYCCNTENA, POSTPRESET
    // 15 and CYCTAP: a PC sample every 16 x 1024 cycles, SYNCTAP 1 for the
    // syncs, PCSAMPLENA, EXCTRCENA): ARMv7-M ARM C1.6 to C1.8.)
    const std::string tpiu = "[lindex [tpiu names] 0]";
    const int baud = b.swo_baud > 0 ? b.swo_baud : 2000000;
    // (An STM32H7's trace clock is PLL1's R output while PLL1's P is the
    // core's. With that off, the first look at the SWO block hangs the bus
    // it is on, and probe-rs finds no chip until a reset (an STM32H743's:
    // SwdApFault). So it is asked first: RCC_CFGR's SWS, 3 for PLL1, and
    // RCC_PLLCFGR's DIVR1EN.)
    u32 dwt = 1u | 15u << 1 | 1u << 9 | 1u << 10;
    if (b.swo_pc) dwt |= 1u << 12;
    if (b.swo_exceptions) dwt |= 1u << 16;
    char w[64];
    std::snprintf(w, sizeof w, "mww 0xE0001000 0x%08X", dwt);
    // (All in one: an ITM whose trace has no way out stays busy, and `itm
    // ports on` then fails too. Caught, as on its command line OpenOCD would
    // end, and RTT with it.)
    std::string enable = tpiu + " enable; itm ports on; mmw 0xE000EDFC 0x01000000 0; mww 0xE0000FB0 0xC5ACCE55; mww 0xE0000E80 0x0001000F; " + w;
    if (h7_chip(b))
        enable = "if {([read_memory 0x58024410 32 1] >> 3 & 7) == 3 && !([read_memory 0x5802442C 32 1] >> 18 & 1)} {echo \"" + std::string(kSwoUnclocked) + "\"} else {" + enable + "}";
    return {
        tpiu + " configure -protocol uart -output :" + std::to_string(port) + " -traceclk " + std::to_string(b.swo_cpu_hz) + " -pin-freq " + std::to_string(baud) + " -formatter off",
        "if {[catch {" + enable + "}]} {echo \"" + std::string(kSwoRefused) + "\"}",
    };
}

std::string jlink_channel(int n) { return n ? "$$SEGGER_TELNET_ConfigStr=RTTCh;" + std::to_string(n) + "$$" : std::string(); }

// ---------------------------------------------------------------- OpenOCD's Tcl port

bool board_live(BoardStreams* s, const std::string& p, const std::function<u16()>& free_port, std::string* why) {
    if (p == "openocd" || p == "esp") {
        if (!s->tcl_port) {
            s->tcl_port = free_port();
            if (!s->tcl_port) return *why = "Live watch needs a free port for OpenOCD's Tcl server, and none could be had", false;
            s->openocd_words += " -c " + sh_word("tcl_port " + std::to_string(s->tcl_port));
        }
        s->live_kind = "openocd", s->live_port = s->tcl_port;
        return true;
    }
    if (p == "qemu") {
        const u16 port = free_port();
        if (!port) return *why = "Live watch needs a free port for QEMU's QMP, and none could be had", false;
        s->qemu_words += " -qmp " + sh_word("tcp:127.0.0.1:" + std::to_string(port) + ",server=on,wait=off");
        s->live_kind = "qemu", s->live_port = port;
        return true;
    }
    *why = p == "probe-rs" ? "Live watch goes through OpenOCD's Tcl port or QEMU: probe-rs's gdb server holds the probe alone (board.debug = \"openocd\" for an ST-LINK or CMSIS-DAP board)"
                           : "Live watch is not had through " + p + " yet: OpenOCD's Tcl port and QEMU are its ways";
    return false;
}

std::string tcl_command(std::string_view line) { return std::string(line) + '\x1a'; }

std::vector<std::string> tcl_answers(std::string& buf) {
    std::vector<std::string> out;
    size_t at = 0;
    for (size_t z; (z = buf.find('\x1a', at)) != std::string::npos; at = z + 1) out.emplace_back(buf.substr(at, z - at));
    buf.erase(0, at);
    return out;
}

bool tcl_channels(std::string_view a, std::vector<RttChannel>* up, std::vector<RttChannel>* down) {
    up->clear();
    down->clear();
    if (a.find("Channels: up=") == std::string_view::npos) return false;
    std::vector<RttChannel>* into = nullptr;
    for (size_t at = 0; at < a.size();) {
        size_t nl = a.find('\n', at);
        if (nl == std::string_view::npos) nl = a.size();
        std::string_view line = a.substr(at, nl - at);
        at = nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        if (line == "Up-channels:") into = up;
        else if (line == "Down-channels:") into = down;
        else if (into && !line.empty() && line[0] >= '0' && line[0] <= '9') {
            // "I: NAME SIZE FLAGS" (a name may have spaces: the last two words are numbers)
            const size_t colon = line.find(": ");
            if (colon == std::string_view::npos) continue;
            RttChannel c;
            c.number = std::atoi(std::string(line.substr(0, colon)).c_str());
            std::string_view rest = line.substr(colon + 2);
            for (int k = 0; k < 2; ++k)
                if (const size_t sp = rest.rfind(' '); sp != std::string_view::npos) rest = rest.substr(0, sp);
            c.name = std::string(rest);
            into->push_back(std::move(c));
        }
    }
    return true;
}

// ---------------------------------------------------------------- defmt-print's records

const char* defmt_level_name(int level) {
    static const char* const kNames[] = {"", "TRACE", "DEBUG", "INFO", "WARN", "ERROR"};
    return level >= 0 && level <= 5 ? kNames[level] : "";
}

bool defmt_parse(std::string_view line, DefmtRecord* r, int* schema) {
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.remove_suffix(1);
    if (line.empty() || line.front() != '{') return false;
    json::Doc d;
    if (!d.parse(std::string(line))) return false;
    const json::Value v = d.root();
    if (const json::Value s = v["schema_version"]; s.exists()) {
        *schema = static_cast<int>(s.integer());
        return false;
    }
    if (!v["data"].exists() && !v["level"].exists()) return false;
    *r = {};
    r->data = std::string(v["data"].str());
    r->host_ns = static_cast<u64>(v["host_timestamp"].integer());
    r->target_ts = std::string(v["target_timestamp"].str());
    std::string level(v["level"].str());
    for (char& c : level) c = static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
    for (int k = 1; k <= 5; ++k)
        if (level == defmt_level_name(k)) r->level = k;
    r->file = std::string(v["location"]["file"].str());
    r->line = static_cast<u32>(v["location"]["line"].integer());
    return true;
}

std::string defmt_line(const DefmtRecord& r) {
    // (defmt-print's own colours: defmt-print-v1.2.0 decoder/src/log/format/
    // mod.rs lines 754-758, error red, warn yellow, info green, debug bright
    // white, trace bright black.)
    static const char* const kInk[] = {"", "\x1b[90m", "\x1b[97m", "\x1b[32m", "\x1b[33m", "\x1b[31m"};
    std::string out;
    if (!r.target_ts.empty()) out += r.target_ts + " ";
    if (r.level) {
        std::string name = defmt_level_name(r.level);
        name.resize(5, ' ');
        out += std::string(kInk[r.level]) + name + "\x1b[0m ";
    }
    out += r.data;
    if (!r.file.empty()) out += "  \x1b[2m" + r.file + (r.line ? ":" + std::to_string(r.line) : std::string()) + "\x1b[0m";
    out += "\r\n";
    return out;
}

// ---------------------------------------------------------------- programs

Spawned spawn_piped(const std::vector<std::string>& argv, const std::string& dir, bool in, bool out, bool err, std::string* why) {
    Spawned s;
    ProcessSpec spec;
    spec.argv = argv;
    spec.cwd = dir;
    spec.in = in ? Stdio::kPipe : Stdio::kNull;
    spec.out = out ? Stdio::kPipe : Stdio::kNull;
    spec.err = err ? Stdio::kPipe : Stdio::kNull;
    spec.group = true;  // (a group of its own: ending it ends what a shell line started)
    Process p;
    if (std::string e; !process_start(spec, &p, &e)) {
        *why = errno == ENOENT && !argv.empty() && argv[0].find('/') == std::string::npos ? not_installed(argv[0], {}) : (argv.empty() ? std::string() : argv[0]) + ": " + e;
        return s;
    }
    s.pid = p.pid, s.in = p.in, s.out = p.out, s.err = p.err;
    for (const int fd : {s.in, s.out, s.err})
        if (fd >= 0) ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    return s;
}

void spawn_end(Spawned& s, int grace_ms) {
    for (int* fd : {&s.in, &s.out, &s.err})
        if (*fd >= 0) ::close(*fd), *fd = -1;
    if (s.pid > 0) (void)process_end({.pid = s.pid, .group = true}, grace_ms);
    s.pid = -1;
}

}  // namespace blit

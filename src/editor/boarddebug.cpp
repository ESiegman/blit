#include "boarddebug.hpp"
#include "amdtools.hpp"

#include <cctype>
#include <cstdlib>
#include <format>
#include <random>

#include "elf.hpp"
#include "esptools.hpp"
#include "flash.hpp"
#include "json.hpp"
#include "mcuboards.hpp"
#include "missing.hpp"
#include "strutil.hpp"
#include "zephyrproj.hpp"

namespace blit {

namespace {

// A chip's name as the tables have it: "ESP32-S3" is "esp32s3".
std::string key_of(std::string_view chip) {
    std::string out;
    for (const char c : chip)
        if (c != '-' && c != '_' && c != ' ') out += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    return out;
}

// The ESP32s whose cores are Xtensa (the rest are RISC-V).
bool xtensa_esp(std::string_view key) { return key == "esp32" || key.starts_with("esp32s"); }

// What the command line starts with, after amd_function(): a program found
// among some (the first on the PATH of the machine it runs on, else where
// AMD installs its hw_server and gdbs; NAME:ARCH only if that gdb can
// set that architecture; with $BLIT_PY set, only a gdb built with Python),
// else said missing, by a marker the session's failure reads (board_missing).
constexpr std::string_view kHelpers =
    "pick() { for w in path amd; do for p; do n=${p%%:*}; a=${p#\"$n\"}; a=${a#:}; "
    "if [ $w = amd ]; then n=$(amd \"$n\"); [ -n \"$n\" ] || continue; else command -v \"$n\" >/dev/null 2>&1 || continue; fi; "
    "[ \"$a\" != py ] || { \"$n\" -nx -batch -ex 'python print(1)' 2>/dev/null | grep -q 1 || continue; a=; }; "
    "[ -z \"$a\" ] || \"$n\" -nx -batch -ex \"set architecture $a\" >/dev/null 2>&1 || continue; "
    "[ -z \"${BLIT_PY:-}\" ] || \"$n\" -nx -batch -ex 'python print(1)' 2>/dev/null | grep -q 1 || continue; printf '%s' \"$n\"; return 0; done; done; return 1; }; "
    "missing() { echo \"blit-no-debugger: $1\" >&2; exit 127; }; ";

// A gdb command (Python) that has gdb's DAP say a new thread without
// taking the program to be running again (where gdb is started, below).
constexpr std::string_view kThreadsSaid =
    "python import gdb; from gdb.dap import events as e; gdb.events.new_thread.disconnect(e._new_thread); "
    "gdb.events.new_thread.connect(lambda ev: e.thread_event(ev, 'started'))";

// Another that has gdb's DAP stop a running board before it lets go of it.
// gdb can neither detach from a gdb server's target nor kill it while it
// runs ("Cannot execute this command while the target is running"), so gdb
// 18.1 waited for an answer that never came until blit killed it, 10 s
// later, the probe held meanwhile (OpenOCD 0.12.0 and an STM32H743,
// 2026-12-27). The stop is waited for on the DAP's own thread, 2 s at most,
// as gdb's has to be free to see it.
constexpr std::string_view kStoppedFirst =
    "python exec(\"\"\"\n"
    "import gdb, gdb.dap, sys, time\n"
    "s = sys.modules['gdb.dap.server']\n"  // (the name gdb.dap.server is its Server by now)
    "def first(old):\n"
    "    def running(): return (t := gdb.selected_thread()) is not None and t.is_running()\n"
    "    def end(**args):\n"
    "        try:\n"
    "            if s.send_gdb_with_response(running):\n"
    "                s.send_gdb_with_response(lambda: gdb.execute('interrupt'))\n"
    "                until = time.monotonic() + 2\n"
    "                while time.monotonic() < until and s.send_gdb_with_response(running): time.sleep(0.02)\n"
    "        except Exception: pass\n"
    "        return old(**args)\n"
    "    return end\n"
    "s._commands['disconnect'] = first(s._commands['disconnect'])\n"
    "\"\"\")";

// And one that has the DAP's attach say what the gdb server it started
// printed, when that fails (kServerSaid): gdb runs its `target remote` with
// what it prints kept back, and drops it with the error, "Remote connection
// closed" being all that is left of OpenOCD's word of why (gdb 18.1's
// gdb/dap/startup.py, exec_and_log). Here it goes to a file instead. On
// Linux gdb does not even read it: a server that ends with gdb's first
// packet unread resets the socket between them, and gdb gives up at that
// ("error while reading: Connection reset by peer") before it looks at what
// the server printed. So there it prints to a pipe of blit's own, passed on
// to gdb's errors, where gdb would have put it, once connected. (By its
// place in /proc: gdb closes its other files in what it starts.)
constexpr std::string_view kServerHeard =
    "python exec(\"\"\"\n"
    "import gdb, gdb.dap, os, sys, tempfile, threading\n"
    "l = sys.modules['gdb.dap.launch']\n"
    "class Said:\n"
    "    def __init__(self):\n"
    "        self.words, self.on, (self.r, self.w) = b'', False, os.pipe()\n"
    "        self.thread = threading.Thread(target=self.read, daemon=True)\n"
    "        self.thread.start()\n"
    "    def read(self):\n"
    "        while b := os.read(self.r, 4096):\n"
    "            if self.on: os.write(2, b)\n"
    "            else: self.words += b\n"
    "        os.close(self.r)\n"
    "def heard(old):\n"
    "    def run(cmd):\n"
    "        if not cmd.startswith('target remote |'): return old(cmd)\n"
    "        why, said = None, None\n"
    "        if sys.platform == 'linux':\n"
    "            said = Said()\n"
    "            at = '/proc/%d/fd/%d' % (os.getpid(), said.w)\n"
    "            cmd = 'target remote | [ -w ' + at + ' ] && exec 2>' + at + ';' + cmd[15:]\n"
    "        with tempfile.TemporaryFile() as f:\n"
    "            gdb.flush()\n"
    "            kept = os.dup(1), os.dup(2)\n"
    "            os.dup2(f.fileno(), 1), os.dup2(f.fileno(), 2)\n"
    "            try: gdb.execute(cmd, True)\n"
    "            except gdb.error as e: why = str(e)\n"
    "            finally:\n"
    "                gdb.flush(), gdb.flush(gdb.STDERR)\n"
    "                for n, k in enumerate(kept, 1): os.dup2(k, n), os.close(k)\n"
    "            words = b''\n"
    "            if said:\n"
    "                said.on = why is None\n"
    "                os.close(said.w)\n"
    "                if why is not None: said.thread.join(1)\n"
    "                words = said.words\n"
    "            f.seek(0)\n"
    "            if why is not None: raise l.DAPException(why + '\\\\nThe gdb server said:\\\\n' + (words + f.read()).decode(errors='replace'))\n"
    "    return run\n"
    "l.exec_and_log = heard(l.exec_and_log)\n"
    "\"\"\")";

// The gdbs for a machine, in the order looked for. ELF's e_machine: 40 Arm,
// 94 Xtensa, 243 RISC-V. Espressif's Xtensa gdbs are one for each chip
// (ESP-IDF 6.1's xtensa-esp-elf-gdb 17.1 has xtensa-esp32-elf-gdb,
// -esp32s2- and -esp32s3-, each choosing the build for the Python it
// finds); its RISC-V one is for all of its RISC-V chips. Last, the plain
// gdb, NAME:ARCH: taken only if it is built for that architecture (Arch
// Linux's and Fedora's are built for them all; a Debian's or Homebrew's
// for the machine's own alone).
// AArch64 is 183, MicroBlaze 189; its older ones are big-endian, so that od
// below reads the number the other way round.
struct ElfMachine {
    int number;
    std::string_view gdbs, qemu, qemu64;  // (qemu64: a 64-bit ELF's, where the number is both's)
};
constexpr ElfMachine kMachines[] = {
    {40, "arm-none-eabi-gdb gdb-multiarch gdb:arm", "qemu-system-arm", ""},
    {94, "", "qemu-system-xtensa", ""},  // (gdbs_for's)
    {243, "riscv32-esp-elf-gdb riscv64-unknown-elf-gdb riscv-none-elf-gdb riscv64-elf-gdb gdb-multiarch gdb:riscv:rv32", "qemu-system-riscv32", "qemu-system-riscv64"},
    {183, "aarch64-none-elf-gdb aarch64-elf-gdb aarch64-linux-gnu-gdb gdb-multiarch gdb:aarch64", "qemu-system-aarch64", ""},
    {189, "mb-gdb microblazeel-xilinx-elf-gdb microblaze-xilinx-elf-gdb gdb-multiarch gdb:MicroBlaze", "qemu-system-microblazeel qemu-system-microblaze", ""},
    {83, "avr-gdb gdb-multiarch gdb:avr", "qemu-system-avr", ""},
    {105, "msp430-elf-gdb gdb-multiarch gdb:msp430", "qemu-system-msp430", ""},  // (QEMU has none: said to be missing by that name)
    {189 << 8, "mb-gdb microblaze-xilinx-elf-gdb microblazeel-xilinx-elf-gdb gdb-multiarch gdb:MicroBlaze", "qemu-system-microblaze", ""},
};
std::string gdbs_for(int machine, std::string_view key) {
    if (machine == 94) return xtensa_esp(key) ? "xtensa-" + std::string(key) + "-elf-gdb" : std::string("xtensa-esp32s3-elf-gdb xtensa-esp32-elf-gdb xtensa-esp32s2-elf-gdb");
    for (const ElfMachine& m : kMachines)
        if (m.number == machine) return std::string(m.gdbs);
    return std::string(kMachines[0].gdbs);
}

std::string with_bars(std::string list) {
    for (char& c : list)
        if (c == ' ') c = '|';
    return list;
}

// Lines of sh for the machine an ELF is for, read from its header where they
// run (`elf`: a word of sh's): what `run` says for each of kMachines, and,
// given none, for an ELF of another or not there.
template <class Run>
std::string by_machine_sh(const std::string& elf, Run run) {
    std::string sh = "case $(od -An -tu2 -j18 -N2 " + elf + " 2>/dev/null | tr -d ' \\n') in ";
    for (const ElfMachine& m : kMachines) sh += std::to_string(m.number) + ") " + run(&m) + " ;; ";
    return sh + "*) " + run(static_cast<const ElfMachine*>(nullptr)) + " ;; esac; ";
}

std::string json_of(std::string_view s) {
    std::string out;
    json::quote(out, s);
    return out;
}

}  // namespace

std::vector<std::string> qemu_programs(int elf_machine, bool wide) {
    std::vector<std::string> out;
    for (const ElfMachine& m : kMachines)
        if (m.number == elf_machine)
            for (const std::string_view w : str_split(wide && !m.qemu64.empty() ? m.qemu64 : m.qemu, ' ')) out.emplace_back(w);
    return out;
}

std::string qemu_programs_sh(const std::string& elf) {
    return by_machine_sh(elf, [&](const ElfMachine* m) {
        if (!m) m = &kMachines[0];
        return "Q='" + std::string(m->qemu) + "'" + (m->qemu64.empty() ? std::string() : "; [ \"$(od -An -tu1 -j4 -N1 " + elf + " | tr -d ' ')\" = 2 ] && Q='" + std::string(m->qemu64) + "'");
    });
}

// A chip's name as the tables have it: "STM32F4-05 VG" is "stm32f405vg".
static std::string plain_chip(std::string_view chip) {
    std::string out;
    for (const char c : chip)
        if (c != '-' && c != '_' && c != ' ') out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// The machine QEMU has for a chip: the microcontroller boards in QEMU 9's
// qemu-system-arm -M help. "" when it has none.
static std::string_view qemu_machine_of(std::string_view plain) {
    static constexpr std::pair<std::string_view, std::string_view> kMachine[] = {
        {"stm32f100", "stm32vldiscovery"}, {"stm32f205", "netduino2"}, {"stm32f405", "netduinoplus2"}, {"stm32l475", "b-l475e-iot01a"},
        {"nrf51", "microbit"},             {"lm3s6965", "lm3s6965evb"}, {"lm3s811", "lm3s811evb"},
    };
    for (const auto& [chip, machine] : kMachine)
        if (plain.starts_with(chip)) return machine;
    return {};
}

std::string qemu_machine(const Board& b, std::string* why) {
    if (!b.debug_machine.empty()) return b.debug_machine;
    const std::string c = plain_chip(b.chip);
    if (c.empty()) return *why = "QEMU needs the board's machine: debug.machine (as qemu-system-arm -M help names it), or the chip", std::string();
    if (const std::string_view machine = qemu_machine_of(c); !machine.empty()) return std::string(machine);
    // (An ESP32's, in Espressif's QEMU: esp32, esp32c3, esp32s3, the chip's
    // own name.)
    if (c.starts_with("esp32")) return c;
    const bool mcu = c.starts_with("stm32") || c.starts_with("nrf5") || c.starts_with("rp2") || c.starts_with("samd") || c.starts_with("atsam") || c.starts_with("mimxrt") || c.starts_with("lpc");
    if (!mcu) return b.chip;  // (perhaps a machine's name itself: as the board says)
    return *why = "QEMU has no machine for " + b.chip + ": debug.machine names one of qemu-system-arm -M help (mps2-an500 for a generic Cortex-M7, mps2-an386 for a Cortex-M4, mps2-an385 for a Cortex-M3)",
           std::string();
}

// (Both on the one device, whose properties follow its "+-o NAME" line, in decimal.)
std::string ioreg_device_awk(const std::string& vid, const std::string& pid) {
    auto number = [](const std::string& hex) { return std::to_string(std::strtoul(hex.c_str(), nullptr, 16)); };
    return "/[+]-o /{v=p=0} /\"idVendor\" = " + number(vid) + "$/{v=1} /\"idProduct\" = " + number(pid) + "$/{p=1} v&&p{f=1;exit} END{exit !f}";
}

std::string board_preset(const Board& b) {
    if (b.debug == "west" && zephyr_runner_for(b, true) == "qemu") return "west-qemu";
    if (!b.debug.empty()) return b.debug;
    // (An AVR's is simulated, by simavr: none of the servers here speaks an
    // AVR's debugWIRE or UPDI. An MSP430's is mspdebug, whatever its probe.)
    if (avr_chip(b.chip)) return simavr_chip(b.chip) ? "simavr" : "";
    if (msp430_chip(b.chip)) return "mspdebug";
    // (An ST-LINK board whose RTT, semihosting or SWO is on: OpenOCD, which serves
    // them while gdb debugs; probe-rs's gdb server has neither: rtt.hpp.)
    if (b.probe_kind == "stlink" && (b.rtt || b.semihosting || b.swo)) return "openocd";
    if (b.probe_kind == "ti-icdi" || b.probe_kind == "nulink" || b.probe_kind == "kitprog" || (b.probe_kind == "cmsis-dap" && b.flash.empty() && flash_tool_for(b) == "openocd")) return "openocd";
    if (b.probe_kind == "stlink" || b.probe_kind == "cmsis-dap" || b.probe_kind == "wch-link") return "probe-rs";
    if (b.probe_kind == "jlink") return "jlink";
    if (b.probe_kind == "esp-usb-jtag" || b.probe_kind == "esp-usb-bridge") return "esp";
    if (b.probe_kind == "blackmagic") return "blackmagic";
    return {};
}

std::string board_missing(std::string_view names, std::string_view host) {
    // (NAME:ARCH, a program taken only if built for that architecture: "a
    // gdb built for Arm".)
    auto said = [](std::string_view name) {
        const size_t colon = name.find(':');
        if (colon == std::string_view::npos) return std::string(name);
        const std::string_view arch = name.substr(colon + 1);
        return "a " + std::string(name.substr(0, colon)) + " built for " + (arch == "arm" ? std::string("Arm") : arch.starts_with("riscv") ? std::string("RISC-V") : std::string(arch));
    };
    std::string list;
    for (size_t at = 0; at <= names.size();) {
        size_t bar = names.find('|', at);
        if (bar == std::string_view::npos) bar = names.size();
        list += (list.empty() ? "" : "|") + said(names.substr(at, bar - at));
        at = bar + 1;
    }
    const size_t bar = list.find('|');
    if (bar == std::string::npos) return not_installed(list, host);
    std::string others = list.substr(bar + 1);
    for (size_t at; (at = others.find('|')) != std::string::npos;) others.replace(at, 1, ", ");
    return not_installed(list.substr(0, bar), host) + " (nor " + others + ")";
}

bool board_simulated(std::string_view preset) { return preset == "qemu" || preset == "renode" || preset == "wokwi" || preset == "simavr" || preset == "west-qemu" || preset == "dump"; }

BoardDebug board_debug(const Board& b, const std::string& elf, bool attach, bool load, const BoardStreams* streams) {
    BoardDebug d;
    if (streams) d.streams = *streams;
    const BoardStreams& st = d.streams;
    d.preset = board_preset(b);
    const std::string& p = d.preset;
    if (p.empty() && avr_chip(b.chip)) return d.why = b.chip + " is not one simavr simulates, and blit has no other debugger for an AVR", d;
    if (p.empty()) return d.why = "The board names no debug preset (board.debug), and its probe says none", d;
    const std::string key = key_of(b.chip);
    const bool sim = board_simulated(p);
    d.simulator = sim && !attach;
    d.flash = !attach && !sim;
    const std::string port = !b.debug_port.empty()                                     ? b.debug_port
                             : p == "probe-rs"                                         ? "1337"   // (probe-rs 0.32.0 cmd/gdb_server/mod.rs line 61)
                             : p == "jlink"                                            ? "2331"   // (SEGGER's UM08001, the GDB Server's -port)
                             : p == "hw_server"                                        ? "3000"   // (an Arm's: 3001 AArch64, 3002 MicroBlaze, 3003 of 64 bits, 3004 RISC-V, 3005 of 64 bits)
                             : p == "qemu" || p == "west-qemu" || p == "simavr"        ? "1234"   // (QEMU's -s, simavr's -g)
                             : p == "mspdebug"                                         ? "2000"   // (its manual's)
                             : p == "pyocd" || p == "renode" || p == "openocd" || p == "esp" || p == "wokwi" || p == "west" ? "3333"
                                                                                       : std::string();
    const std::string here = "127.0.0.1:" + port;

    // The gdb: the board's, else the one for the ELF's machine (read from
    // its header there, by od: an ELF not built yet says nothing, and the
    // chip decides), at 14 or later (which speaks DAP: gdb -i dap).
    const bool espressif = p == "esp" || esp_chip(b.chip) || b.probe_kind.starts_with("esp-");
    std::string sh = amd_function() + std::string(kHelpers) + (espressif ? esp_tools_sh() : std::string());
    const int guess = xtensa_esp(key) ? 94 : esp_chip(b.chip) || key.starts_with("ch32") || key.starts_with("gd32vf") ? 243 : avr_chip(b.chip) ? 83 : msp430_chip(b.chip) ? 105 : 40;
    if (!b.debug_gdb.empty()) {
        sh += "G=" + sh_word(b.debug_gdb) + "; ";
    } else {
        // (The project's SDK's first: a path with a space in it is none of the list's.)
        std::string own;
        for (const std::string& g : b.sdk_gdbs)
            if (g.find_first_of(" '\"") == std::string::npos) own += g + " ";
        sh += by_machine_sh(sh_word(elf), [&](const ElfMachine* m) { return "G='" + own + gdbs_for(m ? m->number : guess, key) + "'"; });
    }
    // (Of blit's own list the first built with Python, which gdb's DAP is
    // written in: the Arm GNU Toolchain's arm-none-eabi-gdb has none, and a
    // Linux's plain gdb, built for Arm too, does. With none that has, the first there is, whose
    // failure says so. Espressif's choose a build by the Python they find, below.)
    sh += std::string(b.debug_gdb.empty() && !espressif ? "g=$(BLIT_PY=1; pick $G) || " : "") + "g=$(pick $G) || missing \"$(echo $G | tr ' ' '|')\"; " + (espressif ? esp_gdb_python_sh() : std::string()) +
          "v=$(\"$g\" --version 2>/dev/null | sed -n '1s/.* \\([0-9][0-9]*\\)\\..*/\\1/p'); "
          "if [ \"${v:-0}\" -lt 14 ] 2>/dev/null; then echo \"$g $v is too old to be a debugger blit can use: 14 or newer speaks its protocol\" >&2; exit 127; fi; "
          "echo \"blit-debugger: gdb ($g)\" >&2; ";

    // What the session attaches to, and the gdb server, if any, started
    // beside gdb (its output where gdb's errors go).
    std::string target, server, extra;
    std::string socket;  // (a server's Unix socket, made by it, waited for before gdb starts and taken away after)
    std::string reset = "monitor reset halt";
    std::string servers;  // (the server's programs: the first there is run)
    auto server_named = [&](std::string_view programs) {  // ($BLIT_SERVER: the first there)
        servers = with_bars(std::string(programs));
        sh +="BLIT_SERVER=$(pick " + std::string(programs) + ") || missing '" + with_bars(std::string(programs)) + "'; export BLIT_SERVER; ";
    };
    auto words = [](std::initializer_list<std::string> list) {
        std::string out;
        for (const std::string& w : list)
            if (!w.empty()) out += " " + sh_word(w);
        return out;
    };
    if (p == "probe-rs") {
        // probe-rs's gdb server (`probe-rs gdb`, 0.32.0): --chip, --probe
        // VID:PID:SERIAL, --gdb-connection-string; `monitor reset halt` is
        // its own (cmd/gdb_server/target/monitor.rs lines 24-38). Its DAP
        // server has no function breakpoints (debugger.rs, its initialize
        // answer) and its console's `break` takes only `*address` or
        // file:line (repl_commands/breakpoint.rs line 31), so run to main,
        // "Break at a function" and gdb's commands are had through gdb.
        if (b.chip.empty()) return d.why = "probe-rs needs the board's chip", d;
        const std::string probe = probe_rs_probe(b);
        server_named("probe-rs");
        server = "\"$BLIT_SERVER\" gdb" + words({"--chip", b.chip}) + (probe.empty() ? std::string() : words({"--probe", probe})) + words({"--non-interactive", "--gdb-connection-string", here}) +
                 (b.debug_under_reset ? words({"--connect-under-reset"}) : std::string());
        target = here;
        // (The memory map probe-rs's server sends has the flash and the RAM
        // only: gdb then refuses to read anything else, so every peripheral
        // register (SysTick, the GPIO ports) "could not be read". What is
        // outside the map is read as any memory is.)
        d.after.emplace_back("set mem inaccessible-by-default off");
    } else if (p == "openocd" || p == "esp") {
        // OpenOCD started by gdb itself through a pipe (gdb's manual,
        // "Connecting to a Remote Target": target remote | COMMAND), with
        // `gdb_port pipe` (OpenOCD's manual, "GDB and OpenOCD"); its own
        // Tcl and telnet ports off, so that another OpenOCD is not in its
        // way. It ends when gdb lets go of it. Espressif's fork for an
        // ESP32, with its scripts (interface/esp_usb_jtag.cfg,
        // target/esp32s3.cfg: board/esp32s3-builtin.cfg is those two).
        if (openocd_interface(b).empty()) return d.why = "OpenOCD needs the probe's interface: flash.interface, or a probe of a kind it knows", d;
        if (openocd_target(b).empty()) return d.why = b.chip.empty() ? "OpenOCD needs the board's chip, or flash.target" : "OpenOCD has no target script blit knows for " + b.chip + ": flash.target", d;
        const bool esp = p == "esp" || esp_chip(b.chip);
        server_named(esp ? "openocd-esp32 openocd" : "openocd");
        // (Attaching to an ESP32 as it runs: its flash's size said to be
        // 0, as Espressif's gdb-attach handler otherwise resets the chip
        // when the program has turned memory protection on, as ESP-IDF's
        // do: v0.12.0-esp32-20260831 target/esp_common.cfg lines 313-330.
        // Breakpoints are then the core's own, two on an ESP32-S3.)
        // (Its Tcl port open when RTT is driven through it: rtt.hpp.)
        target = "| exec \"$BLIT_SERVER\"" + words({"-c", "gdb_port pipe"}) + (st.openocd_words.empty() ? words({"-c", "tcl_port disabled"}) : st.openocd_words) +
                 words({"-c", "telnet_port disabled"}) +
                 (esp && attach ? words({"-c", "set ESP_FLASH_SIZE 0"}) : std::string()) + openocd_line(b) +
                 // (Connecting under reset: the reset line held while the probe
                 // connects, as the flash's own does: flash.cpp.)
                 (b.debug_under_reset ? words({"-c", "reset_config srst_only srst_nogate connect_assert_srst"}) : std::string()) +
                 // (An RTOS's tasks as gdb's threads, each with its own call
                 // stack, where OpenOCD finds the kernel's symbols (FreeRTOS,
                 // Zephyr, ThreadX...); none, no threads but the core. Espressif's
                 // has FreeRTOS's on already.)
                 (esp ? std::string() : words({"-c", "[target current] configure -rtos auto"})) +
                 // (Let go of, the board runs on: Espressif's left the ESP32-S3
                 // halted where it stopped when gdb detached, on the lab box.)
                 words({"-c", "[target current] configure -event gdb-detach { resume }"}) +
                 (attach || sim || b.debug_load ? std::string() : st.openocd_fresh);
        // (gdb's end of the pipe is a socket pair, which holds 8 KB on a Mac,
        // and OpenOCD drops gdb when an answer does not fit in one go
        // ("Error writing to GDB socket", v0.12's gdb_server.c): a read of
        // 4 KB is 8 KB of hex. No answer longer than 4 KB is asked for.)
        d.after.emplace_back("set remote memory-read-packet-size 4096");
        // (ESP-IDF's own gdbinit for its chips: two hardware watchpoints,
        // the register cache flushed after a reset; esp-idf v6.1
        // docs/en/api-guides/jtag-debugging/using-debugger.rst.)
        if (esp && (key.empty() || xtensa_esp(key))) d.after.emplace_back("set remote hardware-watchpoint-limit 2");
    } else if (p == "jlink") {
        // SEGGER's J-Link GDB Server, the command-line one (UM08001, "J-Link
        // GDB Server", its command line options): -device, -if, -speed,
        // -port and the two beside it, -select USB=SERIAL, -singlerun (it
        // ends when gdb lets go). `monitor reset` resets and halts.
        const std::string device = !b.flash_device.empty() ? b.flash_device : b.chip;
        if (device.empty()) return d.why = "The J-Link GDB Server needs the board's chip (its device), or flash.device", d;
        // (Connecting under reset: no word of the server's for it here; a
        // J-Link tries a reset of its own when the core will not halt.)
        const int n = std::atoi(port.c_str());
        server_named("JLinkGDBServerCLExe JLinkGDBServer");
        server = "\"$BLIT_SERVER\"" + words({"-device", device, "-if", key.starts_with("gd32vf") ? "JTAG" : "SWD", "-speed", "4000", "-port", port, "-swoport", std::to_string(n + 1), "-telnetport", std::to_string(n + 2)}) +
                 (b.probe.empty() ? std::string() : words({"-select", "USB=" + b.probe})) + words({"-singlerun", "-nogui"}) + st.server_words;
        target = here;
        reset = "monitor reset";
    } else if (p == "pyocd") {
        // pyOCD's gdb server (v0.46.1 subcommands/gdbserver_cmd.py lines
        // 59-71, base.py lines 82-88): -t the target type (pyocd list
        // --targets), -u the probe, -p and -T its ports; without --persist
        // it ends when gdb lets go.
        if (b.chip.empty() && b.flash_device.empty()) return d.why = "pyOCD needs the board's chip (its target type, as pyocd list --targets names it)", d;
        std::string type;
        for (const char c : b.flash_device.empty() ? b.chip : b.flash_device) type += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;  // (as it is flashed)
        server_named("pyocd");
        server = "\"$BLIT_SERVER\" gdbserver" + words({"-t", type}) + (b.probe.empty() ? std::string() : words({"-u", probe_serial_bytes(b)})) +
                 words({"-p", port, "-T", std::to_string(std::atoi(port.c_str()) + 1)}) + (b.debug_under_reset ? words({"-O", "connect_mode=under-reset"}) : std::string()) + st.server_words;
        target = here;
    } else if (p == "blackmagic") {
        // The probe is the gdb server: its GDB port, as extended-remote,
        // which DAP's attach cannot say (gdb 18.1's dap/launch.py, lines
        // 153-160: its target is `target remote`'s), so it goes on gdb's
        // command line, the probe's targets scanned (`monitor swd_scan`,
        // Black Magic v2.0.0 src/command.c line 98), and the attach is
        // to its first (`attach 1`, attach's pid). Loading puts the pc at
        // the image's entry; there is no reset that leaves it halted.
        if (b.probe_gdb.empty()) return d.why = "Black Magic's GDB port is not known: board.probe.gdb (\"Choose the probe\xE2\x80\xA6\" writes it)", d;
        extra = words({"-iex", "target extended-remote " + b.probe_gdb, "-iex", "monitor swd_scan"});
        reset.clear();
    } else if (p == "qemu") {
        // QEMU started by gdb through a pipe (-gdb stdio), halted before its
        // first instruction (-S), the ELF loaded (-kernel); the machine is
        // debug.machine, else the one QEMU has for the chip (qemu_machine). Attaching: to a QEMU
        // already running with its gdb port (-s, or -gdb tcp::PORT).
        if (attach) {
            target = here;
        } else {
            std::string why;
            const std::string machine = qemu_machine(b, &why);
            if (machine.empty()) return d.why = why, d;
            sh += qemu_programs_sh(sh_word(elf));
            sh += "BLIT_SERVER=$(pick $Q) || missing \"$(echo $Q | tr ' ' '|')\"; export BLIT_SERVER; ";
            servers = "qemu-system-*";
            const std::string memory = b.debug_memory.empty() ? std::string() : words({"-m", b.debug_memory});
            if (!st.server_out.empty()) {
                // (Its output a file of its own, the semihosting tab's (rtt.hpp):
                // a server beside gdb, which gdb connects to. Its gdb stub on a
                // Unix socket of this session's own in /tmp on the machine it
                // runs on, so that two sessions at once never meet (a fixed
                // port would be the other's, and gdb trying again could reach
                // its QEMU); on board.debug.port where that names one.)
                std::string where = "tcp:" + here;
                if (b.debug_port.empty()) {
                    std::random_device rd;
                    char name[64];
                    std::snprintf(name, sizeof name, "/tmp/blit-qemu-%08x%08x.sock", rd(), rd());
                    socket = name;
                    where = "unix:" + socket + ",server=on,wait=off";
                }
                server = "\"$BLIT_SERVER\"" + words({"-M", machine, "-nographic", "-monitor", "none", "-serial", st.qemu_serial, "-kernel", elf, "-S", "-gdb", where}) + memory + st.qemu_words;
                target = socket.empty() ? here : socket;
            } else {
                target = "| exec \"$BLIT_SERVER\"" + words({"-M", machine, "-nographic", "-monitor", "none", "-serial", st.qemu_serial, "-kernel", elf, "-S", "-gdb", "stdio"}) + memory + st.qemu_words;
            }
        }
        reset.clear();
    } else if (p == "renode") {
        // Renode (v1.17.1 README lines 155-170: --disable-gui, -e COMMAND
        // after the script) with its GDB server (its documentation,
        // "Debugging with GDB": machine StartGdbServer PORT; `monitor start`
        // starts the emulation). The script loads the ELF; else the
        // platform debug.machine names (a .repl) and the ELF loaded into it.
        if (attach) {
            target = here;
        } else {
            std::string run;
            if (!b.debug_script.empty()) run = words({b.debug_script});
            else if (!b.debug_machine.empty())
                run = words({"-e", "mach create", "-e", "machine LoadPlatformDescription @" + b.debug_machine, "-e", "sysbus LoadELF @" + elf});
            else return d.why = "Renode needs the board's debug.script (a .resc that loads the ELF), or debug.machine (a platform's .repl)", d;
            server_named("renode");
            server = "\"$BLIT_SERVER\" --disable-gui" + run + words({"-e", "machine StartGdbServer " + port});
            target = here;
            d.after.emplace_back("monitor start");
        }
        reset.clear();
    } else if (p == "simavr") {
        // simavr (simavr/sim/run_avr.c): -m the chip, -f its clock in Hz
        // (an Arduino's 16 MHz, unless the ELF says, in its .mmcu section),
        // -g PORT a gdb server, the program halted until gdb goes on. Its
        // UART is what it prints.
        if (attach) {
            target = here;
        } else {
            if (!simavr_chip(b.chip)) return d.why = b.chip.empty() ? "simavr needs the board's chip" : "simavr has no " + b.chip, d;
            server_named("simavr run_avr");
            server = "\"$BLIT_SERVER\"" + words({"-m", str_lower(b.chip), "-f", b.debug_machine.empty() ? "16000000" : b.debug_machine, "-g", port, elf});
            target = here;
        }
        reset.clear();
    } else if (p == "mspdebug") {
        // mspdebug (its manual): the probe's driver, and `gdb PORT`, a gdb
        // server for one connection; `monitor` runs its own commands.
        server_named("mspdebug");
        server = "\"$BLIT_SERVER\"" + words({mspdebug_driver(b, true), "gdb " + port});
        target = here;
        reset = "monitor reset";
    } else if (p == "wokwi") {
        // wokwi-cli ("CLI usage": --gdb-server-port listens for GDB and
        // starts the simulation paused; --timeout 0, no end; --elf the
        // image), run from the project's folder, which has wokwi.toml and
        // diagram.json. The simulation is on Wokwi's servers: the token in
        // WOKWI_CLI_TOKEN.
        if (attach) {
            target = here;
        } else {
            server_named("wokwi-cli");
            server = "\"$BLIT_SERVER\"" + words({"--timeout", "0", "--gdb-server-port", port, "--elf", elf, "."});
            target = here;
        }
        // (Its port opens once Wokwi's server has the simulation up: gdb
        // tries again for a minute, not its 15 s.)
        extra = words({"-iex", "set tcp connect-timeout 60"});
        reset.clear();
    } else if (p == "hw_server") {
        // AMD's hw_server (UG908, "Debugging with hw_server", and its -help):
        // it finds the cable by itself, and serves gdb each kind of
        // processor at a port of its own from 3000 on. One may run already
        // (xsdb leaves the one it started for a while): this one then ends
        // at once, its port taken, and gdb reaches that one. No reset: the
        // tool that programmed the FPGA left the processor stopped.
        server_named("hw_server");
        server = "\"$BLIT_SERVER\"" + words({"-s", "tcp:127.0.0.1:3121"});
        target = here;
        extra = words({"-iex", "set tcp connect-timeout 60"});
        reset.clear();
    } else if (p == "west" || p == "west-qemu") {
        // Zephyr's west (v4.4): `west debugserver`, the gdb server of one of
        // the runners the board has, told the port and the probe (jlink,
        // openocd, pyocd, probe-rs and more: zephyrproj.cpp's table); for a
        // QEMU board, the build's own target debugserver_qemu (cmake/emu/
        // qemu.cmake: the build's QEMU with -s -S, port 1234).
        if (attach && p == "west-qemu") {
            target = here;
        } else {
            if (b.west.build.empty()) return d.why = "west needs the build to debug: the board's west.build, its build folder", d;
            const std::string runner = zephyr_runner_for(b, true);
            if (runner.empty()) {
                std::string list;
                for (const std::string& r : b.west.runners) list += (list.empty() ? "" : ", ") + r;
                return d.why = "None of the board's runners in Zephyr serves gdb" + (list.empty() ? std::string() : " (" + list + ")") + ": name a debug.preset of blit's, or a runner in west.debug", d;
            }
            for (const std::string& dir : b.tool_dirs) sh += "PATH=" + sh_word(dir) + ":\"$PATH\"; ";
            if (!b.west.base.empty()) sh += "export ZEPHYR_BASE=" + sh_word(b.west.base) + "; ";
            server_named("west");
            if (p == "west-qemu") {
                server = "\"$BLIT_SERVER\" build" + words({"-d", b.west.build, "-t", "debugserver_qemu"});
            } else {
                const std::string probe = zephyr_probe_words(runner, b);
                server = "\"$BLIT_SERVER\" debugserver" + words({"-d", b.west.build, "--skip-rebuild", "-r", runner, "--gdb-port", port}) + (probe.empty() ? std::string() : " " + probe);
            }
            target = here;
            // (west reads the build and starts the tool, which starts QEMU or opens the probe.)
            extra = words({"-iex", "set tcp connect-timeout 60"});
            const ZephyrRunner* r = zephyr_runner(runner);
            reset = r ? std::string(r->reset) : std::string();
        }
        if (p == "west-qemu") reset.clear();
    } else if (p == "dump") {
        // (A crash dump, served by blit itself: dump_debug.)
        target = "| " + b.debug_script;
        reset.clear();
    } else {
        return d.why = "No debug preset called " + p, d;
    }

    // Once attached: for F5, the board reset and halted (and its image
    // loaded by gdb, when no flash tool flashed it), then run to main.
    if (!attach && !sim) {
        // (A processor in an FPGA just programmed is only halted: a reset
        // would undo its setup.)
        if (b.debug_load && reset == "monitor reset halt") reset = "monitor halt";
        if (!reset.empty()) d.after.push_back(reset), d.after.emplace_back("maintenance flush register-cache");
        if (!b.debug_init.empty()) d.after.push_back("source " + b.debug_init);
        if (load) d.after.emplace_back("load");
    }
    d.after.insert(d.after.end(), st.after.begin(), st.after.end());  // (RTT's and semihosting's, once the board is reset and loaded)
    if (!attach) d.run_to = !b.debug_main.empty() ? b.debug_main : esp_chip(b.chip) || p == "esp" ? "app_main" : "main";

    // The command line: the server started (its input none, its output with
    // gdb's errors), then gdb, whose input and output are the session's;
    // whichever way the session ends (gdb's own end, or a signal to this
    // shell), the server and what gdb started through a pipe end with it.
    // (An asynchronous command's input is /dev/null unless it says another:
    // the session's is kept as 3.)
    // After a flash, the probe waited for (10 s at most): a chip whose own USB
    // is its probe (an ESP32's USB-Serial/JTAG) comes back only once the
    // program flashed has started, and a server started before then finds
    // none (Espressif's OpenOCD, after esptool on the lab's ESP32-S3).
    // Found by its ids and serial number: /sys/bus/usb on Linux, IOKit's
    // USB plane (ioreg) on a Mac. (10 s by the clock, not 100 looks: an
    // ioreg of a busy Mac's whole USB tree takes most of a second.) Only a
    // probe that goes away with a flash: an ESP32's own USB, a Pico's (its
    // boot ROM's, its SDK's serial), a DFU boot ROM's. An ST-LINK, a
    // CMSIS-DAP or a J-Link stays; and an ST-LINK V2's serial number, as
    // blit writes it (hex), is never what the system shows (its bytes as
    // text), so every F5 waited all 10 s for it.)
    const bool comes_back = b.probe_kind.starts_with("esp-") || b.probe_kind == "pico-serial" || b.probe_kind == "rp-boot" || b.probe_kind == "dfu" || p == "esp";
    if (!attach && !sim && b.probe_usb.size() == 9 && comes_back) {
        const std::string vid = b.probe_usb.substr(0, 4), pid = b.probe_usb.substr(5);
        const std::string mac = !b.probe.empty() ? "ioreg -p IOUSB -l -w0 | grep -q " + sh_word("\"USB Serial Number\" = \"" + b.probe + "\"")
                                                 : "ioreg -p IOUSB -l -w0 | awk " + sh_word(ioreg_device_awk(vid, pid));
        sh += "here() { if [ -d /sys/bus/usb/devices ]; then for d in /sys/bus/usb/devices/*; do "
              "[ \"$(cat \"$d/idVendor\" 2>/dev/null):$(cat \"$d/idProduct\" 2>/dev/null)\" = " + sh_word(vid + ":" + pid) + " ] || continue; " +
              (b.probe.empty() ? std::string("return 0; ") : "[ \"$(cat \"$d/serial\" 2>/dev/null)\" = " + sh_word(b.probe) + " ] && return 0; ") +
              "done; return 1; else " + mac + "; fi; }; t0=$(date +%s); until here; do [ $(($(date +%s) - t0)) -ge 10 ] && break; sleep 0.1; done; ";
    }
    sh += "exec 3<&0; ";
    if (!socket.empty()) sh += "rm -f " + sh_word(socket) + "; ";
    if (!server.empty()) sh += server + " </dev/null " + (st.server_out.empty() ? std::string("1>&2") : "1>>" + sh_word(st.server_out)) + " & sp=$!; ";
    if (!socket.empty())  // (its socket there before gdb is told to connect to it: 10 s at most, less if the server ends)
        sh += "n=0; until [ -S " + sh_word(socket) + " ]; do n=$((n + 1)); [ $n -gt 200 ] && break; kill -0 $sp 2>/dev/null || break; sleep 0.05; done; ";
    // (The server waited for once it is told to end, a signal to this shell
    // then not cutting that short: the session is over only once it is gone,
    // and with it its hold on the probe, or the port.)
    // (west's server is a program it started, and one that program did.)
    const bool nested = p == "west" || p == "west-qemu";
    if (nested) sh += "tree() { for c in $(pgrep -P \"$1\"); do tree \"$c\"; done; kill \"$1\" 2>/dev/null; }; ";
    sh += "trap 'trap \"\" TERM HUP INT; " + std::string(nested ? "[ -n \"$sp\" ] && tree \"$sp\"; " : "") + "pkill -TERM -P \"$gp\" 2>/dev/null; kill $gp $sp 2>/dev/null; [ -n \"$sp\" ] && wait $sp" +
          (socket.empty() ? std::string() : "; rm -f " + socket) + "' EXIT; trap 'exit 143' TERM HUP INT; ";
    // (gdb's DAP takes a thread it is told of as the program running again
    // (GNU gdb 18.1 and esp-gdb 17.1, gdb/dap/events.py lines 93-96), which
    // holds for a process but not for a gdb server that lists an RTOS's
    // tasks as threads while the board is stopped (OpenOCD's FreeRTOS, as
    // Espressif's has it on by default; pyOCD's, J-Link's plug-ins): every
    // request after says "notStopped". So here a thread it is told of is
    // said and nothing more; its going on is told of as ever (_cont).)
    sh += "\"$g\" -q -i dap -iex " + sh_word(kThreadsSaid) + " -iex " + sh_word(kStoppedFirst) + " -iex " + sh_word(kServerHeard) + extra + " <&3 3<&- & gp=$!; wait $gp";
    d.adapter = std::move(sh);
    auto named = [&](std::string line) {  // ($BLIT_SERVER as the programs it is the first of)
        if (const size_t at = line.find("\"$BLIT_SERVER\""); at != std::string::npos) line.replace(at, 14, "{" + servers + "}");
        return line;
    };
    d.shown = "gdb: " + (!b.debug_gdb.empty() ? b.debug_gdb : gdbs_for(guess, key)) + (server.empty() ? std::string() : " | server: " + named(server)) +
              (p == "blackmagic" ? std::string() : " | target: " + named(target)) + (extra.empty() ? std::string() : " | gdb:" + extra);
    d.arguments = "{\"program\":" + json_of(elf) + (p == "blackmagic" ? std::string(",\"pid\":1") : ",\"target\":" + json_of(target)) + "}";
    return d;
}

bool board_wants_probe(const Board& b) {
    if (!b.set || !b.probe.empty() || !b.probe_kind.empty() || !b.probe_usb.empty() || !b.probe_gdb.empty()) return false;
    if (board_simulated(board_preset(b))) return false;
    // (These find the board by themselves, or by its port.)
    const std::string tool = flash_tool_for(b);
    for (const std::string_view own : {"esptool", "picotool", "uf2", "dfu-util", "bossac", "teensy_loader_cli", "wchisp"})
        if (tool == own) return false;
    if (const FlashTool* t = flash_tool(tool); t && t->kind == "program") return false;  // (an FPGA's cable)
    if (tool == "avrdude" && !b.flash_interface.empty()) return false;  // (its boot loader, on its port)
    return !b.chip.empty() || tool == "west";
}
BoardDebug dump_debug(const Board& b, const std::string& elf, const std::string& server) {
    Board d = b;
    d.debug = "dump";
    d.debug_script = server;
    return board_debug(d, elf, true, false);
}

void board_add_symbols(const Board& b, const std::string& root, BoardDebug* d) {
    if (b.debug_symbols.empty() || !d->why.empty()) return;
    const std::string path = b.debug_symbols[0] == '/' ? b.debug_symbols : root + "/" + b.debug_symbols;
    std::string q = "add-symbol-file \"";
    for (char c : path) {
        if (c == '"' || c == '\\') q += '\\';
        q += c;
    }
    d->after.insert(d->after.begin(), q + "\"");
}

namespace {

// QEMU's Cortex-M and RISC-V microcontroller machines (QEMU 9's hw/arm and
// hw/riscv): their memory, as [start, end) ranges, and their CPU.
struct QemuMachine {
    std::string_view name, cpu;
    std::vector<std::pair<u64, u64>> memory;
};

const std::vector<QemuMachine>& qemu_machines() {
    static const std::vector<QemuMachine> k = {
        {"mps2-an385", "Cortex-M3", {{0x00000000, 0x00400000}, {0x20000000, 0x20400000}}},
        {"mps2-an386", "Cortex-M4", {{0x00000000, 0x00400000}, {0x20000000, 0x20400000}}},
        {"mps2-an500", "Cortex-M7", {{0x00000000, 0x00400000}, {0x20000000, 0x20400000}}},
        {"mps2-an511", "Cortex-M3", {{0x00000000, 0x00400000}, {0x20000000, 0x20400000}}},
        {"mps2-an505", "Cortex-M33", {{0x00000000, 0x00400000}, {0x10000000, 0x10400000}, {0x20000000, 0x20400000}, {0x28000000, 0x28800000}, {0x30000000, 0x30400000}, {0x38000000, 0x38800000}}},
        {"lm3s6965evb", "Cortex-M3", {{0x00000000, 0x00040000}, {0x20000000, 0x20010000}}},
        {"lm3s811evb", "Cortex-M3", {{0x00000000, 0x00010000}, {0x20000000, 0x20002000}}},
        {"stm32vldiscovery", "Cortex-M3", {{0x00000000, 0x00020000}, {0x08000000, 0x08020000}, {0x20000000, 0x20002000}}},
        {"netduino2", "Cortex-M3", {{0x00000000, 0x00100000}, {0x08000000, 0x08100000}, {0x20000000, 0x20020000}}},
        {"netduinoplus2", "Cortex-M4", {{0x00000000, 0x00100000}, {0x08000000, 0x08100000}, {0x10000000, 0x10010000}, {0x20000000, 0x20030000}}},
        {"olimex-stm32-h405", "Cortex-M4", {{0x00000000, 0x00100000}, {0x08000000, 0x08100000}, {0x10000000, 0x10010000}, {0x20000000, 0x20030000}}},
        {"b-l475e-iot01a", "Cortex-M4", {{0x00000000, 0x00100000}, {0x08000000, 0x08100000}, {0x10000000, 0x10008000}, {0x20000000, 0x20018000}}},
        {"microbit", "Cortex-M0", {{0x00000000, 0x00040000}, {0x10001000, 0x10002000}, {0x20000000, 0x20004000}}},
        {"sifive_e", "RISC-V", {{0x20000000, 0x40000000}, {0x80000000, 0x80004000}}},
    };
    return k;
}

}  // namespace

std::string qemu_map_check(const std::string& machine, const std::string& elf) {
    // (A chip QEMU has a machine for: the machine's.)
    const std::string_view of_chip = qemu_machine_of(plain_chip(machine));
    const std::string m = of_chip.empty() ? str_lower(machine) : std::string(of_chip);
    const auto known = std::ranges::find(qemu_machines(), std::string_view(m), &QemuMachine::name);
    if (known == qemu_machines().end()) return {};
    std::string why;
    const std::shared_ptr<const Elf> e = Elf::read_file(elf, &why);
    if (!e) return {};
    auto inside = [](const QemuMachine& q, u64 a, u64 n) {
        return std::ranges::any_of(q.memory, [&](const std::pair<u64, u64>& r) { return a >= r.first && a + n <= r.second; });
    };
    auto fits = [&](const QemuMachine& q) {
        for (const ElfSegment& s : e->segments())
            if (s.type == 1 && ((s.memsz && !inside(q, s.vaddr, s.memsz)) || (s.filesz && !inside(q, s.paddr, s.filesz)))) return false;
        return true;
    };
    // (Where: what is loaded where there is no memory first, else what the
    // program needs beyond the machine's: its RAM, usually.)
    std::string where;
    for (const ElfSegment& s : e->segments())
        if (where.empty() && s.type == 1 && s.filesz && !inside(*known, s.paddr, s.filesz)) where = std::format("it loads at 0x{:08x}", s.paddr);
    for (const ElfSegment& s : e->segments())
        if (where.empty() && s.type == 1 && s.memsz && !inside(*known, s.vaddr, s.memsz)) where = std::format("it needs 0x{:08x} to 0x{:08x}", s.vaddr, s.vaddr + s.memsz - 1);
    if (where.empty()) return {};
    std::string others;
    const bool riscv = e->machine() == 243;
    for (const QemuMachine& q : qemu_machines())
        if (&q != &*known && (q.cpu == "RISC-V") == riscv && fits(q)) others += std::string(others.empty() ? "" : ", ") + std::string(q.name) + " (" + std::string(q.cpu) + ")";
    return std::format("{} is linked for memory QEMU's {} has not got ({}): it would not run there. {}", elf.substr(elf.rfind('/') + 1), m, where,
                       others.empty() ? std::string("debug.machine names one whose memory has it (qemu-system-arm -M help)") : "debug.machine: one whose memory has it, " + others);
}

}  // namespace blit

// What of a board is worked out in one place: a path its settings name and
// its ELF (remote.hpp's path_in, BuildTask::elf), the newest file a build
// made (fsio.hpp's built_under), what differs from probe to probe
// (probes.hpp's table), and its probe and chip as probe-rs, OpenOCD
// (flash.hpp) and QEMU (boarddebug.cpp) take them.
#include <stdlib.h>
#include <unistd.h>  // (mkdtemp, on a Mac)

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "boarddebug.hpp"
#include "build.hpp"
#include "flash.hpp"
#include "fsio.hpp"
#include "probes.hpp"
#include "remote.hpp"
#include "shell.hpp"

using namespace blit;
namespace fs = std::filesystem;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string joined(const std::vector<std::string>& a, const std::string& without = {}) {
    std::string s;
    for (const std::string& w : a) s += (s.empty() ? "" : " ") + (w.starts_with(without) ? w.substr(without.size()) : w);
    return s;
}

static Board with(const char* ids, const char* kind = "", const char* serial = "") {
    Board b;
    b.set = true;
    b.probe_usb = ids, b.probe_kind = kind, b.probe = serial;
    return b;
}

static void paths() {
    check("from the project's folder", path_in("/p", "build/fw.elf"), "/p/build/fw.elf");
    check("a whole one", path_in("/p", "/o/fw.elf"), "/o/fw.elf");
    check("none", path_in("/p", ""), "");
    check("on another machine", path_in("ssh://box/home/me/p", "build/fw.elf"), "ssh://box/home/me/p/build/fw.elf");
    check("a whole one there", path_in("ssh://box/home/me/p", "/o/fw.elf"), "ssh://box/o/fw.elf");
    check("one that says where it is", path_in("ssh://box/home/me/p", "ssh://other/fw.elf"), "ssh://other/fw.elf");
    const auto start = [](const char* path) {
        std::string there;
        const std::string machine = remote_start(path, &there);
        return machine + " " + there;
    };
    check("here: no machine", start("/p/a.c"), " /p/a.c");
    check("a machine's, as it is written", start("ssh://me@box:2222/p/a.c"), "ssh://me@box:2222 /p/a.c");
    check("a machine alone: its root", start("ssh://box"), "ssh://box /");
    check("a container's, a job's through its login", start("docker://dev/w/a.c") + " " + start("slurm://48211@login/w"), "docker://dev /w/a.c slurm://48211@login /w");
    check("a commit's", start("git://abc@%2Fp/a.c"), "git://abc@%2Fp /a.c");
    const auto typed = [](std::string_view s) { return std::string(remote_typed(s)); };
    check("typed: a path is as it is", typed("/p/a.c") + " " + typed("~/x") + " " + typed(""), "/p/a.c ~/x ");
    check("an address begins again", typed("/home/me/ssh://box/w") + " " + typed("ssh://box/w/docker://dev/x") + " " + typed("/p/k8s://ns+pod/w"), "ssh://box/w docker://dev/x k8s://ns+pod/w");
    check("one of a commit's files", typed("/p/git://v1.2/src"), "git://v1.2/src");
    check("no address of blit's", typed("/p/https://x/y"), "/p/https://x/y");
    BuildTask t;
    t.program = "/p/build/app";
    check("a task's ELF: its program", t.elf("/p"), "/p/build/app");
    t.board.elf = "build/fw.elf";
    check("its board's before that", t.elf("/p"), "/p/build/fw.elf");
}

static void built(const std::string& top) {
    const auto now = fs::file_time_type::clock::now();
    int age = 0;
    // (Each older than the one before it.)
    for (const char* p : {".git/x.elf", "node_modules/x.elf", ".pio/build/uno/firmware.elf", "build/fw.map", "build/zephyr/zephyr.elf", "a.elf", "build/deep/er/still/old.elf"}) {
        const fs::path at = fs::path(top) / p;
        fs::create_directories(at.parent_path());
        std::ofstream(at) << "x";
        fs::last_write_time(at, now - std::chrono::minutes(++age));
    }
    const auto found = [&](std::vector<std::string> ends, int depth, size_t most) { return joined(built_under(top, ends, depth, most), top + "/"); };
    check("the newest: PlatformIO's", found({".elf"}, 3, 1), ".pio/build/uno/firmware.elf");
    check("all, newest first, no repository's own and no packages'", found({".elf"}, 4, 9), ".pio/build/uno/firmware.elf build/zephyr/zephyr.elf a.elf build/deep/er/still/old.elf");
    check("not deeper than asked", found({".elf"}, 1, 9), "a.elf");
    check("of several names", found({".map", ".elf"}, 2, 2), "build/fw.map build/zephyr/zephyr.elf");
    check("no folder", joined(built_under("", {".elf"}, 3)), "");
}

// The gdb a board is debugged with, chosen by sh among stand-ins, which are
// all the gdbs its PATH has: each with Python or without.
static void gdbs(const std::string& top) {
    const fs::path bin = fs::path(top) / "bin";
    fs::create_directories(bin);
    for (const char* n : {"sh", "cat", "grep", "sed", "tr", "od", "head", "tail", "ls", "sort", "uname", "rm", "sleep", "mktemp"})
        for (const char* d : {"/usr/bin/", "/bin/"})
            if (const std::string p = std::string(d) + n; ::access(p.c_str(), X_OK) == 0) {
                fs::create_symlink(p, bin / n);
                break;
            }
    const auto program = [&](const std::string& name, const std::string& text) {
        std::ofstream(bin / name) << "#!/bin/sh\n" << text;
        fs::permissions(bin / name, fs::perms::owner_all);
    };
    const auto gdb = [&](const std::string& name, bool python) {
        program(name, "case \"$*\" in *--version*) echo 'GNU gdb (GDB) 17.1' ;; *'python print(1)'*) " + std::string(python ? "echo 1" : "echo 'Python scripting is not supported in this copy of GDB.' >&2; exit 1") + " ;; esac\n");
    };
    program("qemu-system-arm", "exit 0\n");
    Board b;
    b.set = true;
    b.chip = "mps2-an385", b.debug = "qemu";
    const auto chosen = [&] {
        const std::string all = "PATH=" + sh_word(bin.string()) + " /bin/sh -c " + sh_quote(board_debug(b, "/no/fw.elf", false, true, nullptr).adapter) + " 2>&1 </dev/null";
        FILE* f = ::popen(all.c_str(), "r");
        std::string out;
        for (int c; f && (c = std::fgetc(f)) != EOF;) out += static_cast<char>(c);
        if (f) ::pclose(f);
        const size_t at = out.find("blit-debugger: gdb (");
        return at == std::string::npos ? out : out.substr(at + 20, out.find(')', at) - at - 20);
    };
    gdb("arm-none-eabi-gdb", false);
    check("a gdb without Python alone: that one (whose failure says so)", chosen(), "arm-none-eabi-gdb");
    gdb("gdb", true);
    check("one with Python after it in the list: taken", chosen(), "gdb");
    gdb("arm-none-eabi-gdb", true);
    check("both with Python: the first", chosen(), "arm-none-eabi-gdb");
    gdb("arm-none-eabi-gdb", false);
    b.debug_gdb = "arm-none-eabi-gdb";
    check("the board's own gdb: as it says", chosen(), "arm-none-eabi-gdb");
}

static void probes() {
    const auto serial = [](const char* ids) {
        switch (probe_serial(with(ids))) {
            case ProbeSerial::kOwn: return "its own";
            case ProbeSerial::kBinary: return "binary";
            case ProbeSerial::kChanges: return "changes";
            case ProbeSerial::kNone: return "none";
        }
        return "?";
    };
    check("an ST-LINK V2-1's number", serial("0483:374b"), "its own");
    check("a V2's", serial("0483:3748"), "binary");
    check("a probe not known", serial("1234:5678"), "its own");
    check("a board that names none", serial(""), "its own");
    const auto boot = [](const Board& b) { return std::string(board_boot_rom(b) ? "boot" : "no") + (board_dfuse(b) ? " dfuse" : ""); };
    check("ST's boot ROM", boot(with("0483:df11")), "boot dfuse");
    check("a Pico's", boot(with("2e8a:0003")), "boot");
    check("a debug probe", boot(with("0483:374b", "stlink")), "no");
    // (dfu-util's device, where the board's probe is another one.)
    const auto dfu = [](Board b, const char* chip) { return b.chip = chip, dfu_util_device(b) + (board_dfuse(board_by_dfu(b)) ? " dfuse" : ""); };
    check("an STM32 on an ST-LINK, by DFU: its boot ROM", dfu(with("0483:3748", "stlink", "066D"), "STM32H743ZITx"), " -d 0483:df11 -a 0 dfuse");
    check("the probe's kind alone", dfu(with("", "stlink"), "STM32H743ZITx"), " -d 0483:df11 -a 0 dfuse");
    check("no probe named", dfu(with(""), "stm32f411ce"), " -d 0483:df11 -a 0 dfuse");
    check("the boot ROM itself", dfu(with("0483:df11", "dfu", "2036"), "STM32F411CE"), " -d 0483:df11 -S 2036 -a 0 dfuse");
    check("a boot loader of its own", dfu(with("1eaf:0003", "dfu"), "STM32F103C8"), " -d 1eaf:0003 -a 0");
    check("another maker's chip on a probe", dfu(with("0483:3748", "stlink", "066D"), "GD32F103C8"), " -a 0");
}

static void tools() {
    Board b = with("0483:374b", "stlink", "066D");
    check("probe-rs", probe_rs_probe(b), "0483:374b:066D");
    check("with no number", probe_rs_probe(with("0483:374b", "stlink")), "0483:374b");
    check("with no ids", probe_rs_probe(with("", "stlink", "066D")), "");
    check("OpenOCD for no chip", joined(openocd_words(b)), "");
    b.chip = "STM32F411CEUx";
    check("OpenOCD", joined(openocd_words(b), ""), "-f interface/stlink.cfg -c adapter serial 066D -f target/stm32f4x.cfg");
    check("as a line of sh's", openocd_line(b), " -f interface/stlink.cfg -c 'adapter serial 066D' -f target/stm32f4x.cfg");
    b.flash_interface = "interface/cmsis-dap.cfg", b.flash_target = "target/other.cfg";
    b.probe.clear();
    check("the files its settings name", joined(openocd_words(b)), "-f interface/cmsis-dap.cfg -f target/other.cfg");

    // An STM32H7 whose program sleeps from power-on answers its debug port
    // with nothing until DBGMCU is told to keep its clock on (an H743 on an
    // ST-LINK V2, 2026-12-27): through the access port of the debug bus, which
    // OpenOCD's hla driver does not reach.
    const std::string wake = "-c stm32h7x.cpu0 configure -event examine-start { catch { stm32h7x.dap apreg 2 4 0xE00E1004; stm32h7x.dap apreg 2 0xc 0x00700007 } }";
    Board h = with("0483:3748", "stlink", "066D");
    h.chip = "STM32H743ZITx";
    check("an STM32H7 on an ST-LINK", joined(openocd_words(h)),
          "-f interface/stlink-dap.cfg -c transport select dapdirect_swd -c adapter serial 066D -f target/stm32h7x_dual_bank.cfg " + wake);
    h.probe_kind = "cmsis-dap", h.probe.clear();
    check("on a CMSIS-DAP probe", joined(openocd_words(h)), "-f interface/cmsis-dap.cfg -f target/stm32h7x_dual_bank.cfg " + wake);
    h.probe_kind = "stlink", h.flash_interface = "interface/stlink.cfg";
    check("its flash object naming the interface: as it says", joined(openocd_words(h)), "-f interface/stlink.cfg -f target/stm32h7x_dual_bank.cfg");
    h.flash_interface.clear(), h.chip = "STM32H7S3L8Hx", h.flash_target = "target/stm32h7rsx.cfg";
    check("an H7S, another design", joined(openocd_words(h)), "-f interface/stlink.cfg -f target/stm32h7rsx.cfg");
}

// What went wrong between a probe and a chip, from what the tools printed
// (tests/progress has the outputs whole).
static void faults() {
    const auto of = [](const char* sample) {
        std::string out, all;
        for (const char* at : {"tests/progress/", "../tests/progress/"})
            if (fs_read(std::string(at) + sample + ".txt", &all, 1u << 20)) break;
        for (size_t i = 0; i < all.size();) {  // (without what the sample says of itself)
            const size_t e = std::min(all.find('\n', i), all.size() - 1) + 1;
            if (all[i] != '#') out += all.substr(i, e - i);
            i = e;
        }
        static const char* const k[] = {"none", "connect", "reset wire", "link", "busy", "target"};
        return out.empty() ? std::string("no sample") : std::string(k[static_cast<size_t>(flash_fault(out))]) + (flash_connect_failed(out) ? ", nothing written" : "");
    };
    check("OpenOCD that cannot connect", of("openocd-connect-fail"), "connect, nothing written");
    check("an H7 that sleeps", of("openocd-asleep"), "connect, nothing written");
    check("under reset, with no reset line", of("probe-rs-noreset"), "reset wire, nothing written");
    check("wires that lose words", of("probe-rs-link"), "link");
    check("read back wrong", of("probe-rs-verify-fail"), "link");
    check("a probe another program has", of("probe-rs-busy"), "busy, nothing written");
    check("a probe another program has, OpenOCD silent", of("openocd-busy"), "busy, nothing written");
    check("the same as gdb starts it", flash_fault("Open On-Chip Debugger 0.12.0\nLicensed under GNU GPL v2\nFor bug reports, read\n\thttp://openocd.org/doc/doxygen/bugs.html\ndapdirect_swd\n"
                                                   "Info : tcl server disabled\nInfo : telnet server disabled\n\n") == FlashFault::kBusy ? "busy" : "not said", "busy");
    check("a chip pyOCD has no pack of", of("pyocd-target"), "target");
    check("no probe", of("probe-rs-fail"), "none");
    check("no probe, OpenOCD", of("openocd-serial-fail"), "none");
    check("a flash that went well", of("openocd"), "none");
}

int main() {
    std::string top = (fs::temp_directory_path() / "blit-boardtools-XXXXXX").string();
    if (!::mkdtemp(top.data())) return std::perror("mkdtemp"), 1;
    paths();
    built(top);
    probes();
    tools();
    faults();
    gdbs(top);
    fs::remove_all(top);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("boardtools: all passed\n");
    return failed ? 1 : 0;
}

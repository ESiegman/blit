// The board a project is for as other tools' files say it (boardfind.hpp),
// and which of the probes plugged in goes with a board (probes_for).
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "boarddebug.hpp"
#include "boardfind.hpp"
#include "build.hpp"
#include "fsio.hpp"
#include "probes.hpp"
#include "shell.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected \"%s\"\n    got      \"%s\"\n", what, want.c_str(), got.c_str());
    ++failed;
}
static std::string said(std::string_view finder, std::string_view text) {
    for (const BoardFinder& f : board_finders())
        if (f.name == finder) {
            Board b;
            if (!f.read(text, &b)) return "nothing";
            return b.chip + (b.flash.empty() ? "" : " flash=" + b.flash) + (b.flash_interface.empty() ? "" : " " + b.flash_interface) + (b.flash_target.empty() ? "" : " " + b.flash_target);
        }
    return "no such finder";
}
static ProbeRow row(ProbeRole role, std::string kind, std::string serial, std::string port = {}) {
    ProbeRow r;
    r.role = role;
    r.kind = std::move(kind);
    r.serial = std::move(serial);
    r.port = std::move(port);
    return r;
}
static std::string fits(const Board& b, const std::vector<ProbeRow>& rows) {
    std::string s;
    for (const ProbeRow& r : probes_for(b, rows)) s += (s.empty() ? "" : " ") + r.serial;
    return s.empty() ? "none" : s;
}

int main() {
    check("CubeMX", said("STM32CubeMX", "#MicroXplorer\nMcu.Family=STM32F4\nMcu.UserName=STM32F407VGTx\nMxCube.Version=6.9\n"), "STM32F407VGTx");
    check("CubeMX, another key", said("STM32CubeMX", "File.Version=6\nMcu.CPN=STM32H743ZIT6\n"), "STM32H743ZIT6");
    check("csolution", said("CMSIS", "solution:\n  target-types:\n    - type: B\n      device: STMicroelectronics::STM32U585AIIx:cm33 # the board's\n"), "STM32U585AIIx");
    check("csolution, none named", said("CMSIS", "solution:\n  cdefault:\n"), "nothing");
    check("Keil", said("Keil", "<Target><TargetOption><TargetCommonOption><Device>STM32F103C8</Device><Vendor>ST</Vendor>"), "STM32F103C8");
    check("Embedded Studio", said("Embedded Studio", "<configuration Name=\"Common\" arm_target_device_name=\"nRF52840_xxAA\" />"), "nRF52840_xxAA");
    check("Cargo's runner", said("probe-rs", "[target.'cfg(all(target_arch = \"arm\", target_os = \"none\"))']\nrunner = \"probe-rs run --chip STM32G431KB\"\n"), "STM32G431KB flash=probe-rs");
    check("Cargo's runner, a list", said("probe-rs", "runner = [\"probe-rs\", \"run\", \"--chip\", \"esp32c3\"]\n"), "esp32c3 flash=probe-rs");
    check("cargo-embed", said("probe-rs", "[default.general]\n# chip = \"no\"\nchip = \"nRF52833_xxAA\"\n"), "nRF52833_xxAA flash=probe-rs");
    check("Cargo, for a PC", said("probe-rs", "[build]\nrustflags = [\"-C\", \"target-cpu=native\"]\n"), "nothing");
    check("a Pico", said("the Pico SDK", "include(pico_sdk_import.cmake)\nproject(x)\npico_sdk_init()\n"), "RP2040");
    check("a Pico 2", said("the Pico SDK", "set(PICO_BOARD pico2 CACHE STRING \"Board type\")\npico_sdk_init()\n"), "RP2350");
    check("another CMake project", said("the Pico SDK", "project(x)\nadd_executable(x x.c)\n"), "nothing");
    check("openocd.cfg", said("OpenOCD", "# source [find target/no.cfg]\nsource [find interface/stlink.cfg]\nsource [find target/stm32f4x.cfg]\n"), " flash=openocd interface/stlink.cfg target/stm32f4x.cfg");
    check("openocd.cfg, no target", said("OpenOCD", "source [find interface/ftdi/x.cfg]\n"), "nothing");

    // What run.json says stays; what it leaves out is filled in.
    Board b, found;
    b.set = found.set = true;
    b.flash = "jlink";
    found.chip = "STM32F407VGTx", found.flash = "openocd";
    board_fill(&b, found);
    check("filled", b.chip + " " + b.flash, "STM32F407VGTx jlink");
    b.chip = "MINE";
    board_fill(&b, found);
    check("not written over", b.chip, "MINE");

    // The probe that goes with the chip: the one its maker's boards carry
    // before another that could; several of a kind, all of them.
    const std::vector<ProbeRow> rows = {row(ProbeRole::kProbe, "stlink", "ST1"), row(ProbeRole::kProbe, "jlink", "J1"), row(ProbeRole::kSerial, "serial", "S1", "/dev/ttyUSB0"),
                                        row(ProbeRole::kProbe, "esp-usb-jtag", "E1", "/dev/ttyACM0")};
    Board st, nrf, esp, none;
    st.set = nrf.set = esp.set = none.set = true;
    st.chip = "STM32F407VGTx", nrf.chip = "nRF52840_xxAA", esp.chip = "esp32c3";
    check("an STM32's", fits(st, rows), "ST1");
    check("an nRF's", fits(nrf, rows), "J1");
    check("an ESP32's", fits(esp, rows), "E1");
    check("a chip that is not known", fits(none, rows), "none");
    std::vector<ProbeRow> two = rows;
    two.push_back(row(ProbeRole::kProbe, "stlink", "ST2"));
    check("two of a kind", fits(st, two), "ST1 ST2");
    Board west;
    west.set = true;
    west.flash = "west";
    west.west.build = "build";
    west.west.runners = {"nrfutil", "jlink"};
    check("a Zephyr build's, by its runners", fits(west, rows), "J1");
    check("wants one", board_wants_probe(west) ? "yes" : "no", "yes");
    board_on(&west, rows[1]);
    check("given it", west.probe + " " + west.probe_kind + (board_wants_probe(west) ? " and wants another" : ""), "J1 jlink");
    // (An ELF's processor and class, asked in the shell: one table for F5 and for a recording.)
    const std::string sh = qemu_programs_sh("fw.elf");
    check("QEMU for a 32-bit RISC-V ELF", sh.find("243) Q='qemu-system-riscv32'") != std::string::npos ? "yes" : sh, "yes");
    check("for a 64-bit one", sh.find("= 2 ] && Q='qemu-system-riscv64'") != std::string::npos ? "yes" : sh, "yes");
    check("for AArch64", sh.find("183) Q='qemu-system-aarch64'") != std::string::npos ? "yes" : sh, "yes");
    Board qemu = west;
    qemu.probe.clear(), qemu.probe_kind.clear();
    qemu.debug = "qemu", qemu.chip = "Cortex-M3";
    check("a simulator wants none", board_wants_probe(qemu) ? "yes" : "no", "no");

    // A probe looked for by its ids in ioreg's USB plane: both on one device.
    setenv("SHELL", "/bin/sh", 1);
    const std::string plane = "+-o Root  <class IORegistryEntry>\n"
                              "  +-o Hub@01100000  <class IOUSBHostDevice>\n    | {\n    |   \"idProduct\" = 4097\n    |   \"idVendor\" = 1507\n    | }\n"
                              "    +-o USB JTAG_serial debug unit@01110000  <class IOUSBHostDevice>\n        {\n          \"idProduct\" = 40970\n          \"idVendor\" = 12346\n        }\n"
                              "    +-o ST-Link@01120000  <class IOUSBHostDevice>\n        {\n          \"idVendor\" = 1155\n          \"idProduct\" = 14152\n        }\n";
    auto plugged = [&](const char* vid, const char* pid) {
        std::string out;
        (void)fs_run("/", "printf %s " + sh_quote(plane) + " | awk " + sh_quote(ioreg_device_awk(vid, pid)) + " && echo there || echo not there", &out);
        return out.substr(0, out.find('\n'));
    };
    check("a probe plugged in, its ids in either order", plugged("0483", "3748"), "there");
    check("another device's product alone (a hub's 4097), and one that only begins with it", plugged("303a", "1001"), "not there");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("boardfind: all passed\n");
    return failed ? 1 : 0;
}

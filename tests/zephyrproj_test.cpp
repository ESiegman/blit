// A Zephyr project as its files say it (zephyrproj.hpp): CMakeLists.txt,
// .west/config, CMakeCache.txt, domains.yaml and runners.yaml, as Zephyr
// v4.4 and west 1.5 write them; the runner for a board and its probe; and
// the command `west flash` is given (flash.hpp's table).
#include <cstdio>
#include <string>
#include <string_view>

#include "build.hpp"
#include "flash.hpp"
#include "zephyrproj.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected \"%s\"\n    got      \"%s\"\n", what, want.c_str(), got.c_str());
    ++failed;
}

// An nRF's (Arm), a HiFive1's (RISC-V) and native_sim's.
constexpr std::string_view kNrf = R"(# Available runners configured by board.cmake.
runners:
- nrfutil
- nrfjprog
- jlink
- pyocd
- openocd

# Default flash runner if --runner is not given.
flash-runner: nrfutil

# Default debug runner if --runner is not given.
debug-runner: jlink

# Common runner configuration values.
config:
  board_dir: /w/zephyr/boards/nordic/nrf52840dk
  # Build outputs:
  elf_file: zephyr.elf
  hex_file: zephyr.hex

# Runner specific arguments
args:
  nrfjprog:
    []

  jlink:
    - --dt-flash=y
    - --device=nRF52840_xxAA
    - --speed=4000
  pyocd:
    - --target=nrf52840
)";
constexpr std::string_view kHifive = R"(runners:
- hifive1
- openocd
- renode
flash-runner: hifive1
debug-runner: openocd
sim-runner: renode
config:
  elf_file: zephyr.elf
args:
  hifive1:
    []
  openocd:
    - --cmd-load
    - flash write_image erase
)";
constexpr std::string_view kNative = R"(runners:
- native
flash-runner: native
debug-runner: native
config:
  elf_file: zephyr.elf
  exe_file: zephyr.exe
  gdb: /usr/bin/gdb
args:
  native:
    []
)";

static Board board(std::string_view runners, std::string_view name) {
    const ZephyrRunners r = zephyr_runners(runners);
    Board b;
    b.set = true;
    b.flash = "west";
    b.chip = zephyr_chip(r, name);
    b.elf = "build/zephyr/zephyr.elf";
    b.west.build = "build";
    b.west.runners = r.all;
    b.west.usual_flash = r.flash;
    b.west.usual_debug = r.debug;
    return b;
}
static std::string flash(const Board& b) {
    FlashImage image;
    image.parts.push_back({{}, b.elf});
    const FlashPlan p = flash_plan(b, "west", "west", image, FlashMode::kFlash);
    return p.why.empty() ? p.shown : "not: " + p.why;
}

// A flash address is a number, or nothing is run.
static void addresses() {
    Board b;
    b.set = true, b.chip = "esp32s3", b.port = "/dev/ttyACM0";
    auto plan = [&](const char* address) {
        FlashImage image;
        image.parts.push_back({address, "app.bin"});
        return flash_plan(b, "esptool", "esptool", image, FlashMode::kFlash);
    };
    check("an address in hex", plan("0x10000").why, "");
    check("in decimal", plan("65536").why, "");
    check("in it goes", plan("0x10000").shown.find("0x10000 app.bin") != std::string::npos ? "yes" : plan("0x10000").shown, "yes");
    for (const char* bad : {"0x1 2", "main", "0x", "0x10000\n"})
        check("not a number: said", plan(bad).why.starts_with("The address of app.bin is not a number: ") && plan(bad).command.empty() ? "yes" : "no: " + plan(bad).why, "yes");
}

int main() {
    addresses();
    check("an application", zephyr_app("cmake_minimum_required(VERSION 3.20.0)\nfind_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})\nproject(x)\n") ? "yes" : "no", "yes");
    check("its tests' name for it", zephyr_app("  FIND_PACKAGE( Zephyr COMPONENTS unittest REQUIRED )\n") ? "yes" : "no", "yes");
    check("one commented out", zephyr_app("# find_package(Zephyr)\nproject(x)\n") ? "yes" : "no", "no");
    check("another package", zephyr_app("find_package(ZephyrSdk)\n") ? "yes" : "no", "no");

    auto config = west_config("[manifest]\npath = zephyr\nfile = west.yml\n\n; a comment\n[zephyr]\nbase = deps/zephyr\n[build]\nboard=nrf52840dk/nrf52840\n");
    check("west's Zephyr", config["zephyr.base"], "deps/zephyr");
    check("west's board", config["build.board"], "nrf52840dk/nrf52840");

    const ZephyrCache c = zephyr_cache("//The board\nBOARD:STRING=qemu_riscv32\nCACHED_BOARD:STRING=qemu_riscv32\nZEPHYR_BASE:PATH=/w/zephyr\nAPPLICATION_SOURCE_DIR:PATH=/w/app\nCMAKE_HOME_DIRECTORY:INTERNAL=/w/app\nQEMU_BIN_DIR:PATH=/usr/bin\n");
    check("a build's board", c.board, "qemu_riscv32");
    check("a build's Zephyr", c.base, "/w/zephyr");
    check("a build's application", c.app, "/w/app");
    check("not sysbuild's", c.sysbuild ? "yes" : "no", "no");

    const ZephyrDomains d = zephyr_domains("default: app\nbuild_dir: /w/build\ndomains:\n  - name: mcuboot\n    build_dir: /w/build/mcuboot\n  - name: app\n    build_dir: /w/build/app\nflash_order:\n  - mcuboot\n  - app");
    check("sysbuild's default image", d.dir(), "/w/build/app");
    check("sysbuild's images", d.images.size() == 2 ? d.images[0].first + "=" + d.images[0].second : "?", "mcuboot=/w/build/mcuboot");

    const ZephyrRunners n = zephyr_runners(kNrf), h = zephyr_runners(kHifive), s = zephyr_runners(kNative);
    check("runners", std::to_string(n.all.size()) + " " + n.flash + " " + n.debug, "5 nrfutil jlink");
    check("a runner's argument", n.arg("jlink", "--device"), "nRF52840_xxAA");
    check("a simulator", h.simulate, "renode");
    check("a program of this machine's", s.config.contains("exe_file") ? s.config.at("exe_file") + " " + s.config.at("gdb") : "?", "zephyr.exe /usr/bin/gdb");
    check("nothing in it", std::to_string(zephyr_runners("").all.size()), "0");

    check("chip, of a runner's", zephyr_chip(n, "nrf52840dk/nrf52840"), "nRF52840_xxAA");
    check("chip, of the board's name", zephyr_chip(h, "hifive1@B/fe310_g000/x"), "fe310_g000");

    // The runner, by the probe that is there.
    Board b = board(kNrf, "nrf52840dk/nrf52840");
    check("flash, no probe known", zephyr_runner_for(b, false), "nrfutil");
    check("debug, no probe known", zephyr_runner_for(b, true), "jlink");
    check("flash", flash(b), "west flash -d build --skip-rebuild -r nrfutil");
    b.probe_kind = "jlink", b.probe = "000683012345";
    check("flash through a J-Link", flash(b), "west flash -d build --skip-rebuild -r nrfutil --dev-id 000683012345");
    b.probe_kind = "cmsis-dap", b.probe = "E6614", b.probe_usb = "0d28:0204";
    check("flash through a CMSIS-DAP", flash(b), "west flash -d build --skip-rebuild -r pyocd --dev-id E6614");
    check("debug through a CMSIS-DAP", zephyr_runner_for(b, true), "pyocd");
    b.west.flash = "openocd";
    check("the runner run.json names", flash(b), "west flash -d build --skip-rebuild -r openocd --serial E6614");
    b.west.base = "/w/zephyr";
    check("in no workspace", flash(b), "ZEPHYR_BASE=/w/zephyr west flash -d build --skip-rebuild -r openocd --serial E6614");
    b.west.build.clear();
    check("no build named", flash(b).substr(0, 5), "not: ");
    Board r = board(kHifive, "hifive1");
    check("RISC-V: flash", flash(r), "west flash -d build --skip-rebuild -r hifive1");
    check("RISC-V: debug", zephyr_runner_for(r, true), "openocd");
    Board sim = board(kNative, "native_sim/native/64");
    check("native_sim: none serves gdb", zephyr_runner_for(sim, true), "");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("zephyrproj: all passed\n");
    return failed ? 1 : 0;
}

// The microcontroller boards' table (mcuboards.hpp): it reads whole; each
// board's load is a flash a tool makes; each is found by its names and its
// USB; a project for each builds for it; and what is told of an AVR by its
// name, what the probes' tools are run as, and what debugs which chip.
//
//   blit_mcuboards_test                 the checks
//   blit_mcuboards_test write FOLDER    a project of each kind for each board
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>

#include <unistd.h>

#include "boarddebug.hpp"
#include "build.hpp"
#include "flash.hpp"
#include "json.hpp"
#include "mcuboards.hpp"
#include "probes.hpp"
#include "project.hpp"
#include "zephyrproj.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void has(const std::string& what, const std::string& text, const std::string& part) {
    if (text.find(part) != std::string::npos) return;
    std::printf("FAIL: %s\n    no %s\n    in %s\n", what.c_str(), part.c_str(), text.c_str());
    ++failed;
}

static const std::string& scratch() {
    static const std::string root = [] {
        const char* t = std::getenv("TMPDIR");
        std::string d = std::string(t && *t ? t : "/tmp") + "/mcuboards.XXXXXX";
        if (!mkdtemp(d.data())) std::exit(1);
        return d;
    }();
    return root;
}
static void put(const std::filesystem::path& path, const std::string& text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path) << text;
}
static std::vector<BuildTask> configs_of(const std::string& text, std::string* problem) {
    put(std::filesystem::path(scratch()) / ".blit/run.json", text);
    return read_run_configs(scratch(), problem);
}

static const McuBoard& named(const char* name) {
    if (const McuBoard* b = mcu_board_named(name)) return *b;
    std::printf("FAIL: no board called %s\n", name);
    std::exit(1);
}
static ProjectPlan project(const char* kind, const McuBoard& b) {
    for (const ProjectKind& k : project_kinds()) {
        if (k.name != kind) continue;
        ProjectValues v = {{"board", b.name}, {"name", "blinky"}, {"git", "true"}};
        for (const auto& [key, d] : project_defaults(k.fields)) v.try_emplace(key, d);
        return k.plan(v);
    }
    return {};
}
static std::string file_of(const ProjectPlan& p, const std::string& path) {
    for (const ProjectFile& f : p.files)
        if (f.path == path) return f.text;
    return "no " + path;
}

// What a board object's flash runs, for a file, on a port or a probe.
static std::string flashed(const std::string& board, const std::string& file, const std::string& address = {}) {
    std::string problem;
    const std::vector<BuildTask> c = configs_of("{\"configurations\": [{\"name\": \"x\", \"program\": \"p\", \"board\": " + board + "}]}", &problem);
    if (c.empty() || !problem.empty()) return "run.json: " + problem;
    const std::string tool = flash_tool_for(c[0].board);
    if (!flash_tool(tool)) return "no tool (" + tool + ")";
    FlashImage image;
    image.parts.push_back({address, file});
    const FlashPlan plan = flash_plan(c[0].board, tool, flash_programs(c[0].board, tool).front(), image, FlashMode::kFlash);
    return plan.why.empty() ? plan.shown : plan.why;
}
static std::string board_text(const McuBoard& b, const std::string& more = {}) {
    return "{\"chip\": " + json::quoted(b.chip) + (b.load.empty() ? "" : ", \"flash\": " + b.load) + more + "}";
}
static const std::string kPort = ", \"serial\": {\"port\": \"/dev/ttyACM0\"}";

static int write_all(const std::string& folder) {
    const std::pair<const char*, std::string McuBoard::*> kinds[] = {{"Arduino", &McuBoard::arduino}, {"PlatformIO", &McuBoard::pio}, {"Zephyr", &McuBoard::zephyr}};
    for (const McuBoard& b : mcu_boards())
        for (const auto& [kind, id] : kinds) {
            if ((b.*id).empty()) continue;
            std::string dir = b.name;
            for (char& c : dir)
                if (!std::isalnum(static_cast<unsigned char>(c))) c = '_';
            for (const ProjectFile& f : project(kind, b).files) put(std::filesystem::path(folder) / kind / dir / "blinky" / f.path, f.text);
        }
    return 0;
}

// What an ELF puts into the flash, and whether that is the .bin its core made:
// the check of a real build (`blit_mcuboards_test loads ELF BIN`).
static int loads_of(const char* elf, const char* bin) {
    const auto slurp = [](const char* path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    const std::string bytes = slurp(elf), want = slurp(bin);
    std::vector<std::pair<u64, std::string_view>> loads;
    if (!elf_loads(bytes, &loads) || loads.empty()) return std::puts("no loads"), 1;
    u64 lowest = ~0ull, highest = 0;
    for (const auto& [at, data] : loads) lowest = std::min(lowest, at), highest = std::max(highest, at + data.size());
    std::string image(highest - lowest > (16u << 20) ? 0 : highest - lowest, '\xff');
    for (const auto& [at, data] : loads)
        if (!image.empty()) image.replace(at - lowest, data.size(), data);
    std::printf("0x%llx %zu bytes, the .bin %zu, %s\n", static_cast<unsigned long long>(lowest), image.size(), want.size(), image == want ? "the same" : "not the same");
    return 0;
}

static void put_le(std::string* s, size_t at, u32 v, int n) {
    for (int i = 0; i < n; ++i) (*s)[at + static_cast<size_t>(i)] = static_cast<char>(v >> (8 * i));
}
// An Arduino SAMD sketch's ELF, small: its first segment is at 0x0 and holds
// the file's header, its code (a section) 0x2000 further on.
static std::string samd_elf(bool sections) {
    std::string e(0x2000 + 8 + 2 * 40, '\0');
    e.replace(0, 7, std::string("\x7f" "ELF\x01\x01\x01", 7));
    put_le(&e, 28, 52, 4), put_le(&e, 42, 32, 2), put_le(&e, 44, 1, 2);  // its one segment
    put_le(&e, 52, 1, 4), put_le(&e, 52 + 16, 0x2008, 4), put_le(&e, 52 + 20, 0x2008, 4);
    e.replace(0x2000, 8, "thecode!");
    if (!sections) return e;
    put_le(&e, 32, 0x2008, 4), put_le(&e, 46, 40, 2), put_le(&e, 48, 2, 2);
    const size_t text = 0x2008 + 40;
    put_le(&e, text + 4, 1, 4), put_le(&e, text + 8, 6, 4), put_le(&e, text + 12, 0x2000, 4), put_le(&e, text + 16, 0x2000, 4), put_le(&e, text + 20, 8, 4);
    return e;
}
static void test_loads() {
    std::vector<std::pair<u64, std::string_view>> loads;
    const auto first = [&](const std::string& e) { return elf_loads(e, &loads) && loads.size() == 1 ? std::to_string(loads[0].first) + " " + std::to_string(loads[0].second.size()) : "none"; };
    check("an ELF whose segment holds its own header: from its code on", first(samd_elf(true)), "8192 8");
    check("with no sections: the segment", first(samd_elf(false)), "0 8200");
    check("its section table cut off: the segment", first(samd_elf(true).substr(0, 0x2010)), "0 8200");
}

static void test_table() {
    std::string why;
    check("the table reads whole", std::to_string(mcu_boards_read(kMcuBoardData, &why).empty()) + why, "0");
    std::set<std::string> names;
    for (const McuBoard& b : mcu_boards()) {
        check(b.name + ": its name is its own", names.insert(b.name).second ? "" : "twice", "");
        check(b.name + ": a chip and something that builds for it", b.chip.empty() || (b.arduino.empty() && b.pio.empty() && b.zephyr.empty()) ? "one is missing" : "", "");
        check(b.name + ": a platform with its board", b.platform.empty() == b.pio.empty() ? "" : "one alone", "");
        if (!b.load.empty()) {
            const std::string file = b.load.contains("bossac") ? "fw.bin" : "fw.hex", ran = flashed(board_text(b, kPort), file, b.load.contains("bossac") ? "0x80000" : "");
            const std::string tool = b.load.contains("bossac") ? "bossac" : b.load.contains("teensy") ? "teensy_loader_cli" : b.load.contains("avrdude") ? "avrdude" : "";
            if (!tool.empty()) has(b.name + ": its load runs", ran, tool + " ");
        }
        if (!b.arduino.empty()) {
            check(b.name + ": an FQBN", std::ranges::count(b.arduino, ':') >= 2 ? "" : b.arduino, "");
            const McuBoard* of = mcu_board_of_fqbn(b.arduino);
            check(b.name + ": by its FQBN", of ? of->chip : "none", b.chip);
            const std::string vendor = b.arduino.substr(0, b.arduino.find(':'));
            check(b.name + ": its core's index", vendor == "arduino" || !arduino_index(vendor).empty() ? "" : "none for " + vendor, "");
            const ProjectPlan p = project("Arduino", b);
            has(b.name + ": its sketch", file_of(p, "sketch.yaml"), "default_fqbn: " + b.arduino + "\n");
            has(b.name + ": its LED", file_of(p, "blinky.ino"), "kLed = " + (b.led.empty() ? "LED_BUILTIN" : b.led) + ";");
        }
        if (!b.pio.empty()) {
            const McuBoard* of = mcu_board_of_pio(b.pio);
            check(b.name + ": by its PlatformIO board", of ? of->chip : "none", b.chip);
            has(b.name + ": its environment", file_of(project("PlatformIO", b), "platformio.ini"), "platform = " + b.platform + "\nboard = " + b.pio + "\n");
        }
        if (!b.zephyr.empty()) check(b.name + ": its Zephyr board, read back", zephyr_board_set(file_of(project("Zephyr", b), "CMakeLists.txt")), b.zephyr);
        // (The run configuration of either reads as a board's.)
        for (const char* kind : {"Arduino", "PlatformIO"}) {
            const std::string run = file_of(project(kind, b), ".blit/run.json");
            if (run.starts_with("no ") || (kind[0] == 'A' ? b.arduino : b.pio).empty()) continue;
            std::string problem;
            const std::vector<BuildTask> c = configs_of(run, &problem);
            check(b.name + ": " + kind + "'s run configuration", c.size() == 1 && problem.empty() ? c[0].board.chip : problem, b.chip);
        }
    }
    check("a line that is none", (mcu_boards_read("board X\nchip Y\nwhat z\n", &why), why.empty() ? "nothing" : "said"), "said");
}

static void test_avr() {
    std::string s;
    for (const char* c : {"ATmega328P", "attiny85", "AVR128DB48", "AT90USB1286", "STM32F103C8", "avr", "nRF52840_xxAA"}) s += avr_chip(c) ? 'y' : 'n';
    check("an AVR", s, "yyyynnn");
    s.clear();
    for (const char* c : {"ATmega4809", "ATmega808", "ATtiny412", "ATtiny1614", "ATtiny3227", "AVR64DD32", "ATmega328P", "ATmega2560", "ATtiny85", "ATtiny102", "ATtiny2313"}) s += avr_updi(c) ? 'y' : 'n';
    check("programmed by UPDI", s, "yyyyyynnnnn");
    check("a programmer that has ISP alone", avr_programmer("03eb:2104", "ATmega328P") + "," + avr_programmer("03eb:2104", "ATmega4809"), "avrispmkII,");
    check("none it knows", avr_programmer("0483:374b", "ATmega328P"), "");
    check("simulated", std::string(simavr_chip("ATmega328P") ? "y" : "n") + (simavr_chip("ATmega4809") ? "y" : "n"), "yn");
}

static void test_flash() {
    const auto on = [](const char* board, const char* file, const char* address = "") { return flashed(board_text(named(board), kPort), file, address); };
    check("an Uno by its boot loader", on("Arduino Uno R3", "fw.hex"), "avrdude -p ATmega328P -c arduino -P /dev/ttyACM0 -D -U flash:w:fw.hex:i");
    check("an old Nano, slower", on("Arduino Nano (old bootloader)", "fw.elf"), "avrdude -p ATmega328P -c arduino -P /dev/ttyACM0 -b 57600 -D -U flash:w:fw.elf:e");
    check("a Leonardo, touched first", on("Arduino Leonardo", "fw.hex"), "avrdude -p ATmega32U4 -c avr109 -P /dev/ttyACM0 -r -U flash:w:fw.hex:i");
    check("no port", flashed(board_text(named("Arduino Uno R3")), "fw.hex"), "avrdude needs the board's serial port (serial.port: \"Choose the probe\xE2\x80\xA6\" writes it)");
    check("by a programmer", flashed(R"({"chip": "ATmega328P", "probe": {"kind": "avrisp", "usb": "03eb:2104", "serial": "000200012345"}})", "fw.hex"),
          "avrdude -p ATmega328P -c avrispmkII -P usb:000200012345 -U flash:w:fw.hex:i");
    has("no programmer", flashed(R"({"chip": "ATmega328P"})", "fw.hex"), "avrdude needs the programmer");
    check("a Teensy", on("Teensy 4.1", "fw.hex"), "echo 'Press the button on the Teensy: it starts its boot loader'; teensy_loader_cli --mcu=TEENSY41 -w -v fw.hex");
    has("a Teensy's .elf", on("Teensy 4.1", "fw.elf"), "writes one .hex");
    const std::string bossac = R"({"chip": "ATSAMD21G18A", "flash": {"tool": "bossac"}, "serial": {"port": "/dev/ttyACM0"}})";
    check("a SAMD21, after its boot loader", flashed(bossac, "fw.bin", "0x2000"), "bossac -a -p /dev/ttyACM0 -e -w -v -R -o 0x2000 fw.bin");
    has("with no address", flashed(bossac, "fw.bin"), "says no address");
    has("built for the boot loader's place", flashed(bossac, "fw.bin", "0x00000000"), "where the boot loader bossac speaks to is");
    check("a Due, at its flash's start", flashed(R"({"chip": "ATSAM3X8E", "flash": "bossac", "serial": {"port": "/dev/ttyACM0"}})", "fw.bin", "0x80000"), "bossac -a -p /dev/ttyACM0 -e -w -v -b -R fw.bin");
    check("an MSP430's LaunchPad", flashed(R"({"chip": "MSP430F5529", "probe": {"kind": "msp-fet", "usb": "2047:0013"}})", "fw.elf"), "mspdebug ezfet 'prog fw.elf' 'verify fw.elf' reset");
    has("a CH32V by a WCH-Link", flashed(R"({"chip": "CH32V307VCT6", "probe": {"kind": "wch-link", "usb": "1a86:8010", "serial": "A1"}})", "fw.elf"), "probe-rs ");
    check("or by wlink", flashed(R"({"chip": "CH32V307VCT6", "flash": "wlink", "probe": {"kind": "wch-link", "usb": "1a86:8010", "serial": "A1"}})", "fw.elf"), "wlink -d 1a86:8010:A1 flash fw.elf");
    has("a Tiva", flashed(R"({"chip": "TM4C123GH6PM", "probe": {"kind": "ti-icdi"}})", "fw.elf"), "target/stellaris.cfg");
    has("a Kinetis, which probe-rs does not know", flashed(R"({"chip": "MK64FN1M0VLL12", "probe": {"kind": "cmsis-dap"}})", "fw.elf"), "target/kx.cfg");
}

static void test_debug() {
    const auto preset = [](const std::string& board) {
        std::string problem;
        const std::vector<BuildTask> c = configs_of("{\"configurations\": [{\"name\": \"x\", \"program\": \"p\", \"board\": " + board + "}]}", &problem);
        if (c.empty()) return problem;
        const BoardDebug d = board_debug(c[0].board, scratch() + "/none.elf", false, true);
        return d.why.empty() ? d.preset : d.why;
    };
    check("an Uno, simulated", preset(R"({"chip": "ATmega328P"})"), "simavr");
    check("one simavr has not", preset(R"({"chip": "ATmega4809"})"), "ATmega4809 is not one simavr simulates, and blit has no other debugger for an AVR");
    check("an MSP430", preset(R"({"chip": "MSP430F5529", "probe": {"kind": "msp-fet", "usb": "2047:0013"}})"), "mspdebug");
    check("a CH32V", preset(R"({"chip": "CH32V307VCT6", "probe": {"kind": "wch-link"}})"), "probe-rs");
    check("a Tiva", preset(R"({"chip": "TM4C123GH6PM", "probe": {"kind": "ti-icdi"}})"), "openocd");
    check("a Kinetis", preset(R"({"chip": "MK64FN1M0VLL12", "probe": {"kind": "cmsis-dap"}})"), "openocd");
}

static std::vector<ProbeRow> plugged(u16 vid, u16 pid, const char* serial, const char* product, bool port) {
    UsbDevice d;
    d.vid = vid, d.pid = pid, d.serial = serial, d.product = product;
    if (port) d.ports.push_back({"/dev/ttyACM0", 0, ""});
    return probe_rows({d});
}
static std::string said(const std::vector<ProbeRow>& rows) {
    std::string s;
    for (const ProbeRow& r : rows) s += (s.empty() ? "" : " | ") + r.name + " " + r.kind + (r.port.empty() ? "" : " " + r.port) + (r.load.empty() ? "" : " " + r.load);
    return s;
}
static std::string written(const std::string& board, const ProbeRow& row) {
    std::string text = "{\"configurations\": [{\"name\": \"x\", \"program\": \"p\"" + (board.empty() ? "" : ", \"board\": " + board) + "}]}", why;
    if (!board_set_probe(text, "x", row, &why)) return "why: " + why;
    std::string problem;
    const std::vector<BuildTask> c = configs_of(text, &problem);
    return c.empty() ? problem : c[0].board.chip + " " + c[0].board.flash + " " + c[0].board.flash_interface + " " + c[0].board.port;
}

static void test_plugged() {
    const std::vector<ProbeRow> uno = plugged(0x2341, 0x0043, "7", "", true);
    check("an Uno", said(uno), "Arduino Uno R3 (ATmega328P) serial /dev/ttyACM0 {\"tool\": \"avrdude\", \"interface\": \"arduino\"}");
    check("one whose port is not there: a USB device like any other", said(plugged(0x2341, 0x0043, "7", "", false)), "USB device usb");
    has("a Uno R4's DFU boot loader", said(plugged(0x2341, 0x0369, "7", "", false)), "in its boot loader dfu");
    has("a Teensy's boot loader", said(plugged(0x16c0, 0x0478, "1", "", false)), "halfkay");
    has("a micro:bit is a probe", said(plugged(0x0d28, 0x0204, "9904360259", "BBC micro:bit CMSIS-DAP", true)), "nRF52833_xxAA) cmsis-dap");
    has("a WCH-Link", said(plugged(0x1a86, 0x8010, "A1", "WCH-Link", true)), "WCH-Link wch-link");
    has("a libusb device that is no USBasp", said(plugged(0x16c0, 0x05dc, "", "Something", false)) + ".", ".");
    if (uno.empty()) return;
    check("chosen for a board with nothing said", written("", uno[0]), "ATmega328P avrdude arduino /dev/ttyACM0");
    check("and for one that says its chip and tool", written(R"({"chip": "ATmega328PB", "flash": "avrdude"})", uno[0]), "ATmega328PB avrdude  /dev/ttyACM0");
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "write") return write_all(argv[2]);
    if (argc == 4 && std::string(argv[1]) == "loads") return loads_of(argv[2], argv[3]);
    test_table();
    test_loads();
    test_avr();
    test_flash();
    test_debug();
    test_plugged();
    std::filesystem::remove_all(scratch());
    if (failed) return 1;
    std::printf("mcuboards: ok, %zu boards\n", mcu_boards().size());
}

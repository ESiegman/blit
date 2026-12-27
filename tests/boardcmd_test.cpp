// The commands that do one thing to a board (src/editor/boardcmd.cpp): its
// memory read and written while it runs, through each tool it can be
// flashed with, and what each prints read as the values; and a switched USB
// port's commands (src/editor/usbpower.cpp).
#include <cstdio>
#include <string>
#include <vector>

#include "boardcmd.hpp"
#include "build.hpp"
#include "usbpower.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected \"%s\"\n    got      \"%s\"\n", what, want.c_str(), got.c_str());
    ++failed;
}

// The command as shown, without the shell's start.
static std::string words(const Board& b, const BoardMemory& m) {
    if (m.command.empty()) return "none: " + m.why;
    return m.tool + ": " + board_shown(m.command.substr(board_prelude(b).size()));
}

static std::string values(std::string_view out, u64 at, u32 count, int bits) {
    std::vector<u32> v;
    if (!board_memory_values(out, at, count, bits, &v)) return "not all there";
    std::string s;
    for (const u32 x : v) s += (s.empty() ? "" : " ") + std::to_string(x);
    return s;
}

static std::string joined(const std::vector<std::string>& a) {
    std::string s;
    for (const std::string& w : a) s += (s.empty() ? "" : " ") + w;
    return s;
}

int main() {
    Board b;
    b.set = true;
    b.chip = "STM32F411CEUx";
    b.probe_kind = "stlink";
    b.probe = "066D";
    b.probe_usb = "0483:374b";
    b.flash = "probe-rs";
    check("probe-rs reads words", words(b, board_memory_read(b, 0x20000000, 2, 32)), "probe-rs: probe-rs read --chip STM32F411CEUx --probe 0483:374b:066D --non-interactive b32 0x20000000 2");
    check("and writes bytes", words(b, board_memory_write(b, 0x20000004, {1, 255}, 8)), "probe-rs: probe-rs write --chip STM32F411CEUx --probe 0483:374b:066D --non-interactive b8 0x20000004 0x1 0xff");
    b.flash = "openocd";
    check("OpenOCD: as many units", words(b, board_memory_read(b, 0x20000000, 2, 16)),
          "openocd: openocd -f interface/stlink.cfg -c 'adapter serial 066D' -f target/stm32f4x.cfg -c init -c 'mdh 0x20000000 2' -c exit 2>&1");
    check("and each value at its own address", words(b, board_memory_write(b, 0x20000000, {7, 8}, 32)),
          "openocd: openocd -f interface/stlink.cfg -c 'adapter serial 066D' -f target/stm32f4x.cfg -c init -c 'mww 0x20000000 0x7' -c 'mww 0x20000004 0x8' -c exit 2>&1");
    // A piece of flash read so: 64 KB at a time, each in a file of its own, put together again.
    {
        const BoardMemory m = board_flash_read(b, 0x080e0000, 0x10008, "/tmp/d");
        check("flash read as memory", std::to_string(board_flash_pieces(0x10008)) + " " + (m.command.find("mdw 0x80e0000 16384'") != std::string::npos && m.command.find("mdw 0x80f0000 2'") != std::string::npos && m.command.find(">/tmp/d.1 ||") != std::string::npos ? "both" : m.command), "2 both");
        std::string bytes, first = "0x080e0000:";
        for (int i = 0; i < 16384; ++i) first += " 01020304";
        check("and put together", board_flash_bytes({first, "0x080f0000: 41424344 00000045"}, 0x080e0000, 0x10008, &bytes) ? std::to_string(bytes.size()) + " " + bytes.substr(0x10000, 5) : "not all there", "65544 DCBAE");
        check("not without its end", board_flash_bytes({first, "0x080f0000: 41424344"}, 0x080e0000, 0x10008, &bytes) ? "read" : "not all there", "not all there");
    }
    // Zephyr's west: by the tool its runner is.
    {
        Board z = b;
        z.flash = "west", z.west.usual_flash = "pyocd", z.west.runners = {"pyocd", "openocd"};
        check("west's runner", board_memory_read(z, 0x20000000, 3, 32).tool, "pyocd");
        z.west.usual_flash = "nrfutil", z.west.runners = {"nrfutil"}, z.probe_kind = "jlink";
        check("west's nrfutil: J-Link's own", board_memory_read(z, 0x20000000, 3, 32).tool, "JLinkExe");
        check("its flash", board_flash_save(z, 0, 1024, "f").tool, "JLinkExe");
        z.west.usual_flash = "linkserver", z.west.runners = {"linkserver"}, z.probe_kind = "stlink";
        check("a runner that is no such tool: OpenOCD", board_memory_read(z, 0x20000000, 3, 32).tool, "openocd");
    }
    b.flash = "pyocd";
    check("pyOCD counts bytes, and attaches without a reset", words(b, board_memory_read(b, 0x20000000, 3, 32)), "pyocd: pyocd cmd --connect attach -t stm32f411ceux -u 066D -c 'read32 0x20000000 12'");
    b.flash = "stm32cubeprogrammer";
    check("STM32CubeProgrammer: plugged in hot", words(b, board_memory_read(b, 0x20000000, 1, 32)), "STM32_Programmer_CLI: STM32_Programmer_CLI -c port=SWD mode=HOTPLUG sn=066D -r32 0x20000000 4");
    b.flash = "jlink";
    b.probe_kind = "jlink";
    check("J-Link Commander: all in hex", board_memory_read(b, 0x20000000, 16, 32).command.find("printf 'mem32 20000000, 10\\nexit\\n'") != std::string::npos ? "yes" : board_memory_read(b, 0x20000000, 16, 32).command, "yes");
    check("a write a line for each", board_memory_write(b, 0x20000000, {1, 2}, 16).command.find("printf 'w2 20000000, 1\\nw2 20000002, 2\\nexit\\n'") != std::string::npos ? "yes" : "no", "yes");
    {
        Board e;  // (esptool talks to a boot ROM: no memory of a running chip, and no probe OpenOCD knows)
        e.set = true;
        e.chip = "esp32";
        e.port = "/dev/ttyUSB0";
        const BoardMemory m = board_memory_read(e, 0x3ffb0000, 1, 32);
        check("a board with a serial port alone: why not", m.command.empty() && !m.why.empty() ? "said" : m.command, "said");
        Board none;
        none.set = true;
        check("a board that says nothing", words(none, board_memory_read(none, 0, 1, 32)), "none: the board says no probe and no flash tool");
    }

    {
        const auto save = [](const Board& on, u64 at, u64 size) {
            const BoardMemory m = board_flash_save(on, at, size, "/c/f l.bin");
            return m.command.empty() ? "none: " + m.why : board_shown(m.command.substr(m.command.find("S=$(pick ")));  // (after where the tools are)
        };
        Board e;
        e.chip = "ESP32-S3", e.port = "/dev/ttyACM0", e.set = true;
        check("an ESP32's flash saved", save(e, 0x110000, 0x4000), "esptool --chip esp32s3 -p /dev/ttyACM0 read_flash 0x110000 0x4000 '/c/f l.bin'");
        // (espefuse leaves the chip in its boot ROM, which an ESP32-S3 on its own USB showed: nothing it prints until esptool resets it.)
        const std::string fuses = esp_efuse_command(e, "summary");
        check("its eFuses, as shown", board_shown(fuses), "espefuse --chip esp32s3 -p /dev/ttyACM0 summary");
        check("then the board reset", fuses.substr(fuses.find("; s=$?")), "; s=$?; [ $s != 0 ] || { R=$(pick esptool esptool.py) && \"$R\" --chip esp32s3 -p /dev/ttyACM0 --after hard_reset chip_id >/dev/null 2>&1; }; exit $s");
        check("its tools looked for where they are installed", board_prelude(e).find(".espressif") != std::string::npos ? "yes" : "no", "yes");
        Board r;
        r.set = true, r.chip = "RP2040", r.flash = "picotool";
        check("another chip's not", board_prelude(r).find(".espressif") != std::string::npos ? "yes" : "no", "no");
        check("an RP2040's", save(r, 0x10100000, 0x100000), "picotool save -r 0x10100000 0x10200000 '/c/f l.bin' -t bin -f");
        // (picotool 2.3.1 says "ERROR: unexpected option: -r" with -f before
        // it, and "ERROR: unexpected option: -o" with the file after it: the
        // board's options come last. A Pico on the Mac took these.)
        const auto load = [](const Board& on) { const std::string c = pico_flash_load(on, 0x10100000, "/p/fs.bin"); return board_shown(c.substr(c.find("S=$(pick "))); };
        check("a filesystem image written", load(r), "picotool load -v /p/fs.bin -t bin -o 0x10100000 -f && { \"$S\" reboot >/dev/null 2>&1 || true; }");
        r.probe = "0123456789ABCDEF", r.probe_kind = "pico-serial", r.probe_usb = "2e8a:000a";
        check("the board named, last", save(r, 0x10100000, 0x100000), "picotool save -r 0x10100000 0x10200000 '/c/f l.bin' -t bin --ser 0123456789ABCDEF -f");
        // (Firmware that picotool cannot reset: a 1200 baud touch first, and its program started after.)
        r.probe.clear(), r.touch = true, r.port = "/dev/cu.usbmodem1101";
        const std::string touched = pico_flash_load(r, 0x10100000, "/p/fs.bin");
        check("its port touched before it", touched.find("stty -f /dev/cu.usbmodem1101 1200") < touched.find("load -v") ? "yes" : touched, "yes");
        check("and started after a read", save(r, 0x10100000, 16).ends_with("|| true; }") ? "yes" : "no", "yes");
        Board c;
        c.set = true, c.chip = "STM32F411CEUx", c.flash = "stm32cubeprogrammer";
        check("STM32CubeProgrammer's", save(c, 0x08060000, 0x20000), "STM32_Programmer_CLI -c port=SWD mode=HOTPLUG -u 0x8060000 0x20000 '/c/f l.bin'");
        Board o;
        o.set = true, o.chip = "STM32F411CEUx", o.probe_kind = "stlink", o.flash = "probe-rs";
        check("one whose tool reads none back: OpenOCD's", save(o, 0x08060000, 1024).find("-c 'dump_image {/c/f l.bin} 0x8060000 1024'") != std::string::npos ? "OpenOCD's" : save(o, 0x08060000, 1024), "OpenOCD's");
        Board none;
        none.set = true;
        check("none", save(none, 0, 1), "none: the board says no probe and no flash tool");
    }

    check("probe-rs's: values alone", values("00000001 ffffffff\n", 0x20000000, 2, 32), "1 4294967295");
    check("OpenOCD's, among its words", values("Open On-Chip Debugger 0.12.0\nInfo : clock speed 2000 kHz\n0x20000000: 00000001 00000002 \n0x20000008: 0000000a \n", 0x20000000, 3, 32), "1 2 10");
    check("halfwords", values("0x20000000: 0001 00ff \n", 0x20000000, 2, 16), "1 255");
    check("pyOCD's, its characters after them", values("20000000:  48 69 00 0a    |Hi..|\n", 0x20000000, 4, 8), "72 105 0 10");
    check("STM32CubeProgrammer's", values("Reading 32-bit memory content\n  Size          : 8 Bytes\n  Address:      : 0x20000000\n\n0x20000000 : 00000005 00000006\n", 0x20000000, 2, 32), "5 6");
    check("J-Link's", values("J-Link>mem32 20000000, 2\n20000000 = 00000003 00000004 \nJ-Link>exit\n", 0x20000000, 2, 32), "3 4");
    check("one short: said", values("0x20000000: 00000001 \n", 0x20000000, 2, 32), "not all there");
    check("another place's: not taken", values("0x20000100: 00000001 \n", 0x20000000, 1, 32), "not all there");

    UsbSwitch u;
    std::string why;
    check("uhubctl", usb_switch("uhubctl:1-1.4:2", &u, &why) ? joined(u.on) + " | " + joined(u.off) + " | " + u.name : why, "uhubctl -l 1-1.4 -p 2 -a on | uhubctl -l 1-1.4 -p 2 -a off | port 2 of the hub 1-1.4");
    check("a YKUSH by its serial number", usb_switch("ykush:YK12345:1", &u, &why) ? joined(u.on) + " | " + joined(u.off) : why, "ykushcmd -s YK12345 -u 1 | ykushcmd -s YK12345 -d 1");
    check("the only YKUSH3", usb_switch("ykush3:3", &u, &why) ? joined(u.off) : why, "ykushcmd ykush3 -d 3");
    check("a YKUSH XS has one port", usb_switch("ykushxs:1", &u, &why) ? joined(u.off) : why, "ykushcmd ykushxs -d");
    check("uhubctl without a hub", usb_switch("uhubctl:2", &u, &why) ? "taken" : why, "\"uhubctl:2\" is not uhubctl:LOCATION:PORT");
    check("an option in place of a hub", usb_switch("uhubctl:-x:2", &u, &why) ? "taken" : "refused", "refused");
    check("an unknown switch", usb_switch("relay:1", &u, &why) ? "taken" : why.substr(0, 38), "\"relay:1\" is no switched USB port (uhu");
    if (!failed) std::printf("all passed\n");
    return failed != 0;
}

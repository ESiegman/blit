#include "mcuboards.hpp"

#include <algorithm>
#include <cctype>

#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::vector<std::string> words_of(std::string_view s) {
    std::vector<std::string> out;
    for (const std::string_view w : str_split(s, ' '))
        if (!w.empty()) out.emplace_back(w);
    return out;
}

bool usb_ids(const std::vector<std::string>& ids) {
    return std::ranges::all_of(ids, [](const std::string& s) {
        if (s.size() != 9 || s[4] != ':') return false;
        for (size_t i = 0; i < 9; ++i)
            if (i != 4 && !std::isxdigit(static_cast<unsigned char>(s[i]))) return false;
        return s == str_lower(s);
    });
}

// "vendor:arch:board" of an FQBN, without its options.
std::string_view fqbn_board(std::string_view fqbn) {
    size_t colon = 0;
    for (int n = 0; n < 3; ++n) {
        colon = fqbn.find(':', n ? colon + 1 : 0);
        if (colon == std::string_view::npos) return fqbn;
    }
    return fqbn.substr(0, colon);
}

bool digits(std::string_view s) { return !s.empty() && std::ranges::all_of(s, [](unsigned char c) { return std::isdigit(c) != 0; }); }

}  // namespace

std::vector<McuBoard> mcu_boards_read(std::string_view text, std::string* why) {
    std::vector<McuBoard> out;
    int line_no = 0;
    const auto no = [&](const std::string& what) {
        if (why->empty()) *why = "line " + std::to_string(line_no) + ": " + what;
    };
    for (const std::string_view raw : str_split(text, '\n')) {
        ++line_no;
        const std::string_view line = str_trim(raw, " \t\r");
        if (line.empty() || line.front() == '#') continue;
        const size_t sp = line.find(' ');
        const std::string_view key = line.substr(0, sp), rest = sp == std::string_view::npos ? std::string_view{} : str_trim(line.substr(sp), " ");
        if (rest.empty()) {
            no(std::string(key) + " says nothing");
            continue;
        }
        if (key == "board") {
            out.emplace_back().name = rest;
            continue;
        }
        if (out.empty()) {
            no("a board's name comes first (board NAME)");
            continue;
        }
        McuBoard& b = out.back();
        std::vector<std::string> w = words_of(rest);
        if (key == "chip") b.chip = rest;
        else if (key == "arduino") b.arduino = rest;
        else if (key == "zephyr") b.zephyr = rest;
        else if (key == "led") b.led = rest;
        else if (key == "include") b.include = rest;
        else if (key == "pio") {
            if (w.size() != 2) no("pio is the platform and the board");
            else b.platform = w[0], b.pio = w[1];
        } else if (key == "load") {
            json::Doc d;
            if (!d.parse(std::string(rest)) || d.root()["tool"].str().empty()) no("load is a flash object, with its tool");
            else b.load = rest;
        } else if (key == "usb" || key == "boot") {
            if (!usb_ids(w)) no(std::string(key) + " is USB ids (2341:0043)");
            else (key == "usb" ? b.usb : b.boot) = std::move(w);
        } else if (key == "daplink") b.daplink = std::move(w);
        else no("no such word: " + std::string(key));
    }
    return out;
}

const std::vector<McuBoard>& mcu_boards() {
    static const std::vector<McuBoard> k = [] {
        std::string why;  // (the test reads the table and wants none)
        return mcu_boards_read(kMcuBoardData, &why);
    }();
    return k;
}

const McuBoard* mcu_board_named(std::string_view name) {
    for (const McuBoard& b : mcu_boards())
        if (b.name == name) return &b;
    return nullptr;
}

const McuBoard* mcu_board_of_fqbn(std::string_view fqbn) {
    // (The one written alike, options and all, before another of its kind:
    // STM32's Nucleo-64 boards are one board and an option each.)
    const McuBoard* same = nullptr;
    int alike = 0;
    for (const McuBoard& b : mcu_boards()) {
        if (b.arduino.empty()) continue;
        if (b.arduino == fqbn) return &b;
        if (fqbn_board(b.arduino) != fqbn_board(fqbn)) continue;
        // (Its options among the FQBN's: "pnum=NUCLEO_F401RE,upload_method=swdMethod".)
        const std::string_view options = std::string_view(b.arduino).substr(fqbn_board(b.arduino).size());
        const bool within = !options.empty() && ("," + std::string(fqbn.substr(std::min(fqbn.size(), fqbn_board(fqbn).size() + 1))) + ",").find("," + std::string(options.substr(1)) + ",") != std::string::npos;
        if (within) return &b;
        if (options.empty() || !same) same = &b;
        ++alike;
    }
    // (One with options the FQBN has not got says nothing of its chip.)
    if (!same) return nullptr;
    const bool plain = fqbn_board(same->arduino).size() == same->arduino.size();
    return plain || (alike == 1 && fqbn_board(fqbn).size() == fqbn.size()) ? same : nullptr;
}

const McuBoard* mcu_board_of_pio(std::string_view board) {
    if (board.empty()) return nullptr;
    for (const McuBoard& b : mcu_boards())
        if (b.pio == board) return &b;
    return nullptr;
}

const McuBoard* mcu_board_on_usb(std::string_view usb, std::string_view serial, bool* boot) {
    const McuBoard* found = nullptr;
    int n = 0;
    *boot = false;
    for (const McuBoard& b : mcu_boards()) {
        const bool in_boot = std::ranges::contains(b.boot, usb);
        if (!in_boot && !std::ranges::contains(b.usb, usb)) continue;
        if (n++ == 0) found = &b, *boot = in_boot;
    }
    if (n) return n == 1 ? found : nullptr;
    if (usb == "0d28:0204" && serial.size() > 4)
        for (const McuBoard& b : mcu_boards())
            if (std::ranges::contains(b.daplink, serial.substr(0, 4))) return &b;
    return nullptr;
}

std::string_view arduino_index(std::string_view vendor) {
    // Each from its core's own page: Espressif's docs (Installing), the
    // arduino-pico README, STM32duino's wiki, PJRC's Teensyduino download
    // page, Adafruit's arduino-board-index, Seeed's ArduinoCore-samd and
    // Adafruit_nRF52_Arduino, openwch/board_manager_files, and Silicon
    // Labs' arduino README.
    static constexpr std::pair<std::string_view, std::string_view> kIndexes[] = {
        {"esp32", "https://espressif.github.io/arduino-esp32/package_esp32_index.json"},
        {"rp2040", "https://github.com/earlephilhower/arduino-pico/releases/download/global/package_rp2040_index.json"},
        {"STMicroelectronics", "https://github.com/stm32duino/BoardManagerFiles/raw/main/package_stmicroelectronics_index.json"},
        {"teensy", "https://www.pjrc.com/teensy/package_teensy_index.json"},
        {"adafruit", "https://adafruit.github.io/arduino-board-index/package_adafruit_index.json"},
        {"Seeeduino", "https://files.seeedstudio.com/arduino/package_seeeduino_boards_index.json"},
        {"WCH", "https://raw.githubusercontent.com/openwch/board_manager_files/main/package_ch32v_index.json"},
        {"SiliconLabs", "https://siliconlabs.github.io/arduino/package_arduinosilabs_index.json"},
    };
    vendor = vendor.substr(0, vendor.find(':'));
    for (const auto& [name, url] : kIndexes)
        if (name == vendor) return url;
    return {};
}

bool avr_chip(std::string_view chip) {
    const std::string c = str_lower(chip);
    if (c.starts_with("atmega") || c.starts_with("attiny") || c.starts_with("at90")) return true;
    return c.starts_with("avr") && c.size() > 5 && std::isdigit(static_cast<unsigned char>(c[3])) != 0;
}

bool avr_updi(std::string_view chip) {
    // (Every part with PM_UPDI in avrdude 8.1's avrdude.conf, and no other:
    // the test has them.)
    const std::string c = str_lower(chip);
    if (c.starts_with("avr")) return avr_chip(chip);
    if (c.starts_with("atmega")) {
        const std::string_view n = std::string_view(c).substr(6);
        return digits(n) && n.size() >= 3 && n[n.size() - 2] == '0' && (n.back() == '8' || n.back() == '9');
    }
    if (c.starts_with("attiny")) {
        const std::string_view n = std::string_view(c).substr(6);
        return digits(n) && n.size() >= 3 && n != "102" && n != "104" && n[n.size() - 2] >= '0' && n[n.size() - 2] <= '2' && std::string_view("2467").contains(n.back());
    }
    return false;
}

std::string avr_programmer(std::string_view usb, std::string_view chip) {
    // avrdude 8.1's avrdude.conf: each programmer's usbvid and usbpid, its
    // name for ISP and the one for UPDI.
    struct Programmer {
        std::string_view usb, isp, updi;
    };
    static constexpr Programmer k[] = {
        {"03eb:2104", "avrispmkII", ""},
        {"03eb:2106", "stk600", ""},
        {"03eb:2103", "jtag2isp", ""},
        {"03eb:2107", "dragon_isp", ""},
        {"03eb:2110", "jtag3isp", "jtag3updi"},
        {"03eb:2140", "jtag3isp", "jtag3updi"},
        {"03eb:2141", "atmelice_isp", "atmelice_updi"},
        {"03eb:2144", "powerdebugger_isp", "powerdebugger_updi"},
        {"03eb:2111", "", "xplainedpro_updi"},
        {"03eb:2145", "xplainedmini", "xplainedmini_updi"},
        {"03eb:2175", "", "pkobn_updi"},
        {"03eb:2177", "pickit4_isp", "pickit4_updi"},
        {"04d8:9012", "pickit4_mplab_isp", "pickit4_mplab_updi"},
        {"04d8:9036", "pickit5_isp", "pickit5_updi"},
        {"04d8:9055", "pickit_basic_isp", "pickit_basic_updi"},
        {"03eb:2180", "snap_isp", "snap_updi"},
        {"04d8:9018", "snap_mplab_isp", "snap_mplab_updi"},
        {"16c0:05dc", "usbasp", ""},
        {"1781:0c9f", "usbtiny", ""},
    };
    for (const Programmer& p : k)
        if (p.usb == usb) return std::string(avr_updi(chip) ? p.updi : p.isp);
    return {};
}

bool simavr_chip(std::string_view chip) {
    // simavr's simavr/cores/sim_*.c: the chips each core names.
    static constexpr std::string_view k[] = {
        "atmega8", "atmega8l", "atmega16", "atmega32", "atmega48", "atmega48p", "atmega48pa", "atmega88", "atmega88p", "atmega88pa", "atmega168", "atmega168p", "atmega168pa",
        "atmega328", "atmega328p", "atmega328pb", "atmega128", "atmega128l", "atmega1280", "atmega1281", "atmega1284", "atmega1284p", "atmega2560", "atmega2561",
        "atmega164", "atmega164p", "atmega164pa", "atmega324", "atmega324p", "atmega324a", "atmega324pa", "atmega644", "atmega644p", "atmega16u2", "atmega32u2", "atmega16u4", "atmega32u4", "atmega169p", "at90usb162",
        "attiny13", "attiny13a", "attiny24", "attiny25", "attiny44", "attiny45", "attiny84", "attiny85", "attiny2313", "attiny2313v", "attiny2313a", "attiny4313", "attiny1634",
    };
    return std::ranges::contains(k, std::string_view(str_lower(chip)));
}

bool msp430_chip(std::string_view chip) { return str_lower(chip).starts_with("msp430"); }

}  // namespace blit

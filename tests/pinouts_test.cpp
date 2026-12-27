// Pinout cards (pinouts.hpp): the ones built in checked against what their
// specifications say of a few pins, every one drawn, and a project's read.
#include <algorithm>
#include <cstdio>
#include <set>
#include <string>

#include "boardpinouts.hpp"
#include "project.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void yes(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }
static void has(const std::string& what, const std::string& got, const std::string& part) { check(what, got.find(part) != std::string::npos ? part : got, part); }

static const std::vector<PinoutCard>& all() {
    static const std::vector<PinoutCard> cards = [] {
        std::vector<PinoutCard> out = pinouts();
        for (PinoutCard& c : fpga_pinouts()) out.push_back(std::move(c));
        return out;
    }();
    return cards;
}
static const PinoutCard& card(std::string_view starts) {
    for (const PinoutCard& c : all())
        if (c.name.starts_with(starts)) return c;
    check("a card", "none", std::string(starts));
    static const PinoutCard none;
    return none;
}
static std::string pin(std::string_view starts, std::string_view number, size_t part = 0) {
    const PinoutCard& c = card(starts);
    if (part < c.parts.size())
        for (const PinoutPin& p : c.parts[part].pins)
            if (p.number == number) return p.name + (p.what.empty() ? "" : " (" + p.what + ")");
    return "none";
}
static std::string page(const PinoutCard& c, size_t part = 0, size_t at = 0, size_t* line = nullptr) {
    std::string s;
    for (const PinoutLine& l : pinout_page(c, part, at, line)) s += l.text + "\n";
    return s;
}

static void test_pins() {
    // The ARM Debug Interface's 10-pin connector, and what sits elsewhere on the older one.
    check("Cortex Debug 2", pin("ARM Cortex Debug, 10", "2"), "SWDIO/TMS");
    check("Cortex Debug 4", pin("ARM Cortex Debug, 10", "4"), "SWCLK/TCK");
    check("Cortex Debug 10", pin("ARM Cortex Debug, 10", "10"), "RESET#");
    check("ARM JTAG 7", pin("ARM JTAG", "7"), "TMS/SWDIO");
    check("ARM JTAG 9", pin("ARM JTAG", "9"), "TCK/SWCLK");
    has("USB-C A5", pin("USB Type-C", "A5"), "CC1");
    has("USB-C B12", pin("USB Type-C", "B12"), "GND");
    has("HDMI 19", pin("HDMI Type-A", "19"), "HPD");
    has("microSD 3", pin("microSD", "3"), "CMD (SPI: MOSI)");
    has("SD 3", pin("SD card", "3"), "VSS1");
    has("CAN 7", pin("CAN bus", "7"), "CAN_H");
    has("CAN 2", pin("CAN bus", "2"), "CAN_L");
    has("OBD 6", pin("OBD", "6"), "CAN_H");
    has("RS-232 3, a computer's", pin("RS-232", "3"), "TXD (out)");
    has("Pmod 4", pin("Pmod", "4"), "SPI SCK");
    has("ATX 16", pin("ATX", "16"), "PS_ON#");
    has("Pi 8", pin("Raspberry Pi, 40", "8"), "GPIO14 (UART TXD)");
    has("Pi 40", pin("Raspberry Pi, 40", "40"), "GPIO21");
    has("Pico 21", pin("Raspberry Pi Pico", "21"), "GP16 (SPI0 RX, UART0 TX, I2C0 SDA");
    has("Pico 31", pin("Raspberry Pi Pico", "31"), "GP26 (ADC0");
    has("Nucleo CN10 11", pin("ST Nucleo", "11", 1), "PA5 (D13, SPI SCK, LED LD2)");
    has("ESP32 J3's top", pin("ESP32-DevKitC", "38"), "GND");
    // An FPGA board's, from what New Project knows of it.
    has("Basys 3's clock", pin("Basys 3", "W5"), "clk (100 MHz)");
    has("Basys 3's first LED", pin("Basys 3", "U16", 2), "led0");
}

static void test_kinds() {
    for (const char* n : {"GND", "VSS2", "AGND", "RED_GND", "GND_DRAIN", "GNDDetect"}) yes(std::string(n) + " is ground", pin_kind(n) == PinKind::kGround);
    for (const char* n : {"3V3", "+12V", "-12V", "5V", "3.3V", "+1V5", "+3V3AUX", "VBUS", "VTref", "VCC", "CAN_V+"}) yes(std::string(n) + " is a supply", pin_kind(n) == PinKind::kSupply);
    for (const char* n : {"GPIO2", "D13", "3V3_EN", "CAN_H", "VSYNC", "PA5", "SCL", "VP", "J1850+", ""}) yes(std::string(n) + " is a signal", pin_kind(n) == PinKind::kSignal);
}

static void test_drawn() {
    // Two rows of a pin header; the pin asked for, its line.
    size_t line = 0;
    std::string s = page(card("AVR ISP, 6"), 0, 3, &line);
    has("the first row", s, "MISO \xE2\x94\x82 1     2 \xE2\x94\x82 VCC");
    has("the last row", s, "RST# \xE2\x94\x82 5     6 \xE2\x94\x82 GND");
    has("its line", pinout_page(card("AVR ISP, 6"), 0, 3, nullptr).at(line).text, "3     4");
    // Two sides, of unequal lengths: down the left, up the right, meeting at the bottom.
    s = page(card("Adafruit Feather"));
    has("beside each other at the bottom", s, "\xE2\x94\x82 16     17 \xE2\x94\x82 SDA");
    has("the shorter side's top", s, "\xE2\x94\x82  5     28 \xE2\x94\x82 VBAT");
    // Two rows counted the same way.
    has("columns", page(card("Pmod")), "\xE2\x94\x82  6     12 \xE2\x94\x82 VCC");
    // Every one drawn: each pin's number and name on it, its styles in order, its own line found.
    std::set<std::string> names;
    for (const PinoutCard& c : all()) {
        yes(c.name + ", once", names.insert(c.name).second);
        for (size_t k = 0; k < c.parts.size(); ++k)
            for (size_t i = 0; i < c.parts[k].pins.size(); ++i) {
                const PinoutPin& p = c.parts[k].pins[i];
                size_t at = 0, col = 0;
                const auto lines = pinout_page(c, k, i, &at, &col);
                const std::string& text = lines.at(at).text;
                if (text.find(p.name) == std::string::npos || text.find(p.number) == std::string::npos || text.find(p.what) == std::string::npos) check(c.name + ", " + p.name, text, p.number + " " + p.name);
                if (text.compare(col, p.number.size(), p.number) != 0) check(c.name + ", where " + p.name + " is", text.substr(std::min(col, text.size())), p.number);
                if (i) continue;
                for (const PinoutLine& l : lines) {
                    yes(c.name + ": its styles", std::ranges::is_sorted(l.styles, {}, &std::pair<u32, u8>::first) && (l.styles.empty() || l.styles.back().first < l.text.size()));
                    yes(c.name + ": as wide as a screen", l.text.size() < 260);
                }
            }
    }
    yes("as many as there are", names.size() > 60);
}

static void test_rows() {
    const std::vector<PinoutCard> cards = {card("Grove"), card("ST Nucleo")};
    const auto rows = pinout_rows(cards);
    check("the cards first", rows.at(0).text, "Grove (4 pins)  \xC2\xB7 seeed i2c uart");
    yes("the second", rows.at(1).card == 1 && rows.at(1).pin == std::string::npos);
    check("then each pin", rows.at(2).text, "Grove (4 pins)  \xC2\xB7 pin 1  SIG1  \xC2\xB7 yellow: SCL, D0 or RX");
    yes("a part's name in it", std::ranges::any_of(rows, [](const PinoutRow& r) { return r.text.ends_with("\xC2\xB7 CN7 13  PA13  \xC2\xB7 SWDIO"); }));
    yes("none for a pin of nothing", std::ranges::none_of(rows, [](const PinoutRow& r) { return r.text.ends_with("  NC"); }));
}

static void test_own() {
    std::vector<std::string> errors;
    const auto own = pinouts_read(R"({"cards":[{"name":"My sensor","layout":"pairs","pins":[[1,"VCC","3.3 V"],["2","GND"]]},
        {"name":"Two","parts":[{"name":"J1","pins":[["1","A"]]},{"name":"J2","layout":"dip","left":1,"pins":[["1","B"],["2","C"],["3","D"]]}]}]})", &errors);
    check("no errors", errors.empty() ? "" : errors.front(), "");
    yes("both", own.size() == 2 && own[0].parts.size() == 1 && own[1].parts.size() == 2);
    has("a number said as one", page(own.at(0)), "VCC \xE2\x94\x82 1     2 \xE2\x94\x82 GND");
    has("a part's heading", page(own.at(1)), "\nJ2\n");
    const auto refused = [](const char* text) {
        std::vector<std::string> e;
        const size_t n = pinouts_read(text, &e).size();
        return e.empty() || n ? std::string("read") : e.front();
    };
    has("not JSON", refused("["), "not JSON");
    has("no name", refused(R"({"cards":[{"pins":[["1","A"]]}]})"), "a card: it has no name");
    has("no pins", refused(R"({"cards":[{"name":"X"}]})"), "X: it has no pins");
    has("a pin that is none", refused(R"({"cards":[{"name":"X","pins":[["1"]]}]})"), "X: a pin is");
    has("a layout that is none", refused(R"({"cards":[{"name":"X","layout":"round","pins":[["1","A"]]}]})"), "none of list");
}

// The board a constraint file is for, and what its pins are wired to.
static void test_boards() {
    const auto board = [](std::string_view stem, std::string_view text = {}) {
        const FpgaBoard* b = fpga_board_in(stem, text);
        return std::string(b ? b->name : "none");
    };
    check("by its name", board("Basys-3-Master"), "Basys 3");
    check("Digilent's own", board("Arty-A7-35-Master"), "Arty A7-35T");
    check("the short ones", board("arty") + ", " + board("nexys") + ", " + board("my_nexys_a7_100t"), "Arty A7-35T, Nexys A7-100T, Nexys A7-100T");
    check("the Nexys A7's name before", board("Nexys4DDR_Master"), "Nexys A7-100T");
    check("another board of the family", board("Arty-S7-50-Master") + ", " + board("Nexys-Video-Master"), "Arty S7-50, Nexys Video");
    check("one the table has not", board("Nexys-4-Master") + ", " + board("ZYBO_Master") + ", " + board("basys2"), "none, none, none");
    check("not a word it is in", board("party"), "none");
    check("by the comments at its top", board("top", "## This file is a general .xdc for the Nexys A7-100T\n## To use it in a project:\nset_property PACKAGE_PIN E3 [get_ports clk]\n"), "Nexys A7-100T");
    check("not by what it sets", board("top", "set_property PACKAGE_PIN E3 [get_ports arty]\n"), "none");
    const auto pin = [&](std::string_view stem, const char* p) {
        const std::map<std::string, std::string>& names = fpga_pin_names(*fpga_board_in(stem, {}));
        return names.contains(p) ? names.at(p) : std::string("none");
    };
    check("U16 is another board's LED", pin("basys3", "U16") + ", " + pin("nexys", "U16"), "led[0] \xC2\xB7 user LED, led[7] \xC2\xB7 user LED");
    check("a pin only one has", pin("basys3", "H5") + ", " + pin("arty", "H5"), "none, led[0] \xC2\xB7 user LED");
    check("a 1.8 V one", pin("nexys", "T8"), "sw[8] \xC2\xB7 slide switch");
    check("the clock, a button, a segment, a Pmod's", pin("basys3", "W5") + ", " + pin("basys3", "T18") + ", " + pin("basys3", "U7") + ", " + pin("basys3", "H1"),
          "CLK100MHZ \xC2\xB7 100 MHz oscillator, btnU \xC2\xB7 up push button, seg[6] \xC2\xB7 7-segment CG, JA7 \xC2\xB7 Pmod JA");
}

int main() {
    test_boards();
    test_pins();
    test_kinds();
    test_drawn();
    test_rows();
    test_own();
    if (!failed) std::printf("ok\n");
    return failed != 0;
}

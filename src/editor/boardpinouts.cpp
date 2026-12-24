// An FPGA board's pinout card (boardpinouts.hpp).
#include "boardpinouts.hpp"

#include "project.hpp"

namespace blit {

PinoutCard pinout_of(const FpgaBoard& b) {
    PinoutCard c;
    c.name = std::string(b.name) + " (the FPGA's pins)";
    c.words = std::string(b.file) + " " + b.part + " fpga xdc digilent";
    c.note = "The FPGA is " + std::string(b.part) + "; the name first is its package's pin, as PACKAGE_PIN takes it.";
    c.chips = {b.part};
    PinoutPart clock{"Clock", PinoutPart::kList, 0, {{b.clk, "clk", std::to_string(b.mhz) + " MHz"}}};
    c.parts.push_back(std::move(clock));
    const auto many = [&](const char* title, const std::vector<const char*>& pins, const auto& name, const char* what = "") {
        if (pins.empty()) return;
        PinoutPart p{title, PinoutPart::kList, 0, {}};
        for (size_t i = 0; i < pins.size(); ++i) p.pins.push_back({pins[i], name(i), what});
        c.parts.push_back(std::move(p));
    };
    const auto numbered = [](const char* n) { return [n](size_t i) { return n + std::to_string(i); }; };
    many("Switches", b.sw, numbered("sw"));
    many("LEDs", b.led, numbered("led"));
    many("Buttons", b.btn, numbered("btn"));
    many("Seven segments", b.seg, [](size_t i) { return "seg C" + std::string(1, static_cast<char>('A' + i)); }, "lit when low");
    if (b.dp) c.parts.back().pins.push_back({b.dp, "seg DP", "lit when low"});
    many("Digits", b.an, numbered("an"), "on when low; an0 is the rightmost");
    if (b.uart_rx) c.parts.push_back({"USB serial", PinoutPart::kList, 0, {{b.uart_rx, "uart_rx", "into the FPGA"}, {b.uart_tx ? b.uart_tx : "", "uart_tx", "out of the FPGA"}}});
    many("VGA red", b.vga_r, numbered("vga_r")), many("VGA green", b.vga_g, numbered("vga_g")), many("VGA blue", b.vga_b, numbered("vga_b"));
    if (b.vga_hs) c.parts.push_back({"VGA sync", PinoutPart::kList, 0, {{b.vga_hs, "vga_hs", ""}, {b.vga_vs ? b.vga_vs : "", "vga_vs", ""}}});
    if (b.pmod.size() == 8) {  // (its pins 1 to 4 and 7 to 10, over GND and 3.3 V)
        PinoutPart p{"Pmod " + std::string(b.pmod_name), PinoutPart::kColumns, 0, {}};
        for (size_t row = 0; row < 2; ++row) {
            for (size_t i = 0; i < 4; ++i) p.pins.push_back({b.pmod[row * 4 + i], b.pmod_name + std::to_string(row * 6 + i + 1), ""});
            p.pins.push_back({"", "GND", b.pmod_name + std::to_string(row * 6 + 5)});
            p.pins.push_back({"", "3V3", b.pmod_name + std::to_string(row * 6 + 6)});
        }
        c.parts.push_back(std::move(p));
    }
    return c;
}

std::vector<PinoutCard> fpga_pinouts() {
    std::vector<PinoutCard> out;
    for (const FpgaBoard& b : fpga_boards()) out.push_back(pinout_of(b));
    return out;
}

}  // namespace blit

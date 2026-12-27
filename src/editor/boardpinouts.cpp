// An FPGA board's pinout card (boardpinouts.hpp).
#include "boardpinouts.hpp"

#include "fpgaboards.hpp"

namespace blit {

PinoutCard pinout_of(const FpgaBoard& b) {
    PinoutCard c;
    c.name = b.name + " (the FPGA's pins)";
    c.words = b.file + " " + b.part + " fpga " + (b.family == FpgaFamily::kXilinx7 ? "xdc amd xilinx" : b.family == FpgaFamily::kIce40 ? "pcf lattice ice40" : b.family == FpgaFamily::kEcp5 ? "lpf lattice ecp5" : b.family == FpgaFamily::kGowin ? "cst gowin" : "qsf intel altera") +
              (b.digilent() || !b.sold.empty() ? " digilent" : "");
    c.note = "The FPGA is " + b.part + "; the name first is its package's pin, as " + (b.family == FpgaFamily::kXilinx7 ? "PACKAGE_PIN" : b.family == FpgaFamily::kIce40 ? "set_io" : b.family == FpgaFamily::kEcp5 ? "LOCATE COMP" : b.family == FpgaFamily::kGowin ? "IO_LOC" : "set_location_assignment (PIN_)") + " takes it.";
    c.chips = {b.part};
    if (!b.clk.ball.empty()) c.parts.push_back({"Clock", PinoutPart::kList, 0, {{b.clk.ball, "clk", std::to_string(b.mhz) + " MHz"}}});
    const auto many = [&](const std::string& title, const FpgaBus& pins, const auto& name, const std::string& what = "") {
        if (pins.empty()) return;
        PinoutPart p{title, PinoutPart::kList, 0, {}};
        for (size_t i = 0; i < pins.size(); ++i) p.pins.push_back({pins[i].ball, name(i), what});
        c.parts.push_back(std::move(p));
    };
    const auto numbered = [](const char* n) { return [n](size_t i) { return n + std::to_string(i); }; };
    many("Switches", b.sw, numbered("sw"), b.sw.low ? "0 when on" : "");
    many("LEDs", b.led, numbered("led"), b.led.low ? "lit when low" : "");
    many("Buttons", b.btn, numbered("btn"), b.btn.low ? "0 when pressed" : "");
    many("Seven segments", b.seg, [](size_t i) { return "seg C" + std::string(1, static_cast<char>('A' + i)); }, "lit when low");
    if (!b.dp.ball.empty()) c.parts.back().pins.push_back({b.dp.ball, "seg DP", "lit when low"});
    many("Digits", b.an, numbered("an"), "on when low; an0 is the rightmost");
    for (size_t d = 0; d < b.hex.size(); ++d)
        many("Digit " + std::to_string(d), b.hex[d], [](size_t i) { return i < 7 ? "seg " + std::string(1, static_cast<char>('A' + i)) : std::string("seg DP"); }, "lit when low");
    if (!b.uart_rx.ball.empty()) c.parts.push_back({"USB serial", PinoutPart::kList, 0, {{b.uart_rx.ball, "uart_rx", "into the FPGA"}, {b.uart_tx.ball, "uart_tx", "out of the FPGA"}}});
    many("VGA red", b.vga_r, numbered("vga_r")), many("VGA green", b.vga_g, numbered("vga_g")), many("VGA blue", b.vga_b, numbered("vga_b"));
    if (!b.vga_hs.ball.empty()) c.parts.push_back({"VGA sync", PinoutPart::kList, 0, {{b.vga_hs.ball, "vga_hs", ""}, {b.vga_vs.ball, "vga_vs", ""}}});
    if (b.pmod.size() == 8) {  // (its pins 1 to 4 and 7 to 10, over GND and 3.3 V)
        PinoutPart p{"Pmod " + std::string(b.pmod_name), PinoutPart::kColumns, 0, {}};
        for (size_t row = 0; row < 2; ++row) {
            for (size_t i = 0; i < 4; ++i) p.pins.push_back({b.pmod[row * 4 + i].ball, b.pmod_name + std::to_string(row * 6 + i + 1), ""});
            p.pins.push_back({"", "GND", b.pmod_name + std::to_string(row * 6 + 5)});
            p.pins.push_back({"", "3V3", b.pmod_name + std::to_string(row * 6 + 6)});
        }
        c.parts.push_back(std::move(p));
    }
    return c;
}

std::vector<PinoutCard> fpga_pinouts() {
    std::vector<PinoutCard> out;
    for (const FpgaBoard& b : fpga_boards())
        if (b.mhz) out.push_back(pinout_of(b));  // (else no pins are known of it)
    return out;
}

}  // namespace blit

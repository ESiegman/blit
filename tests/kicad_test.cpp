// KiCad (kicad.hpp): tests/kicad is a KiCad 9 project (made by
// tests/kicad/make/gen.py from KiCad's own symbol libraries) with an
// STM32F103C8 on two sheets; board.net is kicad-cli's netlist of it. The
// schematic read here gives the same nets as kicad-cli; then the MCU's pins
// against board.ioc.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "kicad.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string slurp(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static std::string nets_text(const KicadDesign& d, bool names) {
    std::string s;
    for (const KicadNet& n : d.nets) {
        if (kicad_unconnected(n)) continue;
        std::string line = names || !(n.name.starts_with("Net-(")) ? n.name + ":" : "-:";
        for (const KicadNode& k : n.nodes) line += " " + k.ref + "." + k.pin;
        s += line + "\n";
    }
    return s;
}

static std::string all_nets(const KicadDesign& d) {
    std::string s;
    for (const KicadNet& n : d.nets) {
        s += n.name + ":";
        for (const KicadNode& k : n.nodes) s += " " + k.ref + "." + k.pin;
        s += "\n";
    }
    return s;
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/kicad";
    check("an S-expression", sx_parse("(a (b \"c d\" 1.5) (b x))").get("b")->str(1) + "|" + sx_parse("(a (b \"c\\\"d\" 2))").get("b")->str(1) + "|" + std::to_string(sx_parse("(a (b) (b) (c))").all("b").size()),
          "c d|c\"d|2");
    check("port pins", kicad_port_pin("PA9") + " " + kicad_port_pin("PC14-OSC32_IN") + " " + kicad_port_pin("PA13/JTMS") + " [" + kicad_port_pin("PAD") + kicad_port_pin("VDD") + kicad_port_pin("PA9X") + "]", "PA9 PC14 PA13 []");

    const KicadDesign net = kicad_netlist(slurp(dir + "/board.net"));
    check("kicad-cli's parts", std::to_string(net.parts.size()) + " " + (net.parts.empty() ? "" : net.parts.front().ref + " " + net.parts.back().ref + " " + net.parts.back().lib), "7 D1 U1 MCU_ST_STM32F1:STM32F103C8Tx");
    const KicadDesign sch = kicad_schematic(slurp(dir + "/board.kicad_sch"), [&](const std::string& f) { return slurp(dir + "/" + f); });
    check("no notes", sch.notes.empty() ? "" : sch.notes[0], "");
    check("the same parts", std::to_string(sch.parts.size()) + " " + (sch.parts.size() == 7 ? sch.parts[2].ref + "/" + sch.parts[2].sheet + " " + sch.parts[3].ref + "/" + sch.parts[3].sheet : ""), "7 J2// J3//sensor/");
    // Every net as kicad-cli has it: its pins, and its name (the unnamed ones' too).
    check("the same nets as kicad-cli", nets_text(sch, true), nets_text(net, true));
    check("as many unconnected pins", std::to_string(sch.nets.size()), std::to_string(net.nets.size()));
    check("the nets (a few)", nets_text(net, true).find("GND: D1.1 J1.3 J2.3 U1.8 U1.23 U1.35 U1.47\n") != std::string::npos && nets_text(net, true).find("/sensor/SDA: J3.2 U1.43\n") != std::string::npos ? "yes" : nets_text(net, true), "yes");

    // Parts of more than one unit, pins with a / in their names (tests/kicad/led, by kicad-cli too).
    check("the same nets with units", all_nets(kicad_schematic(slurp(dir + "/led/led.kicad_sch"), [](const std::string&) { return std::string(); })), all_nets(kicad_netlist(slurp(dir + "/led/led.net"))));

    // PWR_FLAG (a power symbol whose pin is an output) on two nets: it names neither and joins them not.
    auto power = [](const std::string& name, const std::string& type) {
        return "(symbol \"power:" + name + "\" (power) (symbol \"" + name + "_1_1\" (pin " + type + " line (at 0 0 90) (length 0) (name \"\") (number \"1\"))))";
    };
    auto placed = [](const std::string& lib, const std::string& ref, const std::string& value, int x, int y) {
        return "(symbol (lib_id \"" + lib + "\") (at " + std::to_string(x) + " " + std::to_string(y) + " 0) (unit 1) (property \"Reference\" \"" + ref + "\") (property \"Value\" \"" + value + "\"))";
    };
    const std::string flags = "(kicad_sch (lib_symbols " + power("GND", "power_in") + power("+3V3", "power_in") + power("PWR_FLAG", "power_out") +
                              "(symbol \"T:P\" (symbol \"P_1_1\" (pin passive line (at 0 0 0) (length 0) (name \"~\") (number \"1\")))))" + placed("T:P", "J1", "P", 10, 10) + placed("power:GND", "#PWR01", "GND", 10, 10) +
                              placed("power:PWR_FLAG", "#FLG01", "PWR_FLAG", 10, 10) + placed("T:P", "J2", "P", 30, 10) + placed("power:+3V3", "#PWR02", "+3V3", 30, 10) + placed("power:PWR_FLAG", "#FLG02", "PWR_FLAG", 30, 10) + ")";
    check("PWR_FLAG on two power nets", all_nets(kicad_schematic(flags, [](const std::string&) { return std::string(); })), "+3V3: J2.1\nGND: J1.1\n");

    // A pin's name as KiCad 10 writes it, its number after it, and as KiCad 9 does.
    auto pin_names = [](const std::string& tool) {
        const KicadDesign d = kicad_netlist("(export (version \"E\") (design (tool \"" + tool + "\")) (nets (net (code \"1\") (name \"A\") "
                                            "(node (ref \"U1\") (pin \"11\") (pinfunction \"PA4_11\")) (node (ref \"J1\") (pin \"2\") (pinfunction \"Pin_2_2\")) (node (ref \"R1\") (pin \"1\")))))");
        std::string s;
        for (const KicadNet& n : d.nets)
            for (const KicadNode& k : n.nodes) s += k.ref + "=" + k.name + " ";
        return s;
    };
    check("pin names by KiCad 10", pin_names("Eeschema 10.0.6"), std::string("J1=Pin_2 R1= U1=PA4 "));
    check("pin names by KiCad 9", pin_names("Eeschema 9.0.8"), std::string("J1=Pin_2_2 R1= U1=PA4_11 "));

    std::string why;
    Ioc ioc;
    ioc.read(slurp(dir + "/board.ioc"), &why);
    const KicadIocCheck c = kicad_check_ioc(sch, ioc.pins(), ioc.part());
    check("the MCU", c.mcu + " " + c.value, "U1 STM32F103C8Tx");
    std::string got;
    for (const KicadPinCheck& p : c.pins) got += p.pin + ":" + std::to_string(p.severity) + (p.note.empty() ? "" : " " + p.note) + "\n";
    check("each pin's check", got,
          "PA1:2 the .ioc makes it ADCx_IN1, the schematic connects it to nothing\n"
          "PA5:0\n"
          "PA9:3 net /UART_RX on USART1_TX: named from the other end, or crossed?\n"
          "PA10:3 net /UART_TX on USART1_RX: named from the other end, or crossed?\n"
          "PA13:0\n"
          "PA14:0\n"
          "PB0:2 the .ioc makes it GPIO_Input, the schematic connects it to nothing\n"
          "PB6:2 wired to J3 pin 1 (net SCL), free in the .ioc\n"
          "PB7:0\n"
          "PC13:0\n"
          "PD0:2 the .ioc makes it RCC_OSC_IN, the schematic connects it to nothing\n");
    const std::string md = kicad_check_markdown(c, "board.kicad_sch", "board.ioc");
    check("the page", md.find("| PA9 | 30 | USART1\\_TX | /UART\\_RX | J1 pin 1 | net /UART\\_RX on USART1\\_TX") != std::string::npos && md.find("4 disagree, 2 to look at") != std::string::npos ? "yes" : md, "yes");
    std::vector<IocPin> crossed = ioc.pins();
    for (IocPin& p : crossed)
        if (p.name == "PB7") p.signal = "I2C1_SCL";
    KicadDesign d2 = sch;
    for (KicadNet& n : d2.nets)
        if (n.name == "/sensor/SDA") n.name = "/sensor/SDA_TEMP";
    std::string sda;
    for (const KicadPinCheck& p : kicad_check_ioc(d2, crossed, ioc.part()).pins)
        if (p.pin == "PB7") sda = p.note;
    check("SDA and SCL crossed", sda, "net /sensor/SDA_TEMP on I2C1_SCL: SCL and SDA crossed?");
    // Nested past any depth a schematic has: read, what is that deep left out, what comes after it kept.
    {
        const size_t deep = 1'000'000;
        const Sx x = sx_parse("(a " + std::string(deep, '(') + "b" + std::string(deep, ')') + " (c 1))");
        size_t levels = 0;
        for (const Sx* at = x.list.size() > 1 ? &x.list[1] : nullptr; at && !at->list.empty(); at = &at->list[0]) ++levels;
        check("no deeper than a cap", levels < 1000 ? "yes" : std::to_string(levels), "yes");
        check("a deeply nested file", x.head() + (x.get("c") ? x.get("c")->str(1) : "none"), "a1");
        check("one that is never closed", sx_parse(std::string(deep, '(')).is_list ? "read" : "", "read");
    }
    const std::string page = kicad_design_markdown(sch, "board.kicad_sch");
    check("the parts and nets page", page.find("7 parts, 12 nets") != std::string::npos && page.find("| SCL | J3.1 (Pin_1), U1.42 (PB6) |") != std::string::npos ? "yes" : page.substr(0, 300), "yes");
    check("no MCU", kicad_check_ioc(KicadDesign{}, {}, "").why.empty() ? "no" : "yes", "yes");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("kicad: all passed\n");
    return failed ? 1 : 0;
}

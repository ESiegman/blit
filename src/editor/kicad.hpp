#pragma once
// KiCad schematics (.kicad_sch, KiCad 6 and later: S-expressions): their
// parts and nets, read from kicad-cli's netlist (`kicad-cli sch export
// netlist`, its kicadsexpr format) where KiCad is installed, else from the
// schematic's own files: symbols placed from its embedded library (turned,
// then mirrored), wires joined at their ends and at junctions, labels
// joining what they touch (local in their sheet, global everywhere,
// hierarchical to their sheet's pin), power symbols naming theirs, sheets
// followed. And the MCU's pins checked against a CubeMX project's (.ioc):
// a pin the .ioc assigns that the schematic leaves unconnected, a pin wired
// in the schematic that the .ioc leaves free, SDA and SCL (or MOSI and
// MISO) crossed, TX and RX named the other way.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "ioc.hpp"

namespace blit {

struct BoardSketch;  // (boardsketch.hpp)

// An S-expression: an atom, or a list (its head, an atom, first).
struct Sx {
    std::string atom;
    std::vector<Sx> list;
    bool is_list = false;
    u32 line = 0;  // (1-based, where it starts)
    const std::string& head() const;
    const Sx* get(std::string_view key) const;  // the first child list headed key
    std::vector<const Sx*> all(std::string_view key) const;
    std::string str(size_t i) const;  // the i-th element's atom ("" if none or a list)
    double num(size_t i) const;
};
Sx sx_parse(std::string_view text);

struct KicadNode {
    std::string ref, pin, name, type;  // "U1", "30", "PA9", "bidirectional"
};
struct KicadNet {
    std::string name;  // "/UART_RX", "GND", "Net-(D1-A)", "unconnected-(U1-PA0-Pad10)"
    std::vector<KicadNode> nodes;
};
struct KicadPart {
    std::string ref, value, lib, footprint, sheet;  // sheet: "/", "/sensor/"
};
struct KicadDesign {
    std::vector<KicadPart> parts;  // by reference (power symbols left out)
    std::vector<KicadNet> nets;    // by name
    std::vector<std::string> notes;  // what was not followed (a bus, a sheet not found)
};

KicadDesign kicad_netlist(std::string_view text);
// The root sheet's text, and a reader of a sheet's file by its name as the
// root's folder has it ("" when there is none). `sheets`: each sheet drawn
// too, the root's first, its wires and pins knowing their nets.
KicadDesign kicad_schematic(std::string_view root, const std::function<std::string(const std::string&)>& read_sheet, std::vector<BoardSketch>* sheets = nullptr);
// The net a part's pin is on, or the net of that name (null: none).
const KicadNet* kicad_net_at(const KicadDesign& d, std::string_view ref, std::string_view pin);
const KicadNet* kicad_net_named(const KicadDesign& d, std::string_view name);
// A net with one pin and no name: KiCad's "unconnected-(...)".
bool kicad_unconnected(const KicadNet& n);

struct KicadPinCheck {
    std::string pin, number;    // "PA9", "30"
    std::string signal, label;  // the .ioc's
    std::string net;            // "" none
    std::vector<std::string> to;  // the net's other pins: "J1 pin 1"
    int severity = 0;             // 0 fine, 2 a warning, 3 a note
    std::string note;
};
struct KicadIocCheck {
    std::string mcu, value;  // "U1", "STM32F103C8Tx"; mcu empty: none found (why says)
    std::string why;
    std::vector<KicadPinCheck> pins;  // the MCU's port pins, by port and number
};
KicadIocCheck kicad_check_ioc(const KicadDesign& d, const std::vector<IocPin>& pins, const std::string& part);
std::string kicad_check_markdown(const KicadIocCheck& c, const std::string& schematic, const std::string& ioc);
std::string kicad_design_markdown(const KicadDesign& d, const std::string& schematic);
// "PA9" from "PA9", "PC14-OSC32_IN", "PA13/JTMS-SWDIO"; "" for a pin not a port's.
std::string kicad_port_pin(std::string_view name);

}  // namespace blit

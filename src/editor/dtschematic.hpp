#pragma once
// A devicetree's pins held against the board's schematic: the chip there
// found by its pins (signalchain.hpp), and for each pin the net it is on,
// what is at the other end, and what does not agree: a pin that is
// connected to nothing, or to a supply, one whose net is named for another
// signal, a pin the symbol has not. Knows no window.
#include <map>
#include <string>
#include <vector>

#include "dtpins.hpp"
#include "kicad.hpp"

namespace blit {

struct DtWire {
    std::string number;           // the chip's pin ("30")
    std::string net;              // "" none, or one with no name of its own
    std::vector<std::string> to;  // the net's other pins: "J1 pin 3"
    int severity = 0;             // 0 fine, 2 a warning, 3 a note
    std::string note;
};
struct DtBoard {
    std::string schematic;     // its file
    std::string ref, value;    // the chip on it ("U1")
    std::string why;           // (no ref: why none was found)
    std::vector<DtWire> uses;  // one for each of DtPins::uses
    struct Free {
        std::string pin;
        DtWire wire;
    };
    std::vector<Free> free;    // the chip's pins that go somewhere, and which the devicetree gives to nothing
};
DtBoard dt_board(const DtTree& t, const DtPins& pins, const KicadDesign& d);
// What is wrong with a net's name for a signal: "SDA and SCL crossed?" ("" nothing). *severity: how much.
std::string dt_net_against(const std::string& signal, const std::string& net, int* severity);

}  // namespace blit

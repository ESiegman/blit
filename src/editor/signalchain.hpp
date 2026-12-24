#pragma once
// A signal followed from where it is in the sources to where it ends on the
// board: an HDL design's top-level port or a firmware's pin, the chip's pin
// it is on, the net there, what the net goes through (a resistor, an LED, a
// jumper), and the connector or the chip at its end, with whatever other
// signal lands on the same net. What the sources and the constraints say
// comes in as signals of a chip (any design tool's, any compiler's); the
// board is a schematic's parts and nets, and its layout where there is one,
// which is checked against the schematic on the way. Knows no window.
#include <string>
#include <vector>

#include "boardsketch.hpp"
#include "diagrampage.hpp"
#include "kicad.hpp"
#include "kicadpcb.hpp"

namespace blit {

// A signal of a chip: a port, or a pin the firmware names.
struct ChainSignal {
    std::string name;                // "led[0]", "LED"
    std::string detail;              // "output, LVCMOS33"
    std::vector<std::string> words;  // names in the sources that mean it (its own is one)
    std::vector<std::string> pins;   // the chip's pin, as it may be spelled ("A11"; "GPIO5", "IO5"); empty: none set
    std::string file, set_file;      // where it is declared; where its pin is set
    u32 line = 0, set_line = 0;
};
// The signals of one chip on the board.
struct ChainSource {
    std::string name;        // "blinky", "the firmware"
    bool by_number = false;  // its pins are the package's (a ball, "A11"), else the symbol's names ("PA4")
    std::string part;        // the chip the project is for, if it says ("xc7a35tcpg236-1", "STM32G030F6Px")
    std::vector<ChainSignal> signals;
};

struct ChainChip {
    std::string ref;  // "U1" (empty: none on the board, `why`)
    size_t found = 0, asked = 0;  // of the signals with a pin, those that have it on this chip
    std::string why;
};
// The chip on the board these signals are of: the one that has their pins,
// as pins that can be signals, the one the project names first among equals,
// one another source has (`taken`) after those it has not.
ChainChip chain_chip(const KicadDesign& d, const ChainSource& s, const std::vector<std::string>& taken = {});
// The chip's pin a signal is on (null: it has none, or the chip has not that one).
const KicadNode* chain_pin(const KicadDesign& d, const ChainChip& chip, const ChainSource& s, const ChainSignal& g, const KicadNet** net);

struct ChainStep {
    enum Kind : u8 { kSignal, kPin, kNet, kPart, kConnector } kind = kNet;
    std::string name, what;  // "U1 pin A11", "IOT_1"
    std::string file;        // (a signal's)
    u32 line = 0;
    BoardPick pick;          // what it is on the board
    bool power = false;      // a net that is a supply: not followed on
};
struct ChainLink {
    size_t from = 0, to = 0;  // steps
    std::string label;        // "pin 2"
};
struct SignalChain {
    std::string name;  // what was followed
    std::vector<ChainStep> steps;
    std::vector<ChainLink> links;
    std::vector<std::string> nets;   // those it goes over, the first first
    std::vector<std::string> notes;  // what does not agree, what is missing
    std::string why;                 // (empty steps: why)
};

struct ChainBoard {
    const KicadDesign* design = nullptr;
    const KicadBoard* layout = nullptr;  // (null: none)
    std::vector<ChainSource> sources;
    std::vector<ChainChip> chips;  // each source's (chain_board finds them)
};
ChainBoard chain_board(const KicadDesign& d, const KicadBoard* layout, std::vector<ChainSource> sources);

// Signals of a source followed; a net followed, whoever is on it.
SignalChain chain_signals(const ChainBoard& b, size_t source, const std::vector<size_t>& signals);
SignalChain chain_net(const ChainBoard& b, const std::string& net);
// The signals on a net ("led (blinky)"), for a line said of it.
std::vector<std::pair<size_t, size_t>> chain_on_net(const ChainBoard& b, const KicadNet& net);

bool chain_connector(const KicadDesign& d, const std::string& ref);
bool chain_power(const KicadNet& n);

// A chain as a diagram tab's page, its steps and what does not agree as its table; `root`: left off its files.
DiagramPage chain_page(const SignalChain& c, const std::string& board, const std::string& root);

}  // namespace blit

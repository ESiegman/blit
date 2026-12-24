#pragma once
// Pinout cards: what is on each pin of a connector or a board, drawn as its
// pins lie, and searched by the connector's name, a pin's or a signal's
// (apppinouts.cpp).
//
// A card is JSON: blit's own in pinouts/*.json, a project's in
// .blit/pinouts.json (docs/embedded.md, "Pinout cards"), and one is made for
// each FPGA board blit knows the pins of (boardpinouts.hpp). Reads and runs
// nothing.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "bustiming.hpp"

namespace blit {

struct PinoutPin {
    std::string number, name, what;  // "3", "GPIO2", "I2C1 SDA" (number: "" where the header has none)
};
struct PinoutPart {
    std::string name;  // "CN7" ("": the card's only one)
    // How its pins lie: one under the other; two rows as a pin header's (odd
    // on the left, even on the right); two sides counted down one and up the
    // other, as a chip's; two rows counted the same way.
    enum Layout : u8 { kList, kPairs, kDip, kColumns } layout = kList;
    size_t left = 0;  // kDip, kColumns: how many are on the left (0: half)
    std::vector<PinoutPin> pins;
};
struct PinoutCard {
    std::string name, words, seen, note;  // (words: others it is looked up by; seen: from where the drawing looks)
    std::vector<std::string> chips;       // how the chip of a run configuration, or an FPGA's part, starts
    std::vector<PinoutPart> parts;
};

// JSON's "cards"; what is wrong with it in errors, a line each.
std::vector<PinoutCard> pinouts_read(std::string_view json, std::vector<std::string>* errors);
const std::vector<PinoutCard>& pinouts();  // those built in

// The rows to look through: every card, then every pin of every card, each
// with the card and the pin it is (npos: the card itself).
struct PinoutRow {
    std::string text;
    size_t card = 0, part = 0, pin = std::string::npos;
};
std::vector<PinoutRow> pinout_rows(const std::vector<PinoutCard>& cards);

// The card's lines, coloured by what a pin is (style: 0 a signal, 1 ground,
// 2 a supply, 3 a heading, 4 muted); *line the one `part`'s `pin` is on,
// *col the byte of it its number is at.
struct PinoutLine {
    std::string text;
    std::vector<std::pair<u32, u8>> styles;  // from that byte of it, that style
};
std::vector<PinoutLine> pinout_page(const PinoutCard& c, size_t part, size_t pin, size_t* line, size_t* col = nullptr);

enum class PinKind : u8 { kSignal, kGround, kSupply };
PinKind pin_kind(std::string_view name);

}  // namespace blit

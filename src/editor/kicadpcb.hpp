#pragma once
// KiCad board layouts (.kicad_pcb, KiCad 6 and later): their nets, parts and
// copper read into what the rest needs (which pads a net joins, how far its
// tracks run and on which layers, each item's id as KiCad itself knows it)
// and into a drawing (boardsketch.hpp). A net is written by number up to
// KiCad 9 and by name from 10 on: both are read.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "boardsketch.hpp"
#include "kicad.hpp"

namespace blit {

struct KicadCopper {
    std::string name;            // the net's
    std::vector<KicadNode> pads;
    double mm = 0;               // its tracks' length
    u32 tracks = 0, vias = 0;
    bool zone = false;           // a filled area is of it
    std::vector<std::string> layers;  // its tracks', in the order met
    std::vector<std::string> ids;     // its tracks', vias' and pads' ids
};
struct KicadPlaced {
    std::string ref, value, footprint, id;
    double x = 0, y = 0, angle = 0;
    bool back = false;
};
struct KicadBoard {
    std::vector<KicadCopper> nets;   // by name (those with no copper too)
    std::vector<KicadPlaced> parts;  // by reference
    std::map<std::string, BoardPick> items;  // what each item is of, by its id
    BoardSketch sketch;
    bool ok = false;  // (the text was a board's)
    const KicadCopper* net(std::string_view name) const;
    const KicadPlaced* part(std::string_view ref) const;
    // The net on a part's pad ("" none), and whether the pad is there.
    std::string net_at(std::string_view ref, std::string_view pad, bool* there) const;
};
KicadBoard kicad_board(std::string_view text);
// The parts and nets as a schematic's reader gives them, for a board whose schematic is not there.
KicadDesign kicad_board_design(const KicadBoard& b);
// "3 pads, 21.4 mm on F.Cu and B.Cu, 2 vias"; "3 pads, not routed yet".
std::string kicad_copper_words(const KicadCopper& n);

}  // namespace blit

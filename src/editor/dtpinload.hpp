#pragma once
// A devicetree read from its files with the pins its devices take
// (dtfind.hpp, dtpins.hpp), by blit's descriptions of pin controllers and
// the project's own (.blit/pins.json): what the devicetree's tabs and the
// pin list (pinproject.hpp) both show. Reads files and runs the
// preprocessor: for a worker.
#include <stop_token>
#include <string>
#include <vector>

#include "dtfind.hpp"
#include "dtpins.hpp"

namespace blit {

struct DtPinsLoaded {
    DtLoaded tree;
    std::vector<DtPinRule> own;  // .blit/pins.json's
    std::string rules_why;       // what is wrong in it ("": nothing)
    DtPins pins;
    DtPins before;  // those of the board, with nothing laid over it (DtLoaded::board)

    std::vector<const DtPinRule*> rules() const;  // the project's own, then blit's
};
// `root`: the folder whose .blit/pins.json is read ("" none).
DtPinsLoaded dt_load_pins(const DtSource& s, const std::string& root, std::stop_token stop);

}  // namespace blit

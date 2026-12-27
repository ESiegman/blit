#pragma once
// Which SVD (svd.hpp) describes a board's chip, whether the board is being
// debugged or not: the one its run configuration names (board.svd), else
// that of the chip's CMSIS pack, fetched before into the cache ("Find the
// pack for this chip…"), or for an ESP32 the one Arduino's core installs
// (esptools.hpp). The debugger's Peripherals tab, the bit fields,
// the Inspector and the simulator's comparison all ask here.
#include <stop_token>
#include <string>
#include <vector>

#include "build.hpp"
#include "common.hpp"

namespace blit {

struct Svd;

// What a board says of its chip's registers: the SVD it names (its whole
// path), its chip, and the registers its own list says not to read unasked.
struct BoardSvd {
    std::string file, chip;
    std::vector<std::string> no_read;
    [[nodiscard]] bool none() const { return file.empty() && chip.empty(); }
    bool operator==(const BoardSvd&) const = default;
};
BoardSvd board_svd_of(const std::string& root, const Board& board);

// The SVD in the packs fetched before that describes this chip, else the one
// installed with Arduino's ESP32 core ("": none).
std::string pack_svd(const std::string& chip);
// The file to read for a board: the one it names, else its chip's pack's ("": neither).
std::string board_svd_file(const BoardSvd& of);

// That file read, the registers not to be read unasked marked. False, and
// why with the file's name, where it cannot be. Any thread.
bool board_svd_read(const std::string& file, const std::vector<std::string>& no_read, Svd* out, std::string* why, const std::stop_token& stop = {});

}  // namespace blit

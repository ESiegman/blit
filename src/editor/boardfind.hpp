#pragma once
// The board a project is for, as the files of its own tools say it, for a
// folder whose .blit/run.json says none (or not its chip): the device in a
// CMSIS solution or a Keil project, an STM32CubeMX .ioc, probe-rs's chip in
// Cargo's configuration, a Pico SDK build's board, an openocd.cfg. (An
// ESP-IDF, PlatformIO, Arduino or Zephyr project's board is its build
// system's to say: buildsdk.cpp, buildzephyr.cpp.)
//
// Each kind of project is a row of board_finders(): which files of the
// folder it reads, and what a file's text says of the board. The readers
// are pure; board_find reads the files.
#include <string>
#include <string_view>
#include <vector>

#include "build.hpp"
#include "fsio.hpp"

namespace blit {

struct BoardFinder {
    std::string_view name;    // "STM32CubeMX", as the user calls it
    std::string_view files[4];  // names from the folder ("Embed.toml", ".cargo/config.toml"), or "*.ioc" for those of its top that end so
    // What the text says of the board, laid over `b` (false: nothing).
    bool (*read)(std::string_view text, Board* b);
};
const std::vector<BoardFinder>& board_finders();

struct FoundBoard {
    std::string from;  // the finder's name and its file: "STM32CubeMX, motor.ioc"
    Board board;       // (set; chip, and what else was said)
};
// The board root's files say, the first finder's that names a chip (or
// OpenOCD's target); `set` false when none does. A worker's call.
FoundBoard board_find(const std::string& root, const std::vector<FsEntry>& files);

// A board of run.json's with what it leaves out taken from the one found:
// its chip, its SVD, OpenOCD's scripts. (What it says stays as it is.)
void board_fill(Board* b, const Board& found);

}  // namespace blit

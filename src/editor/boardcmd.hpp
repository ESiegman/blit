#pragma once
// The commands that do one thing to a board through the tool it is flashed
// with (its board object in .blit/run.json, build.hpp), as lines for sh: how
// each tool is found and told which probe and chip it is for, and the memory
// of a running chip read and written. What the device actions
// (appactions.cpp) and hardware from Lua (hwscripts.hpp) are made of. One
// place for each tool: a new one is a branch in board_memory's table.
// Nothing here runs anything.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct Board;

// The shell's start: the board's own tool folders on the PATH (an ESP32's:
// where Espressif's tools are installed too), and pick(), the first of some
// programs there is.
std::string board_prelude(const Board& b);
// The first of `programs` that is installed, run ("$S"); none: `first` is
// said to be missing, and the exit status is 127.
// `tidy`: what is run before giving up when none is there ("rm -f \"$f\"; ").
std::string board_run_of(const std::string& programs, const std::string& first, const std::string& tidy = {});
// picotool on the board, after board_prelude: `words` (" reboot"), the board
// taken into its boot ROM first if it runs its program. `start`: its
// program started again however it was taken there, or found.
std::string picotool_command(const Board& b, const std::string& words, bool start = false);
// espefuse on an ESP32, with `words` ("summary") and `options` before them, after board_prelude; then
// the board reset by esptool: espefuse leaves the chip in its boot ROM, and
// its program does not run on until something resets it.
std::string esp_efuse_command(const Board& b, const std::string& words, const std::string& options = {});
// A command as it is shown before it runs: board_run_of's search for the
// program written as the program's name ("probe-rs erase ...").
std::string board_shown(const std::string& c);

// How each tool is told the probe and the chip.
std::string cubeprog_connect(const Board& b, bool running = false);  // (running: neither reset nor halted by it)
std::string probe_rs_options(const Board& b);
std::string openocd_start(const Board& b);  // up to its -c init ("": no interface or target is known for the board)
std::string pyocd_options(const Board& b);
// J-Link Commander run with these lines ("mem32 20000000, 4\\n", for
// printf), the last of them its exit.
std::string jlink_run(const Board& b, const std::string& lines);

// A running chip's memory read or written through the board's probe,
// without resetting it.
struct BoardMemory {
    std::string command;  // for sh ("": why says what is in the way)
    std::string tool;     // the program it needs
    std::string why;
};
// `count` values of `bits` (8, 16 or 32) from `at` on.
BoardMemory board_memory_read(const Board& b, u64 at, u32 count, int bits);
BoardMemory board_memory_write(const Board& b, u64 at, const std::vector<u32>& values, int bits);
// `size` bytes of the board's flash saved in `file`: from `at` on, where the
// chip sees them (an ESP32's: from there in its flash). It may reset it.
BoardMemory board_flash_save(const Board& b, u64 at, u64 size, const std::string& file);
// The bytes of `file` written into an RP2040's or RP2350's flash at `at`, read back, and its program started.
std::string pico_flash_load(const Board& b, u64 at, const std::string& file);
// What the read printed, as its values, whichever tool it was ("0x20000000:
// 00000001 00000002", "20000000 = 01 02", a line of values alone). False
// when not all of them are there.
bool board_memory_values(std::string_view out, u64 at, u32 count, int bits, std::vector<u32>* values);
// The same bytes read as memory is, from a chip that runs on, by any tool
// that reads memory: a command that leaves what each piece printed in
// `file`.0, .1 and so on, and those texts put together again as bytes.
// (`at` and `size` in fours.) False when some are missing.
BoardMemory board_flash_read(const Board& b, u64 at, u64 size, const std::string& file);
size_t board_flash_pieces(u64 size);
bool board_flash_bytes(const std::vector<std::string>& texts, u64 at, u64 size, std::string* bytes);
// How many values one command may write (its line's length).
inline constexpr size_t kBoardWriteMost = 256;
// And how many bytes one may read.
inline constexpr u32 kBoardReadMost = 64 * 1024;

}  // namespace blit

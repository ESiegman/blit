#pragma once
// The FPGA boards blit knows, as data (fpgaboarddata.cpp, a block of lines
// for each board): its part, its clock, the pins of its peripherals, what
// loads it and how it shows on USB. The New Project form's FPGA kind, the
// Boards view, the pinout cards and the views of a constraint file all read
// this one table; a board more is a block more, with no code of its own.
// And what each maker's toolchain takes for such a board: its constraint
// file, its Makefile's rules, its bitstream.
#include <array>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace blit {

struct FpgaPin {
    std::string ball;  // the package's pin: "W5", "35"
    std::string io;    // its voltage where it is not the board's ("18"), or a standard's name ("SSTL135")
};

// A peripheral's pins, all lit or pressed at the same level.
struct FpgaBus {
    std::vector<FpgaPin> pins;
    bool low = false;  // (an LED lit, a button pressed, at 0)
    bool empty() const { return pins.empty(); }
    size_t size() const { return pins.size(); }
    const FpgaPin& operator[](size_t i) const { return pins[i]; }
};

enum class FpgaFamily { kXilinx7, kIce40, kEcp5, kGowin, kIntel };

struct FpgaBoard {
    std::string name;    // as the form shows it
    std::string file;    // the constraint file's name (constraints/FILE.xdc); boards with the same one have the same pins
    std::string part;    // as its maker writes it
    FpgaFamily family = FpgaFamily::kXilinx7;
    std::string pnr, pack;  // nextpnr's and the packer's options for the part
    std::string load;       // run.json's "flash" object: the tool that loads it, and as which board
    std::string note;       // what to know before loading it, for the README
    std::string from;       // whose file the pins are from
    int mhz = 0;            // the clock's (0: a board that is only recognised, not offered for a project)
    FpgaPin clk;            // (no pin: the FPGA's own oscillator, an iCE40 UltraPlus's SB_HFOSC)
    FpgaBus sw, led, btn;
    bool cross = false;             // the buttons are centre, up, left, right, down
    FpgaBus seg, an;                // a display of several digits on the same segments: CA to CG, then each digit's, right first
    FpgaPin dp;
    std::vector<FpgaBus> hex;       // digits with segments of their own (CA to CG, and maybe the point), right first
    FpgaPin uart_rx, uart_tx;       // into the FPGA, and out of it
    FpgaBus vga_r, vga_g, vga_b;    // (bit 0 first)
    FpgaPin vga_hs, vga_vs;
    std::string pmod_name;          // a plain Pmod port's name
    FpgaBus pmod;                   // its pins 1-4 and 7-10
    std::vector<std::string> xdc;   // more lines its constraint file needs
    bool zynq() const { return part.starts_with("xc7z"); }  // (configured by its processors: no SPI flash lines)

    // How it shows on USB. With a product string of its own: these ids, and
    // words the string has. On a JTAG cable others have too: the cable's
    // ids, and the FPGA --detect finds there (openFPGALoader's name for it).
    std::string usb, usb_words;
    std::string jtag, chip;
    std::string ofl;        // openFPGALoader's name for it (its `load`'s "board"), if it has one
    std::string sold;       // Digilent's number for it (410-183: its serial number starts with 210183)
    std::string cable;      // openFPGALoader's cable to ask it through, where it is not the ids' own
    bool digilent() const { return cable.starts_with("digilent"); }
    std::vector<std::string> match;  // what a file or a comment calls it, letters and digits alone ("basys3")
};

const std::vector<FpgaBoard>& fpga_boards();
// The table's text read: its boards, and *why (a line and what is wrong
// with it) for the first line that cannot be.
std::vector<FpgaBoard> fpga_boards_read(std::string_view text, std::string* why);
extern const char* const kFpgaBoardData;
// The user's own boards (the same lines, from the settings folder), put
// before the table's: called before the first fpga_boards().
void fpga_boards_own(std::string_view text, std::string* why);

const FpgaBoard* fpga_board_named(std::string_view name);
// The board a constraint file is for, as its name says ("Basys-3-Master"),
// else the comments at its top ("a general .xdc for the Arty A7-35"); null:
// neither names one of these.
const FpgaBoard* fpga_board_in(std::string_view stem, std::string_view text);
// The board a project is for, as it says itself: its run configuration
// (.blit/run.json's text) by the board's part and constraint file, or by
// what loads it; else the name of one of its constraint files with that part;
// else what their names and first comments say. `files`: each one's name
// without its ending, and its text. Null: nothing says it.
const FpgaBoard* fpga_board_of(const std::string& run, std::string_view part, const std::vector<std::pair<std::string, std::string>>& files);
// What each package pin of a board is wired to: "W5" is "CLK100MHZ · 100 MHz oscillator".
const std::map<std::string, std::string>& fpga_pin_names(const FpgaBoard& b);

// ---------------------------------------------------------------- the toolchains

// What a project uses of its board.
struct FpgaParts {
    bool sw, led, btn, seg, uart, vga, pmod;
};

// A project for a board, as its maker's tools take it.
struct FpgaFlow {
    std::string title;          // "Vivado", "yosys and nextpnr"
    std::string constraints;    // the constraint file's path ("constraints/icebreaker.pcf")
    std::string bitstream;      // "build/top.bin"
    std::string makes;          // the Makefile's lines that build it, from "bit: ..." on
    std::vector<std::pair<std::string, std::string>> files;  // the constraint files and the tool's own, by path
};
// `open`: with yosys and nextpnr where the maker's own tool is the usual one
// (fpga_open_too). `ext`: the sources' (".sv", ".v").
FpgaFlow fpga_flow(const FpgaBoard& b, const FpgaParts& u, bool open, const std::string& ext);
bool fpga_open_too(const FpgaBoard& b);
inline constexpr const char* kOpenFlow = "yosys, nextpnr";  // (as the form names them)
// The programs that build it: each as it is run, and as it is known ("vivado", "Vivado").
std::vector<std::pair<const char*, const char*>> fpga_tools(const FpgaBoard& b, bool open);
// What loads a bitstream into the board, as it is typed in a terminal.
std::string fpga_load_command(const FpgaBoard& b, const std::string& bitstream);
// The kinds of file a design's pins are constrained in, and those its tools
// make to load it.
inline constexpr std::string_view kFpgaConstraints[] = {".xdc", ".pcf", ".lpf", ".cst", ".qsf"};
inline constexpr std::array<std::string_view, 4> kFpgaBitstreams = {".bit", ".fs", ".sof", ".bin"};
// The one a part is loaded with ("iCE40UP5K-SG48": ".bin"); ".bit" for one it cannot tell.
std::string_view fpga_bitstream_ext(std::string_view part);
// The family a constraint file's kind is for ("Artix-7/Zynq-7000"), and its tools.
struct FpgaKind {
    std::string_view ext, family, tools, bitstream;
};
const FpgaKind* fpga_kind(std::string_view constraint_ext);

}  // namespace blit

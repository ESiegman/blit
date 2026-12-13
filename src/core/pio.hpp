#pragma once
// The RP2040's and RP2350's PIO: their state machines as a board's stop
// leaves them, read from the blocks' registers (CTRL, FSTAT, FDEBUG,
// FLEVEL, IRQ and each machine's CLKDIV, EXECCTRL, SHIFTCTRL, ADDR, INSTR
// and PINCTRL; never the RX FIFOs, which a read pops, and not the
// instruction memory, which cannot be read). The instruction a machine is
// on is disassembled from its INSTR as pioasm writes it, with the side-set
// and delay its PINCTRL and EXECCTRL say it has; the program it runs is
// found among the project's assembled programs (pioasm's C headers, the
// .pio.h files pico_generate_pio_header writes), by where the machine's
// wrap lies and the instruction it holds, and its line in the .pio file
// that program came from.
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// One instruction word as pioasm's disassembler writes it ("out pins, 1
// side 0 [2]", "jmp x-- 3", "nop"). sideset_count is PINCTRL's
// SIDESET_COUNT (the enable bit counted in it when side_en: EXECCTRL's
// SIDE_EN), pindirs EXECCTRL's SIDE_PINDIR.
std::string pio_disasm(u16 instr, u32 sideset_count = 0, bool side_en = false, bool pindirs = false);

struct PioSm {
    bool enabled = false;
    u32 clkdiv = 0, execctrl = 0, shiftctrl = 0, addr = 0, instr = 0, pinctrl = 0;
    u32 tx_level = 0, rx_level = 0;
    bool tx_full = false, tx_empty = false, rx_full = false, rx_empty = false;
    bool tx_stall = false, tx_over = false, rx_stall = false, rx_under = false;  // (FDEBUG: sticky, since last cleared)
    bool stalled() const { return execctrl >> 31; }
    u32 wrap_top() const { return (execctrl >> 12) & 31; }
    u32 wrap_bottom() const { return (execctrl >> 7) & 31; }
    u32 tx_depth() const { return shiftctrl >> 30 & 1 ? 8 : shiftctrl >> 31 ? 0 : 4; }
    u32 rx_depth() const { return shiftctrl >> 31 ? 8 : shiftctrl >> 30 & 1 ? 0 : 4; }
    double divider() const { return (clkdiv >> 16) + ((clkdiv >> 8) & 0xFF) / 256.0; }
    std::string instruction() const;  // INSTR, disassembled with its side-set
};

struct PioBlock {
    int index = 0;
    u64 base = 0;
    bool read = false;
    u32 ctrl = 0, fstat = 0, fdebug = 0, flevel = 0, irq = 0, padout = 0, padoe = 0;
    PioSm sm[4];
};

// The block's registers from what was read: `head` from base (CTRL to
// FLEVEL, 16 bytes), `irq` from base+0x30 (4), `sms` from base+0xC8 (the
// four machines' registers, 0x60). False if any is short.
bool pio_block_take(std::string_view head, std::string_view irq, std::string_view pads, std::string_view sms, PioBlock* out);

// The blocks' addresses, by chip ("rp2040": PIO0 and PIO1; "rp2350": and
// PIO2); none for another chip.
std::vector<u64> pio_bases(std::string_view chip);

// A program assembled by pioasm, from its C header.
struct PioProgram {
    std::string name, header;     // ("ws2812", the .pio.h's path)
    std::vector<u16> words;
    std::vector<std::string> text;  // (each word's, as the header's comment has it)
    i32 wrap_target = 0, wrap = -1, origin = -1;
    std::string source;           // the .pio it came from, if found
    std::vector<i64> lines;       // each word's line there (from 0; -1 not found)
};
std::vector<PioProgram> pio_header_programs(std::string_view text, const std::string& path);

// The lines (from 0) of each of a .pio file's programs' instructions, in
// order: name → lines. Labels, directives, comments and %-blocks are not.
std::vector<std::pair<std::string, std::vector<i64>>> pio_source_lines(std::string_view text);

// Where a machine is: the program (an index into `programs`, -1 none
// found) and the instruction in it.
struct PioWhere {
    i64 program = -1;
    i64 index = -1;
    u32 offset = 0;  // (where the program was loaded)
};
PioWhere pio_where(const PioSm& sm, std::span<const PioProgram> programs);

// The tab's lines for a block (its machines, their FIFOs, and where each
// is): what each line is, for Enter, beside it.
struct PioLine {
    std::string text;
    u8 style = 0;  // (3 the accent, 4 quieter)
    i64 program = -1, index = -1;
};
std::vector<PioLine> pio_lines(const PioBlock& b, std::span<const PioProgram> programs, bool rp2350);

}  // namespace blit

#pragma once
// Flashing a board, and programming an FPGA: which tool a board is flashed
// with (its board object's `flash`, else the one its probe's kind says),
// how each tool is run (a table, data, in flash.cpp: esptool, OpenOCD,
// probe-rs, J-Link Commander, picotool, dfu-util, pyOCD,
// STM32CubeProgrammer, openFPGALoader, Vivado, iceprog, ecpprog, Lattice's
// pgrcmd; and the copy of a .uf2 to a UF2 bootloader's volume, an
// RP2040's or RP2350's boot ROM's or another's), what its image is (an ELF, ESP-IDF's flasher_args.json, a .uf2,
// a bitstream) and a hash of what it loads, so that a flash of an image
// that has not changed is not run again.
// appflash.cpp runs a flash as a task of the Build tab.
#include <string>
#include <string_view>
#include <vector>

#include "build.hpp"

namespace blit {

struct ProbeRow;
struct UsbDevice;

// How a tool's output reaches the task's terminal: the terminal itself,
// for a tool that draws its progress only to one (probe-rs's bars, which
// indicatif hides on a pipe), or a pipe, for one checked to print the same
// progress there (a line for each step, as a reader reads best).
enum class FlashTransport : u8 { kPty, kPipe };

// What is written: the board's flash; an FPGA's SRAM (gone when its power
// goes); an FPGA's flash.
enum class FlashMode : u8 { kFlash, kSram, kFpgaFlash };

// A tool, as data: board.flash's name for it, its programs (the first on
// the PATH of the machine it runs on is run), its transport, the kind of
// task it is, and its command line as parts, each left out whole when a
// ${name} in it has nothing.
struct FlashTool {
    std::string_view name;
    std::string_view programs[2];
    FlashTransport transport;
    std::string_view kind;  // "flash", or "program" (an FPGA)
    std::string_view parts[12];
};
// The tool board.flash names, or null.
const FlashTool* flash_tool(std::string_view name);
// The tool a board is flashed with: its flash, else the one its probe's
// kind says (an ESP32's USB-Serial/JTAG: esptool; an FTDI chip, as on
// Digilent's boards: openFPGALoader; ST-LINK and CMSIS-DAP: probe-rs;
// J-Link: J-Link Commander), else esptool for an ESP32 named as its chip
// with no probe (a serial bridge); "" when nothing says.
std::string flash_tool_for(const Board& b);
// The programs a flash with that tool may run, in the order looked for
// (Espressif's OpenOCD first for an ESP32).
std::vector<std::string> flash_programs(const Board& b, const std::string& tool);
// mspdebug's driver for the board's probe: flash.interface, else its kind's
// (one that sets breakpoints, to debug).
std::string mspdebug_driver(const Board& b, bool debugging);

// What is written, as found: files (from the folder) at their addresses
// ("" for an ELF or a bitstream, which say where they go), and what
// ESP-IDF's flasher_args.json says besides (its chip, esptool's options).
struct FlashImage {
    struct Part {
        std::string address, path;
    };
    std::vector<Part> parts;
    std::vector<std::string> options;  // ("--flash-mode", "dio", ...)
    std::string chip, before, after;
    bool no_stub = false;
    std::string volume;  // the UF2 copy's: the boot ROM's volume the .uf2 goes to,
    u64 flash_bytes = 0;  // and what of it goes into flash (uf2_refused)
    int spi_width = 1;    // an FPGA's bitstream: the SPI bus width it boots with (bitstream_spi_width)
    bool sectors = false; // the parts are whole flash sectors that changed (flash_sector_diff), each a .bin at its address
};
// ESP-IDF's flasher_args.json (`dir`: the folder it is in, from the
// project's): its flash_files at their addresses, write_flash_args, and
// extra_esptool_args (in esptool v5's words: dashes for underscores).
bool esp_flasher_args(std::string_view text, const std::string& dir, FlashImage* out, std::string* why);
// flash_args, which Arduino's ESP32 core writes (and ESP-IDF, beside the
// other): esptool's own arguments, its options on the first line, then an
// address and a file on each.
bool esp_flash_args(std::string_view text, const std::string& dir, FlashImage* out, std::string* why);
// Whichever of the two the build left in the folder `at` (whole; `dir` as
// for esp_flasher_args), and its name. False with no `why`: neither is there.
bool esp_build_image(const std::string& at, const std::string& dir, FlashImage* out, std::string* name, std::string* why);

// The segments an ELF loads (PT_LOAD, with bytes in the file): where each
// goes (its physical address) and its bytes. False if it is not an ELF.
bool elf_loads(std::string_view bytes, std::vector<std::pair<u64, std::string_view>>* out);
// A hash of what an image puts into the target: an ELF's loadable
// segments (so that a build that changes only its debug information is
// the same image), else the bytes whole.
u64 flash_hash(std::string_view bytes);

// What a flash tool's output says went wrong between the probe and the chip.
enum class FlashFault : u8 {
    kNone,       // nothing of the kind
    kConnect,    // the probe could not connect to the core (OpenOCD's "unable to connect to the target", probe-rs's "Connecting to the chip was unsuccessful", STM32CubeProgrammer's "No STM32 target found"...)
    kResetWire,  // connecting under reset, the reset line did not hold the chip
    kLink,       // data lost or changed on the way: the wires
    kBusy,       // another program has the probe
    kTarget,     // the tool does not know the chip by that name
};
FlashFault flash_fault(std::string_view output);
// What is said of it, "" for kNone.
std::string_view flash_fault_words(FlashFault f);
// Whether the probe never reached the chip (so nothing was written).
bool flash_connect_failed(std::string_view output);

// ---- sector-aware flashing
// What an image puts into the target, as (address, bytes): an ELF's
// loadable segments, a .bin at its address.
using FlashContents = std::vector<std::pair<u64, std::string>>;
// A chip's flash as erase sectors: `count` sectors of `size` bytes from
// `start`, span after span. Where a family's pages are small and of more
// than one size, a size that is a multiple of each, so that a sector
// written whole never erases a page it does not write.
struct FlashSpan {
    u64 start = 0, size = 0;
    u32 count = 0;
};
// The board's flash.sectors ("0x08000000:4x16K,1x64K,7x128K;0x08100000:..."),
// else the layout blit knows for its chip (STM32 families, RP2040/RP2350's
// external flash, nRF5x); empty if neither.
std::vector<FlashSpan> flash_sectors(const Board& b);
bool flash_sectors_parse(std::string_view text, std::vector<FlashSpan>* out);
// The sectors a new image changes, compared with the image last flashed
// (`was`): each sector the new image puts bytes into, as it will be after
// a whole flash (the image's bytes, 0xff where it has none, as an erased
// sector is), compared with the same of the last image; one the last image
// did not touch is changed (what it holds is not known). Changed sectors
// next to each other are one run. `why`: it cannot be done (a byte outside
// the layout).
struct SectorDiff {
    FlashContents runs;  // (address, bytes): whole sectors
    u32 changed = 0, same = 0;
    std::string why;
};
SectorDiff flash_sector_diff(const FlashContents& was, const FlashContents& now, const std::vector<FlashSpan>& layout);
// The tools whose command blit can give a list of sectors to write: OpenOCD
// (`program FILE ADDRESS verify` for each), probe-rs (a download each),
// pyOCD (`FILE@ADDRESS`), STM32CubeProgrammer (`-w FILE ADDRESS -v` each).
bool flash_sector_tool(std::string_view tool);

// OpenOCD's interface and target scripts for a board (its flash object's
// interface and target, else the ones its probe's kind and its chip say;
// "" when neither does): its debugging takes the same as its flashing.
std::string openocd_interface(const Board& b);
std::string openocd_target(const Board& b);
// OpenOCD's words choosing the board's probe: `adapter usb location` where
// that is known (probe_locate), else `adapter serial`; "" with neither.
std::string openocd_adapter(const Board& b);
// What an STM32H7 needs besides, "" for any other: the transport to choose
// (through an ST-LINK), and what lets OpenOCD into one whose program sleeps.
// From power-on an H7's sleeping core stops the clock of its debug port, so
// it reads as no core at all ("Cortex-M PARTNO 0x0 is unrecognized", OpenOCD
// 0.12.0 with an STM32H743 in WFI, 2026-12-27); DBGMCU keeps the clock on
// when told to, through the debug bus's own access port. Neither when the
// board's flash object names an interface, and no wake with a target of its own.
std::string openocd_transport(const Board& b);
std::string openocd_wake(const Board& b);
// Whether the board's chip is an STM32H7 (not an H7R or H7S, which are
// another design with another script).
bool h7_chip(const Board& b);
// These as OpenOCD takes them: -f INTERFACE [-c TRANSPORT] [-c ADAPTER] -f TARGET [-c WAKE]; none
// when the interface or the target is not known. And as words of a line of
// sh's, each after a space.
std::vector<std::string> openocd_words(const Board& b);
std::string openocd_line(const Board& b);
// The probe's serial number as OpenOCD, pyOCD and STM32CubeProgrammer take
// it. An ST-LINK V2's is 12 bytes of binary that the system reads as text
// (each byte a character, U+0000-U+00FF), and probe-rs, as blit's picker,
// writes that text's UTF-8 in hex ("6068C3BF28...": 0xFF as C3 BF); those
// three write the bytes themselves in hex ("6068FF28..."), and take no
// other (OpenOCD 0.12.0 and pyOCD 0.46.1 on the owner's clone, 2026-12-08:
// "No device matches the serial string", "No connected debug probe
// matches unique ID"). Any other probe's, as it is.
std::string probe_serial_bytes(const Board& b);
std::string stlink_serial_bytes(const std::string& serial);
// Whether a board's chip is an ESP32 (any: "ESP32-S3" is "esp32s3").
bool esp_chip(std::string_view chip);

// The SPI bus width (1, 2 or 4) a 7-series bitstream (a .bit, or a .bin
// without its header) boots from its flash with: its write of the BSPI
// register after the sync word (bits 9-8; Vivado writes one only for
// SPI_BUSWIDTH 2 or 4), else 1. Vivado's write_cfgmem takes no other
// -interface for it. Cheap: only the first few KB are looked at.
int bitstream_spi_width(std::string_view bytes);

// The flash part Vivado writes an FPGA's flash as (its name in
// get_cfgmem_parts): the board's flash.cfgmem, else the one blit knows for
// its board (flash.board, openFPGALoader's name for it); "" if neither.
std::string vivado_cfgmem(const Board& b);

// What a flash runs: the command line for the shell (the tool's program by
// its path, the transport applied), the kind of task, and what else a
// flash is the same flash only with (the tool, the probe, the target and
// the mode; the image's hash goes with it). `why`: it cannot be run.
struct FlashPlan {
    std::string tool, kind, command, same, why;
    // (The chip it writes, whatever the image: `target` the tool, the
    // probe, the target and the mode, as `same` has them without the
    // image's files; `device` the probe that reaches it alone (its ids and
    // serial number, else the port, else the boot ROM's volume), what blit
    // remembers a flash by, whichever configuration flashed it.)
    std::string target, device;
    std::string shown;  // the command as it is shown before it runs (without the shell around it)
    FlashTransport transport = FlashTransport::kPty;
};
// What puts a board whose firmware picotool cannot reset (Board::touch) into
// its boot ROM first, by its serial port, run before `picotool` (as a shell
// has it); "" for one that needs none.
std::string bootsel_touch(const Board& b, const std::string& picotool);
// The options that name the board to picotool, last in its command (2.3.1
// takes them nowhere else), and take one that runs its program into its
// boot ROM first (-f). An RP2040's boot ROM's serial number names no board.
std::string picotool_device(const Board& b);
// The options that name the board to dfu-util, as its flash has them.
std::string dfu_util_device(const Board& board);
// A flash address as every tool takes one: a number (0x10000, 65536, picotool's 10000000 in hex).
bool flash_address_ok(std::string_view address);
FlashPlan flash_plan(const Board& b, const std::string& tool, const std::string& program, const FlashImage& image, FlashMode mode);

// Whether the chip still holds what blit last flashed into it, read back
// before blit skips a flash as unchanged or writes only the sectors that
// changed (the chip may have been erased, or flashed by something else,
// since): the command that reads the first 16 bytes of that image (the
// tool's own read: probe-rs read, OpenOCD's mdw, STM32CubeProgrammer's
// -r32, pyOCD's read32), and the words it should print (lower-case hex,
// 32-bit words, each as the tool prints it). Empty command: the tool reads
// nothing blit knows of, or the image is too small.
struct FlashCheck {
    std::string command, expect;
};
FlashCheck flash_check(const Board& b, const std::string& tool, const std::string& program, const FlashContents& image);
// The words a read printed ("0x08000000: 20020000 080001c5", "08000000:
// 20020000 ...", a line of words alone), joined, lower case: the lines
// with no words (OpenOCD's "Info : ...") left out.
std::string flash_read_words(std::string_view out);


// The newest file the build made under a folder, as a path from it ("" none):
// of the first of `kinds` (extensions) there is one of. Hidden folders are
// left out, blit's own among them. (A worker's call: walked here, asked of
// `find` there.)
std::string newest_made(const std::string& root, const std::vector<std::string>& kinds);

// Vivado where AMD installs it, on the machine whose paths start with
// `there` ("" here, "ssh://host" there): the newest version's bin/vivado
// in /tools/Xilinx or /opt/Xilinx, as that machine's path; "" if none.
// (A worker's call: folders are listed, there through the agent.)
std::string vivado_installed(const std::string& there);
// The same of another program that comes with it or with Vitis (xsdb).
std::string amd_installed(const std::string& there, std::string_view program);

// A UF2 bootloader's volume, as mounted: its path, and its INFO_UF2.TXT's
// Board-ID ("RPI-RP2" an RP2040's boot ROM in BOOTSEL, "RP2350"; another
// bootloader's own: "SAMD51G19A-Feather-v0", "" where it says none).
struct Uf2Volume {
    std::string path, board;
    bool rp2 = false;  // (a Raspberry Pi boot ROM's)
};
// Those mounted on the machine whose paths start with `there` ("" here,
// "ssh://host" there): each folder in /Volumes, /media, /media/USER,
// /run/media/USER whose INFO_UF2.TXT a UF2 bootloader wrote
// (BLIT_UF2_VOLUMES, folders split by ':', in their place, for the tests).
// A worker's call: folders are listed, there through the agent.
// `closed`: what is to be said of an RP2 boot ROM's volume here that blit is
// not let read (macOS asks before a program reads a removable volume).
std::vector<Uf2Volume> uf2_volumes(const std::string& there, std::string* closed = nullptr);
// Why the bootloader whose Board-ID is `board` would not take this .uf2 ("":
// it would): it is not a UF2, or (an RP2040's) its blocks are not for the
// RP2040's family; and the bytes it would write into flash (the blocks'
// payloads it takes, half the file's as the Pico SDK writes them).
std::string uf2_refused(std::string_view bytes, std::string_view board, u64* flash_bytes = nullptr);
// A Pico SDK build's platform ("rp2040", "rp2350-arm-s", "rp2350-riscv"),
// from its CMakeCache.txt's text; "" if it is not a Pico SDK build.
std::string pico_platform(std::string_view cmake_cache);

// openFPGALoader's cable (-c) for an FTDI chip, by its ids ("0403:6010"):
// Digilent's (their boards' and cables' product strings say so) or the
// plain chip's; "" for another.
std::string ofl_ftdi_cable(std::string_view usb, bool digilent);

// The serial ports, among those of the devices listed, that a board with no
// port of its own could be on, by its chip's family (appfirmware.cpp): an
// ESP32's are Espressif's USB-Serial/JTAG and the serial bridges its boards
// carry (CP210x, CH34x); an RP2040's or RP2350's, Raspberry Pi's devices';
// another's, a board's that blit knows by its USB ids, of that chip.
// As the probe picker names them; none for another chip.
std::vector<ProbeRow> board_ports(const Board& b, const std::vector<UsbDevice>& devices);
// A board's port here: its own, else the one port plugged in that it could be on, else "" (none, or several).
std::string board_port_here(const Board& b);
// An ESP32's port for esptool and espefuse: the one given, else the one
// port plugged in here that an ESP32 (of the chip, any when "") could be
// on, else "" (with none or several; espefuse 5 then says it needs -p).
std::string esp_port_here(std::string_view chip, const std::string& port);
// The same among devices already listed (another machine's).
std::string esp_port_among(std::string_view chip, const std::vector<UsbDevice>& devices);

}  // namespace blit

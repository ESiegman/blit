#include "flash.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>

#include "amdtools.hpp"
#include "fnv.hpp"
#include "fsio.hpp"
#include "mcuboards.hpp"
#include "probes.hpp"
#include "json.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "zephyrproj.hpp"

namespace blit {

namespace {

using enum FlashTransport;

// How each tool is run. Each part's ${name} is put in quoted for the shell
// (and the part left out when it has nothing); each tool's options, as
// its own help printed them, and its transport, as checked, beside it.
constexpr FlashTool kTools[] = {
    // esptool v5.6.0 (`esptool --help`, `esptool write-flash --help`):
    // --chip, -p, --before and --after go before the command; write-flash
    // reads back what it wrote by itself ("Hash of data verified."; v5 has
    // no --verify). A pipe: on one its progress (esp-pylib 1.2.0's
    // logger.py, lines 735-750 and 851-864) is a whole line for each step,
    // each flushed, which the esptool5 sample's script printed so.
    {"esptool", {"esptool", "esptool.py"}, kPipe, "flash", {"--chip ${chip}", "-p ${port}", "--before ${before}", "--after ${after}", "${stub}", "write-flash", "${options}", "${files}"}},
    // OpenOCD 0.12.0: the interface's script, the probe's serial number
    // (`adapter serial`), the target's script, then `program FILE [ADDRESS]
    // verify reset exit` (src/flash/startup.tcl), or Espressif's
    // `program_esp FILE ADDRESS verify` for each file (v0.12.0-esp32-20260831
    // target/esp_common.cfg lines 535-709). A pipe: it draws nothing in
    // place, and printed the same bytes on a pipe as on a terminal (no probe).
    {"openocd", {"openocd", ""}, kPipe, "flash", {"-f ${interface}", "-c ${transport}", "-c ${adapter}", "-f ${target}", "-c ${wake}", "${program}"}},
    // probe-rs 0.32.0 (`probe-rs download --help`): --probe VID:PID:SERIAL,
    // --non-interactive, --verify, --reset. A terminal: its bars are
    // indicatif's, which draws nothing when its output is not one (indicatif
    // 0.18.0 src/draw_target.rs lines 65-70).
    {"probe-rs", {"probe-rs", ""}, kPty, "flash",
     {"download", "--chip ${chip}", "--probe ${probe}", "--non-interactive", "--binary-format ${format}", "--base-address ${address}", "--verify", "--reset", "${image}"}},
    // J-Link Commander with a command file of its commands (kJLinkScript;
    // SEGGER's wiki, "J-Link Commander": -NoGui, -ExitOnError, -USB SERIAL,
    // -CommandFile; loadfile reads back what it wrote by itself). A
    // terminal: not installed here (SEGGER's licence), so not checked.
    {"jlink", {"JLinkExe", ""}, kPty, "flash", {"-NoGui 1", "-ExitOnError 1", "-USB ${serial}", "-CommandFile ${script}"}},
    // openFPGALoader v1.2.0 (`openFPGALoader --help`): -b a board or -c a
    // cable, --usb-serial-num (its --ftdi-serial is deprecated), into SRAM
    // unless -f, --verify (SPI flash only). A pipe: when its output is not a
    // terminal its bar is a whole line for each step (src/progressBar.cpp
    // lines 20 and 58), each flushed (src/display.cpp).
    {"openfpgaloader", {"openFPGALoader", ""}, kPipe, "program", {"-b ${board}", "-c ${cable}", "${dfu}", "${ids}", "--usb-serial-num ${serial}", "${write}", "${image}"}},
    // AMD Vivado in batch mode with a Tcl file of its hardware manager's
    // commands (kVivadoScript; -mode batch, -nojournal, -nolog, -notrace,
    // -source): into the FPGA's SRAM, or its flash. A pipe: it draws
    // nothing in place (2026.2 on the lab box, loading the owner's Basys 3
    // and writing its flash, 2026-11-23).
    {"vivado", {"vivado", ""}, kPipe, "program", {"-mode batch", "-nojournal", "-nolog", "-notrace", "-source ${script}"}},
    // picotool 2.3.1 (`picotool help load`): load, -v (read back what it
    // wrote), -x (run it after), the file (a .uf2, an .elf, or a .bin with
    // -o, else at the start of flash), then the board: --ser, its flash's
    // unique ID (the Pico SDK's USB serial number, which picotool matches
    // in BOOTSEL too), and -f, which reboots a board running the SDK's USB
    // serial into BOOTSEL first and takes one in BOOTSEL as it is (both
    // checked on the owner's Pico, 2026-11-23: the board's state when it
    // was chosen is not its state now, as a flash from BOOTSEL leaves it
    // running the app). A pipe: it draws the same \r bars on one (main.cpp
    // line 4895 writes them whatever its output is; captured there too).
    {"picotool", {"picotool", ""}, kPipe, "flash", {"load", "-v", "-x", "${image}", "-o ${address}", "--ser ${serial}", "-f"}},
    // The .uf2 copied to the bootloader's volume (kUf2Script): no program of
    // its own, and its lines are blit's.
    {"uf2", {"", ""}, kPty, "flash", {}},
    // dfu-util 0.11 (src/main.c lines 168-201, its help): -d VID:PID, -S
    // SERIAL, -a the alternate setting (an STM32's internal flash is 0),
    // -s ADDRESS:leave (DfuSe's: write there, then run it; else -R, reset
    // after), -D the file; -p the device by where it is plugged in, "6-4"
    // (an STM32's boot ROM: probe_location). A pipe: its bar is the same \r
    // line on one, and its output is not buffered (src/dfu_file.c lines
    // 121-161; main.c line 262).
    {"dfu-util", {"dfu-util", ""}, kPipe, "flash", {"-d ${usb}", "-S ${serial}", "-p ${path}", "-a ${alt}", "-s ${address}", "-D ${image}", "${reset}"}},
    // pyOCD v0.46.1 (pyocd/subcommands/load_cmd.py lines 57-69, base.py
    // lines 82-96): load, -W (no waiting for a probe: it would wait for
    // ever), -t the target, -u the probe's unique ID, -a and --format for a
    // .bin; it resets after by itself, and reads nothing back (loader.py
    // line 327). A terminal: its bar has a percent only on one
    // (pyocd/utility/progress.py lines 137-145).
    {"pyocd", {"pyocd", ""}, kPty, "flash", {"load", "-W", "-t ${target}", "-u ${serial}", "-a ${address}", "--format ${format}", "${image}"}},
    // STM32CubeProgrammer's CLI: -c port=SWD sn=SERIAL, -w FILE [ADDRESS],
    // -v (read back), -rst, as others run it (rusefi 7a0681f9b6
    // java_console/ecu_shared/src/main/java/com/rusefi/maintenance/
    // DfuFlasher.java line 544; qMonstatek 3066b985c2
    // src/backend/updater/swd_recovery.cpp lines 216-220: ST's UM2237 could
    // not be reached). A terminal: not installed here (ST's licence), so
    // not checked.
    {"stm32cubeprogrammer", {"STM32_Programmer_CLI", ""}, kPty, "flash", {"-c port=SWD", "sn=${serial}", "-w ${image}", "${address}", "-v", "-rst"}},
    // iceprog (icestorm v1.1, f31c39c; iceprog/iceprog.c lines 496-500 and
    // 603): -d s:VID:PID:SERIAL (libftdi's device string), -S into SRAM,
    // else the flash, read back after. A pipe: all it prints is on stderr,
    // its \r progress the same on one.
    {"iceprog", {"iceprog", ""}, kPipe, "program", {"-d ${device}", "${sram}", "${image}"}},
    // ecpprog (1931c3e; ecpprog/ecpprog.c lines 737-741 and 836): as
    // iceprog. A terminal: its IDCODE and status register lines are
    // printf's on stdout, which a pipe holds back until it ends (its other
    // lines, on stderr, come at once).
    {"ecpprog", {"ecpprog", ""}, kPty, "program", {"-d ${device}", "${sram}", "${image}"}},
    // icesprog (wuxx/icesugar, tools/src/icesprog.c: its usage), for the
    // iCELink programmer on MuseLab's boards: the file, written to the flash.
    {"icesprog", {"icesprog", ""}, kPty, "program", {"${image}"}},
    // tinyprog (tinyfpga/TinyFPGA-Bootloader, programmer/tinyprog/
    // __main__.py): -p, the file written after the bootloader, which then
    // starts it. A terminal: its bar is tqdm's.
    {"tinyprog", {"tinyprog", ""}, kPty, "program", {"-p ${image}"}},
    // Intel's Quartus Prime Programmer (its help: `quartus_pgm --help=o`):
    // -m the mode, -c the cable (1: the first), -o the operation, the file
    // and, where the FPGA is not first on the chain (an SoC's processor is),
    // its place. A terminal: not installed here (Intel's licence), so not
    // checked.
    {"quartus", {"quartus_pgm", ""}, kPty, "program", {"-m jtag", "-c ${cable}", "-o ${operation}"}},
    // Lattice Radiant's (and Diamond's) pgrcmd with the board's chain file
    // (an .xcf, which says the device, the bitstream, the cable and the
    // operation): `pgrcmd -infile FILE` (Radiant 2026.1 Help, "Running
    // Programmer from the Command Line", pp. 1858-1861). Its return code
    // is said in words after it (kPgrcmdCodes): what it prints is not
    // documented. A terminal: not installed here, so not checked.
    {"pgrcmd", {"pgrcmd", ""}, kPty, "program", {"-infile ${xcf}"}},
    // AMD's debugger, xsdb (Vitis's, or the Lab Edition's), with a Tcl file
    // of its commands (UG1400, "XSDB Commands": `xsdb FILE.tcl`): the
    // project's own (softproj/program.tcl), which programs the FPGA and
    // sets a Zynq's processor system up. A pipe: its output is flushed
    // line by line, not checked against a real one (AMD's licence).
    {"xsdb", {"xsdb", ""}, kPipe, "program", {"${image}"}},
    // avrdude 8.1 (its help, src/main.c): -p the part (its id or its name,
    // in any case: avrpart.c's part_eq), -c the programmer, -P the port or
    // "usb:SERIAL", -b the speed, -r a touch at 1200 baud first (a
    // Leonardo's, a Nano Every's: into the boot loader), -D no chip erase
    // (Arduino's own boot loaders erase as they write: their platform.txt),
    // -U flash:w:FILE:FORMAT, read back after. A terminal: on a pipe its
    // bars have a percent only at their end (term.c, update_progress_no_tty).
    {"avrdude", {"avrdude", ""}, kPty, "flash", {"-p ${part}", "-c ${programmer}", "-P ${port}", "-b ${baud}", "${touch}", "${keep}", "-U ${write}"}},
    // bossac 1.9 (bossac.cpp's options): the SAM-BA boot loader of a SAM or
    // SAMD board. -a a touch at 1200 baud first, into it; -e erase, -w
    // write, -v read back, -b boot from flash (a SAM3X's), -R reset, -o the
    // file's place in the flash. A terminal: its bars are printf's.
    {"bossac", {"bossac", ""}, kPty, "flash", {"-a", "-p ${port}", "-e", "-w", "-v", "${boot}", "-R", "-o ${offset}", "${image}"}},
    // PJRC's teensy_loader_cli 2.3 (its usage): --mcu, -w (wait for the
    // board's boot loader, which its button starts), -v, a .hex. A
    // terminal: its dots are printf's.
    {"teensy_loader_cli", {"teensy_loader_cli", ""}, kPty, "flash", {"--mcu=${mcu}", "-w", "-v", "${image}"}},
    // wlink (ch32-rs/wlink, src/main.rs): WCH-Link's own. -d
    // VID:PID:SERIAL, flash FILE (an ELF, a .hex, or a .bin with --address).
    // A terminal: its log is simplelog's TermLogger.
    {"wlink", {"wlink", ""}, kPty, "flash", {"-d ${probe}", "flash", "--address ${address}", "${image}"}},
    // wchisp (ch32-rs/wchisp, its README): over USB, a WCH chip started in
    // its boot loader (BOOT0).
    {"wchisp", {"wchisp", ""}, kPty, "flash", {"flash", "${image}"}},
    // mspdebug 0.25 (its manual): the driver, then its commands, a word
    // each: `prog FILE` erases and writes, `verify FILE` reads back. A terminal: its output is printf's.
    {"mspdebug", {"mspdebug", ""}, kPty, "flash", {"${driver}", "-s ${serial}", "${prog}", "${verify}", "reset"}},
    // Zephyr's west (v4.4, scripts/west_commands/run_common.py): what the
    // build made written with one of the runners its board has, told which
    // probe where one was chosen; --skip-rebuild, as blit has built it. A
    // terminal: it runs the vendor's own tool, whose bars are drawn there.
    {"west", {"west", ""}, kPty, "flash", {"flash", "-d ${dir}", "--skip-rebuild", "-r ${runner}", "${probe}"}},
};

// The UF2 copy, run where the board is: the .uf2 written to the volume a
// piece at a time (each dd's write flushed: conv=fsync), its bytes said
// after each, then waited for the volume to go: the boot ROM restarts the
// board once it has every block (RP2040 boot ROM b2, bootrom/virtual_disk.c
// line 443 on). It may be gone before the last piece's dd has ended, which
// is well; gone at an earlier one, it was unplugged. Its bytes are those that go into flash (the file's in
// proportion, as it is copied). Its lines are kShapes' "UF2 " ones
// (buildprogress.cpp).
constexpr std::string_view kUf2Script[] = {
    "f=${image}; v=${volume}; p=${flash}; n=$(wc -c <\"$f\") || exit 1; n=$((n + 0))",
    "echo \"UF2 copy of $f to $v: $p bytes into flash\"",
    "b=$(( (n / 40 + 511) / 512 * 512 )); [ $b -lt 4096 ] && b=4096; i=0",
    "while [ $((i * b)) -lt $n ]; do",
    "  dd if=\"$f\" of=\"$v\"/${name} bs=$b skip=$i seek=$i count=1 conv=notrunc,fsync 2>/dev/null || { [ ! -e \"$v/INFO_UF2.TXT\" ] && [ $(((i + 1) * b)) -ge $n ] && break; echo \"UF2 copy failed: cannot write to $v\"; exit 1; }",
    "  i=$((i + 1)); c=$((i * b)); [ $c -gt $n ] && c=$n",
    "  echo \"UF2 copied $((c * 100 / n))% $((c * p / n)) B/$p B\"",
    "done",
    "sync; echo \"UF2 waiting for the board to restart\"; t=0",
    "while [ -e \"$v/INFO_UF2.TXT\" ]; do",
    "  t=$((t + 1)); [ $t -gt 100 ] && { echo \"UF2 copy failed: $v is still there 10 s after the copy: the board did not take the image\"; exit 1; }; sleep 0.1",
    "done",
    "echo \"UF2 wrote $p bytes into flash: the board restarted\"",
};

// pgrcmd's return codes in words, as Lattice's help gives them (Radiant
// 2026.1 Help, pp. 1858-1861), by the exit status they come to (-5: 251).
constexpr std::pair<int, std::string_view> kPgrcmdCodes[] = {
    {255, "log file"},        {254, "check configuration setup"}, {253, "out of memory"},      {252, "NT driver"},  {251, "cable not detected"},
    {250, "power detection"}, {249, "device not valid"},          {248, "file not found"},     {247, "file not valid"}, {246, "output file"},
    {245, "verification"},    {244, "unsupported operation"},     {243, "file name"},          {242, "file read"},  {239, "build SVF file"},
    {238, "build VME file"},  {237, "command line syntax"},
};

// J-Link Commander's command file, a line each (SEGGER's wiki, "J-Link
// Commander": Device, SelectInterface, Speed, Connect, LoadFile, Reset, Go,
// Exit).
constexpr std::string_view kJLinkScript[] = {"device ${device}", "si ${si}", "speed ${speed}", "connect", "loadfile ${image}", "r", "g", "exit"};

// Vivado's: the hardware manager, the cable whose name has the probe's
// serial number (Digilent's are "localhost:3121/xilinx_tcf/Digilent/SERIAL"
// and a letter), the device whose part begins the board's chip (its PART is
// "xc7a35t" for an "xc7a35tcpg236-1"; else the first of AMD's), the
// bitstream into it (UG835: open_hw_target, get_hw_targets, get_hw_devices
// -filter, program_hw_devices). A failing command ends the run with an
// "ERROR: [...]" line and exit status 1; the script's own failure (no such
// device: Tcl's error would print its message bare) says ERROR so too.
// The hw_server connect_hw_server starts when none answers on its port
// keeps the cable for a minute after Vivado ends (openFPGALoader cannot
// claim it then): one the run started is ended with it, by its name (not
// its command line, which the shell running this one has in its own).
//
// Into its flash (UG908, "Programming Configuration Memory Devices"; the
// commands as Vivado's hardware manager journals them): the flash part
// first (a name get_cfgmem_parts does not have fails before the cable is
// touched), the bitstream made a configuration memory file beside this
// file (write_cfgmem: the part's size, its MEM_DENSITY in Mb, in MB; the
// bitstream's own SPI bus width, the only -interface it takes), the part
// set on the device with what is done to it (the file's sectors erased
// and written, then read back; no blank check, as they are erased), the
// FPGA loaded with Vivado's design that writes the flash for it
// (PROGRAM.HW_CFGMEM_BITFILE), program_hw_cfgmem, then the FPGA booted
// from its flash. A part that is not the board's fails before anything is
// erased ("Part selected s25fl032p, but part mx25l3273f detected", 2026.2
// on the owner's Basys 3).
enum VivadoWhen : u8 { kBoth, kIntoSram, kIntoFlash };
struct VivadoLine {
    VivadoWhen when;
    std::string_view text;
};
constexpr VivadoLine kVivadoScript[] = {
    {kBoth, "set ours [catch {close [socket localhost 3121]}]"},
    {kIntoFlash, "set p [lindex [get_cfgmem_parts ${cfgmem}] 0]"},
    {kIntoFlash, "set m [info script].mcs"},
    {kIntoFlash, "write_cfgmem -force -format mcs -size [expr {max(1, [get_property MEM_DENSITY $p] / 8)}] -interface SPIx${width} -loadbit [list up 0x0 ${image}] -file $m"},
    {kBoth, "open_hw_manager"},
    {kBoth, "connect_hw_server -allow_non_jtag"},
    {kBoth, "open_hw_target [lindex [get_hw_targets ${target}] 0]"},
    {kBoth, "set d [lindex [get_hw_devices -filter {PART =~ x*}] 0]"},
    {kBoth, "foreach h [get_hw_devices] {if {[string match [get_property PART $h]* ${chip}]} {set d $h}}"},
    {kBoth, "if {[string match [get_property PART $d]* ${chip}] == 0} {puts {ERROR: No device on the cable is a ${chip}}; exit 1}"},
    {kBoth, "current_hw_device $d"},
    {kIntoSram, "set_property PROGRAM.FILE ${image} [current_hw_device]"},
    {kIntoSram, "program_hw_devices [current_hw_device]"},
    {kIntoFlash, "create_hw_cfgmem -hw_device $d $p"},
    {kIntoFlash, "set c [get_property PROGRAM.HW_CFGMEM $d]"},
    {kIntoFlash, "set_property PROGRAM.FILES [list $m] $c"},
    {kIntoFlash, "set_property PROGRAM.ADDRESS_RANGE use_file $c"},
    {kIntoFlash, "set_property PROGRAM.UNUSED_PIN_TERMINATION pull-none $c"},
    {kIntoFlash, "set_property PROGRAM.BLANK_CHECK 0 $c"},
    {kIntoFlash, "set_property PROGRAM.ERASE 1 $c"},
    {kIntoFlash, "set_property PROGRAM.CFG_PROGRAM 1 $c"},
    {kIntoFlash, "set_property PROGRAM.VERIFY 1 $c"},
    {kIntoFlash, "set_property PROGRAM.CHECKSUM 0 $c"},
    {kIntoFlash, "create_hw_bitstream -hw_device $d [get_property PROGRAM.HW_CFGMEM_BITFILE $d]"},
    {kIntoFlash, "program_hw_devices $d"},
    {kIntoFlash, "program_hw_cfgmem -hw_cfgmem $c"},
    {kIntoFlash, "boot_hw_device $d"},
    {kBoth, "close_hw_target"},
    {kBoth, "disconnect_hw_server"},
    {kBoth, "close_hw_manager"},
    {kBoth, "if {$ours} {catch {exec pkill -u $::env(USER) -x hw_server}; catch {exec pkill -u $::env(USER) -x cs_server}}"},
};

// The flash part of each board blit knows (openFPGALoader's name for it,
// as boards.cpp has them), as Vivado's get_cfgmem_parts names it: the
// Basys 3's Macronix MX25L3233F (JEDEC 0xc22016, as openFPGALoader read it
// on the owner's board) is Vivado 2026.2's mx25l3273f, whose
// MEM_DEVICE_ALIAS is mx25l3233f (it has no part of that name). Boards
// whose flash changed from one revision to the next are left to their
// flash.cfgmem.
constexpr std::pair<std::string_view, std::string_view> kCfgmem[] = {
    {"basys3", "mx25l3273f-spi-x1_x2_x4"},
};

// Where AMD installs Vivado when it is not on the PATH: FOLDER/VERSION/
// Vivado/bin/vivado (2025.1 on, as on the lab box), FOLDER/Vivado/VERSION/
// bin/vivado (before), under amdtools.hpp's folders. BLIT_VIVADO_HOMES, a
// list split by ':', for the tests.

// The tool a probe's kind is flashed with, when the board says none.
constexpr std::pair<std::string_view, std::string_view> kKindTool[] = {
    {"esp-usb-jtag", "esptool"}, {"ftdi", "openfpgaloader"}, {"stlink", "probe-rs"}, {"cmsis-dap", "probe-rs"}, {"jlink", "jlink"},
    {"rp-boot", "picotool"},     {"pico-serial", "picotool"}, {"dfu", "dfu-util"},
    {"wch-link", "probe-rs"},    {"wch-isp", "wchisp"},     {"avrisp", "avrdude"},    {"ti-icdi", "openocd"},     {"msp-fet", "mspdebug"},
    {"ez430", "mspdebug"},       {"nulink", "openocd"},     {"kitprog", "openocd"},
};

// A chip OpenOCD has a script for and probe-rs (0.32.0) does not know, by
// the start of its name: NXP's Kinetis.
bool openocd_alone(std::string_view chip) { return chip.starts_with("mk") || chip.starts_with("kinetis"); }

// OpenOCD's interface script for a probe's kind (OpenOCD 0.12.0's
// tcl/interface, and Espressif's for its USB-Serial/JTAG).
constexpr std::pair<std::string_view, std::string_view> kInterface[] = {
    {"stlink", "interface/stlink.cfg"},           {"cmsis-dap", "interface/cmsis-dap.cfg"},           {"jlink", "interface/jlink.cfg"},
    {"esp-usb-jtag", "interface/esp_usb_jtag.cfg"}, {"esp-usb-bridge", "interface/esp_usb_bridge.cfg"},
    {"ti-icdi", "interface/ti-icdi.cfg"},         {"nulink", "interface/nulink.cfg"},                 {"kitprog", "interface/kitprog.cfg"},
};

// OpenOCD's target script for a chip, by the start of its name (lower
// case, no dashes; OpenOCD 0.12.0's tcl/target, Espressif's for the ESP32s).
// (The STM32H7s with two flash banks (H742/743/753, the dual-core
// H745/747/755/757, H7A3/B3): stm32h7x_dual_bank.cfg, which sets DUAL_BANK
// before stm32h7x.cfg; that alone declares bank 1 only, so bank 2 at
// 0x08100000 could be neither written nor erased.)
constexpr std::pair<std::string_view, std::string_view> kTarget[] = {
    {"stm32h742", "target/stm32h7x_dual_bank.cfg"}, {"stm32h743", "target/stm32h7x_dual_bank.cfg"}, {"stm32h745", "target/stm32h7x_dual_bank.cfg"},
    {"stm32h747", "target/stm32h7x_dual_bank.cfg"}, {"stm32h753", "target/stm32h7x_dual_bank.cfg"}, {"stm32h755", "target/stm32h7x_dual_bank.cfg"},
    {"stm32h757", "target/stm32h7x_dual_bank.cfg"}, {"stm32h7a3", "target/stm32h7x_dual_bank.cfg"}, {"stm32h7b3", "target/stm32h7x_dual_bank.cfg"},
    {"stm32f0", "target/stm32f0x.cfg"}, {"stm32f1", "target/stm32f1x.cfg"}, {"stm32f2", "target/stm32f2x.cfg"}, {"stm32f3", "target/stm32f3x.cfg"},
    {"stm32f4", "target/stm32f4x.cfg"}, {"stm32f7", "target/stm32f7x.cfg"}, {"stm32g0", "target/stm32g0x.cfg"}, {"stm32g4", "target/stm32g4x.cfg"},
    {"stm32h7", "target/stm32h7x.cfg"}, {"stm32l0", "target/stm32l0.cfg"},  {"stm32l1", "target/stm32l1.cfg"},  {"stm32l4", "target/stm32l4x.cfg"},
    {"stm32l5", "target/stm32l5x.cfg"}, {"stm32u5", "target/stm32u5x.cfg"}, {"stm32wb", "target/stm32wbx.cfg"}, {"stm32wl", "target/stm32wlx.cfg"},
    {"rp2040", "target/rp2040.cfg"},    {"nrf51", "target/nrf51.cfg"},      {"nrf52", "target/nrf52.cfg"},      {"atsamd", "target/at91samdXX.cfg"},
    {"atsame5", "target/atsame5x.cfg"}, {"esp32s3", "target/esp32s3.cfg"},  {"esp32s2", "target/esp32s2.cfg"},  {"esp32c3", "target/esp32c3.cfg"},
    {"esp32c6", "target/esp32c6.cfg"},  {"esp32h2", "target/esp32h2.cfg"},  {"esp32", "target/esp32.cfg"},
    {"atsam3x", "target/at91sam3ax_8x.cfg"}, {"atsam4s", "target/at91sam4sXX.cfg"}, {"atsaml1", "target/atsaml1x.cfg"}, {"atsame7", "target/atsamv.cfg"}, {"atsams7", "target/atsamv.cfg"},
    {"atsamv7", "target/atsamv.cfg"},   {"mkl", "target/klx.cfg"},          {"mke1", "target/ke1xf.cfg"},       {"mk60", "target/k60.cfg"},         {"mk", "target/kx.cfg"},
    {"lpc17", "target/lpc17xx.cfg"},    {"lpc11", "target/lpc11xx.cfg"},    {"lpc84", "target/lpc84x.cfg"},     {"tm4c", "target/stellaris.cfg"},   {"lm4f", "target/stellaris.cfg"},
    {"lm3s", "target/stellaris.cfg"},   {"cc1310", "target/ti_cc13x0.cfg"}, {"cc1350", "target/ti_cc13x0.cfg"}, {"cc1312", "target/ti_cc13x2.cfg"}, {"cc1352", "target/ti_cc13x2.cfg"},
    {"cc2640", "target/ti_cc26x0.cfg"}, {"cc2650", "target/ti_cc26x0.cfg"}, {"cc2642", "target/ti_cc26x2.cfg"}, {"cc2652", "target/ti_cc26x2.cfg"}, {"cc3220sf", "target/ti_cc3220sf.cfg"},
    {"msp432", "target/ti_msp432.cfg"}, {"efm32", "target/efm32.cfg"},      {"xmc1", "target/xmc1xxx.cfg"},     {"xmc4", "target/xmc4xxx.cfg"},     {"cy8c4", "target/psoc4.cfg"},
    {"cy8c5", "target/psoc5lp.cfg"},    {"cy8c6", "target/psoc6.cfg"},      {"nuc", "target/numicro.cfg"},      {"gd32vf103", "target/gd32vf103.cfg"},
};

// openFPGALoader's cable for an FTDI chip, by its ids: Digilent's (its
// boards' and cables' product strings say so) and the plain chip's
// (openFPGALoader v1.2.0 src/cable.hpp lines 89-120).
struct FtdiCable {
    std::string_view usb, digilent, plain;
};
constexpr FtdiCable kFtdiCables[] = {
    {"0403:6010", "digilent", "ft2232"}, {"0403:6011", "digilent_ft4232", "ft4232"}, {"0403:6014", "digilent_hs2", "ft232"}, {"0403:6043", "", "ft4232hp"},
};

// A chip's name as the tables have it: "ESP32-S3" is "esp32s3".
std::string chip_key(std::string_view chip) {
    std::string out;
    for (const char c : str_lower(chip))
        if (c != '-' && c != '_' && c != ' ') out += c;
    return out;
}

template <size_t N>
std::string_view look_up(const std::pair<std::string_view, std::string_view> (&table)[N], std::string_view key, bool prefix = false) {
    for (const auto& [k, v] : table)
        if (prefix ? key.starts_with(k) : key == k) return v;
    return {};
}

// esptool v5's words: --flash_mode is --flash-mode, default_reset is default-reset.
std::string dashed(std::string_view s) {
    std::string out(s);
    std::ranges::replace(out, '_', '-');
    return out;
}

// A part of a command line with its ${names} put in (each value already as
// the shell or the file takes it); false when one of them has nothing.
using Vars = std::vector<std::pair<std::string_view, std::string>>;
bool expand(std::string_view part, const Vars& vars, std::string* out) {
    out->clear();
    size_t at = 0;
    for (;;) {
        const size_t open = part.find("${", at);
        if (open == std::string_view::npos) break;
        const size_t close = part.find('}', open);
        if (close == std::string_view::npos) break;
        *out += part.substr(at, open - at);
        const std::string_view name = part.substr(open + 2, close - open - 2);
        std::string value;
        for (const auto& [k, v] : vars)
            if (k == name) value = v;
        if (value.empty()) return false;
        *out += value;
        at = close + 1;
    }
    *out += part.substr(at);
    return true;
}

// A path as a Tcl word in OpenOCD's commands.
std::string tcl_word(std::string_view s) {
    return s.find_first_of(" \t{}[]$\"\\;") == std::string_view::npos ? std::string(s) : "{" + std::string(s) + "}";
}

bool is_esp(std::string_view chip) { return chip_key(chip).starts_with("esp32"); }

// A value as one word for the shell; nothing for nothing (its part is left out).
std::string word(const std::string& s) { return s.empty() ? std::string() : sh_word(s); }

// openFPGALoader's cable for the board's probe, when the board says none.
std::string ofl_cable_for(const Board& b) {
    if (!b.flash_cable.empty()) return b.flash_cable;
    if (b.probe_kind != "ftdi") return {};
    return ofl_ftdi_cable(b.probe_usb, b.probe_usb == "0403:6010");  // (an FT2232's: a Digilent board's, as the owner's Basys 3 is)
}

void mix(u64& h, std::string_view bytes) { h = fnv1a(bytes, h); }

void mix_u64(u64& h, u64 v) {
    char b[8];
    for (int i = 0; i < 8; ++i) b[i] = static_cast<char>(v >> (8 * i));
    mix(h, std::string_view(b, 8));
}
}  // namespace

// ---------------------------------------------------------------- the tools

const FlashTool* flash_tool(std::string_view name) {
    for (const FlashTool& t : kTools)
        if (t.name == name) return &t;
    return nullptr;
}

std::string flash_tool_for(const Board& b) {
    if (!b.flash.empty()) return b.flash;
    // (An AVR's or an MSP430's own, whatever the probe is: Microchip's are CMSIS-DAPs too, which program an Arm by probe-rs.)
    if (avr_chip(b.chip)) return "avrdude";
    if (msp430_chip(b.chip)) return "mspdebug";
    if (openocd_alone(chip_key(b.chip)) && (b.probe_kind == "cmsis-dap" || b.probe_kind == "jlink")) return "openocd";
    if (const std::string_view t = look_up(kKindTool, b.probe_kind); !t.empty()) return std::string(t);
    if (b.probe.empty() && b.probe_kind.empty() && is_esp(b.chip)) return "esptool";
    return {};
}

std::vector<std::string> flash_programs(const Board& b, const std::string& tool) {
    std::vector<std::string> out;
    if (tool == "openocd" && (is_esp(b.chip) || b.probe_kind.starts_with("esp-"))) out.emplace_back("openocd-esp32");  // (Espressif's, with program_esp)
    if (const FlashTool* t = flash_tool(tool))
        for (const std::string_view p : t->programs)
            if (!p.empty()) out.emplace_back(p);
    return out;
}

std::string mspdebug_driver(const Board& b, bool debugging) {
    if (!b.flash_interface.empty()) return b.flash_interface;
    if (b.probe_kind == "ez430") return "rf2500";
    // (A LaunchPad's eZ-FET lite: mspdebug's own driver sets no breakpoints, TI's library does; mspdebug's manual.)
    return b.probe_usb == "2047:0013" && !debugging ? "ezfet" : "tilib";
}

namespace {
// An STM32H7 (not an H7R or H7S, which are another design with another
// script) on an ST-LINK whose interface script is blit's to choose.
bool h7_chip(const Board& b) {
    const std::string chip = chip_key(b.chip);
    return chip.starts_with("stm32h7") && !chip.starts_with("stm32h7r") && !chip.starts_with("stm32h7s");
}
bool h7_direct(const Board& b) { return b.flash_interface.empty() && b.probe_kind == "stlink" && h7_chip(b); }
}  // namespace

// (An STM32H7 on an ST-LINK: its debug access port directly, not through
// OpenOCD's older hla driver, which reaches the core's port alone. See
// openocd_wake.)
std::string openocd_interface(const Board& b) {
    if (!b.flash_interface.empty()) return b.flash_interface;
    return h7_direct(b) ? "interface/stlink-dap.cfg" : std::string(look_up(kInterface, b.probe_kind));
}
std::string openocd_transport(const Board& b) { return h7_direct(b) ? "transport select dapdirect_swd" : ""; }
std::string openocd_wake(const Board& b) {
    // (Access port 2 is the debug bus, which DBGMCU answers on at 0xE00E1000
    // (RM0433, "Debug infrastructure") while the core's domain sleeps. Its CR
    // at + 4: D3DBGCKEN, D1DBGCKEN and TRACECLKEN (bits 22 to 20), and
    // DBGSTBY_D1, DBGSTOP_D1 and DBGSLEEP_D1 (2 to 0), as stm32h7x.cfg sets
    // once it is in. apreg 2 4: that port's address, 2 0xc: its data.)
    if (!b.flash_target.empty() || !b.flash_interface.empty() || !h7_chip(b)) return {};
    return "stm32h7x.cpu0 configure -event examine-start { catch { stm32h7x.dap apreg 2 4 0xE00E1004; stm32h7x.dap apreg 2 0xc 0x00700007 } }";
}
std::string openocd_target(const Board& b) { return !b.flash_target.empty() ? b.flash_target : std::string(look_up(kTarget, chip_key(b.chip), true)); }
bool esp_chip(std::string_view chip) { return is_esp(chip); }
std::string openocd_adapter(const Board& b) {
    if (!b.probe_location.empty()) return "adapter usb location " + b.probe_location;
    return b.probe.empty() ? std::string() : "adapter serial " + probe_serial_bytes(b);
}
std::vector<std::string> openocd_words(const Board& b) {
    const std::string interface = openocd_interface(b), target = openocd_target(b), adapter = openocd_adapter(b);
    if (interface.empty() || target.empty()) return {};
    std::vector<std::string> out = {"-f", interface};
    if (const std::string transport = openocd_transport(b); !transport.empty()) out.insert(out.end(), {"-c", transport});
    if (!adapter.empty()) out.insert(out.end(), {"-c", adapter});
    out.insert(out.end(), {"-f", target});
    if (const std::string wake = openocd_wake(b); !wake.empty()) out.insert(out.end(), {"-c", wake});
    return out;
}
std::string openocd_line(const Board& b) {
    std::string out;
    for (const std::string& w : openocd_words(b)) out += " " + sh_word(w);
    return out;
}

std::string stlink_serial_bytes(const std::string& serial) {
    // (The hex as bytes, read as UTF-8: if every character is U+00FF or
    // under and one took two bytes, each character is a byte of the serial.)
    auto nib = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    if (serial.empty() || serial.size() % 2) return serial;
    std::string bytes;
    for (size_t i = 0; i < serial.size(); i += 2) {
        const int hi = nib(serial[i]), lo = nib(serial[i + 1]);
        if (hi < 0 || lo < 0) return serial;
        bytes += static_cast<char>(hi * 16 + lo);
    }
    std::string out;
    bool wide = false;
    char b[4];
    for (size_t i = 0; i < bytes.size();) {
        const auto c = static_cast<unsigned char>(bytes[i]);
        unsigned v;
        if (c < 0x80) v = c, i += 1;
        else if ((c == 0xC2 || c == 0xC3) && i + 1 < bytes.size() && (static_cast<unsigned char>(bytes[i + 1]) & 0xC0) == 0x80)
            v = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(bytes[i + 1]) & 0x3Fu), i += 2, wide = true;
        else return serial;  // (not text of U+00FF and under: the bytes already)
        std::snprintf(b, sizeof b, "%02X", v);
        out += b;
    }
    return wide ? out : serial;
}

std::string probe_serial_bytes(const Board& b) { return probe_serial(b) == ProbeSerial::kBinary ? stlink_serial_bytes(b.probe) : b.probe; }

bool esp_flasher_args(std::string_view text, const std::string& dir, FlashImage* out, std::string* why) {
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root().is_object()) return *why = "flasher_args.json is not JSON", false;
    const json::Value root = doc.root();
    const json::Value files = root["flash_files"];
    if (!files.is_object() || files.size() == 0) return *why = "flasher_args.json has no flash_files", false;
    FlashImage img;
    for (const json::Value f : files) {
        if (!f.is_string() || f.str().empty()) continue;
        img.parts.push_back({std::string(f.key()), (dir.empty() ? std::string() : dir + "/") + std::string(f.str())});
    }
    std::ranges::stable_sort(img.parts, {}, [](const FlashImage::Part& p) { return std::strtoull(p.address.c_str(), nullptr, 0); });
    for (const json::Value a : root["write_flash_args"])
        if (a.is_string()) img.options.push_back(a.str().starts_with("--") ? dashed(a.str()) : std::string(a.str()));
    const json::Value extra = root["extra_esptool_args"];
    img.chip = std::string(extra["chip"].str());
    img.before = dashed(extra["before"].str());
    img.after = dashed(extra["after"].str());
    img.no_stub = extra["stub"].exists() && !extra["stub"].boolean(true);
    *out = std::move(img);
    return true;
}

bool esp_flash_args(std::string_view text, const std::string& dir, FlashImage* out, std::string* why) {
    FlashImage img;
    for (const std::string_view l : str_split(text, '\n')) {
        const std::string_view line = str_trim(l);
        if (line.starts_with("-")) {
            for (const std::string_view w : str_split(line, ' '))
                if (!w.empty()) img.options.push_back(w.starts_with("--") ? dashed(w) : std::string(w));
            continue;
        }
        const size_t sp = line.find(' ');
        if (sp == std::string_view::npos || !flash_address_ok(std::string(line.substr(0, sp)))) continue;
        img.parts.push_back({std::string(line.substr(0, sp)), (dir.empty() ? std::string() : dir + "/") + std::string(str_trim(line.substr(sp)))});
    }
    if (img.parts.empty()) return *why = "flash_args names no files", false;
    std::ranges::stable_sort(img.parts, {}, [](const FlashImage::Part& p) { return std::strtoull(p.address.c_str(), nullptr, 0); });
    *out = std::move(img);
    return true;
}

bool esp_build_image(const std::string& at, const std::string& dir, FlashImage* out, std::string* name, std::string* why) {
    std::string text;
    if (fs_read(at + "/flasher_args.json", &text, 1u << 20)) return *name = "flasher_args.json", esp_flasher_args(text, dir, out, why);
    if (fs_read(at + "/flash_args", &text, 1u << 20)) return *name = "flash_args", esp_flash_args(text, dir, out, why);
    return false;
}

bool elf_loads(std::string_view b, std::vector<std::pair<u64, std::string_view>>* out) {
    out->clear();
    if (b.size() < 52 || b.substr(0, 4) != std::string_view("\x7f" "ELF", 4) || (b[4] != 1 && b[4] != 2) || (b[5] != 1 && b[5] != 2)) return false;
    const bool wide = b[4] == 2, little = b[5] == 1;
    bool ok = true;
    auto rd = [&](u64 off, int n) -> u64 {
        if (off + static_cast<u64>(n) > b.size()) return ok = false, 0;
        u64 v = 0;
        for (int i = 0; i < n; ++i) {
            const u64 byte = static_cast<u8>(b[off + static_cast<u64>(little ? i : n - 1 - i)]);
            v |= byte << (8 * i);
        }
        return v;
    };
    const u64 phoff = wide ? rd(32, 8) : rd(28, 4);
    const u64 entsize = wide ? rd(54, 2) : rd(42, 2);
    const u64 count = wide ? rd(56, 2) : rd(44, 2);
    if (!ok || entsize < (wide ? 56u : 32u)) return false;
    // (Where the sections with something in them begin in the file. A linker
    // that puts the file's own header in the first segment begins it before
    // the program: an Arduino SAMD sketch's says 0x0, the boot loader's
    // place, and its code is at 0x2000. objcopy goes by the sections too.)
    std::vector<u64> begins;
    const u64 shoff = wide ? rd(40, 8) : rd(32, 4), shsize = wide ? rd(58, 2) : rd(46, 2), shcount = wide ? rd(60, 2) : rd(48, 2);
    if (shoff && shsize >= (wide ? 64u : 40u))
        for (u64 i = 0; i < shcount && ok; ++i) {
            const u64 at = shoff + i * shsize;
            const u64 type = rd(at + 4, 4), flags = wide ? rd(at + 8, 8) : rd(at + 8, 4);
            const u64 offset = wide ? rd(at + 24, 8) : rd(at + 16, 4), size = wide ? rd(at + 32, 8) : rd(at + 20, 4);
            if ((flags & 2) && type != 0 && type != 8 && size) begins.push_back(offset);  // (SHF_ALLOC, not SHT_NOBITS)
        }
    if (!ok) begins.clear(), ok = true;  // (its section table cut off: the segments alone)
    for (u64 i = 0; i < count; ++i) {
        const u64 p = phoff + i * entsize;
        if (rd(p, 4) != 1) continue;  // (PT_LOAD)
        const u64 offset = wide ? rd(p + 8, 8) : rd(p + 4, 4);
        const u64 paddr = wide ? rd(p + 24, 8) : rd(p + 12, 4);
        const u64 filesz = wide ? rd(p + 32, 8) : rd(p + 16, 4);
        if (!ok || offset > b.size() || filesz > b.size() - offset) return false;  // (cut short)
        u64 skip = filesz;
        for (const u64 at : begins)
            if (at >= offset && at - offset < skip) skip = at - offset;
        if (skip == filesz) skip = 0;  // (no section says anything of it)
        if (filesz) out->emplace_back(paddr + skip, b.substr(offset + skip, filesz - skip));
    }
    return ok;
}

u64 flash_hash(std::string_view bytes) {
    u64 h = kFnvStart;
    std::vector<std::pair<u64, std::string_view>> loads;
    if (elf_loads(bytes, &loads)) {
        mix(h, "elf");
        for (const auto& [addr, data] : loads) {
            mix_u64(h, addr);
            mix_u64(h, data.size());
            mix(h, data);
        }
        return h;
    }
    mix(h, bytes);
    return h;
}

FlashFault flash_fault(std::string_view out) {
    // (In this order: probe-rs that times out under reset says that the
    // chip could not be connected to as well.)
    static constexpr std::pair<std::string_view, FlashFault> kSaid[] = {
        {"Ensure the chip's reset pin is connected", FlashFault::kResetWire},  // probe-rs
        {"could not open interface for exclusive access", FlashFault::kBusy},  // probe-rs on a Mac, another program with the probe open
        {"while interfaces are claimed", FlashFault::kBusy},                   // the same
        {"unable to connect to the target", FlashFault::kConnect},             // OpenOCD's init (src/target/target.c)
        {"Cortex-M PARTNO 0x0 is unrecognized", FlashFault::kConnect},         // OpenOCD's cortex_m: the core's port reads as 0, its clock stopped by a program that sleeps
        {"Error connecting DP", FlashFault::kConnect},                         // OpenOCD's adi_v5
        {"init mode failed", FlashFault::kConnect},                            // OpenOCD's hla/st-link
        {"Connecting to the chip was unsuccessful", FlashFault::kConnect},     // probe-rs
        {"The debug probe could not connect", FlashFault::kConnect},           // probe-rs
        {"not recognized. Use 'pyocd list --targets'", FlashFault::kTarget},   // pyOCD 0.47: a chip whose pack it has not
        {"No ACK received", FlashFault::kConnect},                             // pyOCD
        {"No STM32 target found", FlashFault::kConnect},                       // STM32CubeProgrammer
        {"Unable to get core ID", FlashFault::kConnect},                       // STM32CubeProgrammer
        {"Cannot connect to target", FlashFault::kConnect},                    // J-Link Commander
        {"Could not connect to target", FlashFault::kConnect},                 // J-Link, pyOCD
        {"with status SwdApFault", FlashFault::kLink},                         // probe-rs through an ST-LINK
        {"with status SwdDpFault", FlashFault::kLink},
        {"with status SwdApParityError", FlashFault::kLink},
        {"with status SwdDpParityError", FlashFault::kLink},
        {"RAM contents did not match", FlashFault::kLink},                     // probe-rs: its flash algorithm read back
        {"Flash content verification failed", FlashFault::kLink},              // probe-rs
        {"** Verify Failed **", FlashFault::kLink},                            // OpenOCD
    };
    for (const auto& [words, fault] : kSaid)
        if (out.find(words) != std::string_view::npos) return fault;
    // OpenOCD 0.12.0 prints nothing of an ST-LINK it may not claim (stlink_usb.c's
    // "claim interface failed" is a debug line): it ends with no error, and no
    // word of a probe found. (One not plugged in is an "Error: open failed".)
    static constexpr std::string_view kSpoke[] = {"Error", "STLINK", "CMSIS-DAP", "J-Link", "Target voltage", "DPIDR", "tap/device found", "Programming Started"};
    if (out.find("Open On-Chip Debugger") != std::string_view::npos && std::ranges::none_of(kSpoke, [&](std::string_view w) { return out.find(w) != std::string_view::npos; }))
        return FlashFault::kBusy;
    return FlashFault::kNone;
}

std::string_view flash_fault_words(FlashFault f) {
    switch (f) {
        case FlashFault::kConnect:
            return "The probe could not connect to the chip: \"Flash the board, connecting under reset\" (\\hU) holds it in reset while connecting; a locked chip: Board actions\xE2\x80\xA6";
        case FlashFault::kResetWire: return "The probe's reset line did not hold the chip in reset: its RST has to reach the chip's NRST, and some ST-LINK V2 clones only drive it for an STM8";
        case FlashFault::kLink:
            return "The probe reached the chip, but data was lost or changed between them. Flash again; if it goes on, use shorter SWD wires and a second ground wire (a slower clock may not help)";
        case FlashFault::kBusy: return "Another program has the probe: \"Show the devices\" (\\h.) says which";
        case FlashFault::kTarget:
            return "pyOCD does not know this chip: \"pyocd pack install\" with the chip's name, in a terminal, adds it, or flash.device in .blit/run.json gives one of its own names (pyocd list --targets)";
        case FlashFault::kNone: break;
    }
    return {};
}

bool flash_connect_failed(std::string_view out) {
    const FlashFault f = flash_fault(out);
    return f == FlashFault::kConnect || f == FlashFault::kResetWire || f == FlashFault::kBusy;
}

// ---------------------------------------------------------------- sector-aware flashing

namespace {

// Each family's flash as erase sectors, by the start of its chip's name
// (chip_key's; the first that matches): ST's reference manuals' flash
// module organisation tables (RM0433 H742/743/750/753: 128 KB sectors, 8 a
// bank, bank 2 at 0x08100000; RM0455 H7A3/B3: 8 KB; RM0468 H72x/H73x: 128
// KB, one bank; RM0090 F4: 4 x 16 KB, 64 KB, 7 x 128 KB a bank; RM0385 F74x:
// 4 x 32 KB, 128 KB, 256 KB...; RM0431 F72x: 4 x 16 KB, 64 KB, 128 KB...).
// The families of small pages (F0 to G4, L0 to L5, U5, WB, WL, C0, H5)
// as 8 KB, a multiple of each of their pages (128 B to 8 KB) and aligned to
// them; an RP2040's and RP2350's QSPI flash, 4 KB sectors from 0x10000000;
// an nRF5x's, 4 KB pages from 0.
struct SectorLayout {
    std::string_view chip, spans;
};
constexpr SectorLayout kSectorLayouts[] = {
    {"stm32h7a", "0x08000000:256x8K"},
    {"stm32h7b", "0x08000000:256x8K"},
    {"stm32h72", "0x08000000:8x128K"},
    {"stm32h73", "0x08000000:8x128K"},
    {"stm32h7", "0x08000000:16x128K"},
    {"stm32f72", "0x08000000:4x16K,1x64K,3x128K"},
    {"stm32f73", "0x08000000:4x16K,1x64K,3x128K"},
    {"stm32f7", "0x08000000:4x32K,1x128K,7x256K"},
    {"stm32f4", "0x08000000:4x16K,1x64K,7x128K;0x08100000:4x16K,1x64K,7x128K"},
    {"stm32f2", "0x08000000:4x16K,1x64K,7x128K"},
    {"stm32f0", "0x08000000:512x8K"}, {"stm32f1", "0x08000000:512x8K"}, {"stm32f3", "0x08000000:512x8K"}, {"stm32g0", "0x08000000:512x8K"},
    {"stm32g4", "0x08000000:512x8K"}, {"stm32l0", "0x08000000:512x8K"}, {"stm32l1", "0x08000000:512x8K"}, {"stm32l4", "0x08000000:512x8K"},
    {"stm32l5", "0x08000000:512x8K"}, {"stm32u5", "0x08000000:512x8K"}, {"stm32u0", "0x08000000:512x8K"}, {"stm32wb", "0x08000000:512x8K"},
    {"stm32wl", "0x08000000:512x8K"}, {"stm32c0", "0x08000000:512x8K"}, {"stm32h5", "0x08000000:512x8K"},
    {"rp2040", "0x10000000:4096x4K"}, {"rp2350", "0x10000000:8192x4K"},
    {"nrf51", "0x00000000:256x4K"}, {"nrf52", "0x00000000:256x4K"}, {"nrf53", "0x00000000:256x4K"}, {"nrf91", "0x00000000:256x4K"},
};

}  // namespace

bool flash_sectors_parse(std::string_view text, std::vector<FlashSpan>* out) {
    out->clear();
    auto num = [](std::string_view w, u64* v) {
        u64 mul = 1;
        if (!w.empty() && (w.back() == 'K' || w.back() == 'k')) mul = 1024, w.remove_suffix(1);
        else if (!w.empty() && (w.back() == 'M' || w.back() == 'm')) mul = 1 << 20, w.remove_suffix(1);
        if (w.empty()) return false;
        const std::string t(w);
        char* end = nullptr;
        *v = std::strtoull(t.c_str(), &end, 0) * mul;
        return end && *end == 0;
    };
    for (size_t at = 0; at <= text.size();) {
        const size_t semi = std::min(text.find(';', at), text.size());
        std::string_view bank = text.substr(at, semi - at);
        at = semi + 1;
        while (!bank.empty() && bank.front() == ' ') bank.remove_prefix(1);
        while (!bank.empty() && bank.back() == ' ') bank.remove_suffix(1);
        if (bank.empty()) continue;
        const size_t colon = bank.find(':');
        u64 start = 0;
        if (colon == std::string_view::npos || !num(bank.substr(0, colon), &start)) return false;
        for (std::string_view rest = bank.substr(colon + 1); !rest.empty();) {
            const size_t comma = std::min(rest.find(','), rest.size());
            std::string_view one = rest.substr(0, comma);
            rest = comma < rest.size() ? rest.substr(comma + 1) : std::string_view();
            while (!one.empty() && one.front() == ' ') one.remove_prefix(1);
            while (!one.empty() && one.back() == ' ') one.remove_suffix(1);
            const size_t x = one.find('x');
            u64 count = 0, size = 0;
            if (x == std::string_view::npos || !num(one.substr(0, x), &count) || !num(one.substr(x + 1), &size) || !count || !size || count > 1u << 20) return false;
            out->push_back({start, size, static_cast<u32>(count)});
            start += count * size;
        }
    }
    return !out->empty();
}

std::vector<FlashSpan> flash_sectors(const Board& b) {
    std::vector<FlashSpan> out;
    if (!b.flash_sectors.empty()) {
        if (!flash_sectors_parse(b.flash_sectors, &out)) out.clear();
        return out;
    }
    const std::string key = chip_key(b.chip);
    if (key.empty()) return out;
    for (const SectorLayout& l : kSectorLayouts)
        if (key.starts_with(l.chip)) {
            flash_sectors_parse(l.spans, &out);
            break;
        }
    return out;
}

bool flash_sector_tool(std::string_view tool) { return tool == "openocd" || tool == "probe-rs" || tool == "pyocd" || tool == "stm32cubeprogrammer"; }

SectorDiff flash_sector_diff(const FlashContents& was, const FlashContents& now, const std::vector<FlashSpan>& layout) {
    SectorDiff d;
    if (layout.empty()) return d.why = "the chip's flash sectors are not known", d;
    // (Each sector the new image touches, by its start: its size.)
    std::map<u64, u64> touched;
    auto sector_of = [&](u64 addr, u64* start, u64* size) {
        for (const FlashSpan& s : layout)
            if (addr >= s.start && addr - s.start < s.size * s.count) {
                *start = s.start + (addr - s.start) / s.size * s.size, *size = s.size;
                return true;
            }
        return false;
    };
    for (const auto& [addr, bytes] : now) {
        for (u64 a = addr; a < addr + bytes.size();) {
            u64 start = 0, size = 0;
            if (!sector_of(a, &start, &size)) {
                char w[64];
                std::snprintf(w, sizeof w, "0x%08llx is outside the flash's sectors", static_cast<unsigned long long>(a));
                return d.why = w, d;
            }
            touched[start] = size;
            a = start + size;
        }
    }
    // A sector as the image leaves it: its bytes, 0xff where it has none.
    auto fill = [](const FlashContents& image, u64 start, u64 size, bool* any) {
        std::string out(size, '\xff');
        *any = false;
        for (const auto& [addr, bytes] : image) {
            const u64 from = std::max(addr, start), to = std::min(addr + bytes.size(), start + size);
            if (from >= to) continue;
            *any = true;
            out.replace(from - start, to - from, bytes, from - addr, to - from);
        }
        return out;
    };
    for (const auto& [start, size] : touched) {
        bool had = false, has = false;
        const std::string before = fill(was, start, size, &had), after = fill(now, start, size, &has);
        if (had && before == after) {
            ++d.same;
            continue;
        }
        ++d.changed;
        if (!d.runs.empty() && d.runs.back().first + d.runs.back().second.size() == start) d.runs.back().second += after;
        else d.runs.emplace_back(start, after);
    }
    return d;
}

// ---------------------------------------------------------------- a flash's command

std::string dfu_util_device(const Board& board) {
    const Board b = board_by_dfu(board);
    const bool placed = !b.probe_location.empty();  // (by where it is, its serial number not to be trusted: probe_location)
    return (b.probe_usb.empty() ? std::string() : " -d " + sh_word(b.probe_usb)) + (placed ? " -p " + sh_word(b.probe_location) : b.probe.empty() ? std::string() : " -S " + sh_word(b.probe)) + " -a " +
           sh_word(b.flash_alt.empty() ? std::string("0") : b.flash_alt);
}

std::string bootsel_touch(const Board& b, const std::string& picotool) {
    if (!b.touch || b.port.empty()) return {};
    const std::string port = sh_word(b.port);
    return "echo " + sh_word("Resetting into BOOTSEL: " + b.port + " at 1200 baud") + "; { stty -f " + port + " 1200 || stty -F " + port +
           " 1200; } 2>/dev/null; i=0; until " + picotool + " info >/dev/null 2>&1 || [ $i -ge 50 ]; do sleep 0.1; i=$((i+1)); done; ";
}

std::string picotool_device(const Board& b) {
    return (b.probe.empty() || probe_serial(b) == ProbeSerial::kNone ? std::string() : " --ser " + sh_word(b.probe)) + " -f";
}

bool flash_address_ok(std::string_view a) {
    if (a.starts_with("0x") || a.starts_with("0X")) a.remove_prefix(2);
    return !a.empty() && a.size() <= 16 && a.find_first_not_of("0123456789abcdefABCDEF") == std::string_view::npos;
}

FlashPlan flash_plan(const Board& b, const std::string& tool_name, const std::string& program, const FlashImage& image, FlashMode mode) {
    FlashPlan plan;
    plan.tool = tool_name;
    const FlashTool* tool = flash_tool(tool_name);
    if (!tool) return plan.why = "No flash tool called " + tool_name, plan;
    plan.kind = std::string(tool->kind);
    plan.transport = tool->transport;
    const bool fpga = tool->kind == "program";
    if (fpga && mode == FlashMode::kFlash) mode = FlashMode::kSram;
    if (fpga && b.flash_only) mode = FlashMode::kFpgaFlash;
    if (!fpga && mode != FlashMode::kFlash) return plan.why = "The board is not an FPGA's (its flash tool is " + tool_name + ")", plan;
    if (image.parts.empty()) return plan.why = "Nothing to flash", plan;
    // (An address goes into the tool's command or script as it is: a number, whoever wrote it.)
    for (const FlashImage::Part& p : image.parts)
        if (!p.address.empty() && !flash_address_ok(p.address)) return plan.why = "The address of " + p.path + " is not a number: " + p.address + " (flash.address, or ESP-IDF's flasher_args.json)", plan;
    const FlashImage::Part& first = image.parts.front();
    const std::string chip = !b.chip.empty() ? b.chip : image.chip;
    Vars vars;
    std::vector<std::string> script;
    std::string same = tool_name + "|" + b.probe_usb + ":" + b.probe;
    if (tool_name == "esptool") {
        std::string files;
        for (const FlashImage::Part& p : image.parts) {
            if (p.address.empty()) return plan.why = "esptool writes .bin files at their addresses: " + p.path + " has none (flash.address, or the flasher_args.json or flash_args its build writes)", plan;
            files += (files.empty() ? "" : " ") + p.address + " " + sh_word(p.path);
        }
        std::string options;
        for (const std::string& o : image.options) options += (options.empty() ? "" : " ") + sh_word(o);
        vars = {{"chip", word(chip_key(chip))}, {"port", word(b.port)},   {"before", word(image.before)}, {"after", word(image.after)},
                {"stub", image.no_stub ? "--no-stub" : ""}, {"options", options}, {"files", files}};
        same += "|" + chip_key(chip) + "|" + b.port;
    } else if (tool_name == "openocd") {
        const std::string iface = openocd_interface(b);
        if (iface.empty()) return plan.why = "OpenOCD needs the probe's interface: flash.interface, or a probe of a kind it knows", plan;
        const std::string target = !b.flash_target.empty() ? b.flash_target : std::string(look_up(kTarget, chip_key(chip), true));
        if (target.empty()) return plan.why = chip.empty() ? "OpenOCD needs the board's chip, or flash.target" : "OpenOCD has no target script blit knows for " + chip + ": flash.target", plan;
        std::string commands;
        const bool esp = is_esp(chip) || b.probe_kind.starts_with("esp-");
        for (size_t i = 0; i < image.parts.size(); ++i) {
            const FlashImage::Part& p = image.parts[i];
            const bool last = i + 1 == image.parts.size();
            std::string c;
            if (esp) {  // (Espressif's: each file at its address, the last then resetting and leaving)
                c = "program_esp " + tcl_word(p.path) + (p.address.empty() ? "" : " " + p.address) + " verify" + (last ? " reset exit" : "");
            } else {
                if (!last && !image.sectors) return plan.why = "OpenOCD's program writes one file", plan;
                // (Sectors: a program for each run of them, each at its address; the last resets and leaves.)
                c = "program " + tcl_word(p.path) + (p.address.empty() ? "" : " " + p.address) + " verify" + (last ? " reset exit" : "");
            }
            commands += (commands.empty() ? "-c " : " -c ") + sh_word(c);
        }
        vars = {{"interface", word(iface)}, {"transport", word(openocd_transport(b))}, {"adapter", word(openocd_adapter(b))}, {"target", word(target)}, {"wake", word(openocd_wake(b))}, {"program", commands}};
        same += "|" + iface + "|" + target;
    } else if (tool_name == "probe-rs") {
        if (image.parts.size() > 1 && !image.sectors) return plan.why = "probe-rs downloads one file", plan;
        const bool bin = !first.address.empty();
        vars = {{"chip", word(chip)}, {"probe", word(probe_rs_probe(b))}, {"format", bin ? "bin" : ""}, {"address", bin ? word(first.address) : std::string()}, {"image", word(first.path)}};
        same += "|" + chip;
    } else if (tool_name == "jlink") {
        if (image.parts.size() > 1) return plan.why = "J-Link Commander loads one file", plan;
        const std::string device = !b.flash_device.empty() ? b.flash_device : chip;
        if (device.empty()) return plan.why = "J-Link Commander needs the board's chip (its device), or flash.device", plan;
        const Vars lines = {{"device", device}, {"si", str_lower(device).starts_with("gd32vf") ? "JTAG" : "SWD"}, {"speed", "4000"}, {"image", first.path + (first.address.empty() ? "" : " " + first.address)}};
        std::string line;
        for (const std::string_view l : kJLinkScript)
            if (expand(l, lines, &line)) script.push_back(line);
        vars = {{"serial", word(b.probe)}, {"script", "\"$f\""}};
        same += "|" + device;
    } else if (tool_name == "vivado") {
        if (image.parts.size() > 1) return plan.why = "Vivado loads one bitstream", plan;
        const std::string part = !b.flash_device.empty() ? b.flash_device : chip;
        const bool into_flash = mode == FlashMode::kFpgaFlash;
        const std::string cfgmem = into_flash ? vivado_cfgmem(b) : std::string();
        if (into_flash && cfgmem.empty()) return plan.why = "Vivado needs the board's flash part to write its flash: flash.cfgmem, as get_cfgmem_parts names it", plan;
        const Vars lines = {{"target", b.probe.empty() ? "*" : tcl_word("*/" + b.probe + "*")},
                            {"chip", tcl_word(str_lower(part))},
                            {"image", tcl_word(first.path)},
                            {"cfgmem", tcl_word(cfgmem)},
                            {"width", std::to_string(image.spi_width)}};
        std::string line;
        for (const VivadoLine& l : kVivadoScript)
            if (l.when == kBoth || (l.when == kIntoFlash) == into_flash)
                if (expand(l.text, lines, &line)) script.push_back(line);
        vars = {{"script", "\"$f\""}};
        same += "|" + str_lower(part) + (into_flash ? "|" + cfgmem : std::string());
    } else if (tool_name == "picotool") {
        if (image.parts.size() > 1) return plan.why = "picotool loads one file", plan;
        // (An RP2040's boot ROM's serial number names no board. Without
        // --ser picotool takes the one there is.)
        const bool serial = probe_serial(b) != ProbeSerial::kNone;
        vars = {{"image", word(first.path)}, {"address", word(first.address)}, {"serial", serial ? word(b.probe) : std::string()}};
    } else if (tool_name == "uf2") {
        if (image.parts.size() > 1 || !first.path.ends_with(".uf2")) return plan.why = "A UF2 bootloader's volume takes one .uf2", plan;
        if (image.volume.empty()) return plan.why = "No UF2 bootloader's volume to copy " + first.path + " to", plan;
        const size_t slash = first.path.rfind('/');
        const Vars lines = {{"image", sh_word(first.path)},
                            {"volume", sh_word(image.volume)},
                            {"name", sh_word(first.path.substr(slash == std::string::npos ? 0 : slash + 1))},
                            {"flash", std::to_string(image.flash_bytes)}};
        std::string line;
        for (const std::string_view l : kUf2Script)
            if (expand(l, lines, &line)) script.push_back(line);
    } else if (tool_name == "dfu-util") {
        if (image.parts.size() > 1) return plan.why = "dfu-util writes one file", plan;
        if (first.path.ends_with(".elf")) return plan.why = "dfu-util writes a .bin or a .dfu, not " + first.path, plan;
        const bool dfuse = !first.address.empty();
        const Board d = board_by_dfu(b);
        const bool placed = !d.probe_location.empty();  // (by where it is, its serial number not to be trusted: probe_location)
        vars = {{"usb", word(d.probe_usb)}, {"serial", placed ? std::string() : word(d.probe)}, {"path", word(d.probe_location)}, {"alt", word(!b.flash_alt.empty() ? b.flash_alt : std::string("0"))},
                {"address", dfuse ? word(first.address + ":leave") : std::string()}, {"image", word(first.path)}, {"reset", dfuse ? "" : "-R"}};
        same += "|" + b.flash_alt;
    } else if (tool_name == "pyocd") {
        if (image.parts.size() > 1 && !image.sectors) return plan.why = "pyOCD loads one file", plan;
        const std::string target = str_lower(!b.flash_device.empty() ? b.flash_device : chip);
        if (target.empty()) return plan.why = "pyOCD needs the board's chip (its target), or flash.device", plan;
        const bool bin = !first.address.empty();
        vars = {{"target", word(target)}, {"serial", word(probe_serial_bytes(b))}, {"address", bin ? word(first.address) : std::string()}, {"format", bin ? "bin" : ""}, {"image", word(first.path)}};
        if (image.sectors) {  // (each run of sectors as FILE@ADDRESS: pyocd/subcommands/load_cmd.py)
            std::string files;
            for (const FlashImage::Part& p : image.parts) files += (files.empty() ? "" : " ") + word(p.path + "@" + p.address);
            vars = {{"target", word(target)}, {"serial", word(probe_serial_bytes(b))}, {"format", "bin"}, {"image", files}};
        }
        same += "|" + target;
    } else if (tool_name == "stm32cubeprogrammer") {
        if (image.parts.size() > 1 && !image.sectors) return plan.why = "STM32CubeProgrammer writes one file", plan;
        // (Sectors: -w FILE ADDRESS -v for each run, the last's address and -v the table's own.)
        std::string files;
        for (size_t i = 0; i + 1 < image.parts.size(); ++i) files += word(image.parts[i].path) + " " + image.parts[i].address + " -v -w ";
        vars = {{"serial", word(probe_serial_bytes(b))}, {"image", files + word(image.parts.back().path)}, {"address", word(image.parts.back().address)}};
    } else if (tool_name == "iceprog" || tool_name == "ecpprog") {
        if (image.parts.size() > 1) return plan.why = tool_name + " loads one bitstream", plan;
        // (The FTDI chip by its ids and serial number, as libftdi takes it: "s:0x0403:0x6010:SERIAL".)
        std::string device;
        if (b.probe_usb.size() == 9) device = (b.probe.empty() ? "i:0x" : "s:0x") + b.probe_usb.substr(0, 4) + ":0x" + b.probe_usb.substr(5) + (b.probe.empty() ? "" : ":" + b.probe);
        vars = {{"device", word(device)}, {"sram", mode == FlashMode::kFpgaFlash ? "" : "-S"}, {"image", word(first.path)}};
    } else if (tool_name == "icesprog" || tool_name == "tinyprog") {  // (into the flash: they have no other way)
        if (image.parts.size() > 1) return plan.why = tool_name + " loads one bitstream", plan;
        vars = {{"image", word(first.path)}};
        mode = FlashMode::kFpgaFlash;
    } else if (tool_name == "quartus") {
        if (image.parts.size() > 1) return plan.why = "quartus_pgm loads one file", plan;
        std::string file = first.path, how = "p";
        if (mode == FlashMode::kFpgaFlash) {
            // (A MAX 10 has its flash in it, and Quartus makes its .pof beside the .sof; the others' is the serial flash's .jic.)
            if (file.ends_with(".sof") && str_lower(chip).starts_with("10m")) file.replace(file.size() - 4, 4, ".pof");
            if (file.ends_with(".sof")) return plan.why = "quartus_pgm writes the board's flash from a .jic, which quartus_cpf makes of the .sof (Quartus: Convert Programming Files)", plan;
            how = file.ends_with(".jic") ? "ipv" : "pv";
        }
        vars = {{"cable", word(b.flash_cable.empty() ? "1" : b.flash_cable)}, {"operation", sh_word(how + ";" + file + (b.flash_device.empty() ? "" : "@" + b.flash_device))}};
    } else if (tool_name == "pgrcmd") {
        if (image.parts.size() > 1) return plan.why = "pgrcmd runs one chain file (.xcf)", plan;
        vars = {{"xcf", word(first.path)}};
        mode = FlashMode::kSram;  // (what it writes is the .xcf's to say)
    } else if (tool_name == "avrdude") {
        if (image.parts.size() > 1) return plan.why = "avrdude writes one file", plan;
        if (chip.empty()) return plan.why = "avrdude needs the board's chip (its part: ATmega328P)", plan;
        if (!first.address.empty() && first.address.find_first_not_of("0xX") != std::string::npos) return plan.why = "avrdude writes a .bin at the start of the flash: a .hex or an .elf says its addresses", plan;
        const std::string own = avr_programmer(b.probe_usb, chip), programmer = !b.flash_interface.empty() ? b.flash_interface : own;
        if (programmer.empty()) return plan.why = "avrdude needs the programmer: flash.interface (arduino for an Uno's boot loader, wiring a Mega's; avrdude -c ? lists them), or one chosen as the board's probe", plan;
        // (On USB by its serial number, Microchip's; else on the board's port.)
        const bool usb = !own.empty();
        const std::string port = usb ? (b.probe.empty() || !(b.probe_usb.starts_with("03eb:") || b.probe_usb.starts_with("04d8:")) ? std::string() : "usb:" + b.probe) : b.port;
        if (!usb && port.empty()) return plan.why = "avrdude needs the board's serial port (serial.port: \"Choose the probe\xE2\x80\xA6\" writes it)", plan;
        const std::string_view format = first.path.ends_with(".elf") ? "e" : first.path.ends_with(".hex") ? "i" : "r";
        vars = {{"part", word(chip)}, {"programmer", word(programmer)}, {"port", word(port)}, {"baud", word(b.flash_baud)},
                {"touch", programmer == "avr109" || programmer == "jtag2updi" ? "-r" : ""}, {"keep", programmer == "arduino" || programmer == "wiring" ? "-D" : ""},
                {"write", word("flash:w:" + first.path + ":" + std::string(format))}};
        same += "|" + str_lower(chip) + "|" + programmer + "|" + port;
    } else if (tool_name == "bossac") {
        if (image.parts.size() > 1) return plan.why = "bossac writes one file", plan;
        if (b.port.empty()) return plan.why = "bossac needs the board's serial port (serial.port: \"Choose the probe\xE2\x80\xA6\" writes it)", plan;
        // (The place in the flash, where the chip has it elsewhere than at 0.)
        const std::string key = chip_key(chip);
        const u64 flash_at = key.starts_with("atsam3x") ? 0x80000 : key.starts_with("atsam4") || key.starts_with("atsame7") ? 0x400000 : 0;
        const u64 at = first.address.empty() ? flash_at : std::strtoull(first.address.c_str(), nullptr, 16);
        // (bossac speaks to a SAMD's boot loader, which is at the flash's start: BOSSA 1.9.1 would write over it.)
        const bool loader_first = !flash_at && key.starts_with("atsam");
        if (loader_first && at == 0)
            return plan.why = first.path + (first.address.empty() ? " says no address: the board's flash.address says where the program goes, past the boot loader (0x2000 on a SAMD21, 0x4000 on a SAMD51)"
                                                                  : " begins at the flash's start, where the boot loader bossac speaks to is: build it for after the boot loader, or write it with a probe"), plan;
        if (at < flash_at) return plan.why = first.path + " does not begin in the flash of " + chip, plan;
        char offset[24];
        std::snprintf(offset, sizeof offset, "0x%llx", static_cast<unsigned long long>(at - flash_at));
        vars = {{"port", word(b.port)}, {"boot", flash_at ? "-b" : ""}, {"offset", at > flash_at ? std::string(offset) : std::string()}, {"image", word(first.path)}};
        same += "|" + b.port;
    } else if (tool_name == "teensy_loader_cli") {
        if (image.parts.size() > 1 || !first.path.ends_with(".hex")) return plan.why = "teensy_loader_cli writes one .hex", plan;
        if (b.flash_device.empty()) return plan.why = "teensy_loader_cli needs to know which Teensy: flash.device (TEENSY41, TEENSY40, TEENSY36, TEENSY32, TEENSYLC)", plan;
        vars = {{"mcu", word(b.flash_device)}, {"image", word(first.path)}};
        same += "|" + b.flash_device;
    } else if (tool_name == "wlink" || tool_name == "wchisp") {
        if (image.parts.size() > 1) return plan.why = tool_name + " writes one file", plan;
        vars = {{"probe", b.probe_usb.empty() || b.probe.empty() ? std::string() : word(b.probe_usb + ":" + b.probe)}, {"address", word(first.address)}, {"image", word(first.path)}};
    } else if (tool_name == "mspdebug") {
        if (image.parts.size() > 1) return plan.why = "mspdebug writes one file", plan;
        const std::string driver = mspdebug_driver(b, false), named = first.path.find(' ') == std::string::npos ? first.path : "\"" + first.path + "\"";
        vars = {{"driver", word(driver)}, {"serial", driver == "tilib" ? std::string() : word(b.probe)}, {"prog", word("prog " + named)}, {"verify", word("verify " + named)}};
        same += "|" + driver;
    } else if (tool_name == "west") {
        if (b.west.build.empty()) return plan.why = "west needs the build to flash: the board's west.build, its build folder", plan;
        const std::string runner = zephyr_runner_for(b, false);
        vars = {{"dir", word(b.west.build)}, {"runner", word(runner)}, {"probe", zephyr_probe_words(runner, b)}};
        same += "|" + b.west.build + "|" + runner;
    } else if (tool_name == "xsdb") {
        if (mode == FlashMode::kFpgaFlash) return plan.why = "xsdb programs the FPGA only until its power goes: Vivado or openFPGALoader writes its flash", plan;
        vars = {{"image", word(first.path)}};
    } else if (fpga) {
        if (image.parts.size() > 1) return plan.why = "openFPGALoader loads one bitstream", plan;
        const std::string cable = b.flash_board.empty() ? ofl_cable_for(b) : std::string();
        if (b.flash_board.empty() && cable.empty()) return plan.why = "openFPGALoader needs the board (flash.board) or its cable (flash.cable)", plan;
        std::string ids;
        if (b.flash_usb.size() == 9) ids = "--vid " + sh_word("0x" + b.flash_usb.substr(0, 4)) + " --pid " + sh_word("0x" + b.flash_usb.substr(5));
        const bool dfu = cable == "dfu";  // (a bootloader's: no cable of openFPGALoader's, but a way of its own)
        vars = {{"board", word(b.flash_board)}, {"cable", dfu ? std::string() : word(cable)}, {"dfu", dfu ? "--dfu --altsetting " + sh_word(b.flash_alt.empty() ? "0" : b.flash_alt) : std::string()}, {"ids", ids}, {"serial", word(b.probe)}, {"write", mode == FlashMode::kFpgaFlash ? "-f --verify" : ""}, {"image", word(first.path)}};
        same += "|" + b.flash_board + "|" + cable;
    }
    same += mode == FlashMode::kFpgaFlash ? "|flash" : mode == FlashMode::kSram ? "|sram" : "";
    plan.target = same;
    // (The probe alone: two configurations that flash through it write the
    // one chip, whatever their images. An ST-LINK V2 clone's serial number
    // changes at each plug: where it is, then.)
    plan.device = b.probe_usb + ":" + (b.probe_location.empty() ? b.probe : "@" + b.probe_location);
    if (b.probe_usb.empty() && b.probe.empty() && b.probe_location.empty()) plan.device = !b.port.empty() ? "port " + b.port : !image.volume.empty() ? "volume " + image.volume : std::string();
    for (const FlashImage::Part& p : image.parts) same += "|" + p.address + " " + p.path;
    plan.same = std::move(same);
    // The command line: the program by its path, then the parts that have what they name.
    std::string cmd = sh_word(program), part;
    for (const std::string_view p : tool->parts)
        if (!p.empty() && expand(p, vars, &part) && !part.empty()) cmd += " " + part;
    if (tool_name == "probe-rs" && image.sectors && image.parts.size() > 1) {  // (a download for each run of sectors, one after another)
        cmd.clear();
        for (const FlashImage::Part& p : image.parts) {
            vars = {{"chip", word(chip)}, {"probe", word(probe_rs_probe(b))}, {"format", "bin"}, {"address", word(p.address)}, {"image", word(p.path)}};
            std::string one = sh_word(program);
            for (const std::string_view q : tool->parts)
                if (!q.empty() && expand(q, vars, &part) && !part.empty()) one += " " + part;
            cmd += (cmd.empty() ? "" : " && ") + one;
        }
    }
    // Connecting under reset (a board whose firmware sleeps, turns the
    // debug pins into GPIO or faults at once): the reset line held while the
    // probe connects, each tool as it says so. J-Link Commander's and the
    // others' have no such word here.
    if (b.under_reset) {
        auto put = [&](std::string_view after, std::string_view what) {
            for (size_t at = cmd.find(after); at != std::string::npos; at = cmd.find(after, at + after.size() + what.size()))
                cmd.insert(at + after.size(), what);
        };
        if (tool_name == "openocd") put(" -f " + sh_word(!b.flash_target.empty() ? b.flash_target : std::string(look_up(kTarget, chip_key(chip), true))), " -c 'reset_config srst_only srst_nogate connect_assert_srst'");
        else if (tool_name == "probe-rs") put(" --non-interactive", " --connect-under-reset");
        else if (tool_name == "pyocd") put(" load -W", " --connect under-reset");
        else if (tool_name == "stm32cubeprogrammer") put(" -c port=SWD", " mode=UR");
        else return plan.why = "Connecting under reset is had through OpenOCD, probe-rs, pyOCD and STM32CubeProgrammer, not " + tool_name, plan;
    }
    if (tool_name == "uf2") {  // (the copy is the shell's own: its lines, run as they are)
        cmd.clear();
        for (const std::string& l : script) cmd += (cmd.empty() ? "" : "\n") + l;
        script.clear();
    } else if (tool_name == "picotool") {
        // (Firmware picotool cannot reset, Arduino's cores' (their boards'
        // manifests say use_1200bps_touch): its USB serial port opened and
        // closed at 1200 baud, which they take as "into the boot ROM", as
        // Arduino's and PlatformIO's uploads do; stty sets the speed, -f on
        // macOS, -F on Linux. Then the boot ROM waited for, 5 s at most.)
        cmd = bootsel_touch(b, sh_word(program)) + cmd;
    } else if (tool_name == "pgrcmd") {  // (its return code, which says what went wrong, in words)
        cmd += "; s=$?; case $s in";
        for (const auto& [status, words] : kPgrcmdCodes) cmd += " " + std::to_string(status) + ") echo " + sh_word("pgrcmd: " + std::string(words) + " (return code " + std::to_string(status - 256) + ")") + ";;";
        cmd += " esac; exit $s";
    }
    if (tool_name == "teensy_loader_cli") cmd = "echo 'Press the button on the Teensy: it starts its boot loader'; " + cmd;
    if (tool_name == "west" && !b.west.base.empty()) cmd = "ZEPHYR_BASE=" + sh_word(b.west.base) + " " + cmd;  // (in no workspace: whose Zephyr)
    plan.shown = cmd;
    if (!script.empty()) {  // (J-Link's command file, Vivado's Tcl, made for the run and gone after, with what was written beside it: Vivado's .mcs and .prm)
        std::string lines;
        for (const std::string& l : script) lines += " " + sh_word(l);
        // (A subshell: its exit ends it alone, and the pipe's redirections below are all of its.)
        cmd = "(f=$(mktemp) && printf '%s\\n'" + lines + " >\"$f\" && " + cmd + "; s=$?; rm -f \"$f\" \"$f.mcs\" \"$f.prm\"; exit $s)";
    }
    if (plan.transport == kPipe)  // (its output and errors through a pipe, and its exit status kept)
        cmd = "exec 3>&1; s=$( { { " + cmd + " 2>&1 3>&- 4>&-; echo $? >&4; } | cat >&3; } 4>&1 ); exit $s";
    plan.command = std::move(cmd);
    return plan;
}

FlashCheck flash_check(const Board& b, const std::string& tool, const std::string& program, const FlashContents& image) {
    FlashCheck c;
    // (The image's lowest 16 bytes: an Arm's stack and reset, NMI and
    // HardFault handlers, which an erased chip (0xff) and any other image
    // differ in.)
    const std::pair<u64, std::string>* first = nullptr;
    for (const auto& part : image)
        if (!part.second.empty() && (!first || part.first < first->first)) first = &part;
    if (!first || first->second.size() < 16 || first->first % 4 || program.empty()) return c;
    char at[24];
    std::snprintf(at, sizeof at, "0x%08llx", static_cast<unsigned long long>(first->first));
    for (size_t w = 0; w < 4; ++w) {
        u32 v = 0;
        for (size_t i = 4; i-- > 0;) v = v << 8 | static_cast<u8>(first->second[w * 4 + i]);
        char hex[16];
        std::snprintf(hex, sizeof hex, "%08x", v);
        c.expect += hex;
    }
    const std::string chip = b.chip;
    if (tool == "probe-rs" && !chip.empty()) {
        c.command = sh_word(program) + " read --chip " + sh_word(chip) + (probe_rs_probe(b).empty() ? std::string() : " --probe " + sh_word(probe_rs_probe(b))) + " --non-interactive b32 " + at + " 4";
    } else if (tool == "openocd" && !is_esp(chip) && !b.probe_kind.starts_with("esp-")) {
        const std::string board = openocd_line(b);
        if (board.empty()) return c;
        // (Its words go to its standard error.)
        c.command = sh_word(program) + board + " -c init -c " + sh_word("mdw " + std::string(at) + " 4") + " -c exit 2>&1";
    } else if (tool == "stm32cubeprogrammer") {
        c.command = sh_word(program) + " -c port=SWD" + (b.probe.empty() ? std::string() : " sn=" + sh_word(probe_serial_bytes(b))) + " -r32 " + at + " 16";
    } else if (tool == "pyocd") {
        const std::string target = str_lower(!b.flash_device.empty() ? b.flash_device : chip);
        if (target.empty()) return c;
        c.command = sh_word(program) + " cmd -t " + sh_word(target) + (b.probe.empty() ? std::string() : " -u " + sh_word(probe_serial_bytes(b))) + " -c " + sh_word("read32 " + std::string(at) + " 16");
    }
    if (c.command.empty()) c.expect.clear();
    return c;
}

std::string flash_read_words(std::string_view out) {
    auto hex = [](std::string_view t) { return !t.empty() && std::ranges::all_of(t, [](char ch) { return std::isxdigit(static_cast<unsigned char>(ch)) != 0; }); };
    auto unprefixed = [](std::string_view t) { return t.starts_with("0x") || t.starts_with("0X") ? t.substr(2) : t; };
    std::string words;
    for (size_t at = 0; at < out.size();) {
        size_t nl = out.find('\n', at);
        if (nl == std::string_view::npos) nl = out.size();
        std::string_view l = out.substr(at, nl - at);
        at = nl + 1;
        // ("ADDRESS: words", OpenOCD's, pyOCD's and STM32CubeProgrammer's
        // ("0x08000000 : ..."); or a line of words alone, probe-rs's.)
        const size_t colon = l.find(':');
        bool all = colon == std::string_view::npos;
        if (!all) {
            std::string_view a = l.substr(0, colon);
            while (!a.empty() && (a.front() == ' ' || a.front() == '\t')) a.remove_prefix(1);
            while (!a.empty() && (a.back() == ' ' || a.back() == '\t')) a.remove_suffix(1);
            if (!hex(unprefixed(a))) continue;
            l = l.substr(colon + 1);
        }
        std::string line;
        bool other = false;
        for (size_t i = 0; i < l.size();) {
            while (i < l.size() && (l[i] == ' ' || l[i] == '\t' || l[i] == '\r')) ++i;
            const size_t start = i;
            while (i < l.size() && l[i] != ' ' && l[i] != '\t' && l[i] != '\r') ++i;
            if (start == i) break;
            const std::string_view t = unprefixed(l.substr(start, i - start));
            if (t.size() != 8 || !hex(t)) {
                other = true;
                break;  // (pyOCD's characters after the words)
            }
            line += t;
        }
        if (all && other) continue;  // (a line of other words: a tool's log)
        for (char& ch : line) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        words += line;
    }
    return words;
}

int bitstream_spi_width(std::string_view b) {
    // (Big-endian words after the sync word 0xAA995566: a type 1 write of
    // one word to register 0x1F is 0x3003E001, the word itself next.
    // Vivado 2026.2 wrote 0x13B for SPI_BUSWIDTH 2 and 0x26B for 4, the
    // read command after it, and none for 1; looked for before the frames.)
    const size_t sync = b.substr(0, 4096).find(std::string_view("\xAA\x99\x55\x66", 4));
    if (sync == std::string_view::npos) return 1;
    auto word = [&](size_t at) {
        u32 v = 0;
        for (size_t i = 0; i < 4; ++i) v = v << 8 | static_cast<u8>(b[at + i]);
        return v;
    };
    for (size_t at = sync + 4, n = 0; at + 8 <= b.size() && n < 64; at += 4, ++n) {
        if (word(at) != 0x3003E001u) continue;
        const u32 width = word(at + 4) >> 8 & 3;
        return width == 1 ? 2 : width == 2 ? 4 : 1;
    }
    return 1;
}

std::string vivado_cfgmem(const Board& b) {
    if (!b.flash_cfgmem.empty()) return b.flash_cfgmem;
    return std::string(look_up(kCfgmem, b.flash_board));
}

std::string newest_made(const std::string& root, const std::vector<std::string>& kinds) {
    const std::vector<std::string> made = built_under(root, kinds, 5, 1000);
    for (const std::string& k : kinds)
        for (const std::string& p : made)
            if (p.ends_with(k)) return p.substr(root.size() + 1);
    return {};
}

std::string vivado_installed(const std::string& there) { return amd_installed(there, "vivado"); }

std::string amd_installed(const std::string& there, std::string_view program) {
    std::vector<std::string> homes;
    if (const char* e = std::getenv("BLIT_VIVADO_HOMES"); e && *e) {
        for (std::string_view l = e; !l.empty();) {
            const size_t colon = l.find(':');
            if (!l.substr(0, colon).empty()) homes.emplace_back(l.substr(0, colon));
            l = colon == std::string_view::npos ? std::string_view{} : l.substr(colon + 1);
        }
    } else {
        for (const std::string_view h : amd_folders()) homes.emplace_back(h);
        if (const char* own = std::getenv("HOME"); there.empty() && own && *own) homes.push_back(std::string(own) + "/Xilinx");  // (another machine's: not known here)
    }
    std::string best, best_v;
    auto consider = [&](const std::string& path, const std::string& v) {
        if (amd_version_compare(v, best_v) > 0 && fs_kind(there + path) == 1) best = path, best_v = v;
    };
    for (const std::string& h : homes) {
        for (const FsEntry& e : fs_list(there + h)) {
            if (!e.dir) continue;
            if (amd_version(e.name)) {
                for (const std::string_view bin : amd_bins()) consider(h + "/" + e.name + "/" + std::string(bin) + "/" + std::string(program), e.name);
                continue;
            }
            for (const std::string_view bin : amd_bins()) {
                if (!bin.starts_with(e.name + "/")) continue;
                for (const FsEntry& w : fs_list(there + h + "/" + e.name))
                    if (w.dir && amd_version(w.name)) consider(h + "/" + e.name + "/" + w.name + std::string(bin.substr(e.name.size())) + "/" + std::string(program), w.name);
            }
        }
    }
    return best;
}

std::vector<Uf2Volume> uf2_volumes(const std::string& there, std::string* closed) {
    // (Where they are mounted: macOS's /Volumes; udisks2's /run/media/USER
    // or /media/USER, and /media itself.)
    std::vector<std::string> dirs;
    if (const char* e = std::getenv("BLIT_UF2_VOLUMES"); e && *e) {
        for (std::string_view l = e; !l.empty();) {
            const size_t colon = l.find(':');
            if (!l.substr(0, colon).empty()) dirs.emplace_back(l.substr(0, colon));
            l = colon == std::string_view::npos ? std::string_view{} : l.substr(colon + 1);
        }
    } else {
        dirs = {"/Volumes", "/media"};
        for (const char* users : {"/media", "/run/media"})
            for (const FsEntry& u : fs_list(there + users))
                if (u.dir) dirs.push_back(std::string(users) + "/" + u.name);
    }
    std::vector<Uf2Volume> out;
    for (const std::string& d : dirs)
        for (const FsEntry& e : fs_list(there + d)) {
            if (!e.dir) continue;
            // INFO_UF2.TXT, its first line the bootloader's name and version
            // ("UF2 Bootloader v3.0"; "TinyUF2 Bootloader 0.18.2" on an
            // ESP32-S3), and a "Board-ID: " line. As the RP2 boot ROMs write it:
            // "Model: Raspberry Pi RP2", "Board-ID: RPI-RP2" (RP2040 b2,
            // bootrom/info_uf2.txt); the RP2350's "Board-ID: " is its OTP's,
            // "RP2350" unless a board's maker wrote another (A4,
            // src/nsboot/info_uf2_txt.h).
            const std::string path = d + "/" + e.name;
            std::string text;
            if (closed && there.empty() && (e.name == "RPI-RP2" || e.name == "RP2350")) {
                const int fd = ::open((path + "/INFO_UF2.TXT").c_str(), O_RDONLY | O_CLOEXEC);
                const int no = errno;
                if (fd >= 0) ::close(fd);
                else if (no == EPERM || no == EACCES) *closed = path + " is mounted, but blit may not read it (" + std::strerror(no) + ")";
#ifdef __APPLE__
                if (fd < 0 && no == EPERM) *closed += ": allow it Removable Volumes in System Settings, Privacy & Security, Files & Folders";
#endif
            }
            if (!fs_read(there + path + "/INFO_UF2.TXT", &text, 4096) || !text.substr(0, text.find('\n')).contains("UF2 Bootloader")) continue;
            Uf2Volume v{path, {}, false};
            if (const size_t at = text.find("\nBoard-ID: "); at != std::string::npos) v.board = text.substr(at + 11, text.find_first_of("\r\n", at + 11) - at - 11);
            v.rp2 = v.board == "RPI-RP2" || v.board.starts_with("RP2350");
            out.push_back(std::move(v));
        }
    return out;
}

std::string uf2_refused(std::string_view b, std::string_view board, u64* flash_bytes) {
    // A UF2 is 512-byte blocks, each with its magic numbers at 0, 4 and 508,
    // its flags at 8 and (with flag 0x2000) its family at 28 (Microsoft's
    // UF2 specification). The RP2040's boot ROM writes only blocks of its
    // family, 0xe48bff56 (b2, bootrom/virtual_disk.c lines 443-445); the
    // RP2350's takes others' too, as its partitions say; another bootloader
    // knows its own families, and leaves the rest. A block's payload's
    // size is at 16; flag 0x1 marks one that is not for the flash.
    auto u32_at = [&](size_t at) {
        u32 v = 0;
        for (int i = 3; i >= 0; --i) v = v << 8 | static_cast<u8>(b[at + static_cast<size_t>(i)]);
        return v;
    };
    if (b.empty() || b.size() % 512 != 0) return "not a UF2 (its size is not whole 512-byte blocks)";
    bool rp2040 = false;
    u64 into = 0;
    for (size_t at = 0; at < b.size(); at += 512) {
        if (u32_at(at) != 0x0A324655 || u32_at(at + 4) != 0x9E5D5157 || u32_at(at + 508) != 0x0AB16F30) return "not a UF2 (a block's magic numbers are wrong)";
        const u32 flags = u32_at(at + 8);
        const bool ours = (flags & 0x2000) && u32_at(at + 28) == 0xe48bff56;
        rp2040 = rp2040 || ours;
        if (!(flags & 0x1) && (ours || board != "RPI-RP2")) into += std::min<u32>(u32_at(at + 16), 476);
    }
    if (board == "RPI-RP2" && !rp2040) return "not for the RP2040 (no block of it is of the RP2040's family, 0xe48bff56)";
    if (flash_bytes) *flash_bytes = into;
    return {};
}

std::string pico_platform(std::string_view cache) {
    // (CMakeCache.txt's lines: "PICO_SDK_PATH:PATH=...", "PICO_PLATFORM:STRING=rp2040";
    // without PICO_PLATFORM, the SDK's default, rp2040: pico-sdk 2.3.1
    // cmake/pico_pre_load_platform.cmake lines 38-47.)
    std::string platform;
    bool sdk = false;
    for (size_t at = 0; at < cache.size();) {
        const size_t nl = std::min(cache.find('\n', at), cache.size());
        const std::string_view line = cache.substr(at, nl - at);
        at = nl + 1;
        if (line.starts_with("PICO_SDK_PATH:")) sdk = true;
        if (line.starts_with("PICO_PLATFORM:"))
            if (const size_t eq = line.find('='); eq != std::string_view::npos) platform = std::string(line.substr(eq + 1));
    }
    if (!sdk) return {};
    while (!platform.empty() && (platform.back() == '\r' || platform.back() == ' ')) platform.pop_back();
    return platform.empty() ? std::string("rp2040") : platform;
}

std::string ofl_ftdi_cable(std::string_view usb, bool digilent) {
    for (const FtdiCable& c : kFtdiCables)
        if (usb == c.usb) return std::string(digilent && !c.digilent.empty() ? c.digilent : c.plain);
    return {};
}

}  // namespace blit

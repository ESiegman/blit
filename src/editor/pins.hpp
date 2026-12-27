#pragma once
// An FPGA design's pins (native-fpga.md 10): what its constraint files set
// for each top-level port (XDC and SDC through a small Tcl reader, the
// dictionary form included; nextpnr's PCF; Lattice's LPF and Radiant's
// PDC; Gowin's CST; Quartus's QSF), a part's package (prjxray-db's
// package_pins.csv, or what Vivado's get_package_pins said), where a ball
// is on a BGA's grid, the checks (a name no port has, a port with no pin,
// two ports on one pin, a pin the package has not or that is not a user
// I/O, two bank voltages in one bank), and the line that assigns a pin.
// Knows no window.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "tclread.hpp"

namespace blit {

// One setting a constraint line makes: of the ports `name` matches (a
// name, "led[0]", or a pattern with * and ?), `prop` ("pin", "iostd",
// "drive", "slew") is `value`.
struct PinSetting {
    std::string name, prop, value;
    std::string file;
    u32 line = 0;  // from 1
};

// The same for a VHDL design's ports, whose names blit has in lower case
// (vhdlindex.cpp): `[get_ports RsRx]` is of the entity's port RsRx, rsrx here.
void pins_of_vhdl(std::vector<PinSetting>* settings);

// A constraint file that is not Tcl as its statements' words, quotes taken
// off: a line each (PCF), or each ended by ; (LPF, CST).
std::vector<TclCmd> pins_statements(std::string_view text, bool semicolons);
// Whether blit reads a file as constraints, by its name.
bool pins_constraint_file(std::string_view path);
// Of a project's constraint files, `files`, the project's own: not those of
// Vivado's IP, whose ports are the core's (in the folder of the IP's .xci,
// one of `cores`, NAME/NAME.xci as Vivado makes them; and any *_ooc.xdc,
// which only the core's own synthesis reads).
bool pins_core_file(std::string_view path);
std::vector<std::string> pins_project_files(std::vector<std::string> files, const std::vector<std::string>& cores);
// The settings a constraint file's text makes (`path` says its kind).
std::vector<PinSetting> pins_read(std::string_view path, std::string_view text);

// The clocks an XDC or SDC makes with create_clock: each one's name (-name,
// else the first port or net it is on), and its period in ns (0: not a
// number as written).
struct PinClock {
    std::string name;
    double period = 0;
};
std::vector<PinClock> pins_clocks(std::string_view text);

// A top-level port's bit: its name as the constraints write it ("led[3]", or "clk").
struct PinPort {
    std::string name, dir;  // dir: "input", "output", "inout"
};
// A port of `width` bits from msb to lsb, as its bits (a port declared with no range: itself).
std::vector<PinPort> pins_bits(const std::string& name, const std::string& dir, bool ranged, i32 msb, i32 lsb);

bool pins_match(std::string_view pattern, std::string_view name);  // * and ? as Tcl's string match has them

// A package's pin: its name ("W5"), bank ("34"; "" none), and what it is
// ("IO_L5N_T0_34", "VCCO_34", "GND").
struct PackagePin {
    std::string pin, bank, function;
    bool user() const;  // a user I/O
};
// prjxray-db's package_pins.csv (pin,bank,site,tile,pin_function), or the same written by blit from Vivado.
std::vector<PackagePin> pins_package_csv(std::string_view text);
// Where prjxray-db keeps a 7-series part's package_pins.csv, under its
// top ("artix7/xc7a35tcpg236-1/package_pins.csv"): the part's own, then the
// same device and package in speed grades -1, -2 and -3 (a package's pins
// are the same in every grade, and prjxray-db has a grade or two of each).
// None for a part that is not 7-series (prjxray-db has no other).
std::vector<std::string> pins_prjxray_paths(std::string_view part);

// A BGA ball's row and column (from 0): "A1" is 0, 0; rows go A B C D E F G
// H J K L M N P R T U V W Y, then AA AB ...: I, O, Q, S, X and Z are not used.
bool pins_ball(std::string_view pin, u32* row, u32* col);
std::string pins_row_name(u32 row);

// The voltage an I/O standard needs of its bank (LVCMOS33: 3.3), or 0 if not known.
double pins_voltage(std::string_view iostd);

// What each port bit is set to, from the settings in order (a later one wins).
struct PinRow {
    PinPort port;
    std::string pin, iostd, drive, slew, bank, function;
    std::string file;  // where its pin was set (else its I/O standard)
    u32 line = 0;
};
std::vector<PinRow> pins_rows(const std::vector<PinPort>& ports, const std::vector<PinSetting>& settings, const std::vector<PackagePin>& package);

struct PinProblem {
    std::string file;  // (empty: the design's, no line)
    u32 line = 0;
    bool warning = false;
    std::string message;
};
std::vector<PinProblem> pins_check(const std::string& top, const std::vector<PinRow>& rows, const std::vector<PinSetting>& settings, const std::vector<PackagePin>& package);

// The edit that puts `port` on `pin` in a constraint file of that kind:
// the line (from 1) whose text is to be `text` instead, or 0 to add `text`
// as a line at the end.
struct PinEdit {
    u32 line = 0;
    std::string text;
};
PinEdit pins_assign(std::string_view path, std::string_view file_text, const std::string& port, const std::string& pin);

}  // namespace blit

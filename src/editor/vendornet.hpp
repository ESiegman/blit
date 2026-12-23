#pragma once
// The netlist a vendor's tool made of an FPGA design (after synthesis, or
// after routing), read into the one form blit has for a netlist
// (netlist.hpp), whatever wrote it. A form of file is a row of
// vendor_netlists():
//   - EDIF (vendornetedif.cpp): Vivado's write_edif, and the one inside a
//     checkpoint; Synplify's .edi and .edf for Diamond and others;
//   - structural Verilog (vendornetverilog.cpp): Radiant's and Diamond's
//     _prim.v, .vm and .vo, Vivado's write_verilog, Quartus's .vqm and .vo,
//     Gowin's .vg, yosys's write_verilog;
//   - yosys's own JSON.
// A Vivado checkpoint (.dcp) is a zip with an EDIF netlist in it, where
// Vivado has not encrypted that; Vivado itself reads any (vendor_vivado_tcl).
// vendor_finish() then makes them alike: constants told from the cells that
// drive them (GND, VLO), a primitive's pins that no file declares told in
// from out, the top found. Knows no window.
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common.hpp"
#include "netlist.hpp"

namespace blit {

struct VendorNetlist {
    std::string_view name;                      // "EDIF"
    std::vector<std::string_view> extensions;   // of the files it may be in
    bool (*is)(std::string_view path, std::string_view head);  // (by the file's name and its first 64 KB)
    bool (*read)(std::string_view text, Netlist* out, std::string* why);
};
const std::vector<VendorNetlist>& vendor_netlists();

// Whether a file's name is one a netlist may have (a checkpoint's too), and
// whether the file is one, by its name and its start.
bool vendor_netlist_name(std::string_view path);
bool vendor_netlist_file(std::string_view path, std::string_view head);

// A file's bytes as a netlist. False with *why; *closed where it is a
// checkpoint only its own tool can read.
bool vendor_netlist_read(std::string bytes, std::string_view path, Netlist* out, std::string* why, bool* closed = nullptr);

// Alike whatever they came from: see above. `known` pins of a primitive have
// a direction already (NlConn::dir), the rest are in `unsure`, a cell and
// its pin's place in its conns, by module.
struct VendorUnsure {
    u32 module = 0, cell = 0, conn = 0;
};
void vendor_finish(Netlist* nl, const std::vector<VendorUnsure>& unsure);

// The Tcl that has Vivado write its open design: it makes the command
// `blit_netlist FILE.edf`, which writes that and FILE.places, each cell's
// place in the sources (which an EDIF netlist does not have).
std::string_view vendor_vivado_tcl();
// FILE.places read: a cell's full name to "file:line" (as NlCell::src).
std::unordered_map<std::string, std::string> vendor_places(std::string_view text);

// The readers (vendornetedif.cpp, vendornetverilog.cpp).
bool vendor_read_edif(std::string_view text, Netlist* out, std::string* why);
bool vendor_read_verilog(std::string_view text, Netlist* out, std::string* why);

}  // namespace blit

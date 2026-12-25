#pragma once
// Register maps (appsv.cpp shows them as a table): an IP-XACT component's
// memory maps (1685-2009's spirit: and 2014/2022's ipxact: alike: address
// blocks, register files, registers, fields, with their offsets, sizes,
// access and resets), or a SystemRDL file, the part of it that says where
// registers are (addrmap, regfile, reg and field, as definitions or
// anonymous, instances with @ offsets, += strides and arrays, field
// positions [msb:lsb] or [width], resets, sw/hw access, onwrite and onread,
// regwidth, name and desc, default properties). Made into a SystemVerilog
// package of UVM register classes (uvm_reg and uvm_reg_block), or a C
// header of offsets, shifts, masks and resets. Knows no window.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct RegField {
    std::string name, access, desc;  // access: RW RO WO W1C RC W1 ...
    u32 lsb = 0, width = 1;
    u64 reset = 0;
    bool has_reset = false;
};

struct Reg {
    std::string name;  // its path in the map under the block: "ctrl", "rf.status", "chan[2]"
    std::string access, desc;
    u64 offset = 0;  // from its block's base
    u32 width = 32;  // in bits
    u64 reset = 0;   // the fields' resets put together (or the register's own)
    std::vector<RegField> fields;
    u32 line = 0;  // where it is in the file (from 1; 0 not known)
    u32 from = 0;  // (and where its description starts, if that is before its name: SystemRDL's "reg { ... } ctrl;")
};

struct RegBlock {
    std::string name;
    u64 base = 0;
    std::vector<Reg> regs;  // by offset
};

struct RegMap {
    std::string name;  // the component's or the top addrmap's
    std::vector<RegBlock> blocks;
};

// A file read, by what it is (an .xml IP-XACT, else SystemRDL); false and why.
bool reg_read(std::string_view path, std::string_view text, RegMap* out, std::string* why);
bool reg_read_ipxact(std::string_view text, RegMap* out, std::string* why);
bool reg_read_rdl(std::string_view text, RegMap* out, std::string* why);

// The map as a SystemVerilog package (NAME_ral_pkg: a uvm_reg class per
// register, a uvm_reg_block per block, a top block holding them), and as
// a C header.
std::string reg_sv_package(const RegMap& m);
std::string reg_c_header(const RegMap& m);

// The register names a signal may be for: its own ("top.ctrl_q": "ctrl_q")
// in lower case, then without what a name takes on for being a signal's
// (_q, _d, _reg, r_, LiteX's _storage and _status, ...).
std::vector<std::string> reg_signal_names(std::string_view signal);

// A register map's name as part of a file's name: what a name in a register
// language can have, anything else (a / among them) an underscore.
std::string reg_file_name(std::string_view name);

// "0x1f" with as many hex digits as `bits` needs.
std::string reg_hex(u64 v, u32 bits);

}  // namespace blit

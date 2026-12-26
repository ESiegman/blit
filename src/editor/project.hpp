#pragma once
// New projects: a kind (a CMake project, a Python package ...), the choices
// it offers (the language standard, what is built, the libraries it uses,
// tests, presets ...), and from them the files it is made of and what is
// run in it once they are written (git init, configuring). The start
// screen's New project tab is the form (appstart.cpp); init.lua may add
// kinds of its own with blit.project.add.
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace blit {

using ProjectValues = std::map<std::string, std::string>;  // a field's key -> its value ("true"/"false" for a switch)

struct ProjectField {
    // kLibraries: names (a space between), looked up in `source`: "vcpkg",
    // "rocm" (the packages installed), "pkg-config" or "pypi".
    enum Kind { kText, kSwitch, kChoice, kLibraries };
    std::string key, label;
    Kind kind = kText;
    std::vector<std::string> choices;
    std::string def;
    std::string source;
    // Shown only when another field has one of these values.
    std::string when_key;
    std::vector<std::string> when_values;
    bool shown(const ProjectValues& v) const;
};

struct ProjectFile {
    std::string path;  // relative to the project's folder
    std::string text;
};

struct ProjectPlan {
    std::vector<ProjectFile> files;
    std::string open;  // the file to open once it is made
    std::string then;  // run by sh in the new folder once the files are written ("" for nothing)
    // What the form leaves to the machine, filled in before plan is called:
    // "vcpkg_root", "vcpkg_baseline", "rocm_root", "uv_version", and for each
    // library chosen from vcpkg or ROCm, "usage:NAME" (libraries.hpp).
};

struct ProjectKind {
    std::string name, description;
    std::vector<ProjectField> fields;
    std::function<ProjectPlan(const ProjectValues&)> plan;  // values has "name" too
    bool scripted = false;  // init.lua's (blit.project.add): its create function makes it, not plan
    std::function<std::string(const ProjectValues&)> wrong = {};  // what of the values cannot be made, for the form to say ("": nothing)
};

const std::vector<ProjectKind>& project_kinds();
// A name fit for code (an identifier): letters, digits and _, and no word
// the language keeps for itself ("class" is "class_"). C and C++; Python's
// and MATLAB's packages, in small letters.
enum class IdentIn : unsigned char { kC, kPython, kMatlab };
std::string project_ident(const std::string& name, IdentIn in = IdentIn::kC);
// A PyPI package as it is asked for ("pandas[excel] >= 2, < 3"), its spaces
// left out: "pandas[excel]>=2,<3". "": it is not one.
std::string pypi_requirement(std::string_view typed);
// The package it is of, as PyPI compares names: "Foo_Bar[x]>=2" is foo-bar.
std::string pypi_name(std::string_view requirement);
// Those of a list, as typed ("numpy, pandas >=2,<3 rich"): split between
// packages, and not at the commas inside one.
std::vector<std::string> pypi_requirements(std::string_view list);
// The values a kind starts with.
ProjectValues project_defaults(const std::vector<ProjectField>& fields);

// The FPGA kind's boards (Digilent's, from their master XDC files): the
// part, the clock, and the pins of each peripheral the form offers, in the
// order the master file numbers them. A pin "T8:18" is a 1.8 V one
// (LVCMOS18); the rest are LVCMOS33.
struct FpgaBoard {
    const char* name = "";  // as the form shows it
    const char* file = "";  // the constraint file's name (constraints/FILE.xdc)
    const char* part = "";
    const char* ofl = "";   // openFPGALoader's -b name
    int mhz = 100;          // the clock's
    const char* clk = "";
    std::vector<const char*> sw, led, btn;
    std::vector<const char*> seg, an;  // seg: CA to CG; an: the digits' anodes, right first
    const char* dp = nullptr;
    const char* uart_rx = nullptr;  // into the FPGA (the board's USB-UART's TXD)
    const char* uart_tx = nullptr;  // out of it
    std::vector<const char*> vga_r, vga_g, vga_b;
    const char* vga_hs = nullptr;
    const char* vga_vs = nullptr;
    const char* pmod_name = "JA";   // the first plain Pmod port's
    std::vector<const char*> pmod;  // its pins 1-4 and 7-10
    bool zynq = false;              // (a Zynq: configured by its PS, no SPI flash lines)
};

const std::vector<FpgaBoard>& fpga_boards();
// The board a constraint file is for, as its name says ("Basys-3-Master"),
// else the comments at its top ("a general .xdc for the Arty A7-35"); null:
// neither names one of these.
const FpgaBoard* fpga_board_in(std::string_view stem, std::string_view text);
// What each package pin of a board is wired to: "W5" is "CLK100MHZ · 100 MHz oscillator".
const std::map<std::string, std::string>& fpga_pin_names(const FpgaBoard& b);
// The part an FPGA project builds for, as its tasks, Vivado project, Tcl
// scripts or Makefile name it ("xc7a35tcpg236-1"); "" for none (apppins.cpp).
std::string fpga_project_part(const std::string& root);

}  // namespace blit

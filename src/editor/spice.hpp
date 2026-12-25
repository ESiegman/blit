#pragma once
// SPICE: a netlist run by ngspice in batch (its raw file written as text,
// SPICE_ASCIIRAWFILE=1), the raw file's plots read (each analysis: its
// variables and points, complex for an AC one), a transient one written as
// a VCD of real values for the wave tab, and a page: the operating point's
// values, an AC sweep's gain, peak and -3 dB points, each signal's range.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct SpicePlot {
    std::string title, name;  // "* rc low-pass", "Transient Analysis"
    bool complex = false;
    std::vector<std::pair<std::string, std::string>> vars;  // name, type ("time", "voltage", "current", "frequency")
    std::vector<std::vector<double>> re, im;  // each point's values, in the variables' order (im: complex plots')
};
std::vector<SpicePlot> spice_raw(std::string_view text);
// A netlist's file name says it is one (.cir, .sp, .spice, .net, .ckt).
bool spice_path(std::string_view path);
// A transient plot as a VCD: time in femtoseconds, each variable a real
// (voltages and currents in scopes of those names). "" for another plot.
std::string spice_vcd(const SpicePlot& p);
std::string spice_markdown(const std::vector<SpicePlot>& plots, const std::string& netlist);

}  // namespace blit

#pragma once
// A sweep of FPGA builds as trade-offs (the research notes' A12): each
// point's resources and timing, read from its run (fpgaresults.hpp), and
// the points no other beats on every count (the Pareto front: none uses
// fewer of every resource and meets timing better too).
#include <string>
#include <vector>

#include "fpgaresults.hpp"

namespace blit {

struct ParetoPoint {
    std::vector<std::string> point;  // the parameters' values
    FpgaResults fpga;
    bool built = false;   // (its run ended well and said something)
    std::string report;   // its results' Markdown, where written
};

struct ParetoTable {
    std::vector<std::string> kinds;  // the resources counted, "LUT", "FF", "BRAM", "DSP", "URAM": those any point uses
    std::string timing;              // "WNS (ns)" or "Fmax (MHz)": the timing column, or "" for none
    std::vector<std::vector<double>> used;  // [point][kind]
    std::vector<double> time;        // [point] (NaN: not said)
    std::vector<bool> front;
};

// Each kind's use (the sum of a kind's rows), and timing: the design's WNS
// where given (more is better), else the slowest clock's Fmax.
ParetoTable fpga_pareto(const std::vector<ParetoPoint>& pts);
// The points that no other is at least as good as on every count and better on one.
std::vector<bool> pareto_front(const std::vector<std::vector<double>>& minimize);
// The sweep's table as CSV (its parameters, each kind, timing, then the front's timing
// alone, for the plot's second series) and as a Markdown report.
std::string fpga_pareto_csv(const std::vector<std::string>& params, const std::vector<ParetoPoint>& pts, const ParetoTable& t);
std::string fpga_pareto_markdown(const std::string& command, const std::vector<std::string>& params, const std::vector<ParetoPoint>& pts, const ParetoTable& t);

}  // namespace blit

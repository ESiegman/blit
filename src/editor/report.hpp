#pragma once
// An FPGA tool's report read as what it is: its sections, and its tables
// (each to be shown in the table view). What it knows:
//   - Vivado's and Radiant's boxed tables (+----+ borders, | between cells),
//     and their | Key : Value heading block;
//   - Quartus's tables (; between cells);
//   - columns set out under a row of dashes (Vivado's timing summary);
//   - Key : Value lines, a block of them a table (Vivado's settings,
//     Diamond's and Radiant's .mrp "Number of ...: N out of M (P%)");
//   - nextpnr's "Info: Device utilisation:" (name: used/ total pct%);
//   - yosys's stat (=== module === and its counts and cells).
// Sections are the numbered headings ("1. Slice Logic", "1.1 ..."), a
// heading in a box of dashes ("| Timer Settings"), yosys's === name ===.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct ReportTable {
    std::string name;                           // the section (and the line above it, where that names it)
    u32 first = 0, last = 0;                    // its lines in the text (from 0, last included)
    std::vector<std::string> header;
    std::vector<std::vector<std::string>> rows;
    std::vector<u32> lines;  // each row's, in the text (none, for a table that was not read from one)
};

struct ReportSection {
    std::string title;
    u32 line = 0;  // (from 0)
    u32 depth = 0;
};

struct Report {
    std::vector<ReportSection> sections;
    std::vector<ReportTable> tables;
};

Report report_read(std::string_view text);

// Whether a file is a report to read so (by its name: .rpt, .twr, .mrp, .summary, .utilization).
bool report_path(std::string_view path);

}  // namespace blit

#pragma once
// Functional coverage (covergroups, their coverpoints, crosses and bins) as
// the simulators report it, read (appsv.cpp shows it after the sources'
// coverpoints and as a cross's heatmap): Verilator's coverage.dat (its user
// points: cover properties and covergroups' bins), a text report (Questa's
// `coverage report -details`, Xcelium IMC's and others' alike: "Covergroup",
// "Coverpoint", "Cross" and "bin NAME HITS" lines), or an XML one
// (elements named covergroup, coverpoint, cross and bin, each with its name
// and hits). UCDB itself is Siemens' own: its text reports are read. Knows
// no window.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct CovBin {
    std::string name;
    u64 hits = 0, at_least = 1;
    bool ignored = false;  // an ignore_bins' or illegal_bins' (not counted)
};

struct CovPoint {
    std::string name;
    bool cross = false;
    std::vector<CovBin> bins;
    u32 covered() const;
    u32 counted() const;
    double percent() const;  // (100 with none counted)
};

struct CovGroup {
    std::string name;  // as the report names it: its type's name, or an instance's path
    std::vector<CovPoint> points;
    u32 covered() const;
    u32 counted() const;
    double percent() const;
};

struct FuncCov {
    std::vector<CovGroup> groups;
};

// A report read, by what is in it (Verilator's .dat, XML, or text); false and why.
bool cov_read(std::string_view text, FuncCov* out, std::string* why);
bool cov_read_verilator(std::string_view text, FuncCov* out);
bool cov_read_text(std::string_view text, FuncCov* out);
bool cov_read_xml(std::string_view text, FuncCov* out);

// A group's name as the source declares it ("/tb/cg_t" and "tb.cg_t": cg_t).
std::string cov_short(std::string_view name);

// A cross's bins as a matrix: its first coverpoint's bins down, the
// others' across (a bin "<add,small>" or "add,small" or "add x small" at
// row add, column small); hits -1 where the cross has no such bin.
struct CovMatrix {
    std::vector<std::string> rows, cols;
    std::vector<std::vector<i64>> hits;
};
CovMatrix cov_matrix(const CovPoint& cross);

// What is said after a coverpoint's line in the source: "75% 3/4, mul 0".
std::string cov_note(const CovPoint& p);

}  // namespace blit

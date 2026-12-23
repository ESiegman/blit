#pragma once
// Functional coverage (covergroups, their coverpoints, crosses and bins) as
// the simulators report it, read (appsvcov.cpp shows it, appsv.cpp puts it
// after the sources' coverpoints): Verilator's coverage.dat (its covergroups
// and cover properties), Questa's text report, Xcelium's (IMC's), VCS's
// (urg's grpinfo.txt), nvc's XML, the UCIS standard's XML (PyUCIS, PyVSC,
// FC4SC and others write it), or any XML with elements named covergroup,
// coverpoint, cross and bin. The databases only a vendor's own tool opens
// (UCDB, VDB, UCD) are read through the reports that tool writes of them
// (covdb.hpp). Several runs are merged, each bin with the runs that reached
// it. Knows no window.
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct CovBin {
    std::string name;
    u64 hits = 0, at_least = 1;
    bool ignored = false;  // an ignore_bins', an illegal_bins' or a default bin (not counted)
    // The runs that reached it (their places in FuncCov::runs), each with its
    // hits there (0: it did, how often is not said).
    std::vector<std::pair<u32, u64>> by{};
    u32 of = 1;  // how many bins the line stands for: Questa puts a cross's bins not reached together ("<*,low>", 6)
    bool reached() const { return hits >= (at_least ? at_least : 1); }
};

struct CovPoint {
    std::string name;
    bool cross = false;
    std::vector<CovBin> bins;
    u32 expected = 0;  // how many bins the report counts, which may name only some of those not reached (urg's "[auto[1] - auto[9]]"), else 0
    u32 said = 0;      // how many of them it says were reached (a report of `-zeros` does not name those)
    std::string file{};  // where it is declared, if the report says ("", 0: not)
    u32 line = 0;
    u32 covered() const;
    u32 counted() const;
    u32 unnamed() const;     // of those counted, the ones not reached that have no name here
    double percent() const;  // (100 with none counted)
};

struct CovGroup {
    std::string name;  // as the report names it: its type's name, or an instance's path
    std::vector<CovPoint> points;
    std::string type{};  // the covergroup's own name, if `name` does not end in it
    // An instance whose type is in the report too, with its bins: they are
    // counted there already.
    bool repeats = false;
    u32 covered() const;
    u32 counted() const;
    double percent() const;
};

// A run (a test with a seed) that coverage came from.
struct CovRun {
    std::string name;
    std::string from{};  // the file or database it was read from
};

struct FuncCov {
    std::vector<CovGroup> groups;
    std::vector<CovRun> runs{};
    u32 covered() const;
    u32 counted() const;
};

// A report read, by what is in it (Verilator's .dat, XML, or text); false and why.
bool cov_read(std::string_view text, FuncCov* out, std::string* why);
bool cov_read_verilator(std::string_view text, FuncCov* out);
bool cov_read_text(std::string_view text, FuncCov* out);
bool cov_read_xml(std::string_view text, FuncCov* out);
// (svcovreport.cpp)
bool cov_read_imc(std::string_view text, FuncCov* out);   // Xcelium's "CoverGroup Detail Report"; several in one text are several runs
bool cov_read_urg(std::string_view text, FuncCov* out);   // VCS's grpinfo.txt
bool cov_read_ucis(std::string_view text, FuncCov* out);  // the UCIS standard's XML interchange format
bool cov_read_nvc(std::string_view text, FuncCov* out);   // nvc --cover-export --format=xml

// A report's group or coverpoint of that name, made if there is none.
CovGroup& cov_group(FuncCov* c, const std::string& name);
CovPoint& cov_point(CovGroup& g, const std::string& name, bool cross);
// A coverpoint's bins by name, for one after another of one coverpoint (a
// cross may have tens of thousands).
class CovBinIndex {
public:
    size_t find(const CovPoint& p, const std::string& name);  // (past the last: none)
    CovBin& at(CovPoint& p, const std::string& name);         // (made if there is none)

private:
    const CovBin* of_ = nullptr;
    std::unordered_map<std::string, size_t> at_;
};

// Another run's coverage put into `into`: the hits of bins of one name added
// up, and each bin's runs kept. A `run` that names no runs of its own is
// one, called `as`; one that does (a database already merged) brings its own.
// Bins that a report put together (CovBin::of) are only counted from then on.
void cov_merge(FuncCov* into, const FuncCov& run, const CovRun& as);
// Who reached each bin of `all` (a merged database), from what a report of
// each test alone says (`one`): the hits are left as they are.
void cov_attribute(FuncCov* all, const FuncCov& one, const CovRun& as);
// What one of its runs alone reached.
FuncCov cov_of_run(const FuncCov& all, u32 run);
// Each run's part: the bins it reached, and those no other run did.
struct CovPart {
    u32 reached = 0, alone = 0;
};
std::vector<CovPart> cov_parts(const FuncCov& all);
// A bin's runs in a few words: "alu seed 3 (12), fifo seed 1 and 2 more".
std::string cov_by(const FuncCov& c, const CovBin& b, size_t most = 2);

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

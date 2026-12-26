#pragma once
// The pages blit makes about a MATLAB project (appmatlabcheckup.cpp), from
// what MATLAB or Octave said, as Markdown:
//   - a script run in both: how each ended, what they printed that differs,
//     and what Octave lacks of it;
//   - what the project needs: its products, whether each is installed and
//     licensed here, and which functions need it, where;
//   - what a start of MATLAB (or Octave) takes, step by step, and what would
//     make it shorter.
// And blit_start, the function that times a start from inside it.
//
// Nothing here runs anything: text in, a page out.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "matlabneeds.hpp"

namespace blit {

// ---------------------------------------------------------------- run in both

struct MatlabRan {
    std::string name;      // "MATLAB R2026b", "Octave"
    bool ran = false;      // (not installed here: `why` says)
    std::string why;
    int status = 0;        // its exit status; -3 stopped after its time
    double seconds = 0;
    std::string out;       // what it printed, errors among it
};

// The lines of two outputs that differ (white space and blank lines not
// counted, numbers equal to the digits the shorter one shows), each with
// the other's, "" where it has none.
std::vector<std::pair<std::string, std::string>> output_differences(std::string_view a, std::string_view b);
// `by_table`: Octave could not be asked, and blit's table alone says what it lacks.
std::string matlab_both_page(const std::string& file, const MatlabRan& matlab, const MatlabRan& octave, const std::vector<OctaveLack>& lacks, bool by_table);

// ---------------------------------------------------------------- what a project needs

struct MatlabUse {  // a function of a product's, and where the project calls it
    std::string name, file;
    std::vector<u32> lines;
};

struct MatlabProduct {
    std::string name;
    std::string version;            // the installed one's ("" not installed)
    int licensed = -1;              // 1 a licence is there, 0 none, -1 not known
    bool in_use = false;            // MATLAB has it checked out now
    bool certain = true;            // MATLAB's own word; false: seen by blit, or only perhaps
    std::vector<MatlabUse> uses;
};

// blit_session's 'needs' answer (or none: "") and what the project's files
// use, put together: MATLAB first, then those missing, then by name.
std::vector<MatlabProduct> matlab_products(std::string_view json, const std::vector<MatlabUse>& uses, std::string* why);
// 'needs' argument: every product and the name its licence goes by.
std::string matlab_license_names();
struct OctavePackage {
    std::string name, version;
};
std::vector<OctavePackage> octave_packages(std::string_view said);  // `pkg list`'s
std::string matlab_needs_page(const std::string& project, size_t files, const std::vector<MatlabProduct>& products, const std::string& matlab,
                              const std::string& octave, const std::vector<OctavePackage>& packages, const std::vector<OctaveLack>& lacks);

// ---------------------------------------------------------------- a start's time

// blit_start.m: run as a start's only statement, with BLIT_START_OUT the file
// its answer goes to and BLIT_START_DIR the project's folder. In MATLAB a
// startup.m of blit's (which runs it with 'startup') stands before the
// user's on the path, and runs the user's under the profiler, timed.
std::string_view matlab_start_helper();
std::string_view matlab_start_startup();

struct MatlabStart {
    std::string engine, version;
    double total = 0;       // the whole start, to its first statement (blit's clock)
    double bare = 0;        // the same without the user's files (Octave --norc), 0 not measured
    struct File {           // a startup file of the user's
        std::string path, error;
        double seconds = 0;
        struct Line {
            u32 line = 0;
            double seconds = 0;
            std::string code;
        };
        std::vector<Line> lines;  // the slowest first
    };
    std::vector<File> files;
    size_t folders = 0;     // on the path, not MATLAB's own
    std::vector<std::pair<std::string, double>> slow;  // those that take long to list (seconds)
    std::vector<std::string> missing;                  // on the path, not there
    std::string prefs;      // the settings' folder
    double prefs_seconds = 0;
    std::vector<std::string> license;   // where a licence is asked for (27000@host)
    std::vector<std::string> in_use;    // products' licences taken by the start
    size_t products = 0;    // installed
    struct Step {
        std::string name;
        double seconds = 0;
    };
    std::vector<Step> steps;            // MATLAB's own (-timing), the longest first
};
bool matlab_start_read(std::string_view json, MatlabStart* out);
// What `matlab -timing` prints: each step's own time (seconds).
std::vector<MatlabStart::Step> matlab_timing(std::string_view said);
// The file it is in instead ("Opening timing log /home/you/timing_log.1708 ..":
// R2026b's writes one into the home folder at every such start; "": it said it itself).
std::string matlab_timing_log(std::string_view said);
// What would shorten the start, the most first.
std::vector<std::string> matlab_start_advice(const MatlabStart& s);
std::string matlab_start_page(const MatlabStart& s);

}  // namespace blit

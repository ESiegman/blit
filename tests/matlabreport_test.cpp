// The pages about a MATLAB project (src/editor/matlabreport.hpp): two
// outputs compared, products and licences put together, a start's times
// read and what they advise.
#include <cstdio>
#include <string>

#include "matlabreport.hpp"

using namespace blit;

namespace {

int failed = 0;

void check(bool ok, const std::string& what) {
    if (ok) return;
    ++failed;
    std::printf("FAILED: %s\n", what.c_str());
}

bool has(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }

void both() {
    check(output_differences("x =\n\n     3\n\n", "x = 3\n").size() == 2, "x = 3, written on one line or two");
    check(output_differences("ans = 1.4142\n", "ans = 1.41421\n").empty(), "a number with more digits");
    check(output_differences("ans = 1.4142\n", "ans = 1.4143\n").size() == 1, "another number");
    const auto d = output_differences("a\nb\nc\n", "a\nc\nd\n");
    check(d.size() == 2 && d[0].first == "b" && d[0].second.empty() && d[1].second == "d", "a line only one has");
    MatlabRan m{"MATLAB R2099a", true, {}, 0, 1.5, "one\ntwo\n"}, o{"Octave", true, {}, 1, 0.2, "one\nerror: 'table' undefined\n"};
    const std::string page = matlab_both_page("/p/main.m", m, o, {{"main.m", "table", {3}, "MATLAB", "datatypes", {}, "a struct of columns"}}, false);
    check(has(page, "| MATLAB R2099a | ran to its end | 1.5 s |") && has(page, "| Octave | an error (status 1) | 200 ms |"), page);
    check(has(page, "| `table` | line 3 |") && has(page, "| `two` |  |") && has(page, "Up to the error in Octave. 1 line differs"), page);
    m.ran = false, m.why = "not installed here";
    check(has(matlab_both_page("/p/main.m", m, o, {}, true), "not run: not installed here"), "no MATLAB");
}

void needs() {
    std::string why;
    const std::vector<MatlabUse> uses = {{"butter", "filter.m", {4, 9}}, {"imfilter", "img.m", {2}}, {"contains", "main.m", {1}}};
    std::vector<MatlabProduct> p = matlab_products(
        R"({"products":[{"name":"MATLAB","certain":true},{"name":"Signal Processing Toolbox","certain":true},{"name":"Control System Toolbox","certain":false}],)"
        R"("installed":[{"name":"MATLAB","version":"26.2"},{"name":"Signal Processing Toolbox","version":"26.2"},{"name":"Control System Toolbox","version":"26.2"}],)"
        R"("licensed":[{"name":"MATLAB","there":1},{"name":"Signal Processing Toolbox","there":0},{"name":"Control System Toolbox","there":1}],"inuse":["matlab","control_toolbox"],"error":""})",
        uses, &why);
    check(p.size() == 4 && p[0].name == "MATLAB" && p[0].in_use && p[1].name == "Image Processing Toolbox" && p[1].version.empty() && p[2].name == "Signal Processing Toolbox" && p[2].licensed == 0 &&
              p[3].in_use && !p[3].certain,
          "the products, those missing first");
    const std::string page = matlab_needs_page("/w/proj", 3, p, "MATLAB R2026b", "Octave 11.3.0", octave_packages("Package Name  | Version | Installation directory\n--------------+---------+----\n     control *|   4.1.3 | /usr/x\n      signal  |   1.4.6 | /usr/y\n"), {});
    check(has(page, "| Image Processing Toolbox | **no** | not known | `imfilter` (img.m:2) |"), page);
    check(has(page, "| Signal Processing Toolbox | 26.2 | **none** | `butter` (filter.m:4) |"), page);
    check(has(page, "**Missing here:** Image Processing Toolbox.") && has(page, "**No licence for:** Signal Processing Toolbox."), page);
    check(has(page, "Octave 11.3.0's packages here: control 4.1.3 and signal 1.4.6."), page);
    p = matlab_products("", uses, nullptr);
    check(p.size() == 3 && has(matlab_needs_page("/w/proj", 1, p, "", "", {}, {}), "| Signal Processing Toolbox | not known | not known |"), "with no MATLAB");
    check(has(matlab_license_names(), "|Signal Processing Toolbox=Signal_Toolbox|"), "the licences' names");
}

void start() {
    MatlabStart s;
    check(matlab_start_read(R"({"engine":"MATLAB","version":"R2026b","files":[{"path":"/w/startup.m","seconds":2.5,"error":"","lines":[{"line":1,"seconds":0.1,"code":"x = 1;"},)"
                            R"J({"line":3,"seconds":2.4,"code":"addpath(genpath('/data'))"}]}],"folders":12,"slow":[{"path":"/net/a","seconds":0.4},{"path":"/net/b","seconds":0.9}],)J"
                            R"("missing":["/gone"],"prefs":"/h/.matlab/R2026b","prefs_seconds":0.01,"license":["27000@one:27000@two"],"inuse":["matlab","control_toolbox"],"products":98})",
                            &s),
          "a start's answer");
    check(s.files.size() == 1 && s.files[0].lines[0].line == 3 && s.slow[0].first == "/net/b" && s.license.size() == 2, "read, the slowest first");
    // (The lines as `matlab -timing` prints them.)
    s.steps = matlab_timing("==========\nMATLAB Startup Performance Metrics (In Seconds)\n\n    total    item     gap       description\n   0.18    0.18    0.00  MATLAB script\n"
                            "  60.78    0.00   60.60  Toolbox cache load Start\n 363.15    6.34    0.38  matlabpath\n----\nReady\n");
    check(s.steps.size() == 4 && s.steps[0].seconds > 60 && has(s.steps[0].name, "to Toolbox cache load Start") && s.steps[1].name == "matlabpath", "MATLAB's own steps");
    // (R2026b's, in a file: as it says so, and as the file is.)
    const std::string opening = "Opening timing log /home/you/timing_log.1708 ..\n";
    check(matlab_timing_log(opening) == "/home/you/timing_log.1708" && matlab_timing_log("Opening timing log /home/a b/timing_log.7") == "/home/a b/timing_log.7", "where MATLAB put them");
    for (const char* other : {"", "Ready\n", "Opening timing log ..\n", "Opening timing log /home/you/notes.txt ..\n", "Opening timing log /home/you/timing_log. ..\n", "Opening timing log /home/timing_log.1/x ..\n", "Opening timing log timing_log.12 ..\n"})
        check(matlab_timing_log(other).empty(), other);
    const std::vector<MatlabStart::Step> filed = matlab_timing("    MATLAB Startup Performance Metrics (In Seconds)\n\ntotal   item     gap      description\n=========================================================\n"
                                                               " 0.85   0.85    0.00   MATLAB script                           \n 2.54   1.69    0.00   main                                    \n"
                                                               " 3.26   0.00    0.71     Toolbox cache load Start              \n10.83   2.03    0.00   Startup File                            \n"
                                                               "=========================================================\nItems shown account for 89.5% of total startup time\n\n");
    check(filed.size() == 4 && filed[0].name == "Startup File" && filed[1].name == "main" && filed[3].name == "from main to Toolbox cache load Start", "the file's steps");
    s.total = 370;
    const std::vector<std::string> a = matlab_start_advice(s);
    check(a.size() == 5 && has(a[0], "rehash toolboxcache") && has(a[1], "genpath walks") && has(a[2], "2 folders on the path take 1.3 s") && has(a[3], "not there") && has(a[4], "2 licence servers"), "what to do, the most first");
    const std::string page = matlab_start_page(s);
    check(has(page, "after **6 min 10 s**") && has(page, "| Your startup files (/w/startup.m) | 2.5 s |") && has(page, "| 3 | 2.4 s | `addpath(genpath('/data'))` |") && has(page, "Asked of 27000@one and 27000@two"), page);
    MatlabStart o;
    check(matlab_start_read(R"({"engine":"Octave","version":"11.3.0","files":[{"path":"/h/.octaverc","seconds":0,"error":"","lines":[]}],"folders":0,"slow":[],"missing":[],"license":[],"inuse":[],"products":0})", &o), "Octave's");
    o.total = 0.9, o.bare = 0.3;
    check(has(matlab_start_page(o), "| Octave's own | 300 ms |\n| Your startup files (/h/.octaverc) | 600 ms |"), matlab_start_page(o));
    check(!matlab_start_read("not json", &o), "no answer");
}

}  // namespace

int main() {
    both();
    needs();
    start();
    if (!failed) std::printf("ok\n");
    return failed ? 1 : 0;
}

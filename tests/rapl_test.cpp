// CPU energy (rapl.hpp): perf stat -j's lines read (the first fixture is
// perf 7.0's own, on a virtual machine whose psys counter reads 0; the
// second has a desktop Intel CPU's domains, in the same shape), the
// script's output split into the run and the idle, the page, and what is
// said when perf may not count.
#include <cstdio>
#include <string>

#include "rapl.hpp"
#include "runfeed.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static bool has(const std::string& s, const std::string& p) { return s.find(p) != std::string::npos; }

int main() {
    const char* vm =
        "{\"counter-value\" : \"0.000000\", \"unit\" : \"Joules\", \"event\" : \"power/energy-psys/\", \"variance\" : 0.00, \"event-runtime\" : 306688050, \"pcnt-running\" : 100.00}\n"
        "{\"counter-value\" : \"307571700.000000\", \"unit\" : \"\", \"event\" : \"duration_time\", \"variance\" : 0.06, \"event-runtime\" : 3, \"pcnt-running\" : 100.00}\n";
    const RaplRun r = rapl_perf_json(vm);
    char b[96];
    std::snprintf(b, sizeof b, "%zu %s %.4f %.2f", r.energy.size(), r.energy.empty() ? "" : r.energy[0].event.c_str(), r.seconds, r.seconds_spread);
    check("perf's lines", b, "1 power/energy-psys/ 0.3076 0.06");
    check("not counted, left out", std::to_string(rapl_perf_json("{\"counter-value\" : \"<not counted>\", \"unit\" : \"Joules\", \"event\" : \"power/energy-ram/\"}\n").energy.size()), "0");

    const std::string out = std::string("blit: status 0\nblit: run\n") +
                            "{\"counter-value\" : \"12.50\", \"unit\" : \"Joules\", \"event\" : \"power/energy-pkg/\", \"variance\" : 1.20, \"event-runtime\" : 1, \"pcnt-running\" : 100.00}\n"
                            "{\"counter-value\" : \"9.00\", \"unit\" : \"Joules\", \"event\" : \"power/energy-cores/\", \"variance\" : 1.50, \"event-runtime\" : 1, \"pcnt-running\" : 100.00}\n"
                            "{\"counter-value\" : \"2000000000.0\", \"unit\" : \"\", \"event\" : \"duration_time\", \"variance\" : 0.50, \"event-runtime\" : 3, \"pcnt-running\" : 100.00}\n"
                            "blit: idle\n"
                            "{\"counter-value\" : \"2.50\", \"unit\" : \"Joules\", \"event\" : \"power/energy-pkg/\", \"variance\" : 0.00, \"event-runtime\" : 1, \"pcnt-running\" : 100.00}\n"
                            "{\"counter-value\" : \"1.00\", \"unit\" : \"Joules\", \"event\" : \"power/energy-cores/\", \"variance\" : 0.00, \"event-runtime\" : 1, \"pcnt-running\" : 100.00}\n";
    const RaplMeasure m = rapl_output(out);
    check("the run and the idle", std::to_string(m.run.energy.size()) + " " + std::to_string(m.idle.energy.size()) + " " + (rapl_why(m).empty() ? "ok" : rapl_why(m)), "2 2 ok");
    RaplRun before;
    before.energy.push_back({"power/energy-pkg/", 10.0, "Joules", 1.0});
    before.seconds = 2.5;
    const std::string md = rapl_markdown(m, "app", before, 5);
    check("the package's row", has(md, "| energy-pkg (the CPU package) | 12.5 J | 1.2% | 2.5 J | 10 J | 5 W | +25.0% |") ? "yes" : md, "yes");
    check("the cores' row, no last time", has(md, "| energy-cores (its cores) | 9 J | 1.5% | 1 J | 8 J | 4 W | \xE2\x80\x94 |") ? "yes" : md, "yes");
    check("the time", has(md, "5 runs, each 2 s") && has(md, "(-20.0% now)") ? "yes" : md, "yes");
    // (As numbers of a commit: a domain each, perf's spread with it.)
    const auto kept = [](const RaplMeasure& x) {
        std::string s;
        for (const FeedMetric& f : rapl_metrics(x, "app")) {
            char v[96];
            std::snprintf(v, sizeof v, " %g %s +- %.3f; ", f.value, f.unit.c_str(), f.error);
            s += f.name + v;
        }
        return s;
    };
    check("kept by commit", kept(m), "energy: app (pkg) 12.5 J +- 0.150; energy: app (cores) 9 J +- 0.135; ");
    check("kept: not a VM's zeros", kept(rapl_output(std::string("blit: status 0\nblit: run\n") + vm)), "");
    check("kept: not a program's that failed", kept(rapl_output("blit: status 1\n" + out.substr(out.find("blit: run")))), "");
    check("a VM's zeros said", has(rapl_markdown(rapl_output(std::string("blit: status 0\nblit: run\n") + vm), "x", {}, 5), "Every counter read 0") ? "yes" : "no", "yes");

    check("no power PMU", rapl_why(rapl_output("blit: no rapl\n")).substr(0, 40), "this machine has no RAPL energy counters");
    // (perf 7.0's own words, unprivileged.)
    const RaplMeasure denied = rapl_output("blit: status 1\nblit: err Error:\nblit: err No supported events found.\nblit: err No permission to enable power/energy-psys/ event.\nblit: run\n");
    check("no permission", has(rapl_why(denied), "kernel.perf_event_paranoid=0") ? "yes" : rapl_why(denied), "yes");
    // (perf 7.0's own lines, unprivileged, with duration_time beside: it runs, the energy not supported.)
    const RaplMeasure unsup = rapl_output("blit: status 0\nblit: run\n{\"counter-value\" : \"<not supported>\", \"unit\" : \"Joules\", \"event\" : \"power/energy-psys/\", \"variance\" : 0.00, \"event-runtime\" : 0, \"pcnt-running\" : 100.00}\n"
                                          "{\"counter-value\" : \"105053955.000000\", \"unit\" : \"\", \"event\" : \"duration_time\", \"variance\" : 0.39, \"event-runtime\" : 5, \"pcnt-running\" : 100.00}\n");
    check("not supported: not allowed", has(rapl_why(unsup), "kernel.perf_event_paranoid=0") ? "yes" : rapl_why(unsup), "yes");
    check("not installed", has(rapl_why(rapl_output("blit: status 127\nblit: run\n")), "perf is not installed") ? "yes" : "no", "yes");
    // (The program's own words and status are on stderr beside perf's.)
    const std::string counted = "blit: run\n{\"counter-value\" : \"12.50\", \"unit\" : \"Joules\", \"event\" : \"power/energy-pkg/\", \"variance\" : 0.00, \"event-runtime\" : 1, \"pcnt-running\" : 100.00}\n";
    check("counted, whatever the program says", rapl_why(rapl_output("blit: status 1\nblit: err config not found, using defaults\nblit: err cache: Permission denied\n" + counted)), "");
    check("counted, a program that ended with 127", rapl_why(rapl_output("blit: status 127\n" + counted)), "");
    check("only the time counted", rapl_why(rapl_output("blit: status 0\nblit: err config not found\nblit: run\n{\"counter-value\" : \"105053955.000000\", \"unit\" : \"\", \"event\" : \"duration_time\", \"variance\" : 0.39, \"event-runtime\" : 5, \"pcnt-running\" : 100.00}\n")),
          "perf counted none of its energy events");
    const std::string s = rapl_script("'./app'", "--n 5", 5);
    check("the script", has(s, "perf stat -a -r 5 -j -e \"${ev}duration_time\" -o \"$f\" -- './app' --n 5 >/dev/null") && has(s, "-- sleep \"$t\"") ? "yes" : s, "yes");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("rapl: all passed\n");
    return failed ? 1 : 0;
}

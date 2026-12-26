// Counter groups (src/editor/countergroups.hpp): the lists that LIKWID 5.5
// and perf 7.3 print, LIKWID's CSV of a run over four hardware threads and
// perf stat -j's lines of one, the page of each, and what is said where a
// machine does not count.
#include "countergroups.hpp"

#include <cmath>
#include <cstdio>
#include <string>

using namespace blit;

static int failed = 0;

static void check(const std::string& what, bool ok, const std::string& got = {}) {
    if (ok) return;
    std::printf("FAIL: %s\n    got %s\n", what.c_str(), got.c_str());
    ++failed;
}
static void same(const std::string& what, const std::string& got, const std::string& want) { check(what, got == want, got + "\n    want " + want); }
static bool has(const std::string& s, const std::string& p) { return s.find(p) != std::string::npos; }
static const CounterTool& tool(const std::string& name) { return counter_tools()[name == "LIKWID" ? 0 : 1]; }

static void lists() {
    std::vector<std::string> none;
    const std::vector<CounterGroup> g = counter_list(
        "blit: groups LIKWID\n"
        "Group name\tDescription\n"
        "--------------------------------------------------------------------------------\n"
        "    MEM_DP\tOverview of arithmetic and main memory performance\n"
        "        L3\tL3 cache bandwidth in MBytes/s\n"
        "blit: groups perf\n"
        "\nMetric Groups:\n\n"
        "Backend [Grouping from Top-down Microarchitecture Analysis Metrics spreadsheet]\n"
        "branch_prediction\n"
        "data_fabric [Memory traffic]\n"
        "A sentence that is no group.\n",
        &none);
    std::string got;
    for (const CounterGroup& x : g) got += std::string(counter_tools()[x.tool].name) + ":" + x.name + ":" + x.about + "|";
    same("both tools' groups", got, "LIKWID:MEM_DP:Overview of arithmetic and main memory performance|LIKWID:L3:L3 cache bandwidth in MBytes/s|perf:Backend:|perf:branch_prediction:|perf:data_fabric:Memory traffic|");
    check("neither missing", none.empty());
    check("one of them", counter_list("blit: none LIKWID\nblit: groups perf\nTopdownL1\n", &none).size() == 1 && none == std::vector<std::string>{"LIKWID"});
    const std::string s = counter_list_script();
    check("both asked", has(s, "likwid-perfctr -a") && has(s, "perf list metricgroups"), s);
}

static void likwid() {
    // (As likwid-perfctr -O writes it: tables padded with commas to one width; an event that this CPU left out is "-".)
    const char* out =
        "blit: status 0\n"
        "STRUCT,Info,3,,,,\n"
        "CPU name:,AMD EPYC 9354 32-Core Processor,,,,,\n"
        "CPU type:,AMD K19 (Zen4) architecture,,,,,\n"
        "CPU clock:,3.24 GHz,,,,,\n"
        "TABLE,Group 1 Raw,MEM_DP,4,,,\n"
        "Event,Counter,HWThread 0,HWThread 1,HWThread 2,HWThread 3,\n"
        "ACTUAL_CPU_CLOCK,FIXC1,1000,3000,0,0,\n"
        "RETIRED_SSE_AVX_FLOPS_ALL,PMC2,4000,4000,0,0,\n"
        "UMC_CAS_CMD_RD,UMC0C0,900,0,0,0,\n"
        "UMC_CAS_CMD_WR,UMC0C1,-,-,-,-,\n"
        "TABLE,Group 1 Raw STAT,MEM_DP,1,,,\n"
        "Event,Counter,Sum,Min,Max,Avg,\n"
        "ACTUAL_CPU_CLOCK STAT,FIXC1,4000,0,3000,1000,\n"
        "TABLE,Group 1 Metric,MEM_DP,5,,,\n"
        "Metric,HWThread 0,HWThread 1,HWThread 2,HWThread 3,,\n"
        "Runtime (RDTSC) [s],2.5,2.5,2.5,2.5,,\n"
        "CPI,0.5,1.5,-,-,,\n"
        "DP [MFLOP/s],2000,2000,0,0,,\n"
        "Memory data volume [GBytes],40,0,0,0,,\n"
        "Operational intensity [FLOP/Byte],0.25,nan,-,-,,\n"
        "TABLE,Group 1 Metric STAT,MEM_DP,1,,,\n"
        "Metric,Sum,Min,Max,Avg,,\n"
        "DP [MFLOP/s] STAT,4000,0,2000,1000,,\n";
    const CounterReading r = tool("LIKWID").read(out);
    check("read", r.error.empty() && r.group == "MEM_DP" && r.cpu == "AMD K19 (Zen4) architecture" && r.cpus.size() == 4 && r.seconds == 2.5, r.error);
    const CounterValue* flops = r.metric("DP", "MFLOP/s");
    check("a rate adds up over the CPUs, its totals' tables not read as more", flops && flops->total() == 4000 && flops->adds());
    const CounterValue* cpi = r.metric("CPI", "");
    check("a ratio does not", cpi && !cpi->adds() && cpi->mean() == 1 && cpi->least() == 0.5 && cpi->most() == 1.5);
    check("what was not counted", r.missing == std::vector<std::string>{"UMC_CAS_CMD_WR"}, r.missing.empty() ? "" : r.missing[0]);
    const std::string md = counter_markdown(r, tool("LIKWID"), "app");
    check("the page", has(md, "# MEM_DP: app") && has(md, "AMD K19 (Zen4)") && has(md, "4000") && has(md, "`UMC_CAS_CMD_WR`"), md);

    // (Its own words, with no rights to the counters.)
    const CounterReading denied = tool("LIKWID").read("blit: status 1\nblit: err ERROR - [./src/access.c:204] No such file or directory.\nblit: err Cannot get access to MSRs. Please check permissions to the MSRs\n");
    check("no permission: what it needs", has(denied.error, "likwid-accessD") && has(denied.error, "Cannot get access to MSRs"), denied.error);
}

static void perf() {
    const char* out =
        "blit: status 0\n"
        "{\"counter-value\" : \"8000000.000000\", \"unit\" : \"\", \"event\" : \"ex_ret_brn\", \"event-runtime\" : 2000, \"pcnt-running\" : 50.00, \"metric-value\" : \"0.012\", \"metric-unit\" : \"per_branch  branch_misprediction_ratio\"}\n"
        "{\"counter-value\" : \"96000.000000\", \"unit\" : \"\", \"event\" : \"ex_ret_brn_misp\", \"event-runtime\" : 2000, \"pcnt-running\" : 50.00}\n"
        "{\"counter-value\" : \"<not supported>\", \"unit\" : \"\", \"event\" : \"ex_ret_brn_tkn\", \"event-runtime\" : 0, \"pcnt-running\" : 0.00}\n"
        "{\"counter-value\" : \"1500000000.000000\", \"unit\" : \"ns\", \"event\" : \"duration_time\", \"event-runtime\" : 1500000000, \"pcnt-running\" : 100.00}\n";
    CounterReading r = tool("perf").read(out);
    check("read", r.error.empty() && r.seconds == 1.5 && r.metrics.size() == 1 && r.events.size() == 3, r.error + " " + std::to_string(r.metrics.size()));
    check("its share of the run", r.events.size() == 3 && r.events[0].running == 50);
    check("what is missing", r.missing == std::vector<std::string>{"ex_ret_brn_tkn"});
    r.group = "branch_prediction";
    const std::string md = counter_markdown(r, tool("perf"), "app");
    check("the page", has(md, "# branch_prediction: app") && has(md, "branch\\_misprediction\\_ratio") && has(md, "8 M") && has(md, "`ex_ret_brn_tkn`"), md);

    check("a virtual machine", has(tool("perf").read("blit: status 0\n{\"counter-value\" : \"<not supported>\", \"unit\" : \"\", \"event\" : \"cycles\"}\n").error, "counts none of the group's events"));
    check("events it does not know", has(tool("perf").read("blit: status 129\nblit: err event syntax error: 'cpu/slots/'\n").error, "does not have the group's events"));
    check("no permission", has(tool("perf").read("blit: status 255\nblit: err Error:\nblit: err No permission to enable cycles event.\n").error, "kernel.perf_event_paranoid=1"));
    const std::string s = tool("perf").run("Backend", "'./my app'", "--n 5");
    check("the script", has(s, "perf stat -j -M Backend") && has(s, "-- './my app' --n 5 "), s);
}

int main() {
    lists();
    likwid();
    perf();
    same("amounts", counter_amount(12.34e9) + "," + counter_amount(1.5e13) + "," + counter_amount(950) + "," + counter_amount(12345), "12.3 G,15 T,950,12.3 k");
    if (!failed) std::printf("countergroups: ok\n");
    return failed ? 1 : 0;
}

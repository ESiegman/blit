// The CPU's roofline (src/editor/cpuroof.hpp): what is counted, and by which
// events, on CPUs of Intel, AMD and Arm as perf and LIKWID know them; the
// counts turned into operations and bytes; the ceilings' program's words; a
// program's place under them; and what a machine is said not to count.
#include "cpuroof.hpp"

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

static std::string counted(const RoofPlan& p) {
    std::string out;
    for (const size_t i : p.sources) {
        out += std::to_string(static_cast<int>(roof_sources()[i].what)) + ":";
        for (const RoofEvent& e : roof_sources()[i].events) out += std::string(e.name) + ",";
        out += " ";
    }
    for (const std::string& g : p.groups) out += "likwid:" + g + " ";
    return out;
}
static RoofPlan plan(const std::string& head, const std::vector<const char*>& events, const std::string& likwid = {}) {
    std::string text = head + "blit: compiler\nblit: perf\n";
    for (const char* e : events) text += std::string("blit: has ") + e + "\n";
    return roof_plan(roof_probe(text + likwid));
}
static std::string event(const char* name, double n, const char* unit = "") { return "{\"counter-value\" : \"" + std::to_string(n) + "\", \"unit\" : \"" + unit + "\", \"event\" : \"" + name + "\", \"event-runtime\" : 1, \"pcnt-running\" : 100.00}\n"; }
static std::string ran(double seconds, double cpus) { return "blit: status 0\nblit: perf\n" + event("task-clock", seconds * cpus * 1e3, "msec") + event("duration_time", seconds * 1e9); }
static bool near(double a, double b) { return std::fabs(a - b) <= 1e-9 * std::fabs(b); }
static double of(const RoofMeasure& m, RoofCount c) { return m.count[static_cast<size_t>(c)]; }

static void intel() {
    // (A server's: 512-bit vectors, its memory's controllers not open to this user.)
    const RoofPlan p = plan("blit: line 64\nblit: vector \n",
                            {"fp_arith_inst_retired.scalar_double", "fp_arith_inst_retired.128b_packed_double", "fp_arith_inst_retired.256b_packed_double", "fp_arith_inst_retired.512b_packed_double",
                             "fp_arith_inst_retired.scalar_single", "fp_arith_inst_retired.128b_packed_single", "fp_arith_inst_retired.256b_packed_single", "fp_arith_inst_retired.512b_packed_single", "l1d.replacement",
                             "l2_lines_in.all", "longest_lat_cache.miss", "L1-dcache-load-misses", "LLC-load-misses"});
    check("Intel: vectors of every length, the CPU's own events before the general ones", has(counted(p), "0:fp_arith_inst_retired.scalar_double,") && has(counted(p), "512b_packed_single") && has(counted(p), "3:l1d.replacement, 4:l2_lines_in.all, 5:longest_lat_cache.miss, "), counted(p));
    const std::string s = roof_count_script(p, "'./my app'", "--n 5");
    check("Intel: the run", has(s, "perf stat -j -e ") && has(s, "task-clock,duration_time,fp_arith_inst_retired.scalar_double,") && has(s, "-- './my app' --n 5 "), s);
    const RoofMeasure m = roof_measure(p, ran(2, 4) + event("fp_arith_inst_retired.scalar_double", 1e9) + event("fp_arith_inst_retired.128b_packed_double", 1e9) + event("fp_arith_inst_retired.256b_packed_double", 1e9) + event("fp_arith_inst_retired.512b_packed_double", 1e9) +
                                              event("fp_arith_inst_retired.scalar_single", 0) + event("fp_arith_inst_retired.128b_packed_single", 0) + event("fp_arith_inst_retired.256b_packed_single", 0) + event("fp_arith_inst_retired.512b_packed_single", 0) + event("l1d.replacement", 1e9) +
                                              event("l2_lines_in.all", 5e8) + event("longest_lat_cache.miss", 1e8));
    check("Intel: each vector's elements", near(m.flops(), 15e9) && near(m.rate(), 7.5e9), std::to_string(m.flops()));
    check("Intel: lines are 64 bytes", near(of(m, RoofCount::kL2), 64e9) && near(of(m, RoofCount::kDram), 6.4e9) && near(m.intensity(RoofCount::kL2), 15.0 / 64), std::to_string(of(m, RoofCount::kL2)));
    check("Intel: four cores busy", m.threads() == 4, std::to_string(m.threads()));

    const RoofPlan client = plan("blit: line 64\n", {"fp_arith_inst_retired.scalar_double", "fp_arith_inst_retired.128b_packed_double", "fp_arith_inst_retired.256b_packed_double", "uncore_imc_free_running/data_read/", "uncore_imc_free_running/data_write/", "longest_lat_cache.miss"});
    same("Intel: a laptop's, with no 512-bit vectors; memory at its controller", counted(client), "0:fp_arith_inst_retired.scalar_double,fp_arith_inst_retired.128b_packed_double,fp_arith_inst_retired.256b_packed_double, 5:uncore_imc_free_running/data_read/,uncore_imc_free_running/data_write/, ");
    const RoofMeasure mib = roof_measure(client, ran(1, 1) + event("uncore_imc_free_running/data_read/", 3, "MiB") + event("uncore_imc_free_running/data_write/", 1, "MiB"));
    check("Intel: perf's own MiB", near(of(mib, RoofCount::kDram), 4 * 1048576.0), std::to_string(of(mib, RoofCount::kDram)));
    check("events asked for that counted nothing are named", mib.missing.size() == 3 && std::isnan(mib.flops()));
}

static void amd() {
    const RoofPlan zen4 = plan("blit: line 64\n", {"fp_ret_sse_avx_ops.all", "ls_any_fills_from_sys.all", "ls_any_fills_from_sys.local_ccx", "ls_any_fills_from_sys.near_cache", "ls_any_fills_from_sys.far_cache", "ls_any_fills_from_sys.dram_io_near", "ls_any_fills_from_sys.dram_io_far"});
    same("AMD Zen 4: both precisions together", counted(zen4),
         "2:fp_ret_sse_avx_ops.all, 3:ls_any_fills_from_sys.all, 4:ls_any_fills_from_sys.local_ccx,ls_any_fills_from_sys.near_cache,ls_any_fills_from_sys.far_cache,ls_any_fills_from_sys.dram_io_near,ls_any_fills_from_sys.dram_io_far, "
         "5:ls_any_fills_from_sys.dram_io_near,ls_any_fills_from_sys.dram_io_far, ");
    const std::string s = roof_count_script(zen4, "./a", "");
    check("AMD: an event of two counts is asked for once", s.find("dram_io_near") == s.rfind("dram_io_near"), s);
    const RoofPlan zen5 = plan("blit: line 64\n", {"fp_ret_sse_avx_ops.all", "fp_ret_sse_avx_ops.scalar_double_flops", "fp_ret_sse_avx_ops.packed_double_flops", "fp_ret_sse_avx_ops.scalar_single_flops", "fp_ret_sse_avx_ops.packed_single_flops", "umc_cas_cmd.all"});
    same("AMD Zen 5: by precision, memory at its controllers", counted(zen5), "0:fp_ret_sse_avx_ops.scalar_double_flops,fp_ret_sse_avx_ops.packed_double_flops, 1:fp_ret_sse_avx_ops.scalar_single_flops,fp_ret_sse_avx_ops.packed_single_flops, 5:umc_cas_cmd.all, ");
    const RoofPlan zen3 = plan("blit: line 64\n", {"fp_ret_sse_avx_ops.all", "ls_any_fills_from_sys.lcl_l2", "ls_any_fills_from_sys.int_cache", "ls_any_fills_from_sys.ext_cache_local", "ls_any_fills_from_sys.ext_cache_remote", "ls_any_fills_from_sys.mem_io_local", "ls_any_fills_from_sys.mem_io_remote"});
    check("AMD Zen 3: its own names", has(counted(zen3), "3:ls_any_fills_from_sys.lcl_l2,") && has(counted(zen3), "5:ls_any_fills_from_sys.mem_io_local,ls_any_fills_from_sys.mem_io_remote, "), counted(zen3));
}

static void arm() {
    // (Neoverse V1: scalable vectors of 256 bits, whose operations are counted for each 128.)
    const RoofPlan v1 = plan("blit: line 64\nblit: vector 32\n", {"fp_fixed_ops_spec", "fp_scale_ops_spec", "l1d_cache_refill", "l2d_cache_refill", "ll_cache_miss_rd", "L1-dcache-load-misses"});
    same("Arm: its events", counted(v1), "2:fp_fixed_ops_spec,fp_scale_ops_spec, 3:l1d_cache_refill, 4:l2d_cache_refill, 5:ll_cache_miss_rd, ");
    const RoofMeasure m = roof_measure(v1, ran(1, 1) + event("fp_fixed_ops_spec", 1e9) + event("fp_scale_ops_spec", 2e9) + event("l1d_cache_refill", 1e6) + event("l2d_cache_refill", 1e6) + event("ll_cache_miss_rd", 1e6));
    check("Arm: a scalable vector's operations by its length", near(m.flops(), 5e9), std::to_string(m.flops()));
    // (Neoverse N1 counts no operations: said, and what it does count is shown.)
    const RoofPlan n1 = plan("blit: line 64\nblit: vector \n", {"l1d_cache_refill", "l2d_cache_refill", "ll_cache_miss_rd"});
    const RoofMeasure none = roof_measure(n1, ran(1, 1) + event("l1d_cache_refill", 1e6) + event("l2d_cache_refill", 1e6) + event("ll_cache_miss_rd", 1e6));
    const std::string md = roof_markdown(n1, {}, none, "app");
    check("Arm: one that counts no operations says so", has(md, "Missing here: floating-point operations.") && has(md, "| bytes from memory | 64 MB |"), md);
    check("Arm: and has no place under the ceilings", roof_points({}, none).empty() && has(roof_said({}, none), "are not counted here"), roof_said({}, none));
}

static const char* kLikwid =
    "blit: likwid\n"
    "Group name\tDescription\n"
    "--------------------------------------------------------------------------------\n"
    "    MEM_DP\tOverview of arithmetic and main memory performance\n"
    "    MEM_SP\tOverview of arithmetic and main memory performance\n"
    "        L2\tL2 cache bandwidth in MBytes/s\n"
    "      MEM1\tMain memory bandwidth in MBytes/s (channels 0-3)\n"
    "      MEM2\tMain memory bandwidth in MBytes/s (channels 4-7)\n";

static std::string group(const std::string& name, const std::vector<std::string>& metrics) {
    std::string s = "blit: likwid " + name + "\nTABLE,Group 1 Metric," + name + ",3,\nMetric,HWThread 0,HWThread 1,\nRuntime (RDTSC) [s],2,2,\n";
    for (const std::string& m : metrics) s += m + "\n";
    return s;
}

static void likwid() {
    // Beside perf, for what perf does not count; and alone.
    const RoofPlan both = plan("blit: line 64\n", {"l1d_cache_refill"}, kLikwid);
    same("LIKWID counts what perf does not", counted(both), "3:l1d_cache_refill, likwid:MEM_DP likwid:MEM_SP ");
    const RoofPlan p = roof_plan(roof_probe("blit: line 64\nblit: vector 64\n" + std::string(kLikwid)));
    same("LIKWID alone", counted(p), "likwid:MEM_DP likwid:MEM_SP likwid:L2 ");
    const RoofMeasure m = roof_measure(p, group("MEM_DP", {"Runtime unhalted [s],2,1,", "DP [MFLOP/s],1000,2000,", "Memory data volume [GBytes],8,0,"}) + group("MEM_SP", {"SP [MFLOP/s],0,0,", "Memory data volume [GBytes],8,0,"}) + group("L2", {"L2 data volume [GBytes],10,20,"}));
    check("LIKWID: rates by the time, volumes", near(of(m, RoofCount::kDouble), 6e9) && near(of(m, RoofCount::kDram), 8e9) && near(of(m, RoofCount::kL2), 30e9) && m.seconds == 2 && m.threads() == 2, std::to_string(of(m, RoofCount::kDouble)) + " " + std::to_string(of(m, RoofCount::kDram)));
    // (Fujitsu's A64FX: a metric for each length of vector.)
    const RoofMeasure fx = roof_measure(p, group("MEM_DP", {"DP (FP) [MFLOP/s],1,1,", "DP (FP+SVE128) [MFLOP/s],10,10,", "DP (FP+SVE512) [MFLOP/s],100,100,", "Memory data volume [GBytes],8,0,"}));
    check("LIKWID: this machine's vectors", near(of(fx, RoofCount::kDouble), 4e8), std::to_string(of(fx, RoofCount::kDouble)));
    RoofProbe zen2 = roof_probe("blit: line 64\nblit: likwid\n----\n FLOPS_DP\tx\n MEM1\tx\n MEM2\tx\n");
    const RoofPlan halves = roof_plan(std::move(zen2));
    same("LIKWID: memory in two runs", counted(halves), "likwid:FLOPS_DP likwid:MEM1 likwid:MEM2 ");
    const RoofMeasure sum = roof_measure(halves, group("FLOPS_DP", {"DP [MFLOP/s],1,1,"}) + group("MEM1", {"Memory data volume (channels 0-3) [GBytes],3,0,"}) + group("MEM2", {"Memory data volume (channels 4-7) [GBytes],4,0,"}));
    check("LIKWID: and added", near(of(sum, RoofCount::kDram), 7e9), std::to_string(of(sum, RoofCount::kDram)));
}

static const char* kBench =
    "roof cores 16\nroof threads 4\nroof peak dp vector 2e11\nroof peak sp vector 4e11\nroof peak dp scalar 3e10\nroof peak sp scalar 3e10\n"
    "roof cache L1 32768\nroof read L1 8e11\nroof cache L2 1048576\nroof read L2 4e11\nroof cache L3 33554432\nroof read L3 2e11\nroof read DRAM 4e10\nroof done\n";

static void ceilings() {
    const RoofCeilings c = roof_ceilings(kBench);
    check("the ceilings", c.error.empty() && c.cores == 16 && c.threads == 4 && c.peak.size() == 4 && c.read.size() == 4 && c.size.at("L2") == 1048576, c.error);
    RoofMeasure m;
    m.seconds = 2, m.cpu_seconds = 8;
    m.count[0] = 2e10, m.count[1] = 0;                 // 10 GFLOP/s
    m.count[3] = 4e10, m.count[4] = 8e10, m.count[5] = 4e10;  // 0.5, 0.25 and 0.5 FLOP/byte
    const std::vector<RoofPoint> p = roof_points(c, m);
    check("a place for each level", p.size() == 3 && near(p[2].intensity, 0.5) && near(p[2].bound, 2e10) && p[2].by_level, std::to_string(p.size()));
    same("the level nearest its ceiling", roof_said(c, m), "10 GFLOP/s, 50% of what memory's bandwidth allows");
    m.count[5] = 1e8;  // (hardly any of it from memory)
    check("far to the right: the peak", !roof_points(c, m)[2].by_level && near(roof_points(c, m)[2].bound, 2e11));
    Chart chart;
    check("the chart", roof_chart(c, m, "app", &chart) && chart.x.log && chart.y.log && chart.series.size() == 3 && chart.rules.size() == 7 && chart.title == "app under the ceilings of 4 cores", chart.title);
    for (const ChartRule& r : chart.rules)
        if (r.name.starts_with("DRAM")) check("memory's slope ends at the peak", near(r.x1, 400.0 / 40) && near(r.y1, 400), std::to_string(r.x1));
    check("the ceilings alone are a chart", roof_chart(c, {}, "app", &chart));
    check("neither: none", !roof_chart({}, {}, "app", &chart));
    const std::string md = roof_markdown({}, c, m, "app");
    check("the page", has(md, "| Read from L2 (1 MB) | 400 GB/s |") && has(md, "| Double precision, whole vectors | 200 GFLOP/s |") && has(md, "with 4 cores of 16"), md);

    check("no compiler", has(roof_ceilings("blit: no compiler\n").error, "no C compiler"));
    check("it did not compile", roof_ceilings("blit: err roof.c:1: error: no\n").error == "roof.c:1: error: no");
    check("cut short: not kept as whole", !roof_ceilings("roof cores 4\nroof peak dp vector 1e9\n").error.empty());
    const std::string s = roof_bench_script(4);
    check("the script", has(s, "-march=native") && has(s, "-mcpu=native") && has(s, "./roof 4;") && has(s, std::string(roof_bench_source().substr(0, 200))));
    check("the probe asks for each event alone", has(roof_probe_script(), " fp_arith_inst_retired.scalar_double ") && has(roof_probe_script(), "likwid-perfctr -a"));
    const RoofPlan refused = roof_plan(roof_probe("blit: line 64\nblit: perf\nblit: why Consider adjusting /proc/sys/kernel/perf_event_paranoid setting to open\n"));
    check("not allowed: perf's words", has(roof_markdown(refused, c, {}, "app"), "perf may not count them as you: Consider adjusting"), roof_markdown(refused, c, {}, "app"));
    check("nothing installed", has(roof_markdown({}, c, {}, "app"), "Neither perf nor LIKWID is installed"));
}

int main() {
    intel();
    amd();
    arm();
    likwid();
    ceilings();
    if (!failed) std::printf("cpuroof: ok\n");
    return failed ? 1 : 0;
}

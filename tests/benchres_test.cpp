// The files benchmark tools write, read (src/editor/benchres.cpp): the
// benchmarks that failed or were skipped, every shape of line blit's own
// suite writes, and two runs compared where one lacks what the other has.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include <unistd.h>

#include "benchres.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

// Each run: its rows, then those that failed.
static std::string flat(const std::string& text) {
    std::vector<BenchRun> runs;
    std::vector<std::string> names;
    std::string why;
    if (!bench_read(text, &runs, &names, &why)) return "none: " + why;
    std::string out;
    for (const BenchRun& r : runs) {
        out += out.empty() ? "" : " || ";
        for (const BenchRow& b : r.rows) {
            char v[64];
            std::snprintf(v, sizeof v, " %g ", b.value);
            out += (out.empty() || out.ends_with(" ") ? "" : " | ") + b.name + v + b.unit;
        }
        out += bench_failed_words(r);
    }
    return out;
}

static std::vector<BenchRun> read(const std::string& text) {
    std::vector<BenchRun> runs;
    std::vector<std::string> names;
    std::string why;
    (void)bench_read(text, &runs, &names, &why);
    return runs;
}

static std::string google(const std::string& rows) { return R"({"context": {"num_cpus": 8}, "benchmarks": [)" + rows + "]}"; }
static std::string one(const std::string& name, const std::string& rest) {
    return R"({"name": ")" + name + R"(", "run_name": ")" + name + R"(", "run_type": "iteration", )" + rest + "}";
}
static const std::string kRan = R"("iterations": 10, "real_time": 100.0, "cpu_time": 99.0, "time_unit": "ns")";
// (As Google Benchmark 1.9 writes them.)
static const std::string kError = R"("error_occurred": true, "error_message": "no input", "iterations": 0, "real_time": 0.0, "cpu_time": 0.0, "time_unit": "ns")";
static const std::string kSkipped = R"("skipped": true, "skip_message": "no GPU", "iterations": 0, "real_time": 0.0, "cpu_time": 0.0, "time_unit": "ns")";

// What git bisect is told (BASE against what the command writes): its exit status.
static std::string bisected(const std::string& base, const std::string& now) {
    const char* const tmp = std::getenv("TMPDIR");
    const std::string at = std::string(tmp ? tmp : "/tmp") + "/benchres-" + std::to_string(::getpid());
    const std::string files[4] = {at + "-base.json", at + "-new.json", at + "-results.json", "cp"};
    std::ofstream(files[0]) << base;
    std::ofstream(files[1]) << now;
    std::string words[7] = {"blit", "--bisect-bench", files[0], files[2], files[3], files[1], files[2]};
    char* argv[7];
    for (size_t i = 0; i < 7; ++i) argv[i] = words[i].data();
    const int status = bench_bisect(7, argv);
    for (size_t i = 0; i < 3; ++i) std::remove(files[i].c_str());
    return std::to_string(status);
}

static void bisects() {
    check("the same benchmark, as fast: good", bisected(google(one("BM_a", kRan)), google(one("BM_a", kRan))), "0");
    check("no benchmark in both (renamed): skipped, not good", bisected(google(one("BM_a", kRan)), google(one("BM_b", kRan))), "125");
}

static void googles() {
    check("one that failed", flat(google(one("BM_a", kRan) + "," + one("BM_b", kError))), "BM_a 100 ns (1 failed: BM_b)");
    check("one skipped", flat(google(one("BM_a", kRan) + "," + one("BM_c", kSkipped))), "BM_a 100 ns");
    check("failed in its second repetition", flat(google(one("BM_a", kRan) + "," + one("BM_b", kRan) + "," + one("BM_b", kError))), "BM_a 100 ns (1 failed: BM_b)");

    const std::vector<BenchRun> base = read(google(one("BM_a", kRan) + "," + one("BM_b", kRan)));
    const std::vector<BenchRun> now = read(google(one("BM_a", kRan) + "," + one("BM_b", kError)));
    std::string said;
    if (base.size() == 1 && now.size() == 1) {
        for (const BenchChange& c : bench_compare(base[0], now[0])) said += c.name + " " + std::to_string(c.verdict) + " " + c.how + "; ";
        said += "back: ";
        for (const BenchChange& c : bench_compare(now[0], base[0])) said += c.name + " " + std::to_string(c.verdict) + " " + c.how + "; ";
    }
    check("compared: no faster for having failed", said.substr(said.find("BM_b")).substr(0, 27), "BM_b 0 failed in the new; b");
    check("and the other way", said.substr(said.rfind("BM_b")), "BM_b 0 failed in the base; ");
}

static void own() {
    // (A line of each kind bench/run.sh's file has.)
    check("a file's measure", flat(R"({"file":"code-1m.txt","bench":"open","unit":"ms","value":1.250})"
                                   "\n"),
          "code-1m.txt open 1.25 ms");
    check("a measure that is no time", flat("{\"file\":\"a.txt\",\"bench\":\"rate\",\"unit\":\"MB/s\",\"value\":900}\n{\"file\":\"a.txt\",\"bench\":\"open\",\"unit\":\"us\",\"value\":3}\n"), "a.txt open 3 us");
    check("a file with none", flat("{\"case\":\"a\",\"note\":\"x\"}\n").substr(0, 5), "none:");
}

int main() {
    googles();
    bisects();
    own();
    if (!failed) std::puts("benchres_test: ok");
    return failed ? 1 : 0;
}

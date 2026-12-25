// The files benchmark tools write, read (src/editor/benchres.cpp): the
// benchmarks that failed or were skipped, every shape of line blit's own
// suite writes, and two runs compared where one lacks what the other has.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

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
    own();
    if (!failed) std::puts("benchres_test: ok");
    return failed ? 1 : 0;
}

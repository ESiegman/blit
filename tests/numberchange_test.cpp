// The rule for a number that changed (numberchange.hpp): each kind's limit,
// to the exact edge; a slack that no longer meets timing, whatever the
// noise; what is told by the runs' spread; more runs than are kept; and
// what every comparison by commit (the benchmarks' page, commands timed, an
// FPGA's trend, compile times, "What changed") says of one set of numbers.
#include <cmath>
#include <cstdio>
#include <string>
#include <tuple>
#include <vector>

#include "benchres.hpp"
#include "cmdbench.hpp"
#include "compiletimes.hpp"
#include "fpgahistory.hpp"
#include "numberchange.hpp"
#include "runfeed.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static const char* word(NumberVerdict v) {
    switch (v) {
        case NumberVerdict::kSame: return "same";
        case NumberVerdict::kBetter: return "better";
        case NumberVerdict::kWorse: return "worse";
        case NumberVerdict::kChanged: return "changed";
        case NumberVerdict::kUnknown: return "unknown";
    }
    return "?";
}

static std::string told(const char* name, const char* unit, const Measured& before, const Measured& now) { return word(number_change(before, now, number_rule(name, unit)).verdict); }

// Before and now, and back: "worse better".
static std::string both(const char* name, const char* unit, double before, double now) { return told(name, unit, {before}, {now}) + " " + told(name, unit, {now}, {before}); }

static void test_limits() {
    check("slack: 0.05 ns", both("synth: WNS", "ns", 0.5, 0.25), "worse better");
    check("slack: less", both("synth: WNS", "ns", 0.5, 0.46), "same same");
    check("slack: timing no longer met, by next to nothing", both("synth: WNS", "ns", 0.01, -0.01), "worse better");
    check("slack: 0 meets timing", both("WHS", "ns", 0, -0.001), "worse better");
    check("slack: both met", both("WHS", "ns", 0, 0.001), "same same");
    check("slack: failing, and a little more", both("WNS", "ns", -0.1, -0.11), "same same");
    // (However much its runs vary: no spread hides that.)
    check("slack: timing no longer met, within the spread", told("WNS", "ns", {0.01, 5}, {-0.01, 5}), "worse");
    check("slack: nor do the runs", told("WNS", "ns", {0.01, -1, {0.5, -0.5, 0.01, 0.2, -0.2}}, {-0.01, -1, {0.5, -0.5, -0.01, 0.2, -0.2}}), "worse");

    check("a resource: 2%", both("synth: Slice LUTs", "", 1000, 1020), "worse better");
    check("a resource: less", both("synth: Slice LUTs", "", 1000, 1019), "same same");
    check("a resource: the first", both("LUT", "", 0, 1), "worse better");
    check("a resource: half of one, of many", both("BRAM", "", 10, 10.5), "same same");
    check("a resource: half of one, of none", both("BRAM", "", 0, 0.5), "worse better");
    check("a clock: 2%", both("synth: Fmax clk", "MHz", 100, 98), "worse better");
    check("a clock: less", both("synth: Fmax clk", "MHz", 100, 98.5), "same same");
    check("power", both("synth: power", "W", 1, 1.03), "worse better");

    check("a time taken once: 1.3 times and 200 ms", both("build time: app", "s", 10, 13), "worse better");
    check("a time taken once: less than 1.3 times", both("build time: app", "s", 10, 12.9), "same same");
    check("a time taken once: less than 200 ms", both("test time: unit", "s", 0.1, 0.25), "same same");
    check("the same in ms", both("compile time", "ms", 400, 600) + ", " + both("compile time", "ms", 400, 599), "worse better, same same");

    check("a size: a byte", both("size: FLASH", "B", 4096, 4097), "worse better");
    check("a warning", both("warnings: app", "", 200, 201), "worse better");
    check("joules, no spread: 5%", both("energy: fft (pkg)", "J", 10, 10.6), "worse better");
    check("joules: less", both("energy: fft (pkg)", "J", 10, 10.4), "same same");
    check("line coverage: a tenth of a point", both("line coverage", "%", 80, 79.75), "worse better");
    check("line coverage: less", both("line coverage: api", "%", 80, 79.95), "same same");
    check("of no kind known: any difference, neither way better", both("x", "furlongs", 1, 1.0001), "changed changed");
    check("of no kind known: none", both("x", "furlongs", 1, 1), "same same");

    check("not known", told("WNS", "ns", {NAN}, {1}) + " " + told("WNS", "ns", {1}, {NAN}) + " " + told("size: x", "B", {INFINITY}, {1}), "unknown unknown unknown");
}

static void test_spread() {
    const auto rule = number_rule("bench: fft", "ms");
    check("a benchmark with no spread: more than 2%", both("bench: fft", "ms", 100, 102.5) + ", " + both("bench: fft", "ms", 100, 102), "worse better, same same");
    check("errors known: beyond both", told("bench: fft", "ms", {100, 1}, {104, 1}), "worse");
    check("errors known: within both", told("bench: fft", "ms", {100, 2}, {104, 2}), "same");
    check("errors known: never under 1%", told("energy: x (pkg)", "J", {100, 0}, {100.9, 0}) + " " + told("energy: x (pkg)", "J", {100, 0}, {101.5, 0}), "same worse");
    check("one's error known: the kind's limit", told("energy: x (pkg)", "J", {100, 0}, {104}), "same");
    check("a few runs: their means' errors", told("bench: fft", "ms", {1, -1, {1, 1.01, 0.99}}, {1, -1, {1.1, 1.11, 1.09}}) + " " + told("bench: fft", "ms", {1, -1, {1, 1.2, 0.8}}, {1, -1, {1.1, 1.3, 0.9}}), "worse same");

    const std::vector<double> runs = {100, 101, 99, 100, 102, 98}, later = {110, 111, 109, 110, 112, 108}, near = {101.5, 102.5, 100.5, 101.5, 103.5, 99.5};
    NumberChange c = number_change({100, -1, runs}, {110, -1, later}, rule);
    check("runs: apart", word(c.verdict), "worse");
    check("runs: what told", c.p > 0 && c.p < 0.05 && c.band >= 0.02 ? "p" : "not", "p");
    check("runs: back", word(number_change({110, -1, later}, {100, -1, runs}, rule).verdict), "better");
    check("runs: a little", word(number_change({100, -1, runs}, {101.5, -1, near}, rule).verdict), "same");
    // A machine that is slower at another time: every run with it.
    const std::vector<double> loose = {1.0, 1.05, 0.95, 1.1, 0.9, 1.02, 0.98, 1.07, 0.93, 1.0};
    std::vector<double> slower;
    for (const double x : loose) slower.push_back(x * 1.12);
    const Measured a{1, -1, loose}, b{1.12, -1, slower};
    check("runs: at another time, within twice what they vary by", word(number_change(a, b, rule).verdict), "same");
    check("runs: in turn, sure", word(number_change(a, b, rule, true).verdict), "worse");

    // More runs than are kept: what is kept says the same.
    std::vector<double> many, more;
    for (int i = 0; i < 5000; ++i) many.push_back(100 + (i * 37 % 1000) / 1000.0), more.push_back(104 + (i * 41 % 1000) / 1000.0);
    const std::vector<double> kept = samples_kept(many);
    check("kept: how many", std::to_string(kept.size()) + " " + std::to_string(samples_kept(runs).size()), "1000 6");
    check("kept: the lowest and the highest", std::to_string(kept.front() == 100 && kept.back() > 100.99), "1");
    check("kept: no fewer the second time", std::to_string(samples_kept(kept) == kept), "1");
    const NumberChange whole = number_change({100, -1, many}, {104, -1, more}, rule), of_kept = number_change({100, -1, kept}, {104, -1, samples_kept(more)}, rule);
    check("kept: the same verdict", std::string(word(whole.verdict)) + " " + std::to_string(whole.p == of_kept.p && whole.band == of_kept.band), "worse 1");
}

// What "What changed" says of a number.
static std::string digest(const std::vector<FeedMetric>& before, const std::vector<FeedMetric>& now) {
    std::string out;
    for (const FeedDelta& x : feed_digest("b", now, {}, "a", before, {}).metrics) out += (out.empty() ? "" : " ") + std::string(word(x.verdict));
    return out;
}

// One set of numbers, and each page's words for it.
static void test_all_agree() {
    // Benchmarks: with their runs, with a spread only, with neither.
    struct Bench {
        const char* what;
        BenchRow before, now;
        const char* want;
    };
    const std::vector<double> still = {100, 101, 99, 100, 102}, jitter = {101, 102, 100, 99, 101}, slow = {120, 121, 119, 120, 122}, hardly = {101.2, 102.3, 101.1, 101.4, 102.2};
    const auto one = [](double value, double stddev, u32 n) {
        BenchRow r("x", "ms");
        r.value = value, r.stddev = stddev, r.n = n;
        return r;
    };
    const auto row = [&](const std::vector<double>& samples) {
        BenchRow r = one(median_of(samples), standard_error(samples) * std::sqrt(static_cast<double>(samples.size())), static_cast<u32>(samples.size()));
        r.samples = samples;
        return r;
    };
    const Bench benches[] = {
        {"runs that jitter", row(still), row(jitter), "same"},
        {"runs slower", row(still), row(slow), "worse"},
        {"runs quicker", row(slow), row(still), "better"},
        {"runs hardly slower", row(still), row(hardly), "same"},
        {"a spread, within it", one(100, 10, 4), one(108, 10, 4), "same"},
        {"a spread, beyond it", one(100, 1, 4), one(108, 1, 4), "worse"},
        {"one number, 1.5%", one(100, -1, 1), one(101.5, -1, 1), "same"},
        {"one number, 3%", one(100, -1, 1), one(103, -1, 1), "worse"},
    };
    const auto sign = [](int v) { return std::string(v > 0 ? "worse" : v < 0 ? "better" : "same"); };
    for (const Bench& b : benches) {
        BenchRun before, now;
        before.rows = {b.before}, now.rows = {b.now};
        const std::vector<BenchChange> c = bench_compare(before, now);
        check(std::string("benchmarks' page: ") + b.what, c.size() == 1 ? sign(c[0].verdict) : "?", b.want);
        check(std::string("What changed: ") + b.what, digest(bench_metrics(before), bench_metrics(now)), b.want);
        if (b.before.samples.empty()) continue;
        CmdBench was, is;
        was.commands.push_back({"x", b.before.samples, 0, 0}), is.commands.push_back({"x", b.now.samples, 0, 0});
        check(std::string("commands timed: ") + b.what, sign(cmdbench_against(is.commands[0], was.commands[0], false).verdict), b.want);
        check(std::string("What changed, commands: ") + b.what, digest(cmdbench_metrics(was), cmdbench_metrics(is)), b.want);
    }

    // An FPGA's: its trend, and the numbers as a build keeps them.
    struct Fpga {
        TrendMetric m;
        const char* kept;
        double before, now;
        const char* want;
    };
    const auto metric = [](const char* name, const char* unit) {
        TrendMetric m;
        m.name = name, m.unit = unit;
        return m;
    };
    const Fpga fpga[] = {
        {metric("LUT", ""), "synth: Slice LUTs", 1000, 1010, "same"},
        {metric("LUT", ""), "synth: Slice LUTs", 1000, 1030, "worse"},
        {metric("WNS", "ns"), "synth: WNS", 0.5, 0.48, "same"},
        {metric("WNS", "ns"), "synth: WNS", 0.01, -0.01, "worse"},
        {metric("WNS", "ns"), "synth: WNS", -0.01, 0.01, "better"},
        {metric("Fmax clk", "MHz"), "synth: Fmax clk", 100, 99, "same"},
        {metric("Fmax clk", "MHz"), "synth: Fmax clk", 100, 95, "worse"},
        {metric("power", "W"), "synth: power", 0.5, 0.505, "same"},
        {metric("power", "W"), "synth: power", 0.5, 0.45, "better"},
    };
    for (const Fpga& f : fpga) {
        check(std::string("FPGA trend: ") + f.kept, word(trend_verdict(f.m, f.before, f.now)), f.want);
        check(std::string("What changed: ") + f.kept, digest({{f.kept, f.before, f.m.unit}}, {{f.kept, f.now, f.m.unit}}), f.want);
    }

    // Compile times.
    for (const auto& [before, now, want] : {std::tuple{1000.0, 1250.0, "same"}, {1000.0, 1350.0, "worse"}, {100.0, 290.0, "same"}, {400.0, 600.0, "worse"}}) {
        const CompileGrowth g = compile_growth({{"a.o", "a", 1, before}, {"a.o", "b", 2, now}});
        check("compile times: " + std::to_string(now), g.files.empty() ? "same" : "worse", want);
        check("What changed: " + std::to_string(now), digest({{"compile time", before, "ms"}}, {{"compile time", now, "ms"}}), want);
    }
}

int main() {
    test_limits();
    test_spread();
    test_all_agree();
    if (!failed) std::printf("numberchange: all passed\n");
    return failed ? 1 : 0;
}

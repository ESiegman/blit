// A chart's ticks and numbers as they are written (src/editor/chart.hpp):
// each tick's word tells it from the next, short where it can be.
#include <cmath>
#include <cstdio>
#include <set>
#include <string>

#include "chart.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string ticks(double lo, double hi) {
    std::vector<std::string> words;
    chart_ticks(lo, hi, false, 6, &words);
    std::string out;
    for (const std::string& w : words) out += (out.empty() ? "" : " ") + w;
    return out;
}

int main() {
    check("a narrow range of large numbers", ticks(50000, 50100), "50k 50.02k 50.04k 50.06k 50.08k 50.1k");
    check("narrower than a unit's decimals", ticks(50000, 50010), "50000 50002 50004 50006 50008 50010");
    check("up to 1 million", ticks(0, 1e6), "0 200k 400k 600k 800k 1M");
    check("halves of a unit", ticks(0, 2.5e6), "0 500k 1M 1.5M 2M 2.5M");
    check("either side of 10,000", ticks(9990, 10010), "9990 9995 10000 10005 10010");
    check("below 0", ticks(-50100, -50000), "-50.1k -50.08k -50.06k -50.04k -50.02k -50k");
    check("small ones, as they were", ticks(0, 1), "0.0 0.2 0.4 0.6 0.8 1.0");
    for (const auto& [lo, hi] : {std::pair{0.0, 1e24}, {1e9, 1e9 + 10}, {0.0, 1e-14}, {999'900.0, 1'000'100.0}, {-1e7, 1e7}, {1e22, 1.001e22}}) {
        std::vector<std::string> words;
        const size_t n = chart_ticks(lo, hi, false, 6, &words).size();
        check("each its own word: " + ticks(lo, hi), std::to_string(std::set<std::string>(words.begin(), words.end()).size()), std::to_string(n));
    }
    check("rounded up to the next unit", chart_number(999'999) + " " + chart_number(-999'999) + " " + chart_number(9999.9) + " " + chart_number(999.6e6), "1M -1M 10k 1G");
    check("as they were", chart_number(12'345) + " " + chart_number(1234) + " " + chart_number(0.5) + " " + chart_number(2.1e6), "12.3k 1234 0.5 2.1M");
    check("past the last unit", chart_number(1e24), "1e+24");
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("chart ticks: ok\n");
    return 0;
}

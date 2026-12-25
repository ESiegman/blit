// What running a cell took, said (cellcost.hpp).
#include "cellcost.hpp"

#include <cstdio>

using namespace blit;

static int failed = 0, passed = 0;
static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return void(++passed);
    std::printf("FAIL: %s\n  got:  %s\n  want: %s\n", what, got.c_str(), want.c_str());
    ++failed;
}

int main() {
    constexpr u64 M = 1u << 20;
    const auto said = [](CellCost now, CellCost was = {}) { return cell_cost_text({now, was}); };
    check("not run", said({}), "");
    check("time alone", said({3.21}), "3.2 ms");
    check("  ms", said({417.4}), "417 ms");
    check("  s", said({1234}), "1.2 s");
    check("  nearly a second", said({999.7}), "1.0 s");
    check("  minutes", said({125'000}), "2 min 5 s");
    check("  hours", said({7'500'000}), "2 h 5 min");
    check("as it was: not said", said({1234}, {1290}), "1.2 s");
    check("  another", said({1234}, {3300}), "1.2 s (was 3.3 s)");
    check("  a few ms are not a change", said({5}, {19}), "5.0 ms");
    check("too little memory", said({5, 100 * M, 100 * M + 4096, 100 * M}), "5.0 ms");
    check("all of it kept", said({5, 100 * M, 440 * M, 438 * M}), "5.0 ms \xC2\xB7 +338 MB kept");
    check("most of it given back", said({5, 100 * M, 440 * M, 120 * M}), "5.0 ms \xC2\xB7 +340 MB at its peak \xC2\xB7 +20 MB kept");
    check("less in use than before", said({5, 900 * M, 900 * M, 500 * M}), "5.0 ms \xC2\xB7 \xE2\x88\x92" "400 MB kept");
    check("more than it was", said({5, 100 * M, 2148 * M, 100 * M}, {5, 100 * M, 300 * M, 100 * M}), "5.0 ms \xC2\xB7 +2.0 GB at its peak (was +200 MB)");
    check("none now", said({5, 100 * M, 100 * M, 100 * M}, {5, 100 * M, 150 * M, 149 * M}), "5.0 ms \xC2\xB7 no memory kept (was +49 MB)");
    check("a first run beside one with no memory known", said({5, 100 * M, 140 * M, 140 * M}, {5}), "5.0 ms \xC2\xB7 +40 MB kept");
    CellCosts costs;
    costs.ran({10}), costs.ran({500});
    check("run twice", cell_cost_text(costs), "500 ms (was 10 ms)");
    check("a table", cell_costs_csv({{3, "x = \"a\"", {{1500, 100 * M, 140 * M, 120 * M}, {1000, 90 * M, 100 * M, 95 * M}}}, {9, "y", {{20}, {}}}, {12, "never", {}}}),
          "line,cell,time (s),before (s),change (s),peak (MB),before (MB),kept (MB),kernel after (MB)\n"
          "3,\"x = \"\"a\"\"\",1.500,1.000,+0.500,40.0,10.0,20.0,120.0\n"
          "9,\"y\",0.020,,,,,,\n");
    check("a cell in a line", cell_said("# load it\n\n  x = load()\ny = 2\n"), "x = load()");
    check("  only remarks", cell_said("# load it\n"), "# load it");
    const std::string now = "axbxa";
    const auto nearest = [&](char c, size_t at) { return std::to_string(nearest_cell(now.size(), at, [&](size_t k) { return now[k] == c; }, [&](size_t k) { return now[k] != 'x'; })); };
    check("the same, nearest", nearest('a', 3), "4");
    check("  the first of two as near", nearest('a', 2), "0");
    check("  changed: the one there", nearest('q', 2), "2");
    check("  none that could be it", nearest('q', 1), "5");
    check("  past the end", nearest('q', 9), "5");
    std::printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}

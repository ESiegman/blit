// A PPK2 recording's energy per region (energy.hpp): read whole, and read in
// pieces cut anywhere, as a recording of gigabytes is: the same answer.
#include <cstdio>
#include <string>

#include "energy.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

int main() {
    // 1 mA, and 5 mA while D0 is high: twice, 10 ms each.
    std::string vcd = "$comment blit ppk2 mode=ampere mv=3000 $end\n$timescale 1us $end\n$scope module ppk2 $end\n$var real 64 a current_uA $end\n$var wire 1 d D0 $end\n$upscope $end\n$enddefinitions $end\n";
    for (int ms = 0; ms < 100; ++ms) {
        const bool high = ms % 50 < 10;
        if (ms % 50 == 0) vcd += "#" + std::to_string(ms * 1000) + "\n1d\n";
        if (ms % 50 == 10) vcd += "#" + std::to_string(ms * 1000) + "\n0d\n";
        vcd += "#" + std::to_string(ms * 1000 + 990) + "\r\nr" + (high ? "5000" : "1000") + " a\r\n";
    }
    const std::string whole = energy_markdown(energy_regions(vcd, 3300, {"radio"}), "");
    check("each pass: 5 mA x 3 V x 10 ms", whole.find("| radio | D0 | 2 | 150.0 \xC2\xB5J |") != std::string::npos ? "yes" : whole, "yes");
    for (const size_t piece : {size_t{1}, size_t{7}, size_t{4096}}) {
        EnergyReader r(3300, {"radio"});
        for (size_t at = 0; at < vcd.size(); at += piece) r.feed(std::string_view(vcd).substr(at, piece));
        check("in pieces of " + std::to_string(piece), energy_markdown(r.report(), ""), whole);
    }
    EnergyReader other(3300, {});
    check("no more wanted of what is not a recording", other.feed("$var wire 1 ! clk $end\n$enddefinitions $end\n#0\n") ? "more" : other.report().why, "not a PPK2 recording (no current_uA in it)");
    if (!failed) std::printf("energy: all passed\n");
    return failed ? 1 : 0;
}

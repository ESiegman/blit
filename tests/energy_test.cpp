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
    // As CSV: a line each time, an input that changes between two samples a
    // line of its own, one that changes at a sample on that sample's.
    const std::string head = "$var real 64 a current_uA $end\n$var real 64 b lowest_uA $end\n$var real 64 c highest_uA $end\n$var wire 1 d D0 $end\n$var wire 1 e D1 $end\n$enddefinitions $end\n";
    const std::string rec = head + "#0\n0d\n0e\n#90\nr1000.5 a\nr900.0 b\nr1100.0 c\n#150\n1d\n#190\n1e\n#190\nr5000.0 a\nr1000.0 b\nr5100.0 c\n";
    const std::string want = "seconds,current_uA,lowest_uA,highest_uA,\"radio, send\",D1\n0.000000,,,,0,0\n0.000090,1000.5,900.0,1100.0,0,0\n0.000150,,,,1,0\n0.000190,5000.0,1000.0,5100.0,1,1\n";
    for (const size_t piece : {size_t{1}, size_t{7}, size_t{4096}}) {
        EnergyCsv c({"radio, send"});
        std::string got;
        for (size_t at = 0; at < rec.size(); at += piece) c.feed(std::string_view(rec).substr(at, piece), &got);
        c.end(&got);
        check("as CSV, in pieces of " + std::to_string(piece), got + std::to_string(c.samples()), want + "2");
    }
    std::string none;
    check("as CSV, not a recording", EnergyCsv({}).feed("$var wire 1 ! clk $end\n$enddefinitions $end\n#0\n", &none) ? "yes" : "no" + none, "no");
    if (!failed) std::printf("energy: all passed\n");
    return failed ? 1 : 0;
}

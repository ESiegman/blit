// SPICE (spice.hpp): ngspice's ASCII raw files read (tests/spice: real
// files from ngspice 45.2 on rc.cir and ac.cir), the transient one as a
// VCD, the page: the operating point's values, the AC sweep's -3 dB point
// (1 kOhm, 1 nF: 159.2 kHz), a transient's ranges.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "spice.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string slurp(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/spice";
    check("netlist names", std::string(spice_path("a.cir") ? "y" : "n") + (spice_path("b.sp") ? "y" : "n") + (spice_path("c.spice") ? "y" : "n") + (spice_path("d.cpp") ? "y" : "n"), "yyyn");

    const auto tr = spice_raw(slurp(dir + "/rc.raw"));
    check("one transient plot", std::to_string(tr.size()) + " " + (tr.empty() ? "" : tr[0].name), "1 Transient Analysis");
    if (tr.empty()) return 1;
    check("its variables", tr[0].vars.size() == 4 ? tr[0].vars[1].first + "/" + tr[0].vars[1].second + " " + tr[0].vars[3].first + "/" + tr[0].vars[3].second : "?", "v(in)/voltage i(v1)/current");
    check("its points", std::to_string(tr[0].re.size()), "12");
    char b[64];
    std::snprintf(b, sizeof b, "%.6g %.6g", tr[0].re[1][0], tr[0].re[1][1]);
    check("a point's values", b, "1e-11 0.033");
    const std::string vcd = spice_vcd(tr[0]);
    check("the VCD's header", has(vcd, "$timescale 1fs $end") && has(vcd, "$scope module voltages $end") && has(vcd, "$var real 64 # v(out) $end") && has(vcd, "$scope module currents $end") ? "yes" : vcd.substr(0, 400), "yes");
    check("its times in femtoseconds", has(vcd, "\n#10000\nr0.033 \"") ? "yes" : vcd.substr(0, 600), "yes");
    check("not for an AC plot", spice_vcd(spice_raw(slurp(dir + "/ac.raw"))[0]), "");

    const auto ac = spice_raw(slurp(dir + "/ac.raw"));
    check("an AC plot and the operating point", std::to_string(ac.size()) + " " + (ac.size() == 2 ? ac[0].name + "|" + ac[1].name : ""), "2 AC Analysis|Operating Point");
    if (ac.size() != 2) return 1;
    check("complex", std::string(ac[0].complex ? "yes" : "no") + " " + std::to_string(ac[0].re.size()) + " " + std::to_string(ac[0].im.size()), "yes 16 16");
    std::snprintf(b, sizeof b, "%.6g", ac[0].im[0][2]);
    check("an imaginary part", b, "-0.00628294");
    const std::string md = spice_markdown(ac, "ac.cir");
    check("-3 dB at 159 kHz", has(md, "| v(out) | 0.00 dB | 159") || has(md, "| v(out) | 0.00 dB | 160") ? "yes" : md, "yes");
    check("the operating point's values", has(md, "| v(out) | 1 V |") && has(md, "## Operating Point") ? "yes" : md, "yes");
    const std::string mt = spice_markdown(tr, "rc.cir");
    check("a transient's ranges", has(mt, "| v(in) | 0 V |") && has(mt, "12 points, time from 0 s to") ? "yes" : mt, "yes");
    check("no analysis", has(spice_markdown({}, "x.cir"), "no results") ? "yes" : "no", "yes");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("spice: all passed\n");
    return failed ? 1 : 0;
}

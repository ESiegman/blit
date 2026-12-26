// SPICE (spice.hpp): ngspice's ASCII raw files read (tests/spice: real
// files from ngspice 45.2 on rc.cir and ac.cir), the transient one as a
// VCD, the page: the operating point's values, the AC sweep's -3 dB point
// (1 kOhm, 1 nF: 159.2 kHz), a transient's ranges.
#include <algorithm>
#include <cmath>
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

    // -3 dB is from each voltage's peak, on whichever side it falls: a
    // high-pass and a band-pass of 1 kHz (their real parts alone: the gain).
    SpicePlot f;
    f.name = "AC Analysis", f.complex = true;
    f.vars = {{"frequency", "frequency"}, {"v(low)", "voltage"}, {"v(high)", "voltage"}, {"v(band)", "voltage"}};
    for (int i = 0; i <= 600; ++i) {
        const double hz = std::pow(10.0, i / 100.0), x = hz / 1000.0;
        f.re.push_back({hz, 1 / std::sqrt(1 + x * x), x / std::sqrt(1 + x * x), 1 / std::sqrt(1 + (x - 1 / x) * (x - 1 / x))});
        f.im.push_back({0, 0, 0, 0});
    }
    const std::string fm = spice_markdown({f}, "f.cir");
    const auto row = [&fm](const std::string& name) {
        const size_t at = fm.find("| " + name + " |");
        return at == std::string::npos ? fm : fm.substr(at, fm.find('\n', at) - at);
    };
    // (1 kHz; and the band's edges, 1 kHz times (sqrt 5 - 1) / 2 and (sqrt 5 + 1) / 2)
    check("a low-pass's -3 dB", has(row("v(low)"), "| 1 kHz |") || has(row("v(low)"), "| 1000 Hz |") ? "yes" : row("v(low)"), "yes");
    check("a high-pass's", has(row("v(high)"), "| -60.00 dB | 1 kHz |") || has(row("v(high)"), "| -60.00 dB | 1000 Hz |") ? "yes" : row("v(high)"), "yes");
    check("a band-pass's, both", has(row("v(band)"), "618") && has(row("v(band)"), " to 1.6") ? "yes" : row("v(band)"), "yes");

    // A run that was stopped: a point half written, a number cut short, or
    // the header still without its number of points.
    const std::string whole = slurp(dir + "/rc.raw");
    const auto cut = [&](const std::string& raw) {
        const std::vector<SpicePlot> p = spice_raw(raw);
        if (p.size() != 1) return std::to_string(p.size()) + " plots";
        size_t least = p[0].vars.size();
        for (const std::vector<double>& point : p[0].re) least = std::min(least, point.size());
        const std::string page = spice_markdown(p, "rc.cir");  // (it must stand every one of them)
        return std::to_string(p[0].re.size()) + " of " + std::to_string(p[0].said) + (least < p[0].vars.size() ? ", short" : "") + (p[0].cut ? ", cut" : "") + (has(page, "Cut off") ? ", said" : "") + (spice_vcd(p[0]).empty() ? ", no VCD" : "");
    };
    check("whole", cut(whole), "12 of 12");
    check("cut in a point", cut(whole.substr(0, whole.rfind("\n\t2.468"))), "11 of 12, cut, said");
    check("cut in a number", cut(whole.substr(0, whole.size() - 6)), "11 of 12, cut, said");
    std::string endless = whole;
    const size_t points = endless.find("No. Points: ");
    endless.replace(points, endless.find('\n', points) - points, "No. Points: 0       ");
    check("stopped before its header was written again", cut(endless), "12 of 0, cut, said");
    check("cut before its points", cut(whole.substr(0, whole.find("Values:"))), "0 of 12, cut, said, no VCD");
    std::string worst;
    for (size_t n = 0; n < whole.size(); ++n)
        if (const std::string c = cut(whole.substr(0, n)); has(c, "short") || (has(c, " of ") && !has(c, "cut, said"))) worst = std::to_string(n) + ": " + c;
    check("cut anywhere", worst, "");
    // Another plot after one that was cut (its last point half there).
    const std::vector<SpicePlot> after = spice_raw(whole.substr(0, whole.rfind("\n\t2.468") + 1) + slurp(dir + "/ac.raw"));
    check("the plots after a cut one", std::to_string(after.size()) + " " + (after.size() == 3 ? std::to_string(after[0].re.size()) + " " + std::to_string(after[1].re.size()) + " " + after[2].name : ""), "3 11 16 Operating Point");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("spice: all passed\n");
    return failed ? 1 : 0;
}

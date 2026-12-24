// A fixed-point run compared with a floating-point one (fixcompare.hpp):
// how far apart they may be, from when they are not that close, and how;
// the two tables, and what MATLAB writes of a model run twice.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "fixcompare.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// A hundred values a tenth of a second apart, `fixed` made of each floating one.
template <class Float, class Fixed>
static FixSignal signal(Float value, Fixed fixed) {
    FixSignal s;
    for (int k = 0; k < 100; ++k) {
        const double t = k / 10.0;
        s.t.push_back(t), s.ft.push_back(t);
        s.fv.push_back(value(t));
        s.v.push_back(fixed(t, value(t)));
    }
    return s;
}
static std::string num(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}
static double step(double v, double by) { return std::floor(v / by) * by; }

int main() {
    FixTolerance tol;
    std::string read;
    for (const char* t : {"2 steps", "1 lsb", "0.1%", "0.01", "", "two", "-1", "3 volts"}) read += fix_tolerance_read(t, &tol) ? std::to_string(tol.kind) + " " + num(tol.by) + "; " : "no; ";
    check("tolerances", read, "0 2; 0 1; 1 0.001; 2 0.01; no; no; no; no; ");

    auto wave = [](double t) { return std::sin(t); };
    auto said = [](const FixSignal& s, const char* t = "2 steps") {
        FixTolerance k;
        (void)fix_tolerance_read(t, &k);
        return fix_said(s, fix_compare(s, k));
    };
    FixSignal s = signal(wave, [](double, double v) { return step(v, 1.0 / 256); });
    s.type = "sfix16_En8", s.step = 1.0 / 256, s.lo = -128, s.hi = 128 - 1.0 / 256;
    check("rounded", said(s), "agrees: 0.003873 apart at most (0.9914 steps of sfix16_En8)");
    check("too coarse for what is asked", said(s, "0.001"), "is too far apart from 0.1 s: 0.003873 apart at most (0.9914 steps of sfix16_En8)");
    s.type.clear(), s.step = 0;
    check("its step seen in its values", said(s).substr(said(s).rfind('(')), "(0.9914 steps of 0.003906)");
    for (double& v : s.v) v = std::strtod(num(v).c_str(), nullptr);
    check("and in values cut to six digits", said(s).substr(said(s).rfind(" of ")), " of 0.003906)");
    for (double& v : s.v) v = 0;
    check("nothing seen in one that stays at 0: 0.1% it is", said(s).substr(0, 20), "is too far apart fro");
    s = signal(wave, [](double t, double v) { return step(v + 0.01 * t, 1.0 / 256); });
    s.type = "sfix16_En8", s.step = 1.0 / 256;
    check("one that leaks", said(s), "drifts from 1.2 s: 0.09816 apart at most (25.13 steps of sfix16_En8)");
    s = signal([](double t) { return t; }, [](double, double v) { return std::min(v, 4 - 1.0 / 256); });
    s.type = "sfix10_En8", s.step = 1.0 / 256, s.lo = -4, s.hi = 4 - 1.0 / 256;
    check("one at the end of its range", said(s), "is at the end of its range from 4.1 s: 5.904 apart at most (1511 steps of sfix10_En8)");
    s.v = signal([](double t) { return t; }, [](double, double v) { return v >= 4 ? v - 8 : v; }).v;
    for (double& v : s.v) v = v >= 4 ? v - 8 : v;
    check("one that goes round", said(s).substr(0, 32), "goes round its range from 4 s: 8");
    s = signal(wave, [](double, double v) { return v; });
    check("the same", said(s), "the same in both");
    s.v[40] = std::nan("");
    check("no number in one of them", said(s, "0.1").substr(0, 27), "is too far apart from 4 s: ");
    // Fewer times in one: the value there was is held.
    s = {};
    s.t = {0, 1, 2, 3}, s.v = {0, 0, 2, 2}, s.ft = {0, 2}, s.fv = {0, 2};
    check("held between times", said(s), "the same in both");
    check("nothing to compare", said({}), "not in both runs");

    // Tables.
    FixTable a, b;
    std::string why;
    bool ok = fix_table_read("time,Kp,Out\n0,1,2\r\n0.5,1.5,\n", &a, &why);
    check("a table", std::to_string(ok) + " " + std::to_string(a.names.size()) + " " + a.names[1] + " " + num(a.t[1]) + " " + num(a.columns[0][1]) + (std::isnan(a.columns[1][1]) ? " empty" : ""),
          "1 2 Out 0.5 1.5 empty");
    ok = fix_table_read("Out\tKp\n1\t2\n3\t4\n", &b, &why);
    check("with no time", std::to_string(ok) + std::to_string(b.timed) + " " + num(b.t[1]), "10 1");
    const std::vector<FixSignal> both = fix_tables(a, b);
    check("the columns both have", std::to_string(both.size()) + " " + both[0].name + " " + both[1].name, "2 Kp Out");
    std::string bad;
    for (const char* t : {"1,2\n3,4\n", "t,a\n0,x\n", "t,a\n0\n", "t,a\n", "t\n0\n"}) bad += fix_table_read(t, &a, &why) ? "read; " : why + "; ";
    check("why not", bad, "its first row has no names, only numbers; line 2: \"x\" is not a number; line 2 has 1 of its 2 columns; it has no rows of numbers; it has a time and no signals; ");

    // MATLAB's.
    const double numbers[] = {9, 9, 0, 1, 0.5, 0.75, 0, 0.5};
    std::string bytes(sizeof numbers, '\0');
    std::memcpy(bytes.data(), numbers, sizeof numbers);
    std::vector<FixSignal> run;
    const char* json = "{\"signals\":{\"sid\":\"5\",\"port\":1,\"name\":\"\",\"type\":\"sfix8_En2\",\"step\":0.25,\"lo\":-32,\"hi\":31.75,\"at\":2,\"n\":2,\"fn\":1}}";
    ok = fix_run_read(json, bytes, &run, &why);
    check("one signal of a run", std::to_string(ok) + " " + run[0].sid + " " + num(run[0].v[1]) + " " + num(run[0].fv[0]) + " " + num(run[0].hi), "1 5 0.75 0.5 31.75");
    run.clear();
    ok = fix_run_read(json, bytes.substr(0, 40), &run, &why);
    check("one cut short", std::to_string(ok) + " " + why, "0 its numbers are cut short");
    ok = fix_run_read("{\"signals\":[]}", "", &run, &why);
    check("none", std::to_string(ok) + std::to_string(run.size()), "10");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("fixcompare: all passed\n");
    return failed ? 1 : 0;
}

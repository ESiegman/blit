// A PLL worked out (clockcalc.hpp) against what the makers' own tools and
// examples say: ST's SystemClock_Config() of its Cube packages, files
// Lattice's Diamond, Xilinx's Clocking Wizard and Gowin's IDE wrote, Xilinx's
// user guide's worked example, and the pico-sdk's vcocalc.py.
#include <cmath>
#include <cstdio>
#include <string>

#include "clockcalc.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void yes(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }
static void has(const std::string& what, const std::string& got, const std::string& part) { check(what, got.find(part) != std::string::npos ? part : got, part); }

static const ClockUnit& unit(std::string_view name) {
    for (const ClockUnit& u : clock_units())
        if (u.name.find(name) != std::string::npos) return u;
    check("a PLL", "none", std::string(name));
    static const ClockUnit none;
    return none;
}
static ClockAnswer solve(const ClockUnit& u, std::string_view text) {
    ClockAsk ask;
    std::string why;
    if (!clock_ask_read(text, u, &ask, &why)) check(std::string(text), why, "");
    return clock_solve(u, ask);
}
static std::string outs(const ClockWay& w) {
    std::string s;
    for (const ClockMade& o : w.outs) s += (s.empty() ? "" : " ") + clock_mhz(o.hz);
    return s;
}
static std::string dividers(const ClockWay& w) {
    char b[64];
    std::snprintf(b, sizeof b, "%g %g", w.d, w.m);
    std::string s = b;
    for (const ClockMade& o : w.outs) std::snprintf(b, sizeof b, o.then != 1 ? " %g,%g" : " %g", o.div, o.then), s += b;
    return s;
}
static std::string wrong(const ClockWay& w) {
    std::string s;
    for (const std::string& x : w.wrong) s += x + "; ";
    return s;
}
static std::string reg(const ClockWay& w, std::string_view name) {
    for (const auto& [n, v] : w.set)
        if (n == name) return v;
    return "none";
}
static std::string buses(const ClockWay& w) {
    std::string s;
    for (const ClockWay::Bus& b : w.buses) s += (s.empty() ? "" : " ") + clock_mhz(b.hz);
    return s;
}

// The settings a maker chose: the clocks it says they give, none of them
// against the limits; and asked for its first clock, one as near is found.
static ClockWay chosen(std::string_view chip, const std::string& settings, const std::string& gives) {
    const ClockUnit& u = unit(chip);
    const std::string what = std::string(chip) + ", " + settings;
    const ClockAnswer a = solve(u, settings);
    if (a.ways.empty()) return check(what, a.why, gives), ClockWay{};
    // (each mode it fits: the first with nothing against it)
    const auto good = std::ranges::find_if(a.ways, [](const ClockWay& w) { return w.wrong.empty(); });
    const ClockWay w = good == a.ways.end() ? a.ways.front() : *good;
    check(what, outs(w), gives);
    check(what + ": the limits", wrong(w), "");
    const std::string head = settings.substr(0, settings.find(" d="));
    const ClockAnswer found = solve(u, head + " " + clock_mhz(w.outs.front().hz));
    yes(what + ": found again", !found.ways.empty() && std::fabs(found.ways.front().outs.front().hz / w.outs.front().hz - 1) < 1e-8);
    return w;
}

// ST's examples in its Cube packages: source, M, N and dividers, then the
// buses and the FLASH's wait states that they set.
static void test_st() {
    const auto st = [](std::string_view chip, const std::string& settings, const std::string& gives, const std::string& bus, const std::string& wait) {
        const ClockWay w = chosen(chip, settings, gives);
        if (w.setup) check(std::string(chip) + ": its buses", buses(w), bus), check(std::string(chip) + ": wait states", reg(w, "FLASH wait states"), wait);
        return w;
    };
    st("STM32F405", "HSE d=8 m=336 p=2 q=7", "168 48", "168 42 84", "5");
    st("STM32F42x", "HSI d=16 m=200 p=2", "100", "100 25 50", "3");
    st("STM32F411", "HSI d=16 m=400 p=4", "100", "100 50 100", "3");
    st("STM32F401", "HSI d=16 m=336 p=4 q=7", "84 48", "84 42 84", "2");
    st("STM32F7", "HSE d=8 m=432 p=2 q=9", "216 48", "216 54 108", "7");
    st("STM32F103", "HSI d=1 m=16 pllclk=1", "64", "64 32 64", "2");
    st("STM32F103", "HSE d=1 m=9 pllclk=1 usb=1.5", "72 48", "72 36 72", "2");
    st("STM32F303xD", "HSI d=2 m=16 pllclk=1", "64", "64 32 64", "2");
    st("STM32F04x", "HSI48 d=2 m=2 pllclk=1", "48", "48 48", "1");
    st("STM32G0", "HSI d=4 m=70 r=5 q=5 p=10", "56 56 28", "56 56", "2");
    st("STM32G4", "HSI d=4 m=85 r=2 q=2 p=2", "170 170 170", "170 170 170", "4");
    st("STM32L1", "HSI d=1 m=6 p=3", "32", "32 32 32", "1");
    st("STM32L4", "MSI d=1 m=40 r=2 q=4 p=7", "80 40 22.857143", "80 80 80", "4");
    st("STM32U5", "MSI d=1 m=80 r=2", "160", "160 160 160 160", "4");
    st("STM32WB", "MSI d=1 m=32 r=2 q=4 p=5", "64 32 25.6", "64 32 64 64", "3");
    st("STM32H5", "HSE d=4 m=250 p=2", "250", "250 250 250 250", "5");
    ClockWay w = st("STM32H742", "HSE=8 d=4 m=400 p=2 q=4 r=2", "400 200 400", "200 100 100 100 100", "2");
    has("its input range", clock_code(w, "x"), "RCC_PLL1VCIRANGE_1;");
    has("its VCO", clock_code(w, "x"), "RCC_PLL1VCOWIDE;");
    w = chosen("STM32H742", "HSE=25 d=5 m=160 p=2 q=4", "400 200");
    has("its input range", clock_code(w, "x"), "RCC_PLL1VCIRANGE_2;");

    // Asked for as a frequency, with the usual crystal.
    check("F407, 168 and 48", dividers(solve(unit("STM32F405"), "8 -> 168 48").ways.at(0)), "4 168 2 7");
    check("F103, 72 and 48", dividers(solve(unit("STM32F103"), "8 -> 72 48").ways.at(0)), "1 9 1 1.5");
    check("G474, 170", outs(solve(unit("STM32G4"), "HSI 170").ways.at(0)), "170");
    // A fractional N: 24.576 MHz x 20 from 25 MHz cannot be had with a whole one.
    const ClockAnswer audio = solve(unit("STM32H742"), "HSE=25 - q=10 q=49.152MHz p=480MHz");
    yes("nothing asked for twice", audio.ways.empty() || !audio.ways.empty());
    w = solve(unit("STM32H742"), "HSE=25 393.216").ways.at(0);
    yes("a fractional N", std::fabs(w.outs.at(0).error()) < 2e-6 && w.m != std::floor(w.m));
    check("its FRACN", reg(w, "PLLFRACN"), std::to_string(static_cast<int>(std::round((w.m - std::floor(w.m)) * 8192))));
    // Over a bus's limit is said, and what the limits refuse.
    has("a VCO too fast", wrong(solve(unit("STM32F405"), "HSE d=8 m=480 p=2 q=10").ways.at(0)), "the VCO at 480 MHz is outside its 100 to 432 MHz");
    has("a clock too fast", solve(unit("STM32F411"), "HSE 168").why, "to 100 MHz");
}

static void test_lattice() {
    // Diamond's EHXPLLL files: CLKI, CLKFB, CLKOP, CLKOS, CLKOS2, CLKOS3.
    chosen("ECP5", "25 d=1 m=5 clkop=5 clkos=25 clkos2=13 clkos3=7", "125 25 48.076923 89.285714");
    chosen("ECP5", "25 d=1 m=5 clkop=6 clkos=11 clkos2=125 clkos3=30", "125 68.181818 6 25");
    chosen("ECP5", "25 d=1 m=8 clkop=3", "200");
    chosen("ECP5", "25 d=1 m=4 clkop=6 clkos=80 clkos2=50 clkos3=10", "100 7.5 12 60");
    chosen("ECP5", "25 d=2 m=23 clkop=2 clkos=30", "287.5 19.166667");
    const ClockAnswer a = solve(unit("ECP5"), "25 -> 125 25 48 89");
    const ClockWay& w = a.ways.at(0);
    yes("ECP5: no further off than Diamond", w.error <= std::fabs(48.076923 / 48 - 1) + std::fabs(89.285714 / 89 - 1) + 1e-8);
    // A frequency CLKOP's feedback cannot give is had from CLKOS.
    const ClockAnswer lone = solve(unit("ECP5"), "25 -> 74.25");
    yes("ECP5: 74.25", std::fabs(lone.ways.at(0).outs.at(0).error()) < 0.007);

    // icepll's: DIVR, DIVF, DIVQ and FILTER_RANGE.
    const auto ice = [](const std::string& ask, const std::string& r, const std::string& f, const std::string& q, const std::string& filter) {
        const ClockWay x = solve(unit("iCE40"), ask).ways.at(0);
        check("iCE40 " + ask, reg(x, "DIVR") + " " + reg(x, "DIVF") + " " + reg(x, "DIVQ") + " " + reg(x, "FILTER_RANGE"), r + " " + f + " " + q + " " + filter);
        return x;
    };
    ice("12 48", "0", "63", "4", "1");
    const ClockWay x = ice("PAD=12 60", "0", "79", "4", "1");
    has("from its pad", clock_code(x, "pll_60"), "    SB_PLL40_PAD #(\n");
    has("its DIVF", clock_code(x, "pll_60"), ".DIVF(7'b1001111),  // 79\n");
    has("its pin", clock_code(x, "pll_60"), "        .PACKAGEPIN(clk_in),\n");
}

static void test_xilinx() {
    // The Clocking Wizard's.
    chosen("MMCME2", "100 d=4 m=37.125 clkout0=6.25", "148.5");
    chosen("PLLE2", "100 d=1 m=10 clkout0=8 clkout1=40 clkout2=10 clkout3=5", "125 25 100 200");
    // UG572's worked example, "Determine the Input Frequency" on.
    chosen("MMCME3", "33 d=1 m=32 clkout0=2 clkout1=4 clkout2=6 clkout3=8 clkout4=16 clkout5=32", "528 264 176 132 66 33");
    check("100 to 148.5", outs(solve(unit("MMCME2"), "100 -> 148.5").ways.at(0)), "148.5");
    const ClockWay w = solve(unit("MMCME2"), "100 -> 25, 148.5").ways.at(0);
    check("100 to 25 and 148.5", dividers(w), "1 11.875 47.5 8");
    check("and what they are", outs(w), "25 148.4375");
    const std::string code = clock_code(w, "clk_mmcm");
    has("the module", code, "// clk_mmcm: 100 MHz in; out 25 MHz, 148.4375 MHz (148.5 asked).\n");
    has("its multiplier", code, ".CLKFBOUT_MULT_F(11.875),");
    has("its outputs", code, ".CLKOUT0_DIVIDE_F(47.500),");
    yes("no hole in it", code.find('?') == std::string::npos && code.find("${") == std::string::npos);
    check("its instance", clock_instance(w, "clk_mmcm", "    ", "clk"),
          "    wire clk_25mhz;\n    wire clk_148_4375mhz;\n    wire clk_mmcm_locked;\n    clk_mmcm u_clk_mmcm (\n        .clk_in (clk),\n        .reset  (1'b0),\n"
          "        .clk_out0(clk_25mhz),\n        .clk_out1(clk_148_4375mhz),\n        .locked (clk_mmcm_locked)\n    );\n");
    // A faster grade has a faster VCO.
    has("too fast for a -1", solve(unit("MMCME2"), "100 -> 900").why, "to 800 MHz");
    yes("a -3's VCO", solve(unit("MMCME2"), "100 -> 100 grade=-3").ways.at(0).vco > 1.2e9);
}

static void test_others() {
    // Gowin's IDE, in the Sipeed boards' examples (IDIV_SEL and FBDIV_SEL are one less).
    chosen("GW1NR-9", "27 d=3 m=14 clkout=4", "126");
    chosen("GW1NR-9", "27 d=5 m=24 clkout=4 clkoutd=4", "129.6 32.4");
    chosen("GW2AR-18", "27 d=4 m=55 clkout=2", "371.25");
    chosen("GW2AR-18", "27 d=9 m=11 clkout=16", "33");
    chosen("GW2AR-18", "27 d=6 m=1 clkout=112", "4.5");
    has("its SEL", clock_code(solve(unit("GW1NR-9"), "27 -> 126").ways.at(0), "p"), ".DEVICE(\"GW1NR-9C\"),");
    // vcocalc.py's.
    check("RP2040, 133", dividers(solve(unit("RP2040"), "12 -> 133").ways.at(0)), "1 133 6,2");
    check("RP2040, 48", dividers(solve(unit("RP2040"), "12 -> 48").ways.at(0)), "1 120 6,5");
    check("RP2040, 125", dividers(solve(unit("RP2040"), "12 -> 125").ways.at(0)), "1 125 6,2");
    has("its code", clock_code(solve(unit("RP2040"), "12 -> 125").ways.at(0), ""), "pll_init(pll_sys, 1, 1500000000, 6, 2);");
    // (On a Pico, clock_get_hz(clk_peri) said the old rate without it: a UART set after was 6.4 % off at 133 MHz.)
    has("the UARTs' clock said too", clock_code(solve(unit("RP2040"), "12 -> 133").ways.at(0), ""), "clock_configure(clk_peri, 0, CLOCKS_CLK_PERI_CTRL_AUXSRC_VALUE_CLK_SYS, 133000000, 133000000);");
    const std::string alt = clock_code(solve(unit("Cyclone IV"), "50 -> 100 25").ways.at(0), "p");
    has("an ALTPLL", alt, ".inclk0_input_frequency(20000),");
    has("an ALTPLL's other clocks", alt, ".port_clk2(\"PORT_UNUSED\"),");
}

static void test_ask() {
    const ClockUnit& f4 = unit("STM32F405");
    const auto bad = [&](std::string_view text) {
        ClockAsk a;
        std::string why;
        return clock_ask_read(text, f4, &a, &why) ? std::string("read") : why;
    };
    has("nothing", bad(""), "Say the clock in");
    has("no output", bad("8"), "Say a frequency wanted out");
    has("a word", bad("8 fast"), "\"fast\" is not a frequency");
    has("no such setting", bad("8 z=3"), "none of its settings");
    has("no such grade", bad("8 168 grade=x"), "has no grade");
    ClockAsk a;
    std::string why;
    yes("read", clock_ask_read("8 MHz -> 168MHz, 48 MHz", f4, &a, &why));
    yes("its numbers", a.in == 8e6 && a.outs.size() == 2 && a.outs[0] == 168e6 && a.outs[1] == 48e6);
    a = {};
    yes("by names", clock_ask_read("HSE=25MHz SYSCLK=168MHz q=7", f4, &a, &why));
    yes("theirs", a.source == "HSE" && a.in == 25e6 && a.named.size() == 1 && a.fixed.size() == 1);
    has("too many", solve(f4, "8 168 48 12 13").why, "it has 2 outputs");
    has("too low a clock in", solve(f4, "1 168").why, "the clock in must be 4 to 26 MHz");
    // What the page says: the ways, how far off, the settings.
    const ClockAnswer w = solve(unit("MMCME2"), "100 -> 25, 148.5");
    std::string page;
    for (const TimingLine& l : clock_page(unit("MMCME2"), w, 0)) page += l.text + "\n";
    has("the page's error", page, "-420.9 ppm");
    has("the page's settings", page, "CLKFBOUT_MULT_F   11.875");
}

static void test_own() {
    std::vector<std::string> errors;
    const auto own = clock_units_read(R"({"plls":[{"name":"My PLL","chips":["MyChip"],"hz":10000000,"d":{"from":1,"to":4},"m":{"from":10,"to":40},"vco":[100,400],
        "outputs":[{"name":"A","div":{"from":1,"to":16}}],"set":{"PLLCFG":"(d - 1) * 256 + m:x","A OUTDIV":"a"},"code":"c"}],
        "codes":{"c":{"language":"c","lines":["PLLCFG = ${(d - 1) * 256 + m:x};  // ${f_a:mhz}"]}}})", &errors);
    check("no errors", errors.empty() ? "" : errors.front(), "");
    yes("one", own.size() == 1 && own[0].chips.at(0) == "mychip");
    const ClockWay w = solve(own.at(0), "10 -> 33.5").ways.at(0);
    yes("solved", std::fabs(w.outs.at(0).error()) < 0.006);
    check("its code", clock_code(w, "").substr(0, 9), "PLLCFG = ");
    const auto refused = [](const char* text) {
        std::vector<std::string> e;
        clock_units_read(text, &e);
        return e.empty() ? std::string("read") : e.front();
    };
    has("not JSON", refused("{"), "not JSON");
    has("no name", refused(R"({"plls":[{"d":{"from":1}}]})"), "has no name");
    has("no outputs", refused(R"({"plls":[{"name":"X"}]})"), "has no outputs");
    has("no such code", refused(R"({"plls":[{"name":"X","outputs":[{"name":"A"}],"code":"y"}]})"), "no code named");
    has("a bad expression", refused(R"({"plls":[{"name":"X","outputs":[{"name":"A"}],"set":{"R":"d +* 2"}}]})"), "X: R:");
}

// Every one built in: read without a fault, gives its usual clocks in each
// source and grade that can, within its limits, and its code has no hole.
static void test_all() {
    std::vector<std::string> names;
    for (const ClockUnit& u : clock_units()) {
        yes(u.name + " once", std::ranges::find(names, u.name) == names.end());
        names.push_back(u.name);
        const ClockSetup& s = u.setups.at(0);
        const ClockAnswer a = solve(u, (s.source.empty() ? clock_mhz(s.hz) : s.source) + " " + u.usual);
        if (a.ways.empty()) {
            check(u.name + ", its usual", a.why, "");
            continue;
        }
        const ClockWay& w = a.ways[0];
        yes(u.name + ": near its usual", w.error < 1e-6);
        check(u.name + ": its limits", wrong(w), "");
        for (const ClockSetup& x : u.setups) {
            const ClockAnswer b = solve(u, (x.source.empty() ? clock_mhz(x.hz) : x.source) + (x.grade.empty() ? "" : " grade=" + x.grade) + " " + clock_mhz(w.outs[0].hz / 2));
            for (const ClockWay& y : b.ways) {
                const std::string code = clock_code(y, "clk");
                yes(u.name + ", " + x.source + x.grade + ": no hole in its code", code.find("${") == std::string::npos && code.find("?") == std::string::npos);
                for (const auto& [n, v] : y.set) yes(u.name + ": " + n, v.find('?') == std::string::npos);
            }
        }
    }
    yes("all four files", names.size() > 40);
}

int main() {
    test_st();
    test_lattice();
    test_xilinx();
    test_others();
    test_ask();
    test_own();
    test_all();
    if (!failed) std::printf("ok\n");
    return failed != 0;
}

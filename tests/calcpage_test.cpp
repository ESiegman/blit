// The scratchpad's pages (calcpage.hpp): what each line comes to, how it is
// shown, and what is wrong where units do not go together; units read and
// chosen (units.hpp); the functions and presets (calcparts.hpp) held against
// published values.
#include "calcpage.hpp"

#include <cmath>
#include <cstdio>
#include <numbers>
#include <string>

#include "calcparts.hpp"
#include "units.hpp"

using namespace blit;

namespace {

int failed = 0;

void is(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("FAIL %s\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
}

std::string said(const CalcLine& l) { return l.kind == CalcLine::kNothing ? "" : l.kind == CalcLine::kWrong ? "! " + l.text : l.text + (l.note.empty() ? "" : " | " + l.note); }

// The last line's answer.
std::string at(const std::string& page) { return said(calc_page(page).back()); }

// What a wrong line's mark is under.
std::string under(const std::string& line) {
    const CalcLine l = calc_page(line).back();
    return l.kind == CalcLine::kWrong ? line.substr(l.from, l.to - l.from) : "(not wrong)";
}

void near(const std::string& what, double got, double want, double part) {
    if (std::fabs(got - want) <= std::fabs(want) * part) return;
    ++failed;
    std::printf("FAIL %s\n  got  %.9g\n  want %.9g\n", what.c_str(), got, want);
}

double part(std::string_view name, std::initializer_list<double> a) {
    for (const PartFunction& f : part_functions())
        if (f.name == name) return f.work(a.begin());
    return NAN;
}

void numbers() {
    is("whole numbers, in hex too", at("(1<<4) + 0x10"), "32 | 0x20");
    is("a small one", at("6 / 2"), "3");
    is("7 / 2", at("7 / 2"), "3.5");
    is("** before a sign, right to left", at("-2 ** 3 ** 2"), "-512 | 0xfffffffffffffe00");
    is("what is left over", at("10 % 3") + at("10%3") + at("10 % -3"), "111");
    is("a part of a hundred", at("5%") + " " + at("200 * 5 %") + " " + at("5% + 1") + " " + at("(1 - 5%) * 100"), "0.05 10 1.05 95");
    is("bits, and Verilog's numbers", at("~0 & 8'hFF"), "255 | 0xff");
    is("^ is xor, and said", at("2 ^ 10"), "8 | ^ is xor: a power is **");
    is("too large for 64 bits", at("10 ** 20") + " " + at("99999999999999999999"), "1e+20 1e+20");
    is("in another base", at("255 in hex") + " " + at("5 to bin") + " " + at("8 -> oct") + " " + at("0x10 in dec"), "0xff 0b101 0o10 16");
    is("no fraction in hex", at("1.5 in hex"), "! only a whole number is written in hex");
    is("digits apart", at("1'000 + 1_000"), "2000 | 0x7d0");
    is("a point first", at(".5 + 1.5e-1"), "0.65");
    is("functions", at("floor(7.9) + max(1, 2, 3) + popcount(0xff)"), "18 | 0x12");
    is("the marks of a printed formula", at("3 \xC3\x97 4 \xC3\xB7 2 \xE2\x88\x92 1"), "5");
    is("as on a calculator", at("2 + 2 ="), "4");
    is("10k and 4k7", at("10k") + " " + at("4k7") + " " + at("4k7 ohm") + " " + at("2R2") + " " + at("100n * 2"), "10000 | 0x2710 4700 | 0x125c 4700 \xCE\xA9 2.2 \xCE\xA9 2e-07");
}

void units() {
    is("Ohm's law", at("5 V / 10 kohm"), "500 \xC2\xB5" "A");
    is("power", at("3.3V * 20mA"), "66 mW");
    is("as it was given", at("3300 mV") + ", " + at("0.5 mm") + ", " + at("12 mil * 2"), "3300 mV, 0.5 mm, 24 mil");
    is("unless it has outgrown it", at("5 V / 1000") + ", " + at("20 kohm * 1000"), "5 mV, 20 M\xCE\xA9");
    is("asked for", at("3.3 V in mV") + ", " + at("1 inch to mm") + ", " + at("90 min -> h") + ", " + at("5 in in mm") + ", " + at("5 in * 2"), "3300 mV, 25.4 mm, 1.5 h, 127 mm, 10 in");
    is("a unit made of others", at("60 degC/W * 0.5 W") + ", " + at("5 V/us in V/ns") + ", " + at("1 / (3 cm) in 1/m") + ", " + at("400 W/(m*K) * 2 m"), "30 K, 0.005 V/ns, 33.3333 1/m, 800 W/K");
    is("what suits what is worked out", at("1 V / 1 us") + ", " + at("2 mm * 3 mm") + ", " + at("1 A * 1 A * 1 s") + ", " + at("1/(2 us)"), "1 MV/s, 6 mm\xC2\xB2, 1 A\xC2\xB2\xC2\xB7s, 500 kHz");
    is("noise", at("4 nV/rtHz * sqrt(1 MHz)"), "4 \xC2\xB5V");
    is("roots and powers", at("sqrt(9 m^2)") + ", " + at("(2 V)**2 / 4 ohm") + ", " + at("3 V^2") + ", " + at("(3 mm)\xC2\xB2"), "3 m, 1 W, 3 V\xC2\xB2, 9 mm\xC2\xB2");
    is("no such root", at("cbrt(1 V) ** 0.1"), "! a value in m^0.667\xC2\xB7kg^0.333/(s\xC2\xB7" "A^0.333) has no such power");
    is("side by side", at("10 kohm || 10 kohm") + ", " + at("10 V / 2 ohm || 2 ohm") + ", " + at("par(3 ohm, 3 ohm, 3 ohm)"), "5 k\xCE\xA9, 10 A, 1 \xCE\xA9");
    is("data", at("10 MB / (8 Mbit/s)") + ", " + at("4 KiB in B") + ", " + at("115200 baud"), "10 s, 4096 B, 115200 bit/s");
    is("a temperature", at("25 degC + 40 K") + ", " + at("25 degC in degF") + ", " + at("-40 degC in degF") + ", " + at("85 degC - 25 degC") + ", " + at("300 K in degC"), "65 \xC2\xB0" "C, 77 \xC2\xB0" "F, -40 \xC2\xB0" "F, 60 K, 26.85 \xC2\xB0" "C");
    is("two of them", at("25 degC + 10 degC"), "! two temperatures cannot be added: a rise in one is in K");
    is("a rise is not in \xC2\xB0" "C", at("(85 degC - 25 degC) in degC"), "! a rise in temperature is in K, not \xC2\xB0" "C");
    is("an angle", at("sin(30 deg)") + ", " + at("atan(1) in deg") + ", " + at("0.004 in %") + ", " + at("20 ppm * 1 MHz"), "0.5, 45\xC2\xB0, 0.4 %, 20 Hz");
    is("constants", at("kB * 300 K / qe") + ", " + at("1 GHz * 1 m / c0"), "25.852 mV, 3.335640952");
    is("levels", at("db20(10)") + ", " + at("dbm(1 W)") + ", " + at("undbm(20)") + ", " + at("undb20(6)"), "20, 30, 100 mW, 1.995262315");
    is("standard values", at("e96(26.36 kohm)") + ", " + at("e24(5 kohm)") + ", " + at("e12(97)") + ", " + at("e192(9.2 kohm)"), "26.1 k\xCE\xA9, 5.1 k\xCE\xA9, 100, 9.2 k\xCE\xA9");
}

void names() {
    const std::string page = "# A divider\nVin = 5 V\nR1 = 10 kohm  // the top\nR2 = 20k ohm\nVin * R2 / (R1 + R2)\nans * 2\n";
    std::string all;
    for (const CalcLine& l : calc_page(page)) all += said(l) + ";";
    is("a page", all, ";5 V;10 k\xCE\xA9;20 k\xCE\xA9;3.33333 V;6.66667 V;;");
    is("given again", at("x = 1\nx = x + 1\nx"), "2");
    is("a name that is a unit too", at("C = 1 uF\nR = 2 ohm\nR * C") + ", " + at("C = 2\n10 V / C") + ", " + at("C = 2\n10 V/C"), "2 \xC2\xB5s, 5 V, 10 V/C");
    is("one below", at("a = 2 * b\nb = 1\na"), "! a has no value: line 1 is wrong");
    is("and why", said(calc_page("a = 2 * b\nb = 1")[0]), "! b is given a value further down, on line 2");
    is("no such name", at("5 V / Rx"), "! Rx has no value");
    is("a unit alone", at("5 * V"), "! V has no value here (as a unit it goes after a number: 1 V)");
    is("being typed", at("Vout ="), "");
    is("a line's end of Windows'", said(calc_page("1 V\r\n2 V")[0]), "1 V");
    is("letters of any language", at("\xCE\x94V = 2 V\n\xCE\x94V * 2"), "4 V");
}

void wrongs() {
    is("volts and amps", at("5 V + 2 A"), "! a voltage and a current do not add");
    is("under all of it", under("1 + (5 V + 2 A)"), "5 V + 2 A");
    is("volts and a number", at("5 V - 1"), "! a voltage and a plain number do not subtract");
    is("through names", at("V1 = 5 V\nI = 2 mA\nV1 + I"), "! a voltage and a current do not add");
    is("the wrong unit asked for", at("5 V in mA") + " " + under("5 V in mA"), "! a voltage is not in mA mA");
    is("side by side", at("5 V || 2 ohm"), "! a voltage and a resistance do not go side by side");
    is("a function's", at("sin(5 V)") + " " + under("1 + sin(5 V)"), "! sin() takes a plain number, not a voltage 5 V");
    is("a trace's", at("microstrip(1 mm, 2 V, 0 mm, 4.3)"), "! h is a length, not a voltage");
    is("and its sizes", at("microstrip(0 mm, 2 mm, 0 mm, 4.3)") + " " + at("stripline(1 mm, 1 mm, 1 mm, 4.3)") + " " + at("stripline(1 mm)"),
       "! w has to be more than 0 ! those sizes do not go together ! stripline(w, b, t, er) takes 4 values, not 1");
    is("a power", at("2 ** (1 V)"), "! a power is a plain number, not a voltage");
    is("^ with units", at("V1 = 2 V\nV1 ^ 2") + " " + at("1.5 ^ 2"), "! ^ is xor here: a power is **, as in x**2 ! ^ is xor, for whole numbers: a power is **");
    is("not a unit", at("5 Vx") + " " + under("5 Vx"), "! \"Vx\" is not a unit blit knows Vx");
    is("decibels", at("3 dB"), "! decibels are plain numbers here: db20(ratio), and undb20(3) back");
    is("a * left out", at("R = 2\n3 R") + " " + at("(2) (3)"), "! a * is missing before R ! an operator is missing here");
    is("cut short", at("5 V +") + " " + at("(1 + 2") + " " + at("1)") + " " + at("5 V in"), "! the line ends too soon ! a ) is missing ! a ( is missing for this ) ! a unit is missing after \"in\"");
    is("by zero", at("1 V / 0") + " " + at("5 % 0") + " " + at("5 V % (0 V)"), "! division by zero ! division by zero ! division by zero");
    is("no such number", at("sqrt(-1)") + " " + at("ln(0)"), "! there is no such number ! too large a number");
    is("no such function", at("foo(1)"), "! there is no function foo()");
    is("words", at("hello world"), "! hello has no value");
    is("no name to give", at("in = 5"), "! in cannot be a name here");
    // (However deep: said, not a crash.)
    is("deep brackets", at(std::string(100000, '(')), "! too many brackets");
    is("deep signs", at(std::string(100000, '~') + "1"), "! too many signs");
    std::string powers = "2";
    for (int i = 0; i < 100000; ++i) powers += "**1";
    is("deep powers", at(powers), "! too many powers");
}

void forms() {
    const auto all = [](const std::string& page) {
        std::string out;
        for (const CalcForm& f : calc_page(page).back().forms) out += f.text + (f.note.empty() ? "" : " (" + f.note + ")") + "; ";
        return out;
    };
    is("a quantity's", all("5 V / 3 kohm"), "1.66667 mA; 1.666666667 (in mA); 0.001666666667 (in A); ");
    is("a whole number's", all("1 << 5"), "32; 0x20 (hex); 0b100000 (binary); ");
    is("below 0", all("-1 in hex"), "0xffffffffffffffff; -1 (decimal); 18446744073709551615 (unsigned); 0b1111111111111111111111111111111111111111111111111111111111111111 (binary); ");
    is("a fraction's, all of it", all("1 / 3"), "0.3333333333333333; ");
}

// K, the complete elliptic integral, by its arithmetic-geometric mean.
double elliptic(double k) {
    double a = 1, b = std::sqrt(1 - k * k);
    for (int i = 0; i < 40; ++i) {
        const double m = (a + b) / 2;
        b = std::sqrt(a * b), a = m;
    }
    return std::numbers::pi / (2 * a);
}

void traces() {
    // A stripline of no thickness has an exact answer (S. B. Cohn, 1954).
    for (const double w : {0.1, 0.35, 1.0, 3.0}) {
        const double k = 1 / std::cosh(std::numbers::pi * w / 2);
        near("stripline w/b " + std::to_string(w), part("stripline", {w, 1, 0, 4.0}), 30 * std::numbers::pi / 2 * elliptic(k) / elliptic(std::sqrt(1 - k * k)), 0.006);
    }
    // A microstrip in air is a line between plates once it is wide, and a wire over a plane once it is narrow.
    near("a wide microstrip", part("microstrip", {1000, 1, 0, 1}), 376.73 / (1000 + 1.393 + 0.667 * std::log(1000 + 1.444)), 0.005);
    near("a narrow microstrip", part("microstrip", {0.01, 1, 0, 1}), 59.96 * std::log(8 / 0.01), 0.005);
    near("50 ohms on alumina (w/h of 0.95 to 1)", part("microstrip", {0.97, 1, 0, 9.8}), 50, 0.02);
    near("its permittivity as waves see it", part("microstrip_eeff", {1, 1, 0, 9.8}), 6.6, 0.02);
    const double thin = part("microstrip", {0.3, 0.17, 0, 4.3}), thick = part("microstrip", {0.3, 0.17, 0.035, 4.3});
    if (!(thick < thin && thick > 0.85 * thin)) is("a thicker trace: a lower impedance", std::to_string(thick), "a little under " + std::to_string(thin));
    near("a pair far apart is two traces", part("diff_microstrip", {0.2, 50, 0.17, 0.035, 4.3}), 2 * part("microstrip", {0.2, 0.17, 0.035, 4.3}), 1e-9);
    near("and in a stripline", part("diff_stripline", {0.1, 50, 0.4, 0.017, 4.3}), 2 * part("stripline", {0.1, 0.4, 0.017, 4.3}), 1e-9);
}

void presets() {
    for (const CalcPreset& p : calc_presets()) {
        std::string page(p.text);
        for (const CalcLine& l : calc_page(page))
            if (l.kind == CalcLine::kWrong) is(std::string(p.name), l.text, "every line worked out");
        if (!page.starts_with("# ") || !page.ends_with("\n")) is(std::string(p.name), page, "a heading, and whole lines");
    }
    const auto of = [](std::string_view name, const std::string& then) {
        for (const CalcPreset& p : calc_presets())
            if (p.name == name) return at(std::string(p.text) + then);
        return std::string("no such preset");
    };
    is("the divider", of("Voltage divider", "Vout") + ", " + of("Voltage divider", "Rout"), "3.33333 V, 6.66667 k\xCE\xA9");
    is("a wanted output", of("Voltage divider for a wanted output, in E96 values", "R1") + ", " + of("Voltage divider for a wanted output, in E96 values", "Vout"), "26.1 k\xCE\xA9, 3.3241 V");
    is("the low-pass", of("RC low-pass", "fc") + ", " + of("RC low-pass", "-atan(f / fc) in deg"), "1.59155 kHz, -80.9569\xC2\xB0");
    is("resonance", of("Series RLC resonance", "f0") + ", " + of("Series RLC resonance", "Q"), "503.292 kHz, 31.6227766");
    is("skin depth at 1 GHz", of("Skin depth", "depth"), "2.08972 \xC2\xB5m");
    is("a junction", of("Linear regulator: heat", "Tjunction"), "65.5 \xC2\xB0" "C");
    is("IPC-2221: 1 A, 10 K, an outer layer of an ounce", of("Trace width for a current (IPC-2221)", "w in mil"), "11.8976 mil");
    is("a via of 1.6 mm", of("Via inductance", "L"), "1.29929 nH");
    is("mismatch", of("Reflection and series termination", "VSWR") + ", " + of("Reflection and series termination", "return_loss"), "1.5, 13.97940009");
}

}  // namespace

int main() {
    numbers();
    units();
    names();
    wrongs();
    forms();
    traces();
    presets();
    if (!failed) std::printf("calcpage: all as expected\n");
    return failed ? 1 : 0;
}

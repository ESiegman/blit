#include "calcparts.hpp"

#include <cmath>
#include <iterator>
#include <numbers>

namespace blit {

namespace {

constexpr double kPi = std::numbers::pi;

// A microstrip (a trace over a plane): E. Hammerstad and O. Jensen, "Accurate
// Models for Microstrip Computer-Aided Design" (1980), its thickness counted
// as they do. Width, height over the plane, thickness, relative permittivity.
struct Microstrip {
    double z0, eeff;
};
Microstrip microstrip(double w, double h, double t, double er) {
    const auto z01 = [](double u) {  // in air
        const double f = 6 + (2 * kPi - 6) * std::exp(-std::pow(30.666 / u, 0.7528));
        return 376.730313668 / (2 * kPi) * std::log(f / u + std::sqrt(1 + 4 / (u * u)));
    };
    const auto permittivity = [er](double u) {
        const double u4 = std::pow(u, 4);
        const double a = 1 + std::log((u4 + std::pow(u / 52, 2)) / (u4 + 0.432)) / 49 + std::log(1 + std::pow(u / 18.1, 3)) / 18.7;
        const double b = 0.564 * std::pow((er - 0.9) / (er + 3), 0.053);
        return (er + 1) / 2 + (er - 1) / 2 * std::pow(1 + 10 / u, -a * b);
    };
    const double u = w / h, th = t / h;
    double air = u, board = u;  // the widths the thickness makes of it
    if (th > 0) {
        const double coth = 1 / std::tanh(std::sqrt(6.517 * u));
        const double wider = th / kPi * std::log(1 + 4 * std::numbers::e / (th * coth * coth));
        air += wider;
        board += wider * (1 + 1 / std::cosh(std::sqrt(er - 1))) / 2;
    }
    const double e = permittivity(board), z = z01(board);
    return {z / std::sqrt(e), e * std::pow(z01(air) / z, 2)};
}

// A stripline (a trace midway between two planes `b` apart): H. A. Wheeler,
// "Transmission-Line Properties of a Strip Line Between Parallel Planes" (1978).
double stripline(double w, double b, double t, double er) {
    if (t >= b) return NAN;
    const double x = t / b, m = 2 / (1 + 2 * x / (3 * (1 - x)));
    double wider = 0;
    if (x > 0) wider = x / (kPi * (1 - x)) * (1 - 0.5 * std::log(std::pow(x / (2 - x), 2) + std::pow(0.0796 * x / (w / b + 1.1 * x), m)));
    const double wide = w / (b - t) + wider, a = 8 / (kPi * wide);
    return 30 / std::sqrt(er) * std::log(1 + a / 2 * (a + std::sqrt(a * a + 6.27)));
}

// (What E96 and the finer series are rounded from; E24 and those in it are older, and not quite.)
constexpr double kE24[] = {1.0, 1.1, 1.2, 1.3, 1.5, 1.6, 1.8, 2.0, 2.2, 2.4, 2.7, 3.0, 3.3, 3.6, 3.9, 4.3, 4.7, 5.1, 5.6, 6.2, 6.8, 7.5, 8.2, 9.1};

constexpr PartFunction kFunctions[] = {
    {"microstrip", "w h t er", "m m m0 1", "ohm", [](const double* a) { return microstrip(a[0], a[1], a[2], a[3]).z0; }},
    {"microstrip_eeff", "w h t er", "m m m0 1", "", [](const double* a) { return microstrip(a[0], a[1], a[2], a[3]).eeff; }},
    {"stripline", "w b t er", "m m m0 1", "ohm", [](const double* a) { return stripline(a[0], a[1], a[2], a[3]); }},
    // (Edge-coupled pairs, as IPC-2141 has them from one trace's impedance.)
    {"diff_microstrip", "w s h t er", "m m m m0 1", "ohm", [](const double* a) { return 2 * microstrip(a[0], a[2], a[3], a[4]).z0 * (1 - 0.48 * std::exp(-0.96 * a[1] / a[2])); }},
    {"diff_stripline", "w s b t er", "m m m m0 1", "ohm", [](const double* a) { return 2 * stripline(a[0], a[2], a[3], a[4]) * (1 - 0.347 * std::exp(-2.9 * a[1] / a[2])); }},
    {"dbm", "P", "W", "", [](const double* a) { return 10 * std::log10(a[0] / 1e-3); }},
};

constexpr CalcPreset kPresets[] = {
    {"Dividers", "Voltage divider",
     "# Voltage divider: Vin, R1, Vout, R2, ground\n"
     "Vin = 5 V\n"
     "R1 = 10 kohm\n"
     "R2 = 20 kohm\n"
     "Vout = Vin * R2 / (R1 + R2)\n"
     "I = Vin / (R1 + R2)\n"
     "P = Vin * I\n"
     "Rout = R1 || R2  # what a load sees\n"},
    {"Dividers", "Voltage divider for a wanted output, in E96 values",
     "# Voltage divider for a wanted output\n"
     "Vin = 12 V\n"
     "Vwant = 3.3 V\n"
     "R2 = 10 kohm\n"
     "R1 = e96(R2 * (Vin / Vwant - 1))\n"
     "Vout = Vin * R2 / (R1 + R2)\n"
     "(Vout - Vwant) / Vwant in %\n"},
    {"Dividers", "Voltage divider with a load",
     "# Voltage divider with a load on it\n"
     "Vin = 5 V\n"
     "R1 = 1 kohm\n"
     "R2 = 2 kohm\n"
     "Rload = 10 kohm\n"
     "Vopen = Vin * R2 / (R1 + R2)\n"
     "Vout = Vin * (R2 || Rload) / (R1 + (R2 || Rload))\n"
     "(Vout - Vopen) / Vopen in %\n"},
    {"Dividers", "Regulator feedback divider",
     "# A regulator's feedback divider: Vout, Rtop, FB, Rbottom, ground\n"
     "Vref = 0.8 V\n"
     "Vwant = 3.3 V\n"
     "Rbottom = 10 kohm\n"
     "Rtop = e96(Rbottom * (Vwant / Vref - 1))\n"
     "Vout = Vref * (1 + Rtop / Rbottom)\n"
     "(Vout - Vwant) / Vwant in %\n"},
    {"Dividers", "I2C pull-ups",
     "# I2C pull-ups: between what the pins can sink and how fast the bus rises\n"
     "Vdd = 3.3 V\n"
     "Cbus = 100 pF\n"
     "# trise: 1000 ns at 100 kHz, 300 ns at 400 kHz, 120 ns at 1 MHz\n"
     "trise = 300 ns\n"
     "Rmin = (Vdd - 0.4 V) / 3 mA\n"
     "Rmax = trise / (0.8473 * Cbus)\n"},

    {"Filters", "RC low-pass",
     "# RC low-pass: in, R, out, C to ground\n"
     "R = 1 kohm\n"
     "C = 100 nF\n"
     "fc = 1 / (2 * pi * R * C)\n"
     "tau = R * C\n"
     "f = 10 kHz\n"
     "db20(1 / sqrt(1 + (f / fc)**2))  # dB at f\n"
     "-atan(f / fc) in deg\n"},
    {"Filters", "RC high-pass",
     "# RC high-pass: in, C, out, R to ground\n"
     "R = 10 kohm\n"
     "C = 100 nF\n"
     "fc = 1 / (2 * pi * R * C)\n"
     "f = 50 Hz\n"
     "db20(1 / sqrt(1 + (fc / f)**2))  # dB at f\n"},
    {"Filters", "RC filter for a wanted corner, in an E24 value",
     "# RC filter for a wanted corner\n"
     "fwant = 1 kHz\n"
     "C = 10 nF\n"
     "R = e24(1 / (2 * pi * fwant * C))\n"
     "fc = 1 / (2 * pi * R * C)\n"},
    {"Filters", "LC low-pass",
     "# LC low-pass (a supply's ferrite or inductor, and the capacitor after it)\n"
     "L = 10 uH\n"
     "C = 10 uF\n"
     "Rload = 10 ohm\n"
     "f0 = 1 / (2 * pi * sqrt(L * C))\n"
     "Z0 = sqrt(L / C)\n"
     "Q = Rload / Z0  # over 0.7: it peaks\n"},
    {"Filters", "Series RLC resonance",
     "# Series RLC resonance\n"
     "R = 10 ohm\n"
     "L = 100 uH\n"
     "C = 1 nF\n"
     "f0 = 1 / (2 * pi * sqrt(L * C))\n"
     "Q = sqrt(L / C) / R\n"
     "BW = f0 / Q\n"},
    {"Filters", "Sallen-Key low-pass (gain of 1)",
     "# Sallen-Key low-pass with a gain of 1 (C1 to the output, C2 to ground)\n"
     "R1 = 10 kohm\n"
     "R2 = 10 kohm\n"
     "C1 = 22 nF\n"
     "C2 = 10 nF\n"
     "f0 = 1 / (2 * pi * sqrt(R1 * R2 * C1 * C2))\n"
     "# Q of 0.707: Butterworth\n"
     "Q = sqrt(R1 * R2 * C1 * C2) / (C2 * (R1 + R2))\n"},

    {"Signal integrity", "Microstrip impedance",
     "# Microstrip: an outer trace over a plane\n"
     "w = 0.3 mm  # width\n"
     "h = 0.17 mm  # over the plane\n"
     "t = 1 ozcu  # thickness\n"
     "er = 4.3  # permittivity\n"
     "Z0 = microstrip(w, h, t, er)\n"
     "delay = sqrt(microstrip_eeff(w, h, t, er)) / c0 in ps/mm\n"},
    {"Signal integrity", "Stripline impedance",
     "# Stripline: an inner trace midway between two planes\n"
     "w = 0.15 mm  # width\n"
     "b = 0.4 mm  # plane to plane\n"
     "t = 0.5 ozcu  # thickness\n"
     "er = 4.3  # permittivity\n"
     "Z0 = stripline(w, b, t, er)\n"
     "delay = sqrt(er) / c0 in ps/mm\n"},
    {"Signal integrity", "Differential microstrip impedance",
     "# Differential microstrip: a pair on an outer layer (within about 5 %)\n"
     "w = 0.2 mm  # width of each\n"
     "s = 0.2 mm  # gap\n"
     "h = 0.17 mm  # over the plane\n"
     "t = 1 ozcu\n"
     "er = 4.3\n"
     "Zdiff = diff_microstrip(w, s, h, t, er)\n"
     "Zodd = Zdiff / 2\n"},
    {"Signal integrity", "Differential stripline impedance",
     "# Differential stripline: a pair on an inner layer (within about 5 %)\n"
     "w = 0.12 mm  # width of each\n"
     "s = 0.2 mm  # gap\n"
     "b = 0.4 mm  # plane to plane\n"
     "t = 0.5 ozcu\n"
     "er = 4.3\n"
     "Zdiff = diff_stripline(w, s, b, t, er)\n"
     "Zodd = Zdiff / 2\n"},
    {"Signal integrity", "When a trace is a transmission line",
     "# When a trace is a transmission line\n"
     "trise = 1 ns  # 10 to 90 %\n"
     "er = 4.3\n"
     "BW = 0.35 / trise\n"
     "speed = c0 / sqrt(er)\n"
     "critical = trise * speed / 6 in mm  # longer: match it\n"},
    {"Signal integrity", "Reflection and series termination",
     "# Reflection and series termination\n"
     "Z0 = 50 ohm\n"
     "Zload = 75 ohm\n"
     "Rdriver = 22 ohm\n"
     "gamma = (Zload - Z0) / (Zload + Z0)\n"
     "VSWR = (1 + abs(gamma)) / (1 - abs(gamma))\n"
     "return_loss = -db20(abs(gamma))  # dB\n"
     "Rseries = e24(Z0 - Rdriver)\n"},
    {"Signal integrity", "Via inductance",
     "# A via's inductance\n"
     "h = 1.6 mm  # length\n"
     "d = 0.3 mm  # hole\n"
     "L = mu0 / (2 * pi) * h * (ln(4 * h / d) + 1) in nH\n"
     "f = 100 MHz\n"
     "X = 2 * pi * f * L\n"},
    {"Signal integrity", "Skin depth",
     "# Skin depth in copper\n"
     "f = 1 GHz\n"
     "rho = 1.724e-8 ohm*m\n"
     "depth = sqrt(rho / (pi * f * mu0))\n"},

    {"Power", "Linear regulator: heat",
     "# Linear regulator: what it turns into heat\n"
     "Vin = 5 V\n"
     "Vout = 3.3 V\n"
     "Iout = 250 mA\n"
     "theta = 60 degC/W  # junction to air\n"
     "Tair = 40 degC\n"
     "P = (Vin - Vout) * Iout\n"
     "Tjunction = Tair + P * theta\n"
     "Vout / Vin in %  # its efficiency at best\n"},
    {"Power", "Buck converter",
     "# Buck converter\n"
     "Vin = 12 V\n"
     "Vout = 3.3 V\n"
     "Iout = 2 A\n"
     "fsw = 500 kHz\n"
     "ripple = 30% * Iout  # peak to peak\n"
     "D = Vout / Vin\n"
     "L = Vout * (1 - D) / (fsw * ripple) in uH\n"
     "Ipeak = Iout + ripple / 2\n"
     "Vripple = 10 mV\n"
     "Cout = ripple / (8 * fsw * Vripple) in uF\n"},
    {"Power", "Trace width for a current (IPC-2221)",
     "# Trace width for a current, by IPC-2221\n"
     "I = 1 A\n"
     "dT = 10 K  # rise\n"
     "t = 1 ozcu\n"
     "k = 0.048  # inner layer: 0.024\n"
     "area = (I / 1 A / (k * (dT / 1 K)**0.44)) ** (1 / 0.725) * 1 mil^2\n"
     "w = area / t in mm\n"},
    {"Power", "LED resistor",
     "# An LED's resistor\n"
     "Vdd = 3.3 V\n"
     "Vled = 2 V\n"
     "Iled = 5 mA\n"
     "R = e24((Vdd - Vled) / Iled)\n"
     "I = (Vdd - Vled) / R\n"
     "P = I**2 * R\n"},
    {"Power", "Battery life",
     "# Battery life of something that sleeps\n"
     "capacity = 220 mAh\n"
     "Iactive = 8 mA\n"
     "Isleep = 3 uA\n"
     "active = 20 ms\n"
     "every = 10 s\n"
     "I = (Iactive * active + Isleep * (every - active)) / every\n"
     "life = capacity / I in days\n"},
    {"Power", "Capacitor that holds a supply up",
     "# Capacitor that holds a supply up\n"
     "I = 100 mA\n"
     "hold = 10 ms\n"
     "Vstart = 5 V\n"
     "Vend = 4.5 V\n"
     "C = I * hold / (Vstart - Vend) in uF\n"
     "E = C * (Vstart**2 - Vend**2) / 2\n"},
    {"Power", "Decoupling: target impedance",
     "# Decoupling: the impedance a supply has to stay under\n"
     "Vdd = 1.0 V\n"
     "ripple = 3%\n"
     "Istep = 2 A\n"
     "Ztarget = Vdd * ripple / Istep\n"
     "ESL = 0.5 nH  # of one\n"
     "fmax = 50 MHz\n"
     "ceil(2 * pi * fmax * ESL / Ztarget)  # how many side by side\n"},
};

}  // namespace

std::span<const PartFunction> part_functions() { return kFunctions; }
std::span<const CalcPreset> calc_presets() { return kPresets; }

double series_nearest(int steps, double value) {
    if (!(value > 0) || !std::isfinite(value)) return NAN;
    const double decade = std::pow(10, std::floor(std::log10(value)));
    double best = 0, off = INFINITY;
    for (int k = -1; k <= steps; ++k) {
        const int i = (k + steps) % steps;
        const double by = k < 0 ? 0.1 : k == steps ? 10 : 1;
        double one = steps <= 24 ? kE24[i * (24 / steps)] : std::round(std::pow(10, static_cast<double>(i) / steps) * 100) / 100;
        if (steps == 192 && i == 185) one = 9.20;  // (the one that is not as it rounds)
        const double v = one * by * decade, d = std::fabs(std::log(v / value));
        if (d < off) off = d, best = v;
    }
    return best;
}

}  // namespace blit

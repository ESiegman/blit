// A filter's coefficients rounded (filterquant.hpp), the filters MATLAB and
// SciPy tell of (filterread.hpp), and what is written of them
// (filterwrite.hpp): read back, it has the response that is plotted. The
// coefficients and levels are SciPy's.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <regex>
#include <string>
#include <vector>

#include "filterquant.hpp"
#include "filterread.hpp"
#include "filterwrite.hpp"
#include "strutil.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static void check(const std::string& what, bool good) { check(what, good ? "yes" : "no", "yes"); }

static void near(const std::string& what, double got, double want, double by) {
    if (!(std::fabs(got - want) <= by)) check(what, std::to_string(got), std::to_string(want));
}

// signal.butter(4, 0.2) as sections, as b and a, and as zeros and poles.
static const char* const kSos = "0.004824343357716228 0.009648686715432456 0.004824343357716228 1.0 -1.0485995763626117 0.2961403575616696 1.0 2.0 1.0 1.0 -1.3209134308194264 0.6327387928852766";
static const char* const kB = "0.004824343357716228 0.019297373430864913 0.02894606014629737 0.019297373430864913 0.004824343357716228";
static const char* const kA = "1.0 -2.369513007182038 2.313988414415881 -1.054665405878568 0.18737949236818502";
static const char* const kPoles = "0.6604567154097132 0.44332349357493983 0.5242997881813058 0.14577410495251691 0.5242997881813058 -0.14577410495251691 0.6604567154097132 -0.44332349357493983";
// signal.ellip(6, 0.5, 60, 0.05): poles 0.0083 from the circle.
static const char* const kEllipB = "0.001058917160370562 -0.005718733098848905 0.013414165267948943 -0.017506672989543535 0.013414165267948941 -0.005718733098848905 0.001058917160370562";
static const char* const kEllipA = "1.0 -5.7800220629032975 13.961884793584527 -18.03952903617519 13.148407268597007 -5.125599850012808 0.8348610326076156";

static std::string entry(const std::string& name, const std::string& kind, const std::vector<std::pair<std::string, std::string>>& fields) {
    std::string s = "{\"name\":\"" + name + "\",\"kind\":\"" + kind + "\"";
    for (const auto& [k, v] : fields) s += ",\"" + k + "\":\"" + v + "\"";
    return s + "}";
}

static std::vector<FilterFound> read(const std::vector<std::string>& entries) {
    std::string json = "[";
    for (const std::string& e : entries) json += (json.size() > 1 ? "," : "") + e;
    std::vector<FilterFound> found;
    check("a list", filters_read(json + "]", &found));
    return found;
}

static std::string listed(const std::vector<FilterFound>& found) {
    std::string s;
    for (const FilterFound& f : found) s += (s.empty() ? "" : " | ") + f.of + ": " + f.what + " (" + f.filter.name + ")";
    return s;
}

static Filter tf(const char* b, const char* a) { return read({entry("H", "tf", {{"b", b}, {"a", a}})}).at(0).filter; }

static QuantFilter quantized(const Filter& f, const std::string& line, std::string* why = nullptr) {
    QuantFilter q;
    std::string no;
    FilterAsk ask;
    ask.name = "h";
    if (!filter_ask_parse(line, &ask, &no) || !filter_quantize(f, ask, &q, &no)) {
        if (!why) check("quantized: " + line, no, "");
        else *why = no;
    }
    return q;
}

// The level nearest a frequency.
static double level(const FilterResponse& r, const std::vector<double>& db, double at) {
    size_t best = 0;
    for (size_t i = 0; i < r.at.size(); ++i)
        if (std::fabs(r.at[i] - at) < std::fabs(r.at[best] - at)) best = i;
    return db.at(best);
}

static void reading() {
    check("sections; b and a; zeros, poles and k; taps; a rate",
          listed(read({entry("sos", "sos", {{"sos", kSos}}), entry("b", "row", {{"row", kB}}), entry("a", "row", {{"row", kA}}), entry("zpk", "zpk", {{"z", "-1 0 -1 0 -1 0 -1 0"}, {"p", kPoles}, {"k", "0.004824343357716228"}}),
                       entry("taps", "row", {{"row", "0.25 0.5 0.25"}}), entry("fs", "row", {{"row", "48000"}})})),
          "sos: order 4, 2 sections, 48 kHz (sos) | zpk: order 4, 2 sections, 48 kHz (zpk) | b, a: order 4, 48 kHz (filter) | taps: FIR, 3 taps (taps)");
    check("names that belong together",
          listed(read({entry("b_low", "row", {{"row", "1 2"}}), entry("a_low", "row", {{"row", "1 0.5"}}), entry("high_b", "row", {{"row", "1 2"}}), entry("high_a", "row", {{"row", "1 0.5"}}), entry("num", "row", {{"row", "1 2"}}),
                       entry("den", "row", {{"row", "1 0.5"}}), entry("gainB", "row", {{"row", "1 2"}}), entry("gainA", "row", {{"row", "1 0.5"}}), entry("band", "row", {{"row", "1 2"}}), entry("aand", "row", {{"row", "3 4"}})})),
          "b_low, a_low: order 1 (b_low) | gainB, gainA: order 1 (gainB) | high_b, high_a: order 1 (high) | num, den: order 1 (filter) | aand: FIR, 2 taps (aand) | band: FIR, 2 taps (band)");
    const std::vector<FilterFound> scaled = read({entry("sos", "sos", {{"sos", "1 2 1 1 -0.5 0.25 1 2 1 1 -0.25 0.5"}}), entry("g", "row", {{"row", "0.5 0.25 2"}})});
    check("MATLAB's [sos, g]", listed(scaled), "sos, g: order 4, 2 sections (sos) | sos: order 4, 2 sections (sos)");
    near("g in the first section", scaled.at(0).filter.sections[0].b[1], 0.5, 0);
    near("without it", scaled.at(1).filter.sections[0].b[1], 2, 0);
    check("a denominator not from 1", tf("2 4", "2 1").sections[0].a[0] == 0.5 && tf("2 4", "2 1").sections[0].b[1] == 2);
    check("one that is none", listed(read({entry("H", "tf", {{"b", "1"}, {"a", "0 1"}}), entry("s", "sos", {{"sos", "1 2 3"}}), entry("z", "zpk", {{"z", ""}, {"p", "0.5 0.5"}, {"k", "1"}})})), "");
    std::vector<FilterFound> none;
    check("no list", !filters_read("{", &none) && !filters_read("{}", &none));
}

static void sections() {
    // A transfer function split: the parts are SciPy's sections.
    Filter split;
    std::string why;
    check("split", filter_split(tf(kB, kA), &split, &why));
    check("two sections", std::to_string(split.sections.size()), "2");
    near("the poles further in first", split.sections[0].a[1], 0.2961403575616696, 1e-9);
    near("those nearest the circle last", split.sections[1].a[0], -1.3209134308194264, 1e-9);
    const Filter whole = filter_joined(split);
    near("joined again", whole.sections[0].a[1], 2.313988414415881, 1e-9);
    near("joined again: b", whole.sections[0].b[2], 0.02894606014629737, 1e-12);
    const Filter zpk = read({entry("F", "zpk", {{"z", "-1 0 -1 0 -1 0 -1 0"}, {"p", kPoles}, {"k", "0.004824343357716228"}})}).at(0).filter;
    near("zeros and poles: the same sections", zpk.sections[1].a[1], 0.6327387928852766, 1e-12);
    near("zeros and poles: k", filter_joined(zpk).sections[0].b[4], 0.004824343357716228, 1e-15);
    check("fewer zeros than poles: delays", filter_joined(read({entry("F", "zpk", {{"z", ""}, {"p", "0.5 0 0.25 0"}, {"k", "3"}})}).at(0).filter).sections[0].b == std::vector<double>({0, 0, 3}));
    // An odd order, a delay before it.
    check("odd", filter_split(tf("0 1 0.5", "1 -1.2 0.6 -0.1"), &split, &why));
    const Filter odd = filter_joined(split);
    near("odd: b", odd.sections[0].b[1], 1, 1e-12);
    near("odd: a", odd.sections[0].a[2], -0.1, 1e-12);
    // Zeros that all lie together, twice over (a narrow band-pass): found only roughly each, right together.
    std::vector<double> b = {1}, a = {1};
    for (int i = 0; i < 5; ++i) {
        const double r = 0.9 + 0.01 * i, w = 0.6 + 0.02 * i;
        auto times = [](std::vector<double>* x, const std::vector<double>& y) {
            std::vector<double> z(x->size() + 2);
            for (size_t m = 0; m < x->size(); ++m)
                for (size_t k = 0; k < 3; ++k) z[m + k] += (*x)[m] * y[k];
            *x = z;
        };
        times(&b, {1, 0, -1});
        times(&a, {1, -2 * r * std::cos(w), r * r});
    }
    a.erase(a.begin());
    Filter band;
    band.sections = {{b, a}};
    check("a band-pass of order 10", filter_split(band, &split, &why) && split.sections.size() == 5);
    // Its poles.
    near("the furthest pole", filter_radius(tf(kEllipB, kEllipA)), 0.9917344875121593, 1e-9);
    near("a pole outside", filter_radius(tf("1", "1 -2.5 1")), 2, 1e-9);
    check("a pole on the circle is not inside", filter_radius(tf("1", "1 -1")) >= 1);
    near("no feedback", filter_radius(tf("1 1", "1")), 0, 0);
}

static void rounding() {
    const Filter butter = read({entry("sos", "sos", {{"sos", kSos}})}).at(0).filter;
    for (const char* line : {"", "format=i18", "scale=none", "form=direct", "format=f32", "format=Q2.30 round=floor"}) {
        const FilterResponse r = filter_response(quantized(butter, line));
        near(std::string("before, SciPy's level at 0.1: ") + line, level(r, r.before, 0.1), -0.013822443131897764, 0.001);
        near(std::string("before, at the cutoff: ") + line, level(r, r.before, 0.2), -3.0102999566398116, 0.03);
        near(std::string("after, in 16 bits or more: ") + line, level(r, r.after, 0.1), -0.0138, 0.1);
        near(std::string("before, at 0.5: ") + line, level(r, r.before, 0.5), -39.05845638466506, 0.02);
    }
    // Each section's coefficients fill the format; the first's output peaks at 1.
    QuantFilter q = quantized(butter, "format=Q1.15");
    const double sum = q.before.sections[0].b[0] + q.before.sections[0].b[1] + q.before.sections[0].b[2];
    near("the first section scaled to a peak of 1", sum / (1 + q.before.sections[0].a[0] + q.before.sections[0].a[1]), 1, 1e-9);
    check("a's shift: -1.32 in Q1.15", std::to_string(q.sections[1].a_shift), "1");
    check("small b's are shifted up", q.sections[0].b_shift < 0);
    check("nothing left out", std::to_string(q.clipped), "0");
    q = quantized(butter, "format=Q1.15 shift=none");
    check("no shifts: -1.05 and -1.32 do not fit", std::to_string(q.clipped), "2");
    check("Q2.14 needs none", std::to_string(quantized(butter, "format=Q2.14 shift=none scale=peak").clipped), "0");
    // -1 fits in Q1.15 and 1 does not: rounding up to 1 takes one more shift.
    Filter one;
    one.sections = {{{0.99999, -0.5}, {}}};
    check("rounded past the end: a shift more", std::to_string(quantized(one, "").sections[0].b_shift), "1");
    one.sections = {{{-1, 0.5}, {}}};
    check("-1", hex_u64(quantized(one, "").sections[0].b[0]), "0x8000");

    // An elliptic filter, narrow: as one section 16 bits make it unstable, as sections they do not.
    const Filter narrow = tf(kEllipB, kEllipA);
    bool bad = false;
    q = quantized(narrow, "form=direct");
    check("unstable", q.broken());
    const std::string said = filter_said(q, filter_response(q), &bad);
    check("said", bad && said.starts_with("h in Q1.15, 1 section: rounding makes it UNSTABLE (its furthest pole goes from 0.9917 to 1.") && said.ends_with("Give it more bits, or form=sections"));
    q = quantized(narrow, "");
    check("as sections it stays stable", !q.unstable() && q.sections.size() == 3);
    const std::string fine = filter_said(q, filter_response(q), &bad);
    check("said: how far off, " + fine, !bad && std::regex_match(fine, std::regex(R"(h in Q1\.15, 3 sections: at most 0\.\d+ dB off in its passband \(at 0\.\d+ of half the sample rate\))")));
    check("in 40 bits, in one", !quantized(narrow, "form=direct format=i40").unstable());
    q = quantized(tf("1", "1 -1"), "");
    check("unstable before: not the rounding's", q.unstable() && !q.broken() && filter_said(q, filter_response(q), &bad).find("it was before rounding") != std::string::npos && bad);
    const FilterResponse on_circle = filter_response(q);
    check("a pole on the circle: a peak there, not a gap", level(on_circle, on_circle.after, 0) >= *std::ranges::max_element(on_circle.after) - 1);
    q = quantized(tf("0.001 0.001", "1 -0.5"), "format=Q1.7 shift=none");
    check("rounded to nothing", filter_said(q, filter_response(q), &bad), "h in Q1.7, 1 section: it passes nothing, every b of a section is rounded to 0");
}

static void options() {
    FilterAsk ask;
    std::string why;
    ask.name = "h";
    check("the defaults", ask.text(), "format=Q1.15 as=c form=auto scale=peak shift=auto round=nearest name=h");
    const std::string all = "format=i18 as=vhdl form=direct scale=none shift=none round=floor name=low_pass";
    check("every option, and back", filter_ask_parse(all, &ask, &why) ? ask.text() : why, all);
    for (const auto& [line, no] : {std::pair{"format=u8", "coefficients have signs: Q1.15 or i16, not u8"}, {"as=rust", "as is c, verilog or vhdl"}, {"name=a__b", "a name is letters, digits and single _, a letter first"},
                                   {"n=3", "\"n=3\": the options are format, as, form, scale, shift, round and name"}, {"scale", "scale is none or peak"}, {"format=i1", "a coefficient has 2 to 64 bits"}})
        check(std::string("no: ") + line, filter_ask_parse(line, &ask, &why) ? "taken" : why, no);
    check("a name", filter_name("H.lp__x_") + " " + filter_name("2x") + " " + filter_name(""), "H_lp_x filter_2x filter");
    quantized(tf("1 1", "1"), "form=sections", &why);
    check("an FIR filter has no sections", why, "an FIR filter is one section: form=direct");
    quantized(tf("0 0", "1 0.5"), "", &why);
    check("nothing passes", why, "it passes nothing: all of a section's b are 0");
    quantized(tf("1 nan", "1 0.5"), "", &why);
    check("not a number", why, "it has a coefficient that is not a number");
}

// ---------------------------------------------------------------- what is written, read back

static std::vector<std::string> all_of(const std::string& s, const std::string& pattern) {
    std::vector<std::string> out;
    const std::regex re(pattern);
    for (std::sregex_iterator i(s.begin(), s.end(), re), end; i != end; ++i) out.push_back((*i)[1]);
    return out;
}

static std::string between(const std::string& s, const std::string& from, const std::string& to) {
    const size_t a = s.find(from);
    if (a == std::string::npos) return {};
    return s.substr(a + from.size(), s.find(to, a) - a - from.size());
}

// The filter a text says, from its numbers and shifts alone.
static Filter read_back(const std::string& text, const FilterAsk& ask, size_t n) {
    Filter f;
    f.sections.resize(n);
    const bool fixed = ask.format.kind != NumFormat::kFloat;
    for (const bool a : {false, true}) {
        const std::string name = std::string("h_") + (a ? "a" : "b");
        std::vector<double> values;
        std::vector<int> shifts(n, 0);
        if (ask.as == FilterAs::kC) {
            const std::string part = std::regex_replace(between(text, " " + name + (text.find(" " + name + "[H_SECTIONS]") != std::string::npos ? "[H_SECTIONS][" : "["), "\n};"), std::regex("//[^\n]*"), "");
            for (const std::string& v : all_of(part.substr(std::min(part.find('{'), part.size())), R"((-?\d[-+.\dex]*)[f)]*,)")) values.push_back(fixed ? std::ldexp(std::stod(v), -static_cast<int>(ask.format.frac)) : ask.format.bits == 32 ? static_cast<double>(std::stof(v)) : std::stod(v));
            const std::string shift = between(text, name + "_shift", ";");
            const std::vector<std::string> by = all_of(shift.substr(std::min(shift.find('='), shift.size())), R"((-?\d+))");
            for (size_t i = 0; i < by.size() && i < n; ++i) shifts[i] = std::stoi(by[i]);
        } else if (ask.as == FilterAs::kVerilog) {
            const std::string N = std::string("H_") + (a ? "A" : "B");
            for (const std::string& v : all_of(between(text, "] " + N + " = {", "};"), "'h([0-9a-f]+)")) values.insert(values.begin(), num_value(std::stoull(v, nullptr, 16), ask.format));
            const std::vector<std::string> by = all_of(between(text, "] " + N + "_SHIFT = {", "};"), "'h([0-9a-f]+)");
            for (size_t i = 0; i < by.size(); ++i) shifts[n - 1 - i] = static_cast<signed char>(std::stoi(by[i], nullptr, 16));
        } else {
            for (const std::string& v : all_of(between(text, "constant " + name + " :", ");\n"), "=> x?\"([0-9a-f]+)\"")) values.push_back(num_value(std::stoull(v, nullptr, ask.format.bits % 4 ? 2 : 16), ask.format));
            const std::vector<std::string> by = all_of(between(text, "constant " + name + "_shift :", ";"), "=> (-?\\d+)");
            for (size_t i = 0; i < by.size() && i < n; ++i) shifts[i] = std::stoi(by[i]);
        }
        const size_t each = values.size() / n;
        for (size_t i = 0; i < values.size(); ++i) (a ? f.sections[i / each].a : f.sections[i / each].b).push_back(std::ldexp(values[i], shifts[i / each]));
    }
    return f;
}

static void writing() {
    const Filter narrow = tf(kEllipB, kEllipA), taps = read({entry("t", "row", {{"row", "0.02 -0.1 0.55 -0.1 0.02"}})}).at(0).filter;
    for (const char* as : {"c", "verilog", "vhdl"})
        for (const char* format : {"Q1.15", "i18", "Q2.30", "i64", "i7", "f32", "f64", "bf16"})
            for (const char* form : {"form=auto", "form=direct", "taps"}) {
                const bool fir = std::string(form) == "taps";
                const std::string line = std::string("as=") + as + " format=" + format + (fir ? "" : std::string(" ") + form), what = line + (fir ? " (taps)" : "");
                if (std::string(as) == "c" && std::string(format) == "bf16") continue;  // (its bits: read below)
                const QuantFilter q = quantized(fir ? taps : narrow, line);
                std::string text, why;
                check(what, filter_write(q, "H of here", "said", false, &text, &why));
                QuantFilter back = q;
                back.after = read_back(text, q.ask, q.sections.size());
                const FilterResponse plotted = filter_response(q), written = filter_response(back);
                double off = 0;
                for (size_t i = 0; i < plotted.at.size(); ++i) off = std::max(off, std::fabs(plotted.after[i] - written.after[i]));
                near("the written numbers have the plotted response: " + what, off, 0, 1e-9);
            }
    std::string text, why;
    QuantFilter q = quantized(taps, "format=Q1.7");
    check("C", filter_write(q, "taps of design.py", "h in Q1.7, 5 taps", false, &text, &why));
    check("C", text,
          "// h: the filter taps of design.py, rounded by blit\n"
          "// format=Q1.7 as=c form=auto scale=peak shift=auto round=nearest name=h\n"
          "// h in Q1.7, 5 taps\n"
          "//\n"
          "// y[n] = 2^b_shift * sum(b[k] x[n-k])\n"
          "// A coefficient is its number / 2^7; its value, the shift in it, is beside it.\n"
          "\n#ifndef H_COEFFICIENTS_H\n#define H_COEFFICIENTS_H\n\n#include <stdint.h>\n\n\n"
          "#define H_B_COUNT 5\nstatic const int8_t h_b_shift = 0;\nstatic const int8_t h_b[H_B_COUNT] = {\n"
          "    3,  // 0.0234375\n    -13,  // -0.1015625\n    70,  // 0.546875\n    -13,  // -0.1015625\n    3,  // 0.0234375\n};\n\n#endif\n");
    check("a warning in the text, on one line", filter_write(quantized(narrow, "form=direct"), "a\nb", "UNSTABLE", true, &text, &why) && text.find("// WARNING: UNSTABLE\n") != std::string::npos && text.find("the filter a b,") != std::string::npos);
    check("bf16 in C: its bits", filter_write(quantized(taps, "format=bf16"), "t", "", false, &text, &why) && text.find("static const uint16_t h_b[H_B_COUNT] = {\n    0x3ca4,") != std::string::npos);
    check("the least of 64 bits", [&] {
        Filter f;
        f.sections = {{{-1, 0.5}, {}}};
        return filter_write(quantized(f, "format=i64 shift=none"), "t", "", false, &text, &why) && filter_write(quantized(f, "format=Q1.63 shift=none"), "t", "", false, &text, &why) && text.find("    INT64_MIN,") != std::string::npos;
    }());
    Filter lots;
    lots.sections = {{std::vector<double>(5000, 0.5), {}}};
    check("more than a Verilog vector holds", !filter_write(quantized(lots, "as=verilog"), "t", "", false, &text, &why) && why.starts_with("Verilog promises no vector"));
    FilterAsk ask;
    ask.name = "lp";
    std::string files;
    for (const FilterAs as : {FilterAs::kC, FilterAs::kVerilog, FilterAs::kVhdl}) ask.as = as, files += filter_file(ask) + " " + std::string(filter_language(as)) + " ";
    check("files", files, "lp.h c lp.vh verilog lp_pkg.vhd vhdl ");
}

int main() {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    reading();
    sections();
    rounding();
    options();
    writing();
    if (failed) std::printf("%d failed\n", failed);
    else std::puts("filterquant: all passed");
    return failed ? 1 : 0;
}

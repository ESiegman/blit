// Results in lower precisions (arrayformats.hpp): each format's rounding
// against NumPy's and ml_dtypes' (tests/numformats/rounding.txt), what is
// said of a result computed in one, the files they are read from, and the
// script that runs a command in each.
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <string>

#include "arrayformats.hpp"
#include "strutil.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void check(const std::string& what, bool good) { check(what, good ? "yes" : "no", "yes"); }

static NumFormat format(const std::string& name) {
    NumFormat f;
    std::string why;
    if (!num_format_parse(name, &f, &why)) check("the format " + name, why, "");
    return f;
}

static void reference() {
    std::ifstream in("tests/numformats/rounding.txt");
    std::map<std::string, int> codes, rounded;
    int over = 0;
    for (std::string l; std::getline(in, l);) {
        const std::vector<std::string_view> w = str_split(l, ' ');
        if (w.size() != 4 || l[0] == '#') continue;
        const std::string name(w[1]);
        const NumFormat f = format(name);
        if (w[0] == "v") {
            const double got = num_value(std::strtoull(std::string(w[2]).c_str(), nullptr, 16), f), want = std::strtod(std::string(w[3]).c_str(), nullptr);
            check(l, std::isnan(want) ? std::isnan(got) : std::bit_cast<u64>(got) == std::bit_cast<u64>(want));
            ++codes[name];
        } else {
            u64 raw = 0;
            bool fits = false;
            num_encode({true, 0, std::strtod(std::string(w[2]).c_str(), nullptr)}, f, NumRound::kNearest, false, &raw, &fits);
            check(l, fits ? hex_u64(raw).substr(2) : "over", std::string(w[3]));
            over += fits ? 0 : 1, ++rounded[name];
        }
    }
    check("all six formats were in the table", codes.size() == 6 && rounded.size() == 6 && over > 12);
    for (const auto& [name, n] : codes) check(name + "'s codes and roundings", n >= 150 && rounded[name] >= 100);
}

static void limits() {
    const auto g = [](double v) {
        char b[40];
        std::snprintf(b, sizeof b, "%.9g", v);
        return std::string(b);
    };
    check("largest", g(num_float_max(format("f16"))) + " " + g(num_float_max(format("bf16"))) + " " + g(num_float_max(format("e4m3"))) + " " + g(num_float_max(format("e5m2"))) + " " + g(num_float_max(format("e4m3fnuz"))),
          "65504 3.38953139e+38 448 57344 240");
    check("smallest normal", g(num_float_normal(format("e4m3"))) + " " + g(num_float_normal(format("f16"))), "0.015625 6.10351562e-05");
    check("a step at 1, at 0 and beyond the end", g(num_float_step(1, format("bf16"))) + " " + g(num_float_step(0, format("e4m3"))) + " " + g(num_float_step(1e9, format("e4m3"))), "0.0078125 0.001953125 32");
    check("other names", format("float8_e4m3fn") == format("e4m3") && format("bfloat16") == format("bf16") && format("e5m2").text() == "e5m2" && format("e5m2fnuz").text() == "e5m2fnuz");
}

static void losses() {
    const std::vector<double> full = {1, 1.0001, 70000, 1e-9, 0, NAN, 3e-5};
    const FormatLoss r = format_rounded(full, format("f16"));
    check("rounded: counted, beyond, lost, subnormal", std::to_string(r.n) + " " + std::to_string(r.beyond) + " " + std::to_string(r.lost) + " " + std::to_string(r.subnormal), "6 1 1 1");
    check("the scale that fits", format_scale(full, format("e4m3")) == std::ldexp(1.0, -8) && format_scale({448}, format("e4m3")) == 1 && format_scale({449}, format("e4m3")) == 0.5);
    check("scaled, nothing is beyond", format_rounded(full, format("e4m3"), std::ldexp(1.0, -8)).beyond == 0);
    // (Three steps of bf16 off at 1; exactly what rounding gives; a value of no bf16; one that broke.)
    const std::vector<double> x = {1, 1.001, 2, 3, 5}, y = {1 + 3 * 0.0078125, 1, 2.001, INFINITY, 5};
    const FormatLoss c = format_computed(x, y, format("bf16"));
    check("computed: nearest, broken, foreign", std::to_string(c.nearest) + " " + std::to_string(c.broken) + " " + std::to_string(c.foreign), "2 1 1");
    check("the worst first", c.worst_at == std::vector<u64>{3, 0} && std::isinf(c.worst));
    std::vector<double> nearest;
    for (const double v : x) nearest.push_back(static_cast<double>(static_cast<float>(v)));
    check("f32 rounded is as good as f32 can be", format_computed(x, nearest, format("f32")).nearest == 5 && format_computed(x, nearest, format("f32")).worst_at.empty());
    // A long sum's error shows beside rounding's.
    const FormatLoss exact = format_computed({1, 2}, {1, 2}, format("e4m3"));
    check("no error at all", std::isinf(exact.snr) && exact.snr > 0);
    check("nothing but zeros", format_scale({0, 0}, format("e4m3")) == 1 && format_rounded({0, 0}, format("e4m3")).n == 2);
}

static std::string npy(const std::string& descr, const std::string& shape, const std::string& data) {
    std::string h = "{'descr': '" + descr + "', 'fortran_order': False, 'shape': " + shape + ", }\n";
    return std::string("\x93NUMPY\x01\x00", 8) + static_cast<char>(h.size()) + '\0' + h + data;
}

static void files() {
    NumArray a;
    std::string why;
    // (1 and -2 as bf16 and as e4m3.)
    const std::string bf("\x80\x3f\x00\xc0", 4), fp8("\x38\xc0", 2);
    check("bf16 in a .npy", array_read("a.npy", npy("<V2", "(2,)", bf), "bf16", &a, &why) && a.v == std::vector<double>{1, -2} && a.what == "npy bf16 (2,)" && a.kind == 'f');
    check("its type not told", !array_read("a.npy", npy("<V2", "(2,)", bf), "", &a, &why));
    check("and why", why, "the .npy does not say which float of 16 bits it holds: add dtype=bf16");
    check("of another size", !array_read("a.npy", npy("<V2", "(2,)", bf), "e4m3", &a, &why) && why == "the .npy holds values of 16 bits, not e4m3");
    check("8 bits in a .npy", array_read("a.npy", npy("|V1", "(1, 2)", fp8), "e4m3", &a, &why) && a.v == std::vector<double>{1, -2} && a.shape == std::vector<u64>{1, 2});
    check("NumPy's f1 is ml_dtypes' e5m2", array_read("a.npy", npy("<f1", "(1,)", "\x3c"), "", &a, &why) && a.v == std::vector<double>{1});
    check("a raw file", array_read("a.bin", bf, "bf16", &a, &why) && a.v == std::vector<double>{1, -2} && a.what == "raw bf16 (2,)");
    check("cut short", !array_read("a.npy", npy("<V2", "(3,)", bf), "bf16", &a, &why) && why == "the .npy is cut short: 4 bytes for 3 values");
    check("a raw file's type by its size", format_file_type(8, 4, format("bf16")) + " " + format_file_type(16, 4, format("bf16")) + " " + format_file_type(32, 4, format("bf16")) + " " + format_file_type(7, 4, format("e4m3")), "bf16 f4 f8 e4m3");

    std::vector<FormatFile> f;
    std::string type;
    check("the results typed", format_files_parse("f16=a.npy  bf16='b c.npy' dtype=f8", &f, &type, &why) && f.size() == 2 && f[1].path == "b c.npy" && f[1].format == format("bf16") && type == "f8");
    check("none", format_files_parse(" ", &f, &type, &why) && f.empty() && type.empty());
    check("no format", !format_files_parse("f17=a.npy", &f, &type, &why));
    check("and why it is none", why, "\"f17\" is no floating-point format: f16, bf16, e4m3, e5m2, e4m3fnuz, e5m2fnuz, f32, f64");
    check("no file", !format_files_parse("a.npy", &f, &type, &why));
}

static void page() {
    NumArray full;
    full.v = {1, 1.001, 700, 0.3}, full.shape = {2, 2}, full.what = "npy <f4 (2, 2)";
    FormatResult bf{format("bf16"), "bf.npy", full}, fp{format("e4m3"), "fp8.npy", full}, odd{format("f16"), "odd.npy", full};
    bf.got.v = {1, 1, 704, 0.5};
    fp.got.v = {1, 1, 448, 0.3125};
    odd.got.v = {1};
    const std::string md = formats_markdown("full.npy", full, {bf, fp, odd});
    check("a result that lost more than rounding", md.find("**bf16** (bf.npy): 50% of its values are the nearest bf16 numbers; the worst is 102 steps off (rounding alone: at most a half); computing in it lost ") != std::string::npos);
    check("where it is worst", md.find("| [1, 1] | 0.3 | 0.5 | 0.30078125 | 102 |") != std::string::npos);
    check("one as good as it can be", md.find("**e4m3** (fp8.npy): every value is the nearest e4m3 number to the full one") != std::string::npos);
    check("of another size", md.find("**f16** (odd.npy) has 1 values, not 4: not compared.") != std::string::npos);
    check("beyond e4m3, and scaled", md.find("| e4m3 | 448 | 1 (25%) | 0 |") != std::string::npos && md.find("| e4m3 \xC3\x97 2^-1 | 448 | 0 | 0 |") != std::string::npos);
    if (failed) std::printf("%s\n", md.c_str());
}

static void runs() {
    FormatRunAsk a;
    std::string why;
    check("no {format}", !format_run_parse("./sim", "out.npy", "f32 f16", &a, &why) && why.starts_with("Write {format}"));
    check("one format", !format_run_parse("./sim {format}", "out.npy", "f32", &a, &why));
    check("not the full one first", !format_run_parse("./sim {format}", "out.npy", "f16 f32", &a, &why) && why.starts_with("The first format is"));
    check("formats and what they are called", format_run_parse("./sim -t {format} -o {format}.npy", "{format}.npy", "f32=float32 bf16=bfloat16", &a, &why) && a.formats.size() == 2 && a.formats[1].as == "bfloat16");
    const std::string s = format_run_script(a);
    check("each run is told its own", s.find("(./sim -t float32 -o float32.npy\n)") != std::string::npos && s.find("(./sim -t bfloat16 -o bfloat16.npy\n)") != std::string::npos);
    FormatRunSaid said;
    for (const char* l : {"", "==blit== run 0", "loading", "==blit== result 0 /c/0-float32.npy", "==blit== run 1"}) said.line(l, a);
    check("under way", said.running + " " + std::to_string(said.files.size()), "bfloat16 1");
    for (const char* l : {"no such type: bfloat16", "", "==blit== failed 1 2"}) said.line(l, a);
    check("one that fails", said.failed, "The command failed with bfloat16 (status 2): no such type: bfloat16");
}

int main() {
    reference();
    limits();
    losses();
    files();
    page();
    runs();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("arrayformats: ok\n");
    return failed ? 1 : 0;
}

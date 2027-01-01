// Rows of the wave tab that scripts and models make (wavescript.cpp,
// wavemodel.cpp): the line they are said in, the values given to a script,
// what it answers, and a model's samples lined up with a signal. (Running
// them: tests/drive/wavelines.py.)
#include <cmath>
#include <cstdio>
#include <memory>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include "wave.hpp"
#include "wavecompare.hpp"
#include "wavemodel.hpp"
#include "wavescript.hpp"

using namespace blit;

static int failed = 0;
static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL %s\n--- got\n%s\n--- want\n%s\n", what, got.c_str(), want.c_str());
    ++failed;
}

static std::string line(const std::string& text) {
    WaveLine l;
    std::string why;
    return wave_line_parse(text, &l, &why) ? wave_line_text(l) : "no: " + why;
}

static std::unique_ptr<Wave> dump(const std::string& vcd) {
    auto made = std::make_unique<Wave>();
    Wave& w = *made;
    VcdReader r(&w);
    r.feed(vcd);
    r.finish();
    if (!w.error.empty()) std::printf("FAIL: the dump: %s\n", w.error.c_str()), ++failed;
    return made;
}

static std::string bits(int v, int width) {
    std::string s = "b";
    for (int i = width - 1; i >= 0; --i) s += (v >> i) & 1 ? '1' : '0';
    return s;
}

static void lines() {
    check("a translator", line("translate  tools/p.py:head   sig=tb.a,tb.b"), "translate tools/p.py:head sig=tb.a,tb.b");
    check("a name with blanks", line("timing \"my log.txt\""), "timing \"my log.txt\"");
    check("a quote in it", line(R"(timing "a \"b\" c")"), R"(timing "a \"b\" c")");
    check("a model", line("model fir.py in=x out=y clk=c format=Q1.7 delay=3 tol=1"), "model fir.py in=x out=y clk=c format=Q1.7 delay=3 tol=1");
    check("no signal", line("translate riscv"), "no: sig= is missing: the signal it reads");
    check("nothing to run", line("translate sig=a"), "no: translate, then the script that is run (its name, or its path)");
    check("a run", line("run kept  out=y clk=c delay=-3 tol=0.5"), "run kept out=y clk=c delay=-3 tol=0.5");
    check("another run", line("run old.vcd out=y"), "no: run kept, then key=value: the run it is compared with is the one kept");
    check("a run of no signal", line("run kept clk=c"), "no: out= is missing: the signal compared in the two runs");
    check("a run has no inputs", line("run kept out=y in=x"), "no: No in= here (out, clk, out_valid, format, delay, tol)");
    check("no such word", line("model a.py out=y colour=red"), "no: No colour= here (in, out, clk, in_valid, out_valid, format, in_format, delay, tol)");
    check("none at all", line("timing a.log x=1"), "no: No x= here");
    check("what it is", std::string(wave_line_is("model a out=b") ? "1" : "0") + (wave_line_is("modelled") ? "1" : "0") + (wave_line_is("i2c scl=a") ? "1" : "0"), "100");
    WaveLine l;
    std::string why;
    wave_line_parse("translate a:b/c.py:head sig=x", &l, &why);
    check("file and function", l.file() + "|" + l.function(), "a:b/c.py|head");

    const auto made = dump("$scope module tb $end\n$scope module dut $end\n$var wire 8 a data $end\n$var wire 1 c clk $end\n$upscope $end\n$upscope $end\n$enddefinitions $end\n#0\nb1 a\n0c\n#5\n");
    const Wave& w = *made;
    wave_line_parse("model f.m out=data clk=clk", &l, &why);
    wave_line_whole(w, &l, "tb.dut", &why);
    check("names made whole", wave_line_text(l), "model f.m out=tb.dut.data clk=tb.dut.clk");
    wave_line_parse("translate f.py sig=nosuch", &l, &why);
    check("a signal that is not there", wave_line_whole(w, &l, "tb.dut", &why) ? "found" : why, "No signal nosuch in the dump");
}

static void values() {
    const auto made = dump(
        "$timescale 1ns $end\n$scope module t $end\n$var wire 80 a wide $end\n$var wire 4 b nib $end\n$var real 64 r re $end\n$var string 1 s st $end\n$var event 1 e ev $end\n$upscope $end\n$enddefinitions $end\n"
        "#0\nb0 a\nbx b\nr1.5 r\nsIDLE s\n#10\nb1 a\nb1010 b\n#20\nb10000000000000000000000000000000000000000000000000000000000000000000000000000000 a\n#30\nb1 a\nb10zx b\n#40\nr-2 r\n1e\n");
    const Wave& w = *made;
    const auto words = [&](std::vector<std::string> names) {
        std::vector<u32> vars;
        for (const std::string& n : names)
            for (u32 v = 0; v < w.vars.size(); ++v)
                if (w.path(v) == "t." + n) vars.push_back(v);
        WaveValues v;
        std::string why, s;
        if (!wave_values(w, vars, &v, &why)) return "no: " + why;
        for (const std::string& k : v.keys) {
            s += (s.empty() ? "" : " ; ") + k + (wave_key_unknown(k) ? "?" : "");
        }
        for (const auto& [t, k] : v.row) s += " " + std::to_string(t) + "=" + std::to_string(k);
        return s;
    };
    check("each value once", words({"wide"}), "0x0 ; 0x1 ; 0x80000000000000000000 0=0 10=1 20=2 30=1");
    check("unknown bits", words({"nib"}), "bxxxx? ; 0xa ; b10zx? 0=0 10=1 30=2");
    check("two signals", words({"wide", "nib"}), "0x0\tbxxxx? ; 0x1\t0xa ; 0x80000000000000000000\t0xa ; 0x1\tb10zx? 0=0 10=1 20=2 30=3");
    check("a real and a string", words({"re", "st"}), "r1.5\t\"IDLE\" ; r-2\t\"IDLE\" 0=0 40=1");
    check("an event", words({"ev"}), "no: t.ev is an event: it has no value");

    WaveValues v;
    v.keys = {"0x0", "0x1", "bx"};
    v.row = {{0, 2}, {10, 0}, {20, 1}, {30, 0}};
    const auto row = [&](std::vector<WaveSaid> said) {
        std::vector<const WaveSaid*> at;
        for (const WaveSaid& s : said) at.push_back(&s);
        const Lane l = wave_said_lane(v, at);
        std::string s = l.kind() == LaneKind::kReal ? "real" : "text";
        for (u64 i = 0; i < l.size(); ++i) {
            char b[40];
            if (l.kind() == LaneKind::kReal) std::snprintf(b, sizeof b, "%g", l.real(i));
            s += " " + std::to_string(l.time(i)) + "=" + (l.kind() == LaneKind::kReal ? std::string(std::isnan(l.real(i)) ? "-" : b) : std::string(l.text(i)));
        }
        return s;
    };
    const WaveSaid x{WaveSaid::kText, "x", 0}, none, half{WaveSaid::kNumber, "", 0.5}, ten{WaveSaid::kNumber, "", 10}, add{WaveSaid::kText, "add", 0};
    check("numbers", row({half, ten, x}), "real 0=- 10=0.5 20=10 30=0.5");
    check("text and numbers", row({add, ten, x}), "text 0=x 10=add 20=10 30=add");
    check("nothing said", row({none, add, x}), "text 0=x 10= 20=add 30=");
}

static void python() {
    WaveScriptAsk a;
    a.line.kind = WaveLine::kTranslate;
    a.signals = {{"t.a", 4}};
    a.keys = {"0x1", "\"a\\tb\"", "0x2", "0x3", "0x4"};
    check("what it is given", wave_python_input(a), "{\"kind\":\"translate\",\"signals\":[{\"name\":\"t.a\",\"width\":4}]}\n0x1\n\"a\\tb\"\n0x2\n0x3\n0x4\n");
    WaveScriptAnswer got;
    bool ok = wave_python_output("\"one\"\n2.5\nnull\n{\"error\": \"p.py:3: KeyError: 3\", \"short\": \"KeyError\"}\n{\"error\": \"p.py:3: KeyError: 4\", \"short\": \"KeyError\"}\n", a, &got);
    std::string s = ok ? "" : "no ";
    for (const WaveSaid& w : got.said) s += w.kind == WaveSaid::kText ? "[" + w.text + "]" : w.kind == WaveSaid::kNumber ? std::to_string(static_cast<int>(w.number * 2)) + "/2" : "-";
    check("what it answered", s + " " + got.warning, "[one]5/2-[!KeyError][!KeyError] p.py:3: KeyError: 3 (and 1 other value)");
    got = {};
    ok = wave_python_output("\"one\"\n", a, &got);
    check("it ended early", ok ? "ok" : got.why, "it ended before it had answered");
    got = {};
    ok = wave_python_output("{\"why\": \"p.py:1: no\"}\n", a, &got);
    check("it did not load", ok ? "ok" : got.why, "p.py:1: no");
    WaveScriptAsk m;
    m.line.kind = WaveLine::kModel;
    m.inputs = {{1, -2, std::nan("")}};
    check("a model's samples", wave_python_input(m), "{\"kind\":\"model\",\"signals\":[]}\n[1.0,-2.0,null]\n");
    m.whole = true;
    check("whole ones", wave_python_input(m), "{\"kind\":\"model\",\"signals\":[]}\n[1,-2,null]\n");
    m.inputs = {{0x1p200}};
    check("one with every digit", wave_python_input(m), "{\"kind\":\"model\",\"signals\":[]}\n[1606938044258990275541962092341162602522202993782792835301376]\n");
    got = {};
    ok = wave_python_output("{\"samples\": [0.5, null, -1]}\n", m, &got);
    check("a model's answer", std::to_string(ok) + " " + std::to_string(got.samples.size()) + (std::isnan(got.samples.at(1)) ? " gap" : ""), "1 3 gap");
}

// x counts through a few Q1.7 values, a register a clock; y is x two clocks later, 1 off at one of them.
static std::unique_ptr<Wave> design(bool valid) {
    std::string v = "$timescale 1ns $end\n$scope module tb $end\n$var wire 1 c clk $end\n$var wire 8 x x [7:0] $end\n$var wire 8 y y [7:0] $end\n$var wire 1 v out_valid $end\n$upscope $end\n$enddefinitions $end\n#0\n0c\nbx x\nbx y\n0v\n";
    const int in[] = {0, 0, 16, 32, -64, 127, -128, 5, 9, 3, 1, 0};
    for (int i = 0; i < 14; ++i) {
        v += "#" + std::to_string(10 * i + 5) + "\n1c\n";
        if (i < 12) v += bits(in[i] & 255, 8) + " x\n";
        const int d = i - 2;
        if (d >= 0) v += bits((in[d] + (d == 4 ? 1 : 0)) & 255, 8) + " y\n";
        if (valid && d == 0) v += "1v\n";
        v += "#" + std::to_string(10 * i + 10) + "\n0c\n";
    }
    return dump(v + "#150\n");
}

static std::string compared(const Wave& w, const std::string& text, std::vector<double> (*model)(const std::vector<double>&)) {
    WaveLine l;
    std::string why;
    WaveModelTaken t;
    if (!wave_line_parse(text, &l, &why) || !wave_model_take(w, l, &t, &why)) return "no: " + why;
    WaveModelGot g;
    if (!wave_model_compare(w, t, model(t.inputs.empty() ? std::vector<double>{0, 0.125, 0.25} : t.inputs[0]), l, &g, &why)) return "no: " + why;
    return g.said;
}

static void models() {
    const auto w_made = design(false), valid_made = design(true);
    const Wave &w = *w_made, &valid = *valid_made;
    const auto same = [](const std::vector<double>& x) { return x; };
    check("the delay is found", compared(w, "model fir.py in=tb.x out=tb.y clk=tb.clk format=Q1.7", same),
          "tb.y against fir.py: 11 samples, 2 samples behind it; largest error 0.007812 (1 LSB) at 65 ns, rms 0.002356, signal to error 45.8 dB");
    check("a delay given", compared(w, "model fir.py in=tb.x out=tb.y clk=tb.clk format=Q1.7 delay=1 tol=1", same).substr(0, 51), "tb.y against fir.py: 11 samples, 1 sample behind it");
    check("a tolerance", compared(w, "model fir.py in=tb.x out=tb.y clk=tb.clk format=Q1.7 tol=0.5", same).substr(118), " error 45.8 dB; 1 beyond 0.003906 (0.5 LSB), the first at 65 ns");
    check("within it", compared(w, "model fir.py in=tb.x out=tb.y clk=tb.clk format=Q1.7 tol=1", same).substr(118), " error 45.8 dB; none beyond 0.007812 (1 LSB)");
    check("whole numbers", compared(w, "model fir.py in=tb.x out=tb.y clk=tb.clk", same).substr(52), "; largest error 1 at 65 ns, rms 0.3015, signal to error 45.8 dB");
    check("only the valid ones", compared(valid, "model fir.py in=tb.x out=tb.y clk=tb.clk out_valid=tb.out_valid format=Q1.7", same).substr(0, 52), "tb.y against fir.py: 11 samples, 0 samples behind it");
    check("no clock", compared(w, "model fir.py in=tb.x out=tb.y", same), "no: clk= is missing: the clock the samples are taken at");
    check("a bus as the clock", compared(w, "model fir.py in=tb.x out=tb.y clk=tb.x", same), "no: tb.x is no clock: it is not one bit");
    check("a format too wide", compared(w, "model fir.py out=tb.y clk=tb.clk format=Q4.12", same), "no: \"Q4.12\" is no format for 8 bits (Q1.7, UQ0.8, signed, unsigned or float)");
    check("nothing given back", compared(w, "model fir.py in=tb.x out=tb.y clk=tb.clk", [](const std::vector<double>&) { return std::vector<double>{}; }), "no: fir.py gave no samples");

    // A step is not taken for the quiet before it: 40 samples at 0, then the filter's answer.
    std::string v = "$timescale 1ns $end\n$scope module tb $end\n$var wire 1 c clk $end\n$var wire 8 x x [7:0] $end\n$var wire 8 y y [7:0] $end\n$upscope $end\n$enddefinitions $end\n#0\n0c\nb0 x\nb0 y\n";
    for (int i = 0; i < 80; ++i) v += "#" + std::to_string(10 * i + 5) + "\n1c\n" + bits(i >= 40 ? 50 + i : 0, 8) + " x\n" + bits(i >= 47 ? 50 + i - 7 : 0, 8) + " y\n#" + std::to_string(10 * i + 10) + "\n0c\n";
    check("a late step", compared(*dump(v), "model f.m in=tb.x out=tb.y clk=tb.clk format=unsigned", same), "tb.y against f.m: 73 samples, 7 samples behind it, no difference");

    WaveFormat q;
    q.radix = WaveRadix::kFixed, q.sign = true, q.frac = 7;
    check("a first line", wave_line_text(wave_model_guess(valid, "models/fir.py", 2, q)), "model models/fir.py in=tb.x out=tb.y clk=tb.clk out_valid=tb.out_valid format=Q1.7");
    WaveFormat plain, sgn;
    sgn.radix = WaveRadix::kSigned;
    check("the same numbers", std::string(wave_same_numbers(q, q) ? "1" : "0") + (wave_same_numbers(q, plain) ? "1" : "0") + (wave_same_numbers(sgn, plain) ? "1" : "0"), "100");

    const auto numbers = [&](const std::string& text, const std::string& file, const WaveFormat& f, u32 width = 8) {
        std::vector<double> got;
        std::string why, s;
        if (!wave_model_numbers(text, file, f, width, &got, &why)) return "no: " + why;
        for (const double x : got) {
            char b[40];
            std::snprintf(b, sizeof b, "%g ", x);
            s += b;
        }
        return s;
    };
    check("a csv", numbers("time,y\n# one\n0.5,-1e-1\n\n2 % two\n", "out/y.csv", q), "0.5 -0.1 2 ");
    check("a word in it", numbers("1\ntwo\n", "out/y.txt", q), "no: y.txt:2: \"two\" is no number");
    check("a memory file", numbers("@0 40 // half\nff\n", "Y.HEX", q), "0.5 -0.0078125 ");
    WaveFormat deep = q;
    deep.frac = 80;
    check("one of a bus of 96 bits", numbers("0x000180000000000000000000 FFFF80000000000000000000\n", "y.mem", deep, 96), "1.5 -0.5 ");
    check("no hex in it", numbers("0x\n", "y.mem", deep, 96), "no: y.mem:1: \"0x\" is no number");
    check("empty", numbers("\n", "y.txt", q), "no: no numbers in y.txt");
    check("MATLAB's statement", wave_model_statement("/a/it's/fir.m", 2, "/t/in", "/t/out"),
          "addpath('/a/it''s'); blit_file = fopen('/t/in'); blit_in = fscanf(blit_file, '%f', [2 Inf])'; fclose(blit_file); blit_out = double(fir(blit_in(:, 1), blit_in(:, 2))); blit_file = fopen('/t/out', 'w'); fprintf(blit_file, '%.17g\\n', real(blit_out)); fclose(blit_file);");
    check("the samples it is given", wave_model_columns({{0.5, std::nan("")}, {-1, 2}}), "0.5 -1\nNaN 2\n");
    check("a function", std::string(wave_m_function("% says\n%{\nfunction no\n%}\nfunction y = fir(x)\n") ? "1" : "0") + (wave_m_function("x = 1;\nfunction y = f(x)\n") ? "1" : "0"), "10");
}

// Two runs compared (wavecompare.hpp).
static void compared() {
    const std::string head = "$timescale 1ns $end\n$scope module t $end\n$var wire 8 a bus [7:0] $end\n$var event 1 e ev $end\n$var wire 1 l l $end\n$upscope $end\n$enddefinitions $end\n#0\nb0 a\n0l\n";
    const auto one = dump(head + "#10\n1e\n#20\n1e\n#30\n1e\n#40\nb1 a\n1l\n#50\n0l\n");
    const auto two = dump(head + "#12\n1e\n#20\n1e\n#30\n1e\n#40\nb1 a\nHl\n#50\nLl\n");
    const auto lane = [](const Wave& w, u32 v) -> const Lane& { return w.lanes[w.vars[v].lane]; };
    const WaveFormat f;
    const auto differ = [&](u32 v, u64 lo, u64 hi) { return std::string(wave_lanes_differ(lane(*one, v), lane(*two, v), 0, f, lo, hi) ? "1" : "0"); };
    check("the bus the same; the event's first at another time; std_logic's H is not 1", differ(0, 0, 50) + differ(1, 0, 50) + differ(2, 0, 50), "011");
    check("events before the stretch both runs reach are not of it", differ(1, 15, 50), "0");
}

// A run of a design whose output takes `values` (text of bits, or a real's),
// one a clock from cycle `late` on, `cycles` of them in all, 0 before; a
// cycle is `period` of the dump's own units.
struct Ran {
    std::vector<std::string> values;
    int late = 0, cycles = 100, width = 8, period = 10;
    const char* unit = "1ns";
    const char* name = "y";
};
static std::unique_ptr<Wave> ran(const Ran& r) {
    const bool real = r.width == 0;
    std::string v = std::string("$timescale ") + r.unit + " $end\n$scope module tb $end\n$var wire 1 c clk $end\n$var " + (real ? "real 64" : "wire " + std::to_string(r.width)) + " y " + r.name + " $end\n$var wire 1 v valid $end\n$upscope $end\n$enddefinitions $end\n#0\n0c\n0v\n" + (real ? "r0 y\n" : "b0 y\n");
    for (int i = 0; i < r.cycles; ++i) {
        v += "#" + std::to_string(r.period * i + r.period / 2) + "\n1c\n";
        if (i >= r.late && static_cast<size_t>(i - r.late) < r.values.size()) v += (real ? "r" : "b") + r.values[static_cast<size_t>(i - r.late)] + " y\n" + (i % 2 ? "1v\n" : "0v\n");
        v += "#" + std::to_string(r.period * (i + 1)) + "\n0c\n";
    }
    return dump(v);
}

// Values that repeat nowhere within a hundred.
static std::vector<std::string> noise(int n, int width, int wrong = -1, int by = 0) {
    std::vector<std::string> out;
    unsigned x = 1;
    for (int i = 0; i < n; ++i) {
        x = x * 1103515245u + 12345u;
        out.push_back(bits((static_cast<int>(x >> 16 & 127) - 64 + (i == wrong ? by : 0)) & ((1 << width) - 1), width).substr(1));
    }
    return out;
}

// Two runs compared within a tolerance, lined up by a delay.
static void within() {
    const std::string line = "run kept out=tb.y clk=tb.clk format=signed";
    const auto against = [&](const Wave& a, const Wave& b, const std::string& text, WaveRunCompared* got = nullptr) {
        WaveLine l;
        std::string why;
        WaveRunCompared c;
        const bool ok = wave_line_parse(text, &l, &why) && wave_run_compare(a, b, "the run kept", l, &c, &why);
        if (got) *got = std::move(c);
        return ok ? got ? got->got.said : c.got.said : "no: " + why;
    };
    const auto kept = ran({.values = noise(90, 8)}), late = ran({.values = noise(90, 8), .late = 5});
    const Lane &a = late->lanes[1], &b = kept->lanes[1];
    WaveFormat sgn;
    sgn.radix = WaveRadix::kSigned;
    check("exactly, a run shifted by five cycles is another", std::to_string(wave_lanes_differ(a, b, 0, sgn, 0, 1000)), "1");
    WaveRunCompared got;
    check("shifted by five cycles: equal once the delay is found", against(*late, *kept, line, &got), "tb.y against the run kept: 95 samples, 5 samples behind it, no difference");
    check("its two rows", std::to_string(got.got.model.size()) + " " + std::to_string(got.got.error.size()) + " " + std::to_string(got.taken.out.size()), "92 2 0");  // (a value again is no change)
    check("the kept one the later: ahead of it", against(*kept, *late, line), "tb.y against the run kept: 95 samples, 5 samples ahead of it, no difference; compared up to 945 ns, where the run kept ends");
    check("that delay given", against(*kept, *late, line + " delay=-5").substr(27, 33), "95 samples, 5 samples ahead of it");
    check("the same run", against(*kept, *kept, line), "tb.y against the run kept: 100 samples, 0 samples behind it, no difference");
    check("a model is never behind", compared(*design(false), "model fir.py in=tb.x out=tb.y clk=tb.clk delay=-1", [](const std::vector<double>& x) { return x; }), "no: delay=-1 is no number of samples");

    // The tolerance, and the figures.
    const auto off = ran({.values = noise(90, 8, 20, 3), .late = 5});
    check("one value 3 off", against(*off, *kept, line + " tol=2"), "tb.y against the run kept: 95 samples, 5 samples behind it; largest error 3 at 255 ns, rms 0.3078, signal to error 42.2 dB; 1 beyond 2, the first at 255 ns");
    check("within it", against(*off, *kept, line + " tol=3").substr(99), "signal to error 42.2 dB; none beyond 3");
    check("in the last bit's worth", against(*off, *kept, "run kept out=tb.y clk=tb.clk format=Q1.7 tol=2").substr(60, 45), "largest error 0.02344 (3 LSB) at 255 ns, rms ");

    // A delay past the end, either way.
    check("past the end", against(*late, *kept, line + " delay=100"), "no: delay=100: there are only 100 samples of tb.y");
    check("past the kept one's", against(*late, *kept, line + " delay=-100"), "no: delay=-100: there are only 100 samples in the run kept");
    check("no number", against(*late, *kept, line + " delay=5ns"), "no: delay=5ns is no number of samples");

    // A signal that repeats: the shorter way round.
    std::vector<std::string> wave8;
    for (int i = 0; i < 100; ++i) wave8.push_back(bits(1 << i % 7, 8).substr(1));
    const auto round = ran({.values = wave8}), round_late = ran({.values = wave8, .late = 2});
    check("repeating, two later", against(*round_late, *round, line).substr(27, 32), "98 samples, 2 samples behind it,");
    check("repeating, two sooner", against(*round, *round_late, line).substr(27, 32), "98 samples, 2 samples ahead of i");

    // Runs of other lengths and other units of time.
    const auto shorter = ran({.values = noise(90, 8), .cycles = 40});
    check("the kept run ended sooner", against(*kept, *shorter, line), "tb.y against the run kept: 40 samples, 0 samples behind it, no difference; compared up to 395 ns, where the run kept ends");
    check("this one did", against(*shorter, *kept, line), "tb.y against the run kept: 40 samples, 0 samples behind it, no difference");
    const auto ps = ran({.values = noise(90, 8), .late = 5, .period = 4000, .unit = "1ps"});
    check("in picoseconds, at another clock", against(*ps, *kept, line), "tb.y against the run kept: 95 samples, 5 samples behind it, no difference");

    // Of other widths: the same numbers. A real too.
    const auto wide = ran({.values = noise(90, 12), .width = 12});
    check("12 bits against 8", against(*wide, *kept, line), "tb.y against the run kept: 100 samples, 0 samples behind it, no difference");
    check("8 against 12, in fixed point", against(*kept, *wide, "run kept out=tb.y clk=tb.clk format=Q1.7 tol=0"), "tb.y against the run kept: 100 samples, 0 samples behind it, no difference; none beyond 0 (0 LSB)");
    check("read with no sign, they are others", std::to_string(against(*wide, *kept, "run kept out=tb.y clk=tb.clk format=unsigned").find("largest error 3840") != std::string::npos), "1");
    std::vector<std::string> reals;
    for (const std::string& s : noise(90, 8)) reals.push_back(std::to_string((std::stoi(s, nullptr, 2) ^ 128) - 128 + 0.25));
    const auto real = ran({.values = reals, .width = 0});
    check("a real against bits", against(*real, *kept, line + " tol=0.25").substr(27, 70), "100 samples, 0 samples behind it; largest error 0.25 at 5 ns, rms 0.24");
    check("two reals", against(*real, *real, line), "tb.y against the run kept: 100 samples, 0 samples behind it, no difference");
    std::vector<std::string> big(90, "1" + std::string(63, '0'));
    const auto wide64 = ran({.values = big, .width = 64});
    check("64 bits: said that they are not all read", against(*wide64, *wide64, line), "tb.y against the run kept: 100 samples, 0 samples behind it, no difference; read to 53 bits of 64");

    // x and z: no number, so no error, and never taken for the same.
    std::vector<std::string> some = noise(90, 8);
    some[10] = "x", some[11] = "1z000000";
    const auto unknown = ran({.values = some});
    check("unknown in this run", against(*unknown, *kept, line), "tb.y against the run kept: 98 samples, 0 samples behind it, no difference; 2 known in one of the two only, the first at 105 ns");
    check("in the kept one", against(*kept, *unknown, line), "tb.y against the run kept: 98 samples, 0 samples behind it, no difference; 2 known in one of the two only, the first at 105 ns");
    check("in both: as it was", against(*unknown, *unknown, line), "tb.y against the run kept: 98 samples, 0 samples behind it, no difference");
    const auto never = ran({.values = std::vector<std::string>(100, "x")});
    check("never known but at reset", against(*never, *kept, line + " delay=0").substr(27, 9), "1 sample,");

    // Where only some samples count.
    check("valid ones", against(*late, *late, line + " out_valid=tb.valid").substr(27, 46), "45 samples, 0 samples behind it, no difference");

    // In one dump only, and what has no numbers.
    const auto other = ran({.values = noise(90, 8), .name = "why"});
    check("not in the kept run", against(*kept, *other, line), "no: tb.y is not in the run kept");
    check("not in this one", against(*other, *kept, line), "no: tb.y is not in this run");
    check("one bit", against(*kept, *kept, "run kept out=tb.valid clk=tb.clk"), "no: tb.valid has no numbers (a real or a bus is wanted)");
    check("no clock", against(*kept, *kept, "run kept out=tb.y"), "no: clk= is missing: the clock the samples are taken at");
    other->absent = {0, 1, 0};
    check("not read yet", against(*other, *kept, "run kept out=tb.why clk=tb.clk"), "no: tb.why has not been read in this run: show its row there first");

    // Stopped part way; and a first line.
    WaveLine l;
    std::string why;
    wave_line_parse(line, &l, &why);
    std::stop_source stop;
    stop.request_stop();
    WaveRunCompared c;
    check("stopped", (wave_run_compare(*late, *kept, "the run kept", l, &c, &why, stop.get_token()) ? "done " : "") + why, "stopped");
    check("a first line", wave_line_text(wave_run_guess(*kept, 1, sgn)), "run kept out=tb.y clk=tb.clk format=signed");
    check("of no row", wave_line_text(wave_run_guess(*kept, -1, sgn)), "run kept out=\"\" clk=\"\"");
}

// Vivado's own _TRIGGER, _WINDOW and _GAP of an ILA's capture are drawn as
// marks: not rows, neither at first nor of a scope added.
static void scope_rows() {
    const auto made = dump("$scope module t $end\n$var wire 1 a a $end\n$var wire 1 b _TRIGGER $end\n$var wire 1 c _WINDOW $end\n$upscope $end\n$enddefinitions $end\n#0\n0a\n1b\n0c\n");
    const auto rows = [&](const std::vector<WaveItem>& items) {
        std::string names;
        for (const WaveItem& it : items) {
            if (!it.group) names += made->vars[it.sig.var].name + " ";
            for (const WaveSignal& m : it.members) names += made->vars[m.var].name + " ";
        }
        return names;
    };
    const u32 scope = made->vars[0].scope;
    const auto all = [&] { return rows(wave_default_items(*made)) + "| " + rows(wave_scope_items(*made, scope, true, {})) + "| " + std::to_string(wave_scope_count(*made, scope, true)); };
    check("a simulation's: signals like any", all(), "a _TRIGGER _WINDOW | a _TRIGGER _WINDOW | 3");
    made->samples = true;
    check("a capture's: marks", all(), "a | a | 1");
}

int main() {
    lines();
    compared();
    within();
    scope_rows();
    values();
    python();
    models();
    std::printf(failed ? "%d failed\n" : "wave scripts: ok\n", failed);
    return failed != 0;
}

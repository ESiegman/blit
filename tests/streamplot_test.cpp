// The numbers in a device's lines (streamplot.hpp): which lines are
// numbers, their names, and the VCD and CSV they are written as.
#include <unistd.h>

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "scratch.hpp"
#include "streamplot.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string parsed(const char* line) {
    std::vector<std::pair<std::string, double>> out;
    if (!plot_parse(line, &out)) return "no";
    std::string s;
    char buf[128];
    for (const auto& [n, v] : out) {
        std::snprintf(buf, sizeof buf, "%s%s=%g", s.empty() ? "" : " ", n.c_str(), v);
        s += buf;
    }
    return s;
}

static std::string slurp(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

int main() {
    check("numbers apart by spaces", parsed("1 2.5 -3"), "value1=1 value2=2.5 value3=-3");
    check("by commas and tabs", parsed("1,2\t3"), "value1=1 value2=2 value3=3");
    check("labels, ':' or '=', a space after", parsed("temp:21.5, hum= 40 x=+1e3"), "temp=21.5 hum=40 x=1000");
    check("a line end and a colour left out", parsed("\x1b[0;32m7 8\x1b[0m\r"), "value1=7 value2=8");
    check("Teleplot's", parsed(">volts:1.25"), "volts=1.25");
    check("Teleplot's with a time", parsed(">rpm:1234:3000"), "rpm=3000");
    check("Teleplot's with a unit and flags", parsed(">i:0.5\xC2\xA7mA|g"), "i=0.5");
    check("words: not numbers", parsed("boot ok"), "no");
    check("a log line with a number in it", parsed("Temp: 23.5 C"), "no");
    check("a time of day", parsed("12:30:05"), "no");
    check("nothing", parsed("   "), "no");
    check("not a number", parsed("nan"), "no");
    check("Teleplot's text", parsed(">state:idle|t"), "no");

    const std::string longest(70, 'n');
    check("long names alike at their start: each its own", parsed((longest + "_a=1 " + longest + "_b=2").c_str()), longest + "_a=1 " + longest + "_b=2");

    std::string dir_name = scratch_name("blit-streamplot-XXXXXX");
    char* const dir = dir_name.data();
    if (!mkdtemp(dir)) return 1;
    const std::string path = std::string(dir) + "/p.vcd";
    {
        StreamPlot p(path, "ttyACM0");
        check("made empty at once", slurp(path), "");
        p.line("boot", 1'000'000'000);
        check("words: nothing written", slurp(path), "");
        p.line("1 10", 1'000'000'000);
        p.line("2 20", 1'000'500'000);
        const std::string head = "$version blit plot $end\n$timescale 1us $end\n$var real 64 a value1 $end\n$var real 64 b value2 $end\n";
        check("the header, then each line's numbers at its time", slurp(path), head + "$enddefinitions $end\n#0\nr1 a\nr10 b\n#500\nr2 a\nr20 b\n");
        p.line("t:7", 1'002'000'000);
        check("a name new since: written again whole, with it", slurp(path),
              head + "$var real 64 c t $end\n$enddefinitions $end\n#0\nr1 a\nr10 b\n#500\nr2 a\nr20 b\n#2000\nr7 c\n");
        check("the CSV", p.csv(), "seconds,value1,value2,t\n0.000000,1,10,\n0.000500,2,20,\n0.002000,,,7\n");
        check("lines taken", std::to_string(p.lines()), "3");
        const bool first = p.take_written(), second = p.take_written();
        check("written, said once", std::string(first ? "yes" : "no") + (second ? " yes" : " no"), "yes no");
    }
    std::remove(path.c_str());
    rmdir(dir);
    if (!failed) std::printf("streamplot: all passed\n");
    return failed ? 1 : 0;
}

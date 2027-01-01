// Where a build's output puts a problem (src/core/buildscan.cpp): a Python
// traceback at the program's own innermost frame, not a library's; a
// sanitizer's report in a project that is in a folder of the system's.
#include <cstdio>
#include <string>
#include <vector>

#include "buildscan.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string found(const std::string& dir, const std::string& text) {
    BuildScan s(dir);
    s.feed(text);
    s.finish();
    std::string out;
    for (const BuildProblem& p : s.found()) out += (out.empty() ? "" : " | ") + p.path + ":" + std::to_string(p.line) + " " + p.message;
    return out;
}

// Fed a piece at a time, what is found taken after each, as a run's output comes.
static std::string found_in_pieces(const std::string& text, size_t piece, bool ended = true) {
    BuildScan s("/w");
    std::string out;
    const auto take = [&] {
        for (const BuildProblem& p : s.found()) out += (out.empty() ? "" : " | ") + p.path + ":" + std::to_string(p.line) + " " + p.message;
        s.found().clear();
    };
    for (size_t at = 0; at < text.size(); at += piece) s.feed(std::string_view(text).substr(at, piece)), take();
    s.finish(ended);
    take();
    return out;
}

static std::string place(const std::string& text, size_t at) {
    TextPlace p;
    if (!place_in_text(text, at, &p, true)) return "none";
    return p.time ? std::to_string(p.digits) + "/" + std::to_string(p.frac) + (p.unit ? " " + std::to_string(p.mult) + "e" + std::to_string(p.exp) : "") : p.path + ":" + std::to_string(p.line);
}

static std::string traceback(std::initializer_list<const char*> frames) {
    std::string out = "Traceback (most recent call last):\n";
    int line = 0;
    for (const char* f : frames) out += "  File \"" + std::string(f) + "\", line " + std::to_string(++line) + ", in f\n    call()\n    ^^^^\n";
    return out + "ValueError: bad\n";
}

int main() {
    const char *json = "/usr/lib/python3.12/json/__init__.py", *decoder = "/usr/lib/python3.12/json/decoder.py";
    check("raised in Python's own library: where it was called", found("/w", traceback({"/w/main.py", "/w/load.py", json, decoder})), "/w/load.py:2 ValueError: bad");
    check("in a package, of the project's own environment too", found("/w", traceback({"/w/main.py", "/w/.venv/lib/python3.12/site-packages/pkg/a.py"})), "/w/main.py:1 ValueError: bad");
    check("a library that calls the program back", found("/w", traceback({"/w/main.py", json, "/w/hook.py"})), "/w/hook.py:3 ValueError: bad");
    check("called by a library first", found("/w", traceback({json, "/w/hook.py", decoder})), "/w/hook.py:2 ValueError: bad");
    check("nothing but libraries: the innermost", found("/w", traceback({json, decoder})), "/usr/lib/python3.12/json/decoder.py:2 ValueError: bad");
    check("a Mac's framework", found("/w", traceback({"/w/main.py", "/Library/Frameworks/Python.framework/Versions/3.12/lib/python3.12/json/decoder.py"})), "/w/main.py:1 ValueError: bad");
    check("a project inside such a folder is still the program's own", found("/opt/lib/python3/w", traceback({"/opt/lib/python3/w/main.py", decoder})), "/opt/lib/python3/w/main.py:1 ValueError: bad");
    check("one after another: each its own", found("/w", traceback({"/w/a.py", decoder}) + traceback({decoder})), "/w/a.py:1 ValueError: bad | /usr/lib/python3.12/json/decoder.py:1 ValueError: bad");

    const auto report = [](const std::string& first, const std::string& second) {
        return "==7==ERROR: AddressSanitizer: heap-buffer-overflow on address 0x6 at pc 0x1 bp 0x2 sp 0x3\nREAD of size 4 at 0x6 thread T0\n    #0 0x1 in copy " + first + ":9:1\n    #1 0x2 in main " + second +
               ":5:12\nSUMMARY: AddressSanitizer: heap-buffer-overflow\n";
    };
    const std::string what = " AddressSanitizer: heap-buffer-overflow: READ of size 4";
    check("a container's /usr/src/app", found("/usr/src/app", report("/usr/include/c++/16/bits/copy.h", "/usr/src/app/a.c")), "/usr/src/app/a.c:5" + what);
    check("a project in /opt", found("/opt/thing", report("/opt/other/lib.c", "/opt/thing/a.c")), "/opt/thing/a.c:5" + what);
    check("a project elsewhere: the system's frames passed over", found("/w", report("/usr/src/app/a.c", "/w/a.c")), "/w/a.c:5" + what);

    // CTest's lines: its tests are those of the folder it says it tests.
    BuildScan tests("/w");
    tests.feed("Test project /w/build-asan\n    Start 1: math\n1/1 Test #1: math ...   Passed    0.01 sec\n\nTotal Test time (real) =   0.02 sec\n");
    tests.feed("[ RUN      ] Add.Small\n[       OK ] Add.Small (0 ms)\n");
    tests.finish();
    std::string went;
    for (const BuildScan::TestResult& r : tests.test_results()) went += r.name + " in " + (r.dir.empty() ? "?" : r.dir) + "; ";
    check("CTest's folder, and none once it has ended", went, "math in /w/build-asan; Add.Small in ?; ");

    // Words any script may say are no board being flashed; after the tool's own, they are its.
    const auto flashed = [](const std::string& text) {
        BuildScan s("/w");
        s.feed(text);
        return s.progress().engine;
    };
    check("a script that wrote a file", flashed("Wrote 4096 bytes to a.bin\nverified 12 bytes in 1s\n"), "");

    // HWAddressSanitizer's by its whole name.
    check("HWAddressSanitizer", found("/w", "==7==ERROR: HWAddressSanitizer: tag-mismatch on address 0x6 at pc 0x1\nREAD of size 4 at 0x6 tags: 01/02 (ptr/mem) in thread T0\n    #0 0x1 in main /w/a.c:5:12\n").substr(0, 29),
          "/w/a.c:5 HWAddressSanitizer: ");

    // Catch2's times: a line whose number has no room for three decimals is not one.
    BuildScan times("/w");
    times.feed("1.5 s: loaded\n12 s: x\n1 s: y\n");
    times.finish();
    check("a short time is no Catch2 test", std::to_string(times.test_results().size()), "0");

    // A time that ends a sentence, and one in it.
    check("a time, its unit", place("at 93 ns now", 4), "93/0 1e-9");
    check("a time that ends a sentence", place("It took 93 ns.", 9), "93/0 1e-9");
    check("not a name's start", place("at 93 ns.x", 4), "none");

    // nextpnr-xilinx's words about the constraints (openXC7's, of a Basys 3's .xdc), each at its line of the file -o xdc= names.
    const std::string xilinx = "nextpnr-xilinx --device xc7a35tcpg236-1 -o xdc=basys3.xdc -o fasm=build/top.fasm --json build/top.json --log build/nextpnr.log\n"
                               "Info: Using uarch 'xilinx' for device 'xc7a35tcpg236-1'\n\nInfo: Parsing XDC file...\n";
    check("an option of an XDC line it does not take", found("/w", xilinx + "Warning: ignoring unsupported XDC option '-add' (on line 3)\n"), "/w/basys3.xdc:3 ignoring unsupported XDC option '-add'");
    check("one that starts with a bracket", found("/w", xilinx + "Warning: [current_design] isn't supported, ignoring (on line 50)\n"), "/w/basys3.xdc:50 [current_design] isn't supported, ignoring");
    check("an error in it", found("/w", xilinx + "ERROR: unbalanced brace in 'get_ports {cl' (on line 52)\n"), "/w/basys3.xdc:52 unbalanced brace in 'get_ports {cl'");
    check("a pin the chip has not got", found("/w", xilinx + "ERROR: Unable to constrain IO 'clk', device does not have a pin named 'ZZ9'\n"),
          "/w/basys3.xdc:1 Unable to constrain IO 'clk', device does not have a pin named 'ZZ9'");
    check("a port with none", found("/w", xilinx + "ERROR: FIXME: unconstrained IO not supported (pad clk)\n"), "/w/basys3.xdc:1 FIXME: unconstrained IO not supported (pad clk)");
    check("a clock too slow, in it too, on a net yosys named", found("/w", xilinx + "Warning: Max frequency for clock '$abc$125147$aiger$o100': 199.60 MHz (FAIL at 500.00 MHz)\n"),
          "/w/basys3.xdc:1 Timing not met: clock '$abc$125147$aiger$o100' at 199.60 MHz, 500.00 MHz asked for (slack -3.01 ns)");
    check("the file of pins a command names", std::string(nextpnr_pins("nextpnr-himbaechel --device GW1NR-9C --vopt family=GW1N-9C --vopt cst=tang.cst")) + " " + std::string(nextpnr_pins("nextpnr-ecp5 --lpf=ulx3s.lpf --json a.json")) + " " +
              std::string(nextpnr_pins("nextpnr-ice40 --pcf icestick.pcf --json a.json")) + " " + std::string(nextpnr_pins("nextpnr-ice40 --hx1k --json my.pcf")), "tang.cst ulx3s.lpf icestick.pcf ");

    // GHDL's (7.0's own lines): as it analyses, each with the line and a mark under it; and as it simulates, an assertion's at its time.
    check("GHDL's error", found("/w", "ghdl -a --std=08 blink.vhd\nblink.vhd:17:16:error: no declaration for \"cuont\"\n      count <= cuont + 1;\n               ^\nghdl:error: compilation error\n"),
          "/w/blink.vhd:17 no declaration for \"cuont\"");
    check("its warning", found("/w", "tb.vhd:13:3:warning: declaration of \"a\" hides signal \"a\" [-Whide]\n"), "/w/tb.vhd:13 declaration of \"a\" hides signal \"a\"");
    check("an assertion's, as it runs", found("/w", "tb_blink.vhd:17:5:@800ns:(assertion error): led wrapped wrongly\nsimulation finished @800ns\n"), "/w/tb_blink.vhd:17 led wrapped wrongly (at 800ns)");
    check("a report's of severity warning, and a note", found("/w", "tb.vhd:9:5:@0ms:(report note): started\ntb.vhd:10:5:@1us:(report warning): slow\n"), "/w/tb.vhd:10 slow (at 1us)");

    // A location whose folder has spaces: each path it may be.
    std::string all;
    for (const TextPlace& p : places_with_spaces("in My Big Project/src/a.c:3: error", 12)) all += p.path + ":" + std::to_string(p.line) + "; ";
    check("a path's words, one more each", all, "Big Project/src/a.c:3; My Big Project/src/a.c:3; in My Big Project/src/a.c:3; ");
    check("a click before the last space", std::to_string(places_with_spaces("My Project/a.c:3", 1).size()), "1");
    check("nothing past a quote", std::to_string(places_with_spaces("say \"Project/a.c:3\"", 8).size()), "0");

    // Whether an output names a file.
    check("a file named", std::string(output_names_file("cc -c src/main.c", "main.c") ? "y" : "n") + (output_names_file("[1/2] CC main.c.o", "main.c") ? "y" : "n") + (output_names_file("cc -c domain.c", "main.c") ? "y" : "n") +
              (output_names_file("cc main.cpp", "main.c") ? "y" : "n") + (output_names_file("domain.c main.c", "main.c") ? "y" : "n"), "yynny");

    // Icarus's cascade: one problem, however it comes in.
    const std::string cascade = "cov.sv:3: syntax error\ncov.sv:3: error: Invalid module item.\ncov.sv:4: syntax error\ncov.sv:6: syntax error\ncov.sv:20: syntax error\nother.sv:21: syntax error\n";
    const std::string folded = "/w/cov.sv:3 syntax error (and 2 more, to line 6) | /w/cov.sv:20 syntax error | /w/other.sv:21 syntax error";
    check("Icarus's cascade, all at once", found_in_pieces(cascade, 4096), folded);
    check("a line at a time", found_in_pieces(cascade, 23), folded);
    check("a few bytes at a time", found_in_pieces(cascade, 5), folded);

    // A failed pre-commit hook's lines are errors; what the build prints after it is not that hook's.
    const std::string hook = "lint.....................Failed\n- hook id: lint\n- exit code: 1\n\na.py:3:1: too long\n", after = "a.py:9:1: just saying\n";
    check("a hook's own lines", found("/w", hook + after), "/w/a.py:3 too long | /w/a.py:9 just saying");
    for (const char* cmd : {"gcc -c a.c", "cd /w/build && /usr/bin/g++-16 -c a.cpp", "make: *** [lint] Error 1", "[2/9] Building a.o", "[ 50%] Built target x"})
        check(std::string("after ") + cmd, found("/w", hook + cmd + "\n" + after), "/w/a.py:3 too long");
    check("words are no command", found("/w", hook + "make sure to run it again\n" + after), "/w/a.py:3 too long | /w/a.py:9 just saying");

    // nextpnr's timing, followed: the estimate after placement is no miss until the run is over.
    const std::string placed = "Info: Max frequency for clock 'clk': 90.00 MHz (FAIL at 100.00 MHz)\n", passed = "Info: Max frequency for clock 'clk': 120.00 MHz (PASS at 100.00 MHz)\n",
                      missed = "Warning: Max frequency for clock 'clk': 80.00 MHz (FAIL at 100.00 MHz)\n", said = "/w/nextpnr:1 Timing not met: clock 'clk' at ";
    const auto quiet = [&](const std::string& text) { return found_in_pieces(text, 4096, false).substr(0, said.size() + 5); };
    check("quiet after placement: nothing yet", quiet(placed), "");
    check("quiet after a routed miss: said", quiet(placed + missed), said + "80.00");
    check("the run over: the last figure", found_in_pieces(placed, 4096).substr(0, said.size() + 5), said + "90.00");
    BuildScan follow("/w");
    follow.feed(placed), follow.finish(false), follow.feed(passed), follow.finish(false), follow.finish();
    check("a pass after it: no problem left", std::to_string(follow.found().size()), "0");
    const std::string wns = "    WNS(ns)      TNS(ns)  TNS Failing Endpoints  TNS Total Endpoints      WHS(ns)\n    -------      -------  ---------------------  -------------------      -------\n     -1.000       -4.000                      5                  100        0.100\n";
    check("Vivado's summary, quiet while it goes on", found_in_pieces(wns, 4096, false), "");
    check("and once it has exited", found_in_pieces(wns + "INFO: [Common 17-206] Exiting Vivado at Mon Nov 23 18:01:03 2026...\n", 4096, false).empty() ? "nothing" : "said", "said");
    // The router's own estimate (Vivado 2026.2's words), all a script says
    // that writes its reports to files: what the run came to, and no problem.
    BuildScan routed("/w");
    routed.feed("INFO: [Route 35-416] Intermediate Timing Summary | WNS=-0.087 | TNS=-0.087 | WHS=N/A    | THS=N/A    |\n"
                "INFO: [Route 35-57] Estimated Timing Summary | WNS=-0.087 | TNS=-0.087 | WHS=0.005  | THS=0.000  |\n");
    check("the router's estimate", BuildScan::summary_of(routed.outcome()), "WNS -0.087 ns, TNS -0.087 ns, WHS +0.005 ns (estimated)");
    routed.feed(wns + "INFO: [Route 35-57] Estimated Timing Summary | WNS=5.480  | TNS=0.000  | WHS=0.239  | THS=0.000  |\n");
    check("a summary read: the estimate no longer", BuildScan::summary_of(routed.outcome()), "WNS -1.000 ns, TNS -4.000 ns, WHS +0.100 ns");

    BuildScan no_hold("/w");
    no_hold.feed("INFO: [Route 35-57] Estimated Timing Summary | WNS=0.000  | TNS=0.000  | WHS=N/A    | THS=N/A    |\n");
    check("a known 0, and a hold slack that is not known", BuildScan::summary_of(no_hold.outcome()), "WNS +0.000 ns, TNS +0.000 ns (estimated)");
    // nextpnr's slack: none for a clock whose worst path is between opposite edges, or with no frequency asked for.
    const auto clock = [](const std::string& edges, const std::string& rest) {
        BuildScan s("/w");
        s.feed((edges.empty() ? "" : "Info: Critical path report for clock 'clk$g' (" + edges + "):\n") + "Info: Max frequency for clock 'clk$g': " + rest + "\n");
        s.finish();
        return BuildScan::summary_of(s.outcome()) + (s.found().empty() ? "" : " | " + s.found()[0].message);
    };
    check("the same edges", clock("posedge -> posedge", "250.00 MHz (PASS at 200.00 MHz)"), "clk 250.0 MHz, slack +1.00 ns");
    check("a known 0", clock("negedge -> negedge", "200.00 MHz (PASS at 200.00 MHz)"), "clk 200.0 MHz, slack +0.00 ns");
    check("opposite edges", clock("negedge -> posedge", "250.00 MHz (PASS at 200.00 MHz)"), "clk 250.0 MHz, 200.0 asked, slack unknown");
    check("and too slow", clock("posedge -> negedge", "150.00 MHz (FAIL at 200.00 MHz)"), "clk 150.0 MHz, 200.0 asked, slack unknown | Timing not met: clock 'clk' at 150.00 MHz, 200.00 MHz asked for");
    BuildScan several("/w");  // (the shorter names set to the right, as nextpnr prints several clocks)
    several.feed("Info: Max frequency for clock       'clk': 250.00 MHz (PASS at 200.00 MHz)\nWarning: Max frequency for clock 'pixel_clk': 80.00 MHz (FAIL at 100.00 MHz)\n"
                 "Warning: Max frequency for clock       'spi': 40.00 MHz (FAIL at 50.00 MHz)\n");
    several.finish();
    std::string slow;
    for (const auto& p : several.found()) slow += p.message + " | ";
    check("several clocks: each of them", slow, "Timing not met: clock 'pixel_clk' at 80.00 MHz, 100.00 MHz asked for (slack -2.50 ns) | Timing not met: clock 'spi' at 40.00 MHz, 50.00 MHz asked for (slack -5.00 ns) | ");
    check("no frequency asked for", clock("", "250.00 MHz"), "clk 250.0 MHz");

    if (!failed) std::puts("buildscan_test: ok");
    return failed ? 1 : 0;
}

// yosys run for the design's views (src/editor/hdlyosys.hpp) with a yosys
// that is played: what it is asked, once on each machine, how it is given a
// design's VHDL, and what is said where it cannot be run or read.
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "hdlyosys.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// A yosys on each machine: what it was asked, a line each, and what it has.
struct Played {
    std::string asked;
    bool slang = true, plugin = false, built_in = false, connected = true, there = true, cut = false;
    std::string error, slang_crash;
    EngineSaid run(const std::string& host, const std::string& root, const std::vector<std::string>& argv) {
        asked += host + root + ":";
        for (size_t i = 1; i < argv.size(); ++i) asked += " " + argv[i];
        asked += "\n";
        EngineSaid said;
        if (!connected) return said.exit.error = "cannot connect to " + host, said;
        if (!there) return said.exit.error = "yosys: No such file or directory", said;
        said.exit.started = true;
        if (cut) return said.exit.cancelled = true, said.exit.code = 143, said;
        said.exit.code = 0;
        const bool loads = argv[1] == "-m" || (argv.size() > 3 && argv[2] == "-m");
        if (loads && !plugin) return said.exit.code = 1, said.err = "ERROR: Can't load module", said;
        if (argv.back() == "help read_slang") return said.out = slang ? "read_slang [options]" : "No such command or cell type: read_slang", said;
        if (argv.back() == "help ghdl") return said.out = loads || built_in ? "ghdl [options] unit" : "No such command or cell type: ghdl", said;
        if (!slang_crash.empty() && argv.back().starts_with("read_slang")) return said.exit.code = 1, said.err = slang_crash + "\n", said;
        if (!error.empty()) return said.exit.code = 1, said.err = "Warning: x\n" + error + "\nmore", said;
        return said.out = R"({ "modules": { "top": { "attributes": { "top": 1 }, "ports": {}, "cells": {}, "netnames": {} } } })", said;
    }
    std::string take() { return std::exchange(asked, {}); }
};

int main() {
    Played there;
    Yosys yosys([&](const std::string& host, const std::string& root, const std::vector<std::string>& argv, const std::stop_token&) { return there.run(host, root, argv); });
    auto ask = [&](const YosysDesign& d) {
        Netlist nl;
        std::string own, why;
        const bool ok = yosys.netlist(d, "proc", {}, &nl, &own, &why);
        return ok ? std::to_string(nl.modules.size()) + (own.empty() ? "" : " own: " + own) : "no: " + why;
    };
    const YosysDesign v = yosys_design("/p", {"/p/a.v"}, {}, {}, "Top");
    there.cut = true;
    check("stopped as it was asked what it reads", ask(v), "no: stopped");
    there.cut = false, there.take();
    check("then asked again; a design read", ask(v), "1");
    check("what was run", there.take(), "/p: -p help read_slang\n/p: -q -p read_slang --keep-hierarchy --top Top /p/a.v; hierarchy -check -top Top; proc; write_json -compat-int\n");
    there.slang = false;
    check("the next asks only for the design", ask(v), "1");
    check("what was run", there.take(), "/p: -q -p read_slang --keep-hierarchy --top Top /p/a.v; hierarchy -check -top Top; proc; write_json -compat-int\n");

    const YosysDesign far = yosys_design("ssh://lab/q", {"ssh://lab/q/a.v"}, {"ssh://lab/inc"}, {"N=4"}, "");
    check("another machine's yosys, with no read_slang", ask(far), "1 own: read_slang is not in the yosys on lab");
    check("asked in its turn, of its own files", there.take(), "lab/q: -p help read_slang\nlab/q: -q -p read_verilog -sv -I/inc -DN=4 /q/a.v; hierarchy -check -auto-top; proc; write_json -compat-int\n");
    there.connected = false;
    check("no connection is not a yosys that is missing", ask(far), "no: cannot connect to lab");
    there.connected = true;

    const YosysDesign vhdl = yosys_design("/p", {"/p/a.vhd", "/p/b.vhdl"}, {}, {}, "Top");
    check("VHDL, and no GHDL", ask(vhdl).substr(0, 68), "no: The design has VHDL sources, and the yosys here cannot read VHDL");
    there.take();
    there.plugin = true;
    check("its plugin there by the next time", ask(vhdl), "1");
    check("loaded, the top in lower case", there.take(), "/p: -m ghdl -p help ghdl\n/p: -q -m ghdl -p ghdl --std=08 /p/a.vhd /p/b.vhdl -e top; hierarchy -check -top top; proc; write_json -compat-int\n");
    check("asked once", (ask(vhdl), there.take().starts_with("/p: -q")) ? "yes" : "no", "yes");

    there.error = "ERROR: Module `\\u' is not part of the design.";
    check("why it could not", ask(v), "no: yosys could not make the netlist: Module `\\u' is not part of the design.");
    there.error = "a.v:3: ERROR: syntax error, unexpected ';'";
    check("and where", ask(v), "no: yosys could not make the netlist: a.v:3: syntax error, unexpected ';'");
    // (what yosys 0.72 with GHDL 7.0's plugin said of each: the reader's own error first, yosys's after it)
    there.error = "note: top entity is \"bad\"\nbad.vhd:4:8:error: no declaration for \"nosuch\"\n  q <= nosuch and a;\n       ^\nERROR: vhdl import failed.";
    check("GHDL's own error", ask(vhdl), "no: yosys could not make the netlist: bad.vhd:4:8: no declaration for \"nosuch\"");
    there.error = "a.sv:2:20: error: expected ';'\nERROR: Compilation failed";
    check("slang's", ask(v), "no: yosys could not make the netlist: a.sv:2:20: expected ';'");
    // (yosys 0.71 nightly's read_slang, of a net named \$1 : Amaranth's Verilog)
    there.error.clear(), there.take();
    there.slang_crash = "ERROR: Assert `count_id(id) == 0' failed in kernel/rtlil.cc:2777.";
    check("read_slang crashes: its own reader, said", ask(v), "1 own: read_slang crashes on it in the yosys here");
    check("each asked once", there.take(),
          "/p: -q -p read_slang --keep-hierarchy --top Top /p/a.v; hierarchy -check -top Top; proc; write_json -compat-int\n"
          "/p: -q -p read_verilog -sv /p/a.v; hierarchy -check -top Top; proc; write_json -compat-int\n");
    there.error = "a.v:3: ERROR: syntax error, unexpected ';'";
    check("nor that one", ask(v),
          "no: yosys could not make the netlist: its read_slang crashed (Assert `count_id(id) == 0' failed in kernel/rtlil.cc:2777.), and its own reader said: a.v:3: syntax error, unexpected ';'");
    there.slang_crash = "a.sv:2:20: error: expected ';'\nERROR: Compilation failed", there.error.clear(), there.take();
    check("an error in the design is not a crash", ask(v), "no: yosys could not make the netlist: a.sv:2:20: expected ';'");
    there.slang_crash.clear();
    there.error = "note: top entity is \"blink\"\n\nraised STORAGE_ERROR : stack overflow or erroneous memory access";
    check("a plugin that crashed", ask(vhdl), "no: yosys could not make the netlist: GHDL's plugin crashed in it (STORAGE_ERROR : stack overflow or erroneous memory access)");
    there.error.clear();
    there.there = false;
    check("no yosys", ask(v).find("yosys is not installed on ") == 4 ? "said" : ask(v), "said");

    Played has;
    has.built_in = true, has.slang = false;
    Yosys other([&](const std::string& host, const std::string& root, const std::vector<std::string>& argv, const std::stop_token&) { return has.run(host, root, argv); });
    Netlist nl;
    std::string own = "x", why;
    check("GHDL built in", other.netlist(vhdl, "proc", {}, &nl, &own, &why) ? own.empty() ? "read" : own : why, "read");
    check("not loaded", has.take(), "/p: -p help read_slang\n/p: -m ghdl -p help ghdl\n/p: -p help ghdl\n/p: -q -p ghdl --std=08 /p/a.vhd /p/b.vhdl -e top; hierarchy -check -top top; proc; write_json -compat-int\n");
    if (!failed) std::printf("yosys for the design's views: ok\n");
    return failed ? 1 : 0;
}

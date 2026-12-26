// What an HDL build reads (srcgraph.hpp): file lists and build scripts in
// order, includes and macros as one compilation has them, what is missing,
// read twice or used too soon; and the Tcl the scripts are in (tclread.hpp).
#include <cstdio>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "filelist.hpp"
#include "srcgraph.hpp"
#include "tclread.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void has(const std::string& what, const std::string& all, const std::string& part) {
    if (all.find(part) != std::string::npos) return;
    std::printf("FAIL: %s\n    wanted %s\n    in     %s\n", what.c_str(), part.c_str(), all.c_str());
    ++failed;
}

using Files = std::map<std::string, std::string>;

static SrcIo io_of(const Files& files) {
    SrcIo io;
    io.read = [&files](const std::string& p, std::string* t) {
        const auto it = files.find(p);
        return it != files.end() && (*t = it->second, true);
    };
    io.kind = [&files](const std::string& p) {
        if (files.contains(p)) return 1;
        for (const auto& [f, t] : files)
            if (f.starts_with(p + "/")) return 2;
        return 0;
    };
    io.names = [&files](const std::string& dir) {
        std::vector<std::string> out;
        for (const auto& [f, t] : files)
            if (f.starts_with(dir + "/") && f.find('/', dir.size() + 1) == std::string::npos) out.push_back(f.substr(dir.size() + 1));
        return out;
    };
    io.env = [](const std::string& n) { return std::string(n == "CORE" ? "/p/core" : ""); };
    return io;
}

static std::string leaf(const std::string& p) { return p.substr(p.rfind('/') + 1); }

static std::string reads(const SrcPlan& p) {
    std::string s;
    for (const SrcRead& r : p.reads)
        s += (s.empty() ? "" : " ") + std::string(r.kind == SrcRead::kList ? "@" : r.kind == SrcRead::kConstraint ? "#" : "") + leaf(r.path) + (r.there ? "" : "!") + (r.maybe ? "?" : "");
    return s;
}
static std::string problems(const SrcGraph& g) {
    std::string s;
    for (const SrcProblem& p : g.problems) s += (s.empty() ? "" : " | ") + std::string(p.warning ? "" : "!") + leaf(p.file) + ":" + std::to_string(p.line) + " " + p.message;
    return s;
}
static std::string edges(const SrcGraph& g, SrcEdge::Kind kind) {
    std::string s;
    for (const SrcEdge& e : g.edges) {
        if (e.kind != kind) continue;
        s += (s.empty() ? "" : " | ") + leaf(g.files[static_cast<size_t>(e.from)].path) + (e.wrong ? " ~> " : " > ") + leaf(g.files[static_cast<size_t>(e.to)].path);
        for (const std::string& n : e.names) s += " " + n;
    }
    return s;
}
static SrcPlan listed(const Files& files) {
    const SrcIo io = io_of(files);
    const FileListIo fio{io.read, [&](const std::string& p, bool dir) { return io.kind(p) == (dir ? 2 : 1); }, io.env};
    return src_plan_list(filelist_read("/p/files.f", fio), "/p/files.f", "/p");
}
static SrcGraph graph(const Files& files) { return src_graph(listed(files), io_of(files)); }

static void tcl() {
    std::string s;
    for (const TclCmd& c : tcl_commands("a b;# not one\nset x {a  b} ; puts \"$x [c d]\"\nlong \\\n  led[0] {*}$y\n")) {
        for (const std::string& w : c.words) s += w + ",";
        s += std::to_string(c.line) + " ";
    }
    check("commands", s, "a,b,1 set,x,a  b,2 puts,$x [c d],2 long,led[0],$y,3 ");
    // (A line that goes on counts wherever it does: in a word in quotes, in a braced one, after a bare word in a CRLF file.)
    s.clear();
    for (const TclCmd& c : tcl_commands("puts \"a \\\n b\"\nx {c \\\n d}\ny e\\\r\n f\r\nz\n")) s += c.words[0] + "," + std::to_string(c.words.size()) + "," + std::to_string(c.line) + " ";
    check("the lines after a continued one", s, "puts,2,1 x,2,3 y,3,5 z,1,7 ");
    auto run = [](const char* text) {
        std::string out;
        TclIo io;
        io.glob = [](const std::string& p) { return std::vector<std::string>{p + "1", p + "2"}; };
        io.script = "/p/tcl/b.tcl";
        for (const TclRan& r : tcl_run(text, io)) {
            if (r.words.empty() || r.words[0] != "do") continue;
            for (size_t i = 1; i < r.words.size(); ++i) out += (i > 1 ? "," : "") + r.words[i];
            out += r.known ? r.maybe ? "? " : " " : "~ ";
        }
        return out;
    };
    check("a variable", run("set a x\nset b ${a}y\ndo $b $a.v"), "xy,x.v ");
    check("a loop", run("foreach f {a b} { do $f.v }"), "a.v b.v ");
    check("a loop of two", run("foreach {n v} {a 1 b 2} { do $n $v }"), "a,1 b,2 ");
    check("a list", run("set l [list a b]\nlappend l c\ndo {*}$l"), "a,b,c ");
    check("a file's folder", run("set d [file dirname [info script]]\ndo [file join $d a.v] [file normalize $d/../r.v]"), "/p/tcl/a.v,/p/r.v ");
    check("glob", run("do {*}[glob /p/v]"), "/p/v1,/p/v2 ");
    check("an if that is known", run("set s 1\nif {$s == 1} { do a } else { do b }"), "a ");
    check("an if that is not", run("if {[version] > 3} { do a } else { do b }"), "a? b? ");
    check("an index is no command", run("do led[0] sw[3:0]"), "led[0],sw[3:0] ");
    check("an unknown variable", run("do $nope"), "$nope~ ");
    has("a while that never ends", run("set i 0\nwhile {1} { incr i }\ndo a"), "a");
}

static void lists() {
    const Files f = {{"/p/files.f", "// the design\n+incdir+inc\n+define+W=8\nrtl/pkg.sv\n-f core/core.f\nrtl/top.sv\nrtl/gone.sv\nrtl/pkg.sv\n"},
                     {"/p/core/core.f", "+incdir+/p/core/inc\n/p/core/core.sv\n"},
                     {"/p/core/core.sv", "`include \"defs.vh\"\nmodule core import pkg::*; (input clk);\n logic [`W-1:0] a = `RESET;\nendmodule\n"},
                     {"/p/core/inc/defs.vh", "`ifndef DEFS\n`define DEFS\n`define RESET 'h10\n`endif\n"},
                     {"/p/rtl/pkg.sv", "package pkg; typedef logic t; endpackage\n"},
                     {"/p/rtl/top.sv", "`include \"defs.vh\"\n`include \"nope.vh\"\nmodule top; logic x = `RESET; pkg::t y; core c(); endmodule\n"},
                     {"/p/inc/other.vh", ""}};
    const SrcPlan p = listed(f);
    check("a list's reads", reads(p), "@files.f pkg.sv @core.f core.sv top.sv gone.sv! pkg.sv");
    const SrcGraph g = src_graph(p, io_of(f));
    check("a list's problems", problems(g),
          "!top.sv:2 \"nope.vh\" is not there: not beside this file, nor in the 2 include folders | !files.f:7 gone.sv is not there: rtl/gone.sv | files.f:8 pkg.sv is read twice: first at files.f:4");
    check("includes", edges(g, SrcEdge::kIncludes), "core.sv > defs.vh RESET | top.sv > defs.vh RESET | top.sv > nope.vh");
    check("packages", edges(g, SrcEdge::kUnit), "pkg.sv > core.sv package pkg | pkg.sv > top.sv package pkg");
    const DiagramPage page = src_graph_page(p, g, "/p", "/p/rtl/top.sv");
    check("the page", page.title + ": " + page.heading, "Sources: What files.f reads");
    check("the file in front is chosen", page.chosen < 0 ? "none" : page.nodes[static_cast<size_t>(page.chosen)].file, "/p/rtl/top.sv");
    has("the page's order", page.details, "| 1 | [rtl/pkg.sv](/p/rtl/pkg.sv) |");
    has("the page says what is wrong", page.details, "nope.vh");
}

static void macros() {
    check("used before it is defined", problems(graph({{"/p/files.f", "a.sv\nb.sv\n"}, {"/p/a.sv", "module a; wire x = `EARLY; endmodule\n"}, {"/p/b.sv", "`define EARLY 1\nmodule b; endmodule\n"}})),
          "!a.sv:1 `EARLY is used here before b.sv:1 defines it");
    const SrcGraph kept = graph({{"/p/files.f", "a.sv\nb.sv\n"}, {"/p/a.sv", "`define FROM_A 1\nmodule a; endmodule\n"}, {"/p/b.sv", "module b; wire x = `FROM_A; endmodule\n"}});
    check("one source's macro in the next", edges(kept, SrcEdge::kMacro) + problems(kept), "a.sv > b.sv FROM_A");
    check("defined by nothing", problems(graph({{"/p/files.f", "a.sv\n"}, {"/p/a.sv", "module a; wire x = `NOPE; // `COMMENT\n initial $display(\"`STRING\");\nendmodule\n"}})), "!a.sv:1 `NOPE is not defined by anything the build reads");
    check("defined anew", problems(graph({{"/p/files.f", "a.sv\nb.sv\n"}, {"/p/a.sv", "`define W 8\nmodule a; endmodule\n"}, {"/p/b.sv", "`define W 16\nmodule b; endmodule\n"}})),
          "b.sv:1 `W is 16 from here on, and was 8 from a.sv:1: which one a file gets depends on the order");
    check("what is left out is not read", problems(graph({{"/p/files.f", "+define+SIM\na.sv\n"}, {"/p/a.sv", "`ifndef SIM\n`include \"gone.vh\"\nwire x = `NOPE;\n`elsif B\n`NOPE\n`else\nmodule a; endmodule\n`endif\n"}})), "");
    check("undef", problems(graph({{"/p/files.f", "a.sv\n"}, {"/p/a.sv", "`define X 1\n`undef X\nmodule a; wire x = `X; endmodule\n"}})), "!a.sv:3 `X is used here before a.sv:1 defines it");
    check("a macro in a macro", edges(graph({{"/p/files.f", "a.sv\nb.sv\nc.sv\n"}, {"/p/a.sv", "`define IN 1\nmodule a; endmodule\n"}, {"/p/b.sv", "`define OUT(x) \\\n  (x + `IN)\nmodule b; endmodule\n"}, {"/p/c.sv", "module c; wire x = `OUT(2); endmodule\n"}}), SrcEdge::kMacro),
          "b.sv > c.sv OUT | a.sv > c.sv IN");
}

static void twice() {
    const std::string bare = "module cell_a; endmodule\n";
    check("a header with no guard", problems(graph({{"/p/files.f", "a.sv\nb.sv\n"}, {"/p/a.sv", "`include \"c.v\"\nmodule a; endmodule\n"}, {"/p/b.sv", "`include \"c.v\"\nmodule b; endmodule\n"}, {"/p/c.v", bare}})),
          "b.sv:1 c.v is read twice, so module cell_a is declared twice: it wants an `ifndef around it");
    check("one with a guard", problems(graph({{"/p/files.f", "a.sv\nb.sv\n"}, {"/p/a.sv", "`include \"c.v\"\nmodule a; endmodule\n"}, {"/p/b.sv", "`include \"c.v\"\nmodule b; endmodule\n"}, {"/p/c.v", "`ifndef C\n`define C\n" + bare + "`endif\n"}})), "");
    check("included, and a source too", problems(graph({{"/p/files.f", "a.sv\nc.v\n"}, {"/p/a.sv", "`include \"c.v\"\nmodule a; endmodule\n"}, {"/p/c.v", bare}})), "files.f:2 c.v is read twice, so module cell_a is declared twice: the build reads it as a source too");
    has("one that includes itself", problems(graph({{"/p/files.f", "a.sv\n"}, {"/p/a.sv", "`include \"h.vh\"\nmodule a; endmodule\n"}, {"/p/h.vh", "wire x;\n`include \"h.vh\"\n"}})), "h.vh includes itself, and nothing stops it");
    check("a module of two files", problems(graph({{"/p/files.f", "a.sv\nb.sv\n"}, {"/p/a.sv", "module m; endmodule\n"}, {"/p/b.sv", "\nmodule m; endmodule\n"}})), "b.sv:2 module m is declared in a.sv:1 too");
    check("a package read too late", problems(graph({{"/p/files.f", "a.sv\np.sv\n"}, {"/p/a.sv", "module a; import q::*; endmodule\n"}, {"/p/p.sv", "package q; endpackage\n"}})),
          "a.sv:1 package q is used here, and p.sv that declares it is read later (number 2, this one number 1)");
    check("in VHDL", problems(graph({{"/p/files.f", "a.vhd\np.vhd\n"}, {"/p/a.vhd", "library ieee;\nuse ieee.std_logic_1164.all;\nuse work.Q.all;\nentity a is end entity;\narchitecture r of a is begin end;\n"}, {"/p/p.vhd", "package q is\nend package;\n"}})),
          "a.vhd:3 package q is used here, and p.vhd that declares it is read later (number 2, this one number 1)");
}

static std::string script(const std::string& name, const std::string& text, const Files& more = {}) {
    Files f = {{"/p/a.sv", "module a; endmodule\n"}, {"/p/rtl/b.v", ""}, {"/p/rtl/c.v", ""}, {"/p/d.vhd", ""}, {"/p/pins.xdc", ""}, {"/p/t.sdc", ""}, {"/p/b.lpf", ""}, {"/p/c.pdc", ""}};
    f.insert(more.begin(), more.end());
    const SrcPlan p = src_plan_script("/p/" + name, text, io_of(f));
    std::string s = reads(p);
    for (const std::string& d : p.incdirs) s += " +" + d;
    for (const SrcDefine& d : p.defines) s += " " + d.name + "=" + d.value;
    if (!p.top.empty()) s += " top " + p.top;
    for (const auto& [line, what] : p.not_told) s += " ?" + std::to_string(line);
    return s;
}

static void scripts() {
    check("Vivado, no project", script("build.tcl", "read_verilog -sv a.sv\nread_verilog [glob rtl/*.v]\nread_vhdl d.vhd\nread_xdc pins.xdc\nsynth_design -top a -part x -include_dirs {inc rtl} -verilog_define W=8\n"),
          "@build.tcl a.sv b.v c.v d.vhd #pins.xdc +/p/inc +/p/rtl W=8 top a");
    check("a Vivado project", script("proj.tcl", "set d [file dirname [info script]]\nadd_files -norecurse [list $d/a.sv $d/gone.sv]\nadd_files -fileset constrs_1 $d/pins.xdc\nset_property top a [current_fileset]\n"), "@proj.tcl a.sv gone.sv! #pins.xdc top a");
    check("Quartus", script("de10.qsf", "set_global_assignment -name TOP_LEVEL_ENTITY a\nset_global_assignment -name SYSTEMVERILOG_FILE a.sv\nset_global_assignment -name VERILOG_FILE rtl/b.v\nset_global_assignment -name SDC_FILE t.sdc\nset_location_assignment PIN_A1 -to clk\n"),
          "@de10.qsf a.sv b.v #t.sdc top a");
    check("Radiant", script("r.tcl", "prj_add_source a.sv\nprj_add_source c.pdc\nprj_set_impl_opt top a\n"), "@r.tcl a.sv #c.pdc top a");
    check("Diamond", script("d.tcl", "prj_src add a.sv rtl/b.v\nprj_src add b.lpf\n"), "@d.tcl a.sv b.v #b.lpf");
    check("yosys", script("s.ys", "read_verilog -sv -DW=4 -Iinc a.sv\nread_verilog rtl/b.v\nsynth_ice40 -top a\n"), "@s.ys a.sv b.v +/p/inc W=4 top a");
    check("one that reads nothing", script("flash.tcl", "open_hw_manager\nputs hello\n"), "");
    check("one it cannot follow", script("x.tcl", "read_verilog a.sv\nread_verilog $argv\n"), "@x.tcl a.sv ?2");
    check("one a Makefile runs in a folder of its own", script("syn/q.qsf", "set_global_assignment -name VERILOG_FILE ../../a.sv\nset_global_assignment -name VERILOG_FILE ../s.v\n", {{"/p/syn/s.v", ""}}), "@q.qsf a.sv s.v");
    const Files odd = {{"/p/a.sv", "module a; import q::*; wire x = `LATE; endmodule\n"}, {"/p/p.sv", "`define LATE 1\npackage q; endpackage\n"}};
    const SrcGraph found = src_graph(src_plan_files({"/p/a.sv", "/p/p.sv"}), io_of(odd));
    check("files in no known order: none is too late", edges(found, SrcEdge::kMacro) + " " + edges(found, SrcEdge::kUnit) + problems(found), "p.sv > a.sv LATE p.sv > a.sv package q");
    check("nor a package Vivado orders itself", problems(src_graph(src_plan_script("/p/b.tcl", "add_files a.sv\nadd_files p.sv\n", io_of(odd)), io_of(odd))), "!a.sv:1 `LATE is used here before p.sv:1 defines it");
    check("only perhaps", script("y.tcl", "if {[info exists env(X)] && [foo]} { read_verilog a.sv }\nread_verilog rtl/b.v\n"), "@y.tcl a.sv? b.v");
}

// A design of many files goes in diagrams by folder; none is lost.
static void many() {
    Files f;
    std::string list;
    for (int d = 0; d < 6; ++d)
        for (int i = 0; i < 12; ++i) {
            const std::string name = "m" + std::to_string(d) + "_" + std::to_string(i);
            const std::string path = "rtl/part" + std::to_string(d) + "/" + name + ".sv";
            list += path + "\n";
            f["/p/" + path] = "module " + name + "; endmodule\n";
        }
    f["/p/files.f"] = list;
    const SrcPlan p = listed(f);
    const DiagramPage page = src_graph_page(p, src_graph(p, io_of(f)), "/p", "");
    if (page.diagrams.size() < 6) check("a large design's diagrams", std::to_string(page.diagrams.size()), "6 or more");
    for (int d = 0; d < 6; ++d) {
        bool found = false;
        for (const DiagramNode& n : page.nodes) found |= n.file == "/p/rtl/part" + std::to_string(d) + "/m" + std::to_string(d) + "_11.sv";
        if (!found) check("a file of folder " + std::to_string(d), "gone", "there");
    }
}

// Cut off and scrambled text neither stops it nor makes it read past an end.
static void broken() {
    const std::string sv = "`ifndef A\n`define A(x) \\\n `B(x)\n`include \"a.sv\"\n`include `H\n`else\n`protected\n\"str\\\"\n`endif\nmodule m; import p::*; `A(1) \\esc[0] endmodule /* c */";
    const std::string tcl = "set a [list {b c} \"d$e\"]\nforeach {x y} $a { if {$x eq \"b\"} { read_verilog ${x}.v } elseif {1} {add_files [glob *.v]} }\nwhile {$i < [llength $a]} {incr i}\nread_xdc \\\n p.xdc";
    std::mt19937 rnd(7);
    for (size_t n = 0; n < sv.size() + tcl.size(); ++n) {
        std::string a = sv.substr(0, std::min(n, sv.size())), t = tcl.substr(0, std::min(n, tcl.size()));
        for (int round = 0; round < 2; ++round) {
            const Files f = {{"/p/files.f", "a.sv\n" + t}, {"/p/a.sv", a}, {"/p/v.v", a}};
            (void)graph(f);
            const SrcPlan p = src_plan_script("/p/b.tcl", t, io_of(f));
            (void)src_graph_page(p, src_graph(p, io_of(f)), "/p", "");
            for (std::string* s : {&a, &t})
                if (s->size() > 1) std::swap((*s)[rnd() % s->size()], (*s)[rnd() % s->size()]);
        }
    }
}

// Where a command ends, whatever it goes on over.
static void ends() {
    const auto cmd = [](std::string_view s, size_t at = 0) { return std::string(s.substr(at, tcl_command_end(s, at) - at)); };
    check("one line", cmd("synth_design -top top\nplace_design\n"), "synth_design -top top");
    check("lines that go on with a backslash", cmd("synth_design \\\n  -top top \\\n  -part p\nplace_design\n"), "synth_design \\\n  -top top \\\n  -part p");
    check("the same, Windows' line ends", cmd("a \\\r\n  b\nc"), "a \\\r\n  b");
    check("braces, quotes and brackets", cmd("a {b\n;c} \"d;\n[e \"f\n\"]\" [g;\nh]\ni"), "a {b\n;c} \"d;\n[e \"f\n\"]\" [g;\nh]");
    check("a quote in braces, a brace in quotes", cmd("a {\"} \"{\"\nb"), "a {\"} \"{\"");
    check("at its ;", cmd("a b; c"), "a b");
    check("in an if's braces: at the one that closes them", cmd("if {$x} { a b }\n", 10), "a b ");
    check("no newline after the last", cmd("a b"), "a b");
}

// A name in $VARs that are not set: a problem, never the list's own folder.
static void unset() {
    const FileListIo io{[](const std::string& p, std::string* t) { return p == "/p/files.f" && (*t = "$SRC\n${A}/b.sv\n-y $LIB\n+incdir+$INC\n-I$INC\n-f $LIST\n\"\"\ntop.sv\n", true); },
                        [](const std::string&, bool) { return true; }, [](const std::string&) { return std::string(); }};
    const FileList fl = filelist_read("/p/files.f", io);
    std::string got;
    for (const std::string& f : fl.files) got += f + " ";
    for (const std::string& d : fl.incdirs) got += "I:" + d + " ";
    for (const std::string& d : fl.libdirs) got += "y:" + d + " ";
    check("not set: only what is named", got, "/b.sv /p/top.sv ");
    got.clear();
    for (const FileListProblem& p : fl.problems) got += std::to_string(p.line) + ":" + p.message + "|";
    check("not set: said", got,
          "1:nothing is in $SRC (a variable that is not set?)|3:nothing is in $LIB (a variable that is not set?)|4:nothing is in +incdir+$INC (a variable that is not set?)|"
          "5:nothing is in -I$INC (a variable that is not set?)|6:nothing is in $LIST (a variable that is not set?)|7:an empty name|");
}

int main() {
    unset();
    ends();
    tcl();
    lists();
    macros();
    twice();
    scripts();
    many();
    broken();
    if (failed == 0) std::puts("srcgraph_test: ok");
    return failed ? 1 : 0;
}

"""What an HDL build reads, and what its constraints cover, drawn
(src/app/appdesigngraph.cpp; srcgraph.cpp and constraints.cpp have tests of
their own): from the project's file list, from a build script in front, and
from the sources alone; an unconstrained clock listed for each constraint
format; drawn again as a file is saved. No tool is run: none is needed.
"""

import os
import re

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
SOURCES = "command:Show what the build reads;diagramwait;frame;"
COVER = "command:Show what the constraints cover;diagramwait;frame;"

TOP = """`include "defs.vh"
module top (
  input  logic       clk,
  input  logic       clk_usb,
  input  logic       rst_n,
  output logic [3:0] led,
  output logic       tx
);
  logic slow;
  always_ff @(posedge clk) slow <= ~slow;
  always_ff @(posedge slow) led <= `RESET;
  uart u_uart (.clk(clk_usb), .tx(tx));
endmodule
"""
FILES = {
    "files.f": "+incdir+inc\nrtl/pkg.sv\nrtl/uart.sv\nrtl/top.sv\nrtl/gone.sv\nrtl/pkg.sv\n",
    "inc/defs.vh": "`ifndef DEFS\n`define DEFS\n`define RESET 4'h0\n`endif\n",
    "rtl/pkg.sv": "package bus_pkg;\n  typedef logic bit_t;\nendpackage\n",
    "rtl/uart.sv": "module uart import bus_pkg::*; (input logic clk, output logic tx);\n  always_ff @(posedge clk) tx <= ~tx;\nendmodule\n",
    "rtl/top.sv": TOP,
}
SDC = "create_clock -name sys -period 10 [get_ports clk]\ncreate_generated_clock -name slow_ck -source [get_ports clk] -divide_by 2 [get_pins slow_reg/Q]\nset_output_delay -clock sys 2 [get_ports {led[*]}]\n"


def project(t, more=None):
    t.init(INIT)
    for name, text in {**FILES, **(more or {})}.items():
        t.write("soc/" + name, text)
    return t.path("soc")


def go(t, p, script, front, env=None):
    return t.once("workdir:%s;%s" % (p, script), p + "/" + front, cwd=t.path("soc"), env=env)


def boxes(out):
    """The diagram's boxes by what they say, those in red after a !, in amber after a ?."""
    found = re.findall(r'^\| +(?:n\w+)[(\[]+"([^"]*)"[)\]]+(?::::(\w+))?$', "\n".join(out), re.M)
    return [{"bad": "!", "warn": "?"}.get(mark, "") + words.replace("<br>", ": ") for words, mark in found]


def problems(out, name):
    """The rows of a set of problems."""
    sets = [s for l in out if l.startswith("button:") for s in l.split(" | ", 1)[1].split(" |  | ")]
    return re.findall(r">?([EW] \d+:\d+ .*?)(?= \| |$)", next((s for s in sets if s.startswith(name)), ""))


def chosen(out):
    return next((l[2:].split(": ", 1)[1].split(" \u00b7 ")[0] for l in out if l.startswith("> n")), "")


def test_from_the_file_list(t):
    """The project's list: the files in order, what is missing, read twice; the file in front chosen; Enter goes to one."""
    p = project(t)
    out = go(t, p, SOURCES + "diagramtab;problemsdump;key:Return;settle;frame;statusdump", "rtl/top.sv")
    t.check("each file, in the order read", boxes(out),
            ["!files.f", "?1. pkg.sv: read twice", "2. uart.sv: module uart", "3. top.sv: module top", "defs.vh", "!gone.sv: not there"])
    t.check("the file in front chosen", chosen(out), "rtl/top.sv: read 3 of 4")
    t.check("the problems", problems(out, "Sources: files.f"), ["E 5:1 gone.sv is not there: rtl/gone.sv", "W 6:1 pkg.sv is read twice: first at files.f:2"])
    t.check("Enter goes to the file", "top.sv" in out[-1], True)
    md = "\n".join(go(t, p, SOURCES + "key:t;settle;frame;docdump:60", "rtl/top.sv"))
    t.check("t: the tables", ["In the order read" in md, "RESET" in md, "defs.vh" in md, "inc, looked in for includes" in md], [True] * 4)


def test_drawn_again(t):
    """A file saved: the tab and its problems made again; not once it is closed."""
    p = project(t, {"files.f": "+incdir+inc\nrtl/pkg.sv\nrtl/uart.sv\nrtl/top.sv\n"})
    edit = "command:Go to the previous tab;vim:gg0O`include \"none.vh\"<Esc>;%s;key:cmd+s;settle;diagramwait;frame;command:Go to the next tab;diagramtab;problemsdump"
    out = go(t, p, SOURCES + edit % "frame", "rtl/top.sv")
    t.check("an include that is not there, added", [b for b in boxes(out) if b[0] in "!?"], ["!3. top.sv: module top", "!none.vh: not there"])
    t.check("its problem", problems(out, "Sources: files.f"), ["E 1:10 \"none.vh\" is not there: not beside this file, nor in the include folder"])


def test_closed(t):
    """Its tab closed: its problems go with the next save, and it is not drawn again."""
    p = project(t)
    out = go(t, p, SOURCES + "problemsdump;key:cmd+w;settle;frame;vim:Go// more<Esc>;key:cmd+s;settle;diagramwait;frame;problemsdump;statusdump", "rtl/top.sv")
    dumps = [l for l in out if l.startswith("button:")]
    t.check("there, then gone", ["Sources:" in d for d in dumps], [True, False])
    t.check("not opened again", "top.sv" in out[-1], True)


def test_from_a_script(t):
    """A build script in front, of two tools: what it reads, worked out; a list in front, that one."""
    tcl = "set here [file dirname [info script]]\nforeach f {pkg uart top} { read_verilog -sv $here/rtl/$f.sv }\nread_xdc $here/top.xdc\nsynth_design -top top -include_dirs $here/inc\n"
    p = project(t, {"build.tcl": tcl, "syn.ys": "read_verilog -sv -Iinc rtl/top.sv\nread_verilog -sv rtl/uart.sv\nsynth_ecp5 -top top\n", "top.xdc": "create_clock -period 10 [get_ports clk]\n"})
    t.check("Vivado's", boxes(go(t, p, SOURCES + "diagramtab", "build.tcl")),
            ["build.tcl", "1. pkg.sv: package bus_pkg", "2. uart.sv: module uart", "3. top.sv: module top", "defs.vh", "top.xdc: constraints"])
    t.check("yosys's", boxes(go(t, p, SOURCES + "diagramtab", "syn.ys")), ["syn.ys", "1. top.sv: module top", "defs.vh", "2. uart.sv: module uart"])
    os.remove(t.path("soc/files.f"))
    t.check("with no list, the project's script, whatever is in front", boxes(go(t, p, SOURCES + "diagramtab", "rtl/top.sv"))[0] in ("build.tcl", "syn.ys"), True)


def test_unconstrained_clock(t):
    """Each constraint format: the clock it does not cover listed, in red; one it does, with its speed."""
    says = {
        "top.sdc": SDC,
        "top.xdc": SDC + "set_property -dict {PACKAGE_PIN W5 IOSTANDARD LVCMOS33} [get_ports clk]\n",
        "top.lpf": 'FREQUENCY PORT "clk" 100 MHZ;\nPERIOD NET "slow" 20 NS;\nLOCATE COMP "clk" SITE "P3";\n',
        "top.pdc": SDC + "ldc_set_location -site {35} [get_ports clk]\n",
    }
    for name, text in says.items():
        t.write("soc/" + name, text)
        p = project(t)
        out = go(t, p, COVER + "diagramtab;problemsdump", "rtl/top.sv")
        t.check(name + ": the clocks", boxes(out)[:3], ["!clk_usb: no constraint", "clk: 10 ns, 100 MHz", "slow: 20 ns, 50 MHz"])
        t.check(name + ": the problem", problems(out, "Constraints: top"), ["W 4:22 No constraint says how fast clock clk_usb is (1 register): an input no constraint says the speed of"])
        os.remove(t.path("soc/" + name))


def test_ports_and_the_line_chosen(t):
    """The ports' diagram; the constraint at the cursor chosen; one that names nothing; made again on save."""
    p = project(t, {"top.sdc": SDC + "set_input_delay -clock sys 1 [get_ports nope]\n"})
    out = go(t, p, "vim:2G;" + COVER + "diagramtab;problemsdump;key:];diagramwait;frame;diagramtab", "top.sdc")
    t.check("the line's constraint chosen", chosen(out), "top.sdc:2")
    t.check("a name the design has not got", [x for x in problems(out, "Constraints: top") if "nope" in x], ["W 4:1 set_input_delay: the design has no port nope (its top is top)"])
    ports = boxes(out[next(i for i, l in enumerate(out) if l.startswith("diagram 2 of 2")):])
    t.check("the ports", sorted(x for x in ports if not x.startswith(("create", "set_output"))),
            ["!clk_usb: a clock with no constraint", "!set_input_delay: 1 ns on nope by sys", "?rst_n: not timed", "?tx: not timed", "clk: a clock", "led[4]: timed"])
    t.write("soc/top.sdc", SDC)
    out = go(t, p, COVER + "command:Go to the previous tab;vim:Gocreate_clock -period 20 [get_ports clk_usb]<Esc>;frame;key:cmd+s;settle;diagramwait;frame;command:Go to the next tab;diagramtab;problemsdump", "top.sdc")
    t.check("the clock given its speed and saved: covered", [boxes(out)[:3], problems(out, "Constraints: top")], [["clk: 10 ns, 100 MHz", "slow: 20 ns, 50 MHz", "clk_usb: 20 ns, 50 MHz"], []])


CLOCK = "command:Constrain a clock\u2026;diagramwait;frame;"


def test_clock_constrained_from_its_board(t):
    """A Vivado, a nextpnr-ice40 and a nextpnr-ecp5 project: the clock at the cursor given the speed of its board's, unsaved; saved, it is covered."""
    for name, text, line, said in (
        ("basys3.xdc", "set_property PACKAGE_PIN W5 [get_ports clk]\nset_property PACKAGE_PIN A14 [get_ports clk_usb]", "create_clock -name clk -period 10.000 [get_ports clk]", "Basys 3's 100 MHz"),
        ("icebreaker.pcf", "set_io clk 35\nset_io clk_usb 20\n", "set_frequency clk 12", "iCEBreaker's 12 MHz"),
        ("ulx3s_v20.lpf", 'LOCATE COMP "clk" SITE "G2";\nLOCATE COMP "clk_usb" SITE "A3";\n', 'FREQUENCY PORT "clk" 25 MHZ;', "ULX3S-85F's 25 MHz"),
    ):
        p = project(t, {name: text})
        out = go(t, p, "vim:3Gfk;" + CLOCK + "toastdump;statusdump;docdump:9", "rtl/top.sv")
        all_said = "\n".join(out)
        t.check(name + ": its line, in the file that places it", ["> |" + line in all_said, name in all_said, said in all_said, "not saved yet" in all_said], [True] * 4)
        t.check(name + ": not saved", open(t.path("soc/" + name)).read(), text)
        out = go(t, p, "vim:3Gfk;" + CLOCK + "key:cmd+s;settle;frame;" + COVER + "diagramtab;problemsdump", "rtl/top.sv")
        t.check(name + ": saved", open(t.path("soc/" + name)).read(), text.rstrip("\n") + "\n" + line + "\n")
        t.check(name + ": covered", [b for b in boxes(out) if b.startswith(("clk:", "!clk:"))][:1], ["clk: " + {"12": "83.33 ns, 12 MHz", "00": "10 ns, 100 MHz", "25": "40 ns, 25 MHz"}[{"b": "00", "i": "12", "u": "25"}[name[0]]]])
        os.remove(t.path("soc/" + name))


def test_clock_constrained_by_what_is_typed(t):
    """The problem picked, or the diagram's clock: its period asked for where no board says it; what is no period stays asked."""
    xdc = "create_clock -name sys -period 10 [get_ports clk]\nset_property PACKAGE_PIN A14 [get_ports clk_usb]\n"
    p = project(t, {"top.xdc": xdc})
    line = "create_clock -name clk_usb -period 20.833 [get_ports clk_usb]"
    out = "\n".join(go(t, p, "vim:4Gfk;" + CLOCK + "findprompt;finddump;text:fast;key:Return;frame;finddump;key:cmd+a;text:48 MHz;key:Return;frame;statusdump;docdump:9", "rtl/top.sv"))
    t.check("asked", "clk_usb in ns or MHz" in out, True)
    t.check("what is none: refused, and why", "A period in ns (20.833), or a frequency (48 MHz)" in out, True)
    t.check("a frequency", "> |" + line in out, True)
    t.check("not saved", open(t.path("soc/top.xdc")).read(), xdc)
    # (The diagram opens with the word at the cursor chosen in it: clk_usb.)
    out = "\n".join(go(t, p, "vim:4Gfk;" + COVER + CLOCK + "findprompt;finddump;text:20.833;key:Return;frame;docdump:9", "rtl/top.sv"))
    t.check("the clock chosen in the diagram", ["clk_usb in ns or MHz" in out, "> |" + line in out], [True, True])
    out = "\n".join(go(t, p, COVER + "command:Show Problems;frame;key:Down;frame;problemsdump;" + CLOCK + "findprompt;finddump", "top.xdc"))
    t.check("the problem picked", re.search(r">W \d+:\d+ No constraint says how fast clock clk_usb", out) is not None and "clk_usb in ns or MHz" in out, True)
    out = "\n".join(go(t, p, "vim:G;" + CLOCK + "findprompt;finddump", "files.f"))
    t.check("none named: which", ["The clock to constrain" in out, "slow  (divided from clk by a register" in out, "clk_usb  (an input" in out], [True] * 3)


def test_clock_that_cannot_be(t):
    """A divided clock in an XDC, a project whose files place pins alone, one with every clock covered: said, nothing written."""
    p = project(t, {"top.xdc": "create_clock -name sys -period 10 [get_ports clk]\n"})
    out = "\n".join(go(t, p, "vim:9Gfw;" + CLOCK + "toastdump;statusdump", "rtl/top.sv"))
    t.check("a divided one", "slow is divided from clk by a register: it wants a create_generated_clock" in out, True)
    os.remove(t.path("soc/top.xdc"))
    t.write("soc/top.cst", 'IO_LOC "clk" 52;\n')
    out = "\n".join(go(t, p, "vim:3Gfk;" + CLOCK + "toastdump", "rtl/top.sv"))
    t.check("pins alone", "top.cst places pins and cannot say a clock's speed: add an .sdc to the project" in out, True)
    os.remove(t.path("soc/top.cst"))
    t.write("soc/top.sdc", SDC + "create_clock -period 20 [get_ports clk_usb]\n")
    out = "\n".join(go(t, p, CLOCK + "toastdump", "rtl/top.sv"))
    t.check("all covered", "Every clock of top has its speed from a constraint" in out, True)


def test_from_a_lattice_file_to_the_rtl(t):
    """gd on a port's name in an LPF goes to its declaration, as in an XDC."""
    p = project(t, {"top.lpf": 'LOCATE COMP "clk_usb" SITE "P3";\n'})
    out = go(t, p, "vim:gg0f\"l;command:Go to the port's declaration in the RTL;settle;frame;statusdump", "top.lpf")
    t.check("there", "top.sv" in out[-1] and "Ln 4," in out[-1], True)


def test_nothing_to_show(t):
    t.init(INIT)
    t.write("soc/a.txt", "a\n")
    out = "\n".join(go(t, t.path("soc"), SOURCES + "toastdump;" + COVER + "toastdump", "a.txt"))
    t.check("no sources: said", "No HDL sources found" in out, True)
    p = project(t)
    out = "\n".join(go(t, p, COVER + "toastdump", "rtl/top.sv"))
    t.check("no constraint file: said", "No constraint file found under the working folder" in out, True)


def test_another_machine(t):
    """A project on another machine (fake-ssh.sh): read there, off the main thread."""
    project(t, {"top.sdc": SDC})
    t.write("home/.keep", "")
    env = {"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("home")}
    p = "ssh://box" + t.path("soc")
    out = go(t, p, "remotewait;frame;" + SOURCES + "settle;remotewait;diagramwait;frame;diagramtab;problemsdump", "rtl/top.sv", env=env)
    t.check("its sources", boxes(out)[1:4], ["?1. pkg.sv: read twice", "2. uart.sv: module uart", "3. top.sv: module top"])
    out = go(t, p, "remotewait;frame;" + COVER + "settle;remotewait;diagramwait;frame;diagramtab;problemsdump", "rtl/top.sv", env=env)
    t.check("its clocks", boxes(out)[:3], ["!clk_usb: no constraint", "clk: 10 ns, 100 MHz", "slow: 20 ns, 50 MHz"])

"""The vendor's schematic (vendornet.cpp and its readers, netview.cpp,
appnetlist.cpp): the netlist an FPGA vendor's tool made of a design, drawn
a module, a timing path or a cell's surroundings at a time, each cell gone
to in the sources and on its timing path.

The netlists are tests/vendornet's: meter.v as Vivado's EDIF (here in a
checkpoint) and as Lattice's Verilog. Vivado is a stand-in in Tcl
(vivado.tcl there) that answers the script blit gives it.
"""

import os
import shutil
import sys
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = true\n"
DUMP = "netlistwait;frame;netlistdump"
SHOW = "command:Show the vendor's schematic;netlistwait;frame;"
FIND = "key:/;frame;text:%s;key:Return;netlistwait;frame;"
VIVADO = """#!/usr/bin/env tclsh
set ::argv {}
source "%s"
%s
fconfigure stdout -buffering line
set buf ""
while {[gets stdin line] >= 0} {
    append buf $line "\\n"
    if {[info complete $buf]} { set cmd $buf; set buf ""; uplevel #0 $cmd }
}
"""


def design(t, name):
    return os.path.join(t.here, "vendornet", name)


def project(t):
    t.init(INIT)
    p = t.path("p")
    os.makedirs(p + "/build")
    shutil.copy(design(t, "meter.v"), p)
    return p


def checkpoint(path, netlist):
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("dcp.xml", "<x/>")
        z.writestr("meter.edf", netlist)
        z.writestr("meter.xdc", "")


def open_in(t, p, **more):
    b = t.blit(p + "/meter.v", cwd=p, size="1400x900", **more)
    b("workdir:%s;frame" % p)
    return b


def lines(b, script):
    """netlistdump: its first line's fields, and what is under it: the tab's bottom row, then the cells, ports and wires."""
    out = b(script + DUMP)
    start = next((i for i, l in enumerate(out) if l.startswith(("Netlist: ", "no netlist", "no tab"))), len(out) - 1)
    rest = out[start + 1:]
    return out[start].split(" | "), rest


def cells(rest):
    return sorted(l.split(" (")[0].split(" ")[-1] for l in rest if l.startswith(("cell ", "sub ")))


def test_checkpoint(t):
    """A checkpoint found in build/: its modules gone into and out of, a cell's surroundings, what drives it, its source."""
    p = project(t)
    checkpoint(p + "/build/post_route.dcp", open(design(t, "vivado.edf")).read())
    b = open_in(t, p)
    f, rest = lines(b, SHOW)
    t.check("the tab, the tool, the top module", f[:5], ["Netlist: post_route.dcp", "Vivado 2018.3", "module top", "49 in the design", "back 0"])
    t.check("the top's modules and pads", (len(cells(rest)), "u_acc" in cells(rest), "u_limit" in cells(rest)), (22, True, True))
    f, rest = lines(b, FIND % "u_limit" + "key:Escape;netlistwait;netlistclick:u_limit;netlistwait;key:Return;")
    t.check("a click and Enter: into the module", (f[2], f[4], cells(rest)), ("module u_limit", "back 1", ["over_i_1", "over_i_2", "over_i_3", "over_i_4", "over_i_5", "over_reg"]))
    f, rest = lines(b, "netlistclick:over_i_2;netlistwait;key:a;")
    t.check("a: around the cell, in both modules", (f[2], f[5], len([c for c in cells(rest) if c.startswith("u_acc/total_reg")])), ("around u_limit/over_i_2", "chosen u_limit/over_i_2", 6))
    t.check("wired from one to the other", any(l.startswith("wire u_acc/total_reg[6].Q -> u_limit/over_i_2.I4") for l in rest), True)
    before = len(cells(rest))
    f, rest = lines(b, "netlistclick:u_acc/total_reg[6];netlistwait;key:shift+,;")
    t.check("<: what drives a chosen cell, drawn too", (len(cells(rest)) > before, "u_acc/total_reg[4]_i_5" in cells(rest), f[5]), (True, True, "chosen u_acc/total_reg[6]"))
    f, _ = lines(b, "key:m;")
    t.check("m: its module, the cell still chosen", (f[2], f[5]), ("module u_acc", "chosen total_reg[6]"))
    f, _ = lines(b, "key:Backspace;key:Backspace;")
    t.check("Backspace: what was before", (f[2], f[4]), ("module u_limit", "back 1"))
    f, _ = lines(b, FIND % "TOTAL_reg[11]")
    t.check("/: a cell by its name, in its module", (f[2], f[5]), ("module u_acc", "chosen total_reg[11]"))
    t.check("a name none has: said", "No cell of the netlist has" in b.one(FIND % "nothing_like" + "frame;finddump;key:Escape"), True)
    t.check("gd, with no line in the netlist: the register's declaration", " Ln 20," in b.last("key:g;key:d;frame;statusdump"), True)


def test_paths(t):
    """The Timing tab's g v: a path's cells and nothing else; n goes on; t from a cell to its worst path; a path of another build."""
    p = project(t)
    shutil.copy(design(t, "vivado.edf"), p + "/build")
    shutil.copy(design(t, "vivado.places"), p + "/build")
    shutil.copy(design(t, "timing.rpt"), p + "/build")
    b = open_in(t, p)
    b("open:%s/build/timing.rpt;frame;command:Show the timing paths;frame" % p)
    f, rest = lines(b, "vim:3G;key:g;key:v;")
    t.check("g v: the path, its cells in their order", (f[2], f[-1]), ("path 1 of 2", "on it u_acc/total_reg[6] u_limit/over_i_2 u_limit/over_i_3 u_limit/over_i_5 u_limit/over_i_1 u_limit/over_reg"))
    t.check("nothing but them drawn", len(cells(rest)), 6)
    t.check("the bottom row: its ends and its slack", all(x in rest[0] for x in ("path 1 of 2", "u_acc/total_reg[6] \u2192 u_limit/over_reg", "-0.076 ns, fails")), True)
    f, rest = lines(b, "key:l;key:l;")
    t.check("the keys start at its start", f[5], "chosen u_limit/over_i_2")
    t.check("a cell on it: when the signal leaves it", all(x in rest[0] for x in ("LUT6 u_limit/over_i_2", "at 1.592 ns")), True)
    t.check("Enter: the line Vivado gave", " Ln 32," in b.last("key:Return;frame;statusdump"), True)
    f, rest = lines(b, SHOW + "key:n;")
    t.check("n: the next path, through the carries", (f[2], f[-1]), ("path 2 of 2", "on it u_acc/total_reg[1] u_acc/total[0]_i_1 u_acc/total_reg[0]_i_5 u_acc/total_reg[4]_i_5 u_acc/total_reg[8]_i_1 u_acc/total_reg[11]"))
    t.check("what is off the path: a bus's bits as one, nets that only look like bits apart", [l.split(" ", 2)[2] for l in rest if l.startswith("stub u_acc/total_reg[0]_i_5.DI ")] + [l for l in rest if "_n_:" in l], ["sample_IBUF[3:0] \u2026"])
    f, _ = lines(b, FIND % "over_i_3" + "key:t;")
    t.check("t: the worst path a cell is on, the cell still chosen", (f[2], f[5]), ("path 1 of 2", "chosen u_limit/over_i_3"))
    f, _ = lines(b, FIND % "over_i_4" + "key:t;")
    t.check("a cell on none: said", (f[2], "On none of the 2 timing paths" in b.one("toastdump")), ("module u_limit", True))
    text = open(p + "/build/timing.rpt").read()
    t.write("p/build/other.rpt", text.replace("u_acc/", "u_other/").replace("u_limit/", "u_far/"))
    out = b("open:%s/build/other.rpt;frame;command:Show the timing paths;frame;vim:3G;key:g;key:v;netlistwait;frame;toastdump" % p)
    t.check("a path of another design: said", any("None of the path's cells is in vivado.edf" in l for l in out), True)


def test_lattice(t):
    """Lattice's netlists, LSE's and Synplify's, by the same commands; the newest is the one found; written again, drawn again."""
    p = project(t)
    shutil.copy(design(t, "lse_prim.v"), p + "/build/meter_impl1_prim.v")
    b = open_in(t, p)
    f, rest = lines(b, SHOW)
    t.check("LSE's, not the source beside it", (f[:4], cells(rest)), (["Netlist: meter_impl1_prim.v", "Lattice LSE", "module top", "23 in the design"], ["u_acc", "u_limit"]))
    f, rest = lines(b, "netlistclick:u_limit;key:Return;")
    t.check("its cells, by Lattice's names", [l.split(" (")[0] for l in rest if "over_reg" in l and l.startswith("cell")], ["cell FD1S3AX over_reg"])
    _, rest = lines(b, "netlistclick:over_i_3;")
    t.check("a LUT, its table in the bottom row", rest[0], "bottom row: LUT4 u_limit/over_i_3 \u00b7 init 16'h0001")
    t.check("Enter: LSE's line, its folder being another machine's", " Ln 32," in b.last("key:Return;frame;statusdump"), True)
    shutil.copy(design(t, "synplify.vm"), p + "/build/meter_impl1.vm")
    b("open:%s/build/meter_impl1.vm;frame" % p)
    f, _ = lines(b, SHOW + FIND % "u_limit/over_reg")
    t.check("Synplify's, in front", (f[0], f[2], f[5]), ("Netlist: meter_impl1.vm", "module u_limit", "chosen over_reg"))
    t.check("Enter: Synplify's line", " Ln 32," in b.last("key:Return;frame;statusdump"), True)


def test_large(t):
    """A module of many cells: those by its outputs, and more from there; a path in it without the rest."""
    p = project(t)
    n = 4000
    chain = "".join("LUT4 l%d (.A(n[%d]), .B(1'b0), .C(1'b0), .D(1'b0), .Z(n[%d]));\n" % (i, i, i + 1) for i in range(n))
    t.write("p/build/big_prim.v", "// Verilog netlist produced by program LSE :  version Diamond\nmodule big (d, q);\ninput d; output q;\nwire [%d:0] n;\nassign n[0] = d; assign q = n[%d];\n%sendmodule\n" % (n, n, chain))
    b = open_in(t, p)
    f, rest = lines(b, SHOW)
    t.check("some of it, by its output", (f[2], f[3], len(cells(rest)), "l3999" in cells(rest), "l3950" in cells(rest)), ("module top, some of it", "4000 in the design", 40, True, False))
    f, rest = lines(b, FIND % "l3960" + "key:shift+,;")
    t.check("<: nothing new to draw, said", "drawn already" in b.one("toastdump"), True)
    f, rest = lines(b, "key:h;key:h;key:h;key:h;netlistwait;key:shift+,;")
    t.check("<: one more", (len(cells(rest)), "l3955" in cells(rest)), (10, True))
    f, rest = lines(b, FIND % "l2000")
    t.check("/: another part of it", (f[5], "l2000" in cells(rest), len(cells(rest)) <= 40), ("chosen l2000", True, True))


def test_missing(t):
    """No netlist, one that is damaged, no Vivado: each said, and the rest goes on."""
    p = project(t)
    b = open_in(t, p, env={"PATH": "/usr/bin:/bin"})
    t.check("none: what to have the build write", "No netlist found: have the build write one" in b.one(SHOW + "toastdump"), True)
    t.check("no Vivado: named", "ivado" in b.one("command:Read the schematic from Vivado;frame;toastdump"), True)
    t.write("p/build/bad.edf", "(edif meter (edifVersion 2 0 0) (library work")
    t.check("a damaged one: its name and why", "bad.edf: " in b.one(SHOW + "toastdump"), True)
    os.remove(p + "/build/bad.edf")
    checkpoint(p + "/build/post_route.dcp", b"\x01\x02\x03 encrypted \x00\xff")
    t.check("a checkpoint only Vivado reads, with no Vivado: named", "ivado" in b.one(SHOW + "toastdump"), True)
    shutil.copy(design(t, "lse_prim.v"), p + "/build/meter_impl1_prim.v")
    os.remove(p + "/build/post_route.dcp")
    f, _ = lines(b, SHOW)
    t.check("a good one after them: drawn", f[0], "Netlist: meter_impl1_prim.v")


def test_vivado(t):
    """An encrypted checkpoint: the console's Vivado opens it, writes its netlist and its cells' lines, and closes it."""
    if not shutil.which("tclsh"):
        return t.skip("tclsh is not installed here")
    p = project(t)
    checkpoint(p + "/build/post_route.dcp", b"\x01\x02\x03 encrypted \x00\xff")
    # (What is open in it has nothing in it: link_design's of a part alone.)
    t.write("bin/vivado", VIVADO % (design(t, "vivado.tcl"), "link_design -part xc7a35tcpg236-1"), 0o755)
    b = open_in(t, p, env={"PATH": t.path("bin") + ":" + os.environ["PATH"], "NETLIST_RTL": p})
    f, _ = lines(b, SHOW)
    t.check("read by way of Vivado", f[:4], ["Netlist: post_route.dcp", "Vivado 2018.3", "module top", "49 in the design"])
    wrote = open(p + "/.blit/netlist/vivado.places").read()
    t.check("the lines Vivado wrote are the file the parser's test reads", wrote.replace(p + "/", "/work/"), open(design(t, "vivado.places")).read())
    f, _ = lines(b, FIND % "total_reg[6]")
    t.check("a cell", (f[2], f[5]), ("module u_acc", "chosen total_reg[6]"))
    t.check("Enter: its line", " Ln 24," in b.last("key:Return;frame;statusdump"), True)
    os.remove(p + "/build/post_route.dcp")
    t.check("no design open and no checkpoint: said", "no design is open" in b.one("command:Read the schematic from Vivado;netlistwait;frame;toastdump"), True)


if __name__ == "__main__":
    drive.main(globals())

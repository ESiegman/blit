"""The floorplan (floorplan.cpp, floorplannextpnr.cpp, floorplandraw.cpp,
appfloorplan.cpp): a placed design drawn by module and by how full its
routing is, its cells to their sources, the Timing tab's paths on it.

The designs are tests/floorplan's: blinky.v placed for an iCE40 and an ECP5
by the real nextpnr. Here a stand-in nextpnr only copies them, and Vivado is
a stand-in in Tcl (vivado.tcl there) that answers the script blit gives it.
"""

import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = true\n"
SHOW = "command:Show the floorplan;floorplanwait;frame;"
HEAT = "command:Show the routing congestion;floorplanwait;frame;"
DUMP = "floorplanwait;frame;floorplandump"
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
    return os.path.join(t.here, "floorplan", name)


def project(t, *built):
    """A project with blinky.v, and these of tests/floorplan's designs in its build/."""
    t.init(INIT)
    p = t.path("p")
    os.makedirs(p + "/build")
    shutil.copy(design(t, "blinky.v"), p)
    for name in built:
        shutil.copy(design(t, name), p + "/build")
    return p


def fields(dump):
    """floorplandump's line, by its fields' first words ("cell", "tile", "path"; the first three by number)."""
    parts = dump.split(" | ")
    out = {i: v for i, v in enumerate(parts[:3])}
    for v in parts[3:]:
        k, _, rest = v.partition(" ")
        out[k] = rest
    return out


def test_modules(t):
    """nextpnr's design found in build/: its modules, a cell chosen by the keys, a click and its name, and gone to its source."""
    p = project(t, "ice40.json")
    b = t.blit(p + "/blinky.v", cwd=p, size="1400x900")
    b("workdir:%s;frame" % p)
    f = fields(b.last(SHOW + "floorplandump"))
    t.check("its tab, the tool and the chip", (f[0], f[1], f[2]), ("Floorplan: ice40.json", "nextpnr hx1k 14x18", "modules"))
    t.check("the modules, by their cells", (f["u_count"], f["u_edge"], f["top"]), ("12", "2", "7"))
    f = fields(b.last("key:j;" + DUMP))
    t.check("a key: a cell chosen", "cell" in f and "tile" in f, True)
    f = fields(b.last("floorplanclick:u_count.n_SB_DFF_Q_9_D_SB_LUT4_O_LC;" + DUMP))
    t.check("a click: the cell under it", f["cell"], "n_SB_DFF_Q_9_D_SB_LUT4_O_LC \u00b7 u_count \u00b7 blinky.v:18 \u00b7 ICESTORM_LC \u00b7 X5/Y13 lc6")
    f = fields(b.last("key:Tab;" + DUMP))
    t.check("Tab: the tile's next cell", f["cell"][:28], "n_SB_DFF_Q_10_D_SB_LUT4_O_LC")
    f = fields(b.last("key:Tab;" + DUMP))
    t.check("Tab again: the first", f["cell"][:27], "n_SB_DFF_Q_9_D_SB_LUT4_O_LC")
    f = fields(b.last("key:m;" + DUMP))
    t.check("m: its module alone", f["lit"], "u_count")
    f = fields(b.last("key:Escape;key:/;frame;text:last_SB_DFF;key:Return;" + DUMP))
    t.check("/: a cell by its name", (f["cell"][:19], "lit" in f), ("last_SB_DFF_Q_DFFLC", False))
    t.check("Enter: its line in the sources", " Ln 27," in b.last("key:Return;frame;statusdump"), True)
    f = fields(b.last(SHOW + "key:/;frame;text:nothing like it;key:Return;" + DUMP))
    t.check("a name no cell has: what was chosen stays, said", (f["cell"][:19], "No cell placed has" in b.one("finddump;key:Escape")), ("last_SB_DFF_Q_DFFLC", True))


def test_congestion(t):
    """The routing: the views in turn, the fullest tiles, a tile's words; an ECP5's as well."""
    p = project(t, "ecp5.json")
    b = t.blit(p + "/blinky.v", cwd=p, size="1400x900")
    b("workdir:%s;frame" % p)
    f = fields(b.last(HEAT + "floorplandump"))
    t.check("an ECP5's, as congestion", (f[0], f[1], f[2]), ("Floorplan: ecp5.json", "nextpnr lfe5u_25f 73x51", "congestion"))
    f = fields(b.last("key:b;" + DUMP))
    t.check("b: the fullest tile", f["tile"], "X19/Y7 \u00b7 2 of 32 wires across (6%) \u00b7 4 of 32 wires up and down (13%) \u00b7 top 9 cells \u00b7 u_count 5 cells")
    second = fields(b.last("key:b;" + DUMP))["tile"]
    t.check("b again: the next", second.split(" ")[0], "X18/Y7")
    f = fields(b.last("key:l;" + DUMP))
    t.check("l: the tile beside it", f["tile"].split(" ")[0], "X19/Y7")
    got = [fields(b.last("key:c;" + DUMP))[2] for _ in range(4)]
    t.check("c: the views in turn", got, ["across", "up", "modules", "congestion"])


def test_timing(t):
    """The Timing tab's g f draws a path on the design its build placed; n goes on, Esc lets go; a build draws it again."""
    p = project(t)
    copy = " && ".join('cp "%s" build/%s' % (design(t, a), c) for a, c in (("$D", "top.json"), ("ice40.report.json", "report.json")))
    t.write("p/nextpnr-ice40", "#!/bin/sh\nD=ice40.json\n[ -e second ] && D=ecp5.json\n%s\n" % copy, 0o755)
    t.write("p/.blit/tasks.json", '{"tasks": [{"label": "Place", "command": "./nextpnr-ice40 --hx1k --json blinky.json --write build/top.json --report build/report.json", "kind": "synthesis"}]}')
    b = t.blit(p + "/blinky.v", cwd=p, size="1400x900")
    b("workdir:%s;buildsettle;buildrun:Place;buildwait;resultswait" % p)
    b("command:Show the timing paths;frame")
    f = fields(b.last("vim:3G;key:g;key:f;" + DUMP))
    t.check("g f on a path: its cells, in their order", (f[0], f["path"][:51], f["path"][-18:], "missing" in f["path"]), ("Floorplan: top.json", "1 of 2 \u00b7 +16.563 ns: u_count.n_SB_DFF_Q_10_D_SB_LUT", " led_SB_LUT4_I2_LC", False))
    f = fields(b.last("key:n;" + DUMP))
    t.check("n: the next path", f["path"].split(" ")[0], "2")
    f = fields(b.last("key:shift+N;key:l;" + DUMP))
    t.check("a key with a path drawn: its first cell", f["cell"][:28], "n_SB_DFF_Q_10_D_SB_LUT4_O_LC")
    t.check("Esc: the path let go", "path" in fields(b.last("key:Escape;" + DUMP)), False)
    t.write("p/second", "")
    f = fields(b.last("buildrun:Place;buildwait;resultswait;" + DUMP))
    t.check("built again: read again", f[1], "nextpnr lfe5u_25f 73x51")


def test_missing(t):
    """No placed design: what to do is said. One that is damaged, and yosys's netlist: named."""
    p = project(t)
    b = t.blit(p + "/blinky.v", cwd=p, size="1400x900", env={"PATH": "/usr/bin:/bin"})
    b("workdir:%s;frame" % p)
    t.check("none", "No placed design found: run nextpnr with --write" in b.one(SHOW + "toastdump"), True)
    t.write("p/build/yosys.json", '{"creator": "Yosys 0.66", "modules": {}}')
    t.check("a netlist not placed is not one", "No placed design found" in b.one(SHOW + "toastdump"), True)
    t.write("p/build/bad.floorplan", "blit-floorplan 1\ntile\tx\t2\tINT_L\tINT_L_X2Y2\t\n")
    t.check("a damaged one: its line", "bad.floorplan: line 2: a tile's place is not two numbers" in b.one(SHOW + "toastdump"), True)
    t.check("no Vivado: named", "ivado" in b.one("command:Read the floorplan from Vivado;frame;toastdump"), True)


def test_vivado(t):
    """An Artix-7's: Vivado's session given blit's Tcl, the routed checkpoint opened and closed; the file it wrote; a cell's source."""
    if not shutil.which("tclsh"):
        return t.skip("tclsh is not installed here")
    p = project(t)
    t.write("p/build/post_route.dcp", "")
    # (What is open in it has nothing in it: link_design's of a part alone.)
    t.write("bin/vivado", VIVADO % (design(t, "vivado.tcl"), "link_design -part xc7a35tcpg236-1"), 0o755)
    b = t.blit(p + "/blinky.v", cwd=p, size="1400x900", env={"PATH": t.path("bin") + ":" + os.environ["PATH"], "FLOORPLAN_RTL": p})
    b("workdir:%s;frame" % p)
    f = fields(b.last(SHOW + DUMP))
    t.check("the tool, the part, its grid", (f[0], f[1], f[2]), ("Floorplan: vivado.floorplan", "Vivado 2024.2 xc7a35tcpg236-1 7x10", "modules"))
    t.check("its modules, by their cells", (f["u_count"], f["u_edge"], f["top"]), ("7", "3", "3"))
    wrote = open(p + "/.blit/floorplan/vivado.floorplan").read()
    t.check("what Vivado wrote is the file the parser's test reads", wrote.replace(p + "/", "/work/"), open(design(t, "artix.floorplan")).read())
    f = fields(b.last("key:/;frame;text:rose_reg;key:Return;" + DUMP))
    t.check("a cell", f["cell"], "rose_reg \u00b7 u_edge (edges) \u00b7 blinky.v:29 \u00b7 FDRE \u00b7 CLBLM_R_X3Y6 SLICE_X2Y6/BFF")
    t.check("Enter: its line in the sources", " Ln 29," in b.last("key:Return;frame;statusdump"), True)
    f = fields(b.last(HEAT + "key:b;" + DUMP))
    t.check("the fullest tile, of what the tile can start", f["tile"], "INT_L_X2Y3 \u00b7 2 of 5 wires across (40%) \u00b7 1 of 7 wires up and down (14%)")
    # The checkpoint closed again after it, and opened for the next reading.
    os.remove(p + "/build/post_route.dcp")
    t.check("no design open and no checkpoint: said", "no design is open" in b.one("command:Read the floorplan from Vivado;floorplanwait;frame;toastdump"), True)


if __name__ == "__main__":
    drive.main(globals())

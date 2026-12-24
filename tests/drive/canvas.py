"""The block canvas (src/app/appsyscanvas.cpp, src/editor/sysblocks.cpp): a
system drawn from an empty file by keys, saved, and drawn the same from its
text again; what does not match marked and gone through; blocks and wires
moved, made and taken out with the mouse; edits undone; the diagram saved as
a picture. (What the text says and how it is laid out: tests/sysblocks_test.cpp.)
"""

import os
import re
import struct

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = %s\n"
SIZE = "1800x1000"
ON = "frame;command:Open the block canvas;frame;diagramwait;frame"
DUMP = "frame;diagramwait;frame;diagramtab"


def typed(key, text):
    return "key:%s;frame;text:%s;key:Return;frame;diagramwait" % (key, text)


def once(t, script, file, modal=False):
    t.init(INIT % ("true" if modal else "false"))
    return [l for l in t.once(script, file, size=SIZE) if not l.startswith("[")]


def read(path):
    with open(path) as f:
        return f.read()


def shape(out):
    """Where everything was put: the dump's boxes and wires."""
    return [l for l in out if re.match(r"(node|port|wire|edge|edges) ", l)]


def chosen(out):
    return [l[2:].split(" (")[0] for l in out if l.startswith("> ") and not l.startswith("> |")]


CAMERA = """system "Camera"

block cam "Image sensor" at 0 0
  out video axis[24]
  out clk clock

block isp "Pipeline" at 40 0
  in raw axis[32]
  in clk clock

wire cam.video -> isp.raw
"""


def test_drawn_by_keys(t):
    """A system drawn from nothing with keys alone, saved, and the same drawing from its text."""
    for modal in (False, True):
        f = t.path("new%d.blocks" % modal)
        script = ";".join([ON, typed("a", 'cam "Image sensor"'), typed("p", "out video axis[24]"), typed("a", "isp"), typed("p", "in raw axis[24]"),
                           "key:w;frame;key:Return;frame;diagramwait", typed("e", "frames"), "key:Escape;key:Escape;key:Escape", typed("e", "Camera"), "key:cmd+s", DUMP])
        out = once(t, script, f, modal)
        t.check("the text it wrote", read(f) if os.path.exists(f) else "none",
                'system "Camera"\n\nblock cam "Image sensor" at 0 0\n  out video axis[24]\n\nblock isp at 23 0\n  in raw axis[24]\n\nwire cam.video -> isp.raw "frames"\n')
        t.check("said", [l for l in out if l.startswith("said ")], ["said 2 blocks \u00b7 1 wire"])
        again = once(t, ON + ";" + DUMP, f, modal)
        t.check("opened again: the same drawing", shape(again), shape(out))
        t.check("both blocks, both ports, the wire", len(shape(out)), 7)


def test_marks_and_choosing(t):
    """What does not match said and gone to; a block's ports, a wire and its other end by Enter."""
    f = t.write("camera.blocks", CAMERA)
    out = once(t, ON + ";key:];" + DUMP, f)
    t.check("the wire that does not match", chosen(out), ["~0: cam.video \u2192 isp.raw \u00b7 widths differ, 24 and 32 bits"])
    t.check("counted", [l for l in out if l.startswith("said ")], ["said 2 blocks \u00b7 1 wire \u00b7 1 does not match"])
    out = once(t, ON + ";key:l;%s;key:Return;%s;key:Return;%s;key:Return;%s;key:Escape;%s;key:h;%s" % ((DUMP,) * 6), f)
    t.check("in and along: a block, its port, the wire, the other end, that one's block, the one to its left", [c.split(":")[0] for c in chosen(out)], ["cam", "cam.video", "~0", "isp.raw", "isp", "cam"])
    # The list of what a port can be wired to: what matches first.
    out = once(t, ON + ";key:l;key:Return;key:j;key:w;frame;key:Return;" + DUMP, f)
    t.check("wired to what matches", chosen(out), ["~1: cam.clk \u2192 isp.clk"])
    # The port's type changed: nothing is marked.
    out = once(t, ON + ";key:l;key:Return;key:e;frame;key:cmd+a;text:out video axis[32];key:Return;" + DUMP, f)
    t.check("changed to match", [l for l in out if l.startswith("said ")], ["said 2 blocks \u00b7 1 wire"])
    bad = t.write("bad.blocks", CAMERA + "wire cam.vid -> isp.raw\nblok x\n")
    out = once(t, ON + ";" + DUMP, bad)
    t.check("lines that do not read, said", [l for l in out if l.startswith(("about ", "line "))], ["about line 12: no port cam.vid", "line 13: not a statement: blok (system, type, block, in, out, io, module, param, regs, external, wire)"])


def test_edits(t):
    """Moved, taken out, undone and redone; a rename followed; the canvas following its text."""
    f = t.write("camera.blocks", CAMERA)
    save = ";key:cmd+s;frame"
    once(t, ON + ";key:l;key:l;key:shift+J;key:shift+J;key:shift+Right" + save, f)
    t.check("moved by keys", "block isp \"Pipeline\" at 41 2" in read(f), True)
    once(t, ON + ";key:l;key:e;frame;key:cmd+a;text:sensor;key:Return" + save, f)
    t.check("renamed, its wire too", "block sensor at 0 0\n" in read(f) and "wire sensor.video -> isp.raw" in read(f), True)
    before = read(f)
    once(t, ON + ";key:l;key:x;frame;key:u;frame;key:shift+U;frame;key:cmd+z" + save, f)
    t.check("taken out, undone, redone, undone", read(f), before)
    once(t, ON + ";key:l;key:x" + save, f)
    t.check("a block taken out with its wires", read(f), 'system "Camera"\n\nblock isp "Pipeline" at 41 2\n  in raw axis[32]\n  in clk clock\n\n')
    out = once(t, ON + ";command:Go to the split on the left;frame;key:cmd+Down;text:block z at 0 20;" + "command:Go to the split on the right;" + DUMP, f)
    t.check("typed in the text: drawn", sorted(l.split()[1] for l in out if l.startswith("node ")), ["isp", "z"])
    # In place of its text: Esc lets go of the block first, then goes back.
    out = once(t, "frame;command:Preview in place of the file (on or off);frame;diagramwait;frame;key:l;key:Escape;%s;key:Escape;frame;docdump:3" % DUMP, f)
    t.check("in place: Esc, then back", ("tab Diagram: camera.blocks" in out, chosen(out), any('system "Camera"' in l for l in out)), (True, [], True))


def test_mouse(t):
    """A block dragged, a wire pulled from a port to another, a double click on nothing."""
    f = t.write("camera.blocks", CAMERA)
    out = once(t, ON + ";" + DUMP, f)
    grid = []

    def look(lines):  # where the grid is in the window, as the canvas opens
        grid[:] = [float(v) for v in next(l for l in lines if l.startswith("grid ")).split()[1:]]

    def at(x, y):
        return "%.1f,%.1f" % (grid[0] + x * grid[2], grid[1] + y * grid[2])

    look(out)

    boxes = {l.split()[1]: [float(v) for v in l.split()[2:]] for l in out if re.match("(node|port) ", l)}
    wide = boxes["cam"][2] / (boxes["isp"][0] - boxes["cam"][0]) * 40  # (in cells: isp is at 40)
    once(t, ON + ";click:%s;drag:%s;frame;diagramwait;drag:%s;frame;diagramwait;release;frame;diagramwait;key:cmd+s" % (at(3, 1), at(5, 4), at(7, 9)), f)
    t.check("dragged: by whole cells, once", "block cam \"Image sensor\" at 4 8\n" in read(f) and "at 40 0\n" in read(f), True)
    f = t.write("camera.blocks", CAMERA)
    out = once(t, ON + ";click:%s;drag:%s;frame;diagramwait;drag:%s;frame;diagramwait;release;frame;diagramwait;key:cmd+s;%s" % (at(wide, 7), at(30, 9), at(40.3, 7), DUMP), f)
    t.check("a wire pulled", (read(f).splitlines()[-1], chosen(out)), ("wire cam.clk -> isp.clk", ["~1: cam.clk \u2192 isp.clk"]))
    out = once(t, ON + ";click:%s,2;frame;text:dma;key:Return;frame;diagramwait;key:cmd+s;%s" % (at(20, 11), DUMP), f)
    t.check("a block where nothing was", ("block dma at 20 11" in read(f), chosen(out)), (True, ["dma: dma \u00b7 0 ports \u00b7 at 20 11"]))
    look(once(t, ON + ";" + DUMP, f))
    out = once(t, ON + ";click:%s;release;%s" % (at(32, 5), DUMP), f)
    t.check("a wire clicked", [c.split(":")[0] for c in chosen(out)], ["~0"])


def test_saved_as_a_picture(t):
    """The diagram as a PNG and an SVG; a diagram of another kind too; nothing to save said."""
    f = t.write("camera.blocks", CAMERA)
    png, svg, dot = [t.path(n) for n in ("camera.png", "camera.svg", "deps.png")]
    save = "command:Save the diagram as a picture or text\u2026;frame;%s;key:Return;settle;frame;settle;toastdump"
    out = once(t, ON + ";" + save % "frame", f)
    data = open(png, "rb").read() if os.path.exists(png) else b""
    t.check("a PNG beside its file", (data[:8], len(data) > 2000), (b"\x89PNG\r\n\x1a\n", True))
    w, h = struct.unpack(">II", data[16:24]) if data else (0, 0)
    t.check("said, with its size", any("Saved camera.png (%d x %d)" % (w, h) in l for l in out), True)
    once(t, ON + ";" + save % ("key:cmd+a;text:" + svg), f)
    text = read(svg) if os.path.exists(svg) else ""
    t.check("an SVG", (text.startswith("<svg "), text.endswith("</svg>\n"), text.count("<path ") > 20), (True, True, True))
    g = t.write("deps.dot", "digraph { a -> b }\n")
    once(t, "frame;mdpreview;frame;diagramwait;command:Go to the split on the right;frame;" + save % "frame", g)
    t.check("a Graphviz file's", os.path.exists(dot), True)
    out = once(t, "frame;command:Save the diagram as a picture or text\u2026;frame;statusdump", f)
    t.check("no diagram in front: said", any("No diagram tab in front" in l for l in out), True)

"""A system of blocks made into HDL (src/app/appaxicompose.cpp, src/editor/
axicompose.cpp): tests/axi's sensor node on the canvas, its addresses
drawn; G and the command write its files, once, as one change that is
undone; addresses that overlap, a module that is not there and a port that
is not are refused, in the Problems tab, and nothing is written; what is
written is a design any simulator here takes. (That it simulates and
synthesizes: tests/axi_runs.py; its text: tests/axicompose_test.cpp.)
"""

import os
import shutil
import subprocess

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = %s\n"
MAKE = "command:Generate the system's HDL from its blocks;settle;frame;toastdump"
SAID = "Wrote node_hdl/: 2 modules, 2 masters and 3 slaves. Its file list is node.f"
FILES = ["node.f", "node.h", "node.v", "node_axi.v"]


def project(t):
    p = t.path("node")
    shutil.rmtree(p, ignore_errors=True)
    os.makedirs(p + "/rtl")
    for f in ("node.blocks", "timer.rdl"):
        shutil.copy(os.path.join(t.here, "axi", f), p)
    for f in ("regs_lite.v", "rom_lite.v"):
        shutil.copy(os.path.join(t.here, "axi", f), p + "/rtl")
    return p


def run(t, p, script, file="node.blocks", modal=False):
    t.init(INIT % ("true" if modal else "false"))
    out = t.once("workdir:%s;frame;settle;frame;%s" % (p, script), p + "/" + file, size="1800x1000")
    return "\n".join(l.replace(t.dir, "@") for l in out if not l.startswith("["))


def change(p, old, new):
    with open(p + "/node.blocks") as f:
        text = f.read()
    assert text.count(old) == 1, old
    with open(p + "/node.blocks", "w") as f:
        f.write(text.replace(old, new))


def made(p):
    return sorted(os.listdir(p + "/node_hdl")) if os.path.isdir(p + "/node_hdl") else []


def test_written_from_the_canvas(t):
    """G on the canvas; again, nothing to do; after a change, only what it changes; undone."""
    p = project(t)
    canvas = "command:Open the block canvas;frame;diagramwait;frame;"
    out = run(t, p, canvas + "diagramtab;key:shift+G;settle;frame;toastdump;" + MAKE)
    t.check("the slaves' addresses on the canvas", ("timer.s_axi" in out, "G make its HDL" in out), (True, True))
    t.check("said", SAID in out, True)
    t.check("its files", made(p), FILES)
    t.check("again: said, nothing written", "node_hdl/ is as the system says already" in out, True)
    with open(p + "/node_hdl/node.f") as f:
        listed = [l for l in f.read().splitlines() if l and not l.startswith("#") and not l.startswith("//")]
    t.check("its file list", listed, ["../rtl/regs_lite.v", "../rtl/rom_lite.v", "node.v", "node_axi.v"])
    with open(p + "/node_hdl/node.h") as f:
        head = f.read()
    t.check("the header: an address, and a register of the map", ("0x40001000" in head, "TIMER" in head and "CTRL" in head.upper()), (True, True))
    before = {f: open(p + "/node_hdl/" + f).read() for f in FILES}
    change(p, "0x4000_1000 4K", "0x4000_2000 4K")
    out = run(t, p, MAKE + ";command:Undo the last change to files;settle;frame", modal=True)
    t.check("changed and made again, from its text", SAID in out, True)
    t.check("undone as one", {f: open(p + "/node_hdl/" + f).read() == before[f] for f in FILES}, {f: True for f in FILES})
    run(t, p, MAKE)
    t.check("a new address: the interconnect's and the header's", ["40002000" in open(p + "/node_hdl/" + f).read().replace("_", "") for f in ("node.h",)] + [open(p + "/node_hdl/node_axi.v").read() != before["node_axi.v"]], [True, True])


def test_wrong_ones_refused(t):
    """An overlap, a module and a port that are not there: at their lines, and nothing is written."""
    p = project(t)
    change(p, "0x4000_1000 4K", "0x4000_0000 64K")
    out = run(t, p, "command:Open the block canvas;frame;diagramwait;frame;diagramtab;" + MAKE + ";problemsdump")
    words = "leds.s_axi, 0x4000_0000 to 0x4000_ffff, overlaps timer.s_axi (line 19), 0x4000_0000 to 0x4000_0fff"
    t.check("an overlap: on the canvas, in the message, in Problems", (words in out.split("Not generated")[0], "Not generated: line 25: " + words in out, "E 25 " + words in out), (True, True, True))
    t.check("nothing written", made(p), [])
    p = project(t)
    change(p, "module rom_lite", "module rom_gone")
    out = run(t, p, MAKE + ";problemsdump")
    t.check("a module that is not there, named", ("Not generated: line 29: " in out, "rom_gone" in out), (True, True))
    t.check("nothing written of it", made(p), [])
    # Put right: the problems go.
    change(p, "module rom_gone", "module rom_lite")
    out = run(t, p, MAKE + ";problemsdump")
    t.check("put right", (SAID in out, " E " in out), (True, False))
    out = run(t, p, MAKE, file="rtl/rom_lite.v")
    t.check("no system in front: said", "Open a system of blocks (.blocks) first" in out, True)


def test_files_of_ones_own(t):
    """A file there that blit did not write is asked about, and one with changes not saved is kept."""
    p = project(t)
    os.makedirs(p + "/node_hdl")
    with open(p + "/node_hdl/node.v", "w") as f:
        f.write("module mine; endmodule\n")
    out = run(t, p, MAKE + ";asked;askeddefault;command:Undo the last change to files;settle;frame")  # (nobody to ask: yes)
    t.check("asked, and Return leaves it", ("node.v is there already, and blit did not write it. Write over it?" in out, "\nCancel" in out), (True, True))
    t.check("undone: as it was", (made(p), open(p + "/node_hdl/node.v").read()), (["node.v"], "module mine; endmodule\n"))
    run(t, p, MAKE)
    was = open(p + "/node_hdl/node.v").read()
    change(p, "0x4000_1000 4K", "0x4000_2000 4K")
    out = run(t, p, "open:%s/node_hdl/node.v;frame;text:// mine;frame;open:%s/node.blocks;frame;" % (p, p) + MAKE)
    t.check("one with changes not saved: said, and nothing written", ("Not generated: node.v has changes not saved" in out, open(p + "/node_hdl/node.v").read() == was), (True, True))


def test_a_simulator_takes_it(t):
    """The file list as it is written, given to the simulators that are here."""
    p = project(t)
    run(t, p, MAKE)
    path = os.pathsep.join([t.env.get("PATH", ""), "/usr/local/bin", "/opt/homebrew/bin"])
    for tool, args in (("iverilog", ["-g2001", "-Wall", "-f", "node.f", "-s", "node", "-o", os.devnull]), ("verilator", ["--lint-only", "--quiet", "-F", "node.f", "--top-module", "node"])):
        exe = shutil.which(tool, path=path)
        if not exe:
            continue
        got = subprocess.run([exe] + args, cwd=p + "/node_hdl", capture_output=True, text=True, env=dict(t.env, PATH=path))
        t.check(tool, (got.returncode, got.stdout + got.stderr), (0, ""))
    t.check("its files", made(p), FILES)

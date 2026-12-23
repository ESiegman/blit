"""An FPGA design's utilization by module, and by commit (src/editor/moduleuse.*,
fpgahistory.*, sourcestate.*, src/app/appfpgause.cpp, appfpgakeep.cpp): "Show
utilization by module" reads what the last build wrote (yosys's netlist or stat,
Vivado's report_utilization -hierarchical) into a tree and a treemap of LUTs,
registers, block RAM and DSPs, set against another build where asked; "Show
utilization and timing by commit" follows every build kept over the project's
commits, and names the commit, and the modules, that made each number worse.

A small design in a git repository is built by tasks as its sources change, a
regression planted in one commit. The tools are stand-ins (written below) that
count what the sources in front of them say and write it as yosys's write_json
and Vivado's reports do; no real yosys or Vivado is run (the unit tests read
the real yosys's files: tests/moduleuse).
"""

import json
import os
import re
import subprocess

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = %s\nblit.opt.editor.modal = false\n"

# What each module uses, from its source: "// uses LUT 40 FF 16".
COUNT = r'''
import json, os, re, sys

def design():
    mods = {}
    for f in sorted(os.listdir("src")):
        text = open("src/" + f).read()
        for m in re.finditer(r"^module (\w+)(.*?)^endmodule", text, re.M | re.S):
            uses = {k: int(v) for line in re.findall(r"// uses (.*)", m[2]) for k, v in re.findall(r"(\w+) (\d+)", line)}
            line = text[:m.start()].count("\n") + 1
            mods[m[1]] = {"uses": uses, "holds": re.findall(r"^  (\w+) (u_\w+)", m[2], re.M), "src": "src/%s:%d.1-%d.10" % (f, line, line + m[0].count("\n"))}
    return mods
'''

YOSYS = "#!/usr/bin/env python3" + COUNT + r'''
CELL = {"LUT": "SB_LUT4", "FF": "SB_DFF", "BRAM": "SB_RAM40_4K", "DSP": "SB_MAC16"}
out = {"creator": "Yosys 0.66 (a stand-in)", "modules": {}}
for name, m in design().items():
    cells = {}
    for kind, n in m["uses"].items():
        for i in range(n):
            cells["%s_%d" % (kind, i)] = {"hide_name": 0, "type": CELL[kind], "parameters": {}, "attributes": {}, "connections": {}}
    for kind, inst in m["holds"]:
        cells[inst] = {"hide_name": 0, "type": kind, "parameters": {}, "attributes": {"src": m["src"]}, "connections": {}}
    out["modules"][name] = {"attributes": dict({"src": m["src"]}, **({"top": "1"} if name == "top" else {})), "ports": {}, "cells": cells, "netnames": {}}
os.makedirs("build", exist_ok=True)
open("build/top.json", "w").write(json.dumps(out))
print("End of script.")
'''

VIVADO = "#!/usr/bin/env python3" + COUNT + r'''
mods = design()
rows = []
def total(kind):
    n = dict(mods[kind]["uses"])
    for k, _ in mods[kind]["holds"]:
        for u, v in total(k).items():
            n[u] = n.get(u, 0) + v
    return n
def row(name, kind, n, depth):
    rows.append("| %s | %s | %d | %d | 0 | 0 | %d | %d | 0 | %d |" % ("  " * depth + name, kind, n.get("LUT", 0), n.get("LUT", 0), n.get("FF", 0), n.get("BRAM", 0), n.get("DSP", 0)))
def walk(name, kind, depth):
    row(name, "(top)" if not depth else kind, total(kind), depth)
    if mods[kind]["holds"]:
        row("(%s)" % name, "(top)" if not depth else kind, mods[kind]["uses"], depth + 1)
    for k, inst in mods[kind]["holds"]:
        walk(inst, k, depth + 1)
walk("top", "top", 0)
os.makedirs("build", exist_ok=True)
rule = "+--+--+--+--+--+--+--+--+--+--+"
open("build/hierarchy.rpt", "w").write("""Copyright 1986-2026 Xilinx, Inc. All Rights Reserved.
------------------------------------------------------
| Tool Version : Vivado v.2026.2 (a stand-in)
| Command      : report_utilization -hierarchical -file build/hierarchy.rpt
| Design       : top
| Device       : xc7a35tcpg236-1
| Design State : Routed
------------------------------------------------------

Utilization Design Information

1. Utilization by Hierarchy
---------------------------

%s
| Instance | Module | Total LUTs | Logic LUTs | LUTRAMs | SRLs | FFs | RAMB36 | RAMB18 | DSP Blocks |
%s
%s
%s
""" % (rule, rule, "\n".join(rows), rule))
timing = open(os.environ["REPORTS"] + "/timing.rpt").read()
open("build/timing.rpt", "w").write(timing.replace("7.416", "%.3f" % (9 - total("top")["LUT"] / 100)))
'''

SOURCES = {
    "top.v": "module top(input clk);\n  // uses LUT 12 FF 9\n  fir u_fir(clk);\n  buffer u_buf(clk);\nendmodule\n",
    "fir.v": "module fir(input clk);\n  // uses LUT 16 DSP 1\n  mac u_mac0(clk);\n  mac u_mac1(clk);\nendmodule\n",
    "mac.v": "module mac(input clk);\n  // uses LUT 90 FF 16\nendmodule\n",
    "buffer.v": "module buffer(input clk);\n  // uses LUT 20 FF 27 BRAM 2\nendmodule\n",
}


CLOCK = [0]  # (the last commit's time: an hour between them)


def git(t, *args):
    CLOCK[0] += 3600
    when = "%d +0000" % CLOCK[0]
    env = dict(t.env, GIT_CONFIG_GLOBAL="/dev/null", GIT_CONFIG_NOSYSTEM="1", GIT_AUTHOR_NAME="Ada", GIT_AUTHOR_EMAIL="ada@example.invalid", GIT_COMMITTER_NAME="Ada",
               GIT_COMMITTER_EMAIL="ada@example.invalid", GIT_AUTHOR_DATE=when, GIT_COMMITTER_DATE=when)
    return subprocess.run(["git", "-C", t.path("proj")] + list(args), env=env, capture_output=True, text=True, check=True).stdout.strip()


def commit(t, subject):
    git(t, "add", "-A")
    git(t, "commit", "-qm", subject)
    return git(t, "rev-parse", "HEAD")


def setup(t, tool, source, repo=True):
    CLOCK[0] = 1766052000
    t.init(INIT % "false")
    t.env["HOME"] = t.path("home")
    t.env["REPORTS"] = os.path.join(t.here, "reports")
    os.makedirs(t.path("home"), exist_ok=True)
    t.write("tools/" + tool, source, 0o755)
    for name, text in SOURCES.items():
        t.write("proj/src/" + name, text)
    t.write("proj/README.md", "A filter.\n")
    t.write("proj/.gitignore", "build/\n")
    t.write("proj/.blit/tasks.json", json.dumps({"tasks": [{"label": "Build", "command": "../tools/%s build.ys" % tool}]}))
    if repo:
        git(t, "init", "-q", "-b", "main")


def run(t, script, *files, where="proj"):
    p = t.path(where)
    out = t.once("workdir:%s;buildsettle;%s" % (p, script), *files, size="1500x900", cwd=p)
    return [l.replace(t.dir, "@") for l in out if not l.startswith(("[", "blit: "))]


def build(t):
    return run(t, "buildrun:Build;buildwait;usewait")


def edit(t, name, was, now):
    p = t.path("proj/src/" + name)
    text = open(p).read()
    assert was in text
    open(p, "w").write(text.replace(was, now))


def named(text, commits):
    """The commits' hashes by their subjects."""
    for h, subject in commits.items():
        text = text.replace(h[:8], "<" + subject + ">")
    return text


def grown(t):
    """The design built at each commit, a regression planted in the third."""
    names = {}
    names[commit(t, "Start")] = "Start"
    build(t)
    t.write("proj/README.md", "A filter, described.\n")
    names[commit(t, "Describe it")] = "Describe it"
    build(t)
    edit(t, "mac.v", "LUT 90", "LUT 150")
    build(t)  # (built before it is committed, as is usual)
    names[commit(t, "Widen the MAC")] = "Widen the MAC"
    edit(t, "buffer.v", "FF 27", "FF 28")
    names[commit(t, "Register the buffer's output")] = "Register the buffer's output"
    build(t)
    return names


def follow(t, timing):
    names = grown(t)
    out = run(t, "command:Show utilization and timing by commit;usewait;frame;usetrenddump;tabsdump;key:Return;usewait;frame;usedump;usemapdump;tabsdump")
    trend, tabs, modules, treemap, last = out[-5:]
    lines = [re.sub(r" +", " ", l).strip() for l in named(trend, names).split("|")]
    t.check("each commit's build in the Trend tab", lines[0], "Build 4 commits built")
    at = lines.index("What made it worse")
    t.check("the planted regression is traced to its commit", lines[at + 1], "LUT 228 → 348 +120 (+52.6%) by <Widen the MAC> Widen the MAC Ada, 2025-12-18")
    t.check("and to the modules that grew", lines[at + 2], "grew: u_fir/u_mac0 (mac) +60, u_fir/u_mac1 (mac) +60")
    if timing:
        t.check("the slack it cost, traced to the same commit", lines[at + 3], "WNS +6.720 ns → +5.520 ns −1.200 by <Widen the MAC> Widen the MAC Ada, 2025-12-18")
    table = [l for l in lines if l.startswith("<")]
    t.check("the commits, the newest first", [re.match(r"<(.*?)>", l)[1] for l in table], ["Register the buffer's output", "Widen the MAC", "Describe it", "Start"])
    t.check("its graphs in a tab behind it", tabs.endswith("Trend | Trend graph"), True)
    lines = [re.sub(r" +", " ", l).strip() for l in named(modules, names).split("|")]
    t.check("Enter on it: that commit's modules, against those before it", lines[1].split(" · ")[1], "set against Build at <Describe it> Describe it")
    t.check("what grew", lines[2], "LUT grew in: u_fir/u_mac0 (mac) +60, u_fir/u_mac1 (mac) +60")
    rows = {l.split(" ")[0] if l[0] not in "▾▸" else l.split(" ")[1]: l for l in lines[5:] if l}
    t.check("a module that grew: its LUTs, by how many, its share", rows.get("u_mac0", "")[:28], "u_mac0 mac 150 +60 43.1% 16 ")
    t.check("one that did not", re.sub(r" +", " ", rows.get("u_buf", ""))[:22], "u_buf buffer 20 5.7% 2")
    t.check("the treemap: what grew, and by how much", ">u_mac0 150 +60" in treemap and "u_buf 20" in treemap, True)
    t.check("in a tab behind the tree", "Utilization | Utilization map" in last, True)
    return names


def test_yosys(t):
    setup(t, "yosys", YOSYS)
    names = follow(t, timing=False)
    out = run(t, "command:Show utilization by module;usewait;frame;usedump;usemapdump;key:r;usewait;frame;usedump;usemapdump")
    lines = out[-4].split("|")
    t.check("the last build's modules", lines[0], "top  LUT 348  FF 69  BRAM 2  DSP 1")
    t.check("where they were read", named(lines[1], names), "from Build at <Register the buffer's output> Register the buffer's output (yosys)")
    t.check("the treemap: the top's modules, and what is in them", out[-3], "top  348 LUT | u_fir 316 | >u_mac0 150 | >u_mac1 150 | >(itself) 16 | u_buf 20 | (itself) 12")
    t.check("r: the registers instead", out[-1].split(" | ")[0], "top  69 FF")
    # Enter on a module with none in it: its source; and o on one with some.
    out = run(t, "command:Show utilization by module;usewait;frame;key:/;frame;text:mac1;key:Return;frame;key:Down;key:Down;usedump;key:Return;frame;tabsdump")
    t.check("filtered: the module, and what it is in", [l.split()[1 if l.split()[0] in "▾▸" else 0] for l in out[-2].split("|")[4:] if l], ["top", "u_fir", "u_mac1"])
    t.check("Enter on a module: its source", "mac.v" in out[-1], True)
    # Commits between two builds: any of them, but only one of the three changed the design.
    t.write("proj/README.md", "More words.\n")
    names[commit(t, "More words")] = "More words"
    edit(t, "buffer.v", "BRAM 2", "BRAM 6")
    names[commit(t, "Deepen the buffer")] = "Deepen the buffer"
    t.write("proj/README.md", "Last words.\n")
    names[commit(t, "Last words")] = "Last words"
    build(t)
    out = named(run(t, "command:Show utilization and timing by commit;usewait;frame;usetrenddump")[-1], names)
    t.check("commits not built between: the one that changed the design", "BRAM  2 → 6  +4 (+200.0%)  by <Deepen the buffer> Deepen the buffer" in out and "the only one of the 3 since <Register the buffer's output> that changed the design" in out, True)
    # Set against a build chosen.
    out = run(t, "command:Show utilization by module;usewait;frame;command:Compare utilization by module with…;usewait;frame;text:Start;key:Return;usewait;frame;usedump")
    t.check("set against a build chosen from those kept", named(out[-1].split("|")[1], names).endswith("set against Build at <Start> Start"), True)


def test_vivado(t):
    # (No Vivado in the tests: a stand-in that writes its report's documented layout.)
    setup(t, "vivado", VIVADO)
    names = follow(t, timing=True)
    out = run(t, "command:Show utilization by module;usewait;frame;usedump")
    t.check("the last build's modules", out[-1].split("|")[0], "top  LUT 348  FF 69  BRAM 2  DSP 1")
    t.check("the stage they were counted at", named(out[-1].split("|")[1], names), "from Build at <Register the buffer's output> Register the buffer's output (Vivado, Routed)")
    t.init(INIT % "true")
    out = named(run(t, "command:Show utilization and timing by commit;usewait;frame;gitwait;key:o;gitwait;frame;tabsdump;dump")[-2], names)
    t.check("o in the Trend tab: the commit itself", "Commit <Widen the MAC>" in out, True)
    # Vivado's report in front, and one set against it that is a file.
    old = open(t.path("proj/build/hierarchy.rpt")).read()
    t.write("proj/old.rpt", old.replace("| 28 |", "| 20 |"))
    out = run(t, "command:Show utilization by module;usewait;frame;usedump", t.path("proj/old.rpt"))
    t.check("a report in front: its own", out[-1].split("|")[1], "from old.rpt (Vivado, Routed)")


def test_without(t):
    setup(t, "yosys", YOSYS, repo=False)
    out = run(t, "command:Show utilization by module;usewait;frame;toastdump")
    t.check("nothing built: what to run is named", "yosys's stat or write_json, Vivado's report_utilization -hierarchical" in out[-1], True)
    out = run(t, "command:Show utilization and timing by commit;usewait;frame;toastdump")
    t.check("no build kept: said", "No FPGA build kept yet" in out[-1], True)
    build(t)
    out = run(t, "command:Show utilization by module;usewait;frame;usedump;command:Show utilization and timing by commit;usewait;frame;toastdump")
    t.check("in no repository: the modules all the same", out[-2].split("|")[0], "top  LUT 228  FF 68  BRAM 2  DSP 1")
    t.check("and why there is no trend", "the project is in no git repository here" in out[-1], True)
    # A netlist made outside blit, by make in a terminal.
    t.write("other/out/top.json", open(t.path("proj/build/top.json")).read())
    out = run(t, "command:Show utilization by module;usewait;frame;usedump", where="other")
    t.check("a netlist blit did not have made", out[-1].split("|")[1], "from out/top.json (yosys)")

"""Debugging, end to end: tests/debug/count.c built with -g, breakpoints,
stepping, continuing, the program's output, an expression evaluated,
stopping; here, and on "another machine" through tests/fake-ssh.sh.
Skipped where there is no debugger (lldb-dap on a Mac, gdb 14 or later
or lldb-dap elsewhere).
"""

import glob
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import zipfile

import chained
import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def mac():
    return sys.platform == "darwin"


def has_debugger():
    if mac():
        if subprocess.run(["xcrun", "--find", "lldb-dap"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0:
            return True
        return os.access("/Applications/Xcode.app/Contents/Developer/usr/bin/lldb-dap", os.X_OK)
    return bool(shutil.which("gdb") or shutil.which("lldb-dap"))


def native():
    """The debugger blit takes here: lldb-dap wherever there is one, else gdb."""
    return "lldb" if mac() or shutil.which("lldb-dap") or shutil.which("lldb-vscode") else "gdb"


def build(cwd, *cmd):
    subprocess.run(list(cmd), cwd=cwd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def setup(t):
    """here/ and there/ (the other machine's folder), count built in each."""
    if not has_debugger():
        t.skip("no lldb-dap" if mac() else "no debugger")
    for d in ("here", "there"):
        os.makedirs(t.path(d), exist_ok=True)
        shutil.copy(os.path.join(t.here, "debug", "count.c"), t.path(d))
        build(t.path(d), "cc", "-g", "-O0", "-o", "count", "count.c")
    t.init(INIT)
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")})


def here(t, name, *cmd):
    """tests/debug/NAME copied to here/, and built there by cmd (if given)."""
    shutil.copy(os.path.join(t.here, "debug", name), t.path("here"))
    if cmd:
        build(t.path("here"), *cmd)


def sort_vars(s):
    """The variables of a stop in the order of their names: gdb lists a
    block's own before the function's, lldb the other way round."""

    def record(r):
        parts = r.split("; ")
        for i, p in enumerate(parts):
            if p.startswith("vars: "):
                parts[i] = "vars:" + "".join(" " + w for w in sorted(p[6:].split()))
        return "; ".join(parts)

    return " ;; ".join(record(r) for r in s.split(" ;; ")) if s else s


def system_frames(s):
    """What called main is the system's, where the debugger shows it: macOS's
    loader's start; on Linux, glibc's start code, which lldb names
    ___lldb_unnamed_symbol_N, glibc having no symbol for it."""
    return re.sub(r"(main@[0-9]+) (start|___lldb_unnamed_symbol_[0-9a-f]+)(@[0-9]+)?", r"\1", s)


def rows_unplaced(s):
    """A treedump's rows without where they are down the window (the frame's to say), in a line of " ;; " parts."""
    return " ;; ".join(re.sub(r"@[0-9]+", "", p) if p.startswith("tree:") else p for p in s.split(" ;; "))


def check(t, what, got, want):
    # (The status bar's icon beside another machine is the font's, where it has
    # one; and it says "no colours" where the C grammar is not installed.)
    got = sort_vars(system_frames(rows_unplaced(got.replace("⇄ ", "").replace(" (no colours)", ""))))
    t.check(what, got, sort_vars(rows_unplaced(want)))


def run(t, script, file=None, env=None):
    """The lines the script printed, the test's folder written @, joined by " ;; "."""
    out = t.once(script, file or t.path("here/count.c"), size="1600x900", env=env)
    return " ;; ".join(l.replace(t.dir, "@") for l in out)


def sub(pattern, repl, s, count=1):
    """sed's s/// (count=0: with g)."""
    return re.sub(pattern, repl, s, count=count)


def no_start(s, count=1):
    """(macOS's loader's frame after main's, whose line is its own.)"""
    return sub(r" start(@[0-9]*)?;", ";", s, count)


def program(t):
    return "debug:program=" + t.path("here/count")


def box(t, rel=""):
    return "ssh://box" + t.path("there") + rel


def adapters():
    """The debuggers to try a test with: the one blit takes, and gdb as well where that is lldb-dap and gdb is here too."""
    return [""] + (["debug:adapter=gdb;"] if native() == "lldb" and not mac() and shutil.which("gdb") else [])


RING_VIEW = """blit.debug.view("ring", function(v)
  local rows = {}
  local data = v.fields.data.members
  local head, count = tonumber(v.fields.head.value), tonumber(v.fields.count.value)
  for i = 0, count - 1 do
    rows[#rows + 1] = {i, data[(head + i) % #data + 1].value}
  end
  return {kind = "table", columns = {"#", "value"}, rows = rows}
end)
"""


def test_a_value_in_its_own_view(t):
    # A ring buffer at the cursor shown by the view a script gives its type
    # (in the order it is read, from its head); a type with none, as a tree.
    setup(t)
    here(t, "links.c", "cc", "-g", "-O0", "-o", "links", "links.c")
    t.init(INIT + RING_VIEW)
    for a in adapters():
        P = a + "debug:program=" + t.path("here/links") + ";break:23;key:F5;debugwait:stopped;key:cmd+P;text::22:17;key:Return;"
        out = t.once(P + "command:Show the value at the cursor in its own view;messagewait:r: ;mdwait;docdump:30", t.path("here/links.c"), size="1600x900")
        t.check(a + "said", [l for l in out if l.startswith("blit: r:")], ["blit: r: 3 rows"])
        t.check(a + "its rows, from its head", [l.strip() for l in out if l.strip().startswith("| ") and "---" not in l], ["| \\# | value |", "| 0 | 30 |", "| 1 | 40 |", "| 2 | 10 |"])
        out = t.once(a + "debug:program=" + t.path("here/links") + ";break:23;key:F5;debugwait:stopped;key:cmd+P;text::19:48;key:Return;"
                     "command:Show the value at the cursor in its own view;messagewait:a: ;mdwait;docdump:30", t.path("here/links.c"), size="1600x900")
        t.check(a + "said", [l for l in out if l.startswith("blit: a:")], ["blit: a: no view given its type (node), shown as a tree"])
        # (Each member by its name, one already shown left closed: a's next's
        # next is c, whose prev is b, shown; b's prev is a.)
        members = [re.sub(r"^- \*\*([^*]*)\*\*.*?( \(shown already\))?$", r"\1\2", l.strip()) for l in out if l.strip().startswith("- **")]
        t.check(a + "its members", members, ["a", "value", "next", "value", "next", "value", "next", "prev (shown already)", "prev (shown already)", "prev"])


def test_a_view_with_strict_rows(t):
    # Rows by column whose metatable raises for a field they have not: the
    # field is empty, and blit goes on.
    setup(t)
    here(t, "links.c", "cc", "-g", "-O0", "-o", "links", "links.c")
    t.init(INIT + """blit.debug.view("ring", function(v)
  local strict = {__index = function(_, k) error("no field " .. k) end}
  return {kind = "table", columns = {"a", "b"}, rows = {setmetatable({a = "x"}, strict)}}
end)
""")
    out = t.once("debug:program=" + t.path("here/links") + ";break:23;key:F5;debugwait:stopped;key:cmd+P;text::22:17;key:Return;"
                 "command:Show the value at the cursor in its own view;messagewait:r: ;mdwait;docdump:30", t.path("here/links.c"), size="1600x900")
    t.check("said, and shown", ([l for l in out if l.startswith("blit: r:")], [l.strip() for l in out if l.strip().startswith("| x")]), (["blit: r: 1 row"], ["| x |  |"]))


def test_a_plot_with_commas_in_its_names(t):
    # A view's plot goes through a CSV file: a name and a value with a comma
    # or a quote in it are one field each, so nothing moves a column along.
    setup(t)
    here(t, "links.c", "cc", "-g", "-O0", "-o", "links", "links.c")
    t.init(INIT + """blit.debug.view("ring", function(v)
  return {kind = "plot", columns = {'place, "from" its head', "value"}, rows = {{"0,5", 30}, {"1", 40}}}
end)
""")
    t.once("debug:program=" + t.path("here/links") + ";break:23;key:F5;debugwait:stopped;key:cmd+P;text::22:17;key:Return;"
           "command:Show the value at the cursor in its own view;messagewait:r: ;tablewait;frame", t.path("here/links.c"), size="1600x900")
    written = [os.path.join(d, f) for d, _, fs in os.walk(t.dir) for f in fs if f == "view-r.csv"]
    t.check("the file it is plotted from", [read(f) for f in written], ['"place, ""from"" its head",value\n"0,5",30\n1,40\n'])


def test_a_view_of_its_own_with_the_scripts_debugged(t):
    # blit's own scripts debugged beside the program: a breakpoint in the
    # view does not stop there (the debugger is showing what it gives), and
    # the debug console says why.
    setup(t)
    here(t, "links.c", "cc", "-g", "-O0", "-o", "links", "links.c")
    t.init(INIT + RING_VIEW)
    line = (INIT + RING_VIEW)[: (INIT + RING_VIEW).index("  return {")].count("\n") + 1
    P = "debug:program=" + t.path("here/links") + ";break:23;key:F5;debugwait:stopped;open:" + t.env["BLIT_INIT"] + ";break:%d;" % line
    P += "command:Debug init.lua and the plugins;debugwait:answers;debugdump;debugpanel;debugpick:sessions:2;debugwait:stopped;open:" + t.path("here/links.c") + ";key:cmd+P;text::22:17;key:Return;"
    out = t.once(P + "command:Show the value at the cursor in its own view;messagewait:r: ;mdwait;debugpanel;debugpick:sessions:2;debugdump", t.path("here/links.c"), size="1600x900")
    t.check("both at once", [l for l in out if l.startswith("sessions: ")][0], "sessions: *blit's scripts running, links stopped; running")
    t.check("shown as ever", [l for l in out if l.startswith("blit: r:")], ["blit: r: 3 rows"])
    t.check("and why it did not stop", out[-1].partition("; output: ")[2], "not stopped at init.lua:%d: blit was in the middle of showing what it gives, and cannot wait there" % line)

def test_a_linked_list_as_a_graph(t):
    # A list's nodes, each once, and the links between them (forward and back).
    setup(t)
    here(t, "links.c", "cc", "-g", "-O0", "-o", "links", "links.c")
    for a in adapters():
        P = a + "debug:program=" + t.path("here/links") + ";break:23;key:F5;debugwait:stopped;key:cmd+P;text::21:18;key:Return;"
        out = t.once(P + "command:Show the value at the cursor as a graph of its links;messagewait:list: ;frame;diagramwait;diagramtab", t.path("here/links.c"), size="1600x900")
        t.check(a + "said", [l for l in out if l.startswith("blit: list:")], ["blit: list: 3 nodes, 4 links"])
        t.check(a + "in a diagram tab, painted", [l for l in out if l.startswith(("tab ", "diagram "))], ["tab Graph: list", "diagram 1 of 1", "diagram painted"])
        nodes = sorted(re.sub(r"0x[0-9a-f]+", "0x", l[2:].strip()) for l in out if re.match(r"\| +n[0-9]+\[", l))
        t.check(a + "each node, with its value", nodes, ['n0["node @ 0x<br/>value = 1<br/>prev = NULL"]', 'n1["node @ 0x<br/>value = 2"]', 'n2["node @ 0x<br/>value = 3<br/>next = NULL"]'])
        edges = sorted(l[2:].strip() for l in out if l.startswith("| ") and "-->" in l)
        t.check(a + "the links", edges, ["n0 -->|next| n1", "n1 -->|next| n2", "n1 -->|prev| n0", "n2 -->|prev| n1"])


def test_a_long_list_as_a_graph(t):
    # A list of 70: the first 60 nodes are drawn, as many as it says, and the
    # link to the next a place of its own, by its address.
    setup(t)
    here(t, "chain.c", "cc", "-g", "-O0", "-o", "chain", "chain.c")
    for a in adapters():
        out = t.once(a + "debug:program=" + t.path("here/chain") + ";break:16;key:F5;debugwait:stopped;key:cmd+P;text::14:18;key:Return;"
                     "command:Show the value at the cursor as a graph of its links;messagewait:list: ;frame;diagramwait;diagramtab", t.path("here/chain.c"), size="1600x900")
        t.check(a + "said", [l for l in out if l.startswith("blit: list:")], ["blit: list: 60 nodes, 60 links"])
        nodes = [l[2:].strip() for l in out if re.match(r"\| +n[0-9]+\[", l)]
        t.check(a + "nodes with a value, and places without", [len([n for n in nodes if "value = " in n]), [re.sub(r"0x[0-9a-f]+", "0x", n) for n in nodes if "value = " not in n]], [60, ['n60["0x"]']])


def test_a_watch_opened(t):
    # A watch with members (a struct) opened as a variable is: its members
    # under it, kept open at the next stop.
    setup(t)
    here(t, "pair.c", "cc", "-g", "-O0", "-o", "pair", "pair.c")
    P = "debug:program=" + t.path("here/pair")
    got = run(t, P + ";break:12;debugpanel;debugpick:add;text:p;key:Return;key:F5;debugwait:stopped;debugpanel;debugpick:watchopen:1;debugwait:answers;debugdump", t.path("here/pair.c"))
    got = sub(r"; output: .*", "", sub(r"p = [^[]*\[", "p = {...} [", sub(r".*; watch: ", "watch: ", got)))
    check(t, "a struct watched, opened: its members", got, "watch: p = {...} [a=3 b=4]")


def test_an_rr_replay_stepped_back(t):
    # rr (Linux): a run recorded, replayed in gdb (rr's gdb server, gdb
    # attached to it): forwards to a breakpoint, then a line back, and back
    # out of nothing further than main's start.
    if mac():
        return t.skip("rr is Linux's")
    if not shutil.which("rr"):
        return t.skip("no rr")
    setup(t)
    trace = t.path("trace")
    r = subprocess.run(["rr", "record", "-o", trace, t.path("here/count")], capture_output=True, text=True)
    if r.returncode != 0:
        return t.skip("rr cannot record here: " + ((r.stderr.strip().splitlines() or ["?"])[-1]))
    got = run(t, "break:16;rrreplay:%s;debugwait:stopped;key:F5;debugwait:stopped;debugdump;reverse:next;debugwait:stopped;debugdump" % trace)
    stops = re.findall(r"stopped \(([a-z ]+)\); stack: ([^ ;]+)", got)
    check(t, "replayed: forwards to the breakpoint, then a line back", " / ".join("%s %s" % s for s in stops[-2:]), "breakpoint main@16 / step main@15")


def test_an_rr_recording_offered_for_replay(t):
    # "Record the program with rr": once the recording ends well, replaying
    # it offered there and then (an rr here that only makes its folder).
    if mac():
        return t.skip("rr is Linux's")
    setup(t)
    t.write("bin/rr", '#!/bin/sh\nmkdir -p "$3"\n', 0o755)
    env = {"PATH": t.path("bin") + ":" + os.environ.get("PATH", "")}
    got = run(t, "debug:program=%s;command:Record the program with rr;messagewait:Recorded count;toastdump" % t.path("here/count"), env=env)
    t.check("recorded: Replay offered", "Recorded count with rr" in got and "Replay" in got, True)


def test_the_projects_own_debugger_commands(t):
    # The project's .lldbinit (lldb-dap's initCommands) or .gdbinit (gdb's,
    # before the program runs): a breakpoint of its own, stopped at.
    setup(t)
    t.write("here/.lldbinit", "# the project's\nbreakpoint set --file count.c --line 8\n")
    t.write("here/.gdbinit", "# the project's\nbreak count.c:8\n")
    got = run(t, "workdir:%s;%s;key:F5;debugwait:stopped;debugdump" % (t.path("here"), program(t)))
    got = sub(r"; vars: .*", "", sub(r".* ;; stopped", "stopped", got))
    check(t, "a breakpoint the project's file set", got, "stopped (breakpoint); stack: square@8 main@15")


def test_an_untrusted_projects_debugger_commands(t):
    # In a folder not trusted, F5 asks first, with all of what its files give
    # the debugger; what a box cannot show whole is not offered there.
    setup(t)
    untrusted = {"BLIT_TRUST_PROJECTS": None}
    f5 = "workdir:%s;%s;key:F5;asked;toastdump" % (t.path("here"), program(t))
    t.write("here/.gdbinit", "\n" * 300 + "break count.c:8\n")
    got = run(t, f5, env=untrusted)
    t.check("a long one: no question about a part of it", "nothing asked" in got, True)
    t.check("said so, and where to read it", "Its .gdbinit gives the debugger commands, which a box cannot show in full: left out" in got and "Open .gdbinit" in got or got, True)
    t.write("here/.gdbinit", "# the project's\nbreak count.c:8\n")
    t.write("here/.lldbinit", "# the project's\nbreakpoint set --file count.c --line 8\n")
    got = run(t, f5, env=untrusted)  # (nobody there to ask: taken as a yes, and trusted from then on)
    t.check("both files, whole", "Its .gdbinit and .lldbinit give the debugger these commands" in got and "break count.c:8" in got and "breakpoint set --file count.c --line 8" in got or got, True)


def test_a_folder_with_a_space(t):
    # (gdb up to 15 takes the program's path apart at its spaces.)
    setup(t)
    os.makedirs(t.path("here/two words"))
    shutil.copy2(t.path("here/count"), t.path("here/two words/count"))
    if os.path.isdir(t.path("here/count.dSYM")):  # (a Mac's: the program's debug information, looked for beside it)
        shutil.copytree(t.path("here/count.dSYM"), t.path("here/two words/count.dSYM"))
    for a in adapters():
        got = run(t, a + "debug:program=" + t.path("here/two words/count") + ";break:8;key:F5;debugwait:stopped;debugdump")
        check(t, a + "stopped at a breakpoint set before it ran", sub(r"; vars: .*", "", sub(r".* ;; stopped", "stopped", got)), "stopped (breakpoint); stack: square@8 main@15")


def test_breakpoints_stepping_stopping(t):
    setup(t)
    P = program(t)
    got = run(t, P + ";break:8;key:F5;debugwait:stopped;debugdump;frame;statusdump")
    check(t, "a breakpoint: stopped there, the stack and the variables, and its line in front", got, "stopped (breakpoint); stack: square@8 main@15; vars: x=1 y=1 ;; count.c | Ln 8, Col 1 Spaces: 4 LF C")
    got = run(t, P + ";break:8;key:F5;debugwait:stopped;key:F10;debugwait:stopped;debugdump")
    # (gdb stops at the function's closing brace on its way out, and from there
    # in the caller once the line that called it is done; lldb in the caller, in
    # the middle of that line: the Mac's at once, Linux's lldb 23 from the
    # closing brace, as gdb.)
    back = "stopped (step); stack: main@15; vars: total=0 i=1"
    if "stack: square@9 " in got:
        got = run(t, P + ";break:8;key:F5;debugwait:stopped;key:F10;debugwait:stopped;key:F10;debugwait:stopped;debugdump")
        if native() == "gdb":
            back = "stopped (step); stack: main@16; vars: total=1 i=1"
    got = sub(r" start(@[0-9]*)?;", ";", sub(r" start(@[0-9]*)?$", "", got))  # (macOS's loader's frame, whose line is its own)
    check(t, "F10 steps over (back out to the caller)", got, back)
    got = run(t, P + ";break:8;key:F5;debugwait:stopped;key:F5;debugwait:stopped;debugdump")
    check(t, "F5 goes on to the next stop; what the program printed is there", got, "stopped (breakpoint); stack: square@8 main@15; vars: x=2 y=4; output: i=1 total=1")
    got = run(t, P + ";break:8;key:F5;debugwait:stopped;key:cmd+shift+y;text:x*10+y;key:Return;debugwait:stopped;debugdump")
    check(t, "an expression evaluated where it stopped", got, "blit: x*10+y = 11 ;; stopped (breakpoint); stack: square@8 main@15; vars: x=1 y=1; output: x*10+y = 11")
    got = run(t, P + ";break:8;key:F5;debugwait:stopped;key:F9;key:F5;debugwait:idle;debugdump")
    if re.match(r"idle; output: .*i=3 total=14.*exited with code 0", got):
        got = "ran to its end"
    check(t, "F9 takes the breakpoint away; F5 runs it to its end", got, "ran to its end")
    got = run(t, P + ";break:16;key:F5;debugwait:stopped;key:shift+F5;debugwait:idle;debugdump")
    check(t, "Shift+F5 stops it", got, "idle")
    got = run(t, "debug:program=%s;key:F5;debugwait:idle;debugdump" % t.path("here/no-such"))
    if got.startswith("idle error: cannot launch it"):
        got = "it says why"
    check(t, "a program that is not there", got, "it says why")


def test_why_did_this_open(t):
    # What the debugger opens as it stops: the Debug tab, the file it stopped in.
    setup(t)
    t.write("here/other.txt", "text\n")
    start = "workdir:" + t.path("here") + ";" + program(t) + ";open:" + t.path("here/count.c") + ";break:8;key:cmd+w;frame;"
    got = run(t, start + "key:F5;debugwait:stopped;frame;openwhy", t.path("here/other.txt"))
    t.check("the file it stopped in", 'The tab "count.c" opened just now: the debugger stopped there, or showed what it had to say.' in got, True)
    t.check("the Debug tab, by the command that started it", 'The side panel\'s Debug tab opened just now: you ran the command "Start or continue debugging" with F5.' in got, True)
    got = run(t, start + "lua:blit.run('Start or continue debugging');debugwait:stopped;frame;openwhy", t.path("here/other.txt"))
    t.check("started by a script: the panel says so, the file is still the debugger's", ("Debug tab opened just now: Lua you ran opened it" in got, "the debugger stopped there" in got), (True, True))


def test_from_breakpoint_to_breakpoint(t):
    # The next and the previous breakpoint of the file in front, round its ends.
    setup(t)

    def places(breaks, how):
        go = {"n": "Go to the next breakpoint", "p": "Go to the previous breakpoint"}
        out = t.once("workdir:" + t.path("here") + "".join(";break:%d" % b for b in breaks) + ";" + goto(1) + "frame" + "".join(";command:%s;frame;vimdump" % go[h] for h in how), t.path("here/count.c"), size="1600x900")
        return " ".join(l.split(" | ")[2] for l in out if not l.startswith("blit: ")), [l[len("blit: "):] for l in out if l.startswith("blit: ")]

    at, said = places((8, 16, 12), "nnnn")
    t.check("the next, and the first after the last", at, "8:1 12:1 16:1 8:1")
    t.check("which each is", said, ["Breakpoint 1 of 3", "Breakpoint 2 of 3", "Breakpoint 3 of 3", "Breakpoint 1 of 3, from the top"])
    at, said = places((8, 16), "ppp")
    t.check("the one before", at, "16:1 8:1 16:1")
    t.check("which that is", said, ["Breakpoint 2 of 2, from the end", "Breakpoint 1 of 2", "Breakpoint 2 of 2, from the end"])
    t.check("one alone, and on it", places((8,), "nn"), ("8:1 8:1", ["Breakpoint 1 of 1", "The only breakpoint in this file"]))
    t.check("none", places((), "n")[1], ["No breakpoint in this file"])


def test_breakpoints_that_wait(t):
    # Breakpoints that wait for something: Shift+F9 asks for a condition, a
    # hit count and a message to log (each left empty: none).
    setup(t)
    P = program(t)
    got = run(t, P + ";breakif:8;text:x == 2;key:Return;key:Return;key:Return;key:F5;debugwait:stopped;debugdump")
    check(t, "a condition: it stops only where it holds", got, "stopped (breakpoint); stack: square@8 main@15; vars: x=2 y=4; output: i=1 total=1")
    got = run(t, P + ";breakif:8;key:Return;text:3;key:Return;key:Return;debugbreaks;key:F5;debugwait:stopped;debugdump")
    check(t, "a hit count: it stops the third time there", got, "count.c:8 hit 3 ;; stopped (breakpoint); stack: square@8 main@15; vars: x=3 y=9; output: i=1 total=1 | i=2 total=5")
    got = run(t, P + ";break:8;break:16;debugpanel;debugpick:breaks:2;debugpanel;key:shift+F9;text:i == 2;key:Return;key:Return;key:Return;debugpick:breaks:1;debugpanel;key:Delete;debugbreaks;key:F5;debugwait:stopped;debugdump")
    got = sub(r"main@16 [^;]*;", "main@16;", got)
    check(t, "and from the Debug tab, the one chosen there", got, "count.c:16 if i == 2 ;; stopped (breakpoint); stack: main@16; vars: total=5 i=2; output: i=1 total=1")


def test_watched_expressions(t):
    # Expressions watched in the Debug tab, evaluated at each stop; changed, and taken away.
    setup(t)
    P = program(t)
    W = "debugpanel;debugpick:add;text:x * 100;key:Return;debugpick:add;text:nope;key:Return"
    got = run(t, P + ";break:8;" + W + ";key:F5;debugwait:stopped;key:F5;debugwait:stopped;debugdump")
    got = sub(r"nope \([^)]*\)", "nope (why)", got)
    check(t, "expressions watched, at each stop (and why one cannot be)", got, "stopped (breakpoint); stack: square@8 main@15; vars: x=2 y=4; watch: x * 100 = 200 | nope (why); output: i=1 total=1")
    bs = ";".join(["key:Backspace"] * 7)
    got = run(t, P + ";break:8;" + W + ";key:F5;debugwait:stopped;debugpick:watch:1;" + bs + ";text:y + 1;key:Return;debugpick:watch:2;key:Escape;debugpanel;key:Delete;debugwait:stopped;debugdump")
    check(t, "one changed, one taken away", got, "stopped (breakpoint); stack: square@8 main@15; vars: x=1 y=1; watch: y + 1 = 2")


def test_every_thread(t):
    # Every thread: the stack of each, chosen from the list in the Debug tab.
    setup(t)
    here(t, "threads.c", "cc", "-g", "-O0", "-pthread", "-o", "threads", "threads.c")
    got = run(t, "debug:program=%s;break:22;key:F5;debugwait:stopped;debugdump;debugpanel;debugpick:threads:2;debugwait:stopped;debugdump" % t.path("here/threads"), t.path("here/threads.c"))
    # (what called main: the system's; where the thread is, in hex (lldb: and
    # what it points at summed up) or, from gdb, a number)
    got = sub(r"main@22 [^;]*;", "main@22;", got)
    got = sub(r"t=0x[0-9a-f]* \{[^}]*\}", "t=0x", got)
    got = sub(r"t=0x[0-9a-f]*", "t=0x", got)
    got = sub(r"t=[1-9][0-9]*", "t=0x", got)
    check(t, "the threads, and the second one's stack chosen", got, "stopped (breakpoint); threads: 2, #1 shown; stack: main@22; vars: t=0x ;; stopped (breakpoint); threads: 2, #2 shown; stack: wait_here@9 worker@13; vars:")


def test_a_click_in_the_gutter(t):
    # A click in the gutter's first cell (where the dot goes) sets one, and takes it away; it selects nothing.
    setup(t)
    got = run(t, "frame;breakclick:8;breakclick:15;frame;debugbreaks;breakclick:8;debugbreaks;seldump")
    check(t, "a click beside a line's number", got, "count.c:8; count.c:15 ;; count.c:15 ;; none")


def test_breakpoints_move_with_their_lines(t):
    # Breakpoints move with their lines as the file is edited (as marks do):
    # a line put above takes them down, lines taken away above take them up,
    # one whose line goes stays where the line was; undone, they go back.
    # (break:1 twice: the cursor to the first line, and no breakpoint there.)
    setup(t)
    got = run(t, "break:8;break:15;break:1;break:1;key:Return;debugbreaks;key:Down;key:Down;key:shift+Down;key:shift+Down;key:Backspace;debugbreaks;key:cmd+z;key:cmd+z;debugbreaks")
    check(t, "breakpoints follow their lines", got, "count.c:9; count.c:16 ;; count.c:7; count.c:14 ;; count.c:8; count.c:15")
    got = run(t, "lua:blit.opt.editor.modal = true;break:8;break:15;vim:ggO<Esc>;debugbreaks;vim:9Gdd;debugbreaks;vim:dk;debugbreaks")
    check(t, "with Vim's keys too", got, "count.c:9; count.c:16 ;; count.c:9; count.c:15 ;; count.c:8; count.c:13")


def test_what_the_debugger_says_of_them(t):
    # What the debugger says of them: one on a line with no code it puts on the
    # next line that has some (it is on that line from now, the move said);
    # one in a library not loaded yet it has not verified until the library is
    # loaded (said in a breakpoint event).
    # (Line 10 is between two functions. lldb puts it on line 13, gdb 14 on the
    # next line it has code for, whichever that is; gdb 18 puts it nowhere, "No
    # compiled code for line 10", and has it pending: never hit, the program
    # stopping at the next.)
    setup(t)
    got = run(t, program(t) + ";break:10;break:16;key:F5;debugwait:stopped;debugbreaks;debugdump")
    got = system_frames(sub(r"; vars: .*", "", got))
    m = re.match(r"count\.c:(\S*) moved from 10; count\.c:16 ;; stopped \(breakpoint\); stack: main@", got)
    if m:
        to = m.group(1)
        if got == "count.c:%s moved from 10; count.c:16 ;; stopped (breakpoint); stack: main@%s" % (to, to) and to.isdigit() and int(to) > 10:
            got = "moved on, and stopped there"
    elif got == "count.c:10 unverified (pending); count.c:16 ;; stopped (breakpoint); stack: main@16" and native() == "gdb":
        got = "moved on, and stopped there"
    check(t, "a breakpoint on a line with no code: moved to one with some and stopped there, or (gdb 18) said to be pending", got, "moved on, and stopped there")
    here(t, "loads.c")
    here(t, "twice.c", "cc", "-g", "-O0", "-shared", "-fPIC", "-o", "loads.so", "twice.c")
    build(t.path("here"), *(["cc", "-g", "-O0", "-o", "loads", "loads.c"] + ([] if mac() else ["-ldl"])))
    got = run(t, "debug:program=%s;break:4;open:%s;break:14;key:F5;debugwait:stopped;debugbreaks;key:F5;debugwait:stopped;debugbreaks;debugdump" % (t.path("here/loads"), t.path("here/loads.c")), t.path("here/twice.c"))
    got = sub(r" start(@[0-9]*)?$", "", sub(r"; vars: .*", "", sub(r"unverified \([^)]*\)", "unverified", got)))  # (gdb says why: it is "pending")
    check(t, "a breakpoint in a library not loaded yet: not verified until it is", got, "loads.c:14; twice.c:4 unverified ;; loads.c:14; twice.c:4 ;; stopped (breakpoint); stack: twice@4 main@16")


def test_on_another_machine(t):
    # On another machine: the debugger runs there, its source opens from there.
    setup(t)
    got = run(t, "remotewait;debug:program=%s;break:8;key:F5;debugwait:stopped;debugdump;frame;statusdump" % box(t, "/count"), box(t, "/count.c"))
    check(t, "on another machine", got, "stopped (breakpoint); stack: square@8 main@15; vars: x=1 y=1 ;; box count.c | Ln 8, Col 1 Spaces: 4 LF C")
    got = run(t, "remotewait;debug:program=%s;breakif:8;key:Return;text:2;key:Return;key:Return;debugpanel;debugpick:add;text:y - x;key:Return;key:F5;debugwait:stopped;debugdump" % box(t, "/count"), box(t, "/count.c"))
    check(t, "a hit count and a watch, there", got, "stopped (breakpoint); stack: square@8 main@15; vars: x=2 y=4; watch: y - x = 2; output: i=1 total=1")
    # A program there that writes files: once the session is over, the tree
    # lists the one it made and the open one it wrote is read again (nothing
    # watches the disk there).
    T = t.path("there")
    t.write("there/w/notes.txt", "one\n")
    t.write("there/wbin/writes.c", '#include <stdio.h>\nint main(void) {\n    FILE* f = fopen(OUT "/made.txt", "w");\n    fclose(f);\n    f = fopen(OUT "/notes.txt", "a");\n    fputs("two\\n", f);\n    fclose(f);\n    return 0;\n}\n')
    build(T + "/wbin", "cc", "-g", "-O0", '-DOUT="%s/w"' % T, "-o", "writes", "writes.c")
    got = run(t, "remotewait;key:cmd+shift+E;treewait;frame;treedump;debug:program=%s;key:F5;debugwait:idle;ranwait;remotewait;treewait;frame;treedump;lsptext;statusdump" % box(t, "/wbin/writes"), box(t, "/w/notes.txt"))
    check(t, "a session there that ends: the tree and the open file there looked at again", got, "tree: notes.txt@42 ;; tree: made.txt@42 notes.txt@57 ;; one / two /  ;; box notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text")


def two_hops(t, how, host, job=None):
    """The debugger on a machine reached through another one, before and after the one between drops."""
    if not has_debugger():
        t.skip("no lldb-dap" if mac() else "no debugger")
    w = chained.Way(t)
    if job:
        w.job(job)
    try:
        shutil.copy(os.path.join(t.here, "debug", "count.c"), w.proj)
        build(w.proj, "cc", "-g", "-O0", "-o", "count", "count.c")
        b = t.blit(w.path(how, "/count.c"), size="1600x900")
        stop = "stopped (breakpoint); stack: square@8 main@15; vars: x=1 y=1"
        check(t, how + ": stopped at a breakpoint there", b.last("remotewait;debug:program=%s;break:8;key:F5;debugwait:stopped;debugdump" % w.path(how, "/count")), stop)
        b("key:shift+F5;debugwait:idle")
        w.down()
        chained.kill(*w.link(b))
        b("remotelost;frame")
        w.up()
        t.check(how + ": the machine between dropped and back: both connected", chained.states(b) if not b("remoteback") else "", "box: ready; %s: ready" % host)
        check(t, how + ": and stopped there again", b.last("key:F5;debugwait:stopped;debugdump"), stop)
        b.close()
    finally:
        w.end()


def test_in_a_container_on_another_machine(t):
    two_hops(t, "docker://dev@box", "docker:dev@box")


def test_on_a_jobs_node_through_the_login_node(t):
    two_hops(t, "slurm://48211@box", "slurm:48211@box")


def test_on_another_batch_systems_node(t):
    two_hops(t, "condor://7.0@box", "condor:7.0@box", "7.0")


def test_on_a_slow_one(t):
    # On a slow one (each answer held a while): F5 goes back to the keys at once
    # and the tab says it is starting (the debugger is started there on a thread
    # of its own), and the session works once it is up. Stopping it, while it
    # starts (Shift+F5, or F5 again) or once it has stopped, waits for nothing.
    # (clock and within: the time the keys took is what is tested.)
    setup(t)
    slow = {"BLIT_FAKE_SLOW": "0.2"}
    got = run(t, "remotewait;debug:program=%s;break:8;clock;key:F5;within:300;debugdump;debugwait:stopped;debugdump;clock;key:shift+F5;within:300;debugdump" % box(t, "/count"), box(t, "/count.c"), env=slow)
    check(t, "on a slow host: F5 at once, and the session once it is up; Shift+F5 at once", got, "within 300 ms ;; starting ;; stopped (breakpoint); stack: square@8 main@15; vars: x=1 y=1 ;; within 300 ms ;; idle")
    got = run(t, "remotewait;debug:program=%s;key:F5;clock;key:shift+F5;within:300;debugdump;key:F5;clock;key:F5;within:300;debugdump;key:F5;debugwait:idle;debugdump" % box(t, "/count"), box(t, "/count.c"), env=slow)
    if got.endswith("[exited with code 0]"):
        got = got.split("; output: ", 1)[0] + "; ran to its end"
    check(t, "stopped while it starts, by Shift+F5 or F5 again: at once (and it starts again after)", got, "within 300 ms ;; idle ;; within 300 ms ;; idle ;; idle; ran to its end")


def test_logpoints_and_functions(t):
    # Logpoints (a message said where it would stop, its {x} filled in) and
    # breakpoints by a function's name.
    setup(t)
    P = program(t)
    down7 = ";".join(["key:Down"] * 7)
    got = run(t, P + ";" + down7 + ";key:shift+F9;frame;key:Return;frame;key:Return;frame;text:x is {x};key:Return;debugbreaks;key:F5;debugwait:idle;debugdump")
    got = sub(r";; idle; output: .*(x is 3 \| i=3 total=14) .*", r";; \1", got)
    check(t, "a logpoint: its message with the value, and no stop", got, "count.c:8 log x is {x} ;; x is 3 | i=3 total=14")
    got = run(t, P + ";command:Break at a function…;frame;text:square;key:Return;debugbreaks;key:F5;debugwait:stopped;debugdump")
    got = sub(r"; vars: .*", "", got)
    check(t, "a breakpoint by a function's name: it stops where the function starts", got, "square() ;; stopped (breakpoint); stack: square@7 main@15")


def test_asked_about_what_is_at_the_cursor(t):
    # Evaluate, and an expression added to the watched ones, start with the
    # expression chosen in the code, else the name at the cursor with what it
    # is a member of; what is typed takes its place.
    prog = fake_setup(t) + "/prog"
    f = t.write("at/a.c", "int f(struct p *p) {\n    return p->pos.x + 1;\n}\n")
    asked = lambda out: re.findall(r"input [^;]*?\[(.*?)\] ", out)
    go = "debug:program=%s;key:F5;debugwait:stopped;open:%s;frame;vim::2<CR>;" % (prog, f)
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = true\n")
    out = fake(t, go + "vim:fx;command:Evaluate an expression while stopped\u2026;frame;finddump;key:Escape;debugpanel;debugpick:add;frame;finddump;text:n * 2;frame;finddump", f)
    t.check("the member at the cursor, in both; then what is typed", asked(out), ["p->pos.x", "p->pos.x", "n * 2"])
    out = fake(t, go + "vim:0fxv$h;command:Evaluate an expression while stopped\u2026;frame;finddump", f)
    t.check("what is chosen", asked(out), ["x + 1;"])


def test_set_watch_run_to_jump(t):
    # A variable set where it stopped, a variable's writes watched, running to the
    # cursor (the breakpoints as they were after), and jumping to it where the
    # debugger can.
    setup(t)
    P = program(t)
    got = run(t, P + ";break:7;key:F5;debugwait:stopped;debugpanel;debugpick:vars:2;key:F2;key:ctrl+U;text:5;key:Return;debugwait:stopped;key:F10;debugwait:stopped;debugdump")
    check(t, "a variable set: the program goes on with its new value", got, "stopped (step); stack: square@8 main@15; vars: x=5 y=25")
    got = run(t, P + ";break:15;key:F5;debugwait:stopped;debugpanel;debugpick:vars:2;key:w;debugwait:answers;debugbreaks;key:F5;debugwait:stopped;debugdump")
    got = sub(r"; output: .*", "", no_start(sub(r"stopped \([^)]*\)", "stopped", got)))
    if "cannot watch" in got:
        check(t, "a variable's writes: this debugger cannot watch them, and it says so", got, "blit: This debugger cannot watch a variable's writes ;; count.c:15 ;; stopped; stack: main@15; vars: i=2 total=1")
    else:
        check(t, "a variable's writes watched: it stops where it is written", got, "count.c:15; writes to total ;; stopped; stack: main@16; vars: total=1 i=1")
    got = run(t, P + ";break:13;key:F5;debugwait:stopped;key:cmd+P;text::16;key:Return;key:ctrl+F10;debugwait:stopped;debugdump;debugbreaks")
    got = sub(r"; output: [^;]*;;", " ;;", no_start(sub(r"stopped \([^)]*\)", "stopped", got)))
    check(t, "run to the cursor: it stops there, and the breakpoints are as they were", got, "stopped; stack: main@16; vars: total=1 i=1 ;; count.c:13")
    got = run(t, P + ";break:13;key:F5;debugwait:stopped;key:cmd+P;text::18;key:Return;command:Jump to the cursor's line;debugwait:stopped;debugdump")
    got = sub(r"; vars: .*", "", no_start(sub(r"stopped \([^)]*\)", "stopped", got)))
    if "cannot jump" in got:
        check(t, "a jump: this debugger cannot, and it says so", got, "blit: This debugger cannot jump ;; stopped; stack: main@13")
    else:
        check(t, "a jump to the cursor's line: it is there, the lines between not run", got, "stopped; stack: main@18")


def records(got):
    return got.split(" ;; ")


def test_the_disassembly(t):
    # The disassembly (the instructions are the machine's own: what is checked is
    # the heading of the line they are of, and the addresses): the cursor on the
    # instruction it stopped at, a step there an instruction's, and a breakpoint
    # at an instruction (the line's own taken away) where it stops the next time.
    setup(t)
    P = program(t)
    got = run(t, P + ";break:7;key:F5;debugwait:stopped;command:Show the disassembly;debugwait:answers;docdump:8;key:F10;debugwait:stopped;debugwait:answers;docdump:0;debugdump")
    at = [r for r in records(got) if r.startswith(">")]

    def address(r):
        m = re.match(r"^> \|* *(0x[0-9a-f]*) ", r)
        return m.group(1) if m else ""

    first = address(at[0]) if at else ""
    second = address(at[1]) if len(at) > 1 else ""
    heading = ""
    h = ""
    for r in records(got):
        if r.startswith(">"):
            heading = h.lstrip(" ")
            break
        if re.match(r"^ *count\.c:", r):
            h = r
    stop = sub(r"; vars: .*", "", sub(r".* ;; stopped", "stopped", got))
    step = "a step on" if first and second and int(second, 16) > int(first, 16) else "first %s, then %s" % (first, second)
    got = "%s ;; %s ;; %s" % (heading, step, stop)
    check(t, "the disassembly where it stopped, and a step of one instruction", got, "count.c:7  int y = x * x; ;; a step on ;; stopped (step); stack: square@7 main@15")
    got = run(t, P + ";break:7;key:F5;debugwait:stopped;command:Show the disassembly;debugwait:answers;key:F9;debugpanel;debugpick:breaks:1;debugpanel;key:Delete;debugbreaks;key:F5;debugwait:stopped;debugdump")
    got = sub(r" y=[-0-9]*", "", sub(r"stopped \([^)]*\)", "stopped", sub(r"at 0x[0-9a-f]*", "at ADDRESS", got)))
    check(t, "a breakpoint at an instruction", got, "at ADDRESS ;; stopped; stack: square@7 main@15; vars: x=2; output: i=1 total=1")


def total_bytes(got):
    """(Where total is: its four bytes, after the cursor.)"""
    out = ""
    for r in records(got):
        if r.startswith(">"):
            m = re.match(r".*\|([0-9a-f?]*) ([0-9a-f?]*) ([0-9a-f?]*) ([0-9a-f?]*)", r)
            if m:
                out += " ".join(m.groups()) + ";"
    return out


def test_memory_length_words_and_save(t):
    # Milestone 18: "Show memory at…" with a length after a comma shows that
    # much; "Show memory as bytes or words…" shows words of 4 bytes
    # (little-endian: total's 1 as 00000001); "Save the memory shown…"
    # writes those bytes to a file; "Show the disassembly at…" a function's.
    setup(t)
    P = program(t)
    saved = t.path("mem.bin")
    got = run(t, P + ";break:16;key:F5;debugwait:stopped;command:Show memory at\u2026;text:&total, 32;key:Return;debugwait:answers;docdump:4;"
              "command:Show memory as bytes or words\u2026;text:4 bytes;key:Return;docdump:4;command:Save the memory shown\u2026;key:ctrl+U;text:" + saved + ";key:Return;"
              "command:Show the disassembly at\u2026;text:main;key:Return;debugwait:answers;docdump:0;key:shift+F5;debugwait:idle")
    lines = got.split(" ;; ")
    tabs = [i for i, l in enumerate(lines) if l.startswith("Memory") or l == "Disassembly"] + [len(lines)]
    shown = {}
    for i, j in zip(tabs, tabs[1:]):
        shown.setdefault("Memory" if lines[i].startswith("Memory") else lines[i], []).append([l for l in lines[i + 1:j] if re.match(r"^[> ] \|? *0x[0-9a-f]+ ", l)])
    mem = shown.get("Memory", [[], []])
    t.check("the tab named by what it shows, and where", re.sub(r"0x[0-9a-f]+", "0x", lines[tabs[0]] if tabs[0] < len(lines) else ""), "Memory: &total (0x)")
    t.check("32 bytes: two lines", len(mem[0]), 2)
    t.check("words of 4 bytes, little-endian: total's 1 as 00000001", re.match(r"^> \|0x[0-9a-f]+  [0-9a-f]{8} [0-9a-f]{8}  00000001 [0-9a-f]{8}  ", mem[1][0] if len(mem) > 1 and mem[1] else "") is not None, True)
    data = open(saved, "rb").read() if os.path.exists(saved) else b""
    t.check("saved: the 32 bytes shown, total's 1 at its place", (len(data), data[8:12]), (32, b"\x01\x00\x00\x00"))
    t.check("the disassembly at main: its first instruction", len(shown.get("Disassembly", [[]])[0]), 1)


def test_value_formats(t):
    # X on a variable cycles its value: hex, binary, then as the debugger
    # writes it (an integer's, worked out by blit); kept for the next stop.
    setup(t)
    P = program(t)
    got = run(t, P + ";break:15;key:F5;debugwait:stopped;debugwait:answers;debugpanel;debugpick:vars:i;key:x;debugrows:Variables:4;key:x;debugrows:Variables:4;key:x;debugrows:Variables:4")
    rows = [l for l in got.split(" ;; ") if "| i = " in l]
    t.check("hex, then binary, then as it was", [re.sub(r".*\| i = (\S+).*", r"\1", l) for l in rows[-3:]], ["0x1", "0b0001", "1"])


def test_memory(t):
    # Memory: where an expression points, the cursor on its byte; bytes written
    # there (the program goes on with them); and a variable's own (M in the Debug
    # tab), read again at the next stop with what changed.
    setup(t)
    P = program(t)
    got = run(t, P + ";break:16;key:F5;debugwait:stopped;command:Show memory at…;text:&total;key:Return;debugwait:answers;docdump:0;command:Write to memory at the cursor…;text:2a 00;key:Return;debugwait:answers;key:F5;debugwait:stopped;debugdump")
    got = "%s ;; %s" % (total_bytes(got), no_start(sub(r".* ;; stopped", "stopped", got)))
    check(t, "memory where an expression points: written, and the program goes on with it", got, "01 00 00 00; ;; stopped (breakpoint); stack: main@16; vars: i=2 total=46; output: i=1 total=42")
    got = run(t, P + ";break:15;key:F5;debugwait:stopped;debugpanel;debugpick:vars:total;key:m;debugwait:answers;docdump:0;key:F10;debugwait:stopped;debugwait:answers;key:ctrl+Tab;docdump:0;command:Previous page of memory;command:Next page of memory;debugwait:answers;docdump:0")
    tops = set()
    for r in records(got):
        if r.startswith(">"):
            m = re.match(r"^> \|*(0x[0-9a-f]*) ", r)
            if m:
                tops.add(m.group(1))
    got = "%s ;; %d" % (total_bytes(got), len(tops))
    check(t, "a variable's memory, read again at the next stop (and a page back and on, to where it was)", got, "00 00 00 00;01 00 00 00; ;; 1")


def test_memory_typed_as_a_table_and_a_picture(t):
    # Memory as values of a type in the memory tab (i32: total's 1 first);
    # what an expression points at as a table of a type and shape, and as a
    # picture (a NumPy array for the inspector), each a file in blit's cache.
    setup(t)
    P = program(t)
    got = run(t, P + ";break:16;key:F5;debugwait:stopped;command:Show memory at…;text:&total;key:Return;debugwait:answers;command:Show the memory as…;text:i32;key:Return;debugwait:answers;docdump:0")
    first = ""
    for r in records(got):
        if r.startswith(">"):
            m = re.match(r"^> \|*0x[0-9a-f]* +(-?[0-9]+)", r)
            first = m.group(1) if m else r
    check(t, "the memory tab as i32: total's value first", first, "1")
    run(t, P + ";break:16;key:F5;debugwait:stopped;command:Show memory as a table…;text:&total;key:Return;text:i32 1;key:Return;debugwait:answers;settle")
    run(t, P + ";break:16;key:F5;debugwait:stopped;command:Show memory as a picture…;text:&total;key:Return;text:u8 4x1;key:Return;debugwait:answers;settle")
    table = t.path("cache/memory/_total i32 1x1.tsv")
    picture = t.path("cache/memory/_total u8 4x1.npy")
    got = "%s | %s" % (open(table).read().splitlines()[1].split("\t")[1] if os.path.exists(table) else "no table",
                       open(picture, "rb").read()[-4:].hex() if os.path.exists(picture) else "no picture")
    check(t, "as a table (i32) and as a picture (u8, 4 by 1)", got, "1 | 01000000")


def test_values_in_the_code(t):
    # The values of the variables the lines name, each after the last line that
    # names it, from the start of the function it stopped in to where it
    # stopped (not those in the string); and
    # with debug.inline_values off, where it stopped alone.
    setup(t)
    got = run(t, program(t) + ";break:16;key:F5;debugwait:stopped;key:F5;debugwait:stopped;frame;debuginline;lua:blit.opt.debug.inline_values = false;frame;debuginline")
    # (Each name once, on the last line before the stop that names it: here
    # the stop's own line names both.)
    check(t, "the values in the code", got, "16: ◀ stopped: breakpoint   i = 2, total = 5 ;; 16: ◀ stopped: breakpoint")


def test_the_stop_beside_the_scroll_bars_marks(t):
    # A mark of the scroll bar on the row of the line it stopped on (here one
    # on every row: every line changed since the commit, and the text longer
    # than the view) is no note after that line: where it stopped is said.
    setup(t)
    t.init(INIT.replace("git.enabled = false", "git.enabled = true"))
    path = t.path("here/count.c")
    with open(path) as f:
        text = f.read()
    with open(path, "w") as f:
        f.write("".join(l + "  // before\n" for l in text.splitlines()))
    git = ("git", "-c", "user.name=T", "-c", "user.email=t@example.invalid")
    for cmd in (("init", "-q"), ("add", "count.c"), ("commit", "-qm", "before")):
        build(t.path("here"), *git, *cmd)
    with open(path, "w") as f:
        f.write(text)
    out = t.once("workdir:%s;frame;gitwait;settle;%s;break:16;key:F5;debugwait:stopped;settle;frame;rulerdump;linemarks" % (t.path("here"), program(t)), path, size="1200x500")
    t.check("marks down the whole scroll bar", len(out[-2].split()) > 7 or out, True)
    t.check("where it stopped, after its line", bool(re.search(r" 16:. stopped: breakpoint", out[-1])) or out, True)


def test_two_sessions_and_completion(t):
    # Two sessions at once (the breakpoints are both's): each stopped, one run
    # on, the other chosen in the Debug tab as it was left; one stopped, the
    # other takes its place. And what is typed to evaluate completed with Tab.
    setup(t)
    P = program(t)
    got = run(t, P + ";break:8;key:F5;debugwait:stopped;command:Start another debugging session;debugwait:stopped;debugdump;key:F5;debugwait:stopped;debugdump;debugpanel;debugpick:sessions:2;debugwait:stopped;debugdump;key:shift+F5;debugwait:stopped;debugdump")
    got = no_start(sub(r"; output: [^;]*$", "", sub(r"; output: [^;]* ;;", " ;;", got, 0)), 0)
    check(t, "two sessions at once", got, "sessions: *count stopped, count stopped; stopped (breakpoint); stack: square@8 main@15; vars: x=1 y=1 ;; sessions: *count stopped, count stopped; stopped (breakpoint); stack: square@8 main@15; vars: x=2 y=4 ;; sessions: *count stopped, count stopped; stopped (breakpoint); stack: square@8 main@15; vars: x=1 y=1 ;; stopped (breakpoint); stack: square@8 main@15; vars: x=2 y=4")
    got = run(t, P + ";break:16;key:F5;debugwait:stopped;key:cmd+shift+y;text:tot;key:Tab;debugwait:answers;finddump;key:Return;debugwait:stopped;debugdump")
    got = no_start(got, 0)
    if got.startswith("input [tot]"):  # (gdb has no completions: what is typed is evaluated as it stands, and gdb says why it cannot be)
        got = sub(r"output: tot = \(.*\)$", "output: tot = (why not)", sub(r"blit: tot = \(.*?\) ;; ", "blit: tot = (why not) ;; ", got))
        check(t, "evaluate: this debugger completes nothing (as typed, evaluated)", got, "input [tot] 0 : ;; blit: tot = (why not) ;; stopped (breakpoint); stack: main@16; vars: total=1 i=1; output: tot = (why not)")
    else:
        check(t, "evaluate: what is typed completed with Tab, then evaluated", got, "input [total] 0 : ;; blit: total = 1 ;; stopped (breakpoint); stack: main@16; vars: total=1 i=1; output: total = 1")


def system_abort(s):
    """(What the system's abort is made of, under it: macOS's pthread_kill;
    glibc's raise, and under it a frame lldb names ___lldb_unnamed_symbol_N
    and gdb ???.)"""
    s = sub(r"; stack: [^;]*pthread_kill[^;]*;", "; stack: abort;", s)
    return sub(r"; stack: [^;]* raise;", "; stack: abort;", s)


def test_console_and_exceptions(t):
    # The debug console (Cmd+Option+Y) and exceptions, with lldb-dap, then gdb.
    setup(t)
    P = program(t)
    here(t, "throws.cpp", "c++", "-g", "-O0", "-o", "throws", "throws.cpp")
    if native() == "lldb":
        # An expression, one of lldb's commands, a monitor line (to the gdb
        # server, as lldb's `process plugin packet monitor`: macOS's debugserver
        # has no monitor commands, and says E69; Linux's lldb-server answers
        # nothing, which lldb says is UNIMPLEMENTED), what the program printed,
        # and a command completed with Tab. (lldb 23 says first who it is, then
        # what it has started; its results are numbered from where it is.)
        got = run(t, P + ";break:8;key:F5;debugwait:stopped;key:cmd+alt+y;text:x*10+y;key:Return;debugwait:answers;text:frame variable;key:Return;debugwait:answers;text:monitor help;key:Return;debugwait:answers;key:F5;debugwait:stopped;text:fr;key:Tab;debugwait:answers;docdump:16")
        got = sub(r" ;;   To get started with the debug console [^;]* ;;   For more information visit [^;]* ;;   Executable binary set to [^;]* ;;   Attached to process [0-9]+\.", "", got)
        got = sub(r"\(int\) \$[0-9]+ = 11", "(int) $N = 11", got)
        monitor = "response: E69" if mac() else "response:  ;;   error: UNIMPLEMENTED"
        check(t, "the debug console: an expression, a command, a monitor line, the program's output, Tab", got, "Debug console ;;   › x*10+y ;;   (int) $N = 11 ;;   › frame variable ;;   (int) x = 1 ;;   (int) y = 1 ;;   › monitor help ;;     packet: qRcmd,68656c70 ;;   %s ;;   i=1 total=1 ;; > › frame|" % monitor)
        # lldb-dap's exception filters in the Debug tab: with none on, an
        # uncaught C++ exception stops where it ends the program (the abort);
        # with C++ Throw on, where it is thrown, which says so after its line.
        # (lldb 23 says what it is in the stop as well, and names a static
        # function with its namespace's ::.)
        got = run(t, "debug:program=%s;key:F5;debugwait:stopped;debugdump;debugpanel;debugpick:exceptions:2;key:shift+F5;debugwait:idle;debugbreaks;key:F5;debugwait:stopped;debugdump;frame;debuginline" % t.path("here/throws"), t.path("here/throws.cpp"))
        got = system_abort(got)
        got = sub(r"exception = 0x[0-9a-f]*", "exception = 0x", got)
        got = sub(r"; output: [^;]*;;", " ;;", got)
        got = sub(r"stopped \(exception: C\+\+ Throw\)", "stopped (exception)", got)
        got = sub(r" ::check\(int\)", " check(int)", got)
        check(t, "exceptions: uncaught, stopped at the abort; C++ Throw chosen, at the throw", got, "stopped (exception); exception: signal SIGABRT | (void *) exception = 0x; stack: abort; vars: n=3 ;; exception cpp_throw ;; stopped (exception); exception: C++ Throw; stack: __cxa_throw check(int)@5; vars: n=3 ;; 5: ◀ exception: C++ Throw   n = 3")
    else:
        # gdb's command line takes its own commands, a line as it is: print's
        # expression; a plain expression is no command of its (x*10+y is its x,
        # examine, at the address 10); a monitor line straight to the target
        # (with no gdb server, none to take it). What gdb says of itself before
        # the program runs (a breakpoint in it not loaded yet) is the console's.
        got = run(t, P + ";break:8;key:F5;debugwait:stopped;key:cmd+alt+y;text:print x*10+y;key:Return;debugwait:answers;text:x*10+y;key:Return;debugwait:answers;text:info locals;key:Return;debugwait:answers;text:monitor help;key:Return;debugwait:answers;key:F5;debugwait:stopped;docdump:16")
        check(t, "the debug console with gdb: its commands, a plain expression none of them, a monitor line, the program's output", got, 'Debug console ;;   No source file named @/here/count.c. ;;   Breakpoint 1 (-source @/here/count.c -line 8) pending. ;;   › print x*10+y ;;   $1 = 11 ;;   › x*10+y ;;   Cannot access memory at address 0xa ;;   › info locals ;;   y = 1 ;;   › monitor help ;;   "monitor" command not supported by this target. ;;   i=1 total=1 ;; > › |')
        # gdb's exception filters (Ada's first, then C++'s thrown, re-thrown
        # and caught): with none on, the abort, a signal; with C++'s thrown on,
        # its catchpoint at the throw, which it calls a breakpoint: an
        # exception, the filter's label what it is.
        got = run(t, "debug:program=%s;key:F5;debugwait:stopped;debugdump;debugpanel;debugrows:Exceptions:7;debugpick:exceptions:4;key:shift+F5;debugwait:idle;debugbreaks;key:F5;debugwait:stopped;debugdump;frame;debuginline" % t.path("here/throws"), t.path("here/throws.cpp"))
        got = sub(r"; output: [^;]*;;", " ;;", system_abort(got))
        check(t, "exceptions with gdb: uncaught, the abort; C++'s thrown chosen, at the throw", got, "stopped (signal); stack: abort; vars: n=3 ;; Exceptions | ○ Ada assertions | ○ Ada exceptions | ○ Ada exceptions without a handler | ○ C++ exceptions, when thrown | ○ C++ exceptions, when re-thrown | ○ C++ exceptions, when caught ;; exception throw ;; stopped (exception); exception: C++ exceptions, when thrown; stack: __cxa_throw check@5; vars: n=3 ;; 4: n = 3 | 5: ◀ exception: C++ exceptions, when thrown   n = 3")


def test_containers(t):
    # The standard library's containers, as the debugger's printers show them:
    # their sizes, and a map's entries (lldb: each pair summed up from its
    # members; gdb: its printer's keys and values put together, [key] = value).
    setup(t)
    here(t, "containers.cpp", "c++", "-g", "-O0", "-std=c++20", "-o", "containers", "containers.cpp")
    got = run(t, "debug:program=%s;break:10;key:F5;debugwait:stopped;debugpanel;debugpick:vars:m;debugwait:stopped;debugdump" % t.path("here/containers"), t.path("here/containers.cpp"))
    got = sub(r"; stack: [^;]*;", ";", got)
    got = sub(r"std::vector of length 3, capacity 3", "size=3", got)
    got = sub(r"std::map with 2 elements", "size=2", got)
    # (lldb-dap gives itself 10 ms to sum a value up, and writes "..." for what
    # it did not get to: on a busy machine that is a pair's second at times.)
    for i, first, second in ((0, "a", 1), (1, "b", 2)):
        for cut in ('{first:"%s", ...}' % first, "{...}"):
            got = got.replace("[%d]=%s" % (i, cut), '[%d]={first:"%s", second:%d}' % (i, first, second))
    got = got.replace(", second", ",second")
    if '["a"]' in got:
        check(t, "containers: sizes, and a map's entries as [key] = value (gdb)", got, 'stopped (breakpoint); vars: m=size=2 ["a"]=1 ["b"]=2 s="hello" v=size=3')
    else:
        check(t, "containers: sizes, and a map's entries summed up (lldb)", got, 'stopped (breakpoint); vars: m=size=2 [0]={first:"a",second:1} [1]={first:"b",second:2} s="hello" v=size=3')


def test_hip(t):
    # A HIP program, where ROCm is (its hipcc and rocgdb, and an AMD GPU): rocgdb
    # chosen for it, a breakpoint in the kernel stopping a GPU wave, the waves
    # named in the thread list, the kernel's frame and variables.
    hipcc = shutil.which("hipcc") or ("/opt/rocm/bin/hipcc" if os.access("/opt/rocm/bin/hipcc", os.X_OK) else None)
    rocgdb = shutil.which("rocgdb") or os.access("/opt/rocm/bin/rocgdb", os.X_OK)
    if mac() or not hipcc or not rocgdb or not os.path.exists("/dev/kfd"):
        t.skip("no ROCm and AMD GPU on %s" % t.machine)
    setup(t)
    here(t, "vadd.hip", hipcc, "-g", "-O0", "-o", "vadd", "vadd.hip")
    got = run(t, "debug:program=%s;break:9;key:F5;debugwait:stopped;debugdump" % t.path("here/vadd"), t.path("here/vadd.hip"))
    got = sub(r"threads: [0-9]*, #[0-9]* shown \([0-9]* GPU waves; shown: (GPU wave \([0-9,]*\))/[0-9]*\)", r"\1", got)
    got = sub(r"; vars: .*", "", got)
    check(t, "HIP: rocgdb, a breakpoint in the kernel: a GPU wave stopped there", got, "stopped (breakpoint); GPU wave (0,0,0); stack: vadd@9")


def rounds(got):
    return no_start(sub(r"rounds=[0-9]*", "rounds=N", got))


def test_attaching(t):
    # Attaching to a process that is running.
    # (Not where Linux lets a debugger attach only to what it started itself:
    # Yama's ptrace_scope above 0, unless the tests are root.)
    try:
        with open("/proc/sys/kernel/yama/ptrace_scope") as f:
            scope = f.read().strip()
    except OSError:
        scope = "0"
    if scope != "0" and os.getuid() != 0:
        t.skip("Yama's ptrace_scope is %s" % scope)
    setup(t)
    here(t, "waits.c", "cc", "-g", "-O0", "-o", "waits", "waits.c")

    # (A process to attach to: Popen returns once it is the program, exec'd,
    # and a debugger can attach from then; the breakpoint is in its loop.)
    def waiting(path):
        p = subprocess.Popen([path], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        t.procs.append(p)
        return p

    t.procs = []
    try:
        p = waiting(t.path("here/waits"))
        got = run(t, "break:13;debugattach:%d;debugwait:stopped;debugdump" % p.pid, t.path("here/waits.c"))
        end(p)
        check(t, "attached to a process: it stops at a breakpoint as one launched would", rounds(got), "stopped (breakpoint); stack: main@13; vars: rounds=N")
        # And one on another machine, from a folder there: the breakpoint set
        # there by its path there, and the frame's source opened from there.
        shutil.copy(os.path.join(t.here, "debug", "waits.c"), t.path("there"))
        build(t.path("there"), "cc", "-g", "-O0", "-o", "waits", "waits.c")
        p = waiting(t.path("there/waits"))
        got = run(t, "remotewait;break:13;debugattach:%d;debugwait:stopped;debugdump;frame;statusdump;tabsdump" % p.pid, box(t, "/waits.c"))
        end(p)
        check(t, "attached on another machine: the same", rounds(got), "stopped (breakpoint); stack: main@13; vars: rounds=N ;; box waits.c | Ln 13, Col 1 Spaces: 4 LF C ;; waits.c")
        p = waiting(t.path("here/waits"))
        got = run(t, "break:13;debugattach:%d;debugwait:stopped;key:shift+F5;debugwait:idle;debugdump" % p.pid, t.path("here/waits.c"))

        def stat():
            if p.poll() is not None:
                return ""
            r = subprocess.run(["ps", "-o", "stat=", "-p", str(p.pid)], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
            return r.stdout.strip()

        # (Let go of, it runs again: waited for until it does, or ends.)
        drive.wait_for(lambda: stat() == "" or not stat().startswith("T"))
        s = stat()
        got += " ;; " + ("it was ended" if s == "" else "it was left stopped" if s.startswith("T") else "it goes on")
        end(p)
        check(t, "Shift+F5 lets a process attached to go on", got, "idle ;; it goes on")
    finally:
        for p in t.procs:
            end(p)


def end(p):
    # Not by what Popen says alone: on a Mac a process that a debugger holds is
    # the debugger's child meanwhile, and Popen, which finds it no child of its
    # own, takes it for ended for good. It then ran on after the suite.
    def runs():
        r = subprocess.run(["ps", "-ww", "-o", "args=", "-p", str(p.pid)], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        return r.stdout.strip() == p.args[0]  # (one that has ended and is not waited for yet has another name)

    for how in (signal.SIGTERM, signal.SIGKILL):
        if not runs():
            break
        os.kill(p.pid, how)
        drive.wait_for(lambda: not runs(), step=0.05)
    else:
        if runs():
            raise drive.Failed("%s (process %d) does not end" % (p.args[0], p.pid))
    p.poll()


def test_a_core_file(t):
    # A core file as the debugger writes it: lldb's save-core, gdb's generate-core-file.
    setup(t)
    here(t, "crash.c", "cc", "-g", "-O0", "-o", "crash", "crash.c")
    core = t.path("here/crash.core")
    # (Elsewhere than a Mac, gdb's core where there is a gdb: lldb-dap, which
    # blit uses first where it is, reads it too, and lldb's own are minidumps
    # gdb cannot read.)
    if not mac() and shutil.which("gdb"):
        cmd = ["gdb", "-batch", "-ex", "run", "-ex", "generate-core-file " + core, "./crash"]
    else:
        cmd = ["lldb", "-b", "-o", "run", "-k", "process save-core " + core, "-k", "quit", "./crash"]
    subprocess.run(cmd, cwd=t.path("here"), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if not os.path.exists(core) or os.path.getsize(core) == 0:
        t.skip("the debugger wrote no core file")
    got = run(t, "debugcore:%s:%s;debugwait:stopped;debugdump" % (t.path("here/crash"), core), t.path("here/crash.c"))
    got = sub(r"^stopped \([^)]*\)", "stopped", sub(r"; stack: [^;]*;", ";", got))  # (the library frames above the program's: the system's own; gdb's word for why)
    # (lldb on Linux says which signal it was, with who sent it.)
    got = sub(r"; exception: signal: SIGABRT: [^;]*", "; exception: SIGABRT", got)
    sig = "; exception: SIGABRT" if not mac() and native() == "lldb" else ""
    check(t, "a core file: where it stopped, the program's own frame shown with its variables", got, "stopped%s; vars: depth=3 here=21" % sig)


def test_a_core_a_run_left(t):
    # A run that crashes with a core beside it: offered, the program's own
    # file with it (it is in a folder of its own), and a source named
    # "core.cpp", written by the same run, is not taken for one.
    if mac():
        return t.skip("a Mac's cores are in /cores")
    setup(t)
    folder = t.path("left")
    t.write("left/crash.c", '#include <stdio.h>\n#include <stdlib.h>\nint main(void) {\n    int here = 21;\n    if (getenv("CORE") && system("echo int x\\\\; > core.cpp && cp $CORE core.crash.7")) return 1;\n    printf("%d\\n", here);\n    abort();\n}\n')
    os.makedirs(folder + "/bin")
    subprocess.run(["cc", "-g", "-O0", "-o", "bin/crash", "crash.c"], cwd=folder, check=True)
    core = t.path("kept.core")
    if shutil.which("gdb"):
        subprocess.run(["gdb", "-batch", "-ex", "run", "-ex", "generate-core-file " + core, "./bin/crash"], cwd=folder, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if not os.path.exists(core) or os.path.getsize(core) == 0:
        t.skip("no gdb to write a core file")
    t.init(INIT + 'blit.build.add("Mine", {first = true, detect = "crash.c", tasks = {{name = "Run it", cmd = "./bin/crash"}}})\n')
    out = t.once("workdir:%s;frame;buildrun:Run it;buildwait;messagewait:core dumped;toastdump;toastclick;debugwait:stopped;debugdump" % folder, folder + "/crash.c", size="1600x900", env={"CORE": core})
    t.check("offered", [l.split("core dumped: ")[1].replace(folder, "~") for l in out if "core dumped" in l and l.endswith("]")], ["~/core.crash.7 [Debug the core]"])
    t.check("opened with the program's file: its variables", ("stopped" in out[-1], "here=21" in out[-1]), (True, True))


def test_restart(t):
    # Restart (Cmd+Shift+F5): the program again from its start, the session's
    # breakpoints kept (lldb-dap restarts it in the same session, as it says
    # it can once it has launched; gdb's session is ended and begun again).
    setup(t)
    got = run(t, "frame;" + program(t) + ";break:8;key:F5;debugwait:stopped;key:F5;debugwait:stopped;debugdump;key:cmd+shift+F5;debugwait:stopped;debugdump;key:F5;debugwait:stopped;debugdump")
    got = sub(r"; output: [^;]*( ;;|$)", r"\1", got, 0)
    check(t, "restart: from the start again, its breakpoints kept", got, "stopped (breakpoint); stack: square@8 main@15; vars: x=2 y=4 ;; stopped (breakpoint); stack: square@8 main@15; vars: x=1 y=1 ;; stopped (breakpoint); stack: square@8 main@15; vars: x=2 y=4")


def test_a_program_that_reads_its_input(t):
    # A program that reads what is typed to it (C's stdin, here) is given a
    # terminal tab in the terminals' split, its input and output that tab's
    # (the keyboard stays where it was): what is typed there is the program's.
    # (With lldb, on the tab's device by target.input-path and the like; gdb's
    # inferior-tty.) Once the session is over the tab says it is done.
    setup(t)
    here(t, "asks.c", "cc", "-g", "-O0", "-o", "asks", "asks.c")
    got = run(t, "frame;debug:program=%s;break:8;key:F5;debugwait:answers;command:Go to the split below;termwait:name?;text:blit;key:Return;command:Go to the split above;debugwait:stopped;debugdump;key:F5;debugwait:idle;debugdump;command:Go to the split below;termend;termdump" % t.path("here/asks"), t.path("here/asks.c"))
    got = sub(r" start(@[0-9]*)?;", ";", got)
    got = sub(r'name="blit\\n"[^;]*;', "name=blit ;", got)
    got = sub(r"output: Process [0-9]* exited with status = 0 \(0x00000000\) *\| ", "output: ", got)
    got = sub(r"\[done in [0-9.]+ (?:µs|ms|s)\]", "[done]", got)
    got = sub(r" @[0-9]*,[0-9]* [0-9]*x[0-9]*", "", got)
    check(t, "a program that reads its input: a terminal tab of its own, what is typed there its", got, "stopped (breakpoint); stack: main@8; vars: name=blit ;; idle; output: [exited with code 0] ;; name? blit|hello, blit|[done] ended 0")
    # Ended while the terminals are hidden: that tab is done too, not left with its shell running.
    hide = "command:Show or hide the terminal;frame;"
    got = run(t, "frame;debug:program=%s;break:8;key:F5;debugwait:answers;command:Go to the split below;termwait:name?;" % t.path("here/asks") + hide + "key:shift+F5;debugwait:idle;" + hide + "command:Go to the split below;termend;termdump", t.path("here/asks.c"))
    t.check("ended with the terminals hidden: its tab done as well", " ended 0" in got, True)
    # Ended before that shell was ready (a login shell with much to read): done all the same, not failed.
    slow = t.write("slowsh", "#!/bin/sh\nsleep 3\nexec /bin/sh \"$@\"\n", 0o755)
    got = run(t, "frame;debug:program=%s;break:8;key:F5;debugwait:answers;command:Go to the split below;termwait:name?;command:Go to the split above;key:shift+F5;debugwait:idle;command:Go to the split below;termend;termdump" % t.path("here/asks"), t.path("here/asks.c"), env={"SHELL": slow})
    t.check("ended before its shell was ready: its tab done", (" ended 0" in got, "[done in " in got), (True, True))


def read(path):
    try:
        with open(path) as f:
            return f.read()
    except OSError:
        return ""


def test_builds_first(t):
    # Debug, the tests and Record build first where the folder has a build (the
    # run configuration's, else the Build tab's Build: make's make, here), and
    # go only if it went well; one that fails says so.
    setup(t)
    B = t.path("built")
    os.makedirs(B)
    shutil.copy(os.path.join(t.here, "debug", "count.c"), B)
    t.write("built/Makefile", "count: FORCE\n\techo built >>log\n\tcc -g -O0 -o count count.c\nFORCE:\n")
    got = run(t, "workdir:%s;builddump;debug:program=%s/count;break:8;key:F5;debugwait:stopped;debugdump;builddump" % (B, B), B + "/count.c")
    got += " ;; " + read(B + "/log").rstrip("\n")
    check(t, "F5 builds first (make, here), then debugs what it built", got, "Make: >make make count make FORCE compile_commands.json ;; stopped (breakpoint); stack: square@8 main@15; vars: x=1 y=1 ;; Make: >make make count make FORCE compile_commands.json (last: 0) ;; built")
    t.write("built/Makefile", "count: FORCE\n\techo broken >>log\n\texit 2\nFORCE:\n")
    got = run(t, "workdir:%s;builddump;debug:program=%s/count;break:8;key:F5;messagewait:Debug did not start;debugdump" % (B, B), B + "/count.c")
    got += " ;; " + read(B + "/log").rstrip("\n").split("\n")[-1]
    check(t, "a build that fails: it says so, and nothing is debugged", got, "Make: >make make count make FORCE compile_commands.json ;; blit: make failed: Debug did not start ;; idle ;; broken")
    # (A run configuration's build is the one, and Restart builds again first: twice, then.)
    os.remove(B + "/log")
    t.write("built/Makefile", "count: FORCE\n\techo built >>log\n\tcc -g -O0 -o count count.c\nother:\n\techo other >>log\nFORCE:\n")
    t.write("built/.blit/run.json", '{ "configurations": [ { "name": "count", "program": "count", "build": "make count" } ] }\n')
    got = run(t, "workdir:%s;runconfdump;break:8;key:F5;debugwait:stopped;key:cmd+shift+F5;debugwait:stopped;debugdump" % B, B + "/count.c")
    got = sub(r"; output: [^;]*$", "", got)
    got += " ;; " + read(B + "/log").replace("\n", " ")
    check(t, "a run configuration's build first, and again before a restart", got, "count | debug: count in built | profile: count in built ;; stopped (breakpoint); stack: square@8 main@15; vars: x=1 y=1 ;; built built ")


# ---- A stand-in debugger (tests/fake_dap.cpp) as the machine's, started by
# an xcrun, an lldb-dap and a gdb of its own first on the PATH: what the
# debuggers blit meets say, where this machine's would not say it. (It is
# lldb-dap everywhere, as blit takes lldb-dap first, the Mac's or Linux's,
# wherever one is; gdb only where a case asks for gdb.)


def fakedap(t):
    p = os.path.join(os.path.dirname(t.binary), "blit_fakedap")
    if not os.access(p, os.X_OK):
        t.skip("no %s" % p)
    return p


def fake_setup(t):
    setup(t)
    dap = fakedap(t)
    t.write("fake/bin/xcrun", '#!/bin/sh\ncase "$1" in --find) echo "%s" ;; lldb-dap) exec "%s" ;; *) exit 1 ;; esac\n' % (dap, dap), 0o755)
    t.write("fake/bin/lldb-dap", '#!/bin/sh\nexec "%s"\n' % dap, 0o755)
    t.write("fake/bin/gdb", '#!/bin/sh\ncase "$1" in --version) echo "GNU gdb (GDB) 15.1" ;; *) BLIT_FAKE_DAP_EARLY=1; export BLIT_FAKE_DAP_EARLY; exec "%s" ;; esac\n' % dap, 0o755)
    t.write("fake/prog", 'print("a program")\n')
    return t.path("fake")


def flog(t):
    return t.path("fake/log")


def fake(t, script, file=None, env=None):
    """As run, with the stand-in; what it was asked is in fake/log."""
    try:
        os.remove(flog(t))
    except OSError:
        pass
    e = {"PATH": t.path("fake/bin") + os.pathsep + t.env["PATH"], "BLIT_FAKE_DAP_LOG": flog(t)}
    e.update(env or {})
    return run(t, script, file, env=e)


def logged(t, prefix):
    """The stand-in's log's lines that start so."""
    return [l for l in read(flog(t)).split("\n") if l.startswith(prefix)]


def breakpoints_asked(t):
    return " ;; ".join(sub(r'.*"breakpoints":', "", l) for l in logged(t, "setBreakpoints"))


def test_fake_a_pause_that_never_comes(t):
    # A GPU that will not stop (rocgdb's pause never answered by a stop):
    # after a while, said, and the debugger ended if asked; its log tab
    # shows what went each way. (Waits for the saying and the pause's
    # answer, not 900 ms: a loaded machine took longer, and the log and the
    # question were read before them.)
    F = fake_setup(t)
    got = fake(t, "debug:program=%s/prog;key:F5;debugwait:stopped;key:F5;key:F6;messagewait:has not paused;debugwait:answers;command:Show the debugger's log;docdump:0;key:Return;debugwait:idle;debugdump" % F,
               env={"BLIT_FAKE_DAP_HANG": "1", "BLIT_DEBUG_PAUSE_WAIT_MS": "500"})
    check(t, "said when the pause has not come", "said" if "has not paused after 1 s" in got else got, "said")
    check(t, "the log tab, its cursor on the last message: the pause's answer", got.split(" ;; ")[2], "> |\u2190 pause {}")
    check(t, "chosen: the debugger ended", got.split(" ;; ")[-1].split(";")[0], "idle")
    # Not asked about when the pause comes. (wait: "nothing said for a while" is what is tested.)
    got = fake(t, "debug:program=%s/prog;key:F5;debugwait:stopped;key:F6;wait:900;debugdump" % F, env={"BLIT_DEBUG_PAUSE_WAIT_MS": "500"})
    check(t, "a pause that comes: nothing said", "said" if "has not paused" in got else "quiet", "quiet")


def test_fake_a_refused_step_big_arrays_deep_stacks(t):
    F = fake_setup(t)
    # gdb refuses to step out of the outermost frame, and nothing stops:
    # the program is stopped still, its stack there, and why is said.
    got = fake(t, "debug:program=%s/prog;key:F5;debugwait:stopped;key:shift+F11;messagewait:Cannot step out;debugwait:answers;debugdump" % F, env={"BLIT_FAKE_DAP_GDB": "1"})
    check(t, "a refused step out: stopped where it was, with its stack", got.split(" ;; ")[-1].split("; vars")[0], "stopped (breakpoint); stack: main@1")
    # A vector of 250: rows of a hundred, each read when opened, by its range; never all at once.
    got = fake(t, "debug:program=%s/prog;key:F5;debugwait:stopped;debugpick:vars:big;debugwait:answers;debugpick:vars:[100..199];debugwait:answers;debugdump" % F, env={"BLIT_FAKE_DAP_BIG": "1"})
    v = got.split(" ;; ")[-1]
    check(t, "its rows, the second opened", "yes" if "[0..99]= [100..199]= [100]=10000 [101]=10201" in v and "[199]=39601 [200..249]= df=DataFrame" in v else v, "yes")
    asked = [l for l in logged(t, "variables") if '"variablesReference":4' in l]
    check(t, "the elements asked for by their range alone", " ;; ".join(asked), 'variables {"variablesReference":4,"filter":"indexed","start":100,"count":100}')
    # A stack 100 deep: 64 frames read at the stop, a row for the rest, which reads them.
    got = fake(t, "debug:program=%s/prog;key:F5;debugwait:stopped;debugrows:Call stack:1000;debugpick:more:1;debugwait:answers;debugrows:Call stack:1000" % F, env={"BLIT_FAKE_DAP_DEEP": "100"})
    parts = got.split(" ;; ")
    check(t, "64 frames, then the rest to read", "yes" if "36 more frames" in parts[-2] and parts[-2].count("down") == 64 else parts[-2], "yes")
    check(t, "all 100 once read", "yes" if parts[-1].count("down") == 99 and "more frames" not in parts[-1] else parts[-1], "yes")
    check(t, "asked 64, then from there", " ".join(sub(r".*(\"startFrame\":\d+,\"levels\":\d+).*", r"\1", l) for l in logged(t, "stackTrace")), '"startFrame":0,"levels":64 "startFrame":64,"levels":200')


def test_fake_stopping_and_starting(t):
    F = fake_setup(t)
    # Stopping lets go of a process attached to (it goes on), and ends one launched.
    fake(t, "debug:program=%s/prog;key:F5;debugwait:stopped;key:shift+F5;debugwait:idle" % F)
    stops = "\n".join(logged(t, "disconnect"))
    fake(t, "debugattach:4242;debugwait:stopped;key:shift+F5;debugwait:idle")
    got = stops + " ;; " + "\n".join(logged(t, "disconnect"))
    check(t, "stopping: a program launched ends, a process attached to goes on", got, 'disconnect {"terminateDebuggee":true} ;; disconnect {"terminateDebuggee":false}')
    # A launch refused with no message: the reason is the error's own (lldb-dap's way).
    got = fake(t, "debug:program=%s/no-such;key:F5;debugwait:idle;debugdump" % F)
    check(t, "a launch refused: why, from the error the debugger gave", got, "idle error: cannot launch it: '@/fake/no-such' does not exist")


def test_fake_output_and_completions(t):
    F = fake_setup(t)
    prog = F + "/prog"
    # What the program printed in colour: the escape sequences left out (one cut between two events).
    got = fake(t, "debug:program=%s;key:F5;debugwait:stopped;debugdump" % prog, prog)
    check(t, "what the program printed, without its escape sequences", got, "stopped (breakpoint); stack: main@1; vars: df=DataFrame total=1; output: red plain")
    # Completions whose start is counted from 0 (debugpy's), though blit asked for 1: after a dot, and a name alone.
    got = fake(t, "debug:program=%s;key:F5;debugwait:stopped;key:cmd+shift+y;text:df.desc;key:Tab;debugwait:answers;finddump;key:Escape;key:cmd+shift+y;text:tot;key:Tab;debugwait:answers;finddump;key:Return;debugwait:stopped;debugdump" % prog, prog)
    check(t, "evaluate: completions counted from 0 go where they should", got, "input [df.describe] 0 : ;; input [total] 0 : ;; blit: total = <total> ;; stopped (breakpoint); stack: main@1; vars: df=DataFrame total=1; output: red plain | total = <total>")
    # Tab straight after a dot: nothing of the word typed yet (debugpy's length 0), still counted from 0.
    got = fake(t, "debug:program=%s;key:F5;debugwait:stopped;key:cmd+shift+y;text:df.;key:Tab;debugwait:answers;finddump" % prog, prog)
    check(t, "evaluate: completions straight after a dot go after it", got, "pick [] 4 : >df.describe df.dtypes df.shape df.total")


def test_fake_breakpoints(t):
    # What the debugger says of the breakpoints: one on a blank line put
    # on the next (and kept there), one whose condition it refuses with
    # its message, one in a file that is not there "pending", one in a
    # library not loaded yet not verified until a breakpoint event says it
    # is (once the program goes on).
    F = fake_setup(t)
    two = t.write("fake/two", "one\n\nthree\n")
    t.write("fake/lib.py", "def twice(x):\n    return x + x\n")
    got = fake(t, "debug:program=%s;break:2;breakif:1;text:nope > 1;key:Return;key:Return;key:Return;open:%s/lib.py;break:2;open:%s/gone.py;break:1;open:%s;key:F5;debugwait:stopped;debugwait:answers;debugbreaks;debugpanel;debugrows:Breakpoints:5;key:F5;debugwait:stopped;debugwait:answers;debugbreaks" % (two, F, F, two), two)
    check(t, "breakpoints not verified (and why), and one moved", got, 'gone.py:1 unverified (pending); lib.py:2 unverified; two:1 unverified (No symbol "nope" in current context) if nope > 1; two:3 moved from 2; exception uncaught ;; Breakpoints 4 | ○ gone.py:1 not verified: pending | ○ lib.py:2 not verified | ◇ two:1 not verified: No symbol "nope" in current context, if nope > 1 | ● two:3 moved from line 2 ;; gone.py:1 unverified (pending); lib.py:2; two:1 unverified (No symbol "nope" in current context) if nope > 1; two:3 moved from 2; exception uncaught')
    # One moved onto a line that has one: one breakpoint, given again.
    got = fake(t, "debug:program=%s;break:2;break:3;key:F5;debugwait:stopped;debugwait:answers;debugbreaks" % two, two)
    got += " ;; " + breakpoints_asked(t)
    check(t, "one moved onto another: they are one", got, 'two:3; exception uncaught ;; [{"line":2},{"line":3}]} ;; [{"line":3}]}')
    # Breakpoint events: one made by the debugger (gdb's `break`), and taken away.
    got = fake(t, "debug:program=%s;break:3;key:F5;debugwait:stopped;debugbreaks;key:cmd+shift+y;text:break 1;key:Return;debugwait:answers;debugbreaks;key:cmd+shift+y;text:delete 2;key:Return;debugwait:answers;debugbreaks" % two, two)
    check(t, "breakpoints the debugger makes and takes away", got, "two:3; exception uncaught ;; blit: break 1 = Breakpoint 2 at 0x401136: file two, line 1. ;; two:1; two:3; exception uncaught ;; two:3; exception uncaught")
    # Disabled: Space on one in the Debug tab, Alt and a click on its dot,
    # and the command for the cursor's line, each again enabled; one
    # disabled is drawn so and not given to the debugger.
    got = fake(t, "debug:program=%s;break:1;break:3;debugpanel;debugpick:breaks:1;debugpanel;key:space;debugbreaks;debugrows:Breakpoints:3;key:F5;debugwait:stopped;debugwait:answers;breakclick:3,alt;debugwait:answers;debugbreaks;command:Enable or disable the breakpoint;debugwait:answers;debugbreaks" % two, two)
    got += " ;; " + breakpoints_asked(t)
    check(t, "a breakpoint disabled and enabled: Space, Alt-click, the command", got, 'two:1 off; two:3 ;; Breakpoints 2 | ● two:1 disabled | ● two:3 ;; two:1 off; two:3 off; exception uncaught ;; two:1; two:3 off; exception uncaught ;; [{"line":3}]} ;; []} ;; [{"line":1}]}')


def test_fake_a_values_file_goes_with_its_tab(t):
    # What a paused Python program wrote for a picture's tab is taken away
    # with the tab, not left in the temporary folder.
    F = fake_setup(t)
    t.write("fake/py/.venv/bin/python", '#!/bin/sh\nexec "%s"\n' % fakedap(t), 0o755)
    t.write("fake/py/one.py", "img = make()\n")
    t.write("fake/data/blit/debugpy/1.8.22/debugpy/__init__.py", "")
    os.makedirs(t.path("fake/data/blit/debugpy/1.8.22/debugpy/adapter"), exist_ok=True)
    os.makedirs(t.path("fake/tmp"))
    b = t.blit(F + "/py/one.py", size="1600x900", env={"PATH": t.path("fake/bin") + os.pathsep + t.env["PATH"], "XDG_DATA_HOME": F + "/data", "TMPDIR": F + "/tmp"})
    made = lambda: len(glob.glob(F + "/tmp/**/blit-picture-*.npy", recursive=True))
    b("workdir:%s/py;debug:program=%s/py/one.py;key:F5;debugwait:stopped;key:Home;key:Right;command:Show the array at the cursor as a picture;debugwait:answers;imagewait;frame" % (F, F))
    t.check("written for the tab", made(), 1)
    b("key:cmd+w;frame")
    t.check("gone with the tab", made(), 0)


def test_fake_a_slow_look_for_a_sanitizer(t):
    # A program that takes long to look at (another machine's grep of it,
    # held here till the session has begun): whether a sanitizer's runtime is
    # in it is known later, and its reports are stopped at from there.
    F = fake_setup(t)
    t.write("there/prog", "__asan_init\n")
    t.write("fake/bin/grep", '#!/bin/sh\nPATH="${PATH#*fake/bin:}"\ncase "$*" in *__asan_init*) n=0; while [ ! -e "%s/go" ] && [ $n -lt 90 ]; do sleep 0.1; n=$((n+1)); done;; esac\nexec /usr/bin/grep "$@"\n' % F, 0o755)
    t.write("there/.profile", 'PATH="%s/bin:$PATH"\n' % F)  # (its login shell's: a Mac's puts the system's folders first)
    env = {"PATH": t.path("fake/bin") + os.pathsep + t.env["PATH"], "BLIT_FAKE_DAP_LOG": flog(t), "BLIT_DEBUG_SANITIZED_WAIT_MS": "0"}
    b = t.blit(t.path("here/count.c"), size="1600x900", env=env)
    b("remotewait;debug:program=%s;key:F5;debugwait:stopped" % box(t, "/prog"))
    asked = lambda: any("__asan_on_error" in l for l in logged(t, "setFunctionBreakpoints"))
    t.check("not known as it stops", asked(), False)
    t.write("fake/go", "")
    for _ in range(200):
        if asked():
            break
        b("wait:50;frame")
    t.check("its reports' hooks, once it is known to be sanitized", asked(), True)


def test_fake_a_remote_program_looked_at_there(t):
    # Whether a program on another machine is sanitized is looked for there,
    # with a file of this one in front.
    F = fake_setup(t)
    t.write("there/prog", "__asan_init\n")
    t.write("fake/bin/grep", '#!/bin/sh\necho "$*" >>"%s/greps"\nPATH="${PATH#*fake/bin:}"\nexec /usr/bin/grep "$@"\n' % F, 0o755)
    t.write("there/.profile", 'PATH="%s/bin:$PATH"\n' % F)  # (its login shell's: a Mac's puts the system's folders first)
    fake(t, "remotewait;debug:program=%s;key:F5;debugwait:stopped" % box(t, "/prog"), t.path("here/count.c"))
    t.check("grep, on its machine", "__asan_init" in read(F + "/greps") if os.path.exists(F + "/greps") else "not run", True)


def test_fake_the_nan_hook_runs_the_next_one(t):
    # "Stop at the first NaN" puts a sitecustomize of blit's first on the
    # program's path: the one that was first runs all the same.
    F = fake_setup(t)
    t.write("fake/py/.venv/bin/python", '#!/bin/sh\n"%s" -c "" 2>"%s/said"\nexec "%s"\n' % (sys.executable, F, fakedap(t)), 0o755)
    t.write("fake/py/one.py", "x = 1\n")
    t.write("fake/hooks/sitecustomize.py", "open(%r, 'w').write('ran')\n" % (F + "/ran"))
    t.write("fake/data/blit/debugpy/1.8.22/debugpy/__init__.py", "")
    os.makedirs(t.path("fake/data/blit/debugpy/1.8.22/debugpy/adapter"), exist_ok=True)
    got = fake(t, "workdir:%s/py;debug:program=%s/py/one.py;command:Stop at the first NaN (on or off);key:F5;debugwait:stopped" % (F, F), F + "/py/one.py", env={"XDG_DATA_HOME": F + "/data", "PYTHONPATH": F + "/hooks"})
    t.check("the hook after blit's", read(F + "/ran") if os.path.exists(F + "/ran") else "not run: " + read(F + "/said"), "ran")
    # (What the toggle promises: a native program's stop only where there is a trap for it.)
    native_too = "The next debugging session stops at the first NaN" in got
    t.check("what is promised", native_too, os.uname().machine in ("x86_64", "AMD64"))


def test_fake_a_debugger_at_a_spaced_path(t):
    # A run configuration's gdb, its path quoted for its space: known as gdb
    # (its environment as gdb takes it).
    F, D = proj_setup(t)
    t.write("fake/Arm Tools/arm-none-eabi-gdb", '#!/bin/sh\nBLIT_FAKE_DAP_EARLY=1; export BLIT_FAKE_DAP_EARLY; exec "%s"\n' % fakedap(t), 0o755)
    conf(t, '{ "adapter": "\\"%s/Arm Tools/arm-none-eabi-gdb\\" -i dap" }' % F)
    fake(t, "workdir:%s;runconfdump;key:F5;debugwait:stopped" % D, D + "/prog")
    check(t, "its environment, as gdb's", (re.search(r'"env":(.)', launched(t)) or re.search("$", "")).group(0), '"env":{')


def test_fake_members_asked_for_twice(t):
    # A watch, and a value in the debug console, shut and opened again
    # before its members came: they are there once; shut, none.
    F = fake_setup(t)
    prog = F + "/prog"
    slow = {"BLIT_FAKE_DAP_SLOWVARS": "300"}
    start = "debug:program=%s;key:F5;debugwait:stopped;key:cmd+alt+y;text:df;key:Return;debugwait:answers;" % prog
    vim = "lua:blit.opt.editor.modal = true;" + start + "key:Escape;vim:k;"
    got = fake(t, vim + "key:Return;key:Return;key:Return;debugwait:answers;frame;docdump:9", prog, env=slow)
    t.check("a console value's: once", (got.count("0 = 'a'"), got.count("1 = 'b'")), (1, 1))
    got = fake(t, vim + "key:Return;key:Return;debugwait:answers;frame;docdump:9", prog, env=slow)
    t.check("shut before they came: none", got.count("0 = 'a'"), 0)


def test_fake_a_session_behind_that_breaks(t):
    # The debugger of a session not in front ends of itself: why is said.
    F = fake_setup(t)
    prog = F + "/prog"
    got = fake(t, "debug:program=%s;key:F5;debugwait:stopped;key:cmd+alt+y;text:die 3000;key:Return;command:Start another debugging session;debugwait:stopped;messagewait:prog: the debugger broke;debugdump" % prog, prog)
    t.check("said", "messagewait:" not in got and "blit: prog: the debugger broke" in got, True)
    t.check("the one in front as it was", got.split(" ;; ")[-1].split(";")[0], "stopped (breakpoint)")


def test_fake_a_restart_is_its_sessions(t):
    # Restart, which builds first: another session chosen while it builds is
    # left alone, the one that was in front is the one begun again.
    F, D = proj_setup(t)
    t.write("fake/proj/Makefile", "one:\n\techo built >>log\n\twhile [ ! -e go ] && [ $$(wc -l <log) -gt 1 ]; do sleep 0.05; done\n")
    t.write("fake/proj/.blit/run.json", '{ "configurations": [ { "name": "p", "program": "prog", "build": "make one" } ] }\n')
    b = t.blit(D + "/prog", size="1600x900", env={"PATH": t.path("fake/bin") + os.pathsep + t.env["PATH"], "BLIT_FAKE_DAP_LOG": flog(t)})
    b("workdir:%s;runconfdump;key:F5;debugwait:stopped;debugattach:4242;debugwait:stopped" % D)
    first = b.last("debugdump")
    b("debugpanel;debugpick:sessions:2;debugwait:stopped;key:cmd+shift+F5")
    drive.wait_for(lambda: len(read(D + "/log").split()) == 2, 20)
    b("debugpanel;debugpick:sessions:2;frame")  # (no debugwait: it waits for the build too)
    t.write("fake/proj/go", "")
    for _ in range(200):
        if len(logged(t, "launch")) + len(logged(t, "attach")) == 3:
            break
        b("wait:50;frame")
    t.check("two sessions", first.startswith("sessions: "), True)
    t.check("the program's launched again, the process attached to left alone", (len(logged(t, "launch")), len(logged(t, "attach"))), (2, 1))


def test_fake_watching_the_same_name_in_two_frames(t):
    # gdb, w on a variable: another frame's of the same name is another
    # watchpoint; the same one again takes it away.
    F = fake_setup(t)
    env = {"BLIT_FAKE_DAP_GDB": "1", "BLIT_FAKE_DAP_DEEP": "2"}
    start = "debug:program=%s/prog;key:F5;debugwait:stopped;debugpanel;debugpick:vars:total;key:w;debugwait:answers;" % F
    got = fake(t, start + "debugpick:stack:2;debugwait:answers;debugpick:vars:total;key:w;debugwait:answers;debugrows:Writes watched:3", env=env)
    t.check("both watched", (got.split(" ;; ")[-1].count("\u25c9 total"), len([l for l in logged(t, "evaluate") if "watch -l total" in l])), (2, 2))
    got = fake(t, start + "key:w;debugwait:answers;debugrows:Writes watched:3", env=env)
    t.check("the same one again: no longer", got.split(" ;; ")[-1], "no Writes watched")


def test_fake_memory_written_and_disassembly(t):
    F = fake_setup(t)
    env = {"BLIT_FAKE_DAP_MEMORY": "1"}
    start = "debug:program=%s/prog;key:F5;debugwait:stopped;" % F
    write = "command:Show memory at\u2026;text:0x2000;key:Return;debugwait:answers;frame;command:Write to memory at the cursor\u2026;text:%s;key:Return;debugwait:answers"
    got = fake(t, start + write % "2a 0" + ";frame;finddump", env=env)
    t.check("half a byte typed: said under it, nothing written", ("[2a 0]" in got and "(Not whole bytes" in got, len(logged(t, "writeMemory"))), (True, 0))
    got = fake(t, start + "command:Show memory at\u2026;text:failing;key:Return;debugwait:answers;frame;finddump", env=env)
    t.check("an address the debugger will not evaluate: why, under it", ("[failing]" in got, "(failing: can't evaluate" in got), (True, True))
    fake(t, start + write % "2a 00", env=env)
    t.check("whole bytes: written", logged(t, "writeMemory"), ['writeMemory {"memoryReference":"0x2000","data":"KgA="}'])
    # Enter on an instruction's breakpoint: the disassembly, there; the frame's again at the next stop.
    got = fake(t, start + "command:Show the disassembly;debugwait:answers;" + "key:Down;" * 6 + "key:F9;debugwait:answers;debugdisasm;debugpanel;debugpick:instructions:1;debugwait:answers;frame;debugdisasm;key:F5;debugwait:stopped;debugwait:answers;frame;debugdisasm", env=env)
    at = [(re.search(r"insn [0-9a-f]+", l) or re.search("$", l)).group(0) for l in got.split(" ;; ")[-3:]]
    t.check("the instruction broken at, then it from the Debug tab, then the frame's", (at[0] != "insn 1000", at[1] == at[0], at[2]), (True, True, "insn 1000"))


REGISTERS_SVD = """<device><name>TOY</name><width>32</width><size>32</size><peripherals>
<peripheral><name>TMR</name><description>Timer</description><baseAddress>0x2000</baseAddress><registers>
<register><name>COUNT</name><description>Its count</description><addressOffset>0</addressOffset><size>64</size><fields><field><name>HIGH</name><bitRange>[63:32]</bitRange></field><field><name>LOW</name><bitRange>[31:0]</bitRange></field></fields></register>
<register><name>CTRL</name><description>Control</description><addressOffset>8</addressOffset></register>
</registers></peripheral></peripherals></device>
"""


def fake_board(t, board):
    """fw/, a run configuration of a board that QEMU stands in for, its gdb the stand-in's."""
    F = fake_setup(t)
    t.write("fake/bin/qemu-system-arm", "#!/bin/sh\nexit 0\n", 0o755)
    t.write("fw/fw.elf", "an ELF\n")
    t.write("fw/main.c", "unsigned long long now(void) { return TMR->COUNT; }\n")
    t.write("fw/toy.svd", REGISTERS_SVD)
    t.write("fw/.blit/run.json", json.dumps({"configurations": [{"name": "fw", "program": "fw.elf", "board": dict(board, debug={"preset": "qemu", "machine": "mps2-an385", "gdb": F + "/bin/gdb"})}]}))
    return t.path("fw")


def test_fake_a_boards_registers(t):
    # A register of 64 bits, in the Peripherals tab and under the mouse: all
    # of it in both; and every register opened read before the tab is made.
    W = fake_board(t, {"chip": "toy", "svd": "toy.svd"})
    got = fake(t, "workdir:%s;runconfdump;key:F5;debugwait:stopped;command:Show the peripherals;frame;key:Down;key:Return;debugwait:answers;frame;periphdump;open:%s/main.c;frame;key:End;" % (W, W) + "key:Left;" * 5 + "key:cmd+I;debugwait:answers;frame;hoverdump:text",
               W + "/main.c", env={"BLIT_FAKE_DAP_MEMORY": "1", "BLIT_FAKE_DAP_GDB": "1"})
    parts = got.split(" ;; ")
    t.check("the tab's", [l.strip() for l in parts[-2].split("|")][2:7], ["COUNT  0x00002000  = 0x0706050403020100  Its count", "HIGH [63:32] = 0x07060504", "LOW [31:0] = 0x03020100", "CTRL  0x00002008  = 0x0b0a0908  Control"])
    t.check("the hover's", [l.strip() for l in parts[-1].split(" / ")][-3:], ["= 0x0706050403020100", "HIGH = 0x07060504", "LOW = 0x03020100"])


def test_fake_a_qemu_replay_restarted(t):
    # A QEMU recording's replay restarted, the new one begun once the old
    # one's gdb has gone: a replay still, which steps back.
    W = fake_board(t, {"chip": "toy"})
    t.write("cache/qemu-rr/one/rec.bin", "recorded")
    got = fake(t, "workdir:%s;runconfdump;command:Replay a QEMU recording\u2026;debugwait:stopped;key:cmd+shift+F5;debugwait:stopped;debugwait:answers;command:Step back;debugwait:stopped;debugdump" % W, W + "/main.c", env={"BLIT_FAKE_DAP_GDB": "1"})
    t.check("two sessions, the second stepped back in", (len(logged(t, "attach")), len([l for l in logged(t, "evaluate") if "reverse-" in l])), (2, 1))
    t.check("nothing refused", "Stepping back is a recording's" in got, False)


def test_fake_a_chips_pack_fetched_meanwhile(t):
    # A board with no SVD has its core's peripherals; once the chip's pack
    # is fetched, the Peripherals tab has the chip's, in the same session.
    import http.server
    import threading
    web = t.path("web")
    os.makedirs(web)

    class Quiet(http.server.SimpleHTTPRequestHandler):
        def __init__(self, *a, **kw):
            super().__init__(*a, directory=web, **kw)

        def log_message(self, *a):
            pass
    W = fake_board(t, {"chip": "STM32F407VGT6"})
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Quiet)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    base = "http://127.0.0.1:%d/" % server.server_address[1]
    try:
        t.write("web/index.pidx", '<?xml version="1.0"?>\n<index><pindex>\n<pdsc url="%s" vendor="Acme" name="STM32F4xx_DFP" version="1.0.0"/>\n</pindex></index>\n' % base)
        t.write("web/Acme.STM32F4xx_DFP.pdsc", '<?xml version="1.0"?>\n<package><vendor>Acme</vendor><name>STM32F4xx_DFP</name><devices><family Dfamily="STM32F4 Series" Dvendor="STMicroelectronics:13">'
                '<subFamily DsubFamily="STM32F407"><debug svd="SVD/STM32F407.svd"/><device Dname="STM32F407VG"/></subFamily></family></devices></package>\n')
        with zipfile.ZipFile(web + "/Acme.STM32F4xx_DFP.1.0.0.pack", "w") as z:
            z.writestr("SVD/STM32F407.svd", REGISTERS_SVD)
        t.init(INIT + 'blit.opt.docs.pdfs = {}\nblit.opt.docs.packs = "%sindex.pidx"\n' % base)
        got = fake(t, "workdir:%s;runconfdump;key:F5;debugwait:stopped;command:Show the peripherals;frame;periphdump;command:Find the pack for this chip\u2026;packwait;frame;key:Return;packwait;frame;periphdump" % W,
                   W + "/main.c", env={"BLIT_FAKE_DAP_MEMORY": "1", "BLIT_FAKE_DAP_GDB": "1", "BLIT_FAKE_DAP_CORTEX": "1"})
        tabs = [p.split("|")[0] for p in got.split(" ;; ") if "peripherals|" in p]
        t.check("the core's, then the chip's", tabs, ["Cortex-M core (no SVD: board.svd names the chip's) \u00b7 4 peripherals", "TOY \u00b7 5 peripherals"])
    finally:
        server.shutdown()


def test_fake_a_logpoints_hits_kept(t):
    # The hits of a logpoint gone over a recording, in a table: the file
    # stays as it was once the recording has stopped and there are none.
    F = fake_setup(t)
    two = t.write("fake/two", "one\ntwo\nthree\n")
    got = fake(t, "debug:program=%s;break:1;breakif:2;key:Return;key:Return;text:i={i};key:Return;key:F5;debugwait:stopped;command:Record the run from here, to step back (on or off);debugwait:answers;sweep:2;debugwait:stopped;debugwait:answers;"
                  "command:Open the logpoint's hits as a table;settle;frame;open:%s;command:Record the run from here, to step back (on or off);debugwait:answers;command:Open the logpoint's hits as a table;settle" % (two, two), two, env={"BLIT_FAKE_DAP_GDB": "1"})
    files = glob.glob(t.path("cache/hits/*.csv"))
    t.check("its table", [read(f) for f in files], ["hit,i\n1,3\n2,4\n"])
    t.check("asked for again: none", "No logpoint has gone over a recording" in got, True)


def test_fake_a_wave_chosen_while_anothers_lanes_are_read(t):
    # Two waves chosen one after the other, the first's lanes not come yet:
    # the second's are asked for once they have, for the tab of the waves.
    F = fake_setup(t)
    prog = F + "/prog"
    fake(t, "debug:program=%s;key:F5;debugwait:stopped;debugwait:answers;command:Show the GPU's waves;debugwait:answers;debugpanel;debugpick:waves;debugpick:threads:9;debugpick:threads:11;debugwait:stopped;debugwait:answers;debugwait:answers" % prog,
         prog, env={"BLIT_FAKE_DAP_WAVES": "12", "BLIT_FAKE_DAP_SLOWGPU": "700"})
    t.check("lanes asked for: the stop's, the first's, the second's", len([l for l in logged(t, "evaluate") if "p/x $exec" in l]), 3)


def test_fake_a_live_watch_deleted_with_its_error(t):
    # A board whose server does not answer while it runs: said in the live
    # watch, and no more once nothing is watched.
    W = fake_board(t, {"chip": "toy"})
    b = t.blit(W + "/main.c", size="1600x900", env={"PATH": t.path("fake/bin") + os.pathsep + t.env["PATH"], "BLIT_FAKE_DAP_LOG": flog(t), "BLIT_FAKE_DAP_GDB": "1"})
    b("workdir:%s;runconfdump;command:Watch live\u2026;text:total;key:Return;key:F5;debugwait:stopped;debugwait:answers;command:Show the live watch;frame" % W)

    def until(there):
        for _ in range(100):
            shown = b.last("wait:50;frame;livedump")
            if ("refused" in shown) == there:
                break
        return shown
    t.check("not answered: said", "refused" in until(True), True)
    b("key:Down;key:Down;key:Down;key:Delete;frame")
    left = until(False)
    t.check("deleted, and its error with it", ("total" in left, "refused" in left), (False, False))


def test_fake_long_values_cut_at_a_character(t):
    F = fake_setup(t)
    t.write("fake/prog", "total\n")
    got = fake(t, "debug:program=%s/prog;key:F5;debugwait:stopped;debugwait:answers;frame;debuginline" % F, F + "/prog", env={"BLIT_FAKE_DAP_VALUE": "\u00e9" * 60})
    t.check("no half of one", re.search("total = \u00e9+\u2026", got) is not None, True)


def test_fake_let_go_of_when_the_debugger_breaks(t):
    # A process attached to, stopped by a debugger that ends of itself, is told to go on.
    F = fake_setup(t)
    p = subprocess.Popen(["sleep", "60"])
    try:
        os.kill(p.pid, signal.SIGSTOP)
        state = lambda: subprocess.run(["ps", "-o", "stat=", "-p", str(p.pid)], capture_output=True, text=True).stdout.strip()[:1]
        drive.wait_for(lambda: state() == "T")
        fake(t, "debugattach:%d;debugwait:stopped;key:cmd+alt+y;text:die 0;key:Return;debugwait:idle" % p.pid)
        drive.wait_for(lambda: state() != "T", 5)
        t.check("going on", state() != "T", True)
    finally:
        p.kill()
        p.wait()


def test_fake_the_keys_as_they_are_now(t):
    # The Debug tab's controls name the keys their commands have, as
    # init.lua's blit.keys has them.
    F = fake_setup(t)
    start = "debug:program=%s/prog;key:F5;debugwait:stopped;debugpanel;frame;" % F
    # (Wide enough to have the keys beside them.)
    b = t.blit(t.path("here/count.c"), size="1600x900", env={"PATH": t.path("fake/bin") + os.pathsep + t.env["PATH"]})
    b(start)
    was = b.last("debugrows:controls:9")
    b("lua:blit.keys['Step over'] = '<C-S-y>'")
    now = b.last("debugrows:controls:9")
    t.check("Step over's key, moved", ("F10" in was, "F10" in now, was != now), (True, False, True))


def test_fake_cores_the_system_keeps(t):
    # The cores a Mac leaves in /cores, listed, the newest first; another by its path.
    F = fake_setup(t)
    for i, name in enumerate(("core.11", "core.22")):
        t.write("fake/cores/" + name, "\x7fELF core")
        os.utime(F + "/cores/" + name, (1700000000 + i * 86400, 1700000000 + i * 86400))
    t.write("fake/bin/coredumpctl", "#!/bin/sh\nexit 1\n", 0o755)
    got = fake(t, "command:Debug a core file\u2026;settle;frame;finddump;key:Return;settle;frame;finddump", env={"BLIT_CORES_DIR": F + "/cores"})
    parts = got.split(" ;; ")
    t.check("the list", (parts[0].find("core.22") >= 0 and parts[0].find("core.22") < parts[0].find("core.11"), "Another core file" in parts[0]), (True, True))
    t.check("chosen: the program it is of, asked", parts[-1].startswith("open [@/fake/cores/]"), True)


def test_fake_cxx_exceptions_offered(t):
    # C++'s throw and catch are offered where the project has C++, wherever
    # in it that is; not in C's.
    F, D = proj_setup(t)
    t.write("fake/proj/.blit/run.json", '{ "configurations": [ { "name": "p", "program": "prog" } ] }\n')
    t.write("fake/proj/src/main.c", "")
    go = "workdir:%s;runconfdump;key:F5;debugwait:stopped;debugpanel;debugrows:Exceptions:9" % D
    env = {"BLIT_FAKE_DAP_CPP": "1"}
    t.check("C alone", "C++" in fake(t, go, D + "/prog", env=env), False)
    t.write("fake/proj/engine/render/draw.cc", "")
    t.check("C++ in engine/", "C++" in fake(t, go, D + "/prog", env=env), True)


def test_fake_gpu_waves(t):
    # rocgdb's GPU waves (two thousand, and three threads of the program's
    # own; stopped in a wave): the waves one row with their count, opened to
    # list them below the variables, the wave that stopped under it all the
    # same; a wave chosen from the list is under it too.
    F = fake_setup(t)
    prog = F + "/prog"
    waves = {"BLIT_FAKE_DAP_WAVES": "2000"}
    got = fake(t, "debug:program=%s;key:F5;debugwait:stopped;debugwait:answers;debugdump;debugpanel;debugrows:Threads:9;debugpick:waves;debugrows:Threads:9;debugrows:Variables:7" % prog, prog, env=waves)
    check(t, "GPU waves: one row, the stopped one under it, the stack and variables above the list", got, "stopped (breakpoint); threads: 2003, #1004 shown (2000 GPU waves; shown: GPU wave (250,0,0)/0); stack: vadd@1; vars: df=DataFrame total=1; output: red plain ;; Threads 2003 | vadd | vadd | vadd | ▸ GPU waves 2000 | ▸ GPU wave (250,0,0)/0 breakpoint | Call stack 1 | ▸ vadd prog:1 | Variables ;; Threads 2003 | vadd | vadd | vadd | ▾ GPU waves 2000 | ▸ GPU wave (250,0,0)/0 breakpoint | Call stack 1 | ▸ vadd prog:1 | Variables ;; Variables | ▾ Locals | df = DataFrame | total = 1 | GPU waves 2000 | GPU wave (0,0,0)/0 | GPU wave (0,0,0)/1")
    got = fake(t, "debug:program=%s;key:F5;debugwait:stopped;debugwait:answers;debugpanel;debugpick:waves;debugpick:threads:5;debugwait:stopped;key:Left;debugrows:Threads:8;debugdump" % prog, prog, env=waves)
    check(t, "a wave chosen from the list: its stack, and it is under the waves' row with the one that stopped", got, "Threads 2003 | vadd | vadd | vadd | ▸ GPU waves 2000 | GPU wave (250,0,0)/0 breakpoint | ▸ GPU wave (0,0,0)/0 | Call stack 1 ;; stopped (breakpoint); threads: 2003, #4 shown (2000 GPU waves; shown: GPU wave (0,0,0)/0); stack: vadd@1; vars: df=DataFrame total=1; output: red plain")


def test_fake_debug_console(t):
    F = fake_setup(t)
    prog = F + "/prog"
    # The debug console: a line to the debugger's command line, its answer
    # under it (a value with members opened a level, as the Variables view
    # opens it), one refused as an error; the lines typed before with Up and
    # Down (and what was being typed kept); Cmd+F over its lines. Its view
    # follows the line typed on, from the first (its split just made). F5 from
    # there shows where it stopped in the split above, the keyboard staying.
    got = fake(t, "debug:program=%s;key:F5;debugwait:stopped;key:cmd+alt+y;text:df;key:Return;debugwait:answers;text:nope;key:Return;debugwait:answers;frame;rowsdump:1;docdump:8;text:to;key:Up;docdump:0;key:Up;docdump:0;key:Up;key:Down;key:Down;docdump:0;key:Down;docdump:0;key:F5;debugwait:stopped;tabsdump;key:cmd+f;text:shape;finddump" % prog, prog)
    check(t, "the debug console: scrolled to the line typed on; a value opened a level, an error, the history, F5, Cmd+F", got, "rows | # df ;; Debug console ;;   red plain ;;   › df ;;   ▾ DataFrame ;;     shape = (3, 2)  (tuple) ;;     ▸ columns = Index(['a', 'b'])  (Index) ;;   › nope ;;   NameError: name 'nope' is not defined ;; > › | ;; Debug console ;; > › nope| ;; Debug console ;; > › df| ;; Debug console ;; > › to| ;; Debug console ;; > › to| ;; Debug console ;; file [shape] 1 of 1 at 33-38")
    # A line the program has not ended yet (its prompt) is shown above the
    # line typed on, as it is; and the console has no line numbers.
    got = fake(t, "debug:program=%s;key:F5;debugwait:stopped;key:cmd+alt+y;frame;docdump:3;gutterdump" % prog, prog, env={"BLIT_FAKE_DAP_PROMPT": "Name? "})
    check(t, "the debug console: a line not ended shown, and no line numbers", got, "Debug console ;;   red plain ;;   Name?  ;; > › | ;; gutter none")
    # What the debugger says of itself ("console" output: lldb-dap 23's
    # lines as it starts, on Linux) is the debug console's alone, not the
    # program's output; and a breakpoint's stop is "breakpoint", without the
    # number lldb-dap 23 gives it as its text (the stand-in gives it always).
    says = {"BLIT_FAKE_DAP_SAYS": 'To get started with the debug console try "<variable>", "<lldb-cmd>" or "help [<lldb-cmd>]"|Attached to process 4242.'}
    got = fake(t, "debug:program=%s;key:F5;debugwait:stopped;debugdump;key:cmd+alt+y;frame;docdump:4" % prog, prog, env=says)
    check(t, "the debugger's own word: the debug console's, not the program's output", got, 'stopped (breakpoint); stack: main@1; vars: df=DataFrame total=1; output: red plain ;; Debug console ;;   To get started with the debug console try "<variable>", "<lldb-cmd>" or "help [<lldb-cmd>]" ;;   Attached to process 4242. ;;   red plain ;; > › |')
    # With Vim's keys: Esc leaves the line, k goes up over the lines, Enter
    # opens the value there a level more (and again shuts it), i comes back.
    got = fake(t, "lua:blit.opt.editor.modal = true;debug:program=%s;key:F5;debugwait:stopped;key:cmd+alt+y;text:df;key:Return;debugwait:answers;key:Escape;vim:k;key:Return;debugwait:answers;docdump:3;key:Return;text:i;text:ok;docdump:2" % prog, prog)
    check(t, "the debug console with Vim's keys: a member opened from the lines above, and back to the line", got, "Debug console ;;   › df ;;   ▾ DataFrame ;;     shape = (3, 2)  (tuple) ;; > |  ▾ columns = Index(['a', 'b'])  (Index) ;;       0 = 'a'  (str) ;;       1 = 'b'  (str) ;;   ›  ;; Debug console ;;     shape = (3, 2)  (tuple) ;;     ▸ columns = Index(['a', 'b'])  (Index) ;; > › ok|")
    # Ctrl+` from it opens a terminal beside it, in the same split (what is
    # typed next is the shell's, never Vim's in the file above), and
    # Cmd+Option+Y brings the console back to the front.
    got = fake(t, "debug:program=%s;key:F5;debugwait:stopped;key:cmd+alt+y;dump;key:ctrl+`;dump;key:cmd+alt+y;dump" % prog, prog)
    check(t, "Ctrl+` from the debug console: a terminal beside it; Cmd+Option+Y: the console again", got, "V([prog*] / >[Debug console*])0.70 ;; V([prog*] / >[Debug console Terminal*])0.70 ;; V([prog*] / >[Debug console* Terminal])0.70")
    # A monitor line (a gdb server's command: OpenOCD's, a probe's) goes to
    # gdb as it is; to lldb-dap as its command for it (above, on a Mac).
    fake(t, "debug:program=%s;key:F5;debugwait:stopped;key:cmd+alt+y;text:monitor reset halt;key:Return;debugwait:answers" % prog, env={"BLIT_FAKE_DAP_GDB": "1"})
    got = "\n".join(logged(t, "evaluate"))
    check(t, "a monitor line to gdb: as it is", got, 'evaluate {"expression":"monitor reset halt","frameId":1,"context":"repl"}')


def test_fake_exceptions(t):
    # Exceptions (the stand-in has debugpy's filters): uncaught on, as the
    # debugger has it; stopped at one, what it is, its stack trace and the
    # one it was raised while handling, in the Debug tab and after its line.
    F = fake_setup(t)
    raises = t.write("fake/raises", 'raise ValueError("bad value")\n')
    got = fake(t, "debug:program=%s;key:F5;debugwait:stopped;debugbreaks;debugdump;frame;debuginline" % raises, raises)
    check(t, "an exception stopped at: what the debugger says of it", got, "exception uncaught ;; stopped (exception: ValueError); exception: ValueError: bad value |   File \"@/fake/raises\", line 1, in <module> |     raise ValueError(\"bad value\") | ValueError: bad value | caused by KeyError: 'k' |   File \"@/fake/raises\", line 1, in <module> |     d[\"k\"]; stack: main@1; vars: df=DataFrame total=1 ;; 1: ◀ exception: ValueError: bad value")
    # gdb's way: a breakpoint of its own for each filter on (its
    # catchpoints, in its answer), and at one's stop "breakpoint", with that
    # one's id: an exception all the same, the filter's label what it is
    # (gdb has no exceptionInfo to ask), in the Debug tab and after its line.
    got = fake(t, "debug:program=%s;key:F5;debugwait:stopped;debugdump;frame;debuginline" % raises, raises, env={"BLIT_FAKE_DAP_GDB": "1"})
    got += " ;; %d" % len(logged(t, "exceptionInfo"))
    check(t, "an exception filter's breakpoint (gdb's): an exception, the filter's label what it is", got, "stopped (exception); exception: Uncaught Exceptions; stack: main@1; vars: df=DataFrame total=1 ;; 1: ◀ exception: Uncaught Exceptions ;; 0")
    # Uncaught off (Enter on it in the Debug tab): it is not stopped at, and
    # what the program wrote as errors is in the console.
    got = fake(t, "debug:program=%s;key:F5;debugwait:stopped;debugpanel;debugpick:exceptions:2;key:shift+F5;debugwait:idle;debugbreaks;key:F5;debugwait:idle;debugdump;key:cmd+alt+y;docdump:3" % raises, raises)
    check(t, "an exception not stopped at", got, "no breakpoints ;; idle; output: Traceback (most recent call last): | ValueError: bad value | [exited with code 1] ;; Debug console ;;   Traceback (most recent call last): ;;   ValueError: bad value ;;   [exited with code 1] ;; > › |")
    # A condition on one (Shift+F9 there), sent with the debugger's filter options.
    got = fake(t, "debug:program=%s/prog;key:F5;debugwait:stopped;debugpanel;debugpick:exceptions:1;debugpanel;key:shift+F9;text:isinstance(e, KeyError);key:Return;debugwait:answers;debugbreaks" % F)
    got += " ;; " + (logged(t, "setExceptionBreakpoints") or [""])[-1]
    check(t, "an exception's condition", got, 'exception raised if isinstance(e, KeyError); exception uncaught ;; setExceptionBreakpoints {"filters":["uncaught"],"filterOptions":[{"filterId":"raised","condition":"isinstance(e, KeyError)"}]}')
    # A debugger that says no defaults: none on; but for a .py program
    # (debugpy, the stand-in here as the project's Python starts it),
    # uncaught on and raised off.
    t.write("fake/py/.venv/bin/python", '#!/bin/sh\nexec "%s"\n' % fakedap(t), 0o755)
    t.write("fake/py/one.py", "print(1)\n")
    nodefaults = {"BLIT_FAKE_DAP_NODEFAULTS": "1"}
    c = fake(t, "debug:program=%s/prog;key:F5;debugwait:stopped;debugbreaks" % F, env=nodefaults)
    # (blit's copy of debugpy already unpacked, in a data folder of the
    # test's own: nothing is fetched, whatever this machine has.)
    t.write("fake/data/blit/debugpy/1.8.22/debugpy/__init__.py", "")
    os.makedirs(t.path("fake/data/blit/debugpy/1.8.22/debugpy/adapter"), exist_ok=True)
    got = fake(t, "workdir:%s/py;debug:program=%s/py/one.py;key:F5;debugwait:stopped;debugbreaks" % (F, F), F + "/py/one.py", env=dict(nodefaults, XDG_DATA_HOME=F + "/data"))
    check(t, "no defaults: none on, but debugpy's uncaught", c + " ;; " + got, "no breakpoints ;; exception uncaught")


def test_fake_kept_in_the_session(t):
    # Kept in the folder's session: the exceptions chosen, and the lines
    # typed in the console (Up brings them back after a restart).
    F = fake_setup(t)
    os.makedirs(F + "/proj")
    fake(t, "folder:%s/proj;debug:program=%s/prog;key:F5;debugwait:stopped;debugpanel;debugpick:exceptions:1;key:cmd+alt+y;text:df;key:Return;debugwait:answers;text:total;key:Return;debugwait:answers;quit" % (F, F))
    kept = []
    for s in sorted(glob.glob(t.path("sessions", "*"))):
        kept += [l.replace("\t", " ") for l in read(s).split("\n") if re.match(r"^(exception|console)\t", l)]
    got = fake(t, "folder:%s/proj;debug:program=%s/prog;key:F5;debugwait:stopped;debugbreaks;key:cmd+alt+y;key:Up;docdump:0;key:Up;docdump:0" % (F, F))
    check(t, "kept: the exceptions chosen, the console's lines", " ;; ".join(kept) + " ;; " + got, "exception raised 1  ;; console df ;; console total ;; exception raised; exception uncaught ;; Debug console ;; > › total| ;; Debug console ;; > › df|")


def conf(t, debug):
    t.write("fake/proj/.blit/run.json", '{ "configurations": [ { "name": "p", "program": "prog", "args": ["one"], "env": { "FAKE_ENV": "yes" }, "debug": %s } ] }\n' % debug)


def launched(t):
    out = []
    for l in read(flog(t)).split("\n"):
        l = l.replace(t.dir, "@")
        m = re.match(r"^(launch|attach) (.*)$", l)
        if m:
            out.append(m.group(2).replace('"enableAutoVariableSummaries":true,', "", 1))
    return "\n".join(out)


def after_first(got):
    """What the run printed after its first line (runconfdump's)."""
    return got.split(" ;; ", 1)[1] if " ;; " in got else got


def proj_setup(t):
    F = fake_setup(t)
    D = F + "/proj"
    os.makedirs(D + "/.blit")
    shutil.copy(F + "/prog", D + "/prog")
    return F, D


def test_fake_run_configuration(t):
    # A run configuration's "debug": its arguments laid over those blit sends
    # (an object's members merged, all the way down: the rest take the place
    # of blit's), and its commands for the debugger once the session has
    # started, each one's answer said (or why there is none).
    F, D = proj_setup(t)
    conf(t, '{ "arguments": { "stopOnEntry": true, "args": ["two"], "more": { "a": 1 } }, "after": ["settings set target.x 1", "fail here"] }')
    got = fake(t, "workdir:%s;runconfdump;key:F5;debugwait:stopped;debugdump" % D, D + "/prog")
    got = after_first(got) + " ;; " + launched(t)
    check(t, "a run configuration's debug: its arguments over blit's, its commands once it has started", got, "stopped (breakpoint); stack: main@1; vars: df=DataFrame total=1; output: <settings set target.x 1> | fail here: can't evaluate expressions when the process is running. | red plain ;; " + '{"program":"@/fake/proj/prog","args":["two"],"cwd":"@/fake/proj","env":["FAKE_ENV=yes"],"stopOnEntry":true,"more":{"a":1}}')
    # (Attaching, as to a gdb server: what it attaches to is its arguments'; Shift+F5 lets it go.)
    conf(t, '{ "request": "attach", "arguments": { "target": "localhost:3333" } }')
    got = fake(t, "workdir:%s;runconfdump;key:F5;debugwait:stopped;key:shift+F5;debugwait:idle;debugdump" % D, D + "/prog")
    got = after_first(got) + " ;; " + launched(t) + " ;; " + "\n".join(logged(t, "disconnect"))
    check(t, "a run configuration that attaches", got, 'idle ;; {"program":"@/fake/proj/prog","cwd":"@/fake/proj","target":"localhost:3333"} ;; disconnect {"terminateDebuggee":false}')
    # Its commands once it is attached, connected to the target it names,
    # where `monitor reset halt` reaches the gdb server: gdb (gdb 18, as the
    # stand-in has it) attaches only once it is configured, and answers the
    # attach then.
    conf(t, '{ "request": "attach", "arguments": { "target": "localhost:3333" }, "after": ["monitor reset halt"] }')
    got = fake(t, "workdir:%s;runconfdump;key:F5;debugwait:stopped;debugdump;key:shift+F5;debugwait:idle" % D, D + "/prog", env={"BLIT_FAKE_DAP_GDB": "1"})
    asked = [m.group(1) for m in (re.match(r"^(attach|configurationDone|evaluate)( .*)?$", l) for l in read(flog(t)).split("\n")) if m]
    got = after_first(got) + " ;; " + " ".join(asked)
    check(t, "an attach's commands once it is attached (gdb: after it is configured)", got, "stopped (breakpoint); stack: main; vars: df=DataFrame total=1; output: <monitor reset halt> ;; attach configurationDone evaluate")
    # (A debugger of its own, a command line: run as written.)
    t.write("fake/mydap", '#!/bin/sh\necho "mydap $*" >"%s/ran"\nexec "%s"\n' % (F, fakedap(t)), 0o755)
    conf(t, '{ "adapter": "%s/mydap --verbose" }' % F)
    got = fake(t, "workdir:%s;runconfdump;key:F5;debugwait:stopped;debugdump" % D, D + "/prog")
    got = after_first(got) + " ;; " + read(F + "/ran").rstrip("\n")
    check(t, "a run configuration's own debugger", got, "stopped (breakpoint); stack: main@1; vars: df=DataFrame total=1; output: red plain ;; mydap --verbose")


def test_a_hover_left_before_its_value_came(t):
    # The value under the mouse, asked of the debugger, and the mouse gone
    # elsewhere before the answer: it is not shown then.
    F = fake_setup(t)
    t.write("fake/late.c", "int late_value;\n\n\n\nint x;\n")
    ask = "frame;debug:program=" + F + "/prog;key:F5;debugwait:stopped;open:" + F + "/late.c;frame;mouse:@0,6;wait:1000;frame;%sdebugwait:answers;frame;hoverdump:text"
    t.check("its value", fake(t, ask % "").split(" ;; ")[-1], "late_value = 7 / int  \u00b7  the debugger's value now")
    t.check("the mouse gone before that", fake(t, ask % "mouse:@3,1;").split(" ;; ")[-1], "no hover")


def hide(t, *names):
    """The PATH without some programs (the machine's lldb-dap, where it has
    one: a Linux box with lldb; arm-none-eabi-gdb, which the cases below say
    is not installed, whether or not it is): each folder one is in stood in
    for by one of links to the rest of that folder's programs."""
    out, n = [], 0
    key = re.sub(r"[^a-z]", "-", " ".join(names))
    for p in t.env["PATH"].split(os.pathsep):
        if any(os.path.lexists(os.path.join(p, x)) for x in names):
            n += 1
            h = t.path("hidden-" + key, str(n))
            if not os.path.isdir(h):
                os.makedirs(h)
                for f in os.listdir(p):
                    if f not in names:
                        os.symlink(os.path.join(p, f), os.path.join(h, f))
            p = h
        out.append(p)
    return os.pathsep.join(out)


def linux(t, gdb, lldb_dap, script, file=None):
    """As fake, on "Linux": gdb that version (none: no gdb), lldb-dap there
    if lldb_dap; what the run printed after its first line, then what ran."""
    L = t.path("linux")
    shutil.rmtree(L, ignore_errors=True)
    os.makedirs(L + "/bin")
    dap = fakedap(t)
    t.write("linux/bin/uname", '#!/bin/sh\nif [ "$1" = -s ]; then echo Linux; else echo "Linux box 6.12.1"; fi\n', 0o755)
    if gdb:
        t.write("linux/bin/gdb", '#!/bin/sh\ncase "$1" in --version) echo "GNU gdb (GDB) %s" ;; *) unset BLIT_FAKE_DAP_RAN; echo "gdb $*" >"%s/ran"; BLIT_FAKE_DAP_EARLY=1; export BLIT_FAKE_DAP_EARLY; exec "%s" ;; esac\n' % (gdb, L, dap), 0o755)
    # (lldb-dap the stand-in itself, which says what it was started as.)
    if lldb_dap:
        os.symlink(dap, L + "/bin/lldb-dap")
    try:
        os.remove(flog(t))
    except OSError:
        pass
    path = L + "/bin" + os.pathsep + (hide(t, "arm-none-eabi-gdb") if lldb_dap else hide(t, "lldb-dap", "lldb-vscode", "arm-none-eabi-gdb"))
    got = run(t, script, file or t.path("fake/proj/prog"), env={"PATH": path, "BLIT_FAKE_DAP_LOG": flog(t), "BLIT_FAKE_DAP_RAN": L + "/ran", "DEBUGINFOD_URLS": ""})
    return after_first(got) + " ;; " + read(L + "/ran").replace(t.dir, "@").rstrip("\n")


def real_debugger():
    """(No debugger installed: which, and the machine, named. Only where none
    is in /usr/bin or /opt/homebrew/bin, which blit looks in whatever the
    PATH: not on a Linux box with gdb and lldb-dap installed.)"""
    found = ""
    for d in ("/usr/bin", "/opt/homebrew/bin"):
        if os.access(d + "/gdb", os.X_OK) or os.access(d + "/lldb-dap", os.X_OK):
            found = d
    return found


def test_fake_linux(t):
    # The machine's debugger on Linux (the shell here told it is Linux by an
    # uname of its own; the stand-in as its gdb and its lldb-dap): lldb-dap
    # where there is one, else gdb 14 or later (gdb -i dap: its launch's
    # environment an object, its own arguments' names passed on); and
    # debug.adapter "gdb" asks for gdb, wherever lldb-dap is. (There is no gdb
    # on this Mac: "GNU gdb (GDB) 15.1" is the first line of gdb's --version
    # as GNU's builds print it, from its documentation; the real gdb's own
    # checks are on the Linux box's list. gdb is told debuginfod is off,
    # as no DEBUGINFOD_URLS names servers.)
    F, D = proj_setup(t)
    this = t.machine
    conf(t, '{ "arguments": { "env": { "MORE": "1" }, "stopAtBeginningOfMainSubprogram": true } }')
    got = linux(t, "15.1", True, "workdir:%s;runconfdump;key:F5;debugwait:stopped;debugdump" % D) + " ;; " + launched(t)
    # (Started by its path, not its name: lldb-dap asks blit to run it again in
    # a terminal, runInTerminal, by its own name made a path, from the
    # folder it was started in where that name was all it had.)
    check(t, "Linux: lldb-dap where there is one, started by its path (the environment a list, the configuration's object in its place)", got, 'stopped (breakpoint); stack: main@1; vars: df=DataFrame total=1; output: red plain ;; @/linux/bin/lldb-dap ;; {"program":"@/fake/proj/prog","args":["one"],"cwd":"@/fake/proj","env":{"MORE":"1"},"stopAtBeginningOfMainSubprogram":true}')
    got = linux(t, "15.1", False, "workdir:%s;runconfdump;key:F5;debugwait:stopped;debugdump" % D) + " ;; " + launched(t)
    check(t, "Linux: else gdb -i dap (the environment an object, merged with the configuration's)", got, 'stopped (breakpoint); stack: main@1; vars: df=DataFrame total=1; output: red plain ;; gdb -q -iex set debuginfod enabled off -i dap ;; {"program":"@/fake/proj/prog","args":["one"],"cwd":"@/fake/proj","env":{"FAKE_ENV":"yes","MORE":"1"},"stopAtBeginningOfMainSubprogram":true}')
    got = linux(t, "13.2", False, "workdir:%s;runconfdump;key:F5;debugwait:idle;debugdump" % D)
    check(t, "Linux: a gdb older than 14 is no debugger blit can use", got, "idle error: gdb 13 is too old to be a debugger blit can use: 14 or newer speaks its protocol, and there is no lldb-dap ;; ")
    if not real_debugger():
        got = linux(t, "", False, "workdir:%s;runconfdump;key:F5;debugwait:idle;debugdump" % D)
        check(t, "Linux: neither lldb-dap nor gdb installed: said", got, "idle error: No debugger: neither lldb-dap nor gdb is installed on %s ;; " % this)
    else:
        print("debug: the no-debugger cases skipped (a debugger in %s, which cannot be hidden)" % real_debugger())
    conf(t, '{ "adapter": "gdb" }')
    got = linux(t, "15.1", True, "workdir:%s;runconfdump;key:F5;debugwait:stopped;debugdump" % D)
    check(t, "debug.adapter gdb: gdb, though lldb-dap is there", got, "stopped (breakpoint); stack: main@1; vars: df=DataFrame total=1; output: red plain ;; gdb -q -iex set debuginfod enabled off -i dap")
    got = linux(t, "15.1", True, "workdir:%s;runconfdump;key:F5;debugwait:stopped;debugpanel;debugrows:Configuration:2;key:shift+F5;debugwait:idle;debugrows:Configuration:2" % D)
    check(t, "the Debug tab names the configuration, its file and the debugger, under way and after", got, "Configuration | p (run.json) · gdb ;; Configuration | p (run.json) · gdb ;; gdb -q -iex set debuginfod enabled off -i dap")
    got = linux(t, "12.1", True, "workdir:%s;runconfdump;key:F5;debugwait:idle;debugdump" % D)
    check(t, "debug.adapter gdb, and it is too old", got, "idle error: gdb 12 is too old to be a debugger blit can use: 14 or newer speaks its protocol ;; ")
    if not real_debugger():
        got = linux(t, "", True, "workdir:%s;runconfdump;key:F5;debugwait:idle;debugdump" % D)
        check(t, "debug.adapter gdb, and it is not installed", got, "idle error: gdb is not installed on %s ;; " % this)
    conf(t, '{ "adapter": "lldb-dap" }')
    got = linux(t, "15.1", False, "workdir:%s;runconfdump;key:F5;debugwait:idle;debugdump" % D)
    check(t, "debug.adapter lldb-dap, and it is not installed", got, "idle error: lldb-dap is not installed on %s ;; " % this)
    conf(t, '{ "adapter": "arm-none-eabi-gdb -i dap" }')
    got = linux(t, "15.1", False, "workdir:%s;runconfdump;key:F5;debugwait:idle;debugdump" % D)
    check(t, "debug.adapter a command line whose program is not installed", got, "idle error: arm-none-eabi-gdb is not installed on %s ;; " % this)
    got = linux(t, "15.1", False, "workdir:%s;runconfdump;key:F5;debugwait:idle;debugpanel;debugrows:Working directory:6" % D)
    got = sub(r"^Working directory \| [^|]* \| ", "Working directory | DIR | ", got)
    check(t, "and the Debug tab shows all of it, on the rows it takes", got, "Working directory | DIR | arm-none-eabi-gdb is not | installed on %s | ▶ Start | Watch ;; " % this)


def test_fake_restart(t):
    # Restart where the debugger cannot (lldb-dap says it can only once it has
    # launched; the stand-in does not): the session ended and begun again,
    # launched twice; where it can, DAP's restart, given the launch's
    # arguments, in the same session.
    F = fake_setup(t)
    got = fake(t, "debug:program=%s/prog;key:F5;debugwait:stopped;key:cmd+shift+F5;debugwait:stopped;debugdump" % F)
    got += " ;; %d launches, %d disconnect, %d restarts" % (len(logged(t, "launch")), len(logged(t, "disconnect")), len(logged(t, "restart")))
    check(t, "restart, ended and begun again", got, "stopped (breakpoint); stack: main@1; vars: df=DataFrame total=1; output: red plain ;; 2 launches, 1 disconnect, 0 restarts")
    got = fake(t, "debug:program=%s/prog;key:F5;debugwait:stopped;key:cmd+shift+F5;debugwait:stopped;debugdump" % F, env={"BLIT_FAKE_DAP_RESTART": "1"})
    restarts = [l.replace(t.dir, "@").replace('"enableAutoVariableSummaries":true,', "", 1)[len("restart "):] for l in logged(t, "restart ")]
    got += " ;; %d launch ;; %s" % (len(logged(t, "launch")), "\n".join(restarts))
    check(t, "restart, as the debugger restarts it", got, 'stopped (breakpoint); stack: main@1; vars: df=DataFrame total=1; output: restarted ;; 1 launch ;; {"arguments":{"program":"@/fake/prog","args":[],"cwd":"@/fake"}}')


def test_fake_a_condition_not_evaluated(t):
    # A breakpoint's condition the debugger could not evaluate: it stops
    # there as if there were none, and says why in its console. Said as the
    # stop's reason (the line, the Debug tab) and on the breakpoint, as lldb
    # and gdb say it (the stand-in saying it their ways).
    F = fake_setup(t)
    two = t.write("fake/two", "one\n\nthree\n")
    script = "debug:program=%s;breakif:1;text:strlen(name) >= 16;key:Return;key:Return;key:Return;key:F5;debugwait:stopped;debugwait:answers;debugdump;debugpanel;debugrows:Breakpoints:2" % two
    why = "'strlen' has unknown return type; cast the call to its declared return type"
    for adapter in ("lldb", "gdb"):
        got = fake(t, script, two, env={"BLIT_FAKE_DAP_CONDFAIL": adapter})
        got = re.sub(r"; stack: .*? ;; ", " ;; ", got)
        check(t, "%s: said on the stop and on the breakpoint" % adapter, got,
              "stopped (the condition strlen(name) >= 16 could not be evaluated: %s) ;; Breakpoints 1 | ◆ two:1 if strlen(name) >= 16 (could not be evaluated: %s)" % (why, why))


def test_fake_keys_in_a_terminal(t):
    # While a session is under way, the debugger's function keys are its in
    # a terminal tab too (a build's output often has the keyboard when a
    # breakpoint is met): F10 steps, Shift+F5 stops.
    F = fake_setup(t)
    got = fake(t, "debug:program=%s/prog;key:F5;debugwait:stopped;term:%s;frame;key:F10;debugwait:stopped;key:shift+F5;debugwait:idle;debugdump" % (F, F))
    got += " ;; %d next, %d disconnect" % (len(logged(t, "next")), len(logged(t, "disconnect")))
    check(t, "F10 and Shift+F5 from a terminal tab: the debugger's", got, "idle; output: red plain ;; 1 next, 1 disconnect")
    # A key of init.lua's own for it: that one is.
    fake(t, "lua:blit.keys['Step over'] = '<F9>';debug:program=%s/prog;key:F5;debugwait:stopped;term:%s;frame;key:F9;debugwait:stopped;key:shift+F5;debugwait:idle;debugdump" % (F, F))
    check(t, "a step's key from init.lua, from a terminal tab: the debugger's", str(len(logged(t, "next"))), "1")


def test_fake_run_in_terminal(t):
    # The program's input and output in a terminal tab: where the debugger
    # asks blit to run it in one (runInTerminal: debugpy, lldb-dap on another
    # machine, a debugger of a configuration's own), the tab runs what it
    # asks, where it asks, with its environment and the configuration's;
    # blit answers with its process. ("console": "terminal" asks for it; the
    # stand-in's request is lldb-dap's as LLVM 21 makes it, its command a
    # shell's here.)
    F, D = proj_setup(t)
    t.write("fake/mydap", '#!/bin/sh\necho "mydap $*" >"%s/ran"\nexec "%s"\n' % (F, fakedap(t)), 0o755)
    conf(t, '{ "adapter": "%s/mydap", "console": "terminal" }' % F)
    got = fake(t, "frame;workdir:%s;runconfdump;key:F5;debugwait:stopped;command:Go to the split below;termwait:in the terminal;text:typed;key:Return;termwait:read: typed;termdump" % D, D + "/prog")
    answers = [re.sub(r"[0-9][0-9]*", "N", l) for l in logged(t, "answer:")]
    got = after_first(got) + " ;; " + sub(r'.*"env":\[[^]]*\]', "", launched(t)) + " ;; " + "\n".join(answers)
    got = sub(r" @[0-9]+,[0-9]+ [0-9]+x[0-9]+", "", got)
    got = sub(r"\|\[done in [0-9.]+ (?:µs|ms|s)\] ended 0", "", got)  # (its end, where it came before the tab was looked at)
    check(t, "runInTerminal: the program in a terminal tab, what is typed there its", got, 'in the terminal: yes in proj|typed|read: typed ;; ,"runInTerminal":true,"console":"integratedTerminal"} ;; answer:runInTerminal true {"processId":N,"shellProcessId":N}')
    # (On another machine: the tab is there, as the program is.)
    os.makedirs(t.path("there/fk"))
    shutil.copy(F + "/prog", t.path("there/fk/prog"))
    t.write("fake/logdap", '#!/bin/sh\nBLIT_FAKE_DAP_LOG="%s/log" exec "%s"\n' % (F, fakedap(t)), 0o755)
    got = fake(t, "frame;remotewait;debug:program=%s;debug:adapter=%s/logdap;debug:console=terminal;key:F5;debugwait:stopped;command:Go to the split below;termwait:in the terminal;termdump;tabsdump" % (box(t, "/fk/prog"), F), box(t, "/fk/prog"))
    got = sub(r" @[0-9]+,[0-9]+ [0-9]+x[0-9]+", "", got)
    got += " ;; " + "\n".join(logged(t, "answer:"))
    check(t, "runInTerminal on another machine: the tab there", got, "in the terminal: yes in fk ;; fake (box) ;; answer:runInTerminal true {}")


def test_fake_which_get_a_terminal(t):
    # Which programs read what is typed to them, and so get a terminal tab by
    # default (debug.console "debug" keeps them in the Debug tab): C's stdin
    # and scanf, C++'s std::cin, Python's input(); not count's printf.
    F = fake_setup(t)
    here(t, "asks.c", "cc", "-g", "-O0", "-o", "asks", "asks.c")
    t.write("fake/cin.cpp", "#include <iostream>\n#include <string>\nint main() { std::string s; std::cin >> s; return 0; }\n")
    t.write("fake/scan.c", '#include <stdio.h>\nint main(void) { int n = 0; return scanf("%d", &n); }\n')
    build(F, "c++", "-g", "-o", "cin", "cin.cpp")
    build(F, "cc", "-g", "-o", "scan", "scan.c")

    def terminal_for(prog, more=""):
        fake(t, "frame;debug:program=%s;%skey:F5;debugwait:stopped" % (prog, more), F + "/prog")
        how = "terminal" if '"preRunCommands":["settings set target.input-path /dev/' in read(flog(t)) else "debug tab"
        return "%s: %s" % (os.path.basename(prog), how)

    got = " ;; ".join([terminal_for(t.path("here/asks")), terminal_for(F + "/cin"), terminal_for(F + "/scan"), terminal_for(t.path("here/count")), terminal_for(t.path("here/asks"), "debug:console=debug;")])
    check(t, "the programs that read their input get a terminal", got, "asks: terminal ;; cin: terminal ;; scan: terminal ;; count: debug tab ;; asks: debug tab")
    # (A .py program: debugpy is asked for its terminal, console "integratedTerminal",
    # where it calls input(); the stand-in as the project's Python's debugpy.)
    Q = F + "/pyq"
    t.write("fake/pyq/.venv/bin/python", '#!/bin/sh\nexec "%s"\n' % fakedap(t), 0o755)
    t.write("fake/pyq/asks.py", 'name = input("name? ")\nprint("hello,", name)\n')
    t.write("fake/pyq/plain.py", 'print("hello")\n')
    consoles = ""
    for py in ("asks", "plain"):
        fake(t, "frame;workdir:%s;debug:program=%s/%s.py;key:F5;debugwait:stopped" % (Q, Q, py), "%s/%s.py" % (Q, py))
        found = [m.group(1) for m in (re.match(r'^launch .*"console":"([a-zA-Z]*)".*', l) for l in read(flog(t)).split("\n")) if m]
        consoles += " %s: %s" % (py, "\n".join(found))
    check(t, "a .py program that calls input(): debugpy asked for a terminal", consoles, " asks: integratedTerminal plain: internalConsole")


# ---- A .py program: debugpy run with the project's Python (its .venv's, not
# the PATH's). Where that has no debugpy of its own, blit fetches its own
# copy for it: here from a wheel of the tests' own ($BLIT_DEBUGPY_URL,
# whose debugpy's adapter is tests/fake_dap.cpp, saying first what started
# it), into a data folder of their own, so nothing is fetched from PyPI.

ADAPTER = """import os, sys
import debugpy
with open(os.environ["BLIT_FAKE_DEBUGPY_LOG"], "a") as f:
    f.write("adapter " + sys.executable + " " + os.path.dirname(debugpy.__file__) + "\\n")
os.execv(os.environ["BLIT_FAKE_DAP"], [os.environ["BLIT_FAKE_DAP"]])
"""


def wheel_setup(t):
    setup(t)
    t.tool("python3")
    t.write("wheel/debugpy/__init__.py", "")
    t.write("wheel/debugpy/adapter/__init__.py", "")
    t.write("wheel/debugpy/adapter/__main__.py", ADAPTER)
    subprocess.run(["python3", "-m", "zipfile", "-c", t.path("debugpy.whl"), "debugpy"], cwd=t.path("wheel"), check=True)
    t.env.update({"XDG_DATA_HOME": t.path("data"), "BLIT_DEBUGPY_URL": t.path("debugpy.whl"), "BLIT_FAKE_DAP": os.path.join(os.path.dirname(t.binary), "blit_fakedap"), "BLIT_FAKE_DEBUGPY_LOG": t.path("adapter.log")})


def test_debugpy_missing(t):
    wheel_setup(t)
    # A Python that cannot import debugpy, not even blit's copy: said so of it.
    Y = t.path("py")
    t.write("py/scripts/one.py", "print(1)\n")
    nodebugpy = '#!/bin/sh\necho "$0: Error while finding module specification for \'debugpy.adapter\' (ModuleNotFoundError: No module named \'debugpy\')" >&2\nexit 1\n'
    t.write("py/.venv/bin/python", nodebugpy, 0o755)
    got = run(t, "workdir:%s;debug:program=%s/scripts/one.py;key:F5;debugwait:idle;debugdump" % (Y, Y), Y + "/scripts/one.py")
    check(t, "a .py program: the project's Python, and debugpy missing there said so", got, "blit: Getting debugpy… ;; idle error: debugpy is not installed for .venv/bin/python")
    # On another machine, the same: its .venv's Python there (not the PATH's
    # python3 there), chosen in the project's folder there.
    t.write("there/py/scripts/one.py", "print(1)\n")
    t.write("there/py/.venv/bin/python", nodebugpy, 0o755)
    got = run(t, "remotewait;workdir:%s;debug:program=%s;key:F5;debugwait:idle;debugdump" % (box(t, "/py"), box(t, "/py/scripts/one.py")), box(t, "/py/scripts/one.py"))
    check(t, "a .py program on another machine: the project's Python there", got, "blit: Getting debugpy… ;; idle error: debugpy is not installed for .venv/bin/python")
    # The copy could not be fetched: why, said with it.
    got = run(t, "workdir:%s;debug:program=%s/scripts/one.py;key:F5;debugwait:idle;debugdump" % (Y, Y), Y + "/scripts/one.py", env={"XDG_DATA_HOME": t.path("data-none"), "BLIT_DEBUGPY_URL": t.path("no-such.whl")})
    got = sub(r"Could not open file", "Couldn't open file", got)  # (curl's own words: the Mac's 8.7 says "Couldn't", Arch's 8.23 "Could not")
    check(t, "blit's copy could not be had: why", got, "blit: Getting debugpy… ;; idle error: debugpy is not installed for .venv/bin/python, and blit's copy could not be had: could not fetch file://@/no-such.whl: curl: (37) Couldn't open file @/no-such.whl")
    # No curl to fetch it with: that said.
    nocurl = t.path("nocurl")
    os.makedirs(nocurl)
    for d in ("/usr/bin", "/bin"):
        for f in os.listdir(d):
            if f != "curl" and not os.path.lexists(os.path.join(nocurl, f)):
                os.symlink(os.path.join(d, f), os.path.join(nocurl, f))
    got = run(t, "workdir:%s;debug:program=%s/scripts/one.py;key:F5;debugwait:idle;debugdump" % (Y, Y), Y + "/scripts/one.py", env={"PATH": nocurl, "XDG_DATA_HOME": t.path("data-none2")})
    check(t, "no curl to fetch blit's copy with: said", got, "blit: Getting debugpy… ;; idle error: debugpy is not installed for .venv/bin/python, and blit's copy could not be had: could not fetch file://@/debugpy.whl: curl is not installed on %s" % t.machine)


def unpacked(t, folder):
    """blit's copy of debugpy already there, unpacked from the tests' wheel,
    as the cases before had left it (the shell suite ran them in one folder,
    on one other machine)."""
    with zipfile.ZipFile(t.path("debugpy.whl")) as z:
        z.extractall(folder)


def adapter_log(t):
    return [l.replace(t.dir, "@") for l in read(t.path("adapter.log")).split("\n") if l]


def venv(path):
    subprocess.run(["python3", "-m", "venv", "--without-pip", path], check=True)


def python_v(s):
    return sub(r"python [0-9][0-9.a-z+]*", "python V", s)


def test_debugpy_fetched(t):
    wheel_setup(t)
    fakedap(t)
    # A venv's Python with no debugpy: blit's copy fetched (the wheel kept,
    # for another machine), and the adapter run from it with that Python;
    # the next time, the copy as it is.
    Q = t.path("q")
    venv(Q + "/.venv")
    t.write("q/prog.py", 'print("a program")\n')
    dq = {"XDG_DATA_HOME": t.path("data-q")}
    first = run(t, "workdir:%s;debug:program=%s/prog.py;key:F5;debugwait:stopped;debugdump;key:shift+F5;debugwait:idle" % (Q, Q), Q + "/prog.py", env=dq)
    got = run(t, "workdir:%s;debug:program=%s/prog.py;key:F5;debugwait:stopped;key:shift+F5;debugwait:idle;pydump" % (Q, Q), Q + "/prog.py", env=dq)
    got = "%s ;; %s ;; %s ;; %s" % (first, got, " ;; ".join(adapter_log(t)), "".join(f + " " for f in sorted(os.listdir(t.path("data-q/blit/debugpy")))))
    check(t, "debugpy fetched for a Python without it: the adapter run from blit's copy, with that Python", python_v(got), "blit: Getting debugpy… ;; stopped (breakpoint); stack: main@1; vars: df=DataFrame total=1; output: red plain ;; @/q = @/q (.venv) @/q/.venv/bin/python V | debugpy @/data-q/blit/debugpy/1.8.22 ;; adapter @/q/.venv/bin/python @/data-q/blit/debugpy/1.8.22/debugpy ;; adapter @/q/.venv/bin/python @/data-q/blit/debugpy/1.8.22/debugpy ;; 1.8.22 debugpy-1.8.22-py2.py3-none-any.whl ")
    # A Python with debugpy of its own: that one, and nothing fetched.
    O = t.path("own")
    venv(O + "/.venv")
    shutil.copytree(t.path("wheel/debugpy"), glob.glob(O + "/.venv/lib/python*/site-packages")[0] + "/debugpy")
    t.write("own/prog.py", 'print("a program")\n')
    os.remove(t.path("adapter.log"))
    got = run(t, "workdir:%s;debug:program=%s/prog.py;key:F5;debugwait:stopped;key:shift+F5;debugwait:idle;pydump" % (O, O), O + "/prog.py", env={"XDG_DATA_HOME": t.path("data-own")})
    logs = "\n".join(sub(r"/lib/python[0-9.]*/", "/lib/pythonV/", l) for l in adapter_log(t))
    # (blit's own folder there is made as blit starts, private, and left empty.)
    own = len(os.listdir(t.path("data-own/blit"))) if os.path.isdir(t.path("data-own/blit")) else 0
    got = "%s ;; %s ;; %d" % (got, logs, own)
    check(t, "a Python with debugpy of its own: that one, nothing fetched", python_v(got), "@/own = @/own (.venv) @/own/.venv/bin/python V debugpy ;; adapter @/own/.venv/bin/python @/own/.venv/lib/pythonV/site-packages/debugpy ;; 0")
    # On another machine: the copy there (the wheel fetched here copied
    # there and unpacked in blit's cache there, above), the adapter run from
    # it with the Python there.
    venv(t.path("there/q/.venv"))
    shutil.copy(Q + "/prog.py", t.path("there/q/"))
    unpacked(t, t.path("there/.cache/blit/debugpy/1.8.22"))
    os.remove(t.path("adapter.log"))
    got = run(t, "remotewait;workdir:%s;debug:program=%s;key:F5;debugwait:stopped;debugdump;key:shift+F5;debugwait:idle;pydump" % (box(t, "/q"), box(t, "/q/prog.py")), box(t, "/q/prog.py"), env=dq)
    got += " ;; " + "\n".join(adapter_log(t))
    check(t, "on another machine: blit's copy there, with the Python there", python_v(got), "stopped (breakpoint); stack: main@1; vars: df=DataFrame total=1; output: red plain ;; ssh://box@/there/q = ssh://box@/there/q (.venv) @/there/q/.venv/bin/python V | debugpy@box @/there/.cache/blit/debugpy/1.8.22 ;; adapter @/there/q/.venv/bin/python @/there/.cache/blit/debugpy/1.8.22/debugpy")


def test_debug_the_pytest_test(t):
    # Debug the pytest test at the cursor (the command, and the Tests tab's
    # d on a test): debugpy runs pytest on it, in the project's folder, with
    # the project's Python, stopping at the first failure; a parametrised
    # test at the cursor, all its cases. (Its pytest a stand-in that lists
    # the tests as pytest 9.2.0 does, the debugger's launch what is looked at.)
    wheel_setup(t)
    fakedap(t)
    Pt = t.path("pt")
    venv(Pt + "/.venv")
    site = glob.glob(Pt + "/.venv/lib/python*/site-packages")[0]
    t.write(site + "/pytest/__init__.py", "")
    t.write(site + "/pytest/__main__.py", 'print("tests/test_t.py::test_one")\nprint("tests/test_t.py::test_p[1]")\nprint("tests/test_t.py::test_p[2]")\nprint()\nprint("3 tests collected in 0.00s")\n')
    t.write("pt/tests/test_t.py", 'import pytest\n\n\ndef test_one():\n    pass\n\n\n@pytest.mark.parametrize("n", [1, 2])\ndef test_p(n):\n    assert n\n')
    log = t.path("dap.log")
    unpacked(t, t.path("data/blit/debugpy/1.8.22"))

    def launches():  # (the launch the debugger was asked for)
        return "\n".join(l.replace(t.dir, "@").replace('{"enableAutoVariableSummaries":true,', "{", 1) for l in read(log).split("\n") if l.startswith("launch"))

    got = run(t, "workdir:%s;testdump;vim:10G;command:Debug the test at the cursor;debugwait:stopped;debugdump;key:shift+F5;debugwait:idle" % Pt, Pt + "/tests/test_t.py", env={"BLIT_FAKE_DAP_LOG": log})
    got += " ;; " + launches()
    check(t, "debug the pytest test at the cursor: a parametrised one's cases", got, 'tests/test_t.py: .test_one .test_p[1] .test_p[2] | here: 4. 9. 9. ;; stopped (breakpoint); stack: main@1; vars: df=DataFrame total=1; output: red plain ;; launch {"module":"pytest","args":["tests/test_t.py::test_p","-x","-q"],"cwd":"@/pt","python":"@/pt/.venv/bin/python","type":"python","request":"launch","console":"internalConsole","justMyCode":true}')
    os.remove(log)
    # (Down past the parametrised test's heading, which can be chosen: Enter runs its cases.)
    run(t, "workdir:%s;testdump;command:Show Tests;frame;key:Down;key:Down;key:Down;key:d;debugwait:stopped;key:shift+F5;debugwait:idle" % Pt, Pt + "/tests/test_t.py", env={"BLIT_FAKE_DAP_LOG": log})
    check(t, "and one case from the Tests tab", launches(), 'launch {"module":"pytest","args":["tests/test_t.py::test_p[2]","-x","-q"],"cwd":"@/pt","python":"@/pt/.venv/bin/python","type":"python","request":"launch","console":"internalConsole","justMyCode":true}')
    # python.pytest_args: the user's words given to the debugged run too, after blit's.
    os.remove(log)
    run(t, "lua:blit.opt.python.pytest_args = \"--tb=short -k 'not slow'\";workdir:%s;testdump;vim:4G;command:Debug the test at the cursor;debugwait:stopped;key:shift+F5;debugwait:idle" % Pt, Pt + "/tests/test_t.py", env={"BLIT_FAKE_DAP_LOG": log})
    check(t, "python.pytest_args given to a debugged test", launches(), 'launch {"module":"pytest","args":["tests/test_t.py::test_one","-x","-q","--tb=short","-k","not slow"],"cwd":"@/pt","python":"@/pt/.venv/bin/python","type":"python","request":"launch","console":"internalConsole","justMyCode":true}')


def test_debug_the_unittest_test(t):
    # Where the project's Python has no pytest: debugpy runs blit's own
    # module on the unittest test at the cursor, found through PYTHONPATH.
    wheel_setup(t)
    fakedap(t)
    U = t.path("ut")
    venv(U + "/.venv")
    t.write("ut/test_u.py", "import unittest\n\n\nclass TestU(unittest.TestCase):\n    def test_one(self):\n        pass\n")
    log = t.path("dap.log")
    unpacked(t, t.path("data/blit/debugpy/1.8.22"))
    got = run(t, "workdir:%s;testdump;vim:5G;command:Debug the test at the cursor;settle;debugwait:stopped;key:shift+F5;debugwait:idle" % U, U + "/test_u.py", env={"BLIT_FAKE_DAP_LOG": log})
    launch = next((json.loads(l[7:]) for l in read(log).split("\n") if l.startswith("launch ")), {})
    module = launch.get("env", {}).get("PYTHONPATH", "").split(":")[0]
    t.check("debug the unittest test at the cursor", (got.split(" ;; ")[0], launch.get("module"), launch.get("args", [])[:1], os.path.basename(module)[:12]), ("test_u.py: .test_one | here: 5.", "blit_unittest", ["test_u.py::TestU::test_one"], "blit-pytest-"))


def uvown(*args, cwd=None):
    """uv with its own data folder, where its Pythons are: not the tests'."""
    env = dict(os.environ)
    env.pop("XDG_DATA_HOME", None)
    return subprocess.run(["uv"] + list(args), cwd=cwd, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0


def test_live_pytest(t):
    # And live: real debugpy (installed by uv in a venv of the test's own, its
    # files as blit's copy), real pytest, a breakpoint in the code a
    # parametrised test calls, each case stopping there. (Skipped where uv
    # cannot make the venvs from its cache, with no network.)
    setup(t)
    t.tool("uv")
    L, dbg = t.path("live"), t.path("dbg")
    os.makedirs(L + "/tests")
    os.makedirs(dbg)
    if not (uvown("venv", "-q", ".venv", cwd=L) and uvown("pip", "install", "--offline", "-q", "-p", ".venv/bin/python", "pytest", cwd=L) and uvown("venv", "-q", ".venv", cwd=dbg) and uvown("pip", "install", "--offline", "-q", "-p", ".venv/bin/python", "debugpy", cwd=dbg)):
        t.skip("uv could not make its venvs offline")
    subprocess.run(["python3", "-m", "zipfile", "-c", t.path("live.whl"), "debugpy"], cwd=glob.glob(dbg + "/.venv/lib/python*/site-packages")[0], check=True)
    t.write("live/mod.py", "def double(x):\n    y = x * 2\n    return y\n")
    t.write("live/conftest.py", "")
    t.write("live/tests/test_live.py", 'import pytest\n\nfrom mod import double\n\n\n@pytest.mark.parametrize("n", [1, 2])\ndef test_double(n):\n    assert double(n) == 2 * n\n')
    got = run(t, "workdir:%s;open:%s/mod.py;break:2;open:%s/tests/test_live.py;testdump;vim:8G;command:Debug the test at the cursor;debugwait:stopped;debugdump;key:F5;debugwait:stopped;debugdump;key:F5;debugwait:idle;debugdump" % (L, L, L), L + "/tests/test_live.py", env={"XDG_DATA_HOME": t.path("data-live"), "BLIT_DEBUGPY_URL": t.path("live.whl")})
    got = sub(r" in [0-9.]*s ", " in Ns ", got)
    check(t, "live: debugpy on pytest, each case stopping in the code it calls", got, "tests/test_live.py: .test_double[1] .test_double[2] | here: 7. 7. ;; blit: Getting debugpy… ;; stopped (breakpoint); stack: double@2 test_double@8; vars: x=1 ;; stopped (breakpoint); stack: double@2 test_double@8; vars: x=2 ;; idle; output: ..                                                                       [100%] | 2 passed in Ns | [exited with code 0]")


def test_debugpy_itself(t):
    # debugpy itself, where it can be had without the network (from uv's
    # cache), in a venv made here: uncaught on, an exception stopped at (its
    # traceback as Python writes it, the carets under the expression or not, by
    # its version), and the console (Python's error, in a line).
    setup(t)
    t.tool("uv")
    D = t.path("dpy")
    os.makedirs(D)
    if not (uvown("venv", "-q", "--offline", D + "/.venv") and uvown("pip", "install", "-q", "--offline", "--python", D + "/.venv/bin/python", "debugpy")):
        t.skip("debugpy cannot be had here without the network")
    t.write("dpy/raises.py", 'def f(d):\n    return d["k"]\n\ntotal = 1\nf({})\n')
    got = run(t, "workdir:%s;debug:program=%s/raises.py;key:F5;debugwait:stopped;debugbreaks;debugdump;key:cmd+alt+y;text:total + 1;key:Return;debugwait:answers;text:nope;key:Return;debugwait:answers;docdump:4" % (D, D), D + "/raises.py")
    got = sub(r" \|  *~*\^\^*", "", got, 0)
    got = sub(r"(is not defined)\. Did you mean: 'None'\?", r"\1", got)
    check(t, "debugpy: uncaught on, an exception stopped at, the console", got, "exception uncaught ;; stopped (exception: KeyError); exception: KeyError: 'k' |   File \"@/dpy/raises.py\", line 2, in f |     return d[\"k\"] |   File \"@/dpy/raises.py\", line 5, in <module> |     f({}) | KeyError: 'k'; stack: f@2 <module>@5; vars: d={} special variables= ;; Debug console ;;   › total + 1 ;;   2 ;;   › nope ;;   NameError: name 'nope' is not defined ;; > › |")


def test_fake_array_as_picture(t):
    # "Show the array at the cursor as a picture", paused under debugpy (the
    # stand-in as the project's Python starts it): the program saves it, by
    # an evaluate of numpy's save in the frame chosen, and it opens in the
    # inspector; a name it does not have: what Python said.
    F = fake_setup(t)
    t.write("fake/py/.venv/bin/python", '#!/bin/sh\nexec "%s"\n' % fakedap(t), 0o755)
    t.write("fake/py/one.py", "img = make()\nprint(img)\nnope\n")
    t.write("fake/data/blit/debugpy/1.8.22/debugpy/__init__.py", "")
    os.makedirs(t.path("fake/data/blit/debugpy/1.8.22/debugpy/adapter"), exist_ok=True)
    env = {"XDG_DATA_HOME": F + "/data"}
    start = "workdir:%s/py;debug:program=%s/py/one.py;key:F5;debugwait:stopped;" % (F, F)
    got = fake(t, start + "vim:2G7|;command:Show the array at the cursor as a picture;debugwait:answers;imagewait;frame;imagedump;tabsdump", F + "/py/one.py", env=env)
    got = re.sub(r"blit-picture-[0-9]+-[0-9]+\.npy", "blit-picture.npy", " ;; ".join(l for l in got.split(" ;; ") if not l.startswith("blit: ")))
    check(t, "the array saved by the program, in the inspector, named by it", re.sub(r" step .*? view ", " view ", re.sub(r" zoom \S+ middle \S+ at \S+", "", got)),
          "blit-picture.npy: inspect ready npy <f4 (4, 5) 5x4x1 view grey   0 … 19   viridis ;; one.py | Picture: img")
    save = [l for l in logged(t, "evaluate") if "np.save" in l]
    t.check("asked in the frame chosen, as one expression", bool(save) and '"frameId":' in save[-1] and "(img))" in save[-1], True)
    got = fake(t, start + "vim:3G0;command:Show the array at the cursor as a picture;messagewait:nope: NameError: name 'nope' is not defined", F + "/py/one.py", env=env)
    t.check("a name it does not have: Python's last line, said", "messagewait:" in got, False)


def test_fake_gpu_waves_view(t):
    # "Show the GPU's waves": rocgdb's waves (twelve: three work-groups of
    # four; stopped in one of four that went on to line 12; four of another
    # dispatch's kernel) grouped by dispatch and kernel, then place, with
    # counts, the stopped wave and its groups first; Enter on a wave makes it
    # the current thread; / keeps the waves of the work-groups typed.
    F = fake_setup(t)
    prog = F + "/prog"
    waves = {"BLIT_FAKE_DAP_WAVES": "12"}
    got = fake(t, "debug:program=%s;key:F5;debugwait:stopped;debugwait:answers;command:Show the GPU's waves;debugwait:answers;resultsdump" % prog, prog, env=waves)
    check(t, "grouped, counted, the stopped one first and the cursor on it", got.split(" ;; ")[-1],
          "GPU waves: 12 GPU waves in 2 dispatches · stopped: wave (1,0,0)/2 at vadd.hip:12 (thread 10)|Lanes of (1,0,0)/2: ████████ ████████ ████████ ████████  lane 0 of 32 · Enter on a lane: that lane||Dispatch 1:1:1 · vadd · 8 waves|  vadd.hip:12 · 4 waves|"
          ">  ▶ (1,0,0)/2         thread 10|    (1,0,0)/0         thread 8|    (1,0,0)/1         thread 9|    (1,0,0)/3         thread 11|"
          "  vadd.hip:9 · 4 waves|    (0,0,0)/0         thread 4|    (0,0,0)/1         thread 5|    (0,0,0)/2         thread 6|    (0,0,0)/3         thread 7||"
          "Dispatch 1:1:2 · scale · 4 waves|  scale.hip:3 · 4 waves|    (2,0,0)/0         thread 12|    (2,0,0)/1         thread 13|    (2,0,0)/2         thread 14|    (2,0,0)/3         thread 15")
    got = fake(t, "debug:program=%s;key:F5;debugwait:stopped;debugwait:answers;command:Show the GPU's waves;debugwait:answers;key:Down;key:Down;key:Down;key:Down;key:Down;key:Return;debugwait:stopped;debugwait:answers;debugdump" % prog, prog, env=waves)
    check(t, "Enter on a wave: the current thread", got.split(" ;; ")[-1].split("; stack")[0], "stopped (breakpoint); threads: 15, #4 shown (12 GPU waves; shown: GPU wave (0,0,0)/0)")  # (five down from the stopped wave: the first at line 9)
    got = fake(t, "debug:program=%s;key:F5;debugwait:stopped;debugwait:answers;command:Show the GPU's waves;debugwait:answers;key:/;text:(2,;key:Return;resultsdump" % prog, prog, env=waves)
    check(t, "/: only the work-groups with what is typed", got.split(" ;; ")[-1],
          'GPU waves: >12 GPU waves in 2 dispatches · stopped: wave (1,0,0)/2 at vadd.hip:12 (thread 10)|Lanes of (1,0,0)/2: ████████ ████████ ████████ ████████  lane 0 of 32 · Enter on a lane: that lane|only the waves with "(2," in their work-group||'
          "Dispatch 1:1:2 · scale · 4 waves|  scale.hip:3 · 4 waves|    (2,0,0)/0         thread 12|    (2,0,0)/1         thread 13|    (2,0,0)/2         thread 14|    (2,0,0)/3         thread 15")


def test_fake_gpu_core(t):
    # A GPU core file (rocgdb's gcore of a faulting kernel, as on an
    # MI300X): opened as any core is, its waves are there to look at.
    F = fake_setup(t)
    prog = F + "/prog"
    t.write("fake/prog.core", "core")
    got = fake(t, "debugcore:%s:%s;debugwait:stopped;debugwait:answers;command:Show the GPU's waves;debugwait:answers;resultsdump" % (prog, t.path("fake/prog.core")), prog, env={"BLIT_FAKE_DAP_WAVES": "12"})
    check(t, "the core's waves, the stopped one first", got.split(" ;; ")[-1].split("|")[0], "GPU waves: 12 GPU waves in 2 dispatches \u00b7 stopped: wave (1,0,0)/2 at vadd.hip:12 (thread 10)")


def test_fake_gpu_lanes_registers_dispatches(t):
    # The current wave's lanes under the waves' heading (exec lit, the
    # current lane in the accent), Enter on one makes it the current lane;
    # a wave of the last work-group, its lanes 8 on inactive. Its vector
    # registers, lanes as columns, in hex and as floats. The dispatches,
    # agents and queues; Enter on a dispatch: its waves alone.
    F = fake_setup(t)
    prog = F + "/prog"
    waves = {"BLIT_FAKE_DAP_WAVES": "12"}
    start = "debug:program=%s;key:F5;debugwait:stopped;debugwait:answers;" % prog
    full = "Lanes of (1,0,0)/2: ████████ ████████ ████████ ████████  lane %d of 32 · Enter on a lane: that lane"
    got = fake(t, start + "command:Show the GPU's waves;debugwait:answers;resultsdump", prog, env=waves)
    check(t, "the stopped wave's lanes, all active", got.split(" ;; ")[-1].split("|")[1], full % 0)
    got = fake(t, start + "command:Show the GPU's waves;debugwait:answers;key:Up;key:Up;key:Up;key:Up;key:Home;" + ";".join(["key:Right"] * 25) + ";key:Return;debugwait:answers;command:Show the GPU's waves;debugwait:answers;resultsdump", prog, env=waves)
    check(t, "Enter on lane 5: the current lane (its source in front, as a wave's)", got.split(" ;; ")[-1].split("|")[1], full % 5)
    got = fake(t, start + "command:Show the GPU's waves;debugwait:answers;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Return;debugwait:answers;command:Show the GPU's waves;debugwait:answers;resultsdump", prog, env=waves)
    check(t, "a wave of the last work-group: lanes 8 on inactive", got.split(" ;; ")[-1].split("|")[1],
          "Lanes of (2,0,0)/3: ████████ ········ ········ ········  lane 0 of 32 · Enter on a lane: that lane")
    # Memory in a GPU address space (rocgdb's local#, private_lane#): read
    # through its command line, what it cannot read ??; written, refused.
    got = fake(t, start + "command:Show memory at\u2026;text:local#0xff80;key:Return;debugwait:answers;frame;tabsdump;docdump:0;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;docdump:0;command:Write to memory at the cursor\u2026", prog, env=waves)
    check(t, "local memory: its tab, its bytes, then ?? past its end; no writing", " ;; ".join(got.split(" ;; ")[-5:]),
          "Memory (local): 0xff80 ;; > 0x0000ff80  |80 81 82 83 84 85 86 87  88 89 8a 8b 8c 8d 8e 8f  ................ ;; Memory (local): 0xff80 ;; "
          "> 0x00010000  |?? ?? ?? ?? ?? ?? ?? ??  ?? ?? ?? ?? ?? ?? ?? ??                   ;; blit: Writing in local memory is through the debug console (set var)")
    got = fake(t, start + "command:Show memory at\u2026;text:local#0xff80;key:Return;debugwait:answers;command:Show memory at\u2026;text:private_lane#0x20;key:Return;debugwait:answers;frame;tabsdump", prog, env=waves)
    check(t, "then memory elsewhere: the tab named by it", got.split(" ;; ")[-1].split(" | ")[-1], "Memory (private_lane): 0x20")
    got = fake(t, start + "frame;statusdump", prog, env=waves)
    check(t, "the status bar's GPU focus: the wave stopped in, its lane", (re.search(r"wave \S+ lane \d+", got) or re.search("$", got)).group(0), "wave (1,0,0)/2 lane 0")
    got = fake(t, start + "command:Show the GPU's waves;debugwait:answers;key:Up;key:Up;key:Up;key:Up;key:Home;" + ";".join(["key:Right"] * 25) + ";key:Return;debugwait:answers;frame;statusdump", prog, env=waves)
    check(t, "and the lane chosen", (re.search(r"wave \S+ lane \d+", got) or re.search("$", got)).group(0), "wave (1,0,0)/2 lane 5")
    got = fake(t, start + "command:Show the GPU's waves;debugwait:answers;resultsdump", prog, env=dict(waves, BLIT_FAKE_DAP_WAVE64="1"))
    check(t, "a wave64's (an MI300X's): $exec all ones is every lane on, not none", got.split(" ;; ")[-1].split("|")[1],
          "Lanes of (1,0,0)/2: " + " ".join(["\u2588" * 8] * 8) + "  lane 0 of 64 \u00b7 Enter on a lane: that lane")
    got = fake(t, start + "command:Show the GPU's vector registers;debugwait:answers;debugwait:answers;resultsdump;key:f;resultsdump", prog, env=waves)
    rows = [r.rstrip() for r in got.split(" ;; ")[-2].split("|")]
    t.check("vector registers: lanes as columns, exec over them", [r[:31] for r in rows],
            ["GPU vector registers: >Vector r", "lane  0        1        2      ", "exec  █        █        █      ", "v0    00000000 00000001 0000000", "v1    000000c8 000000c8 000000c", "v2    3f800000 3f800000 3f80000"])
    t.check("and as floats", got.split(" ;; ")[-1].split("|")[5][:40], "v2    1          1          1          1")
    got = fake(t, start + "command:Show the GPU's dispatches;debugwait:answers;resultsdump;key:Down;key:Down;key:Return;debugwait:answers;resultsdump", prog, env=waves)
    shown = got.split(" ;; ")[-2]
    t.check("the dispatches, agents and queues as rocgdb lists them", [shown.startswith("GPU dispatches: Dispatches (Enter on one: its waves)|"), "* 1    AMDGPU Dispatch 1:1:1 (PKID 3) [256,1,1]" in shown,
            "|  2    AMDGPU Dispatch 1:1:2 (PKID 4)" in shown, "||Agents|" in shown, "AMD Radeon RX 7900 XT" in shown, "||Queues|" in shown], [True] * 6)
    check(t, "Enter on a dispatch: its waves alone", got.split(" ;; ")[-1].split("||")[0],
          "GPU waves: >12 GPU waves in 2 dispatches · stopped: wave (1,0,0)/2 at vadd.hip:12 (thread 10)|Lanes of (1,0,0)/2: ████████ ████████ ████████ ████████  lane 0 of 32 · Enter on a lane: that lane|only dispatch 1:1:2's waves (/ and nothing: all)")


def test_fake_each_mpi_rank(t):
    # "Debug each MPI rank": the processes an MPI launcher started (their
    # environment names their rank), of the program most of them run, a
    # session attached to each, named for its rank. (Linux's /proc.)
    if t.mac:
        return t.skip("MPI ranks are looked for in Linux's /proc")
    F = fake_setup(t)
    ranker = F + "/ranker"
    # (A program of its own: sleep copied, where it is one of uutils' many
    # in one, as Ubuntu's, would be asked to be "ranker" and say no such.)
    t.write(F + "/ranker.c", "#include <unistd.h>\nint main(void) { sleep(60); return 0; }\n")
    subprocess.run(["cc", "-o", ranker, F + "/ranker.c"], check=True)
    procs = []
    try:
        for r, var in ((1, "OMPI_COMM_WORLD_RANK"), (0, "OMPI_COMM_WORLD_RANK"), (2, "PMIX_RANK")):
            procs.append(subprocess.Popen([ranker, "60"], env=dict(os.environ, **{var: str(r)})))
        procs.append(subprocess.Popen(["sleep", "60"], env=dict(os.environ, OMPI_COMM_WORLD_RANK="3")))  # (another program: left out)
        got = fake(t, "command:Debug each MPI rank;debugwait:stopped;debugstoppedwait:3;debugwait:answers;debugdump")  # (the others may stop after the one shown: all three waited for)
        sessions = got.split(" ;; ")[-1].split(";")[0].removeprefix("sessions: ").replace("*", "").split(", ")
        t.check("a session for each rank (the one shown the last to stop)", sorted(sessions), ["rank 0 stopped", "rank 1 stopped", "rank 2 stopped"])
        pids = sorted(int(json.loads(l.split(" ", 1)[1])["pid"]) for l in logged(t, "attach "))
        t.check("attached to the three ranks' processes, the program's", pids, sorted(p.pid for p in procs[:3]))
        prog = {json.loads(l.split(" ", 1)[1]).get("program", "").rsplit("/", 1)[-1] for l in logged(t, "attach ")}
        t.check("with their program", prog, {"ranker"})
        # "Compare a variable across the MPI ranks": the one that differs, in
        # a tab read again once they have gone on and stopped; a rank with no
        # answer; each let go on and paused.
        got = fake(t, "command:Debug each MPI rank;debugwait:stopped;debugstoppedwait:3;debugwait:answers;command:Compare a variable across the MPI ranks\u2026;settle;frame;key:ctrl+U;text:cells;key:Return;"
                      "embwait:mpivalues=rank 1;settle;frame;embdump:mpivalues;key:c;embwait:mpivalues=read again: cells \u00b7 Rank 1 differs;settle;frame;embdump:mpivalues;"
                      "command:Compare a variable across the MPI ranks\u2026;settle;frame;key:ctrl+U;text:fail(1);key:Return;embwait:mpivalues=evaluate;settle;frame;embdump:mpivalues")
        tabs = [l.split("emb: ", 1)[1].split("|") for l in got.split(" ;; ") if "emb: " in l]
        t.check("a variable across them: the rank that differs", (tabs[0][0], [l for l in tabs[0] if re.search(r" [14]000$", l)]),
                ("cells \u00b7 Rank 1 differs from the others", ["ranks 0, 2   1000", "rank 1       4000"]))
        t.check("read again at their next stop", tabs[1], ["read again: " + tabs[0][0]] + tabs[0][1:])
        t.check("each asked twice", len([l for l in logged(t, "evaluate ") if '"cells"' in l]) >= 6, True)
        t.check("one that cannot be read: why", [l for l in tabs[2] if l.startswith("Ranks 0-2: ")] != [], True)
        # Paused while they are still attached to, which each debugger
        # refuses at first: asked again, and every rank stops.
        got = fake(t, "command:Debug each MPI rank;messagewait:Attached to 3 ranks;command:Pause every MPI rank;debugstoppedwait:3;debugdump", env={"BLIT_FAKE_DAP_LATE": "1"})
        t.check("paused at once: each stops all the same", got.split(" ;; ")[-1].split(";")[0].count(" stopped"), 3)
        t.check("each asked again", len(logged(t, "pause ")), 6)
    finally:
        for p in procs:
            p.kill()


def test_sources_built_elsewhere(t):
    # A program built in another folder (away/, gone since) names its sources
    # there: paths.map's folders told to the debugger as it starts (gdb's
    # substitute-path, lldb's target.source-map), so a breakpoint in the file
    # here is found; with none, the first stop in a source not here asks
    # where it is, and maps the folders from then on. (Here the source is in
    # lib/, where the debugger would not look by itself.)
    setup(t)
    os.makedirs(t.path("away"), exist_ok=True)
    shutil.copy(os.path.join(t.here, "debug", "count.c"), t.path("away"))
    build(t.path("away"), "cc", "-g", "-O0", "-o", "count", "count.c")
    os.makedirs(t.path("here/lib"), exist_ok=True)
    shutil.move(t.path("away/count"), t.path("here/moved"))
    # (A Mac's debug information is in the .dSYM beside the program: it goes
    # with it, named for it, as a program built elsewhere is handed over.)
    dsym = os.path.isdir(t.path("away/count.dSYM"))
    if dsym:
        shutil.move(t.path("away/count.dSYM"), t.path("here/moved.dSYM"))
        os.rename(t.path("here/moved.dSYM/Contents/Resources/DWARF/count"), t.path("here/moved.dSYM/Contents/Resources/DWARF/moved"))
    shutil.rmtree(t.path("here/count.dSYM"), ignore_errors=True)
    shutil.move(t.path("away/count.c"), t.path("here/lib/count.c"))
    os.remove(t.path("here/count.c"))
    shutil.rmtree(t.path("away"))
    src = t.path("here/lib/count.c")
    P = "workdir:%s;debug:program=%s" % (t.path("here"), t.path("here/moved"))
    mapped = 'lua:blit.opt.paths.map["%s"] = "lib";' % t.path("away")
    got = run(t, mapped + P + ";break:8;key:F5;debugwait:stopped;debugdump;frame;statusdump", src)
    check(t, "paths.map: the breakpoint in the file here found, and the stop shown in it", sub(r"; vars: [^;]*", "", got), "stopped (breakpoint); stack: square@8 main@15;; lib/count.c | Ln 8, Col 1 Spaces: 4 LF C")
    stop = P + ";command:Break at a function…;frame;text:square;key:Return;key:F5;debugwait:stopped;frame"
    got = run(t, stop + ";finddump", src)
    check(t, "none: where the source is asked, in the box that opens a file", got, "open [@/here/] 5 : >../ lib/ moved.dSYM/ count moved" if dsym else "open [@/here/] 4 : >../ lib/ count moved")
    got = run(t, stop + ";key:cmd+a;text:%s;key:Return;frame;statusdump" % src, src)
    check(t, "answered: the folders mapped from then on, and the stop shown in the file", got, "blit: Sources from @/away are looked for in @/here/lib (kept for this project) ;; lib/count.c | Ln 7, Col 1 Spaces: 4 LF C")


def test_values_that_changed(t):
    # The values that differ from the stop before, in the same frame: in
    # the accent in the Variables and in the notes after the lines. The
    # first stop has none to differ from.
    setup(t)
    # The names are in the Variables' order, which is the debugger's (gdb
    # lists i first, lldb total), so they are compared sorted.
    got = run(t, program(t) + ";break:16;key:F5;debugwait:stopped;frame;debugchanged;key:F5;debugwait:stopped;frame;debugchanged")
    got = re.sub(r"changed: ([^;]*);", lambda m: "changed: %s;" % " ".join(sorted(m.group(1).split())), got)
    check(t, "the values that changed since the stop before", got, "changed: none; in the code: none ;; changed: i total; in the code: i = 2, total = 5")


MIXED_PY = "import ext\n\ndef helper():\n    return 1\n\ndef cb():\n    return helper()\n\ndef run():\n    return ext.call_back(cb)\n\nrun()\n"


def test_fake_python_and_native_together(t):
    # "Debug Python and native together": debugpy runs the program (the
    # stand-in as the project's Python starts it), and once it says which
    # process that is, the native debugger (the stand-in as lldb-dap) is
    # attached to it, its stop as it attaches gone on from. At the Python
    # stop, the native side is paused a moment for the Python thread's
    # stack: one stack of the two, inner first, the extension's C between
    # the Python frames it calls and is called by, debugpy's own frames and
    # the interpreter's left out or folded.
    F = fake_setup(t)
    t.write("fake/py/.venv/bin/python", '#!/bin/sh\nexec "%s"\n' % fakedap(t), 0o755)
    t.write("fake/py/a.py", MIXED_PY)
    t.write("fake/data/blit/debugpy/1.8.22/debugpy/__init__.py", "")
    os.makedirs(t.path("fake/data/blit/debugpy/1.8.22/debugpy/adapter"), exist_ok=True)
    env = {"XDG_DATA_HOME": F + "/data", "BLIT_FAKE_DAP_MIXED": "1"}
    got = fake(t, "workdir:%s/py;debug:program=%s/py/a.py;command:Debug Python and native together;debugwait:stopped;debugmixed;debugrows:Call stack (Python and native):8;debugwait:answers" % (F, F), F + "/py/a.py", env=env)
    check(t, "one stack of the two", got,
          "py:helper@4 py:cb@7 (1 interpreter) c:call_back@ext.c:12 (1 interpreter) py:run@10 py:<module>@12 (4 interpreter) ;; "
          "Call stack (Python and native) 8 | ▸ helper a.py:4 · py | cb a.py:7 · py | 1 interpreter frame | call_back ext.c:12 · C | 1 interpreter frame | run a.py:10 · py | <module> a.py:12 · py")
    t.check("the native debugger attached to debugpy's process", any('"pid":4242' in l for l in logged(t, "attach")), True)
    # (The native side is let go on as its stack comes, just before the
    # stack shows: debugwait:answers above waits for that request to have
    # been answered, and so to have reached it, before this blit ends.)
    t.check("paused for the thread's stack, and let go on", (len(logged(t, "pause")) >= 1, len(logged(t, "continue")) >= 2), (True, True))
    # The native side stops at a breakpoint of its own as it is asked to
    # pause: that stop is the program's, and it is not gone on from.
    fake(t, "workdir:%s/py;debug:program=%s/py/a.py;command:Debug Python and native together;debugwait:stopped;debugstoppedwait:2;debugwait:answers;wait:300" % (F, F), F + "/py/a.py", env=dict(env, BLIT_FAKE_DAP_MIXED="own"))
    t.check("a stop of its own kept: gone on from its attach alone", len(logged(t, "continue")), 1)
    # Without the pair, as before: "not mixed".
    got = fake(t, "debug:program=%s/prog;key:F5;debugwait:stopped;debugmixed:now" % F)
    check(t, "a session alone: no mixed stack", got, "not mixed")


def test_fake_signals_threads_held(t):
    # The signals tab (gdb's `info signals`): s, p, a toggle the line's
    # stop, print, pass, sent as gdb's `handle`, and given again to the next
    # session; "Hold the other threads while stepping": the steps sent with
    # singleThread, and gdb's scheduler-locking on.
    F = fake_setup(t)
    gdb = {"BLIT_FAKE_DAP_GDB": "1"}
    got = fake(t, "debug:program=%s/prog;key:F5;debugwait:stopped;command:Show the signals the debugger stops at;debugsignals;key:Down;key:Down;key:s;debugwait:answers;debugsignals" % F, env=gdb)
    check(t, "the table, and SIGUSR1 not stopped at", got, "SIGINT stop print nopass; SIGUSR1 stop print pass; SIGALRM nostop noprint pass ;; SIGINT stop print nopass; SIGUSR1 nostop print pass; SIGALRM nostop noprint pass")
    got = fake(t, "debug:program=%s/prog;key:F5;debugwait:stopped;command:Show the signals the debugger stops at;debugsignals;key:Down;key:Down;key:s;debugwait:answers;key:shift+F5;debugwait:idle;key:F5;debugwait:stopped" % F, env=gdb)
    t.check("sent, and sent again as the next session starts", len([l for l in logged(t, "evaluate") if "handle SIGUSR1 nostop print pass" in l]), 2)
    fake(t, "debug:program=%s/prog;key:F5;debugwait:stopped;command:Hold the other threads while stepping (on or off);key:F10;debugwait:stopped" % F, env=gdb)
    t.check("a step with the others held", ['"singleThread":true' in l for l in logged(t, "next")], [True])
    t.check("gdb's scheduler-locking on", any("set scheduler-locking on" in l for l in logged(t, "evaluate")), True)


def test_debuginfod(t):
    # gdb is told whether to fetch from debuginfod: where DEBUGINFOD_URLS
    # names servers, on (unless debug.debuginfod is off); else off (gdb would
    # ask, and nothing can answer it).
    if mac() or shutil.which("lldb-dap") or shutil.which("lldb-vscode"):
        t.skip("lldb-dap is the debugger here")
    F = fake_setup(t)
    t.write("g/bin/gdb", '#!/bin/sh\ncase "$1" in --version) echo "GNU gdb (GDB) 15.1" ;; *) echo "$*" >"%s/ran"; BLIT_FAKE_DAP_EARLY=1; export BLIT_FAKE_DAP_EARLY; exec "%s" ;; esac\n' % (t.path("g"), fakedap(t)), 0o755)
    path = t.path("g/bin") + os.pathsep + t.env["PATH"]
    said = []
    for urls, init in (("https://debuginfod.example", ""), ("https://debuginfod.example", "blit.opt.debug.debuginfod = false"), ("", "")):
        run(t, ("lua:%s;" % init if init else "") + "debug:program=%s/prog;key:F5;debugwait:stopped" % F, F + "/prog", env={"PATH": path, "DEBUGINFOD_URLS": urls})
        said.append(read(t.path("g/ran")).strip())
    t.check("on where servers are named and it is on; off else", said, ["-q -iex set debuginfod enabled on -i dap", "-q -iex set debuginfod enabled off -i dap", "-q -iex set debuginfod enabled off -i dap"])


def test_sanitizer_report(t):
    # A program built with AddressSanitizer stops at its report (the
    # runtime's __asan_on_error, a breakpoint of blit's), said so, the
    # project's frame shown; "Stop at sanitizer reports" turns it off.
    if native() != "gdb":
        t.skip("the gdb way is tested here")
    setup(t)
    t.write("here/asan.c", "#include <stdlib.h>\n\nint main(void)\n{\n    int *a = malloc(4 * sizeof *a);\n    a[4] = 1;\n    free(a);\n    return 0;\n}\n")
    try:
        build(t.path("here"), "cc", "-g", "-O0", "-fsanitize=address", "-o", "asan", "asan.c")
    except (subprocess.CalledProcessError, OSError):
        t.skip("no AddressSanitizer here")
    got = run(t, "debug:program=%s;key:F5;debugwait:stopped;debugdump;debugrows:Call stack:6" % t.path("here/asan"), t.path("here/asan.c"), env={"ASAN_OPTIONS": "verify_asan_link_order=0"})
    t.check("stopped at the report, at the project's line", (re.search(r"stopped \(sanitizer report\)", got) is not None, "▸ main asan.c:6" in got), (True, True))


def test_the_debug_state_saved_to_share(t):
    # Stopped at a breakpoint, the debug state saved as one file: a tar.gz
    # with the stop's threads, stack and variables, the breakpoints and a
    # README saying what it is. (Opened again, and what is left out of it:
    # tests/drive/debugbundle.py.)
    import tarfile
    setup(t)
    P = program(t)
    dest = t.path("bundle.tar.gz")
    got = run(t, P + ";break:8;key:F5;debugwait:stopped;command:Save the debug state as a bundle to share…;key:Return;key:cmd+a;text:%s;key:Return;messagewait:Saved the debug state" % dest)
    t.check("said", "Saved the debug state in @/bundle.tar.gz" in got, True)
    with tarfile.open(dest) as tar:
        wanted = ["README.txt", "breakpoints-and-watches.txt", "bundle.json", "logs/messages.txt", "stop.json", "stop.txt"]
        t.check("its files", sorted(n for n in tar.getnames() if n in wanted), wanted)
        stop = tar.extractfile("stop.txt").read().decode()
        marks = tar.extractfile("breakpoints-and-watches.txt").read().decode()
    t.check("the stack and the variables", ("square" in stop, re.search(r"^ *x = ", stop, re.M) is not None), (True, True))
    t.check("the breakpoint, its line counted from 1", [os.path.basename(l) for l in marks.splitlines() if l.startswith("breakpoint ")], ["count.c:8"])


def test_cycles_measured_between_lines(t):
    # "Measure cycles over the selected lines" (DWT, src/app/appemb.cpp): blit's
    # own breakpoints on the first and the last line (one the user had kept
    # as it is); the two lines chosen one at a time too. (Counting itself
    # needs a board's session; it was checked on a real H743 through
    # openocd: 26005 cycles to the chip's own 25997; tests/drive/boards.py's
    # cycles_from_a_for_line runs a session on QEMU.)
    t.init(INIT)
    src = t.write("m.c", "int main(void) {\n    int a = 1;\n    a += 2;\n    a *= 3;\n    return a;\n}\n")
    got = t.once("open:%s;key:Down;key:shift+Down;key:shift+Down;command:Measure cycles over the selected lines (DWT);embdump:measure" % src, size="900x600")
    t.check("the lines selected: a breakpoint of its own on the first and the last", [l for l in got if l.startswith("emb:") or "Measuring" in l],
            ["blit: Measuring cycles from line 2 to line 3: counted from the stop at the first (F5 on to it), said at the second", "emb: phase 1 from 2 to 3 | breaks 2 3"])
    got = t.once("open:%s;break:2;key:shift+Down;key:shift+Down;command:Measure cycles over the selected lines (DWT);embdump:measure;debugbreaks" % src, size="900x600")
    t.check("a line with the user's breakpoint keeps it: one of its own on the other only", [l for l in got if l.startswith("emb:")], ["emb: phase 1 from 2 to 3 | breaks 3"])
    got = t.once("open:%s;key:Down;key:Down;key:Down;command:Measure cycles to this line (DWT);key:Up;key:Up;command:Measure cycles from this line (DWT);embdump:measure" % src, size="900x600")
    t.check("to this line, then from this one", [l for l in got if l.startswith("emb:") or "Measuring" in l], [
        "blit: Measuring to line 4: now choose the line it is from (Measure cycles from this line)",
        "blit: Measuring cycles from line 2 to line 4: counted from the stop at the first (F5 on to it), said at the second", "emb: phase 1 from 2 to 4 | breaks 2 4"])
    got = t.once("open:%s;key:Down;text:Vj;frame;statusdump;command:Measure cycles over the selected lines (DWT);embdump:measure" % src, size="900x600", env={"BLIT_INIT": t.write("vim.lua", INIT.replace("modal = false", "modal = true"))})
    t.check("lines chosen in Vim's Visual mode: as many as the status bar says", [l for l in got if l.startswith(("emb:", "V-LINE"))],
            ["V-LINE m.c | Ln 3, Col 1 (2 lines) Spaces: 4 LF C", "emb: phase 1 from 2 to 3 | breaks 2 3"])
    got = t.once("open:%s;command:Measure cycles over the selected lines (DWT)" % src, size="900x600")
    t.check("nothing selected: said", [l for l in got if l.startswith("blit:")][-1:], ["blit: Select the lines to measure first: from the first to the last"])


def test_threads_by_stack_and_locks(t):
    # "Show the threads by stack and their locks": a program that deadlocks
    # paused (F6); its threads grouped by the stacks they share, each one
    # waiting for a mutex and the thread holding it (libstdc++'s frames,
    # debug built), and the cycle said as a deadlock.
    setup(t)
    if mac():
        t.skip("glibc's mutexes say their owner; macOS's do not")
    here(t, "deadlock.cpp", "c++", "-g", "-O0", "-pthread", "-o", "deadlock", "deadlock.cpp")
    # (Paused once the program says that both threads sleep, each waiting for the other's mutex.)
    got = t.once("debug:program=%s;key:F5;filewait:%s|;debugdump;key:F6;debugwait:stopped;debugdump;command:Show the threads by stack and their locks;debugwait:answers;settle;frame;docdump:40;statusdump" % (t.path("here/deadlock"), t.path("ready")),
                 t.path("here/deadlock.cpp"), size="1600x900", env={"DEADLOCK_READY": t.path("ready")})
    j = " / ".join(got)
    t.check("said", "Deadlock: 2 threads wait for mutexes each other holds" in j, True)
    t.check("the page: the deadlock, each lock's holder", "Deadlock:" in j and "held by thread" in j, True)
    t.check("the stacks, grouped", "worker_ab" in j and "worker_ba" in j and "main" in j, True)


def goto(line):
    return "key:cmd+P;text::%d:1;key:Return;" % line


def test_vector_registers(t):
    # "Show the vector registers": the registers grow's arguments come in, as
    # lanes of floats, whatever the processor calls them and however wide
    # they are; as another type; the call after, what changed in the accent.
    setup(t)
    here(t, "lanes.c", "cc", "-g", "-O0", "-o", "lanes", "lanes.c")
    for a in adapters():
        got = t.once(a + "debug:program=%s;break:7;key:F5;debugwait:stopped;command:Show the vector registers;embwait:vectors=lane;embdump:vectors;"
                     "key:t;frame;text:x32;key:Return;embwait:vectors=x32 ;embdump:vectors;"
                     "key:t;frame;text:f32;key:Return;key:F5;embwait:vectors= 1.5 ;embdump:vectors;key:shift+F5;debugwait:idle;embdump:vectors" % t.path("here/lanes"),
                     t.path("here/lanes.c"), size="1600x900")
        tabs = [re.sub(r" +", " ", l) for l in got if l.startswith("emb: Vector registers")]
        t.check(a + "each asked for shown", len(tabs), 4)
        if len(tabs) != 4:
            continue
        # (The wait is for the whole lane: what else the registers hold may begin with 1.5 too.)
        # (x86-64's first and Arm's: xmm0, or the wider register it is the low part of; v0, or z0.)
        a0 = re.compile(r"\|(?:[xyz]mm|v|z)0 1 2 3 4[ |]")
        b0 = re.compile(r"\|(?:[xyz]mm|v|z)1 0\.5 0\.25 2 8[ |]")
        t.check(a + "a and b, a lane each", (bool(a0.search(tabs[0])), bool(b0.search(tabs[0]))), (True, True))
        t.check(a + "whose they are", "f32" in tabs[0].split("|")[0] and "grow" in tabs[0].split("|")[0], True)
        t.check(a + "as hex", bool(re.search(r"0 3f800000 40000000 40400000 40800000[ |]", tabs[1])), True)
        t.check(a + "the next call's", bool(re.search(r"\|(?:[xyz]mm|v|z)0 1\.5 2\.5 9 36[ |]", tabs[2])), True)
        marked = re.split(r"[ ;|]+", tabs[2].split("in the accent: ")[-1])
        t.check(a + "what changed since the last, in the accent", [x for x in ("1.5", "2.5", "9", "36") if x in marked], ["1.5", "2.5", "9", "36"])
        t.check(a + "and nothing at the first stop", [x for x in ("1", "2", "0.5", "0.25") if x in re.split(r"[ ;|]+", tabs[0].split("in the accent: ")[-1])], [])
        t.check(a + "kept once the program has ended", tabs[3].split("|")[4:6], tabs[2].split("|")[4:6])
        # A lane by its bits: the hover over it, and the tab of it.
        got = t.once(a + "lua:blit.opt.editor.modal = true;debug:program=%s;break:7;key:F5;debugwait:stopped;command:Show the vector registers;embwait:vectors=lane;frame;"
                     "vim:/ 0\\.25 <CR>l;text:K;frame;hoverdump:text;key:Escape;command:Show the floating-point value here bit by bit;frame;lsptext;key:shift+F5;debugwait:idle" % t.path("here/lanes"),
                     t.path("here/lanes.c"), size="1600x900")
        said = [re.sub(r" +", " ", l) for l in got if "0x3e800000" in l]
        t.check(a + "a lane's bits, in the hover and the tab", [bool(re.search(r"(?:[xyz]mm|v|z)1 lane 1\b", l)) for l in said], [True, True])
    got = t.once("command:Show the vector registers;embdump:vectors", t.path("here/lanes.c"), size="900x600")
    t.check("nothing being debugged: said", "They are read when a native program stops" in " ".join(got), True)


def test_log_points_shown_and_plotted(t):
    # What the log points say in a tab of their own: a row a hit, Enter to
    # the line, one log point's alone; their numbers as a plot.
    setup(t)
    here(t, "lanes.c", "cc", "-g", "-O0", "-o", "lanes", "lanes.c")
    logpoint = "key:shift+F9;frame;key:Return;frame;key:Return;frame;text:%s;key:Return;"
    for a in adapters():
        got = t.once(a + "debug:program=" + t.path("here/lanes") + ";" + goto(13) + logpoint % "i {i} total {total}" + goto(14) + logpoint % "round {i}" +
                     "command:Show what the log points say;embdump:logs;key:F5;debugwait:idle;embwait:logs=round 19;command:Show what the log points say;embdump:logs;key:o;embdump:logs;key:Return;frame;docdump:0;"
                     "command:Show what the log points say;command:Plot the log points' numbers;settle;tabledump",
                     t.path("here/lanes.c"), size="1600x900")
        logs = [l for l in got if l.startswith("emb: Log points")]
        t.check(a + "before anything is said", "Nothing logged yet" in logs[0], True)
        rows = [re.sub(r"^ *[0-9.]+ +", "", r) for r in logs[1].split("|")[3:]]
        t.check(a + "a row a hit, its line and its message", rows[:4], ["here/lanes.c:13  i 0 total 0", "here/lanes.c:14  round 0", "here/lanes.c:13  i 1 total 0", "here/lanes.c:14  round 1"])
        t.check(a + "each of them", (len(rows), rows[-1]), (40, "here/lanes.c:14  round 19"))
        rows = [re.sub(r"^ *[0-9.]+ +", "", r) for r in logs[2].split("|")[3:]]
        t.check(a + "one log point's alone", (len(rows), set(r.split()[0] for r in rows)), (20, {"here/lanes.c:14"}))
        t.check(a + "Enter goes to its line", any(l.startswith(">") and "if (i < 3)" in l for l in got), True)
        plot = next((l for l in got if l.startswith("Log points' plot")), "none")
        t.check(a + "the numbers in a table to plot, a column each", re.sub(r" \| cursor.*", "", plot), "Log points' plot 40 rows 4 cols buffers")
        t.check(a + "which they are", "cols hit. i (lanes.c:13). total." in plot, True)
        # Asked for before there is a number: opened beside the source with the
        # first, the keyboard left where it was, and drawn on to the last.
        got = t.once(a + "debug:program=" + t.path("here/lanes") + ";" + goto(13) + logpoint % "total {total}" + "command:Plot the log points' numbers;" + goto(16) + "key:F9;key:F5;debugwait:stopped;"
                     "embwait:logplot=20 hits;embdump:logplot;windowdump;key:F5;debugwait:idle;frame;windowdump", t.path("here/lanes.c"), size="1600x900")
        # The tab of what they say, in the split along the bottom, stays too.
        ended = t.once(a + "debug:program=" + t.path("here/lanes") + ";" + goto(13) + logpoint % "total {total}" + goto(16) + "key:F9;key:F5;debugwait:stopped;"
                       "command:Show what the log points say;command:Plot the log points' numbers;frame;windowdump;key:F5;debugwait:idle;frame;windowdump", t.path("here/lanes.c"), size="1600x900")
        t.check(a + "both, as they were once the program has ended", [sorted(re.findall(r"\[[^\]]*\]", l)) for l in ended if l.startswith("windows:")], [["[*Log points' plot]", "[*Log points]", "[*lanes.c]"]] * 2)
        t.check(a + "nothing to plot yet: said", any("No log point has said a number yet" in l for l in got), True)
        t.check(a + "the plot, beside the source, and still there once the program has ended", [l for l in got if l.startswith("windows:")], ["windows: >0: [*lanes.c] [*Log points' plot]"] * 2)
        t.check(a + "all of them in it", [l for l in got if l.startswith("emb:")], ["emb: 20 hits plotted"])


def test_lock_order(t):
    # "Record the order threads take locks": two threads that take two locks
    # in opposite orders, one after the other, so that they never wait for
    # each other in this run: the deadlock they allow is said all the same,
    # and drawn, with where each lock was taken.
    setup(t)
    here(t, "lockorder.cpp", "c++", "-g", "-O0", "-std=c++17", "-pthread", "-o", "lockorder", "lockorder.cpp")
    for a in adapters():
        got = t.once(a + "debug:program=" + t.path("here/lockorder") + ";command:Record the order threads take locks (on or off);break:26;key:F5;debugwait:stopped;"
                     "messagewait:A deadlock is possible;embdump:locks;command:Show the order threads take locks;settle;mdwait;windowdump;"
                     "command:Record the order threads take locks (on or off);key:F5;debugwait:idle;debugdump;embdump:locks;frame;windowdump", t.path("here/lockorder.cpp"), size="1600x900")
        said = " / ".join(got)
        page = next((l for l in got if l.startswith("emb: # Lock order")), "")
        t.check(a + "a deadlock is possible: said", "A deadlock is possible: threads take the same locks in different orders" in said, True)
        t.check(a + "between which locks", "**1. `accounts` and `journal`**" in page, True)
        t.check(a + "who took what, where", all(w in page for w in (
            "took `journal` at [lockorder.cpp:12](", "while it held `accounts`, taken at [lockorder.cpp:11](",
            "took `accounts` at [lockorder.cpp:18](", "while it held `journal`, taken at [lockorder.cpp:17](")), True)
        t.check(a + "drawn, the two in red", "linkStyle 0,1 stroke:" in page, True)
        t.check(a + "its page, drawn beside the source, and still there once the program has ended", [l.endswith(" [*Preview: lock-order.md]") for l in got if l.startswith("windows:")], [True, True])
        t.check(a + "the debugger's own words for it not among the program's output", "thread backtrace" in said or "register read" in said, False)
        t.check(a + "turned off, the program runs to its end", "2 entries" in said, True)

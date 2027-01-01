"""Recorded runs held against a specification (src/app/appspecrun.cpp,
src/editor/specrun.hpp): a good run and an altered one of a log, a trace and a
waveform dump; from a step to where it was recorded; which steps file and which
run are used; a steps file begun; errors in one; a machine without a checker
that can be asked. No checker is run: stand-ins say, question by question, what
the real ones said of tests/specs/runs (tests/specs/said/run-*).
"""

import os
import re
import shutil
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\nblit.opt.spec.errors = false\n"

# Quint, TLC and Java with Alloy's jar. The case played is the first line of
# ../playing, and ../asked gets what each question's text was.
CHECKER = r'''#!@PYTHON@
import os, re, sys
top = os.path.join(os.environ["SPECS_DIR"], "..")
me, a = os.path.basename(sys.argv[0]), sys.argv[1:]
text = [open(x).read() for x in a if re.search(r"blit_run\.(qnt|tla)$|\.als$", x)]
if not text or "blit_" not in text[0]:
    sys.exit(0)
n = len([f for f in os.listdir(top) if f.startswith("asked-")]) + 1
open(os.path.join(top, "asked-%d" % n), "w").write(text[0])
said = open(os.path.join("@SAID@", "run-%s-%d.txt" % (open(os.path.join(top, "playing")).read().strip(), n)), encoding="utf-8").read()
parts = {}
for piece in re.split(r"(?m)^=== blit spec ", said.replace("/p/", os.environ["SPECS_DIR"] + "/"))[1:]:
    head, _, body = piece.partition("\n")
    parts[head] = body.rstrip("\n") + "\n"
if "trace" in parts and me == "java":
    out = a[a.index("-o") + 1]
    os.makedirs(out)
    open(os.path.join(out, "blitgo-0.xml"), "w").write(parts["trace"])
elif "trace" in parts:
    open([x.split("=", 1)[1] for x in a if x.startswith("--out-itf=")][0], "w").write(parts["trace"])
sys.stdout.write(parts["said"])
'''


def project(t, front, case="", tools=("quint", "tlc", "tlasany", "java"), without="clerks-trace"):
    """The samples in a folder, without one of the two steps files for bank.qnt (which would be asked about), and FRONT open."""
    d = t.path("p")
    if not os.path.exists(d):
        shutil.copytree(os.path.join(t.here, "specs", "runs"), os.path.join(d, "runs"))
        for f in ("bank.qnt", "Bank.tla", "Bank.cfg", "bank.als"):
            shutil.copy(os.path.join(t.here, "specs", f), d)
        if without:
            os.remove(os.path.join(d, "runs", without + ".steps.toml"))
    # (Only these tools: one of this machine's own is not to be found.)
    for n in ("sh", "cat", "ln", "mktemp", "rm", "env", "uname", "dirname", "basename", "ls", "printf"):
        os.makedirs(t.path("bin"), exist_ok=True)
        real = shutil.which(n)
        if real and not os.path.exists(t.path("bin/" + n)):
            os.symlink(real, t.path("bin/" + n))
    for n in tools:
        t.write(("bin/" if n == "java" else "tools/") + n, CHECKER.replace("@PYTHON@", sys.executable).replace("@SAID@", os.path.join(t.here, "specs", "said")), 0o755)
    if "java" in tools:
        t.write("tools/org.alloytools.alloy.dist.jar", "")
    os.makedirs(t.path("home"), exist_ok=True)
    init = t.write("runs.lua", INIT + 'blit.opt.spec.path = "%s:%s"\n' % (t.path("none"), t.path("tools")))
    play(t, case)
    b = t.blit(os.path.join(d, front), cwd=d, size="1500x900", env={"BLIT_INIT": init, "SPECS_DIR": d, "PATH": t.path("bin"), "HOME": t.path("home")})
    b("workdir:%s;frame" % d)
    return b


def play(t, case):
    """The answers the stand-ins give next, from their first."""
    t.write("playing", case + "\n")
    for f in os.listdir(t.path("")):
        if f.startswith("asked-"):
            os.remove(t.path(f))


CHECK = "command:Check a log, trace or waves against the specification;settle;"
DONE = "embwait:spec=o: what the checker;settle;frame;"


def over(name):
    """Until this run's own answer is there (the last one's is shown until then)."""
    return "settle;embwait:spec=%s does not fit;%s" % (name, DONE)


def again(name):
    return "key:r;" + over(name)


def tab(out):
    """The report's lines, as embdump says them."""
    return [l for l in out if l.startswith("emb: ")][-1][5:].split("|")


def to(lines, pattern):
    """The keys that go to the line of the report that matches."""
    at = [i for i, l in enumerate(lines) if re.search(pattern, l)]
    return "key:Up;" * len(lines) + "key:Down;" * at[0] if at else "nothing;"


def test_a_log(t):
    """The done-when, of a software log: the good run fits, the altered one fails at its fifth line."""
    for front, good, altered, name in (("bank.qnt", "quint-good", "quint-altered", "bank-quint"), ("Bank.tla", "tlc-good", "tlc-altered", "bank-tla"), ("bank.als", "alloy-good", "alloy-altered", "bank-alloy")):
        # (In Alloy's sample a clerk takes every note it saw, so a second one after it has none to take: clerks.log is the one that does not fit.)
        runs = ("clerks-both.log", "clerks.log") if front == "bank.als" else ("clerks.log", "clerks-altered.log")
        b = project(t, front, good)
        lines = tab(b(CHECK + DONE + "embdump:spec"))
        t.check(front + ": the good run fits", re.search(re.escape(runs[0]) + r" fits", lines[0]) is not None, True)
        play(t, altered)
        steps = t.path("p/runs/%s.steps.toml" % name)
        text = open(steps).read()
        t.write("p/runs/%s.steps.toml" % name, text.replace('run = "%s"' % runs[0], 'run = "%s"' % runs[1]))
        out = b(again(runs[1]) + "embdump:spec;problemsdump")
        lines = tab(out)
        t.check(front + ": the altered one does not, at the right line", re.search(re.escape(runs[1]) + r" does not fit at line (\d+)", lines[0]).group(1), "6" if front == "bank.als" else "5")
        t.check(front + ": in the Problems list, at the log's line", any(runs[1] in l and "does not fit" in l or "does not fit" in l for l in out if not l.startswith("emb: ")), True)
        at = [i for i, l in enumerate(lines) if re.search(re.escape(runs[1]) + (":6" if front == "bank.als" else ":5"), l)]
        t.check(front + ": that event is told", len(at) > 0, True)
        if front != "bank.qnt":
            continue
        # Both checks are among the recent runs; the last one made again from there.
        rows = lambda got: [l for l in got if l.startswith("runs: ")][-1][6:].split(" | ")
        listed = rows(b("runsended;command:Show the recent runs;runswait;frame;runsdump"))
        t.check("both checks are kept", ([r.startswith("check ") for r in listed], runs[1] in listed[0], runs[0] in listed[1]), ([True, True], True, True))
        play(t, altered)
        b("key:Home;key:shift+R;settle;runsended")
        t.check("checked again from the list", rows(b("command:Show the recent runs;runswait;frame;runsdump")), [listed[0]] + listed)


def test_to_the_recording(t):
    """Enter on a step goes to the log's line, s to the step in the specification."""
    b = project(t, "bank.qnt", "quint-altered")
    t.write("p/runs/bank-quint.steps.toml", open(t.path("p/runs/bank-quint.steps.toml")).read().replace("clerks.log", "clerks-altered.log"))
    lines = tab(b(CHECK + DONE + "embdump:spec"))
    # (The tab opened at the event that does not fit: nothing to look for first.)
    out = b("key:Return;settle;frame;statusdump;vimdump")
    t.check("the log's line", ("clerks-altered.log" in "\n".join(out), re.findall(r"\b(\d+):\d+", out[-1])[:1]), (True, ["5"]))
    out = b("command:Show what the specification's check found;frame;" + "key:s;settle;frame;statusdump;vimdump")
    t.check("and the action", ("bank.qnt" in "\n".join(out), re.findall(r"\b(\d+):\d+", out[-1])[:1]), (True, ["19"]))
    out = "\n".join(b("command:Show what the specification's check found;frame;key:d;frame;diagramwait;diagramtab"))
    t.check("the run drawn, where it does not fit marked", "    style missed fill:" in out and "recorded, and does not fit" in out, True)


def test_waves(t):
    """The done-when, of a wave: the good dump fits, the altered one fails at its clock edge, and Enter shows it there."""
    b = project(t, "runs/Fifo.tla", "tlc-wave")
    lines = tab(b(CHECK + DONE + "embdump:spec"))
    t.check("the good dump fits", "fifo.vcd fits" in lines[0], True)
    play(t, "tlc-wave-altered")
    t.write("p/runs/fifo.steps.toml", open(t.path("p/runs/fifo.steps.toml")).read().replace('"fifo.vcd"', '"fifo-altered.vcd"'))
    lines = tab(b(again("fifo-altered.vcd") + "embdump:spec"))
    m = re.search(r"fifo-altered\.vcd does not fit at ([0-9.]+ ?\w+)", lines[0])
    t.check("the altered one does not, at a time", m is not None, True)
    out = b(to(lines, r"^ +\d+  .*" + re.escape(m.group(1)) if m else "none") + "key:Return;settle;frame;wavewait;settle;frame;wavedump")
    t.check("Enter shows the waves at that edge", ("fifo-altered.vcd" in "\n".join(out), m.group(1).replace(" ", "") in "\n".join(out).replace(" ", "")), (True, True))


def test_a_trace(t):
    """A trace's spans as steps: fits and does not, and Enter shows the span."""
    b = project(t, "runs/clerks-trace.steps.toml", "quint-trace", without="bank-quint")
    t.check("the good trace fits", "clerks.json fits" in tab(b(CHECK + DONE + "embdump:spec"))[0], True)
    play(t, "quint-trace-altered")
    t.write("p/runs/clerks-trace.steps.toml", open(t.path("p/runs/clerks-trace.steps.toml")).read().replace("clerks.json", "clerks-altered.json"))
    lines = tab(b(again("clerks-altered.json") + "embdump:spec"))
    t.check("the altered one does not", "clerks-altered.json does not fit" in lines[0], True)
    out = "\n".join(b(to(lines, r'^ +\d+  look\("bob"\)') + "key:Return;settle;frame;tracewait;settle;frame;tracedump;tracedump:status"))
    t.check("Enter shows its span", ("clerks-altered.json" in out, "bob" in out), (True, True))


def test_which_run(t):
    """From the log in front: the steps file that names it, else which one is asked; the run chosen; one without a specification's."""
    b = project(t, "runs/clerks.log", "quint-good")
    out = b(CHECK + "frame;finddump")
    t.check("two name it: asked", [n for n in ("bank-quint.steps.toml", "bank-tla.steps.toml", "bank-alloy.steps.toml") if any(n in l for l in out)], ["bank-quint.steps.toml", "bank-tla.steps.toml"])
    t.check("the one chosen", "clerks.log fits" in tab(b("key:Return;" + DONE + "embdump:spec"))[0], True)
    play(t, "quint-altered")
    out = b("open:%s;open:%s;frame;command:Choose a log, trace or waves to check against the specification…;settle;frame;finddump" % (t.path("p/runs/clerks-altered.log"), t.path("p/bank.qnt")))
    t.check("one steps file for it, and which run asked", any("bank-quint" in l for l in out if l.startswith("pick")), False)
    t.check("the runs there are", [n for n in ("clerks.log", "clerks-altered.log", "Another file") if any(n in l for l in out)], ["clerks.log", "clerks-altered.log", "Another file"])
    t.check("another run than the file's", "clerks-altered.log does not fit at line 5" in tab(b("text:altered;settle;key:Return;" + over("clerks-altered.log") + "embdump:spec"))[0], True)


def test_steps_begun(t):
    """A specification no steps file is for: one is begun, from its actions."""
    b = project(t, "bank.qnt", "quint-good")
    shutil.rmtree(t.path("p/runs"))
    out = b(CHECK + "frame;toastdump")
    t.check("said", any("No steps file says" in l and "[Write one]" in l for l in out), True)
    out = "\n".join(b("toastclick;settle;frame;statusdump;docdump:60"))
    t.check("begun", [x for x in ("bank.steps.toml", 'spec = "bank.qnt"', "look(", "take(") if x not in out], [])


def test_errors(t):
    """What is wrong in a steps file is said at its line, before a checker is asked and after."""
    b = project(t, "runs/bank-quint.steps.toml", "quint-unknown")
    path = "p/runs/bank-quint.steps.toml"
    text = open(t.path(path)).read()
    t.write(path, text.replace('does = "take($who)"', 'dose = "take($who)"'))
    out = b(CHECK + "wait:300;settle;frame;problemsdump")
    t.check("a key there is not", any("dose" in l and "bank-quint.steps.toml" in l for l in out), True)
    t.check("nothing asked for it", [f for f in os.listdir(t.path("")) if f.startswith("asked-")], [])
    t.write(path, text.replace('does = "take($who)"', 'does = "tkae($who)"'))
    out = b("open:%s;frame;" % t.path(path) + CHECK + "wait:300;settle;frame;problemsdump")
    t.check("an action the specification has not", any("tkae" in l and "bank-quint.steps.toml" in l for l in out), True)
    t.write(path, text)
    t.write("p/runs/clerks.log", "2026-12-24T09:00:00Z INFO nothing of it\n")
    out = b("open:%s;frame;" % t.path(path) + CHECK + "wait:300;settle;frame;embdump:spec")
    t.check("a log with no step in it", any("nothing in clerks.log" in l for l in out), True)


def test_none(t):
    """A machine without a checker says what to install; Apalache alone says which can."""
    b = project(t, "bank.qnt", tools=())
    out = b(CHECK + "frame;toastdump")
    t.check("Quint's", any("Quint was not found on this machine" in l for l in out), True)
    t.write("tools/apalache-mc", "#!/bin/sh\nexit 1\n", 0o755)
    b = project(t, "Bank.tla", tools=())
    out = b(CHECK + "frame;toastdump")
    t.check("Apalache cannot be asked", any("Apalache cannot be asked about a recorded run, and TLC can" in l for l in out), True)

"""Formal specifications (src/app/appspec.cpp, src/editor/spec.hpp): a sample in
each of Quint, TLA+ and Alloy with the same bug, found through the one report,
as steps and as a diagram; their errors in the Problems list; which checker,
and which property, is used; a machine that has none. No checker is run:
stand-ins say what the real ones said of tests/specs (tests/specs/said).
"""

import os
import re
import shutil
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"

# Quint, TLC, its reader, and Java with Alloy's jar, by the name it is run by.
CHECKER = r'''#!@PYTHON@
import os, re, sys, time
SAID = "@SAID@"
def parts(name):
    text = open(os.path.join(SAID, name + ".txt"), encoding="utf-8").read().replace("/p/", os.environ["SPECS_DIR"] + "/")
    out = {}
    for piece in re.split(r"(?m)^=== blit spec ", text)[1:]:
        head, _, body = piece.partition("\n")
        out[head] = body.rstrip("\n") + "\n"
    return out
def say(p, code):
    sys.stdout.write(p["said"])
    sys.exit(code)
me, a = os.path.basename(sys.argv[0]), sys.argv[1:]
with open(os.path.join(os.environ["SPECS_DIR"], "..", "asked"), "a") as f:
    f.write(me + " " + " ".join(re.sub(r"\S*/blit-spec-\w+", "TMP", x) for x in a) + "\n")
if me == "quint":
    text = open(a[1]).read()
    if a[0] == "typecheck":
        if "= first" in text:
            say({"said": parts("look-quint-wrong-unknown.qnt")["said"].replace("/wrong/unknown.qnt", "/bank.qnt")}, 1)
        sys.exit(0)
    out = [x.split("=", 1)[1] for x in a if x.startswith("--out-itf=")][0]
    if "atomic" in text:
        print("[ok] No violation found (28ms at 344234 traces/second).")
        sys.exit(0)
    p = parts({"run": "quint-run", "verify": "quint-verify", "test": "quint-test"}[a[0]])
    for name, body in p.items():
        if name.startswith("trace"):
            open(out.replace("{test}_{seq}.itf.json", name[6:] or "x"), "w").write(body)
    say(p, 1)
if me == "tlasany":
    say(parts("look-tlc-Bank.tla"), 0)
if me == "tlc":
    if "slow" in open("Bank.cfg").read():
        print("Progress(5) at 2026-12-24 13:28:49: 1,234 states generated, 1,000 distinct states found, 3 states left on queue.", flush=True)
        time.sleep(60)
    say(parts("tlc-live" if any("Live.cfg" in x for x in a) else "tlc-bank"), 12)
if me == "java":
    if a[2] == "commands":
        sys.exit(0)
    p = parts("alloy-bank")
    out = a[a.index("-o") + 1]
    os.makedirs(out)
    for name, body in p.items():
        if name.startswith("instance "):
            open(os.path.join(out, name[9:]), "w").write(body)
    say(p, 0)
'''


def project(t, front, tools=("quint", "tlc", "tlasany", "java")):
    d = t.path("p")
    os.makedirs(d, exist_ok=True)
    for f in ("bank.qnt", "Bank.tla", "Bank.cfg", "Live.cfg", "bank.als"):
        shutil.copy(os.path.join(t.here, "specs", f), d)
    # (Only these tools: one of this machine's own is not to be found.)
    for n in ("sh", "cat", "mktemp", "rm", "env", "uname", "dirname", "basename", "ls", "printf"):
        os.makedirs(t.path("bin"), exist_ok=True)
        real = shutil.which(n)
        if real and not os.path.exists(t.path("bin/" + n)):
            os.symlink(real, t.path("bin/" + n))
    for n in tools:
        t.write(("tools/" if n in ("quint", "tlc", "tlasany") else "bin/") + n, CHECKER.replace("@PYTHON@", sys.executable).replace("@SAID@", os.path.join(t.here, "specs", "said")), 0o755)
    if "java" in tools:
        t.write("tools/org.alloytools.alloy.dist.jar", "")
    os.makedirs(t.path("home"), exist_ok=True)
    init = t.write("specs.lua", INIT + 'blit.opt.spec.path = "%s:%s"\n' % (t.path("none"), t.path("tools")))
    b = t.blit(os.path.join(d, front), cwd=d, size="1500x900", env={"BLIT_INIT": init, "SPECS_DIR": d, "PATH": t.path("bin"), "HOME": t.path("home")})
    b("workdir:%s;frame" % d)
    return b


CHECK = "command:Check the specification;embwait:spec=o: what the checker;settle;frame;"


def tab(out):
    """The report's lines, as embdump says them."""
    return [l for l in out if l.startswith("emb: ")][-1][5:].split("|")


def steps(lines):
    """What each step did: its action (without what it was done with, chosen by chance), and what changed."""
    out = []
    for l in lines:
        m = re.match(r" +(\d+)  (\S.*)", l)
        if m:
            out.append(re.sub(r"\s\s+.*", "", m.group(2)))
    return out


def test_one_bug_three_languages(t):
    """The done-when: each language's sample gives up its bug, in the same view."""
    for front, name, first, last in (("bank.qnt", "neverBelowZero", "bank.qnt: neverBelowZero is broken by a run of 5 states", r"balance +20 → -60"),
                                     ("Bank.tla", "NeverBelowZero", "Bank.tla: NeverBelowZero is broken by a run of 5 states", r"balance +20 → -60"),
                                     ("bank.als", "TakenOnce", "bank.als: TakenOnce is broken by a run of 5 states", r"at\[Clerk0\] +Take → Done")):
        b = project(t, front)
        lines = tab(b(CHECK + "embdump:spec"))
        t.check(front + ": the bug found", lines[0], first)
        t.check(front + ": its property marked", any(re.match("▸ ✗ " + name + " ", l) for l in lines), True)
        t.check(front + ": five states", len(steps(lines)), 5)
        t.check(front + ": the last of them", re.search(last, "\n".join(lines[lines.index([l for l in lines if re.match(r" +5  ", l)][0]):])) is not None, True)
        out = b("problemsdump;command:Draw the specification's counterexample;frame;diagramwait;diagramtab")
        flat = "\n".join(out)
        t.check(front + ": in the Problems list", re.search(name + r" is broken by a run of 5 states", flat) is not None, True)
        t.check(front + ": drawn, the last state marked", ("tab Run: " + name in flat, "| " + "    s4 -->" in flat, "    style s5 fill:" in flat), (True, True, True))


def test_among_the_recent_runs(t):
    """A check is kept as a run: listed by a blit started later, checked again from the list, its output opened."""
    b = project(t, "bank.qnt")
    runs = lambda out: [l for l in out if l.startswith("runs: ")][-1][6:].split(" | ")
    b(CHECK + "runsended")
    b.close()
    b = project_as_it_is(t, "bank.qnt")
    rows = runs(b("command:Show the recent runs;runswait;frame;runsdump"))
    t.check("listed, with what it found", (len(rows), rows[0].startswith("check "), "bank.qnt" in rows[0]), (1, True, True))
    t.write("asked", "")
    b("key:shift+R;settle;embwait:spec=o: what the checker;settle;frame;runsended")
    t.check("checked again", [l.split()[0] for l in open(t.path("asked")) if l.startswith("quint run")], ["quint"])
    again = runs(b("command:Show the recent runs;runswait;frame;runsdump"))
    t.check("and kept again", again, rows * 2)


def test_steps_and_source(t):
    """Enter goes to a step's action; a shows every variable; o what the checker printed; d draws it."""
    b = project(t, "bank.qnt")
    lines = tab(b(CHECK + "embdump:spec"))
    at = [i for i, l in enumerate(lines) if re.match(r" +4  take\(", l)][0]
    down = "key:Down;" * (at - [i for i, l in enumerate(lines) if l.startswith("▸")][0])
    t.check("the action, and where it is", re.search(r"take\((ann|bob)\)  bank\.qnt:26$", lines[at]) is not None, True)
    out = b(down + "key:Return;frame;vimdump")
    t.check("Enter goes there", re.findall(r"\b\d+:\d+", out[-1]), ["26:1"])
    every = tab(b("command:Show what the specification's check found;frame;key:a;frame;embdump:spec"))
    t.check("every variable, asked for", len([l for l in every if re.match(r" +balance ", l)]), 5)
    out = b("key:o;frame;docdump:80")
    t.check("what the checker printed", any("[violation]" in l for l in out), True)
    out = b("command:Show what the specification's check found;frame;key:d;frame;diagramwait;key:t;settle;frame;docdump:40")
    t.check("the steps as a table beside the diagram", any("| State | Step |" in l or "State" in l and "Step" in l for l in out), True)


def test_the_things_drawn(t):
    """Alloy's states: things and how they are related, each a diagram of its own."""
    b = project(t, "bank.als")
    out = "\n".join(b(CHECK + "key:d;frame;diagramwait;diagramtab"))
    t.check("a node goes into its state", "State 2, a step" in out and "(into 3)" in out, True)
    out = "\n".join(b("key:Tab;key:Tab;key:Return;frame;diagramwait;diagramtab"))
    t.check("its things and their relations", '-->|"seen"|' in out or '-->|"holds"|' in out, True)


def test_errors_as_saved(t):
    """A text's errors are read as it is opened and saved, and stay out of the way of a check."""
    b = project(t, "bank.qnt")
    out = b("embwait:specerrors=done;settle;problemsdump")
    t.check("none in the sample", any("not found" in l for l in out), False)
    t.write("p/bank.qnt", open(os.path.join(t.here, "specs", "wrong", "unknown.qnt")).read())
    b = project_as_it_is(t, "bank.qnt")
    out = b("embwait:specerrors=done;settle;problemsdump")
    t.check("one as it is opened", any("Name 'first' not found" in l and "3" in l for l in out), True)
    out = b("key:End;text: ;save;settle;embwait:specerrors=done;settle;problemsdump")
    t.check("and as it is saved", any("Name 'first' not found" in l for l in out), True)


def project_as_it_is(t, front):
    d = t.path("p")
    b = t.blit(os.path.join(d, front), cwd=d, size="1500x900", env={"BLIT_INIT": t.path("specs.lua"), "SPECS_DIR": d, "PATH": t.path("bin"), "HOME": t.path("home")})
    b("workdir:%s;frame" % d)
    return b


def test_which_checker(t):
    """The checker and the way chosen, kept for the next time; a property chosen where none is marked as one."""
    b = project(t, "bank.qnt")
    out = b("command:Check the specification with…;settle;frame;finddump")
    t.check("Quint's ways", [x for x in ("random runs", "every run of up to 10 steps", "its tests") if any(x in l for l in out)], ["random runs", "every run of up to 10 steps", "its tests"])
    lines = tab(b("key:Down;key:Down;key:Return;embwait:spec=oneClerkTest;settle;frame;embdump:spec"))
    t.check("its tests", (lines[1], [l.split()[-1] for l in lines if l[2:3] in "✓✗" and "bank.qnt:" in l]), ("Quint, its tests", ["bank.qnt:40", "bank.qnt:41"]))
    t.write("asked", "")
    b("command:Check the specification;settle;embwait:spec=oneClerkTest;settle;frame")
    t.check("the same again", [l.split()[1] for l in open(t.path("asked")) if l.startswith("quint")], ["test"])
    # No `invariant`: which of its values must hold is asked.
    text = open(t.path("p/bank.qnt")).read().replace("invariant neverBelowZero", "val neverBelowZero")
    t.write("p/bank.qnt", text)
    t.write("asked", "")
    b = project_as_it_is(t, "bank.qnt")
    b("command:Check the specification;settle;frame;key:Return;embwait:spec=o: what the checker;settle;frame")
    t.check("the one chosen is checked", [l for l in open(t.path("asked")) if "--invariants" in l][0].split("--invariants ")[1].strip(), "neverBelowZero")


def test_tlc_configurations(t):
    """The configuration in front is the one checked; one is written for a module that has none; a run stopped."""
    b = project(t, "Live.cfg")
    lines = tab(b(CHECK + "embdump:spec"))
    t.check("Live.cfg in front: what it asks", lines[0].startswith("Bank.tla: Finishes is broken"), True)
    t.check("a run that goes on for ever says so", any("it stays, for ever" in l for l in lines), True)
    b("key:r;settle;embwait:spec=o: what the checker;settle")
    t.check("again, the same configuration", len([l for l in open(t.path("asked")) if l.startswith("tlc") and "Live.cfg" in l]), 2)
    t.write("p/Bank.cfg", "\\* slow\nSPECIFICATION Spec\n")
    b = project_as_it_is(t, "Bank.tla")
    out = b("command:Check the specification;messagewait:Checking Bank.tla;command:Show what the specification's check found;embwait:spec=1,234 states so far;"
            "command:Stop the specification's check;settle;frame;wait:400;settle;toastdump")
    t.check("stopped", any("The check was stopped" in l for l in out), True)
    os.remove(t.path("p/Bank.cfg"))
    b = project_as_it_is(t, "Bank.tla")
    out = b("command:Check the specification;settle;frame;toastdump;toastclick;settle;frame;docdump:10")
    flat = "\n".join(out)
    t.check("a module with none", "Bank.tla has no Bank.cfg, which says what to check" in flat, True)
    t.check("one written", "SPECIFICATION Spec" in flat and "CONSTANT Clerks = Clerks" in flat, True)


def test_outline(t):
    """What each language defines, in the Outline."""
    for front, names in (("bank.qnt", ["bank", "init", "look", "take", "step", "neverBelowZero"]),
                         ("Bank.tla", ["Bank", "vars", "Init", "Look", "Take", "Next", "Spec", "NeverBelowZero"]),
                         ("bank.als", ["Clerk", "init", "look", "take", "TakenOnce"])):
        b = project(t, front, tools=())
        out = [l.strip("> ").strip() for l in b("right:outline;outlinewait;frame;right:?")]
        t.check(front, [n for n in names if n not in out], [])


def test_out_of_the_way(t):
    """Who has gone on to another file is not taken away from it: the report is offered."""
    b = project(t, "bank.qnt")
    other = t.write("p/notes.txt", "Something else.\n")
    b("embwait:specerrors=done;command:Check the specification;open:%s;frame" % other)
    for _ in range(20):
        out = b("wait:250;settle;toastdump")
        if any("[Show it]" in l for l in out):
            break
    t.check("offered", any("neverBelowZero is broken" in l and "[Show it]" in l for l in out), True)
    t.check("the other file still in front", any("Something else." in l for l in b("docdump:3")), True)
    t.check("and shown when asked for", tab(b("toastclick;settle;frame;embdump:spec"))[0], "bank.qnt: neverBelowZero is broken by a run of 5 states")


def test_none(t):
    """A machine without a checker: what to install is said, and nothing else is in the way."""
    b = project(t, "Bank.tla", tools=())
    out = b("embwait:specerrors=done;command:Check the specification;settle;frame;toastdump")
    t.check("said", any("Neither TLC nor Apalache was found on this machine. Install TLC" in l for l in out), True)
    out = b("open:%s;frame;command:Check the specification;settle;frame;toastdump" % t.path("p/bank.als"))
    t.write("p/bank.qnt", open(os.path.join(t.here, "specs", "bank.qnt")).read())
    said = b("open:%s;frame;command:Check the specification;settle;frame;toastdump" % t.path("p/bank.qnt"))
    t.check("Quint's, with a button that installs it", any("Quint was not found on this machine" in l and "[Install]" in l for l in said), True)
    t.check("Alloy's", any("Alloy was not found on this machine" in l for l in out), True)

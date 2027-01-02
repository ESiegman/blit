"""Runs that remember (src/app/appprov.cpp, src/app/appvariant.cpp): code
variants in a script, wrapped and switched in place; and each run of a
task kept with its commit, the variants active, what it read and what it
wrote, so that "Where did this file come from?" names the run that wrote
a file, says whether what it read has changed since, and what differed
from the run before.
"""

import json
import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import testing  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"

PLOT = """total = sum(int(l) for l in open("data.csv"))
# @variant double
k = 2
# @variant triple
# k = 3
# @end
open("out.txt", "w").write(str(total * k) + "\\n")
"""


def setup(t):
    t.tool("python3")
    t.init(INIT)


def old(t, *paths):
    """Files made by the test, dated an hour ago: not what a run wrote."""
    for p in paths:
        os.utime(t.path(p), (time.time() - 3600, time.time() - 3600))


def test_variants(t):
    # Two variants of the lines chosen, one commented out; switched in place.
    setup(t)
    f = t.write("v/s.py", "x = 1\ny = x + 1\nprint(y)\n")
    out = t.once("open:%s;vim:2G;command:Wrap the lines in variants;save" % f, f)
    with open(f) as r:
        t.check("wrapped: a and b, b a commented copy", r.read(), "x = 1\n# @variant a\ny = x + 1\n# @variant b\n# y = x + 1\n# @end\nprint(y)\n")
    t.write("v/s.py", "x = 1\n# @variant fast\ny = x + 1\n# @variant slow\n# y = x + 2\n#     z = 1\n# @end\nprint(y)\n")
    out = t.once("open:%s;vim:3G;command:Switch the variant…;finddump;key:Down;key:Return;save" % f, f)
    t.check("the choices, the active one marked", [l for l in out if l.startswith("pick")][0] if any(l.startswith("pick") for l in out) else out, "pick [] 2 : >fast  (active) slow")
    with open(f) as r:
        t.check("switched: fast out, slow in (its indentation kept)", r.read(), "x = 1\n# @variant fast\n# y = x + 1\n# @variant slow\ny = x + 2\n    z = 1\n# @end\nprint(y)\n")


def test_variants_by_language(t):
    # In any language with line comments, with that language's: C++'s, one
    # the settings give a comment for; none in one without.
    setup(t)
    f = t.write("v/a.cpp", "int f() {\n    return 1;\n}\n")
    t.once("open:%s;vim:2G;command:Wrap the lines in variants;save" % f, f)
    with open(f) as r:
        t.check("C++", r.read(), "int f() {\n    // @variant a\n    return 1;\n    // @variant b\n    // return 1;\n    // @end\n}\n")
    t.once("open:%s;vim:3G;command:Switch the variant…;key:Down;key:Return;save" % f, f)
    with open(f) as r:
        t.check("switched", r.read(), "int f() {\n    // @variant a\n    // return 1;\n    // @variant b\n    return 1;\n    // @end\n}\n")
    t.init(INIT + 'blit.opt.syntax.grammars.ini = { extensions = { "ini" }, comment = ";" }\n')
    f = t.write("v/a.ini", "k = 1\n")
    t.once("open:%s;command:Wrap the lines in variants;save" % f, f)
    with open(f) as r:
        t.check("a language of the settings'", r.read(), "; @variant a\nk = 1\n; @variant b\n; k = 1\n; @end\n")
    f = t.write("v/a.json", "{}\n")
    out = t.once("open:%s;command:Wrap the lines in variants;save" % f, f)
    with open(f) as r:
        t.check("JSON has no comments: said", (r.read(), any("Variants need a language with line comments" in l for l in out)), ("{}\n", True))


def test_where_a_file_came_from(t):
    # A task that reads data.csv and writes out.txt: the run that wrote it,
    # the variant it ran with, what it read the same or changed since; run
    # again with the other variant, the difference from the run before.
    setup(t)
    P = t.path("p")
    t.write("p/data.csv", "1\n2\n3\n")
    t.write("p/plot.py", PLOT)
    t.write("p/.blit/tasks.json", '{ "tasks": [ { "label": "Plot", "command": "python3 plot.py" } ] }\n')
    old(t, "p/data.csv", "p/plot.py", "p/.blit/tasks.json")
    t.once("workdir:%s;frame;buildrun:Plot;buildwait;cppwait" % P, P + "/plot.py")
    with open(P + "/out.txt") as r:
        t.check("the task ran", r.read(), "12\n")
    out = t.once("workdir:%s;frame;open:%s/out.txt;command:Where did this file come from?;settle;frame;lsptext" % (P, P), P + "/plot.py")
    md = out[-1] if out else ""
    t.check("the run named, and its variant", ("Written by **Plot**: `python3 plot.py`" in md, "- Variants active: double" in md, "- The file now: the same as that run wrote it" in md), (True, True, True))
    t.check("what it read: the script, and the file its text names", re.findall(r"\| `([^`]*)` \| [0-9a-f]{8} \| ([^|]*) \|", md), [("data.csv", "the same"), ("plot.py", "the same")])
    # Switched, data changed, run again.
    t.write("p/data.csv", "1\n2\n3\n4\n")
    t.write("p/plot.py", PLOT.replace("k = 2\n# @variant triple\n# k = 3", "# k = 2\n# @variant triple\nk = 3"))
    old(t, "p/data.csv", "p/plot.py")
    time.sleep(1.1)  # (a second later than the first: its files' times tell them apart)
    t.once("workdir:%s;frame;buildrun:Plot;buildwait;cppwait" % P, P + "/plot.py")
    out = t.once("workdir:%s;frame;open:%s/out.txt;command:Where did this file come from?;settle;frame;lsptext" % (P, P), P + "/plot.py")
    md = out[-1] if out else ""
    before = md[md.find("## Against the run before"):]
    rows = re.findall(r"\| (Variants|`data.csv`|`plot.py`|out.txt) \| ([^|]*) \| ([^|]*) \|", before)
    t.check("against the run before: the variant, the data, the script, the result", [r[0] for r in rows], ["Variants", "`data.csv`", "`plot.py`", "out.txt"])
    t.check("the variants named", rows[0][1:] if rows else (), ("double", "triple"))
    out = t.once("workdir:%s;frame;open:%s/data.csv;command:Where did this file come from?;settle" % (P, P), P + "/plot.py")
    t.check("a file no run wrote", out[-1] if out else "", "blit: No run kept wrote data.csv (runs of tasks and scripts from blit are kept as they end)")


def test_where_a_named_output_came_from(t):
    # A run's output its command names ("cp in.csv out.csv", "-o out.csv") is
    # what it wrote, and not what it read; the script it ran is what it read.
    setup(t)
    P = t.path("p")
    t.write("p/in.csv", "a,b\n1,2\n")
    t.write("p/make.sh", 'cat "$1" >"$3"\n')
    t.write("p/.blit/tasks.json", '{ "tasks": [ { "label": "Copy", "command": "cp in.csv out.csv" }, { "label": "Make", "command": "sh make.sh in.csv -o out.csv" } ] }\n')
    old(t, "p/in.csv", "p/make.sh", "p/.blit/tasks.json")
    for label, cmd, read in (("Copy", "cp in.csv out.csv", ["in.csv"]), ("Make", "sh make.sh in.csv -o out.csv", ["in.csv", "make.sh"])):
        t.once("workdir:%s;frame;buildrun:%s;buildwait;cppwait" % (P, label), P + "/make.sh")
        out = t.once("workdir:%s;frame;open:%s/out.csv;command:Where did this file come from?;settle;frame;lsptext" % (P, P), P + "/make.sh")
        md = out[-1] if out else ""
        t.check(label + ": the run that wrote it", "Written by **%s**: `%s`" % (label, cmd) in md, True)
        t.check(label + ": what it read", sorted(r[0] for r in re.findall(r"\| `([^`]*)` \| [0-9a-f]{8} \| ([^|]*) \|", md)), read)
        time.sleep(1.1)  # (a second later than the first: its files' times tell them apart)


def git_in(t, where, *args):
    """git in t.dir/WHERE, as a person with a name: its output."""
    e = dict(t.env)
    e.update({"GIT_AUTHOR_NAME": "t", "GIT_AUTHOR_EMAIL": "t@example.invalid", "GIT_COMMITTER_NAME": "t", "GIT_COMMITTER_EMAIL": "t@example.invalid"})
    return subprocess.run(["git", "-C", t.path(where)] + list(args), env=e, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout.strip()


def test_recent_runs_and_what_changed(t):
    # A build and the tests run at one commit (the tests failing), then at
    # the next (passing): the Recent Runs feed lists them newest first with
    # how each ended, and "What changed since the last commit" names the
    # tests' outcome that changed and the runs at each commit.
    setup(t)
    t.tool("git")
    P = t.path("r")
    t.write("r/a.txt", "1\n")
    t.write("r/.blit/tasks.json", '{ "tasks": [ { "label": "Build app", "command": "echo built" }, { "label": "Run tests", "command": "test -f pass.txt" } ] }\n')
    git_in(t, "r", "init", "-q", "-b", "main")
    git_in(t, "r", "add", "-A")
    git_in(t, "r", "commit", "-q", "-m", "one")
    first = git_in(t, "r", "rev-parse", "HEAD")
    out = t.once("workdir:%s;frame;buildrun:Build app;buildwait;buildrun:Run tests;buildwait;runsdump" % P, P + "/a.txt")
    t.check("the runs, newest first, each with how it ended", [l for l in out if l.startswith("runs: ")], ["runs: test Run tests exit 1 | build Build app ok"])
    t.write("r/pass.txt", "\n")
    git_in(t, "r", "add", "-A")
    git_in(t, "r", "commit", "-q", "-m", "two")
    second = git_in(t, "r", "rev-parse", "HEAD")
    time.sleep(1.1)  # (a second later: the commits' runs told apart by when they ended)
    out = t.once("workdir:%s;frame;buildrun:Build app;buildwait;buildrun:Run tests;buildwait;runsdump;command:What changed since the last commit;runswait;lsptext" % P, P + "/a.txt")
    t.check("both commits' runs listed", [l for l in out if l.startswith("runs: ")], ["runs: test Run tests ok | build Build app ok | test Run tests exit 1 | build Build app ok"])
    md = out[-1] if out else ""
    t.check("the commits named", "`%s` against `%s`" % (second[:10], first[:10]) in md, True)
    t.check("the tests' outcome changed", "| test: Run tests | failed (1) | ok |" in md, True)
    t.check("the runs at each", re.findall(r"Runs at `([0-9a-f]+)`: (2 runs(?: \(1 failed\))?)", md), [(second[:10], "2 runs"), (first[:10], "2 runs (1 failed)")])
    t.check("the builds' numbers kept", "build time: Build app" in md or "warnings: Build app" in md or "the same at both" in md, True)


def test_a_run_run_again(t):
    # Shift+R on a run in the Runs tab: its command as it was, where it ran,
    # also in a blit started later and once the task says something else.
    setup(t)
    P = t.path("ra")
    tasks = '{ "tasks": [ { "label": "Note", "command": "echo %s >>noted.txt" }, { "label": "Other", "command": "true" } ] }\n'
    t.write("ra/.blit/tasks.json", tasks % "one")
    f = t.write("ra/a.txt", "a\n")
    noted = lambda: open(P + "/noted.txt").read().split()
    t.once("workdir:%s;frame;buildsettle;buildrun:Note;buildwait;buildrun:Other;buildwait;runswait" % P, f)
    t.check("run once", noted(), ["one"])
    t.write("ra/.blit/tasks.json", tasks % "two")
    out = t.once("workdir:%s;frame;buildsettle;command:Show the recent runs;runswait;frame;key:Down;key:shift+R;settle;buildwait;runswait;runsdump" % P, f)
    t.check("again, as it was then", noted(), ["one", "one"])
    t.check("and listed", [l for l in out if l.startswith("runs: ")], ["runs: run Note ok | run Other ok | run Note ok"])
    # (The one chosen stays chosen as newer ones come above it: again is the same one again.)
    out = t.once("workdir:%s;frame;buildsettle;command:Show the recent runs;runswait;frame;key:Down;key:shift+R;settle;buildwait;runswait;frame;key:shift+R;settle;buildwait;runswait;runsdump" % P, f)
    t.check("twice: the same one", [l for l in out if l.startswith("runs: ")], ["runs: run Other ok | run Other ok | run Note ok | run Other ok | run Note ok"])
    # One no task ran (a command of blit's own): run again too.
    P = t.path("rb")
    t.write("rb/pyproject.toml", '[project]\nname = "p"\n[build-system]\nrequires = []\n')
    t.write("rb/.venv/bin/python", '#!/bin/sh\n[ "$2" = build ] && echo built >>noted.txt\nexit 0\n', 0o755)
    f = t.write("rb/a.py", "\n")
    t.once("workdir:%s;frame;buildsettle;command:Build the Python package;settle;buildwait;runswait" % P, f)
    out = t.once("workdir:%s;frame;buildsettle;command:Show the recent runs;runswait;frame;key:shift+R;settle;buildwait;runswait;runsdump" % P, f)
    t.check("a command's run again", (noted(), [l for l in out if l.startswith("runs: ")]), (["built", "built"], ["runs: build Build the package ok | build Build the package ok"]))


def test_a_run_whose_tab_was_closed(t):
    # Closed while it runs: kept as a run stopped, as Stop's is.
    setup(t)
    P = t.path("cl")
    t.write("cl/.blit/tasks.json", '{ "tasks": [ { "label": "Slow", "command": "echo begun; sleep 30" } ] }\n')
    f = t.write("cl/a.txt", "a\n")
    out = t.once("workdir:%s;frame;buildsettle;buildrun:Slow;buildtextwait:begun;frame;key:cmd+alt+Down;command:Close the tab;frame;runswait;runsdump" % P, f)
    t.check("in Recent Runs", [l for l in out if l.startswith("runs: ")], ["runs: run Slow stopped"])


def listed(out, which=-1):
    """The rows of a runsdump."""
    rows = [l[6:] for l in out if l.startswith("runs: ")]
    return rows[which].split(" | ") if rows else out


def of_many_sorts(t):
    """A project at its first commit, with a launcher of MPI programs, a checker and a Linux of its own."""
    setup(t)
    t.tool("git")
    P = t.path("s")
    f = t.write("s/a.txt", "a\n")
    t.write("s/point.sh", 'echo "rate $1"; echo point >>ran.txt; [ "$1" != 2 ] || exit 3\n')
    t.write("s/rank.sh", 'echo "cells of $STANDIN_RANK"; echo mpi >>ran.txt\n')
    t.write("s/step.sh", "echo step >>ran.txt; exit 4\n")
    t.write("s/.gitignore", ".blit/\nran.txt\n")
    git_in(t, "s", "init", "-q", "-b", "main")
    git_in(t, "s", "add", "-A")
    git_in(t, "s", "commit", "-q", "-m", "one")
    # (The step check is for Linux, with a C compiler: both stood in for, and the command fails of itself.)
    t.write("bin/uname", "#!/bin/sh\ncase $1 in -s) echo Linux;; -m) echo x86_64;; *) echo Linux x86_64;; esac\n", 0o755)
    t.write("bin/cc", "#!/bin/sh\nexit 0\n", 0o755)
    t.write("bin/mpirun", '#!/bin/sh\nexec "%s" "%s" openmpi "$@"\n' % (sys.executable, os.path.join(t.here, "mpi", "mpirun.py")), 0o755)
    return P, f, {"PATH": t.path("bin") + os.pathsep + os.environ["PATH"]}


TYPED = "key:cmd+a;text:%s;key:Return;settle;frame;"
SWEEP = "command:Sweep a command over parameters\u2026;settle;frame;" + TYPED % "N=1,2,3 : sh point.sh {N}" + TYPED % "rate (%%d+)".replace("%%", "%") + "runsended;"
MPI = "command:Run an MPI program, its output by rank\u2026;settle;frame;" + TYPED % "mpirun -np 2 sh rank.sh" + "runsended;"
STEPS = "command:Find the first step whose result changes\u2026;settle;frame;" + TYPED % "sh step.sh" + TYPED % "2" + "buildwait;runsended;"
RUNS = "command:Show the recent runs;runswait;frame;"
FILTER = "key:/;settle;frame;" + TYPED


def test_runs_of_every_sort(t):
    # A sweep, an MPI run and a step check: kept as a task's run is, listed
    # by a blit started later, found by how they ended and their commit, run
    # again from the list, and the files they made opened from it.
    P, f, env = of_many_sorts(t)
    ran = lambda: sorted(open(P + "/ran.txt").read().split())
    at = "workdir:%s;frame;buildsettle;" % P
    out = t.once(at + SWEEP + MPI + STEPS + "runsdump", f, env=env)
    first = listed(out)
    t.check("each is one entry, with how it ended", first[1:], ["mpi mpirun -np 2 sh rank.sh ok", "sweep sh point.sh {N} 3 points, 1 failed"])
    t.check("the step check's too", (first[0].startswith("check Steps of sh step.sh "), "status 4" in first[0]), (True, True))
    was = ran()
    t.check("each was run", (was.count("point"), was.count("mpi"), "step" in was), (3, 2, True))

    # A blit started later.
    out = t.once(at + RUNS + "runsdump;" + FILTER % "status == failed and commit == HEAD" + "runsdump;runsdump:panel;" + FILTER % "kind = mpi or took > 1h" + "runsdump;" + FILTER % "" + "runsdump", f, env=env)
    t.check("all there after a restart", listed(out, 0), first)
    t.check("those that failed at the commit checked out", listed(out, 1), [first[0], first[2]])
    t.check("the filter said, and how many", listed(out, 2)[0], "Recent runs 2 of 3 / status == failed and commit == HEAD")
    t.check("another filter", listed(out, 3), [first[1]])
    t.check("none again", listed(out, 4), first)
    out = t.once(at + RUNS + FILTER % "stauts == failed" + "findfoot;runsdump", f, env=env)
    t.check("a filter that cannot be read is asked again, and why", (any('A run has no "stauts"' in l for l in out), listed(out)), (True, first))

    # Its output and the files it made.
    out = t.once(at + RUNS + "key:Down;key:Down;key:Return;settle;frame;docdump:40", f, env=env)
    page = "\n".join(out)
    t.check("the sweep's page: what was run, its table, its file", ("N=1,2,3 : sh point.sh {N}" in page, re.search(r"2 +[\d.]+ +2 +exit 3", page) is not None, "files: sweep.csv (" in page), (True, True, True))
    out = t.once(at + RUNS + "key:Down;key:Down;key:o;settle;frame;tabsdump", f, env=env)
    t.check("o: its table", any("sweep.csv" in l for l in out), True)
    out = t.once(at + RUNS + "key:Down;key:o;settle;frame;embwait:mpi=as it was kept;embdump:mpi", f, env=env)
    lines = [l for l in out if l.startswith("emb: ")][-1][5:].split("|")
    t.check("the MPI run's output, by rank again", (lines[1], sorted(l for l in lines if "cells of" in l)), ("Ranks 0, 1", ["0 \u2502 cells of 0", "1 \u2502 cells of 1"]))

    # Again, each from the list.
    os.remove(P + "/ran.txt")
    out = t.once(at + RUNS + "key:Down;key:Down;key:shift+R;settle;runsended;runsdump", f, env=env)
    t.check("the sweep again", (ran(), listed(out)[0]), (["point"] * 3, first[2]))
    out = t.once(at + RUNS + "key:Down;key:Down;key:shift+R;settle;runsended;runsdump", f, env=env)
    t.check("the MPI run again", (ran().count("mpi"), listed(out)[0]), (2, first[1]))
    out = t.once(at + RUNS + "key:Down;key:Down;key:shift+R;settle;buildwait;runsended;runsdump", f, env=env)
    t.check("the step check again", ("step" in ran(), listed(out)[0]), (True, first[0]))

    # At the next commit, none failed there.
    t.write("s/a.txt", "b\n")
    git_in(t, "s", "commit", "-q", "-a", "-m", "two")
    out = t.once(at + RUNS + FILTER % "status == failed and commit == HEAD" + "runsdump;" + FILTER % "status == failed and commit != HEAD" + "runsdump", f, env=env)
    t.check("another commit checked out", (listed(out, 0), len(listed(out, 1))), (["none"], 4))


def test_which_runs_are_shown(t):
    # The kinds are chosen from a list; a run pinned stays so.
    P, f, env = of_many_sorts(t)
    t.write("s/.blit/tasks.json", '{ "tasks": [ { "label": "Note", "command": "true" }, { "label": "Kernels", "command": "true", "kind": "gpu-profile" } ] }\n')
    at = "workdir:%s;frame;buildsettle;" % P
    out = t.once(at + "buildrun:Note;buildwait;buildrun:Kernels;buildwait;runsended;" + SWEEP, f, env=env)
    out = t.once(at + RUNS + "key:t;settle;frame;finddump;text:profile;settle;frame;key:Return;settle;frame;runsdump;runsdump:panel", f, env=env)
    pick = [l for l in out if l.startswith("pick")]
    t.check("the kinds there are, and how many of each", [k in pick[-1] for k in ("All runs (3)", "sweep (1)", "profile (1)", "run (1)", "mpi (")] if pick else out, [True, True, True, True, False])
    t.check("a GPU profile's task is a profile", listed(out, 0), ["profile Kernels ok"])
    t.check("said above them", listed(out, 1)[0], "Recent runs: profile 1 of 3")
    out = t.once(at + RUNS + "key:p;settle;runsdump", f, env=env)
    t.check("pinned", listed(out)[0], "sweep sh point.sh {N} 3 points, 1 failed (pinned)")
    out = t.once(at + RUNS + FILTER % "pinned" + "runsdump;key:p;settle;runsdump", f, env=env)
    t.check("still pinned, and found so; then no more", (listed(out, 0), listed(out, 1)), (["sweep sh point.sh {N} 3 points, 1 failed (pinned)"], ["none"]))


def test_the_files_of_runs_are_limited(t):
    # A limit of 1 MB: the oldest run's files go first, a pinned run's never;
    # what does not fit is said; what is kept is deleted when asked.
    P, f, env = of_many_sorts(t)
    t.init(INIT + "blit.opt.build.results_mb = 1\n")
    t.write("s/rank.sh", "head -c 200000 /dev/zero | tr '\\0' x | fold -w 100\n")  # (400 KB from the two ranks, with their labels more)
    at = "workdir:%s;frame;buildsettle;" % P
    has = lambda: sorted((os.path.getsize(os.path.join(d, n)) for d, _, names in os.walk(t.dir) if "/results/" in d for n in names), reverse=True)
    t.once(at + MPI, f, env=env)
    t.once(at + RUNS + "key:p;settle;runswait", f, env=env)
    size = has()
    t.check("the first one's output is kept whole", (len(size), 400_000 < (size or [0])[0] < 524_288), (1, True))
    t.once(at + MPI, f, env=env)
    t.check("the second's beside it", len(has()), 2)
    t.once(at + MPI, f, env=env)
    out = t.once(at + RUNS + "runsdump:panel;key:Down;key:o;settle;key:Down;key:o;settle;embwait:mpi=as it was kept;embdump:mpi", f, env=env)
    t.check("the third's took the second's place, and not the pinned one's", len(has()), 2)
    t.check("how much is kept, said", (re.search(r"8\d\d\.\d KB of 1 MB kept, 4\d\d\.\d KB pinned", " | ".join(listed(out, 0))) is not None, listed(out, 0)), (True, listed(out, 0)))
    t.check("the second says where its file went", any("output.txt" in l and "let go" in l for l in out), True)
    t.check("the pinned one's opens", any(l.startswith("emb: mpirun -np 2 sh rank.sh") for l in out), True)
    t.write("s/rank.sh", "head -c 600000 /dev/zero | tr '\\0' x | fold -w 100\n")
    out = t.once(at + MPI + "runsdump", f, env=env)
    t.check("one larger than the limit: the run is listed, its files are not kept, and that is said", (len(listed(out)), len(has()), any("were not kept with its run: they are" in l for l in out)), (4, 2, True))
    out = t.once(at + RUNS + "key:shift+X;settle;frame;finddump;key:Return;settle;frame;key:Return;settle;runswait;runsdump", f, env=env)
    t.check("cleaned up: all but the pinned one's, the runs still listed", (len(has()), len(listed(out))), (1, 4))
    t.init(INIT + "blit.opt.build.results_mb = 0\n")
    out = t.once(at + RUNS + "runsdump", f, env=env)
    t.check("a lower limit: the pinned run's files are past it, which is said, and they stay", (any("The pinned runs' files take 449.2 KB, more than the 0 B" in l for l in out), len(has())), (True, 1))


def test_no_value_of_the_environment_is_kept(t):
    # A run configuration sets a variable to a secret: run as a task, in a
    # clean environment and profiled, its runs are kept without the value,
    # which is the configuration's as it is when one is run again. Where the
    # configuration no longer sets it, or is gone, that is said.
    setup(t)
    t.tool("cc")
    secret, other = "made-up-s3cret-Zq81", "another-made-up-value-7Yw"
    P = t.path("e")
    f = t.write("e/a.txt", "a\n")
    t.write("app.c", '#include <stdio.h>\n#include <stdlib.h>\nint main(void) {\n  const char *v = getenv("TOKEN");\n  char *p = malloc(1 << 20);\n  FILE *f = fopen("%s", "a"); fprintf(f, "%%s\\n", v ? v : "none"); fclose(f);\n  puts(v ? "token set" : "no token"); free(p);\n}\n' % t.path("seen.txt"))
    os.makedirs(P, exist_ok=True)
    subprocess.run(["cc", "-g", "-o", P + "/app", t.path("app.c")], check=True)

    def configure(env, name="app"):
        t.write("e/.blit/run.json", json.dumps({"configurations": [{"name": name, "program": "app", "env": env}]}) + "\n")

    def seen():
        got = open(t.path("seen.txt")).read().split() if os.path.exists(t.path("seen.txt")) else []
        t.write("seen.txt", "")
        return got

    def kept():
        """The files blit keeps that have the value: all there are but the project's own."""
        out = []
        for d, _, names in os.walk(t.dir):
            for n in names:
                at = os.path.relpath(os.path.join(d, n), t.dir)
                if at in ("seen.txt", "e/.blit/run.json"):
                    continue
                with open(os.path.join(d, n), "rb") as r:
                    text = r.read()
                if secret.encode() in text or other.encode() in text:
                    out.append(at)
        return sorted(out)

    git_in(t, "e", "init", "-q", "-b", "main")
    git_in(t, "e", "add", "-A")
    git_in(t, "e", "commit", "-q", "-m", "one")
    at = "workdir:%s;frame;buildsettle;" % P
    env = {"BLIT_ALLOC_RATE": "1"}
    configure({"TOKEN": secret, "LEVEL": "3"})
    out = t.once(at + "buildrun:app;buildwait;runsended;command:Run a task in a clean environment\u2026;text:app;key:Return;buildwait;runsended;prof:kind=allocations;profrecord;profwait;runsended;runsdump", f, env=env)
    t.check("each run had the value", (seen()[:1], "profile" in listed(out)[0]), ([secret], True))
    t.check("they are listed", sorted(r.split()[0] for r in listed(out)), ["profile", "run", "run"])
    db = [os.path.join(d, n) for d, _, names in os.walk(t.dir) for n in names if n.startswith("state.db")]
    t.check("the names of its variables are kept", any(b"TOKEN" in open(p, "rb").read() for p in db), True)
    t.check("its value in no file blit keeps", kept(), [])

    # Again: with the value the configuration has now.
    configure({"TOKEN": other, "LEVEL": "3"})
    rows = {r.split()[0]: i for i, r in reversed(list(enumerate(listed(out))))}
    down = lambda kind: "key:Down;" * rows[kind]
    out = t.once(at + RUNS + down("profile") + "key:shift+R;settle;profwait;runsended;runsdump", f, env=env)
    t.check("the profile again: the value is the configuration's now", (seen(), len(listed(out))), ([other], 4))
    last = len(listed(out)) - 1
    out = t.once(at + RUNS + "key:Down;" * last + "key:shift+R;settle;buildwait;runsended;runsdump", f, env=env)
    t.check("the task's again: it too", (seen(), len(listed(out))), ([other], 5))
    t.check("still in no file", kept(), [])

    # The configuration changed, then gone.
    configure({"LEVEL": "3"})
    out = t.once(at + RUNS + "key:End;key:shift+R;settle;toastdump;runsdump", f, env=env)
    t.check("no longer set: said, and not run", (any("it no longer sets TOKEN, whose value is not kept with a run" in l for l in out), seen(), len(listed(out))), (True, [], 5))
    configure({"TOKEN": other, "LEVEL": "3"}, "renamed")
    out = t.once(at + RUNS + "key:End;key:shift+R;settle;toastdump;runsdump", f, env=env)
    t.check("gone: said, and not run", (any('the run configuration "app" is gone' in l for l in out), seen(), len(listed(out))), (True, [], 5))


def test_a_count_of_events_is_a_run(t):
    # perf stat on another machine (a Linux one stood in for, so that a Mac
    # runs this too): listed after a restart with what it counted, counted
    # again from the list, and its table opened.
    P, f, env = of_many_sorts(t)
    os.remove(t.path("bin/uname"))  # (blit's agent is this machine's)
    t.write("there/app", '#!/bin/sh\necho "$1" >>"%s"\n' % t.path("counted.txt"), 0o755)
    t.write("bin/perf", """#!/bin/sh
while [ "$1" != -- ]; do [ "$1" = -o ] && out=$2; shift; done
shift
"$@"
echo '{"counter-value" : "1200.000000", "unit" : "", "event" : "cycles"}' >"$out"
echo '{"counter-value" : "3400.000000", "unit" : "", "event" : "instructions"}' >>"$out"
""", 0o755)
    t.write("there/.profile", 'PATH="%s:$PATH"\n' % t.path("bin"))
    env = dict(env, BLIT_SSH=os.path.join(t.here, "fake-ssh.sh"), BLIT_FAKE_HOME=t.path("there"))
    at = "workdir:%s;frame;buildsettle;" % P
    out = t.once(at + "prof:program=ssh://box%s;prof:args=seven;command:Count the Profile tab's program's events (perf stat);settle;runsended" % t.path("there/app"), f, env=env)
    out = t.once(at + RUNS + "runsdump;key:shift+R;settle;runsended;runsdump", f, env=env)
    first = listed(out, 0)
    t.check("listed after a restart", first, ["profile app, perf stat 2 events counted"])
    t.check("counted again, with the same argument", (open(t.path("counted.txt")).read().split(), listed(out)), (["seven"] * 2, first * 2))
    out = t.once(at + RUNS + FILTER % "kind = profile and commit == HEAD" + "runsdump;key:o;settle;frame;tabsdump", f, env=env)
    t.check("found by its kind and commit, and its table opened", (len(listed(out)), any("events.tsv" in l for l in out)), (2, True))


def test_commands_of_the_list(t):
    # The filter and the clean-up from the command line, with the tab not on show.
    P, f, env = of_many_sorts(t)
    at = "workdir:%s;frame;buildsettle;" % P
    out = t.once(at + SWEEP + MPI, f, env=env)
    out = t.once(at + "command:Filter the recent runs\u2026;runswait;settle;frame;" + TYPED % "kind = sweep" + "runsdump;runsdump:panel", f, env=env)
    t.check("filtered", (listed(out, 0), listed(out, 1)[0]), (["sweep sh point.sh {N} 3 points, 1 failed"], "Recent runs 1 of 2 / kind = sweep"))
    out = t.once(at + "command:Clean up the files of finished runs\u2026;settle;frame;finddump;key:Return;settle;frame;key:Return;settle;runswait;" + RUNS + "runsdump;runsdump:panel", f, env=env)
    t.check("what there is to delete", any("Files of all runs that are not pinned (" in l for l in out), True)
    t.check("gone, the runs still listed", (len(listed(out, 0)), any("Deleted " in l for l in out)), (2, True))


BENCH_INIT = INIT + "blit.opt.bench.warmup = 1\nblit.opt.bench.runs = 6\nblit.opt.bench.seconds = 0\n"


def test_benchmark_commands(t):
    # Two commands with a known difference, asked for one after another:
    # timed in the build's terminal, put in the right order on a page, their
    # results kept by commit. Again at the next commit, where one is slower:
    # that it is, and than which commit, said and shown. (The differences are
    # far more than a busy Mac adds to a short run: 30 to 150 ms.)
    t.init(BENCH_INIT)
    t.env["SHELL"] = "/bin/sh"
    P = t.path("b")
    t.write("b/work.sh", "sleep 0.03\n")
    t.write("b/other.sh", "sleep 0.4\n")
    git_in(t, "b", "init", "-q", "-b", "main")
    git_in(t, "b", "add", "-A")
    git_in(t, "b", "commit", "-q", "-m", "one")
    first = git_in(t, "b", "rev-parse", "HEAD")[:10]
    out = t.once("workdir:%s;frame;command:Benchmark commands…;frame;text:sh other.sh;key:Return;frame;text:sh work.sh;key:Return;frame;key:Return;messagewait:Benchmark: ;frame;lsptext;tabsdump" % P, P + "/work.sh")
    md = next((l for l in out if l.startswith("# Benchmark")), "")
    t.check("the quicker is the fastest, though given last", "**`sh work.sh` is the fastest.** The next, `sh other.sh`, takes" in md, True)
    t.check("in order, six runs each", re.findall(r"\| `([^`]*)` \| (\d+) \|", md), [("sh work.sh", "6"), ("sh other.sh", "6")])
    t.check("the first results, at the commit", ("These are the first results kept" in md, "At %s, " % first in md), (True, True))
    kept = [k for k in os.listdir(t.state(P, "bench")) if k.endswith(".json")]
    t.check("kept by the commit", [k[18:] for k in kept], [first + ".json"])
    t.write("b/work.sh", "sleep 0.8\n")
    git_in(t, "b", "commit", "-q", "-a", "-m", "two")
    out = t.once("workdir:%s;frame;command:Benchmark the same commands again;messagewait: ms at %s to ;frame;lsptext" % (P, first), P + "/work.sh")
    md = next((l for l in out if l.startswith("# Benchmark")), "")
    t.check("the slowdown, and since which commit", re.findall(r"\*\*Slower than before:\*\* `([^`]*)` went from [\d.]+ ms at (\w+) to [\d.]+ m?s \([\d.]+ times as long\)", md), [("sh work.sh", first)])
    t.check("the order turned round", "**`sh other.sh` is the fastest.**" in md, True)
    out = t.once("workdir:%s;frame;command:What changed since the last commit;runswait;lsptext" % P, P + "/work.sh")
    md = out[-1] if out else ""
    t.check("its numbers among the commit's, as the benchmark's page has them: slower", re.findall(r"\| bench: sh work\.sh \| [\d.]+ s \| [\d.]+ s \| \+[\d.]+% \| ([^|]*) \|", md), ["worse"])
    t.check("the other's, no slower: not a row", "| bench: sh other.sh |" in md, False)


def test_coverage_by_commit(t):
    # The lines a whole run of the tests covered, kept at the commit: three
    # of four at the first, three of five at the next. The tests run one by
    # one with coverage each say nothing of the project, and are not kept.
    V = testing.venv_project(t)
    t.tool("git")
    f = V + "/tests/test_v.py"
    git_in(t, "venv", "init", "-q", "-b", "main")
    git_in(t, "venv", "add", "-A")
    git_in(t, "venv", "commit", "-q", "-m", "one")
    whole = "workdir:%s;frame;builddump;command:Run the tests with coverage;testdump;coveragedump;settle" % V
    changed = "workdir:%s;frame;command:What changed since the last commit;runswait;lsptext" % V
    t.once(whole, f)
    python = t.path("venv/.venv/bin/python")
    with open(python) as r:
        text = r.read()
    with open(python, "w") as w:
        w.write(text.replace('"missing_lines": [6]', '"missing_lines": [6, 7]'))
    git_in(t, "venv", "commit", "-q", "-a", "-m", "two")
    t.once("workdir:%s;frame;testdump;command:Locate the fault (each test alone, with coverage);testdump;coveragedump;settle" % V, f)
    md = t.once(changed, f)[-1]
    t.check("each test's alone: not kept", re.findall(r"\| line coverage \|[^/]*?\| (new|gone|[-+][\d.]+ points) \|", md), ["gone"])
    t.once(whole, f)
    md = t.once(changed, f)[-1]
    t.check("a whole run's: what changed, in points", "| line coverage | 75 % | 60 % | -15.0 points | worse |" in md or md, True)


def test_benchmark_noisy_or_failing(t):
    # A command whose every third run is far slower: its runs marked, and it
    # noisy. One that fails is not timed, and nothing is kept.
    t.init(BENCH_INIT.replace("runs = 6", "runs = 9"))
    t.env["SHELL"] = "/bin/sh"
    P = t.path("n")
    t.write("n/uneven.sh", "echo x >> count\nif [ $(($(wc -l < count) % 3)) = 0 ]; then sleep 1; fi\nsleep 0.02\n")
    t.write("n/a.txt", "\n")
    out = t.once("workdir:%s;frame;command:Show the last benchmark of commands;messagewait:No benchmark of commands is kept" % P, P + "/a.txt")
    t.check("none kept yet, said", [l for l in out if "nothing said" in l], [])
    out = t.once("workdir:%s;frame;command:Benchmark commands…;frame;text:false;key:Return;frame;key:Return;buildtextwait:It ended with exit status 1, so it was not timed" % P, P + "/a.txt")
    t.check("one that fails says so", [l for l in out if l.startswith("buildtextwait")], [])
    t.check("and keeps nothing", os.path.isdir(t.state(P, "bench")) and os.listdir(t.state(P, "bench")) or [], [])
    t.once("workdir:%s;frame;command:Benchmark commands…;frame;text:sh uneven.sh;key:Return;frame;key:Return;messagewait:(noisy)" % P, P + "/a.txt")
    out = t.once("workdir:%s;frame;command:Show the last benchmark of commands;cppwait;frame;lsptext" % P, P + "/a.txt")
    md = next((l for l in out if l.startswith("# Benchmark")), "")
    t.check("noisy, and its slow runs named", ("%, **noisy** |" in md, re.search(r"\d outliers of 9 runs, (?:run \d \([^)]*\), )*run 5 ", md) is not None), (True, True))

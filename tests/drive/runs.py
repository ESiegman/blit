"""Runs that remember (src/app/appprov.cpp, src/app/appvariant.cpp): code
variants in a script, wrapped and switched in place; and each run of a
task kept with its commit, the variants active, what it read and what it
wrote, so that "Where did this file come from?" names the run that wrote
a file, says whether what it read has changed since, and what differed
from the run before.
"""

import os
import re
import subprocess
import time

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
    t.check("its numbers among the commit's", "bench: sh work.sh" in (out[-1] if out else ""), True)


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

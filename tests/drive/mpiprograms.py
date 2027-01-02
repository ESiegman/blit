"""MPI programs by rank (src/app/appmpi.cpp, appmpimap.cpp): a run's output
split and filtered by rank, and where eight ranks wait, one of them slow,
which is named. By stand-ins (tests/mpi/) for Open MPI and for MPICH, each
with its own MPI's options, labels and way with a signal, under which blit's
recorder is really built and put into the ranks; and by the real ones, where
they are installed. (A variable across the ranks: debug.py.)
"""

import json
import os
import re
import shutil
import subprocess
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"

HEAD = """#pragma once
#define MPI_VERSION 3
typedef int MPI_Comm, MPI_Datatype, MPI_Op, MPI_Request, MPI_Message, MPI_Win, MPI_Group, MPI_Info, MPI_File, MPI_Fint;
typedef long MPI_Aint;
typedef long long MPI_Offset;
typedef struct { int source; } MPI_Status;
enum { MPI_SUCCESS, MPI_COMM_NULL = 0, MPI_COMM_WORLD = 1, MPI_DOUBLE = 1, MPI_SUM = 1 };
"""
OWN = ["Init(int *argc, char ***argv)", "Init_thread(int *argc, char ***argv, int required, int *provided)", "Finalize(void)", "Abort(MPI_Comm comm, int code)",
       "Comm_rank(MPI_Comm comm, int *n)", "Comm_size(MPI_Comm comm, int *n)", "Comm_test_inter(MPI_Comm comm, int *is)", "Initialized(int *is)", "Finalized(int *is)"]
DONE = ("MPI_Barrier", "MPI_Allreduce")


def standin(t, kind):
    """The stand-in MPI made and installed under KIND/, its folder of programs given back."""
    d, src = t.path(kind), os.path.join(t.here, "mpi")
    os.makedirs(d + "/bin")
    recorder = open(os.path.join(t.here, "..", "src", "editor", "mpirun", "blit_mpiwait.c"), encoding="utf-8").read()
    head, rest = HEAD, '#include "mpi.h"\n'
    for o in OWN:
        head += "int MPI_%s;\nint PMPI_%s;\n" % (o, o)
    head += "static inline MPI_Comm PMPI_Comm_f2c(MPI_Fint c) { return c; }\n"
    for name, params in re.findall(r"WRAP\((MPI_\w+?)(?:##_)?, (\([^()]*\)), \(", recorder):
        for a, b in ((r"\bCOMM\b", "MPI_Comm comm"), (r"\b[ND]\b", "int"), (r"\bT\b", "MPI_Datatype")):
            params = re.sub(a, b, params)
        head += "int %s%s;\nint P%s%s;\n" % (name, params, name, params)
        if name not in DONE:
            rest += "int %s%s { return 1; }\nint P%s%s { return 1; }\n" % (name, params, name, params)
    t.write(kind + "/mpi.h", head)
    t.write(kind + "/rest.c", rest)
    lib = "libmpi.dylib" if t.mac else "libmpi.so"
    subprocess.run(["cc", "-w", "-I", d, "-fPIC"] + (["-dynamiclib", "-install_name", "@rpath/" + lib] if t.mac else ["-shared"]) + ["-o", os.path.join(d, lib), os.path.join(src, "mpi.c"), d + "/rest.c"], check=True)
    t.write(kind + "/bin/mpicc", '#!/bin/sh\n[ "$1" = -show ] && { echo cc; exit 0; }\nexec cc -I "%s" "$@" -L "%s" -lmpi "-Wl,-rpath,%s"\n' % (d, d, d), 0o755)
    t.write(kind + "/bin/mpirun", '#!/bin/sh\nexec "%s" "%s" %s "$@"\n' % (sys.executable, os.path.join(src, "mpirun.py"), kind), 0o755)
    return d + "/bin"


def project(t, mpicc):
    t.init(INIT)
    d = t.path("p")
    os.makedirs(d, exist_ok=True)
    shutil.copy(os.path.join(t.here, "mpi", "solver.c"), d)
    subprocess.run([mpicc, "-g", "-O0", "-o", "solver", "solver.c"], cwd=d, check=True)
    return d


def started(t, d, **more):
    b = t.blit(os.path.join(d, "solver.c"), cwd=d, size="1500x900", env=more)
    b("workdir:%s;frame" % d)
    return b


def typed(command, what):
    return "command:%s\u2026;settle;frame;key:cmd+a;text:%s;key:Return;" % (command, what)


def emb(b, script, what):
    return [l for l in b(script + ";embdump:" + what) if l.startswith("emb: ")][-1][5:]


SLOW = re.compile(r"Rank 5 is slow: the others wait for it (\d+)% of the run \([\d.]+ m?s each\), most of it in MPI_Allreduce at solver\.c:19")
RECORD, RUN = "Record where the MPI ranks wait", "Run an MPI program, its output by rank"


def slow_one(t, b, command):
    """A run of eight ranks recorded: its slow rank named, on the map and in words; its output by rank."""
    out = b(typed(RECORD, command) + "messagewait:others wait for it;settle;frame")
    t.check("the slow rank named, and where the others wait", [l for l in out if SLOW.search(l)] != [], True)
    got = emb(b, "embwait:mpimap=Where the MPI ranks wait;settle;frame", "mpimap").split(" | ")
    t.check("on the map, in front", (SLOW.match(got[1]) is not None, got[2]), (True, "8 ranks, 13 columns of 13, each MPI_Allreduce at solver.c:19"))
    waited = [int(n) for n in got[3].split()]
    t.check("each rank's row: rank 5's waited least by far", (len(waited), waited[5] < 20, min(waited[:5] + waited[6:]) > 50), (8, True, True))
    got = emb(b, "key:b;settle;frame", "mpimap").split(" | ")[4]
    t.check("the step held up most: rank 5's", got.startswith("rank 5, step ") and got.endswith("the others waited for it"), True)
    got = emb(b, "key:k;settle;frame", "mpimap").split(" | ")[4]
    t.check("a rank up: it waited, and where", re.match(r"rank 4, step \d+: waited \d.* ms of \d.* ms \(\d+%\), most in MPI_Allreduce at solver\.c:19$", got) is not None, True)
    t.check("Enter: that call", re.findall(r"\b\d+:\d+", b("key:Return;frame;vimdump")[-1]), ["19:1"])
    lines = emb(b, "command:Show the MPI ranks' output;settle;frame", "mpi").split("|")
    t.check("its output, a line each, and how it ended", (lines[0].startswith(command + " \u00b7 ended well after "), lines[1], sorted(l for l in lines if re.match(r"\d \u2502 (\d|sum)", l))),
            (True, "Ranks 0-7", sorted("%d \u2502 %s" % (r, s) for r in range(8) for s in ("4000 cells" if r == 5 else "1000 cells", "sum 28"))))


def test_open_mpi(t):
    """Open MPI's way: --tag-output, -x; its run configuration's command offered."""
    bin_ = standin(t, "openmpi")
    d = project(t, bin_ + "/mpicc")
    slow_one(t, started(t, d), bin_ + "/mpirun -np 8 ./solver")


def test_mpich(t):
    """MPICH's: -prepend-pattern, -genv."""
    bin_ = standin(t, "mpich")
    d = project(t, bin_ + "/mpicc")
    slow_one(t, started(t, d), bin_ + "/mpirun -np 8 ./solver")


def test_the_real_ones(t):
    """The real Open MPI and MPICH, each where it is installed."""
    ran = 0
    for launcher, says, more in (("mpirun.openmpi", "Open MPI", "--oversubscribe "), ("mpirun.mpich", "HYDRA", ""), ("mpirun", "", "")):
        path, cc = shutil.which(launcher), shutil.which(launcher.replace("mpirun", "mpicc"))
        if not path or not cc or (launcher == "mpirun" and ran):
            continue
        version = subprocess.run([path, "--version"], capture_output=True, text=True).stdout
        if says not in version or not ("Open MPI" in version or "HYDRA" in version):
            continue
        more = more or ("--oversubscribe " if "Open MPI" in version else "")
        d = project(t, cc)
        slow_one(t, started(t, d), path + " " + more + "-np 8 ./solver")
        ran += 1
    if not ran:
        t.skip("neither Open MPI nor MPICH is installed")


def test_output(t):
    """A run's output filtered and split; a rank's own tab; another tab's labelled text split."""
    bin_ = standin(t, "openmpi")
    d = project(t, bin_ + "/mpicc")
    b = started(t, d)
    tab = emb(b, typed(RUN, bin_ + "/mpirun -np 8 ./solver 1") + "embwait:mpi=ended well", "mpi").split("|")
    t.check("run without a record", "rank five has too many cells" in " ".join(tab), True)
    parts = emb(b, "key:s;settle;frame", "mpi").split("|")
    t.check("a part for each, those that said the same together", [l for l in parts if l.startswith("Rank")][1:],
            ["Ranks 0-4, 6, 7 \u00b7 2 lines, the same from each", "Rank 5 \u00b7 3 lines"])
    got = emb(b, "key:f;settle;frame;key:cmd+a;text:4-6 cells;key:Return;settle;frame", "mpi").split("|")
    t.check("filtered by rank and by text", (got[1], [l for l in got if l.startswith("  ")]),
            ("Ranks 0-7 \u00b7 only ranks 4-6, lines with \"cells\" (4 of 17 lines)", ["  1000 cells", "  4000 cells", "  rank five has too many cells"]))
    got = emb(b, "key:a;key:s;settle;frame;key:cmd+Home;key:Down;key:Down;key:Down;key:Down;settle;frame;key:Return;settle;frame", "mpi").split("|")
    only = re.match(r"Ranks 0-7 \u00b7 only rank (\d) ", got[1])
    t.check("Enter: only that line's rank", only is not None and {l.split()[0] for l in got if "\u2502" in l} == {only.group(1)}, True)
    out = b("key:a;settle;frame;key:cmd+Home;key:Down;key:Down;key:Down;key:Down;key:o;settle;frame;tabsdump")
    t.check("o: a tab of its own", re.search(r"\bRank \d\b", out[-1]) is not None, True)
    t.write("p/run.log", "[0] reading\n[1] reading\n[1] no such file\n[0] done\n")
    t.write("p/plain.log", "reading\ndone\n")
    got = emb(b, "open:%s;frame;command:Split this output by MPI rank;settle;frame;key:s;settle;frame" % (d + "/run.log"), "mpi")
    t.check("a log of another run's, split", got.split("|")[4:], ["Rank 0 \u00b7 2 lines", "  reading", "  done", "", "Rank 1 \u00b7 2 lines", "  reading", "  no such file", ""])
    out = b("open:%s;frame;command:Split this output by MPI rank;settle;frame" % (d + "/plain.log"))
    t.check("one with no labels: how to get them", any("No line of this tab says which rank printed it" in l for l in out), True)


def test_stopped(t):
    """A long run stopped: the records so far are kept, with each MPI's own way of ending."""
    for kind in ("openmpi", "mpich"):
        bin_ = standin(t, kind)
        d = project(t, bin_ + "/mpicc")
        b = started(t, d)
        b(typed(RECORD, bin_ + "/mpirun -np 8 ./solver 10000") + "embwait:mpi=7 \u2502 1000 cells;wait:900;command:Stop the MPI run;embwait:mpi=stopped after;settle;frame")
        got = emb(b, "embwait:mpimap=Where the MPI ranks wait;settle;frame", "mpimap")
        t.check(kind + ": stopped, the slow rank named all the same", SLOW.search(got) is not None, True)
        left = subprocess.run(["pgrep", "-f", "solver 10000"], capture_output=True, text=True).stdout.split()
        t.check(kind + ": and none of its ranks left", left, [])


def test_missing(t):
    """What is not there is named: the launcher, mpicc, a launcher in the command, a program without MPI."""
    bin_ = standin(t, "openmpi")
    d = project(t, bin_ + "/mpicc")
    b = started(t, d)

    def said(command, what):
        return " ".join(b(typed(RECORD, command) + "messagewait:" + what + ";settle;frame"))
    under = b(typed(RECORD, "./solver") + "settle;frame;finddump;key:Escape")[0]
    t.check("no launcher named", "The command starts no MPI launcher (mpirun, mpiexec or srun): ./solver)" in under, True)
    t.check("one not installed", "not run: " + t.path("none/mpirun") + " is not installed" in said(t.path("none/mpirun") + " -np 2 ./solver", "is not installed"), True)
    t.write("p/plain", "#!/bin/sh\necho hello\n", 0o755)
    t.check("a program without MPI", "no rank wrote a record" in said(bin_ + "/mpirun -np 2 ./plain", "wrote a record"), True)
    os.remove(bin_ + "/mpicc")
    os.makedirs(t.path("few"))
    for tool in ("sh", "uname", "head", "readlink"):  # (and no mpicc of this machine's)
        os.symlink(shutil.which(tool), t.path("few/" + tool))
    b = started(t, d, PATH=t.path("few"))
    t.check("no mpicc", "mpicc is not installed on " + t.machine + ", and Open MPI's builds blit's recorder" in said(bin_ + "/mpirun -np 2 ./solver", "mpicc is not"), True)


def test_run_configuration(t):
    """A run configuration that starts with mpirun: its command is the one offered."""
    bin_ = standin(t, "mpich")
    d = project(t, bin_ + "/mpicc")
    t.write("p/.blit/run.json", json.dumps({"configurations": [{"name": "eight", "program": bin_ + "/mpirun", "args": "-np 8 ./solver 2"}]}))
    b = started(t, d)
    got = emb(b, "buildsettle;command:%s\u2026;settle;frame;key:Return;embwait:mpi=ended well" % RUN, "mpi")
    t.check("run as it is", got.startswith(bin_ + "/mpirun -np 8 ./solver 2 \u00b7 ended well"), True)

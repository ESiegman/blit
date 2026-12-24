"""Traces of many ranks and of NVIDIA GPUs in the Trace tab (traceotf2.cpp,
tracensys.cpp, nsysexport.cpp): an OTF2 archive as Score-P writes one, two
ranks' Nsight Systems exports beside each other, each on one clock with its
messages followed from rank to rank; a .nsys-rep through nsys (a stand-in
here), once, and what is said where nsys is not. The files are written by
blit_ranktrace_test, whose own checks are the readers'.
"""

import glob
import os
import subprocess

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"

# (What the driver asks of nsys: `nsys export --type sqlite --force-overwrite true --output OUT IN`.)
NSYS = """#!/bin/sh
echo "$1 $2 $3" >> "%s"
[ "$1" = export ] || exit 2
for last; do :; done
grep -q broken "$last" && { echo "Unable to read the report" >&2; exit 1; }
while [ $# -gt 0 ]; do [ "$1" = --output ] && out=$2; shift; done
cp "%s" "$out"
"""


def make(t):
    os.makedirs(t.path("runs"), exist_ok=True)
    program = os.path.join(os.path.dirname(t.binary), "blit_ranktrace_test")
    subprocess.run([program, "make", t.path("runs")], env=t.env, check=True, timeout=60)
    t.init(INIT)
    return t.path("runs")


def opened(t, what, after="tracedump"):
    return t.once("workdir:%s;frame;command:Open a trace…;key:ctrl+U;text:%s;key:Return;tracewait;frame;%s" % (t.path("runs"), what, after), size="2600x1000")


def groups(lines):
    return [l.strip()[2:].split("  ")[0] for l in lines if l.startswith(" ▾")]


def test_an_otf2_archive(t):
    runs = make(t)
    path = runs + "/scorep/traces.otf2"
    got = opened(t, path)
    t.check("Score-P's archive: what it is", got[1].strip(), "traces.otf2 on cluster  OTF2 · Score-P 8.4 · 125 ms · 124 spans · 4 ranks · 24 messages")
    t.check("a group for each rank, with its node", groups(got), ["MPI Rank 0 · node0", "MPI Rank 1 · node0", "MPI Rank 2 · node1", "MPI Rank 3 · node1"])
    t.check("opened as a file is", t.once("open:%s;tracewait;frame;tracedump" % path, size="2600x1000")[1], got[1])
    got = opened(t, path, "key:/;text:MPI_Isend;key:Return;frame;tracedump:status;key:f;frame;tracedump:status;key:f;frame;tracedump:status")
    t.check("a send found, f to the receive on the next rank, and back", got,
            ["MPI_Isend · 100 µs · at 101 ms · MPI · to MPI Rank 0, 64.0 KB · f: 1 linked span", "MPI_Recv · 810 µs · at 101 ms · MPI · from MPI Rank 3, 64.0 KB · f: 1 linked span",
             "MPI_Isend · 100 µs · at 101 ms · MPI · to MPI Rank 0, 64.0 KB · f: 1 linked span"])
    # (The ranks come to it one after another, 0.1 ms apart, and leave together: on one clock, each is 0.1 ms shorter than the one before.)
    got = opened(t, path, "key:/;text:MPI_Allreduce;key:Return;frame;tracedump:status;key:f;frame;tracedump:status;key:f;frame;tracedump:status")
    t.check("an Allreduce, f to the other ranks' parts of it, on one clock", [l.split(" · f:")[0] for l in got],
            ["MPI_Allreduce · %d µs · at 102 ms · MPI · Allreduce, 4 ranks, 8 B sent, 8 B received" % us for us in (900, 800, 700)])


def test_an_archive_not_whole(t):
    runs = make(t)
    os.remove(runs + "/scorep/traces/2.evt")
    got = opened(t, runs + "/scorep/traces.otf2", "messagewait:Not all of traces.otf2 could be read: ;tracedump")
    t.check("a rank's file missing: said, and the rest shown", [l.strip() for l in got if "messagewait" in l or "ranks" in l], ["traces.otf2 on cluster  OTF2 · Score-P 8.4 · 125 ms · 93 spans · 4 ranks · 18 messages · incomplete"])
    os.remove(runs + "/scorep/traces.def")
    got = opened(t, runs + "/scorep/traces.otf2", "frame")
    t.check("no definitions: said", got, ["blit: Cannot read traces.otf2: its definitions, traces.def beside it, could not be read: there is no such file"])


def test_nsight_systems_ranks(t):
    runs = make(t)
    got = opened(t, runs + "/run_rank0.sqlite")
    t.check("an export, the other rank's beside it read with it", got[1].strip(),
            "halo on 2 machines · Test GPU  Nsight Systems 2026.5.2 · 6.00 ms · 19 API calls · 2 dispatches · 2 copies · 4 CPU samples · 4 markers · 2 ranks · 3 messages")
    t.check("a group for each rank", groups(got)[:2], ["Rank 0 · halo 4000 · no", "Rank 1 · halo 4001 · no"])
    got = opened(t, runs + "/run_rank0.sqlite", "key:/;text:MPI_Send;key:Return;frame;tracedump:status;key:f;frame;tracedump:status;key:/;text:cudaLaunch;key:Return;frame;tracedump:status;key:f;frame;tracedump:status")
    t.check("f: a message to the other rank, and a launch to its kernel", got,
            ["MPI_Send · 100 µs · at 4.00 ms · MPI · to rank 1 · 64 KB · tag 7 · f: 2 linked spans", "MPI_Irecv · 10.0 µs · at 3.90 ms · MPI · from rank 0 · 64 KB · tag 7 · f: 2 linked spans",
             "cudaLaunchKernel · 50.0 µs · at 800 µs · CUDA API · f: 1 linked span", "halo::sweep<float> · 2.00 ms · at 1.70 ms · grid 64×64×1 · block 256×1×1 · 24 registers · shared 2 KB · f: 1 linked span"])


def nsys_here(t, export):
    """A stand-in for nsys, first on the PATH."""
    os.makedirs(t.path("bin"), exist_ok=True)
    t.write("bin/nsys", NSYS % (t.path("asked"), export))
    os.chmod(t.path("bin/nsys"), 0o755)
    t.env["PATH"] = t.path("bin") + ":" + t.env["PATH"]


def test_a_report_through_nsys(t):
    runs = make(t)
    for r in (0, 1):
        os.rename(runs + "/run_rank%d.sqlite" % r, runs + "/export%d" % r)
    t.write("runs/one.nsys-rep", "a report")
    t.write("runs/bad.nsys-rep", "broken")
    if not any(glob.glob(p) for p in ("/usr/local/cuda/bin/nsys", "/opt/nvidia/nsight-systems*/*/bin/nsys")):  # (blit would find it)
        t.check("no nsys: said, with what makes the export where it is", opened(t, runs + "/one.nsys-rep", "frame"),
                ["blit: Cannot read one.nsys-rep: a .nsys-rep is in a format only nsys reads, and nsys is not installed on " + t.machine + "."
                 " Export it where nsys is (nsys export --type sqlite one.nsys-rep), and open the .sqlite"])
    nsys_here(t, runs + "/export0")
    head = "halo on node0 · Test GPU  Nsight Systems 2026.5.2 · 6.00 ms · 9 API calls · 1 dispatch · 1 copy · 2 CPU samples · 2 markers · 1 rank · 1 message"
    t.check("a .nsys-rep, exported by nsys", opened(t, runs + "/one.nsys-rep")[1].strip(), head)
    t.check("opened again: not exported again", (opened(t, runs + "/one.nsys-rep")[1].strip(), open(t.path("asked")).read()), (head, "export --type sqlite\n"))
    t.check("one nsys cannot read: its own words", opened(t, runs + "/bad.nsys-rep", "frame"), ["blit: Cannot read bad.nsys-rep: nsys could not export it: Unable to read the report"])


def test_on_another_machine(t):
    runs = make(t)
    os.rename(runs + "/run_rank0.sqlite", runs + "/export0")
    os.remove(runs + "/run_rank1.sqlite")
    t.write("runs/one.nsys-rep", "a report")
    nsys_here(t, runs + "/export0")
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("fake")})
    os.makedirs(t.path("fake"), exist_ok=True)
    far = lambda file: t.once("remotewait;frame;tracewait;frame;tracedump", "ssh://box" + runs + file, size="2600x1000")[1].strip()
    t.check("an archive on another machine, every rank's files fetched", far("/scorep/traces.otf2"), "traces.otf2 on cluster  OTF2 · Score-P 8.4 · 125 ms · 124 spans · 4 ranks · 24 messages")
    t.check("a .nsys-rep there, exported there", far("/one.nsys-rep"), "halo on node0 · Test GPU  Nsight Systems 2026.5.2 · 6.00 ms · 9 API calls · 1 dispatch · 1 copy · 2 CPU samples · 2 markers · 1 rank · 1 message")
    t.check("by the nsys there", open(t.path("asked")).read(), "export --type sqlite\n")

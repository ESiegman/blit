"""Profiling, end to end: a program recorded by the system's profiler
(xctrace here on a Mac), its tab, the times in its code, its threads, the
profile kept beside the project and opened again; and the same on
"another machine" through tests/fake-ssh.sh (which runs it here).
Skipped where there is no profiler to run, and on a Mac on CI.
"""

import os
import platform
import re
import shutil
import subprocess
import sys
import time

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def setup(t, *programs, there=False):
    """The profiler (else the test is skipped), the programs built in here/ (and
    spin in there/, the other machine's home), blit's settings. (Profiles are
    kept beside the folder being worked in, which is blit's own folder when
    none is chosen: blit runs in the test's folder, so that nothing is left
    behind.)"""
    if t.mac:
        # (Not on CI: xctrace on GitHub's Mac runners now and then never ends.
        # Reading its exports is tested from saved ones, tests/profile/*.xml.)
        if os.environ.get("CI"):
            t.skip("no live recordings on CI")
        found = subprocess.run(["xcrun", "--find", "xctrace"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0
        if not found and not os.access("/Applications/Xcode.app/Contents/Developer/usr/bin/xctrace", os.X_OK):
            t.skip("no xctrace")
        t.prof, t.main = "xctrace", "Main Thread"  # (the profiler, and what it calls the first thread)
    else:
        if not shutil.which("perf"):
            t.skip("no perf")
        t.prof, t.main = "perf", "threads"
    T = t.path("there")
    os.makedirs(t.path("here"))
    os.makedirs(T)
    dirs = {"spin": ["here"] + (["there"] if there else []), "threads": ["here"], "memwait": ["here"], "omp": ["here"], "reads": ["here", "there"]}
    for p in programs:
        for d in dirs[p]:
            shutil.copy(os.path.join(t.here, "profile", p + ".c"), t.path(d))
            flags = ["-fopenmp"] if p == "omp" else ["-pthread"] if p != "spin" else []
            if t.mac:  # (else the same program built by a test running beside this one has the same UUID, and its lines are looked for in that one's folder)
                flags.append("-Wl,-random_uuid")
            subprocess.run(["cc", "-O1", "-g", "-fno-omit-frame-pointer"] + flags + ["-o", p, p + ".c"], cwd=t.path(d), check=True)
    t.init(INIT)
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": T})
    if t.mac:
        t.alone_recording()


def run(t, script):
    """The lines it printed, joined by " ;; ", with the hot lines' own notes
    (L) left out of the times on lines (where a loop's time lands is up to
    the compiler; the functions' lines are not)."""
    out = t.once(script, size="1600x900")
    return " ;; ".join(re.sub(r" [0-9][0-9]*L", "", l.replace(t.dir, "@")) for l in out)


def test_openmp(t):
    # An OpenMP program's profile: its parallel region (GCC's main._omp_fn.0),
    # each thread's work and its waiting in libgomp, the region's imbalance
    # (thread 0 does four times the others' work: (4 - 7/4) / 4, 56%).
    if t.mac:
        t.skip("Apple's clang has no -fopenmp")
    setup(t, "omp")
    t.env.update({"OMP_NUM_THREADS": "4", "OMP_WAIT_POLICY": "active"})
    here = t.path("here")
    out = t.once("prof:program=%s/omp;prof:args=30;profrecord;profwait;frame;command:Show the profile's OpenMP regions;frame;dump:tabs" % here, size="1600x900")
    said = next((l for l in out if "OpenMP region" in l), "")
    m = re.search(r"1 OpenMP region on ([0-9]+) threads; main\._omp_fn\.0 ([0-9]+)% imbalanced, ([0-9]+)% waiting", said)
    t.check("its one region, on the 4 threads", (m.group(1) if m else said), "4")
    t.check("imbalanced: thread 0 did four times the others' share (56%, give or take the sampling)", bool(m and 40 <= int(m.group(2)) <= 70), True)
    t.check("the others waited (spinning in libgomp) while thread 0 worked", bool(m and int(m.group(3)) >= 20), True)
    t.check("the report in a tab", any("omp OpenMP.txt" in l for l in out), True)


def test_cpu_topology(t):
    # This machine's CPUs: its cores, threads, caches and L3 groups (Linux's
    # /sys; a Mac's sysctl), in a tab; then, with a profile in front that
    # recorded each sample's CPU (perf record --sample-cpu), where each of
    # its threads ran.
    t.init(INIT)
    out = t.once("command:Show the CPU topology;cppwait;frame;dump:tabs", size="1600x900")
    said = next((l for l in out if l.startswith("blit: this machine: ")), "")
    if t.mac:
        t.check("a Mac: its kinds of core (Performance and Efficiency; a virtual Mac says Standard)", bool(re.search(r"[0-9]+ [A-Za-z]+ cores", said)), True)
    else:
        m = re.match(r"blit: this machine: ([0-9]+) cores, ([0-9]+) threads", said)
        cpus = len([d for d in os.listdir("/sys/devices/system/cpu") if re.fullmatch(r"cpu[0-9]+", d) and os.path.exists("/sys/devices/system/cpu/%s/topology" % d)])
        t.check("its CPUs, as /sys has them", m.group(2) if m else said, str(cpus))
    t.check("in a tab", any("this_machine CPUs.txt" in l for l in out), True)
    if t.mac or not shutil.which("perf"):
        return
    setup(t, "threads")
    here = t.path("here")
    out = t.once("prof:program=%s/threads;prof:args=60;profrecord;profwait;frame;command:Show the CPU topology;cppwait;frame;dump:tabs" % here, size="1600x900")
    files = [os.path.join(dp, f) for dp, _, fs in os.walk(t.dir) for f in fs if f == "this_machine CPUs.txt"]
    text = open(files[0]).read() if files else ""
    rows = re.findall(r"^  [0-9]+ (threads|worker) +([0-9]+%)", text, re.M)
    t.check("where each of the profile's threads ran: both threads, each with its share by group", sorted(r[0] for r in rows), ["threads", "worker"])


def test_recorded_here(t):
    setup(t, "spin")
    here, prof = t.path("here"), t.prof
    got = run(t, "prof:program=%s/spin;prof:args=40;profpanel;profrecord;profwait;frame;profdump;key:Return;frame;frame;profdump;statusdump" % here)
    got = re.sub(r";; [^;]*spin\.c \| (Ln [0-9]*, Col [0-9]*).*", r";; \1", got)
    t.check(
        "recorded here: its tab, then the hottest function's source (at its definition) with the times in it",
        got,
        "1 profiles; spin by %s, 1 thread, over 10%%: inner@spin.c outer@spin.c; tab: zoom all ;; 1 profiles; spin by %s, 1 thread, over 10%%: inner@spin.c outer@spin.c; times on lines 9F 17F 25F ;; Ln 9, Col 1" % (prof, prof),
    )
    got = run(t, "prof:program=%s/spin;prof:args=40;profrecord;profwait;frame;key:space;frame;profdump;key:Escape;frame;profdump" % here)
    t.check("the flame graph from the keyboard: Space zooms into the chosen function, Esc back out a level", " ".join(re.findall(r"zoom [a-z]*", got)), "zoom inner zoom outer")
    got = run(t, "prof:program=%s/spin;prof:args=40;prof:annotate=off;profrecord;profwait;frame;open:%s/spin.c;frame;profdump" % (here, here))
    t.check("inline performance labels turned off", got, "1 profiles; spin by %s, 1 thread, over 10%%: inner@spin.c outer@spin.c" % prof)
    # (Where the profile's tab is, and the split's right half, from the frame's layout.)
    lay = drive.Layout(t.once("prof:program=%s/spin;prof:args=20;profrecord;profwait;frame;open:%s/spin.c;frame;layoutdump" % (here, here), size="1600x900"))
    sp = lay.splits[0]
    tab = next(name for name in sp.tabs if re.fullmatch(r"[0-9][0-9]:[0-9][0-9]:[0-9][0-9]", name))
    (tx, ty), (rx, ry) = sp.tab(tab), sp.at(0.9, 0.5)
    got = run(t, "prof:program=%s/spin;prof:args=20;profrecord;profwait;frame;open:%s/spin.c;frame;dump:tabs;click:%d,%d;drag:%d,%d;drag:%d,%d;release;frame;dump:moved" % (here, here, tx, ty, tx + 100, ty + 90, rx, ry))
    t.check(
        "a profile's tab is a tab like a file's: dragged into a split of its own",
        re.sub(r"[0-9][0-9]:[0-9][0-9]:[0-9][0-9]", "hh:mm:ss", got),
        "tabs: >[untitled Profile: spin hh:mm:ss spin.c*] ;; moved: H([untitled spin.c*] | >[Profile: spin hh:mm:ss*])0.50",
    )
    got = run(t, "prof:program=%s/no-such-program;profrecord;profwait;frame;profdump" % here)
    if re.search(r"(?s)failed: .*0 profiles$", got):
        got = "failed, 0 profiles"
    t.check("a program that is not there: why, and no profile", got, "failed, 0 profiles")


def test_record_builds_first(t):
    # Record builds first where the folder has a build (make's make, here), and
    # records only if it went well; one that fails says so.
    setup(t, "spin")
    made = t.path("made")
    t.write("made/Makefile", "all:\n\techo built >>log\n\tcc -O1 -g -fno-omit-frame-pointer -o spin ../here/spin.c\n")
    got = run(t, "workdir:%s;prof:program=%s/spin;prof:args=20;profrecord;profwait;frame;profdump" % (made, made))
    with open(made + "/log") as f:
        log = f.read().rstrip("\n")
    t.check("Record builds first, then records what it built", "%s ;; %s" % (re.sub(r" by .*", "", got), log), "1 profiles; spin ;; built")
    t.write("made/Makefile", "all:\n\techo broken >>log\n\texit 2\n")
    got = run(t, "workdir:%s;prof:program=%s/spin;prof:args=20;profrecord;profwait;frame;profdump" % (made, made))
    with open(made + "/log") as f:
        last = f.read().rstrip("\n").split("\n")[-1]
    t.check("a build that fails: it says so, and nothing is recorded", "%s ;; %s" % (got, last), "blit: make failed: Record did not start ;; 0 profiles ;; broken")


def test_on_another_machine(t):
    setup(t, "spin", there=True)
    got = run(t, "prof:program=ssh://box%s/spin;prof:args=40;profrecord;profwait;frame;profdump;key:Return;remotewait;frame;frame;profdump" % t.path("there"))
    t.check(
        "recorded on another machine: its source opened from there, with the times",
        got,
        "1 profiles; spin by {0} on box, 1 thread, over 10%: inner@spin.c outer@spin.c; tab: zoom all ;; 1 profiles; spin by {0} on box, 1 thread, over 10%: inner@spin.c outer@spin.c; times on lines 9F 17F 25F".format(t.prof),
    )


def test_reads_its_input(t):
    # A program that reads all of its input file ends, here and on another
    # machine, and is what is recorded (xctrace alone never tells it that
    # its input ended: it waited for more for good). Its arguments and its
    # environment, a Mac's DYLD_ ones too, are as given.
    setup(t, "reads")
    t.write("here/in put.txt", "one\ntwo\nthree\n")
    t.write("there/in put.txt", "one\ntwo\n")
    t.write("here/.blit/run.json", '{"configurations": [{"name": "reads", "program": "reads", "args": ["a b", "c"], "env": {"DYLD_BLIT_TEST": "x y", "BLIT_TEST_OTHER": "z"}}]}\n')

    def said(folder):
        with open(t.path(folder + "/reads.said")) as f:
            return f.read().strip()

    got = run(t, "workdir:%s;frame;settle;profpanel;frame;prof:input=%s;profrecord;profwait;frame;profdump" % (t.path("here"), t.path("here/in put.txt")))
    t.check("here: recorded, the program itself (and not the shell that gave it its file)", "1 thread, over 10%: crunch@reads.c" in got or got, True)
    t.check("all of its input, its arguments, its environment", said("here"), "3 lines; args [a b] [c]; x y; z")
    for kind in ("time", "memory", "waiting"):
        got = run(t, "profpanel;prof:program=ssh://box%s;prof:input=ssh://box%s;prof:args='d e';prof:kind=%s;profrecord;profwait;frame;profdump" % (t.path("there/reads"), t.path("there/in put.txt"), kind))
        if kind == "waiting" and "perf_event_paranoid" in got:
            break  # (perf may not see the scheduler here: test_what_perf_may_record)
        t.check("there, its %s: recorded" % kind, "1 profiles; reads" in got or got, True)
        t.check("there, its %s: all of its input" % kind, said("there"), "2 lines; args [d e]; none; none")
        os.remove(t.path("there/reads.said"))


def raw_trace(program):
    """The raw trace of the xctrace recording this program, once it is there."""
    def ask(*argv):
        return subprocess.run(argv, capture_output=True, text=True).stdout

    for _ in range(300):
        for pid in ask("/usr/bin/pgrep", "-x", "xctrace").split():
            if program not in ask("ps", "-ww", "-o", "command=", "-p", pid):
                continue
            for hub in ask("/usr/bin/pgrep", "-x", "-P", pid, "DTServiceHub").split():
                for l in ask("/usr/sbin/lsof", "-a", "-p", hub, "-Fn").splitlines():
                    if l.endswith(".ktrace"):
                        return l[1:]
        time.sleep(0.1)
    return ""


def test_no_raw_trace_left(t):
    # The raw trace xctrace writes to the user's temporary folder, found by
    # what xctrace's DTServiceHub has open, is gone soon after a recording is
    # stopped, and after blit quits during one.
    setup(t, "spin")
    if not t.mac:
        t.skip("perf leaves none")

    def gone(f):
        for _ in range(150):
            if not os.path.exists(f):
                return True
            time.sleep(0.1)
        return False

    for how in ("stopped", "blit quit"):
        b = t.blit(size="1600x900")
        b("prof:program=%s/spin;prof:args=100000;profpanel;profrecord;frame" % t.path("here"))
        f = raw_trace(t.path("here/spin"))
        if how == "stopped":
            got = b("wait:3000;profstop;profwait;frame;profdump")  # (kept: wait:3000, how long it is recorded for)
            t.check("stopped: what was recorded is read", any("1 profiles; spin" in l for l in got) or got, True)
        b.close()
        t.check("%s: its raw trace was there, and is gone" % how, (os.path.basename(f)[:11], gone(f)), ("instruments", True))


def test_attached(t):
    # A program already running, attached to: recorded from then until Stop
    # (perf record -p, xctrace record --attach), and left running.
    setup(t, "spin")
    p = subprocess.Popen([t.path("here/spin"), "100000"], stdout=subprocess.DEVNULL)
    try:
        got = run(t, "profpanel;profattach:%d;wait:3000;profstop;profwait;frame;profdump" % p.pid)  # (kept: wait:3000, how long it is recorded for)
        alive = p.poll() is None
    finally:
        p.kill()
        p.wait()
    t.check("attached: its time from then on, and it runs on", "%s | %s" % (got, "running" if alive else "ended"),
            "1 profiles; spin by %s, 1 thread, over 10%%: inner@spin.c outer@spin.c; tab: zoom all | running" % t.prof)


def test_a_recording_opened(t):
    # perf's perf.data, Instruments' .trace, made outside blit: opened as a
    # profile, read by the profiler that made it.
    setup(t, "spin")
    here = t.path("here")
    if t.prof == "perf":
        f = here + "/perf.data"
        subprocess.run(["perf", "record", "-F", "999", "-g", "-o", f, here + "/spin", "20"], cwd=here, capture_output=True)
    else:
        f = here + "/spin.trace"
        env = dict(os.environ)
        if subprocess.run(["xcrun", "--find", "xctrace"], capture_output=True).returncode != 0:
            env["DEVELOPER_DIR"] = "/Applications/Xcode.app/Contents/Developer"
        p = subprocess.Popen(["xcrun", "xctrace", "record", "--template", "Time Profiler", "--no-prompt", "--output", f, "--launch", "--", here + "/spin", "100"],
                             cwd=here, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env)
        raw = raw_trace(here + "/spin")
        p.wait()
        if raw:
            os.remove(raw)  # (this one is the test's to take away, not blit's)
    if not os.path.exists(f):
        t.skip("%s recorded nothing here" % t.prof)
    got = run(t, "profopen:%s;frame;profdump" % f)
    t.check("a profiler's own recording opened", got,
            "1 profiles; %s by %s, 1 thread, over 10%%: inner@spin.c outer@spin.c; tab: zoom all" % (os.path.basename(f), t.prof))


def test_memory(t):
    # Memory: the pages a program touches first (Instruments' Virtual Memory
    # Trace; perf's page faults), each function by the bytes it first touched.
    setup(t, "memwait")
    got = run(t, "prof:program=%s/memwait;prof:kind=memory;profrecord;profwait;frame;profdump" % t.path("here"))
    t.check("a memory profile: where new memory is first touched", got, "1 profiles; memwait (memory) by %s, 1 thread, over 10%%: big@memwait.c small@memwait.c; tab: zoom all" % t.prof)


def test_waiting(t):
    # Waiting: where threads wait (the System Call Trace; on Linux, perf's
    # context switches, which need kernel.perf_event_paranoid at 1 or lower).
    setup(t, "memwait")
    got = run(t, "prof:program=%s/memwait;prof:args=waiting;prof:kind=waiting;profrecord;profwait;frame;profdump" % t.path("here"))
    if "perf_event_paranoid" in got:
        t.skip("perf_event_paranoid is above 1 here")
    got = re.sub(r"over 10%:.*;", "over 10%: (system calls);", got)
    t.check("a waiting profile: where the threads waited", got, "1 profiles; memwait (waiting) by %s, 2 thread, over 10%%: (system calls); tab: zoom all" % t.prof)


def test_what_perf_may_record(t):
    # What perf may record for a user, as kernel.perf_event_paranoid says
    # (a file stands in for it, BLIT_PERF_PARANOID): at 2, most systems' own,
    # a time profile records (user space only: --all-user), and a waiting
    # profile, which reads the scheduler's events, says it needs 1; at 4
    # (Ubuntu's; Debian's 3 alike) nothing is recorded, and that is said,
    # here and on another machine, with the setting that lets it.
    if t.mac:
        t.skip("perf is Linux's (Instruments needs no such setting)")
    setup(t, "spin", there=True)
    here = t.path("here")
    t.write("level2", "2\n")
    t.write("level4", "4\n")
    level = lambda n: {"BLIT_PERF_PARANOID": t.path("level%d" % n)}

    def said(script, n):
        out = t.once(script, size="1600x900", env=level(n))
        return " ;; ".join(l.replace(t.dir, "@") for l in out if l.startswith("blit: ") and "perf_event_paranoid" in l or l.startswith("1 profiles"))

    got = said("prof:program=%s/spin;prof:args=40;profrecord;profwait;frame;profdump" % here, 2)
    t.check("at 2: a time profile recorded, the user's own program", re.sub(r";.*", "", got), "1 profiles")
    got = said("prof:program=%s/spin;prof:args=waiting;prof:kind=waiting;profrecord;profwait;frame;profdump" % here, 2)
    t.check(
        "at 2: a waiting profile says what it needs, and how",
        got,
        "blit: Profiling failed: A waiting profile needs kernel.perf_event_paranoid at 1 or lower, and it is 2 on this machine (sudo sysctl kernel.perf_event_paranoid=1, and a file in /etc/sysctl.d to keep it)",
    )
    got = said("prof:program=%s/spin;prof:args=40;profrecord;profwait;frame;profdump" % here, 4)
    t.check(
        "at 4: nothing recorded, and why",
        got,
        "blit: Profiling failed: perf may not record a user's programs on this machine: kernel.perf_event_paranoid is 4 there, and 2 or lower lets it (sudo sysctl kernel.perf_event_paranoid=2, and a file in /etc/sysctl.d to keep it)",
    )
    got = said("prof:program=ssh://box%s/spin;prof:args=40;profrecord;profwait;frame;profdump" % t.path("there"), 4)
    t.check(
        "at 4 on another machine: that machine named",
        got,
        "blit: Profiling failed: perf may not record a user's programs on box: kernel.perf_event_paranoid is 4 there, and 2 or lower lets it (sudo sysctl kernel.perf_event_paranoid=2, and a file in /etc/sysctl.d to keep it)",
    )


def test_a_graph_per_thread_kept(t):
    # A graph per thread: the Profile tab lists the threads of the profile shown
    # (All threads, then the heaviest first), and the graph is of the one chosen.
    setup(t, "threads")
    here, prof = t.path("here"), t.prof
    w = "workdir:" + here
    got = run(t, "%s;prof:program=%s/threads;prof:args=30;profpanel;profrecord;profwait;frame;profdump;profpick:threads:2;frame;profdump;profpick:threads:1;frame;profdump" % (w, here))
    head = "1 profiles; threads by %s, 2 thread, over 10%%: main_work@threads.c worker_work@threads.c; tab: " % prof
    t.check("a graph per thread, the heaviest thread's first", got, head + "zoom all ;; " + head + "zoom worker, heaviest worker_work ;; " + head + "zoom all")
    # Profiles kept: each one made is written into the profiles blit keeps for
    # the folder being worked in (in its state folder, not the project's
    # .blit); the Profile tab lists them there, and opens one again.
    kept = sorted(os.listdir(t.state(here, "profiles"))) if os.path.isdir(t.state(here, "profiles")) else []
    got = "\n".join(re.sub(r"-[0-9-]*\.blitprofile$", " (when).blitprofile", n) for n in kept if n.startswith("threads"))
    t.check("the profile kept for the project", got, "threads (when).blitprofile")
    got = run(t, "%s;profpanel;frame;profwait;frame;profpick:profiles:1;profwait;frame;profdump;profpick:threads:3;frame;profdump" % w)
    t.check("and opened again from the Profile tab, its threads with it", got, head + "zoom all ;; " + head + "zoom %s, heaviest main_work" % t.main)


SPEEDSCOPE = """{"$schema": "https://www.speedscope.app/file-format-schema.json",
 "shared": {"frames": [{"name": "crunch", "file": "%(f)s", "line": 3}, {"name": "<module>", "file": "%(f)s", "line": 6}]},
 "profiles": [{"type": "sampled", "name": "MainThread", "unit": "%(unit)s", "startValue": 0, "endValue": 10,
               "samples": [[1, 0], [1, 0], [1]], "weights": [%(w)s, %(w)s, %(w)s]}]}"""


def test_a_python_program(t):
    # A Python program's profile: its time by py-spy (Python 3.15's Tachyon
    # where the Python has it), its memory by memray, each run as blit runs
    # it and its speedscope JSON read; stand-ins for both here, which write
    # what they were asked and run the program.
    t.init(INIT)
    w = t.path("work")
    work = t.write("work/work.py", "import sys\n\ndef crunch(n):\n    return sum(range(n))\n\nopen(sys.argv[1], 'w').write(str(crunch(10)))\n")
    t.write("bin/py-spy", "#!/bin/sh\necho \"$@\" > %s/asked\nwhile [ \"$1\" != -- ]; do [ \"$1\" = -o ] && out=$2; shift; done\nshift\n\"$@\" || exit $?\n"
            "cat > \"$out\" <<'J'\n%s\nJ\n" % (w, SPEEDSCOPE % {"f": work, "unit": "none", "w": 1}))
    os.chmod(t.path("bin/py-spy"), 0o755)
    t.write("mem/memray/__init__.py", "")
    t.write("mem/memray/__main__.py", "import runpy, sys\na = sys.argv[1:]\nopen(%r, 'a').write(' '.join(a) + '\\n')\n"
            "if a[0] == 'run':\n    out = a[a.index('-o') + 1]\n    open(out, 'w').write('bin')\n    sys.argv = a[a.index(out) + 1:]\n    runpy.run_path(sys.argv[0], run_name='__main__')\n"
            "else:\n    open(a[a.index('-o') + 1], 'w').write(%r)\n" % (w + "/asked", SPEEDSCOPE % {"f": work, "unit": "bytes", "w": 4096}))
    t.env["PATH"] = t.path("bin") + ":" + os.environ["PATH"]
    t.env["PYTHONPATH"] = t.path("mem")
    t.env["BLIT_PY_PROFILER"] = "py-spy"  # (not Python 3.15's Tachyon, where the machine has it)
    got = run(t, "workdir:%s;prof:program=%s;prof:args=out1;profrecord;profwait;frame;profdump" % (w, work))
    t.check("its time: py-spy's, read", got, "1 profiles; work.py by py-spy, 1 thread, over 10%: <module>@work.py crunch@work.py; tab: zoom all")
    # (Its native frames too on Linux, x86-64 and ARM64; py-spy has none on a Mac.)
    native = " --native" if sys.platform.startswith("linux") and platform.machine() in ("x86_64", "aarch64") else ""
    t.check("py-spy asked: the program run by the project's Python, children followed, native frames where it can", open(t.path("work/asked")).read().split(" -o ")[0], "record --subprocesses%s -r 999 --format speedscope" % native)
    t.check("and the program ran", open(t.path("work/out1")).read(), "45")
    got = run(t, "workdir:%s;prof:program=%s;prof:args=out2;prof:kind=memory;profrecord;profwait;frame;profdump" % (w, work))
    t.check("its memory: memray's, transformed and read", got, "1 profiles; work.py (memory) by memray, 1 thread, over 10%: <module>@work.py crunch@work.py; tab: zoom all")
    t.check("memray asked: run, then transform", [l.split(" -o ")[0] for l in open(t.path("work/asked")).read().splitlines()[-2:]], ["run -q", "transform speedscope -f"])
    t.check("and the program ran", open(t.path("work/out2")).read(), "45")
    # A project's own Python in a folder whose name has a space.
    spaced = t.write("my work/work.py", open(work).read())
    t.write("my work/.venv/bin/python", '#!/bin/sh\nexec "%s" "$@"\n' % sys.executable, 0o755)
    got = run(t, "workdir:%s;prof:program=%s;prof:args=out4;prof:kind=memory;profrecord;profwait;frame;profdump" % (t.path("my work"), spaced))
    t.check("memray from a Python whose path has a space", got, "1 profiles; work.py (memory) by memray, 1 thread, over 10%: <module>@work.py crunch@work.py; tab: zoom all")
    # Neither sampler (on a Mac both need root; neither installed): the
    # standard library's cProfile, which every Python has, said as such.
    t.env["BLIT_PY_PROFILER"] = "cprofile"
    got = run(t, "workdir:%s;prof:program=%s;prof:args=out3;profrecord;profwait;frame;profdump;profnote" % (w, work))
    t.check("its time: cProfile's, read", got.split(" ;; ")[0].split(", over")[0], "1 profiles; work.py by cProfile, 1 thread")
    t.check("and said to time every call", got.split(" ;; ")[-1].split(" (")[0], "cProfile: every call timed, so calls cost more than they do")
    t.check("and the program ran", open(t.path("work/out3")).read(), "45")

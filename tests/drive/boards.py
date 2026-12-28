"""Boards on the debug door (boarddebug.cpp, appdebug.cpp's board part): F5
on a run configuration with a board starts its preset's gdb server and
cross gdb, resets the board and runs to main, flashed first through
"Flash the board" (only if changed); "Attach to the running board"
connects with no reset and no flash; the server ends with the session;
what is missing is said. Against QEMU's mps2-an385 (a Cortex-M3) running
tests/boards/cm.c, built by Arm's GNU toolchain; the probes' presets'
command lines from what each would start (no probe here). Skipped,
saying why, where QEMU, the toolchain or a gdb that speaks DAP (14 or
later, built with Python) is not installed.
"""

import glob
import os
import re
import shutil
import signal
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

_tools = {}


def tools(t):
    """Arm's gcc, QEMU and a gdb for Arm with Python, else the test skipped, saying which is missing."""
    if not _tools:
        cc = shutil.which("arm-none-eabi-gcc") or (sorted(glob.glob(os.path.expanduser("~/.local/opt/arm-gnu-toolchain-*/bin/arm-none-eabi-gcc"))) or [None])[-1]
        gdb = None
        for g in ("arm-none-eabi-gdb", "gdb-multiarch", "gdb"):
            p = shutil.which(g)
            if p:
                r = subprocess.run([p, "-q", "-batch", "-ex", "set architecture arm", "-ex", "python print(41 + 1)"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
                if r.stdout.strip().split("\n")[-1] == "42":
                    gdb = p
                    break
        _tools.update(cc=cc, qemu=shutil.which("qemu-system-arm"), gdb=gdb)
    if not _tools["cc"]:
        t.skip("no arm-none-eabi-gcc (Arm's GNU toolchain)")
    if not _tools["qemu"]:
        t.skip("no qemu-system-arm (QEMU)")
    if not _tools["gdb"]:
        t.skip("no arm-none-eabi-gdb, gdb-multiarch or gdb built for Arm with Python (gdb -i dap needs it)")
    return _tools


def setup(t):
    """The firmware's folder (fw/: cm.c built), blit's init, a home, the log."""
    tl = tools(t)
    P = t.path("fw")
    os.makedirs(P + "/.blit")
    os.makedirs(t.path("bin"))
    shutil.copy(os.path.join(t.here, "boards", "cm.c"), P)
    shutil.copy(os.path.join(t.here, "boards", "cm.ld"), P)
    r = subprocess.run([tl["cc"], "-mcpu=cortex-m3", "-mthumb", "-g", "-O0", "-nostdlib", "-T", "cm.ld", "-o", "cm.elf", "cm.c"], cwd=P)
    if r.returncode:
        raise drive.Failed("cm.c did not build")
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    os.makedirs(t.path("home"))
    os.makedirs(t.path("hold"))
    t.env.update(HOME=t.path("home"), REPLAY_HOLD=t.path("hold"), LOG=t.path("log"))
    return P


def board(t, json):
    """The run configuration "fw", its program cm.elf, that board."""
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "cm.elf", "board": %s } ] }\n' % json)


def run(t, script, size="1600x900", env=None):
    """The lines the script printed, joined by " ;; "."""
    P = t.path("fw")
    out = t.once("workdir:%s;%s" % (P, script), P + "/cm.c", size=size, env=env, cwd=P)
    return " ;; ".join(l.replace(t.dir, "@") for l in out)


def qemus(t):
    """The QEMUs this test's blits started that still run (their command lines name its folder)."""
    r = subprocess.run(["pgrep", "-f", "qemu-system-arm.*%s/" % t.dir], stdout=subprocess.PIPE, text=True)
    return [int(p) for p in r.stdout.split()]


def left(t):
    return "QEMU left running" if qemus(t) else "nothing left"


def end_qemus(t):
    """(As the shell suite's trap did: what this test left running, ended.)"""
    for p in qemus(t):
        try:
            os.kill(p, signal.SIGKILL)
        except OSError:
            pass


def log(t):
    with open(t.path("log")) as f:
        return " ;; ".join(l.replace(t.dir, "@") for l in f.read().split("\n") if l)


def gdb(t):
    return '"gdb": "%s"' % tools(t)["gdb"]


def listening(port):
    """Something listens on 127.0.0.1:PORT (asked of the system, not by connecting: a
    connection to QEMU's gdb stub would stop its CPU)."""
    if os.path.exists("/proc/net/tcp"):
        with open("/proc/net/tcp") as f:
            for l in f.read().split("\n")[1:]:
                w = l.split()
                if len(w) > 3 and w[1].endswith(":%04X" % port) and w[3] == "0A":
                    return True
        return False
    r = subprocess.run(["lsof", "-nP", "-iTCP:%d" % port, "-sTCP:LISTEN"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    return r.returncode == 0 and bool(r.stdout.strip())


def port():
    return 20000 + os.getpid() % 20000


def test_qemu(t):
    # QEMU: started by gdb through a pipe, halted at its first instruction,
    # the ELF loaded; F5 runs to main; the program's breakpoints; a step; the
    # registers; Shift+F5 ends QEMU with the session.
    setup(t)
    try:
        board(t, '{ "chip": "mps2-an385", "debug": { "preset": "qemu", %s } }' % gdb(t))
        t.check("QEMU: F5 runs to main", run(t, "key:F5;debugwait:stopped;debugdump"), "stopped (breakpoint); stack: main@17; vars:")
        got = run(t, "break:12;key:F5;debugwait:stopped;key:F5;debugwait:stopped;debugdump;key:F10;debugwait:stopped;debugdump;debugpanel;debugpick:vars:5;debugwait:answers;debugrows:Variables:9;key:shift+F5;debugwait:idle;debugdump")
        t.check(
            "QEMU: a breakpoint, a step, the registers; Shift+F5 ends it",
            got + " ;; " + left(t),
            "stopped (breakpoint); stack: square@12 main@19; vars: x=1 y=0 ;; stopped (step); stack: square@13 main@19; vars: x=1 y=1 ;; Variables | ▾ Arguments | x = 1  (u32) | ▾ Locals | y = 1  (u32) | ▾ Registers | r0 = 0x00000001  (long) | r1 = 0x00000000  (long) | r2 = 0x00000000  (long) ;; idle ;; nothing left",
        )
        # (Restart: QEMU ended, and another started, to main again.)
        got = run(t, "key:F5;debugwait:stopped;key:F10;debugwait:stopped;key:cmd+shift+F5;debugwait:stopped;debugdump;key:shift+F5;debugwait:idle")
        t.check("QEMU: restart, to main again", got + " ;; " + left(t), "stopped (breakpoint); stack: main@17; vars: ;; nothing left")
        # (blit quit with the session under way: QEMU ended with it, though
        # it does not end with its pipe on a Mac, and gdb waits for it there.
        # So gdb is told to end it, not to let go of it: read in gdb's own log,
        # as elsewhere a QEMU let go of ends all the same.)
        t.write("bin/logged-gdb", '#!/bin/sh\nexec "%s" -iex "set debug dap-log-file %s" "$@"\n' % (tools(t)["gdb"], t.path("dap.log")), 0o755)
        board(t, '{ "chip": "mps2-an385", "debug": { "preset": "qemu", "gdb": "%s" } }' % t.path("bin/logged-gdb"))
        got = run(t, "key:F5;debugwait:stopped;debugdump")
        t.check("QEMU: blit quit while it is debugged", got + " ;; " + left(t), "stopped (breakpoint); stack: main@17; vars: ;; nothing left")
        with open(t.path("dap.log")) as f:
            t.check("and gdb was told to end it", re.findall(r'"disconnect", "arguments": (\{.*?\})', f.read()), ['{"terminateDebuggee": true}'])
    finally:
        end_qemus(t)


def test_qemu_memory_checked(t):
    # An ELF linked for an STM32's flash (0x08000000), debugged on QEMU's
    # mps2-an385 (its memory at 0 and 0x20000000): said, with the machines
    # whose memory has it. (No toolchain: the ELF's header and one segment.)
    P = t.path("fw")
    os.makedirs(P + "/.blit")
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    head = b"\x7fELF\x01\x01\x01" + b"\x00" * 9 + struct.pack("<HHIIIIIHHHHHH", 2, 40, 1, 0x08000000, 52, 0, 0x05000200, 52, 32, 1, 40, 0, 0)
    seg = struct.pack("<IIIIIIII", 1, 84, 0x08000000, 0x08000000, 8, 8, 5, 4)
    with open(P + "/h7.elf", "wb") as f:
        f.write(head + seg + b"\x00" * 8)
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "h7.elf", "board": { "chip": "mps2-an385", "debug": { "preset": "qemu" } } } ] }\n')
    got = " ;; ".join(t.once("workdir:%s;boardplan;toastdump" % P, size="1600x900", cwd=P))
    t.check("said: linked for memory the machine has not got, and the machines that have it",
            "h7.elf is linked for memory QEMU's mps2-an385 has not got (it loads at 0x08000000)" in got and "netduino2 (Cortex-M3)" in got, True)
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "h7.elf", "board": { "chip": "mps2-an385", "debug": { "preset": "qemu", "machine": "netduinoplus2" } } } ] }\n')
    got = " ;; ".join(t.once("workdir:%s;boardplan;toastdump" % P, size="1600x900", cwd=P))
    t.check("a machine whose memory has it: nothing said", "linked for memory" in got, False)
    # Code that fits, and a RAM (no bytes in the file) that the machine has too little of.
    with open(P + "/ram.elf", "wb") as f:
        f.write(head[:44] + struct.pack("<H", 2) + head[46:] + struct.pack("<IIIIIIII", 1, 116, 0, 0, 8, 8, 5, 4) + struct.pack("<IIIIIIII", 1, 116, 0x20000000, 0x20000000, 0, 0x4000000, 6, 4) + b"\x00" * 8)
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "ram.elf", "board": { "chip": "mps2-an385", "debug": { "preset": "qemu" } } } ] }\n')
    got = " ;; ".join(t.once("workdir:%s;boardplan;toastdump" % P, size="1600x900", cwd=P))
    t.check("too much RAM: what it needs, not a load address of 0", re.findall(r"QEMU's mps2-an385 has not got \((.*?)\)", got)[:1], ["it needs 0x20000000 to 0x23ffffff"])


def test_a_recording_checks_what_was_built(t):
    # "Record the firmware under QEMU" builds first, then looks at the ELF's
    # memory: an old ELF for another chip's does not stop it, and one the
    # build makes for it does. The configuration's name is a word wherever
    # the shell reads it. (Stand-ins for QEMU's programs.)
    P = t.path("fw")
    os.makedirs(P + "/.blit")
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    t.env["SHELL"] = "/bin/sh"

    def elf(name, at, machine=40, wide=False):
        with open(P + "/" + name, "wb") as f:
            if wide:
                f.write(b"\x7fELF\x02\x01\x01" + b"\x00" * 9 + struct.pack("<HHIQQQIHHHHHH", 2, machine, 1, at, 64, 0, 0, 64, 56, 1, 64, 0, 0) + struct.pack("<IIQQQQQQ", 1, 5, 120, at, at, 8, 8, 4) + b"\x00" * 8)
            else:
                f.write(b"\x7fELF\x01\x01\x01" + b"\x00" * 9 + struct.pack("<HHIIIIIHHHHHH", 2, machine, 1, at, 52, 0, 0x05000200, 52, 32, 1, 40, 0, 0) + struct.pack("<IIIIIIII", 1, 84, at, at, 8, 8, 5, 4) + b"\x00" * 8)

    elf("here.elf", 0), elf("stm.elf", 0x08000000), elf("rv64.elf", 0x80000000, 243, True)
    t.write("bin/qemu-img", "#!/bin/sh\nexit 0\n", 0o755)
    for q in ("qemu-system-arm", "qemu-system-riscv32", "qemu-system-riscv64"):
        t.write("bin/" + q, '#!/bin/sh\necho "%s $2" >> "%s"\n' % (q, t.path("ran")), 0o755)
    env = {"PATH": t.path("bin") + os.pathsep + t.env.get("PATH", os.environ["PATH"])}
    # (A Mac's login shell puts the system's folders first, a QEMU of its own with them.)
    t.env["HOME"] = t.path("home")
    t.write("home/.profile", 'PATH="%s:$PATH"\n' % t.path("bin"))

    def record(was, made, machine="mps2-an385"):
        shutil.copy(P + "/" + was, P + "/fw.elf")
        t.write("fw/.blit/tasks.json", '{ "tasks": [ { "label": "Make it", "command": "cp %s fw.elf" } ] }\n' % made)
        t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw $(touch bad)\\" `touch bad`", "program": "fw.elf", "build": "Make it", "board": { "chip": "%s", "debug": { "preset": "qemu", "machine": "%s" } } } ] }\n' % (machine, machine))
        if os.path.exists(t.path("ran")):
            os.remove(t.path("ran"))
        out = " ;; ".join(t.once("workdir:%s;frame;buildsettle;command:Record the firmware under QEMU;buildwait;settle;buildwait;settle;frame" % P, size="1600x900", cwd=P, env=env))
        return "linked for memory" in out, open(t.path("ran")).read().strip() if os.path.exists(t.path("ran")) else "not run"

    t.check("an old ELF for another chip, the one built for this: recorded", record("stm.elf", "here.elf"), (False, "qemu-system-arm mps2-an385"))
    t.check("one built for another chip: said, not run", record("here.elf", "stm.elf"), (True, "not run"))
    t.check("a 64-bit RISC-V one: QEMU's for it", record("here.elf", "rv64.elf", "virt"), (False, "qemu-system-riscv64 virt"))
    t.check("nothing in the name was run", [os.path.join(d, "bad") for d in (P, t.dir) if os.path.exists(os.path.join(d, "bad"))], [])


def test_qemu_record_and_replay(t):
    # Time travel under QEMU: "Record the firmware under QEMU" runs cm.elf
    # in QEMU's record mode (-icount rr=record) until the run is stopped;
    # "Replay a QEMU recording" debugs it again in replay mode, to main; the
    # breakpoint in square twice, then Continue backwards: back to the
    # first, x as it was; Step back too. QEMU ended with each.
    setup(t)
    if not shutil.which("qemu-img"):
        t.skip("no qemu-img (QEMU's disk tool, which makes the recording's snapshot)")
    try:
        board(t, '{ "chip": "mps2-an385", "debug": { "preset": "qemu", %s } }' % gdb(t))
        run(t, "command:Record the firmware under QEMU;wait:2000;command:Stop the build;buildwait")  # (kept: wait:2000 is the recording's length, time itself)
        recs = glob.glob(t.path("cache") + "/qemu-rr/fw-*/rec.bin")
        t.check("a recording made", [os.path.getsize(r) > 0 for r in recs], [True])
        t.check("QEMU ended with the recording", left(t), "nothing left")
        got = run(t, "command:Replay a QEMU recording\u2026;debugwait:stopped;debugdump;break:12;key:F5;debugwait:stopped;debugdump;key:F5;debugwait:stopped;debugdump;"
                     "command:Continue backwards (rr);debugwait:stopped;debugdump;command:Step back (rr);debugwait:stopped;debugdump;key:shift+F5;debugwait:idle;debugdump")
        t.check(
            "replayed: to main, square twice, back to the first, a step back",
            got + " ;; " + left(t),
            "stopped (breakpoint); stack: main@17; vars: ;; stopped (breakpoint); stack: square@12 main@19; vars: x=1 y=0 ;; stopped (breakpoint); stack: square@12 main@19; vars: x=2 y=1 ;; "
            "stopped (breakpoint); stack: square@12 main@19; vars: x=1 y=0 ;; stopped (step); stack: main@19; vars: i=1 ;; idle ;; nothing left",
        )
    finally:
        end_qemus(t)


def test_live_watch(t):
    # Live watch: an expression added before the session; F5 starts QEMU with
    # its QMP on a port of its own; at main its address, size and type are
    # asked of gdb; run on, the value is read through QMP while the board
    # runs and changes in the tab; paused, it stays; Shift+F5 ends the reader.
    setup(t)
    try:
        board(t, '{ "chip": "mps2-an385", "debug": { "preset": "qemu", %s } }' % gdb(t))
        got = run(t, "command:Watch live\u2026;text:total;key:Return;livedump;key:F5;debugwait:stopped;debugwait:answers;command:Show the live watch;livewait:= 0;livedump;"
                     "key:F5;livewait:running;livewait:changed;livedump;livewait:changed;livedump;key:F6;debugwait:stopped;key:shift+F5;debugwait:idle;livedump")
        parts = [re.sub(r"0x2000[0-9a-f]{4}", "0x2000####", re.sub(r"= [1-9][0-9]*", "= N", p)) for p in got.split(" ;; ")]
        t.check("the live watch: before, at main, running (twice), ended", parts,
                ["Live watch \u00b7 no session (F5 starts one)|total  = (its address at the next stop)",
                 "Live watch \u00b7 10 Hz \u00b7 QEMU's QMP \u00b7 stopped|total  = 0  unsigned int  0x2000####",
                 "Live watch \u00b7 10 Hz \u00b7 QEMU's QMP \u00b7 running|total  = N  unsigned int  0x2000####",
                 "Live watch \u00b7 10 Hz \u00b7 QEMU's QMP \u00b7 running|total  = N  unsigned int  0x2000####",
                 "Live watch \u00b7 no session (F5 starts one)|total  = (its address at the next stop)"])
        t.check("the values read while running differ", parts and got.split(" ;; ")[2] != got.split(" ;; ")[3], True)
        t.check("QEMU ended with it", left(t), "nothing left")
    finally:
        end_qemus(t)


def test_probes(t):
    # Probes: "Probe this" on total (before the session) adds it to the live
    # watch; while the board runs, the lines that name it end with its value,
    # its range since the session began and a sparkline; at a stop the
    # inline values take their place. A local (i) is refused, with why.
    setup(t)
    try:
        board(t, '{ "chip": "mps2-an385", "debug": { "preset": "qemu", %s } }' % gdb(t))
        L = "key:Left;" * 13
        got = run(t, "key:cmd+f;text:volatile u32 total;key:Return;key:Escape;key:End;key:Left;command:Probe this (its value beside the code while the board runs);"
                     "key:F5;debugwait:stopped;debugwait:answers;break:19;key:F5;debugwait:stopped;debugwait:answers;break:19;"
                     "key:cmd+f;text:for (u32 i;key:Return;key:Escape;key:End;" + L + "command:Probe this (its value beside the code while the board runs);debugwait:answers;"
                     "key:F5;livepwait:ranged;livepdump;key:F6;debugwait:stopped;livepdump;key:shift+F5;debugwait:idle")
        parts = got.split(" ;; ")
        m = re.search(r"9: total = (\d+)  \[(\d+) \u2026 (\d+)\]  ([\u2581-\u2588]+) \|", parts[2])
        t.check("its value within its range, a sparkline of more than one value", bool(m) and int(m.group(2)) <= int(m.group(1)) <= int(m.group(3)) and int(m.group(2)) < int(m.group(3)) and len(m.group(4)) > 1, True)
        norm = [re.sub(r"total = \d+  \[\d+ \u2026 \d+\]  [\u2581-\u2588]+", "total = N  [N \u2026 N]  SPARK", p) for p in parts]
        local = "i: can't probe (a local: only globals and statics can be read while the board runs)"
        t.check(
            "said: probing; the lines that name total and i, while it runs; at a stop, not drawn again",
            norm,
            ["blit: Probing total from the next session (F5)", "blit: Probing i",
             "probes: 9: total = N  [N \u2026 N]  SPARK | 17: total = N  [N \u2026 N]  SPARK | 18: %s | 19: total = N  [N \u2026 N]  SPARK   %s | 20: %s" % (local, local, local),
             "probes: not running: 9: total = N  [N \u2026 N]  SPARK | 17: total = N  [N \u2026 N]  SPARK | 18: %s | 19: total = N  [N \u2026 N]  SPARK   %s | 20: %s" % (local, local, local),
            ],
        )
    finally:
        end_qemus(t)


def test_an_array_probed(t):
    # A probe on an array: its note is drawn again as its bytes change, as a
    # scalar's is with each sample.
    setup(t)
    P = t.path("fw")
    with open(P + "/cm.c") as f:
        text = f.read()
    with open(P + "/cm.c", "w") as f:
        f.write(text.replace("volatile u32 total;", "volatile u32 total, pair[2];").replace("total += square(i);", "total += square(i); pair[1] = total;"))
    subprocess.run([tools(t)["cc"], "-mcpu=cortex-m3", "-mthumb", "-g", "-O0", "-nostdlib", "-T", "cm.ld", "-o", "cm.elf", "cm.c"], cwd=P, check=True)
    try:
        board(t, '{ "chip": "mps2-an385", "debug": { "preset": "qemu", %s } }' % gdb(t))
        got = run(t, "key:cmd+f;text:pair[2];key:Return;key:Escape;key:End;" + "key:Left;" * 7 + "command:Probe this (its value beside the code while the board runs);"
                     "key:F5;debugwait:stopped;debugwait:answers;key:F5;livepwait:pair = {;wait:500;frame;livepdump;wait:1000;frame;livepdump;wait:1000;frame;livepdump;key:shift+F5;debugwait:idle")
        notes = re.findall(r"probes: \d+: pair = (\{0, \d+\})", got)
        t.check("each time another value", (len(notes), len(set(notes)) > 1), (3, True))
    finally:
        end_qemus(t)


def test_live_scope(t):
    # The live watch plotted: total (which wraps round) rolling into a VCD in
    # blit's cache, a wave tab following it; then a single capture around
    # its rise past the middle of its range, 3 samples before and 5 from it,
    # the VCD written again with them and "trigger" beside it; r arms it again.
    setup(t)
    try:
        board(t, '{ "chip": "mps2-an385", "debug": { "preset": "qemu", %s } }' % gdb(t))
        got = run(t, "command:Watch live…;text:total;key:Return;key:F5;debugwait:stopped;debugwait:answers;command:Show the live watch;livewait:= 0;"
                     "command:Plot the live watch (or stop plotting it);command:Show the live watch;key:F5;livewait:running;livewait:changed;livewait:changed;livescopedump;"
                     "command:Plot the live watch (or stop plotting it);command:Set the live watch's trigger…;key:cmd+a;text:total rises 2147483648 pre 3 post 5 single;key:Return;"
                     "command:Plot the live watch (or stop plotting it);command:Show the live watch;livewait:1 captures;livescopedump;key:shift+F5;debugwait:idle", env={"BLIT_CACHE_DIR": t.path("cache")})
        parts = [p for p in got.split(" ;; ") if p.startswith("scope:")]
        t.check("rolling, then a single capture", [re.sub(r"[0-9]+ samples", "N samples", p) for p in parts],
                ["scope: rolling · N samples", "scope: total rises 2.14748e+09, 3 before, 5 after, single · N samples · held · 1 captures"])
        vcds = sorted(glob.glob(t.path("cache", "numbers", "live watch*.vcd")), key=os.path.getmtime)  # (the capture's the last written: "live watch PID-1.vcd")
        with open(vcds[-1]) as f:
            vcd = f.read()
        # (The one it rose at and the 5 after it; the 3 before, as many as
        # had come since it was armed: on a slow machine the rise can come
        # first. GitHub's Linux runner, 2026-12-08: 6 and 7.)
        n = vcd.count("\n#")
        t.check("the capture's VCD: total and trigger, the samples from the rise and up to 3 before", ("total" in vcd, "trigger" in vcd, 6 <= n <= 8), (True, True, True))
    finally:
        end_qemus(t)


def test_chained_sessions(t):
    # debug.chain: F5 on "a" starts its session; once it has stopped at main,
    # it is parked and "b"'s started (another QEMU, its own ELF), and stops
    # at its main: both in the Sessions list, "b" in front, "a" chosen again.
    P = setup(t)
    try:
        shutil.copy(os.path.join(t.here, "boards", "rtos.c"), P)
        r = subprocess.run([tools(t)["cc"], "-mcpu=cortex-m3", "-mthumb", "-g", "-O0", "-nostdlib", "-T", "cm.ld", "-o", "rtos.elf", "rtos.c"], cwd=P)
        if r.returncode:
            raise drive.Failed("rtos.c did not build")
        qemu = '{ "chip": "mps2-an385", "debug": { "preset": "qemu", %s } }' % gdb(t)
        t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "a", "program": "cm.elf", "board": %s, "debug": { "chain": ["b"] } },'
                ' { "name": "b", "program": "rtos.elf", "board": %s } ] }\n' % (qemu, qemu))
        got = run(t, "key:F5;debugwait:stopped;debugdump;builddump;key:shift+F5;debugwait:stopped;debugdump;key:shift+F5;debugwait:idle")
        got = re.sub(r"; vars:[^;]*?( ;;|$)", r"\1", got)
        t.check("both started, b in front, then a", got, "sessions: *b stopped, a stopped; stopped (breakpoint); stack: main@199 ;; Run: >a b ;; stopped (breakpoint); stack: main@17")
        t.check("QEMU ended with them", left(t), "nothing left")
        # (A chain naming no configuration: said.)
        t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "a", "program": "cm.elf", "board": %s, "debug": { "chain": ["c"] } } ] }\n' % qemu)
        t.check("a chain naming none", run(t, "builddump"), "blit: .blit/run.json: a's debug.chain names \"c\", which is no configuration ;; Run: >a")
    finally:
        end_qemus(t)


def test_rtos(t):
    # The Kernel tab: tests/boards/rtos.c lays FreeRTOS's lists, tasks and
    # queue registry out as its kernel would (no scheduler); stopped where
    # it has, the tab is read (gdb asked for the layouts, memory through the
    # session) and says each task's state, what it waits on, its stack, and
    # the queue and mutex; Enter goes from a task to what it waits on; after
    # the session, it says what it read at the last stop.
    P = setup(t)
    try:
        shutil.copy(os.path.join(t.here, "boards", "rtos.c"), P)
        r = subprocess.run([tools(t)["cc"], "-mcpu=cortex-m3", "-mthumb", "-g", "-O0", "-nostdlib", "-T", "cm.ld", "-o", "rtos.elf", "rtos.c"], cwd=P)
        if r.returncode:
            raise drive.Failed("rtos.c did not build")
        with open(P + "/rtos.c") as f:
            at = [i + 1 for i, l in enumerate(f.read().split("\n")) if "break here" in l][0]
        t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "rtos.elf", "board": { "chip": "mps2-an385", "debug": { "preset": "qemu", %s } } } ] }\n' % gdb(t))
        out = t.once("workdir:%s;break:%d;command:Show the RTOS's tasks and queues;rtosdump;key:F5;debugwait:stopped;key:F5;debugwait:stopped;rtoswait:lock;rtosdump;"
                     "command:Show the RTOS's tasks and queues;rtosdump:cursor;key:Down;key:Down;key:Down;rtosdump:cursor;key:Return;rtosdump:cursor;key:shift+F5;debugwait:idle;rtosdump" % (P, at), P + "/rtos.c", cwd=P)
        got = " ;; ".join(l.replace(t.dir, "@") for l in out)
        parts = got.split(" ;; ")
        t.check("before a session", parts[0], "No board is stopped: the kernel's objects are read at each stop (F5 starts a session)")
        t.check("at the stop (with heap_4's free list)", [re.sub(r"rtos\.c:\d+", "rtos.c:N", re.sub(r"0x[0-9a-f]+  ", "0xADDR  ", p)) for p in parts if p.startswith("FreeRTOS")][:1], [
            "FreeRTOS at the last stop \u00b7 tick 1234 \u00b7 4 tasks \u00b7 2 queues"
            "|Enter goes to what a task waits on, or to a mutex's holder \u00b7 r reads again"
            "|Tasks"
            "|  uart    blocked, priority 3, waiting for receiving from rx \u00b7 stack 232 B free, least 208 B of 256 B"
            "|  blink   running, priority 2 \u00b7 stack least 176 B free of 256 B"
            "|  logger  suspended, priority 1 \u00b7 stack 240 B free, least 224 B of 256 B"
            "|  IDLE    ready, priority 0 \u00b7 stack 192 B free, least 128 B of 256 B \u00b7 in idle_task (rtos.c:N)"  # (called by nothing: not "\u2190 before_it")
            "|Queues, semaphores and mutexes"
            "|  rx      queue, 0 of 4 waiting (8 B each) \u00b7 receiving: uart"
            "|  lock    mutex, held by blink"
            "|Heap"
            "|  heap_4: 632 B free of 1024 B, least ever 400 B \u00b7 3 allocations, 1 free"
            "|  2 free blocks, largest 504 B, 632 B in all"
            "|    0xADDR  128 B"
            "|    0xADDR  504 B"])
        t.check("the cursor: at the top, on uart, Enter: on rx", [p.split("  ")[1] if p.startswith("  ") else p[:8] for p in parts[2:5]], ["FreeRTOS", "uart", "rx"])
        t.check("after the session: as read", parts[-1].split("|")[0], "FreeRTOS at the last stop \u00b7 tick 1234 \u00b7 4 tasks \u00b7 2 queues")
        # Read again, with keys pressed before it is: they go by the lines that
        # are still shown, and what is read then takes their place whole.
        out = t.once("workdir:%s;break:%d;command:Show the RTOS's tasks and queues;key:F5;debugwait:stopped;key:F5;debugwait:stopped;rtoswait:lock;"
                     "command:Show the RTOS's tasks and queues;key:Down;key:Down;key:Down;key:r;key:Return;rtosdump:cursor;key:r;key:Return;key:r;key:Down;rtoswait:lock;rtosdump;key:shift+F5;debugwait:idle" % (P, at), P + "/rtos.c", cwd=P)
        t.check("read again: Enter meanwhile goes where it went", [l.split("  ")[1] for l in out if l.startswith("  rx")][:1], ["rx"])
        t.check("and it is read whole", ["|".join(l.split("|")[:1]) + (" with lock" if "|  lock " in l else "") for l in out if l.startswith("FreeRTOS at")][-1:], ["FreeRTOS at the last stop \u00b7 tick 1234 \u00b7 4 tasks \u00b7 2 queues with lock"])
        t.check("QEMU ended with it", left(t), "nothing left")
    finally:
        end_qemus(t)


FAKE_OPENOCD = """#!/usr/bin/env python3
# A stand-in for OpenOCD's read back: each `dump_image FILE ADDR LEN` written
# from $FAKE_FLASH (the flash's bytes from 0), the line it was run with logged.
import os, sys
args = sys.argv[1:]
open(os.environ["LOG"], "a").write("openocd " + " ".join(args) + "\\n")
flash = open(os.environ["FAKE_FLASH"], "rb").read()
for i, a in enumerate(args):
    if i and args[i - 1] == "-c" and a.startswith("dump_image "):
        _, f, addr, n = a.split()
        addr, n = int(addr, 0), int(n, 0)
        open(f, "wb").write(flash[addr:addr + n])
"""


def test_reading_the_flash_back(t):
    # The flash read back and compared with the image: through the session
    # while it is stopped (QEMU, readMemory: the same); with no session,
    # through OpenOCD's dump_image (a stand-in: the same, then a byte changed).
    P = setup(t)
    try:
        board(t, '{ "chip": "mps2-an385", "debug": { "preset": "qemu", %s } }' % gdb(t))
        got = run(t, "key:F5;debugwait:stopped;command:Read the flash back and compare;debugwait:answers;settle;bindump;key:shift+F5;debugwait:idle")
        same = ["cm.elf \u21c4 the flash: the same", "Bytes in memory  the same (# in 1 range)"]
        def said(page):  # (the Compare tab's words, under the inspector's tabs and keys)
            lines = page.split("|")
            return [lines[3], re.sub(r"\(\d+(\.\d+)? K?B", "(#", lines[6])] + lines[7:]
        t.check("through the session: the same", said([g for g in got.split(" ;; ") if "\u21c4" in g][0]), same)
        objcopy = shutil.which("arm-none-eabi-objcopy")
        if not objcopy:
            return
        subprocess.run([objcopy, "-O", "binary", "cm.elf", "flash.bin"], cwd=P, check=True)
        t.write("bin/openocd", FAKE_OPENOCD, 0o755)
        board(t, '{ %s, "debug": "openocd" }' % STLINK)
        env = {"PATH": t.path("bin") + os.pathsep + t.env["PATH"], "FAKE_FLASH": P + "/flash.bin"}
        got = run(t, "command:Read the flash back and compare;settle;frame;statusdump;bindump", env=env)
        t.check("through OpenOCD: the same", said(got.split(" ;; ")[-1]), same)
        t.check("no longer said to be under way", got.count("Reading back"), 1)
        line = [l for l in open(t.path("log")).read().split("\n") if l.startswith("openocd ")][-1]
        t.check("OpenOCD's line", re.sub(r"\S*/readback/\d+-0\.bin", "FILE", re.sub(r"0x[0-9a-f]{8} \d+", "0x00000000 N", line)),
                "openocd -c gdb_port disabled -c tcl_port disabled -c telnet_port disabled -f interface/stlink.cfg -c adapter serial 004D00283133510F37363734 -f target/stm32f4x.cfg -c init -c dump_image FILE 0x00000000 N -c shutdown")
        flash = bytearray(open(P + "/flash.bin", "rb").read())
        flash[0x10] ^= 0xFF
        open(P + "/flash.bin", "wb").write(flash)
        got = run(t, "command:Read the flash back and compare;settle;bindump", env=env)
        t.check("a byte changed: found, and what is there named", said(got.split(" ;; ")[-1]), ["cm.elf \u21c4 the flash", "Bytes in memory  1 difference", "  \u25b8 0x00000010  1 B  differ  square"])
        # OpenOCD read less than was asked: said, not shown as missing on the board.
        open(P + "/flash.bin", "wb").write(flash[:0x20])
        got = run(t, "command:Read the flash back and compare;settle;toastdump;bindump", env=env)
        t.check("read short through OpenOCD: said, nothing compared", ("OpenOCD could not read the flash back" in got, "\u21c4" in got), (True, False))
        # An image with a second range where the board has no memory: the first is read, the second not.
        with open(P + "/cm.ld") as f:
            ld = f.read()
        with open(P + "/far.ld", "w") as f:
            f.write(ld.replace("MEMORY {", "MEMORY {\n  FAR (r) : ORIGIN = 0x70000000, LENGTH = 1K").replace("SECTIONS {", "SECTIONS {\n  .far : { LONG(0x12345678) } > FAR"))
        subprocess.run([tools(t)["cc"], "-mcpu=cortex-m3", "-mthumb", "-g", "-O0", "-nostdlib", "-T", "far.ld", "-o", "cm.elf", "cm.c"], cwd=P, check=True)
        board(t, '{ "chip": "mps2-an385", "debug": { "preset": "qemu", %s } }' % gdb(t))
        got = run(t, "key:F5;debugwait:stopped;command:Read the flash back and compare;debugwait:answers;settle;toastdump;bindump;key:shift+F5;debugwait:idle")
        t.check("a later range that cannot be read: said, nothing compared", ("The board's memory at 0x70000000 could not be read" in got, "\u21c4" in got), (True, False))
    finally:
        end_qemus(t)


def test_attaching(t):
    # Attaching to a QEMU already running (with its gdb port): stopped where it
    # is, nothing reset; Shift+F5 lets it go on.
    P = setup(t)
    p = port()
    q = subprocess.Popen(
        [tools(t)["qemu"], "-M", "mps2-an385", "-nographic", "-monitor", "none", "-serial", "none", "-kernel", P + "/cm.elf", "-gdb", "tcp:127.0.0.1:%d" % p],
        stdin=subprocess.DEVNULL,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    try:
        # (QEMU's gdb port open: what the attach needs.)
        if not drive.wait_for(lambda: listening(p) or q.poll() is not None, 20) or q.poll() is not None:
            raise drive.Failed("QEMU did not open its gdb port %d" % p)
        board(t, '{ "chip": "mps2-an385", "debug": { "preset": "qemu", "port": %d, %s } }' % (p, gdb(t)))
        got = run(t, "command:Attach to the running board;debugwait:stopped;debugdump;key:shift+F5;debugwait:idle;debugdump")
        got = re.sub(r"stack: (main@(18|19|20)|square@1[1-4] main@19); vars: .* ;; idle", "stack: where it was ;; idle", got)
        if q.poll() is None:
            got += " ;; still running"
        t.check("attaching to the running board: stopped where it was; let go, it goes on", got, "stopped (attach); stack: where it was ;; idle ;; still running")
    finally:
        if q.poll() is None:
            q.kill()
        q.wait()


STLINK = '"probe": {"kind": "stlink", "serial": "004D00283133510F37363734", "usb": "0483:374e"}, "chip": "STM32F411CEUx"'


def test_flashed_first(t):
    # Flashed first: an ST-LINK's board, flashed by probe-rs (a stand-in that
    # replays probe-rs 0.32's bars), then debugged through probe-rs's gdb
    # server (the stand-in runs QEMU as one, on the port blit gives it): its
    # build first, the flash's progress, reset and run to main; the server
    # ended with the session. Again with the image unchanged: not flashed,
    # debugged all the same. (QEMU answers the reset that probe-rs's server
    # would take, `monitor reset halt`, with its own words.)
    P = setup(t)
    p = port() + 1
    t.write(
        "bin/probe-rs",
        """#!/bin/sh
# (blit's read-back of what it flashed last: the stand-in chip's, unlogged.)
[ "$1" = read ] && exec "%s" "%s/drive/fakechip.py" read probe-rs "$@"
echo "probe-rs $*" >>"$LOG"
case $1 in
    download) sh "%s/replay.sh" "${SAMPLE:-%s/progress/probe-rs.txt}" && exec "%s" "%s/drive/fakechip.py" write "$@" ;;
    gdb) while [ $# -gt 1 ]; do [ "$1" = --gdb-connection-string ] && a=$2; shift; done
         [ -z "${SLOW_END:-}" ] && exec qemu-system-arm -M mps2-an385 -nographic -monitor none -serial none -kernel "%s/cm.elf" -S -gdb tcp:$a
         # (SLOW_END: a server that takes a second to end once told to.)
         qemu-system-arm -M mps2-an385 -nographic -monitor none -serial none -kernel "%s/cm.elf" -S -gdb tcp:$a & q=$!
         trap 'sleep 1; kill $q; wait $q; exit 0' TERM
         wait $q ;;
esac
"""
        % (sys.executable, t.here, t.here, t.here, sys.executable, t.here, P, P),
        0o755,
    )
    t.write("fw/.blit/tasks.json", '{ "tasks": [ { "label": "Build", "command": "echo built >>\\"$LOG\\"" } ] }\n')
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "cm.elf", "build": "Build", "board": { %s, "debug": { "port": %d, %s } } } ] }\n' % (STLINK, p, gdb(t)))
    t.write("log", "")
    path = t.path("bin") + os.pathsep + t.env["PATH"]
    try:
        # (A window wide enough that the run's terminal, beside the Debug panel,
        # has the 80 columns the sample was drawn at: probe-rs draws its bars to the
        # terminal's width, so a narrower one would wrap rows it never wrote so;
        # the button has room for the flash's time then.)
        got = run(
            t,
            "key:F5;debugwait:stopped;debugdump;progressdump;key:shift+F5;debugwait:idle;key:F5;debugwait:stopped;debugdump;progressdump;key:shift+F5;debugwait:idle",
            size="2200x900",
            env={"PATH": path},
        )
        t.check(
            "F5 on a board: built, flashed, reset, run to main; unchanged, not flashed again",
            "%s ;; %s ;; %s" % (got, left(t), log(t)),
            "stopped (breakpoint); stack: main@17; vars:; output: unknown command: 'reset' | Register cache flushed. ;; button: ▶ fw · Flashed 1 KB in 2.07 s, verified | row: done · Flashed 1 KB in 2.07 s, verified ;; stopped (breakpoint); stack: main@17; vars:; output: unknown command: 'reset' | Register cache flushed. ;; button: ▶ fw · Not flashed: unchanged since the last flash | row: Not flashed: unchanged since the last flash ;; nothing left ;; built ;; probe-rs download --chip STM32F411CEUx --probe 0483:374e:004D00283133510F37363734 --non-interactive --verify --reset cm.elf ;; probe-rs gdb --chip STM32F411CEUx --probe 0483:374e:004D00283133510F37363734 --non-interactive --gdb-connection-string 127.0.0.1:%d ;; built ;; probe-rs gdb --chip STM32F411CEUx --probe 0483:374e:004D00283133510F37363734 --non-interactive --gdb-connection-string 127.0.0.1:%d"
            % (p, p),
        )
        # A server slow to end: the session is over (debugwait:idle) only once
        # it has gone, and with it its hold on the port.
        b = t.blit(P + "/cm.c", size="2200x900", env={"PATH": path, "SLOW_END": "1"}, cwd=P)
        b("workdir:%s;key:F5;debugwait:stopped;key:shift+F5;debugwait:idle" % P)
        t.check("a gdb server slow to end: the session over once it has gone", left(t), "nothing left")
        b.close()
        # "Flash the board" while F5's build runs: F5's flash and session go on.
        t.write("log", "")
        t.write("fw/.blit/tasks.json", '{ "tasks": [ { "label": "Build", "command": "echo built >>\\"$LOG\\"; while [ ! -e %s ]; do sleep 0.05; done" } ] }\n' % t.path("built"))
        b = t.blit(P + "/cm.c", size="2200x900", env={"PATH": path}, cwd=P)
        b("workdir:%s;key:F5;filewait:%s|built" % (P, t.path("log")))
        said = b("command:Flash the board;frame")
        t.write("built", "")
        got = b("debugwait:stopped;debugdump")
        b("key:shift+F5;debugwait:idle")
        b.close()
        t.check("Flash during F5's build: said, and F5's session begins", ("about to be flashed already" in " ".join(said), got[-1].split(";")[0]), (True, "stopped (breakpoint)"))
        t.write("fw/.blit/tasks.json", '{ "tasks": [ { "label": "Build", "command": "echo built >>\\"$LOG\\"" } ] }\n')
        # A flash that fails: no session.
        t.write("log", "")
        got = run(t, "command:Flash anyway;flashwait;buildwait;key:F5;debugwait:idle;debugdump", env={"PATH": path, "SAMPLE": "%s/progress/probe-rs-fail.txt" % t.here})
        with open(t.path("log")) as f:
            servers = sum(1 for l in f.read().split("\n") if l.startswith("probe-rs gdb"))
        t.check("a flash that fails: nothing debugged", "%s ;; %d servers" % (got, servers), "idle ;; 0 servers")
    finally:
        end_qemus(t)


# The gdb server's port, which blit picks free for each session (probe-rs's,
# pyOCD's, the J-Link GDB Server's, a Wokwi session's), written as the
# preset's usual one, with the ports after it, so that the lines compare.
USUAL_PORT = {"probe-rs": 1337, "pyocd": 3333, "jlink": 2331, "wokwi": 3333, "renode": 3333}


def usual_ports(got):
    out = []
    for part in got.split(" ;; "):
        m = re.search(r"127\.0\.0\.1:([0-9]+)", part)
        usual = USUAL_PORT.get(part.split(" | ")[0].strip())
        if m and usual and int(m.group(1)) >= 10000:  # (a free port is one of the system's ephemeral ones; a board's debug.port is kept)
            p = int(m.group(1))
            for k in (2, 1, 0):
                part = re.sub(r"(?<![0-9])%d(?![0-9])" % (p + k), str(usual + k), part)
        out.append(part)
    return " ;; ".join(out)


def run_board(t, json):
    board(t, json)
    return run(t, "boardplan")


def plan(t, json):
    """What the board's preset starts, F5's and attaching's."""
    board(t, json)
    return usual_ports(run(t, "boardplan;boardplan:attach"))


def first(got):
    return got.split(" ;; ")[0]


def test_what_each_preset_starts(t):
    # What each preset starts (no probe here: their command lines), F5's and
    # attaching's.
    setup(t)
    t.check(
        "probe-rs (an ST-LINK's): its gdb server",
        plan(t, "{ %s }" % STLINK),
        'probe-rs | gdb: arm-none-eabi-gdb gdb-multiarch gdb:arm | server: {probe-rs} gdb --chip STM32F411CEUx --probe 0483:374e:004D00283133510F37363734 --non-interactive --gdb-connection-string 127.0.0.1:1337 | target: 127.0.0.1:1337 | after: set mem inaccessible-by-default off; monitor reset halt; maintenance flush register-cache | to main | flashed first | {"program":"@/fw/cm.elf","target":"127.0.0.1:1337"} ;; probe-rs | gdb: arm-none-eabi-gdb gdb-multiarch gdb:arm | server: {probe-rs} gdb --chip STM32F411CEUx --probe 0483:374e:004D00283133510F37363734 --non-interactive --gdb-connection-string 127.0.0.1:1337 | target: 127.0.0.1:1337 | after: set mem inaccessible-by-default off | {"program":"@/fw/cm.elf","target":"127.0.0.1:1337"}',
    )
    # (A port of the session's own, free when it starts: not probe-rs's 1337,
    # which a server a crashed session left, or another window's, may hold.)
    t.check("probe-rs: a port of the session's own", "127.0.0.1:1337" in run(t, "boardplan"), False)
    t.check("debug.port given: that one", "127.0.0.1:4242" in (run_board(t, '{ %s, "debug": { "port": "4242" } }' % STLINK)), True)
    # Wokwi: wokwi-cli's GDB server, from the project's folder, the simulation paused for gdb; gdb waits a minute for its port.
    got = first(plan(t, '{ "chip": "esp32s3", "debug": "wokwi" }'))
    t.check("wokwi: wokwi-cli's gdb server", re.sub(r"^.*?(server: [^|]*\| target: [^|]*\| gdb: [^|]*\| after: [^|]*\| to \w+).*$", r"\1", got),
            "server: {wokwi-cli} --timeout 0 --gdb-server-port 3333 --elf @/fw/cm.elf . | target: 127.0.0.1:3333 | gdb: -iex 'set tcp connect-timeout 60' | after:  | to app_main")
    # A TrustZone project's other image (debug.symbols): its symbols added once attached.
    got = plan(t, '{ %s, "debug": { "symbols": "ns/ns.elf" } }' % STLINK)
    t.check("debug.symbols: the other image's symbols added, F5's and attaching's", re.findall(r"after: [^|]*", got),
            ['after: add-symbol-file "@/fw/ns/ns.elf"; set mem inaccessible-by-default off; monitor reset halt; maintenance flush register-cache ', 'after: add-symbol-file "@/fw/ns/ns.elf"; set mem inaccessible-by-default off '])
    t.check(
        "openocd: started by gdb through a pipe",
        plan(t, '{ %s, "debug": "openocd" }' % STLINK),
        "openocd | gdb: arm-none-eabi-gdb gdb-multiarch gdb:arm | target: | exec {openocd} -c 'gdb_port pipe' -c 'tcl_port disabled' -c 'telnet_port disabled' -f interface/stlink.cfg -c 'adapter serial 004D00283133510F37363734' -f target/stm32f4x.cfg -c '[target current] configure -rtos auto' -c '[target current] configure -event gdb-detach { resume }' | after: set remote memory-read-packet-size 4096; monitor reset halt; maintenance flush register-cache | to main | flashed first | {\"program\":\"@/fw/cm.elf\",\"target\":\"| exec \\\"$BLIT_SERVER\\\" -c 'gdb_port pipe' -c 'tcl_port disabled' -c 'telnet_port disabled' -f interface/stlink.cfg -c 'adapter serial 004D00283133510F37363734' -f target/stm32f4x.cfg -c '[target current] configure -rtos auto' -c '[target current] configure -event gdb-detach { resume }'\"} ;; openocd | gdb: arm-none-eabi-gdb gdb-multiarch gdb:arm | target: | exec {openocd} -c 'gdb_port pipe' -c 'tcl_port disabled' -c 'telnet_port disabled' -f interface/stlink.cfg -c 'adapter serial 004D00283133510F37363734' -f target/stm32f4x.cfg -c '[target current] configure -rtos auto' -c '[target current] configure -event gdb-detach { resume }' | after: set remote memory-read-packet-size 4096 | {\"program\":\"@/fw/cm.elf\",\"target\":\"| exec \\\"$BLIT_SERVER\\\" -c 'gdb_port pipe' -c 'tcl_port disabled' -c 'telnet_port disabled' -f interface/stlink.cfg -c 'adapter serial 004D00283133510F37363734' -f target/stm32f4x.cfg -c '[target current] configure -rtos auto' -c '[target current] configure -event gdb-detach { resume }'\"}",
    )
    # An ST-LINK V2 (its serial number binary, which OpenOCD reads otherwise):
    # OpenOCD given where it is plugged in, as flashing gives it (flash.py).
    t.write("usb-v2/6-3/idVendor", "0483\n")
    t.write("usb-v2/6-3/idProduct", "3748\n")
    t.write("usb-v2/6-3/bDeviceClass", "00\n")
    t.write("usb-v2/6-3/serial", b"\140\150\303\277\050\140\150\303\277\050\140\150\303\277\050\n")
    t.env["BLIT_USB_ROOT"] = t.path("usb-v2")
    got = plan(t, '{ "probe": {"kind": "stlink", "serial": "6068C3BF286068C3BF286068C3BF28", "usb": "0483:3748"}, "chip": "STM32H743XIHx", "debug": "openocd" }')
    t.check("openocd, an ST-LINK V2: by where it is plugged in", "".join(a + "|" for a in sorted(set(re.findall(r"adapter [a-z ]*[^']*", got)))), "adapter usb location 6-3|")
    # ("probe": "stlink", the kind alone: its interface; OpenOCD takes the ST-LINK it finds.)
    got = first(plan(t, '{ "probe": "stlink", "chip": "STM32H743XIHx", "debug": "openocd" }'))
    t.check("\"probe\": \"stlink\": the kind", " ".join(sorted(set(re.findall(r"-f interface/[a-z0-9_-]*\.cfg|adapter [a-z ]*[^']*", got)))), "-f interface/stlink-dap.cfg")  # (an H7's debug clock is woken through it)
    t.env["BLIT_USB_ROOT"] = t.path("nousb")
    t.check(
        "jlink: SEGGER's GDB server",
        first(plan(t, '{ "probe": {"kind": "jlink", "serial": "000801234567", "usb": "1366:0105"}, "chip": "STM32H743ZI" }')),
        "jlink | gdb: arm-none-eabi-gdb gdb-multiarch gdb:arm | server: {JLinkGDBServerCLExe|JLinkGDBServer} -device STM32H743ZI -if SWD -speed 4000 -port 2331 -swoport 2332 -telnetport 2333 -select 'USB=000801234567' -singlerun -nogui | target: 127.0.0.1:2331 | after: monitor reset; maintenance flush register-cache | to main | flashed first | {\"program\":\"@/fw/cm.elf\",\"target\":\"127.0.0.1:2331\"}",
    )
    t.check(
        "esp: Espressif's OpenOCD through a pipe, its gdb, to app_main; attaching, no reset (no flash size: its gdb-attach resets otherwise)",
        plan(t, '{ "probe": {"kind": "esp-usb-jtag", "serial": "F4:12:FA:00:00:01", "usb": "303a:1001"}, "chip": "ESP32-S3" }'),
        "esp | gdb: xtensa-esp32s3-elf-gdb | target: | exec {openocd-esp32|openocd} -c 'gdb_port pipe' -c 'tcl_port disabled' -c 'telnet_port disabled' -f interface/esp_usb_jtag.cfg -c 'adapter serial F4:12:FA:00:00:01' -f target/esp32s3.cfg -c '[target current] configure -event gdb-detach { resume }' | after: set remote memory-read-packet-size 4096; set remote hardware-watchpoint-limit 2; monitor reset halt; maintenance flush register-cache | to app_main | flashed first | {\"program\":\"@/fw/cm.elf\",\"target\":\"| exec \\\"$BLIT_SERVER\\\" -c 'gdb_port pipe' -c 'tcl_port disabled' -c 'telnet_port disabled' -f interface/esp_usb_jtag.cfg -c 'adapter serial F4:12:FA:00:00:01' -f target/esp32s3.cfg -c '[target current] configure -event gdb-detach { resume }'\"} ;; esp | gdb: xtensa-esp32s3-elf-gdb | target: | exec {openocd-esp32|openocd} -c 'gdb_port pipe' -c 'tcl_port disabled' -c 'telnet_port disabled' -c 'set ESP_FLASH_SIZE 0' -f interface/esp_usb_jtag.cfg -c 'adapter serial F4:12:FA:00:00:01' -f target/esp32s3.cfg -c '[target current] configure -event gdb-detach { resume }' | after: set remote memory-read-packet-size 4096; set remote hardware-watchpoint-limit 2 | {\"program\":\"@/fw/cm.elf\",\"target\":\"| exec \\\"$BLIT_SERVER\\\" -c 'gdb_port pipe' -c 'tcl_port disabled' -c 'telnet_port disabled' -c 'set ESP_FLASH_SIZE 0' -f interface/esp_usb_jtag.cfg -c 'adapter serial F4:12:FA:00:00:01' -f target/esp32s3.cfg -c '[target current] configure -event gdb-detach { resume }'\"}",
    )
    got = first(plan(t, '{ "probe": {"kind": "esp-usb-bridge", "serial": "7CDFA1034D98", "usb": "303a:1002"}, "chip": "ESP32-S3" }'))
    t.check("esp, an ESP-Prog-2 (a USB bridge): the same, by its interface", [got.split(" | ")[0], sorted(set(re.findall(r"-f interface/[a-z0-9_-]*\.cfg", got)))], ["esp", ["-f interface/esp_usb_bridge.cfg"]])
    t.check(
        "blackmagic: its GDB port as extended-remote on gdb's command line, attach 1, gdb's load",
        first(plan(t, '{ "probe": {"kind": "blackmagic", "serial": "7BB180B4", "usb": "1d50:6018", "gdb": "/dev/cu.usbmodem7BB180B41"}, "chip": "STM32F411CEUx" }')),
        "blackmagic | gdb: arm-none-eabi-gdb gdb-multiarch gdb:arm | gdb: -iex 'target extended-remote /dev/cu.usbmodem7BB180B41' -iex 'monitor swd_scan' | after: load | to main | flashed first | {\"program\":\"@/fw/cm.elf\",\"pid\":1}",
    )
    t.check(
        "pyocd: its gdb server",
        first(plan(t, '{ %s, "debug": "pyocd" }' % STLINK)),
        'pyocd | gdb: arm-none-eabi-gdb gdb-multiarch gdb:arm | server: {pyocd} gdbserver -t stm32f411ceux -u 004D00283133510F37363734 -p 3333 -T 3334 | target: 127.0.0.1:3333 | after: monitor reset halt; maintenance flush register-cache | to main | flashed first | {"program":"@/fw/cm.elf","target":"127.0.0.1:3333"}',
    )
    t.check(
        "renode: its GDB server, the platform and the ELF loaded; attaching, to its port",
        plan(t, '{ "chip": "stm32f4", "debug": { "preset": "renode", "machine": "platforms/cpus/stm32f4.repl", "port": 3340 } }'),
        "renode | gdb: arm-none-eabi-gdb gdb-multiarch gdb:arm | server: {renode} --disable-gui -e 'mach create' -e 'machine LoadPlatformDescription @platforms/cpus/stm32f4.repl' -e 'sysbus LoadELF @@/fw/cm.elf' -e 'machine StartGdbServer 3340' | target: 127.0.0.1:3340 | after: monitor start | to main | ended with it | {\"program\":\"@/fw/cm.elf\",\"target\":\"127.0.0.1:3340\"} ;; renode | gdb: arm-none-eabi-gdb gdb-multiarch gdb:arm | target: 127.0.0.1:3340 | after:  | {\"program\":\"@/fw/cm.elf\",\"target\":\"127.0.0.1:3340\"}",
    )
    t.check(
        "a board with no flash tool: gdb loads it",
        first(plan(t, '{ "chip": "STM32F411CEUx", "debug": "probe-rs" }')),
        'probe-rs | gdb: arm-none-eabi-gdb gdb-multiarch gdb:arm | server: {probe-rs} gdb --chip STM32F411CEUx --non-interactive --gdb-connection-string 127.0.0.1:1337 | target: 127.0.0.1:1337 | after: set mem inaccessible-by-default off; monitor reset halt; maintenance flush register-cache; load | to main | flashed first | {"program":"@/fw/cm.elf","target":"127.0.0.1:1337"}',
    )
    t.check("what a preset needs and the board lacks: said", plan(t, '{ "debug": "probe-rs" }'), "probe-rs: probe-rs needs the board's chip ;; probe-rs: probe-rs needs the board's chip")
    board(t, '{ "chip": "x", "debug": "gdbserver" }')
    m = re.search(r"board.debug is one of [^;]*", run(t, "runconfdump"))
    got = m.group(0).rstrip(" ") if m else re.sub(r"^.*(board.debug is one of)", r"\1", run(t, "frame;boardplan"))
    t.check("a preset blit does not have: said", got, 'board.debug is one of "probe-rs", "openocd", "jlink", "esp", "blackmagic", "pyocd", "qemu", "renode", "wokwi", "hw_server", "west", "simavr", "mspdebug"')


def test_what_is_missing(t):
    # What is missing, said, with the machine: the gdb (the first looked for,
    # and the others), QEMU, a gdb too old, a gdb built without Python.
    # A plain gdb is taken only where it is built for the ELF's architecture
    # (Arch Linux's, Fedora's), not where it is for the machine's own alone.
    setup(t)
    tl = tools(t)
    try:
        bare = t.path("bare")
        subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" arm-none-eabi-gdb gdb-multiarch gdb qemu-system-arm', "sh", t.here, bare], check=True)
        os.makedirs(t.path("nogdb"))
        os.symlink(tl["qemu"], t.path("nogdb", "qemu-system-arm"))
        t.write("nogdb/gdb", '#!/bin/sh\ncase "$1" in --version) echo "GNU gdb (GDB) 16.3" ;; *) echo "Undefined item: \\"arm\\"." >&2; exit 1 ;; esac\n', 0o755)
        board(t, '{ "chip": "mps2-an385", "debug": "qemu" }')
        t.check(
            "no gdb for the ELF's machine (a gdb for another passed over): said",
            run(t, "key:F5;debugwait:idle;debugdump", env={"PATH": t.path("nogdb") + os.pathsep + bare}),
            "idle error: arm-none-eabi-gdb is not installed on %s (nor gdb-multiarch, a gdb built for Arm)" % t.machine,
        )
        os.makedirs(t.path("plaingdb"))
        os.symlink(tl["qemu"], t.path("plaingdb", "qemu-system-arm"))
        os.symlink(tl["gdb"], t.path("plaingdb", "gdb"))
        got = run(t, "key:F5;debugwait:stopped;debugdump;key:shift+F5;debugwait:idle", env={"PATH": t.path("plaingdb") + os.pathsep + bare})
        t.check("a plain gdb built for Arm: taken", first(got), "stopped (breakpoint); stack: main@17; vars:")
        os.makedirs(t.path("noqemu"))
        os.symlink(tl["gdb"], t.path("noqemu", "arm-none-eabi-gdb"))
        t.check("no QEMU: said", run(t, "key:F5;debugwait:idle;debugdump", env={"PATH": t.path("noqemu") + os.pathsep + bare}), "idle error: qemu-system-arm is not installed on %s" % t.machine)
        t.write("bin/oldgdb", '#!/bin/sh\ncase "$1" in --version) echo "GNU gdb (Arm GNU Toolchain 12.3.Rel1 (Build arm-12.35)) 12.3.90.20230627-git" ;; *) exit 1 ;; esac\n', 0o755)
        t.write(
            "bin/nopython",
            '#!/bin/sh\ncase "$1" in --version) echo "GNU gdb (Arm GNU Toolchain 15.2.Rel1 (Build arm-15.86)) 16.3.90.20250906-git" ;; *) echo "Interpreter \\`dap\' unrecognized" >&2; exit 1 ;; esac\n',
            0o755,
        )
        board(t, '{ "chip": "mps2-an385", "debug": { "preset": "qemu", "gdb": "%s" } }' % t.path("bin/oldgdb"))
        t.check("a gdb older than 14: said", run(t, "key:F5;debugwait:idle;debugdump"), "idle error: @/bin/oldgdb 12 is too old to be a debugger blit can use: 14 or newer speaks its protocol")
        board(t, '{ "chip": "mps2-an385", "debug": { "preset": "qemu", "gdb": "%s" } }' % t.path("bin/nopython"))
        t.check("a gdb built without Python: said", run(t, "key:F5;debugwait:idle;debugdump"), "idle error: @/bin/nopython on %s was built without Python, which gdb -i dap needs" % t.machine)
        # The Arm GNU Toolchain's arm-none-eabi-gdb has no Python; Arch Linux's plain gdb has, and is built for Arm too.
        board(t, '{ "chip": "mps2-an385", "debug": "qemu" }')
        for d in ("archs", "nonewith"):
            os.makedirs(t.path(d))
            os.symlink(tl["qemu"], t.path(d, "qemu-system-arm"))
            os.symlink(t.path("bin/nopython"), t.path(d, "arm-none-eabi-gdb"))
        os.symlink(tl["gdb"], t.path("archs", "gdb"))
        got = run(t, "key:F5;debugwait:stopped;debugdump;key:shift+F5;debugwait:idle", env={"PATH": t.path("archs") + os.pathsep + bare})
        t.check("an arm-none-eabi-gdb without Python passed over for a gdb with it", first(got), "stopped (breakpoint); stack: main@17; vars:")
        got = run(t, "key:F5;debugwait:idle;debugdump", env={"PATH": t.path("nonewith") + os.pathsep + bare})
        t.check("none with Python: the first there is, said", got, "idle error: arm-none-eabi-gdb on %s was built without Python, which gdb -i dap needs" % t.machine)
        board(t, '{ "chip": "mps2-an385", "debug": { "preset": "qemu", "gdb": "no-such-gdb" } }')
        t.check("the board's own gdb, not installed: said", run(t, "key:F5;debugwait:idle;debugdump"), "idle error: no-such-gdb is not installed on %s" % t.machine)
    finally:
        end_qemus(t)


def test_cycles_from_a_for_line(t):
    # Cycles measured from a for line (tests/boards/loop.c, built at -O1):
    # gdb puts the line's breakpoint at the loop's start and at its back
    # edge; blit's own one goes once counting starts, so the back edge does
    # not stop the program on each pass (on a real H743 those 1000 stops put
    # 35000 cycles of halts and resumes into the count). The next stop is
    # the second line's, and the count is said there. (QEMU has no DWT
    # cycle counter: what it comes to is not checked here.)
    P = setup(t)
    try:
        shutil.copy(os.path.join(t.here, "boards", "loop.c"), P)
        r = subprocess.run([tools(t)["cc"], "-mcpu=cortex-m3", "-mthumb", "-g", "-O1", "-nostdlib", "-T", "cm.ld", "-o", "loop.elf", "loop.c"], cwd=P)
        if r.returncode:
            raise drive.Failed("loop.c did not build")
        with open(P + "/loop.c") as f:
            lines = f.read().split("\n")
        start = [i for i, l in enumerate(lines) if "from here" in l][0]
        end = [i for i, l in enumerate(lines) if "to here" in l][0]
        t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "loop.elf", "board": { "chip": "mps2-an385", "debug": { "preset": "qemu", %s } } } ] }\n' % gdb(t))
        to = ";".join(["key:Down"] * end) + ";command:Measure cycles to this line (DWT)"
        frm = ";".join(["key:Up"] * (end - start)) + ";command:Measure cycles from this line (DWT)"
        out = t.once("workdir:%s;%s;%s;key:F5;debugwait:stopped;key:F5;messagewait:Line %d to line %d;embdump:measure;debugdump;key:shift+F5;debugwait:idle"
                     % (P, to, frm, start + 1, end + 1), P + "/loop.c", cwd=P)
        got = [l.replace(t.dir, "@") for l in out]
        t.check("from the for line to the second line: said, with no stops between counted", [l for l in got if l.startswith("blit: Line")], ["blit: Line %d to line %d: 0 cycles" % (start + 1, end + 1)])
        t.check("stopped at the second line", [l.split("; vars")[0] for l in got if l.startswith("stopped")], ["stopped (breakpoint); stack: measured@%d main@22" % (end + 1)])
        t.check("over: no breakpoints of blit's left", [l for l in got if l.startswith("emb:")], ["emb: phase 0 from 0 to 0 | breaks | note %d: 0 cycles from line %d" % (end + 1, start + 1)])
        # (The user's own breakpoint on the for line stays, and stops it on
        # each pass: said, as each stop's halt and resume is counted.)
        # (break: leaves the cursor on its line.)
        to = ";".join(["key:Down"] * (end - start)) + ";command:Measure cycles to this line (DWT)"
        out = t.once("workdir:%s;break:%d;%s;%s;key:F5;debugwait:stopped;key:F5;messagewait:Line %d to line %d;key:shift+F5;debugwait:idle"
                     % (P, start + 1, to, frm, start + 1, end + 1), P + "/loop.c", cwd=P)
        t.check("the user's breakpoint on the for line: its stops said", [l for l in out if l.startswith("blit: Line")], ["blit: Line %d to line %d: 0 cycles, with 50 stops at your breakpoint on line %d counted" % (start + 1, end + 1, start + 1)])
    finally:
        end_qemus(t)

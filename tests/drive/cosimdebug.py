"""Firmware debugged against the simulated design (appcosim.cpp), on
cosim.py's timer: at each stop, an interrupt's handler among them, the
design stopped at the same moment, its waves beside the source with their
cursor there; and a condition in the design that stops the firmware.
Skipped where there is no simulator or no debugger.
"""

import json
import os
import re
import shutil
import subprocess

from cosim import said, run, simulators, with_bench


def debuggers(t):
    """The debuggers blit can take here, each with the environment it is taken in."""
    if t.mac:
        if subprocess.run(["xcrun", "--find", "lldb-dap"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode:
            t.skip("no lldb-dap")
        return [("lldb-dap", {})]
    out = []
    if shutil.which("lldb-dap"):
        out.append(("lldb-dap", {}))
    if shutil.which("gdb"):  # (taken where there is no lldb-dap: a PATH of links to all the rest)
        links = t.path("links")
        os.makedirs(links, exist_ok=True)
        for d in os.environ["PATH"].split(":"):
            for f in os.listdir(d) if os.path.isdir(d) else []:
                if not f.startswith(("lldb-dap", "lldb-vscode")) and not os.path.lexists(os.path.join(links, f)):
                    os.symlink(os.path.join(d, f), os.path.join(links, f))
        out.append(("gdb", {"PATH": links}))
    if not out:
        t.skip("no debugger")
    return out


def time_ns(s):
    m = re.search(r"([0-9.]+) (ps|ns|us|ms)", s)
    return round(float(m.group(1)) * {"ps": 1e-3, "ns": 1, "us": 1e3, "ms": 1e6}[m.group(2)], 3) if m else None


def design_time(lines):
    return [time_ns(l.split("the design at", 1)[1]) for l in lines if l.startswith("co-simulation: ") and "no time" not in l]


def cursor_time(lines):
    return [time_ns(m.group(1)) for l in lines for m in [re.search(r"cursor ([0-9.]+ (?:ps|ns|us|ms))", l)] if m]


def there(cursor, design):
    """The cursor at the design's last change before it stopped: within half a cycle."""
    return len(cursor) >= 1 and len(cursor) == len(design) and all(d - 5 <= c <= d for c, d in zip(cursor, design))


def line_of(path, text):
    with open(path) as f:
        return next(i for i, l in enumerate(f, 1) if text in l)


def test_debug(t):
    # The firmware stopped in its interrupt's handler: the design stopped at
    # the same moment, its waves beside the source, their cursor there; a
    # step over the write that clears the interrupt, and the waves go on by
    # that write.
    sims = simulators(t)
    for i, (debugger, env) in enumerate(debuggers(t)):
        simulator = sims[i % len(sims)]
        p = with_bench(t, "wb", simulator)
        t.write("soc/timer.rdl", "addrmap timer { reg { field { sw=rw; hw=rw; } done[0:0]; } status @0xc; };\n")
        t.write("soc/.blit/registers.json", json.dumps({"maps": [{"file": "timer.rdl", "name": "timer0", "base": "0x40000000"}]}))
        at = line_of(p + "/fw/timer.c", "void timer_isr") + 1
        # (cosimwait first: both sides built, which on a loaded machine takes longer
        # than debugwait waits for a session it already has.)
        look = "cosimwait;debugwait:answers;settle;cosimdump;debugdump;frame;wavewait;wavedump;"
        out = run(t, "workdir:%s;break:%d;command:Debug the firmware against the simulated design;cosimwait;debugwait:stopped;%skey:F10;debugwait:stopped;%s"
                  "key:F9;key:F5;debugwait:idle;cosimwait:over;settle;cosimdump" % (p, at, look, look), p + "/fw/timer.c", timeout=100, env=env)
        what = "%s, %s: " % (debugger, simulator)
        design, cursor = design_time(out), cursor_time(out)
        t.check(what + "stopped in the handler", any("timer_isr@%d" % at in l for l in out), True)
        t.check(what + "the design's time told at each stop", len(design) >= 2 and 0 < design[0] < design[1], True)
        t.check(what + "the waves' cursor there (%s, %s)" % (cursor, design), there(cursor[:2], design[:2]), True)
        irq = [re.search(r"= *([01x])", l).group(1) for l in out if re.match(r"[ >]*timer_wb_cosim\.irq_o ", l)]
        t.check(what + "the interrupt high, then cleared by the write stepped over", irq[:2], ["1", "0"])
        t.check(what + "the write on the bus, by its register", [l.split(" = ", 1)[1] for l in out if "decoded.wb" in l and ".write = " in l][1:2], ["W timer0.status = 0x00000001  done=1"])
        t.check(what + "over", out[-1].endswith(", its simulator ended"), True)


def test_waves_with_no_watch(t):
    # The folder's watch silent, as a Mac's may be of a file its writer still
    # has open: the waves are read up to each stop all the same.
    p = with_bench(t, "wb", simulators(t)[0])
    with open(t.path("init.lua"), "a") as f:
        f.write('blit.opt.panel.watch_poll = "always"\n')  # (looked at, once an hour)
    look = "debugwait:stopped;cosimwait;debugwait:answers;settle;cosimdump;frame;wavewait;wavedump;"
    out = run(t, "workdir:%s;break:%d;command:Debug the firmware against the simulated design;cosimwait;%skey:F10;%s" % (p, line_of(p + "/fw/timer.c", "void timer_isr") + 1, look, look),
              p + "/fw/timer.c", timeout=170, env={**debuggers(t)[0][1], "BLIT_WATCH_POLL_MS": "3600000"})
    cursor, design = cursor_time(out), design_time(out)
    t.check("two stops, the cursor at each (%s, %s)" % (cursor, design), len(design) == 2 and design[0] < design[1] and there(cursor, design), True)


def test_stopped_by_the_design(t):
    simulator = simulators(t)[0]
    env = debuggers(t)[0][1]
    p = with_bench(t, "axi", simulator)
    out = run(t, "workdir:%s;command:Stop the firmware when the design does…;text:dut.core.value == 7;key:Return;settle;"
              "command:Debug the firmware against the simulated design;cosimwait;debugwait:stopped;cosimwait;debugwait:answers;settle;cosimdump;debugdump;docdump:0;frame;wavewait;wavedump" % p,
              p + "/fw/main.c", timeout=100, env=env)
    with open(p + "/.blit/cosim.json") as f:
        t.check("kept", json.load(f)["configs"][0]["design"].get("stop"), "dut.core.value == 7")
    t.check("said", [l for l in said(out) if "stops the firmware" in l], ["timer: the debugger stops the firmware when dut.core.value == 7"])
    t.check("at the firmware's own line, not in blit's part of it", any("TIMER->" in l for l in out), True)
    cursor, design = cursor_time(out), design_time(out)
    t.check("the cursor there (%s, %s)" % (cursor, design), there(cursor, design), True)
    out = run(t, "workdir:%s;command:Stop the firmware when the design does…;key:ctrl+U;key:Return;settle" % p, p + "/fw/main.c")
    t.check("and taken away", said(out)[-1:], ["timer: the design no longer stops the firmware"])

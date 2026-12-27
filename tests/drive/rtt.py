"""A board's RTT channels, semihosting output and defmt logs as tabs
(linktab.cpp, apprtt.cpp, rtt.cpp), and the loopback socket module under
them (loopback.cpp). The tools are stand-ins shaped as each serves its
ports (tests/fake-rtt.py: OpenOCD's Tcl and RTT servers, J-Link's RTT
telnet port, pyOCD's servers from its config, probe-rs's DAP events),
put on the PATH as the programs blit runs; no probe is needed. Where QEMU
and Arm's toolchain are here, the real thing too: F5 on QEMU's
mps2-an385 with semihosting on (tests/rtt/semi.c) and with defmt's
frames over semihosting through defmt-print (tests/rtt/defmt-qemu.elf,
built from tests/rtt/defmt-qemu).
"""

import glob
import os
import re
import shutil
import signal
import socket
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

REAL_HOME = os.environ.get("BLIT_TEST_REAL_HOME") or os.environ.get("HOME", "")
INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
# (Ports of this run's own: two runs at once do not meet.)
# (Under the ports a system gives out itself, from 32768 on Linux and 49152 on
# macOS: one of those may be some connection's already.)
BASE = 10000 + os.getpid() % 4900 * 2
CLEAR = "cmd+k" if sys.platform == "darwin" else "ctrl+shift+k"
TERM = "key:ctrl+`;text:`"  # (the terminals' split, its tab in front)


def find_gdb():
    """A gdb for Arm that speaks DAP (each on the PATH tried: Arm's own
    toolchain's gdb has no Python)."""
    for d in os.environ.get("PATH", "").split(os.pathsep):
        for g in ("arm-none-eabi-gdb", "gdb-multiarch", "gdb"):
            p = os.path.join(d, g)
            if not os.access(p, os.X_OK):
                continue
            try:
                out = subprocess.run([p, "-q", "-batch", "-ex", "set architecture arm", "-ex", "python print(41 + 1)"], capture_output=True, text=True, timeout=60).stdout
            except (OSError, subprocess.SubprocessError):
                continue
            if out.strip().split("\n")[-1:] == ["42"]:
                return p
    return None


def find_defmt():
    """defmt-print: on the PATH, else where cargo installs it, ~/.cargo/bin."""
    p = shutil.which("defmt-print")
    if p:
        return p
    p = REAL_HOME + "/.cargo/bin/defmt-print"
    return p if os.access(p, os.X_OK) else None


class Suite:
    """A test's folder as the shell suite had it: the project (fw/), the
    stand-ins' folder (bin/), the log the stand-ins write, the stand-ins
    started here."""

    def __init__(self, t):
        self.t = t
        t.init(INIT)
        t.env.pop("BLIT_CACHE_DIR", None)  # (blit's cache in the test's home, as the suite's paths have it)
        self.log, self.p, self.b = t.path("log"), t.path("fw"), t.path("bin")
        t.env.update({"HOME": t.path("home"), "FAKE_RTT_LOG": self.log})
        for d in (t.path("home"), self.p + "/.blit", self.b):
            os.makedirs(d, exist_ok=True)
        self.defmt = find_defmt()
        if self.defmt:
            # (Linked into the test's ~/.cargo/bin: where it is not on the
            # PATH, as cargo leaves it, blit finds it there.)
            os.makedirs(t.path("home/.cargo/bin"), exist_ok=True)
            os.symlink(self.defmt, t.path("home/.cargo/bin/defmt-print"))
        self.fakes = []

    def fake(self, *args, env=None, port=None):
        """A stand-in in the background (until the test's end), once it serves its port."""
        e = dict(self.t.env)
        e.update(env or {})
        if port is not None:
            mark = "rtt server %d " % port
            had = self.logged_text().count(mark)
        p = subprocess.Popen([sys.executable, os.path.join(self.t.here, "fake-rtt.py")] + [str(a) for a in args], env=e, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.fakes.append(p)
        if port is not None:
            drive.wait_for(lambda: self.logged_text().count(mark) > had)
        return p

    def stop(self, p):
        if p.poll() is None:
            p.send_signal(signal.SIGTERM)
        p.wait()

    def stop_fakes(self):
        for p in self.fakes:
            self.stop(p)
        self.fakes = []

    def logged_text(self):
        try:
            with open(self.log) as f:
                return f.read()
        except OSError:
            return ""

    def logged(self, pattern):
        """The stand-ins' lines that match, the folder written @, joined by " ~ "."""
        return " ~ ".join(l.replace(self.t.dir, "@") for l in self.logged_text().split("\n") if l and re.search(pattern, l))

    def run(self, *steps, size="1400x1400", lines=1, path=None, env=None):
        """blit in the project, its last `lines` lines joined by " ~ ", the
        folder written @, times as HH:MM:SS.mmm, spans as N s. Each step a
        script (the first after "workdir:fw;frame;"), or a function run
        between them."""
        open(self.log, "w").close()
        e = dict(env or {})
        if path:
            e["PATH"] = path
        out = steps_run(self.t, self.p, ["workdir:%s;frame;%s" % (self.p, steps[0])] + list(steps[1:]), size, e)
        return tail(clean(self.t, out), lines)

    def end(self):
        self.stop_fakes()
        # (blit's agents there, and what they ran, by their pids.)
        for pid in procs(self.t.dir + "/"):
            try:
                os.kill(pid, signal.SIGKILL)
            except ProcessLookupError:
                pass


def steps_run(t, cwd, steps, size, env):
    """A blit started, each step run (a script, or a function), ended: every
    line it printed."""
    b = t.blit(size=size, env=env, cwd=cwd)
    out = list(b.started)
    try:
        for s in steps:
            if callable(s):
                s()
                continue
            a = b._send({"script": s})
            if "error" in a:
                raise RuntimeError(a["error"])
            out += a.get("log", []) + a.get("out", [])
    finally:
        b.close()
    return out


def clean(t, lines):
    out = []
    for l in lines:
        l = l.replace(t.dir, "@")
        l = re.sub(r"[0-9]{2}:[0-9]{2}:[0-9]{2}\.[0-9]{3}", "HH:MM:SS.mmm", l)
        l = re.sub(r", [0-9.]+ (?:µs|ms|s) \(closed", ", N s (closed", l)
        out.append(l)
    return out


def tail(lines, n):
    return " ~ ".join(lines[-n:]) if lines else ""


def listening(port):
    """Whether something listens on 127.0.0.1:PORT (a bind there is refused)."""
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind(("127.0.0.1", port))
        return False
    except OSError:
        return True
    finally:
        s.close()


def procs(mark, also=""):
    """The pids of the processes whose command line has mark (and also) in it."""
    out = subprocess.run(["ps", "-axo", "pid=,command="], capture_output=True, text=True).stdout
    return [int(l.split(None, 1)[0]) for l in out.splitlines() if mark in l and also in l and l.split(None, 1)[0] != str(os.getpid())]


def said(got, what):
    """The first "blit: WHAT..." in what a run printed, to the end of its line."""
    m = re.search(re.escape(what) + r"[^~]*", got)
    return m.group(0).rstrip() if m else ""


# ---------------------------------------------------------------- the link: a channel's server


def test_a_channels_server(t):
    s = Suite(t)
    try:
        p = BASE
        s.fake("tcp", p, 0, port=p)
        t.check("a channel's lines on the tab", s.run("link:rtt,%d;rttwait:kept 60;frame;termdump" % p), "0 Terminal: line 1|0 Terminal: line 2|0 Terminal: line 3 @3,0 11x86")
        t.check(
            "typing goes down the channel, Return as LF",
            s.run("link:rtt,%d;rttwait:kept 60;text:help;key:Return;termwait:down 0;frame;termdump" % p),
            "0 Terminal: line 1|0 Terminal: line 2|0 Terminal: line 3|down 0: help @4,0 11x86",
        )
        t.check("what the board was sent", s.logged("^down"), "down 0: b'help\\n'")
        t.check("the tab named for its channel; open, its port, what it kept", s.run("link:rtt,%d;rttwait:kept 60;tabsdump;rttdump" % p, lines=2), "RTT 0 ~ RTT 0: open rtt port %d kept 60 gaps 0 opens 1" % p)
    finally:
        s.end()


def test_server_gone_and_back(t):
    # The server going (a session ended) and coming back (the next): the tab
    # stays, says it is waiting, and takes up again, one line marking the gap.
    s = Suite(t)
    try:
        p = BASE + 1
        server = []

        def start():
            server.append(s.fake("tcp", p, 0, port=p))

        def kill():
            s.stop(server.pop())

        got = s.run(
            "frame",
            start,
            "link:rtt,%d;rttwait:kept 60" % p,
            kill,
            "rttwait:gone;termwait:trying 127.0.0.1:%d;frame;termdump;tabsdump" % p,
            start,
            "rttwait:kept 120;frame;termdump",
            size="1400x1800",
            lines=3,
        )
        t.check(
            "the server gone: waiting, said on its last line and in its name; back: a line marking the gap, and on",
            got,
            "0 Terminal: line 1|0 Terminal: line 2|0 Terminal: line 3|[gone at HH:MM:SS.mmm (closed by the other end); trying 127.0.0.1:{p}] @3,72 15x86 ~ RTT 0 (waiting) ~ 0 Terminal: line 1|0 Terminal: line 2|0 Terminal: line 3|[gone from HH:MM:SS.mmm to HH:MM:SS.mmm, N s (closed by the other end)]|0 Terminal: line 1|0 Terminal: line 2|0 Terminal: line 3 @7,0 15x86".format(
                p=p
            ),
        )
        p2 = BASE + 2
        t.check("nothing listening yet: waited for, and why", s.run("link:rtt,%d;termwait:connection refused;frame;termdump" % p2), "[waiting for 127.0.0.1:%d: connection refused, trying again] @0,63 11x86" % p2)
    finally:
        s.end()


def test_listening(t):
    # Listening, for a tool that connects out (QEMU's chardev).
    s = Suite(t)
    try:
        p = BASE + 3
        send = t.write("send.py", 'import socket, sys, time\ns = socket.create_connection(("127.0.0.1", int(sys.argv[1])))\ns.sendall(b"from the tool\\r\\n")\ntime.sleep(0.5)\n')
        tools = []

        def connect():
            tools.append(subprocess.Popen([sys.executable, send, str(p)]))

        got = s.run("link:semihosting,%d,listen;termwait:waiting for a connection on;frame;termdump" % p, connect, "rttwait:kept 15;frame;termdump", lines=2)
        for tool in tools:
            tool.wait()
        t.check("listening: waiting for the tool, then what it sends", got, "[waiting for a connection on %d] @0,35 11x86 ~ from the tool @1,0 11x86" % p)
    finally:
        s.end()


def test_jlink_telnet(t):
    # J-Link's telnet port: channel 0, or another chosen by its config string in the first 100 ms.
    s = Suite(t)
    try:
        p = BASE + 4
        s.fake("jlink", "-RTTTelnetPort", p, port=p)
        t.check("J-Link: another channel chosen as it connects", s.run("link:rtt,%d,channel=1,jlink=1;rttwait:kept 51;rttwait:kept 60;frame;termdump" % p), "1 defmt: line 1|1 defmt: line 2|1 defmt: line 3 @3,0 11x86")
        t.check("its config string", s.logged("^config"), "config RTTCh;1")
    finally:
        s.end()


def test_times_hex_log(t):
    # Times and hex, the log, Cmd+K: a serial tab's commands, any monitor tab's.
    s = Suite(t)
    try:
        p = BASE + 5
        s.fake("tcp", p, 0, port=p)
        t.check(
            "the host's times before each line",
            s.run("link:rtt,%d;rttwait:kept 60;command:Show or hide the serial port's times;frame;termdump" % p),
            "HH:MM:SS.mmm 0 Terminal: line 1|HH:MM:SS.mmm 0 Terminal: line 2|HH:MM:SS.mmm 0 Terminal: line 3 @3,0 11x86",
        )
        got = s.run("link:rtt,%d;rttwait:kept 60;command:Show the serial port's bytes as hex, or as text;frame;termdump" % p, size="1400x1400")
        t.check("hex of the same bytes", got.split("|")[0], "00000000  30 20 54 65 72 6d 69 6e  61 6c 3a 20 6c 69 6e 65  0 Terminal: line")
        t.check("Cmd+K: what came goes", s.run("link:rtt,%d;rttwait:kept 60;key:%s;frame;termdump" % (p, CLEAR)), " @0,0 11x86")
        # (The log from now on: its server held until it is started, else its
        # first line may come before it, on a slow machine.)
        s.stop_fakes()
        go = t.path("go")
        s.fake("tcp", p, 0, env={"FAKE_RTT_HOLD": go}, port=p)
        s.run("link:rtt,%d;command:Log the serial port to a file…;key:ctrl+u;text:%s;key:Return;lua:io.open('%s','w'):close();rttwait:kept 60;command:Stop logging the serial port" % (p, t.path("rtt.log"), go))
        try:
            with open(t.path("rtt.log")) as f:
                got = "".join(re.sub(r"^[0-9-]+ [0-9:.]+ ", "", l).replace("\r", "").replace("\n", "|") for l in f)
        except OSError:
            got = ""
        t.check("logged, each line after its date and time", got, "0 Terminal: line 1|0 Terminal: line 2|0 Terminal: line 3|")
    finally:
        s.end()


# ---------------------------------------------------------------- a board's RTT on its own, by its tool

PROBE = '"probe": {"kind": "stlink", "serial": "004D00283133510F37363734", "usb": "0483:374e"}, "chip": "STM32F411CEUx"'
STLINK = PROBE + ', "elf": "fw.elf"'
JLINK = '"probe": {"kind": "jlink", "serial": "000801234567", "usb": "1366:0105"}, "chip": "STM32H743ZI", "elf": "fw.elf"'


def arm_cc():
    return shutil.which("arm-none-eabi-gcc") or next(iter(sorted(glob.glob(REAL_HOME + "/.local/opt/arm-gnu-toolchain-*/bin/arm-none-eabi-gcc"))[-1:]), None)


def firmware(s):
    """fw.elf, a program with _SEGGER_RTT (Arm's toolchain, else on Linux
    this machine's cc), and the stand-ins on the PATH; (cc, nm), or skipped."""
    t = s.t
    cc, nm = arm_cc(), None
    if cc:
        nm = os.path.join(os.path.dirname(cc), "arm-none-eabi-nm")
        shutil.copy(os.path.join(t.here, "rtt/rtt.c"), s.p)
        shutil.copy(os.path.join(t.here, "boards/cm.ld"), s.p)
        if subprocess.run([cc, "-mcpu=cortex-m3", "-mthumb", "-g", "-O0", "-nostdlib", "-T", "cm.ld", "-e", "main", "-o", "fw.elf", "rtt.c"], cwd=s.p).returncode != 0:
            cc = None
    elif sys.platform.startswith("linux") and shutil.which("cc"):
        cc, nm = "cc", "nm"
        shutil.copy(os.path.join(t.here, "rtt/rtt.c"), s.p)
        if subprocess.run(["cc", "-g", "-O0", "-o", "fw.elf", "rtt.c"], cwd=s.p).returncode != 0:
            cc = None
    if not cc:
        t.skip("the board cases need arm-none-eabi-gcc (or, on Linux, cc) to build a program with _SEGGER_RTT")
    syms = subprocess.run([nm, "-S", s.p + "/fw.elf"], capture_output=True, text=True).stdout
    for line in syms.splitlines():
        w = line.split()
        if len(w) >= 4 and w[3] == "_SEGGER_RTT":
            s.rttaddr = re.sub(r"^0x0*", "0x", "0x" + w[0])
            s.rttsize = int(w[1], 16)
            break
    for tool in ("openocd", "pyocd", "JLinkGDBServerCLExe"):
        mode = "jlink" if tool == "JLinkGDBServerCLExe" else tool
        t.write("bin/" + tool, '#!/bin/sh\nexec python3 %s %s "$@"\n' % (os.path.join(t.here, "fake-rtt.py"), mode), 0o755)
    t.write("bin/probe-rs", '#!/bin/sh\n[ "$1" = dap-server ] || exit 2\nexec python3 %s probe-rs "$@"\n' % os.path.join(t.here, "fake-rtt.py"), 0o755)
    s.path = s.b + os.pathsep + t.env["PATH"]
    s.cc, s.nm = cc, nm
    return s


def board(s, json_board, folder=None):
    s.t.write(os.path.join(folder or s.p, ".blit/run.json"), '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { %s } } ] }\n' % json_board)


def tries(got):
    return re.sub(r"tries [0-9]+", "tries N", got)


def test_openocd(t):
    s = Suite(t)
    try:
        firmware(s)
        p = BASE + 10
        board(s, STLINK + ', "debug": "openocd", "rtt": { "port": %d }' % p)
        got = s.run("command:Open the board's RTT;rttwait:driver fw done;rttwait:RTT 1: defmt: open;rttwait:kept 51;rttwait:kept 60;frame;rttdump", path=s.path)
        t.check(
            "OpenOCD: its Tcl port asked until the program has made the block, a tab for each up-channel, named from it",
            tries(got),
            "RTT 0: Terminal: open rtt 0 port %d of fw kept 60 gaps 0 opens 1 | RTT 1: defmt: open rtt 1 port %d of fw kept 51 gaps 0 opens 1 | driver fw done tries N opens 1" % (p, p + 1),
        )
        t.check(
            "asked for, it has the keyboard: what is typed goes to the board, not into the file",
            s.run("command:Open the board's RTT;rttwait:driver fw done;rttwait:RTT 1: defmt: open;rttwait:kept 60;text:help;key:Return;termwait:down 0;frame;termdump", path=s.path).split(" @")[0].split("|")[-1],
            "down 0: help",
        )
        # (What it was told by the time channel 1's server is open: logged as
        # it was asked, before it answered.)
        s.run("command:Open the board's RTT;rttwait:driver fw done;rttwait:RTT 1: defmt: open", path=s.path)
        got = re.sub(r"tcl_port [0-9]+", "tcl_port T", s.logged("^openocd|^tcl rtt"))
        dedup = []
        for w in got.split(" ~ "):
            if not dedup or dedup[-1] != w:
                dedup.append(w)
        t.check(
            "what it was told: started with its Tcl port (no gdb port), set up at the ELF's _SEGGER_RTT, started until found, a server per channel",
            " ~ ".join(dedup),
            "openocd -c gdb_port disabled -c telnet_port disabled -c tcl_port T -f interface/stlink.cfg -c adapter serial 004D00283133510F37363734 -f target/stm32f4x.cfg -c init ~ tcl rtt setup {a} {n} {{SEGGER RTT}} ~ tcl rtt start ~ tcl rtt channels ~ tcl rtt start ~ tcl rtt channels ~ tcl rtt start ~ tcl rtt channels ~ tcl rtt server start {p} 0 ~ tcl rtt server start {p1} 1".format(
                a=s.rttaddr, n=s.rttsize, p=p, p1=p + 1
            ),
        )
        # (The tabs opened once OpenOCD has answered for every server, each
        # then there to be connected to: none while it has yet to, its
        # servers held here until the test lets it start them. Opened
        # sooner, a tab found its server not there, was refused, and tried
        # again a quarter of a second later.)
        serve = t.path("serve")
        got = s.run(
            "command:Open the board's RTT;rttwait:driver fw servers;rttdump",
            lambda: open(serve, "w").close(),
            "rttwait:RTT 1: defmt: open;rttwait:kept 51;rttwait:kept 60;rttdump",
            path=s.path,
            lines=2,
            env={"FAKE_RTT_SERVE_HOLD": serve},
        )
        t.check(
            "the tabs opened once OpenOCD has started their servers, none while it has yet to",
            tries(got),
            "driver fw servers tries N opens 1 ~ RTT 0: Terminal: open rtt 0 port %d of fw kept 60 gaps 0 opens 1 | RTT 1: defmt: open rtt 1 port %d of fw kept 51 gaps 0 opens 1 | driver fw done tries N opens 1" % (p, p + 1),
        )
    finally:
        s.end()


def test_openocd_without_rtt(t):
    # An OpenOCD whose rtt has only its server (Espressif's for the ESP32
    # chips): said once, not asked again and again. (wait:700: that nothing
    # more is asked for a while is what is tested.)
    s = Suite(t)
    try:
        firmware(s)
        board(s, STLINK + ', "debug": "openocd", "rtt": { "port": %d }' % (BASE + 10))
        got = s.run("command:Open the board's RTT;rttwait:driver fw none;wait:700;rttdump", path=s.path, env={"FAKE_RTT_NO_SETUP": "1"})
        t.check("an OpenOCD with no RTT of its own (Espressif's): said, and not asked again", tries(got), "driver fw none tries N opens 1")
        t.check("and asked once", s.logged("^tcl rtt"), "tcl rtt setup %s %d {SEGGER RTT}" % (s.rttaddr, s.rttsize))
    finally:
        s.end()


def test_swo(t):
    # SWO through OpenOCD: its TPIU set to serve the trace on a port, the
    # ITM's ports and the DWT's exception trace and PC sampling on; the
    # stimulus ports' text in the SWO tab, and what the DWT said counted.
    s = Suite(t)
    try:
        firmware(s)
        board(s, STLINK + ', "debug": "openocd", "rtt": { "port": %d }, "swo": { "cpu_hz": 16000000, "port": %d }' % (BASE + 10, BASE + 20))
        got = s.run("command:Open the board's RTT;rttwait:SWO: open;rttwait:SWO: open swo port %d of fw kept 23;swodump" % (BASE + 20), path=s.path, lines=9)
        t.check(
            "the stimulus ports' text kept; the exceptions and the PC samples counted",
            got,
            "SWO trace: 5 PC samples (1 asleep), 1 exceptions seen, 0 overflows ~  ~ Exceptions ~   SysTick                 3 entries, 150 ticks inside (50 each) ~  ~ Where the time goes (PC samples) ~    60.0%         3  0x08000100 ~    20.0%         1  (asleep) ~    20.0%         1  0x08000200",
        )
        words = [w for w in s.logged("^openocd").split(" -c ") if "tpiu" in w or "itm" in w or w.startswith("mmw ") or w.startswith("mww ") or w.startswith("init")]
        t.check(
            "what OpenOCD was told, after init: the TPIU at the pin's speed from the core's clock, the ITM's ports, the DWT's traces",
            words,
            ["init", "[lindex [tpiu names] 0] configure -protocol uart -output :%d -traceclk 16000000 -pin-freq 2000000 -formatter off" % (BASE + 20), 'if {[catch {[lindex [tpiu names] 0] enable}]} {echo "blit-swo: not enabled"}',
             "itm ports on", "mmw 0xE000EDFC 0x01000000 0", "mww 0xE0000FB0 0xC5ACCE55", "mww 0xE0000E80 0x0001000F", "mww 0xE0001000 0x0001161F"],
        )
        # (The PC samples by the ELF's functions: three in main.)
        syms = subprocess.run([s.nm, s.p + "/fw.elf"], capture_output=True, text=True).stdout
        main = [l.split()[0] for l in syms.splitlines() if l.split()[-1:] == ["main"]][0]
        got = s.run("command:Open the board's RTT;rttwait:SWO: open;rttwait:of fw kept 23;command:Show the SWO trace's exceptions and PC samples;frame;fwdump", path=s.path, env={"FAKE_SWO_PC": "0x" + main})
        t.check("Show the SWO trace: its tab, the PC samples by function", [l for l in got.split("|") if "main" in l], ["   60.0%         3  main"])
        got = s.run("command:Open the board's RTT;rttwait:SWO: open;rttwait:of fw kept 23;timebusdump", path=s.path)
        t.check("its local timestamps beside the host's: the board's clock on the time bus (timebus.hpp)",
                re.sub(r"offset -?[0-9]+, drift -?[0-9.]+ ppm, pairs [1-9][0-9]*", "offset O, drift D, pairs N", [l for l in got.split(" ;; ") if "clock" in l][0] if "clock" in got else got),
                "SWO: the board's clock: unlinked, known, offset O, drift D, pairs N")
        # (An STM32H743 whose PLL gives its trace output no clock: OpenOCD
        # 0.12 says "Error!" and cannot enable it.)
        got = s.run("command:Open the board's RTT;messagewait:OpenOCD could not set up;rttwait:RTT 0: Terminal: open", path=s.path, env={"FAKE_SWO_REFUSED": "1"}, lines=20)
        t.check("a chip whose SWO output OpenOCD cannot enable: said, and RTT still opens",
                ["OpenOCD could not set up the chip's SWO output" in got, "ended (exit" in got], [True, False])
    finally:
        s.end()


def test_an_overrun(t):
    # The firmware writes faster than OpenOCD reads its ring, for two
    # seconds: its lines that found no room are missing, and how many, about,
    # and when is said, noted where they are missing, and listed in the
    # Stream health tab with how full the ring got; Enter there goes to the
    # note; c forgets it. (How many: the stand-in counts them.)
    s = Suite(t)
    try:
        firmware(s)
        board(s, STLINK + ', "debug": "openocd", "rtt": true')
        HEALTH = "command:Show the streams' health"
        got = s.run("command:Open the board's RTT;rttwait:RTT 0: Terminal: open;%s;healthwait:ring \u2591;healthdump" % HEALTH,
                    "healthwait:was full;wait:3000;healthdump;rttdump", "key:Down;" * 6 + "key:Return;frame;termdump",
                    HEALTH + ";key:C;frame;healthdump", path=s.path, lines=200, env={"FAKE_RTT_RING": "40000 2 1024", "FAKE_RTT_UP": "1"}).split(" ~ ")
        tabs = [l for l in got if l.startswith("Enter goes to where")]
        t.check("before it: nothing lost, its ring all but empty", [w in tabs[0] for w in ("RTT 0: Terminal \u00b7 fw", "when full, what does not fit is skipped", "nothing lost that can be known", "Losses known from its ring (read while the board runs)")], [True] * 4)
        said_ = next((l for l in got if l.startswith("blit: RTT 0: Terminal lost")), "")
        t.check("said, with how much and why", re.sub(r"[0-9.]+ K?B", "N", re.sub(r" over [0-9.]+ (?:µs|ms|s)\b", " over T", said_)).replace("lost at least N", "lost about N"), "blit: RTT 0: Terminal lost about N over T: the RTT buffer (N) was full (\"Show the streams' health\")")
        # (On a machine too busy to look at the ring often enough, the least it lost.)
        m = re.search(r"\|  lost (about|at least) ([0-9.]+) KB", tabs[1])
        true = int(re.search(r"ring skipped (\d+) bytes", s.logged_text()).group(1))
        lost = float(m.group(2)) * 1024 if m else 0
        t.check("listed, about as much as was", "about right" if m and (0.6 * true < lost < 1.4 * true if m.group(1) == "about" else 0 < lost <= true) else "%d lost, %d said: %s" % (true, lost, tabs[1]), "about right")
        t.check("when it was", re.search(r"\|    (HH:MM:SS.mmm)  (about|at least)", tabs[1]) is not None, True)
        t.check("the ring was full", re.search(r"(\d+) B at most|1 KB at most", tabs[1]) is not None, True)
        t.check("in the stream's dump", re.search(r"lost (about|at least) [0-9.]+ KB", next(l for l in got if l.startswith("RTT 0: Terminal (lost"))) is not None, True)
        t.check("noted in the stream, where Enter goes", any(re.search(r"\[lost here: (about|at least) ", l) for l in got[got.index(tabs[1]) + 1:]), True)
        t.check("forgotten", "nothing lost that can be known" in tabs[-1], True)
    finally:
        s.end()


def test_no_ring_to_look_at(t):
    # An OpenOCD too old for read_memory: the streams go on, and the Stream
    # health tab says what is not known.
    s = Suite(t)
    try:
        firmware(s)
        board(s, STLINK + ', "debug": "openocd", "rtt": true')
        got = s.run("command:Show the streams' health;frame;healthdump;command:Open the board's RTT;rttwait:kept 60;command:Show the streams' health;wait:600;healthwait:60 B came;healthdump", path=s.path, lines=3).split(" ~ ")
        t.check("none open", got[0], "No stream of a board's is open: its RTT channels, SWO or semihosting (\"Open the board's RTT\")")
        t.check("what cannot be known, said", got[2].count("Losses known from a logger's own \"messages dropped\" line (its ring can be read through OpenOCD's Tcl port, 0.12 or newer, not here)"), 2)
    finally:
        s.end()


def test_swo_overflow(t):
    # The ITM's overflow packets: at least so many of its packets lost.
    s = Suite(t)
    try:
        firmware(s)
        board(s, STLINK + ', "debug": "openocd", "rtt": true, "swo": { "cpu_hz": 16000000 }')
        got = s.run("command:Open the board's RTT;rttwait:SWO: open;command:Show the streams' health;healthwait:at least 5 packets;healthdump", path=s.path, lines=40, env={"FAKE_SWO_OVERFLOWS": "5"}).split(" ~ ")
        t.check("said once", [re.sub(r"\d+ packets?", "N packets", l) for l in got if "SWO lost" in l],
                ["blit: SWO lost at least N packets: the ITM had no room for them (it makes more than the SWO pin carries) (\"Show the streams' health\")"])
        t.check("summed", "SWO \u00b7 fw" in got[-1] and "|  lost at least 5 packets" in got[-1] and "the trace's overflow packets" in got[-1], True)
    finally:
        s.end()


def test_crash_on_a_channel(t):
    # A crash in what a channel sends: decoded with the board's ELF, a problem
    # (once all it sends is kept: its three lines and the dump).
    s = Suite(t)
    try:
        firmware(s)
        board(s, STLINK + ', "debug": "openocd", "rtt": { "port": %d }' % (BASE + 10))
        syms = subprocess.run([s.nm, s.p + "/fw.elf"], capture_output=True, text=True).stdout
        fault = next(int(l.split()[0], 16) for l in syms.splitlines() if len(l.split()) >= 3 and l.split()[2] == "fault")
        then = "Guru Meditation Error: Core  0 panic'ed (LoadProhibited). Exception was unhandled.\\nBacktrace: 0x%08x:0x3fc9a0a0\\nRebooting...\\n" % (fault + 4)
        kept = 60 + len(then.replace("\\n", "\n").encode())
        got = s.run("command:Open the board's RTT;rttwait:RTT 0: Terminal: open;rttwait:kept %d gaps;problemsdump" % kept, path=s.path, size="2400x900", env={"FAKE_RTT_THEN": then})
        t.check(
            "a crash on an RTT channel decoded with the board's ELF, and a problem under the channel's tab",
            re.sub(r" [0-9]+:[0-9]+ Crash", " L:C Crash", got),
            "button: ▶ fw | RTT 0: Terminal 1 | file rtt.c | >▸E L:C Crash at rtt.c:19 in fault (LoadProhibited)",
        )
    finally:
        s.end()


def test_defmt_over_rtt(t):
    # defmt over RTT: a channel named "defmt", an ELF with .defmt (the
    # frames tests/rtt/defmt-qemu.elf wrote, its block's address given).
    s = Suite(t)
    try:
        firmware(s)
        if not s.defmt:
            t.skip("defmt over RTT needs defmt-print (cargo install defmt-print)")
        p = BASE + 10
        os.makedirs(s.p + "/src", exist_ok=True)
        shutil.copy(os.path.join(t.here, "rtt/defmt-qemu.elf"), s.p + "/defmt.elf")
        shutil.copy(os.path.join(t.here, "rtt/defmt-qemu/src/main.rs"), s.p + "/src/")
        board(s, PROBE + ', "elf": "defmt.elf", "debug": "openocd", "rtt": { "port": %d, "address": "0x20000100" }' % p)
        # (Channel 0's tab, whose part of the dump is left out, open too: its
        # server and channel 1's come up apart, the second's records may be
        # in before the first has been connected to.)
        got = s.run("command:Open the board's RTT;rttwait:records 6;rttwait:RTT 0: Terminal: open;rttdump;%s;frame;termdump" % TERM, path=s.path, size="2000x1400", lines=2, env={"FAKE_RTT_FRAMES": os.path.join(t.here, "rtt/defmt-qemu.frames")})
        got = re.sub(r"^RTT 0: Terminal: [^|]*\| ", "", re.sub(r" \| driver fw done tries [0-9]+ opens 1", "", got))
        t.check(
            "defmt over RTT: the defmt channel through defmt-print (on the PATH, or in ~/.cargo/bin), a record a line",
            got,
            "RTT 1: defmt: open rtt 1 port %d of fw kept 423 gaps 0 opens 1 defmt from TRACE records 6 ~ 0.000000 TRACE clock tree set up  ./src/main.rs:22|0.000125 DEBUG adc offset -12  ./src/main.rs:23|0.000250 INFO  motor controller ready, 3 phases  ./src/main.rs:24|0.000375 WARN  supply at 3.05 V, below 3.2  ./src/main.rs:25|0.000500 ERROR over-current on phase 2: 1840 mA  ./src/main.rs:26|0.000625 done  ./src/main.rs:27 @6,0 11x124"
            % (p + 1),
        )
        t.check("the block where the board says (its size unknown: OpenOCD reads the header there)", s.logged("^tcl rtt setup"), "tcl rtt setup 0x20000100 1024 {SEGGER RTT}")
        got = s.run("command:Open the board's RTT;rttwait:records 6;timebusdump", path=s.path, env={"FAKE_RTT_FRAMES": os.path.join(t.here, "rtt/defmt-qemu.frames")})
        t.check("the records' target timestamps beside the host's: the board's clock on the time bus, fitted (timebus.hpp)",
                re.sub(r"offset -?[0-9]+, drift -?[0-9.]+ ppm", "offset O, drift D", [l for l in got.split(" ;; ") if "clock" in l][0] if "clock" in got else got),
                "RTT 1: defmt: the board's clock: unlinked, known, offset O, drift D, pairs 6")
    finally:
        s.end()


def trace_suite():
    """tests/drive/trace.py, for its SystemView recording's encoder."""
    import importlib.util
    spec = importlib.util.spec_from_file_location("drive_trace", os.path.join(os.path.dirname(os.path.abspath(__file__)), "trace.py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def test_systemview_over_rtt(t):
    # SEGGER SystemView over RTT: the channel named "SysView" (as SystemView
    # names it) kept and read as its packets come, once blit has sent it
    # the start command as SystemView's own host does; the tab's line says
    # what it has; "Show the RTOS timeline" writes what came to a .SVDat
    # and opens it in the Trace tab. (The stand-in's bytes are
    # tests/drive/trace.py's recording, encoded from SEGGER's source.)
    s = Suite(t)
    try:
        firmware(s)
        p = BASE + 12
        board(s, STLINK + ', "debug": "openocd", "rtt": { "port": %d }' % p)
        svdat = t.path("blinky.SVDat")
        with open(svdat, "wb") as f:
            f.write(trace_suite().sysview_bytes())
        got = s.run("command:Open the board's RTT;rttwait:RTT 1: SysView: open;rttwait:183 events;rttdump;command:Show the RTOS timeline (SystemView);tracewait;frame;tracedump",
                    path=s.path, lines=40, env={"FAKE_RTT_SYSVIEW": svdat})
        got = re.sub(r"-[0-9]{8}-[0-9]{6}\.SVDat", "-TIME.SVDat", re.sub(r" kept [0-9]+", " kept N", got)).split(" ~ ")
        t.check("the SysView channel's tab: what came, decoded", next((l for l in got if "SysView" in l), "").split(" | ")[1],
                "RTT 1: SysView: open rtt 1 port %d of fw kept N gaps 0 opens 1 sysview SystemView: 183 events, 3 tasks, 11 ms" % (p + 1))
        t.check("what was sent down it: start, the task list, the system's description", s.logged("sysview"), "sysview commands 1 4 5")
        at = next((i for i, l in enumerate(got) if l.startswith("blit: SystemView:")), 0)
        t.check("shown: kept in blit's cache as a .SVDat, opened as a trace (a Mac's cache is ~/Library/Caches)",
                [l.replace("/home/Library/Caches/", "/home/.cache/") for l in got[at:at + 3]], ["blit: SystemView: 183 events, 3 tasks, 11 ms: kept for a day as @/home/.cache/blit/sysview/fw-TIME.SVDat", "Trace: fw-TIME.SVDat", " Blinky  SystemView · 11 ms · 120 spans"])
    finally:
        s.end()


def test_two_boards_at_once(t):
    # Two boards' RTT at once (two blits, each its own board and its own
    # OpenOCD), neither naming a port: each channel's server on a free
    # port, so each tab has its own board's lines. (On 19021 + n for both,
    # the second's servers could not be had, and its tabs met the first's.)
    s = Suite(t)
    try:
        firmware(s)
        p2 = t.path("fw2")
        os.makedirs(p2 + "/.blit")
        shutil.copy(s.p + "/fw.elf", p2)
        board(s, STLINK + ', "debug": "openocd", "rtt": true')
        shutil.copy(s.p + "/.blit/run.json", p2 + "/.blit/")
        open(s.log, "w").close()
        rest = "rttwait:RTT 1: defmt: open;rttwait:kept 57;rttwait:kept 66;frame;termdump"
        a = t.blit(size="1400x1400", cwd=s.p, env={"PATH": s.path, "FAKE_RTT_TAG": "A"})
        b = t.blit(size="1400x1400", cwd=p2, env={"PATH": s.path, "FAKE_RTT_TAG": "B"})
        # (Both asked for before either has its servers: at once.)
        a("workdir:%s;frame;command:Open the board's RTT" % s.p)
        b("workdir:%s;frame;command:Open the board's RTT" % p2)
        got = " ~ ".join(clean(t, [a.last(rest), b.last(rest)]))
        t.check(
            "two boards' RTT at once, no port named: each tab its own board's lines",
            got,
            "A 0 Terminal: line 1|A 0 Terminal: line 2|A 0 Terminal: line 3 @3,0 11x86 ~ B 0 Terminal: line 1|B 0 Terminal: line 2|B 0 Terminal: line 3 @3,0 11x86",
        )
    finally:
        s.end()


def test_pyocd(t):
    s = Suite(t)
    try:
        firmware(s)
        p = BASE + 10
        board(s, STLINK + ', "debug": "pyocd", "rtt": { "port": %d, "channels": [0, 1] }' % p)
        t.check(
            "pyOCD: a server for each channel the board lists, from its config",
            s.run("command:Open the board's RTT;rttwait:RTT 1: open;rttwait:kept 51;rttwait:kept 60;rttdump", path=s.path),
            "RTT 0: open rtt 0 port %d of fw kept 60 gaps 0 opens 1 | RTT 1: open rtt 1 port %d of fw kept 51 gaps 0 opens 1" % (p, p + 1),
        )
        s.run("command:Open the board's RTT;rttwait:RTT 1: open", path=s.path)
        got = re.sub(r"@/home/[^ ]*/rtt/[0-9]+-fw.yaml", "@/CACHE/fw.yaml", s.logged("^pyocd|^config"))
        t.check(
            "attached as it runs, its config: the block at the ELF's _SEGGER_RTT, the channels' servers",
            got,
            "pyocd gdbserver -t stm32f411ceux -u 004D00283133510F37363734 -M attach --persist --config @/CACHE/fw.yaml ~ config rtt: - control-block: address: %s size: %d channel: - number: 0 mode: server port: %d - number: 1 mode: server port: %d" % (s.rttaddr, s.rttsize, p, p + 1),
        )
        # Semihosting with no debug session: the server is told which port its
        # console is on, the one the tab reads.
        board(s, STLINK + ', "debug": "pyocd", "rtt": { "port": %d }, "semihosting": true' % p)
        s.run("command:Open the board's RTT;rttwait:RTT 0: open", path=s.path)
        t.check("semihosting on, its console's port said", re.findall(r" -S.*?(?= ~|$)", s.logged("^pyocd")), [" -S -T 3334"])
    finally:
        s.end()


def test_jlink(t):
    s = Suite(t)
    try:
        firmware(s)
        p = BASE + 10
        board(s, JLINK + ', "rtt": { "port": %d, "channels": [0, 1] }' % p)
        t.check(
            "J-Link: its RTT telnet port, a tab for each channel the board lists (the second chosen as it connects)",
            s.run("command:Open the board's RTT;rttwait:RTT 1: open;rttwait:kept 51;rttwait:kept 60;rttdump", path=s.path),
            "RTT 0: open rtt 0 port %d of fw kept 60 gaps 0 opens 1 | RTT 1: open rtt 1 port %d of fw kept 51 gaps 0 opens 1" % (p, p),
        )
        # (Its config string logged as it came, before channel 1's lines did.)
        s.run("command:Open the board's RTT;rttwait:RTT 1: open;rttwait:kept 51", path=s.path)
        t.check("attached without halting it, its RTT telnet port", s.logged("^jlink|^config"), "jlink -device STM32H743ZI -if SWD -speed 4000 -nohalt -noir -nogui -select USB=000801234567 -RTTTelnetPort %d ~ config RTTCh;1" % p)
    finally:
        s.end()


def test_probe_rs(t):
    s = Suite(t)
    try:
        firmware(s)
        board(s, STLINK + ', "debug": "probe-rs", "rtt": true')
        t.check(
            "probe-rs: its DAP server's RTT events, a tab for each channel, its semihosting as the board's output",
            s.run("command:Open the board's RTT;rttwait:Board output: open;rttwait:kept 57;rttdump", path=s.path),
            "RTT 0: Terminal: open rtt 0 events of fw kept 57 gaps 0 | Board output: open semihosting events of fw kept 29 gaps 0",
        )
        # (Each window said open: the board's output's data comes once it is,
        # so once it is kept, rttWindowOpened for it has been logged.)
        s.run("command:Open the board's RTT;rttwait:Board output: open;rttwait:kept 29", path=s.path)
        got = re.sub(r'"cwd": "[^"]*", ', "", s.logged("^probe-rs|^dap (attach|rttWindowOpened)"))
        t.check(
            "attached with RTT on and no flashing, each window said open",
            got,
            'probe-rs dap-server ~ dap attach {"chip": "STM32F411CEUx", "coreConfigs": [{"coreIndex": 0, "programBinary": "@/fw/fw.elf", "rttEnabled": true}], "flashingConfig": {"flashingEnabled": false}, "probe": "0483:374e:004D00283133510F37363734"} ~ dap rttWindowOpened {"channelNumber": 0, "windowIsOpen": true} ~ dap rttWindowOpened {"channelNumber": 1024, "windowIsOpen": true}',
        )
    finally:
        s.end()


def without(t, folder, *programs):
    """A PATH on which these are not installed (tests/without.sh)."""
    subprocess.run(["sh", "-c", '. "$1/without.sh" && d=$2 && shift 2 && without "$d" "$@"', "sh", t.here, folder] + list(programs), check=True)
    return folder


def test_not_installed(t):
    # (Said once blit has heard the tool could not be started: messagewait.)
    s = Suite(t)
    try:
        firmware(s)
        none = without(t, t.path("none"), "openocd", "openocd-esp32", "probe-rs", "pyocd", "JLinkGDBServerCLExe", "JLinkGDBServer")
        board(s, STLINK + ', "debug": "openocd", "rtt": true')
        got = s.run("command:Open the board's RTT;messagewait:openocd is not installed on;rttdump", path=none, lines=20)
        t.check("no OpenOCD: said, naming it and the machine", said(got, "blit: openocd is not installed on "), "blit: openocd is not installed on %s" % t.machine)
        board(s, STLINK + ', "debug": "probe-rs", "rtt": true')
        got = s.run("command:Open the board's RTT;messagewait:probe-rs is not installed on;rttdump", path=none, lines=20)
        t.check("no probe-rs: said", said(got, "blit: probe-rs is not installed on "), "blit: probe-rs is not installed on %s" % t.machine)
    finally:
        s.end()


# ---------------------------------------------------------------- a board on another machine


def test_semihosting_alone(t):
    # A board whose object asks for semihosting, not RTT, and an ELF with no
    # control block: nothing said of the RTT it does not have.
    s = Suite(t)
    try:
        firmware(s)
        with open(s.p + "/plain.c", "w") as f:
            f.write("int main(void) { for (;;) {} }\n")
        subprocess.run([arm_cc() or "cc"] + (["-mcpu=cortex-m3", "-mthumb", "-nostdlib", "-T", "cm.ld", "-e", "main"] if arm_cc() else []) + ["-g", "-o", "fw.elf", "plain.c"], cwd=s.p, check=True)
        for more, said in ((', "semihosting": true', False), (', "semihosting": true, "rtt": true', True)):
            board(s, STLINK + ', "debug": "openocd"' + more)
            got = s.run("command:Open the board's RTT;messagewait:RTT on fw's board;frame", path=s.path, lines=20)
            t.check("the control block missed" + more, "needs the control block's address" in got, said)
    finally:
        s.end()


def test_asked_twice_and_stopped(t):
    # What is made ready before RTT starts (its ELF read, on a worker; on
    # another machine, fetched) is one for each board: asked for again
    # meanwhile, one server is started; stopped meanwhile, none.
    s = Suite(t)
    try:
        firmware(s)
        there = t.path("there")
        os.makedirs(there)
        os.makedirs(t.path("run"), mode=0o700)
        for f in (".profile", ".zprofile", ".bash_profile"):
            t.write("there/" + f, 'PATH="%s:$PATH"\n' % s.b)
        far = {"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": there, "BLIT_AGENT_RUN": t.path("run"), "BLIT_AGENT_IDLE": "4"}
        board(s, STLINK + ', "debug": "openocd", "rtt": { "port": %d }' % (BASE + 10))
        for where, begin, env in (("here", "", {}), ("on another machine", "folder:ssh://box%s;remotewait;frame;boarddump;" % s.p, far)):
            drive.wait_for(lambda: not any(listening(BASE + q) for q in (10, 11)), seconds=30)
            s.run(begin + "command:Open the board's RTT;command:Open the board's RTT;rttwait:driver fw done;rttwait:RTT 1: defmt: open;settle", path=s.path, env=env)
            t.check(where + ", asked for twice: OpenOCD started once", len(s.logged("^openocd").split(" ~ ")), 1)
            got = s.run(begin + "command:Open the board's RTT;command:Stop the board's RTT server;settle;frame;rttdump", path=s.path, env=env, lines=20)
            t.check(where + ", stopped while it was made ready: said, and nothing started", ("RTT server stopped" in got, got.split(" ~ ")[-1], s.logged("^openocd")), (True, "no rtt tab", ""))
            got = s.run(begin + "command:Attach to the running board;command:Stop debugging;settle;frame;debugdump", path=s.path, env=env, lines=20)
            t.check(where + ", its debug session too", ("The board's debug session is not started" in got, s.logged("^openocd")), (True, ""))
    finally:
        s.end()


def test_board_on_another_machine(t):
    # The project on another machine (tests/fake-ssh.sh standing in for ssh:
    # the "other machine" is this one, in a home of its own): the tool runs
    # there, and the Tcl port and each channel's server are reached through
    # blit's agent there (blit-agent --connect); the ELF is read here from a
    # copy fetched from there; pyOCD's config is written there.
    s = Suite(t)
    try:
        firmware(s)
        there = t.path("there")
        os.makedirs(there)
        os.makedirs(t.path("run"), mode=0o700)

        def login(path):
            # (A login there finds the stand-ins first: blit takes the PATH a login there has.)
            for f in (".profile", ".zprofile", ".bash_profile"):
                t.write("there/" + f, 'PATH="%s"\n' % path)

        login(s.b + ":$PATH")
        agent = there + "/.cache/blit/blit-agent"
        far = {"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": there, "BLIT_AGENT_RUN": t.path("run"), "BLIT_AGENT_IDLE": "4"}

        def farrun(*steps, **kw):
            # (The last run's tool there, and its channels' servers, can
            # still be going as the next starts, on the same ports: "couldn't
            # bind rtt to socket ... Address already in use". Waited for.)
            drive.wait_for(lambda: not any(listening(q) for q in (p, p + 1)), seconds=30)
            e = dict(far)
            e.update(kw.pop("env", {}))
            return s.run("folder:ssh://box%s;remotewait;frame;boarddump;%s" % (s.p, steps[0]), *steps[1:], env=e, **kw)

        p = BASE + 10
        board(s, STLINK + ', "debug": "openocd", "rtt": { "port": %d }' % p)
        got = farrun("command:Open the board's RTT;rttwait:driver fw done;rttwait:RTT 1: defmt: open;rttwait:kept 51;rttwait:kept 60;frame;rttdump", path=s.path)
        t.check(
            "a board on another machine: OpenOCD there, its Tcl port and each channel reached through the agent",
            tries(got),
            "RTT 0: Terminal: open rtt 0 port %d of fw kept 60 gaps 0 opens 1 | RTT 1: defmt: open rtt 1 port %d of fw kept 51 gaps 0 opens 1 | driver fw done tries N opens 1" % (p, p + 1),
        )
        farrun("command:Open the board's RTT;rttwait:driver fw done;rttwait:RTT 1: defmt: open", path=s.path)
        t.check("the block's address from the ELF there, read here", s.logged("^tcl rtt setup"), "tcl rtt setup %s %d {SEGGER RTT}" % (s.rttaddr, s.rttsize))
        pumps = []
        got = farrun(
            "command:Open the board's RTT;rttwait:RTT 1: defmt: open;rttwait:kept 51;rttwait:kept 60;frame",
            # (Each pump starts there as its channel opens: counted once all
            # three are, or at the wait's limit, what there are then.)
            lambda: pumps.append(len(procs(agent, "--connect")) if drive.wait_for(lambda: len(procs(agent, "--connect")) >= 3, seconds=20) else len(procs(agent, "--connect"))),
            "termdump",
            path=s.path,
        )
        t.check("its lines on the tab; the Tcl port and each channel a pump there", "%s | %d pumps" % (got, pumps[0] if pumps else 0), "0 Terminal: line 1|0 Terminal: line 2|0 Terminal: line 3 @3,0 11x86 | 3 pumps")
        board(s, STLINK + ', "debug": "pyocd", "rtt": { "port": %d, "channels": [0, 1] }' % p)
        t.check(
            "pyOCD there: a server for each channel the board lists",
            farrun("command:Open the board's RTT;rttwait:RTT 1: open;rttwait:kept 51;rttwait:kept 60;rttdump", path=s.path),
            "RTT 0: open rtt 0 port %d of fw kept 60 gaps 0 opens 1 | RTT 1: open rtt 1 port %d of fw kept 51 gaps 0 opens 1" % (p, p + 1),
        )
        farrun("command:Open the board's RTT;rttwait:RTT 1: open", path=s.path)
        got = re.sub(r"@/there/.cache/blit/rtt/[0-9]+-fw.yaml", "~/.cache/blit/rtt/PID-fw.yaml", s.logged("^pyocd"))
        t.check("its config written there, in the agent's cache", got, "pyocd gdbserver -t stm32f411ceux -u 004D00283133510F37363734 -M attach --persist --config ~/.cache/blit/rtt/PID-fw.yaml")
        # (A machine without the tools: a login there whose PATH has none of them.)
        none = without(t, t.path("none"), "openocd", "openocd-esp32", "probe-rs", "pyocd", "JLinkGDBServerCLExe", "JLinkGDBServer")
        login(none)
        board(s, STLINK + ', "debug": "openocd", "rtt": true')
        got = farrun("command:Open the board's RTT;rttwait:driver fw;messagewait:openocd is not installed on box;rttdump", lines=20)
        t.check("no OpenOCD there: said, naming that machine", said(got, "blit: openocd is not installed on "), "blit: openocd is not installed on box")
        board(s, JLINK + ', "rtt": { "port": %d }' % (BASE + 40))
        got = farrun("command:Open the board's RTT;rttwait:RTT 0 (waiting);frame;termwait:connection refused on box;termdump")
        t.check("a channel there that nothing serves: waited for, and why, through the agent", got.rsplit(" @", 1)[0], "[waiting for 127.0.0.1:%d: connection refused on box, trying again]" % (BASE + 40))
    finally:
        s.end()


# ---------------------------------------------------------------- with a debug session: what each preset is told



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


def test_presets(t):
    s = Suite(t)
    try:
        firmware(s)

        def plan(json_board):
            board(s, json_board)
            got = s.run("boardplan")
            got = re.sub(r"tcl_port [0-9]+", "tcl_port T", got)
            got = re.sub(r'@/home/[^ "]*/rtt/[0-9]+-fw', "@/CACHE/fw", got)
            got = re.sub(r' \| \{"program".*', "", got)
            got = re.sub(r"semihosting_redirect tcp [0-9]+", "semihosting_redirect tcp FREE", got, count=1)
            return usual_ports(re.sub(r"-RTTTelnetPort [0-9]+", "-RTTTelnetPort FREE", got, count=1))

        # (The last run's control block zeroed before the driver can read it.)
        fresh = " -c init -c 'catch {reset halt; mww %s 0 %d}'" % (s.rttaddr, (s.rttsize + 3) // 4)
        t.check(
            "openocd: its Tcl port open for RTT; semihosting on and to a port of its own, once attached",
            plan(STLINK + ', "debug": "openocd", "rtt": true, "semihosting": true'),
            "openocd | gdb: arm-none-eabi-gdb gdb-multiarch gdb:arm | target: | exec {openocd} -c 'gdb_port pipe' -c 'tcl_port T' -c 'telnet_port disabled' -f interface/stlink.cfg -c 'adapter serial 004D00283133510F37363734' -f target/stm32f4x.cfg -c '[target current] configure -rtos auto' -c '[target current] configure -event gdb-detach { resume }'%s | after: set remote memory-read-packet-size 4096; monitor reset halt; maintenance flush register-cache; monitor arm semihosting enable; monitor arm semihosting_redirect tcp FREE all | to main | flashed first"
            % fresh,
        )
        t.check(
            "pyocd: its RTT config, semihosting on its telnet port",
            plan(STLINK + ', "debug": "pyocd", "rtt": true, "semihosting": true'),
            "pyocd | gdb: arm-none-eabi-gdb gdb-multiarch gdb:arm | server: {pyocd} gdbserver -t stm32f411ceux -u 004D00283133510F37363734 -p 3333 -T 3334 --config @/CACHE/fw.yaml -S | target: 127.0.0.1:3333 | after: monitor reset halt; maintenance flush register-cache | to main | flashed first",
        )
        t.check(
            "jlink: its RTT telnet port, the block's address, semihosting to its telnet client",
            plan(JLINK + ', "rtt": true, "semihosting": true'),
            "jlink | gdb: arm-none-eabi-gdb gdb-multiarch gdb:arm | server: {JLinkGDBServerCLExe|JLinkGDBServer} -device STM32H743ZI -if SWD -speed 4000 -port 2331 -swoport 2332 -telnetport 2333 -select 'USB=000801234567' -singlerun -nogui -RTTTelnetPort FREE | target: 127.0.0.1:2331 | after: monitor reset; maintenance flush register-cache; monitor exec SetRTTAddr %s; monitor semihosting enable; monitor semihosting IOClient 1 | to main | flashed first"
            % s.rttaddr,
        )
        t.check("an ST-LINK board names no preset: probe-rs", plan(STLINK).split(" |")[0], "probe-rs")
        t.check(
            "an ST-LINK board with RTT on, no preset named: openocd, which serves RTT beside gdb",
            re.sub(r" \| after:.*", "", plan(STLINK + ', "rtt": true')),
            "openocd | gdb: arm-none-eabi-gdb gdb-multiarch gdb:arm | target: | exec {openocd} -c 'gdb_port pipe' -c 'tcl_port T' -c 'telnet_port disabled' -f interface/stlink.cfg -c 'adapter serial 004D00283133510F37363734' -f target/stm32f4x.cfg -c '[target current] configure -rtos auto' -c '[target current] configure -event gdb-detach { resume }'" + fresh,
        )
        t.check("and with semihosting on", plan(STLINK + ', "semihosting": true').split(" |")[0], "openocd")
        board(s, STLINK + ', "debug": "probe-rs", "rtt": true')
        got = s.run("command:Attach to the running board;messagewait:probe-rs's gdb server has no RTT", path=s.path, lines=20)
        t.check(
            "probe-rs named, RTT on: its gdb server has no RTT, and why, said as the session starts",
            said(got, "blit: probe-rs's gdb server has no RTT"),
            "blit: probe-rs's gdb server has no RTT, and one probe-rs at a time has the probe: RTT opens once the session ends (\"Open the board's RTT\"), or debug through the openocd preset",
        )
    finally:
        s.end()


# ---------------------------------------------------------------- the real thing: QEMU, semihosting, defmt


def qemu(t):
    """The QEMU cases' project (q/), semi.elf built; skipped where QEMU, Arm's
    toolchain or a gdb with Python for Arm is not here."""
    s = Suite(t)
    cc = arm_cc()
    gdb = find_gdb() if cc and shutil.which("qemu-system-arm") else None
    if not cc or not gdb:
        s.end()
        t.skip("the QEMU cases need qemu-system-arm, arm-none-eabi-gcc and a gdb with Python for Arm (arm-none-eabi-gdb, gdb-multiarch or a gdb built for Arm)")
    q = t.path("q")
    os.makedirs(q + "/.blit")
    os.makedirs(q + "/src")
    shutil.copy(os.path.join(t.here, "rtt/semi.c"), q)
    shutil.copy(os.path.join(t.here, "boards/cm.ld"), q)
    if subprocess.run([cc, "-mcpu=cortex-m3", "-mthumb", "-g", "-O0", "-nostdlib", "-T", "cm.ld", "-o", "semi.elf", "semi.c"], cwd=q).returncode != 0:
        raise RuntimeError("semi.c did not build")
    t.write("q/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "semi.elf", "board": { "chip": "mps2-an385", "elf": "semi.elf", "semihosting": true, "debug": { "preset": "qemu", "gdb": "%s" } } } ] }\n' % gdb)
    s.q, s.gdb = q, gdb
    return s


def qrun(s, script, size="1600x900", lines=1, open_="semi.c", path=None):
    t = s.t
    e = {"PATH": path} if path else None
    b = t.blit(s.q + "/" + open_, size=size, env=e, cwd=s.q)
    try:
        a = b._send({"script": "workdir:%s;%s" % (s.q, script)})
        out = b.started + a.get("log", []) + a.get("out", [])
    finally:
        b.close()
    out = [re.sub(r"[0-9]{2}:[0-9]{2}:[0-9]{2}\.[0-9]{3}", "HH:MM:SS.mmm", l.replace(t.dir, "@")) for l in out]
    return tail(out, lines)


def test_qemu_semihosting(t):
    s = qemu(t)
    try:
        got = qrun(s, "key:F5;debugwait:stopped;key:F5;rttwait:kept 180;%s;frame;termdump" % TERM, size="3000x1400")
        got = re.sub(r"0x000000[0-9a-f]{2}", "PC", got.rsplit(" @", 1)[0])
        t.check(
            "QEMU: F5, the program's semihosting (SYS_WRITE0, SYS_WRITEC, SYS_WRITE to :tt) in the board's output tab, its crash decoded",
            got,
            "semihosting: hello from the board|!|written to :tt|Guru Meditation Error: Core  0 panic'ed (LoadProhibited). Exception was unhandled.|Backtrace: PC:0x20000ff0|PC: length at @/q/semi.c:20|Rebooting...",
        )
        got = qrun(s, "key:F5;debugwait:stopped;key:F5;rttwait:kept 180;problemsdump", size="3000x1200")
        t.check("and its crash decoded, a problem", re.sub(r" [0-9]+:[0-9]+ Crash", " L:C Crash", got), "button: ▶ fw | Board output 1 | file semi.c | >▸E L:C Crash at semi.c:20 in length (LoadProhibited)")
        t.check(
            "F5 again: the same tab, the next run after a line marking the gap",
            re.sub(r"QEMU UART0[^|]*\| ", "", qrun(s, "key:F5;debugwait:stopped;key:F5;rttwait:kept 180;key:shift+F5;debugwait:idle;key:F5;debugwait:stopped;key:F5;rttwait:gaps 1;rttwait:kept 360;rttdump")),  # (not the UART's tab: the semihosting one is what is checked)
            "Board output: open semihosting file of fw kept 360 gaps 1",
        )
    finally:
        s.end()


def test_qemu_defmt(t):
    s = qemu(t)
    try:
        if not s.defmt:
            t.skip("the defmt cases need defmt-print (cargo install defmt-print)")
        q = s.q
        shutil.copy(os.path.join(t.here, "rtt/defmt-qemu.elf"), q + "/fw.elf")
        shutil.copy(os.path.join(t.here, "rtt/defmt-qemu/src/main.rs"), q + "/src/")
        t.write("q/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { "chip": "mps2-an385", "elf": "fw.elf", "semihosting": { "defmt": true }, "debug": { "preset": "qemu", "gdb": "%s" } } } ] }\n' % s.gdb)
        go = "key:F5;debugwait:stopped;key:F5;rttwait:records 6;%s;frame" % TERM
        t.check(
            "defmt over semihosting, through defmt-print: the target's time, the level, the message, its place",
            qrun(s, go + ";termdump", size="2000x1400", open_="src/main.rs"),
            "0.000000 TRACE clock tree set up  ./src/main.rs:22|0.000125 DEBUG adc offset -12  ./src/main.rs:23|0.000250 INFO  motor controller ready, 3 phases  ./src/main.rs:24|0.000375 WARN  supply at 3.05 V, below 3.2  ./src/main.rs:25|0.000500 ERROR over-current on phase 2: 1840 mA  ./src/main.rs:26|0.000625 done  ./src/main.rs:27 @6,0 11x89",
        )
        t.check(
            "4: warn and up shown, none dropped; 1: all of them again",
            re.sub(r"QEMU UART0[^|]*\| ", "", qrun(s, go + ";text:4;frame;termdump;rttdump;text:1;frame;termdump", lines=3, size="2000x1400", open_="src/main.rs")),
            "0.000375 WARN  supply at 3.05 V, below 3.2  ./src/main.rs:25|0.000500 ERROR over-current on phase 2: 1840 mA  ./src/main.rs:26|0.000625 done  ./src/main.rs:27 @3,0 11x89 ~ Board output: open semihosting file of fw kept 204 gaps 0 defmt from WARN records 6 ~ 0.000000 TRACE clock tree set up  ./src/main.rs:22|0.000125 DEBUG adc offset -12  ./src/main.rs:23|0.000250 INFO  motor controller ready, 3 phases  ./src/main.rs:24|0.000375 WARN  supply at 3.05 V, below 3.2  ./src/main.rs:25|0.000500 ERROR over-current on phase 2: 1840 mA  ./src/main.rs:26|0.000625 done  ./src/main.rs:27 @6,0 11x89",
        )
        got = qrun(s, go + ";termdimdump", size="2000x1400", open_="src/main.rs")
        got = "".join(re.sub(r".*  (\./src/main\.rs:[0-9]+) \(part dim\)$", r"\1 dim", r) + "|" for r in got.split("|"))
        t.check("each line part dim: its place", got, "./src/main.rs:22 dim|./src/main.rs:23 dim|./src/main.rs:24 dim|./src/main.rs:25 dim|./src/main.rs:26 dim|./src/main.rs:27 dim|")
        got = qrun(s, go + ";termclick:./src/main.rs:26;frame;statusdump", size="2000x1400", open_="src/main.rs")
        t.check("Cmd+click on a place opens it", got.rsplit(" LF ", 1)[0], "src/main.rs | Ln 26, Col 1 Spaces: 4")
        nodefmt = without(t, t.path("nodefmt"), "defmt-print")
        for tool in ("qemu-system-arm", s.gdb):
            src = shutil.which(tool) or tool
            dst = os.path.join(nodefmt, os.path.basename(src))
            if os.path.lexists(dst):
                os.remove(dst)
            os.symlink(src, dst)
        if os.path.lexists(t.path("home/.cargo/bin/defmt-print")):
            os.remove(t.path("home/.cargo/bin/defmt-print"))
        got = qrun(s, "key:F5;debugwait:stopped;%s;frame;termdump" % TERM, size="2400x1400", open_="src/main.rs", path=nodefmt)
        t.check("no defmt-print, on the PATH or in ~/.cargo/bin: said in the tab, and how to have it", got.rsplit(" @", 1)[0], "[defmt-print is not installed on %s (nor in ~/.cargo/bin: cargo install defmt-print)]" % t.machine)
    finally:
        s.end()

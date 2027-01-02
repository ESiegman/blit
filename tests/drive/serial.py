"""Serial monitor tabs (appserial.cpp, serialtab.cpp, serial.cpp): a
terminal tab whose program is the device on a port. The device is
tests/fake-serial.py, a pseudo-terminal linked where a USB serial port's
node would be, in a folder of its own (BLIT_USB_DEV), its USB device a
Pico in a stand-in sysfs (BLIT_USB_ROOT, as tests/drive/probes.py has it): what
it sends shown (LF alone a new line), typing and Return sent to it (CR,
LF or CR LF), Cmd+F passing nothing through, host times per line, hex of
the same bytes, the port gone and found again by its serial number at
another path with a line marking the gap, let go of around a flash, the
picker, the board's monitor in one step, speed and framing, a log, a file
sent, DTR and RTS (a pseudo-terminal has neither: said), a port in use;
crash dumps the board prints decoded in place (with the ELF of the run
configuration whose board's port it is) and its crashes in Problems.
"""

import hashlib
import glob
import os
import re
import shutil
import signal
import struct
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

REAL_HOME = os.environ.get("BLIT_TEST_REAL_HOME") or os.environ.get("HOME", "")  # (where Arm's toolchain may be: the crash dumps' firmware)
INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
# The editor's keys over a terminal: Cmd's on a Mac; elsewhere Ctrl alone is the
# program's (the board's), clearing is Ctrl+Shift+K, and Find is a command.
if sys.platform == "darwin":
    FIND, CLEAR = "key:cmd+f", "cmd+k"
else:
    FIND, CLEAR = "command:Find in this file", "ctrl+shift+k"


class Device:
    """The device: a Pico running the SDK's USB serial (2e8a:000a), serial
    number FAKE0001, its port ttyACM9; started afresh for each run."""

    def __init__(self, t):
        self.t = t
        self.dev, self.usb, self.ctl, self.heard_at = t.path("dev"), t.path("usb"), t.path("ctl"), t.path("heard")
        self.iface = self.usb + "/1-3:1.0"
        self.port = self.dev + "/ttyACM9"
        self.proc = None

    def start(self):
        self.stop()
        for p in (self.dev, self.usb):
            shutil.rmtree(p, ignore_errors=True)
        for p in [self.ctl, self.heard_at] + glob.glob(self.t.path("try*")):
            if os.path.exists(p):
                os.remove(p)
        os.makedirs(self.dev)
        os.makedirs(self.iface)
        os.makedirs(self.t.path("proj"), exist_ok=True)
        os.mkfifo(self.ctl)
        for k, v in (("idVendor", "2e8a"), ("idProduct", "000a"), ("bDeviceClass", "00"), ("manufacturer", "Raspberry Pi"), ("product", "Pico"), ("serial", "FAKE0001")):
            self.t.write(self.usb + "/1-3/" + k, v + "\n")
        self.t.write(self.iface + "/bInterfaceNumber", "00\n")
        self.t.write(self.iface + "/interface", "Board CDC\n")
        self.proc = subprocess.Popen([sys.executable, os.path.join(self.t.here, "fake-serial.py"), self.dev, "ttyACM9", self.heard_at, self.ctl, self.iface])
        drive.wait_for(lambda: os.path.lexists(self.port))

    def stop(self):
        if self.proc:
            self.proc.send_signal(signal.SIGTERM)
            self.proc.wait()
            self.proc = None

    def tell(self, words):
        """WORDS told to the device (a line to its fifo); a tryopen's answer waited for."""
        with open(self.ctl, "w") as f:
            f.write(words + "\n")
        if words.startswith("tryopen "):
            path = words.split(" ", 1)[1]
            drive.wait_for(lambda: os.path.exists(path) and os.path.getsize(path) > 0)

    def heard(self, want=None):
        """What the device has been sent, a byte a word (od -c's way: \\r, 001);
        with want, once it has been sent as many bytes as that has words."""

        def now():
            if not os.path.exists(self.heard_at):
                return ""
            out = subprocess.run(["od", "-An", "-c", self.heard_at], capture_output=True, text=True).stdout
            return " ".join(out.split())

        if want is not None:
            drive.wait_for(lambda: len(now().split()) >= len(want.split()))
        return now()


def tried(t, *names):
    """What the device's tryopens said, each file's lines joined by spaces."""
    out = ""
    for n in names:
        try:
            with open(t.path(n)) as f:
                out += f.read().replace("\n", " ")
        except OSError:
            pass
    return out


def clean(t, lines):
    out = []
    for l in lines:
        l = l.replace(t.dir, "@")
        l = re.sub(r"[0-9]{2}:[0-9]{2}:[0-9]{2}\.[0-9]{3}", "HH:MM:SS.mmm", l)
        l = re.sub(r"[0-9.]+ (?:µs|ms|s)\b", "N s", l)
        out.append(l)
    return out


def setup(t):
    t.init(INIT)
    t.env.update({"HOME": t.path("home"), "BLIT_USB_ROOT": t.path("usb"), "BLIT_USB_DEV": t.path("dev")})
    os.makedirs(t.path("home"), exist_ok=True)
    os.makedirs(t.path("proj"), exist_ok=True)
    return Device(t)


def run(t, dev, *steps, size="1200x1400", lines=1, init=None, path=None, work=None, level=None, start=True, env=None):
    """blit with the device started afresh; the last line it printed (or
    `lines` of them, joined by " ~ "), the folder written @, times as
    HH:MM:SS.mmm and spans as N s. Each step a script, in which "fake:WORDS"
    tells the device WORDS, or a function run between. (init, path, work
    and level: init.lua and PATH of one run, the folder it works in, and the
    level the agent there is taken to have; env: more of its environment.)"""
    if start:
        dev.start()
    env = {"BLIT_AGENT_LEVEL": level or "", **(env or {})}
    if init:
        env["BLIT_INIT"] = init
    if path:
        env["PATH"] = path
    b = t.blit(size=size, env=env)
    out = list(b.started)
    try:
        first = True
        for s in steps:
            if callable(s):
                s()
                continue
            if first:
                s = "workdir:%s;frame;%s" % (work or t.path("proj"), s)
                first = False
            part = []
            for verb in s.split(";") + [None]:
                if verb is not None and not verb.startswith("fake:"):
                    part.append(verb)
                    continue
                if part:
                    a = b._send({"script": ";".join(part)})
                    if "error" in a:
                        raise RuntimeError(a["error"])
                    out += a.get("log", []) + a.get("out", [])
                    part = []
                if verb is not None:
                    dev.tell(verb[len("fake:"):])
    finally:
        b.close()
    out = clean(t, out)
    return " ~ ".join(out[-lines:]) if out else ""


def opened(dev):
    return "serial:%s;frame;serialstate:open" % dev.port


# ---------------------------------------------------------------- what comes, and what goes


def test_what_comes_and_goes(t):
    dev = setup(t)
    o = opened(dev)
    try:
        t.check("the device's lines on the tab", run(t, dev, o + ";fake:ticks 3;termwait:tick 3;termdump"), "tick 1|tick 2|tick 3 @3,0 11x74")
        t.check("the tab names the port and its speed", run(t, dev, o + ";tabsdump"), "ttyACM9 115200")
        t.check("LF alone is a new line, as CR LF is", run(t, dev, o + ";fake:say boot\\nok\\r\\nend\\n;termwait:end;termdump"), "boot|ok|end @3,0 11x74")
        t.check("CR alone goes back along the line (a count written over itself)", run(t, dev, o + ";fake:say working 50%\\rworking 100%\\r\\n;termwait:100%;termdump"), "working 100% @1,0 11x74")
        run(t, dev, o + ";text:ab;key:Return")
        t.check("typing goes to the board, Return as CR", dev.heard("a b \\r"), "a b \\r")
        run(t, dev, o + ";command:Change what Return sends to the port…;finddump;text:CR LF;key:Return;text:c;key:Return;command:Change what Return sends to the port…;text:LF;key:Return;key:Return")
        t.check("Return as CR LF, then LF, chosen for the tab", dev.heard("c \\r \\n \\n"), "c \\r \\n \\n")
        lf = t.write("init-lf.lua", INIT + 'blit.opt.serial.line_end = "lf"\nblit.opt.serial.baud = 9600\n')
        title = run(t, dev, o + ";key:Return;tabsdump", init=lf)
        t.check("serial.line_end and serial.baud in init.lua: what a new tab starts with", dev.heard("\\n") + " " + title, "\\n ttyACM9 9600")
        run(t, dev, o + ";%s;text:secret;key:Escape;text:x" % FIND)
        t.check("Cmd+F over the tab: what is typed in the box never reaches the board", dev.heard("x"), "x")
        t.write("proj/image.bin", b"firmware\r\n\x01\x02")
        run(t, dev, o + ";command:Send a file to the serial port…;text:image.bin;key:Return")
        t.check("Send a file: its bytes, raw", dev.heard("f i r m w a r e \\r \\n 001 002"), "f i r m w a r e \\r \\n 001 002")
        t.write("proj/cmds.txt", "led on\nver\n\nbye\n")
        lines = o + ";open:%s;frame;" % t.path("proj/cmds.txt")
        send_lines = "command:Send the lines to the serial port;"
        run(t, dev, lines + send_lines + send_lines)
        t.check("Send the lines: the cursor's, then the next, each with Return's ending", dev.heard("l e d o n \\r v e r \\r"), "l e d o n \\r v e r \\r")
        said = run(t, dev, lines + "text:ggVG;" + send_lines + "toastdump", init=t.write("init-crlf.lua", INIT + 'blit.opt.serial.line_end = "crlf"\n'))
        t.check("the selection: every line of it", dev.heard("l e d o n \\r \\n v e r \\r \\n \\r \\n b y e \\r \\n"), "l e d o n \\r \\n v e r \\r \\n \\r \\n b y e \\r \\n")
        t.check("and said", "Sent 4 lines to ttyACM9" in said or said, True)
        # A port slower than the file: what is typed goes before the rest of
        # it, whole and in place, and the rest can be given up.
        size = 300000
        t.write("proj/big.bin", b"F" * size)
        send = o + ";command:Send a file to the serial port…;text:big.bin;key:Return;"
        sent = lambda: open(dev.heard_at, "rb").read() if os.path.exists(dev.heard_at) else b""
        run(t, dev, send.replace(o + ";", o + ";fake:deaf;") + "text:X;fake:hear", lambda: drive.wait_for(lambda: len(sent()) > size))
        got = sent()
        t.check("a key typed while a file is sent goes before the rest of it", (len(got), got.count(b"F"), 0 <= got.find(b"X") < size // 2), (size + 1, size, True))
        said = run(t, dev, send.replace(o + ";", o + ";fake:deaf;") + "command:Stop sending the file to the serial port;toastdump;text:Y;fake:hear", lambda: drive.wait_for(lambda: b"Y" in sent()), lines=1)
        got = sent()
        t.check("stopped: the rest is not sent, and the port goes on", (len(got) < size // 2, got.endswith(b"Y"), "Stopped sending the file: " in said, "%d bytes of it not sent" % (size - len(got) + 1) in said), (True, True, True, True))
        t.check("with none being sent: said", "No file is being sent to the port" in run(t, dev, o + ";command:Stop sending the file to the serial port;toastdump"), True)
        run(t, dev, o + ";fake:say \\e[6n", lambda: dev.heard("033 [ 1 ; 1 R"))  # (answered while blit runs: told to quit first, it may never read it)
        t.check("the Term's answers go back to the device (where the cursor is: ESP-IDF's console asks)", dev.heard("033 [ 1 ; 1 R"), "033 [ 1 ; 1 R")
    finally:
        dev.stop()


def test_a_file_by_lines(t):
    # "Send a file to the serial port a line at a time...": each line ended as
    # Return is, whatever ends it in the file, after a wait or once the
    # device shows its prompt again.
    dev = setup(t)
    t.write("proj/cmds.txt", b"led on\r\nver\n\nbye")
    by_lines = "command:Send a file to the serial port a line at a time\u2026;text:cmds.txt;key:Return;key:ctrl+u;text:%s;key:Return"
    o = opened(dev)
    sent = lambda: open(dev.heard_at, "rb").read() if os.path.exists(dev.heard_at) else b""
    until = lambda what: lambda: drive.wait_for(lambda: sent() == what)
    try:
        run(t, dev, o + ";" + by_lines % "20 ms", until(b"led on\rver\r\rbye\r"))
        t.check("a wait after each: every line, each with Return's ending", sent(), b"led on\rver\r\rbye\r")
        times = []

        def timed():
            drive.wait_for(lambda: b"led on\r" in sent())
            times.append(time.monotonic())
            drive.wait_for(lambda: b"bye\r" in sent())
            times.append(time.monotonic())

        run(t, dev, o + ";" + by_lines % "0.3 s", timed)
        t.check("three waits of 0.3 s between four lines", times[1] - times[0] > 0.8, True)
        # A prompt: no line but the first until it is back; what is typed
        # meanwhile goes at once; the echo of a line with it in its middle is
        # no prompt.
        crlf = t.write("init-crlf.lua", INIT + 'blit.opt.serial.line_end = "crlf"\n')
        got = []
        said = run(t, dev, o + ";" + by_lines % "$", until(b"led on\r\n"), "text:x;fake:say led $ on\\r\\n;termwait:led $ on", lambda: got.append(sent()),
                   "fake:say uart:~$", until(b"led on\r\nxver\r\n"), "fake:say uart:~$", until(b"led on\r\nxver\r\n\r\n"), "fake:say uart:~$",
                   until(b"led on\r\nxver\r\n\r\nbye\r\n"), "messagewait:Sent cmds.txt: 4 lines;toastdump", init=crlf, lines=3)
        t.check("until its prompt is back: the first line alone, and what is typed", got, [b"led on\r\nx"])
        t.check("then each line at a prompt of its own", sent(), b"led on\r\nxver\r\n\r\nbye\r\n")
        t.check("its end said", "Sent cmds.txt: 4 lines" in said or said, True)
        # Given up while it waits; and one at a time.
        said = run(t, dev, o + ";" + by_lines % "$" + ";" + by_lines % "$" + ";toastdump;command:Stop sending the file to the serial port;toastdump;fake:say uart:~$;termwait:uart;text:Y", until(b"led on\rY"), lines=30)
        t.check("a second one meanwhile: said", "A file is being sent to the port already" in said or said, True)
        t.check("stopped: what is left of it said, and none of it sent at the next prompt", ("Stopped sending the file: 8 bytes of it not sent" in said or said, sent()), (True, b"led on\rY"))
        t.write("proj/cmds.txt", b"a\0b\n")
        said = run(t, dev, o + ";command:Send a file to the serial port a line at a time\u2026;text:cmds.txt;key:Return;toastdump", lines=30)
        t.check("a file that is no text: said", "cmds.txt is not a text file" in said or said, True)
    finally:
        dev.stop()


def test_broadcast_from_a_script(t):
    # What a script types in a shell whose typing goes to the port's tab too
    # reaches the board only once hardware is armed for scripts.
    dev = setup(t)
    on = "command:Broadcast typing to this terminal (on or off)"
    both = opened(dev) + ";" + on + ";term;frame;" + on
    try:
        out = run(t, dev, both + ";lua:blit.feed('q');text:x", lines=9)
        t.check("not armed: only what the user types there", dev.heard("x"), "x")
        t.check("said", "A script tried to type into a serial port: hardware is not armed for scripts" in out, True)
        run(t, dev, both + ";command:Arm hardware for scripts;lua:blit.feed('q');text:x")
        t.check("armed: that too", dev.heard("q x"), "q x")
    finally:
        dev.stop()


# ---------------------------------------------------------------- times and hex


def test_times_and_hex(t):
    dev = setup(t)
    o = opened(dev)
    times, hexes = "command:Show or hide the serial port's times", "command:Show the serial port's bytes as hex, or as text"
    try:
        t.check("host times before each line, taken as the lines came", run(t, dev, o + ";fake:ticks 2;termwait:tick 2;%s;frame;termdump" % times), "HH:MM:SS.mmm tick 1|HH:MM:SS.mmm tick 2 @2,0 11x74")
        t.check("and hidden again", run(t, dev, o + ";fake:ticks 2;termwait:tick 2;%s;%s;frame;termdump" % (times, times)), "tick 1|tick 2 @2,0 11x74")
        t.check(
            "hex of the same bytes (8 a row in a tab too narrow for 16), each line's LF ending its row",
            run(t, dev, o + ";fake:ticks 2;termwait:tick 2;%s;frame;termdump" % hexes),
            "00000000  74 69 63 6b 20 31 0d 0a  tick 1..|00000008  74 69 63 6b 20 32 0d 0a  tick 2.. @2,0 11x74",
        )
        t.check(
            "16 a row where there is room, what is not printable a dot",
            run(t, dev, o + ";fake:say 0123456789abcdefXYZ\\001\\n;termwait:XYZ;%s;frame;termdump" % hexes, size="1400x1400"),
            "00000000  30 31 32 33 34 35 36 37  38 39 61 62 63 64 65 66  0123456789abcdef|00000010  58 59 5a 01 0a                                    XYZ.. @2,0 11x86",
        )
        t.check("hex with times, as more comes", run(t, dev, o + ";%s;fake:ticks 1;termwait:tick 1;%s;frame;termdump" % (hexes, times)), "HH:MM:SS.mmm 00000000  74 69 63 6b 20 31 0d 0a  tick 1.. @1,0 11x74")
        t.check("Cmd+K: what came goes (the board is sent nothing)", run(t, dev, o + ";fake:ticks 2;termwait:tick 2;key:%s;fake:say after\\n;termwait:after;termdump" % CLEAR), "after @1,0 11x74")
    finally:
        dev.stop()


# ---------------------------------------------------------------- the port going and coming back


def test_the_port_going_and_coming_back(t):
    dev = setup(t)
    o = opened(dev)
    gone = ";fake:ticks 2;termwait:tick 2;fake:hangup;serialstate:gone"
    try:
        t.check(
            "hung up: the tab stays, waiting for the same serial number",
            run(t, dev, o + gone + ";termwait:waiting for FAKE0001;termdump"),
            "tick 1|tick 2|[gone at HH:MM:SS.mmm (hung up); waiting for FAKE0001] @2,54 11x74",
        )
        t.check("and says so in its name", run(t, dev, o + gone + ";tabsdump"), "ttyACM9 115200 (gone)")
        t.check(
            "back at another path with the same serial number: opened again, one line marking the gap",
            run(t, dev, o + gone + ";fake:back ttyACM10;serialstate:open;fake:ticks 1;termlast:tick 1;termdump"),
            "tick 1|tick 2|[gone from HH:MM:SS.mmm to HH:MM:SS.mmm, N s (hung up)]|tick 1 @4,0 11x74",
        )
        t.check("its name follows it", run(t, dev, o + gone + ";fake:back ttyACM10;serialstate:open;tabsdump"), "ttyACM10 115200")
        t.check(
            "drawn again from what is kept: the gap's line with it",
            run(t, dev, o + ";fake:ticks 1;termwait:tick 1;fake:hangup;serialstate:gone;fake:back ttyACM10;serialstate:open;command:Show or hide the serial port's times;frame;termdump"),
            "HH:MM:SS.mmm tick 1|[gone from HH:MM:SS.mmm to HH:MM:SS.mmm, N s (hung up)] @2,0 11x74",
        )
        t.check("a port that is not there: waited for", run(t, dev, "serial:%s/ttyACM5;frame;termwait:[waiting for ttyACM5];termdump" % dev.dev), "[waiting for ttyACM5] @0,21 11x74")
        t.check(
            "one that was not there at first: known by its serial number all the same, once it is, and found by it at another path",
            run(t, dev, "serial:%s/ttyACM5;frame;termwait:[waiting for ttyACM5];fake:hangup;fake:back ttyACM5;serialstate:open;fake:hangup;serialstate:gone;fake:back ttyACM7;serialstate:open;tabsdump" % dev.dev),
            "ttyACM7 115200",
        )
        t.check("a port another program has: said, and tried again", run(t, dev, o + ";serial:%s;frame;termwait:is in use by another program;termdump" % dev.port), "[ttyACM9 is in use by another program, trying again] @0,52 11x74")
    finally:
        dev.stop()


# ---------------------------------------------------------------- around flashing


def elf(path):
    """A 32-bit ARM ELF with one segment to load, as tests/drive/flash.py makes it."""
    eh = struct.pack("<4sBBB9xHHIIIIIHHHHHH", b"\x7fELF", 1, 1, 1, 2, 40, 1, 0x08000000, 52, 0, 0, 52, 32, 1, 40, 0, 0)
    ph = struct.pack("<8I", 1, 84, 0x08000000, 0x08000000, 256, 256, 5, 4)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(eh + ph + b"A" * 256)


def flash_board(t, dev, debug=False):
    """A board to flash: its ELF, its tool (probe-rs, a stand-in that opens
    the port as esptool would, while the tab is open), its run configuration."""
    elf(t.path("proj/build/fw.elf"))
    t.write(
        "bin/probe-rs",
        "#!/bin/sh\nprintf 'tryopen %s\\n' >\"%s\"\nfor _ in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do [ -s \"%s\" ] && break; sleep 0.1; done\necho flashed\n"
        % (t.path("try-flash"), dev.ctl, t.path("try-flash")),
        0o755,
    )
    extra = ', "debug": {"gdb": "no-such-gdb"}' if debug else ""
    t.write(
        "proj/.blit/run.json",
        '{"configurations": [{"name": "fw", "program": "build/fw.elf", "board": {"probe": {"kind": "stlink", "serial": "FAKE0001", "usb": "0483:374e"}, "chip": "STM32F411CEUx", "elf": "build/fw.elf", "serial": {"port": "%s", "baud": 230400}%s}}]}\n'
        % (dev.port, extra),
    )
    return t.path("bin") + os.pathsep + t.env["PATH"]


def test_around_flashing(t):
    dev = setup(t)
    o = opened(dev)
    try:
        got = run(t, dev, o + ";fake:tryopen %s;serialrelease:FAKE0001;serialstate:released;fake:tryopen %s;serialreclaim;serialstate:open;termdump" % (t.path("try1"), t.path("try2")))
        t.check("let go of by serial number for a flash tool, and given back", tried(t, "try1", "try2") + got, "busy opened [released for flashing from HH:MM:SS.mmm to HH:MM:SS.mmm, N s] @1,0 11x74")
        t.check("or by its port", run(t, dev, o + ";serialrelease:%s;serialstate:released;tabsdump" % dev.port), "ttyACM9 115200 (released)")
        # (A release is done by the time it returns: nothing to wait for.)
        t.check("another board's flash leaves it alone", run(t, dev, o + ";serialrelease:OTHER0002;settle;serialdump"), "ttyACM9 115200: open ttyACM9 115200 8N1 return CR dtr on rts on serial FAKE0001 kept 0 gaps 0")
        # A real flash: the board's tool (probe-rs, a stand-in) opens the port as
        # esptool would, while the tab is open.
        path = flash_board(t, dev)
        got = run(t, dev, "command:Open the board's serial monitor;serialstate:open;command:Flash the board;flashwait;buildwait;command:Open the board's serial monitor;serialstate:open;frame;termdump", path=path)
        t.check("Flash the board: the tool can open the port, the tab has it back after", tried(t, "try-flash") + got, "opened [released for flashing from HH:MM:SS.mmm to HH:MM:SS.mmm, N s] @1,0 11x74")
        # Flashed again, the chip read first (what blit wrote last is not what
        # it holds, says the stand-in): the port is let go of before that, and
        # the flash begun again from there used what it had freed (blit crashed
        # on an STM32H743). glibc writes over what is freed here.
        freed = {"GLIBC_TUNABLES": "glibc.malloc.perturb=85:glibc.malloc.tcache_count=0"}
        twice = "command:Flash the board;flashwait;buildwait;"
        got = run(t, dev, "command:Open the board's serial monitor;serialstate:open;" + twice + twice + "serialstate:open;progressdump", path=path, env=freed)
        t.check("flashed twice with the monitor open", "all of it written: the chip no longer held what blit flashed last" in got, True)
        # F5 on the board flashes it the same way, and the tab has its port back
        # before the debugger starts (here one that is not installed, so that no
        # gdb server is needed: the session ends at once, saying so). (The Debug
        # tab takes the side panel: the window wide enough for the line.)
        path = flash_board(t, dev, debug=True)
        got = run(t, dev, "command:Open the board's serial monitor;serialstate:open;command:Start or continue debugging;debugwait:idle;serialstate:open;command:Open the board's serial monitor;serialstate:open;frame;termdump", path=path, size="2400x1400")
        t.check("F5 on the board: flashed with the port let go of, the tab has it back as the debugger starts", tried(t, "try-flash") + got.rsplit(" @", 1)[0], "opened [released for flashing from HH:MM:SS.mmm to HH:MM:SS.mmm, N s]")
        got = run(t, dev, "command:Open the board's serial monitor;serialstate:open;command:Start or continue debugging;debugwait:idle;debugdump", path=path)
        t.check("(and the debugger's own word)", got, "idle error: no-such-gdb is not installed on %s" % t.machine)
    finally:
        dev.stop()


# ---------------------------------------------------------------- opening one


def test_opening_one(t):
    dev = setup(t)
    o = opened(dev)
    flash_board(t, dev, debug=True)  # (the board the cases before left)
    pick = "pick [] 1 : >ttyACM9  Pico SDK USB serial (RP2040) (Pico)  FAKE0001"
    try:
        t.check("the picker: each USB device's ports, named as the probe picker names them", run(t, dev, "command:Open a serial port…;serialwait;finddump"), pick)
        t.check(
            "chosen: its tab, found by its serial number",
            run(t, dev, "command:Open a serial port…;serialwait;key:Return;serialstate:open;fake:ticks 1;termwait:tick 1;serialdump"),
            "ttyACM9 115200: open ttyACM9 115200 8N1 return CR dtr on rts on serial FAKE0001 kept 8 gaps 0 || ttyACM9  Pico SDK USB serial (RP2040) (Pico)  FAKE0001",
        )
        t.check("a port open in a tab says so", run(t, dev, o + ";command:Open a serial port…;serialwait;finddump"), "pick [] 1 : >ttyACM9  Pico SDK USB serial (RP2040) (Pico)  FAKE0001  (open)")
        t.check("a path typed", run(t, dev, "command:Open a serial port…;serialwait;text:%s;key:Return;serialstate:open;tabsdump" % dev.port), "ttyACM9 115200")
        t.check("the board's monitor in one step: its port, at its speed", run(t, dev, "command:Open the board's serial monitor;serialstate:open;tabsdump"), "ttyACM9 230400")
        t.check(
            "and again: the same tab",
            run(t, dev, "command:Open the board's serial monitor;serialstate:open;command:Open the board's serial monitor;settle;serialdump"),
            "ttyACM9 230400: open ttyACM9 230400 8N1 return CR dtr on rts on serial FAKE0001 kept 0 gaps 0",
        )
        os.remove(t.path("proj/.blit/run.json"))
        got = run(t, dev, "command:Open the board's serial monitor;frame;serialdock:?")
        t.check("no board: the port and speed picker docked instead", re.sub(r"\d+ ports", "N ports", got).replace(", looking", ""), "serial dock: N ports, 115200")
        # The mouse over it: the part under it is drawn lit, in the frame that follows and those after.
        at = ";".join("mouse:%d,%d;frame;frame;serialdock:?" % (x, y) for y in range(470, 680, 8) for x in range(250, 600, 12))
        got = run(t, dev, "serialdock;serialwait;frame;" + at, lines=2000)
        parts = {p for p in re.findall(r"lit: ([^~]+?)(?: ~|$)", got)}
        t.check("what is under the mouse is lit", [p for p in ("speed 9600", "speed 230400", "a path") if p not in parts], [])
    finally:
        dev.stop()


def test_two_ports_of_one_device(t):
    """An FT2232's two ports have one serial number: with the first open, the
    second is not said to be, and choosing it opens it."""
    dev = setup(t)
    two = {}

    def second():
        iface = dev.usb + "/1-3:1.2"
        os.makedirs(iface)
        t.write(iface + "/bInterfaceNumber", "02\n")
        t.write(iface + "/interface", "Second\n")
        if os.path.exists(t.path("ctl2")):
            os.remove(t.path("ctl2"))
        os.mkfifo(t.path("ctl2"))
        two["proc"] = subprocess.Popen([sys.executable, os.path.join(t.here, "fake-serial.py"), dev.dev, "ttyACM7", t.path("heard2"), t.path("ctl2"), iface])
        drive.wait_for(lambda: os.path.lexists(dev.dev + "/ttyACM7"))

    try:
        got = run(t, dev, "frame", second, "command:Open a serial port…;serialwait;text:ttyACM9;key:Return;serialstate:open;command:Open a serial port…;serialwait;finddump;text:ttyACM7;finddump;key:Return;serialstate:open;tabsdump;command:Open a serial port…;serialwait;text:ttyACM7;key:Return;settle;tabsdump", lines=4).split(" ~ ")
        t.check("one open: the other is not", [("ttyACM9" in p, p.count("(open)")) for p in re.split(r"(?=ttyACM)", got[0]) if p.startswith("ttyACM")], [(False, 0), (True, 1)] if got[0].index("ttyACM7") < got[0].index("ttyACM9") else [(True, 1), (False, 0)])
        t.check("chosen: a tab of its own, and that one again", ["ttyACM7" in g and "ttyACM9" in g for g in got[2:]], [True, True])
        t.check("one of each", [g.count("ttyACM7 ") for g in got[2:]], [1, 1])
    finally:
        if two:
            two["proc"].terminate()
            two["proc"].wait()
        dev.stop()


# ---------------------------------------------------------------- the port's settings and lines


def test_settings_and_lines(t):
    # (What is asked of the port's lines and speed done, and said: settle,
    # which waits for a serial tab's line changes, each at its time.)
    dev = setup(t)
    o = opened(dev)

    def truncated(name, size):
        t.write(name, "")
        os.truncate(t.path(name), size)

    try:
        t.check("speeds and framings to choose from, what the tab has now first", run(t, dev, o + ";command:Change the port's speed and framing…;finddump"), "pick [] 30 : >115200 8N1  (now) 300 1200 2400 4800 9600")
        t.check("a speed and framing typed", run(t, dev, o + ";command:Change the port's speed and framing…;text:57600 8E1;key:Return;settle;tabsdump"), "ttyACM9 57600 8E1")
        t.check(
            "a speed termios has no name for (ESP8266's boot ROM's; a Mac's pseudo-terminal refuses it, and so keeps what it had)",
            run(t, dev, o + ";command:Change the port's speed and framing…;text:74880 8E1;key:Return;settle;tabsdump"),
            "ttyACM9 115200" if sys.platform == "darwin" else "ttyACM9 74880 8E1",
        )
        t.check("not a speed: said", run(t, dev, o + ";command:Change the port's speed and framing…;text:fast;key:Return;finddump"), "pick [fast] (Not a speed or a framing: fast) 0 :")
        t.check(
            "ESP32's reset: both off, RTS on with DTR off, then RTS off (a pseudo-terminal has no such lines: said)",
            run(t, dev, o + ";command:Reset the board through DTR/RTS (ESP32);settle;serialdump"),
            "ttyACM9 115200: open ttyACM9 115200 8N1 return CR dtr off rts off serial FAKE0001 kept 0 gaps 0 | dtr off rts off (failed) | rts on (failed) | rts off (failed)",
        )
        t.check("no part of a file too big to be sent is",
                (truncated("proj/big.bin", (64 << 20) + 1), "big.bin: the file is too big (over 64 MB)" in run(t, dev, o + ";command:Send a file to the serial port…;text:big.bin;key:Return;finddump"), dev.heard())[1:],
                (True, ""))
        t.check(
            "Arduino's: both off, then on",
            run(t, dev, o + ";command:Reset the board through DTR (Arduino);settle;serialdump"),
            "ttyACM9 115200: open ttyACM9 115200 8N1 return CR dtr on rts on serial FAKE0001 kept 0 gaps 0 | dtr off rts off (failed) | dtr on rts on (failed)",
        )
        t.check("a line that cannot be set: said", run(t, dev, o + ";command:Turn the port's DTR on or off;settle;serialstate:open"), "blit: Cannot set DTR and RTS on ttyACM9: Inappropriate ioctl for device")
    finally:
        dev.stop()


# ---------------------------------------------------------------- a log


def test_a_log(t):
    dev = setup(t)
    o = opened(dev)
    try:
        got = run(t, dev, o + ";command:Log the serial port to a file…;key:ctrl+u;text:%s;key:Return;fake:ticks 2;termwait:tick 2;fake:hangup;serialstate:gone;command:Stop logging the serial port" % t.path("board.log"))
        with open(t.path("board.log"), newline="") as f:
            log = f.read()
        log = re.sub(r"[0-9]{4}-[0-9]{2}-[0-9]{2} [0-9]{2}:[0-9]{2}:[0-9]{2}\.[0-9]{3}", "DATE TIME", log)
        log = re.sub(r"[0-9]{2}:[0-9]{2}:[0-9]{2}\.[0-9]{3}", "HH:MM:SS.mmm", log).replace("\r", "<").replace("\n", "|")
        t.check("a log: each line after its date and time, the gap's line too", log + got, "DATE TIME tick 1<|DATE TIME tick 2<|DATE TIME [gone at HH:MM:SS.mmm (hung up)]|blit: Logged to @/board.log")
    finally:
        dev.stop()


def test_a_raw_log(t):
    # The device's own bytes, and nothing else: no dates, no line for a gap.
    dev = setup(t)
    o = opened(dev)
    try:
        got = run(t, dev, o + ";command:Log the serial port's raw bytes to a file…;key:ctrl+u;text:%s;key:Return;fake:ticks 2;termwait:tick 2;fake:hangup;serialstate:gone;serialdump;command:Stop logging the serial port" % t.path("board.bin"), lines=2)
        with open(t.path("board.bin"), "rb") as f:
            log = f.read()
        t.check("a log of the bytes alone", (log, "raw log board.bin" in got, got.split(" ~ ")[-1]), (b"tick 1\r\ntick 2\r\n", True, "blit: Logged to @/board.bin"))
    finally:
        dev.stop()


def test_a_pattern_watched_for(t):
    # A line that matches is lit and said, until it is watched for no more.
    dev = setup(t)
    o = opened(dev)
    try:
        watch, stop = "command:Watch the serial port for a pattern…;text:%s;key:Return;", "command:Stop watching the serial port for a pattern;frame;serialdump"
        got = run(t, dev, o + ";" + watch % "tick [24]" + "fake:ticks 3;termwait:tick 3;frame;serialdump;" + watch % "a\\(" + "finddump;" + stop, lines=5).split(" ~ ")
        t.check("said, and counted; one that is no pattern; stopped", (got[0], " watches tick [24](1) " in got[1], got[2:4], "watches" in got[4]),
                ("blit: ttyACM9 115200: tick 2", True, ["input [a\\(] (E54: Unmatched \\() 0 :", "blit: No longer watching for tick [24]"], False))
    finally:
        dev.stop()


def test_a_heap_trace(t):
    # ESP-IDF's heap_trace_dump(), as an ESP32-S3 printed it, in the serial
    # monitor: read from there, lines of the program's own after it.
    dev = setup(t)
    o = opened(dev)
    t.write("trace.txt", "====== Heap Trace: 2 records (40 capacity) ======\r\n"
            "   100 bytes (@ 0x3fcee0f4, Internal) allocated CPU 0 ccount 0x3a5bb0c0 caller 0x4200a1c2\r\n"
            "   132 bytes (@ 0x3fcee15c, Internal) allocated CPU 0 ccount 0x3a5bb9d8 caller 0x4200a1c2\r\n"
            "====== Heap Trace Summary ======\r\nMode: Heap Trace Leaks\r\n232 bytes 'leaked' in trace (2 allocations)\r\n"
            "records: 2 (40 capacity, 3 high water mark)\r\ntotal allocations: 3\r\ntotal frees: 1\r\n================================\r\n")
    try:
        got = " / ".join(run(t, dev, o + ";fake:file %s;fake:ticks 2;termwait:tick 2;command:Show the heap trace (ESP-IDF);frame;docdump:20" % t.path("trace.txt"), lines=30).split(" ~ "))
        t.check("the last dump heard", "2 records of 40 (Heap Trace Leaks). 232 bytes in 2 allocations not freed." in got, True)
    finally:
        dev.stop()


def crc8(data):
    c = 0
    for b in data:
        c ^= b
        for _ in range(8):
            c = ((c << 1) ^ 0x07) & 0xFF if c & 0x80 else (c << 1) & 0xFF
    return c


SERIAL_JSON = """{
  "decoders": {
    "telemetry": {"start": "AA 55", "fields": [{"name": "id", "type": "u8"}, {"name": "temp", "type": "i16le", "scale": 0.1}], "crc": "crc8"}
  },
  "macros": [
    {"name": "status", "send": "AT\\r\\n", "key": "F2"},
    {"name": "ping", "send": "hex: AA 01"},
    {"name": "heartbeat", "send": "H", "every": 100}
  ]
}
"""


def test_frames_and_macros(t):
    # .blit/serial.json's decoder: each frame found a dim line and a row
    # (noise before one skipped, one with a wrong CRC marked); a Lua
    # decoder's frames; the macros: by their key, from the list, and one
    # sent every 100 ms until chosen again.
    dev = setup(t)
    t.write("proj/.blit/serial.json", SERIAL_JSON)
    o = opened(dev)
    body = bytes([3, 0xD7, 0])
    good = "".join("\\x%02x" % b for b in [0xAA, 0x55] + list(body) + [crc8(body)])
    bad = "".join("\\x%02x" % b for b in [0xAA, 0x55, 4, 0x10, 0, 0])
    try:
        got = run(t, dev, o + ";command:Decode the port's frames…;key:Return;fake:say noise" + good + bad + ";embwait:frames=telemetry 2;embdump:frames")
        t.check("the frames, the second's CRC wrong", got, "emb: telemetry 2 | telemetry  id=3 temp=21.5 | telemetry  id=4 temp=1.6  (CRC wrong)")
        got = run(t, dev, o + ";command:Decode the port's frames…;key:Return;fake:say " + good + ";embwait:frames=telemetry 1;termdump")
        t.check("each a dim line after what brought it", got.split(" @")[0].split("|")[-1], "telemetry  id=3 temp=21.5")
        got = run(t, dev, o + ";command:Show or hide the terminal;frame;command:Decode the port's frames…;key:Return;fake:say " + good + ";embwait:frames=telemetry 1;embdump:frames")
        t.check("the port's tab hidden: decoded all the same", got, "emb: telemetry 1 | telemetry  id=3 temp=21.5")
        init = t.path("init-kv.lua")
        t.write(init, INIT + """blit.serial.decoder("kv", function(bytes)
  local frames, used = {}, 0
  for line, stop in bytes:gmatch("([^\\n]*)\\n()") do
    local f = {}
    for k, v in line:gmatch("(%w+)=(%S+)") do f[k] = v end
    frames[#frames + 1] = f
    used = stop - 1
  end
  return frames, used
end)
""")
        got = run(t, dev, o + ";command:Decode the port's frames…;text:kv;key:Return;fake:say a=1 b=2\\nc=3\\nd=;embwait:frames=kv 2;fake:say 4\\n;embwait:frames=kv 3;embdump:frames", init=init)
        t.check("a Lua decoder's frames (what it left given again with what comes)", got, "emb: kv 3 | kv  a=1 b=2 | kv  c=3 | kv  d=4")
        run(t, dev, o + ";key:F2;command:Send a macro to the port…;text:ping;key:Return")
        t.check("a macro by its key, and one from the list", dev.heard("A T \\r \\n 252 001"), "A T \\r \\n 252 001")
        run(t, dev, o + ";command:Send a macro to the port…;text:heartbeat;key:Return", lambda: dev.heard("H H H"), "command:Send a macro to the port…;text:heartbeat;key:Return;termdump")
        n = len(dev.heard().split())
        t.check("one sent every 100 ms, until chosen again", "%s %s" % (n >= 3, dev.heard().split()[-1]), "True H")
    finally:
        dev.stop()


def test_macros_of_one_name(t):
    # Two macros with no name that send the same: the key of the one sent
    # once does not start the one that repeats, nor the list the other way.
    dev = setup(t)
    t.write("proj/.blit/serial.json", '{"macros": [{"send": "H", "key": "F2"}, {"send": "H", "every": 60000}]}\n')
    o = opened(dev)
    try:
        got = run(t, dev, o + ";key:F2;frame;termdump")
        t.check("F2: sent once", ("sent H" in got, "H every " in got), (True, False))
        got = run(t, dev, o + ";command:Send a macro to the port…;key:Down;key:Return;frame;termdump")
        t.check("the second of the list: every minute", ("sent H" in got, "H every " in got), (False, True))
    finally:
        dev.stop()


def test_a_decoder_that_goes(t):
    # A Lua decoder gone for a while (its script read again without it), with
    # another still there: what comes meanwhile is decoded when it is back.
    dev = setup(t)
    line = """blit.serial.decoder("%s", function(bytes)
  local frames, used = {}, 0
  for line, stop in bytes:gmatch("([^\\n]*)\\n()") do frames[#frames + 1], used = { line = line }, stop - 1 end
  return frames, used
end)
"""
    init = t.write("init-lines.lua", INIT + line % "lines" + line % "other")
    o = opened(dev)
    try:
        got = run(t, dev, o + ";command:Decode the port's frames…;text:lines;key:Return;fake:say one\\ntw;embwait:frames=lines 1",
                  lambda: t.write("init-lines.lua", INIT + line % "other"), "focus;frame;fake:say o\\nthr;termwait:thr;frame;frame",
                  lambda: t.write("init-lines.lua", INIT + line % "lines" + line % "other"), "focus;frame;fake:say ee\\n;embwait:frames=lines 3;embdump:frames", init=init)
        t.check("none lost", got, "emb: lines 3 | lines  line=one | lines  line=two | lines  line=three")
    finally:
        dev.stop()


# ---------------------------------------------------------------- a port on another machine


def agents(t, also=""):
    """The pids of blit's agents there (the "other machine" is this one, in a home of its own)."""
    mark = t.path("there/.cache/blit/blit-agent")
    out = subprocess.run(["ps", "-axo", "pid=,command="], capture_output=True, text=True).stdout
    return [int(l.split(None, 1)[0]) for l in out.splitlines() if mark in l and also in l]


def kill(pids):
    for pid in pids:
        try:
            os.kill(pid, signal.SIGKILL)
        except ProcessLookupError:
            pass


def test_a_port_on_another_machine(t):
    # The port on the far machine of an ssh project: blit's agent there opens it
    # (blit-agent --serial, src/agentcore/pump.cpp), with tests/fake-ssh.sh standing in for
    # ssh (the "other machine" is this one, in a home of its own), and the same
    # device: the tab is as one here is.
    dev = setup(t)
    o = opened(dev)
    os.makedirs(t.path("there"))
    os.makedirs(t.path("run"), mode=0o700)
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there"), "BLIT_AGENT_RUN": t.path("run"), "BLIT_AGENT_IDLE": "4"})
    far = "serial:ssh://box%s;frame;serialstate:open" % dev.port
    r = "ssh://box" + t.path("proj")
    try:
        t.check("there: the device's lines on the tab", run(t, dev, far + ";fake:ticks 3;termwait:tick 3;termdump"), "tick 1|tick 2|tick 3 @3,0 11x74")
        t.check("the tab names the port, the machine and its speed", run(t, dev, far + ";tabsdump"), "ttyACM9 on box 115200")
        t.write("proj/ff.bin", b"a\xffb\r")
        run(t, dev, far + ";text:xy;key:Return;command:Send a file to the serial port…;text:ff.bin;key:Return", lambda: dev.heard("x y \\r a 377 b \\r"))  # (heard while blit still runs)
        t.check("typing and a file go to the board, a 0xFF byte as it is", dev.heard("x y \\r a 377 b \\r"), "x y \\r a 377 b \\r")
        # Line by line there: a wait after each, then at each prompt.
        t.write("proj/far.txt", b"one\ntwo\n")
        by_lines = ";command:Send a file to the serial port a line at a time\u2026;text:far.txt;key:Return;key:ctrl+u;text:%s;key:Return"
        heard = lambda: open(dev.heard_at, "rb").read() if os.path.exists(dev.heard_at) else b""
        run(t, dev, far + by_lines % "20 ms", lambda: drive.wait_for(lambda: heard().endswith(b"one\rtwo\r")))
        t.check("a file by lines there", heard()[-8:], b"one\rtwo\r")
        run(t, dev, far + by_lines % "$", lambda: drive.wait_for(lambda: heard().endswith(b"one\r")), "text:x;fake:say uart:~$", lambda: drive.wait_for(lambda: heard().endswith(b"two\r")))
        t.check("at its prompt there", heard()[-9:], b"one\rxtwo\r")
        t.check(
            "hung up there and back at another path: found by its serial number, one line marking the gap",
            run(t, dev, far + ";fake:ticks 2;termwait:tick 2;fake:hangup;serialstate:gone;fake:back ttyACM10;serialstate:open;fake:ticks 1;termlast:tick 1;termdump"),
            "tick 1|tick 2|[gone from HH:MM:SS.mmm to HH:MM:SS.mmm, N s (hung up)]|tick 1 @4,0 11x74",
        )
        t.check(
            "one that was not there at first: found there by its serial number too",
            run(t, dev, "serial:ssh://box%s/ttyACM5;frame;termwait:waiting for ttyACM5;fake:hangup;fake:back ttyACM5;serialstate:open;fake:hangup;serialstate:gone;fake:back ttyACM7;serialstate:open;tabsdump" % dev.dev),
            "ttyACM7 on box 115200",
        )
        t.check(
            "ESP32's reset, its steps timed there (a pseudo-terminal has no such lines: said)",
            run(t, dev, far + ";command:Reset the board through DTR/RTS (ESP32);settle;serialdump"),
            "ttyACM9 on box 115200: open ttyACM9 on box 115200 8N1 return CR dtr off rts off serial FAKE0001 kept 0 gaps 0 | dtr off rts off (failed) | rts on (failed) | rts off (failed)",
        )
        t.check(
            "a speed and framing there",
            run(t, dev, far + ";command:Change the port's speed and framing…;text:57600 7E1;key:Return;settle;serialdump"),
            "ttyACM9 on box 57600 7E1: open ttyACM9 on box 57600 7E1 return CR dtr on rts on serial FAKE0001 kept 0 gaps 0",
        )
        got = run(t, dev, "remotewait;" + o + ";fake:tryopen %s;serialrelease:FAKE0001;serialstate:released;fake:tryopen %s;serialreclaim;serialstate:open;termdump" % (t.path("try1"), t.path("try2")), work=r)
        t.check("an ssh project's board: let go of there for a flash tool, and given back", tried(t, "try1", "try2") + got, "busy opened [released for flashing from HH:MM:SS.mmm to HH:MM:SS.mmm, N s] @1,0 11x74")
        t.check(
            "by its port there too; another board's flash leaves it alone",
            run(t, dev, "remotewait;" + o + ";serialrelease:%s;serialstate:released;serialreclaim;serialstate:open;serialrelease:OTHER0002;settle;tabsdump" % dev.port, work=r),
            "ttyACM9 on box 115200",
        )
        t.check("a port here is not the board of a project there", run(t, dev, "remotewait;command:Open a serial port…;serialwait;key:Down;key:Return;serialstate:open;serialrelease:FAKE0001;settle;tabsdump", work=r), "ttyACM9 115200")
        t.check("nor one there the board of a project here", run(t, dev, far + ";serialrelease:FAKE0001;settle;tabsdump"), "ttyACM9 on box 115200")
        t.check(
            "the picker of an ssh project: that machine's ports first, then this one's",
            run(t, dev, "remotewait;command:Open a serial port…;serialwait;finddump", work=r),
            "pick [] 2 : >ttyACM9  Pico SDK USB serial (RP2040) (Pico)  FAKE0001  on box ttyACM9  Pico SDK USB serial (RP2040) (Pico)  FAKE0001",
        )
        t.check("chosen: opened there", run(t, dev, "remotewait;command:Open a serial port…;serialwait;key:Return;serialstate:open;fake:ticks 1;termwait:tick 1;tabsdump", work=r), "ttyACM9 on box 115200")
        t.write("proj/.blit/run.json", '{"configurations": [{"name": "fw", "program": "build/fw.elf", "board": {"probe": {"kind": "stlink", "serial": "FAKE0001", "usb": "0483:374e"}, "serial": {"port": "%s", "baud": 230400}}}]}\n' % dev.port)
        # (boarddump: once the folder's run configurations there have been read.)
        t.check("an ssh project's board monitor: its port there, at its speed", run(t, dev, "folder:%s;remotewait;frame;boarddump;command:Open the board's serial monitor;serialstate:open;tabsdump" % r), "ttyACM9 on box 230400")
        # Asked for before the folder there has been read: opened once it is, as
        # the folder's tasks come (GitHub's runner read it late, 2026-11-24).
        t.check("and asked for before the folder there is read: opened once it is", run(t, dev, "folder:%s;remotewait;command:Open the board's serial monitor;serialstate:open;tabsdump" % r), "ttyACM9 on box 230400")
        shutil.rmtree(t.path("proj/.blit"))
        # (The connection cut: the agent's attached ends killed, by their pids.)
        got = run(
            t,
            dev,
            far + ";fake:ticks 1;termwait:tick 1",
            lambda: kill(agents(t, "--attach")),
            "remotelost;fake:tryopen %s;remoteback;serialstate:open;fake:ticks 1;termlast:tick 1;termdump" % t.path("try3"),
        )
        t.check(
            "the connection cut: the port let go of there, opened again once it is back",
            tried(t, "try3") + got,
            "opened tick 1|[gone from HH:MM:SS.mmm to HH:MM:SS.mmm, N s (connection to box lost)]|tick 1 @3,0 11x74",
        )
        run(t, dev, far + ";fake:ticks 1;termwait:tick 1;quit")
        # (Once blit has quit, the port is let go of there as its connection
        # ends: tried until it is, ten seconds at most.)
        said = ""
        for _ in range(100):
            if os.path.exists(t.path("try4")):
                os.remove(t.path("try4"))
            dev.tell("tryopen %s" % t.path("try4"))
            said = tried(t, "try4").strip()
            if said == "opened":
                break
            drive.wait_for(lambda: False, 0.1)
        t.check("blit quit: the port let go of there", said, "opened")
        t.check(
            "an agent from before the pumps: said",
            run(t, dev, "serial:ssh://box%s;frame;termwait:too old to open a serial port;termdump" % dev.port, level="5"),
            "[blit's agent on box is too old to open a serial port there] @0,60 11x74",
        )
    finally:
        dev.stop()
        kill(agents(t))


# ---------------------------------------------------------------- crash dumps, decoded in place


def test_crash_dumps(t):
    # The firmware, as tests/drive/crash.py builds it from tests/elf's sources
    # (for a Cortex-M0+ with Arm's toolchain, else on Linux for this machine),
    # the project's own code in main/; its addresses: the null store (inlined
    # into pid_step), the call in motor_run, the call in main. A second build
    # of the same in other/, made after it (the newest ELF): the same
    # addresses, its frames in other/'s files.
    dev = setup(t)
    p = t.path("fw")
    gcc = shutil.which("arm-none-eabi-gcc") or next(iter(sorted(glob.glob(REAL_HOME + "/.local/opt/arm-gnu-toolchain-*/bin/arm-none-eabi-gcc"))), None)
    elftest = os.path.join(os.path.dirname(t.binary), "blit_elf_test")

    def firmware(folder, name):
        os.makedirs(folder + "/main", exist_ok=True)
        os.makedirs(folder + "/build", exist_ok=True)
        for f in ("main.c", "motor.c", "motor.h"):
            shutil.copy(os.path.join(t.here, "elf", f), folder + "/main/")
        if gcc:
            subprocess.run([gcc, "-mcpu=cortex-m0plus", "-mthumb", "-O2", "-g", "-nostdlib", "-e", "_start", "main/main.c", "main/motor.c", "-o", "build/" + name], cwd=folder)
        elif sys.platform.startswith("linux") and shutil.which("cc"):
            subprocess.run(["cc", "-O2", "-g", "-nostdlib", "-static", "-no-pie", "-fno-stack-protector", "-e", "_start", "main/main.c", "main/motor.c", "-o", "build/" + name], cwd=folder)

    os.makedirs(p + "/.blit")
    firmware(p, "fw.elf")
    if not os.path.isfile(p + "/build/fw.elf") or not os.access(elftest, os.X_OK):
        t.skip("the crash dumps need arm-none-eabi-gcc (or, on Linux, cc) to build a firmware, and %s" % elftest)

    def at(f, line):
        out = subprocess.run([elftest, "at", p + "/build/fw.elf", f, str(line)], capture_output=True, text=True).stdout.strip()
        return re.sub(r"^0x", "", out)

    store, call, main = at("motor.c", 9), at("motor.c", 22), at("main.c", 14)

    # (Addresses compared without their leading zeros: an ELF64's are 16 digits.)
    def x(a):
        return "0x%x" % int(a, 16)

    def short(s):
        return re.sub(r"0x0+([0-9a-f])", r"0x\1", s)

    with open(p + "/build/fw.elf", "rb") as f:
        sha = hashlib.sha256(f.read()).hexdigest()[:9]  # (which ELF the board runs, as much as it says)
    # ESP-IDF's panic as a board prints it (crashscan.cpp cites its source).
    dump = (
        "Guru Meditation Error: Core  0 panic'ed (StoreProhibited). Exception was unhandled.\r\n\r\n"
        + "Backtrace: %s:0x3fc9a0a0 %s:0x3fc9a0c0 %s:0x3fc9a0e0 0x40379a2d:0x3fc9a100\r\n\r\n" % (x(store), x(call), x(main))
        + "ELF file SHA256: %s\r\nRebooting...\r\n" % sha
    )
    t.write("dump1", "tick 1\r\n" + dump + "boot\r\n")
    t.write("dump2", dump + "boot\r\n" + dump + "boot again\r\n")
    backtrace = "Backtrace: %s:0x3fc9a0a0 %s:0x3fc9a0c0 %s:0x3fc9a0e0 0x40379a2d:0x3fc9a100" % (x(store), x(call), x(main))

    def frames(folder):
        """The decoded lines, their files in folder."""
        return "%s: store at %s/motor.c:9| (inlined by) pid_step at %s/motor.c:15|%s: motor_run at %s/motor.c:22|%s: main at %s/main.c:14" % (x(store), folder, folder, x(call), folder, x(main), folder)

    decoded = frames("@/fw/main")
    t.write("fw/.blit/run.json", '{"configurations": [{"name": "fw", "program": "build/fw.elf", "board": {"elf": "build/fw.elf", "serial": {"port": "%s", "baud": 230400}}}]}\n' % dev.port)
    board = "command:Open the board's serial monitor;frame;serialstate:open"
    wide = "4800x2400"  # (each decoded line on a row of its own)
    d1, d2 = t.path("dump1"), t.path("dump2")
    hexes = "command:Show the serial port's bytes as hex, or as text"
    try:
        got = run(t, dev, board + ";fake:file %s;termwait:boot;termdump" % d1, size=wide, work=p)
        t.check(
            "the board's monitor: each PC of a backtrace decoded under its line, with the board's ELF",
            short(got.rsplit(" @", 1)[0]),
            "tick 1|Guru Meditation Error: Core  0 panic'ed (StoreProhibited). Exception was unhandled.|%s|%s|ELF file SHA256: %s|Rebooting...|boot" % (backtrace, decoded, sha),
        )
        t.check("the decoded lines dim, whole, and only they", short(run(t, dev, board + ";fake:file %s;termwait:boot;termdimdump" % d1, size=wide, work=p)), decoded)
        t.check("drawn again from what is kept: still under it, still dim", short(run(t, dev, board + ";fake:file %s;termwait:boot;%s;%s;frame;termdimdump" % (d1, hexes, hexes), size=wide, work=p)), decoded)
        t.check(
            "the crash a problem under the serial tab's heading, at the project's own innermost frame",
            run(t, dev, board + ";fake:file %s;termwait:boot;problemsdump" % d1, work=p),
            "button: ▶ fw | ttyACM9 230400 1 | file main/motor.c | >▸E 9:13 Crash at motor.c:9 in store (StoreProhibited)",
        )
        t.check("the same crash again: counted", run(t, dev, board + ";fake:file %s;termwait:boot again;problemsdump" % d2, work=p), "button: ▶ fw | ttyACM9 230400 1 | file main/motor.c | >▸E 9:13 Crash at motor.c:9 in store (StoreProhibited) ×2")
        got = run(t, dev, board + ";fake:file %s;termwait:boot;termclick:main/motor.c:22;frame;statusdump" % d1, size=wide, work=p)
        t.check("Cmd+click on a decoded line opens its place; the status bar counts the crash", got.rsplit(" LF ", 1)[0], "NORMAL main/motor.c | × 1 ▲ 0 Ln 22, Col 1 Spaces: 4")
        got = run(t, dev, board + ";fake:file %s;termwait:boot;key:F8;frame;statusdump" % d1, work=p)
        t.check("F8 from the serial tab goes to the crash", got.rsplit(" LF ", 1)[0], "NORMAL main/motor.c | × 1 ▲ 0 Ln 9, Col 13 Spaces: 4")
        t.check(
            "the tab closed: its crashes go",
            run(t, dev, board + ";fake:file %s;termwait:boot;problemsdump;command:Close the tab;frame;problemsdump" % d1, lines=2, work=p),
            "button: ▶ fw | ttyACM9 230400 1 | file main/motor.c | >▸E 9:13 Crash at motor.c:9 in store (StoreProhibited) ~ button: ▶ fw | file 0",
        )
        t.check(
            "the port gone: they stay, under the tab's heading as it is now",
            run(t, dev, board + ";fake:file %s;termwait:boot;fake:hangup;serialstate:gone;problemsdump" % d1, work=p),
            "button: ▶ fw | ttyACM9 230400 (gone) 1 | file main/motor.c | >▸E 9:13 Crash at motor.c:9 in store (StoreProhibited)",
        )
        run(t, dev, board + ";command:Log the serial port to a file…;key:ctrl+u;text:%s;key:Return;fake:file %s;termwait:boot;command:Stop logging the serial port" % (t.path("crash.log"), d1), work=p)
        with open(t.path("crash.log"), newline="") as f:
            log = [re.sub(r"^[0-9]{4}-[0-9]{2}-[0-9]{2} [0-9]{2}:[0-9]{2}:[0-9]{2}\.[0-9]{3} ", "", l).replace(t.dir, "@").replace("\r", "") for l in f.read().split("\n")]
        got, on = "", False
        for l in log:
            on = on or l.startswith("Backtrace")
            if on:
                got += l + "|"
                if l.startswith("ELF"):
                    break
        t.check("the log: the decoded lines right under the dump's line", short(got), "%s|%s||ELF file SHA256: %s|" % (backtrace, decoded, sha))

        # Opened from the picker: the ELF of the configuration whose board's port
        # it is, not the newest the build made.
        firmware(p + "/other", "newer.elf")
        picked = "command:Open a serial port…;serialwait;key:Return;frame;serialstate:open;fake:file %s;termwait:boot;" % d1
        t.check("a port from the picker that is a board's: decoded with that board's ELF", short(run(t, dev, picked + "termdimdump", size=wide, work=p)), decoded)
        t.check("and its crash under the tab's heading", run(t, dev, picked + "problemsdump", work=p), "button: ▶ fw | ttyACM9 115200 1 | file main/motor.c | >▸E 9:13 Crash at motor.c:9 in store (StoreProhibited)")
        # The board's own panic format (run.json's crash), in its tab.
        t.write("own", "PANIC: hard fault\r\nbt: %s %s\r\nbt: %s\r\nhalted\r\n" % (x(store), x(call), x(main)))
        t.write("fw/.blit/run.json", '{"configurations": [{"name": "fw", "program": "build/fw.elf", "board": {"elf": "build/fw.elf", "serial": {"port": "%s"}}, "crash": "^bt:(.*)$"}]}\n' % dev.port)
        got = run(t, dev, "serial:%s;frame;serialstate:open;fake:file %s;termwait:halted;termdimdump" % (dev.port, t.path("own")), size=wide, work=p)
        t.check("the board's own panic format (a pattern in run.json): decoded in its tab", short(got), decoded)
        # A port no configuration's board is on: the newest ELF the build made,
        # which is not the one that the board says it runs.
        os.remove(p + "/.blit/run.json")
        got = run(t, dev, "serial:%s;frame;serialstate:open;fake:file %s;termwait:boot;termdimdump" % (dev.port, d1), size=wide, work=p)
        with open(p + "/other/build/newer.elf", "rb") as f:
            other = hashlib.sha256(f.read()).hexdigest()[:9]
        t.check("a port no configuration's board is on: the newest ELF, and that the board runs another build", short(got), frames("@/fw/other/main") +
                "|The board runs another build than this ELF (whose SHA-256 begins %s): the places above may be wrong. Build it and flash it again" % other)
        # No ELF at all: said once, under the first dump, and no problem.
        os.remove(p + "/build/fw.elf")
        os.remove(p + "/other/build/newer.elf")
        got = run(t, dev, "serial:%s;frame;serialstate:open;fake:file %s;termwait:boot again;termdimdump" % (dev.port, d2), size=wide, work=p)
        t.check("no ELF: said once", got, "Not decoded: no ELF (*.elf, *.axf) under @/fw, and no board elf in .blit/run.json")
        got = run(t, dev, "serial:%s;frame;serialstate:open;fake:file %s;termwait:boot again;problemsdump" % (dev.port, d2), work=p)
        t.check("and no problem", got.split("| ", 1)[-1], "file 0")
    finally:
        dev.stop()


# ---------------------------------------------------------------- plots of its numbers


def test_plotting_its_numbers(t):
    dev = setup(t)
    o = opened(dev)
    plot = "command:Plot the numbers in the tab's lines"

    def scales(got):
        # (Each row's scale: the lowest and highest of its numbers; what is at the cursor depends on when each line came.)
        return re.sub(r" = [^,]*,", ":", got)

    try:
        lines = "fake:say boot ok\\n;fake:say 1 10\\n;termwait:1 10;fake:say 2, 20\\n;fake:say temp:3.5 hum= 40\\n;fake:say >volts:1.25|g\\n;termwait:volts"
        more = "fake:say 3\t30\\n;termwait:30;frame;wavewait;fake:say new:7\\n;termwait:new;frame;wavewait;frame;wavedump"
        got = run(t, dev, o + ";" + plot + ";" + lines + ";frame;wavewait;frame;wavewait;" + more + "", lines=6)
        t.check(
            "a line of numbers each a real, named for its place or its label (Teleplot's too); a line of words left out; a name new since added; drawn as plots",
            scales(got),
            ">value1: a plot 4 rows tall from 1 to 3 ~  value2: a plot 4 rows tall from 10 to 30 ~  temp: a plot 4 rows tall from 3.15 to 3.85"
            " ~  hum: a plot 4 rows tall from 36 to 44 ~  volts: a plot 4 rows tall from 1.125 to 1.375 ~  new: a plot 4 rows tall from 6.3 to 7.7",
        )
        got = run(t, dev, o + ";" + plot + ";fake:say 1 2\\n;fake:say 3 4\\n;termwait:3 4;command:Save the plot's numbers as CSV…;key:ctrl+u;text:%s;key:Return" % t.path("proj/p.csv"))
        with open(t.path("proj/p.csv")) as f:
            csv = f.read().split("\n")
        t.check("saved as CSV: seconds, then a column a name", [csv[0], [l.split(",", 1)[1] for l in csv[1:3]]], ["seconds,value1,value2", ["1,2", "3,4"]])
        t.write("proj/p.csv", "mine\n")
        got = run(t, dev, o + ";" + plot + ";fake:say 1 2\\n;fake:say 3 4\\n;termwait:3 4;command:Save the plot's numbers as CSV…;key:ctrl+u;text:%s;key:Return;frame;asked;command:Undo the last change to files;settle;frame" % t.path("proj/p.csv"), lines=6)
        with open(t.path("proj/p.csv")) as f:
            t.check("its name taken: asked about, and back with one undo", ("p.csv is there already, and blit has no record of writing it. Write over it?" in got, f.read()), (True, "mine\n"))
        got = run(t, dev, o + ";" + plot + ";command:Stop plotting the tab's numbers")
        t.check("plotting stopped", got, "blit: No longer plotting ttyACM9 (the plot stays as it is)")
    finally:
        dev.stop()


# ---------------------------------------------------------------- the time bus


def test_lines_on_the_time_bus(t):
    # The time bus (apptimebus.cpp): a serial tab's lines are on it by the
    # times they came. A recording whose VCD says when it began (as the
    # PPK2's does) moved by hand marks the last line that came at or before
    # that moment (selected, in view); a line chosen in the tab (copy mode's
    # cursor) moves the recording's cursor to when it came. No device but
    # the fake, and no calibration.
    dev = setup(t)
    dev.start()
    b = t.blit(size="1200x1400")
    try:
        b("workdir:%s;frame;%s" % (t.path("proj"), opened(dev)))
        before_one = time.time_ns()
        dev.tell("say one\\n")
        b("termwait:one")
        after_one = time.time_ns()
        time.sleep(0.2)
        origin = time.time_ns()  # (the recording's time 0: after "one" came, before "two")
        time.sleep(0.2)
        before_two = time.time_ns()
        dev.tell("say two\\n")
        b("termwait:two")
        after_two = time.time_ns()
        vcd = t.write("proj/rec.vcd", "$timescale 1ns $end\n$comment blit time origin unix_ns=%d $end\n$scope module ppk2 $end\n$var wire 1 ! D0 $end\n$upscope $end\n"
                      "$enddefinitions $end\n#0\n0!\n#1000\n1!\n#10000000000\n" % origin)

        def bus():
            return {l.split(":")[0]: l for l in b.last("timebusdump").split(" ;; ")}

        def number(line, word):
            m = re.search(word + r" (-?[0-9]+)", line)
            return int(m.group(1)) if m else None

        b("open:%s;frame;wavewait;key:j;key:n;frame;frame" % vcd)
        now = bus()
        t.check("the recording's cursor moved by hand (1 us in): the shared cursor", [k for k in now if k.startswith("cursor ")], ["cursor %d from rec.vcd" % (origin + 1000)])
        shown = number(now.get("ttyACM9", ""), "shows")
        t.check("the serial tab marks the last line that came before it: one", shown is not None and before_one <= shown <= after_one, True)
        b("command:Go to the previous tab;frame;command:Copy mode in the terminal (Vim's keys over its lines);frame;frame")
        now = bus()
        moved = [l for l in now.values() if l.startswith("cursor ")]
        at = number(moved[0], "cursor") if moved and "from ttyACM9" in moved[0] else None
        t.check("a line chosen in the tab (copy mode's cursor on two): the shared cursor at when it came", at is not None and before_two <= at <= after_two, True)
        went = number(now.get("rec.vcd", ""), "shows")
        t.check("and the recording's cursor there, in its own time", went is not None and before_two - origin <= went <= after_two - origin, True)
    finally:
        b.close()
        dev.stop()

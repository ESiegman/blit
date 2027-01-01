"""Bench instruments by their descriptions (src/editor/instrument.cpp): an
oscilloscope's traces read into a wave tab on the shared time cursor
(src/app/apposcilloscope.cpp), and supply rails set, stepped, logged and
turned off (src/app/apprails.cpp), from the tab and from Lua. No instrument
is reached: each make's is simulated here on a socket, answering only the
commands of its own dialect. One it does not know it keeps in `unknown`,
which every test holds to be empty.
"""

import glob
import math
import os
import re
import socket
import threading
import time

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
ARM = "command:Arm hardware for scripts;"


class Simulated:
    """An instrument on a socket here. `answer(line)`: bytes, text, None (it
    says nothing), or KeyError (it knows no such command)."""

    def __init__(self):
        self.heard, self.unknown, self.links, self.most_links = [], [], 0, 0
        self.lock = threading.Lock()
        self.srv = socket.socket()
        self.srv.bind(("127.0.0.1", 0))
        self.srv.listen(4)
        self.at = "127.0.0.1:%d" % self.srv.getsockname()[1]
        threading.Thread(target=self._accept, daemon=True).start()

    def _accept(self):
        while True:
            try:
                c, _ = self.srv.accept()
            except OSError:
                return
            threading.Thread(target=self._serve, args=(c,), daemon=True).start()

    def _serve(self, c):
        # (One closed just before is let end first: its thread may not have run yet.)
        until = time.time() + 0.5
        while self.links and time.time() < until:
            time.sleep(0.005)
        with self.lock:
            self.links += 1
            self.most_links = max(self.most_links, self.links)
        buf = b""
        try:
            while True:
                d = c.recv(4096)
                if not d:
                    break
                buf += d
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    line = line.decode().strip()
                    with self.lock:
                        self.heard.append(line)
                        try:
                            a = self.answer(line)
                        except KeyError:
                            self.unknown.append(line)
                            a = None
                    if a is not None:
                        c.sendall(a if isinstance(a, bytes) else a.encode() + b"\n")
        except OSError:
            pass
        with self.lock:
            self.links -= 1

    def writes(self):
        """What it was told (not asked) since this was last called."""
        with self.lock:
            out = [l for l in self.heard if "?" not in l]
            self.heard.clear()
        return out


def block(data):
    n = str(len(data))
    return ("#%d%s" % (len(n), n)).encode() + data + b"\n"


# ------------------------------------------------------------------ the scopes


class Scope(Simulated):
    """A scope that shows a 1 kHz square wave of 3.3 V on channel 1 (rising at
    the trigger) and a rail of 1.2 V on channel 2, with a dip to 0.8 V 100 us
    after the trigger that lasts a microsecond."""

    points, dt, before = 12000, 1e-6, 6e-3  # samples, seconds between them, seconds before the trigger

    def __init__(self, running=True):
        self.running, self.armed, self.fires = running, False, True
        self.on = {"1", "2"}
        self.ch, self.first, self.last = "1", 1, self.points
        super().__init__()

    def volts(self, ch, i):
        t = i * self.dt - self.before
        if ch == "1":
            return 3.3 if math.floor(t * 2000 + 1e-6) % 2 == 0 else 0.0
        return 0.8 if 100e-6 - self.dt / 2 < t < 100e-6 + max(self.dt, 1e-6) - self.dt / 2 else 1.2

    def codes(self, ch, per, zero, signed):
        out = bytearray()
        for i in range(self.first - 1, self.last):
            out.append(round(self.volts(ch, i) / per + zero) & 0xFF if signed else round(self.volts(ch, i) / per + zero))
        return bytes(out)

    def single(self):
        self.running = self.armed = True
        if self.fires:
            threading.Timer(0.15, self.fire).start()

    def fire(self):
        with self.lock:
            if self.armed:
                self.running = self.armed = False
                self.fired = time.time_ns()


class Keysight(Scope):
    def answer(self, l):
        m = re.fullmatch(r":CHAN([1-4]):(DISP|LAB)\?", l)
        if m:
            return ("1" if m[1] in self.on else "0") if m[2] == "DISP" else '"%s"' % {"1": "SCL", "2": "VDD core"}.get(m[1], m[1])
        if l in (":STOP", ":RUN"):
            self.running, self.armed = l == ":RUN", False
        elif l == ":SING":
            self.single()
        elif re.fullmatch(r":WAV:SOUR CHAN[1-4]", l):
            self.ch = l[-1]
        elif l not in (":WAV:FORM BYTE", ":WAV:UNS 1", ":WAV:POIN:MODE RAW", ":WAV:POIN MAX"):
            return {
                "*IDN?": lambda: "KEYSIGHT TECHNOLOGIES,DSOX3024T,MY00000000,07.30.2019051434",
                ":OPER:COND?": lambda: "+8" if self.running else "+0",
                ":WAV:PRE?": lambda: "+0,+2,+%d,+1,%.8E,%.8E,+0,+2.00000E-002,+1.60000E+000,+128" % (self.points, self.dt, -self.before),
                ":WAV:DATA?": lambda: block(self.codes(self.ch, 0.02, 128 - 80, False)),
            }[l]()


class Rigol(Scope):
    """(It sends 250000 samples at a time, and only once it has stopped.)"""

    points, dt, before = 600000, 2e-8, 6e-3

    def answer(self, l):
        m = re.fullmatch(r":CHAN([1-4]):DISP\?", l)
        if m:
            return "1" if m[1] in self.on else "0"
        if l in (":STOP", ":RUN"):
            self.running, self.armed = l == ":RUN", False
        elif l == ":SING":
            self.single()
        elif re.fullmatch(r":WAV:SOUR CHAN[1-4]", l):
            self.ch = l[-1]
        elif re.fullmatch(r":WAV:STAR \d+", l):
            self.first = int(l.split()[1])
        elif re.fullmatch(r":WAV:STOP \d+", l):
            self.last = min(int(l.split()[1]), self.points)
        elif l not in (":WAV:MODE RAW", ":WAV:FORM BYTE"):
            return {
                "*IDN?": lambda: "RIGOL TECHNOLOGIES,DS1104Z,DS1ZA000000000,00.04.04.SP3",
                ":TRIG:STAT?": lambda: "WAIT" if self.armed else "TD" if self.running else "STOP",
                ":WAV:PRE?": lambda: "0,2,%d,1,%e,%e,0,%e,%d,127" % (self.points, self.dt, -self.before, 0.04, -40),
                ":WAV:DATA?": lambda: block(b"" if self.running or self.last - self.first >= 250000 else self.codes(self.ch, 0.04, 127 - 40, False)),
            }[l]()


class Tektronix(Scope):
    """(It says each answer's header until told not to, and two of its
    settings are to be as they were.)"""

    def __init__(self, running=True):
        self.head, self.after = True, "RUNSTOP"
        super().__init__(running)

    def answer(self, l):
        m = re.fullmatch(r"(?:SEL:CH([1-4])|CH([1-4]):LAB)\?", l)
        if m:
            return ("1" if m[1] in self.on else "0") if m[1] else '""'
        if l in ("HEAD ON", "HEAD OFF", "HEAD 1", "HEAD 0"):
            self.head = l in ("HEAD ON", "HEAD 1")
        elif re.fullmatch(r"ACQ:STOPA (RUNSTOP|SEQ)", l):
            self.after = l.split()[1]
        elif l == "ACQ:STATE OFF":
            self.running = self.armed = False
        elif l == "ACQ:STATE RUN":
            if self.after == "SEQ":
                self.single()
            else:
                self.running = True
        elif re.fullmatch(r"DAT:SOU CH[1-4]", l):
            self.ch = l[-1]
        elif re.fullmatch(r"DAT:STAR \d+", l):
            self.first = int(l.split()[1])
        elif re.fullmatch(r"DAT:STOP \d+", l):
            self.last = min(int(l.split()[1]), self.points)
        elif l not in ("DAT:ENC RIB", "DAT:WID 1"):
            name, a = {
                "*IDN?": lambda: ("", "TEKTRONIX,MDO3024,C000000,CF:91.1CT FV:v1.30"),
                "HEAD?": lambda: (":HEADER ", "1" if self.head else "0"),
                "ACQ:STOPA?": lambda: (":ACQUIRE:STOPAFTER ", self.after),
                "ACQ:STATE?": lambda: (":ACQUIRE:STATE ", "1" if self.running else "0"),
                "HOR:RECO?": lambda: (":HORIZONTAL:RECORDLENGTH ", str(self.points)),
                "WFMO:XIN?": lambda: (":WFMOUTPRE:XINCR ", "%.4E" % self.dt),
                "WFMO:XZE?": lambda: (":WFMOUTPRE:XZERO ", "%.4E" % -self.before),
                "WFMO:PT_O?": lambda: (":WFMOUTPRE:PT_OFF ", "0"),
                "WFMO:YMU?": lambda: (":WFMOUTPRE:YMULT ", "4.0000E-2"),
                "WFMO:YOF?": lambda: (":WFMOUTPRE:YOFF ", "-50.0000"),
                "WFMO:YZE?": lambda: (":WFMOUTPRE:YZERO ", "0.0E+0"),
                "CURV?": lambda: ("", block(self.codes(self.ch, 0.04, -50, True))),
            }[l]()
            return a if isinstance(a, bytes) else (name if self.head else "") + a


class Siglent(Scope):
    points, dt, before = 14000, 1e-6, 7e-3

    def __init__(self, running=True):
        self.head, self.mode = "SHORT", "AUTO"
        super().__init__(running)

    def answer(self, l):
        m = re.fullmatch(r"C([1-4]):(TRA\?|VDIV\?|OFST\?|WF\? DAT2)", l)
        name, a = l.rstrip("?").split("?")[0], None
        if m:
            a = {"TRA?": "ON" if m[1] in self.on else "OFF", "VDIV?": "1.00E+00", "OFST?": "-1.50E+00"}.get(m[2])
            if a is None:
                return b"DAT2," + block(self.codes(m[1], 0.04, -37.5 + 1e-6, True)) + b"\n"
        elif l == "CHDR OFF" or l == "CHDR SHORT":
            self.head = l.split()[1]
        elif l == "STOP":
            self.running, self.armed, self.mode = False, False, "STOP"
        elif l == "TRMD SINGLE":
            self.mode = "SINGLE"
        elif l == "ARM":
            self.single()
        elif l == "TRMD AUTO":
            self.running, self.mode = True, "AUTO"
        elif l != "WFSU SP,0,NP,0,FP,0":
            a = {
                "*IDN?": lambda: "Siglent Technologies,SDS1104X-E,SDSMMEBC000000,8.1.6.1.33",
                "CHDR?": lambda: self.head,
                "TRMD?": lambda: self.mode,
                "SAST?": lambda: "Ready" if self.armed else "Trig'd" if self.running else "Stop",
                "SARA?": lambda: "1.00MSa/s" if self.head != "OFF" else "1.00E+06",
                "TDIV?": lambda: "1.00E-03",
                "TRDL?": lambda: "-0.00E+00",
            }[l]()
        return a if a is None or self.head == "OFF" or l[0] == "*" else name + " " + a


# ---------------------------------------------------------------- the supplies


class Supply(Simulated):
    """A supply of some channels, each with half an ohm of leads and a load
    of ten ohms; 32 V is the most it goes to."""

    # What sets, switches and asks: patterns whose groups are the channel ("c") and the number ("v").
    makes = {
        "E36312A": ("Keysight Technologies,E36312A,MY00000000,1.0.4-1.0.0-1.00", r"VOLT (?P<v>\S+),\(@(?P<c>[1-3])\)", r"CURR (?P<v>\S+),\(@(?P<c>[1-3])\)", r"OUTP (?P<v>ON|OFF),\(@(?P<c>[1-3])\)",
                    r"(?P<q>VOLT|CURR|OUTP|MEAS:VOLT|MEAS:CURR)\? \(@(?P<c>[1-3])\)", "SYST:ERR?"),
        "DP832": ("RIGOL TECHNOLOGIES,DP832,DP8C000000000,00.01.14", r":SOUR(?P<c>[1-3]):VOLT (?P<v>\S+)", r":SOUR(?P<c>[1-3]):CURR (?P<v>\S+)", r":OUTP CH(?P<c>[1-3]),(?P<v>ON|OFF)",
                  r":(?:SOUR(?P<c>[1-3]):(?P<q>VOLT|CURR)\?|(?P<q2>OUTP|MEAS:VOLT|MEAS:CURR)\? CH(?P<c2>[1-3]))", ":SYST:ERR?"),
        "SPD3303X-E": ("Siglent Technologies,SPD3303X-E,SPD3EEEX000000,1.01.01.02.05,V3.0", r"CH(?P<c>[12]):VOLT (?P<v>\S+)", r"CH(?P<c>[12]):CURR (?P<v>\S+)", r"OUTP CH(?P<c>[12]),(?P<v>ON|OFF)",
                       r"(?:CH(?P<c>[12]):(?P<q>VOLT|CURR)\?|(?P<q2>MEAS:VOLT|MEAS:CURR)\? CH(?P<c2>[12]))", "SYST:ERR?"),
        "PSU1": ("ACME,PSU1,0,1.0", r"SEL (?P<c>[AB]);SET (?P<v>\S+)", r"SEL (?P<c>[AB]);LIM (?P<v>\S+)", r"SEL (?P<c>[AB]);OUT (?P<v>ON|OFF)", r"SEL (?P<c>[AB]);(?P<q>SET|LIM|OUT|MEAS:VOLT|MEAS:CURR)\?", "SYST:ERR?"),
    }

    def __init__(self, model):
        self.make = self.makes[model]
        self.set, self.limit, self.is_on, self.errors = {}, {}, {}, []
        self.dead = set()  # commands it no longer takes
        super().__init__()

    def now(self, c):
        """Volts and amps at its terminals."""
        if not self.is_on.get(c):
            return 0.0, 0.0
        amps = min(self.set.get(c, 0) / 10.5, self.limit.get(c, 1))
        return amps * 10, amps

    def answer(self, l):
        idn, volts, amps, out, ask, error = self.make
        if l == "*IDN?":
            return idn
        if l == error:
            return self.errors.pop(0) if self.errors else '0,"No error"'
        if l == "SYST:STAT?" and "SPD" in idn:
            return "0x%x" % (0x4 | (0x10 if self.is_on.get("1") else 0) | (0x20 if self.is_on.get("2") else 0))
        for pattern, where in ((volts, self.set), (amps, self.limit), (out, self.is_on)):
            m = re.fullmatch(pattern, l)
            if m:
                v = m["v"] == "ON" if where is self.is_on else float(m["v"])
                if where is self.set and v > 32:
                    self.errors.append('-222,"Data out of range"')
                else:
                    where[m["c"]] = v
                return None
        m = re.fullmatch(ask, l)
        if not m:
            raise KeyError(l)
        g = m.groupdict()
        c, q = g.get("c") or g.get("c2"), g.get("q") or g.get("q2")
        v, a = self.now(c)
        if q in ("OUTP", "OUT"):
            return ("ON" if self.is_on.get(c) else "OFF") if "RIGOL" in idn else str(int(bool(self.is_on.get(c))))
        return "%.4f" % {"VOLT": self.set.get(c, 0), "SET": self.set.get(c, 0), "CURR": self.limit.get(c, 1), "LIM": self.limit.get(c, 1), "MEAS:VOLT": v, "MEAS:CURR": a}[q]


# --------------------------------------------------------------------- helpers


def setup(t, files=()):
    t.init(INIT)
    t.env["HOME"] = t.path("home")
    os.makedirs(t.path("home"), exist_ok=True)
    t.write("fw/main.c", "int main(void) { return 0; }\n")
    for name, text in files:
        t.write("fw/" + name, text)
    return t.path("fw")


def dumps(t, what):
    """The dumps blit wrote, oldest first: their text."""
    out = sorted(glob.glob(t.path("**/numbers/%s-*.vcd" % what), recursive=True), key=os.path.getmtime)  # (not by the process ids in their names: those start over)
    texts = []
    for p in out:
        with open(p) as f:
            texts.append(f.read())
    return texts


def vcd(text):
    """Its first sample's time (unix ns, None) and each signal's changes, ns."""
    m = re.search(r"unix_ns=(\d+)", text)
    per = {"1ns": 1, "1ps": 1e-3, "1fs": 1e-6, "1us": 1e3}[re.search(r"\$timescale (\S+)", text)[1]]
    names, scope, got, now = {}, "", {}, 0
    for l in text.split("\n"):
        w = l.split()
        if l.startswith("$scope"):
            scope = w[2]
        elif l.startswith("$var"):
            names[w[3]] = scope + "." + w[4]
            got[names[w[3]]] = []
        elif l.startswith("#"):
            now = int(l[1:]) * per
        elif l.startswith("r"):
            got[names[w[1]]].append((now, float(w[0][1:])))
        elif l[:1] in "01" and l[1:] in names:
            got[names[l[1:]]].append((now, int(l[0])))
    return int(m[1]) if m else None, got


def words(lines):
    """What it printed as one text, but for a wait's own complaint (it quotes what never came)."""
    return " ".join(l for l in lines if "messagewait: nothing said" not in l)


def within(said):
    """How far off a capture says its time may be, ns."""
    n, unit = re.search(r"give or take ([\d.]+) (\S+)", said).groups()
    return float(n) * {"ns": 1, "µs": 1e3, "ms": 1e6, "s": 1e9}[unit]


CAPTURE = "command:Capture an oscilloscope's traces…;text:%s;key:Return;"


# ----------------------------------------------------------------------- tests


def test_a_scope_s_traces(t):
    # Four makes, running: stopped, both channels read, run again; the
    # square wave and the rail's dip where they are, on the wall clock.
    p = setup(t)
    for make, model, names, dip in (
        (Keysight, "DSOX3024T", ("SCL", "VDD_core"), 0.8),
        (Rigol, "DS1104Z", ("CH1", "CH2"), 0.8),
        (Tektronix, "MDO3024", ("CH1", "CH2"), 0.8),
        (Siglent, "SDS1104X-E", ("CH1", "CH2"), 0.8),
    ):
        s = make()
        began = time.time_ns()
        out = t.once("workdir:%s;%ssettle;messagewait:%s: ;frame;wavewait;wavedump;timebusdump;desk" % (p, CAPTURE % s.at, model), p + "/main.c")
        ended = time.time_ns()
        said = next((l for l in out if model + ": " in l), words(out))
        t.check(model + ": said", "%s and %s, %d samples each, " % (names + (s.points,)) in said and "On the shared time cursor, give or take " in said or said, True)
        t.check(model + ": every command one it has", s.unknown, [])
        t.check(model + ": as it was", (s.running, getattr(s, "head", None), getattr(s, "after", None), getattr(s, "mode", None)), {Keysight: (True, None, None, None), Rigol: (True, None, None, None), Tektronix: (True, True, "RUNSTOP", None), Siglent: (True, "SHORT", None, "AUTO")}[make])
        t.check(model + ": in a wave tab, on the shared clock", ("scope.%s" % names[0] in words(out) or names[0] in words(out), out[-1]), (True, "nothing held"))
        origin, got = vcd(dumps(t, "scope")[-1])
        first, second = got["scope." + names[0]], got["scope." + names[1]]
        at = got["scope.trigger"][1][0]
        t.check(model + ": the trigger is where it is", round(at / 1000), round(s.before * 1e6))
        t.check(model + ": a square wave of 1 kHz, up at the trigger", (sorted({round(v, 1) for _, v in first}), [round((w - at) / 1e3) for w, v in first if v > 3 and w >= at - 1]), ([0.0, 3.3], [k * 1000 for k in range(round((s.points * s.dt - s.before) * 1000))]))
        low = [round((w - at) / 1e3) for w, v in second if abs(v - dip) < 0.03]
        t.check(model + ": the rail's dip of a microsecond", (low[:1], round(max(v for _, v in second), 1)), ([100], 1.2))
        t.check(model + ": when it was", began - 10**8 < origin < ended, True)


def test_a_single_trace(t):
    # Armed, its trigger waited for, one channel asked for, thinned; then one
    # that never comes, stopped, and the scope as it was found.
    p = setup(t)
    for s, model in ((Rigol(), "DS1104Z"), (Siglent(running=False), "SDS1104X-E"), (Tektronix(), "MDO3024"), (Keysight(), "DSOX3024T")):
        if model == "SDS1104X-E":
            s.mode = "AUTO"
        out = t.once("workdir:%s;%smessagewait:%s: " % (p, CAPTURE % (s.at + " single 2 points=1000"), model), p + "/main.c")
        text = dumps(t, "scope")[-1]
        origin, got = vcd(text)
        t.check(model + ": the dump is its own", model in text.split("$end")[1], True)
        t.check(model + ": one channel", len(got), 2)
        rail = next(v for k, v in got.items() if k != "scope.trigger")
        at = got["scope.trigger"][1][0]
        t.check(model + ": its dip kept, thinned", [round((w - at) / 1e3) for w, v in rail if v < 1], [100])
        t.check(model + ": thinned, said", "(the lowest and highest of every" in words(out), True)
        t.check(model + ": when its trigger was", abs(origin + at - (s.fired - (s.points * s.dt - s.before) * 1e9)) <= within(words(out)) + 10**7, True)
        t.check(model + ": every command one it has, and the trace left on its screen", (s.unknown, s.running), ([], False))
    t.check("a Tektronix stops by its button again", Tektronix().after, "RUNSTOP")
    s = Rigol()
    s.fires = False
    out = t.once("workdir:%s;%swait:600;command:Stop the oscilloscope's capture;messagewait:capture was stopped;desk" % (p, CAPTURE % (s.at + " single")), p + "/main.c")
    t.check("one whose trigger never comes, stopped", ("The oscilloscope's capture was stopped" in words(out), out[-1], s.running), (True, "nothing held", True))


def test_a_scope_not_read(t):
    # Not an instrument, one nobody described, a channel it has not, one
    # stopped before (when is not known): each said.
    p = setup(t, [(".blit/instruments/broken.json", '{"name": "ACME scope", "kind": "scope", "channels": ["1"]}')])
    psu = Supply("DP832")
    s = Rigol(running=False)
    s.on = {"2"}
    with socket.socket() as gone:
        gone.bind(("127.0.0.1", 0))
        nobody = "127.0.0.1:%d" % gone.getsockname()[1]
    for typed, said in (
        ("somewhere", "The oscilloscope was not read: "),
        (nobody, "The oscilloscope was not read: "),
        (psu.at, "blit has no description of this oscilloscope (\"RIGOL TECHNOLOGIES,DP832,DP8C000000000,00.01.14\"): one goes in .blit/instruments. "),
        (s.at + " 7", "Rigol DS1000Z has no channel 7"),
        (s.at, "CH2, 600000 samples, 20 ns apart. It had stopped before, so when is not known"),
    ):
        if typed == "somewhere":
            typed = "/dev/none-of-that-name"
        out = words(t.once("workdir:%s;%ssettle;messagewait:%s" % (p, CAPTURE % typed, said.split(";")[0]), p + "/main.c"))
        t.check(typed.split()[-1] + ": said", said in out or out, True)
    got = t.once("workdir:%s;%ssettle;frame;finddump" % (p, CAPTURE % (s.at + " triple")), p + "/main.c")[-1]
    t.check("triple: said under the line, which stays open", ("triple]" in got, "\"triple\" is not \"single\", channels (1,3) or points=N" in got) if "triple" in got else got, (True, True))
    t.check("a description that lacks something is named", "ACME scope: it does not say its" in words(t.once("workdir:%s;%ssettle" % (p, CAPTURE % psu.at), p + "/main.c")), True)
    t.check("the stopped one still stopped, and placed nowhere", (s.running, vcd(dumps(t, "scope")[-1])[0]), (False, None))


def test_a_project_s_own_instruments(t):
    # A scope and a supply blit does not know, by the project's own files.
    p = setup(
        t,
        [
            (".blit/instruments/scope.json", '{ "name": "ACME scope", "like": "Rigol DS1000Z", "makers": ["ACME"], "models": ["S*"] }'),
            (
                ".blit/instruments/psu.json",
                """[{ "name": "ACME supply", "like": "SCPI supply", "makers": "ACME", "models": "PSU*", "channels": ["A", "B"],
  "volts": "SEL {ch};SET {v}", "amps": "SEL {ch};LIM {a}", "on": "SEL {ch};OUT ON", "off": "SEL {ch};OUT OFF",
  "volts?": "SEL {ch};SET?", "amps?": "SEL {ch};LIM?", "on?": "SEL {ch};OUT?", "measured volts?": "SEL {ch};MEAS:VOLT?", "measured amps?": "SEL {ch};MEAS:CURR?" }]""",
            ),
        ],
    )
    s, psu = Rigol(), Supply("PSU1")
    answer = s.answer
    s.answer = lambda l: "ACME,S100,0,1" if l == "*IDN?" else answer(l)
    out = words(t.once("workdir:%s;%ssettle;messagewait:S100: " % (p, CAPTURE % (s.at + " 1")), p + "/main.c"))
    t.check("the scope", "S100: CH1, 600000 samples" in out or out, True)
    t.write("fw/.blit/rails.csv", "rail,instrument,channel,volts,amps\nVIO,%s,B,1.8,0.25\n" % psu.at)
    out = words(t.once("workdir:%s;command:Show the supply rails;settle;key:t;messagewait:The table has been run;settle;frame;docdump:20" % p, p + "/main.c"))
    t.check("the supply", (bool(re.search(r"VIO +1\.800 V +0\.250 A +on +1\.71\d* V +0\.171\d* A +0\.29\d* W +PSU1 at \S+, channel B", out)) or out, psu.unknown), (True, []))


RAILS = """# The board's rails.
rail,instrument,channel,volts,amps,wait ms
3V3,%s,1,3.3,0.5,
1V2,%s,2,1.2,1,20
VBAT,%s,1,4.2,,
3V3,,,2.7,,100
VBAT,,,off,,
"""


def test_supply_rails(t):
    # Three rails on two makes' supplies: looked at, set and switched by key,
    # the table run, every one turned off.
    p = setup(t)
    e36, spd = Supply("E36312A"), Supply("SPD3303X-E")
    t.write("fw/.blit/rails.csv", RAILS % (e36.at, e36.at, spd.at))
    b = t.blit(p + "/main.c", cwd=p)
    text = lambda *a: words(b(*a))
    got = text("workdir:%s;command:Show the supply rails;settle;frame;docdump:20;desk" % p)
    t.check(
        "each as it is",
        [bool(re.search(r, got)) for r in (r"3V3 +0\.000 V +1\.000 A +off +0\.0000 V +0\.0000 A +0\.0000 W +E36312A at 127\S+, channel 1", r"1V2 .*channel 2", r"VBAT +0\.000 V +1\.000 A +off .*SPD3303X-E at 127\S+, channel 1")] + [got.count("the supply rails") >= 2],
        [True] * 4,
    )
    t.check("nothing set by looking", (e36.writes(), spd.writes()), ([], []))
    # (v and a ask, o switches; what a supply will not have is said.)
    rail = "key:Down;" * 5  # (to 3V3's line)
    out = text(rail + "key:v;key:cmd+a;text:5;key:Return;settle;key:a;key:cmd+a;text:250 mA;key:Return;settle;key:o;settle;frame;docdump:20")
    t.check("set and on, by key", (e36.writes(), bool(re.search(r"3V3 +5\.000 V +0\.250 A +on +2\.5000 V +0\.2500 A +0\.6250 W", out)) or out), (["VOLT 5,(@1)", "CURR 0.25,(@1)", "OUTP ON,(@1)"], True))
    out = text("key:v;key:cmd+a;text:40;key:Return;settle;messagewait:Data out of range")
    t.check("what it will not have, said", '3V3 is not set to 40 V: the supply says -222,"Data out of range"' in out or out, True)
    t.check("not volts", "Not volts: 3V3" in text("key:v;key:cmd+a;text:3V3;key:Return;settle;frame;finddump;key:Escape;frame"), True)
    e36.writes(), spd.writes()
    out = text("key:t;messagewait:The table has been run: 5 steps;settle;frame;docdump:20")
    t.check("the table, in its order", (e36.writes(), spd.writes()), (["CURR 0.5,(@1)", "VOLT 3.3,(@1)", "OUTP ON,(@1)", "CURR 1,(@2)", "VOLT 1.2,(@2)", "OUTP ON,(@2)", "VOLT 2.7,(@1)", "OUTP ON,(@1)"], ["CH1:VOLT 4.2", "OUTP CH1,ON", "OUTP CH1,OFF"]))
    t.check("and as it left them", [bool(re.search(r, out)) for r in (r"3V3 +2\.700 V +0\.500 A +on", r"1V2 +1\.200 V +1\.000 A +on", r"VBAT +4\.200 V +1\.000 A +off")], [True] * 3)
    out = text("command:Turn every supply rail off;messagewait:Every supply rail is off;settle")
    t.check("all off", (e36.writes(), spd.writes(), e36.is_on, spd.is_on), (["OUTP OFF,(@2)", "OUTP OFF,(@1)"], ["OUTP CH1,OFF"], {"1": False, "2": False}, {"1": False}))
    t.check("every command one they have, over one link each", (e36.unknown, spd.unknown, e36.most_links, spd.most_links), ([], [], 1, 1))
    t.check("closed, nobody has them", b.last("command:Close the tab;wait:300;settle;desk"), "nothing held")
    b.close()


def test_a_table_ended(t):
    # A step the supply refuses ends the run there; x ends one that waits;
    # "all off" goes before what is left of one. No table yet: one is made.
    p = setup(t)
    dp = Supply("DP832")
    t.write("fw/.blit/rails.csv", "rail,instrument,channel,volts,wait ms\nA,%s,1,5,\nB,%s,2,33,\nA,,,6,\n" % (dp.at, dp.at))
    b = t.blit(p + "/main.c", cwd=p)
    text = lambda *a: words(b(*a))
    out = text("workdir:%s;command:Show the supply rails;settle;key:t;messagewait:The table's run ended at its line 3;settle" % p)
    t.check("ended at what was refused", ("B is not" in out and "Data out of range" in out or out, dp.set), (True, {"1": 5.0}))
    t.write("fw/.blit/rails.csv", "rail,instrument,channel,volts,wait ms\nA,%s,1,5,\nA,,,6,30000\n" % dp.at)
    out = text("command:Close the tab;command:Show the supply rails;settle;key:t;wait:300;frame;docdump:20")
    t.check("while it waits", "Running the table: step " in out or out, True)
    out = text("key:x;messagewait:The table's run was ended;settle")
    t.check("ended by x, its last step not made", dp.set["1"], 5.0)
    dp.writes()
    text("key:t;wait:300;command:Turn every supply rail off;messagewait:Every supply rail is off;settle")
    t.check("off, and the rest of the table not run", (dp.is_on, [w for w in dp.writes() if w.endswith("OFF") or w.endswith(" 6")]), ({"1": False}, [":OUTP CH1,OFF"]))
    os.remove(p + "/.blit/rails.csv")
    out = text("command:Close the tab;command:Show the supply rails;settle;messagewait:The project has no .blit/rails.csv")
    t.check("no table", "The project has no .blit/rails.csv, the table its supply rails are in" in out or out, True)
    t.write("fw/.blit/rails.csv", "rail,instrument,volts\nA,%s,lots\n" % dp.at)
    out = text("command:Close the tab;command:Show the supply rails;settle;frame;docdump:20")
    t.check("a table that is wrong", ".blit/rails.csv: line 2: A's volts are \"lots\" (a number, or off)" in out or out, True)
    t.check("every command one it has", dp.unknown, [])
    b.close()


def test_rails_logged(t):
    # Logged into a wave tab on the wall clock, beside a scope's traces:
    # both on the shared cursor.
    p = setup(t)
    dp, s = Supply("DP832"), Keysight()
    t.write("fw/.blit/rails.csv", "rail,instrument,channel,volts\nA,%s,1,5\nB,%s,2,2.1\n" % (dp.at, dp.at))
    began = time.time_ns()
    b = t.blit(p + "/main.c", cwd=p)
    text = lambda *a: words(b(*a))
    out = text("workdir:%s;command:Show the supply rails;settle;key:t;messagewait:The table has been run;settle;key:l;key:cmd+a;text:0.05;key:Return;scpiwait:6;frame;docdump:20;desk" % p)
    t.check("logging, and said on the desk", ("Logging every 0.05 s" in out or out, "logging the supply rails" in out), (True, True))
    b(CAPTURE % s.at + "settle;messagewait:DSOX3024T: ;frame")
    out = text("command:Show the supply rails;frame;key:x;settle;frame;docdump:20")
    t.check("stopped", re.search(r"Logged (\d+) readings, every 0.05 s", out) is not None or out, True)
    origin, got = vcd(dumps(t, "rails")[-1])
    t.check("its signals", sorted(got), ["A.amps", "A.volts", "A.watts", "B.amps", "B.volts", "B.watts"])
    t.check("what each measured", (got["A.volts"][0][1], got["B.amps"][0][1], len(got["A.volts"]) >= 3), (4.7619, 0.2, True))
    t.check("when", began < origin < time.time_ns(), True)
    bus = b.last("wavewait;timebusdump")
    t.check("both on the shared clock", (len(re.findall(r"scope-\d+-\d+\.vcd", bus)) > 0, len(re.findall(r"rails-\d+-\d+\.vcd", bus)) > 0) if bus else bus, (True, True))
    b.close()


def test_rails_and_the_console(t):
    # The instrument's own tab has the supply: lent to the rails, and had
    # back once their tab is closed. Never two links at once.
    p = setup(t)
    dp = Supply("DP832")
    t.write("fw/.blit/rails.csv", "rail,instrument,channel,volts\nA,%s,1,5\n" % dp.at)
    b = t.blit(p + "/main.c", cwd=p)
    out = words(b("workdir:%s;command:Connect to an instrument (SCPI)…;text:%s;key:Return;settle;desk;command:Show the supply rails;settle;desk;frame;docdump:20" % (p, dp.at)))
    t.check("the rails have it", ("the supply rails" in out, bool(re.search(r"A +0\.000 V .*DP832 at", out)) or out), (True, True))
    out = b.last("command:Close the tab;wait:300;settle;desk")
    t.check("had back", "the instrument's tab" in out or out, True)
    t.check("one link at a time", dp.most_links, 1)
    b.close()


LUA = """lua:local hw = blit.hardware
blit.async(function() local ok, why = pcall(function() %s end) if not ok then print('no: ' .. why) end end);luawait"""


def test_from_lua(t):
    # A supply by its address, and the project's rails by their names: set,
    # switched, measured, logged into a wave tab, all off.
    p = setup(t)
    e36, spd = Supply("E36312A"), Supply("SPD3303X-E")
    t.write("fw/.blit/rails.csv", RAILS % (e36.at, e36.at, spd.at))
    b = t.blit(p + "/main.c", cwd=p)
    lua = lambda code: words(b((LUA % code).replace("\n", " ")))
    b("workdir:%s;%s" % (p, ARM))
    out = lua("local s = hw.supply('%s') s:set(1, { volts = 5, amps = 1 }) s:on(1) local m = s:measure(1) print(('%%.3f V %%.3f A %%.3f W'):format(m.volts, m.amps, m.watts), s:is_on(1), s:is_on(2)) s:off(1) s:close()" % spd.at)
    t.check("a supply", ("4.762 V 0.476 A 2.268 W" in out and "true" in out and "false" in out or out, spd.writes()), (True, ["CH1:CURR 1", "CH1:VOLT 5", "OUTP CH1,ON", "OUTP CH1,OFF"]))
    # (A round of the three is over 100 ms: the Siglent rests between commands.)
    out = lua("local r = hw.rails() print(#r, r['3V3'].name) r['3V3']:on() r[2]:on({ volts = 1.1 }) local list = r:log(1000, { every = 50, wave = true }) print(#list) r:off() r:close()")
    t.check("the rails", ("3V3" in out and "no: " not in out or out, e36.writes()), (True, ["CURR 0.5,(@1)", "VOLT 3.3,(@1)", "OUTP ON,(@1)", "VOLT 1.1,(@2)", "OUTP ON,(@2)", "OUTP OFF,(@2)", "OUTP OFF,(@1)"]))
    origin, got = vcd(dumps(t, "rails-script")[-1])
    t.check("logged", (sorted({k.split(".")[0] for k in got}), got["3V3.volts"][0][1], len(got["1V2.amps"]) >= 3, abs(time.time_ns() - origin) < 60 * 10**9), (["1V2", "3V3", "VBAT"], 3.1429, True, True))
    for what, code, why in (
        ("a channel it has not", "hw.supply('%s'):on(9)" % spd.at, "has no channel 9"),
        ("volts it will not have", "hw.supply('%s'):set(1, 40)" % e36.at, "Data out of range"),
        ("no such rail", "print(hw.rails()['5V'])", "nil"),
        ("a scope", "hw.supply('%s')" % Rigol().at, "blit has no description of this supply"),
    ):
        out = lua(code)
        t.check(what + ": said", why in out or out, True)
    t.check("every command one they have", (e36.unknown, spd.unknown), ([], []))
    b.close()

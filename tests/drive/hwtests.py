"""Hardware from Lua (blit.hardware: src/editor/luaapi_hardware.cpp,
src/app/apphwscripts.cpp) and hardware tests (*.hw.lua) in the Tests tab
(src/app/apptesthw.cpp). One test script, unchanged, on two boards that have
nothing in common but what .blit/run.json says of them: an STM32 on an ST-LINK
flashed by probe-rs, its current a PPK2's, and an nRF52840 on a J-Link flashed
by JLinkExe, its current a SCPI instrument's, each with its own port, CAN bus
and switched USB port. And while hardware is not armed for scripts nothing at
all is written to any of it.

Every board, probe, meter, bus and hub is a stand-in: tests/fake-bench.py has
the boards' ports and the SCPI instrument, tests/fake-ppk2/ the PPK2, and each
tool is a script that writes its arguments to the log they all share.
"""

import os
import re
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402
import probes  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
ARM = "command:Arm hardware for scripts"
TICKS = 0x20000010

SCRIPT = """local hw = blit.hardware

hw.test("boots and answers", function(t)
  t:flash({ force = true })
  local port = t:serial()
  t:reset()
  t:log(port:expect("%w+ booted"))
  port:write("ping\\n")
  t:equal(port:expect("pong (%w+)"), t.name)
end)

hw.test("counts", function(t)
  t:write("ticks", 7)
  t:equal(t:read("ticks"), 7)
end)

hw.test("sleeps", function(t)
  t:serial():write("sleep\\n")
  local current = t:power():measure(300)
  t:limit("asleep", current.mean, { max = t.values.asleep, unit = "uA" })
end)

hw.test("talks on the bus", function(t)
  local bus = t:can()
  bus:send(0x123, { 1, 2 })
  t:equal(bus:expect(0x321).data, "\\x2A")
end)

hw.test("comes back once its power is cut", function(t)
  t:power_cycle(10)
end)

hw.test("keeps its supply", function(t)
  t:limit("supply", t:instrument("supply"):number("MEAS:VOLT?"), { min = 3.2, max = 3.4, unit = "V" })
end)
"""
NAMES = ["boots and answers", "counts", "sleeps", "talks on the bus", "comes back once its power is cut", "keeps its supply"]

# What each stand-in does before its own part.
SAY = '#!/bin/sh\necho "%s $*" >>"$LOG"\n'
PROBE_RS = (
    SAY % "probe-rs"
    + """case $1 in
download) sh "$HERE/replay.sh" "$HERE/progress/probe-rs.txt" && echo "boot nucleo" >"$CTL" ;;
reset) echo "boot nucleo" >"$CTL" ;;
write) for v; do :; done; echo "$v" >"$LOG.nucleo" ;;
read) printf '%08x\\n' "$(cat "$LOG.nucleo")" ;;
esac
"""
)
JLINK = """#!/bin/sh
for f; do :; done
echo "JLinkExe $(tr '\\n' ';' <"$f")" >>"$LOG"
case "$(cat "$f")" in
*loadfile*) sh "$HERE/replay.sh" "$HERE/progress/jlink.txt" && echo "boot feather" >"$CTL" ;;
*mem32*) printf 'J-Link>mem32 20000010, 1\\n20000010 = %08X \\nJ-Link>exit\\n' "$(cat "$LOG.feather")" ;;
*w4*) echo "0x$(sed -n 's/^w4 [0-9a-f]*, *//p' "$f")" >"$LOG.feather" ;;
*) echo "boot feather" >"$CTL" ;;
esac
"""
CANDUMP = """#!/bin/sh
echo "candump $*" >>"$LOG"
for bus; do :; done
while :; do echo "(1700000000.000000) $bus 321#2A"; sleep 0.05; done
"""


def elf(symbols):
    """A small Arm ELF that loads 256 bytes at 0x08000000 and has these variables."""
    names, table = b"\0", bytes(16)
    for name, (at, size) in symbols.items():
        table += struct.pack("<IIIBBH", len(names), at, size, 0x11, 0, 1)
        names += name.encode() + b"\0"
    sections = b"\0.text\0.symtab\0.strtab\0.shstrtab\0"
    body, places = b"", []
    for part in (b"U" * 256, table, names, sections):
        places.append(84 + len(body))
        body += part + bytes(-len(part) % 4)
    head = b"\x7fELF" + bytes([1, 1, 1]) + bytes(9) + struct.pack("<HHIIIIIHHHHHH", 2, 40, 1, 0x08000000, 52, 84 + len(body), 0, 52, 32, 1, 40, 5, 4)
    load = struct.pack("<8I", 1, 84, 0x08000000, 0x08000000, 256, 256, 5, 4)

    def section(name, kind, flags, at, i, size, link=0, info=0, entry=0):
        return struct.pack("<10I", sections.index(name), kind, flags, at, places[i], size, link, info, 4, entry)

    return (
        head
        + load
        + body
        + bytes(40)
        + section(b".text\0", 1, 6, 0x08000000, 0, 256)
        + section(b".symtab\0", 2, 0, 0, 1, len(table), 3, 1, 16)
        + section(b".strtab\0", 3, 0, 0, 2, len(names))
        + section(b".shstrtab\0", 3, 0, 0, 3, len(sections))
    )


class Bench:
    def __init__(self, t, asleep=(2000, 1500), script=SCRIPT):
        self.t = t
        t.init(INIT)
        self.p = t.path("fw")
        for d in ("home", "dev", "fw/build"):
            os.makedirs(t.path(d), exist_ok=True)
        for sample in ("probe-rs", "jlink"):
            with open(os.path.join(t.here, "progress", sample + ".txt")) as f:
                for name in re.findall(r"^@hold (\S+)", f.read(), re.M):
                    t.write("on/" + name, "")
        self.log = t.path("log")
        self.ctl = t.path("ctl")
        t.write("log", "")
        self.read = 0  # (how much of it heard() has given)
        os.mkfifo(self.ctl)
        usb = t.path("usb")
        for n, (vid, pid, maker, name, serial, port) in enumerate((("0483", "374e", "STMicroelectronics", "STLINK-V3", "0671FF", "ttyACM1"), ("1366", "1015", "SEGGER", "J-Link", "000801234567", "ttyACM2"))):
            probes.dev(t, usb, "1-%d" % (n + 1), vid, pid, "00", maker, name, serial)
            probes.iface(t, usb, "1-%d:1.1" % (n + 1), "01", name, port)
        self.proc = subprocess.Popen(
            [sys.executable, os.path.join(t.here, "fake-bench.py"), self.log, self.ctl, t.path("scpi"), "nucleo=" + t.path("dev/ttyACM1"), "feather=" + t.path("dev/ttyACM2")]
        )
        drive.wait_for(lambda: os.path.exists(t.path("scpi")))
        with open(t.path("scpi")) as f:
            self.scpi = "127.0.0.1:" + f.read()
        for name, text in (
            ("probe-rs", PROBE_RS),
            ("JLinkExe", JLINK),
            ("candump", CANDUMP),
            ("cansend", SAY % "cansend"),
            ("uhubctl", SAY % "uhubctl"),
            ("ykushcmd", SAY % "ykushcmd"),
            ("python-ppk2", '#!/bin/sh\nPYTHONPATH="%s" exec "%s" "$@"\n' % (os.path.join(t.here, "fake-ppk2"), sys.executable)),
        ):
            t.write("bin/" + name, text, 0o755)
        for profile in (".zprofile", ".profile", ".bash_profile"):
            t.write("home/" + profile, 'PATH="%s:$PATH"\n' % t.path("bin"))
        t.env.update(
            HOME=t.path("home"),
            LOG=self.log,
            CTL=self.ctl,
            HERE=t.here,
            REPLAY_HOLD=t.path("on"),  # (nothing waited for in the tools' output)
            FAKE_PPK2_LOG=self.log,
            BLIT_PPK2_PYTHON=t.path("bin/python-ppk2"),
            BLIT_USB_ROOT=usb,
            BLIT_USB_DEV=t.path("dev"),
            PATH=t.path("bin") + os.pathsep + t.env["PATH"],
        )
        for name in ("nucleo", "feather"):
            with open(t.path("fw/build/%s.elf" % name), "wb") as f:
                f.write(elf({"ticks": (TICKS, 4)}))
        t.write(
            "fw/.blit/run.json",
            """{ "configurations": [
  { "name": "nucleo", "program": "build/nucleo.elf", "board": {
      "chip": "STM32F411CEUx", "probe": { "kind": "stlink", "serial": "0671FF", "usb": "0483:374e" }, "flash": "probe-rs", "serial": { "port": "%s" },
      "bench": { "power": "ppk2", "can": "can0", "usb_power": "uhubctl:1-1.4:2", "instruments": { "supply": "%s" }, "values": { "asleep": %d } } } },
  { "name": "feather", "program": "build/feather.elf", "board": {
      "chip": "nRF52840_xxAA", "probe": { "kind": "jlink", "serial": "000801234567", "usb": "1366:1015" }, "flash": "jlink", "serial": { "port": "%s" },
      "bench": { "power": { "meter": "scpi", "address": "%s", "query": "MEAS:CURR?" }, "can": "can1", "usb_power": "ykush:YK1:3", "values": { "asleep": %d } } } }
] }
"""
            % (t.path("dev/ttyACM1"), self.scpi, asleep[0], t.path("dev/ttyACM2"), self.scpi, asleep[1]),
        )
        t.write("fw/main.c", "int ticks;\n")
        t.write("fw/tests/bench.hw.lua", script)

    def blit(self, *files, **kw):
        return self.t.blit(*(files or (self.p + "/tests/bench.hw.lua",)), size=kw.pop("size", "1600x1000"), cwd=self.p, **kw)

    def heard(self):
        """All that has reached any of the hardware since it was last asked."""
        # (Read on from there, not emptied: what a tool wrote between the two would be lost.)
        with open(self.log) as f:
            f.seek(self.read)
            text = f.read()
        text = text[: text.rfind("\n") + 1]
        self.read += len(text.encode())
        got = text.split("\n")[:-1]
        return [l.replace(self.t.dir, "@") for l in got]

    def stop(self):
        self.proc.terminate()
        self.proc.wait()


def bench(f):
    def test(t):
        b = Bench(t)
        try:
            f(t, b)
        finally:
            b.stop()

    test.__name__, test.__doc__ = f.__name__, f.__doc__
    return test


def results(line):
    """The tests' marks, each board's: {"nucleo": "+boots and answers ..."}."""
    return {m.group(1): m.group(2).strip() for m in re.finditer(r"tests/bench\.hw\.lua \((\w+)\):(.*?)(?: \||$)", line)}


@bench
def test_one_script_on_two_boards(t, h):
    b = h.blit()
    got = b.last("workdir:%s;frame;testdump" % h.p)
    t.check("listed once for each board, none run", results(got), {n: " ".join("." + x for x in NAMES) for n in ("nucleo", "feather")})
    t.check("marked in the file, on every test's line", got.split("here:")[1].split(), [str(SCRIPT[: SCRIPT.index('hw.test("%s"' % n)].count("\n") + 1) + "." for n in NAMES for _ in range(2)])
    out = b(ARM + ";command:Run the tests;testdump")
    got = results(out[-1])
    t.check("the STM32: all of it passed", got["nucleo"], " ".join("+" + n for n in NAMES))
    t.check("the nRF52840: the same script, and what is not on its bench skipped", got["feather"], " ".join("+" + n for n in NAMES[:-1]) + " -" + NAMES[-1])
    t.check("said", [l for l in out if "passed" in l and l.startswith("blit: ")][-1], "blit: All 11 passed, 1 skipped")
    log = h.heard()
    nucleo = [l for l in log if re.match(r"probe-rs|nucleo|cansend can0|uhubctl", l)]
    t.check(
        "the STM32 through probe-rs and uhubctl",
        [l.split(" --")[0] if l.startswith("probe-rs") else l for l in nucleo],
        ["probe-rs download", "probe-rs reset", "nucleo heard ping", "probe-rs write", "probe-rs read", "nucleo heard sleep", "cansend can0 123#0102", "uhubctl -l 1-1.4 -p 2 -a off", "uhubctl -l 1-1.4 -p 2 -a on"],
    )
    feather = [l for l in log if re.match(r"JLinkExe|feather|cansend can1|ykushcmd", l)]
    t.check(
        "the nRF52840 through J-Link Commander and ykushcmd",
        [re.search(r"loadfile|mem32|w4|r;", l).group(0) if l.startswith("JLinkExe") else l for l in feather],
        ["loadfile", "r;", "feather heard ping", "w4", "mem32", "feather heard sleep", "cansend can1 123#0102", "ykushcmd -s YK1 -d 3", "ykushcmd -s YK1 -u 3"],
    )
    t.check("the PPK2 measured one, the instrument the other", ("start" in log and "stop" in log, log.count("supply heard MEAS:CURR?") > 3, log.count("supply heard MEAS:VOLT?")), (True, True, 1))
    page = b("command:Show what the hardware tests measured;frame;docdump:40")
    text = "\n".join(page)
    t.check("the figures side by side, a board a column", [bool(re.search(p, text)) for p in (r"tests/bench\.hw\.lua +nucleo +feather", r"sleeps +✓ passed in .* +✓ passed in ", r"asleep +1\.[0-9]+ mA \(at most 2 mA\) +1\.2 mA \(at most 1\.5 mA\)", r"supply +3\.301 V \(3\.2 V to 3\.4 V\)")], [True] * 4)
    runs = lambda out: [l for l in out if l.startswith("runs: ")][-1][6:].split(" | ")
    rows = runs(b("runsended;command:Show the recent runs;runswait;frame;runsdump"))
    t.check("one of the recent runs, as what it flashed is", rows, ["test Hardware tests on nucleo, feather All 11 passed, 1 skipped", "flash Flash feather ok", "flash Flash nucleo ok"])
    b("key:Home;key:shift+R;settle;runsended")
    t.check("run again from the list", runs(b("command:Show the recent runs;runswait;frame;runsdump")), rows * 2)
    h.heard()
    b.close()
    t.check("nothing said to any of it after", [l for l in h.heard() if not l.startswith("supply heard MEAS") and l not in ("stop",) and not l.startswith("DUT power")], [])


@bench
def test_nothing_while_not_armed(t, h):
    # Every way there is to reach hardware, asked while it is not armed: each
    # refused, and no stand-in hears of any.
    t.write("fw/.blit/rails.csv", "rail,instrument,channel,volts\n3V3,%s,1,3.3\n" % h.scpi)
    b = h.blit()
    b("workdir:%s;frame;testdump" % h.p)
    h.heard()
    out = b("command:Run the tests;settle;testdump")
    t.check("the tests: not run, and the user asked", ("12 hardware tests write to a board, and hardware is not armed for scripts" in " ".join(out), {k: v.replace(".", "") for k, v in results(out[-1]).items()}), (True, {n: " ".join(NAMES) for n in ("nucleo", "feather")}))
    t.check("nothing reached the hardware", h.heard(), [])
    tries = {
        "flash": "hw.board('%s'):flash({ force = true })",
        "reset": "hw.board('%s'):reset()",
        "halt": "hw.board('%s'):halt()",
        "resume": "hw.board('%s'):resume()",
        "read": "hw.board('%s'):read('ticks')",
        "write": "hw.board('%s'):write(0x20000010, 1)",
        "the board's port": "hw.board('%s'):serial():write('ping\\n')",
        "the board's meter": "hw.board('%s'):power():measure(10)",
        "the board's bus": "hw.board('%s'):can():send(1)",
        "the board's USB power": "hw.board('%s'):usb_power(false)",
        "a power cycle": "hw.board('%s'):power_cycle(1)",
    }
    alone = {
        "a port": "hw.serial('%s')" % t.path("dev/ttyACM1"),
        "an instrument": "hw.instrument('%s'):write('OUTP ON')" % h.scpi,
        "the board's supply": "hw.board('nucleo'):supply('supply'):on()",
        "a supply": "hw.supply('%s'):on(1)" % h.scpi,
        "the supply rails": "hw.rails()['3V3']:on()",
        "a PPK2": "hw.meter({ meter = 'ppk2', mode = 'source' })",
        "a SCPI meter": "hw.meter({ meter = 'scpi', address = '%s' })" % h.scpi,
        "a bus": "hw.can('can0'):send(0x123, 'x')",
        "a USB port": "hw.usb_power('uhubctl:1-1.4:2', false)",
        "a USB port by its commands": "hw.usb_power({ on = { 'uhubctl', 'on' }, off = { 'uhubctl', 'off' } }, false)",
    }
    asks = [(what + " (" + name + ")", code % name) for what, code in tries.items() for name in ("nucleo", "feather")] + list(alone.items())
    for what, code in asks:
        got = " ".join(b("lua:local hw = blit.hardware blit.async(function() local ok, why = pcall(function() %s end) print(ok, why) end);luawait" % code.replace(";", " ")))
        t.check(what + ": refused", ("false" in got, "hardware is not armed for scripts" in got), (True, True))
    # (By a command of the shell's: a tool another program runs, a device written to.)
    port = "/dev/ttyBLITNONE"  # (there is none: were it let through, the shell would only fail)
    for command, what in (("echo hi > " + port, "echo > " + port), ("flock %s dfu-util --version" % t.path("lock"), "dfu-util"), ('echo "$(dfu-util --version)"', "dfu-util")):
        got = " ".join(b("lua:print(pcall(os.execute, [[%s]]))" % command.replace(";", " ")))
        t.check("os.execute, %s: refused" % what, ("hardware is not armed for scripts" in got, what in got), (True, True))
    # (What goes on for a while, or asks first, is refused as it begins.)
    for name, what in (
        ("Device images and updates…", "talk to a device"),
        ("Update the device…", "update the device"),
        ("Confirm the device's running image", "confirm the device's image"),
        ("Roll the device back to its other image", "roll the device back"),
        ("Capture an oscilloscope's traces…", "capture an oscilloscope's traces"),
        ("Show the supply rails", "reach the supply rails"),
        ("Turn every supply rail off", "turn the supply rails off"),
        ("Replay a CAN log…", "replay a CAN log onto a bus"),
        ("Send a packet…", "send a packet"),
        ("Run a packet sequence…", "run a packet sequence"),
    ):
        got = " ".join(b('lua:blit.run("%s");settle;messagewait:hardware is not armed for scripts' % name))
        t.check(name + ": refused", "A script tried to %s: hardware is not armed for scripts" % what in got, True)
    t.check("and nothing reached the hardware", h.heard(), [])
    got = b.last("lua:blit.async(function() local n = {} for _, b in ipairs(blit.hardware.boards()) do n[#n + 1] = b.name .. ' ' .. b.chip end for _, d in ipairs(blit.hardware.devices()) do n[#n + 1] = d.name end print(table.concat(n, ', ')) end);luawait")
    t.check("what there is can be asked, armed or not", ("nucleo STM32F411CEUx, feather nRF52840_xxAA" in got, "J-Link" in got), (True, True))
    t.check("which reaches none of it", h.heard(), [])


@bench
def test_disarmed_midway(t, h):
    # Disarmed while a test waits: its next write is refused, the tests after
    # it fail before they write, and the port it had open is written no more.
    t.write(
        "fw/tests/bench.hw.lua",
        """local hw = blit.hardware
hw.test("before", function(t)
  local port = t:serial()
  port:write("ping\\n")
  port:expect("pong")
  port:expect("go on", { timeout = 60000 })
  port:write("too late\\n")
end)
hw.test("after", function(t) t:reset() end)
""",
    )
    b = h.blit()
    b("workdir:%s;frame;testdump;%s;command:Run the tests;filewait:%s|nucleo heard ping" % (h.p, ARM, h.log))
    t.check("the first heard while armed", h.heard(), ["nucleo heard ping"])
    b("command:Disarm hardware for scripts")
    with open(h.ctl, "w") as f:
        f.write("say nucleo go on\n")
    got = b.last("testdump")
    t.check("every test after it failed", results(got), {"nucleo": "xbefore xafter", "feather": "xbefore xafter"})
    t.check("nothing written after it was disarmed", h.heard(), [])
    t.check("and the failure says why", "hardware is not armed for scripts" in " ".join(b("testfailure")) or "hardware is not armed for scripts" in " ".join(b("command:Show the test's failure;frame;testfailure")), True)


@bench
def test_disarmed_while_it_builds(t, h):
    # A flash waits for the build: disarmed meanwhile, it is not made.
    t.write("fw/Makefile", "all:\n\t@echo building; while [ ! -e go ]; do sleep 0.05; done; echo built\n")
    b = h.blit()
    b("workdir:%s;frame;testdump;%s" % (h.p, ARM))
    b("lua:blit.async(function() print(pcall(blit.hardware.board('nucleo').flash, blit.hardware.board('nucleo'), { force = true })) end);buildtextwait:building;command:Disarm hardware for scripts")
    t.write("fw/go", "")
    out = " ".join(b("luawait"))
    t.check("not flashed, and the script told why", ("false" in out, "nucleo: hardware is not armed for scripts" in out), (True, True))
    t.check("nothing reached the hardware", h.heard(), [])
    b(ARM + ";lua:blit.async(function() blit.hardware.board('nucleo'):flash({ force = true }) end);luawait")
    t.check("(armed again: the same is)", [l.split(" --")[0] for l in h.heard()], ["probe-rs download"])


@bench
def test_failures(t, h):
    # A figure out of its limits, a value that differs, a script's own error, a
    # port that says nothing: each a problem at its line; then only the failed
    # ones again.
    t.write(
        "fw/tests/bench.hw.lua",
        """local hw = blit.hardware
hw.test("too much", { boards = { "feather" } }, function(t)
  t:limit("current", 5400, { max = 5000, unit = "uA" })
end)
hw.test("another name", { boards = { "nucleo" } }, function(t)
  local port = t:serial()
  port:write("ping\\n")
  t:equal(port:expect("pong (%w+)"), "someone")
end)
hw.test("a slip", { boards = { "nucleo" } }, function(t)
  local x = nil + 1
end)
hw.test("silent", { boards = { "nucleo" } }, function(t)
  t:serial():expect("hello", { timeout = 50 })
end)
for i = 1, 2 do
  hw.test("pin " .. i, { boards = { "nucleo" } }, function(t) t:check(i == 1, "pin " .. i .. " is low") end)
end
""",
    )
    b = h.blit()
    out = b("workdir:%s;frame;testdump;%s;command:Run the tests;testdump" % (h.p, ARM))
    got = results(out[-1])
    t.check("on the one board", got["nucleo"], "-too much xanother name xa slip xsilent +pin 1 xpin 2")
    t.check("on the other (those named as the file runs are listed once it has)", got["feather"], "xtoo much -another name -a slip -silent -pin 1 -pin 2")
    problems = b("scandump")
    t.check(
        "each a problem at its line",
        sorted(re.sub(r"^E tests/bench\.hw\.lua:|\[hardware\] ", "", l) for l in problems if l.startswith("E ")),
        [
            "11 a slip failed on nucleo: attempt to perform arithmetic on a nil value",
            "14 silent failed on nucleo: port:expect: ttyACM1 did not say \"hello\" in 50 ms (it said nothing)",
            "17 pin 2 failed on nucleo: pin 2 is low",
            "3 too much failed on feather: current is out of its limits: 5.4 mA (at most 5 mA)",
            "8 another name failed on nucleo: Expected: \"someone\", Received: \"nucleo\"",
        ],
    )
    h.heard()
    got = results(b.last("command:Run the failed tests again;testdump"))
    t.check("the failed ones again: the others not run", (h.heard(), got["nucleo"]), (["nucleo heard ping"], "-too much xanother name xa slip xsilent +pin 1 xpin 2"))
    t.write("fw/tests/bench.hw.lua", "local hw = blit.hardware\nhw.test('broken', function(t)\n")
    out = b("command:Look for the tests again;testdump;command:Run the tests;testdump;scandump")
    t.check("a file that does not load: its tests failed, those of a loop there no more", results(next(l for l in out if "xbroken" in l)), {"nucleo": "xbroken", "feather": "xbroken"})
    t.check("and why, once for each board", [l.split(": ", 1)[1] for l in out if "could not be run on" in l], ["'end' expected (to close 'function' at line 2) near <eof>"] * 2)


@bench
def test_beside_other_tests_and_stopping(t, h):
    # Run all leaves the hardware tests out where there are others; a save never
    # runs them; `s` in the tab stops a run.
    t.write("fw/tests/bench.hw.lua", 'local hw = blit.hardware\nhw.test("waits", function(t)\n  t:serial():write("ping\\n")\n  blit.async.sleep(600000)\nend)\n')
    b = h.blit()
    out = b("workdir:%s;frame;testdump;%s;command:Run the tests;filewait:%s|nucleo heard ping;key:cmd+shift+j;key:s;testdump" % (h.p, ARM, h.log))
    t.check("stopped: neither passed nor failed", results(out[-1]), {"nucleo": ".waits", "feather": ".waits"})
    t.check("the second board not begun", h.heard(), ["nucleo heard ping"])
    out = b("command:Test on each save;go:tests/bench.hw.lua;text: ;key:cmd+s;settle;testdump")
    t.check("a save writes to no board", h.heard(), [])
    t.write("fw/Makefile", "test:\n\t@echo it ran >ran.txt\n")
    b.close()
    b = h.blit()
    b("workdir:%s;frame;testdump;%s;command:Run the tests;buildwait" % (h.p, ARM))
    t.check("beside another's tests, all of them are the others", (os.path.exists(t.path("fw/ran.txt")), h.heard()), (True, []))


@bench
def test_from_init_lua(t, h):
    # The same from a script of the user's own: a board by its name, a port by
    # its path, a meter, a bus, an instrument.
    t.init(
        INIT
        + """
function bench()
  blit.async(function()
    local hw = blit.hardware
    local b = hw.board("feather")
    print(b.name, b.chip, b.tool, b.values.asleep)
    b:flash({ force = true })
    local port = hw.serial("%s")
    port:write("ping\\n")
    print(port:line(), port:line({ timeout = 20 }))
    port:close()
    print(pcall(port.write, port, "x"))
    local supply <close> = hw.instrument("%s")
    print(supply:query("*IDN?"), supply:number("MEAS:VOLT?"))
    local meter <close> = hw.meter({ meter = "ppk2", mode = "source", mv = 1800 })
    meter:start()
    blit.async.sleep(250)
    local got = meter:stop()
    print(got.mean > 1000 and got.mean < 2000, got.min, got.max, got.samples > 1000, math.abs(got.energy - got.charge * 1.8) < 0.01, #got.time == #got.current)
    print(pcall(hw.usb_power, "nothing:1", true))
  end)
end
"""
        % (t.path("dev/ttyACM1"), h.scpi)
    )
    b = h.blit()
    out = b("workdir:%s;frame;%s;lua:bench();luawait" % (h.p, ARM))
    said = [l.removeprefix("blit: ") for l in out if "\t" in l]
    t.check("a board by its name", said[0], "feather\tnRF52840_xxAA\tjlink\t1500")
    t.check("a port by its path", said[1], "pong nucleo\tnil\ttimed out")
    t.check("closed: no more", said[2].startswith("false\t"), True)
    t.check("an instrument", said[3], "blit,fake supply,1,1\t3.301")
    t.check("a meter that powers the board", said[4], "true\t1000.0\t5000.0\ttrue\ttrue\ttrue")
    t.check("a switch nobody knows", "is no switched USB port" in said[5], True)
    log = []
    drive.wait_for(lambda: log.extend(h.heard()) or [l for l in log if l.startswith("DUT power")][-1:] == ["DUT power OFF"])  # (closed: its tool ends in its own time)
    t.check("the PPK2 at 1.8 V, its power off again after", ("voltage 1800" in log, [l for l in log if l.startswith("DUT power")][-1]), (True, "DUT power OFF"))


@bench
def test_a_missing_tool_is_named(t, h):
    # A program that is not there fails the test that needs it, by its name; the
    # others run.
    t.write(
        "fw/tests/bench.hw.lua",
        """local hw = blit.hardware
hw.test("bus", { boards = { "nucleo" } }, function(t) t:can() end)
hw.test("cut", { boards = { "feather" } }, function(t) t:usb_power(false) end)
hw.test("port", function(t) t:serial():write("ping\\n") end)
""",
    )
    os.remove(t.path("bin/candump"))
    os.remove(t.path("bin/ykushcmd"))
    b = h.blit(env={"BLIT_PROGRAM_DIRS": ""})
    out = b("workdir:%s;frame;testdump;%s;command:Run the tests;testdump;scandump" % (h.p, ARM))
    t.check("the rest ran", results(next(l for l in out if "+port" in l)), {"nucleo": "xbus -cut +port", "feather": "-bus xcut +port"})
    t.check("each named", ["candump is not installed" in " ".join(out), "ykushcmd is not installed" in " ".join(out)], [True, True])


@bench
def test_shared_with_the_rest_of_blit(t, h):
    # The board's serial monitor is open: a script has the port while it needs
    # it, through a flash (which has the board to itself), and the monitor has it
    # back after. A second script is told who has it.
    b = h.blit(h.p + "/main.c")
    b("workdir:%s;frame;runconfchoose:nucleo;command:Open the board's serial monitor;serialstate:open;%s" % (h.p, ARM))
    out = b(
        "lua:blit.async(function() local b = blit.hardware.board('nucleo') local p = b:serial() p:write('ping\\n') print(p:expect('pong %w+'))"
        " print(pcall(blit.hardware.serial, b.port)) b:flash({ force = true }) b:reset() print(p:expect('%w+ booted')) p:write('ping\\n') print(p:expect('pong %w+')) p:close() end);luawait"
    )
    said = [l.removeprefix("blit: ") for l in out]
    t.check("the port was the script's, before the flash and after", [l for l in said if l in ("pong nucleo", "nucleo booted")], ["pong nucleo", "nucleo booted", "pong nucleo"])
    t.check("a second open of it: refused, and why", [l for l in said if l.startswith("false\t")][0].endswith("a script's ttyACM1 has it already: close that first"), True)
    t.check("the monitor has it again", b("serialstate:open;desk")[-1], "port: the serial monitor on ttyACM1")
    t.check("in that order", [l.split(" --")[0] for l in h.heard()], ["nucleo heard ping", "probe-rs download", "probe-rs reset", "nucleo heard ping"])
    b("lua:blit.async(function() local p = blit.hardware.board('nucleo'):serial() p:write('ping\\n') error('a slip') end);luawait")
    t.check("a script that fails lets go of it too", (b("serialstate:open;desk")[-1], h.heard()), ("port: the serial monitor on ttyACM1", ["nucleo heard ping"]))

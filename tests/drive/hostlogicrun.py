"""The logic run here with its hardware calls made on a board
(src/app/apphostlogic.cpp): the thermostat of tests/hostlogic built by blit
and run against tests/fake-callboard.py, which plays what an emulated Arm
board (a Cortex-M3, over its serial port) and a RISC-V one (an FE310, through
a debug probe's gdb server and OpenOCD's) answered: the calls listed with
their times and those too slow marked; a save that builds and starts the logic
again, the board left as it is; a source that does not compile; a board with
another program; the calls replayed with no board; and a setup. No board, no
probe and no compiler for one is needed: only this machine's cc.
"""

import json
import os
import re
import shutil
import subprocess
import sys

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
RUN = "command:Run the logic here, its hardware calls on the board;hostlogicwait"


class Board:
    """tests/fake-callboard.py: `with Board(...) as board`."""

    def __init__(self, t, session, way, *more):
        self.log = t.path("board.log")
        self.where = t.path("board." + way)
        here = os.path.join(t.here, "hostlogic")
        self.p = subprocess.Popen([sys.executable, os.path.join(t.here, "fake-callboard.py"), os.path.join(here, session), self.log, way, self.where, *more], stdin=subprocess.PIPE, text=True)
        if not drive.wait_for(lambda: os.path.lexists(self.where)):
            self.end()
            raise RuntimeError("the board did not start")

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.end()

    def port(self):
        with open(self.where) as f:
            return f.read()

    def tell(self, word):
        self.p.stdin.write(word + "\n")
        self.p.stdin.flush()

    def count(self, word):
        with open(self.log) as f:
            return sum(line.split()[0] == word for line in f)

    def end(self):
        if self.p.poll() is None:
            self.p.terminate()
            self.p.wait()
            self.p.stdin.close()


def project(t, link, args=("6",), **more):
    """The sample in a folder of its own, its link and the logic's arguments; the folder."""
    if not shutil.which("cc"):
        t.skip("no C compiler")
    t.init(INIT)
    p = t.path("thermostat")
    shutil.rmtree(p, ignore_errors=True)
    for d in ("app", "hal", "board"):
        shutil.copytree(os.path.join(t.here, "hostlogic", d), p + "/" + d)
    with open(os.path.join(t.here, "hostlogic", "project.json")) as f:
        s = json.load(f)
    s["configs"][0].update(link=link, **more)
    s["configs"][0]["logic"]["args"] = list(args)
    t.write("thermostat/.blit/hostlogic.json", json.dumps(s))
    return p


def opened(t, p, *files):
    b = t.blit(*[p + "/" + f for f in files], size="1500x900", cwd=p)
    b("workdir:%s;settle;frame" % p)
    return b


def change(b, path, old, new):
    """The file edited in blit (`old` made `new`) and saved."""
    b("lua:blit.open('%s');settle;lua:for i, l in ipairs(blit.lines()) do if l:find('%s', 1, true) then blit.set_lines(0, i, i, {(l:gsub('%s', '%s'))}) end end;command:Save" % (path, old, old, new))


def calls(b, more=""):
    """The calls' tab, its lines."""
    out = b("hostlogicwait%s;hostlogicdump" % more)
    return out[next(i for i, l in enumerate(out) if ": the logic here" in l):] if any(": the logic here" in l for l in out) else out


def table(lines):
    """Each function called: its calls, and what is said of its times (which are this machine's: not compared)."""
    out = {}
    for l in lines[next(i for i, l in enumerate(lines) if l.startswith("Function ")) + 1:]:
        if not l:
            break
        m = re.match(r"(\w+) +(\d+) +(-|[\d.]+ \w+) +(-|[\d.]+ \w+) +([\d.]+) \w+(?:  (.*))?$", l)
        slow = re.sub(r"[\d.]+ (us|ms)", "T", m[6] or "")
        # (A Mac's pseudo-terminal can take longer for any call than the limit: then it is rightly said of each, and says nothing here.)
        alone = re.search(r"([\d.]+) ms by itself", m[6] or "")
        if alone and float(alone[1]) > float(m[5]) and m[1] != "hal_page_write":
            slow = ""
        out[m[1]] = m[2] + (" " + slow if slow.startswith("too slow") else "")
    return {k: v for k, v in out.items() if v != "0"}


def made(lines):
    """The calls themselves, the first first, without their times."""
    at = next(i for i, l in enumerate(lines) if l.startswith("Calls"))
    return [re.sub(r"^ *[\d.]+ s +[\d.]+ \w+  ", "", l) for l in lines[at + 1:] if l][::-1]


SIX = {"hal_led": "6", "hal_heater": "6", "hal_i2c_write": "1", "hal_i2c_read": "1", "hal_sensor_read": "6"}
FIRST = ["hal_i2c_write(address: 68, data: [f0 32], length: 2) = HAL_OK", "hal_i2c_read(address: 68, length: 4) = HAL_OK, data: [5a 00 32 10]",
         "hal_sensor_read() = HAL_OK, out: {centi_c: 1942, permille: 412, valid: true}", "hal_heater(percent: 52)", "hal_led(led: 1, on: true)"]


def test_an_arm_board_over_serial(t):
    """Its calls and their times, a save, a mistake, the declaration, one function alone, and the board let go of."""
    with Board(t, "arm-serial.session", "serial", "115200") as board:
        p = project(t, "serial:%s 115200" % board.where)
        b = opened(t, p, "app/control.c")
        b(RUN)
        now = calls(b, ":over")
        t.check("where the calls are made", now[0], "thermostat: the logic here, its hardware on the board, over board.serial, 115200 8N1")
        t.check("the functions, and the one too slow for the port", table(now), dict(SIX, hal_page_write="1 too slow for this link, which takes T by itself"))
        t.check("the first calls", made(now)[:5], FIRST)
        t.check("what is left out", [l for l in now if l.startswith("Left out")], ["Left out: hal_on_button, pressed is a function: the board cannot call the logic."])
        t.check("the board's port, had by it", [l for l in b("desk") if "hardware calls" in l], ["port: thermostat's hardware calls"])

        begun = board.count("begun")
        change(b, p + "/app/control.c", "GAIN 4", "GAIN 8")
        again = calls(b, ":over")
        t.check("a save: built and started again, the control changed", [c for c in made(again) if "heater" in c][0], "hal_heater(percent: 26)")
        t.check("the same functions", {k: v.split()[0] for k, v in table(again).items()}, dict(SIX, hal_page_write="1"))
        t.check("the board not begun again", board.count("begun"), begun)

        change(b, p + "/app/control.c", "/ GAIN", "/ NO_GAIN")
        bad = calls(b)
        t.check("a mistake", [l for l in bad if "compile" in l], ["the logic does not compile"])
        t.check("in the Problems list, at its line", any(re.search(r"control\.c:\d+.*NO_GAIN|NO_GAIN.*control\.c:\d+", l) for l in b("settle;frame;buildproblemsdump")), True)
        change(b, p + "/app/control.c", "NO_GAIN", "GAIN")
        t.check("put right", [l for l in calls(b, ":over") if "compile" in l], [])

        lines = calls(b)
        at = next(i for i, l in enumerate(lines) if l.startswith("hal_heater "))
        b("command:Show the hardware calls;frame;lua:blit.set_cursor(%d, 1);key:F;frame" % (at + 1))
        t.check("one function's calls alone", {c.split("(")[0] for c in made(calls(b))}, {"hal_heater"})
        t.check("its declaration", b.last("key:Return;settle;frame;lua:print(blit.info().name, blit.lines()[(blit.cursor())])"), "blit: hal.h\tvoid hal_heater(unsigned percent);")
        b("command:Stop the logic and let go of the board;settle;frame")
        t.check("let go of", [l for l in b("desk") if "hardware calls" in l] + b("hostlogicdump")[-1:], ["no logic runs here"])


def through(t, way):
    with Board(t, "riscv-probe.session", way, os.path.join(t.here, "hostlogic", "riscv.elf")) as board:
        p = project(t, "%s:127.0.0.1:%s" % (way, board.port()), elf=os.path.join(t.here, "hostlogic", "riscv.elf"))
        b = opened(t, p, "app/main.c")
        b(RUN)
        now = calls(b, ":over")
        t.check("through " + way, now[0].split("over ")[1].split(" at ")[0], "the %s server" % way)
        t.check("the calls", {k: v.split()[0] for k, v in table(now).items()}, dict(SIX, hal_page_write="1"))
        t.check("the slow one marked", next(bool(re.search("over its limit|too slow", l)) for l in now if l.startswith("hal_page_write ")), True)
        t.check("the sensor's answer", made(now)[1], FIRST[1])
        t.check("the processor stopped for each access", board.count("refused"), 0)


def test_a_riscv_board_through_a_gdb_server(t):
    through(t, "gdb")


def test_a_riscv_board_through_openocd(t):
    through(t, "openocd")


def test_a_board_with_another_program(t):
    """The logic waits for the board's program to be the one its header makes, and starts by itself then."""
    with Board(t, "arm-serial.session", "serial") as board:
        board.tell("another")
        p = project(t, "serial:" + board.where)
        b = opened(t, p, "app/main.c")
        b(RUN)
        for _ in range(100):
            now = calls(b)
            if any(l.startswith("Waiting") for l in now):
                break
            b("wait:100")
        t.check("what is waited for", [l for l in now if l.startswith("Waiting")], ["Waiting for the board: the board's program was built with another hardware header than the logic: build and flash it"])
        t.check("what is to be built", os.path.exists(p + "/board/calls/blit_board_calls.c"), True)
        t.check("nothing was run", board.count("call"), 0)
        board.tell("same")
        for _ in range(100):
            now = calls(b, ":over")
            if made(now):
                break
            b("wait:100")
        t.check("then the logic runs", {k: v.split()[0] for k, v in table(now).items()}, dict(SIX, hal_page_write="1"))


def test_replayed_with_no_board(t):
    """A run's calls kept, and answered from the recording once the board is gone; a change makes them differ."""
    with Board(t, "arm-serial.session", "serial") as board:
        p = project(t, "serial:" + board.where)
        b = opened(t, p, "app/control.c")
        b(RUN)
        first = made(calls(b, ":over"))
        b("command:Keep the recording of the hardware calls\u2026;settle;key:Return;settle;frame")
        t.check("kept in the project", os.path.exists(p + "/recordings/thermostat.calls"), True)
        b("command:Stop the logic and let go of the board;settle")
        board.end()
        b("command:Replay the recorded hardware calls\u2026;hostlogicwait;findwait;text:recordings;findwait;key:Return;settle")
        now = calls(b, ":over")
        t.check("from the recording", bool(re.match(r"thermostat: the logic here, its hardware answered from a recording of [\d-]+ [\d:]+ \(board\.serial, 115200 8N1\)$", now[0])), True)
        t.check("the same calls and answers", made(now), first)
        t.check("in its order", [l.split(". The")[0] for l in now if "in the recording's order" in l], ["21 calls answered in the recording's order, 0 out of it, 0 of it left"])
        t.check("the terminal before it closed", re.findall(r"(?:calls: )?thermostat(?=@)", " ".join(b("frame;layoutdump"))), ["calls: thermostat", "thermostat"])
        change(b, p + "/app/control.c", "GAIN 4", "GAIN 8")
        now = calls(b, ":over")
        t.check("a change of the logic, seen with no board", [l for l in now if l.startswith("The first")],
                ["The first that differs: call 4 is hal_heater(percent: 26), and the recording has hal_heater(percent: 52)."])


def test_set_up(t):
    """The header, the logic's sources without the hardware's, the link; the settings and the board's side written."""
    p = project(t, "serial")
    os.unlink(p + "/.blit/hostlogic.json")
    shutil.copy(p + "/board/hal.c", p + "/app/fake_hal.c")
    b = opened(t, p, "app/main.c")
    out = b("command:Set up logic to run here, its hardware on the board\u2026;hostlogicwait;findwait;finddump")
    t.check("the header that looks like the hardware's first", next(l for l in " ".join(out).split() if l.endswith(".h")), ">hal/hal.h")
    b("text:hal/hal.h;findwait;key:Return;hostlogicwait;findwait;text:app/main;findwait;key:Return;hostlogicwait;findwait;text:/dev/ttyACM9 9600;findwait;key:Return;hostlogicwait;settle;frame")
    with open(p + "/.blit/hostlogic.json") as f:
        s = json.load(f)
    t.check("what it wrote", s, {"active": "app", "configs": [
        {"name": "app", "logic": {"sources": ["app/main.c", "app/control.c"], "incdirs": ["app"]},
         "hardware": {"headers": ["hal/hal.h"], "board_files": "board_calls", "slow_ms": 5, "calls": {"hal_delay_ms": "here"}}, "link": "serial:/dev/ttyACM9 9600"}]})
    t.check("the board's side", sorted(os.listdir(p + "/board_calls")), ["blit_board.c", "blit_board.h", "blit_board_calls.c", "blit_wire.h"])


def test_choose(t):
    """Another configuration chosen: the file byte for byte as it was, the choice there at the next start."""
    t.init(INIT)
    t.write("p/a.c", "int main(void) { return 0; }\n")
    one = {"logic": {"sources": ["a.c"]}, "hardware": {"headers": ["hal.h"]}}
    t.write("p/.blit/hostlogic.json", json.dumps({"configs": [{"name": "bench", "link": "probe", **one}, {"name": "desk", "link": "serial", **one}]}))
    with open(t.path("p/.blit/hostlogic.json"), "rb") as f:
        committed = f.read()
    choose = "workdir:%s;frame;command:Choose the logic that runs here\u2026;frame;finddump" % t.path("p")
    out = "\n".join(t.once(choose + ";text:desk;frame;key:Return;settle", t.path("p/a.c")))
    t.check("the first, as the file names none", "\u25cf bench  \u00b7 probe" in out, True)
    with open(t.path("p/.blit/hostlogic.json"), "rb") as f:
        t.check("the file as it was", f.read() == committed, True)
    t.check("still chosen at the next start", "\u25cf desk   \u00b7 serial" in "\n".join(t.once(choose, t.path("p/a.c"))), True)


def test_a_folder_not_trusted(t):
    # What .blit/hostlogic.json builds and runs waits for the folder's trust.
    t.init(INIT)
    ran = t.path("p/ran.txt")
    t.write("p/a.c", "int main(void) { return 0; }\n")
    t.write("p/.blit/hostlogic.json", json.dumps({"configs": [{"name": "own", "logic": {"build": "echo build >> %s" % ran, "program": "logic"}, "hardware": {"headers": ["hal.h"]}, "link": "gdb:127.0.0.1:1"}]}))
    t.write("p/hal.h", "void led(int on);\n")
    out = "\n".join(t.once("workdir:%s;frame;settle;answer:no;%s;settle;asked" % (t.path("p"), RUN), t.path("p/a.c"), env={"BLIT_TRUST_PROJECTS": None}))
    t.check("asked, nothing run", ("Trust %s?" % t.path("p") in out, "echo build" in out, os.path.exists(ran), os.path.exists(t.path("p/.blit/hostlogic"))), (True, True, False, False))

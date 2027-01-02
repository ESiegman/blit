"""A PPK2's power trace (src/app/appppk2.cpp): "Record the board's current
with a PPK2..." runs blit's helper with a Python that has ppk2-api, and
follows the VCD it writes in a wave tab, the current a plot. Here the
helper's Python is this one, and ppk2-api a stand-in (tests/fake-ppk2/: no PPK2
is needed, and ppk2-api is not installed); with neither, the helper's
packages are offered for installing. And what is made of a recording, a
PPK2's or another meter's (apppower.cpp): sleeps, what woke the chip, and a
battery's life.
"""

import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import serial  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"


def setup(t, fake=True):
    t.init(INIT)
    t.env["HOME"] = t.path("home")
    os.makedirs(t.path("home"), exist_ok=True)
    os.makedirs(t.path("proj"), exist_ok=True)
    t.env["FAKE_PPK2_LOG"] = t.path("ppk2.log")
    if fake:
        # (A Python that finds the stand-in first: blit's own PYTHONPATH, for its plots, is its children's.)
        py = t.path("bin/python-ppk2")
        t.write("bin/python-ppk2", '#!/bin/sh\nPYTHONPATH="%s${PYTHONPATH:+:$PYTHONPATH}" exec "%s" "$@"\n' % (os.path.join(t.here, "fake-ppk2"), sys.executable), mode=0o755)
        t.env["BLIT_PPK2_PYTHON"] = py
    else:
        t.env.pop("BLIT_PPK2_PYTHON", None)


def git_in(t, where, *args):
    """git in the test's project, as somebody of its own."""
    e = dict(os.environ, GIT_AUTHOR_NAME="A", GIT_AUTHOR_EMAIL="a@example.com", GIT_COMMITTER_NAME="A", GIT_COMMITTER_EMAIL="a@example.com", GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM="1")
    return subprocess.run(["git", "-c", "maintenance.auto=false", "-c", "gc.auto=0", "-C", t.path(where)] + list(args), env=e, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout.strip()


def asked(t):
    try:
        with open(t.path("ppk2.log")) as f:
            return f.read().split("\n")[:-1]
    except OSError:
        return []


def test_recording(t):
    setup(t)
    b = t.blit(size="1600x1000")
    try:
        began = time.time_ns()
        b("workdir:" + t.path("proj") + ";frame;command:Record the board's current with a PPK2…;findwait;key:Return")
        time.sleep(1.5)  # (deliberate: a second and a half of recording, the stand-in's samples made as time goes)
        bar = r"Recording the PPK2's.*"
        t.check("in the status bar", re.search(bar, b.last("frame;statusdump")) is not None, True)
        t.check("and still, whatever else is said meanwhile", re.search(bar, b.last("lua:blit.notify('something else');frame;statusdump")) is not None, True)
        b("frame;wavewait;frame;wavewait")
        bus = b.last("timebusdump")
        origin = re.search(r"ppk2-[^:;]*\.vcd: linked, known, offset ([0-9]+)", bus)
        t.check("its VCD says when it began by the wall clock: on the time bus, linked, lined up with the logs", bool(origin) and began <= int(origin.group(1)) <= time.time_ns(), True)
        dump = b("wavedump")
        rows = [re.sub(r" = [^,]*", "", l).strip(">").strip() for l in dump[1:]]
        t.check(
            "the current a plot, its lowest and highest in each sample too; D0 to D7 as bits",
            rows,
            ["ppk2.current_uA, a plot 4 rows tall from 1000 to 5000", "ppk2.lowest_uA, a plot 4 rows tall from 1000 to 5000", "ppk2.highest_uA, a plot 4 rows tall from 1000 to 5000"]
            + ["ppk2.D%d" % k for k in range(8)],
        )
        t.check("the tab follows it", re.sub(r"[0-9.]+ m?s$", "T", dump[0].split(", view ")[-1] if dump else ""), "0 us to T")
        b("command:Stop recording the PPK2;settle")  # (settle: until the helper has ended)
        t.check("and gone once it has ended", re.search(bar, b.last("frame;statusdump")), None)
        t.check("the PPK2 asked: an ampere meter at 3.3 V, measured, then stopped", asked(t), ["open /dev/fakeppk2", "modifiers", "ampere meter", "voltage 3300", "start", "stop"])
    finally:
        b.close()


def test_energy_per_region(t):
    # Energy per region: the stand-in's D0 is high for 10 ms of every
    # 100 ms, at 5 mA, and the current 1 mA else; the board names D0. Each
    # pass is 5 mA x 3.3 V x 10 ms = 165 uJ, and the rest 1 mA.
    setup(t)
    t.write("proj/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { "chip": "STM32F411CEUx", "ppk2": { "D0": "radio send" } } } ] }\n')
    b = t.blit(size="1600x1000")
    try:
        b("workdir:" + t.path("proj") + ";frame;command:Record the board's current with a PPK2\u2026;findwait;key:Return")
        time.sleep(1.6)  # (deliberate: about sixteen of D0's passes recorded, the stand-in's samples made as time goes)
        # (settle: until the helper has ended, its recording written to its
        # end; read before, its last lines could be half written.)
        b("command:Stop recording the PPK2;settle")
        got = b("frame;settle;command:Show the energy per region (the PPK2's logic inputs);settle;docdump:30")
        text = "\n".join(got)
        rows = [l for l in got if l.lstrip(">").strip().startswith("| radio send") or "in no region" in l]
        norm = [re.sub(r"\| \d+ \|", "| N |", re.sub(r"\| [0-9.]+ (m?s|mJ|\u00b5J) \| [0-9.]+ (mJ|\u00b5J) \| [0-9.]+% \|", "| T | E | S |", l.lstrip(">").strip())) for l in rows]
        t.check(
            "D0 by the board's name: each pass 165 uJ at 5 mA; the rest at 1 mA",
            norm,
            ["| radio send | D0 | N | 165.0 \u00b5J | T | E | S | 5000.0 \u00b5A |", "| (in no region) | | | | T | E | S | 1000.0 \u00b5A |"],
        )
        t.check("at 3.3 V, the recording's", "At 3.30 V, over" in text and "(assumed" not in text, True)
        # The same recording as CSV: a column an input, D0's under the board's name.
        said = b("command:Save the PPK2 recording as CSV\u2026;key:ctrl+u;text:%s;key:Return;settle;toastdump" % t.path("proj/p.csv"))
        with open(t.path("proj/p.csv")) as f:
            head, *rows = [l.split(",") for l in f.read().splitlines()]
        t.check("as CSV: its columns", head, ["seconds", "current_uA", "lowest_uA", "highest_uA", "radio send"] + ["D%d" % k for k in range(1, 8)])
        currents = [r for r in rows if r[1]]
        t.check("each sample's current, D0 as it was then: 5 mA while it is high, 1 mA else", (len(currents) > 10000, {(float(r[1]), r[4]) for r in currents}), (True, {(5000.0, "1"), (1000.0, "0")}))
        t.check("in seconds, going up", all(float(a[0]) < float(b[0]) for a, b in zip(rows, rows[1:])) and 1 < float(rows[-1][0]) < 60, True)
        t.check("how many, said", any("Saved %d samples to" % len(currents) in l for l in said) or said, True)
        # The name taken: asked about, and what was there back with one undo.
        t.write("proj/p.csv", "mine\n")
        save = "command:Save the PPK2 recording as CSV\u2026;key:ctrl+u;text:%s;key:Return;settle;frame" % t.path("proj/p.csv")
        b("answer:no;" + save)
        t.check("taken: asked", (b.last("asked"), open(t.path("proj/p.csv")).read()), ("p.csv is there already, and has changed since blit wrote it. Write over it?", "mine\n"))
        b("answer:yes;" + save)
        t.check("written over", open(t.path("proj/p.csv")).readline().startswith("seconds,"), True)
        b("command:Undo the last change to files;settle;frame")
        t.check("back with one undo", (open(t.path("proj/p.csv")).read(), [f for f in os.listdir(t.path("proj")) if f.startswith(".blit-")]), ("mine\n", []))
    finally:
        b.close()


def test_energy_by_commit(t):
    # Joules a pass kept at the commit that was checked out as the PPK2
    # recorded, not the one the page is asked for at: recorded at the first
    # commit and worked out at the second, whose own recording (6 mA a pass,
    # not 5) then takes more, in "What changed".
    setup(t)
    t.tool("git")
    P = t.path("proj")
    t.write("proj/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { "chip": "STM32F411CEUx", "ppk2": { "D0": "radio send" } } } ] }\n')
    git_in(t, "proj", "init", "-q", "-b", "main")
    git_in(t, "proj", "add", "-A")
    git_in(t, "proj", "commit", "-q", "-m", "one")
    first = git_in(t, "proj", "rev-parse", "HEAD")[:10]
    record = "workdir:%s;frame;command:Record the board's current with a PPK2\u2026;findwait;key:Return" % P
    energy = "frame;settle;command:Show the energy per region (the PPK2's logic inputs);settle;docdump:30"
    b = t.blit(size="1600x1000")
    try:
        b(record)
        time.sleep(1.0)  # (deliberate: about ten of D0's passes, the stand-in's samples made as time goes)
        text = "\n".join(b(energy))
        t.check("still recording: kept at no commit yet", ("still recording" in text, "Kept at" in text), (True, False))
        b("command:Stop recording the PPK2;settle")
        git_in(t, "proj", "commit", "-q", "--allow-empty", "-m", "two")
        second = git_in(t, "proj", "rev-parse", "HEAD")[:10]
        t.check("worked out at the next commit: kept where it was recorded", re.findall(r"Kept at `(\w+)`", "\n".join(b(energy))), [first])
    finally:
        b.close()
    t.env["FAKE_PPK2_HIGH"] = "6000"
    b = t.blit(size="1600x1000")
    try:
        b(record)
        time.sleep(1.0)  # (deliberate: as above)
        b("command:Stop recording the PPK2;settle")
        t.check("the next one's own", re.findall(r"Kept at `(\w+)`", "\n".join(b(energy))), [second])
        md = b("command:What changed since the last commit;runswait;lsptext")[-1]
    finally:
        b.close()
    t.check("What changed: the two commits", "`%s` against `%s`" % (second, first) in md, True)
    t.check("What changed: each pass takes more", re.findall(r"\| energy a pass: radio send \|[^/]*", md), ["| energy a pass: radio send | 165 \u00b5J | 198 \u00b5J | +20.0% | worse | "])


# The stand-in's current is known: 5 mA for 10 ms of every 100 ms and 1 mA
# else, so 1.4 mA on average, and a 230 mAh battery lasts 230 / 1.4 = 164.3 hours.
BATTERY = '{ "battery": { "mAh": 230 }, "states": { "Stop": "1.5 mA" }, "wakes": { "radio send": "Radio" }, "log": { "names": { "4": "RTC alarm" } } }\n'


def lasts(lines):
    """The hours the page says the battery lasts (0: it does not)."""
    m = re.search(r"A 230 mAh battery lasts ([0-9.]+) (hours|days)", "\n".join(lines))
    return float(m.group(1)) * (24 if m.group(2) == "days" else 1) if m else 0


def test_battery_life(t):
    # From a PPK2: the sleeps named by what they draw, the wakings by the input that rose.
    setup(t)
    t.write("proj/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { "chip": "STM32F411CEUx", "ppk2": { "D0": "radio send" } } } ] }\n')
    t.write("proj/.blit/power.json", BATTERY)
    b = t.blit(size="1600x1000")
    try:
        b("workdir:" + t.path("proj") + ";frame;command:Record the board's current with a PPK2\u2026;findwait;key:Return")
        time.sleep(2.1)  # (deliberate: about twenty of its wakings recorded)
        b("command:Stop recording the PPK2;settle")
        b("frame;settle;command:Show sleep, wakes and battery life;settle")
        got = page(t)
        # (The recording ends anywhere in a tenth of a second: a waking more or less of twenty.)
        t.check("the battery's life, as worked out by hand (within a waking's worth)", abs(lasts(got) - 164.3) < 8 or got[:12], True)
        text = "\n".join(got)
        t.check("the sleeps by the state's name, at 1 mA", bool(re.search(r"\| Stop \| \d+ \| .* \| 1\.00 mA \|", text)) or got, True)
        t.check("what woke it, by the input the board names: 10 ms and 50 uC each time", bool(re.search(r"\| Radio \| \d+ \| 10 ms \| 10 ms \| 50\.0 \u00b5C \| 5\.00 mA \|", text)) or got, True)
        rows = [re.sub(r" = [^,]*", "", l).strip(">").strip() for l in b("frame;wavewait;frame;wavedump")[1:]]
        t.check("its waves: the state and what woke it over the current, then the inputs", rows[:3], ["power.state", "power.woken_by", "power.current_uA, a plot 4 rows tall from 1000 to 5000"])
        # From its waves, the same recording again (not the waves blit made of it).
        os.remove(max((os.path.join(numbers(t), f) for f in os.listdir(numbers(t)) if f.endswith(".md")), key=os.path.getmtime))
        b("command:Show sleep, wakes and battery life;settle")
        t.check("asked again from the waves", page(t), got)
        t.check("one page and one dump made", sorted(re.sub(r"[0-9]+", "N", f) for f in os.listdir(numbers(t)) if f.startswith("power-")), ["power-ppkN-N-N.md", "power-ppkN-N-N.vcd"])
    finally:
        b.close()


def page(t):
    """The page last written, its lines."""
    with open(max((os.path.join(numbers(t), f) for f in os.listdir(numbers(t)) if f.startswith("power-") and f.endswith(".md")), key=os.path.getmtime)) as f:
        return f.read().split("\n")


def numbers(t):
    for d, _, files in os.walk(t.dir):
        if os.path.basename(d) == "numbers" and any(f.startswith("power-") for f in files):
            return d
    return t.dir


def test_another_meter(t):
    # A meter's own CSV, in amps, opened; the log its board wrote, read beside it.
    setup(t)
    t.write("proj/.blit/power.json", BATTERY.replace('"log": {', '"log": { "file": "board.log",'))
    rows = ["time,current (A),voltage (V)"]
    log = []
    for i in range(20000):
        k = i % 1000
        rows.append("2026-12-23T14:02:%02d.%04dZ,%s,3.0" % (3 + i // 10000, i % 10000, "0.005" if 500 <= k < 600 else "0.001"))
        if k == 510:
            log.append("2026-12-23T14:02:%02d.%03dZ Wakeup cause: %s" % (3 + i // 10000, i % 10000 // 10, "4" if i > 1000 else "the button"))
        if k == 590:
            log.append("2026-12-23T14:02:%02d.%03dZ Entering stop" % (3 + i // 10000, i % 10000 // 10))
    t.write("proj/run 7.csv", "\n".join(rows) + "\n")
    t.write("proj/board.log", "\n".join(log) + "\n")
    b = t.blit(size="1600x1000")
    try:
        b("workdir:%s;frame;command:Open a current recording\u2026;findwait;key:ctrl+u;text:%s;key:Return;settle" % (t.path("proj"), t.path("proj/run 7.csv")))
        got = page(t)
        t.check("the same life from another meter", abs(lasts(got) - 230 / 1.4) < 1.65 or got[:12], True)
        woke = got[got.index("## What woke it"):got.index("## Each sleep and waking")]
        t.check("what woke it, from the log's lines", [l for l in woke if l.startswith("| ")][1:], ["| RTC alarm | 19 | 10 ms | 10 ms | 50.0 \u00b5C | 5.00 mA | 950 \u00b5C |", "| button | 1 | 10 ms | 10 ms | 50.0 \u00b5C | 5.00 mA | 50.0 \u00b5C |"])
        t.write("proj/.blit/power.json", '{ "battery": { "mah": 230 } }\n')
        t.check("a mistake in .blit/power.json is said", b("command:Open a current recording\u2026;findwait;key:ctrl+u;text:%s;key:Return;settle" % t.path("proj/run 7.csv"))[-1:], ['blit: .blit/power.json: "battery" has no "mah" (mAh, usable, self_discharge, volts, efficiency)'])
    finally:
        b.close()


def test_what_the_monitor_heard(t):
    # The board's serial monitor open beside the recording: its lines say what woke it.
    setup(t)
    dev = serial.Device(t)
    t.env.update({"BLIT_USB_ROOT": t.path("usb"), "BLIT_USB_DEV": t.path("dev")})
    t.write("proj/.blit/power.json", BATTERY)
    dev.start()
    b = t.blit(size="1600x1000")
    try:
        b("workdir:%s;frame;serial:%s;frame;serialstate:open;command:Record the board's current with a PPK2\u2026;findwait;key:Return" % (t.path("proj"), dev.port))
        time.sleep(0.6)  # (deliberate: recording as the board speaks)
        dev.tell("say Wakeup cause: 4\\n")
        b("termwait:cause")
        time.sleep(0.6)
        b("command:Stop recording the PPK2;settle;command:Show sleep, wakes and battery life;settle")
        got = page(t)
        t.check("one waking by the RTC", bool([l for l in got if re.search(r"\| RTC alarm \| 1 \| ", l)]) or got, True)
    finally:
        b.close()
        dev.stop()


def test_the_states_and_the_battery(t):
    setup(t)
    t.write("proj/platformio.ini", "[env:pico]\nplatform = raspberrypi\nboard = pico\nframework = arduino\n")
    b = t.blit(size="1200x800")
    try:
        got = b("workdir:%s;frame;settle;command:Show sleep, wakes and battery life;settle" % t.path("proj"))
        t.check("nothing recorded: how to", "No recording of a current yet" in "\n".join(got), True)
        b("command:Edit the sleep states and the battery;settle")
        t.check(".blit/power.json made, with an example in it", '"mAh": 230' in open(t.path("proj/.blit/power.json")).read(), True)
    finally:
        b.close()


def test_source_meter(t):
    setup(t)
    b = t.blit(size="1600x1000")
    try:
        b("workdir:" + t.path("proj") + ";frame;command:Record the board's current with a PPK2…;findwait;key:ctrl+u;text:source 1800;key:Return")
        time.sleep(0.5)  # (deliberate: half a second of recording)
        b("command:Stop recording the PPK2;settle")  # (settle: until the helper has ended, the board's power off)
        t.check("source 1800 typed: the PPK2 powers the board at 1.8 V, and stops powering it", asked(t), ["open /dev/fakeppk2", "modifiers", "source meter", "voltage 1800", "DUT power ON", "start", "stop", "DUT power OFF"])
    finally:
        b.close()


def test_source_meter_that_fails(t):
    # The PPK2 powers the board, and then neither starts to measure nor
    # stops: the power is turned off all the same.
    setup(t)
    t.env["FAKE_PPK2_FAILS"] = "start stop"
    t.once("workdir:%s;frame;command:Record the board's current with a PPK2…;findwait;key:ctrl+u;text:source 1800;key:Return;frame;messagewait:PPK2 stopped;frame;settle" % t.path("proj"))
    t.check("the power off", asked(t)[4:], ["DUT power ON", "start", "stop", "DUT power OFF"])


def test_no_ppk2(t):
    setup(t)
    t.env["FAKE_PPK2_NONE"] = "1"
    # (Waited for by what it says: settle does not wait on a helper that is
    # running, and on a busy runner its Python had not yet started and
    # failed when settle ended, GitHub's runner 2026-12-04.)
    got = t.once("workdir:%s;frame;command:Record the board's current with a PPK2…;findwait;key:Return;frame;messagewait:PPK2 stopped;frame;settle" % t.path("proj"))
    t.check("none plugged in: said", [l for l in got if "PPK2 stopped" in l][-1:], ["blit: The PPK2 stopped: No PPK2 is plugged in"])


def test_not_installed(t):
    setup(t, fake=False)
    got = t.once("workdir:%s;frame;command:Record the board's current with a PPK2…;findwait;key:Return;frame" % t.path("proj"))
    t.check("its packages not installed: said, and offered", [l for l in got if "PPK2 helper" in l][-1:], ["blit: The PPK2 helper's Python packages are not installed (ppk2-api, pyserial: blit offers to install them)"])
    t.check("the helper and its pins written", open(t.path("home/.local/share/blit/ppk2/requirements.txt")).read(), "ppk2-api==0.9.2\npyserial==3.5\n")

"""A PPK2's power trace (src/app/appppk2.cpp): "Record the board's current
with a PPK2..." runs blit's helper with a Python that has ppk2-api, and
follows the VCD it writes in a wave tab, the current a plot. Here the
helper's Python is this one, and ppk2-api a stand-in (tests/fake-ppk2/: no PPK2
is needed, and ppk2-api is not installed); with neither, the helper's
packages are offered for installing.
"""

import os
import re
import sys
import time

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

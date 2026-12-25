"""A simulator and a board compared, in the editor (src/app/appsimcompare.cpp):
what differs in a tab, a value left out from it and put back, the point's
source, the board's record kept; on two records, so that neither is needed,
and through the board's probe where QEMU and an Arm compiler are here. The
comparison itself is tests/simcompare_runs.py's.
"""

import json
import os
import shutil
import subprocess
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
GO = "command:Compare the simulator with the board;settle;simcomparewait;settle;frame;simcomparedump"
SIM = """blit compare record 1
title\tQEMU (test)
name\tQEMU
program\tapp.elf 1234
when\t2026-01-02 03:04:05
stop\tmain\t1\t0x100\tapp.c:2\tinterrupts
core\tr3\t32\t0x1
interrupt\tUART0\t64\t0x301
register\tTIM2.CNT\t32\t0x5
stop\ttick\t1\t0x200\tapp.c:4\tinterrupts
core\tr3\t32\t0x2
register\tTIM2.CNT\t32\t0x7
"""


def project(t):
    """A program, and a record a side with a core register, an interrupt and a counter that differ."""
    sys.path.insert(0, t.here)
    from boardsim_runs import small_elf
    t.init(INIT)
    t.write("p/app.c", "int x;\nint main(void) {\n}\nvoid tick(void) {}\n")
    small_elf(t.path("p/app.elf"), 40, 0x20000010)
    t.write("p/sim.record", SIM)
    t.write("p/board.record", SIM.replace("QEMU (test)", "the board (test)").replace("QEMU", "the board").replace("UART0\t64\t0x301", "UART0\t64\t0x303").replace("0x5", "0x9").replace("r3\t32\t0x1", "r3\t32\t0xa").replace("CNT\t32\t0x7", "CNT\t32\t0x8"))
    config(t, points=["0x20000010"])
    return t.path("p")


def config(t, **more):
    t.write("p/.blit/simcompare.json", json.dumps({"simulator": "sim.record", "board": "board.record", "program": "app.elf", **more}))


def left_out(t):
    with open(t.path("p/.blit/simcompare.json")) as f:
        return json.load(f)["leave_out"]


def opened(t, p, env=None):
    b = t.blit(os.path.join(p, "app.c"), size="1400x800", env=env or {}, cwd=p)
    b("workdir:%s;settle;frame" % p)
    return b


def tab(b, script):
    """The tab as the script leaves it, without what blit says beside it."""
    return "\n".join(l for l in b(script) if not l.startswith("blit: "))


def on(said, text):
    """Keys that put the cursor on the tab's line with this in it."""
    return ("key:cmd+Up;" if sys.platform == "darwin" else "key:ctrl+Home;") + "key:Down;" * next(i for i, l in enumerate(said.split("\n")) if text in l)


def test_what_differs(t):
    """The two at each point; a value left out, for good and at one point, listed, and put back."""
    p = project(t)
    b = opened(t, p)
    said = tab(b, GO)
    for want in ("QEMU (test), as it was on 2026", "They differ at 2 of 2 points", "main  app.c:2", "core.r3", "0x0000000a", "on, priority 3, pending", "x leaves out"):
        t.check("said: " + want, want in said, True)
    again = tab(b, on(said, "TIM2.CNT") + "key:x;settle;frame;simcomparedump")
    t.check("it is gone from both points", "TIM2.CNT" in again, False)
    t.check("and written down", left_out(t), ["TIM2.CNT"])
    t.check("said", "Left out from now on: TIM2.CNT" in b.last("toastdump"), True)
    one = tab(b, on(again, "core.r3") + "key:shift+x;settle;frame;simcomparedump")
    t.check("at its point alone", left_out(t), ["TIM2.CNT", "core.r3 at main"])
    t.check("the other point is the same now", "1 of 2 points" in one, True)
    shown = tab(b, "key:l;settle;frame;simcomparedump")
    t.check("listed", "left out" in shown and "TIM2.CNT" in shown, True)
    tab(b, on(shown, "TIM2.CNT") + "key:x;settle;frame;simcomparedump")
    t.check("put back", left_out(t), ["core.r3 at main"])
    # Its file, to be edited.
    b("command:Edit how the simulator and the board are compared;settle;frame")
    t.check("the file in front", b.last("lua:print(blit.info(0).name)").split()[-1].endswith("simcompare.json"), True)


def test_the_source_and_the_record(t):
    """Enter goes to a point's line; k keeps the board's record; the last comparison is shown again with nothing run."""
    p = project(t)
    b = opened(t, p)
    said = tab(b, GO)
    b("key:k;settle;key:Return;settle;frame")
    with open(t.path("p/recordings/board.record")) as f:
        t.check("the board's record kept", f.read().split("\n")[1], "title\tthe board (test), as it was on 2026-01-02 03:04:05")
    b(on(said, "tick  app.c:4") + "key:Return;settle;frame")
    t.check("its source", b.last("statusdump").count("app.c") > 0 or b.last("tabsdump").count("app.c") > 0, True)
    c = opened(t, p)
    t.check("nothing compared yet", "nothing is compared" in c.last("simcomparedump"), True)
    t.check("the last one", "They differ at 2 of 2 points" in tab(c, "command:Show what differed between the simulator and the board;settle;simcomparewait;settle;frame;simcomparedump"), True)
    t.check("the board as it was", "They differ at 2 of 2 points" in tab(c, "command:Compare the simulator with the board as it was;settle;simcomparewait;settle;frame;simcomparedump"), True)


def test_what_is_missing(t):
    """No point, a configuration that says nothing, a board that has none: each said, with the way out."""
    p = project(t)
    config(t)
    b = opened(t, p)
    b(GO)
    t.check("where?", "Where are the two to be compared?" in b.last("toastdump"), True)
    config(t, point=1)
    b(GO)
    t.check("not known", '"point" is not known' in b.last("toastdump"), True)
    config(t, points=["main"], board="probe")
    b(GO)
    t.check("no board", "No run configuration with a board" in b.last("toastdump"), True)
    config(t, points=["nowhere"])
    t.check("no such function", "the program has no function nowhere" in tab(b, GO), True)
    t.check("nor a record", "The board has not been looked at yet" in b.last("command:Compare the simulator with the board as it was;settle;toastdump"), True)


def test_through_the_probe(t):
    """A run configuration's board, its breakpoint the point, the simulator beside it."""
    cc = "arm-none-eabi-gcc"
    if not shutil.which(cc) or not shutil.which("qemu-system-arm"):
        return
    t.init(INIT)
    here = os.path.join(t.here, "simcompare")
    os.makedirs(t.path("p/.blit"))
    shutil.copy(os.path.join(here, "app.c"), t.path("p"))
    shutil.copy(os.path.join(t.here, "registers", "arm.svd"), t.path("p/chip.svd"))
    for elf, more in (("app.elf", "-O1"), ("other.elf", "-Os")):
        subprocess.run([cc, "-mthumb", "-mcpu=cortex-m3", "-T", os.path.join(t.here, "boards", "cm.ld"), "-g", more, "-ffreestanding", "-nostdlib", "-nostartfiles", "-Wl,--no-warn-rwx-segments", "-o", elf, "app.c"], cwd=t.path("p"), check=True)
    t.write("p/.blit/run.json", json.dumps({"configurations": [{"name": "fw", "program": "app.elf", "board": {"chip": "test", "svd": "chip.svd", "flash": {"interface": "stlink", "target": "test"}, "debug": {"preset": "openocd"}}}]}))
    t.write("p/.blit/simcompare.json", '{ "simulator": "qemu:mps2-an385", "leave_out": ["TIMER0.VALUE"] }')
    env = {"PATH": os.path.join(here, "bin") + os.pathsep + t.env["PATH"], "COMPARE_QEMU": "qemu-system-arm -M mps2-an385 -display none -serial null -monitor null -kernel app.elf"}
    with open(t.path("p/app.c")) as f:
        line = 1 + next(i for i, l in enumerate(f) if "count += n" in l)
    b = opened(t, t.path("p"), env)
    said = tab(b, "break:%d;settle;" % line + GO)
    for want in ("the board (test, openocd)", "The same at the one point", "app.c:%d" % line):
        t.check("said: " + want, want in said, True)
    env["COMPARE_QEMU"] = env["COMPARE_QEMU"].replace("app.elf", "other.elf")
    b = opened(t, t.path("p"), env)
    said = tab(b, "break:%d;settle;" % line + GO)
    t.check("another program", "flash it first" in said, True)
    t.check("flashing offered", "[Flash and compare]" in b.last("toastdump"), True)

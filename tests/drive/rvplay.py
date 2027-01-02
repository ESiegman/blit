"""Step through RISC-V assembly on a model core: the page of a program as the
teaching core runs it, its keys, a value set by hand, the predictors, an
instruction it has not, the project's own by their models, and the reset.
What the core does is tests/rvcore_test.cpp's to check, against QEMU.
"""

import os

OPEN = "command:Step through RISC-V assembly on a model core;frame;"
SUM = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "rvcore", "sum.s")


def setup(t, text=None, name="p/sum.s"):
    t.init("blit.opt.editor.modal = false\n")
    with open(SUM) as f:
        return t.write(name, text or f.read())


def rows(line):
    return [" ".join(r.split()) for r in line.split(" / ")]


def pages(t, path, script, size="1500x900"):
    """Each lsptext's rows, the spaces in them made one."""
    return [rows(l) for l in t.once("workdir:%s;frame;%s" % (t.path("p"), script), path, size=size) if " / " in l]


def now(page):
    """Where it is, and the row under it: why it stopped, or what is next."""
    return page[1] + " " + page[2]


def one(page, part):
    return [r for r in page if part in r][:1]


def test_steps_and_back(t):
    p = setup(t)
    out = pages(t, p, OPEN + "lsptext;key:s;key:s;frame;lsptext;key:b;frame;lsptext;key:c;frame;lsptext;key:r;frame;lsptext")
    t.check("the program is in, before its first step", (out[0][0], out[0][1]), ("sum.s on the RV32I teaching core, model 1 (its cycles are not a chip's)", "Step 0 pc 0x1000"))
    t.check("two steps: where it is, a store on the stack", (out[1][1], len(one(out[1], "stored 4 bytes at 0xfffc"))), ("Step 2 pc 0x1008", 1))
    t.check("one back", out[2][1], "Step 1 of 2 pc 0x1004")
    t.check("run to its end", now(out[3]), "Step 37 pc 0x0 The program has returned: a0 is 19")
    t.check("reset: as it was", out[4], out[0])


def test_predictors_change_only_cycles(t):
    p = setup(t)
    pick = "key:p;frame;text:%s;key:Return;frame;lsptext;"
    out = pages(t, p, OPEN + "key:c;frame;" + pick % "no guess" + pick % "goes back" + pick % "last time")
    t.check("what was guessed", [one(o, "Branches guessed:")[0].split(" ")[2] for o in out], ["no", "taken", "as"])
    cycles = [one(o, "cycles for")[0].split(" ")[0] for o in out]
    t.check("other cycles", len(set(cycles)), 3)
    t.check("the same steps and end", [now(o) for o in out], ["Step 37 pc 0x0 The program has returned: a0 is 19"] * 3)

    def registers(page):
        at = [i for i, r in enumerate(page) if r.startswith("Instructions")][0]
        return page[at:at + 17]

    t.check("the same registers", [registers(o) == registers(out[0]) for o in out], [True] * 3)


def test_set_by_hand(t):
    p = setup(t)
    edit = "key:e;frame;key:cmd+a;text:%s;key:Return;frame;"
    out = pages(t, p, OPEN + edit % "count = 1" + "lsptext;key:c;frame;lsptext;" + edit % "q9 = 1" + "key:Escape;frame;lsptext")
    t.check("a word set is a step", (out[0][1], len(one(out[0], "set 4 bytes at 0x400c: 0x3 is now 0x1"))), ("Step 1 pc 0x1000", 1))
    t.check("and the program uses it", now(out[1]), "Step 25 pc 0x0 The program has returned: a0 is 7")
    t.check("a name there is none of: nothing set", out[2], out[1])


def test_unsupported_halts(t):
    p = setup(t, "main: li a0, 3\n mul a0, a0, a0\n ret\n")
    out = pages(t, p, OPEN + "key:c;frame;lsptext;key:s;frame;lsptext;key:b;frame;lsptext")
    halted = "Step 1 pc 0x1004 Halted: Not RV32I: 0x02a50533 is the M extension's (multiply, divide)"
    t.check("halted, and why", now(out[0]), halted)
    t.check("it goes no further", now(out[1]), halted)
    t.check("back from it", out[2][1], "Step 0 of 1 pc 0x1000")


def test_project_models(t):
    p = setup(t, "main: li a0, -3\n li a1, 5\n sat.add a0, a0, a1\n ret\n")
    model = '{"instructions": [{"set": "riscv", "syntax": "sat.add {rd}, {rs1}, {rs2}", "encoding": "0000000 rs2 rs1 000 rd 0001011"%s}]}\n'
    t.write("p/.blit/instructions.json", model % "")
    out = pages(t, p, OPEN + "key:c;frame;lsptext")
    t.check("one with no model halts it", now(out[0]).split(" Halted: ")[-1], 'sat.add at 0x1008 has no "model" that works in .blit/instructions.json: what it does is not known')
    t.write("p/.blit/instructions.json", model % ', "model": {"gives": "min(rs1 + rs2, 100)", "cycles": 2}')
    out = pages(t, p, OPEN + "key:s;key:s;key:s;frame;lsptext")
    t.check("by its model", (len(one(out[0], "a0: 0xfffffffd is now 0x2")), len(one(out[0], "by the model in .blit/instructions.json, 2 cycles long"))), (1, 1))


def test_wrong_and_put_right(t):
    p = setup(t, "main: frob a0\n ret\n")
    out = pages(t, p, OPEN + "lsptext")
    t.check("what is wrong, at its line", len(one(out[0], 'line 1 RV32I has no instruction "frob"')), 1)
    # (Enter goes to the line; put right there, r puts it in.)
    fix = "key:Return;frame;key:Home;key:shift+End;text:main: li a0, 6;frame;"
    out = pages(t, p, OPEN + fix + "command:Step through RISC-V assembly on a model core;frame;key:c;frame;lsptext")
    t.check("put right", now(out[0]), "Step 2 pc 0x0 The program has returned: a0 is 6")


def test_example(t):
    t.init("blit.opt.editor.modal = false\n")
    p = t.write("p/notes.txt", "words\n")
    out = pages(t, p, OPEN + "key:c;frame;lsptext")
    t.check("no assembly in front: an example", (out[0][0], now(out[0]).split(" ", 4)[-1]), ("The untitled program on the RV32I teaching core, model 1 (its cycles are not a chip's)", "The program has returned: a0 is 41"))


def test_narrow(t):
    p = setup(t)
    out = pages(t, p, OPEN + "key:s;frame;lsptext", size="700x900")
    heads = [r.split(" ")[0] for r in out[0] if r.split(" ")[0] in ("Instructions", "Registers", "Steps", "Stack", "Memory", "The")]
    t.check("one pane under the other", heads, ["Instructions", "Registers", "Steps", "Stack", "Memory", "The"])


def test_run_to_and_go_to(t):
    p = setup(t)
    # (The page opens with the cursor on the next instruction, the first.)
    out = pages(t, p, OPEN + "key:Down;key:Down;key:t;frame;lsptext;key:m;frame;key:cmd+a;text:total;key:Return;frame;lsptext")
    t.check("to the instruction the cursor is on", out[0][1], "Step 2 pc 0x1008")
    t.check("the memory at a label", [r.split(" ")[:2] for r in out[1] if r.startswith("0x4010 ")], [["0x4010", "00000000"]])


def test_text_changed_since(t):
    p = setup(t, "main: li a0, 3\n ret\n")
    out = pages(t, p, OPEN + "key:Return;frame;key:Home;key:shift+End;text:main: li a0, 8;frame;command:Step through RISC-V assembly on a model core;frame;key:c;frame;lsptext")
    t.check("the command again takes the text as it is now", now(out[0]), "Step 2 pc 0x0 The program has returned: a0 is 8")


def test_no_hardware_touched(t):
    """A project with a board: every tool that reaches one writes to a log,
    which running, a value set by hand and the reset leave empty."""
    p = setup(t)
    for tool in ("openocd", "probe-rs", "st-flash", "st-info", "st-util", "JLinkExe", "JLinkGDBServer", "pyocd", "gdb", "arm-none-eabi-gdb", "riscv64-elf-gdb", "esptool", "openFPGALoader", "picotool"):
        t.write("bin/" + tool, '#!/bin/sh\necho "%s $*" >>"%s"\nexit 1\n' % (tool, t.path("log")), 0o755)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env["PATH"]
    t.write("p/build/fw.elf", "not one")
    t.write("p/.blit/run.json", '{"configurations": [{"name": "fw", "program": "build/fw.elf", "board": {"probe": {"kind": "stlink", "serial": "0123456789", "usb": "0483:374e"}, "chip": "STM32F411CEUx", "elf": "build/fw.elf"}}]}\n')

    def log():
        return open(t.path("log")).read() if os.path.exists(t.path("log")) else ""

    out = pages(t, p, OPEN + "lsptext;key:c;frame;key:e;frame;key:cmd+a;text:0x4000 = 9;key:Return;frame;lsptext;key:r;frame;lsptext")
    t.check("a word changed, then as it was", (len(one(out[1], "0x4000 00000009")), out[2]), (1, out[0]))
    t.check("no tool was run", log(), "")
    # (And they would have said so.)
    t.once("workdir:%s;frame;command:Flash the board;flashwait;buildwait;wait:300" % t.path("p"), p)
    t.check("flashing runs one", log() != "", True)

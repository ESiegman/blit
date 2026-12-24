#!/usr/bin/env python3
"""Stands in for Veryl, sbt and an Amaranth project's Python in the tests
(tests/drive/hdllangs.py): run as NAME (veryl, sbt, python) in a project made
from tests/hdlgen's sources, it does what the tool did with them: with
"totl" written in a source, the tool's own error for it
(output/edit-NAME.txt), else the files it wrote (its Verilog, its map, its
dump), copied, and the lines it said.

  fake-hdlgen.py NAME ARGS...
"""

import os
import shutil
import sys

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "hdlgen")


def say(name):
    with open(os.path.join(HERE, "output", name + ".txt"), encoding="utf-8") as f:
        sys.stdout.write(f.read().replace("@ROOT@", os.getcwd()))


def wrong(*sources):
    for s in sources:
        with open(s, encoding="utf-8") as f:
            if "totl" in f.read():
                return True
    return False


def give(kind, name, to=None):
    """A file the tool wrote, into the project (its own paths in it)."""
    to = to or name
    if os.path.dirname(to):
        os.makedirs(os.path.dirname(to), exist_ok=True)
    source = os.path.join(HERE, kind, name)
    if name.endswith(".vcd") or name.endswith(".map"):
        shutil.copy(source, to)
        return
    with open(source, encoding="utf-8") as f, open(to, "w", encoding="utf-8") as g:
        g.write(f.read().replace("@ROOT@", os.getcwd()))


def veryl(args):
    if wrong("src/counter.veryl"):
        say("edit-veryl")
        return 1
    for f in sorted(os.listdir(os.path.join(HERE, "veryl", "target"))):
        give("veryl", "target/" + f)
    if args[:1] != ["test"]:
        print("[INFO ]       Output filelist (%s/counter.f)" % os.getcwd())
        return 0
    if "--wave" in args:
        give("veryl", "test_native.vcd", "src/test_native.vcd")
        print("[INFO ]        Dumping waveform to %s/src/test_native.vcd" % os.getcwd())
    print("[INFO ]    Executing test (test_native)")
    print("[ERROR]       Failed test (test_native): led is wrong again")  # (as it does: the counter goes on)
    print("[ERROR]    Completed tests : 0 passed, 1 failed")
    return 1


def sbt(args):
    if wrong("hw/spinal/counter/Counter.scala"):
        say("edit-sbt")
        return 1
    if args == ["runMain counter.TopVerilog"]:
        give("spinal", "hw/gen/Top.v")
        print("[info] running (fork) counter.TopVerilog")
        print("[info] [Progress] at 0.302 : Generate Verilog to hw/gen")
        print("[info] [Done] at 0.376")
    elif args == ["runMain counter.TopSim"]:
        give("spinal", "simWorkspace/Top/rtl/Top.v")
        give("spinal", "simWorkspace/Top/test/wave.vcd")
        print("[info] running (fork) counter.TopSim")
        print("[info] [Progress] Start Top test simulation with seed 731151097")
        print("[info] [Done] Simulation done in 33.815 ms")
    else:
        print("[error] Not a valid command: " + " ".join(args))
        return 1
    print("[success] Total time: 1 s")
    return 0


def python(args):
    if args[:1] != ["counter.py"] and args[:1] != ["sim_counter.py"] and not (args[:1] == ["-c"] and "amaranth" in args[1]):
        os.execv(sys.executable, [sys.executable] + args)  # (something else asked of it: its version, as blit does)
    if args[:1] == ["-c"]:  # (a component's Verilog written: the file, its name, where to)
        args = args[2:]
    if wrong("counter.py"):
        say("edit-amaranth")
        return 1
    if args == ["sim_counter.py"]:
        give("amaranth", "counter.vcd")
    else:
        give("amaranth", "top.v", args[2] if len(args) == 3 else "top.v")
    return 0


if __name__ == "__main__":
    sys.exit({"veryl": veryl, "sbt": sbt, "python": python}[sys.argv[1]](sys.argv[2:]))

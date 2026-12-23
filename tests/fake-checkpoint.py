"""A stand-in for Icarus Verilog in a run with checkpoints
(tests/drive/checkpoint.py), by the name it is run by: iverilog keeps what
the counter's source adds each clock, vvp simulates that counter and does
what src/editor/checkpoint/blit_checkpoint_vpi.c does (saves its register at
the times plan.txt says, goes on from one saved, says what is new), and
iverilog-vpi and cc do nothing. A project with a file UNUSABLE in it has
its restarts refused, one with FAILS does not build.
"""

import os
import re
import sys


def compile(args):
    if os.path.exists("FAILS"):
        sys.exit("rtl/counter.v:3: syntax error")
    out = args[args.index("-o") + 1]
    with open("rtl/counter.v") as f:
        text = f.read()
    with open(out, "w") as f:
        f.write(re.search(r"q <= q \+ (\d+)", text)[1] + (" new" if "extra" in text else ""))


def simulate(args):
    run = os.environ["BLIT_CHECKPOINTS"]
    with open(next(a for a in args if a.endswith("sim.vvp"))) as f:
        step, new = (f.read() + " ").split(" ")[:2]
    with open(run + "/plan.txt") as f:
        plan = dict(line.split() for line in f)
    q, start, shown = 0, 0, None
    if "from" in plan:
        if os.path.exists("UNUSABLE"):
            with open(run + "/unusable.txt", "w") as f:
                f.write("the testbench did not do as it did in the run the checkpoint is of\n")
            return 97
        with open(run + "/" + plan["from"]) as f:
            start = int(f.readline().split()[1])
            q = int(f.readline().split()[3], 16)
        with open(run + "/restored.txt", "w") as f:
            f.write("time %d -9\n%sback 1\n" % (start, "new tb.u.extra 3 1 starts 5\n" if new else ""))
        print("checkpoint: the design goes on from its state at %d" % start)
    every = int(plan.get("every", 0)) // 10**6
    waves = ["$timescale 1ns $end", "$scope module tb $end", "$var reg 1 ! clk $end", "$var wire 8 # q [7:0] $end", "$var wire 1 $ blit_z_u $end", "$upscope $end", "$enddefinitions $end"]
    saved = 0
    for t in range(0, 105, 5):
        if t > start and t % 10 == 5:
            q = (q + int(step)) % 256
        if t >= start:
            waves += ["#%d" % t, "%d!" % (t % 10 == 5)] + (["b%s #" % format(q, "b")] if q != shown else [])
            shown = q
        if every and t and t % every == 0 and not start:
            saved += 1
            with open(run + "/state-%d.txt" % saved, "w") as f:
                f.write("time %d -9\ntb.u.q 8 1 %x\n" % (t, q))
    with open(run + "/raw.vcd", "w") as f:
        f.write("\n".join(waves) + "\n")
    print("q is %d" % q)
    return 0


if __name__ == "__main__":
    how = sys.argv[1]
    if how == "iverilog" and "-o" in sys.argv:
        compile(sys.argv)
    sys.exit(simulate(sys.argv) if how == "vvp" else 0)

"""Firmware against the simulated design (appcosim.cpp, cosim.hpp), on the
timer of tests/cosim behind three buses and the driver written for the chip:
a co-simulation set up for a module (its bench, the firmware and its
handler found, the registers' base from the firmware or a register map);
run, its waves opened; and what is missing said. The simulators are real
where they are installed (that each bus works in each of them is
tests/cosim_runs.py's; the debugger's part is cosimdebug.py's).
"""

import json
import os
import re
import shutil

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
SIMULATORS = {"icarus": "iverilog", "verilator": "verilator"}


def simulators(t):
    here = [s for s, program in SIMULATORS.items() if shutil.which(program)]
    if not here:
        t.skip("no Icarus or Verilator")
    return here


def project(t, name="soc", simulator="auto", config=None):
    t.init(INIT + 'blit.opt.hdl.simulator = "%s"\n' % simulator)
    p = t.path(name)
    shutil.rmtree(p, ignore_errors=True)
    os.makedirs(p + "/rtl")
    os.makedirs(p + "/fw")
    shutil.copy(os.path.join(t.here, "cosim", "timer.sv"), p + "/rtl/")
    for f in ("main.c", "timer.c", "timer.h"):
        shutil.copy(os.path.join(t.here, "cosim", f), p + "/fw/")
    t.write(name + "/files.f", "rtl/timer.sv\n")
    if config:
        t.write(name + "/.blit/cosim.json", json.dumps(config))
    return p


def run(t, script, *files, **kw):
    kw.setdefault("size", "1700x950")
    return [l.replace(t.dir, "@") for l in t.once(script, *files, **kw) if not l.startswith("[")]


def said(lines):
    return [l[6:] for l in lines if l.startswith("blit: ")]


def set_up(t, p, module, more=""):
    """The commands that set one up for a module, the registers' base as it is guessed."""
    return "workdir:%s;command:Set up a co-simulation for a module…;findwait;text:%s;findwait;key:Return;cosimwait;settle;%s" % (p, module, more)


def test_set_up(t):
    simulator = simulators(t)[0]
    p = project(t, simulator=simulator)
    out = run(t, "workdir:%s;command:Set up a co-simulation for a module…;findwait;finddump" % p, p + "/rtl/timer.sv")
    rows = sorted(re.findall(r"timer_\w+ +(?:AXI|Wishbone|APB), interrupt \w+", " ".join(out)))
    t.check("the modules with a bus, and it", rows, ["timer_apb  APB, interrupt irq", "timer_axi  AXI, interrupt irq", "timer_wb  Wishbone, interrupt irq_o"])
    out = run(t, set_up(t, p, "timer_wb", "finddump;key:Return;cosimwait;settle;tabsdump"), p + "/rtl/timer.sv")
    t.check("where the registers are asked, the firmware's base there", any("0x40000000" in l for l in out), True)
    t.check("said", [l for l in said(out) if "set up" in l], ["timer_wb is set up, in %s, its bench cosim/timer_wb_cosim.sv" % simulator.capitalize()])
    with open(p + "/.blit/cosim.json") as f:
        got = json.load(f)
    t.check("the configuration", got, {"active": "timer_wb", "configs": [{
        "name": "timer_wb",
        "design": {"simulator": simulator, "top": "timer_wb_cosim", "files": ["rtl/timer.sv", "cosim/timer_wb_cosim.sv"]},
        "firmware": {"sources": ["fw/main.c", "fw/timer.c"], "incdirs": ["fw"]},
        "registers": [{"base": "0x40000000", "size": "0x00001000"}],
        "interrupts": [{"line": 0, "handler": "timer_isr"}]}]})
    with open(p + "/cosim/timer_wb_cosim.sv") as f:
        t.check("the bench", "blit_cosim_wb #(.DATA(32), .ADDR(12)) firmware (" in f.read(), True)
    if shutil.which("verilator"):  # (the bench linted with what it is run with: nothing said of it, the design's own two left)
        out = run(t, "workdir:%s;problemswait:Lint (verilator);problemsdump" % p, p + "/cosim/timer_wb_cosim.sv", cwd=p)
        t.check("the bench's lint", re.findall(r"file (\S+)|\w (\d+:\d+) ", out[-1]), [("rtl/timer.sv", ""), ("", "9:25"), ("", "12:25")])
    # A second one, for the other bus: the first stays, and is not chosen now.
    # The project's register map says where the registers are: nothing asked.
    t.write("soc/timer.rdl", "addrmap timer { reg { field { sw=rw; hw=r; } en[0:0]; field { sw=rw; hw=r; } irq_en[1:1]; } ctrl @0x0; reg { field { sw=rw; hw=r; } value[31:0]; } load @0x4; };\n")
    t.write("soc/.blit/registers.json", json.dumps({"maps": [{"file": "timer.rdl", "name": "timer0", "base": "0x40000000"}]}))
    run(t, set_up(t, p, "timer_axi"), p + "/rtl/timer.sv")
    with open(p + "/.blit/cosim.json") as f:
        got = json.load(f)
    t.check("two of them", (got["active"], [c["name"] for c in got["configs"]], "registers" in got["configs"][1]), ("timer_wb", ["timer_wb", "timer_axi"], False))
    with open(p + "/.blit/cosim.json", "rb") as f:
        committed = f.read()
    out = run(t, "workdir:%s;command:Choose the co-simulation…;findwait;finddump;text:timer_wb;findwait;key:Return;settle" % p)
    t.check("the chosen one marked", [bool(re.search(r"● timer_axi +· timer_axi_cosim, \w+", " ".join(out)))], [True])
    t.check("another chosen", said(out)[-1:], ["Co-simulation: timer_wb"])
    with open(p + "/.blit/cosim.json", "rb") as f:
        t.check("the file as it was", f.read() == committed, True)
    out = run(t, "workdir:%s;command:Choose the co-simulation…;findwait;finddump" % p)
    t.check("still chosen at the next start", [bool(re.search(r"● timer_wb +· ", " ".join(out)))], [True])


def config(simulator, bus="axi", **design):
    return {"configs": [{
        "name": "timer",
        "design": {"simulator": simulator, "top": "timer_%s_cosim" % bus, "files": ["rtl/timer.sv", "cosim/timer_%s_cosim.sv" % bus], **design},
        "firmware": {"sources": ["fw/main.c", "fw/timer.c"], "incdirs": ["fw"]},
        "registers": [{"base": "0x40000000", "size": "0x1000"}],
        "interrupts": [{"line": 0, "handler": "timer_isr"}]}]}


def with_bench(t, bus, simulator, **design):
    """A project already set up: its bench made by blit, its configuration given."""
    p = project(t, simulator=simulator)
    run(t, set_up(t, p, "timer_" + bus, "key:Return;cosimwait;settle"), p + "/rtl/timer.sv")
    t.write("soc/.blit/cosim.json", json.dumps(config(simulator, bus, **design)))
    return p


def test_run(t):
    # Both sides built and run as a simulation: the firmware's output in the
    # build's terminal, and its waves opened.
    for bus, simulator in zip(("wb", "axi"), simulators(t)):
        p = with_bench(t, bus, simulator)
        out = run(t, "workdir:%s;command:Co-simulate the firmware and the design;buildwait:60000;settle;builddump:text;frame;wavewait;wavedump;tabsdump" % p, p + "/fw/main.c")
        text = "\n".join(out)
        what = "%s in %s: " % (bus, simulator)
        t.check(what + "the driver's words", [w for w in ("scratch 00abcd00 byte ab", "polled until done", "interrupts 1, value 0, ctrl 2") if w not in text], [])
        t.check(what + "its waves", [bool(re.search(r"^waves\.vcd: ", text, re.M))], [True])
        t.check(what + "nothing of it for git", open(p + "/.blit/cosim/.gitignore").read(), "*\n")


def test_what_is_missing(t):
    p = project(t, config=config("xcelium"))
    out = run(t, "workdir:%s;command:Co-simulate the firmware and the design;settle;toastdump" % p, p + "/fw/main.c")
    t.check("the simulator named", said(out), ["timer is simulated by Xcelium, and xrun is not on the PATH"])
    tools = t.path("tools")
    os.makedirs(tools)
    for f in ("iverilog",):
        t.write("tools/" + f, "#!/bin/sh\nexit 1\n", mode=0o755)
    c = config("icarus")
    c["configs"][0]["firmware"]["compiler"] = "no-such-cc"
    p = project(t, config=c)
    out = run(t, "workdir:%s;command:Co-simulate the firmware and the design;settle" % p, p + "/fw/main.c", env={"PATH": tools + ":" + os.environ["PATH"]})
    t.check("the compiler named", said(out), ["timer's firmware is built by no-such-cc, which is not on the PATH"])
    p = project(t, config=config("ghdl"))
    t.write("tools/ghdl", "#!/bin/sh\nexit 1\n", mode=0o755)
    out = run(t, "workdir:%s;command:Co-simulate the firmware and the design;settle" % p, p + "/fw/main.c", env={"PATH": tools + ":" + os.environ["PATH"]})
    t.check("one that cannot", said(out), ["timer: GHDL reads VHDL alone, and the bench is SystemVerilog: use a simulator of both"])
    p = project(t, name="none")
    out = run(t, "workdir:%s;command:Edit the co-simulations;settle;command:Debug the firmware against the simulated design;settle" % p, p + "/fw/main.c")
    t.check("none yet: how one is made", sorted(set(said(out))), ["No co-simulation in this project yet: \"Set up a co-simulation for a module…\" makes one"])
    p = project(t, name="odd")
    t.write("odd/rtl/timer.sv", "module plain (input logic clk, input logic a, output logic b);\nassign b = a;\nendmodule\n")
    out = run(t, "workdir:%s;command:Set up a co-simulation for a module…;settle" % p, p + "/rtl/timer.sv")
    t.check("no bus", said(out), ["No Verilog module here has a bus the firmware could be given (AXI, Wishbone, APB, as a slave, by its ports' names)"])


def test_a_folder_not_trusted(t):
    # What .blit/cosim.json runs waits for the folder's trust, run or debugged.
    p = project(t, simulator="icarus")
    ran = p + "/ran.txt"
    t.write("bin/iverilog", "#!/bin/sh\nexit 1\n", 0o755)
    config = {"name": "timer", "design": {"simulator": "icarus", "top": "tb", "files": ["rtl/timer.sv"], "bin": t.path("bin")},
              "firmware": {"build": "echo build >> %s" % ran, "program": "fw/fw"}, "registers": [{"base": "0x40000000", "size": "0x1000"}]}
    t.write("soc/.blit/cosim.json", json.dumps({"configs": [config]}))
    for title in ("Co-simulate the firmware and the design", "Debug the firmware against the simulated design"):
        out = "\n".join(run(t, "workdir:%s;answer:no;command:%s;cosimwait;settle;asked" % (p, title), p + "/rtl/timer.sv", env={"BLIT_TRUST_PROJECTS": None}))
        t.check(title + ": asked, nothing run", ("Trust @/soc?" in out, "echo build" in out, os.path.exists(ran), os.path.exists(p + "/.blit/cosim")), (True, True, False, False))

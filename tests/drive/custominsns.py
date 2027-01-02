"""Custom instructions and interrupt latency (appcustominsn.cpp,
appirqlatency.cpp): a project's description made and mended, the header
written from it, its instructions listed with their uses in a built
program and their cycles in a simulation, for RISC-V, Arm Thumb and
OpenRISC in one format; named in the binary inspector and the debugger;
and the cycles from an interrupt's request to its handler over several
runs, with who the memory was shared with. The programs and the dumps are
tests/custominsn's (its make.sh): PicoRV32's, simulated by Icarus Verilog.
"""

import json
import os
import re
import shutil
import subprocess

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
SHOW = "workdir:@;frame;command:Show the custom instructions;settle;insnwait;settle;frame;"
LATENCY = "workdir:@;frame;command:Show the interrupt latency;settle;insnwait;settle;frame;"

SPEC = """{ "interrupts": [
    { "name": "timer", "request": "tb.irq_timer", "handler": "timer_isr", "most": 80 } ],
  "buses": [ { "name": "memory", "request": "tb.mem_valid", "done": "tb.mem_ready" },
             { "name": "DMA", "request": "tb.dma_valid", "done": "tb.dma_ready", "other": true } ] }
"""


def here(t, *names):
    return os.path.join(t.here, "custominsn", *names)


def project(t, program="riscv.elf", describe=True, runs=("seed1",)):
    t.init(INIT)
    p = t.path("soc")
    shutil.rmtree(p, ignore_errors=True)
    t.write("soc/README.md", "A soft core.\n")
    for name in ("fw.c", "start_riscv.S"):
        shutil.copy(here(t, name), p + "/" + name)
    os.makedirs(p + "/build")
    if program:
        shutil.copy(here(t, program), p + "/build/fw.elf")
        t.write("soc/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "build/fw.elf" } ] }\n')
    if describe:
        t.write("soc/.blit/instructions.json", open(here(t, "instructions.json")).read())
    for r in runs:
        os.makedirs(p + "/runs", exist_ok=True)
        shutil.copy(here(t, "runs", r + ".fst"), p + "/runs/" + r + ".fst")
    return p


def run(t, script, *files, env=None):
    p = t.path("soc")
    lines = t.once(script.replace("@", p, 1), *(files or (p + "/README.md",)), size="1500x1500", env=env)
    return "\n".join(l.replace(t.dir, "@") for l in lines if not l.startswith("["))


def has(t, what, got, *want):
    for w in want:
        t.check(what, w if re.search(w, got) else got, w)


def down(got, line):
    """Down to a line of a tab's dump, from its first."""
    lines = got[got.index(" · .blit/"):].split("\n")
    return "key:Down;" * next(i for i, l in enumerate(lines) if re.search(line, l))


def test_a_description(t):
    # None yet: one is made for the program's own instruction set, and opened.
    p = project(t, program="or1k.elf", describe=False)
    got = run(t, SHOW + "statusdump;toastdump")
    has(t, "one to begin with, opened", got, r"instructions\.json", "Describe the custom instructions")
    made = json.load(open(p + "/.blit/instructions.json"))
    t.check("for the program's processor", made["instructions"][0]["set"], "openrisc")
    # Wrong: said at its line in Problems, and in the tab.
    t.write("soc/.blit/instructions.json", '{ "header": "fw/custom.h", "instructions": [\n  { "set": "riscv", "syntax": "a {rd}",\n    "encoding": "rd 0001011" } ] }\n')
    got = run(t, SHOW + "insndump;key:w;frame;toastdump")
    has(t, "a fault, by its line", got, r"line 3: a: its encoding has 12 bits: RISC-V's instructions have 64, 48, 32 or 16", "Not written while")
    t.check("no header is written of it", os.path.exists(p + "/fw/custom.h"), False)
    # Mended and saved: the header is written, and again as it changes.
    good = '{ "header": "fw/custom.h", "instructions": [ { "set": "riscv", "syntax": "a {rd}", "encoding": "%s 00000 00000 000 rd 0001011" } ] }\n'
    lua = "lua:local f = io.open('%s/.blit/instructions.json', 'w') f:write([[%s]]) f:close();"
    edit = "open:%s/.blit/instructions.json;settle;frame;" % p
    t.write("soc/.blit/instructions.json", good % "0000001")
    got = run(t, "workdir:@;frame;" + edit + "key:End;text: ;key:cmd+S;settle;frame;toastdump")
    has(t, "saved: the header written", got, r"Written: fw/custom\.h")
    header = open(p + "/fw/custom.h").read()
    t.check("with its bits", "0x0200000b" in header and ".macro a rd" in header, True)
    # A file of that name that blit did not write is kept.
    t.write("soc/fw/custom.h", "#define MINE 1\n")
    got = run(t, SHOW + "answer:no;key:w;frame;asked")
    has(t, "another's file: asked about", got, r"custom\.h is there already, and blit did not write it\. Write over it\?")
    t.check("and kept", open(p + "/fw/custom.h").read(), "#define MINE 1\n")
    got = run(t, "workdir:@;frame;" + edit + "key:End;text: ;key:cmd+S;settle;frame;toastdump;asked")
    has(t, "the description saved: left, with no question", got, r"fw/custom\.h is not as blit wrote it, so it was left", "nothing asked")
    t.check("kept then too", open(p + "/fw/custom.h").read(), "#define MINE 1\n")
    # One of blit's that somebody changed: asked about, and back with one undo.
    edited = header + "#define MINE 1\n"
    t.write("soc/fw/custom.h", edited)
    got = run(t, SHOW + "key:w;frame;asked;command:Undo the last change to files;settle;frame")
    has(t, "an edited one: asked about", got, r"custom\.h is there already, and has changed since blit wrote it\. Write over it\?")
    t.check("undone: as it was edited", open(p + "/fw/custom.h").read(), edited)


def test_uses_and_cycles(t):
    p = project(t)
    got = run(t, SHOW + "insndump")
    has(t, "the program and the waves", got, r"Program +fw\.elf · 51 instructions, 5 of them custom", r"Waves +seed1\.fst · RVFI in tb, 8010 cycles; PCPI in tb, 8010 cycles")
    has(t, "one of them", got, r"fir\.step \{rd\}, \{rs1\}, \{rs2\} · RISC-V · a sample into the filter, its output back")
    has(t, "its cycles in the unit that runs it", got, r"PCPI: ran 80 times, 4 to 12 cycles, 6 at the median")
    has(t, "and by the core's trace", got, r"RVFI: ran 80 times, 7 to 23 cycles, 10 at the median, from the end of the one before it")
    has(t, "its use, with its source and its own cycles", got, r"filter\+0x1c +fw\.c:18 +fir\.step a0, a0, a3 +80 times, 7 to 23 cycles")
    has(t, "one that the program has not", got, r"fir\.gain.*\n.*\n +it did not run in seed1\.fst\n +fw\.elf does not use it")
    has(t, "one of another set", got, r"l\.fir.*\n.*\n +for another processor than fw\.elf's")
    # Enter: a use's source; the longest one in the waves; what describes it.
    go = lambda line: SHOW + down(got, line) + "key:Return;settle;insnwait;settle;frame;"
    has(t, "Enter on a use: its line", run(t, go(r"filter\+0x1c") + "statusdump"), r"fw\.c.*18")
    has(t, "Enter on its cycles: the longest, in the waves", run(t, go(r"PCPI: ran 80") + "wavedump"), r"seed1\.fst: read, cursor 3\.855 us")
    has(t, "Enter on the instruction: its description", run(t, go(r"^fir\.step \{rd\}, \{rs1\}") + "statusdump"), r"instructions\.json")
    # The dump chosen among the project's.
    shutil.copy(here(t, "runs", "seed2.fst"), p + "/runs/seed2.fst")
    has(t, "t: another run's", run(t, SHOW + "key:t;settle;frame;text:seed2;settle;key:Return;settle;insnwait;settle;frame;insndump"), r"Waves +seed2\.fst · RVFI")
    # No program and no waves: what there is, and what is missing said.
    project(t, program=None, runs=())
    has(t, "neither a program nor waves", run(t, SHOW + "insndump"), r"Program +no program is built", r"Waves +no simulation's waves are in the project", r"fir\.step \{rd\}")


def test_other_sets(t):
    # The same description, for programs of two more instruction sets.
    for program, line in (("thumb.elf", r"filter\+0x18 +fw\.c:18 +fir\.step r0, r0, r2"), ("or1k.elf", r"filter\+0x1c +fw\.c:18 +l\.fir r11, r11, r21")):
        project(t, program=program, runs=())
        has(t, program, run(t, SHOW + "insndump"), line)
    # And cycles where the project names the signals, for Arm's: a unit of its own.
    p = project(t, program="thumb.elf", runs=())
    d = json.load(open(p + "/.blit/instructions.json"))
    d["watch"] = [{"name": "FIR unit", "insn": "op", "start": "go", "done": "fin"}]
    t.write("soc/.blit/instructions.json", json.dumps(d))
    vcd = "$timescale 1ns $end\n$scope module tb $end\n$var wire 1 ! clk $end\n$var wire 1 a go $end\n$var wire 1 b fin $end\n$var wire 32 c op $end\n$upscope $end\n$enddefinitions $end\n#0\n0!\n0a\n0b\nb0 c\n"
    for i in range(12):
        on = i in (2, 3, 4, 7)
        vcd += "#%d\n%da\n%db\nb%s c\n#%d\n1!\n#%d\n0!\n" % (i * 10 + 1, on, i in (4, 7), bin(0xee400002)[2:] if on else "0", i * 10 + 5, i * 10 + 9)
    t.write("soc/tb.vcd", vcd)
    has(t, "a unit the project names", run(t, SHOW + "insndump"), r"FIR unit: ran 2 times, 1 to 3 cycles")


def test_in_disassemblies(t):
    # The binary inspector, by an objdump that does not know them (its real words).
    p = project(t, runs=())
    for name in ("riscv64-unknown-elf-objdump", "riscv32-unknown-elf-objdump"):
        t.write("bin/" + name, "#!/bin/sh\ncat <<'X'\n\nfw.elf:     file format elf32-littleriscv\n\n\nDisassembly of section .init:\n\n00000010 <irq_entry>:\n  10:\t0201010b          \t.insn\t4, 0x0201010b\n  14:\t00001117          \tauipc\tsp,0x1\nX\n", mode=0o755)
    env = {"PATH": t.path("bin") + ":" + os.environ["PATH"]}
    got = run(t, "workdir:@;frame;command:Inspect a binary…;settle;frame;key:cmd+A;text:%s/build/fw.elf;key:Return;settle;binwait;settle;frame;key:6;settle;binwait;settle;frame;bindump" % p, env=env)
    has(t, "the inspector", got, r"0201010b +\tpicorv32\.setq\tq2, sp", r"auipc")


def test_in_the_debugger(t):
    # This machine's own processor has none: two of its hints stand in, in a set the project describes.
    t.tool("gdb", "lldb-dap")
    cc = t.tool("cc", "gcc", "clang")
    x86 = os.uname().machine in ("x86_64", "AMD64")
    if t.mac or (not x86 and os.uname().machine != "aarch64"):
        t.skip("its programs are not ELF, or of a processor this test has no hint of")
    t.init(INIT)
    p = t.path("soc")
    mark = ".byte 0x0f, 0x1f, 0x40, 0x2a" if x86 else ".inst 0xd5032bdf"
    t.write("soc/main.c", '#include <stdio.h>\nint main(void) {\n    int n = 1;\n    __asm__("%s");\n    printf("%%d\\n", n);\n    return 0;\n}\n' % mark)
    subprocess.run([cc, "-g", "-O0", "main.c", "-o", "main"], cwd=p, check=True)
    sets = {"id": "here", "title": "This one", "machine": 62 if x86 else 183, "unit": 8 if x86 else 32, "first": "high", "registers": {}}
    if x86:
        sets["lengths"] = [["00001111", 32], ["--------", 8]]
    t.write("soc/.blit/instructions.json", json.dumps({"sets": [sets], "instructions": [
        {"set": "here", "syntax": "trace.mark {n}", "encoding": "00001111 00011111 01000000 n:8" if x86 else "11010101000000110010 n:7 11111", "operands": {"n": "unsigned"}}]}))
    got = run(t, "workdir:@;frame;debugset:%s/main;break:3;key:F5;debugwait:stopped;command:Show the disassembly;debugwait:answers;settle;frame;docdump:40" % p, p + "/main.c")
    has(t, "the debugger's", got, r"trace\.mark %d" % (42 if x86 else 94))


def test_latency(t):
    # None yet: made from the waves in front and the program's functions, and opened.
    p = project(t, describe=False, runs=("seed1", "seed2", "seed3", "seed4"))
    got = run(t, "workdir:@;open:%s/runs/seed1.fst;settle;frame;command:Show the interrupt latency;settle;frame;statusdump;toastdump" % p)
    has(t, "one to begin with, opened", got, r"interrupts\.json", "Say which signals ask")
    made = json.load(open(p + "/.blit/interrupts.json"))
    t.check("its request and its handler", made["interrupts"], [{"name": "irq_timer", "request": "tb.irq_timer", "handler": "timer_isr"}])
    t.check("and the buses found, whose the DMA's is", [(b["name"], b.get("other", False)) for b in made["buses"]], [("tb.dma", True), ("tb.mem", False), ("tb.pcpi", False)])
    # Four runs, a folder of them.
    t.write("soc/.blit/interrupts.json", SPEC[:SPEC.rindex("}")] + ', "runs": "runs" }\n')
    got = run(t, LATENCY + "insndump:latency")
    has(t, "the runs", got, r"Runs +4 simulations from runs, 32040 cycles", r"Core +RVFI in tb · cycles of tb\.clk", r"Buses +memory, DMA")
    has(t, "the interrupt", got, r"timer · tb\.irq_timer to timer_isr, within 80 cycles", r"requested 50 times in 4 runs, measured 48 times", r"2 runs ended before its handler began")
    has(t, "too long", got, r"\d+ of them took more than 80 cycles")
    has(t, "how they are spread", got, r"all of them +48 +55 +60 +\d+ +88", r"waited for a bus +24 +55 +56 +\d+ +64", r"waited while another bus asked too +24 +57 +69 +\d+ +88")
    has(t, "what they waited for", got, r"memory +waited for by 48 interrupts, \d+ cycles in all, at most \d+ in one\n +\d+ of them while DMA asked too")
    has(t, "the longest, by its run", got, r"88  seed1\.fst +\S+ .*waiting for memory")
    # Enter: that one, in its run's waves.
    has(t, "Enter on the longest: its run's waves there", run(t, LATENCY + down(got, r"^ +85  seed4") + "key:Return;settle;insnwait;settle;frame;wavedump"), r"seed4\.fst: read, cursor 6\.105 us")
    # Problems has them, at the file's line.
    has(t, "in Problems", run(t, LATENCY + "statusdump"), "× 1 ▲ 1")
    has(t, "and gone to from there", run(t, LATENCY + "command:Go to the next problem;settle;frame;statusdump"), r"interrupts\.json")
    # The last regression's runs, with none named; then a folder chosen.
    t.write("soc/.blit/interrupts.json", SPEC)
    for i, seed in enumerate(("seed1", "seed3")):
        os.makedirs(p + "/.blit/regress/r1/job%d" % i)
        shutil.copy(here(t, "runs", seed + ".fst"), p + "/.blit/regress/r1/job%d/dump.fst" % i)
    jobs = [{"id": "job%d" % i, "test": "irq", "state": "passed", "log": p + "/.blit/regress/r1/job%d.log" % i} for i in range(2)]
    t.write("soc/.blit/regress/r1.json", json.dumps({"name": "nightly", "started": "2026-12-23 09:30:12", "jobs": jobs}))
    has(t, "the last regression's", run(t, LATENCY + "insndump:latency"), r"Runs +2 simulations from the regression nightly of 2026-12-23 09:30:12")
    # A signal that is not there: each run says so.
    t.write("soc/.blit/interrupts.json", SPEC.replace("irq_timer", "irq_uart"))
    has(t, "no such signal", run(t, LATENCY + "insndump:latency"), r"timer: no signal tb\.irq_uart in the dump")
    t.write("soc/.blit/interrupts.json", "{}")
    has(t, "a file that says nothing", run(t, LATENCY + "insndump:latency"), "no \"interrupts\"")

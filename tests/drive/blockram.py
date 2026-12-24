"""A program put in a finished bitstream's block RAM (bram.cpp, appbram.cpp)
and a memory's text file as rows (memtext.cpp, rawdisasm.cpp).

Each tool is a stand-in on the PATH that logs its name and arguments and
does what the real one does to its files, in small: icebram and ecpbram
replace the words they are given to find (a stand-in design holds them as
the memory's file has them), updatemem writes the bitstream with what it
was given after it. icebram's and ecpbram's failures are the real ones'
words (icestorm v1.1, prjtrellis 1.4). The programmers are flash.py's.
The instructions come from a stand-in objdump that reads the ELF blit
wrote for it.
"""

import json
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402
import flash  # noqa: E402

LOAD = "command:Put the program in the bitstream's block RAM and load it"
FLASH = "command:Put the program in the bitstream's block RAM and write the FPGA's flash"
ONLY = "command:Put the program in the bitstream's block RAM"
ROWS = "command:Show the memory file as rows (.mem, .coe, $readmemh)"
WAIT = ";bramwait;go:a;go:b;buildwait;progressdump"

# What the tools do, in Python: PROGRAM NAME ARGS (the log's line is the shell's).
TOOLS = r'''
import os, sys
name, args = sys.argv[1], sys.argv[2:]
def words(f): return [int(w, 16) for w in open(f).read().split()]
def value(flag): return args[args.index(flag) + 1]
def fail(s): print(s, file=sys.stderr); sys.exit(1)
if name in ("icebram", "ecpbram"):
    old, new = (args[-2:] if name == "icebram" else (value("-f"), value("-t")))
    text = sys.stdin.read() if name == "icebram" else open(value("-i")).read()
    a, b = words(old), words(new)
    if len(a) != len(b): fail("Hexfiles have different number of words! (%d vs. %d)" % (len(a), len(b)))
    if len(a) % (256 if name == "icebram" else 512): fail("Hexfile number of words (%d) is not divisible by 256!" % len(a))
    if len(set(a)) < len(a) // 2: fail("Conflicting from pattern for bit slice from_hexfile[511:256][3]!")
    held = " ".join("%x" % w for w in a)
    while held.endswith(" 0"): held = held[:-2]
    if held not in text and name == "icebram": fail("No memory instances were replaced.")
    text = text.replace(held, " ".join("%x" % w for w in b[:4]))
    if name == "icebram": sys.stdout.write(text)
    else: open(value("-o"), "w").write(text)
elif name in ("icepack", "ecppack"):
    open(args[-1], "w").write("packed: " + open(args[-2]).read())
else:
    data = open(value("-data"), "rb").read()
    said = "an ELF of %d bytes" % len(data) if data[:4] == b"\x7fELF" else " ".join(data.decode().split()[:4])
    open(value("-out"), "w").write(open(value("-bit")).read() + " with " + said)
'''
TOOL = """#!/bin/sh
{ printf '%s' "NAME"; for a in "$@"; do printf ' %s' "$a"; done; echo; } >>"$LOG"
exec "PY" "TOOLS" "NAME" "$@"
"""
# objdump -d: the words of its executable sections, as "word VALUE".
OBJDUMP = r'''#!PY
import struct, sys
d = open(sys.argv[-1], "rb").read()
shoff, = struct.unpack_from("<I", d, 32)
n, = struct.unpack_from("<H", d, 48)
print("\nx:     file format elf32-littleriscv\n\n\nDisassembly of section .text:\n")
for i in range(n):
    s = struct.unpack_from("<10I", d, shoff + 40 * i)
    if s[1] == 1 and s[2] & 4:
        print("%08x <.text>:" % s[3])
        for at in range(0, s[5] - 3, 4):
            print("%8x:\tword\t%x" % (s[3] + at, struct.unpack_from("<I", d, s[4] + at)[0]))
'''
MMI = """<MemInfo Version="1" Minor="5">
  <Processor Endianness="Little" InstPath="soc/cpu"><AddressSpace Name="ram" Begin="0" End="4095"><BusBlock>
    <BitLane MemType="RAMB32" Placement="X0Y2"><DataWidth MSB="31" LSB="0"/><AddressRange Begin="0" End="1023"/></BitLane>
  </BusBlock></AddressSpace></Processor>%s
</MemInfo>
"""
ROM = """
  <MemoryArray InstPath="soc/rom" MemoryPrimitive="block"><MemoryLayout Name="rom" CoreMemory_Width="32" MemoryType="RAM_SP">
    <BRAM MemType="RAMB36" Placement="X0Y5"><DataWidth_PortA MSB="31" LSB="0"/><AddressRange Begin="0" End="1023"/></BRAM>
  </MemoryLayout></MemoryArray>"""


def program(words):
    """A small RISC-V program's ELF, loaded at 0."""
    code = b"".join(struct.pack("<I", w) for w in words)
    return (struct.pack("<4sBBB9xHHIIIIIHHHHHH", b"\x7fELF", 1, 1, 1, 2, 243, 1, 0, 52, 0, 0, 52, 32, 1, 40, 0, 0)
            + struct.pack("<8I", 1, 84, 0, 0, len(code), len(code), 5, 4) + code)


SEED = [0x10000 + 7 * i for i in range(512)]


def setup(t, tools=("icebram", "icepack", "ecpbram", "ecppack", "updatemem")):
    P = flash.setup(t)
    os.remove(P + "/build/fw.elf")
    t.write("tools.py", TOOLS)
    for n in tools:
        t.write("bin/" + n, TOOL.replace("NAME", n).replace("PY", sys.executable).replace("TOOLS", t.path("tools.py")), 0o755)
    t.write("bin/riscv64-unknown-elf-objdump", OBJDUMP.replace("PY", sys.executable), 0o755)
    with open(t.path("fw.new"), "wb") as f:  # (what "the build" makes)
        f.write(program([0x00A00513, 0x00000593, 0x0000006F]))
    t.write("proj/seed.hex", "\n".join("%08x" % w for w in SEED) + "\n")
    t.write("proj/rtl/soc.v", 'module soc;\n  // $readmemh("old.hex", mem);\n  initial $readmemh("seed.hex", mem);\nendmodule\n')
    held = " ".join("%x" % w for w in SEED)
    t.write("proj/build/top.asc", ".device 5k\n" + held + "\n")
    t.write("proj/build/top.bin", "the placed one")
    return P


def board(t, tool, memory, **more):
    b = {"elf": "build/fw.elf", "flash": tool, "memory": {"build": "Program", **memory}, **more}
    tasks = [{"label": "Program", "command": "cp %s build/fw.elf" % t.path("fw.new")}, {"label": "Broken", "command": "false"}]
    t.write("proj/.blit/tasks.json", json.dumps({"tasks": tasks}))
    flash.board(t, json.dumps(b))


def run(t, sample, script, **kw):
    out = flash.flash(t, sample, script + WAIT, **kw)
    return re.sub(r", in N s", "", out)


def made(t, name):
    with open(t.path("proj/.blit/bram", name)) as f:
        return f.read().rstrip("\n")


def logged(t):
    if not os.path.exists(t.path("log")):
        return []
    with open(t.path("log")) as f:
        return f.read().replace(t.dir, "~").splitlines()


def test_icestorm(t):
    """The program is built, its words replace the placed ones, the new image is loaded; the build's own files stay."""
    P = setup(t)
    board(t, "iceprog", {"design": "build/top.asc"})
    out = run(t, "iceprog-sram", LOAD)
    t.check("said", "blit: fw.elf is in top.bin's block RAM (12 B of 2.0 KB, from 0x00000000)" in out, True)
    t.check("run", logged(t), ["icebram -v .blit/bram/placed.mem .blit/bram/program.mem", "icepack .blit/bram/top.asc .blit/bram/top.bin", "iceprog -S .blit/bram/top.bin"])
    t.check("the image", made(t, "top.bin"), "packed: .device 5k\na00513 593 6f 0")
    with open(P + "/build/top.bin") as f:
        t.check("the build's", f.read(), "the placed one")
    t.check("in the button's row", "row: done" in out, True)
    run(t, "iceprog", FLASH + ";bramwait;key:Down;key:Return")  # (asked first)
    t.check("into the flash", logged(t)[-1], "iceprog .blit/bram/top.bin")
    out = run(t, "iceprog", ONLY)
    t.check("the file alone", (logged(t)[-1], "from 0x00000000): .blit/bram/top.bin" in out), ("icepack .blit/bram/top.asc .blit/bram/top.bin", True))


def test_failures(t):
    """What went wrong, in words that say what to do; nothing is loaded."""
    setup(t)
    board(t, "iceprog", {"design": "build/top.asc"})
    t.write("proj/seed.hex", "\n".join("%08x" % (w + 1) for w in SEED) + "\n")
    out = run(t, "iceprog-sram", LOAD)
    t.check("another seed", "icebram failed: the design's block RAM does not hold what seed.hex says it was placed with" in out, True)
    t.write("proj/seed.hex", "00000000\n" * 512)
    out = run(t, "iceprog-sram", LOAD)
    t.check("alike", "icebram failed: parts of seed.hex are alike" in out, True)
    t.check("nothing loaded", [l for l in logged(t) if l.startswith("iceprog")], [])
    board(t, "iceprog", {"design": "build/top.asc", "program": "seed.hex"})
    out = run(t, "iceprog-sram", LOAD)
    t.check("one file for both", "seed.hex is both the program and what the design was placed with" in out, True)
    board(t, "iceprog", {"design": "build/top.asc", "build": "Broken"})
    out = run(t, "iceprog-sram", LOAD)
    t.check("the build failed", logged(t), [])
    t.write("proj/rtl/two.v", 'module two; initial $readmemh("two.hex", m); endmodule\n')
    board(t, "iceprog", {"design": "build/top.asc"})
    out = run(t, "iceprog-sram", LOAD)
    t.check("two files", bool(re.search(r"Which memory\? board\.memory\.placed names .* \((seed\.hex, two\.hex|two\.hex, seed\.hex)\)", out)), True)
    flash.board(t, '{"elf": "build/fw.elf", "flash": "iceprog", "memory": {"tool": "quartus"}}')
    t.check("no such tool", "No block RAM tool called quartus (icebram, ecpbram, updatemem)" in run(t, "iceprog-sram", LOAD), True)


def test_trellis(t):
    """ecpbram ends well whether or not it found the words: blit looks."""
    setup(t)
    held = " ".join("%x" % w for w in SEED)
    t.write("proj/build/top.config", ".device LFE5U-25F\n\n.bram_init 0\n" + held + "\n")
    board(t, "ecpprog", {"design": "build/top.config", "placed": "seed.hex", "pack": ["--compress"]})
    out = run(t, "iceprog-sram", LOAD)
    t.check("run", logged(t), ["ecpbram -v -i build/top.config -o .blit/bram/top.config -f .blit/bram/placed.mem -t .blit/bram/program.mem", "ecppack --compress .blit/bram/top.config .blit/bram/top.bit", "ecpprog -S .blit/bram/top.bit"])
    t.write("proj/build/top.config", ".device LFE5U-25F\n\n.bram_init 0\n1 2 3\n")
    out = run(t, "iceprog-sram", LOAD)
    t.check("not found", ("ecpbram replaced nothing: the design's block RAM does not hold what seed.hex" in out, len(logged(t))), (True, 1))


def test_updatemem(t):
    """An Artix: the .mmi beside the bitstream says which memory."""
    setup(t)
    t.write("proj/impl/top.bit", "bits")
    t.write("proj/impl/top.mmi", MMI % "")
    board(t, {"tool": "openfpgaloader", "board": "basys3"}, {}, bitstream="impl/top.bit")
    out = run(t, "ofl-sram-once", LOAD)
    t.check("run", logged(t), ["updatemem -force -meminfo impl/top.mmi -data build/fw.elf -bit impl/top.bit -proc soc/cpu -out .blit/bram/top.bit", "openFPGALoader -b basys3 .blit/bram/top.bit"])
    t.check("the ELF as it is", made(t, "top.bit"), "bits with an ELF of 96 bytes")
    t.write("proj/impl/top.mmi", MMI % ROM)
    out = run(t, "ofl-sram-once", LOAD + ";bramwait;key:Down;key:Return")
    t.check("two memories: the one chosen", logged(t)[0], "updatemem -force -meminfo impl/top.mmi -data .blit/bram/program.mem -bit impl/top.bit -proc soc/rom -out .blit/bram/top.bit")
    t.check("a memory's words", made(t, "top.bit"), "bits with @00000000 00a00513 00000593 0000006f")
    board(t, {"tool": "openfpgaloader", "board": "basys3"}, {"instance": "soc/cpu"}, bitstream="impl/top.bit")
    run(t, "ofl-sram-once", LOAD)
    t.check("the one the board names", "-proc soc/cpu " in logged(t)[0], True)


def test_missing_tool(t):
    """A tool that is not there is named, and nothing is loaded."""
    setup(t, tools=())
    t.write("proj/impl/top.bit", "bits")
    t.write("proj/impl/top.mmi", MMI % "")
    board(t, {"tool": "openfpgaloader", "board": "basys3"}, {}, bitstream="impl/top.bit")
    out = run(t, "ofl-sram-once", LOAD, env={"BLIT_VIVADO": "none"})
    t.check("named", bool(re.search(r"blit: updatemem .*\(nor beside Vivado\)", out)), True)
    t.check("nothing run", logged(t), [])


def test_remote(t):
    """On another machine: its files, its tools."""
    setup(t)
    board(t, "iceprog", {"design": "build/top.asc"})
    run(t, "iceprog-sram", "remotewait;" + LOAD, folder="ssh://board" + t.path("proj"))
    t.check("run there", logged(t), ["icebram -v .blit/bram/placed.mem .blit/bram/program.mem", "icepack .blit/bram/top.asc .blit/bram/top.bin", "iceprog -S .blit/bram/top.bin"])


def rows(t, file, *scripts):
    """The file opened, its rows, and what each script leaves of them."""
    out = t.once("workdir:%s;frame;%s;%s" % (t.path("proj"), ROWS, ";".join(s + ";embdump:memory" for s in scripts)), t.path("proj", file), size="1600x900", cwd=t.path("proj"))
    return [l.replace(t.dir, "~") for l in out]


def dumps(out):
    return [l.split("|") for l in out if l.startswith("emb: ")]


def read(t, file):
    with open(t.path("proj", file)) as f:
        return f.read()


def test_rows(t):
    """The words with their addresses and instructions; a word typed, undone, typed again and saved."""
    P = setup(t)
    os.link(t.path("fw.new"), P + "/build/fw.elf")
    board(t, "iceprog", {"design": "build/top.asc", "base": "0x1000"})
    t.write("proj/fw.hex", "// the boot code\n00a00513 00000593\n@8 0000006f\n")
    out = rows(t, "fw.hex", "embwait:memory=word 593", "key:Return;text:13 0x73;key:Return;embwait:memory=word 73", "key:U;embwait:memory=word 593", "key:Down;key:Return;text:33;key:Return;embwait:memory=word 33;key:S")
    d = dumps(out)
    if len(d) != 4:
        t.check("four dumps", out, 4)
        return
    t.check("the words", d[0][-6:], ["word  address   value     text  instruction", "0000  00001000  00a00513  ....  word a00513", "0001  00001004  00000593  ....  word 593", "(6 words not given)", "0008  00001020  0000006f  o...  word 6f", "(Enter here adds words)"])
    t.check("typed", d[1][-5:-3], ["0000  00001000  00000013  ....  word 13", "0001  00001004  00000073  s...  word 73"])
    t.check("undone", d[2], d[0])
    t.check("saved, its comment and address kept", read(t, "fw.hex"), "// the boot code\n00a00513 00000033\n@8 0000006f\n")


def test_custom_instructions(t):
    """One the folder describes (docs/hdl.md) said as it is described, though the objdump knows no such one."""
    P = setup(t)
    os.link(t.path("fw.new"), P + "/build/fw.elf")
    board(t, "iceprog", {"design": "build/top.asc", "base": "0x1000"})
    t.write("proj/.blit/instructions.json", '{"instructions": [{"set": "riscv", "syntax": "fir.step {rd}, {rs1}, {rs2}", "encoding": "0000001 rs2 rs1 000 rd 0101011"}]}\n')
    t.write("proj/fw.hex", "02d5052b 00000593\n")
    d = dumps(rows(t, "fw.hex", "embwait:memory=fir"))
    t.check("its row", d[0][-3:-1] if d else d, ["0000  00001000  02d5052b  +...  fir.step a0, a0, a3", "0001  00001004  00000593  ....  word 593"])


def test_coe(t):
    """A .coe: its words, one typed, saved."""
    setup(t)
    t.write("proj/rom.coe", "memory_initialization_radix=16;\nmemory_initialization_vector=\n0001,\n00ff;\n")
    out = rows(t, "rom.coe", "frame", "key:Down;key:Return;text:abc;key:Return;key:S")
    t.check("saved", read(t, "rom.coe"), "memory_initialization_radix=16;\nmemory_initialization_vector=\n0001,\n0abc;\n")
    t.check("rows", len(dumps(out)), 2)


def test_placeholder(t):
    """Random words to place a design with: as many as asked for, none alike."""
    setup(t)
    t.once("workdir:%s;frame;command:Write a memory file to place a design with;key:Ctrl+A;text:cpu.mem 16 1024;key:Return;frame" % t.path("proj"), size="1400x900", cwd=t.path("proj"))
    words = read(t, "cpu.mem").split()
    t.check("words", (len(words), {len(w) for w in words}, len(set(words)) > 900), (1024, {4}, True))


if __name__ == "__main__":
    drive.main(globals())

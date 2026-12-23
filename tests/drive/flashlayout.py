"""What the flash will hold (appflashlayout.cpp, flashfind.cpp, flashlayout.cpp)
and how full the linker's memory regions are after a build (regionuse.cpp).

The images are files of the right size with the real ones' first bytes, and
the programmers are flash.py's stand-ins: nothing reaches a board. The
linkers' words and maps are tests/flashlayout's, by GNU ld 2.47 and LLD 22;
where a linker for Arm is installed, one is run too.
"""

import json
import os
import shutil
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import flash  # noqa: E402

SHOW = "command:Show the flash layout;layoutwait"
DUMP = ";embdump:flashlayout"
BUILD = "command:Build the project;buildwait;layoutwait"

ICE = b"\xff\x00\x00\xff\x7e\xaa\x99\x7e"
AMD = b"\xff" * 16 + b"\xaa\x99\x55\x66"

GNU = """ld: g5000.elf section `.text' will not fit in region `FLASH'
ld: region `FLASH' overflowed by 940 bytes
Memory region         Used Size  Region Size  %age Used
           FLASH:        5036 B         4 KB    122.95%
             RAM:          2 KB         2 KB    100.00%
"""
LLD = """ld.lld: error: section '.text' will not fit in region 'FLASH': overflowed by 936 bytes
ld.lld: error: section '.data' will not fit in region 'FLASH': overflowed by 940 bytes
"""
OVER = "FLASH is too small by 940 bytes: the program needs 4.9K, and it has 4K"


def image(t, name, start, size):
    path = t.path("proj", name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(start + b"\x5a" * (size - len(start)))


def project(t):
    flash.setup(t)
    os.remove(t.path("proj/build/fw.elf"))
    for f in ("Makefile", "flash.tcl", ".blit/run.json", ".blit/tasks.json"):
        if os.path.exists(t.path("proj", f)):
            os.remove(t.path("proj", f))


def tasks(t, command):
    t.write("proj/.blit/tasks.json", json.dumps({"tasks": [{"label": "Build", "command": command, "group": {"kind": "build", "isDefault": True}}]}))


def run(t, script, **kw):
    """What the script printed, its frames' lines left out."""
    return flash.flash(t, "iceprog", script, **kw)


def lines(out, *starts):
    rows = [l.strip().removeprefix("emb: ") for l in out.split("\n")]
    return [l for l in rows if l.startswith(starts)]


def test_lattice(t):
    """An iCE40 bitstream grown over the firmware behind it, as the Makefile writes both: said, drawn, and right again once moved."""
    project(t)
    image(t, "build/top.bin", ICE, 135100)
    image(t, "fw/fw.bin", b"", 9000)
    make = "prog:\n\ticeprog build/top.bin\nprog_fw:\n\ticeprog -o %s fw/fw.bin\n"
    t.write("proj/Makefile", make % "0x20000")
    out = run(t, SHOW + ";diagramwait;frame" + DUMP + ";problemsdump;diagramtab;toastdump")
    over = "top.bin and fw.bin overlap: 3.9K from 0x00020000. top.bin ends at 0x00020FBB, and fw.bin starts at 0x00020000: the first free place after it is 0x00030000"
    t.check("found", lines(out, "flash ", "piece ", "error "), [
        "flash flash ? from iceprog in Makefile",
        "piece top.bin 0x00000000+0x00020FBC (bitstream, Lattice iCE40) [Makefile:2]",
        "piece fw.bin 0x00020000+0x00002328 [Makefile:4]",
        "error " + over + " [Makefile:4]",
    ])
    t.check("in the Problems tab", "Flash layout 1 | file Makefile | >E 4 " + over in out, True)
    t.check("its tab", "tab Flash layout" in out, True)
    t.write("proj/Makefile", make % "0x30000")
    out = run(t, SHOW + DUMP)
    t.check("moved", lines(out, "error ", "warning "), [])


def test_xilinx(t):
    """The same for Vivado's flash image, from its Tcl script."""
    project(t)
    image(t, "impl/top.bit", AMD, 2192012)
    image(t, "fw/fw.bin", b"", 4096)
    tcl = 'set at %s\nwrite_cfgmem -force -format mcs -size 16 -interface SPIx4 \\\n  -loadbit "up 0x0 impl/top.bit" -loaddata "up $at fw/fw.bin" impl/top.mcs\n'
    t.write("proj/flash.tcl", tcl % "0x200000")
    out = run(t, SHOW + DUMP)
    t.check("found", lines(out, "flash ", "piece ", "error "), [
        "flash flash 16M from write_cfgmem in flash.tcl",
        "piece top.bit 0x00000000+0x0021728C (bitstream, AMD (Xilinx)) [flash.tcl:2]",
        "piece fw.bin 0x00200000+0x00001000 [flash.tcl:2]",
        "error top.bit and fw.bin overlap: 4K from 0x00200000. top.bit ends at 0x0021728B, and fw.bin starts at 0x00200000: the first free place after it is 0x0021728C [flash.tcl:2]",
    ])
    t.write("proj/flash.tcl", tcl % "0x400000")
    t.check("moved", lines(run(t, SHOW + DUMP), "error "), [])


def row(kind, sub, at, size, name):
    return struct.pack("<2sBBII16sI", b"\xaa\x50", kind, sub, at, size, name.encode(), 0)


def test_esp32(t):
    """An ESP-IDF build whose partitions overlap: said as the build ends, on the table's line."""
    project(t)
    image(t, "build/bootloader/bootloader.bin", b"\xe9", 0x5000)
    image(t, "build/app.bin", b"\xe9", 0x40000)
    image(t, "build/partition_table/partition-table.bin", row(1, 2, 0x9000, 0x6000, "nvs") + row(0, 0, 0x10000, 0x100000, "factory") + row(1, 0x82, 0x100000, 0x80000, "storage") + b"\xff" * 64, 0xC00)
    t.write("proj/build/flasher_args.json", flash.FLASHER_ARGS)
    t.write("proj/sdkconfig", 'CONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions.csv"\n')
    t.write("proj/partitions.csv", "# Name, Type, SubType, Offset, Size\nnvs, data, nvs, 0x9000, 0x6000\nfactory, app, factory, 0x10000, 1M\nstorage, data, spiffs, 0x100000, 512K\n")
    flash.board(t, '{"chip": "ESP32-S3", "elf": "build/app.elf", "flash": "esptool"}')
    tasks(t, "echo built")
    out = run(t, BUILD + DUMP + ";scandump;toastdump")
    said = "The partitions factory and storage overlap: 64K from 0x00100000"
    t.check("found", lines(out, "flash ", "error "), ["flash flash 2M from ESP-IDF's build", "error " + said + " [partitions.csv:4]"])
    t.check("a message", any(said in l and l.startswith("blit:") for l in out.split("\n")), True)


def test_regions(t):
    """A region that overflows, in either linker's words, and one nearly full, from the program's map: a warning after the build."""
    here = os.path.join(t.here, "flashlayout")
    for name, words in (("GNU ld", GNU), ("LLD", LLD)):
        project(t)
        shutil.copy(here + "/board.ld", t.path("proj/board.ld"))
        t.write("said.txt", words)
        tasks(t, "cat %s; exit 1" % t.path("said.txt"))
        out = run(t, BUILD + DUMP + ";toastdump")
        want = OVER if name == "GNU ld" else "FLASH is too small by 940 bytes"
        t.check(name + ": too big", lines(out, "error "), ["error " + want])
        t.check(name + ": where", [l for l in lines(out, "region ") if "FLASH" in l][0].endswith("[board.ld:2]"), True)
        t.check(name + ": a message", "blit: " + want in out, True)
        t.check(name + ": nothing said of a heap", lines(out, "warning "), [])
    for name, made in (("GNU ld", "gnu"), ("LLD", "lld")):
        project(t)
        shutil.copy(here + "/board.ld", t.path("proj/board.ld"))
        flash.board(t, '{"chip": "STM32F411RETx", "elf": "build/program.elf"}')
        tasks(t, "cp %s/program.elf build/program.elf; cp %s/%s.map build/program.map" % (here, here, made))
        out = run(t, BUILD + DUMP + ";toastdump")
        t.check(name + ": nearly full", (lines(out, "region "), [l for l in lines(out, "warning ") if "FLASH" in l]), (
            ["region FLASH 3.8K of 4K [board.ld:2]", "region RAM 2K of 2K [board.ld:3]"],
            ["warning FLASH is 96% full: 160 bytes left of 4K"],
        ))
    t.write("roomy.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.build.region_warn = 99\n")
    out = run(t, BUILD + DUMP, init=t.path("roomy.lua"))
    t.check("the setting", [l for l in lines(out, "warning ") if "full" in l], [])


def test_a_real_linker(t):
    """Linked here by a compiler's own ld: too big, then nearly full."""
    cc = t.tool("arm-none-eabi-gcc")
    project(t)
    shutil.copy(os.path.join(t.here, "flashlayout", "board.ld"), t.path("proj/board.ld"))
    t.write("proj/a.c", "const char table[N] = {1};\nint counter = 5;\nvoid _start(void) { counter += table[counter]; for (;;) {} }\n")
    flash.board(t, '{"chip": "STM32F411RETx", "elf": "build/a.elf"}')
    link = cc + " -DN=%d -mcpu=cortex-m4 -mthumb -Os -nostdlib -T board.ld -Wl,-Map=build/a.map%s a.c -o build/a.elf"
    tasks(t, link % (5000, ""))
    out = run(t, BUILD + DUMP)
    t.check("too big", [l.split(" by ")[0] for l in lines(out, "error ")], ["error FLASH is too small"])
    tasks(t, link % (3800, ""))
    out = run(t, BUILD + DUMP)
    t.check("nearly full", [l.split("% full")[0][:-2] for l in lines(out, "warning FLASH")], ["warning FLASH is "])


def test_flashing(t):
    """A layout that cannot work is asked about before it is flashed; a script is refused."""
    project(t)
    image(t, "build/top.bin", ICE, 135100)
    image(t, "fw/fw.bin", b"", 9000)
    t.write("proj/.blit/run.json", json.dumps({"configurations": [{"name": "fw", "program": "build/top.bin", "board": {
        "bitstream": "build/top.bin", "flash": {"tool": "iceprog", "size": "4M", "parts": [{"name": "firmware", "file": "fw/fw.bin", "at": "0x20000", "room": "64K"}]}}}]}))
    go = "command:Program the FPGA's flash;flashwait;"
    over = "bitstream (top.bin) and firmware (fw.bin) overlap"
    asked = run(t, go + "finddump")
    t.check("asked", (over in asked, ">Don't flash it" in asked, "Flash it all the same" in asked), (True, True, True))
    t.check("don't", ran(t, go + "key:Return;settle"), [])
    all_the_same = go + "key:Down;key:Return;flashwait;settle;key:Down;key:Return;buildwait"
    t.check("all the same", ran(t, all_the_same), ["iceprog build/top.bin"])
    by_script = run(t, "command:Arm hardware for scripts;settle;lua:blit.async(function() print(pcall(blit.hardware.board('fw').flash, blit.hardware.board('fw'), { force = true })) end);luawait")
    t.check("a script", ("its flash layout cannot work: " + over in by_script, logged(t)), (True, []))


def logged(t):
    if not os.path.exists(t.path("log")):
        return []
    with open(t.path("log")) as f:
        return [l for l in f.read().replace(t.dir, "~").splitlines() if l]


def ran(t, script):
    run(t, script)
    return logged(t)

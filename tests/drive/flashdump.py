"""The crash dump a board keeps in its flash (appflashdump.cpp): read off it
by its probe or its serial port and opened in the debugger, and said when a
connected board holds one nobody has read.

The boards are files: fakeflash.py answers as probe-rs, OpenOCD and esptool
do, with a flash that holds a recorded dump (tests/zephyr, tests/flashdump),
and the probe is a folder that reads as Linux's sysfs. Where a gdb for the
chip is installed the dump is opened in it; else what blit says is checked.
"""

import os
import re
import shutil
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import probes  # noqa: E402
from faults import end_left, said  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
READ = "command:Read the crash dump from the board;settle:60000"
STATE = "embdump:flashdump"
DTS = """/ { flash0: flash@%s { reg = <0x%s 0x100000>; erase-block-size = <0x800>; partitions { compatible = "fixed-partitions";
 slot0_partition: partition@0 { label = "image-0"; reg = <0x0 0xe0000>; };
 coredump_partition: partition@e0000 { label = "coredump-partition"; reg = <0xe0000 0x%x>; }; }; }; };
"""


def gdb_for(arch, *names):
    """The first of these gdbs that is built for arch and speaks DAP (which takes Python)."""
    for g in names:
        if shutil.which(g):
            r = subprocess.run([g, "-nx", "-q", "-batch", "-ex", "set architecture " + arch, "-ex", "python print(41 + 1)"], capture_output=True, text=True, timeout=60)
            if r.stdout.strip().endswith("42") and "Undefined item" not in r.stderr:
                return shutil.which(g)
    return None


def zephyr_dump(t, name):
    """tests/zephyr's dump, as Zephyr's flash backend writes it."""
    with open(os.path.join(t.here, "zephyr", name + ".log")) as f:
        log = f.read()
    d = b"".join(bytes.fromhex(x) for x in re.findall(r"#CD:([0-9a-fA-F]+)", log[log.index("#CD:BEGIN#"):log.index("#CD:END#")].replace("#CD:BEGIN#", "")))
    return struct.pack("<2sHIHHi", b"CD", 1, len(d), 0, sum(d) & 0xFFFF, 0) + d


def tool(t, name, image, base):
    """The stand-in for a tool that reads that flash."""
    t.write("bin/" + name, '#!/bin/sh\nexec "%s" "%s" %s "%s" %s "$@"\n' % (sys.executable, os.path.join(t.here, "drive/fakeflash.py"), name, t.path(image), base), 0o755)


def setup(t, **opt):
    t.init(INIT + "".join("blit.opt.%s = %s\n" % (k.replace("__", "."), v) for k, v in opt.items()))
    t.env["HOME"] = t.path("home")
    os.makedirs(t.path("home"), exist_ok=True)
    os.makedirs(t.path("bin"), exist_ok=True)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env["PATH"]
    t.env["LOG"] = t.path("log")
    t.env["BLIT_STATE_DIR"] = t.path("state")
    t.write("log", "")
    t.env["BLIT_USB_ROOT"] = t.path("usb")
    os.makedirs(t.path("usb"), exist_ok=True)


def zephyr(t, name="cortexm", flash="probe-rs", room=0x20000):
    """A Zephyr project whose board's flash holds the dump of its program, its ST-LINK plugged in."""
    probes.dev(t, t.path("usb"), "1-1", "0483", "374e", "00", "STMicroelectronics", "STLINK-V3", "004D00283133510F37363734")
    probes.iface(t, t.path("usb"), "1-1:1.0", "00", "", "")
    os.makedirs(t.path("fw/build/zephyr"), exist_ok=True)
    shutil.copy(os.path.join(t.here, "zephyr", name + ".elf"), t.path("fw/build/zephyr/zephyr.elf"))
    t.write("fw/build/zephyr/zephyr.dts", DTS % ("8000000", "8000000", room))
    arch = "arm" if name == "cortexm" else "riscv:rv32"
    gdb = gdb_for(arch, "arm-none-eabi-gdb" if arch == "arm" else "riscv64-elf-gdb", "gdb-multiarch", "gdb")
    debug = ', "debug": { "gdb": "%s" }' % gdb if gdb else ""
    t.write(
        "fw/.blit/run.json",
        '{ "configurations": [ { "name": "fw", "program": "build/zephyr/zephyr.elf", "board": { "chip": "STM32F103C8", "elf": "build/zephyr/zephyr.elf", '
        '"probe": { "kind": "stlink", "usb": "0483:374e", "serial": "004D00283133510F37363734" }, "flash": "%s"%s } } ] }\n' % (flash, debug),
    )
    dump = zephyr_dump(t, "cortexm")
    chip(t, dump)
    tool(t, flash, "flash.bin", "0x080e0000")
    return gdb, len(dump)


def chip(t, dump):
    with open(t.path("flash.bin"), "wb") as f:
        f.write(dump)


def reads(t):
    with open(t.path("log")) as f:
        out = f.read().split("\n")[:-1]
    t.write("log", "")
    return out


def run(t, *steps, folder="fw"):
    """What each step printed, its lines joined."""
    b = t.blit(size="1400x900", cwd=t.path(folder))
    out = []
    try:
        for s in ("workdir:" + t.path(folder) + ";settle:60000",) + steps:
            out.append(" | ".join(l.replace(t.dir, "@").strip().removeprefix("emb: ") for l in said(b, s)))
    finally:
        b.close()
        end_left(t)
    return out


def has(t, what, got, part):
    t.check(what, part if part in got else got, part)


def lacks(t, what, got, part):
    t.check(what, got if part in got else "", "")


UNREAD = "The board holds a crash dump that has not been read"


def test_a_board_that_holds_one(t):
    setup(t)
    gdb, size = zephyr(t)
    # Looked at as the project opens: said, 256 bytes of it read.
    got = run(t, STATE)
    has(t, "said as the project opens", got[0], UNREAD)
    t.check("found out with one short read", reads(t), ["probe-rs 0x80e0000 256"])
    t.check("what it knows", got[1], "look: unread | kept: - | offered")

    # Read: the dump alone (not the whole place), and opened where it crashed.
    got = run(t, READ, "debugwait:stopped;debugwait:answers;debugdump;debugfault;debugpanel;debugrows:Call stack:9;key:shift+F5;debugwait:idle" if gdb else "frame", STATE)
    t.check("the start, then as much as there is", reads(t)[1:3], ["probe-rs 0x80e0000 1024", "probe-rs 0x80e0000 %d" % ((size + 3) & ~3)])
    if gdb:
        has(t, "in the debugger, where it crashed", got[2], "stack: motor_step motor_run")
        has(t, "why", got[2], "Precise data bus fault in motor_step (main.c:16)")
    lacks(t, "nothing left to say", got[3], "offered")
    kept = re.search(r"kept: ([0-9a-f]{16})", got[3])
    t.check("kept", bool(kept), True)
    t.check("in the project's state", sum(f.endswith("-%d-%s.dump" % (size, kept and kept[1])) for _, _, fs in os.walk(t.path("state")) for f in fs), 1)

    # The next time blit starts, that one has been read; another crash has not.
    got = run(t, STATE)
    lacks(t, "read before: not said again", got[0], UNREAD)
    has(t, "known by its bytes", got[1], "look: read before")
    dump = bytearray(zephyr_dump(t, "cortexm"))
    dump[60] ^= 1
    dump[10:12] = struct.pack("<H", sum(dump[16:]) & 0xFFFF)
    chip(t, bytes(dump))
    has(t, "another crash of the same size: said", run(t)[0], UNREAD)


def test_when_there_is_none(t):
    setup(t)
    zephyr(t)
    chip(t, b"")  # (erased)
    got = run(t, STATE, READ)
    has(t, "nothing there: nothing said", got[1], "look: none")
    has(t, "asked for: said", got[2], "No crash dump in the board's flash: coredump_partition is empty")
    dump = bytearray(zephyr_dump(t, "cortexm"))
    dump[300] ^= 0x10
    chip(t, bytes(dump))
    has(t, "a damaged one", run(t, READ, "settle:60000")[1], "checksum")


def test_not_looked_at(t):
    setup(t, flash__dump_look="false")
    zephyr(t)
    run(t, "settle:60000")
    t.check("flash.dump_look off: the board is left alone", reads(t), [])
    setup(t)
    shutil.rmtree(t.path("usb/1-1"))
    got = run(t, STATE)
    has(t, "its probe not plugged in", got[1], "look: no probe")
    t.check("no tool is run", reads(t), [])


def test_another_program(t):
    # The project's program is not the one that crashed: refused, with the reason.
    setup(t)
    zephyr(t, "riscv")
    got = run(t, READ, "settle:60000;frame;debugdump")
    has(t, "another program's dump", got[1] + got[2], "the dump is of a program for Cortex-M")
    has(t, "nothing is debugged", got[2], "idle")


def test_openocd_and_a_missing_tool(t):
    setup(t)
    gdb, size = zephyr(t, flash="openocd")
    got = run(t, READ, "debugwait:stopped;debugwait:answers;debugdump;key:shift+F5;debugwait:idle" if gdb else "frame")
    t.check("OpenOCD: a short look, the start, all of it", reads(t)[:3], ["openocd 0x80e0000 256", "openocd 0x80e0000 1024", "openocd 0x80e0000 %d" % ((size + 3) & ~3)])
    if gdb:
        has(t, "and opened", got[2], "stack: motor_step motor_run")
    os.remove(t.path("flash.bin"))
    has(t, "a chip that does not answer", run(t, READ)[1], "could not read the board's flash: its output is in its tab")
    if not shutil.which("probe-rs"):
        zephyr(t, flash="probe-rs")
        os.remove(t.path("bin/probe-rs"))
        has(t, "a tool that is not installed: named", run(t, READ)[1], "probe-rs is not installed")


def test_a_picos(t):
    # An RP2040, whose tool only reaches its boot ROM: saved by picotool, its
    # options in the order the real one takes them (fakepicotool.py).
    setup(t)
    _, size = zephyr(t)
    t.write("fw/build/zephyr/zephyr.dts", DTS % ("10000000", "10000000", 0x20000))
    t.write(
        "fw/.blit/run.json",
        '{ "configurations": [ { "name": "fw", "program": "build/zephyr/zephyr.elf", "board": { "chip": "RP2040", "elf": "build/zephyr/zephyr.elf", '
        '"probe": { "kind": "pico-serial", "usb": "2e8a:000a", "serial": "0123456789ABCDEF" }, "flash": "picotool" } } ] }\n',
    )
    with open(t.path("flash.bin"), "rb") as f:
        dump = f.read()
    with open(t.path("held"), "wb") as f:
        f.write(b"\xff" * 0xE0000 + dump + b"\xff" * (0x20000 - len(dump)))
    t.write("bin/picotool", '#!/bin/sh\nexec "%s" "%s" "%s" "%s" "$@"\n' % (sys.executable, os.path.join(t.here, "drive/fakepicotool.py"), t.path("held"), t.path("log")), 0o755)
    run(t, READ)
    t.check(
        "its start, then all of it",
        [re.sub(r" \S*/reading\.\d+", " FILE", l) for l in reads(t)],
        ["picotool save -r 0x100e0000 0x%x FILE -t bin --ser 0123456789ABCDEF -f" % (0x100E0000 + n) for n in (1024, (size + 3) & ~3)],
    )


def esp(t, chip_name, dump):
    """An ESP-IDF project of that chip, built; its flash holds the dump."""
    arguments = '{ "write_flash_args": [], "flash_settings": { "flash_mode": "dio", "flash_size": "2MB", "flash_freq": "80m" }, "flash_files": { "0x10000": "app.bin", "0x8000": "partition_table/partition-table.bin" }, "app": { "offset": "0x10000", "file": "app.bin" }, "extra_esptool_args": { "after": "hard_reset", "before": "default_reset", "stub": true, "chip": "%s" } }\n'
    t.write("fw/sdkconfig", 'CONFIG_IDF_TARGET="%s"\nCONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions.csv"\n' % chip_name)
    t.write("fw/CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\ninclude($ENV{IDF_PATH}/tools/cmake/project.cmake)\nproject(app)\n")
    t.write("fw/partitions.csv", "nvs, data, nvs, 0x9000, 0x6000,\nfactory, app, factory, 0x10000, 1M,\ncoredump, data, coredump, 0x110000, 64K,\n")
    t.write("fw/build/flasher_args.json", arguments % chip_name)

    def part(name, kind, sub, at, size):
        return struct.pack("<2sBBII16sI", b"\xaa\x50", kind, sub, at, size, name, 0)

    table = part(b"nvs", 1, 2, 0x9000, 0x6000) + part(b"factory", 0, 0, 0x10000, 0x100000) + part(b"coredump", 1, 3, 0x110000, 0x10000)
    for name, data in (("partition_table/partition-table.bin", table.ljust(0xC00, b"\xff")), ("app.bin", b"\xe9" + bytes(4095))):
        os.makedirs(os.path.dirname(t.path("fw/build", name)), exist_ok=True)
        with open(t.path("fw/build", name), "wb") as f:
            f.write(data)
    shutil.copy(os.path.join(t.here, "flashdump", chip_name + ".elf"), t.path("fw/build/app.elf"))
    with open(os.path.join(t.here, "flashdump", dump + ".dump"), "rb") as f:
        chip(t, f.read())
    tool(t, "esptool", "flash.bin", "0x110000")


def test_an_esp32c3(t):
    setup(t)
    esp(t, "esp32c3", "esp32c3")
    gdb = gdb_for("riscv:rv32", "riscv32-esp-elf-gdb", "gdb-multiarch", "gdb")
    got = run(t, STATE, READ, "debugwait:stopped;debugwait:answers;debugdump;debugfault;debugpanel;debugrows:Call stack:9;key:shift+F5;debugwait:idle" if gdb else "frame")
    t.check("read by esptool, and only when asked (it resets the chip)", reads(t), ["esptool 0x110000 65536"])
    if gdb:
        has(t, "opened: its tasks' own ELF, the abort in the project's code", got[3], "abort() was called at PC 0x42009351")
        has(t, "the stack", got[3], "abort | fail_once")


def test_an_esp32(t):
    setup(t)
    esp(t, "esp32", "esp32")
    gdb = gdb_for("xtensa", "xtensa-esp32-elf-gdb")
    got = run(t, READ, "debugwait:stopped;debugwait:answers;debugdump;debugfault;debugpanel;debugrows:Call stack:9;key:shift+F5;debugwait:idle" if gdb else "settle:60000;debugwait:idle;debugdump")
    if gdb:
        has(t, "an Xtensa's, opened", got[2], "abort | fail_once")
    else:
        has(t, "no gdb for an Xtensa: named", got[1] + got[2], "xtensa-esp32-elf-gdb")
    # The dump of the C3, on a project for this chip.
    with open(os.path.join(t.here, "flashdump", "esp32c3.dump"), "rb") as f:
        chip(t, f.read())
    got = run(t, READ, "settle:60000")
    has(t, "another chip's dump: refused", got[1] + got[2], "the dump is of a program for RISC-V")


def test_what_the_board_says(t):
    # In a monitor: a dump just written, and one found as it starts.
    setup(t)
    esp(t, "esp32c3", "esp32c3")
    found = "I (412) esp_core_dump_flash: Found core dump 3224 bytes in flash @ 0x110000"
    t.write("say", "#!/bin/sh\necho '%s'\necho done\nsleep 1\n" % found, 0o755)
    t.write("saved", "#!/bin/sh\necho 'I (921) esp_core_dump_flash: Core dump has been saved to flash.'\necho done\nsleep 1\n", 0o755)
    t.write(
        "fw/.blit/tasks.json",
        '{ "tasks": [ { "label": "monitor", "command": "%s" }, { "label": "crash", "command": "%s" } ] }\n' % (t.path("say"), t.path("saved")),
    )
    monitor, crash = "buildrun:monitor;buildwait;settle:60000;frame", "buildrun:crash;buildwait;settle:60000;frame"
    got = run(t, monitor, crash)
    has(t, "found as it starts", got[1], UNREAD)
    has(t, "written as it crashes", got[2], "The board crashed and kept a crash dump in its flash")
    got = run(t, READ, "settle:60000;frame", monitor)
    lacks(t, "read since: not unread any more", got[3], UNREAD)
    has(t, "and what is known of it said", got[3], "of the size of one read before")

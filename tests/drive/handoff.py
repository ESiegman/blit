"""Software for the processor in an FPGA design, made from the design's
hardware handoff (apphandoff.cpp, softproj.cpp): an .xsa for a Zynq, a
MicroBlaze V, a MicroBlaze and a Zynq UltraScale+, a csr.json for a LiteX
SoC (tests/handoff's samples). Each project made and built with the
compilers there are, with no warnings, and run in QEMU where it has the
board; a newer handoff laid over one that was changed by hand; the FPGA
programmed, the program loaded and debugged, in one command, through
stand-ins for xsdb, hw_server, openFPGALoader and OpenOCD: the first two
replay a session's words (tests/replay.sh), and the debug servers are QEMU
or fakecore.py behind the ports the real ones serve. What is missing is
said. No board, and none of AMD's tools, is used.
"""

import glob
import json
import os
import re
import shutil
import subprocess
import sys
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
MAKE = "command:Make software for a hardware handoff…;handoffwait;key:Return;handoffwait;frame;key:Return;handoffwait;"
UPDATE = "command:Update the software from its hardware handoff;handoffwait;"
DEBUG = "command:Program the FPGA, load the program and debug it;handoffwait;"

# A stand-in for one of the tools: its command line logged, then what it does.
STANDIN = """#!/bin/sh
printf '%s\\n' "TOOL $*" >>"$LOG"
"""


def sample(t, name):
    return os.path.join(t.here, "handoff", name)


def design(t, hwh="zynq.hwh", bits=b"the first bitstream", setup=True):
    """soc/: the design's folder, its handoff in it, as Vivado's Export Hardware writes one."""
    P = t.path("soc")
    os.makedirs(P, exist_ok=True)
    with zipfile.ZipFile(P + "/design.xsa", "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("xsa.json", "{}")
        z.write(sample(t, hwh), "design_1.hwh")
        z.writestr("design_1_wrapper.bit", bits)
        if setup:
            z.write(sample(t, "ps7_init.tcl"), "ps7_init.tcl")
    return P


def litex(t):
    """The same of a LiteX build: csr.json, its bitstream in gateware/."""
    P = t.path("soc")
    os.makedirs(P + "/gateware")
    shutil.copy(sample(t, "csr.json"), P)
    t.write("soc/gateware/top.bit", b"litex's bitstream")
    return P


def setup(t):
    t.init(INIT)
    for d in ("home", "bin"):
        os.makedirs(t.path(d))
    t.write("log", "")
    t.env.update(HOME=t.path("home"), LOG=t.path("log"), PATH=t.path("bin") + os.pathsep + t.env["PATH"])


def tool(t, name, script):
    t.write("bin/" + name, STANDIN.replace("TOOL", name) + script, 0o755)


def run(t, script, *files, **kw):
    P = t.path("soc")
    kw.setdefault("size", "1600x900")
    return [l.replace(t.dir, "@") for l in t.once("workdir:%s;%s" % (P, script), *files, cwd=P, **kw)]


def said(lines):
    # (That the Problems tab has them too is said a moment later: on show by then, or not.)
    return " ;; ".join(re.sub(r" \| design\.xsa \(hardware handoff\): (no|\d+) problems?", "", l) for l in lines if not l.startswith("blit: "))


def at(lines):
    """The same with what gdb said as it loaded left out (its speeds)."""
    return re.sub(r"; output: .*?(?= ;; |$)", "", said(lines))


def read(path):
    with open(path) as f:
        return f.read()


def log(t):
    return [l.replace(t.dir, "@") for l in read(t.path("log")).split("\n") if l]


def sizes(t):
    """The log, where what was loaded ends (the compiler's to say) as N."""
    return [re.sub(r"(written 0x(?:00000000|00100000|40000000) to 0x)[0-9a-f]+", r"\1N", l) for l in log(t)]


def configs(t):
    return [c["name"] for c in json.loads(read(t.path("soc/.blit/run.json")))["configurations"]]


def test_made(t):
    setup(t)
    P = design(t)
    got = run(t, MAKE + "toastdump;docdump:0")
    t.check("made, and its program shown", said(got),
            "Made software for ps7_cortexa9_0: build it, or Program the FPGA, load the program and debug it ;;  ;; > |// Yours: blit wrote this once, and does not write it again. board.h has what" )
    t.check("its files", sorted(os.path.relpath(p, P) for p in glob.glob(P + "/software/**", recursive=True, include_hidden=True) if os.path.isfile(p)),
            ["software/" + f for f in (".gitignore", "Makefile", "cable.cfg", "hw/board.c", "hw/board.h", "hw/compiler.c", "hw/design.bit", "hw/drivers/arm_gic.h",
                                       "hw/drivers/arm_global_timer.h", "hw/drivers/axi_gpio.h", "hw/drivers/cadence_uart.h", "hw/handoff.json", "hw/hw.mk", "hw/memory.h", "hw/platform.h",
                                       "hw/program.tcl", "hw/ps7_init.tcl", "hw/setup.gdb", "hw/soc.ld", "hw/soc.svd", "hw/start.S", "hw/wiring.h", "memory.memmap", "src/main.c")])
    t.check("its ways to the board, and one with none", configs(t), ["software (hw_server)", "software (OpenOCD)", "software (QEMU)"])
    t.check("its build", [x["label"] for x in json.loads(read(P + "/.blit/tasks.json"))["tasks"]], ["Build software", "Clean software"])
    t.check("the bitstream is the design's", read(P + "/software/hw/design.bit"), "the first bitstream")
    t.check("the handoff as a page", [l for l in run(t, "command:Show the hardware handoff;handoffwait;key:Return;handoffwait;settle;frame;docdump:60") if "axi_gpio_leds" in l or "ps7_cortexa9_0" in l],
            ["  ## ps7_cortexa9_0", "  - axi_gpio_leds at `0x41200000`, 64K: axi_gpio 2.0, with a driver (`axi_gpio.h`)"])
    t.write("soc/other/Makefile", "all:\n")
    t.check("a folder with something else's Makefile is left alone",
            said(run(t, "command:Make software for a hardware handoff…;handoffwait;key:Return;handoffwait;frame;key:ctrl+a;text:other;key:Return;handoffwait;toastdump")),
            "@/soc/other has a Makefile or an hw folder already, which blit did not make: choose another folder")
    # Its files, run.json and tasks.json taken back in one go.
    shutil.rmtree(P + "/software")
    shutil.rmtree(P + "/.blit")
    run(t, MAKE + "command:Undo the last change to files;remotewait;frame")
    t.check("undone", os.path.exists(P + "/software/src/main.c") or bool(configs(t) if os.path.exists(P + "/.blit/run.json") else []), False)


def test_none(t):
    setup(t)
    os.makedirs(t.path("soc"))
    t.write("soc/notes.json", "{}")
    t.check("no software yet: said", said(run(t, UPDATE + "toastdump;" + DEBUG + "toastdump")),
            " ;; ".join(["There is no software made from a hardware handoff here yet: Make software for a hardware handoff…"] * 2))
    t.write("soc/bad.xsa", b"PK\x03\x04 cut short")
    t.check("a handoff that cannot be read: said", said(run(t, "command:Make software for a hardware handoff…;handoffwait;key:Return;handoffwait;toastdump")), "bad.xsa: too short to be a zip")


def test_newer(t):
    LEFT = ("Updated software from design.xsa: 5 changes in the hardware, 2 for you to look at [Show] ;; button: ▶ software (hw_server) | design.xsa 2 | "
              "file software/src/main.c | >E 4 AXI_GPIO_BUTTONS_BASE is no longer in the hardware (design.xsa) | "
              "file software/hw/wiring.h | W 1 The new handoff changes this file, and so did you: the new one is wiring.h.new")
    # The hardware changes under a program: what blit wrote follows it, what
    # the user wrote stays, and where that names what is gone is a problem.
    setup(t)
    P = design(t)
    run(t, MAKE)
    main = "#include \"board.h\"\n\nint main(void) {\n    return (int)REG32(AXI_GPIO_BUTTONS_BASE);\n}\n"
    t.write("soc/software/src/main.c", main)
    t.write("soc/software/hw/wiring.h", read(P + "/software/hw/wiring.h") + "/* mine */\n")
    before = read(P + "/software/Makefile")
    t.check("the same handoff: nothing to do", said(run(t, UPDATE + "toastdump")), "software is as design.xsa has it already")
    design(t, "zynq-newer.hwh", b"the second bitstream")
    got = run(t, UPDATE + "toastdump;settle;frame;problemsdump;toastclick;settle;frame;docdump:60")
    got = said(got)
    t.check("what the new hardware changed, and what is left for the user", got[:len(LEFT)], LEFT)
    t.check("as a page", re.findall(r"  - ([^;]*)", got), [
        "axi_gpio_leds moved from 0x41200000 to 0x41210000 ", "new: axi_timer_0 (axi_timer) at 0x42800000 ", "new: ps7_ttc_0 (ps7_ttc) at 0xF8001000 ",
        "gone: axi_gpio_buttons (axi_gpio) ", "axi_bram_ctrl_0 is now at 0x40000000 size 16K ",
        "You changed `hw/wiring.h`, and the hardware did too: yours is kept, and the new one is `hw/wiring.h.new` ",
        "`src/main.c` line 4: AXI_GPIO_BUTTONS_BASE is no longer in the hardware (design.xsa)"])
    t.check("the program is as it was", read(P + "/software/src/main.c") == main and read(P + "/software/Makefile") == before, True)
    t.check("the new bitstream", read(P + "/software/hw/design.bit"), "the second bitstream")
    t.check("the changed file is kept, the new one beside it", (read(P + "/software/hw/wiring.h").endswith("/* mine */\n"), os.path.exists(P + "/software/hw/wiring.h.new")), (True, True))
    # The one command stops at what is left for the user (and goes on when it is pressed again).
    design(t)
    run(t, UPDATE)
    design(t, "zynq-newer.hwh", b"the second bitstream")
    t.check("a newer handoff that leaves something to look at: not debugged yet", said(run(t, DEBUG + "toastdump;settle;frame;problemsdump;debugdump")), LEFT + " ;; idle")


def compiled(t, name):
    """The project of soc/ built with its own Makefile, no word of a warning."""
    P = t.path("soc")
    r = subprocess.run(["make", "-C", P + "/" + name, "-j4"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=t.env)
    words = [l for l in r.stdout.split("\n") if re.search(r"warning|error|Error", l)]
    t.check(name + " builds with no warning", (r.returncode, words), (0, []))
    return P + "/" + name + "/build/" + name + ".elf"


def cc(t, *names):
    if not any(shutil.which(n) for n in names):
        t.skip("no " + names[0])


def says(t, args, words):
    """What the program run so says on its serial port, until it has said `words` (60 s at most)."""
    out = t.path("serial")
    if os.path.exists(out):
        os.remove(out)
    q = subprocess.Popen(args + ["-display", "none", "-monitor", "none", "-serial", "file:" + out], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    try:
        drive.wait_for(lambda: os.path.exists(out) and words in read(out) or q.poll() is not None, 60)
    finally:
        q.kill()
        q.wait()
    got = read(out) if os.path.exists(out) else q.stderr.read().decode()
    return words if words in got else got


def test_builds_zynq(t):
    cc(t, "arm-none-eabi-gcc")
    setup(t)
    design(t)
    # (Built by blit, by the run configuration's own build.)
    got = run(t, MAKE + "buildsettle;buildrun:Build software;buildwait;progressdump;settle;frame;problemsdump")
    t.check("blit builds it", re.sub(r"text .*? bss [0-9.]+ KB", "SIZES", said(got)), "button: ▶ Build software | row: done · SIZES ;; button: ▶ Build software | file 0")
    elf = compiled(t, "software")
    if shutil.which("qemu-system-arm"):
        t.check("it runs", says(t, ["qemu-system-arm", "-M", "xilinx-zynq-a9", "-m", "128M", "-kernel", elf], "tick 2"), "tick 2")


def test_builds_riscv(t):
    cc(t, "riscv64-unknown-elf-gcc", "riscv64-elf-gcc", "riscv32-unknown-elf-gcc", "riscv-none-elf-gcc")
    setup(t)
    P = design(t, "microblazev.hwh", setup=False)
    run(t, MAKE)
    elf = compiled(t, "software")
    machines = subprocess.run(["qemu-system-riscv32", "-M", "help"], stdout=subprocess.PIPE, text=True).stdout if shutil.which("qemu-system-riscv32") else ""
    if "amd-microblaze-v-generic" in machines:
        t.check("a MicroBlaze V's runs", says(t, ["qemu-system-riscv32", "-M", "amd-microblaze-v-generic", "-device", "loader,file=%s,cpu-num=0" % elf], "tick 2"), "tick 2")
    shutil.rmtree(P)
    litex(t)
    run(t, MAKE)
    elf = compiled(t, "software")
    t.check("and LiteX's, as the bytes its serial boot sends too", os.path.getsize(elf[:-4] + ".bin") < 65536, True)


def test_builds_microblaze(t):
    cc(t, "microblazeel-xilinx-elf-gcc", "mb-gcc", "microblaze-elf-gcc", "microblazeel-elf-gcc")
    setup(t)
    design(t, "microblaze.hwh", setup=False)
    run(t, MAKE)
    elf = compiled(t, "software")
    if shutil.which("qemu-system-microblaze"):
        t.check("it runs", says(t, ["qemu-system-microblaze", "-M", "petalogix-ml605", "-kernel", elf], "tick 2"), "tick 2")


def test_builds_zynqmp(t):
    cc(t, "aarch64-none-elf-gcc", "aarch64-linux-gnu-gcc", "aarch64-elf-gcc")
    setup(t)
    design(t, "zynqmp.hwh", setup=False)
    run(t, MAKE)
    elf = compiled(t, "software")
    if shutil.which("qemu-system-aarch64"):
        t.check("it runs", says(t, ["qemu-system-aarch64", "-M", "xlnx-zcu102", "-m", "2G", "-device", "loader,file=%s,cpu-num=0" % elf], "tick 2"), "tick 2")


def debugger(t, architecture):
    """A gdb that has Python (for its -i dap) and this processor, else the test skipped."""
    for g in ("gdb-multiarch", "arm-none-eabi-gdb" if architecture == "arm" else "riscv64-unknown-elf-gdb", "riscv64-elf-gdb", "gdb"):
        p = shutil.which(g)
        if not p:
            continue
        r = subprocess.run([p, "-q", "-batch", "-ex", "set architecture " + architecture, "-ex", "python print(41 + 1)"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        if r.stdout.strip().split("\n")[-1] == "42" and "Undefined" not in r.stderr:
            return p
    t.skip("no gdb for %s with Python (gdb -i dap needs it)" % architecture)


def ports(t, gdb):
    """The project's run configurations with a port of this test's own, and that gdb."""
    path = t.path("soc/.blit/run.json")
    port = 20000 + os.getpid() % 20000
    text = re.sub(r'"port": 300\d', '"port": %d' % port, read(path)).replace('"debug": { ', '"debug": { "gdb": "%s", ' % gdb)
    t.write("soc/.blit/run.json", text)
    t.env["GDB_PORT"] = str(port)


def core(t, arch):
    return 'exec "%s" "%s" %s ' % (sys.executable, sample(t, "fakecore.py"), arch)


def xsdb(t, replay="xsdb-zynq.txt", then=""):
    tool(t, "xsdb", 'sh "%s/replay.sh" "${REPLAY:-%s}" || exit $?\n%s' % (t.here, sample(t, replay), then))


MAIN = "stopped (breakpoint); stack: main@6; vars:"


def test_debug_zynq(t):
    # hw_server's way: xsdb programs the FPGA and sets the processor up,
    # hw_server serves gdb, which loads the program and runs it to main.
    # hw_server is QEMU's Zynq here, so the program loaded really runs.
    cc(t, "arm-none-eabi-gcc")
    gdb = debugger(t, "arm")
    if not shutil.which("qemu-system-arm"):
        t.skip("no qemu-system-arm (QEMU)")
    setup(t)
    P = design(t)
    run(t, MAKE)
    ports(t, gdb)
    xsdb(t)
    tool(t, "hw_server", 'exec qemu-system-arm -M xilinx-zynq-a9 -m 128M -display none -monitor none -serial "file:$SERIAL" -S -gdb tcp:127.0.0.1:$GDB_PORT\n')
    t.env["SERIAL"] = t.path("serial")
    line = 1 + next(k for k, l in enumerate(read(P + "/software/src/main.c").split("\n")) if "tick" in l and "print" in l)
    got = run(t, DEBUG + "debugwait:stopped;debugdump;progressdump;break:%d;key:F5;debugwait:stopped;key:F5;debugwait:stopped;debugdump;key:shift+F5;debugwait:idle" % line, P + "/software/src/main.c", size="2400x900")
    t.check("programmed, loaded, run to main, then to a breakpoint in its loop", re.sub(r"in [0-9.]+ (?:µs|ms|s)", "in N s", at(got)),
            "stopped (breakpoint); stack: main@6; vars: ;; button: ▶ software (hw_server) · Loaded into SRAM in N s | row: done · Loaded into SRAM in N s ;; stopped (breakpoint); stack: main@9; vars: n=1")
    t.check("what was run", log(t), ["xsdb software/hw/program.tcl", "hw_server -s tcp:127.0.0.1:3121"])
    t.check("the program really ran", "tick 1" in read(t.path("serial")), True)
    # Again: the FPGA programmed again (that is what resets the processor), and a new handoff taken in first.
    t.write("log", "")
    design(t, bits=b"another bitstream")
    got = run(t, DEBUG + "debugwait:stopped;debugdump;key:shift+F5;debugwait:idle", P + "/software/src/main.c")
    t.check("again, with a new bitstream", (at(got), read(P + "/software/hw/design.bit"), [l.split(" ")[0] for l in log(t)]), (MAIN, "another bitstream", ["xsdb", "hw_server"]))
    # No board: nothing is debugged, and why is said.
    t.write("log", "")
    got = run(t, DEBUG + "flashwait;buildwait;debugwait:idle;settle;frame;problemsdump", env={"REPLAY": sample(t, "xsdb-fail.txt")}, size="2200x900")
    t.check("no board there", (said(got), [l.split(" ")[0] for l in log(t)]),
            ('button: ▶ software (hw_server) · 1 error · stopped | Program software (hw_server) 1 · failed (exit 1) | file xsdb | '
             '>E 1 no targets found with "name =~ "APU*"". available targets: none', ["xsdb"]))


def test_debug_zynq_openocd(t):
    # OpenOCD's way: openFPGALoader programs the FPGA, and gdb sets the
    # processor system up from Vivado's ps7_init.tcl before it loads.
    cc(t, "arm-none-eabi-gcc")
    gdb = debugger(t, "arm")
    setup(t)
    P = design(t)
    run(t, MAKE)
    ports(t, gdb)
    tool(t, "openFPGALoader", 'sh "%s/replay.sh" "%s/progress/ofl-sram-pipe.txt"\n' % (t.here, t.here))
    # (What the setup asks of the chip: its silicon's version, 3.1, and the clocks and the DDR ready.)
    t.env["FAKE_REGISTERS"] = "0xf8007080=0x30800100 0xf800010c=0x0000003f 0xf8000b74=0x00002000 0xf8006054=0x00000001"
    tool(t, "openocd", core(t, "arm") + '- "$LOG"\n')
    got = run(t, "runconfchoose:software (OpenOCD);" + DEBUG + "debugwait:stopped;debugdump;key:shift+F5;debugwait:idle", P + "/software/src/main.c", size="2200x900")
    t.check("run to main", at(got), MAIN)
    t.check("the FPGA programmed, the processor set up, the program loaded",
            [l for l in sizes(t) if not l.startswith("written 0xf8")],
            ["openFPGALoader -b arty_z7_20 software/hw/design.bit", "openocd -c gdb_port pipe -c tcl_port disabled -c telnet_port disabled -f software/cable.cfg -f target/zynq_7000.cfg -c [target current] configure -rtos auto -c [target current] configure -event gdb-detach { resume }", "monitor halt", "monitor sleep 1", "written 0xe0000034 to 0xe0000038",
             "written 0x00100000 to 0xN", "stopped at a breakpoint", "let go of"])
    t.check("the pins, the clocks, the DDR, then the logic let in", [a for a in (l.split(" ")[1] for l in log(t) if l.startswith("written 0xf8")) if not a.startswith("0xf800000")],
            ["0xf8000738", "0xf8000110", "0xf8000100", "0xf8000128", "0xf8006000", "0xf8000900", "0xf8000240"])


def test_debug_litex(t):
    # LiteX's: openFPGALoader for the board csr.json names, OpenOCD by the
    # project's own target file (the debug module behind the FPGA's JTAG).
    cc(t, "riscv64-unknown-elf-gcc", "riscv64-elf-gcc", "riscv32-unknown-elf-gcc", "riscv-none-elf-gcc")
    gdb = debugger(t, "riscv:rv32")
    setup(t)
    P = litex(t)
    run(t, MAKE)
    ports(t, gdb)
    tool(t, "openFPGALoader", 'sh "%s/replay.sh" "%s/progress/ofl-sram-pipe.txt"\n' % (t.here, t.here))
    tool(t, "openocd", core(t, "riscv") + '- "$LOG"\n')
    got = run(t, DEBUG + "debugwait:stopped;debugdump;key:shift+F5;debugwait:idle", P + "/software/src/main.c", size="2200x900")
    t.check("run to main", at(got), MAIN)
    t.check("the FPGA programmed, the program loaded", sizes(t),
            ["openFPGALoader -c digilent software/hw/design.bit", "openocd -c gdb_port pipe -c tcl_port disabled -c telnet_port disabled -f software/cable.cfg -f software/hw/openocd.cfg -c [target current] configure -rtos auto -c [target current] configure -event gdb-detach { resume }", "monitor halt", "written 0x40000000 to 0xN", "stopped at a breakpoint", "let go of"])


def test_debug_microblazev(t):
    # A MicroBlaze V's, at hw_server's port for 32-bit RISC-V; and an
    # hw_server that runs already (xsdb leaves its own): that one is used.
    cc(t, "riscv64-unknown-elf-gcc", "riscv64-elf-gcc", "riscv32-unknown-elf-gcc", "riscv-none-elf-gcc")
    gdb = debugger(t, "riscv:rv32")
    setup(t)
    P = design(t, "microblazev.hwh", setup=False)
    run(t, MAKE)
    t.check("its port", re.findall(r'"port": \d+', read(P + "/.blit/run.json")), ['"port": 3004'])
    ports(t, gdb)
    xsdb(t)
    tool(t, "hw_server", core(t, "riscv") + '127.0.0.1:$GDB_PORT "$LOG"\n')
    go = DEBUG + "debugwait:stopped;debugdump;key:shift+F5;debugwait:idle"
    ran = ["xsdb software/hw/program.tcl", "hw_server -s tcp:127.0.0.1:3121", "written 0x00000000 to 0xN", "stopped at a breakpoint", "let go of"]
    t.check("run to main", at(run(t, go, P + "/software/src/main.c")), MAIN)
    t.check("what was run", sizes(t), ran)
    t.write("log", "")
    xsdb(t, then=core(t, "riscv").replace("exec ", "") + '127.0.0.1:$GDB_PORT "$LOG" behind\n')
    tool(t, "hw_server", 'sleep 0.3; echo "ERROR: Cannot create listening port 127.0.0.1:3121: Socket bind error. Address already in use" >&2; exit 1\n')
    t.check("one that runs already", at(run(t, go, P + "/software/src/main.c")), MAIN)
    t.check("what was run then", sizes(t), ran)


def test_what_is_missing(t):
    setup(t)
    design(t)
    bare = t.path("bare")
    os.makedirs(bare)
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" xsdb hw_server openocd openFPGALoader arm-none-eabi-gcc clang', "sh", t.here, bare], check=True)
    env = {"PATH": bare}
    run(t, MAKE, env=env)
    t.check("no compiler: said by the build", re.sub(r">E \d+ ", ">E N ", said(run(t, "buildsettle;buildrun:Build software;buildwait;settle;frame;problemsdump", env=env))),
            "button: ▶ Build software · 1 error | Build software 1 · failed (exit 2) | file software/Makefile | >E N No compiler for a Cortex-A9 here: install arm-none-eabi-gcc, or clang with lld.")
    # (Its build is out of the way here.)
    path = t.path("soc/.blit/run.json")
    t.write("soc/.blit/run.json", re.sub(r'"build": "[^"]*",? ?', "", read(path)))
    t.check("none of the tools: the first way's is named", said(run(t, DEBUG + "flashwait;debugwait:idle;toastdump", env=env)), "xsdb is not installed on " + t.machine)
    ports(t, debugger(t, "arm"))  # (the gdb is looked for before the server)
    t.write("bin/xsdb", STANDIN.replace("TOOL", "xsdb"), 0o755)
    t.check("no hw_server: said", said(run(t, DEBUG + "flashwait;debugwait:idle;debugdump", env={"PATH": t.path("bin") + os.pathsep + bare})), "idle error: hw_server is not installed on " + t.machine)


def test_where_amd_installs_them(t):
    # Vivado's and Vitis's programs are on no PATH (settings64.sh puts them
    # there, for one shell): xsdb and hw_server found where 2026.2 has them,
    # beside vivado, and AMD's own GCC for its processors, that comes with
    # Vitis, taken where there is no other.
    setup(t)
    design(t, "microblazev.hwh", setup=False)
    bare = t.path("bare")
    os.makedirs(bare)
    gccs = ["riscv64-unknown-elf-gcc", "riscv64-elf-gcc", "riscv32-unknown-elf-gcc", "riscv-none-elf-gcc", "clang"]
    subprocess.run(["sh", "-c", '. "$1/without.sh" && shift && without "$@"', "sh", t.here, bare, "xsdb", "hw_server"] + gccs, check=True)
    run(t, MAKE)
    amd = t.path("amd")
    t.write("amd/2025.2/gnu/riscv/lin/bin/riscv64-unknown-elf-gcc", "#!/bin/sh\n", 0o755)
    t.write("amd/2026.2/gnu/riscv/lin/bin/riscv64-unknown-elf-gcc", "#!/bin/sh\n", 0o755)
    env = dict(t.env, PATH=bare, BLIT_VIVADO_HOMES=amd)
    made = subprocess.run(["make", "-n", "-C", t.path("soc/software")], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env).stdout
    t.check("AMD's GCC, the newest", sorted(set(re.findall(r"\S+-gcc\b", made.replace(t.dir, "@")))), ["@/amd/2026.2/gnu/riscv/lin/bin/riscv64-unknown-elf-gcc"])
    # (Its build is out of the way here.)
    t.write("soc/.blit/run.json", re.sub(r'"build": "[^"]*",? ?', "", read(t.path("soc/.blit/run.json"))))
    ports(t, debugger(t, "riscv:rv32"))
    t.write("amd/2026.2/Vivado/bin/xsdb", STANDIN.replace("TOOL", "xsdb"), 0o755)
    t.write("amd/2026.2/Vivado/bin/hw_server", STANDIN.replace("TOOL", "hw_server") + 'echo "ERROR: no cable" >&2; exit 1\n', 0o755)
    got = said(run(t, DEBUG + "flashwait;filewait:%s|hw_server;debugdump" % t.path("log"), env={"PATH": bare, "BLIT_VIVADO_HOMES": amd}))
    t.check("none of them said to be missing", "not installed" in got, False)
    t.check("AMD's xsdb and hw_server run", [l.split()[0] for l in log(t)][:2], ["xsdb", "hw_server"])

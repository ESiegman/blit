"""The Targets tool window's targets, found from what the project's folder
has: a target for each kind of code there (STM32 sources, an ESP-IDF
project, constraints and HDL, HIP kernels), this machine always; and what
is offered for each (the command search, the leader, the toolbar's Flash)
by whether it is there, and whether it can be used here (its tools, or its
board plugged in): one that cannot says "not set up" and is not flashed.
"""

import os
import shutil

CMAKE = "cmake_minimum_required(VERSION 3.20)\nproject(app LANGUAGES CXX)\nadd_executable(app main.cpp)\n"
STM = '#include "stm32h7xx.h"\n// Nucleo-H743ZI\nint main(void) { for (;;) {} }\n'
XDC = "set_property -dict { PACKAGE_PIN W5 IOSTANDARD LVCMOS33 } [get_ports clk]\ncreate_clock -period 10.00 -name sys_clk [get_ports clk]\n"
ARTY = ("set_property PACKAGE_PIN H5 [get_ports {led[0]}]\nset_property PACKAGE_PIN E3 [get_ports clk]\n"
        "set_property PACKAGE_PIN A8 [get_ports {sw[0]}]\n")
SV = "module top(input logic clk, output logic led);\n  always_ff @(posedge clk) led <= ~led;\nendmodule\n"
HIP = "#include <hip/hip_runtime.h>\n__global__ void saxpy(float a, const float* x, float* y) { y[0] += a * x[0]; }\n"


def scan(t, folder, then=""):
    """The targets found in the folder (a line each), then what `then` prints."""
    # (buildsettle: the folder looked through for its targets and its run
    # configurations read, which a frame then picks the board of; a fixed
    # wait was too short for both on a loaded CI machine.)
    out = t.once("workdir:%s;frame;buildsettle;frame;targets;%s" % (folder, then), size="1400x900")
    return [l for l in out if not l.startswith("[") and not l.startswith("blit:")]


def names(lines):
    return [l[2:].split(" | ")[0] for l in lines if l.startswith(("* ", "  "))]


def test_plain_cpp(t):
    d = t.path("plain")
    t.write("plain/CMakeLists.txt", CMAKE)
    t.write("plain/main.cpp", "int main() {}\n")
    out = scan(t, d, "allows:Program the FPGA (SRAM);allows:Flash the board;allows:Show the peripherals;allows:Show a program's GPU code (ISA)…")
    t.check("a C++ project: this machine alone", names(out), ["app"])
    t.check("and no board's, FPGA's or GPU's commands", out[-4:], ["no", "no", "no", "no"])


def test_stm32_sources(t):
    d = t.path("fw")
    t.write("fw/CMakeLists.txt", CMAKE)
    t.write("fw/main.cpp", "int main() {}\n")
    t.write("fw/firmware/blink.c", STM)
    out = scan(t, d, "allows:Show the peripherals;allows:Flash the board")
    t.check("STM32 sources: an STM32 target beside this machine", names(out), ["app", "STM32H743"])
    t.check("its views are offered", out[-2], "yes")
    stm = [l for l in out if l[2:].startswith("STM32H743")][0]
    t.check("flashing only once it can be (its toolchain here, or a probe)", out[-1], "no" if "not set up" in stm else "yes")


def test_a_project_in_a_folder_named_esp(t):
    # What is an ESP-IDF project's own (a folder esp... of the project's) is
    # no STM32's; a project that is itself in such a folder is looked through.
    d = t.path("esp/boards/fw")
    t.write("esp/boards/fw/CMakeLists.txt", CMAKE)
    t.write("esp/boards/fw/main.cpp", "int main() {}\n")
    t.write("esp/boards/fw/firmware/blink.c", STM)
    t.check("a project under ~/esp: its STM32 found", names(scan(t, d)), ["app", "STM32H743"])
    d = t.path("both")
    t.write("both/CMakeLists.txt", CMAKE)
    t.write("both/main.cpp", "int main() {}\n")
    t.write("both/esp32/main/blink.c", STM)
    t.check("a folder esp32 of the project's: not an STM32's", names(scan(t, d)), ["app"])


def test_fpga_needs_constraints(t):
    d = t.path("hdl")
    t.write("hdl/rtl/top.sv", SV)
    out = scan(t, d, "allows:Show the pins")
    t.check("HDL without constraints: no FPGA", [n for n in names(out) if n != "hdl"], [])
    t.check("and no FPGA's commands", out[-1], "no")
    t.write("hdl/constraints/basys3.xdc", XDC)
    out = scan(t, d, "allows:Show the pins")
    t.check("with a .xdc: the board", "Basys 3" in names(out), True)
    t.check("and its views", out[-1], "yes")


def test_hls_project(t):
    # A Vitis HLS project: its C++ is an FPGA's, so the HLS commands are
    # offered with no .xdc or HDL beside it; the rest of an FPGA's are not.
    d = t.path("hls")
    t.write("hls/hls_config.cfg", "part=xc7a35tcpg236-1\n[hls]\nsyn.top=fir\n")
    t.write("hls/fir.cpp", "void fir(int* y, int x) { *y = x; }\n")
    out = scan(t, d, "allows:Run HLS synthesis;allows:Point clangd at Vitis HLS's headers;allows:Show the pins")
    t.check("an HLS project: its HLS commands, not a board's pins", out[-3:], ["yes", "yes", "no"])
    # Another HLS tool's run in a C project: its schedule can be shown, and
    # Vitis HLS's own commands are not offered; a plain project has neither.
    t.write("bambu/dot.c", "int dot(int a) { return a; }\n")
    both = "allows:Show the HLS schedule;allows:Run HLS synthesis"
    t.check("no run yet: no schedule", scan(t, t.path("bambu"), both)[-2:], ["no", "no"])
    t.write("bambu/HLS_output/dot/dot/HLS_scheduling.dot", "digraph G {\n}\n")
    t.check("a run of another tool: its schedule", scan(t, t.path("bambu"), both)[-2:], ["yes", "no"])


def test_hip_kernels(t):
    d = t.path("gpu")
    t.write("gpu/kernels/saxpy.hip", HIP)
    out = scan(t, d)
    gpu = [l for l in out if l[2:].startswith("HIP kernels")]
    t.check("a .hip file: a GPU target", len(gpu), 1)
    t.check("its kernels found", "saxpy" in gpu[0], True)


def test_kinds_forced_on_or_off(t):
    # init.lua's commands.*: a kind's commands offered always, or never,
    # whatever the project has (UX-5, FEAT-10).
    t.init('blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.commands.fpga = "on"\nblit.opt.commands.gpu = "off"\n')
    d = t.path("forced")
    t.write("forced/CMakeLists.txt", CMAKE)
    t.write("forced/kernels/saxpy.hip", HIP)
    out = scan(t, d, "allows:Show the pins;allows:Show the GPU's waves;allows:Show the peripherals")
    t.check("an FPGA's on with no FPGA, a GPU's off with kernels, a board's as the project has", out[-3:], ["yes", "no", "no"])


def test_fixtures_and_scratch_are_not_targets(t):
    # A project's tests' fixtures, what it vendors, and scratch folders are
    # not its targets (blit's own repository: an STM32's, a Basys 3's and
    # HIP's fixtures under tests/, a droplet's kernels in tmp-*/).
    d = t.path("tool")
    t.write("tool/CMakeLists.txt", CMAKE)
    t.write("tool/main.cpp", "int main() {}\n")
    t.write("tool/tests/stm32/blink.c", STM)
    t.write("tool/tests/wave/basys3.xdc", XDC)
    t.write("tool/tests/gpu/k.hip", HIP)
    t.write("tool/third_party/lib/k.cu", HIP)
    t.write("tool/tmp-droplet/k.hip", HIP)
    t.check("a C++ project with fixtures: this machine alone", names(scan(t, d)), ["app"])
    t.write("tool/gpu/kernels.hip", "#define __global__ __attribute__((global))\n" + HIP)
    gpu = [l for l in scan(t, d) if l[2:].startswith("HIP kernels")]
    t.check("its own kernels still are, a macro's attribute not taken for one", ["saxpy" in gpu[0], "__attribute__" in gpu[0]] if gpu else gpu, [True, False])


def test_the_toolbar_before_the_folder_is_looked_through(t):
    # The toolbar has the Targets window's list and no other: this machine
    # alone until the folder has been looked through, then what was found.
    t.write("board/CMakeLists.txt", CMAKE)
    t.write("board/tests/stm32/blink.c", STM)
    t.write("board/kernels/saxpy.hip", HIP)
    b = t.blit(size="1400x900")

    def listed(script):
        line = [l for l in b(script + ";studiodump") if l.startswith("task: ")][-1]
        return line.split(" | targets: ")[1].split(" | ")[0].replace("My Mac", "This machine")

    at_once = listed("workdir:%s;frame" % t.path("board"))  # (a quick machine may have looked it through by then)
    t.check("at once: this machine, and nothing the scan does not find", at_once if at_once != "This machine HIP kernels" else "This machine", "This machine")
    t.check("then its targets, no fixture's among them", listed("buildsettle;frame"), "This machine HIP kernels")


def test_build_folder_is_the_one_built(t):
    # Of several configured build folders, the one whose program was built
    # last (not whichever the folder's listing gives first).
    import os
    d = t.path("many")
    t.write("many/CMakeLists.txt", CMAKE)
    for b, kind in (("build-ci", "Debug"), ("build", "Release"), ("build-zz", "RelWithDebInfo")):
        t.write("many/%s/CMakeCache.txt" % b, "CMAKE_BUILD_TYPE:STRING=%s\nCMAKE_GENERATOR:INTERNAL=Ninja\nCMAKE_CXX_COMPILER:STRING=/usr/bin/c++\n" % kind)
    t.write("many/build-ci/app", "old", 0o755)
    t.write("many/build/app", "new", 0o755)
    os.utime(t.path("many/build-ci/app"), (1000000000, 1000000000))
    app = [l for l in scan(t, d) if l[2:].startswith("app")]
    t.check("the folder built last: build/, Release", ["Release" in app[0], "build-ci" in app[0]] if app else app, [True, False])


def test_chooser_rows_take_a_click(t):
    # The toolbar's run chooser: its halves open their menus, and a click
    # on a row chooses it (not the menu's backdrop, which closes it).
    import re

    t.write("both/CMakeLists.txt", CMAKE)
    t.write("both/main.cpp", "int main() {}\n")
    t.write("both/kernels/saxpy.hip", HIP)
    b = t.blit(size="1400x900")
    b("workdir:%s;frame;buildsettle;frame" % t.path("both"))

    def dump():
        return [l for l in b("frame;studiodump") if l.startswith("task: ")][-1]

    def at(line, name):
        m = re.search(r"(?:^| )%s@(-?\d+),(-?\d+)" % re.escape(name), line)
        return "%s,%s" % (m.group(1), m.group(2)) if m else None

    d = dump()
    t.check("the target first: this machine", d.split(" | ")[1] != "target: HIP kernels", True)
    b("click:%s" % at(d, "target"))
    d = dump()
    t.check("its half opens the targets' menu", "| menu 2:" in d and at(d, "HIP kernels") is not None, True)
    b("click:%s" % at(d, "HIP kernels"))
    d = dump()
    t.check("a click on a row chooses it, and closes the menu", [d.split(" | ")[1], "| menu " in d], ["target: HIP kernels", False])


def test_menu_bar_follows_the_targets(t):
    # macOS: the menu bar's Hardware menu has only what the project's
    # targets offer (no board's or FPGA's items for a plain C++ project,
    # only what any project has, such as a serial port; the FPGA's views
    # for HDL with constraints).
    import sys

    if sys.platform != "darwin":
        t.skip("the menu bar is macOS's")
    t.write("plain/CMakeLists.txt", CMAKE)
    t.write("plain/main.cpp", "int main() {}\n")
    out = scan(t, t.path("plain"), "menudump:Hardware")
    t.check("a C++ project: no board's or FPGA's items", any(x in out[-1] for x in ("Flash the board", "Show the pins", "FPGA and Vivado", "Program the FPGA")), False)
    t.write("hdl/rtl/top.sv", SV)
    t.write("hdl/constraints/basys3.xdc", XDC)
    out = scan(t, t.path("hdl"), "menudump:Hardware")
    t.check("HDL with constraints: the FPGA's views", "Show the pins" in out[-1] and "Show the peripherals" not in out[-1] and "GPU" not in out[-1], True)


def test_a_board_named_by_the_run_configuration(t):
    # Firmware with no device header (registers by address) whose run
    # configuration names its board: that chip a target, and picked, the
    # toolbar saying the board rather than this machine.
    d = t.path("bare")
    t.write("bare/main.c", "#define DWT_CYCCNT (*(volatile unsigned *)0xE0001004)\nint main(void) { for (;;) {} }\n")
    t.write("bare/.blit/run.json", '{"configurations": [{"name": "fw", "program": "fw.elf", "board": {"probe": {"kind": "stlink", "usb": "0483:3748"}, "chip": "STM32H743ZITx", "debug": {"preset": "openocd"}}}]}\n')
    out = scan(t, d, "studiodump")
    t.check("the run configuration's chip: a target", "STM32H743" in names(out), True)
    t.check("and the one picked", [l[2:].split(" | ")[0] for l in out if l.startswith("* ")], ["STM32H743"])


def test_command_families(t):
    """init.lua's commands.<family>: a family beyond the daily work offered
    as without the setting ("auto"), never ("off"), or always ("on") even
    where the project's kind would leave it out (UVM's with no HDL)."""
    d = t.path("plain2")
    t.write("plain2/CMakeLists.txt", CMAKE)
    t.write("plain2/main.cpp", "int main() {}\n")
    ask = "allows:Share this session…;allows:Show the Simulink model;allows:Show the UVM class hierarchy"
    # (The Simulink model's command is MATLAB code's, as without the setting: none here.)
    t.check("auto: as without it", scan(t, d, ask)[-3:], ["yes", "no", "no"])
    off = 'lua:blit.opt.commands.share = "off";lua:blit.opt.commands.eda = false;lua:blit.opt.commands.verification = "on";'
    t.check("off hides a family, on offers it anyway", scan(t, d, off + ask)[-3:], ["no", "no", "yes"])
    t.check("on offers the Simulink model's with no MATLAB code", scan(t, d, 'lua:blit.opt.commands.eda = "on";' + ask)[-3:], ["yes", "yes", "no"])


def test_the_fpgas_card(t):
    # What a constraint file sets, read as Tcl: a commented-out pin is none, a
    # port's name in any of its spellings, create_clock's options in any order
    # (Digilent's masters have -add first). Vivado where AMD's newer installer
    # puts it (VERSION/Vivado) is there.
    d = t.path("fp")
    t.write("fp/top.sv", SV)
    t.write("fp/basys3.xdc", "#set_property PACKAGE_PIN V17 [get_ports {sw[0]}]\nset_property -dict { PACKAGE_PIN W5 IOSTANDARD LVCMOS33 } [get_ports clk]\n"
            "set_property PACKAGE_PIN U16 [get_ports {led[0]}]\nset_property -dict {PACKAGE_PIN E19 IOSTANDARD LVCMOS33} [get_ports {led[1]}]; # led\n"
            "create_clock -add -name sys_clk_pin -period 10.00 -waveform {0 5} [get_ports clk]\n# create_clock -period 1 -name off [get_ports x]\n")
    t.write("amd/2025.2/Vivado/bin/vivado", "#!/bin/sh\n")
    os.chmod(t.path("amd/2025.2/Vivado/bin/vivado"), 0o755)
    env = {"BLIT_VIVADO_HOMES": t.path("amd")}
    card = lambda env: [l for l in t.once("workdir:%s;frame;buildsettle;frame;targets" % d, size="1400x900", env=env) if "Basys 3 | " in l][0].split(" | ")
    got = card(env)
    t.check("its pins and clock", [f for f in got if f.startswith(("top:", "clock:"))], ["top: top \u00b7 3 pins placed", "clock: sys_clk_pin 100.0 MHz"])
    t.check("Vivado found", [f.split(" \u00b7 ")[0] for f in got if f.startswith("tools:")], ["tools: Vivado"])
    out = t.once("workdir:%s;frame;command:Open the Tcl console\u2026;findnotes" % d, env=env)
    t.check("and in the Tcl console's list", out[-1].split(" | ")[0], "")


GPIO_SVD = """<device><name>STM32F407</name><width>32</width><size>32</size><peripherals>
<peripheral><name>GPIOA</name><description>General-purpose I/Os</description><baseAddress>0x40020000</baseAddress><registers>
<register><name>MODER</name><description>port mode register</description><addressOffset>0x0</addressOffset></register>
<register><name>ODR</name><description>port output data register</description><addressOffset>0x14</addressOffset></register>
</registers></peripheral></peripherals></device>
"""


def test_the_inspectors_registers(t):
    # A register's address by the project's SVD; with none, blit's own table
    # only for the chips it is of (an STM32H7's), and nothing for another's.
    code = "// Nucleo-%s\n#include \"stm32%sxx.h\"\nvoid f(void) { GPIOA->ODR = 1; }\nvoid g(void) { SysTick->VAL = 0; }\n"
    for d, board, family in (("h7", "H743ZI", "h7"), ("f4", "F407VG", "f4"), ("svd", "F407VG", "f4")):
        t.write(d + "/fw/main.c", code % (board, family))
    t.write("svd/chip.svd", GPIO_SVD)
    for d in ("h7", "f4", "svd"):
        t.write(d + "/CMakeLists.txt", CMAKE)
    t.write("svd/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { "chip": "STM32F407VG", "svd": "chip.svd" } } ] }\n')

    def said(d, at):
        P = t.path(d)
        out = t.once("workdir:%s;frame;buildsettle;targets;command:Show or hide the Inspector;click:%s;frame;settle;targets:inspector" % (P, at), P + "/fw/main.c", size="1500x900")
        return [l for l in out if l.startswith(("GPIOA", "SysTick->", "address |", "base |"))]

    t.check("an STM32H7's, by blit's own table", said("h7", "@2,25"), ["GPIOA->ODR", "address | 0x58020014", "base | 0x58020000"])
    t.check("an STM32F4's, with no SVD: no address of another chip's", said("f4", "@2,25"), [])
    t.check("the core's own are where every Cortex-M has them", said("f4", "@3,27"), ["SysTick->VAL", "address | 0xE000E018", "base | 0xE000E010"])
    t.check("by the project's SVD", said("svd", "@2,25"), ["GPIOA->ODR", "address | 0x40020014", "base | 0x40020000"])


def test_the_inspectors_program(t):
    # A function's place in the program: a Mac's (Mach-O) read too; one whose
    # symbols cannot be read says so, not that the function is not in it.
    t.grammar("c")  # (what language the file is in)
    t.init('blit.opt.lsp.servers.fake = { command = { "%s", "--functions" }, languages = { "c" }, roots = { "prog.c" } }\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n'
           % os.path.join(os.path.dirname(t.binary), "blit_fakelsp"))
    P = t.path("mac")
    t.write("mac/prog.c", open(os.path.join(t.here, "binaries/prog.c")).read() + "\nint not_built(int a) { return a; }\n")
    lines = open(P + "/prog.c").read().split("\n")
    at = lambda name: next((i, l.index(name) + 1) for i, l in enumerate(lines) if name + "(" in l and l.rstrip().endswith(("{", "}")))
    shutil.copy(os.path.join(t.here, "binaries/prog-arm64.macho"), P + "/prog")
    t.write("mac/bad", "no program at all\n" * 9)

    def said(program, name):
        t.write("mac/.blit/run.json", '{ "configurations": [ { "name": "p", "program": "%s" } ] }\n' % program)
        out = t.once("workdir:%s;frame;buildsettle;lspsettle;command:Show or hide the Inspector;click:@%d,%d;frame;lspsettle;wait:700;targets:inspector" % ((P,) + at(name)), P + "/prog.c", size="1500x1400")
        return [l for l in out if l.startswith(("In the program", "section |", "Not in it", "Whether it is"))]

    got = said("prog", "start")
    t.check("a Mach-O program's function", got[:1] + [l.split(" at ")[0] for l in got[1:]], ["In the program", "section | __TEXT,__text"])
    t.check("one that is not in it", [l[:9] for l in said("prog", "not_built")], ["In the pr", "Not in it"])
    t.check("a program that cannot be read: said", [l[:34] for l in said("bad", "start")], ["In the program", "Whether it is in it is not known: "])


def test_a_program_named_by_a_variable(t):
    # add_executable(${PROJECT_NAME} ...): the program, and the folder it is built in.
    d = t.path("var")
    t.write("var/CMakeLists.txt", "cmake_minimum_required(VERSION 3.20)\nproject(demo LANGUAGES CXX)\nadd_executable(${PROJECT_NAME} main.cpp)\n")
    t.write("var/main.cpp", "int main() {}\n")
    t.write("var/build/CMakeCache.txt", "CMAKE_BUILD_TYPE:STRING=Release\n")
    t.write("var/build-new/CMakeCache.txt", "CMAKE_BUILD_TYPE:STRING=Debug\n")
    t.write("var/build-new/demo", "built", 0o755)
    mine = [l[2:].split(" | ") for l in scan(t, d) if l[2:].startswith("demo |")]
    t.check("the program's name, and where it was built", [f for f in sum(mine, []) if f.startswith(("program:", "folder:"))], ["program: demo", "folder: build-new/"])


def test_the_fpgas_top(t):
    # The module whose ports the constraints name, not the first found.
    d = t.path("tops")
    t.write("tops/a_blink.sv", "module a_blink(input logic clk, output logic q);\nendmodule\n")
    t.write("tops/z_board.sv", "module z_board(input logic clk, input logic [1:0] sw, output logic [1:0] led);\n  a_blink u(.clk(clk), .q(led[0]));\nendmodule\n")
    t.write("tops/Arty-A7-35-Master.xdc", ARTY)
    mine = [l[2:].split(" | ") for l in scan(t, d) if "Arty" in l]
    t.check("the design's top", [f for f in sum(mine, []) if f.startswith("top:")], ["top: z_board \u00b7 3 pins placed"])


def test_rocm_elsewhere(t):
    # ROCm where ROCM_PATH says, with no hipcc on the PATH.
    d = t.path("gpu2")
    t.write("gpu2/saxpy.hip", HIP)
    os.makedirs(t.path("rocm/lib/cmake"))
    out = t.once("workdir:%s;frame;buildsettle;frame;targets" % d, size="1400x900", env={"ROCM_PATH": t.path("rocm")})
    t.check("found", [f for l in out if l[2:].startswith("HIP kernels") for f in l.split(" | ") if f.startswith("device:")], ["device: ROCm on this machine"])


def test_a_remote_projects_target(t):
    # A project on another machine: that machine is its target, not this one.
    t.write("there/proj/main.c", "int main(void) { return 0; }\n")
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")})
    b = t.blit(size="1400x900")
    b("workdir:ssh://fake/proj;frame;settle;buildsettle;frame")
    t.check("its card", [l[2:].split(" | ")[:2] for l in b("targets") if l.startswith("* ")], [["proj", "fake"]])
    said = [l for l in b("frame;studiodump") if l.startswith("task: ")]
    t.check("the toolbar's chooser", [f for f in said[-1].split(" | ") if f.startswith("target:")] if said else said, ["target: fake"])


def many(t):
    """A blit with a project of a target of each kind, more than its short window shows."""
    t.write("many/CMakeLists.txt", CMAKE)
    t.write("many/main.cpp", "int main() {}\n")
    t.write("many/fw/blink.c", STM)
    t.write("many/hdl/top.sv", SV)
    t.write("many/hdl/basys3.xdc", XDC)
    t.write("many/gpu/saxpy.hip", HIP)
    t.init("blit.opt.editor.modal = false\n")
    b = t.blit(size="1200x560")
    b("workdir:%s;frame;buildsettle;frame;command:Show Targets;frame" % t.path("many"))
    return b


def test_cards_scroll(t):
    b = many(t)
    t.check("the last card is below", b.last("targets:at:HIP kernels"), "none on show")
    at = b.last("targets:at:app")
    b("mouse:%s;wheel:-60;frame" % at)
    t.check("the wheel brings it on show", b.last("targets:at:HIP kernels") != "none on show", True)
    t.check("the first is above then", b.last("targets:at:app"), "none on show")
    b("wheel:60;frame")
    t.check("and back", b.last("targets:at:app"), at)


def test_cards_follow_the_keys(t):
    b = many(t)
    cards = names(b("targets"))
    last = cards.index("HIP kernels")
    b("click:%s;frame" % b.last("targets:at:app"))  # (the keyboard in the list)
    b(";".join(["key:j"] * last) + ";frame")
    t.check("the card the keys move to is on show", b.last("targets:at:HIP kernels") != "none on show", True)
    b(";".join(["key:k"] * last) + ";frame")
    t.check("and the first again", b.last("targets:at:app") != "none on show", True)


def inspecting(t, folder, file, *flags, **kw):
    """A blit with a folder's file in front and the Inspector open, the fake language server behind it."""
    t.init('blit.opt.lsp.servers.fake = { command = { "%s"%s }, languages = { "c", "cpp", "hip" }, roots = { "main.c" } }\n'
           "blit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
           % (os.path.join(os.path.dirname(t.binary), "blit_fakelsp"), "".join(', "%s"' % f for f in flags)))
    b = t.blit(t.path(folder, file), size=kw.pop("size", "1500x1000"), **kw)
    b("workdir:%s;frame;buildsettle;ready;lspsettle;command:Show or hide the Inspector;frame" % t.path(folder))
    return b


def rows(b, *leads):
    return [l for l in b("frame;lspsettle;settle;frame;targets:inspector") if l.startswith(leads)]


def test_inspector_word_being_typed(t):
    # The word at the cursor as it is now, not as it was when the cursor came to it.
    t.grammar("c")
    t.write("w/main.c", "int body(int a) {\n    return a;\n}\n")
    b = inspecting(t, "w", "main.c", "--functions")
    b("click:@0,8;frame;wait:500")
    t.check("the word at the cursor", rows(b, "body"), ["body"])
    b("text:guard;frame;wait:500")
    t.check("typed on: the word it is now", rows(b, "body"), ["bodyguard"])


CLANG = """#!/bin/sh
echo run >> "%s"
cat <<'END'
*** Dumping AST Record Layout
         0 | struct Body
         0 |   int x
         4 |   int y
           | [sizeof=8, dsize=8, align=4,
           |  nvsize=8, nvalign=4]
END
"""


def test_inspector_layouts(t):
    # A HIP source's records have a layout too; and Clang is run once the
    # typing stops, not at each letter.
    t.grammar("cuda")
    log = t.path("clang.log")
    t.write("bin/clang++", CLANG % log, 0o755)
    t.write("lay/main.c", "\n")
    t.write("lay/k.hip", "struct Body { int x; int y; };\nint z;\n")
    b = inspecting(t, "lay", "k.hip", "--structs", env={"PATH": t.path("bin") + ":" + os.environ["PATH"]})
    b("click:@0,8;frame;wait:600")
    t.check("a .hip file's struct", rows(b, "size"), ["size | 8 bytes \u00b7 align 4"])

    def runs():
        with open(log) as f:
            return len(f.read().split())
    b("click:@0,11;frame;wait:600;settle")
    was = runs()
    b(";".join("text:%s;frame;settle;frame;settle" % c for c in "xyz"))
    b("wait:600;frame;settle")
    t.check("a name typed: run once at most", runs() - was <= 1, True)


def test_inspector_links(t):
    # The place a name is defined: a server counts its column in UTF-16
    # units, past letters outside ASCII.
    t.grammar("c")
    t.write("lk/main.c", "/* \u00e9\u00e9\u00e9\u00e9 */ int body(int a);\n\n\nint main(void) { return body(1); }\n")
    b = inspecting(t, "lk", "main.c", "--functions")
    b("click:@3,26;frame;wait:500;lspsettle;frame;settle;frame")
    b("click:%s;frame" % b.last("targets:at:defined"))
    b("text:X;command:Save;settle")
    with open(t.path("lk/main.c")) as f:
        said = f.readline().rstrip()
    t.check("the name's first letter", said, "/* \u00e9\u00e9\u00e9\u00e9 */ int Xbody(int a);")


def test_inspector_rows_under_the_heading(t):
    # A row scrolled half under the heading takes a click only where it is seen.
    t.grammar("c")
    t.write("hd/main.c", "int body(int a);\n\n\nint main(void) { return body(1); }\n")
    b = inspecting(t, "hd", "main.c", "--functions", size="1500x420")
    b("click:@3,26;frame;wait:500;lspsettle;frame;settle;frame;release")
    at = b.last("targets:at:defined")
    t.check("the row is on show", at != "none on show", True)
    b("mouse:%s;frame" % at)
    seen = []
    while at != "none on show" and len(seen) < 400:
        seen.append(int(at.split(",")[1]))
        b("wheel:-0.05;frame")
        at = b.last("targets:at:defined")
    t.check("scrolled away in the end", at, "none on show")
    t.check("never on the heading (to 72)", [y for y in seen if y < 72], [])


def test_inspector_imports_with_no_git(t):
    # A project not in git: its imports read again when a file is saved.
    t.grammar("python")
    t.write("py/a.py", "X = 1\n\nprint(X)\n")
    t.write("py/b.py", "Y = 1\n")
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    b = t.blit(t.path("py/a.py"), size="1500x1000")
    b("workdir:%s;frame;command:Show or hide the Inspector;frame;settle" % t.path("py"))
    t.check("none yet", rows(b, "imports ("), [])
    b("click:@1,0;text:import b;command:Save;settle;frame")
    t.check("read again once saved", rows(b, "imports ("), ["imports (1)"])


def test_inspector_after_configuring(t):
    # The compile commands: read when they appear, and again when they change.
    t.grammar("c")
    t.write("cc/main.c", "int main(void) {\n    return 0;\n}\n")
    b = inspecting(t, "cc", "main.c", "--functions")
    b("click:@0,5;frame;wait:500")
    t.check("none yet", rows(b, "standard"), [])
    line = '[{"directory": "%s", "command": "cc -std=%s -O2 -c main.c", "file": "%s"}]%s'
    t.write("cc/build/compile_commands.json", line % (t.path("cc"), "c11", t.path("cc/main.c"), ""))
    b("click:@1,5;frame")
    t.check("written by a configure", rows(b, "standard"), ["standard | c11"])
    t.write("cc/build/compile_commands.json", line % (t.path("cc"), "c23", t.path("cc/main.c"), "\n"))
    b("click:@0,5;frame")
    t.check("written again", rows(b, "standard"), ["standard | c23"])


def test_inspector_notes_inside(t):
    # The notes in a function, as "Show the TODOs" reads them: in a comment, a word of its own.
    t.grammar("c")
    t.write("td/main.c", 'int body(int kHACKED) {\n    const char* s = "TODO: no";\n    // FIXME: yes\n    return kHACKED + (s != 0);\n}\n')
    b = inspecting(t, "td", "main.c", "--functions")
    b("click:@0,5;frame;wait:500")
    t.check("the comment's alone", [l for l in rows(b, "") if "line " in l and ("FIXME" in l or "HACK" in l or "TODO" in l)], ["FIXME: yes | line 3"])


def test_inspector_pins(t):
    # A constraint file's own pins, named as on the board it is for.
    t.write("xd/Arty-A7-35-Master.xdc", ARTY)
    t.write("xd/basys3.xdc", "set_property PACKAGE_PIN U16 [get_ports blue]\n")

    def said(file, line):
        out = t.once("workdir:%s;frame;buildsettle;command:Show or hide the Inspector;click:@%d,30;frame;settle;frame;targets:inspector"
                     % (t.path("xd"), line), t.path("xd", file), size="1500x900")
        out = out[out.index("Pin"):]
        return out[:out.index("Target")]

    t.check("an Arty's LED, and its file's pins", said("Arty-A7-35-Master.xdc", 0),
            ["Pin", "led[0]", "package | H5", "board | led[0] \u00b7 user LED", "Pins in this file", "clk", "led[0]", "sw[0]"])
    t.check("the second file: its own, a Basys 3's LED", said("basys3.xdc", 0),
            ["Pin", "blue", "package | U16", "board | led[0] \u00b7 user LED", "Pins in this file", "blue"])
    # The other makers' files: nextpnr's .pcf, and an .lpf, whose pin and standard are on lines of their own.
    t.write("xd/icebreaker.pcf", "set_io red 11\nset_io clk 35\n")
    t.check("an iCEBreaker's LED", said("icebreaker.pcf", 0),
            ["Pin", "red", "package | 11", "board | led[0] \u00b7 user LED, lit when low", "Pins in this file", "clk", "red"])
    t.write("xd/ulx3s.lpf", 'LOCATE COMP "a" SITE "B2";\nIOBUF PORT "a" PULLMODE=NONE IO_TYPE=LVCMOS33;\n')
    t.check("a ULX3S's, from the line of its standard", said("ulx3s.lpf", 1),
            ["Pin", "a", "package | B2", "standard | LVCMOS33 \u00b7 3.3 V", "board | led[0] \u00b7 user LED", "Pins in this file", "a"])


def test_inspector_ports(t):
    # A module's ports, and where the constraints put each: a bus by its bits.
    t.write("po/basys3.xdc", XDC + "".join("set_property PACKAGE_PIN %s [get_ports {led[%d]}]\n" % (pin, k) for k, pin in enumerate(("U16", "E19", "U19", "V19")))
            + "set_property PACKAGE_PIN V17 [get_ports {sw[0]}]\nset_property PACKAGE_PIN V16 [get_ports {sw[1]}]\nset_property PACKAGE_PIN W19 [get_ports {btn[0]}]\n")
    t.write("po/top.sv", "module top #(parameter int W = 4)(input logic clk, input logic [7:0] sw, input logic [pkg::N-1:0] btn, input logic rst, input logic [1:0] mode, output logic [W-1:0] led);\nendmodule\n")

    def said():
        out = t.once("workdir:%s;frame;buildsettle;command:Show or hide the Inspector;click:@1,3;frame;settle;frame;targets:inspector" % t.path("po"), t.path("po/top.sv"), size="1500x900")
        return [l.split(" | ", 1)[1] for l in out if l.startswith(("\u2190 |", "\u2192 |"))]

    want = ["clk | W5 CLK100MHZ", "sw | 2 of 8 placed", "btn | 1 placed", "rst | unplaced", "mode | unplaced", "led | V19\u2026U16 led[3]\u2026led[0]"]
    t.check("an XDC's", said(), want)
    # nextpnr's names, in a .pcf: the same.
    os.remove(t.path("po/basys3.xdc"))
    t.write("po/icebreaker.pcf", "set_io clk 35\nset_io sw[0] 1\nset_io led[0] 11\nset_io led[1] 37\nset_io led[2] 3\nset_io led[3] 4\n")
    t.check("a PCF's", [l for l in said() if l.startswith(("sw", "btn", "led"))], ["sw | 1 of 8 placed", "btn | unplaced", "led | 4\u202611 PMOD1A1\u2026led[0]"])


REMARKS = """--- !Passed
Pass:            inline
Name:            Inlined
DebugLoc:        { File: main.c, Line: 4, Column: 12 }
Function:        main
Args:
  - String:          ''''
  - Callee:          body
  - String:          ''' inlined into '''
  - Caller:          main
  - String:          ''''
...
--- !Missed
Pass:            inline
Name:            NoDefinition
DebugLoc:        { File: main.c, Line: 5, Column: 12 }
Function:        main
Args:
  - Callee:          other
  - String:          ' will not be inlined into '
  - Caller:          main
  - String:          ' because its definition is unavailable'
...
--- !Analysis
Pass:            prologepilog
Name:            StackSize
DebugLoc:        { File: main.c, Line: 1, Column: 0 }
Function:        body
Args:
  - NumStackBytes:   '48'
  - String:          ' stack bytes in function'
...
"""


def test_inspector_remarks(t):
    # What the optimiser did with a function: the remarks of it and of the calls to it.
    t.grammar("c")
    t.write("rm/main.c", "int body(int a) { return a; }\nint other(int a);\nint main(void) {\n    return body(1) +\n           other(2);\n}\n")
    t.write("rm/build/main.opt.yaml", REMARKS)
    b = inspecting(t, "rm", "main.c", "--functions", size="2200x1000")  # (room beside the Problems it opens)
    b("remarksread:%s;buildwait;settle;frame;open:%s;frame" % (t.path("rm/build"), t.path("rm/main.c")))
    b("click:@0,5;frame;wait:500")
    t.check("a function whose call was inlined", rows(b, "own frame", "calls to it"), ["own frame | 48 bytes", "calls to it | 1 inlined"])
    b("click:@1,5;frame;wait:500")
    t.check("one whose call was not", rows(b, "own frame", "calls to it"), ["calls to it | 0 inlined \u00b7 1 not"])

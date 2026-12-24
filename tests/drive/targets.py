"""The Targets tool window's targets, found from what the project's folder
has: a target for each kind of code there (STM32 sources, an ESP-IDF
project, constraints and HDL, HIP kernels), this machine always; and what
is offered for each (the command search, the leader, the toolbar's Flash)
by whether it is there, and whether it can be used here (its tools, or its
board plugged in): one that cannot says "not set up" and is not flashed.
"""

CMAKE = "cmake_minimum_required(VERSION 3.20)\nproject(app LANGUAGES CXX)\nadd_executable(app main.cpp)\n"
STM = '#include "stm32h7xx.h"\n// Nucleo-H743ZI\nint main(void) { for (;;) {} }\n'
XDC = "set_property -dict { PACKAGE_PIN W5 IOSTANDARD LVCMOS33 } [get_ports clk]\ncreate_clock -period 10.00 -name sys_clk [get_ports clk]\n"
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

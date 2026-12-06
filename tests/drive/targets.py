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
    out = t.once("workdir:%s;frame;wait:1500;frame;targets;%s" % (folder, then), size="1400x900")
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


def test_hip_kernels(t):
    d = t.path("gpu")
    t.write("gpu/kernels/saxpy.hip", HIP)
    out = scan(t, d)
    gpu = [l for l in out if l[2:].startswith("HIP kernels")]
    t.check("a .hip file: a GPU target", len(gpu), 1)
    t.check("its kernels found", "saxpy" in gpu[0], True)


def test_menu_bar_follows_the_targets(t):
    # macOS: the menu bar's Hardware menu has only what the project's
    # targets offer (nothing for a plain C++ project; the FPGA's views for
    # HDL with constraints).
    import sys

    if sys.platform != "darwin":
        t.skip("the menu bar is macOS's")
    t.write("plain/CMakeLists.txt", CMAKE)
    t.write("plain/main.cpp", "int main() {}\n")
    out = scan(t, t.path("plain"), "menudump:Hardware")
    t.check("a C++ project: no Hardware items", out[-1], "Hardware: none")
    t.write("hdl/rtl/top.sv", SV)
    t.write("hdl/constraints/basys3.xdc", XDC)
    out = scan(t, t.path("hdl"), "menudump:Hardware")
    t.check("HDL with constraints: the FPGA's views", "Show the pins" in out[-1] and "Show the peripherals" not in out[-1] and "GPU" not in out[-1], True)

"""A clock worked out (appclocks.cpp): the PLL of an STM32, of an Artix-7 and
of Lattice's iCE40 and ECP5, its settings compared, checked and written; and
pinout cards looked up (apppinouts.cpp). No tool and no board: only files."""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
CLOCK, MAKE, PINOUT = "Work out a clock…", "Make a clock (PLL or MMCM)…", "Look up a pinout…"


def words(out):
    return " ".join(" ".join(out).replace("|", " ").split())


def pick(command, what=""):
    """The command, and the first row of its list that matches."""
    return "command:%s;settle;frame;%skey:Return;settle;frame" % (command, "text:%s;settle;frame;" % what if what else "")


def ask(text):
    return "key:cmd+a;text:%s;key:Return;settle;frame" % text


def read(path):
    with open(path) as f:
        return f.read()


def test_stm32(t):
    # The chip and its crystal from CubeMX's file; ST's own settings checked; the code in the source that was in front.
    t.init(INIT)
    t.write("fw/board.ioc", "Mcu.Family=STM32F4\nMcu.UserName=STM32F407VGTx\nRCC.HSE_VALUE=25000000\n")
    t.write("fw/main.c", "#include \"main.h\"\n\nint main(void) { return 0; }\n")
    p = t.path("fw")
    b = t.blit(p + "/main.c", size="1500x1100")
    got = words(b("workdir:%s;%s;key:Return;settle;frame;docdump:80" % (p, pick(CLOCK))))
    t.check("the chip's PLL, its crystal, its usual clocks", "STM32F405, F407, F415, F417 · 25 MHz in (HSE)" in got, True)
    t.check("168 and 48 MHz, both exact", "▸ 168 exact 48 exact" in got, True)
    t.check("the buses, and the FLASH's wait states", [x in got for x in ("FLASH wait states 5", "APB1 42 MHz (/4)", "APB2 84 MHz (/2)")], [True] * 3)
    got = words(b("key:r;settle;frame;%s;docdump:80" % ask("HSE=8 d=8 m=336 p=2 q=7")))
    t.check("ST's example, checked", [x in got for x in ("8 MHz in (HSE)", "PLLM 8 PLLN 336 PLLP 2 PLLQ 7", "! the")], [True, True, False])
    got = words(b("key:r;settle;frame;%s;docdump:80" % ask("HSE=8 d=2 m=168 p=2 q=7")))
    t.check("a phase detector too fast is said", "! the phase detector at 4 MHz is outside its 0.95 to 2.1 MHz" in got, True)
    got = words(b("key:w;settle;frame;toastdump"))
    t.check("and why it is not written", "Not written: the phase detector" in got, True)
    t.check("and not written", read(p + "/main.c").count("osc"), 0)
    got = words(b("key:r;settle;frame;%s;key:Down;key:Return;settle;frame;docdump:60" % ask("HSI 100")))
    t.check("from the internal oscillator, the second row chosen", ("16 MHz in (HSI)" in got, "osc.HSIState = RCC_HSI_ON;" in got, got.find("▸") > got.find("100 exact")), (True, True, True))
    b("key:w;settle;frame;key:cmd+s;settle;frame")
    code = read(p + "/main.c")
    t.check("the code, before main's file goes on", (code.startswith("// 16 MHz in; out 100 MHz."), "osc.PLL.PLLSource = RCC_PLLSOURCE_HSI;" in code, code.endswith("int main(void) { return 0; }\n")), (True, True, True))


def test_fpga(t):
    # Two makers' FPGAs: the part's own PLL and grade first, a module and its instance written.
    t.init(INIT)
    t.write("art/top.v", "module top (input wire clk_i, output wire led);\n\n    assign led = 1'b0;\nendmodule\n")
    t.write("art/build.tcl", "set part xc7a35tcpg236-2\nread_verilog top.v\n")
    p = t.path("art")
    b = t.blit(p + "/top.v", size="1500x1100")
    got = words(b("workdir:%s;%s;key:Return;settle;frame;docdump:60" % (p, pick(CLOCK))))
    t.check("the part's MMCM and its grade", "7 series MMCM (MMCME2) · 100 MHz in (a clock pin) · grade -2" in got, True)
    b = t.blit(p + "/top.v", size="1500x1100")
    b("workdir:%s;key:Down;%s;%s;key:cmd+s;settle;frame" % (p, pick(MAKE, "PLLE2"), ask("100 -> 125, 25")))
    mod, top = read(p + "/clk_pll.v"), read(p + "/top.v")
    t.check("a PLL's module", ("PLLE2_BASE #(" in mod, "out 125 MHz, 25 MHz." in mod.splitlines()[0]), (True, True))
    t.check("its instance, on the module's own clock", ("clk_pll u_clk_pll (\n        .clk_in (clk_i)," in top, ".clk_out1(clk_25mhz)," in top), (True, True))
    t.write("ice/top.v", "module top (input wire clk, output wire led);\n\nendmodule\n")
    t.write("ice/pins.pcf", "set_io clk 35\nset_io led 39\n")
    p = t.path("ice")
    b = t.blit(p + "/top.v", size="1500x1100")
    b("workdir:%s;key:Down;%s;%s;key:cmd+s;settle;frame" % (p, pick(MAKE), ask("PAD=12 48")))
    mod = read(p + "/clk_pll.v")
    t.check("an iCE40's, as icepll has it", [x in mod for x in ("SB_PLL40_PAD #(", ".DIVF(7'b0111111),  // 63", ".DIVQ(3'b100),  // 4", ".FILTER_RANGE(3'b001)")], [True] * 4)
    got = words(b("%s;key:Return;settle;frame;docdump:60" % pick(CLOCK, "ECP5")))
    t.check("an ECP5's settings, as Diamond's", "CLKI_DIV 1 CLKFB_DIV 5 CLKOP_DIV" in got, True)


def test_own_pll(t):
    t.init(INIT)
    t.write("p/main.c", "int x;\n")
    t.write("p/.blit/clocks.json", '{"plls": [{"name": "my SoC", "hz": 24000000, "usual": "200", "d": {"from": 1, "to": 4}, "m": {"from": 16, "to": 99}, "vco": [400, 1000], "outputs": [{"name": "CPU", "div": {"values": [1, 2, 4]}}], "set": {"PLLCFG": "(d - 1) * 256 + m:x"}}]}')
    b = t.blit(t.path("p") + "/main.c", size="1300x900")
    got = words(b("workdir:%s;%s;key:Return;settle;frame;docdump:40" % (t.path("p"), pick(CLOCK))))
    t.check("one of the project's own, first", ("my SoC · 24 MHz in" in got, "PLLCFG 0x" in got), (True, True))


def test_pinouts(t):
    t.init(INIT)
    t.write("p/main.c", "int x;\n")
    p = t.path("p")
    b = t.blit(p + "/main.c", size="1500x1100")
    got = words(b("workdir:%s;%s;docdump:60" % (p, pick(PINOUT, "cortex debug 10"))))
    t.check("a connector by its name, drawn", ("ARM Cortex Debug, 10 pins" in got, "GND │ 3 4 │ SWCLK/TCK" in got), (True, True))
    got = words(b("key:o;settle;frame;text:devkitc gpio17;settle;frame;key:Return;settle;frame;docdump:60"))
    t.check("a board by a pin of its chip", "IO17 GPIO17, UART2 TX" in got, True)
    got = words(b("key:y;frame;toastdump"))
    t.check("its row is the one the cursor is on, copied", "Copied: " in got and "GPIO17, UART2 TX" in got, True)
    got = words(b("%s;docdump:80" % pick(PINOUT, "basys 3")))
    t.check("an FPGA board's pins", ("W5 clk 100 MHz" in got, "U16 led0" in got), (True, True))
    t.write("p/.blit/pinouts.json", '{"cards": [{"name": "Motor board J3", "layout": "pairs", "pins": [["1", "3V3"], ["2", "GND"], ["3", "ENC_A", "PB4"], ["4", "ENC_B", "PB5"]]}]}')
    got = words(b("%s;docdump:20" % pick(PINOUT)))
    t.check("the project's own first", ("Motor board J3" in got, "PB4 ENC_A │ 3 4 │ ENC_B PB5" in got), (True, True))


"""The devicetree inspector (src/app/appdevicetree.cpp): the final tree with
the line that set each property, the pins its devices take, an overlay that
moves a UART onto pins in use and the problem at its line, the same as it is
saved, and the pins held against a KiCad schematic. Two kinds of tree: a
Zephyr application with a build's folder, and a Linux board with an overlay
(tests/devicetree; the reader, the pin rules and the search for trees have a
test of their own, tests/dtread_test.cpp). No Zephyr and no kernel is needed:
only a C compiler's preprocessor, and nothing where there is none.
"""

import os
import re
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cubemx  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
TREE = "command:Show the devicetree"
PINS = "command:Show the devicetree's pins"
WHERE = "settle;frame;lua:print(blit.info(0).name, (blit.cursor()))"


def app(t):
    """The application, its build's folder as CMake leaves it; the folder."""
    t.init(INIT)
    shutil.copytree(os.path.join(t.here, "devicetree", "zephyr"), t.path("zephyr"))
    shutil.copytree(os.path.join(t.here, "devicetree", "app"), t.path("app"))
    z, a = t.path("zephyr"), t.path("app")
    t.write("app/src/main.c", "int main(void)\n{\n\treturn 0;\n}\n")
    t.write("app/build/CMakeCache.txt", "BOARD:STRING=plank\nCACHED_BOARD:STRING=plank\nZEPHYR_BASE:PATH=%s\nAPPLICATION_SOURCE_DIR:PATH=%s\n" % (z, a))
    t.write("app/build/build_info.yml", """cmake:
  board:
    name: 'plank'
  devicetree:
    files:
     - '%s/boards/acme/plank/plank.dts'
     - '%s/app.overlay'
    include-dirs:
     - '%s/include'
     - '%s/dts/common'
     - '%s/dts'
    user-files:
     - '%s/app.overlay'
version: '0.1.0'
""" % (z, a, z, z, z, a))
    return a


def opened(t, folder, *files, env=None):
    b = t.blit(*[os.path.join(folder, f) for f in files], size="1600x900", env=env, cwd=folder)
    b("workdir:%s;settle;frame" % folder)
    return b


def rows(b, what):
    """A tab's lines, their blanks made one."""
    return [re.sub(r"  +", "  ", l).strip() for l in b.last("settle;frame;embdump:" + what)[5:].split("|")]


def row(b, what, *words):
    return next((l for l in rows(b, what) if all(w in l for w in words)), "no such line")


def put_on(b, what, text):
    """The cursor on the tab's first line with `text`."""
    at = next((i for i, l in enumerate(rows(b, what)) if text in l), 0)
    b("lua:blit.set_cursor(%d, 1);frame" % (at + 1))


def problems(b):
    return [l.strip().replace("[devicetree] ", "") for l in b.last("settle;frame;buildproblemsdump").split(" | ")]


def test_an_overlay_moves_a_uart(t):
    """The UART's new pins, what they were, the clash at the overlay's line; and it gone as the overlay is saved without it."""
    a = app(t)
    b = opened(t, a, "app.overlay")
    b(PINS)
    t.check("the UART's transmit pin", row(b, "dtpins", "USART1_TX, was"), "PB6  usart1  USART1_TX, was PA9  pinctrl-0 (default)  chip.dtsi:48")
    t.check("the pins left", row(b, "dtpins", "Free since"), "Free since the overlays: PA9 (was usart1 USART1_TX's), PA10 (was usart1 USART1_RX's)")
    t.check("the problems", [re.sub(r"^(\S+) \S*/", r"\1 ", p) for p in problems(b)],
            ["W app.overlay:3 PB6 is used twice: by usart1 (USART1_TX), and by i2c1 (I2C1_SCL) (plank.dts:30)",
             "W app.overlay:3 PB7 is used twice: by usart1 (USART1_RX), and by i2c1 (I2C1_SDA) (plank.dts:30)"])
    put_on(b, "dtpins", "PB6 is used twice")
    t.check("Enter goes to the clash's line", b.last("key:Return;" + WHERE).split()[1:], ["app.overlay", "3"])
    # The I2C off: its pins are the UART's.
    # (\59: a ; would end the script's step.)
    lines = ['&i2c1 { status = "disabled"; };', "&usart1 { pinctrl-0 = <&usart1_tx_pb6 &usart1_rx_pb7>; };"]
    b("lua:blit.set_lines(0, 1, 5, {%s})" % ", ".join("'%s'" % l.replace(";", "\\59") for l in lines))
    b("key:cmd+S;settle;frame")
    t.check("saved: none is used twice", problems(b), ["none"])
    t.check("the UART is still there", row(b, "dtpins", "USART1_RX, was").split("  ")[0], "PB7")
    t.check("the I2C is not", row(b, "dtpins", "i2c1  "), "no such line")


def test_the_tree(t):
    """Each property with what set it; the keys: only the overlay's, what it was before, the pins of the device at the cursor."""
    a = app(t)
    b = opened(t, a, "app.overlay")
    b("key:Down;key:Down;key:Down;frame;" + TREE)
    t.check("the property the cursor was on", re.sub(r"  +", "  ", b.last("settle;frame;embdump:dtcursor")[5:]).strip(), "current-speed = <921600>;  app.overlay:4  was <115200> (plank.dts:25)")
    t.check("the board's own", row(b, "devicetree", "model ="), 'model = "Acme Plank";  plank.dts:5')
    t.check("the chip's", row(b, "devicetree", "reg = <0x40013800"), "reg = <0x40013800 0x400>;  chip.dtsi:68")
    b("key:o")
    t.check("only the overlay's", row(b, "devicetree", "model ="), "no such line")
    t.check("still with the overlay's own", row(b, "devicetree", "pinctrl-0"), "pinctrl-0 = <&usart1_tx_pb6 &usart1_rx_pb7>;  app.overlay:3  was <&usart1_tx_pa9 &usart1_rx_pa10> (plank.dts:23)")
    b("key:o")
    put_on(b, "devicetree", "current-speed")
    t.check("b: where it was set before", b.last("key:b;" + WHERE).split()[1:], ["plank.dts", "25"])
    b(TREE)
    put_on(b, "devicetree", "usart1: serial@")
    t.check("p: its pins", "usart1" in b.last("key:p;settle;frame;embdump:dtcursor"), True)
    t.check("t: back in the tree", b.last("key:t;settle;frame;embdump:dtcursor")[5:].split("{")[0].strip(), "usart1: serial@40013800")
    # Its overlay taken off again.
    b("key:l;settle;frame;text:Take off;key:Return")
    t.check("an overlay taken off", row(b, "devicetree", "current-speed"), "current-speed = <115200>;  plank.dts:25")
    t.check("and nothing is used twice", problems(b), ["none"])


def test_a_pin_put_on_another(t):
    """a in the pins' tab: the signal's other pin written at the line that sets it; where that is the board's file, which is Zephyr's, in the application's overlay."""
    a = app(t)
    b = opened(t, a, "app.overlay")
    b(PINS)
    put_on(b, "dtpins", "USART1_TX, was")
    t.check("the pins it could be on", b.last("key:a;finddump"), "pick [] 1 : >PA9  (usart1_tx_pa9)")
    got = b.last("key:Return;settle;frame;lua:print(blit.info(0).name, (blit.cursor()), blit.lines(0, (blit.cursor()), (blit.cursor()))[1])")
    t.check("written on the overlay's line", got.split(None, 1)[1].split(None, 2), ["app.overlay", "3", "pinctrl-0 = <&usart1_tx_pa9 &usart1_rx_pb7>;"])
    b("key:cmd+S;settle;frame")
    t.check("saved: on its new pin", row(b, "dtpins", "USART1_TX").split("  ")[0], "PA9")
    b(PINS)
    led = row(b, "dtpins", "gpios").split("  ")[0]
    put_on(b, "dtpins", led + " ")
    b("key:a;settle;frame;text:PC5;key:Return;settle;frame")
    got = b.last("lua:print(blit.info(0).name .. ': ' .. table.concat(blit.lines(0, -4, -1), ' '))")
    t.check("the board's own: set again in the overlay", re.sub(r"\s+", " ", got).split("app.overlay: ")[-1].startswith("&") and "<&gpioc 5 " in got, True)
    b("key:cmd+S;settle;frame")
    t.check("and the tree has it there", "gpios" in row(b, "dtpins", "PC5"), True)


STM32_PINCTRL = """#define STM32F1_PINMUX(port, line, mode) ((((port) - 'A') << 9) | ((line) << 5) | (mode))
#define ACME_ALTERNATE 7
#define ACME_INPUT 7
"""


def test_names_and_live_modes(t):
    """The list of what each pin is for, of a Zephyr project: its devices beside the modes a stopped board's registers say, and the pin whose mode disagrees marked."""
    a = app(t)
    os.remove(a + "/app.overlay")
    t.write("app/app.overlay", "/ { leds { compatible = \"gpio-leds\"; heater: heater { gpios = <&gpioa 5 0>; }; }; };\n")
    # (The chip's pins written as an STM32F4's are, whose registers the board has.)
    chip = t.path("zephyr/dts/acme/chip.dtsi")
    with open(chip) as f:
        text = f.read().replace("st,stm32f1-pinctrl", "st,stm32-pinctrl")
    with open(chip, "w") as f:
        f.write(text)
    t.write("zephyr/include/zephyr/dt-bindings/pinctrl/acme-pinctrl.h", STM32_PINCTRL)
    # PA9 AF7, PA10 left an input, PA5 an output; PB6 and PB7 analog.
    env = cubemx.stopped_board(t, a, "STM32F411CEUx", {"A": cubemx.words((2 << 18) | (1 << 10), 0, 0, 0, 0, 1 << 5, 0, 0, 0, 7 << 4), "B": cubemx.words(0xF000, *[0] * 9), "C": cubemx.words(*[0] * 10)})
    b = opened(t, a, "src/main.c", env=env)
    b("command:Show the GPIO pins;embwait:gpio=heater")
    b("runconfdump;key:F5;debugwait:stopped;embwait:gpio=at the last stop")
    got = cubemx.gpio(b.last("embdump:gpio"))
    t.check("the heading", got[0].split(" · ")[:2], ["GPIO pins", "plank (build)"])
    t.check("a name and a live mode together", cubemx.pin(got, "PA9").split(" | ")[:4], ["PA9", "usart1", "USART1_TX", "AF7 push-pull, low speed"])
    t.check("an LED's", cubemx.pin(got, "PA5"), "PA5 | heater | gpios | output push-pull, low speed | in 0 | out 1 | app.overlay:1")
    t.check("the one that disagrees is marked", [w for w in cubemx.pin(got, "PA10").split(" | ") if not w.startswith("in ")][:5], ["PA10", "usart1", "USART1_RX", "input", "✗ set to be AF7"])
    t.check("the heading counts those marked", got[1].split()[0], str(len([l for l in got if "✗" in l])))
    b("key:shift+F5;debugwait:idle")


def test_a_linux_board(t):
    """A kernel's board, from its .dts and from an overlay of it alone; compiled; a mistake in one at its line."""
    t.init(INIT)
    shutil.copytree(os.path.join(t.here, "devicetree", "linux"), t.path("linux"))
    shutil.copy(os.path.join(t.here, "devicetree", "acme-raft.dtb"), t.path("linux"))
    k, dts = t.path("linux"), "arch/arm64/boot/dts/acme/"
    b = opened(t, k, dts + "acme-raft.dts")
    b(PINS)
    t.check("a pin by the bank and the number", row(b, "dtpins", "GPIO4_C3"), "GPIO4_C3  uart2  UART2_XFER  pinctrl-0 (default)  acme-soc.dtsi:60")
    b("open:%s/%sacme-raft-camera.dtso;settle;frame;%s" % (k, dts, PINS))
    t.check("an overlay on its board", row(b, "dtpins", "GPIO0_B5 is used twice"),
            "GPIO0_B5 is used twice: by camera@3c's reset-gpios, and by led_work's gpios (acme-raft.dts:12)  acme-raft-camera.dtso:12")
    t.check("a device it turns on", row(b, "dtpins", "GPIO4_A1").split("  ")[:2], ["GPIO4_A1", "i2c1"])
    b.close()
    b = opened(t, k, dts + "acme-raft.dts")
    b(TREE + ";settle;frame")
    b("open:%s/acme-raft.dtb;settle;frame;%s" % (k, TREE))
    t.check("compiled", row(b, "devicetree", "model ="), 'model = "Acme Raft";')
    b.close()
    with open(os.path.join(k, dts, "acme-raft.dts"), "a") as f:
        f.write("\n&uart9 {\n};\n")
    b = opened(t, k, dts + "acme-raft.dts")
    b(TREE)
    t.check("a label nothing has", problems(b)[0].split("/")[-1].startswith("acme-raft.dts:21"), True)


def test_against_the_schematic(t):
    """tests/kicad's board, whose chip is the same: what goes with its nets, what does not."""
    a = app(t)
    # (Its own schematic, read without kicad-cli.)
    for f in ("board.kicad_pro", "board.kicad_sch", "sensor.kicad_sch"):
        shutil.copy(os.path.join(t.here, "kicad", f), a)
    os.remove(a + "/app.overlay")
    t.write("app/app.overlay", "/ { buttons { compatible = \"gpio-keys\"; user: button { gpios = <&gpiob 0 0>; }; }; };\n")
    b = opened(t, a, "app.overlay")
    b("command:Check the devicetree against the schematic (KiCad);settle;frame")
    t.check("the chip", row(b, "dtpins", "Against"), "Against board.kicad_sch, where the chip is U1 (STM32F103C8Tx)")
    t.check("a net that agrees", "SDA" in row(b, "dtpins", "I2C1_SDA") and "crossed" not in row(b, "dtpins", "I2C1_SDA"), True)
    t.check("one wired to nothing", "connected to nothing in the schematic" in row(b, "dtpins", "PB0"), True)
    t.check("is a problem", [p.split("app.overlay")[-1] for p in problems(b) if "PB0" in p], [":1 PB0, user's gpios: connected to nothing in the schematic (board.kicad_sch, U1)"])
    b("key:s")
    t.check("s leaves it out", row(b, "dtpins", "Against"), "no such line")


def test_what_is_missing(t):
    """No devicetree here; no compiler, with and without what the last build made; a header that is not there."""
    t.init(INIT)
    t.write("none/a.c", "int a;\n")
    b = opened(t, t.path("none"), "a.c")
    t.check("no devicetree", "No devicetree here" in b.one(TREE + ";settle;frame;statusdump"), True)
    b.close()
    a = app(t)
    os.makedirs(t.path("nothing"))
    env = {"PATH": t.path("nothing")}
    b = opened(t, a, "app.overlay", env=env)
    said = b.one(TREE + ";settle;frame;statusdump")
    t.check("no C compiler", "cc is not installed" in said, True)
    b.close()
    t.write("app/build/zephyr/zephyr.dts.pre", '# 1 "%s/boards/acme/plank/plank.dts"\n/ { model = "Built"; };\n' % t.path("zephyr"))
    b = opened(t, a, "app.overlay", env=env)
    b(TREE)
    t.check("what the build made serves", row(b, "devicetree", "model ="), 'model = "Built";  plank.dts:1')
    t.check("which is said", row(b, "devicetree", "As it was last built") != "no such line", True)

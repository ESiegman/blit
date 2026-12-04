"""An STM32CubeMX project (src/appioc.cpp): a .ioc opened is its pins, in
their package's places from ST's pin data, what each is assigned and its
label, its peripherals and the clocks CubeMX stored, and beside it the
package drawn; a pin assigned, labelled or freed writes the .ioc; g runs
CubeMX's code generator in script mode. The pin data is a stand-in
(tests/stm32/, the STM32F103C8's LQFP48 pins with a few signals each),
found through BLIT_STM32_PIN_DATA or fetched from a file: address; CubeMX
a script that says what it was given.
"""

import os
import shutil

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"


def setup(t, pins=True):
    t.init(INIT)
    t.env["HOME"] = t.path("home")
    os.makedirs(t.path("home"), exist_ok=True)
    os.makedirs(t.path("blinky"), exist_ok=True)
    shutil.copy(os.path.join(t.here, "stm32", "blinky.ioc"), t.path("blinky/blinky.ioc"))
    for k in ("BLIT_STM32_PIN_DATA", "BLIT_STM32_PINS_URL", "BLIT_CUBEMX"):
        t.env.pop(k, None)
    if pins:
        t.env["BLIT_STM32_PIN_DATA"] = os.path.join(t.here, "stm32")
    return t.path("blinky")


def run(t, folder, script):
    out = t.once("workdir:%s;frame;%s" % (folder, script), size="1400x900")
    return [l.replace(t.dir, "~") for l in out]


def last(t, folder, script):
    out = run(t, folder, script)
    return out[-1] if out else ""


OPEN = "command:Show the CubeMX project's pins and clocks;iocwait:Pins"


def down(n):
    return ";key:Down" * n


def pins_of(dump):
    """The Pins tab's pin lines, spaces squeezed."""
    return [" ".join(l.split()) for l in dump.split("|")]


def test_pins_and_clocks(t):
    p = setup(t)
    got = pins_of(last(t, p, OPEN + ";iocdump"))
    t.check("its heading: the part, package, pins assigned", got[0], "STM32F103C8Tx · LQFP48 · 7 of 37 I/O pins assigned · blinky.ioc")
    t.check(
        "each pin in its place: power muted, what is assigned and its label",
        " | ".join(got[4:16]),
        "1 VBAT power | 2 PC13-TAMPER-RTC GPIO_Output LED | 3 PC14-OSC32_IN | 4 PC15-OSC32_OUT | 5 PD0-OSC_IN RCC_OSC_IN (HSE-External-Oscillator) | 6 PD1-OSC_OUT RCC_OSC_OUT (HSE-External-Oscillator) | 7 NRST reset | 8 VSSA power | 9 VDDA power | 10 PA0-WKUP | 11 PA1 | 12 PA2 USART2_TX (Asynchronous)",
    )
    t.check(
        "the modes with no pin, the peripherals, the clocks stored",
        " | ".join(got[52:]),
        "Modes with no pin | SYS_VS_Systick (SysTick) | Peripherals NVIC · RCC · SYS · USART2 | Clocks, as CubeMX stored them | AHB 72 MHz | APB1Tim 72 MHz | APB2 72 MHz | FCLKCortex 72 MHz | HCLK 72 MHz | PLLCLK 72 MHz | SYSCLK 72 MHz | ADC 36 MHz | APB1 36 MHz | PLLMCO 36 MHz | HSE 8 MHz | HSI 8 MHz | LSI 40 kHz | APB1CLKDivider RCC_HCLK_DIV2 | PLLMUL RCC_PLL_MUL9 | PLLSourceVirtual RCC_PLLSOURCE_HSE | SYSCLKSource RCC_SYSCLKSOURCE_PLLCLK",
    )
    t.check("the package beside it: a quad of 48, drawn", last(t, p, OPEN + ";iocdump:layout;tabsdump"), "untitled | Pins · blinky.ioc | Package")
    t.check("its layout", run(t, p, OPEN + ";iocdump:layout")[-1], "0 14x14 48 gen 1")
    t.check("opening the .ioc itself shows it too", pins_of(last(t, p, "open:%s/blinky.ioc;iocwait:Pins;iocdump" % p))[0], "STM32F103C8Tx · LQFP48 · 7 of 37 I/O pins assigned · blinky.ioc")


def test_assign_and_label(t):
    p = setup(t)
    # (PA5 is position 15: the tab's line 19, from the top.)
    got = last(t, p, OPEN + down(18) + ";key:Return;finddump")
    t.check("Enter on a pin: GPIO, its signals, or free", got, "pick [] 6 : >GPIO_Output GPIO_Input GPIO_Analog ADC1_IN5 SPI1_SCK Reset_State (the pin freed)")
    got = pins_of(last(t, p, OPEN + down(18) + ";key:Return;key:Return;iocwait:8 of 37;key:l;findwait;text:LD2;key:Return;iocwait:LD2;iocdump"))
    t.check("assigned and labelled", got[18] + " | " + got[0], "15 PA5 GPIO_Output LD2 | STM32F103C8Tx · LQFP48 · 8 of 37 I/O pins assigned · blinky.ioc")
    with open(t.path("blinky/blinky.ioc")) as f:
        text = f.read()
    t.check("written to the .ioc, sorted in", "PA3.Signal=USART2_RX\nPA5.GPIOParameters=GPIO_Label\nPA5.GPIO_Label=LD2\nPA5.Locked=true\nPA5.Signal=GPIO_Output\nPC13" in text and "Mcu.Pin8=PA5\nMcu.PinsNb=9\n" in text, True)
    # (PA2: line 16; freed.)
    got = pins_of(last(t, p, OPEN + down(15) + ";key:Return;text:Reset;key:Return;iocwait:assigned;iocdump"))
    t.check("freed", got[15], "12 PA2")
    with open(t.path("blinky/blinky.ioc")) as f:
        text = f.read()
    t.check("its keys gone, the rest as it was", ("PA2." in text, "ProjectManager.ToolChainLocation=C\\:\\\\Users\\\\me\\\\tools\n" in text), (False, True))
    t.check("a power pin: nothing to assign", last(t, p, OPEN + down(4) + ";key:Return"), "blit: VBAT is a power pin: nothing to assign")
    t.check("a free pin's label: assigned first", last(t, p, OPEN + down(6) + ";key:l"), "blit: PC14-OSC32_IN is free: assign it first (Enter)")


def test_pin_data_fetched(t):
    p = setup(t, pins=False)
    got = pins_of(last(t, p, OPEN + ";iocdump"))
    t.check(
        "no pin data: the pins assigned alone, and f offered",
        got[0] + " | " + got[2] + " | " + got[5],
        "STM32F103C8Tx · LQFP48 · 7 pins assigned · blinky.ioc | ST's pin data for STM32F103C(8-B)Tx is not here (CubeMX's db/mcu, or one fetched): f fetches STM32F103C(8-B)Tx.xml (15 to 150 KB) from github.com/STMicroelectronics/STM32_open_pin_data (BSD-3-Clause) | PC13-TAMPER-RTC GPIO_Output LED",
    )
    t.check("f asks first, naming the file, its size and where from", last(t, p, OPEN + ";key:f;finddump"), "pick [] 2 : >Fetch STM32F103C(8-B)Tx.xml (15 to 150 KB) from github.com/STMicroelectronics/STM32_open_pin_data (BSD-3-Clause) into ~/.local/share/blit/stm32-pins Not now")
    t.check("Not now: nothing fetched", (last(t, p, OPEN + ";key:f;key:Down;key:Return;iocdump:layout"), os.path.exists(t.path("home/.local/share/blit/stm32-pins"))), ("no pin data", False))
    t.env["BLIT_STM32_PINS_URL"] = "file://" + os.path.join(t.here, "stm32") + "/"
    got = run(t, p, OPEN + ";key:f;key:Return;iocwait:of 37;iocdump:layout")
    t.check("fetched: the package's pins in their places", got[-1], "0 14x14 48 gen 1")
    t.check("kept for next time", os.path.exists(t.path("home/.local/share/blit/stm32-pins/STM32F103C(8-B)Tx.xml")), True)
    t.env["BLIT_STM32_PINS_URL"] = "file:///nowhere/"
    os.remove(t.path("home/.local/share/blit/stm32-pins/STM32F103C(8-B)Tx.xml"))
    got = run(t, p, OPEN + ";key:f;key:Return;iocwait:is not here")
    t.check("a fetch that fails: said", any(l.startswith("blit: Cannot fetch ST's pin data: file:///nowhere/STM32F103C(8-B)Tx.xml: ") for l in got), True)


def test_generate(t):
    p = setup(t)
    t.write("bin/cubemx", '#!/bin/sh\necho "STM32CubeMX $1 ($(basename "$2"))"\ncat "$2"\n', 0o755)
    t.check("no CubeMX: said where it was looked for", last(t, p, OPEN + ";key:g"), "blit: STM32CubeMX is not installed (not on the PATH, in ~/STM32CubeMX, /Applications/STMicroelectronics or /opt/st; BLIT_CUBEMX names it): ST's installer is at st.com/stm32cubemx")
    t.env["BLIT_CUBEMX"] = t.path("bin/cubemx")
    got = last(t, p, OPEN + ";key:g;buildwait;builddump:text")
    got = got.replace(t.path("").rstrip("/"), "~")
    import re

    got = re.sub(r"generate-\d+\.txt", "generate-N.txt", re.sub(r"in [0-9.]* s\]", "in T]", got))
    t.check("g: CubeMX in script mode, the project loaded and generated", got, "|STM32CubeMX -q (generate-N.txt)|config load ~/blinky/blinky.ioc|project generate|exit|[done in T]")


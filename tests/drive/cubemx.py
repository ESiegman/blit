"""An STM32CubeMX project (src/app/appioc.cpp): a .ioc opened is its pins, in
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
import subprocess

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
    t.check("g: asked first, the safe answer first", last(t, p, OPEN + ";key:g;finddump"),
            "pick [] 2 : >Don't Generate it")
    t.check("Don't: nothing run", last(t, p, OPEN + ";key:g;key:Return;frame;builddump:text"), "no output")
    got = last(t, p, OPEN + ";key:g;key:Down;key:Return;buildwait;builddump:text")
    got = got.replace(t.path("").rstrip("/"), "~")
    import re

    got = re.sub(r"generate-\d+\.txt", "generate-N.txt", re.sub(r"in [0-9.]+ (?:µs|ms|s)\]", "in T]", got))
    t.check("g: CubeMX in script mode, the project loaded and generated", got, "|STM32CubeMX -q (generate-N.txt)|config load ~/blinky/blinky.ioc|project generate|exit|[done in T]")



MAIN_C = """#include "main.h"
int generated_here;
/* USER CODE BEGIN 0 */
int mine;
int mine_too;
/* USER CODE END 0 */
/* USER CODE BEGIN 1 */
/* USER CODE END 1 */
int main(void) { return 0; }
"""

# CubeMX standing in: the script's .ioc's folder given a main.c as it would
# generate it (its line outside the blocks changed).
FAKE_GENERATE = """#!/bin/sh
ioc=$(sed -n 's/^config load //p' "$2")
dir=$(dirname "$ioc")
sed 's/generated_here/generated_now/' "$dir/Core/Src/main.c" > "$dir/main.tmp" && mv "$dir/main.tmp" "$dir/Core/Src/main.c"
echo "CubeMX generated $(basename "$ioc")"
"""


def test_user_code_blocks_and_preview(t):
    # A file CubeMX generates: its USER CODE blocks' lines (inside BEGIN and
    # END) known; an edit outside them warned of, once; one inside, not.
    # The preview: generated from a copy of the .ioc in a folder of its own,
    # then compared with the project's (what would change shown, nothing changed).
    p = setup(t)
    t.write("blinky/Core/Src/main.c", MAIN_C)
    main = p + "/Core/Src/main.c"
    t.check("the blocks' lines", last(t, p, "open:%s;embdump:blocks" % main), "emb: 4-5 8-7 ")
    said = "blit: main.c is CubeMX's: what is outside its USER CODE BEGIN and END lines goes when it generates the code again (\"Preview CubeMX's generation\" shows what would change)"
    got = run(t, p, "open:%s;settle;vim:4Gix<Esc>;settle;frame" % main)
    t.check("an edit inside a block: nothing said", [l for l in got if "CubeMX's" in l], [])
    got = run(t, p, "open:%s;settle;vim:4Gix<Esc>;settle;vim:2Gix<Esc>;settle;frame;vim:9Gix<Esc>;settle;frame" % main)
    t.check("an edit outside the blocks warned of, once", [l for l in got if "CubeMX's" in l], [said])
    t.write("bin/cubemx", FAKE_GENERATE, 0o755)
    t.env["BLIT_CUBEMX"] = t.path("bin/cubemx")
    got = last(t, p, "command:Preview CubeMX's generation;buildwait;builddump:text")
    import re

    got = re.sub(r"preview-\d+", "preview-N", got.replace(t.path("").rstrip("/"), "~"))
    got = re.sub(r"\t[^|]*", "", got)
    t.check("the preview: what generating would change", "|".join(l for l in got.split("|") if l.startswith(("-int", "+int", "CubeMX", "Generated"))),
            "CubeMX generated blinky.ioc|-int generated_here;|+int generated_now;|Generated into ~/cache/cubemx/preview-N/blinky: what differs is above")
    with open(main) as f:
        t.check("(the project's file as it was)", f.read(), MAIN_C)
    # Two installs: the preview runs the one Generate runs, the PATH's.
    env = {"BLIT_CUBEMX": "", "PATH": t.path("bin") + os.pathsep + t.env["PATH"]}
    t.write("bin/STM32CubeMX", FAKE_GENERATE.replace("CubeMX generated", "The PATH's generated"), 0o755)
    t.write("home/STM32CubeMX/STM32CubeMX", FAKE_GENERATE.replace("CubeMX generated", "The home's generated"), 0o755)
    kept, t.env = t.env, {**t.env, **env}
    t.check("of two installs, the PATH's", re.findall(r"The \w+'s generated", last(t, p, "command:Preview CubeMX's generation;buildwait;builddump:text")), ["The PATH's generated"])
    os.remove(t.path("bin/STM32CubeMX"))
    os.remove(t.path("home/STM32CubeMX/STM32CubeMX"))
    if not os.path.exists("/Applications/STMicroelectronics/STM32CubeMX.app") and not os.path.exists("/opt/st/stm32cubemx") and not os.path.exists("/usr/local/STMicroelectronics"):
        t.check("none: said", last(t, p, "command:Preview CubeMX's generation").startswith("blit: STM32CubeMX is not installed (not on the PATH"), True)
    t.env = kept
    # A folder whose name has a space and an apostrophe in it, as a sync tool
    # or a second copy gives one: the same.
    q = t.path("Bob's board")
    shutil.copytree(p, q)
    got = last(t, q, "open:%s;command:Preview CubeMX's generation;buildwait;builddump:text" % (q + "/Core/Src/main.c"))
    got = re.sub(r"\t[^|]*", "", re.sub(r"preview-\d+", "preview-N", got.replace(t.path("").rstrip("/"), "~")))
    t.check("the preview of \"Bob's board\"", "|".join(l for l in got.split("|") if l.startswith(("-int", "+int", "CubeMX", "Generated"))),
            "CubeMX generated blinky.ioc|-int generated_here;|+int generated_now;|Generated into ~/cache/cubemx/preview-N/blinky: what differs is above")


def test_git_in_an_untrusted_folder(t):
    # g asks git what is not committed: in a folder not trusted, with git
    # kept from the programs its .git/config names, as everywhere else.
    t.tool("git")
    p = setup(t)
    t.write("bin/cubemx", "#!/bin/sh\n", 0o755)
    t.env["BLIT_CUBEMX"] = t.path("bin/cubemx")
    marker = t.path("fsmonitor-ran")
    for args in (["init", "-q"], ["config", "core.fsmonitor", "touch '%s'; true" % marker]):
        subprocess.run(["git"] + args, cwd=p, env=t.env, check=True)
    t.env.pop("BLIT_TRUST_PROJECTS", None)
    got = last(t, p, OPEN + ";key:g;finddump")
    t.check("asked, with what git says", (got.startswith("pick") and "Generate it" in got, os.path.exists(marker)), (True, False))


LD = """/* STM32H743's, cut down */
ENTRY(Reset_Handler)
_estack = ORIGIN(RAM_D1) + LENGTH(RAM_D1);
MEMORY
{
  FLASH   (rx)  : ORIGIN = 0x08000000, LENGTH = 2048K
  RAM_D1  (xrw) : ORIGIN = 0x24000000, LENGTH = 512K
}
SECTIONS
{
  .text : { *(.text*) } >FLASH
  .data : { *(.data*) } >RAM_D1 AT> FLASH
}
"""

MAP = """Memory Configuration

Name             Origin             Length             Attributes
FLASH            0x08000000         0x00200000         xr
RAM_D1           0x24000000         0x00080000         xrw
*default*        0x00000000         0xffffffff

Linker script and memory map

.text           0x08000000     0x1000
 .text          0x08000000     0x1000 build/main.o
.data           0x24000000      0x200 load address 0x08001000
 .data          0x24000000      0x200 build/main.o
"""


def test_a_linker_script(t):
    # A GNU ld script: its regions and sections as the outline; gd from a
    # region's name to its line in MEMORY; the hover over a region, its
    # origin, length and use by the newest map, and the sections in it.
    p = setup(t)
    t.write("blinky/STM32H743ZITX_FLASH.ld", LD)
    t.write("blinky/build/blinky.map", MAP)
    ld = p + "/STM32H743ZITX_FLASH.ld"
    t.check("gd on RAM_D1 in ORIGIN(RAM_D1): its line in MEMORY", last(t, p, "open:%s;vim:3G18|;vim:gd;caretdump" % ld), "*7:3")
    t.check("the hover over a region", last(t, p, "open:%s;vim:7G3|;embdump:hover" % ld),
            "emb: RAM_D1 (xrw): a memory region | origin 0x24000000, length 512 KB, to 0x24080000 | used 512 B of 512 KB (0.1%) by the newest map; 511.5 KB free | sections: .data")
    t.check("over a section", last(t, p, "open:%s;vim:12G4|;embdump:hover" % ld), "emb: .data: an output section | placed in RAM_D1, loaded from FLASH (copied at start)")
    t.check("over a symbol", last(t, p, "open:%s;vim:3G2|;embdump:hover" % ld), "emb: _estack = ORIGIN(RAM_D1) + LENGTH(RAM_D1) | a symbol the script defines (line 3)")
    t.check("completion: its own names first, then ld's words", last(t, p, "open:%s;vim:Go;text:  .bss : { } >RA;key:ctrl+space;frame;compdump" % ld).split(" | ")[0],
            "RAM_D1  region 0x24000000, 512K")
    t.check("the outline: MEMORY and SECTIONS, each's names", last(t, p, "open:%s;command:Show the file's outline;frame;finddump" % ld),
            "pick [] 6 : >MEMORY   FLASH  0x08000000, 2048K   RAM_D1  0x24000000, 512K SECTIONS   .text  > FLASH   .data  > RAM_D1 AT> FLASH")


def tiny_elf(path, symbols):
    """An ARM ELF with only a symbol table: each (name, address, size) a
    global object in a .bss section (what the DMA check reads from it)."""
    import struct

    strtab = b"\0"
    syms = struct.pack("<IIIBBH", 0, 0, 0, 0, 0, 0)
    for name, addr, size in symbols:
        syms += struct.pack("<IIIBBH", len(strtab), addr, size, 0x11, 0, 4)
        strtab += name.encode() + b"\0"
    shstr = b"\0.symtab\0.strtab\0.shstrtab\0.bss\0"
    body = syms + strtab + shstr
    off_sym, off_str, off_shstr = 52, 52 + len(syms), 52 + len(syms) + len(strtab)
    shoff = 52 + len(body)
    shoff += (4 - shoff % 4) % 4
    head = b"\x7fELF\x01\x01\x01" + b"\0" * 9 + struct.pack("<HHIIIIIHHHHHH", 2, 40, 1, 0, 0, shoff, 0x05000200, 52, 32, 0, 40, 5, 3)
    sh = b"\0" * 40
    sh += struct.pack("<IIIIIIIIII", 1, 2, 0, 0, off_sym, len(syms), 2, 1, 4, 16)
    sh += struct.pack("<IIIIIIIIII", 9, 3, 0, 0, off_str, len(strtab), 0, 0, 1, 0)
    sh += struct.pack("<IIIIIIIIII", 17, 3, 0, 0, off_shstr, len(shstr), 0, 0, 1, 0)
    sh += struct.pack("<IIIIIIIIII", 27, 8, 3, 0x20000000, shoff, 0x20000000, 0, 0, 32, 0)
    data = head + body
    data += b"\0" * (shoff - len(data)) + sh
    with open(path, "wb") as f:
        f.write(data)


DMA_C = """#include "main.h"
static uint8_t rx[64];
uint8_t tx[64] __attribute__((aligned(32)));
void go(void) {
  SCB_EnableDCache();
  huart3.Instance = USART3;
  hlpuart1.Instance = LPUART1;
  HAL_UART_Receive_DMA(&huart3, rx, sizeof rx);
  HAL_UART_Transmit_DMA(&hlpuart1, tx, 64);
  SCB_CleanDCache_by_Addr((uint32_t *)tx, 64);
}
"""


def test_dma_buffers_and_clocks(t):
    # "Check the DMA buffers, caches and MPU": the buffers the HAL's DMA
    # calls name, found in the newest ELF, checked against an H7's RAMs (rx
    # in DTCM, which DMA1 and DMA2 cannot reach; tx in AXI SRAM, which
    # LPUART1's BDMA cannot), and the problems in the Problems tab. The clock
    # tree from the .ioc's RCC settings, with no board to read RCC from; the
    # GPIO pins want a stopped board.
    p = setup(t)
    t.write("blinky/Core/Src/dma.c", DMA_C)
    os.makedirs(t.path("blinky/build"), exist_ok=True)
    tiny_elf(t.path("blinky/build/blinky.elf"), [("rx", 0x20000100, 64), ("tx", 0x24000000, 64)])
    # Its .ioc is an STM32F103's, whose RAMs are not an H7's: not checked.
    got = run(t, p, "command:Check the DMA buffers, caches and MPU (STM32H7);embwait:dma=checked;frame;problemsdump")
    t.check("another chip's: said, and nothing reported", [any("STM32F103C8Tx's buffers are not checked" in l for l in got), any("rx (0x" in l for l in got)], [True, False])
    got = last(t, p, "command:Show the clock tree;frame;embdump:clock")
    t.check("the clock tree from the .ioc", got.split("|"),
            ["emb: CubeMX's settings (blinky.ioc)", "  HSE 8 MHz (the crystal or clock in, HSE_VALUE)", "  HSI 8 MHz", "  PLL from HSE  \u00d79 \u2192 72 MHz", "  SYSCLK 72 MHz (from PLL)",
             "    \u2514 AHB (HCLK) \u2192 72 MHz", "      \u2514 APB2 \u2192 72 MHz", "      \u2514 APB1 /2 \u2192 36 MHz  (APB1CLKDivider)",
             "RCC's registers are read at each stop of an STM32H7 board's session"])
    t.check("the GPIO pins: a stopped board wanted", last(t, p, "command:Show the GPIO pins;frame;embdump:gpio"), "emb: GPIO|No board is stopped: the pins are read at each stop (F5 starts a session)")
    with open(t.path("blinky/blinky.ioc")) as f:
        ioc = f.read()
    t.write("blinky/blinky.ioc", ioc.replace("STM32F103C8Tx", "STM32H743ZITx").replace("STM32F103C(8-B)Tx", "STM32H743ZITx").replace("STM32F1", "STM32H7"))
    got = last(t, p, "command:Check the DMA buffers, caches and MPU (STM32H7);embwait:dma=problem;embdump:dma")
    t.check("the problems, each with its line", [l.split(":")[0] + ":" + l.split(":")[1].split(" ")[0] for l in got.split(" | ")[1:]], ["dma.c:8", "dma.c:9"])
    t.check("rx in DTCM; tx where LPUART1's BDMA does not reach", [l.split(" is used")[0].split(" ", 1)[1] for l in got.split(" | ")[1:]],
            ["rx (0x20000100, 64 bytes, in DTCM)", "tx (0x24000000, 64 bytes, in AXI SRAM)"])
    got = run(t, p, "command:Check the DMA buffers, caches and MPU (STM32H7);embwait:dma=problem;frame;problemsdump")
    t.check("in the Problems tab", any("rx (0x20000100" in l for l in got), True)
    # A project that uses no DMA is not told that its buffers are fine.
    os.remove(t.path("blinky/Core/Src/dma.c"))
    got = run(t, p, "command:Check the DMA buffers, caches and MPU (STM32H7);embwait:dma=no DMA;frame;problemsdump")
    t.check("no DMA: said", any("No DMA buffers to check" in l for l in got), True)


def kicad_project(t):
    t.init(INIT)
    os.makedirs(t.path("kb"), exist_ok=True)
    for f in ("board.kicad_pro", "board.kicad_sch", "sensor.kicad_sch", "board.ioc"):
        shutil.copy(os.path.join(t.here, "kicad", f), t.path("kb/" + f))
    return t.path("kb")


def test_kicad_schematic_against_the_ioc(t):
    # "Check the schematic against the CubeMX pins (KiCad)": tests/kicad's
    # KiCad 9 project (two sheets, an STM32F103C8) read (by kicad-cli where
    # it is installed, else from its files: the same nets), its MCU found,
    # and each pin the .ioc assigns or the schematic wires compared: the
    # ones that disagree on the page and as problems on the .ioc's lines.
    p = kicad_project(t)
    got = run(t, p, "command:Check the schematic against the CubeMX pins (KiCad);settle;frame;docdump:40;problemsdump")
    text = "\n".join(got)
    t.check("the page", "# board.kicad_sch against board.ioc" in text and "The MCU is U1 (STM32F103C8Tx)" in text, True)
    t.check("SWD agrees", "| PA13 | 34 | SYS_JTMS-SWDIO | — | J2 pin 1 | ✓ |" in text, True)
    t.check("an assigned pin wired to nothing", "the .ioc makes it GPIO_Input, the schematic connects it to nothing" in text, True)
    t.check("a wired pin free in the .ioc", "PB6: wired to J3 pin 1 (net SCL), free in the .ioc" in text, True)
    t.check("as problems on the .ioc's line for each pin", "file board.ioc" in text and "W 42 PB0: the .ioc makes it GPIO_Input" in text and "W 11 PB6: wired to J3 pin 1" in text, True)


def test_kicad_schematic_shown(t):
    # "Show the schematic (KiCad)": its parts and nets on a page, and, with
    # kicad-cli, the root sheet drawn as SVG in an image tab.
    p = kicad_project(t)
    got = "\n".join(run(t, p, "command:Show the schematic (KiCad);settle;frame;docdump:30;imagedump"))
    t.check("the parts and nets", "7 parts, 12 nets" in got and "| U1 | STM32F103C8Tx | MCU_ST_STM32F1:STM32F103C8Tx |" in got, True)
    # (where blit looks for it: the PATH, then KiCad's Mac app; src/app/appkicad.cpp)
    if shutil.which("kicad-cli") or os.access("/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli", os.X_OK):
        t.check("drawn, as a picture beside it", "board.svg: ready SVG" in got, True)
    else:
        t.check("said: not drawn", "kicad-cli, which draws it, was not found" in got, True)


FAKE_KICAD = """#!/bin/sh
# kicad-cli's: the netlist it made of tests/kicad, and a drawing that fails.
[ "$3" = netlist ] && exec cp "%s" "$5"
echo "Failed to plot" >&2
exit 2
"""


def test_kicad_drawing_that_fails(t):
    # The drawing alone fails: the parts and nets are kicad-cli's all the
    # same, and the page says what went wrong with the drawing.
    p = kicad_project(t)
    t.write("bin/kicad-cli", FAKE_KICAD % os.path.join(t.here, "kicad", "board.net"), 0o755)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env["PATH"]
    got = "\n".join(run(t, p, "command:Show the schematic (KiCad);settle;frame;docdump:30"))
    t.check("the parts and nets", "7 parts, 12 nets" in got, True)
    t.check("the drawing: why not", "Not drawn: kicad-cli could not export the schematic as SVG: Failed to plot" in got and "was not found" not in got, True)

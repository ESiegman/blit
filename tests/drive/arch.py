"""The project's shape (src/app/apparch.cpp, src/editor/archmodel.cpp): what the file
in front usually changes with (the status bar), files that change together
with no link between them, the folders' dependency structure matrix (a
cycle above its diagonal), the code checked against a sketch of its
architecture (a dependency the sketch does not allow in red and in
Problems, one it allows and the code never uses dotted), the hotspot map,
docs' code references that no longer resolve, and decision records with
the code that cites them. Each from a small git repository made here.
"""

import glob
import os
import re
import subprocess

INIT = "blit.opt.lsp.enabled = false\n"


def git(t, *args):
    e = dict(t.env)
    e.update({"GIT_CONFIG_GLOBAL": "/dev/null", "GIT_CONFIG_SYSTEM": "/dev/null", "GIT_AUTHOR_NAME": "a", "GIT_AUTHOR_EMAIL": "a@example.invalid",
              "GIT_COMMITTER_NAME": "a", "GIT_COMMITTER_EMAIL": "a@example.invalid"})
    return subprocess.run(["git", "-C", t.path("p")] + list(args), env=e, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout


def commit(t, files, msg):
    for path, text in files.items():
        t.write("p/" + path, text)
    git(t, "add", "-A")
    git(t, "commit", "-q", "-m", msg)


def project(t):
    """app/ uses hal/; hal/ uses nothing; drivers/ uses hal/ and app/ (a cycle with app/ through app/ui.c); regs.h and rtl/regs.sv
    change together in every commit, with no link between them; fw/model.py imports fw/util.py."""
    t.tool("git")
    t.init(INIT)
    t.env.update({"GIT_CONFIG_GLOBAL": "/dev/null", "GIT_CONFIG_SYSTEM": "/dev/null"})
    os.makedirs(t.path("p"), exist_ok=True)
    git(t, "init", "-q", "-b", "main")
    commit(t, {
        "app/main.c": '#include "hal/gpio.h"\n#include "regs.h"\n#include "ui.h"\nint main(void) { return 0; }\n',
        "app/ui.h": "void ui(void);\n",
        "app/ui.c": '#include "ui.h"\n#include "drivers/spi.h"\n// ADR-2: the UI is polled\nvoid ui(void) {}\n',
        "hal/gpio.h": "void gpio(void);\n",
        "hal/gpio.c": '#include "gpio.h"\nvoid gpio(void) {}\n',
        "drivers/spi.h": "void spi(void);\n",
        "drivers/spi.c": '#include "spi.h"\n#include "hal/gpio.h"\n#include "app/ui.h"\nvoid spi(void) {}\n',
        "regs.h": "#define CTRL 0\n",
        "rtl/regs.sv": "module regs(input logic clk);\nendmodule\n",
        "rtl/top.sv": "module top(input logic clk);\n  regs u_regs(.clk(clk));\nendmodule\n",
        "fw/util.py": "def helper():\n    return 1\n",
        "fw/model.py": "from fw.util import helper\n\n\ndef run():\n    return helper()\n",
        "docs/notes.md": "See `app/main.c` and `hal/gone.c`, and call `ui()` or `vanished_function()`.\n\nThe decision is [ADR-2](adr/0002-poll.md).\n",
        "docs/adr/0002-poll.md": "# ADR-2: poll the UI\n\nInterrupts were too noisy.\n",
    }, "Start")
    for k in range(4):
        commit(t, {"regs.h": "#define CTRL %d\n" % (k + 1), "rtl/regs.sv": "module regs(input logic clk);\n  // %d\nendmodule\n" % k}, "Registers %d" % k)
    commit(t, {"app/main.c": '#include "hal/gpio.h"\n#include "regs.h"\n#include "ui.h"\nint main(void) { return 1; }\n'}, "Main")
    return t.path("p")


def run(t, script, *files):
    p = t.path("p")
    out = t.once("workdir:%s;frame;%s" % (p, script), *files, size="1600x900", cwd=p)
    return [l.replace(t.dir, "~") for l in out if not l.startswith("[")]


def test_what_it_changes_with(t):
    p = project(t)
    got = run(t, "settle;frame;settle;frame;statusdump", p + "/regs.h")
    t.check("the status bar: what the file in front usually changes with, by the history", "usually changes with regs.sv (5 of 5 commits)" in got[-1], True)
    got = run(t, "command:Show the files that change together;settle;frame;settle;frame;mdwait;mddump;tabsdump", p + "/regs.h")
    flat = " | ".join(got)
    t.check("the pair with no link between them, listed", "1 pair changes together with no link between them" in flat and "│ regs.h │ rtl/re" in re.sub(r" +", " ", flat), True)
    t.init(INIT + "blit.opt.git.change_coupling = false\n")
    got = run(t, "settle;frame;settle;frame;statusdump", p + "/regs.h")
    t.check("git.change_coupling off: not said", "usually changes with" in got[-1], False)


def test_dependency_matrix(t):
    p = project(t)
    got = run(t, "command:Show the dependency structure matrix;frame;mdwait;mddump", p + "/app/main.c")
    flat = re.sub(r"\s+", " ", " | ".join(got))
    t.check("the folders as modules, app and drivers in a cycle", "app ↻" in flat and "drivers ↻" in flat, True)
    t.check("what is depended on (hal) after what depends on it", flat.index("hal") > flat.index("app"), True)
    t.check("rtl's instance and fw's import are dependencies too, inside their folders: counted", "modules" in flat, True)


SKETCH = """# Architecture

```mermaid
flowchart TD
    App --> HAL
    Drivers --> HAL
    App --> Drivers
    Model --> HAL
```

```map
app/** -> App
drivers/** -> Drivers
hal/** -> HAL
fw/** -> Model
*.h -> App
rtl/** -> RTL
```
"""


def test_architecture_against_its_sketch(t):
    p = project(t)
    t.write("p/docs/architecture.md", SKETCH)
    got = run(t, "command:Check the architecture against its sketch;frame;diagramwait;diagramtab;key:t;settle;frame;docdump:60;problemsdump", p + "/app/main.c")
    flat = re.sub(r"\s+", " ", " | ".join(got))
    t.check("said", "1 dependency between parts is not in the sketch" in flat, True)
    t.check("in a diagram tab, the sketch drawn again with what the code does", "tab The architecture, checked" in flat and "diagram painted" in flat and "-->|1 dependency not in the sketch| App" in flat, True)
    t.check("each part, what it may depend on and what it does that it may not", "Drivers: may depend on HAL; not in the sketch: App (1)" in flat, True)
    t.check("the dependency the sketch does not allow, and the line that makes it", "Drivers → App" in flat and "drivers/spi.c:3" in flat, True)
    t.check("the one it allows that the code never uses", "Model → HAL" in flat, True)
    t.check("in Problems too", "Drivers depends on App, which the architecture does not allow" in flat, True)


def test_architecture_sketch_started(t):
    p = project(t)
    got = run(t, "command:Check the architecture against its sketch;frame;statusdump", p + "/app/main.c")
    text = open(t.path("p/docs/architecture.md")).read()
    t.check("no sketch: one written from the top folders, to draw the arrows in", "app/** -> app" in text and "```mermaid" in text, True)


def test_hotspots(t):
    p = project(t)
    got = run(t, "command:Show the hotspot map;settle;frame;settle;frame;mdwait;mddump;tabsdump", p + "/app/main.c")
    flat = re.sub(r"\s+", " ", " | ".join(got))
    t.check("the files by lines and commits, the most changed first", re.search(r"┤ \| │ rtl/regs\.sv │ 3 │ 5 │", flat) is not None, True)
    t.check("the map in a tab of its own", "Hotspot map" in flat, True)


def test_docs_that_stay_true(t):
    p = project(t)
    got = run(t, "command:Check the docs' code references;frame;problemsdump", p + "/docs/notes.md")
    flat = re.sub(r"\s+", " ", " | ".join(got))
    t.check("a path that went", "`hal/gone.c`: no such file" in flat, True)
    t.check("a function no source has", "`vanished_function()`: no source file has vanished_function" in flat, True)
    t.check("those that resolve: not said", "app/main.c`:" in flat or "`ui()`:" in flat, False)
    got = run(t, "vim:3G;command:Go to the decision record named here;frame;tabsdump", p + "/app/ui.c")
    t.check("ADR-2 in a comment: its record opened", "0002-poll.md" in got[-1], True)
    got = run(t, "command:Show the code that cites this decision;frame;resultsdump", p + "/docs/adr/0002-poll.md")
    t.check("the code that cites it", "ui.c" in got[-1], True)


FIRMWARE = {
    "main.c": """#include "stm32f4xx.h"
#include "FreeRTOS.h"
volatile uint32_t ticks;
uint32_t events;
volatile int mode;
static volatile uint32_t samples[4];
_Atomic int ready;

void SysTick_Handler(void) { ticks++; }

void EXTI0_IRQHandler(void)
{
    events++;
    ready = 1;
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *h) { samples[0] = mode; }

static void worker(void *arg)
{
    for (;;) {
        __disable_irq();
        uint32_t t = ticks;
        __enable_irq();
        mode = 2;
        if (ready) {
        }
    }
}

static void set_mode(int m) { mode = m; }

static void logger(void *arg)
{
    for (;;) {
        set_mode(3);
    }
}

int main(void)
{
    xTaskCreate(worker, "w", 256, NULL, 1, NULL);
    xTaskCreate(logger, "l", 256, NULL, 1, NULL);
    while (1) {
        if (events > 3)  /* interrupts on */
            break;
    }
    return 0;
}
""",
}


def test_shared_globals(t):
    # Which interrupts and tasks share which globals: main, two FreeRTOS
    # tasks (xTaskCreate), SysTick and EXTI0 (by their names) and a HAL
    # callback. events: an ISR writes it, main reads it with interrupts on,
    # and it isn't volatile; ticks: read in a critical section, so fine;
    # mode: two tasks write it (one through a call) with no protection, an
    # interrupt reads it; ready: atomic, so fine.
    t.init(INIT)
    os.makedirs(t.path("p"), exist_ok=True)
    for name, text in FIRMWARE.items():
        t.write("p/" + name, text)
    got = run(t, "command:Show which interrupts and tasks share which globals;cppwait;frame;mdwait;mddump", t.path("p/main.c"))
    found = glob.glob(t.dir + "/**/shared-globals.md", recursive=True)
    md = open(found[0]).read() if found else ""
    cands = [re.sub(r"\]\([^)]*\)", "]", l) for l in md.split("## Candidates")[-1].split("## The grid")[0].strip().split("\n")]
    t.check(
        "the candidates: events (main with interrupts on, not volatile), mode (two tasks; an interrupt reads it); not ticks, not ready",
        cands,
        [
            "- EXTI0\\_IRQHandler (an interrupt) writes events; main (main) reads it with interrupts on. [main.c:45]",
            "- events is written by an interrupt (EXTI0\\_IRQHandler) and read by main but isn't volatile: the compiler may keep it in a register and never see the change. [main.c:4]",
            "- worker and logger (both tasks) both use mode, both writing it (worker), with no critical section or mutex: a race where they run at once (RTOS tasks, two cores). [main.c:25]",
            "- (worth a look) worker (task) writes mode with interrupts on while HAL\\_UART\\_RxCpltCallback (an interrupt) reads it: fine for one aligned word, not for a struct, a 64-bit value or several globals meant to change together. [main.c:25]",
            "- (worth a look) logger (task) writes mode with interrupts on while HAL\\_UART\\_RxCpltCallback (an interrupt) reads it: fine for one aligned word, not for a struct, a 64-bit value or several globals meant to change together. [main.c:31]",
        ],
    )
    grid = [l for l in md.split("\n") if l.startswith("| ")]
    t.check(
        "the grid: ticks read in a critical section by worker (·), written by SysTick",
        grid,
        [
            "| Entry point | Kind | events (not volatile) | mode | ready (atomic) | ticks |",
            "| main | main | R! |  |  |  |",
            "| worker | task |  | W! | R! | R\u00b7 |",
            "| logger | task |  | W! |  |  |",
            "| SysTick\\_Handler | interrupt |  |  |  | RW! |",
            "| EXTI0\\_IRQHandler | interrupt | RW! |  | W! |  |",
            "| HAL\\_UART\\_RxCpltCallback | interrupt |  | R! |  |  |",
        ],
    )
    t.check("the entry points' reasons", [l.split(" [")[0] for l in md.split("\n") if l.startswith("- **")],
            ["- **main** (main): the program's start.", "- **worker** (task): xTaskCreate at main.c:42.", "- **logger** (task): xTaskCreate at main.c:43.",
             "- **SysTick\\_Handler** (interrupt): an interrupt handler's name.", "- **EXTI0\\_IRQHandler** (interrupt): an interrupt handler's name.",
             "- **HAL\\_UART\\_RxCpltCallback** (interrupt): a HAL callback, called from an interrupt."])
    t.check("said", [l for l in got if l.startswith("blit:") and "candidate" in l], ["blit: 5 candidate races among 6 entry points"])

"""The project's shape (src/app/apparch.cpp, src/editor/archmodel.cpp): what the file
in front usually changes with (the status bar), files that change together
with no link between them, the folders' dependency structure matrix (a
cycle above its diagonal), the code checked against a sketch of its
architecture (a dependency the sketch does not allow in red and in
Problems, one it allows and the code never uses dotted), the hotspot map,
docs' code references that no longer resolve, and decision records with
the code that cites them. The architecture's rules, layers.toml, checked as
one types (src/app/apparchrules.cpp): a break at its #include or import
before it is saved, a baseline, what to cut to break the cycles and what
each module shows to the others. Each from a small project made here.
"""

import glob
import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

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


def test_together_in_plenty(t):
    # More linked pairs than a table shows, and one pair with no link: it is
    # listed all the same. Names git would quote are read as they are.
    p = project(t)
    many = ["m%02d.h" % i for i in range(32)]
    for k in range(6):
        commit(t, {"many/" + f: "// %d\n" % k + "".join('#include "%s"\n' % g for g in many[:i]) for i, f in enumerate(many)}, "Many %d" % k)
    for k in range(3):
        commit(t, {"docs/größe.py": "x = %d\n" % k, "rtl/größe.sv": "module g%d; endmodule\n" % k}, "Sizes %d" % k)
    got = run(t, "command:Show the files that change together;settle;frame;settle;frame;mdwait", p + "/regs.h")
    t.check("both pairs with no link", "2 pairs change together with no link between them" in " | ".join(got), True)
    (path,) = glob.glob(t.path("**", "arch", "coupling.md"), recursive=True)
    with open(path) as f:
        hidden, linked = f.read().split("## With a link")
    t.check("the names as they are", "docs/größe.py" in hidden and "rtl/größe.sv" in hidden and "rtl/regs.sv" in hidden, True)
    t.check("400 of the others", linked.count("\n| [many/"), 400)
    got = run(t, "command:Show the hotspot map;settle;frame;settle;frame;mdwait", p + "/regs.h")
    (path,) = glob.glob(t.path("**", "arch", "hotspots.md"), recursive=True)
    with open(path) as f:
        t.check("the hotspots count its commits", re.search(r"größe\.sv\S* *\| *1 *\| *3 *\|", f.read()) is not None, True)


def test_another_folder_meanwhile(t):
    # Another folder opened while the first one's history is read, and the
    # same asked for there: that one's own history is read for it, and the
    # first's report is not written into it.
    p = project(t)
    q = t.path("q")
    os.makedirs(q)
    git(t, "-C", q, "init", "-q", "-b", "main")
    for k in range(3):
        for f in ("one.c", "two.c"):
            t.write("q/" + f, "int x%d;\n" % k)
        git(t, "-C", q, "add", "-A")
        git(t, "-C", q, "commit", "-q", "-m", "Change %d" % k)
    real = t.tool("git")
    t.write("bin/git", '#!/bin/sh\ncase "$*" in *--name-only*) : >"%s"; i=0; while [ ! -e "%s" ] && [ $i -lt 300 ]; do sleep 0.05; i=$((i+1)); done;; esac\nexec "%s" "$@"\n'
            % (t.path("reading"), t.path("go"), real), 0o755)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env["PATH"]
    b = t.blit(p + "/regs.h", cwd=p)
    b("workdir:%s;command:Show the files that change together" % p)
    drive.wait_for(lambda: os.path.exists(t.path("reading")))
    b("workdir:%s;frame;command:Show the files that change together" % q)
    t.write("go", "")
    reports = lambda: glob.glob(t.path("**", "arch", "coupling.md"), recursive=True)
    end = time.time() + 10
    while time.time() < end and not reports():
        b("settle;frame")
        time.sleep(0.05)
    b.close()
    got = []
    for path in reports():
        with open(path) as f:
            text = f.read()
        got.append((os.path.basename(os.path.dirname(os.path.dirname(path))).rsplit("-", 1)[0], "[one.c]" in text and "[two.c]" in text, "regs" in text))
    t.check("one report: the open folder's, of its own files", got, [("q", True, False)])


def test_dependency_matrix(t):
    p = project(t)
    got = run(t, "command:Show the dependency structure matrix;frame;settle;mdwait;mddump", p + "/app/main.c")
    flat = re.sub(r"\s+", " ", " | ".join(got))
    t.check("the folders as modules, app and drivers in a cycle", "app ↻" in flat and "drivers ↻" in flat, True)
    rows = {c[1].strip(" ↻"): c for c in ([x.strip() for x in l.split("│")[1:-1]] for l in got) if len(c) > 2 and c[0].isdigit()}
    t.check("what is depended on (hal) before what depends on it", int(rows["hal"][0]) < int(rows["app"][0]), True)
    t.check("hal, that depends on nothing and is only depended on: in no cycle", [n for n, c in rows.items() if "↻" in " ".join(c)], ["app", "drivers"])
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
    got = run(t, "command:Check the architecture against its sketch;frame;settle;diagramwait;diagramtab;key:t;settle;frame;docdump:60;problemsdump", p + "/app/main.c")
    flat = re.sub(r"\s+", " ", " | ".join(got))
    t.check("said", "1 dependency between parts is not in the sketch" in flat, True)
    t.check("in a diagram tab, the sketch drawn again with what the code does", "tab The architecture, checked" in flat and "diagram painted" in flat and "-->|1 dependency not in the sketch| App" in flat, True)
    t.check("each part, what it may depend on and what it does that it may not", "Drivers: may depend on HAL; not in the sketch: App (1)" in flat, True)
    t.check("the dependency the sketch does not allow, and the line that makes it", "Drivers → App" in flat and "drivers/spi.c:3" in flat, True)
    t.check("the one it allows that the code never uses", "Model → HAL" in flat, True)
    t.check("in Problems too", "Drivers depends on App, which the architecture does not allow" in flat, True)


def test_architecture_sketch_started(t):
    p = project(t)
    got = run(t, "command:Check the architecture against its sketch;frame;settle;statusdump", p + "/app/main.c")
    text = open(t.path("p/docs/architecture.md")).read()
    t.check("no sketch: one written from the top folders, to draw the arrows in", "app/** -> app" in text and "```mermaid" in text, True)


LAYERS = """no_cycles = "layers"

[[layer]]
name = "app"
files = ["app/**"]

[[layer]]
name = "drivers"
files = ["drivers/**"]
uses = ["hal"]

[[layer]]
name = "hal"
files = ["hal/**"]

[[layer]]
name = "model"
files = ["fw/**"]
"""


def problems(lines):
    """scandump's lines, from its count on."""
    at = max(i for i, l in enumerate(lines) if l.startswith("problems: "))
    return lines[at:]


def test_rules_as_one_types(t):
    p = project(t)
    t.init(INIT + "blit.opt.editor.modal = false\n")
    t.write("p/layers.toml", LAYERS)
    spi = "E drivers/spi.c:3 [architecture] drivers may not use app: it uses only hal"
    b = t.blit(p + "/hal/gpio.c", cwd=p)
    t.check("what is broken already, with its rule", problems(b("workdir:%s;settle;scandump" % p)), ["problems: 1", spi, "  note layers.toml:7 the rule"])
    t.check("typed, not saved: the break at its line", problems(b('text:#include "app/ui.h"\n;settle;scandump')),
            ["problems: 2", spi, "  note layers.toml:7 the rule", "E hal/gpio.c:1 [architecture] hal may not use app, which is above it", "  note layers.toml:12 the rule"])
    t.check("half a name is no dependency", problems(b("key:Up;key:End;key:Backspace;key:Backspace;settle;scandump"))[0], "problems: 1")
    t.check("undone: a break again", problems(b('text:h";settle;scandump'))[0], "problems: 2")
    # The rules written by another program: drivers may use app now, but not both ways.
    t.write("p/layers.toml", LAYERS.replace('uses = ["hal"]', 'uses = ["hal", "app"]'))
    t.check("the rules changed on the disk", problems(b("problemswait:Closes a cycle;settle;scandump"))[:3],
            ["problems: 2", "E drivers/spi.c:3 [architecture] Closes a cycle, drivers → app → drivers: this is what to cut", "E hal/gpio.c:1 [architecture] hal may not use app, which is above it"])


def test_rules_for_python(t):
    p = project(t)
    t.init(INIT + "blit.opt.editor.modal = false\n")
    t.write("p/layers.toml", LAYERS)
    t.write("p/app/report.py", "LIMIT = 3\n")
    b = t.blit(p + "/fw/util.py", cwd=p)
    b("workdir:%s;settle" % p)
    t.check("an import, typed", problems(b("text:from app import report\n;settle;scandump"))[-2:],
            ["E fw/util.py:1 [architecture] model may not use app, which is above it", "  note layers.toml:16 the rule"])


def test_rules_that_are_wrong(t):
    p = project(t)
    t.init(INIT + "blit.opt.editor.modal = false\n")
    t.write("p/layers.toml", LAYERS.replace('uses = ["hal"]', 'uses = ["hall"]'))
    got = problems(t.blit(p + "/hal/gpio.c", cwd=p)("workdir:%s;settle;scandump" % p))
    t.check("a layer there is not, at its line", "E layers.toml:10 [layers.toml] uses names no layer: hall" in got, True)
    t.write("p/layers.toml", LAYERS)
    b = t.blit(p + "/layers.toml", cwd=p)
    t.check("one typed, not saved, at its line", problems(b("workdir:%s;settle;text:sevrity = 1\n;settle;scandump" % p))[:2], ["problems: 2", "E layers.toml:1 [layers.toml] No such setting: sevrity (exclude, severity, no_cycles, [[layer]], [[forbid]], [[allow]])"])
    t.write("p/layers.toml", "[stack]\nname = 1\n")
    t.check("another tool's file of the name: nothing said", problems(t.blit(p + "/hal/gpio.c", cwd=p)("workdir:%s;settle;scandump" % p)), ["problems: 0"])


def test_rules_baseline(t):
    p = project(t)
    t.init(INIT + "blit.opt.editor.modal = false\n")
    t.write("p/layers.toml", LAYERS)
    b = t.blit(p + "/hal/gpio.c", cwd=p)
    got = b("workdir:%s;settle;command:Save the architecture's baseline;settle;scandump" % p)
    t.check("said", any("1 break kept in layers-baseline.txt: only new ones are said from now on" in l for l in got), True)
    t.check("the baseline", [l for l in open(t.path("p/layers-baseline.txt")).read().split("\n") if l and l[0] != "#"], ["layer drivers/spi.c -> app/ui.h"])
    t.check("what it has is said no more", problems(got), ["problems: 0"])
    t.check("a new one is", problems(b('text:#include "app/ui.h"\n;settle;scandump'))[:2], ["problems: 1", "E hal/gpio.c:1 [architecture] hal may not use app, which is above it"])
    got = b("command:Show the architecture's rules;settle;frame;mdwait;mddump")
    flat = re.sub(r"\s+", " ", " ".join(got))
    t.check("the report: new, and in the baseline", "1 break new" in flat and "1 the baseline already has" in flat and "In the baseline" in flat, True)
    t.check("said so", "1 dependency breaks the architecture's rules (and 1 in the baseline)" in flat, True)


def test_rules_to_start_from(t):
    p = project(t)
    got = run(t, "settle;command:Show the architecture's rules;settle;scandump", p + "/app/main.c")
    text = open(t.path("p/layers.toml")).read()
    t.check("said", any("Wrote layers.toml from what the code does now" in l for l in got), True)
    t.check("a layer for each folder, what it uses now", 'name = "drivers"\nfiles = ["drivers/**"]\nuses = ["hal"]' in text or 'name = "app"\nfiles = ["app/**"]\nuses = ["hal", "top"]' in text, True)
    t.check("but for one line of the cycle", problems(got)[0], "problems: 1")


def test_what_to_cut(t):
    p = project(t)
    got = run(t, "settle;command:Show what to cut to break the cycles;settle;frame;mdwait;mddump", p + "/app/main.c")
    flat = re.sub(r"\s+", " ", " ".join(got))
    t.check("the ring of folders, one line to cut", "A way round: drivers → app → drivers. Cut 1 line:" in flat and "drivers/spi.c:3" in flat, True)
    t.check("what it is there for", "though none of its names is used here" in flat, True)
    t.check("no files' cycle", "Between files" in flat and "1 cycle, and what to cut in each" in flat, True)


def test_views_agree(t):
    # layers.toml's layers, not the folders, in the matrix, the sketch and
    # the cuts, with one cycle in all three; what the matrix marks links to
    # the cut; what an [[allow]] lets be closes none.
    p = project(t)
    rules = LAYERS.replace('"app"\nfiles = ["app/**"]', '"front end"\nfiles = ["app/**", "regs.h"]')
    t.write("p/layers.toml", rules)
    t.write("p/docs/architecture.md", SKETCH)
    flat = lambda got: re.sub(r"\s+", " ", " ".join(got))
    got = flat(run(t, "settle;command:Show the dependency structure matrix;settle;frame;mdwait;mddump", p + "/app/main.c"))
    ring = "drivers → front end → drivers"
    t.check("the matrix: the layers, their cycle marked and listed", "front end ↻" in got and "drivers ↻" in got and "drivers, front end: " + ring + ", what to cut (1 line)" in got, True)
    got = flat(run(t, "settle;command:Show what to cut to break the cycles;settle;frame;mdwait;mddump", p + "/app/main.c"))
    t.check("the cuts: the same", "A way round: " + ring + ". Cut 1 line:" in got and "1 cycle, and what to cut in each" in got, True)
    got = flat(run(t, "settle;command:Check the architecture against its sketch;settle;diagramwait;diagramtab;key:t;settle;frame;docdump:60;problemsdump", p + "/app/main.c"))
    t.check("the sketch: layers.toml's, not docs/architecture.md's", "The layers of layers.toml against the code" in got and "1 dependency between layers is not allowed" in got and "HAL" not in got, True)
    t.check("the same cycle in it", "drivers, front end: " + ring + ", what to cut (1 line)" in got and "drivers: may depend on hal; not allowed: front end (1) · in a cycle" in got, True)
    follow = lambda word: flat(run(t, "settle;command:Check the architecture against its sketch;settle;diagramwait;key:t;settle;frame;vim:/%s<CR>;frame;key:Return;settle;frame;tabsdump;resultsdump" % word, p + "/app/main.c"))
    t.check("Enter on its link: the cuts", "cycles.md" in follow("what to cut"), True)
    t.check("and on an arrow's: its lines", "Not allowed: drivers → front end" in follow("1 dependency"), True)
    t.check("the break is in Problems once", got.count("drivers may not use front end") == 1 and "which the architecture does not allow" not in got, True)
    t.write("p/layers.toml", rules + '\n[[allow]]\nfrom = "drivers"\nto = "front end"\n')
    got = flat(run(t, "settle;command:Show the dependency structure matrix;settle;frame;mdwait;mddump", p + "/app/main.c"))
    t.check("an exception: counted, no cycle", "No cycles between layers" in got and "✓" in got and "↻ │" not in got, True)
    got = flat(run(t, "settle;command:Show what to cut to break the cycles;settle;frame;mdwait;mddump", p + "/app/main.c"))
    t.check("nothing to cut either", "No cycles between layers or files" in got, True)


def test_what_modules_show(t):
    p = project(t)
    t.write("p/app/main.c", '#include "hal/gpio.h"\nint main(void) { gpio(); return 0; }\n')
    t.write("p/hal/gpio.h", "void gpio(void);\nvoid gpio_reset(void);\n")
    got = run(t, "settle;command:Show what each module shows to the others;settle;frame;mdwait;mddump", p + "/app/main.c")
    flat = re.sub(r"\s+", " ", " ".join(got))
    t.check("a file others use, by how many", "hal/gpio.h, used by 2 files of app, drivers" in flat, True)
    t.check("the names they use, and those they do not", re.search(r"used: gpio\b.*only its own: gpio_reset", flat) is not None, True)


def test_hotspots(t):
    p = project(t)
    got = run(t, "command:Show the hotspot map;settle;frame;settle;frame;mdwait;mddump;tabsdump", p + "/app/main.c")
    flat = re.sub(r"\s+", " ", " | ".join(got))
    t.check("the files by lines and commits, the most changed first", re.search(r"┤ \| │ rtl/regs\.sv │ 3 │ 5 │", flat) is not None, True)
    t.check("the map in a tab of its own", "Hotspot map" in flat, True)


def test_docs_that_stay_true(t):
    p = project(t)
    t.write("p/tools/src/load.rs", "pub fn load_config() {}\n")
    t.write("p/tools/watch.go", "package main\n\nfunc watchBoard() {}\n")
    t.write("p/docs/tools.md", "`load_config()` reads what `watchBoard()` wrote, `gone_in_rust()` did not.\n")
    for d in ("venv", "dist", "target"):  # (what others wrote, or a build)
        t.write("p/%s/pkg/README.md" % d, "Call `not_ours_%s()`.\n" % d)
    got = run(t, "command:Check the docs' code references;frame;settle;problemsdump", p + "/docs/notes.md")
    flat = re.sub(r"\s+", " ", " | ".join(got))
    t.check("a README in venv, dist or target: not read", "not_ours" in flat, False)
    t.check("a path that went", "`hal/gone.c`: no such file" in flat, True)
    t.check("a function no source has", "`vanished_function()`: no source file has vanished_function" in flat, True)
    t.check("a function of a Rust or a Go file: found", "load_config" in flat or "watchBoard" in flat, False)
    t.check("one neither has: said", "`gone_in_rust()`: no source file has gone_in_rust" in flat, True)
    t.check("those that resolve: not said", "app/main.c`:" in flat or "`ui()`:" in flat, False)
    got = run(t, "vim:3G;command:Go to the decision record named here;frame;tabsdump", p + "/app/ui.c")
    t.check("ADR-2 in a comment: its record opened", "0002-poll.md" in got[-1], True)
    got = run(t, "command:Show the code that cites this decision;frame;settle;resultsdump", p + "/docs/adr/0002-poll.md")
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

"""Where the bytes are (src/core/sizemap.*, src/app/appbinsize.cpp): "Show where the
bytes are" reads the board's firmware (its run configuration's ELF) and the
map the linker wrote beside it, and shows them in the binary inspector's
Size tab as a tree, memory region, output section, object or archive
member, input section, symbol, with a treemap of the open node's children
beside it; Enter opens a node (a leaf:
its source), Backspace shows the treemap's parent, s sorts by name, /
filters. Each showing keeps the firmware and its map in the builds/ blit
keeps for the project (in its state folder, not the project's .blit), and
"Compare the sizes with an earlier build..." shows each node's growth
(earlierbuilds.py has the choosing of one).

Against a Cortex-M firmware built here by arm-none-eabi-gcc with newlib
nano and a map (skipped, saying so, where there is none); what the
toolchain decides (each size) is written #.
"""

import os
import re
import shutil
import subprocess
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
# The page's first line, by the machine's key for it.
TOP = "key:cmd+Up;" if sys.platform == "darwin" else "key:ctrl+Home;"

LD = """MEMORY {
  FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 512K
  RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
}
ENTRY(Reset_Handler)
SECTIONS {
  .text : { *(.text*) *(.rodata*) } > FLASH
  .data : { *(.data*) } > RAM AT > FLASH
  .bss (NOLOAD) : { *(.bss*) *(COMMON) end = .; } > RAM
}
"""

MAIN = """#include <stdio.h>
#include <string.h>
int counter = 3;
static char buf[256];
const char greeting[] = "hello";
%s
int main(void) { snprintf(buf, sizeof buf, "%%d %%s", counter, greeting); return (int)strlen(buf)%s; }
void _exit(int c) { for (;;) (void)c; }
void Reset_Handler(void) { main(); }
void *_sbrk(int n) { (void)n; return (void *)-1; }
"""

TABLE = "const unsigned char table[1000] = {1, 2, 3};"


def setup(t):
    cc = shutil.which("arm-none-eabi-gcc")
    if not cc:
        t.skip("no arm-none-eabi-gcc (Arm's GNU toolchain)")
    specs = subprocess.run([cc, "-print-file-name=nano.specs"], capture_output=True, text=True).stdout.strip()
    if not os.path.isabs(specs):  # (Homebrew's arm-none-eabi-gcc comes without newlib)
        t.skip("arm-none-eabi-gcc here has no C library (newlib's nano.specs)")
    t.init(INIT)
    t.env["HOME"] = t.path("home")
    os.makedirs(t.path("home"), exist_ok=True)
    t.write("fw/fw.ld", LD)
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { "chip": "STM32F407VG" } } ] }\n')

    def build(table=False):
        t.write("fw/main.c", MAIN % (TABLE if table else "", " + table[counter & 3]" if table else ""))
        flags = ["-mcpu=cortex-m4", "-mthumb", "-g", "-Os", "-ffunction-sections", "-fdata-sections", "--specs=nano.specs"]
        r = subprocess.run([cc] + flags + ["-c", "-o", "main.o", "main.c"], cwd=t.path("fw"), capture_output=True, text=True)
        if r.returncode == 0:
            r = subprocess.run([cc] + flags + ["-nostartfiles", "-Wl,--gc-sections", "-Wl,--no-warn-rwx-segments", "-Wl,-Map=fw.map", "-T", "fw.ld", "-o", "fw.elf", "main.o"], cwd=t.path("fw"), capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError("main.c did not build: " + r.stderr)

    build()
    return build


def sizes(b):
    """The Size tab's lines, under the inspector's tabs and keys."""
    return b.one("bindump").split("|")[3:]


def hashed(s):
    """Sizes and shares written #."""
    s = re.sub(r"\d+(\.\d+)? (KB|MB|B)\b", "#", s)
    s = re.sub(r"\d+\.\d%", "#%", s)
    s = re.sub(r"[+−]#", "±#", s)
    return s


def test_once_the_tasks_are_read(t):
    # (The folder's tasks read already, as they are once the build's look is
    # in: the command goes on now, not after a read that never comes.)
    t.init(INIT)
    t.write("fw/main.c", "int main(void) { return 0; }\n")
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { "chip": "STM32F407VG" } } ] }\n')
    p = t.path("fw")
    b = t.blit(p + "/main.c", cwd=p)
    b("workdir:" + p + ";buildsettle")
    t.check("the board's ELF named, not built yet: said", b.last("command:Show where the bytes are;frame"), "blit: fw.elf (fw's firmware) is not built yet: Build makes it")
    t.check("nothing left waiting", b.settle(3000), [])


def test_the_tree_and_treemap(t):
    setup(t)
    p = t.path("fw")
    b = t.blit(p + "/main.c", size="1600x900", cwd=p)
    try:
        b("workdir:" + p + ";buildsettle")
        b("command:Show where the bytes are;settle;frame")
        lines = sizes(b)
        t.check("its heading: the regions used, of their length", hashed(lines[0]) if lines else "", "FLASH # of # (#%) · RAM # of # (#%)")
        t.check("from the map", lines[1] if len(lines) > 1 else "", "from fw.map (GNU ld map)")
        tree = [hashed(l) for l in lines[2:]]
        t.check("the regions open, their sections shown, .data's load copy in FLASH", tree,
                ["▾ FLASH  #", "  ▸ .text  #  #%", "    .data (its load copy)  #  #%",
                 "  ▸ .ARM.exidx  #  #%", "▾ RAM  #", "  ▸ .bss  #  #%", "  ▸ .data  #  #%", "▸ Discarded input sections  #"])
        t.check("one tab for them", b.one("tabsdump"), "main.c | fw.elf")
        t.check("the treemap: the regions", re.sub(r" \d+x\d+", " #", b.one("bindump:boxes")), "all | FLASH # | RAM #")
        # (.text opened: its objects, the biggest first, each archive member saying what pulled it in.)
        b(TOP + "key:Down;" * 6 + "key:Return;settle;frame")
        lines = sizes(b)
        t.check(".text opened", hashed(lines[3]), "  ▾ .text  #  #%")
        # (Which of newlib-nano's printf members is the biggest is the toolchain build's: svfprintf's in Arm's for the Mac, vfprintf_i's for Linux.)
        t.check("the biggest first: printf's", bool(re.match(r"    ▸ libg_nano\.a\(libc_a-nano-\w*printf\w*\.o\)  ", lines[4])), True)
        b("key:Down;key:Return;frame")
        lines = sizes(b)
        t.check("an archive member opened: what pulled it in, its input sections", bool(len(lines) > 6 and re.fullmatch(r"        pulled in by libg_nano\.a\(libc_a-[\w-]+\.o\) \(_\w+\)", lines[5]) and re.match(r" +(▸ )?\.text", lines[6])), True)
        b("key:Return;frame")
        t.check("main.c's object in it", any(re.fullmatch(r"    ▸ main\.o  .*", l) for l in lines), True)
        t.check("the treemap: .text's children", b.one("bindump:boxes").startswith("FLASH/.text | "), True)
        # (Backspace: the treemap back to the regions.)
        b("key:BackSpace;settle")
        t.check("Backspace: the treemap's parent", b.one("bindump:boxes").startswith("FLASH | "), True)
        # (s: by name.)
        b("key:s;frame")
        lines = sizes(b)
        t.check("s: by name", "by name" in lines[1] and hashed(lines[2]) == "▾ FLASH  #" and lines[3].startswith("  ▸ .ARM.exidx") and lines[5].startswith("  ▾ .text"), True)
        # (/ main: the nodes named so, and those above them; Enter on main's symbol: its source.)
        b("key:/;text:Reset_Handler;key:Return;frame")
        lines = sizes(b)
        t.check("/Reset_Handler", [hashed(l) for l in lines[2:]],
                ["▾ FLASH  #", "  ▾ .text  #  #%", "    ▾ main.o  #  #%", "        .text.Reset_Handler  #  #%"])
        b("key:" + ("cmd+Down" if t.mac else "ctrl+End") + ";key:Return;frame")
        t.check("Enter on it: its source", b.last("views"), "views: [main.c#1 8:0 void Reset_Handler(void) { main(); }]<")
    finally:
        b.close()
    at = t.state(t.path("fw"), "builds")
    t.check("the build kept, its map with it", [sorted(os.listdir(os.path.join(at, k))) for k in os.listdir(at)], [["build.json", "fw.elf", "fw.map"]])


def test_compared_with_an_earlier_build(t):
    build = setup(t)
    p = t.path("fw")
    b = t.blit(p + "/main.c", size="1600x900", cwd=p)
    try:
        b("workdir:" + p + ";buildsettle")
        b("command:Compare the sizes with an earlier build…;settle;frame")
        t.check("none kept, and no repository: a file asked for", b.one("findprompt"), "Compare the sizes of fw.elf with")
        b("key:Escape;frame;command:Show where the bytes are;settle;frame;command:Compare the sizes with an earlier build…;settle;frame")
        t.check("this build's alone: none to compare it with", "kept" in b.one("finddump"), False)
        b("key:Escape;frame")
        build(table=True)
        # (Built again, its sizes not shown: the one kept is an earlier one.)
        b("command:Compare the sizes with an earlier build…;settle;frame;key:Return;settle;frame")
        lines = sizes(b)
        t.check("one build kept, another built since: compared with it", "compared with fw.elf of 20" in lines[1], True)
        b("command:Show where the bytes are;settle;frame")
        t.check("shown: two kept", len(os.listdir(t.state(t.path("fw"), "builds"))), 2)
        b("command:Compare the sizes with an earlier build…;settle;frame;key:Return;settle;frame")
        lines = sizes(b)
        t.check("compared", "compared with fw.elf of 20" in lines[1], True)
        t.check("FLASH grown by the table", re.fullmatch(r"▾ FLASH  [0-9.]+ (B|KB)  \+(10[0-9][0-9] B|1\.0 KB)", lines[2]) is not None, True)
        b(TOP + "key:Down;" * 6 + "key:Return;settle;frame")
        lines = sizes(b)
        t.check("in .text, the biggest mover first: main.o, its table new", lines[4].startswith("    ▸ main.o  ") and "+" in lines[4], True)
        b("key:Down;key:Return;frame")
        lines = sizes(b)
        t.check("main.o's table: new", any(re.fullmatch(r"        \.rodata\.table  .*  \+1000 B \(new\)", l) for l in lines), True)
    finally:
        b.close()


# ---------------------------------------------------------------- the stack depth

CI_A = r'''graph: { title: "../src/a.c"
node: { title: "../src/a.c:helper" label: "helper\n../src/a.c:3:12\n96 bytes (static)" }
node: { title: "snprintf" label: "snprintf\n/usr/include/stdio.h:385:12" shape : ellipse }
edge: { sourcename: "../src/a.c:helper" targetname: "snprintf" label: "../src/a.c:3:42" }
node: { title: "rec" label: "rec\n../src/a.c:4:5\n48 bytes (static)" }
edge: { sourcename: "rec" targetname: "rec" label: "../src/a.c:4:60" }
node: { title: "dyn" label: "dyn\n../src/a.c:5:5\n64 bytes (dynamic)" }
node: { title: "main" label: "main\n../src/a.c:7:5\n32 bytes (static)" }
node: { title: "__indirect_call" label: "Indirect Call Placeholder" shape : ellipse }
edge: { sourcename: "main" targetname: "__indirect_call" label: "../src/a.c:7:18" }
edge: { sourcename: "main" targetname: "../src/a.c:helper" label: "../src/a.c:7:31" }
edge: { sourcename: "main" targetname: "rec" label: "../src/a.c:7:43" }
edge: { sourcename: "main" targetname: "dyn" label: "../src/a.c:7:52" }
}
'''

CI_B = r'''graph: { title: "../src/b.c"
node: { title: "../src/b.c:helper" label: "helper\n../src/b.c:1:12\n16 bytes (static)" }
node: { title: "other" label: "other\n../src/b.c:2:5\n32 bytes (static)" }
edge: { sourcename: "other" targetname: "../src/b.c:helper" label: "../src/b.c:2:27" }
node: { title: "ISR_Handler" label: "ISR_Handler\n../src/b.c:3:6\n16 bytes (static)" }
edge: { sourcename: "ISR_Handler" targetname: "other" label: "../src/b.c:3:26" }
}
'''


def stack_setup(t, ci=True):
    """GCC's call graphs (as GCC 13 writes them at -O0, run from build/ on
    ../src/) and its stack usage files, in a folder's build/."""
    t.init(INIT)
    t.env["HOME"] = t.path("home")
    os.makedirs(t.path("home"), exist_ok=True)
    t.write("p/src/a.c", "#include <stdio.h>\n\nstatic int helper(int n) { return n; }\n" + "\n" * 10)
    t.write("p/src/b.c", "static int helper(int n) { return n; }\nint other(int n) { return helper(n); }\nvoid ISR_Handler(void) { other(1); }\n")
    if ci:
        t.write("p/build/CMakeFiles/fw.dir/a.c.ci", CI_A)
        t.write("p/build/CMakeFiles/fw.dir/b.c.ci", CI_B)
    t.write("p/build/CMakeFiles/fw.dir/a.c.su", "../src/a.c:3:12:helper\t96\tstatic\n../src/a.c:4:5:rec\t48\tstatic\n../src/a.c:5:5:dyn\t64\tdynamic\n../src/a.c:7:5:main\t32\tstatic\n")
    t.write("p/build/CMakeFiles/fw.dir/b.c.su", "../src/b.c:1:12:helper\t16\tstatic\n../src/b.c:2:5:other\t32\tstatic\n../src/b.c:3:6:ISR_Handler\t16\tstatic\n")
    return t.path("p")


def test_stack_depth(t):
    p = stack_setup(t)
    out = t.once("workdir:%s;frame;command:Show the stack depth;stackwait;stackdump" % p, size="1400x900")
    t.check(
        "each entry's worst depth, the worst opened along its path, what is unbounded said",
        out[-1],
        "Worst stack depth: main ≥ 128 B, unbounded (recursion in rec, a frame of no bound in dyn) · stack: main 128 B + interrupts 96 B (the deepest handler, ISR_Handler, and a 32 B frame), the stack's size not found in the ELF (_Min_Stack_Size, or __StackTop and __StackLimit) · 7 functions from 2 call graphs|Enter goes to the function · Tab opens or shuts · / filters"
        "|▾ main  128 B  (frame 32 B)  recursive, a frame of unbounded size, calls through a pointer, calls code with no stack data"
        "|  ▾ helper  96 B  (frame 96 B)  calls code with no stack data|      snprintf  (no stack data)"
        "|    dyn  64 B  (frame 64 B, dynamic)  a frame of unbounded size|  ▸ rec  48 B  (frame 48 B)  recursive|    (a call through a pointer: not followed)"
        "|▸ ISR_Handler  64 B  (frame 16 B)",
    )
    out = t.once("workdir:%s;frame;command:Show the stack depth;stackwait;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Tab;stackdump" % p, size="1400x900")
    t.check("recursion opened: the call back marked, not followed", out[-1].split("|")[6:8], ["  ▾ rec  48 B  (frame 48 B)  recursive", "    ↻ rec  (recursion: unbounded)"])
    out = t.once("workdir:%s;frame;command:Show the stack depth;stackwait;key:Down;key:Down;key:Down;key:Return;frame;frame;tabsdump;statusdump" % p, size="1400x900")
    t.check("Enter: the function in its file, from the build folder's ../src", (out[-2], out[-1].split(" Spaces")[0]), ("untitled | Stack depth | a.c", "src/a.c | Ln 3, Col 12"))
    p = stack_setup(t, ci=False)
    shutil.rmtree(t.path("p/build/CMakeFiles/fw.dir"), ignore_errors=True)
    stack_setup(t, ci=False)
    out = t.once("workdir:%s;frame;command:Show the stack depth;stackwait;stackdump" % p, size="1400x900")
    t.check(
        "stack usage files alone: frames, largest first",
        out[-1],
        "Stack frames · 7 functions from 2 stack usage files|No call graphs: frames alone (compile with -fcallgraph-info=su for depths) · Enter goes to the function · / filters"
        "|  helper  96 B|  dyn  64 B  dynamic|  rec  48 B|  main  32 B|  other  32 B|  helper  16 B|  ISR_Handler  16 B",
    )
    shutil.rmtree(t.path("p/build"))
    out = t.once("workdir:%s;frame;command:Show the stack depth;stackwait" % p, size="1400x900")
    t.check("nothing built: build it first", out[-1].replace(t.dir, "~"), "blit: Nothing is built under ~/p yet: build it first (with -fstack-usage, and GCC's -fcallgraph-info=su, it writes each function's frame and calls)")
    t.write("p/build/a.o", "")
    out = t.once("workdir:%s;frame;command:Show the stack depth;stackwait" % p, size="1400x900")
    t.check("none: how to have them said", out[-1].replace(t.dir, "~"), "blit: No stack usage files (.su, .ci) under ~/p/build: compile with -fstack-usage (GCC's or clang's) for each function's frame, and GCC's -fcallgraph-info=su (GCC 10 on; clang has none) for the calls between them")

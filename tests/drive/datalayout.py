"""A struct's layouts compared and made (src/app/appdatalayout.cpp): the page
with the cache lines each loop brings in, for lines of 64 and of 128 bytes,
and the code converted to a layout through the preview of changes, in C++ and
in C. The compilers are stand-ins that answer with the objects GCC and Clang
made (tests/datalayout, by its make.sh); what is converted is compiled by a
real one where there is one, and works out the same.
"""

import json
import os
import re
import shutil
import subprocess

import drive

PLAN = "command:Plan the struct's data layout;settle;frame"
CONVERT = "command:Convert the struct to another layout…;settle;frame"
MAKE = "key:cmd+Return" if drive.sys.platform == "darwin" else "key:ctrl+Return"
INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
SAYS = {"gcc": "gcc-16 (GCC) 16.2.0\nCopyright (C) 2026 Free Software Foundation, Inc.", "clang": "clang version 22.1.8\nTarget: aarch64-linux-gnu"}
FILES = {"sim": ("particle.hpp", "sim.cpp", "main.cpp"), "sensor": ("sensor.h", "sensor.c")}

CC = """#!/bin/sh
case "$*" in *--version*) cat "@KEPT@/version"; exit;; esac
echo "$*" >> "@KEPT@/log"
grep -q BROKEN *.c *.cpp 2>/dev/null && { echo "sim.cpp:4:2: error: BROKEN" >&2; exit 1; }
for a; do
  [ "$last" = -o ] && out=$a
  last=$a
done
cat "@KEPT@/object" > "$out"
"""


def setup(t, by, what="sim"):
    """A project of tests/datalayout's files, built by a stand-in for `by`: its folder."""
    kept = os.path.join(t.here, "datalayout")
    d = t.path("made")
    shutil.rmtree(d, ignore_errors=True)
    for name in FILES[what]:
        with open(os.path.join(kept, name)) as f:
            t.write("made/" + name, f.read())
    t.write("kept/version", SAYS[by] + "\n")
    shutil.copy(os.path.join(kept, "%s-%s.o" % (what, by)), t.path("kept/object"))
    cc = t.write("bin/cc-here", CC.replace("@KEPT@", t.path("kept")), 0o755)
    source = FILES[what][1]
    t.write("made/build/compile_commands.json", json.dumps([{"directory": d, "file": source, "arguments": [cc, "-O2", "-c", source, "-o", source + ".o"]}]))
    return d


def checked(t, what, got, want, shown):
    """t.check, with what was on show where it fails."""
    t.check(what, got if got == want else (got, shown), want)


def blit(t, d, name, extra=""):
    b = t.blit(d + "/" + name, cwd=d, env={"BLIT_INIT": t.write("plain.lua", INIT + extra), "SHELL": "/bin/sh"}, size="2600x900")
    b("workdir:" + d + ";frame")
    return b


def text(d, name):
    with open(os.path.join(d, name)) as f:
        return f.read()


def page(b, script):
    return "\n".join(b(script + ";mdwait;mddump"))


def rows(shown):
    """The table's numbers, by a loop's name: each layout's."""
    out = {}
    for m in re.finditer(r"\u2502 (\w+)\(\):\d+ +\u2502(.*)\u2502", shown):
        out[m[1]] = [int(c.replace(",", "")) for c in m[2].split("\u2502")]
    return out


def works_out(t, d):
    """What the project's program prints, by the first real compiler there is (None: there is none)."""
    cc = shutil.which("c++") or shutil.which("g++") or shutil.which("clang++")
    if not cc:
        return None
    built = subprocess.run([cc, "-std=c++20", "-Wall", "-o", t.path("main"), d + "/main.cpp", d + "/sim.cpp"], capture_output=True, text=True)
    return built.stderr if built.returncode else subprocess.run([t.path("main")], capture_output=True, text=True).stdout


def test_compared_by_gcc(t):
    compared(t, "gcc")


def test_compared_by_clang(t):
    compared(t, "clang")


def compared(t, by):
    d = setup(t, by)
    # On the struct's name; in the loop that uses it, on the name of its type.
    for line, step, highest in ((64, [1000, 1000, 625, 375], [1000, 1000, 1000, 125]), (128, [500, 500, 313, 188], [1000, 1000, 625, 63])):
        b = blit(t, d, "sim.cpp", "blit.opt.perf.cache_line = %d\n" % line)
        shown = page(b, "vim:/Particle<CR>;" + PLAN)
        got = rows(shown)
        checked(t, "each loop's lines of %d, each layout's" % line, (sorted(got), got.get("step"), got.get("highest")), (["highest", "picked", "step", "total"], step, highest), shown)
        t.check("said", b.last("toastdump"), "Particle: 4 loops go through arrays of it")
        checked(t, "its title", "Data layout: Particle" in shown, True, shown)
        b.close()
    with open(t.path("kept/log")) as f:
        asked = f.read().splitlines()[-1].split()
    t.check("its own command, for every type it has", ["-O2" in asked, "-g" in asked, "-fno-eliminate-unused-debug-types" in asked, "-fstandalone-debug" in asked, "sim.cpp.o" in asked], [True, True, True, by == "clang", False])
    t.check("the object is not left", os.listdir(t.path("cache/speed")), [])


def test_converted_and_undone(t):
    d = setup(t, "gcc")
    was = {n: text(d, n) for n in FILES["sim"]}
    before = works_out(t, d)
    b = blit(t, d, "particle.hpp", "blit.opt.perf.cache_line = 64\n")  # (a Mac's own are 128)
    b("vim:/struct Particle<CR>w")
    offered = b(CONVERT + ";finddump")[-1]
    checked(t, "each layout, with what it brings in", [n in offered for n in ("Used fields first: 4,000 cache lines, now 4,000; 64 bytes, now 64", "Used fields apart: 3,250 cache lines, now 4,000", "An array for each field: 1,641 cache lines, now 4,000; 57 bytes")], [True] * 3, offered)
    shown = b("text:array for each;key:Return;settle;frame;lsptext")[-1]
    checked(t, "the change, to look over", ("Particle: An array for each field" in shown, "+ " in shown and "w.particles.vx[i]" in shown), (True, True), shown)
    t.check("nothing is changed yet", {n: text(d, n) for n in was}, was)
    b(MAKE + ";settle;frame")
    now = text(d, "sim.cpp")
    checked(t, "made", ("w.particles.x[i] += w.particles.vx[i] * w.dt;" in now, "ParticleArrays particles;" in text(d, "particle.hpp")), (True, True), now)
    t.check("said", b.last("toastdump").split(" | ")[-1].startswith("Converted Particle: "), True)
    if before is not None:
        t.check("a real compiler takes it, and it works out the same", works_out(t, d), before)
    b("command:Undo the last change to files;settle;frame")
    t.check("one undo takes it back", {n: text(d, n) for n in was}, was)


def test_two_arrays_and_an_order(t):
    d = setup(t, "clang")
    before = works_out(t, d)
    for choice, has in (("fields apart", "w.particles.used[i].x += w.particles.used[i].vx * w.dt;"), ("fields first", "w.particles[i].x += w.particles[i].vx * w.dt;")):
        d = setup(t, "clang")
        header = text(d, "particle.hpp")
        b = blit(t, d, "particle.hpp")
        # (By the command menu's keys.)
        b("vim:/struct Particle<CR>w;leader:Cya;settle;frame;text:%s;key:Return;settle;frame;%s;settle;frame" % (choice, MAKE))
        checked(t, choice, (has in text(d, "sim.cpp"), text(d, "particle.hpp") != header), (True, True), text(d, "sim.cpp"))
        if before is not None:
            t.check(choice + ": compiled, the same", works_out(t, d), before)
        b.close()


def test_in_c(t):
    d = setup(t, "gcc", "sensor")
    b = blit(t, d, "sensor.c")
    b("vim:/struct sensor<CR>w;" + CONVERT + ";text:Largest;key:Return;settle;frame;" + MAKE + ";settle;frame")
    checked(t, "the fields in another order, values given by name", (text(d, "sensor.h").index("double scale") < text(d, "sensor.h").index("unsigned char id"), '{.id = 0, .scale = 1.0, .kind = \'n\', .last = 0, .label = "none", .sum = 0}' in text(d, "sensor.c")), (True, True), text(d, "sensor.h"))
    cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
    if cc:
        t.check("a real compiler takes it", subprocess.run([cc, "-std=c11", "-Wall", "-Werror", "-c", "sensor.c", "-o", t.path("sensor.o")], cwd=d, capture_output=True, text=True).stderr, "")


def test_what_is_left_by_hand(t):
    d = setup(t, "gcc")
    t.write("made/sort.cpp", '#include "particle.hpp"\n#include <algorithm>\nvoid by_mass(World& w) {\n    std::sort(w.particles.begin(), w.particles.end(), [](const Particle& a, const Particle& b) { return a.mass < b.mass; });\n}\n')
    b = blit(t, d, "particle.hpp")
    shown = page(b, "vim:/struct Particle<CR>w;" + PLAN)
    checked(t, "the page says how many", "Converting leaves 2 places to change by hand, the first at sort.cpp:4 (w.particles.begin() is not in ParticleArrays)" in " ".join(shown.split()), True, shown)
    b("open:%s/particle.hpp;vim:/struct Particle<CR>w;%s;text:array for each;key:Return;settle;frame" % (d, CONVERT))
    t.check("said before it is made", "2 places cannot be changed for you" in b.last("toastdump"), True)
    listed = b(MAKE + ";settle;frame;resultsdump")[-1]
    checked(t, "listed once it is", ("Left to change by hand: Particle" in listed, listed.count("begin()") > 0), (True, True), listed)


def test_what_fails_is_said(t):
    d = setup(t, "gcc")
    b = blit(t, d, "sim.cpp")
    b("vim:gg;" + PLAN)
    t.check("no struct there", b.last("toastdump"), "The struct's layouts are not known: No struct at the cursor: on its name, or in its body")
    b("vim:/Particle<CR>;vim:ONEW<Esc>;" + PLAN)
    t.check("not saved", b.last("toastdump").split(" | ")[-1], "Save sim.cpp first: its compiler reads it from the disk")
    b.close()
    d = setup(t, "gcc")
    t.write("made/sim.cpp", "// BROKEN\n" + text(d, "sim.cpp"))
    b = blit(t, d, "sim.cpp")
    b("vim:/Particle<CR>;" + PLAN)
    t.check("a file that does not compile", b.last("toastdump"), "The struct's layouts are not known: BROKEN")
    b.close()
    d = setup(t, "gcc")
    os.remove(t.path("bin/cc-here"))
    b = blit(t, d, "sim.cpp")
    b("vim:/Particle<CR>;" + PLAN)
    t.check("a compiler that is not there: named", b.last("toastdump"), "The struct's layouts are not known: %s does not run: the file's own compiler is what is asked" % t.path("bin/cc-here"))
    b.close()
    b = t.blit(t.write("notes.txt", "for\n"), env={"BLIT_INIT": t.write("plain.lua", INIT)})
    b(PLAN)
    t.check("not C or C++", b.last("toastdump"), "A struct's layouts are compared in a C or C++ file saved on this machine: open one")

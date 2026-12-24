"""Simulated boards in the editor (src/app/appboardsim.cpp): a board script
chosen and run on a stand-in for Renode (tests/boardsim/renode), its timeline
in the task's tab and a step that failed a problem at its line; a script read
as it is saved; the Renode platform of a devicetree written and opened. The
runs themselves, on the real simulators too, are tests/boardsim_runs.py's.
"""

import os
import shutil
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
RUN = "command:Run a board script\u2026;settle;frame"
MAKE = "command:Make a Renode board from the devicetree;settle;frame"


def project(t):
    """A board, a program and two scripts, in a folder; it and the PATH with the stand-in."""
    sys.path.insert(0, t.here)
    from boardsim_runs import small_elf
    t.init(INIT)
    t.write("p/boot.simscript", "board arm.dts\nprogram app.elf\n\nexpect \"boot\"\npress sw0\nexpect \"button pressed\"\n")
    t.write("p/late.simscript", "board arm.dts\nprogram app.elf\nrun on renode\n\nexpect \"boot\"\nexpect \"ready\" within 50ms\n")
    shutil.copy(os.path.join(t.here, "boardsim", "arm.dts"), t.path("p"))
    small_elf(t.path("p/app.elf"), 40, 0x20000010)
    return t.path("p"), {"PATH": os.path.join(t.here, "boardsim") + os.pathsep + t.env["PATH"]}


def opened(t, p, env, *files):
    b = t.blit(*[os.path.join(p, f) for f in files], size="1600x900", env=env, cwd=p)
    b("workdir:%s;settle;frame" % p)
    return b


def problems(b):
    return [l.strip() for l in b.last("settle;frame;buildproblemsdump").split(" | ")]


def test_a_script_runs(t):
    """The scripts of the folder, the one in front first, and each simulator; run, its timeline and that it passed."""
    p, env = project(t)
    b = opened(t, p, env, "boot.simscript")
    rows = b.last(RUN + ";finddump")
    for want in ("boot.simscript", "boot.simscript, in Renode", "boot.simscript, in QEMU", "boot.simscript, in Renode and QEMU", "late.simscript, in Renode"):
        t.check("offered: " + want, want in rows, True)
    t.check("the one in front first", rows.find("boot.simscript") < rows.find("late.simscript"), True)
    said = b.last("text:boot.simscript, in Renode;key:Return;settle;buildwait;settle;builddump:text")
    for want in ("Renode 1.17.1", "boot.simscript:5: sw0 pressed", "| button pressed", "Passed on Renode 1.17.1"):
        t.check("said: " + want, want in said, True)
    t.check("nothing is a problem", problems(b), ["none"])


def test_a_step_fails(t):
    """What did not come is a problem at the script's line, and Enter on it goes there."""
    p, env = project(t)
    b = opened(t, p, env, "late.simscript")
    b(RUN + ";key:Return;settle;buildwait;settle")
    got = problems(b)
    t.check("one problem", len(got), 1)
    t.check("at the step's line", "late.simscript:6" in got[0] and '"ready" did not come within 50ms' in got[0], True)


def test_read_as_it_is_saved(t):
    """A line that says nothing is a problem as the script is saved, and none once it is put right."""
    p, env = project(t)
    b = opened(t, p, env, "boot.simscript")
    b("lua:blit.set_lines(0, 5, 5, {'prod sw0'});key:cmd+S;settle;frame")
    got = problems(b)
    t.check("the line and what is known", "boot.simscript:5" in got[0] and '"prod" is not known here: press, release' in got[0], True)
    b("lua:blit.set_lines(0, 5, 5, {'press sw0'});key:cmd+S;settle;frame")
    t.check("put right", problems(b), ["none"])


def test_the_platform(t):
    """The devicetree's board for Renode, written, opened, and what has no model named."""
    p, env = project(t)
    b = opened(t, p, env, "arm.dts")
    b(MAKE)
    t.check("the file in front", b.last("settle;frame;lua:print(blit.info(0).name)").split()[-1].endswith("arm.repl"), True)
    with open(os.path.join(p, ".blit", "sim", "arm.repl")) as f:
        text = f.read()
    t.check("its processor", 'cpuType: "cortex-m4f"' in text, True)
    said = b.last("toastdump")
    t.check("what it lacks, and how it is debugged on", "no model for hts221 (st,hts221)" in said and '"machine": ".blit/sim/arm.repl"' in said, True)
    # Again, from the platform itself: the only devicetree there is.
    b(MAKE)
    t.check("made again", b.last("settle;frame;lua:print(blit.info(0).name)").split()[-1].endswith("arm.repl"), True)


def test_nothing_to_run(t):
    """A folder with no script and no devicetree: what is needed, said."""
    t.init(INIT)
    t.write("empty/a.txt", "a\n")
    b = opened(t, t.path("empty"), {})
    t.check("no script", "No board script (.simscript) in the folder" in b.last(RUN + ";toastdump"), True)
    b(MAKE)
    t.check("no board", "evicetree" in b.last("toastdump"), True)

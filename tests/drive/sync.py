"""What a build on another machine sends back (.blit/sync.toml:
artifactsync.cpp, appartifacts.cpp), and a board plugged into this machine
flashed with it (appflash.cpp): only what changed copied, by hand and after
a build; what is no longer made there taken away here; an .elf and a .bit
flashed with this machine's tools; and an image that is not the one there
now never flashed: its build failed, it is gone, the machine is out of
reach, its synthesis failed.

tests/fake-ssh.sh stands in for ssh and tests/fake-docker.sh for docker.
The flash tools are flash.py's stand-ins on this machine's PATH; those a
login there finds write THERE and their names to the log, so that a tool run
on the wrong machine shows.
"""

import json
import os
import re
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import flash  # noqa: E402

FETCH = "command:Fetch the build's files from the project's machine;syncwait;frame"
BUILD = "settle;frame;command:Build the project;buildwait;syncwait;frame"
RULES = 'to = "~/fetched"\nflash = "%s"\n\n[[files]]\npath = ["build/*.elf", "*.bit"]\nexcept = "build/test_*"\n'
BASYS = '%s, "flash": {"tool": "openfpgaloader", "board": "basys3"}' % flash.BASYS


def setup(t, board=flash.STLINK, rules=RULES % "here", build="true"):
    """The project there (there/fw): its build, its rules, its board; a Build
    task (what it runs) and a Bitstream one."""
    flash.setup(t)
    T = flash.there(t)
    for tool in flash.TOOLS:
        t.write("far/" + tool, '#!/bin/sh\necho "THERE %s" >>"$LOG"\n' % tool, 0o755)
    for f in (".profile", ".zprofile", ".bash_profile"):
        t.write("there/" + f, 'PATH="%s:$PATH"\n' % t.path("far"))
    t.write("there/fw/fpga/top.bit", "bits")
    t.write("there/fw/build/test_a.elf", "test")
    t.write("there/fw/.blit/sync.toml", rules)
    config(t, board, '"build": "Build", ')
    tasks(t, build)
    return T


def config(t, board, build=""):
    t.write("there/fw/.blit/run.json", '{"configurations": [{"name": "fw", "program": "build/fw.elf", %s"board": {%s}}]}\n' % (build, board))


def tasks(t, build, bitstream="true"):
    t.write("there/fw/.blit/tasks.json", json.dumps({"tasks": [{"label": "Build", "command": build}, {"label": "Bitstream", "command": bitstream, "kind": "synthesis"}]}))


def run(t, script, sample="probe-rs", at="ssh://box", env=None):
    """The script run in the project there: what blit said and printed, then what the tools logged."""
    out = flash.flash(t, sample, "remotewait;frame;" + script, at + t.path("there/fw"), env=env)
    return re.sub(r"^blit: ", "", out, flags=re.M).split("\n")


def said(got, *starts):
    """The lines that start so, joined by " / "."""
    return " / ".join(l for l in got if l.startswith(starts))


def came(got):
    """What was fetched. (The build's own fetch and the flash's, whichever is
    first, find the same: the first says the folder too.)"""
    return said(got, "Fetched").split(", in ")[0]


def fetched(t, d=None):
    """The files in the folder here (blit's note of them left out), each with its last byte."""
    d = d or t.path("home/fetched")
    out = []
    for where, _, files in os.walk(d):
        for f in files:
            if f != ".blit-fetched.json":
                with open(os.path.join(where, f), "rb") as g:
                    out.append(os.path.relpath(os.path.join(where, f), d) + "=" + g.read()[-1:].decode())
    return " ".join(sorted(out))


def ids(t, *files):
    """Which file each is on the disk: one written again is another."""
    return [os.stat(t.path("home/fetched", f)).st_ino for f in files]


# ---------------------------------------------------------------- fetched


def test_only_what_changed(t):
    T = setup(t, rules=RULES % "there")
    got = run(t, FETCH + ";" + FETCH)
    t.check("the files the rules name, then none of them again", said(got, "Fetched", "Nothing"), "Fetched 2 files from box: build/fw.elf and fpga/top.bit, in ~/home/fetched / Nothing to fetch from box: 2 files unchanged")
    t.check("in the project's folders here", fetched(t), "build/fw.elf=x fpga/top.bit=s")
    # One changed, one only touched (a build that wrote the same again).
    before = ids(t, "fpga/top.bit")
    flash.mkelf(t, T + "/build/fw.elf", "B", "y")
    os.utime(T + "/fpga/top.bit")
    t.check("one changed: it alone", said(run(t, FETCH), "Fetched"), "Fetched 1 file from box: build/fw.elf (1 unchanged), in ~/home/fetched")
    t.check("(the other left as it was)", [fetched(t), ids(t, "fpga/top.bit") == before], ["build/fw.elf=y fpga/top.bit=s", True])
    # The same size and time, another content.
    st = os.stat(T + "/fpga/top.bit")
    t.write("there/fw/fpga/top.bit", "bitz")
    os.utime(T + "/fpga/top.bit", ns=(st.st_atime_ns, st.st_mtime_ns))
    t.check("one with the same size and time, changed", said(run(t, FETCH), "Fetched"), "Fetched 1 file from box: fpga/top.bit (1 unchanged), in ~/home/fetched")
    # One no longer made there.
    os.remove(T + "/fpga/top.bit")
    t.check("one gone there: gone here", [said(run(t, FETCH), "Nothing"), fetched(t)], ["Nothing to fetch from box: 1 file unchanged; no longer made there, taken away here: fpga/top.bit", "build/fw.elf=y"])
    # A file of the user's own in its place.
    t.write("home/fetched/fpga/top.bit", "mine")
    t.write("there/fw/fpga/top.bit", "bits")
    t.check("a file blit did not put there is kept", [said(run(t, FETCH), "Not fetched"), fetched(t)], ["Not fetched: ~/home/fetched/fpga/top.bit is there already, and is not one blit fetched", "build/fw.elf=y fpga/top.bit=e"])


def test_after_a_build(t):
    # The build there writes the program: here once it has ended well; not after one that failed.
    make = "cp build/next.elf build/fw.elf"
    T = setup(t, rules=(RULES % "there").replace('to = "~/fetched"\n', ""), build=make)
    flash.mkelf(t, T + "/build/next.elf", "B", "y")
    t.write("there/fw/.blit/sync.toml", '[[files]]\npath = "build/fw.elf"\n')
    got = run(t, BUILD + ";" + BUILD)
    here = t.state("ssh://box" + T, "fetched")
    t.check("fetched after the build, once", said(got, "Fetched", "Nothing").split(", in ")[0], "Fetched 1 file from box: build/fw.elf")
    t.check("in blit's own folder for the project", fetched(t, here), "build/fw.elf=y")
    tasks(t, "echo x >>build/fw.elf; exit 3")
    t.check("a build that failed: nothing fetched", [said(run(t, BUILD), "Fetched"), fetched(t, here)], ["", "build/fw.elf=y"])
    t.write("there/fw/.blit/sync.toml", 'after = ["Bitstream"]\n[[files]]\npath = "build/fw.elf"\n')
    tasks(t, "true")
    t.check("not a task the rules name", [said(run(t, BUILD), "Fetched"), fetched(t, here)], ["", "build/fw.elf=y"])
    got = run(t, "settle;frame;buildrun:Bitstream;buildwait;syncwait;frame")
    t.check("one they name", came(got), "Fetched 1 file from box: build/fw.elf")


def test_a_container(t):
    # The same rules in a container's project, through docker exec.
    setup(t, rules=RULES % "there")
    # (One of a whole number of the parts it is read in, 4 MB, too.)
    t.write("there/fw/big.bit", "b" * (4 << 20))
    t.write("state-docker/box", "true\n")
    env = {"BLIT_DOCKER": os.path.join(t.here, "fake-docker.sh"), "BLIT_FAKE_DOCKER_STATE": t.path("state-docker"), "BLIT_FAKE_DOCKER_LOG": t.path("docker-log"), "BLIT_FAKE_HOME": t.path("there")}
    got = run(t, FETCH, at="docker://box", env=env)
    t.check("from a container", [said(got, "Fetched"), fetched(t)], ["Fetched 3 files from docker:box: big.bit, build/fw.elf and fpga/top.bit, in ~/home/fetched", "big.bit=b build/fw.elf=x fpga/top.bit=s"])


def test_the_rules_file(t):
    # Made, with its keys explained, the first time; opened after. A mistake in it said.
    T = setup(t)
    os.remove(T + "/.blit/sync.toml")
    got = run(t, FETCH + ";command:Choose which files a remote build sends back;settle;remotewait;frame;docdump:1")
    t.check("no rules: said", said(got, ".blit/sync.toml says"), ".blit/sync.toml says which files a build there sends back: this project names none")
    t.check("a new file, opened", ["sync.toml" in "\n".join(got), os.path.exists(T + "/.blit/sync.toml")], [True, True])
    t.write("there/fw/.blit/sync.toml", 'flash = "hear"\n')
    wrong = '.blit/sync.toml: flash is "here" (the board is plugged into this machine) or "there"'
    got = run(t, flash.F)
    t.check("a mistake in it: said, and nothing flashed on either machine", [wrong in got, "Not flashed: " + wrong in got, os.path.exists(t.path("log"))], [True, True, False])


# ---------------------------------------------------------------- flashed here


def test_a_program_flashed_here(t):
    # The board's ELF, built there: fetched, and flashed by this machine's
    # probe-rs, in the folder here. Flashed again unchanged: not run. Built
    # again there: the new one fetched and flashed.
    T = setup(t)
    F = flash.F + ";go:a;buildwait;progressdump"
    got = run(t, F)
    t.check("fetched, then flashed here", [came(got), got[-2], got[-1]], ["Fetched 2 files from box: build/fw.elf and fpga/top.bit", flash.FLASHED, flash.PROBE_RS])
    t.check("(the one built there)", fetched(t), "build/fw.elf=x fpga/top.bit=s")
    make = "cp build/next.elf build/fw.elf"
    flash.mkelf(t, T + "/build/next.elf", "B", "y")
    got = run(t, "%s;%s;lua:io.open('%s/.blit/tasks.json','w'):write([[%s]]):close();command:Read the build files again;settle;frame;%s" % (F, F, T, json.dumps({"tasks": [{"label": "Build", "command": make}]}), F))
    t.check("unchanged: not flashed again", said(got, "button: ▶ fw · Not").split(" | ")[0], "button: ▶ fw · Not flashed: unchanged since the last flash")
    t.check("no tool was run there", said(got, "THERE"), "")


def test_an_image_no_rule_names(t):
    # What the board is flashed with comes whatever the rules say, and is kept up to date from then on.
    T = setup(t, rules='to = "~/fetched"\nflash = "here"\n')
    got = run(t, flash.F + ";go:a;buildwait;progressdump")
    t.check("fetched for the flash", [said(got, "Fetched"), got[-1], fetched(t)], ["Fetched 1 file from box: build/fw.elf", flash.PROBE_RS, "build/fw.elf=x"])
    flash.mkelf(t, T + "/build/fw.elf", "B", "y")
    t.write("there/fw/.blit/sync.toml", RULES % "here")
    t.check("with the rest after", [said(run(t, FETCH), "Fetched"), fetched(t)], ["Fetched 2 files from box: build/fw.elf and fpga/top.bit, in ~/home/fetched", "build/fw.elf=y fpga/top.bit=s"])


def test_an_esp32_flashed_here(t):
    # An ESP-IDF build is several files: all of them, though no rule names one.
    T = setup(t, board=flash.ESP, rules='to = "~/fetched"\nflash = "here"\n')
    flash.esp_build(t)
    shutil.copytree(t.path("proj/build"), T + "/build", dirs_exist_ok=True)
    got = run(t, flash.F + ";go:a;go:b;buildwait;progressdump", "esptool5")
    t.check("its bootloader, partitions and app fetched", came(got), "Fetched 3 files from box: build/app.bin, build/bootloader/bootloader.bin and build/partition_table/partition-table.bin")
    t.check("and written by this machine's esptool", said(got, "esptool --chip esp32s3 -p", "THERE"),
            "esptool --chip esp32s3 -p /dev/ttyACM3 --before default-reset --after hard-reset write-flash --flash-mode dio --flash-size 2MB --flash-freq 80m 0x0 build/bootloader/bootloader.bin 0x8000 build/partition_table/partition-table.bin 0x10000 build/app.bin")


def test_a_bitstream_loaded_here(t):
    # An FPGA's: the newest bitstream there, loaded by this machine's openFPGALoader.
    setup(t, board=BASYS)
    got = run(t, flash.F + ";go:a;buildwait;progressdump", "ofl-sram")
    t.check("loaded here", [came(got), got[-1]], ["Fetched 2 files from box: build/fw.elf and fpga/top.bit", "openFPGALoader -b basys3 --usb-serial-num 210183A8F2C1 fpga/top.bit"])
    # Its synthesis failed: the bitstream still there is an earlier design's. Loaded only when asked for anyway.
    tasks(t, "true", "exit 1")
    got = run(t, "settle;frame;buildrun:Bitstream;buildwait;%s;buildwait;frame" % flash.F, "ofl-sram")
    t.check("after a synthesis that failed: not loaded", [said(got, "Not programmed"), said(got, "openFPGALoader", "THERE")], ['Not programmed: Bitstream failed, so the bitstream there is from before it ("Flash anyway" loads it)', ""])
    got = run(t, "settle;frame;buildrun:Bitstream;buildwait;command:Flash anyway;flashwait;go:a;buildwait", "ofl-sram")
    t.check("but anyway", said(got, "openFPGALoader", "THERE"), "openFPGALoader -b basys3 --usb-serial-num 210183A8F2C1 fpga/top.bit")


def test_never_a_stale_one(t):
    T = setup(t)
    run(t, FETCH)
    t.check("an earlier build's, here", fetched(t), "build/fw.elf=x fpga/top.bit=s")
    ran = lambda got: said(got, "probe-rs", "THERE")  # noqa: E731
    # The build before the flash fails.
    tasks(t, "exit 3")
    got = run(t, flash.F + ";buildwait")
    t.check("its build failed", [said(got, "Build failed"), ran(got)], ["Build failed: flashing fw did not start", ""])
    # The program is no longer there.
    tasks(t, "rm -f build/fw.elf")
    got = run(t, flash.F + ";buildwait;frame")
    t.check("gone there", [said(got, "Not flashed"), ran(got)], ["Not flashed: there is no build/fw.elf on box", ""])
    # The machine goes out of reach as the flash is asked for (nothing built first).
    config(t, flash.STLINK)
    flash.mkelf(t, T + "/build/fw.elf", "B", "y")
    tasks(t, "true")
    gone = "lua:os.execute([[echo refused >%s && pkill -9 -f '%s']]);remotelost" % (t.path("down"), t.path("there/.cache/blit/[b]lit-agent"))
    got = run(t, "settle;frame;%s;%s;buildwait;frame" % (gone, flash.F), env={"BLIT_FAKE_DOWN": t.path("down")})
    t.check("the machine out of reach", [said(got, "Not flashed").split(":")[0], ran(got)], ["Not flashed", ""])


def test_where_it_may_not_be(t):
    # A project not trusted yet has nothing run on this machine, nor files put where it says; the debugger's probe is not there.
    T = setup(t)
    t.write("there/fw/fw.c", "int main() {}\n")
    untrusted = {"BLIT_TRUST_PROJECTS": ""}
    got = run(t, flash.F + ";buildwait", env=untrusted)
    t.check("not trusted: not flashed here, nor there", [said(got, "Not flashed"), said(got, "probe-rs", "THERE")], ['Not flashed: .blit/sync.toml flashes with this machine\'s tools, which waits until the folder is trusted ("Trust this folder")', ""])
    got = run(t, FETCH, env=untrusted)
    t.check("nor fetched into a folder it names", [said(got, "Not fetched"), fetched(t)], ['Not fetched: .blit/sync.toml puts files in ~/fetched, which waits until the folder is trusted ("Trust this folder")', ""])
    got = run(t, "open:%s/fw.c;settle;frame;key:F5;settle;debugwait:idle;frame" % T)
    t.check("F5: said, and nothing flashed", [said(got, "Not debugged").split(":")[0], said(got, "probe-rs", "THERE")], ["Not debugged", ""])
    # west needs its build folder; a tool that is not installed here is named, whatever that machine has.
    config(t, flash.STLINK + ', "flash": "west"')
    t.check("west: said", said(run(t, flash.F), "Not flashed").split(":")[1], " west flashes from its build folder, on the project's machine")
    config(t, flash.STLINK + ', "flash": "jlink"')
    flash.without(t, t.path("nojlink"), "JLinkExe")
    got = run(t, flash.F + ";buildwait", env={"BLIT_PROGRAM_DIRS": "", "PATH": t.path("nojlink")})
    t.check("a tool not on this machine: said, naming it", [said(got, "JLinkExe"), said(got, "THERE")], ["JLinkExe is not installed on %s" % t.machine, ""])

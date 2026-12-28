"""How far a flash or an FPGA's load has got, read from the engine's output
as it comes (buildprogress.cpp): the Run button's words and the task's
row at points in the run (the bar still being redrawn, with no newline
yet), what the run came to kept on the row after, and a failure's
problem. Each engine is a stand-in (tests/replay.sh) writing a sample of
its output (tests/progress/, each saying where it is from) on the task's
terminal, at the place a test waits for before it goes on.
"""

import glob
import os
import re
import shutil
import subprocess

# The project: a task for each engine, run as its program by its path (as
# a board's task would name it), which is the stand-in.
INIT = """blit.opt.lsp.enabled = false
blit.opt.git.enabled = false
blit.build.add("Flash", {detect = function() return true end, tasks = {
  {name = "esptool", cmd = "B/esptool --chip esp32s3 write-flash 0x10000 app.bin", default = true},
  {name = "openocd", cmd = "B/openocd -f interface/stlink.cfg -f target/stm32f4x.cfg -c 'program app.bin 0x08000000 verify reset exit'"},
  {name = "probe-rs", cmd = "B/probe-rs download --chip STM32F411RETx --binary-format bin --base-address 0x08000000 app.bin"},
  {name = "J-Link", cmd = "B/JLinkExe -device STM32F411RE -if SWD -speed 4000 -autoconnect 1 -CommandFile flash.jlink"},
  {name = "openFPGALoader", cmd = "B/openFPGALoader -b basys3 top.bit"},
  {name = "picotool", cmd = "B/picotool load -v -x app.uf2"},
  {name = "Vivado", cmd = "B/vivado -mode batch -nojournal -nolog -notrace -source load.tcl"},
  {name = "Vivado build", cmd = "B/vivado -mode batch -nojournal -source build.tcl"},
  {name = "picotool -f", cmd = "B/picotool load -v -x -f app.uf2"},
  {name = "UF2", cmd = "B/uf2copy"},
  {name = "dfu-util", cmd = "B/dfu-util -d 0483:df11 -a 0 -s 0x08000000:leave -D fw.bin"},
  {name = "pyOCD", cmd = "B/pyocd load -W -t stm32f411ce -u SERIAL build/fw.elf"},
  {name = "STM32CubeProgrammer", cmd = "B/STM32_Programmer_CLI -c port=SWD sn=SERIAL -w build/fw.elf -v -rst"},
  {name = "iceprog", cmd = "B/iceprog build/top.bin"},
  {name = "ecpprog", cmd = "B/ecpprog build/top.bit"},
  {name = "pgrcmd", cmd = "B/pgrcmd -infile impl/top.xcf"},
  {name = "avrdude", cmd = "B/avrdude -p ATmega328P -c arduino -P /dev/ttyACM0 -D -U flash:w:fw.hex:i"},
  {name = "bossac", cmd = "B/bossac -a -p /dev/ttyACM0 -e -w -v -R -o 0x2000 fw.bin"},
  {name = "teensy", cmd = "B/teensy_loader_cli --mcu=TEENSY41 -w -v fw.hex"},
  {name = "mspdebug", cmd = "B/mspdebug ezfet 'prog fw.elf' 'verify fw.elf' reset"},
  {name = "make", cmd = "make flash"},
  {name = "plain", cmd = "B/plain"},
  {name = "idf.py", cmd = "B/idf.py flash"},
}})
"""
END = "go:a;go:b;buildwait;progressdump;scandump"


def setup(t):
    """The project (proj/), the stand-ins' folder (bin/, outside the project:
    a problem placed at the program's name is at no file of it), a home, the
    folder the samples' holds wait on."""
    for d in ("proj", "bin", "home", "hold"):
        os.makedirs(t.path(d), exist_ok=True)
    t.init(INIT.replace("B/", t.path("bin") + "/"))
    t.env["HOME"] = t.path("home")
    t.env["REPLAY_HOLD"] = t.path("hold")


def standin(t, program, sample):
    """PROGRAM in bin/, replaying SAMPLE (a path)."""
    t.write("bin/" + program, '#!/bin/sh\nexec sh "%s/replay.sh" "%s"\n' % (t.here, sample), 0o755)


def go(t, script):
    """go:NAME in a script: the sample let go on past its "@hold NAME"."""
    return re.sub(r"go:([a-z]*)", lambda m: "lua:io.open('%s/%s','w'):close()" % (t.path("hold"), m.group(1)), script)


def unhold(t):
    for f in glob.glob(t.path("hold", "*")):
        os.remove(f)


def test_idf_py_fast_reflash(t):
    # idf.py flash on ESP-IDF 6.1 (esptool v5.6's fast reflash): ninja's
    # steps, then the files already in the flash verified, not written, and
    # the app's changed sectors each written apart: what was written in all.
    setup(t)
    t.check(
        "idf.py flash, fast reflash: the sectors written",
        flash(t, "idf.py", "idf.py", "idf-flash-diff", END),
        """button: ▶ idf.py · Flashed 44 KB in N s, verified | row: done · Flashed 44 KB in N s, verified
problems: 0""",
    )


def flash(t, task, program, sample, script, width=3000, timed=False):
    """The task run, PROGRAM being the stand-in writing SAMPLE; SCRIPT is what
    is done meanwhile. What the script printed, a line each; the time a run
    took (the time its lines came over, where the tool does not say it) as
    N, unless timed (the tool's own count shown)."""
    unhold(t)
    standin(t, program, "%s/progress/%s.txt" % (t.here, sample))
    lines = t.once("workdir:%s;frame;buildrun:%s;%s" % (t.path("proj"), task, go(t, script)), size="%dx700" % width)
    lines = [l.replace(t.dir, "~") for l in lines]
    if not timed:
        lines = [re.sub(r" in [0-9.]+ (?:µs|ms|s)", " in N s", l) for l in lines]
    return "\n".join(lines)


def test_esptool_v5(t):
    # esptool v5: its bar redrawn in place, no newline after it while it is
    # being written; then what it came to (its own time for the writing). Its
    # third file (ESP-IDF's app, after the bootloader and the partition table,
    # each written and verified): Program under way again, with that file's
    # bytes; the summary the three files'.
    setup(t)
    t.check(
        "esptool v5: the bar being redrawn, a later file's, then the summary",
        flash(t, "esptool", "esptool", "esptool5", "progresswait:Program 38%;progressdump;" + END, timed=True),
        """button: ■ Program 38% 32.0/82.8 KB | row: Program 38% 32.0/82.8 KB
button: ▶ esptool · Flashed 170.5 KB in 8.8 s, verified | row: done · Flashed 170.5 KB in 8.8 s, verified
problems: 0""",
    )


def test_esptool_v5_on_a_pipe(t):
    # esptool v5 on a pipe (as blit runs it): a line for each step of the bar.
    setup(t)
    t.check(
        "esptool v5 on a pipe: the same",
        flash(t, "esptool", "esptool", "esptool5-pipe", "progresswait:Program 38%;progressdump;" + END, timed=True),
        """button: ■ Program 38% 32.0/82.8 KB | row: Program 38% 32.0/82.8 KB
button: ▶ esptool · Flashed 170.5 KB in 8.8 s, verified | row: done · Flashed 170.5 KB in 8.8 s, verified
problems: 0""",
    )


def test_a_narrow_window(t):
    # A window too narrow for the whole summary on the Run button (a third of
    # it at most): without its time, else its words before it; the row keeps
    # it whole.
    setup(t)
    t.check(
        "a narrow window: the summary's words before its time",
        flash(t, "esptool", "esptool", "esptool5-pipe", END, width=1600),
        """button: ▶ esptool · Flashed 170.5 KB | row: done · Flashed 170.5 KB in N s, verified
problems: 0""",
    )
    t.check(
        "a narrow window: the summary without its time",
        flash(t, "openFPGALoader", "openFPGALoader", "ofl-flash", END, width=1800),
        """button: ▶ openFPGALoader · Flashed, verified | row: done · Flashed in N s, verified
problems: 0""",
    )


def test_stopped_mid_write(t):
    # Stopped mid-write (the app, its third file): not "Flashed" with what the
    # first two wrote, but where it stopped.
    setup(t)
    t.check(
        "esptool stopped mid-write: where it stopped",
        flash(t, "esptool", "esptool", "esptool5-pipe", "progresswait:Program 38%;command:Stop the build;buildwait;progressdump"),
        "button: ▶ esptool · stopped in Program at 38% | row: stopped in Program at 38%",
    )


def test_esptool_v4(t):
    # esptool v4: "Writing at 0x00010000... (50 %)" after a \r, no newline.
    setup(t)
    t.check(
        "esptool v4: the percent, then the summary",
        flash(t, "esptool", "esptool", "esptool4", "progresswait:Program 50%;progressdump;" + END, timed=True),
        """button: ■ Program 50% | row: Program 50%
button: ▶ esptool · Flashed 40.2 KB in 1.8 s, verified | row: done · Flashed 40.2 KB in 1.8 s, verified
problems: 0""",
    )


def test_openocd(t):
    # OpenOCD's program, as it really printed it on the owner's H743: its
    # stages (it prints no percent), and the time the run took (0.12.0's
    # program says neither the bytes written nor its own time); its
    # "Warn : Adding extra erase range" not a problem.
    setup(t)
    t.check(
        "OpenOCD: program, verify, the summary",
        flash(t, "openocd", "openocd", "openocd", "progresswait:Program;progressdump;go:a;progresswait:Verify;progressdump;" + END),
        """button: ■ Program | row: Program
button: ■ Verify | row: Program ✓ · Verify
button: ▶ openocd · Flashed in N s, verified | row: done · Flashed in N s, verified
problems: 0""",
    )


def test_espressifs_openocd(t):
    # Espressif's OpenOCD, program_esp for each of ESP-IDF's files: the app
    # written (the other two already there), then verified, the tool's own
    # time; all three already there: unchanged, nothing written.
    setup(t)
    t.check(
        "Espressif's OpenOCD: one file of three written, verified",
        flash(t, "openocd", "openocd", "openocd-esp32", "progresswait:Program;progressdump;" + END, timed=True),
        """button: ■ Program | row: Program
button: ▶ openocd · Flashed in 2.31 s, verified | row: done · Flashed in 2.31 s, verified
problems: 0""",
    )
    t.check(
        "Espressif's OpenOCD: all already there",
        flash(t, "openocd", "openocd", "openocd-esp32-same", END),
        """button: ▶ openocd · Unchanged, verified | row: done · Unchanged, verified
problems: 0""",
    )


def test_probe_rs_wipes_its_bars(t):
    # Finished before its last bars were drawn: that it says so is enough for
    # what it did, and that it verified, where its command asks for it.
    setup(t)
    t.init(INIT.replace("B/", t.path("bin") + "/").replace("--base-address 0x08000000 app.bin", "--base-address 0x08000000 --verify app.bin"))
    for sample, want in (("probe-rs-wiped", "Flashed 2 KB in 2.06 s, verified"), ("probe-rs-no-bars", "Flashed in 2.06 s, verified")):
        t.check(sample, flash(t, "probe-rs", "probe-rs", sample, END, timed=True), "button: ▶ probe-rs · %s | row: done · %s\nproblems: 0" % (want, want))


def test_probe_rs(t):
    # probe-rs (the H743's, captured): three bars drawn again and again in
    # place (moved up to, cleared, written, wrapping), read from the rows the
    # terminal shows: an idle one not under way, a done one staying done.
    setup(t)
    t.check(
        "probe-rs: its bars, then the summary",
        flash(t, "probe-rs", "probe-rs", "probe-rs", "progresswait:Program 0%;progressdump;" + END, timed=True),
        """button: ■ Program 0% | row: Erase ✓ · Program 0%
button: ▶ probe-rs · Flashed 1 KB in 2.07 s, verified | row: done · Flashed 1 KB in 2.07 s, verified
problems: 0""",
    )


def test_j_link(t):
    # J-Link Commander: its stages done, the bytes and its time.
    setup(t)
    t.check(
        "J-Link: the summary",
        flash(t, "J-Link", "JLinkExe", "jlink", END, timed=True),
        """button: ▶ J-Link · Flashed 128 KB in 3.94 s, verified | row: done · Flashed 128 KB in 3.94 s, verified
problems: 0""",
    )


def test_openfpgaloader(t):
    # openFPGALoader into SRAM, and into flash (the bridge loaded first) with
    # --verify.
    setup(t)
    t.check(
        "openFPGALoader: into SRAM",
        flash(t, "openFPGALoader", "openFPGALoader", "ofl-sram", "progresswait:Load 32%;progressdump;" + END),
        """button: ■ Load 32% | row: Load 32%
button: ▶ openFPGALoader · Loaded into SRAM in N s | row: done · Loaded into SRAM in N s
problems: 0""",
    )
    t.check(
        "openFPGALoader on a pipe: into SRAM",
        flash(t, "openFPGALoader", "openFPGALoader", "ofl-sram-pipe", "progresswait:Load 32%;progressdump;" + END),
        """button: ■ Load 32% | row: Load 32%
button: ▶ openFPGALoader · Loaded into SRAM in N s | row: done · Loaded into SRAM in N s
problems: 0""",
    )
    # (Its output held until it ends, its lines all at once: the run's own
    # time, from when it started, not "in 0 s" from its lines.)
    got = flash(t, "openFPGALoader", "openFPGALoader", "ofl-sram-once", "buildwait;progressdump", timed=True)
    t.check("openFPGALoader on a pipe, its lines all at once: the run's time", ("in 0 " in got, re.sub(r"in [0-9.]+ (?:µs|ms|s)", "in N s", got)),
            (False, "button: ▶ openFPGALoader · Loaded into SRAM in N s | row: done · Loaded into SRAM in N s"))
    t.check(
        "openFPGALoader: into flash, verified",
        flash(t, "openFPGALoader", "openFPGALoader", "ofl-flash", "progresswait:Program 38%;progressdump;" + END),
        """button: ■ Program 38% | row: Load ✓ · Erase ✓ · Program 38%
button: ▶ openFPGALoader · Flashed in N s, verified | row: done · Flashed in N s, verified
problems: 0""",
    )
    t.check(
        "openFPGALoader on a pipe: into flash, verified",
        flash(t, "openFPGALoader", "openFPGALoader", "ofl-flash-pipe", "progresswait:Program 38%;progressdump;" + END),
        """button: ■ Program 38% | row: Load ✓ · Erase ✓ · Program 38%
button: ▶ openFPGALoader · Flashed in N s, verified | row: done · Flashed in N s, verified
problems: 0""",
    )


def test_picotool(t):
    # picotool (its real output, on a pipe and on a terminal): with -f, the
    # board rebooted into BOOTSEL first; "Loading into Flash: [====   ]  52%\r",
    # the next drawn over it; "Verifying Flash:", then "  OK".
    setup(t)
    t.check(
        "picotool -f: the reboot into BOOTSEL, the bar, then the summary",
        flash(t, "picotool -f", "picotool", "picotool", "progresswait:Program 52%;progressdump;" + END),
        """button: ■ Program 52% | row: Reboot ✓ · Program 52%
button: ▶ picotool -f · Flashed in N s, verified | row: done · Flashed in N s, verified
problems: 0""",
    )
    t.check(
        "picotool on a terminal, a board in BOOTSEL: the bar, then the summary",
        flash(t, "picotool", "picotool", "picotool-pty", "progresswait:Program 52%;progressdump;" + END),
        """button: ■ Program 52% | row: Program 52%
button: ▶ picotool · Flashed in N s, verified | row: done · Flashed in N s, verified
problems: 0""",
    )


def test_the_uf2_copy(t):
    # blit's own copy of a .uf2 to a boot ROM's volume: the bytes for the
    # flash as it goes, then the board restarting, the summary.
    setup(t)
    t.check(
        "the UF2 copy: its bytes, then the summary",
        flash(t, "UF2", "uf2copy", "uf2", "progresswait:Program 52%;progressdump;go:a;progresswait:Restart;go:b;buildwait;progressdump;scandump"),
        """button: ■ Program 52% 16.0/30.8 KB | row: Program 52% 16.0/30.8 KB
button: ▶ UF2 · Flashed 30.8 KB in N s | row: done · Flashed 30.8 KB in N s
problems: 0""",
    )
    t.check(
        "the UF2 copy, the board not restarting",
        flash(t, "UF2", "uf2copy", "uf2-fail", END),
        """button: ▶ UF2 · 1 error · stopped in Restart | row: failed: exited with code 1 · stopped in Restart
problems: 1
E uf2:1 /Volumes/RPI-RP2 is still there 10 s after the copy: the board did not take the image""",
    )


def test_dfu_util(t):
    # dfu-util (written from its source): Erase, then Download, its bytes.
    setup(t)
    t.check(
        "dfu-util: erase, download, the summary",
        flash(t, "dfu-util", "dfu-util", "dfu-util", "progresswait:Program 50%;progressdump;" + END),
        """button: ■ Program 50% 20.1 KB | row: Erase ✓ · Program 50% 20.1 KB
button: ▶ dfu-util · Flashed 40.2 KB in N s | row: done · Flashed 40.2 KB in N s
problems: 0""",
    )


def test_the_boot_loaders_tools(t):
    # avrdude, bossac, teensy_loader_cli and mspdebug (each written from its source).
    setup(t)
    t.check(
        "avrdude: written, read back, the summary",
        flash(t, "avrdude", "avrdude", "avrdude", "progresswait:Program 52%;progressdump;" + END),
        """button: ■ Program 52% | row: Program 52%
button: ▶ avrdude · Flashed 924 B in N s, verified | row: done · Flashed 924 B in N s, verified
problems: 0""",
    )
    t.check(
        "bossac: erase, write, verify",
        flash(t, "bossac", "bossac", "bossac", "progresswait:Program 36%;progressdump;" + END),
        """button: ■ Program 36% | row: Erase ✓ · Program 36%
button: ▶ bossac · Flashed 11.1 KB in N s, verified | row: done · Flashed 11.1 KB in N s, verified
problems: 0""",
    )
    t.check(
        "a Teensy waits for its button",
        flash(t, "teensy", "teensy_loader_cli", "teensy", "progresswait:Press the button;progressdump;" + END),
        """button: ■ Press the button | row: Press the button
button: ▶ teensy · Flashed in N s | row: done · Flashed in N s
problems: 0""",
    )
    t.check(
        "mspdebug: the bytes it says",
        flash(t, "mspdebug", "mspdebug", "mspdebug", "progresswait:Program;progressdump;" + END),
        """button: ■ Program | row: Erase ✓ · Program
button: ▶ mspdebug · Flashed 1.3 KB in N s | row: done · Flashed 1.3 KB in N s
problems: 0""",
    )
    for program, code, said in (
        ("avrdude", 1, "unable to open port /dev/ttyACM0 for programmer arduino"),
        ("bossac", 1, "No device found on /dev/ttyACM0"),
        ("mspdebug", 255, "No unused FET found."),
    ):
        t.check(
            program + " with no board",
            flash(t, program, program, program + "-fail", END),
            "button: ▶ %s · 1 error | row: failed: exited with code %d\nproblems: 1\nE %s:1 %s" % (program, code, program, said),
        )


def test_pyocd(t):
    # pyOCD on a terminal, as it really printed it on the owner's H743: its
    # coloured log lines, a bar for each stage (at 100% at once, for an
    # image this small), the summary's bytes programmed.
    setup(t)
    t.check(
        "pyOCD: erase, program, the summary",
        flash(t, "pyOCD", "pyocd", "pyocd", "progresswait:Program;progressdump;" + END),
        """button: ■ Program | row: Erase ✓ · Program
button: ▶ pyOCD · Flashed 1 KB in N s | row: done · Flashed 1 KB in N s
problems: 0""",
    )


def test_stm32cubeprogrammer(t):
    # STM32CubeProgrammer (only the lines others' code reads it by).
    setup(t)
    t.check(
        "STM32CubeProgrammer: downloaded, verified",
        flash(t, "STM32CubeProgrammer", "STM32_Programmer_CLI", "stm32cube", "progresswait:Program;go:a;" + END),
        """button: ▶ STM32CubeProgrammer · Flashed in N s, verified | row: done · Flashed in N s, verified
problems: 0""",
    )


def test_iceprog(t):
    # iceprog (written from its source): the flash erased, written and read
    # back, its percent; into SRAM, CDONE high.
    setup(t)
    t.check(
        "iceprog: the flash written, verified",
        flash(t, "iceprog", "iceprog", "iceprog", "progresswait:Program 49%;progressdump;" + END),
        """button: ■ Program 49% | row: Erase ✓ · Program 49%
button: ▶ iceprog · Flashed 31.5 KB in N s, verified | row: done · Flashed 31.5 KB in N s, verified
problems: 0""",
    )
    t.check(
        "iceprog -S: into SRAM",
        flash(t, "iceprog", "iceprog", "iceprog-sram", "progresswait:Load;progressdump;" + END),
        """button: ■ Load | row: Load
button: ▶ iceprog · Loaded into SRAM in N s | row: done · Loaded into SRAM in N s
problems: 0""",
    )


def test_ecpprog(t):
    # ecpprog on a terminal (written from its source): its counts of bytes;
    # into SRAM, the status register's DONE bit.
    setup(t)
    t.check(
        "ecpprog: the flash written, verified",
        flash(t, "ecpprog", "ecpprog", "ecpprog", "progresswait:Program 50%;progressdump;" + END),
        """button: ■ Program 50% 96.0/192.0 KB | row: Erase ✓ · Program 50% 96.0/192.0 KB
button: ▶ ecpprog · Flashed 192 KB in N s, verified | row: done · Flashed 192 KB in N s, verified
problems: 0""",
    )
    t.check(
        "ecpprog -S: into SRAM, DONE set",
        flash(t, "ecpprog", "ecpprog", "ecpprog-sram", "progresswait:Load;progressdump;" + END),
        """button: ■ Load | row: Load
button: ▶ ecpprog · Loaded into SRAM in N s | row: done · Loaded into SRAM in N s
problems: 0""",
    )
    t.check(
        "ecpprog -S: DONE not set (ecpprog itself ends with 0)",
        flash(t, "ecpprog", "ecpprog", "ecpprog-sram-fail", END),
        """button: ▶ ecpprog · 1 error · stopped in Load | row: done · stopped in Load
problems: 1
E ecpprog:1 ECP5 Status Register: 0x00202000 (DONE is not set)""",
    )


def test_failures(t):
    # Failures: the tool's own words, a problem at the program (not a file).
    setup(t)
    t.check(
        "OpenOCD with no probe",
        flash(t, "openocd", "openocd", "openocd-fail", END),
        """button: ▶ openocd · 1 error | row: failed: exited with code 1
problems: 1
E openocd:1 OpenOCD init failed: open failed""",
    )
    t.check(
        "OpenOCD, the probe asked for not there (another plugged in)",
        flash(t, "openocd", "openocd", "openocd-serial-fail", END),
        """button: ▶ openocd · 1 error | row: failed: exited with code 1
problems: 1
E openocd:1 OpenOCD init failed: open failed""",
    )
    t.check(
        "Espressif's OpenOCD with no ESP32-S3",
        flash(t, "openocd", "openocd", "openocd-esp32-fail", END),
        """button: ▶ openocd · 1 error | row: failed: exited with code 1
problems: 1
E openocd:1 OpenOCD init failed: esp_usb_jtag: could not find or open device!""",
    )
    t.check(
        "esptool with no board",
        flash(t, "esptool", "esptool", "esptool-fail", END),
        """button: ▶ esptool · 1 error | row: failed: exited with code 2
problems: 1
E esptool:1 Could not open /dev/cu.nothere, the port is busy or doesn't exist.""",
    )
    t.check(
        "probe-rs with no probe (its command says whose the bare Error: is)",
        flash(t, "probe-rs", "probe-rs", "probe-rs-fail", END),
        """button: ▶ probe-rs · 1 error | row: failed: exited with code 1
problems: 1
E probe-rs:1 No connected probes were found.""",
    )
    t.check(
        "probe-rs over bad wires: its first words with the cause, all of them its notes",
        flash(t, "probe-rs", "probe-rs", "probe-rs-link", END),
        """button: ▶ probe-rs · 1 error | row: failed: exited with code 1
problems: 1
E probe-rs:1 An error with the flashing procedure has occurred: Command failed with status SwdApFault.
  note Failed to erase flash sector at address 0x08000000.
  note Failed to read the core status.
  note An ARM specific error occurred.
  note The debug probe encountered an error.
  note An error which is specific to the debug probe in use occurred.
  note Command failed with status SwdApFault.""",
    )
    t.check(
        "probe-rs with one cause",
        flash(t, "probe-rs", "probe-rs", "probe-rs-verify-fail", END),
        """button: ▶ probe-rs · 1 error | row: failed: exited with code 1
problems: 1
E probe-rs:1 An error with the flashing procedure has occurred: Flash content verification failed.""",
    )
    t.check(
        "J-Link failing to write",
        flash(t, "J-Link", "JLinkExe", "jlink-fail", END),
        """button: ▶ J-Link · 1 error | row: failed: exited with code 1
problems: 1
E JLinkExe:1 Writing target memory failed.""",
    )
    t.check(
        "openFPGALoader with no board",
        flash(t, "openFPGALoader", "openFPGALoader", "ofl-fail", END),
        """button: ▶ openFPGALoader · 1 error | row: failed: exited with code 1
problems: 1
E openFPGALoader:1 JTAG init failed with: unable to open ftdi device""",
    )
    t.check(
        "picotool with no board in BOOTSEL: the board it saw, and its advice, a note",
        flash(t, "picotool", "picotool", "picotool-fail", END),
        """button: ▶ picotool · 1 error | row: failed: exited with code 249
problems: 1
E picotool:1 No accessible RP-series devices in BOOTSEL mode were found.
  note RP2040 device at bus 1, address 2 appears to have a USB serial connection, so consider -f (or -F) to force reboot in order to run the command.""",
    )
    t.check(
        "picotool -f with no such file (after rebooting the board)",
        flash(t, "picotool -f", "picotool", "picotool-nofile", END),
        """button: ▶ picotool -f · 1 error · stopped in Reboot | row: failed: exited with code 252 · stopped in Reboot
problems: 1
E picotool:1 Could not open '/nonexistent.uf2'""",
    )
    held = t.write("held.txt", "No accessible RP-series devices in BOOTSEL mode were found with serial number\nE0C9125B0D9B.\n@exit 249\n")
    standin(t, "picotool", held)
    t.check(
        "picotool's words wrapped at 80 columns: one problem",
        "\n".join(t.once("workdir:%s;frame;buildrun:picotool;buildwait;scandump" % t.path("proj"), size="3000x700")),
        """problems: 1
E picotool:1 No accessible RP-series devices in BOOTSEL mode were found with serial number E0C9125B0D9B.""",
    )
    t.check(
        "dfu-util with no DFU device (its warnings no problem)",
        flash(t, "dfu-util", "dfu-util", "dfu-util-fail", END),
        """button: ▶ dfu-util · 1 error | row: failed: exited with code 74
problems: 1
E dfu-util:1 No DFU capable USB device available""",
    )
    # An STM32's boot ROM, told to leave, gone to run what was written before
    # dfu-util's last get_status, which dfu-util says is an error, exiting 74:
    # flashed, no problem.
    t.check(
        "dfu-util's leave, the board gone before its last question: flashed",
        flash(t, "dfu-util", "dfu-util", "dfu-util-leave", END),
        """button: ▶ dfu-util · Flashed 792 B in N s | row: done · Flashed 792 B in N s
problems: 0""",
    )
    t.check(
        "pyOCD with no probe",
        flash(t, "pyOCD", "pyocd", "pyocd-fail", END),
        """button: ▶ pyOCD · 1 error | row: failed: exited with code 1
problems: 1
E pyocd:1 No connected debug probe matches unique ID '0670FF485550755187121723'""",
    )
    t.check(
        "pyOCD, an ST-LINK V2's serial number as probe-rs writes it",
        flash(t, "pyOCD", "pyocd", "pyocd-serial-fail", END),
        """button: ▶ pyOCD · 1 error | row: failed: exited with code 1
problems: 1
E pyocd:1 No connected debug probe matches unique ID '6068C3BF286068C3BF286068C3BF28'""",
    )
    t.check(
        "STM32CubeProgrammer with no probe",
        flash(t, "STM32CubeProgrammer", "STM32_Programmer_CLI", "stm32cube-fail", END),
        """button: ▶ STM32CubeProgrammer · 1 error | row: failed: exited with code 1
problems: 1
E STM32_Programmer_CLI:1 No debug probe detected""",
    )
    t.check(
        "iceprog with no such chip (its real output)",
        flash(t, "iceprog", "iceprog", "iceprog-fail", END),
        """button: ▶ iceprog · 1 error | row: failed: exited with code 2
problems: 1
E iceprog:1 Can't find iCE FTDI USB device (device string s:0x0403:0x6010:NOSUCHSERIAL).""",
    )
    t.check(
        "pgrcmd with no cable: its return code in words",
        flash(t, "pgrcmd", "pgrcmd", "pgrcmd-fail", END),
        """button: ▶ pgrcmd · 1 error | row: failed: exited with code 251
problems: 1
E pgrcmd:1 cable not detected (return code -5)""",
    )


def test_vivados_hardware_manager(t):
    # Vivado's hardware manager: its steps (no percent), the load done when the
    # DONE pin is high; a failure the ERROR line's message, without its id.
    setup(t)
    t.check(
        "Vivado: connecting, loading, the summary",
        flash(t, "Vivado", "vivado", "vivado", "progresswait:Load;progressdump;" + END),
        """button: ■ Load | row: Connect ✓ · Load
button: ▶ Vivado · Loaded into SRAM in N s | row: done · Loaded into SRAM in N s
problems: 0""",
    )
    t.check(
        "Vivado with no bitstream",
        flash(t, "Vivado", "vivado", "vivado-fail", END),
        """button: ▶ Vivado · 1 error · stopped in Load | row: failed: exited with code 1 · stopped in Load
problems: 1
E vivado:1 File missing.bit not found. Check file name and file permissions.""",
    )
    t.check(
        "Vivado with no board on the cable asked for",
        flash(t, "Vivado", "vivado", "vivado-notarget", END),
        """button: ▶ Vivado · 1 error · stopped in Connect | row: failed: exited with code 1 · stopped in Connect
problems: 1
E vivado:1 No matching targets found on connected servers: localhost""",
    )


def test_vivados_build_phases(t):
    # Vivado building a bitstream: each command a stage (Synth, Opt, Place,
    # Route, Bitstream), its percent from the step or phase under way, the
    # step's name on the task's row; the stages done before it.
    setup(t)
    t.check(
        "Vivado's build: synthesis's step, then place's and route's phases",
        flash(t, "Vivado build", "vivado", "vivado-build", "progresswait:Synth 15%;progressdump;go:a;progresswait:Place 20%;progressdump;go:b;progresswait:Route 30%;progressdump;go:c;buildwait;progressdump"),
        """button: ■ Synth 15% | row: Synth 15% (Applying 'set_property' XDC Constraints)
button: ■ Place 20% | row: Synth ✓ · Opt ✓ · Place 20% (Global Placement)
button: ■ Route 30% | row: Synth ✓ · Opt ✓ · Place ✓ · Route 30% (Rip-up And Reroute)
button: ▶ Vivado build | row: done""",
    )


WARM_INIT = """blit.opt.lsp.enabled = false
blit.opt.git.enabled = false
blit.build.add("Bit", {detect = function() return true end, tasks = {
  {name = "Vivado build", cmd = "vivado -mode batch -nojournal -source build.tcl", default = true},
}})
"""


def warm(t, script, build, setting=""):
    """A project whose build.tcl is BUILD (fake-vivado.py prints a script's
    lines as the build's log), a vivado on the PATH that is the stand-in,
    SCRIPT run; what it printed, and the vivado runs there were."""
    for d in ("w", "wbin", "home"):
        os.makedirs(t.path(d), exist_ok=True)
    t.write("wbin/vivado", '#!/bin/sh\nexec python3 "%s/fake-vivado.py" "$@"\n' % t.here, 0o755)
    t.write("w/build.tcl", build)
    t.init(WARM_INIT + setting)
    runs = t.path("runs.txt")
    if os.path.exists(runs):
        os.remove(runs)
    env = {"HOME": t.path("home"), "PATH": t.path("wbin") + ":" + os.environ.get("PATH", ""), "FAKE_VIVADO_RUNS": runs}
    lines = t.once("workdir:%s;frame;%s" % (t.path("w"), script), size="3000x700", env=env)
    got = [re.sub(r" in [0-9.]+ (?:µs|ms|s)", " in N s", l.replace(t.dir, "~")) for l in lines if not l.startswith("[")]
    return got, open(runs).read().split() if os.path.exists(runs) else []


def test_vivado_build_in_the_warm_session(t):
    # A task's `vivado -mode batch -source build.tcl` with Vivado's Tcl
    # console running: the build sourced in that session (the stand-in on
    # the task's PATH hands it over), its log in the task's terminal as it
    # comes, its phases as a batch run's; a failure in it fails the task.
    # With fpga.warm_build "never", a fresh vivado.
    sample = open(os.path.join(t.here, "progress", "vivado-build.txt")).read()
    # (tclwait for the console's Vivado's banner: with nothing sent yet,
    # tclwait alone waits for nothing, and the task's fresh vivado could
    # start before the console's had.)
    console = "command:Open the Tcl console…;frame;text:Vivado;key:Return;frame;tclwait:v2025.1 (64-bit);"
    got, runs = warm(t, console + "buildrun:Vivado build;buildwait;progressdump;builddump:text;tcldump", sample)
    t.check("one vivado, the console's", runs, ["tcl"])
    t.check("the task's row: the build's stages done", next((l for l in got if l.startswith("button:")), ""), "button: ▶ Vivado build | row: done")
    text = next((l for l in got if "write_bitstream completed successfully" in l), "")
    t.check("the log in the task's terminal, said to be the session's", "building in the Tcl console's Vivado session" in text, True)
    t.check("said in the console", any("(a task's build: source build.tcl in ~/w" in l and "(the build ended)" in l for l in got), True)
    got, runs = warm(t, console + "buildrun:Vivado build;buildwait;progressdump", "Command: synth_design -top top\nStart RTL Component Statistics\nerror [Synth 8-439] module 'foo' not found\n")
    t.check("an error in the session's build: the task failed, the error one of its problems", got, ["button: ▶ Vivado build · 1 error · stopped in Synth at 0% | row: failed: exited with code 1 · stopped in Synth at 0%"])
    got, runs = warm(t, console + "buildrun:Vivado build;buildwait;builddump:text", sample, 'blit.opt.fpga.warm_build = "never"\n')
    t.check("fpga.warm_build never: a fresh vivado", runs, ["tcl", "batch"])
    got, runs = warm(t, "buildrun:Vivado build;buildwait;builddump:text", sample)
    t.check("no console running: a fresh vivado (auto)", runs, ["batch"])
    # The session ended while the build in it says nothing: nothing more can
    # come of it, so its task has failed, and does not wait on.
    got, runs = warm(t, console + "buildrun:Vivado build;progresswait:Synth;command:End the Tcl session;buildwait;progressdump", "Command: synth_design -top top\nsilent 90\n")
    t.check("the session ended under a build: the task failed", got[-1:], ["button: ▶ Vivado build · failed (exit 1) · stopped in Synth | row: failed: exited with code 1 · stopped in Synth"])


def test_a_vivado_command_interrupted(t):
    # Ctrl+C in the Tcl console: the command that runs ends in its error and
    # the session stays, with what it has open: the next command goes to the
    # same Vivado. The same where the program gives up the whole line it was
    # reading, for a session on another machine, and for a task's build in
    # the session (its task fails). With nothing running, nothing is sent.
    for d in ("w", "wbin", "home"):
        os.makedirs(t.path(d), exist_ok=True)
    t.write("wbin/vivado", '#!/bin/sh\nexec python3 "%s/fake-vivado.py" "$@"\n' % t.here, 0o755)
    t.write("w/route.tcl", "Phase 1 Build RT Design\nsilent 90\nrouted\n")
    t.write("w/next.tcl", "still here\n")
    t.init(WARM_INIT)
    runs = t.path("runs.txt")
    env = {"HOME": t.path("home"), "PATH": t.path("wbin") + ":" + os.environ.get("PATH", ""), "FAKE_VIVADO_RUNS": runs}
    far = {"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("home")}
    console = "command:Open the Tcl console…;frame;text:Vivado;key:Return;frame;tclsays:v2025.1 (64-bit);"
    source = 'text:eval [list source "%s"];key:Return;'
    for what, more, root, says in (
        ("here", {}, t.path("w"), "!ERROR: [Common 17-344] 'source' was cancelled"),
        ("the whole line given up", {"FAKE_VIVADO_CUT": "1"}, t.path("w"), "!interrupted"),
        ("on another machine", far, "ssh://box" + t.path("w"), "!ERROR: [Common 17-344] 'source' was cancelled"),
    ):
        if os.path.exists(runs):
            os.remove(runs)
        lines = t.once(
            "workdir:%s;%sframe;" % (root, "remotewait;" if more is far else "") + console + source % t.path("w/route.tcl") + "tclsays:Phase 1;key:ctrl+c;tclsays:(interrupted;frame;tcldump;tclwait;frame;"
            + source % t.path("w/next.tcl") + "tclwait:still here;frame;tcldump;key:ctrl+c;settle;toastdump",
            size="3000x700",
            env=dict(env, **more),
        )
        dumps = [l for l in lines if l.startswith("Vivado ")]
        last = dumps[-1] if dumps else ""
        t.check("interrupted, %s: said while it stops, then its error" % what, ("(interrupted: waiting for Vivado to stop the command)" in last, says in last, "routed" in last), (True, True, False))
        t.check("interrupted, %s: the session goes on, the prompt back" % what, (last.startswith("Vivado running"), "| still here |" in last, last.split(" | ")[-1]), (True, True, "> "))
        t.check("interrupted, %s: one Vivado all along, sent nothing at its prompt" % what, open(runs).read().split("\n")[:-1], ["tcl"])
        t.check("nothing running, %s: said" % what, any("The Tcl session is not running a command" in l for l in lines), True)
    got, ran = warm(
        t,
        console + "buildrun:Vivado build;progresswait:Synth;command:Interrupt the Tcl command;buildwait;progressdump;tcldump",
        "Command: synth_design -top top\nsilent 90\n",
    )
    t.check("a task's build interrupted: the task failed", any(l.startswith("button: ▶ Vivado build · 1 error") and "failed: exited with code 1" in l for l in got), True)
    t.check("and the session stays", any(l.startswith("Vivado running") and "(the build failed)" in l for l in got), True)


def test_vivado_writing_the_fpgas_flash(t):
    # Vivado writing the FPGA's flash: its SRAM loaded with Vivado's design for
    # it, the flash erased, written and read back (one step, as it prints
    # it), the FPGA booted from it; the time program_hw_cfgmem gives itself.
    setup(t)
    t.check(
        "Vivado: the FPGA's flash erased, written and verified",
        flash(t, "Vivado", "vivado", "vivado-flash", "progresswait:Program;progressdump;" + END, timed=True),
        """button: ■ Program | row: Connect ✓ · Load ✓ · Erase ✓ · Program
button: ▶ Vivado · Flashed in 54 s, verified | row: done · Flashed in 54 s, verified
problems: 0""",
    )
    t.check(
        "Vivado: the flash not what was written",
        flash(t, "Vivado", "vivado", "vivado-flash-verify", "progresswait:Verify;progressdump;" + END),
        """button: ■ Verify | row: Connect ✓ · Load ✓ · Verify
button: ▶ Vivado · 1 error · stopped in Verify | row: failed: exited with code 1 · stopped in Verify
problems: 1
E vivado:1 Flash Programming Unsuccessful: Byte 10 does not match (CF != FF) Verify that the selected flash part matches the actual flash device connected to the board.""",
    )
    t.check(
        "Vivado: told the wrong flash part",
        flash(t, "Vivado", "vivado", "vivado-flash-wrong", END),
        """button: ▶ Vivado · 1 error | row: failed: exited with code 1
problems: 1
E vivado:1 Flash Programming Unsuccessful. Part selected s25fl032p, but part mx25l3273f detected.""",
    )
    t.check(
        "Vivado: a flash part it has none of",
        flash(t, "Vivado", "vivado", "vivado-flash-nopart", END),
        """button: ▶ Vivado · 1 error | row: failed: exited with code 1
problems: 1
E vivado:1 Unrecognized config mem part - mx25l3233f-spi-x1_x2_x4. Please run get_cfgmem_parts and select a valid part or use the cfgmem GUI to assist in selecting a valid device.""",
    )


def test_the_real_openfpgaloader(t):
    # The real openFPGALoader, where it is installed, with no board plugged in
    # (skipped where it is not, or where one answers).
    ofl = t.tool("openFPGALoader")
    if subprocess.run([ofl, "--detect", "-b", "basys3"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0:
        t.skip("a board answers openFPGALoader on %s" % t.machine)
    setup(t)
    t.write("proj/top.bit", "")
    real = t.write(
        "real.lua",
        'blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.build.add("Flash", {detect = function() return true end, tasks = {{name = "Basys 3", cmd = "%s -b basys3 -f top.bit"}}})\n' % ofl,
    )
    t.check(
        "openFPGALoader itself, with no board",
        "\n".join(t.once("workdir:%s;frame;buildrun:Basys 3;buildwait;progressdump;scandump" % t.path("proj"), size="3000x700", env={"BLIT_INIT": real})),
        """button: ▶ Basys 3 · 1 error | row: failed: exited with code 1
problems: 1
E openFPGALoader:1 JTAG init failed with: unable to open ftdi device""",
    )


def test_a_tool_run_by_make(t):
    # A tool run by make, which echoes its command: whose output it is.
    setup(t)
    t.write("proj/Makefile", "flash:\n\t%s/probe-rs download --chip STM32F411RETx app.elf\n" % t.path("bin"))
    got = flash(t, "make", "probe-rs", "probe-rs-fail", END)
    got = "\n".join(l for l in (re.sub(r"^make: \*\*\*.*$", "", l) for l in got.split("\n")) if l)
    t.check(
        "make echoing probe-rs's command",
        got,
        """button: ▶ make · 1 error | row: failed: exited with code 2
problems: 1
E probe-rs:1 No connected probes were found.""",
    )


def fitted(t, task, program, sample, stage, width):
    """The task's row as shown, held at STAGE, in a Build tab WIDTH wide."""
    unhold(t)
    standin(t, program, "%s/progress/%s.txt" % (t.here, sample))
    wide = t.write("wide.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.panel.width = %s\n" % width)
    script = "workdir:%s;frame;buildpanel;buildrun:%s;progresswait:%s;builddump:shown;%s;buildwait" % (t.path("kinds"), task, stage, go(t, "go:a;go:b"))
    rows = []
    for l in t.once(script, size="3000x700", env={"BLIT_INIT": wide}):
        if l.startswith("FPGA: "):
            rows += [r for r in l.split(" | ") if r.startswith(task + ": ")]
    return "\n".join(rows)


def test_the_tasks_row_as_the_build_tab_fits_it(t):
    # The task's row as the Build tab fits it (panel.width), at the stage under
    # way: that stage and its percent stay, whatever the room. The stages done
    # are said more briefly first ("✓ 2"), then left out, then the kind of
    # work, then the stage's sizes. (A task of the folder's own, for its kind.)
    setup(t)
    B = t.path("bin")
    t.write(
        "kinds/.blit/tasks.json",
        """{ "tasks": [
  { "label": "FPGA", "command": "%s/openFPGALoader -b basys3 -f top.bit", "kind": "flash" },
  { "label": "ESP", "command": "%s/esptool --chip esp32s3 write-flash 0x10000 app.bin", "kind": "flash" } ] }
"""
        % (B, B),
    )
    t.check("room for it all: the stages done, then the one under way", fitted(t, "FPGA", "openFPGALoader", "ofl-flash", "Program 38%", 50), "FPGA: flash · Load ✓ · Erase ✓ · Program 38%")
    t.check("less: the stages done counted", fitted(t, "FPGA", "openFPGALoader", "ofl-flash", "Program 38%", 40), "FPGA: flash · ✓ 2 · Program 38%")
    t.check("the panel's own width: the stages done left out", fitted(t, "FPGA", "openFPGALoader", "ofl-flash", "Program 38%", 32), "FPGA: flash · Program 38%")
    t.check("narrower: the kind of work left out too", fitted(t, "FPGA", "openFPGALoader", "ofl-flash", "Program 38%", 20), "FPGA: Program 38%")
    t.check("the stage's sizes, where they fit", fitted(t, "ESP", "esptool", "esptool5", "Program 38%", 40), "ESP: flash · Program 38% 32.0/82.8 KB")
    t.check("the kind of work left out before them", fitted(t, "ESP", "esptool", "esptool5", "Program 38%", 32), "ESP: Program 38% 32.0/82.8 KB")
    t.check("and where they do not fit, its percent alone", fitted(t, "ESP", "esptool", "esptool5", "Program 38%", 24), "ESP: Program 38%")


def test_output_that_is_no_engines(t):
    # Output that is no engine's leaves the button and the row as they were.
    setup(t)
    plain = t.write("plain.txt", "Erasing the old build folder\nDone\nWriting at the end: 50%\nWrote 4096 bytes to a.bin\nverified 12 bytes in 1s\nOK\n")
    t.write("bin/plain", '#!/bin/sh\ncat "%s"\n' % plain, 0o755)
    t.check(
        "lines that are no engine's",
        "\n".join(t.once("workdir:%s;frame;buildrun:plain;buildwait;progressdump;scandump" % t.path("proj"), size="3000x700")),
        """button: ▶ plain | row: done
problems: 0""",
    )

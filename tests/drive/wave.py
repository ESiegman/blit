"""Waveforms: the timeline model and the VCD, FST and ILA CSV readers
(src/agentcore/timeline.hpp, src/agentcore/wave.hpp), through blit_timeline_test beside blit.
Real dumps from Icarus, Verilator, Yosys and pyvcd (tests/wave) are read
whole, in two pieces at every byte, a byte at a time and cut short,
settled where a piece ends and read on, followed on a thread as the file
grows and written again (and FSTs still being written said), and
checked against what their text says and against answers found by brute
force; Icarus's and Verilator's FST files against the VCD of the same run,
cut short and damaged at every byte; FST files written by libfst's own
writer against what was written; large dumps made up here (VCD, and FST
through libfst's writer) are read on a thread under a memory budget they
go over; Vivado's ILA captures of a Basys 3, as VCD and as CSV, read the
same, with their triggers and windows, probes in ASCII and with names
for their values read for what the CSV keeps of them (each against its
VCD), and CSV that is not one said;
times read from text put in a dump's unit.
"""

import fnmatch
import os
import re
import subprocess


def timeline_test(t):
    """blit_timeline_test, beside blit."""
    return os.path.join(os.path.dirname(t.binary), "blit_timeline_test")


def tl(t, *args):
    """What blit_timeline_test printed on its stdout (as $(...) took it), its last newline left off."""
    p = subprocess.run([timeline_test(t)] + list(args), stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    return p.returncode, p.stdout.rstrip("\n")


def test_the_model_and_readers(t):
    b = timeline_test(t)
    t.check("blit_timeline_test beside blit", os.access(b, os.X_OK), True)
    if not os.access(b, os.X_OK):
        return
    os.makedirs(t.path("scratch"))
    code, out = tl(t, "check", os.path.join(t.here, "wave"), "200", t.path("scratch"))
    t.check("check", out if code else "ok", "ok")


def test_the_analog_pyramid(t):
    # The analog rows' least and greatest over any stretch of changes (src/core/waveanalog.hpp), against brute force, as lanes grow.
    code, out = tl(t, "analog", "90")
    t.check("analog", out if code else "ok", "ok")


def test_read_in_parts(t):
    # A large VCD read in parts at once (src/agentcore/wave.cpp read_parts, made to cut
    # small dumps by BLIT_WAVE_PARTS): the same Wave as read in one, for the
    # real dumps and a made-up one with $dumpoff stretches, strings, events,
    # reals, x and z, times twice and notes; a budget met in a part.
    os.makedirs(t.path("parts"), exist_ok=True)
    code, out = tl(t, "parts", os.path.join(t.here, "wave"), t.path("parts"))
    t.check("parts", out if code == 0 else "failed (%d)" % code, "parts ok")


def test_the_lanes_sent(t):
    # A Wave as bytes and back (src/agentcore/wavewire.hpp: what blit's agent sends of
    # a dump it read where the dump is): the same Wave for every dump here,
    # and one cut short or damaged said, never a crash.
    os.makedirs(t.path("wire"), exist_ok=True)
    code, out = tl(t, "wire", os.path.join(t.here, "wave"), t.path("wire"))
    t.check("wire", out if code == 0 else "failed (%d)" % code, "wire ok")


def test_a_memory_budget(t):
    # Read as blit reads a file, on a thread: past timeline.max_mb it stops,
    # says so, and keeps what it read.
    over = "*error: the dump needs more memory than timeline.max_mb allows: read up to [0-9]* us*"  # (a shell case's pattern)
    code, out = tl(t, "gen", t.path("big.vcd"), "24")
    t.check("gen", code, 0)
    got = tl(t, "load", t.path("big.vcd"), "8")[1]
    t.check("over the budget", "stopped" if fnmatch.fnmatchcase(got, over) else got, "stopped")
    got = tl(t, "load", t.path("big.vcd"), "512")[1]
    ok = not ("error" in got or "note" in got) and got.startswith("vars 813 lanes 813 changes ")
    t.check("under the budget", "read" if ok else got, "read")
    code, out = tl(t, "genfst", t.path("big.fst"), "3")
    t.check("genfst", code, 0)
    got = tl(t, "load", t.path("big.fst"), "8")[1]
    t.check("an FST over the budget", "stopped" if fnmatch.fnmatchcase(got, over) else got, "stopped")
    got = tl(t, "load", t.path("big.fst"), "512")[1]
    ok = not ("error" in got or "note" in got) and got.startswith("vars 813 lanes 813 changes ")
    t.check("an FST under the budget", "read" if ok else got, "read")
    t.check("a file not there", tl(t, "load", t.path("none.vcd"))[1], "error: No such file or directory")


def test_the_setting(t):
    # The setting, as init.lua sets it and the settings screen shows it (one
    # below 16 MB is wrong, and the default stays).
    a = t.write("a.txt", "hello\n")
    for value, want in (
        ("512", "timeline.max_mb 512 init.lua:2 \u00b7 the memory a dump's waves may take: reading one stops there, and says how far it got"),
        ("8", "timeline.max_mb 2048 the memory a dump's waves may take: reading one stops there, and says how far it got"),
    ):
        t.init("blit.opt.lsp.enabled = false\nblit.opt.timeline.max_mb = %s\n" % value)
        out = [l for l in t.once("settingsopen:timeline.max_mb;frame;settingsdump", a, size="1200x800") if l.startswith("settings:")]
        got = re.sub(r"^settings: [0-9]* items, line: ", "", re.sub(r" +", " ", out[-1])) if out else ""
        t.check("timeline.max_mb = %s" % value, got, want)

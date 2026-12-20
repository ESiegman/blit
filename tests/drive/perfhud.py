"""The performance HUD (appperfhud.cpp, perfhud.hpp): "Performance HUD (on or
off)" and blit.opt.perf.hud turn it on, a box over the window's top right
with the frame times, each subsystem's share of a frame and the memory,
timed only while it is on; and the ring of the last commands run (and
chords pressed), which a crash report of blit's own carries.
"""

import glob
import os
import signal

import drive

QUIET = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
TOGGLE = "command:Performance HUD (on or off)"


def dumps(out):
    """Each perfdump: its first line, and its HUD's lines and commands kept."""
    got, cur = [], None
    for line in out:
        if line.startswith("hud "):
            cur = {"head": line, "lines": [], "cmds": []}
            got.append(cur)
        elif cur is not None and line.startswith("| "):
            cur["lines"].append(line[2:])
        elif cur is not None and line.startswith("cmd "):
            cur["cmds"].append(line[4:])
    return got


def box(head):
    """The HUD's box from a dump's first line: (x, y, w, h)."""
    words = head.split()
    xy, wh = words[words.index("box") + 1], words[words.index("box") + 2]
    x, y = (int(v) for v in xy.split(","))
    w, h = (int(v) for v in wh.split("x"))
    return x, y, w, h


def test_the_command_turns_it_on_and_off(t):
    t.init(QUIET)
    t.write("notes.txt", "hi\n")
    out = t.once("frame;perfdump;%s;frame;frame;frame;perfdump;%s;frame;perfdump" % (TOGGLE, TOGGLE), t.path("notes.txt"))
    d = dumps(out)
    t.check("three dumps", len(d), 3)
    if len(d) != 3:
        return
    t.check("off as it starts: nothing timed, no box", d[0]["head"].split(" frames")[0], "hud off timing off box 0,0 0x0")
    t.check("on: timing", d[1]["head"].split(" box")[0], "hud on timing on")
    x, y, w, h = box(d[1]["head"])
    t.check("its box, inside the window's top right", (w > 0, h > 0, x + w <= 1200 * 2, x > 0), (True, True, True, True))
    frames = int(d[1]["head"].split("frames ")[1])
    t.check("the frames since it came on, kept", frames >= 2, True)
    lines = d[1]["lines"]
    t.check("its heading: the frames a second, the display's budget", lines[0].startswith("Performance ") and " fps   budget " in lines[0] and lines[0].endswith(" Hz)"), True)
    t.check("the frame times", lines[1].startswith("frame  last ") and " avg " in lines[1] and " p99 " in lines[1] and " max " in lines[1], True)
    names = [l.split()[0] for l in lines if l.startswith("  ") and len(l.split()) >= 4]
    t.check("each subsystem's row", [n for n in ("input", "terminals", "language", "Lua", "files", "layout", "text", "glyphs", "GPU", "other") if n not in names], [])
    t.check("the memory: resident and its peak", any(l.startswith("memory  resident ") and " MB" in l and " peak " in l for l in lines), True)
    t.check("and the parts' sizes", any("glyph atlas" in l for l in lines) and any("terminals " in l and "pictures " in l for l in lines), True)
    t.check("the command kept in the ring", "Performance HUD (on or off)" in d[1]["cmds"], True)
    t.check("off again: no box, nothing timed", d[2]["head"].split(" frames")[0], "hud off timing off box 0,0 0x0")
    t.check("both runs kept, in order", [c for c in d[2]["cmds"] if c.startswith("Performance")], ["Performance HUD (on or off)"] * 2)


def test_the_option(t):
    t.init(QUIET + "blit.opt.perf.hud = true\n")
    t.write("notes.txt", "hi\n")
    d = dumps(t.once("frame;frame;perfdump;commands", t.path("notes.txt")))
    t.check("blit.opt.perf.hud = true: on from the start", d[0]["head"].split(" box")[0] if d else "", "hud on timing on")
    t.check("and drawn", box(d[0]["head"])[2] > 0 if d else False, True)


def test_listed_with_its_state_and_key(t):
    t.init(QUIET)
    out = t.once("commands")
    t.check("in the command search", any(l.split("\t")[0] == "Performance HUD (on or off)" for l in out), True)
    d = dumps(t.once("frame;leader:xh;frame;frame;perfdump"))
    t.check("the leader's \\ x h turns it on", d[0]["head"].split(" box")[0] if d else "", "hud on timing on")


def test_a_crash_report_has_the_last_commands(t):
    if t.sanitized:  # (AddressSanitizer catches the crash itself, before blit's own handler)
        t.skip("a sanitizer's build: the sanitizer handles the crash, not blit")
    cache = t.path("cache")
    os.makedirs(cache, exist_ok=True)
    t.init(QUIET + "blit.opt.crash.reports = true\n")
    t.write("notes.txt", "hi\n")
    t.env["BLIT_CACHE_DIR"] = cache
    b = t.blit(t.path("notes.txt"))
    try:
        b("frame;%s;frame;command:Show the keys;frame;key:Escape;crashnow:segv" % TOGGLE)
    except drive.Failed:
        pass
    b.proc.wait(timeout=30)
    t.check("it crashed", -b.proc.returncode if b.proc.returncode < 0 else b.proc.returncode, signal.SIGSEGV)
    raw = glob.glob(cache + "/crashes/blit-*.crash")
    t.check("its report written", len(raw), 1)
    if not raw:
        return
    with open(raw[0]) as f:
        text = f.read()
    cmds = [l.split(" ", 2)[2] for l in text.split("\n") if l.startswith("cmd ")]
    t.check("the commands run before it, oldest first", [c for c in cmds if c in ("Performance HUD (on or off)", "Show the keys")], ["Performance HUD (on or off)", "Show the keys"])
    t.check("and the chord pressed", "key Esc" in cmds, True)
    t.check("the last frame's time and the memory", ("\nframe_us " in text, "\nresident " in text, "\npeak " in text), (True, True, True))
    t.check("before the frames", text.find("\ncmd ") < text.find("\na 0x"), True)
    out = t.once("frame;toastclick;frame;settle", t.path("notes.txt"))
    txt = glob.glob(cache + "/crashes/*.txt")
    t.check("Open: the readable report", len(txt), 1)
    if txt:
        with open(txt[0]) as f:
            readable = f.read()
        part = readable.split("The last commands, oldest first:\n")[1].split("\n\n")[0] if "The last commands" in readable else ""
        t.check("its last commands, each with how long before", any(l.strip().endswith("s before  Show the keys") for l in part.split("\n")), True)
        t.check("its last frame and memory", "Its last frame took " in readable and "memory in use " in readable, True)

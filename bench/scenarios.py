#!/usr/bin/env python3
"""The benchmark scenarios, in one place.

Each scenario is a named, versioned way of running one benchmark: the
program and its arguments, its settings (an init.lua) and environment, and
which numbers in what it prints are its measures. bench/run.sh, bench/compare
and bench/nightly all run them from here. Change what a scenario does and
its version goes up, so that bench/nightly does not set new numbers against
old ones.

    bench/scenarios.py list
    bench/scenarios.py run [--build DIR] [--data DIR] NAME...

`run` prints what each scenario's program prints (one JSON line a result,
named by the scenario's label), as bench/run.sh writes it into its results.

In a scenario's arguments, {data} is the folder of test files, {build} the
build folder, {tmp} a scratch folder for the run, {root} the folder it is
run in (the source tree) and {size} the offscreen size. Its program is "blit", "launch" (blit_bench launch blit: a timed
process start), "null" (the same for blit_null, an SDL program that draws
nothing), "core" (blit_bench run, the text core with no window) or "size"
(nothing is run: the program itself is measured).

A measure is a dotted path into the program's JSON line ("frame_cpu_us.p50"),
"value:NAME" for the value of a core line named NAME, or "stderr:REGEX" for
the first group of the last match of REGEX in what the program said on
stderr.
"""
import os
import subprocess
import sys

SIZE = "2560x1600"

# Settings, as init.lua files; {build} is the build folder (for the test
# language server). Measure the defaults, except that no language server is
# started (a real one working in the background would be measured along
# with everything else), Vim's modes are off (the scenarios type, and typing
# must type), and the tab bar, line numbers and indent lines are off, so that
# a frame is the text view's alone and compares with earlier rounds.
INITS = {
    "bench": "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.tab_bar = false\n"
             "blit.opt.editor.line_numbers = false\nblit.opt.editor.indent_guides = false\n",
    "full": "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n",
    "modal": "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = true\nblit.opt.editor.tab_bar = false\n"
             "blit.opt.editor.line_numbers = false\nblit.opt.editor.indent_guides = false\n",
    "lsp": 'blit.opt.lsp.servers.fake = { command = { "{build}/blit_fakelsp", "--utf8" }, languages = { "cpp" } }\n'
           "blit.opt.editor.modal = false\n",
    "lsp-quiet": 'blit.opt.lsp.servers.fake = { command = { "{build}/blit_fakelsp", "--utf8", "--quiet" }, languages = { "cpp" } }\n'
                 "blit.opt.editor.modal = false\n",
    # Everything on, as blit is used: a C++ file coloured by tree-sitter (when
    # the cpp grammar is installed), the test language server attached and its
    # diagnostics in, the tab bar, line numbers and indent lines, Vim's modes.
    "everything": 'blit.opt.lsp.servers.fake = { command = { "{build}/blit_fakelsp", "--utf8" }, languages = { "cpp" } }\n',
}


class Measure:
    def __init__(self, key, what, unit, higher=False):
        self.key = key        # where the number is (see the top of this file)
        self.what = what      # what it is, for tables: "a frame's CPU, p50"
        self.unit = unit
        self.higher = higher  # higher is better (else lower is)


def frame_cpu():
    return [Measure("frame_cpu_us.p50", "a frame's CPU, p50", "µs"),
            Measure("frame_cpu_us.p99", "a frame's CPU, p99", "µs")]


def frame_whole():
    # What a frame costs the main thread, not the renderer's part alone:
    # App::frame (the syncs, the other windows, the renderer), and a whole
    # turn of the main loop that draws one.
    return [Measure("frame_app_us.p50", "App::frame, p50", "µs"),
            Measure("loop_us.p50", "a main loop turn that draws, p50", "µs")]


def gpu_fps():
    return [Measure("fps_gpu_done", "frames a second, GPU done", "fps", higher=True)]


class Scenario:
    def __init__(self, name, version, title, args, measures, program="blit", init="bench", env=None,
                 label=None, repeat=1, window=False, suite=True, default=False, nightly=True, needs=(), prepare=None):
        self.name = name          # unique, what the tools are asked for by
        self.version = version    # up by one whenever what it does changes
        self.title = title        # what it does, for tables
        self.args = args
        self.measures = measures
        self.program = program
        self.init = init          # INITS' key, or None for no BLIT_INIT
        self.env = env or {}
        self.label = label        # the "bench" its JSON line is written with, when not the mode's own
        self.repeat = repeat      # runs a round, their median the round's number
        self.window = window      # opens a real window (not over ssh; not by default)
        self.suite = suite        # one of bench/run.sh's
        self.default = default    # run by bench/compare when no scenario is named
        self.nightly = nightly and not window
        self.needs = needs        # test files made on demand: "real", "wave"
        self.prepare = prepare    # blit's arguments for a run before each, not measured (a session to come back to; {root}: the folder run in)


SCENARIOS = {}


def add(*a, **k):
    s = Scenario(*a, **k)
    assert s.name not in SCENARIOS, s.name
    SCENARIOS[s.name] = s


def off(*args):
    return ["--offscreen", "{size}", *args]


# The text core, no window and no GPU (one line a result; bench/run.sh runs
# these itself, with the rest of the files).
add("core", 1, "The text core on the 100 MB C file", ["run", "{data}/code-100m.txt"], [
    Measure("value:load_ms", "open", "ms"),
    Measure("value:line_start_random_ns", "a random line's start", "ns"),
    Measure("value:type_char_ns", "type a character", "ns"),
    Measure("value:fill_frame_sequential_us", "a frame's cells", "µs"),
], program="core", init=None, suite=False)

# Frames, offscreen: drawn into a texture with no window.
add("scroll", 1, "Scrolling the 100 MB C file", off("--bench", "scroll", "{data}/code-100m.txt"),
    frame_cpu() + frame_whole() + gpu_fps(), default=True)
add("scroll_log", 1, "Scrolling the 1 GB log", off("--bench", "scroll", "{data}/log-1g.txt"), frame_cpu())
add("scroll_utf8", 1, "Scrolling 16 MB of mixed-script UTF-8", off("--bench", "scroll", "{data}/utf8-16m.txt"), frame_cpu())
add("select", 1, "Scrolling the 100 MB C file, all selected", off("--bench", "select", "{data}/code-100m.txt"), frame_cpu())
add("jump", 1, "Jumping about the 1 GB log", off("--bench", "jump", "{data}/log-1g.txt"),
    [Measure("fill_us.mean", "a frame's cells, mean", "µs")] + frame_cpu())
add("hscroll", 1, "Scrolling the 1 GB log sideways", off("--bench", "hscroll", "{data}/log-1g.txt"),
    frame_cpu(), default=True)
add("hscroll_long", 1, "Scrolling along one 64 MB line", off("--bench", "hscroll", "--frames", "600", "{data}/longline-64m.txt"),
    [Measure("fill_us.mean", "a frame's cells, mean", "µs")] + frame_cpu())
add("hscroll_far", 1, "Scrolling 60 M columns into one 64 MB line",
    off("--bench", "hscroll", "--frames", "300", "--col", "60000000", "{data}/longline-64m.txt"),
    [Measure("fill_us.mean", "a frame's cells, mean", "µs")] + frame_cpu())
add("type", 1, "Typing into the 100 MB C file", off("--bench", "type", "{data}/code-100m.txt"),
    [Measure("step_us.mean", "an edit, mean", "µs")] + frame_cpu(), default=True)
add("type_log", 1, "Typing into the 1 GB log", off("--bench", "type", "{data}/log-1g.txt"),
    [Measure("step_us.mean", "an edit, mean", "µs")] + frame_cpu())
# Typing as it arrives, a text event a frame through the real handlers:
# without Vim, in Vim's Insert mode, and keys that are Normal-mode commands.
add("keys", 1, "Keys into the 100 MB C file", off("--bench", "keys", "{data}/code-100m.txt"),
    frame_cpu() + frame_whole(), default=True)
add("keys_insert", 1, "Keys in Vim's Insert mode", off("--bench", "keys", "--script", "text:i", "{data}/code-100m.txt"),
    frame_cpu(), init="modal", label="keys_insert")
add("keys_normal", 1, "Vim's Normal-mode motions", off("--bench", "keys", "{data}/code-100m.txt"),
    frame_cpu(), init="modal", label="keys_normal", env={"BLIT_BENCH_KEYS": "wwwwwwwwjbbbbbbbbj"})
# The same scroll with the tab bar, line numbers and indent lines on.
add("scroll_full", 1, "Scrolling with the tab bar, numbers and indent lines", off("--bench", "scroll", "{data}/code-100m.txt"),
    frame_cpu(), init="full", label="scroll_full")
# As blit looks out of the box (the "bench" settings above turn the chrome
# off): the tab bar, numbers and indent lines, the side panel's files, the
# status bar and the toolbar, each a label or picture of its own to draw.
add("scroll_studio", 1, "Scrolling with the chrome and the side panel on",
    off("--bench", "scroll", "--script", "key:cmd+B;panel", "{data}/code-100m.txt"),
    frame_cpu() + frame_whole(), init="full", label="scroll_studio", default=True)
# And everything on: colours, the language server, the looks, Vim's modes.
add("scroll_everything", 1, "Scrolling C++ with everything on",
    off("--bench", "scroll", "--script", "ready;diag", "{data}/real-200k.cpp"),
    frame_cpu(), init="everything", label="scroll_everything", needs=("real",))
add("keys_everything", 1, "Keys into C++ with everything on",
    off("--bench", "keys", "--script", "ready;diag;text:Go", "{data}/real-200k.cpp"),
    frame_cpu(), init="everything", label="keys_everything", needs=("real",))
# A note of 5,000 lines shown finished as it is edited (notes.live): a key a
# frame into the middle of it, and scrolled through.
add("note_keys", 1, "Keys into a 5,000-line note shown live",
    off("--bench", "keys", "--script", "command:Live note editing (on or off);frame;mdwait;line:2500;vim:2500Go", "{data}/note-5k.md"),
    frame_cpu() + frame_whole(), init="modal", label="note_keys", needs=("note",))
add("note_scroll", 1, "Scrolling through a 5,000-line note shown live",
    off("--bench", "scroll", "--script", "command:Live note editing (on or off);frame;mdwait", "{data}/note-5k.md"),
    frame_cpu() + frame_whole(), init="full", label="note_scroll", needs=("note",))
# The window in four splits, three of them showing other files and standing still.
add("scroll_4_splits", 1, "Scrolling in one of four splits",
    off("--bench", "scroll", "--script",
        "key:cmd+\\;open:src/view/font.cpp;key:cmd+shift+\\;open:src/editor/render.cpp;key:cmd+alt+Left;"
        "key:cmd+shift+\\;open:src/lsp/lsp.cpp;key:cmd+alt+Up", "{data}/code-100m.txt"),
    frame_cpu(), init="full", label="scroll_4_splits", default=True)
# GPU-bound throughput at the Mac display's full resolution.
add("scroll_4k", 1, "Scrolling at 4608x2592", ["--offscreen", "4608x2592", "--bench", "scroll", "{data}/code-100m.txt"],
    gpu_fps() + frame_cpu(), label="scroll_4k")
# Typing with the test language server attached, and frames with every
# kind of popup open.
add("assist", 1, "Typing C++ with the test language server", off("--bench", "assist", "{data}/real-200k.cpp"),
    frame_cpu(), init="lsp-quiet", needs=("real",))
add("popups", 1, "Frames with every popup open", off("--bench", "popups", "{data}/real-200k.cpp"),
    frame_cpu(), init="lsp", needs=("real",))

# Not in bench/run.sh: what later rounds measured by hand.
# Startup with no window: from exec to the first frame drawn offscreen.
add("startup", 1, "Starting on the 1 MB C file, offscreen",
    off("--bench", "startup", "{data}/code-1m.txt"),
    [Measure("exec_to_first_frame_ms", "exec to the first frame", "ms"),
     Measure("ms.first_frame_done", "main to the first frame", "ms")],
    program="launch", repeat=5, suite=False, default=True)
# Idle: three seconds of the main loop with nothing to do, after one to
# settle. Nothing should be drawn, and nothing should wake it.
add("idle", 1, "Three seconds idle, offscreen",
    off("--shot", "{tmp}/idle.bmp", "--script", "imageframes:1000;imageframes:3000", "{data}/code-100m.txt"),
    [Measure(r"stderr:(\d+) frames drawn", "frames drawn", "frames"),
     Measure(r"stderr:woken (\d+) times", "wakes", "wakes")],
    suite=False, default=True)
# A terminal in front with a program pouring the 1 GB log into it, drawn as
# the main loop takes in what has come before each frame.
add("term_flood", 1, "A terminal taking in the 1 GB log",
    off("--bench", "term", "--frames", "2000", "--script", "term;termwait:worker-00", "{data}/code-1m.txt"),
    [Measure("step_us.mean", "taking in what came, mean", "µs")] + frame_cpu(),
    env={"BLIT_TERM_SHELL": "exec cat {data}/log-1g.txt"}, label="term_flood", suite=False)
# The wave tab on a million cycles of a clock, a 32-bit counter and a 16-bit
# LFSR (a VCD written here, see make_wave): frames while it zooms or pans a
# step a frame, and a step until every tile on show is sharp.
add("wave_zoom", 1, "The wave tab zooming, a step a frame", off("--bench", "wavezoom", "{data}/wave-1m.vcd"),
    frame_cpu() + [Measure(r"stderr:every tile sharp, ms: p50 ([\d.]+)", "a step to every tile sharp, p50", "ms")],
    suite=False, needs=("wave",))
add("wave_pan", 1, "The wave tab panning, a step a frame", off("--bench", "wavepan", "{data}/wave-1m.vcd"),
    frame_cpu() + [Measure(r"stderr:every tile sharp, ms: p50 ([\d.]+)", "a page's pan to every tile sharp, p50", "ms")],
    suite=False, needs=("wave",))

# The p99 of a frame under an IDE's load all at once: a 50,000-line C++
# file with the test language server attached and its diagnostics in, a
# terminal beside it taking in the 1 GB log as it pours, and under that the
# wave tab on a million cycles. Whole turns of the main loop, scrolling the
# file a step each and typing a key into it every eighth.
add("mixed", 1, "A frame under load: 50k lines of C++, a language server, a terminal, a wave",
    off("--bench", "mixed", "--script",
        "ready;diag;key:cmd+\\;term;termwait:worker-00;key:cmd+shift+\\;open:{data}/wave-1m.vcd;wavewait;"
        "key:cmd+alt+Left", "{data}/real-50k.cpp"),
    [Measure("loop_us.p99", "a main loop turn under load, p99", "µs"),
     Measure("loop_us.p50", "a main loop turn under load, p50", "µs"),
     Measure("loop_us.max", "a main loop turn under load, most", "µs")],
    init="lsp", env={"BLIT_TERM_SHELL": "exec cat {data}/log-1g.txt"}, label="mixed", suite=False,
    needs=("real", "wave"))

# Memory for a working session (BENCH.md had none): 30 of blit's own
# sources open as tabs, coloured, the test language server attached to
# them, the 1 GB log, and the wave tab on a million cycles; after a
# second's rest, blit's own memory (resident, without the files' pages it
# maps, which the system takes back as it needs: a Mac's "footprint"),
# all it has resident, and the most that reached. (The language servers
# are programs of their own: not counted.)
SESSION_FILES = ["editor/debugger", "core/vim", "lsp/lsp", "app/applsp", "app/appfind", "editor/luaapi", "app/appbench",
                 "app/app", "editor/termtabs", "editor/wavetabs", "app/apppanel", "editor/builds", "app/appgit", "editor/flowchart",
                 "core/profile", "editor/markdown", "app/applua", "app/appprofile", "editor/tabletabs", "app/appstart", "core/regex",
                 "editor/project", "editor/git", "core/remote", "app/apptest", "app/appcommands", "syntax/syntax", "app/apptargets",
                 "view/font", "core/config"]
add("session_memory", 1, "A working session's memory: 30 tabs, a language server, the 1 GB log, a wave",
    off("--shot", "{tmp}/session.bmp", "--script",
        "".join("open:src/%s.cpp;" % f for f in SESSION_FILES) + "ready;diag;open:{data}/log-1g.txt;"
        "open:{data}/wave-1m.vcd;wavewait;wait:1000;memdump", "{data}/real-200k.cpp"),
    [Measure(r"stderr:memory: own ([\d.]+) MB", "its own (no file's pages)", "MB"),
     Measure(r"stderr:memory: own [\d.]+ MB, resident ([\d.]+) MB", "resident", "MB"),
     Measure(r"stderr:memory: own [\d.]+ MB, resident [\d.]+ MB, peak ([\d.]+) MB", "resident at most", "MB")],
    init="everything", suite=False, needs=("real", "wave"))

# The program as it would be installed, its symbols stripped: the same number
# each time, so any change is one past the noise, and only its size counts.
add("size", 1, "blit's own size, stripped", [], [Measure("bytes", "the program", "bytes")], program="size", init=None, suite=False)

# A real window, for a few seconds each (bench/run.sh's --no-window leaves
# them out; bench/compare runs them only when named; never over ssh).
add("startup_window", 1, "Starting on the 1 MB C file, in a window", ["--bench", "startup", "{data}/code-1m.txt"],
    [Measure("exec_to_first_frame_ms", "exec to the first frame", "ms"), Measure("ms.sdl_init", "SDL_Init", "ms")],
    program="launch", repeat=7, window=True)
# Starting on a folder whose session brings back 30 tabs (the sources the
# session_memory scenario opens), as a day starts: the session written by a
# run before each, in the scratch folder.
add("startup_session", 1, "Starting on a folder that brings back 30 tabs, in a window", ["--bench", "startup", "{root}"],
    [Measure("exec_to_first_frame_ms", "exec to the first frame", "ms")], program="launch", repeat=7, window=True,
    env={"BLIT_RECENT_FILE": "{tmp}/recent"},
    prepare=off("--shot", "{tmp}/prepare.bmp", "--script", "folder:{root};" + "".join("open:src/%s.cpp;" % f for f in SESSION_FILES) + "frame;quit"))
add("startup_window_log", 1, "Starting on the 1 GB log, in a window", ["--bench", "startup", "{data}/log-1g.txt"],
    [Measure("exec_to_first_frame_ms", "exec to the first frame", "ms")], program="launch", repeat=3, window=True)
add("startup_floor", 1, "Starting an SDL program that draws nothing", [],
    [Measure("exec_to_first_frame_ms", "exec to the first frame", "ms")], program="null", repeat=7, window=True)
add("keypress", 1, "A key press to the GPU done, in a window", ["--bench", "keypress", "{data}/code-100m.txt"],
    [Measure("event_to_submit_us.p50", "event to submit, p50", "µs"),
     Measure("event_to_gpu_done_us.p50", "event to the GPU done, p50", "µs")], window=True)
add("scroll_window", 1, "Scrolling the 100 MB C file in a window", ["--bench", "scroll", "--frames", "2000", "{data}/code-100m.txt"],
    frame_cpu(), window=True)
add("pace", 1, "Frame pacing in a window", ["--bench", "pace", "{data}/code-100m.txt"],
    [Measure("late_frames", "late frames", "frames"), Measure("frame_gap_ms.p99", "the gap between frames, p99", "ms")],
    window=True)
add("idle_window", 1, "Idle in a window", ["--bench", "idle", "{data}/code-100m.txt"],
    [Measure("frames_drawn", "frames drawn", "frames"), Measure("cpu_percent", "CPU", "%")], window=True)
# Idle as an IDE idles (idle_window has no language server, no repository
# activity, no terminal): a minute in a window on blit's own repository
# (bench runs in the source folder) with git on, the test language server
# attached and its diagnostics in, a shell at its prompt in a terminal, and
# the History tool open.
add("idle_everything_window", 1, "A minute idle in a window, everything on",
    ["--bench", "idle", "--frames", "60", "--script", "ready;diag;term;right:history", "{data}/real-200k.cpp"],
    [Measure("frames_drawn", "frames drawn", "frames"), Measure("cpu_percent", "CPU", "%")],
    init="everything", window=True, needs=("real",))

# The order bench/run.sh writes them in (it runs the text core itself).
SUITE_OFFSCREEN = ["assist", "popups", "scroll", "scroll_log", "scroll_utf8", "select", "jump", "hscroll", "hscroll_long",
                   "hscroll_far", "type", "type_log", "keys", "keys_insert", "keys_normal", "scroll_full",
                   "scroll_everything", "keys_everything", "scroll_4_splits", "scroll_4k", "note_keys", "note_scroll"]
SUITE_WINDOW = ["startup_window", "startup_window_log", "startup_floor", "keypress", "scroll_window", "pace", "idle_window",
                "idle_everything_window"]

GROUPS = {
    "default": [s.name for s in SCENARIOS.values() if s.default],
    "suite": SUITE_OFFSCREEN,
    "suite_frames": [n for n in SUITE_OFFSCREEN if n not in ("assist", "popups")],
    "offscreen": [s.name for s in SCENARIOS.values() if not s.window],
    "nightly": [s.name for s in SCENARIOS.values() if s.nightly],
    "window": [s.name for s in SCENARIOS.values() if s.window],
    # CI's gate (.github/workflows/nightly.yml): a key, a frame of scrolling,
    # a jump and a selection, offscreen, short enough for a few rounds there,
    # a working session's memory and the program's size.
    "ci": ["type", "keys", "scroll", "jump", "select", "session_memory", "size"],
}


def expand(names):
    """Scenario and group names to scenarios, in order, each once."""
    out = []
    for n in names:
        for m in GROUPS.get(n, [n]):
            if m not in SCENARIOS:
                raise SystemExit("no scenario %r (bench/scenarios.py list names them)" % m)
            if m not in out:
                out.append(m)
    return [SCENARIOS[m] for m in out]


# ---------------------------------------------------------------- test files

def make_wave(path, cycles=1_000_000):
    """A VCD of a clock, a 32-bit counter and a 16-bit LFSR, written once."""
    tmp = path + ".tmp"
    with open(tmp, "w") as f:
        f.write("$timescale 1ns $end\n$scope module top $end\n$var wire 1 ! clk $end\n"
                "$var wire 32 \" count [31:0] $end\n$var wire 16 # lfsr [15:0] $end\n$upscope $end\n"
                "$enddefinitions $end\n#0\n$dumpvars\n0!\nb0 \"\nb1 #\n$end\n")
        lfsr = 1
        chunk = []
        for i in range(1, cycles + 1):
            bit = ((lfsr >> 0) ^ (lfsr >> 2) ^ (lfsr >> 3) ^ (lfsr >> 5)) & 1
            lfsr = (lfsr >> 1) | (bit << 15)
            chunk.append("#%d\n1!\nb%s \"\nb%s #\n#%d\n0!\n" % (10 * i, format(i, "b"), format(lfsr, "b"), 10 * i + 5))
            if len(chunk) == 20000:
                f.write("".join(chunk))
                chunk = []
        f.write("".join(chunk))
    os.replace(tmp, path)


def prepare(data, build, names, src_root, log=sys.stderr):
    """The test files the scenarios need, made when missing."""
    os.makedirs(data, exist_ok=True)
    bench = os.path.join(build, "blit_bench")
    if not os.path.exists(os.path.join(data, "log-1g.txt")):
        log.write("making the test files in %s (about 1.2 GB)\n" % data)
        subprocess.run([bench, "gen", data], check=True, stdout=subprocess.DEVNULL)
    needs = set(n for s in names for n in s.needs)
    real = os.path.join(data, "real-200k.cpp")
    if "real" in needs and not os.path.exists(real):
        # (blit's own sources, from each library's folder but the agent's,
        # by their names: the .cpp files, then the .hpp.)
        src = os.path.join(src_root, "src")
        paths = {f: os.path.join(src, d, f) for d in os.listdir(src) if d != "agent" and os.path.isdir(os.path.join(src, d))
                 for f in os.listdir(os.path.join(src, d))}
        parts = sorted(f for f in paths if f.endswith(".cpp")) + sorted(f for f in paths if f.endswith(".hpp"))
        text = b"".join(open(paths[f], "rb").read() for f in parts)
        with open(real, "wb") as f:
            f.write(text)
    real50 = os.path.join(data, "real-50k.cpp")
    if "real" in needs and not os.path.exists(real50):
        with open(real, "rb") as f:
            lines = f.read().split(b"\n")[:50000]
        with open(real50, "wb") as f:
            f.write(b"\n".join(lines) + b"\n")
    note = os.path.join(data, "note-5k.md")
    if "note" in needs and not os.path.exists(note):
        part = ("## Part %d\n\nSome **bold** words, a [link](https://example.org) and $x_%d^2$ in a line that goes on for a while, so that it takes "
                "a row or two in most windows, and *then* ends.\n\n> [!note] Mind this\n> It goes on.\n\n- one\n- [ ] two\n  - under it\n\n"
                "| name | n |\n|---|---|\n| a | %d |\n| b | 2 |\n\n```c\nint x = 1;\n```\n\n")
        with open(note, "w") as f:
            f.write("".join(part % (i, i, i) for i in range(5000 // part.count("\n") + 1)))
    wave = os.path.join(data, "wave-1m.vcd")
    if "wave" in needs and not os.path.exists(wave):
        log.write("writing %s\n" % wave)
        make_wave(wave)


def write_inits(build):
    """The init.lua files, in the build folder (they name its test server)."""
    d = os.path.join(build, "bench-init")
    os.makedirs(d, exist_ok=True)
    for name, text in INITS.items():
        p = os.path.join(d, name + ".lua")
        body = text.replace("{build}", os.path.abspath(build))
        if not os.path.exists(p) or open(p).read() != body:
            with open(p, "w") as f:
                f.write(body)
    return d


# ---------------------------------------------------------------- running

def command(s, build, data, tmp):
    build = os.path.abspath(build)
    sub = {"{data}": data, "{build}": build, "{tmp}": tmp, "{size}": SIZE, "{root}": os.getcwd()}

    def fill(a):
        for k, v in sub.items():
            a = a.replace(k, v)
        return a
    args = [fill(a) for a in s.args]
    blit, bench = os.path.join(build, "blit"), os.path.join(build, "blit_bench")
    if s.program == "blit":
        argv = [blit] + args
    elif s.program == "launch":
        argv = [bench, "launch", blit] + args
    elif s.program == "null":
        argv = [bench, "launch", os.path.join(build, "blit_null")] + args
    elif s.program == "core":
        argv = [bench] + args
    else:
        raise ValueError(s.program)
    env = dict(os.environ)
    env.pop("BLIT_INIT", None)
    if s.init:
        env["BLIT_INIT"] = os.path.join(write_inits(build), s.init + ".lua")
    for k, v in s.env.items():
        env[k] = fill(v)
    return argv, env


def run_once(s, build, data, tmp, cwd, timeout=900):
    """Runs a scenario once: (its JSON lines, as text, relabelled; its stderr)."""
    if s.program == "size":
        os.makedirs(tmp, exist_ok=True)
        bare = os.path.join(tmp, "blit-stripped")
        p = subprocess.run(["strip", "-o", bare, os.path.join(build, "blit")], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if p.returncode != 0:
            raise RuntimeError("strip exited with %d: %s" % (p.returncode, p.stderr.decode("utf-8", "replace").strip()[-600:]))
        return ['{"bench":"size","bytes":%d}' % os.path.getsize(bare)], ""
    argv, env = command(s, build, data, tmp)
    os.makedirs(tmp, exist_ok=True)
    if s.prepare:
        sub = {"{data}": data, "{tmp}": tmp, "{size}": SIZE, "{root}": os.path.abspath(cwd)}
        ready = [os.path.join(os.path.abspath(build), "blit")]
        for a in s.prepare:
            for k, v in sub.items():
                a = a.replace(k, v)
            ready.append(a)
        q = subprocess.run(ready, cwd=cwd, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=timeout)
        if q.returncode != 0:
            raise RuntimeError("%s's preparation exited with %d: %s" % (s.name, q.returncode, q.stderr.decode("utf-8", "replace").strip()[-600:]))
    p = subprocess.run(argv, cwd=cwd, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=timeout)
    out, err = p.stdout.decode("utf-8", "replace"), p.stderr.decode("utf-8", "replace")
    if p.returncode != 0:
        raise RuntimeError("%s exited with %d: %s" % (s.name, p.returncode, (err or out).strip()[-600:]))
    lines = [ln for ln in out.splitlines() if ln.startswith("{")]
    if s.label:
        lines = [relabel(ln, s.label) for ln in lines]
    return lines, err


def relabel(line, label):
    import re
    return re.sub(r'"bench":"[^"]*"', '"bench":"%s"' % label, line, count=1)


def measures_of(s, lines, err):
    """{measure key: number} from one run's output."""
    import json
    import re
    rows = [json.loads(ln) for ln in lines]
    out = {}
    for m in s.measures:
        v = None
        if m.key.startswith("stderr:"):
            found = re.findall(m.key[len("stderr:"):], err)
            if found:
                v = float(found[-1])
        elif m.key.startswith("value:"):
            name = m.key[len("value:"):]
            for r in rows:
                if r.get("bench") == name and "value" in r:
                    v = float(r["value"])
        else:
            for r in rows:
                x = r
                for part in m.key.split("."):
                    x = x.get(part) if isinstance(x, dict) else None
                if isinstance(x, (int, float)) and not isinstance(x, bool):
                    v = float(x)
        if v is None:
            raise RuntimeError("%s: no %s in what it printed" % (s.name, m.key))
        out[m.key] = v
    return out


def main(argv):
    import argparse
    import tempfile
    ap = argparse.ArgumentParser(description="The benchmark scenarios: list them, or run some and print their results.")
    sub = ap.add_subparsers(dest="cmd")
    sub.add_parser("list")
    r = sub.add_parser("run")
    r.add_argument("--build", default=os.environ.get("BLIT_BUILD", "build-bench"))
    r.add_argument("--data", default="bench/data")
    r.add_argument("names", nargs="+")
    a = ap.parse_args(argv)
    if a.cmd == "list":
        for name, s in SCENARIOS.items():
            tags = [t for t, on in (("window", s.window), ("default", s.default), ("run.sh", s.suite and s.name in SUITE_OFFSCREEN + SUITE_WINDOW)) if on]
            print("%-20s v%d  %s%s" % (name, s.version, s.title, "  [" + ", ".join(tags) + "]" if tags else ""))
        print()
        for g, names in GROUPS.items():
            print("%-10s %s" % (g, " ".join(names)))
        return 0
    if a.cmd != "run":
        ap.print_help()
        return 2
    root = os.getcwd()
    data = os.path.abspath(a.data)
    chosen = expand(a.names)
    prepare(data, a.build, chosen, root)
    tmp = tempfile.mkdtemp(prefix="blit-bench-")
    status = 0
    for s in chosen:
        for _ in range(s.repeat):
            try:
                lines, err = run_once(s, a.build, data, tmp, root)
            except (RuntimeError, subprocess.TimeoutExpired) as e:
                sys.stderr.write("%s\n" % e)
                status = 1
                break
            for ln in lines:
                print(ln, flush=True)
    return status


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

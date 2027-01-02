#!/usr/bin/env python3
"""What blit does in one place only: .github/ci/greps.py

Each rule names a pattern that may appear only in the files that are the
one place for it (so that a fix there reaches every use), and fails for
any other file of src/ that has it, with the place to use instead. Also: no
two flags of one enum with the same bit, no test that makes its folder in
/tmp itself, and nothing left unfinished in src/ (a comment that begins
"TODO:", FIXME, XXX or HACK, code behind #if 0), and no message that tells the reader to run pip.
"""

import os
import re
import sys

RULES = [
    # Quoting for sh: shell.hpp's sh_quote, sh_word, sh_join.
    (re.compile(r"\"'\\\\''\""), {"src/base/shell.cpp"}, "quotes for sh by hand: use sh_quote, sh_word or sh_join (shell.hpp)"),
    # Starting a program: process.hpp's process_start, process_run,
    # process_start_apart (close-on-exec pipes, default signals, nothing else
    # of blit's handed over, waiting and killing done once). Besides it: the
    # part compiled into a co-simulation's firmware (cosim/blit_cosim.c),
    # and what runs C and C++ cells (cells/blit_cellhost.c), which are
    # programs of their own; a terminal's child (pty.cpp, which the
    # agent shares: a controlling terminal of its own, which posix_spawn
    # cannot give), the agent, built apart from blit, and loginpath.cpp's fork that runs blit's own code
    # before any thread has started.
    (re.compile(r"(?<![\w.>:])(?:(?:::|std::)?(?:fork|vfork|popen|posix_spawnp?)|(?:::|std::)system)\s*\("),
     {"src/base/process.cpp", "src/agentcore/pty.cpp", "src/agent/blit-agent.cpp", "src/editor/loginpath.cpp", "src/editor/cosim/blit_cosim.c", "src/editor/cells/blit_cellhost.c"},
     "starts a program by hand: use process_start, process_run or process_start_apart (process.hpp)"),
    # A pipe: process.hpp's pipe_cloexec, close-on-exec from the start (the agent has no process.hpp;
    # blit_cellhost.c is a program of its own, and one thread where it makes them).
    (re.compile(r"(?<![\w.>:])(?:::)?pipe\s*\("),
     {"src/base/process.cpp", "src/agentcore/pty.cpp", "src/agent/blit-agent.cpp", "src/agentcore/pump.cpp", "src/agentcore/kernelkeep.cpp", "src/editor/cells/blit_cellhost.c"},
     "a pipe that is not close-on-exec from the start: use pipe_cloexec (process.hpp)"),
    # When a file changed: fsio.hpp's file_stamp and fs_stamp, vfs.hpp's
    # mtime_ns for a stat that is there already (a Mac's stat has another
    # name for it, and SDL's and std::filesystem's have whole seconds there).
    # (carry.cpp gives a copy the original's, to the nanosecond.)
    (re.compile(r"\bst_mtim(?:espec)?\b"), {"src/agentcore/vfs.cpp", "src/core/carry.cpp", "src/agent/windows/posix.hpp"}, "a file's time by hand: use file_stamp, fs_stamp (fsio.hpp) or mtime_ns (vfs.hpp)"),
    # Whether a file may be run, and a program looked for on PATH: paths.hpp's
    # is_program and program_on_path. Besides it: remote.cpp's own file,
    # replaced while it runs, what the agent has of its own, and carry.cpp,
    # which asks whether a folder's files may be deleted.
    (re.compile(r"\bX_OK\b"), {"src/base/paths.cpp", "src/core/carry.cpp", "src/core/remote.cpp", "src/agentcore/pty.cpp", "src/agent/blit-agent.cpp"}, "a program looked for by hand: use is_program or program_on_path (paths.hpp)"),
    # A feature's work on a thread: TaskRunner::job (taskrunner.hpp), which has
    # the one lock, list and joining for all of them. Besides it: what goes on
    # for as long as something is open (a server's reader, a ticker, a queue
    # worked through in order), the program's own start, a window's copy
    # threads, and the benchmarks.
    (re.compile(r"\bstd::j?thread\b(?!::)"),
     {"src/app/" + name for name in (
         "app.cpp app.hpp appasicflow.cpp appbench.cpp appcontracts.cpp appcore.cpp appdesktop.cpp appdeviceupdate.cpp appdrive.cpp "
         "appforward.cpp appfpgaresults.cpp appfpgause.cpp apphistory.cpp appkconfig.cpp appmarkdown.cpp appmatlab.cpp apppackets.cpp "
         "appplots.cpp apppython.cpp apprails.cpp apprtt.cpp appscpi.cpp appsession.cpp appsim.cpp appslurm.cpp appspell.cpp windowmake.cpp").split()},
     "a thread for a feature's work: use TaskRunner::job (taskrunner.hpp); one that goes on is added here", "src/app/"),
    # A thread: threadstart.hpp's thread_start and jthread_start, so that a
    # stack overflow on it leaves a crash report. (Not what the agent is
    # built from, nor the renderers.)
    (re.compile(r"\bstd::j?thread(?:\s+\w+)?\s*[({]\s*(?=[^)\s])"), {"src/core/threadstart.hpp", "src/core/threads.cpp", "src/base/process.cpp"},
     "a thread by hand: use thread_start or jthread_start (threadstart.hpp)", ("src/app/", "src/base/", "src/core/", "src/editor/", "src/lsp/", "src/syntax/", "src/view/")),
    # What is copied, and what is selected (Linux's PRIMARY): appclip.cpp, which
    # keeps what blit put on the clipboard to hand it over at quit, and keeps a
    # blit with no window off the user's.
    (re.compile(r"\bSDL_(?:Set|Get)(?:Clipboard|PrimarySelection)Text\b"), {"src/app/appclip.cpp"}, "the clipboard by hand: use clip_set, clip_put, clip_get, primary_set or primary_get (inputaccess.hpp)"),
    # A hash of bytes or numbers: fnv.hpp's fnv1a, fnv1a_step and fnv1a32.
    # Besides it: what is C, and what the agent is built from
    # (a change there is a new release of the agents).
    (re.compile(r"\b(?:1099511628211|0x100000001b3|16777619|0x0*1000193)(?:u?l{0,2})\b", re.I),
     {"src/base/fnv.hpp", "src/agentcore/vfs.cpp", "src/agentcore/keepwire.cpp", "src/agent/blit-agent.cpp", "src/alloc/blit_heapmap.c"},
     "FNV-1a by hand: use fnv1a, fnv1a_step or fnv1a32 (fnv.hpp)"),
    # What zlib or gzip packed is never unpacked past a size: inflate.hpp's.
    (re.compile(r"\b(?:inflateInit2?|uncompress2?|inflateBack\w*)\s*\("), {"src/core/inflate.cpp"},
     "zlib's inflate: use inflate_to or inflate_exact (inflate.hpp)"),
    # A .npy's header, read and written in one place.
    (re.compile(r"\\x93NUMPY"), {"src/core/npy.cpp", "src/app/app.cpp"},
     "a .npy's header by hand: use npy_header or npy_write (npy.hpp)"),
    # Something fetched from the web to a file: webget.hpp's web_get, which logs
    # it, writes it beside its place and leaves nothing of one that failed.
    # Besides it: blit's own updates, checked against their sums (appupdate.cpp),
    # a web page's pictures (picture_linux.cpp), whether a server answers
    # (servicewait.cpp), and commands written for a terminal, where they may run
    # on another machine (install.cpp, espidf.cpp, mltbx.cpp, main.cpp).
    (re.compile(r'"curl",\s*"-[fsS]|\bcurl -\w*[fsSL]'),
     {"src/core/webget.cpp", "src/app/appupdate.cpp", "src/gpu/picture_linux.cpp", "src/editor/servicewait.cpp", "src/editor/install.cpp", "src/editor/espidf.cpp", "src/editor/mltbx.cpp", "src/app/main.cpp"},
     "a file fetched with curl by hand: use web_get or web_text (webget.hpp)"),
    # What a tab is: Doc::kind and its questions (app.hpp: drawn_over,
    # has_own_text, syntax_wanted, restorable), not a list of the views at
    # each place (lists that each left out a different one).
    (re.compile(r"(?:(?:\|\||&&)\s*!?\s*(?:\w+(?:\.|->))+(?:term|prof|trace|md|image|pdf|table|wave)\b(?!\s*(?:\.|->|\())[^\n;]*?){3}"),
     {"src/app/app.hpp"},
     "a list of the tab views: ask Doc::kind, drawn_over or has_own_text (app.hpp)"),
]


# The rules that look at the text as it is (a string's own quotes); the
# others look at the code alone, comments and strings blanked out.
IN_TEXT = {RULES[0][0]} | {r[0] for r in RULES if "curl" in r[2]}

STRIP = re.compile(r'//[^\n]*|/\*.*?\*/|R"([^(\s]*)\(.*?\)\1"|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)


def code_of(text):
    """The text with its comments and string and character literals blanked
    (their newlines kept, so that line numbers stay right)."""
    return STRIP.sub(lambda m: re.sub(r"[^\n]", " ", m.group(0)), text)


ENUM = re.compile(r"\benum\b[^;{}()]*\{([^{}]*)\}")
FLAG = re.compile(r"\b(\w+)\s*=\s*\(?\s*(?:\w+\s*[({]\s*)?1[uUlL]*\s*[)}]?\s*<<\s*(\d+)\s*\)?\s*(?=,|$)")


def same_bits(code):
    """The flags of one enum that have a bit another of its flags has (two
    changes that each took the next free one): their places and why."""
    for e in ENUM.finditer(code):
        seen = {}
        for m in FLAG.finditer(e.group(1)):
            other = seen.setdefault(int(m.group(2)), m.group(1))
            if other != m.group(1):
                yield e.start(1) + m.start(1), f"{m.group(1)} has the bit of {other}: give it one of its own"


# A test's own folder: scratch.hpp's scratch_name, which is in $TMPDIR. One in
# /tmp itself is there for every test that ends meanwhile, and fails those
# (tests/testhome.py).
SCRATCH = re.compile(r'"/tmp/[^"\s]*XXXXXX')


def scratch_in_tmp(top):
    """The tests that name a folder or file for mkdtemp or mkstemp in /tmp."""
    tests = os.path.join(top, "tests")
    for f in sorted(os.listdir(tests)):
        if f.endswith((".cpp", ".hpp")):
            text = open(os.path.join(tests, f), errors="ignore").read()
            for m in SCRATCH.finditer(text):
                yield f"tests/{f}:{text.count(chr(10), 0, m.start()) + 1}: a test's folder in /tmp itself: use scratch_name (tests/scratch.hpp)"


# What a change leaves for later, or turned off. (blit's own words about TODO
# comments, which it finds in projects, do not begin with one and a colon.)
LATER = re.compile(r"(?:^|\n)[/*\s]*((?:TODO|FIXME|XXX|HACK)\b\s*[:(][^\n]*)")
OFF = re.compile(r"^[ \t]*#[ \t]*if[ \t]+0\b", re.M)


def unfinished(text, code):
    """The places a source file says that it is not done, or has code turned off."""
    for c in STRIP.finditer(text):
        if c.group(0).startswith(("//", "/*")):
            for m in LATER.finditer(c.group(0)):
                yield c.start() + m.start(1), "left unfinished (%s): do it, or say it in an issue" % m.group(1)[:60].strip()
    for m in OFF.finditer(code):
        yield m.start(), "code turned off with #if 0: take it out"


# A message that names a pip command by hand, where blit can offer to install
# the package: missing.hpp's python_not_installed (or said_not_installed's
# words, from a program of blit's), with a row in install.cpp. Not a command
# that blit runs or shows to be run ("python -m pip install", "uv pip
# install"), nor what is written into a project for whoever has no blit.
PIP = re.compile(r"(?<!-m )(?<!uv )\bpip3? install\b")
PIP_WRITTEN = {"src/editor/project.cpp", "src/editor/tbgen.cpp"}


def pip_by_hand(rel, text):
    """Where a string of a source file, or a line of a Python helper, says pip install."""
    if rel in PIP_WRITTEN:
        return
    if rel.endswith(".py"):
        said = re.finditer(r"^[^#\n]+", text, re.M)
    else:
        said = (m for m in STRIP.finditer(text) if m.group(0).startswith(('"', "R")))
    for s in said:
        for m in PIP.finditer(s.group(0)):
            yield s.start() + m.start(), "a pip command in a message: say what is missing with python_not_installed (missing.hpp), which offers Install, and give it a row in install.cpp"


def main():
    top = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    bad = 0
    for root, _, files in os.walk(os.path.join(top, "src")):
        for f in sorted(files):
            if not f.endswith((".cpp", ".hpp", ".h", ".m", ".c", ".py")):
                continue
            path = os.path.join(root, f)
            rel = os.path.relpath(path, top)
            text = open(path, errors="ignore").read()
            for at, why in pip_by_hand(rel, text):
                print(f"{rel}:{text.count(chr(10), 0, at) + 1}: {why}")
                bad += 1
            if f.endswith(".py"):
                continue
            code = code_of(text)
            for pattern, allowed, why, *only_in in RULES:
                if rel in allowed or not rel.startswith(only_in[0] if only_in else ""):
                    continue
                for m in pattern.finditer(text if pattern in IN_TEXT else code):
                    line = text.count("\n", 0, m.start()) + 1
                    print(f"{rel}:{line}: {why}")
                    bad += 1
            for at, why in list(same_bits(code)) + list(unfinished(text, code)):
                print(f"{rel}:{code.count(chr(10), 0, at) + 1}: {why}")
                bad += 1
    for said in scratch_in_tmp(top):
        print(said)
        bad += 1
    print(f"{bad} found")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

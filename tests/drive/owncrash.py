"""blit's own crashes (crash.cpp, appblitcrash.cpp): with crash.reports on,
a crash (a bad address, abort, an exception nobody caught) is written into
the cache's crashes/ folder; the next start says so once, with Open, which
shows the report with its frames named. Off (as it is unless turned on),
nothing is written.
"""

import glob
import os
import re
import signal

import drive

ON = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.crash.reports = true\n"
OFF = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"


def setup(t, init):
    t.write("init.lua", init)
    t.write("notes.txt", "hi\n")
    cache = t.path("cache")
    os.makedirs(cache, exist_ok=True)
    t.env.update({"BLIT_INIT": t.path("init.lua"), "BLIT_CACHE_DIR": cache})
    return cache + "/crashes"


def crash(t, how):
    """A blit started and crashed as asked: how it ended (the signal)."""
    if t.sanitized:  # (AddressSanitizer catches the crash itself, before blit's own handler: not what is tested)
        t.skip("a sanitizer's build: the sanitizer handles the crash, not blit")
    b = t.blit(t.path("notes.txt"))
    try:
        b("frame;crashnow:" + how)
    except drive.Failed:
        pass
    b.proc.wait(timeout=30)
    return -b.proc.returncode if b.proc.returncode < 0 else b.proc.returncode


def test_a_crash_kept_and_offered(t):
    dir = setup(t, ON)
    t.check("a bad address: blit ends as the system ends it", crash(t, "segv"), signal.SIGSEGV)
    raw = glob.glob(dir + "/blit-*.crash")
    t.check("its report written, one", len(raw), 1)
    with open(raw[0]) as f:
        text = f.read()
    t.check("what ended it, and its frames", ("signal SIGSEGV" in text, "\na 0x" in text), (True, True))
    t.check("the first is where it stopped", re.findall(r"^pc (0x\w+)$", text, re.M), re.findall(r"^a (0x\w+)", text, re.M)[:1])
    out = t.once("frame;toastdump", t.path("notes.txt"))
    said = [l for l in out if "crashed the last time" in l]
    t.check("the next start says so, with Open", said[-1].split(":")[0] if said else " ;; ".join(out), "blit crashed the last time it ran (SIGSEGV)")
    t.check("and only once", any("crashed the last time" in l for l in t.once("frame;toastdump", t.path("notes.txt"))), False)
    t.check("the report kept, marked said", (glob.glob(dir + "/*.crash"), len(glob.glob(dir + "/*.seen"))), ([], 1))
    crash(t, "segv")
    out = t.once("frame;right:messages;frame;right:level:1;right:?", t.path("notes.txt"))
    t.check("a warning in the Messages list too, its button or not", [l for l in out if l.startswith("right: ")][-1].split(" | ")[0].endswith("(1 shown)"), True)
    # Open: the report as a person reads it, its frames named.
    crash(t, "segv")
    out = t.once("frame;toastclick;frame;settle;tabsdump", t.path("notes.txt"))
    txt = glob.glob(dir + "/*.txt")
    t.check("Open: the readable report, in a tab", (len(txt), any(os.path.basename(txt[0]) in l for l in out) if txt else False), (1, True))
    with open(txt[0]) as f:
        readable = f.read()
    t.check("its first line: what ended it", readable.split("\n")[0].split(" crashed: ")[1].split(" at ")[0], "SIGSEGV")
    frames = [l.split()[1] for l in readable.split("\n") if l.startswith("  #")]
    t.check("its frames named, from where blit crashed", (frames[0].startswith("blit::crash_now"), any(f.startswith("blit::App::run_script") for f in frames)), (True, True))
    # (Their files and lines too where blit was built with debug information:
    # neither CI's builds nor a release are.)
    t.check("and it says it stays here", "blit sends it nowhere" in readable, True)


def test_abort_and_an_exception(t):
    dir = setup(t, ON)
    t.check("abort", crash(t, "abort"), signal.SIGABRT)
    t.check("an exception nobody caught: abort, its type said", crash(t, "throw"), signal.SIGABRT)
    # (Each start says the last run's: the abort's was said as the second started.)
    reports = sorted(glob.glob(dir + "/blit-*.crash") + glob.glob(dir + "/blit-*.seen"))
    whys = []
    for p in reports:
        with open(p) as f:
            text = f.read()
        whys.append(("exception std::out_of_range" in text, "signal SIGABRT" in text))
    t.check("two reports: abort's, the exception's with its type", sorted(whys), [(False, True), (True, True)])
    out = t.once("frame;toastdump", t.path("notes.txt"))
    said = [l for l in out if "crashed the last time" in l]
    t.check("the exception's said", said[-1].split(": its report")[0] if said else " ;; ".join(out), "blit crashed the last time it ran (an exception: std::out_of_range)")


def test_a_thread_out_of_stack(t):
    dir = setup(t, ON)
    t.check("a thread's stack used up: blit ends", crash(t, "overflow") in (signal.SIGSEGV, signal.SIGBUS), True)
    raw = glob.glob(dir + "/blit-*.crash")
    t.check("its report written, one", len(raw), 1)
    with open(raw[0]) as f:
        text = f.read()
    t.check("what ended it, and its frames", ("signal SIG" in text, text.count("\na 0x") > 3), (True, True))


def test_off_nothing_written(t):
    dir = setup(t, OFF)
    t.check("crash.reports off: the crash as ever", crash(t, "segv"), signal.SIGSEGV)
    t.check("and nothing written", glob.glob(dir + "/*"), [])


def test_a_blit_that_dies_says_where(t):
    # (In any driven test, with the settings as they are: its failure has the
    # crash's frames, named. tests/drive/drive.py's crash_report.)
    setup(t, OFF)
    if t.sanitized:
        t.skip("a sanitizer's build: the sanitizer says it")
    said = ""
    try:
        t.once("frame;crashnow:segv", t.path("notes.txt"))
    except drive.Failed as e:
        said = str(e)
    t.check("how it ended, what ended it, and where", ("blit ended (exit -%d)" % signal.SIGSEGV in said, "crashed: SIGSEGV" in said, "blit::crash_now" in said), (True, True, True))


def test_a_blit_that_dies_as_it_quits(t):
    # (Its answers were all given by then: closing it says so.)
    setup(t, OFF)
    if t.sanitized:
        t.skip("a sanitizer's build: the sanitizer says it")
    b, said = t.blit(t.path("notes.txt")), ""
    b("frame;crashnow:quit")
    try:
        b.close()
    except drive.Failed as e:
        said = str(e)
    t.check("said, and where", ("blit crashed as it quit (exit -%d)" % signal.SIGSEGV in said, "blit::crash_now" in said), (True, True))

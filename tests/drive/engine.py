"""Engines run with no terminal tab (engine.cpp): here and on "another
machine" (tests/fake-ssh.sh standing in for ssh, blit's agent copied and
run as it would be there), on pipes and on a pseudo-terminal: their
lines (a line drawn over with \\r, a JSON line), what they read, how they
ended, a time limit and a cancel; and `which`, asked once per machine.
"""

import os
import re
import subprocess

import drive


def setup(t):
    """The home there (there/), ~/.ssh/config naming box, the fake ssh."""
    os.makedirs(t.path("there", "bin"), exist_ok=True)
    os.makedirs(t.path("bin"), exist_ok=True)
    t.write("home/.ssh/config", "Host box\n    HostName example.invalid\n")
    t.env.update({"HOME": t.path("home"), "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")})


def run(t, script, env=None):
    """What the run printed, a line each, the home there written @ and the test's folder ~."""
    out = t.once(script, size="800x600", env=env)
    return "\n".join(l.replace(t.path("there"), "@").replace(t.dir, "~") for l in out)


def left_running(pattern):
    """How many processes have this in their command line (pgrep -f)."""
    r = subprocess.run(["pgrep", "-f", pattern], stdout=subprocess.PIPE, text=True)
    return len(r.stdout.split())


def cases(t, where):
    h = "" if where == "here" else "host=box "

    got = run(t, "enginerun:%s-- echo one && sleep 0.2 && echo two >&2 && printf 'no newline' && exit 3" % h)
    t.check("%s, on pipes: its output and errors apart, its exit status" % where, got, "out: one\nerr: two\nout: no newline\nexit: 3")

    got = run(t, "enginerun:%s-- [ -t 1 ] && echo a terminal || echo no terminal" % h)
    t.check("%s, on pipes: no terminal" % where, got, "out: no terminal\nexit: 0")

    got = run(t, "enginerun:" + h + "pty -- [ -t 1 ] && echo a terminal && printf 'Erasing 10%%\\rErasing 50%%\\rErasing done\\n' && echo oops >&2")
    t.check(
        "%s, on a terminal: the lines drawn over, its errors with its output" % where,
        got,
        "out: a terminal\nredrawn: Erasing 10%\nredrawn: Erasing 50%\nout: Erasing done\nout: oops\nexit: 0",
    )

    got = run(t, "enginerun:%sjson -- echo '{\"probe\": \"ST-LINK\", \"index\": 2}' && echo plain" % h)
    t.check("%s, JSON lines as values" % where, got, "out json: probe=ST-LINK index=2\nout: plain\nexit: 0")

    got = run(t, "enginerun:%sraw -- printf 'a\\033[1mb\\bc\\nlast'" % h)
    t.check("%s, as it is: its escapes and control bytes kept" % where, got, "out: a\x1b[1mb\x08c\nout: last\nexit: 0")

    got = run(t, "enginerun:%sinput=hello -- read x && echo got $x" % h)
    t.check("%s, what it reads" % where, got, "out: got hello\nexit: 0")

    got = run(t, "enginerun:%sinputlines=200000 -- cat" % h)
    t.check("%s, several megabytes through a program that writes as it reads" % where, got, "200000 lines\nexit: 0")

    got = run(t, "enginerun:%sinputlines=200000 cancel=400 -- echo started && exec sleep 20" % h)
    t.check("%s, called off, never having read what it was given" % where, got, "1 lines\nexit: 143 (cancelled) (ended within 5 s)")

    # (A time limit and a cancel: time itself is what these test.)
    got = run(t, "enginerun:%stimeout=1500 -- echo started && exec sleep 20" % h)
    t.check("%s, past its time limit: ended" % where, got, "out: started\nexit: 143 (timed out) (ended within 5 s)")

    got = run(t, "enginerun:%spty timeout=1500 -- echo started && exec sleep 20" % h)
    t.check("%s, on a terminal, past its time limit: ended" % where, got, "out: started\nexit: 143 (timed out) (ended within 5 s)")

    got = run(t, "enginerun:%scancel=400 -- echo started && exec sleep 20" % h)
    t.check("%s, called off" % where, got, "out: started\nexit: 143 (cancelled) (ended within 5 s)")

    # A program that started another, which holds its pipes (a tool's own
    # helper, a shell's sleep): called off, both end, at once.
    got = run(t, "enginerun:%scancel=400 -- echo started && sleep 23.75 & sleep 23.75 & wait" % h)
    drive.wait_for(lambda: left_running("sleep 23.75") == 0, seconds=5)
    got = "%s | left running: %d" % (got, left_running("sleep 23.75"))
    t.check("%s, called off, with what it started" % where, got, "out: started\nexit: 143 (cancelled) (ended within 5 s) | left running: 0")

    got = run(t, "enginerun:%s-- exec nothere-at-all" % h)
    got = re.sub(r"(?m)^err: .*nothere-at-all.*$", "err: (not found)", got)
    t.check("%s, a program that is not there" % where, got, "err: (not found)\nexit: 127")


def test_here(t):
    setup(t)
    cases(t, "here")


def test_there(t):
    setup(t)
    cases(t, "there")


def test_which(t):
    # which: a program on the machine's PATH (there, the agent's), and one not
    # on it; asked once, the second answer the kept one.
    setup(t)
    sh = lambda s: re.sub(r"(?m): /[a-z/]*/sh ", ": SH ", s)
    got = sh(run(t, "enginewhich:- sh;enginewhich:- nothere-at-all"))
    t.check("which here, kept", got, "which sh: SH (asked 1)\nwhich nothere-at-all: not there (asked 1)")
    got = sh(run(t, "enginewhich:box sh;enginewhich:box sh;enginewhich:box nothere-at-all"))
    t.check("which there, kept", got, "which sh: SH (asked 1)\nwhich sh: SH (asked 0)\nwhich nothere-at-all: not there (asked 1)")

    # One not there, installed since (on the PATH a moment later): kept as not
    # there for a few seconds, then asked about again, and found. (The wait is
    # the time it is kept for: time itself is what is tested.)
    later = t.path("later")
    os.makedirs(later, exist_ok=True)
    tool = os.path.join(later, "blit-later-tool")
    make = "lua:os.execute([[printf '#!/bin/sh\\\\n' >%s && chmod +x %s]])" % (tool, tool)
    got = run(
        t,
        "enginewhich:- blit-later-tool;%s;enginewhich:- blit-later-tool;wait:3200;enginewhich:- blit-later-tool" % make,
        env={"PATH": later + os.pathsep + t.env["PATH"]},
    )
    got = got.replace(": ~/later/blit-later-tool ", ": FOUND ")
    t.check(
        "which here, one installed since: asked again a few seconds on",
        got,
        "which blit-later-tool: not there (asked 1)\nwhich blit-later-tool: not there (asked 0)\nwhich blit-later-tool: FOUND (asked 1)",
    )


def test_no_connection(t):
    # A machine that cannot be reached: the run never starts, and says why.
    setup(t)
    run(t, "enginerun:host=nowhere -- echo hi")
    got = run(t, "enginerun:host=box -- echo hi", env={"BLIT_FAKE_FAIL": "Connection refused"})
    got = re.sub(r"\(not started: .*Connection refused.*\)", "(not started: refused)", got)
    t.check("there, no connection", got, "exit: -1 (not started: refused)")

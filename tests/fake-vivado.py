#!/usr/bin/env python3
"""A stand-in for Vivado, for the tests of builds in the Tcl console's warm
session (apptcl.cpp): `vivado -mode tcl` reads blit's framed commands
(tclsession.cpp's tcl_frame) and answers each as Vivado's Tcl would, with
nothing in the result; a command that sources a script prints the script's
lines (the test's build.tcl holds the log a build would print), a line
`error MESSAGE` in it failing the command with that message, a line `silent N`
N seconds without a word. `vivado -mode
batch -source X` (a fresh Vivado) prints "fresh vivado" and then X's lines
the same way. Each run's mode is added to $FAKE_VIVADO_RUNS, a line each.
"""

import os
import re
import sys
import time


def unquote(s):
    """A Tcl "..." word's text, its backslashes undone."""
    out, i = [], 0
    while i < len(s):
        c = s[i]
        if c == "\\" and i + 1 < len(s):
            n = s[i + 1]
            out.append({"n": "\n", "r": "\r", "t": "\t"}.get(n, n))
            i += 2
            continue
        out.append(c)
        i += 1
    return "".join(out)


def quoted(s, at):
    """The "..." word starting at s[at], and the index after it."""
    i = at + 1
    while i < len(s) and s[i] != '"':
        i += 2 if s[i] == "\\" else 1
    return unquote(s[at + 1 : i]), i + 1


def source(path):
    """The script's lines printed; an error's message, or None."""
    try:
        lines = open(path).read().split("\n")
    except OSError as e:
        return "couldn't read file \"%s\": %s" % (path, e.strerror)
    for l in lines:
        if l.startswith("error "):
            return l[6:]
        if l.startswith("silent "):
            time.sleep(float(l[7:]))
            continue
        if l.startswith("#") or l.startswith("@"):
            continue
        print(l, flush=True)
    return None


def note(mode):
    runs = os.environ.get("FAKE_VIVADO_RUNS")
    if runs:
        with open(runs, "a") as f:
            f.write(mode + "\n")


def main():
    args = sys.argv[1:]
    mode = args[args.index("-mode") + 1] if "-mode" in args else "gui"
    note(mode)
    if mode == "batch":
        print("fresh vivado", flush=True)
        src = args[args.index("-source") + 1] if "-source" in args else None
        err = source(src) if src else None
        if err:
            print("ERROR: " + err, flush=True)
            sys.exit(1)
        return
    print("****** Vivado v2025.1 (64-bit) (blit's test stand-in)", flush=True)
    for line in sys.stdin:
        m = re.match(r'set ::blit_c (")', line)
        if not m:
            continue
        cmd, after = quoted(line, m.start(1))
        n = re.search(r"\\001B(\d+)", line[after:]).group(1)
        print("\x01B" + n, flush=True)
        err = None
        s = re.search(r'\[list source (")', cmd)
        if s:
            path, _ = quoted(cmd, s.start(1))
            d = re.search(r'cd (")', cmd)
            if d and not os.path.isabs(path):
                path = os.path.join(quoted(cmd, d.start(1))[0], path)
            err = source(path)
        print(("\x01E" if err else "\x01R") + n, flush=True)
        print(err or "", flush=True)
        print("\x01Z" + n, flush=True)


main()

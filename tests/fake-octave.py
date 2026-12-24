#!/usr/bin/env python3
"""A stand-in for GNU Octave (tests/drive/octave.py): no Octave runs. What it
is asked with --eval is done as Octave's side of blit would have it
(src/editor/octavesession.cpp, matlabreport.cpp, matlabneeds.cpp):

  blit_run                a run of BLIT_STATEMENT's first word, NAME:
                          NAME.octave (else NAME.out) printed, NAME.octave.status
                          (0 if none) how it ends; NAME.png into the Plots tab
  blit_session('start'…)  kept at its prompt: tests/fake-matlab-session.py, in
                          Octave's words
  blit_start('report')    a start's report, as JSON
  names asked about       those of $FAKE_OCTAVE_LACKS ("table=datatypes parfeval=")
  pkg list                two packages

What it was started with is written down in $FAKE_OCTAVE_LOG."""

import json
import os
import re
import sys
import time

HERE = os.path.dirname(os.path.realpath(os.environ.get("FAKE_OCTAVE_PY") or __file__))
args = sys.argv[1:]
code = args[args.index("--eval") + 1] if "--eval" in args else ""
if os.environ.get("FAKE_OCTAVE_LOG"):
    with open(os.environ["FAKE_OCTAVE_LOG"], "a", encoding="utf-8") as f:
        f.write("%s|%s|%s\n" % (os.getcwd(), " ".join(a for a in args if a.startswith("--")), os.environ.get("BLIT_STATEMENT", "") if code == "blit_run" else code[:40]))


def text(path):
    try:
        with open(path, encoding="utf-8") as f:
            return f.read()
    except OSError:
        return None


if code.startswith("blit_session('start'"):
    os.environ["FAKE_OCTAVE"] = "1"
    os.execvp(sys.executable, [sys.executable, os.path.join(HERE, "fake-matlab-session.py"), code, sys.argv[0]])
if code == "blit_run":
    helpers = args[args.index("-p") + 1].split(":")
    if not os.path.isfile(os.path.join(helpers[0], "blit_run.m")):
        sys.exit("error: 'blit_run' undefined")
    name = re.match(r"\w+", os.environ["BLIT_STATEMENT"]).group(0)
    said = text(name + ".octave")
    sys.stdout.write(said if said is not None else text(name + ".out") or "")
    status = int(text(name + ".octave.status") or 0)
    plots = os.environ.get("BLIT_PLOTS", "")
    if not status and "blit_figures" in os.environ["BLIT_STATEMENT"] and os.path.isfile(name + ".png") and os.path.isdir(plots):
        at = os.path.join(plots, "%d-%d-1" % (time.time() * 1000, os.getpid()))
        with open(at + ".title", "w", encoding="utf-8") as f:
            f.write("Figure 1: " + name)
        with open(name + ".png", "rb") as r, open(at + ".part", "wb") as f:
            f.write(r.read())
        os.rename(at + ".part", at + ".png")
    sys.exit(status)
if code == "blit_start('report')":
    bare = "--norc" in args
    time.sleep(0 if bare else 0.05)
    files = [] if bare else [{"path": "/home/me/.octaverc", "seconds": 0, "error": "", "lines": []}]
    with open(os.environ["BLIT_START_OUT"], "w", encoding="utf-8") as f:
        json.dump({"engine": "Octave", "version": "11.3.0", "total": 0.3 if bare else 2.5, "files": files, "folders": 2, "slow": [], "missing": ["/home/me/gone"],
                   "prefs": "", "prefs_seconds": 0, "license": [], "inuse": [], "products": 0}, f)
elif "blit-octave" in code:
    lacks = dict(w.split("=") for w in os.environ.get("FAKE_OCTAVE_LACKS", "").split())
    print("blit-octave 11.3.0")
    for n in re.findall(r"'(\w+)'", code.split("for blit_n = {")[1].split("}")[0]):
        if n in lacks:
            print("blit-lacks %s %s" % (n, "The '%s' function belongs to the %s package from Octave Forge which seems not to be installed in your system." % (n, lacks[n]) if lacks[n] else ""))
    print("blit-end")
elif code == "pkg list":
    print("Package Name  | Version | Installation directory\n--------------+---------+-----------------------\n     control  |   4.1.2 | /usr/share/octave/packages/control-4.1.2\n      signal *|   1.4.6 | /usr/share/octave/packages/signal-1.4.6")
else:
    sys.exit("error: '%s' undefined" % code)

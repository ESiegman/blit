#!/usr/bin/env python3
"""A stand-in for `matlab -batch STATEMENT` and `octave-cli --eval STATEMENT`
(tests/drive/wavelines.py), its name first: no MATLAB runs. The statement is the one blit
writes for a model (wave_model_statement, src/editor/wavemodel.cpp): the
numbers of its file are read, the function's lines that begin "%py" are run
as Python with them (`x` the first input, `y` the second; `out` what it
gives), and that is written where MATLAB would write it. A function with no
such line ends as MATLAB does on an error. The options it was given are
written down in $FAKE_M_LOG."""

import os
import re
import sys

program, option, statement = sys.argv[1:4]
with open(os.environ["FAKE_M_LOG"], "a", encoding="utf-8") as f:
    f.write("%s %s\n" % (program, option))
folder = re.search(r"addpath\('([^']*)'\)", statement).group(1)
name = re.search(r"double\((\w+)\(", statement).group(1)
source, to = re.findall(r"fopen\('([^']*)'", statement)
with open(source, encoding="utf-8") as f:
    rows = [[float(w) for w in l.split()] for l in f]
with open(os.path.join(folder, name + ".m"), encoding="utf-8") as f:
    code = [m.group(1) for l in f for m in [re.match(r"%py (.*)", l)] if m]
if not code:
    sys.exit("Unrecognized function or variable 'taps'.")
names = dict(zip(("x", "y"), map(list, zip(*rows))))
exec("\n".join(code), names)
with open(to, "w", encoding="utf-8") as f:
    f.writelines("%.17g\n" % v for v in names["out"])

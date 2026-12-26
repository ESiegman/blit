#!/usr/bin/env python3
"""A stand-in for MATLAB's `mlint` (tests/drive/matlabcode.py), and what
fake-matlab-session.py's checkcode says: a few of its messages found by
patterns, printed as `mlint FILE -id -severity -fix` prints them, on stderr
as it does. FAKE_MLINT_LOG: the files it was given, a line each, with how
many bytes they had. FAKE_MLINT_HOLD: it says nothing until there is a file of
that name.
"""

import os
import re
import sys
import time


def code_of(line):
    """The line without its comment (no ' transposes here)."""
    out, quote = "", ""
    for c in line:
        if quote:
            quote = "" if c == quote else quote
        elif c in "'\"":
            quote = c
        elif c == "%":
            break
        out += c
    return out


def held(line, whole, id):
    m = re.search(r"%#ok(<([^>]*)>)?", line)
    return id in whole or bool(m and (not m.group(1) or id in m.group(2).split(",")))


def check(text):
    lines = text.split("\n")
    whole = {i for m in re.finditer(r"%#ok<([^>]*)>", text) for i in (x[1:] for x in m.group(1).split(",") if x.startswith("*"))}
    says = []
    for n, line in enumerate(lines, 1):
        code = code_of(line).rstrip()
        if code.count("(") != code.count(")"):
            says.append((n, "L %d (C %d): NOPAR: ML3: Invalid syntax at end of line. Possibly, a ), }, or ] is missing." % (n, len(code)), []))
            continue
        m = re.match(r"\s*(\w+) = .*[^;.]$", code)
        if m and not held(line, whole, "NOPRT"):
            at = code.index("=") + 1
            says.append((n, "L %d (C %d): NOPRT: ML1: Terminate statement with semicolon to suppress output (in functions). (CAN FIX)" % (n, at),
                         ["----FIX MESSAGE<NOPRTf>  <Add a semicolon.>", "----CHANGE MESSAGE L %d (C %d);  L %d (C %d):   <;>" % (n, len(code), n, len(code) - 1)]))
        m = re.match(r"\s*if (.*) \| (.*)$", code)
        if m and not held(line, whole, "OR2"):
            a, b = m.start(1) + 1, len(code)
            says.append((n, "L %d (C %d): OR2: ML1: When both arguments are numeric scalars, consider replacing | with || for performance. (CAN FIX)" % (n, m.end(1) + 2),
                         ["----FIX MESSAGE<OR2>  <Replace | with ||>", "----CHANGE MESSAGE L %d (C %d);  L %d (C %d):  <%s || %s>" % (n, a, n, b, m.group(1), m.group(2))]))
        m = re.match(r"\s*(unused\w*) =", code)
        if m and not held(line, whole, "NASGU"):
            says.append((n, "L %d (C %d-%d): NASGU: ML1: Value assigned to variable might be unused." % (n, m.start(1) + 1, m.end(1)), []))
        m = re.match(r"\s*(\w+)\(end\+1\) =", code)
        if m and not held(line, whole, "AGROW"):
            says.append((n, "L %d (C %d-%d): AGROW: ML1: Variable appears to change size on every loop iteration. Consider preallocating for speed." % (n, m.start(1) + 1, m.end(1)), []))
        m = re.search(r"\((find\((.*?)\))\)", code)
        if m and not held(line, whole, "FNDSB"):
            says.append((n, "L %d (C %d-%d): FNDSB: ML1: To improve performance, use logical indexing instead of FIND. (CAN FIX)" % (n, m.start(1) + 1, m.start(1) + 4),
                         ["----FIX MESSAGE<FNDSB>  <Use logical indexing>", "----CHANGE MESSAGE L %d (C %d);  L %d (C %d):  <%s>" % (n, m.start(1) + 1, n, m.end(1), m.group(2))]))
    return "".join("\n".join([said] + fix) + "\n" for _, said, fix in says)


if __name__ == "__main__":
    file = sys.argv[1]
    with open(file) as f:
        text = f.read()
    if os.environ.get("FAKE_MLINT_LOG"):
        with open(os.environ["FAKE_MLINT_LOG"], "a") as f:
            f.write("%s %d %s\n" % (file, len(text), " ".join(sys.argv[2:])))
    while os.environ.get("FAKE_MLINT_HOLD") and not os.path.exists(os.environ["FAKE_MLINT_HOLD"]):
        time.sleep(0.01)
    if os.environ.get("FAKE_MLINT_FAILS"):
        sys.exit(sys.stderr.write(os.environ["FAKE_MLINT_FAILS"] + "\n") and 1)
    sys.stderr.write(check(text))

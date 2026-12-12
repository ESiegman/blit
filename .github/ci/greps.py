#!/usr/bin/env python3
"""What blit does in one place only: .github/ci/greps.py

Each rule names a pattern that may appear only in the files that are the
one place for it (so that a fix there reaches every use), and fails for
any other file of src/ that has it, with the place to use instead.
"""

import os
import re
import sys

RULES = [
    # Quoting for sh: shell.hpp's sh_quote, sh_word, sh_join.
    (re.compile(r"\"'\\\\''\""), {"src/shell.cpp"}, "quotes for sh by hand: use sh_quote, sh_word or sh_join (shell.hpp)"),
]


def main():
    top = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    bad = 0
    for root, _, files in os.walk(os.path.join(top, "src")):
        for f in sorted(files):
            if not f.endswith((".cpp", ".hpp", ".h", ".m", ".c")):
                continue
            path = os.path.join(root, f)
            rel = os.path.relpath(path, top)
            text = open(path, errors="ignore").read()
            for pattern, allowed, why in RULES:
                if rel in allowed:
                    continue
                for m in pattern.finditer(text):
                    line = text.count("\n", 0, m.start()) + 1
                    print(f"{rel}:{line}: {why}")
                    bad += 1
    print(f"{bad} found")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

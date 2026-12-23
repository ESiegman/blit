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
    (re.compile(r"\"'\\\\''\""), {"src/base/shell.cpp"}, "quotes for sh by hand: use sh_quote, sh_word or sh_join (shell.hpp)"),
    # Starting a program: process.hpp's process_start, process_run,
    # process_start_apart (close-on-exec pipes, default signals, nothing else
    # of blit's handed over, waiting and killing done once). Besides it: the
    # part compiled into a co-simulation's firmware (cosim/blit_cosim.c),
    # which is a program of its own; a terminal's child (pty.cpp, which the agent shares: a controlling
    # terminal of its own, which posix_spawn cannot give), the agent, built
    # apart from blit, and loginpath.cpp's fork that runs blit's own code
    # before any thread has started.
    (re.compile(r"(?<![\w.>:])(?:(?:::|std::)?(?:fork|vfork|popen|posix_spawnp?)|(?:::|std::)system)\s*\("),
     {"src/base/process.cpp", "src/agentcore/pty.cpp", "src/agent/blit-agent.cpp", "src/editor/loginpath.cpp", "src/editor/cosim/blit_cosim.c"},
     "starts a program by hand: use process_start, process_run or process_start_apart (process.hpp)"),
    # A pipe: process.hpp's pipe_cloexec, close-on-exec from the start.
    (re.compile(r"(?<![\w.>:])(?:::)?pipe\s*\("),
     {"src/base/process.cpp", "src/agentcore/pty.cpp", "src/agent/blit-agent.cpp", "src/agentcore/pump.cpp"},
     "a pipe that is not close-on-exec from the start: use pipe_cloexec (process.hpp)"),
    # What a tab is: Doc::kind and its questions (app.hpp: drawn_over,
    # has_own_text, syntax_wanted, restorable), not a list of the views at
    # each place (lists that each left out a different one).
    (re.compile(r"(?:(?:\|\||&&)\s*!?\s*(?:\w+(?:\.|->))+(?:term|prof|trace|md|image|pdf|table|wave)\b(?!\s*(?:\.|->|\())[^\n;]*?){3}"),
     {"src/app/app.hpp"},
     "a list of the tab views: ask Doc::kind, drawn_over or has_own_text (app.hpp)"),
]


# The rules that look at the text as it is (a string's own quotes); the
# others look at the code alone, comments and strings blanked out.
IN_TEXT = {RULES[0][0]}

STRIP = re.compile(r'//[^\n]*|/\*.*?\*/|R"([^(\s]*)\(.*?\)\1"|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)


def code_of(text):
    """The text with its comments and string and character literals blanked
    (their newlines kept, so that line numbers stay right)."""
    return STRIP.sub(lambda m: re.sub(r"[^\n]", " ", m.group(0)), text)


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
            code = code_of(text)
            for pattern, allowed, why in RULES:
                if rel in allowed:
                    continue
                for m in pattern.finditer(text if pattern in IN_TEXT else code):
                    line = text.count("\n", 0, m.start()) + 1
                    print(f"{rel}:{line}: {why}")
                    bad += 1
    print(f"{bad} found")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

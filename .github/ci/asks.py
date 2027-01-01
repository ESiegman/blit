#!/usr/bin/env python3
"""A wrong value keeps the question's line open: .github/ci/asks.py

What is typed in a question of blit's own (Status::ask and the like) is
checked by the answer it is given to. Where it will not do, the answer
returns why, and the line stays open with what was typed and the reason
under it; a message in its place leaves the user to type it all again. So
this fails for an answer that says something and stops: notify() (or a
host's say()) with a warning's level, or returned.

An answer may still have something to say that no other value would mend (a
tab closed meanwhile, a program still running): it says so and returns "",
written as `return status_.notify(WHY, 1), std::string();`.

Seen are the answers themselves, written in the question's call or named
just before it. What an answer calls says it with Status::refuse, and a job
it starts with Status::ask_again.
"""

import os
import re
import sys

ASKS = re.compile(r"(?<=[.>])(ask|ask_hidden|ask_file|ask_folder|ask_text|ask_save|choose_typed)\(|(?<![\w:])(find_choose|find_ask_hidden|find_take_typed)\(")
LAMBDA = re.compile(r"\[[^\[\]\n]*\]\s*\(([^()]*(?:\([^()]*\)[^()]*)*)\)\s*(?:mutable\s*)?(?:->[^{;]+)?\{")
SAYS = re.compile(r"(return\s+)?(?:\w+(?:\(\))?(?:\.|->))*(?:notify|say)\(")


def skip(text, i):
    """Past the string, character or comment that starts at i; i where none does."""
    c = text[i]
    if text.startswith('R"', i):
        end = ")" + re.match(r'R"([^(]*)\(', text[i:]).group(1) + '"'
        return text.index(end, i) + len(end)
    if c == '"' or (c == "'" and not text[i - 1].isalnum()):
        j = i + 1
        while text[j] != c:
            j += 2 if text[j] == "\\" else 1
        return j + 1
    if text.startswith("//", i):
        return text.find("\n", i) if "\n" in text[i:] else len(text)
    if text.startswith("/*", i):
        return text.index("*/", i) + 2
    return i


def match(text, i):
    """Where the bracket at i is closed."""
    depth = 0
    while True:
        j = skip(text, i)
        if j != i:
            i = j
            continue
        depth += {"(": 1, "[": 1, "{": 1, ")": -1, "]": -1, "}": -1}.get(text[i], 0)
        if not depth:
            return i
        i += 1


def starts(text, i):
    return text[i] == "[" and not (text[i - 1].isalnum() or text[i - 1] in "_)]")


def lambdas(text, lo, hi):
    """Those not inside another, each as its parameters and its body's place."""
    i = lo
    while i < hi:
        j = skip(text, i)
        m = LAMBDA.match(text, i) if j == i and starts(text, i) else None
        if m:
            j = match(text, m.end() - 1) + 1
            yield m.group(1), m.end(), j - 1
        i = max(j, i + 1)


def wrong(text, lo, hi):
    """The messages of an answer's own that stop it (not those of a job it starts)."""
    i = lo
    while i < hi:
        j = skip(text, i)
        if j != i:
            i = j
            continue
        m = LAMBDA.match(text, i) if starts(text, i) else None
        if m:
            i = match(text, m.end() - 1) + 1
            continue
        m = SAYS.match(text, i) if not (text[i - 1].isalnum() or text[i - 1] in "_.>") else None
        if not m:
            i += 1
            continue
        end = match(text, m.end() - 1)
        warns = re.search(r",\s*(?:[12]|kError)\s*$", text[m.end():end])
        done = m.group(1) and re.match(r"\s*,\s*std::string\(\)\s*;", text[end + 1:])
        stops = re.match(r"\s*;\s*(?:return\b|else\b|\})", text[end + 1:]) or end + 1 >= hi
        if (m.group(1) or (warns and stops)) and not done:
            yield i
        i = end + 1


def answers(text):
    for call in ASKS.finditer(text):
        line = text[text.rfind("\n", 0, call.start()) + 1:call.start()]
        if "//" in line or re.search(r"\b(void|bool|AskTake)\s+$", line):
            continue  # (in a comment, or a function's own first line)
        open_ = call.end() - 1
        close = match(text, open_)
        here = [(a, b) for params, a, b in lambdas(text, open_ + 1, close) if "string" in params]
        named = re.search(r"(?:,\s*|\(\s*)(?:std::move\()?(\w+)\)?\s*$", text[open_:close])
        if not here and named:
            for m in re.finditer(r"\bauto\s+" + named.group(1) + r"\s*=\s*(?=\[)", text[max(0, open_ - 8000):open_]):
                at = max(0, open_ - 8000) + m.end()
                here = [(a, b) for params, a, b in lambdas(text, at, match(text, at) + 200) if "string" in params][:1]
        for a, b in here:
            yield call.group(1) or call.group(2), a, b


def main():
    bad, seen = set(), 0
    for folder in ("src/app", "src/editor"):
        for name in sorted(os.listdir(folder)):
            if not name.endswith((".cpp", ".hpp")):
                continue
            path = folder + "/" + name
            with open(path, encoding="utf-8") as f:
                text = f.read()
            for asks, a, b in answers(text):
                seen += 1
                for at in wrong(text, a, b):
                    bad.add((path, text.count("\n", 0, at) + 1, asks))
    for path, line, asks in sorted(bad):
        print(f"{path}:{line}: the answer of {asks}() is refused by a message: return why instead, and the line stays open "
              "(a reason no other value would mend: `return status_.notify(WHY, 1), std::string();`)")
    print(f"{seen} answers, {len(bad)} refused by a message")
    return 1 if bad or not seen else 0


if __name__ == "__main__":
    sys.exit(main())

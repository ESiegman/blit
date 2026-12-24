#!/usr/bin/env python3
"""The manual's reference pages: docs/generate.py BLIT [--check]

BLIT is a Debug build's program; it is asked for what it has (`blit --clean
--reference`: every command with its keys, every setting, every function of
the Lua API), or, with "-" for BLIT, that is read from standard input:

    tests/isolated.py run build-debug/blit --clean --reference | docs/generate.py -

What is written:
  docs/commands.md     the part under "Every command", between its two marks;
                       what each command does is in src/app/commanddocs.txt
  docs/lua.md          the Lua API, from the LuaDocs beside its functions
                       (src/editor/luaapi*.cpp)
  init.example.lua     every setting at its default, with what it does
                       (src/core/settingdocs.cpp)

With --check nothing is written. Either way it prints what is wrong and
exits 1: a command, setting or Lua function with no description, a
description of something blit doesn't have, and, with --check, a page that is
not what would be written (ctest runs that: "manualpages").
"""

import json
import os
import re
import subprocess
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
WORDS = "src/app/commanddocs.txt"
BEGIN = "<!-- Written by docs/generate.py: what follows is not edited by hand. -->"
END = "<!-- The end of what docs/generate.py writes. -->"


def read(root, rel):
    try:
        with open(os.path.join(root, rel), encoding="utf-8") as f:
            return f.read()
    except FileNotFoundError:
        return ""


# Commands -------------------------------------------------------------------
def command_words(text, problems):
    """What each command does, by its title: a line each, "Title -- What it does."."""
    words, before = {}, ""
    for n, line in enumerate(text.splitlines(), 1):
        if not line or line.startswith("#"):
            continue
        title, sep, about = line.partition(" -- ")
        if not sep or not about.strip():
            problems.append("%s:%d: not \"Title -- What it does.\": %s" % (WORDS, n, line))
            continue
        if title in words:
            problems.append("%s:%d: %s is described twice" % (WORDS, n, title))
        elif title < before:
            problems.append("%s:%d: out of order: %s goes before %s" % (WORDS, n, title, before))
        words[title] = about.strip()
        before = max(before, title)
    return words


def cell(s):
    return s.replace("|", "\\|")


def code(s):
    """s as code in a table's cell (with a backtick in it, in two)."""
    return ("`` %s ``" if "`" in s else "`%s`") % cell(s)


def chords(keys):
    return " or ".join(code(k) for k in keys.split("\n") if k)


def commands_part(ref, words, problems):
    mac = {c["title"]: c["keys"] for c in ref["mac"]}
    other = {c["title"]: c["keys"] for c in ref["other"]}
    order = list(dict.fromkeys(list(mac) + list(other)))
    for t in order:
        if t not in words:
            problems.append("the command \"%s\" has no description: add \"%s -- What it does.\" to %s, in its alphabetical place" % (t, t, WORDS))
    for t in words:
        if t not in mac and t not in other:
            problems.append("%s: there is no command \"%s\"" % (WORDS, t))
    menu, group_of, groups = {}, {}, {"": "Finding commands and files"}
    for m in ref["menu"]:
        if not m["command"]:
            if len(m["keys"]) == 1:
                groups[m["keys"]] = m["label"][:1].upper() + m["label"][1:]
        elif m["command"] not in menu:
            menu[m["command"]] = m["keys"]
            group_of[m["command"]] = m["keys"][0] if len(m["keys"]) > 1 else ""
    place = {t: i for i, t in enumerate(menu)}
    out = []
    for g in list(groups) + [None]:
        rows = sorted((t for t in order if group_of.get(t) == g), key=lambda t: place.get(t, len(place)))
        if not rows:
            continue
        if g is None:
            out.append("### Outside the command menu\n")
        elif g:
            out.append("### `\\%s`: %s\n" % (g, groups[g]))
        else:
            out.append("### %s\n" % groups[g])
        out.append("| Command | Menu | macOS | Linux | What it does |\n|---|---|---|---|---|")
        for t in rows:
            keys = menu.get(t, "").replace(" ", "Space")
            only = "" if t in mac and t in other else " (macOS)" if t in mac else " (Linux)"
            out.append("| %s | %s | %s | %s | %s |" % (
                cell(t) + only, code("\\" + keys) if keys else "", chords(mac.get(t, "")), chords(other.get(t, "")), cell(words.get(t, ""))))
        out.append("")
    return "\n".join(out)


def between(page, part, problems):
    a, b = page.find(BEGIN), page.find(END)
    if a < 0 or b < a:
        problems.append("docs/commands.md: the marks \"%s\" and \"%s\" are not both there" % (BEGIN, END))
        return page
    return page[:a] + BEGIN + "\n\n" + part + "\n" + page[b:]


# The Lua API ----------------------------------------------------------------
def type_and_words(s):
    """A field's type and the words after it: the type ends at the first blank
    outside brackets and quotes that neither follows , : or | nor precedes |."""
    depth, quote = 0, ""
    for i, c in enumerate(s):
        if quote:
            quote = "" if c == quote else quote
        elif c in "\"'":
            quote = c
        elif c in "([{<":
            depth += 1
        elif c in ")]}>":
            depth -= 1
        elif c == " " and depth == 0 and s[i - 1] not in ",:|" and s[i + 1:i + 2] != "|":
            return s[:i], s[i + 1:].strip()
    return s, ""


def signature(name, kind):
    """`name` with its type, a function as it is called: name(a: string): boolean."""
    optional = re.fullmatch(r"\((fun\(.*)\)\?", kind)
    if optional:
        kind = optional.group(1)
    if not kind.startswith("fun("):
        return "%s: %s" % (name, kind)
    if not name.endswith("]"):
        kind = re.sub(r"^fun\(self(, )?", "fun(", kind)
    return name + kind[3:]


def types_part(types, where, problems):
    """The objects an area's functions take and give ("---@class" and "---@field" lines)."""
    out, data = [], []

    def flush():
        if data:
            out.append("- Its values: " + ", ".join(code_line(d) for d in data) + ".")
            data.clear()

    for line in types.splitlines():
        m = re.match(r"---@(class|field|alias|operator) (.*)", line)
        if not m:
            continue
        what, rest = m.groups()
        if what == "class":
            flush()
            name, _, parent = rest.partition(":")
            out.append("\n### %s\n" % name.strip())
            if parent.strip():
                out.append("All that `%s` has, and:\n" % parent.strip())
        elif what == "alias":
            flush()
            name, _, kind = rest.partition(" ")
            out.append("\n### %s\n\n`%s`" % (name, signature(name, kind)))
        elif what == "field":
            name, _, kind = rest.partition(" ")
            kind, about = type_and_words(kind)
            optional = name.endswith("?") or (kind.startswith("(") and kind.endswith("?"))
            method = re.match(r"\(?fun\(", kind)
            if method and not about:
                problems.append("the Lua function %s of %s has no description (its ---@field line in src/editor/luaapi*.cpp)" % (name, where))
            if about:
                flush()
                dot = ":" if kind.startswith("fun(self") else ""
                out.append("- %s: %s" % (code_line(dot + signature(name.rstrip("?") if method else name, kind)) + (" (may be left out)" if optional and method else ""), about))
            else:
                data.append(signature(name, kind))
    flush()
    return "\n".join(out)


def code_line(s):
    return "`` %s ``" % s if "`" in s else "`%s`" % s


def lua_page(ref, problems):
    there = {}
    areas = ref["lua"]
    names = {a["name"] for a in areas if a["name"]}
    out = [
        "# The Lua API",
        "",
        BEGIN,
        "",
        "Every function and value scripts have, area by area. [Settings and plugins](plugins.md#scripts-and-plugins)",
        "says how scripts are loaded and shows them at work. A type ending in `?` may be nil, and an argument ending",
        "in `?` may be left out; `A[]` is a list of A.",
        "",
        "On this page: " + " · ".join("[%s](#%s)" % ("blit." + a["name"] if a["name"] else "blit", "blit" + a["name"].lower()) for a in areas),
        "",
    ]
    for a in areas:
        table = "blit." + a["name"] if a["name"] else "blit"
        if not a["about"].strip():
            problems.append("the Lua table %s has no description (its LuaDocs in src/editor/luaapi*.cpp)" % table)
        documented = {d["name"] for d in a["list"] if d["name"]}
        live = {n[:-2] if n.endswith("()") else n for n in a["there"]}
        missing = live - documented - (names if not a["name"] else set())
        for n in sorted(missing):
            problems.append("%s.%s has no description: add it to %s's LuaDocs in src/editor/luaapi*.cpp" % (table, n, table))
        for n in sorted(documented - live):
            problems.append("%s.%s is described in src/editor/luaapi*.cpp, but scripts do not have it" % (table, n))
        out += ["## " + table, "", a["about"], ""]
        for d in a["list"]:
            name = table + ("." + d["name"] if d["name"] else "")
            if not d["about"].strip():
                problems.append("%s has no description (its LuaDocs in src/editor/luaapi*.cpp)" % name)
            out.append("- %s: %s" % (code_line(signature(name, d["type"])), d["about"]))
        objects = types_part(a["types"], table, problems)
        if objects:
            out.append(objects)
        out.append("")
    out.append(END)
    return "\n".join(out) + "\n"


# Settings -------------------------------------------------------------------
def settings_page(ref, problems):
    for s in ref["settings"]:
        if not s["about"].strip():
            problems.append("blit.opt.%s has no description: add it to src/core/settingdocs.cpp" % s["key"])
    return ref["template"]


def pages(ref, root, problems):
    """Every page's path and what it is to be."""
    words = command_words(read(root, WORDS), problems)
    return {
        "docs/commands.md": between(read(root, "docs/commands.md"), commands_part(ref, words, problems), problems),
        "docs/lua.md": lua_page(ref, problems),
        "init.example.lua": settings_page(ref, problems),
    }


def first_difference(old, new):
    a, b = old.splitlines(), new.splitlines()
    for i in range(max(len(a), len(b))):
        x, y = a[i] if i < len(a) else "(the end)", b[i] if i < len(b) else "(the end)"
        if x != y:
            return "line %d is\n    %s\n  and would be\n    %s" % (i + 1, x[:200], y[:200])
    return "the ends of the lines differ"


def main(args):
    check = "--check" in args
    args = [a for a in args if a != "--check"]
    if len(args) != 1:
        print(__doc__.strip())
        return 2
    if args[0] == "-":
        said = sys.stdin.read()
    else:
        r = subprocess.run([os.path.abspath(args[0]), "--clean", "--reference"], capture_output=True, text=True, encoding="utf-8", timeout=120)
        if r.returncode:
            print("blit --reference failed (a Debug build has it):\n" + r.stderr[-2000:])
            return 1
        said = r.stdout
    ref = json.loads(next((l for l in said.splitlines() if l.startswith("{")), "{}"))
    problems = []
    for rel, new in pages(ref, ROOT, problems).items():
        old = read(ROOT, rel)
        if old == new:
            continue
        if check:
            problems.append("%s is not what the code says (write it again with docs/generate.py, as its first comment says): %s" % (rel, first_difference(old, new)))
        else:
            with open(os.path.join(ROOT, rel), "w", encoding="utf-8", newline="\n") as f:
                f.write(new)
            print("wrote " + rel)
    for p in problems:
        print(p)
    print("%d commands, %d settings, %d Lua tables: %d problems" % (len(ref["mac"]), len(ref["settings"]), len(ref["lua"]), len(problems)))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

#!/usr/bin/env python3
# docs/generate.py against a small made-up blit: that it says so when a
# command, a setting or a Lua function has no description, when one
# describes nothing, and when a page is stale; and what it writes.
# (Its check of the real pages is the ctest "manualpages".)
import copy
import os
import sys
import tempfile

sys.dont_write_bytecode = True  # (a test writes nothing in the tree)
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "docs"))
import generate as g

REF = {
    "mac": [{"title": "Save", "keys": "Cmd+S"}, {"title": "Split | here", "keys": ""}, {"title": "Hide blit", "keys": "Cmd+H"}],
    "other": [{"title": "Save", "keys": "Ctrl+S\nCtrl+Shift+S"}, {"title": "Split | here", "keys": ""}],
    "menu": [{"keys": "f", "label": "file", "command": ""}, {"keys": "fs", "label": "save", "command": "Save"},
             {"keys": "|", "label": "split", "command": "Split | here"}],
    "settings": [{"key": "font.size", "about": "The text's size."}],
    "template": "blit.opt.font.size = 13\n",
    "lua": [
        {"name": "", "about": "All of it.", "types": "", "there": ["cmd()", "fs", "version"],
         "list": [{"name": "cmd", "type": "fun(line: string)", "about": "Runs a line."}, {"name": "version", "type": "string", "about": "The version."}]},
        {"name": "fs", "about": "Files.", "there": ["open()"],
         "list": [{"name": "open", "type": "fun(path: string, opts?: { mode?: string }): blit.File?, string?", "about": "Opens a file."}],
         "types": "---@class blit.File\n---@field path string\n---@field read fun(self, n: integer): string? Reads some of it.\n---@field on (fun(what: string): boolean)? Called when it changes.\n"},
    ],
}
WORDS = "# What each does.\nHide blit -- Hides it.\nSave -- Saves the file.\nSplit | here -- Splits.\n"
failed = 0


def check(what, ok):
    global failed
    if not ok:
        failed += 1
        print("FAILED: " + what)


def run(ref=REF, words=WORDS):
    with tempfile.TemporaryDirectory() as d:
        for rel, text in ((g.WORDS, words), ("docs/commands.md", "# Keys\n\n%s\nold\n%s\nafter\n" % (g.BEGIN, g.END))):
            os.makedirs(os.path.dirname(os.path.join(d, rel)), exist_ok=True)
            with open(os.path.join(d, rel), "w", encoding="utf-8") as f:
                f.write(text)
        problems = []
        return g.pages(ref, d, problems), problems


def changed(f):
    r = copy.deepcopy(REF)
    f(r)
    return run(r)[1]


pages, problems = run()
check("nothing wrong: " + "; ".join(problems), not problems)
page = pages["docs/commands.md"]
check("the page's own words stay", page.startswith("# Keys\n") and page.endswith(g.END + "\nafter\n") and "old" not in page)
check("a command's row", "| Save | `\\fs` | `Cmd+S` | `Ctrl+S` or `Ctrl+Shift+S` | Saves the file. |" in page)
check("a | in a cell", "| Split \\| here | `\\\\|` |  |  | Splits. |" in page)
check("a Mac's only, outside the menu", "### Outside the command menu" in page and "| Hide blit (macOS) |" in page)
lua = pages["docs/lua.md"]
check("a function as it is called", "- `blit.fs.open(path: string, opts?: { mode?: string }): blit.File?, string?`: Opens a file." in lua)
check("a value", "- `blit.version: string`: The version." in lua)
check("an object's method", "- `:read(n: integer): string?`: Reads some of it." in lua)
check("an object's value", "- Its values: `path: string`." in lua)
check("an optional function's field", "- `on(what: string): boolean` (may be left out): Called when it changes." in lua)
check("the settings' file", pages["init.example.lua"] == REF["template"])

check("a command not described", any('"Save" has no description' in p for p in run(words=WORDS.replace("Save -- Saves the file.\n", ""))[1]))
check("an empty description", any(":3: not" in p for p in run(words=WORDS.replace("Saves the file.", ""))[1]))
check("a description of no command", any('there is no command "Zap"' in p for p in run(words=WORDS + "Zap -- Zaps.\n")[1]))
check("described twice", any("described twice" in p for p in run(words=WORDS + "Split | here -- Again.\n")[1]))
check("out of order", any("out of order" in p for p in run(words=WORDS + "Hide -- Again.\n")[1]))
check("a setting not described", any("blit.opt.font.size has no description" in p for p in changed(lambda r: r["settings"][0].update(about=""))))
check("a function not described", any("blit.fs.close has no description" in p for p in changed(lambda r: r["lua"][1]["there"].append("close()"))))
check("a function with empty words", any("blit.cmd has no description" in p for p in changed(lambda r: r["lua"][0]["list"][0].update(about=""))))
check("a function that is gone", any("scripts do not have it" in p for p in changed(lambda r: r["lua"][1].update(there=[]))))
check("a method not described", any("read of blit.fs has no description" in p for p in changed(lambda r: r["lua"][1].update(types="---@class blit.File\n---@field read fun(self, n: integer): string?\n"))))
check("a table not described", any("table blit.fs has no description" in p for p in changed(lambda r: r["lua"][1].update(about=""))))
with tempfile.TemporaryDirectory() as d:
    check("no marks in the page", any("the marks" in p for p in (lambda ps: (g.pages(REF, d, ps), ps)[1])([])))

print("%d failed" % failed if failed else "all passed")
sys.exit(1 if failed else 0)

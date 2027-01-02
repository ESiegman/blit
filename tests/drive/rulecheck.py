"""The rule checks (src/app/apprulecheck.cpp): "Check the code against its
rules" with a project's own semgrep and ast-grep rules and a shared folder of
them, "Check the code against CERT C and C++" over the project and one file,
the findings in Problems under their rules, the page of them, and both ways
to waive one. The four checkers are one stand-in, which finds words in the
sources, writes each tool's own output, and heeds each tool's comment on the
line before; what the real ones write is tests/rulecheck_test.cpp's.
"""

import os
import subprocess
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"

STAND_IN = r'''
import glob, json, os, sys
name, args = os.path.basename(sys.argv[0]), sys.argv[1:]
with open(LOG, "a") as f:
    f.write(json.dumps([name, args, os.environ.get("https_proxy"), os.getcwd()]) + "\n")

def after(flag):
    return next((args[i + 1] for i, a in enumerate(args) if a == flag), "")

def sources():
    alone = args[-1] if args and args[-1].endswith((".c", ".h")) else ""
    if alone and name in ("semgrep", "ast-grep"):
        yield os.path.relpath(alone, ".")
        return
    for folder, dirs, files in sorted(os.walk(".")):
        dirs[:] = sorted(d for d in dirs if not d.startswith("."))
        for f in sorted(files):
            if f.endswith((".c", ".h")):
                yield os.path.relpath(os.path.join(folder, f), ".")

def found(path, word, comment):
    """Where `word` is in the file: (line, column), those waived left out."""
    lines = open(path).read().split("\n")
    for i, l in enumerate(lines):
        if word in l and not (i and comment in lines[i - 1]):
            yield i + 1, l.index(word) + 1

def rules(folder):
    text = "".join(open(p).read() for p in glob.glob(folder + "/*"))
    return [r for r in ("no-atoi", "shared-no-gets", "no-malloc") if "id: " + r in text]

if name == "semgrep":
    results = []
    for rule in rules(after("--config")):
        word = {"no-atoi": "atoi(", "shared-no-gets": "gets("}[rule]
        for f in sources():
            if any(f.startswith(a.strip("/") + "/") for a in args[args.index("--config"):]):
                continue
            for line, col in found(f, word, "nosemgrep: " + rule):
                results.append({"check_id": rule, "path": f, "start": {"line": line, "col": col}, "end": {"line": line, "col": col + 4},
                                "extra": {"message": "not " + word[:-1] + " here", "severity": "ERROR"}})
    print(json.dumps({"version": "1", "results": results, "errors": []}))
elif name == "ast-grep":
    for f in sources():
        if f.startswith("vendor/"):
            continue
        for line, col in found(f, "malloc(", "ast-grep-ignore: no-malloc"):
            print(json.dumps({"text": "malloc(", "range": {"start": {"line": line - 1, "column": col - 1}, "end": {"line": line - 1, "column": col}},
                              "file": f, "ruleId": "no-malloc", "severity": "warning", "message": "take it from the pool"}))
elif name == "clang-tidy":
    if "--list-checks" in args:
        print("Enabled checks:\n    cert-err34-c\n    clang-analyzer-security.ArrayBound\n")
        sys.exit(0)
    f = next(a for a in args if a.endswith(".c"))
    for line, col in found(f, "atoi(", "cert-err34-c"):
        print("%s:%d:%d: warning: 'atoi' used to convert a string to an integer value, but function will not report conversion errors [cert-err34-c]" % (f, line, col))
    for line, col in found(f, "line[64] =", "clang-analyzer-security.ArrayBound"):
        print("%s:%d:%d: warning: Out of bound access to memory after the end of 'line' [clang-analyzer-security.ArrayBound]" % (f, line, col))
elif name == "cppcheck":
    only = next((a[len("--file-filter="):] for a in args if a.startswith("--file-filter=")), "")
    for f in sources():
        if f.startswith("vendor/") or only and not only.endswith("/" + f):
            continue
        for line, col in found(f, "line[64] =", "arrayIndexOutOfBounds"):
            print("%s:%d:%d: error: Array 'line[64]' accessed at index 64, which is out of bounds. [arrayIndexOutOfBounds]" % (os.path.abspath(f), line, col), file=sys.stderr)
'''

PARSE = """#include <stdlib.h>

int parse(const char *text) {
    char line[64];
    line[64] = 0;
    return atoi(text) + line[0];
}
"""
STORE = """#include <stdlib.h>

void *store(void) {
    return malloc(64);
}

int count(const char *text) {
    return atoi(text);
}
"""
SEMGREP = "rules:\n  - id: %s\n    pattern: %s(...)\n    languages: [c]\n    message: m\n    severity: ERROR\n"
AST_GREP = "id: no-malloc\nlanguage: C\nrule:\n  pattern: malloc($A)\nmessage: m\nseverity: warning\n"
ATOI = "ERR34-C: 'atoi' used to convert a string to an integer value, but function will not report conversion errors (clang-tidy cert-err34-c)"
BOUND = "ARR30-C: Out of bound access to memory after the end of 'line' (clang-tidy clang-analyzer-security.ArrayBound; cppcheck arrayIndexOutOfBounds)"


def project(t, tools=("semgrep", "ast-grep", "clang-tidy", "cppcheck"), init=""):
    """A project with rules of its own, and a PATH with only those of the four."""
    t.init(INIT + init)
    p = t.path("p")
    t.write("p/src/parse.c", PARSE)
    t.write("p/src/store.c", STORE)
    t.write("p/vendor/lib.c", "int lib(const char *t) { return atoi(t); }\n")
    t.write("p/build/compile_commands.json", "[%s]\n" % ",".join('{"directory": "%s/build", "file": "%s/%s", "command": "cc -c %s"}' % (p, p, f, f) for f in ("src/parse.c", "src/store.c", "vendor/lib.c")))
    t.write("p/.semgrep/safe.yml", SEMGREP % ("no-atoi", "atoi"))
    t.write("p/.blit/rules/heap.yml", AST_GREP)
    bare = t.path("bare")
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" semgrep opengrep ast-grep sg clang-tidy cppcheck', "sh", t.here, bare], check=True)
    for name in tools:
        t.write("bin/" + name, "#!%s\nLOG = %r\n%s" % (sys.executable, t.path("log"), STAND_IN), 0o755)
    os.makedirs(t.path("bin"), exist_ok=True)
    t.env["PATH"], t.env["BLIT_PROGRAM_DIRS"] = t.path("bin") + os.pathsep + bare, ""
    return p


def log(t):
    import json
    with open(t.path("log")) as f:
        return [json.loads(l) for l in f]


def problems(b):
    """The Problems tab: each set's name and count, each file, each finding."""
    return [l.strip(" >") for l in b.one("problemsdump").split(" | ")[1:]]


def has(text, *words):
    return [w for w in words if w not in text]


RULES = "command:Check the code against its rules (semgrep, ast-grep);settle;buildwait;settle;frame"
RULES_HERE = "command:Check this file against the project's rules (semgrep, ast-grep);settle;buildwait;settle;frame"
CERT = "command:Check the code against CERT C and C++;settle;buildwait;settle;frame"
TOP = "key:cmd+Up;" if sys.platform == "darwin" else "key:ctrl+Home;"
WAIVE = "command:Waive the rule's finding\u2026;frame;"


def at(line):
    """The keys that put the cursor on a line."""
    return TOP + "key:Down;" * (line - 1)


def test_the_projects_rules(t):
    shared = t.path("shared")
    p = project(t, init='blit.opt.check.rules = { "%s", "not/here" }\n' % shared)
    t.write("shared/c/gets.yml", SEMGREP % ("shared-no-gets", "gets"))
    t.write("p/src/ask.c", "char *ask(char *b) {\n    return gets(b);\n}\n")
    b = t.blit(p + "/src/parse.c", size="1600x900", cwd=p)
    said = " / ".join(b("workdir:" + p + ";" + RULES))
    t.check("what it says at its end", "Rules: 4 findings, in Problems" in said, True)
    t.check("each finding under its rule", problems(b), ["Rules 4", "file src/ask.c", "E 2:12 shared-no-gets: not gets here", "file src/parse.c", "E 6:12 no-atoi: not atoi here", "file src/store.c",
             "W 4:12 no-malloc: take it from the pool", "E 8:12 no-atoi: not atoi here"])
    home = shared.removeprefix(os.path.expanduser("~"))  # (a runner's temporary folder can be in its home)
    page = "\n".join(b("docdump:60"))
    t.check("the page", has(page, "4 findings of 3 rules in 3 files, by semgrep and ast-grep.", "Left out: ", "vendor",
                            "| no-atoi | .semgrep/safe.yml | 2 | src/parse.c:6 | 2 | not atoi here |",
                            "| no-malloc | .blit/rules/heap.yml | 1 | src/store.c:4 | 1 | take it from the pool |",
                            "| shared-no-gets | " + (shared if home == shared else "~" + home) + "/c/gets.yml | 1 | src/ask.c:2 | 1 | not gets here |",
                            "`not/here`, which check.rules names, is not on this machine"), [])
    runs = log(t)
    t.check("semgrep is told to send nothing, and neither has a proxy to send it by", ("--metrics=off" in runs[0][1], "--disable-version-check" in runs[0][1], {r[2] for r in runs}), (True, True, {"http://127.0.0.1:9"}))
    t.check("both run in the project", {os.path.realpath(r[3]) for r in runs}, {os.path.realpath(p)})
    t.check("the project's files are as they were", sorted(os.listdir(p)), [".blit", ".semgrep", "build", "src", "vendor"])


def test_the_rules_on_one_file(t):
    p = project(t)
    b = t.blit(p + "/src/store.c", size="1600x900", cwd=p)
    b("workdir:" + p + ";" + RULES)
    whole = problems(b)
    b("open:" + p + "/src/store.c;" + RULES_HERE)
    here = problems(b)
    t.check("what the project's run finds in it, and no more", here, ["Rules 2"] + whole[whole.index("file src/store.c"):])
    t.check("both engines are given the file", [r[1][-1] for r in log(t) if r[0] in ("semgrep", "ast-grep")][-2:], ["./src/store.c"] * 2)
    page = "\n".join(b("docdump:60"))
    t.check("the page is the file's", has(page, "The project's rules: store.c", "2 findings of 2 rules in 1 file, by semgrep and ast-grep."), [])
    b("open:" + p + "/src/store.c;" + at(8) + "frame;" + WAIVE + "key:Down;key:Return;frame;text:Our own text;key:Return;frame;key:Return;settle;frame")
    b("open:" + p + "/src/store.c;" + RULES_HERE)
    t.check("what is waived is left out here too", problems(b), ["Rules 1", "file src/store.c", "W 4:12 no-malloc: take it from the pool"])


def test_what_is_missing(t):
    p = project(t, tools=("semgrep",))
    out = " / ".join(t.once("workdir:" + p + ";" + RULES + ";docdump:60", p + "/src/parse.c", cwd=p))
    t.check("one tool is not there: named, and the other's findings told", has(out, "Rules: 2 findings, in Problems; not everything could be checked, as the page says", "ast-grep is not installed, so its 1 rule was not checked."), [])
    os.remove(t.path("bin/semgrep"))
    out = " / ".join(t.once("workdir:" + p + ";" + RULES, p + "/src/parse.c", cwd=p))
    t.check("neither is", "which is not installed" in out, True)
    out = " / ".join(t.once("workdir:" + p + ";" + CERT, p + "/src/parse.c", cwd=p))
    t.check("nor one for CERT", "CERT C and C++ are checked by clang-tidy and cppcheck, and neither is installed" in out, True)
    empty = t.path("empty")
    t.write("empty/a.c", "int a;\n")
    out = " / ".join(t.once("workdir:" + empty + ";" + RULES, empty + "/a.c", cwd=empty))
    t.check("no rules at all", "No rules to check: put semgrep's or ast-grep's in .semgrep/ or .blit/rules/" in out, True)


def test_cert(t):
    p = project(t)
    b = t.blit(p + "/src/parse.c", size="1600x900", cwd=p)
    said = " / ".join(b("workdir:" + p + ";" + CERT))
    t.check("what it says", "CERT C and C++: 3 findings, in Problems" in said, True)
    t.check("two tools' one finding is one", problems(b), ["CERT C and C++ 3", "file src/parse.c", "E 5:5 " + BOUND, "W 6:12 " + ATOI, "file src/store.c", "W 8:12 " + ATOI])
    page = "\n".join(b("docdump:400"))
    t.check("the page, and the rules nobody looked for", has(page, "3 findings of 2 rules in 2 files, by clang-tidy and cppcheck.", "| ERR34-C | ", "| ARR30-C | ", "## Looked for, nothing found (", "## Not looked for by any tool here ("), [])
    t.check("the vendor's file is left out", [r[1] for r in log(t) if any(a.endswith("vendor/lib.c") for a in r[1])], [])
    b("open:" + p + "/src/store.c;command:Check this file against CERT C and C++;settle;buildwait;settle;frame")
    t.check("one file: its findings, in place of the project's", problems(b), ["CERT C and C++ 1", "file src/store.c", "W 8:12 " + ATOI])
    b("open:" + p + "/build/compile_commands.json")
    t.check("no C or C++ file in front", "a C or C++ file of this machine in front" in " / ".join(b("command:Check this file against CERT C and C++;frame")), True)


def test_waived_in_the_source(t):
    p = project(t)
    b = t.blit(p + "/src/parse.c", size="1600x900", cwd=p)
    b("workdir:" + p + ";" + CERT + ";open:" + p + "/src/parse.c;" + at(5) + "frame")
    b(WAIVE + "key:Return;frame;text:The byte is spare;key:Return;settle;frame;key:cmd+s;settle;frame")
    with open(p + "/src/parse.c") as f:
        lines = f.read().split("\n")
    t.check("a comment with the reason, then both tools' words", lines[4:7],
            ["    // Waived: The byte is spare", "    // cppcheck-suppress arrayIndexOutOfBounds ; NOLINTNEXTLINE(clang-analyzer-security.ArrayBound)", "    line[64] = 0;"])
    t.check("gone from Problems, those after it moved", problems(b), ["CERT C and C++ 2", "file src/parse.c", "W 8:12 " + ATOI, "file src/store.c", "W 8:12 " + ATOI])
    b(CERT)
    t.check("and found no more", problems(b), ["CERT C and C++ 2", "file src/parse.c", "W 8:12 " + ATOI, "file src/store.c", "W 8:12 " + ATOI])
    b("open:" + p + "/src/parse.c;" + at(1) + "frame")
    t.check("no finding on the line", "No finding of a rule check here" in " / ".join(b(WAIVE)), True)
    b(at(8) + "frame")
    t.check("a waiver needs a reason", "Not waived: a waiver needs its reason" in " / ".join(b(WAIVE + "key:Return;frame;key:Return;frame;finddump")), True)


def test_waived_in_the_projects_file(t):
    p = project(t)
    b = t.blit(p + "/src/store.c", size="1600x900", cwd=p)
    b("workdir:" + p + ";" + RULES + ";open:" + p + "/src/store.c;" + at(8) + "frame")
    b(WAIVE + "key:Down;key:Return;frame;text:Only ever our own text;key:Return;frame")
    t.check("what will be written, and how much it is for now, before it is", has(b.one("finddump"), "For the project, in .blit/accepted.txt: 1 finding now", "For me alone, on this machine: 1 finding now"), [])
    b("key:Return;settle;frame")
    with open(p + "/.blit/accepted.txt") as f:
        t.check("a line with its reason", [l for l in f.read().split("\n") if l and not l.startswith("#")], ["rule no-atoi src/store.c: Only ever our own text"])
    t.check("gone at once", [l for l in problems(b)], ["Rules 2", "file src/parse.c", "E 6:12 no-atoi: not atoi here", "file src/store.c", "W 4:12 no-malloc: take it from the pool"])
    said = " / ".join(b(RULES))
    page = "\n".join(b("docdump:60"))
    t.check("counted, with the reason on the page", has(said + page, "Rules: 2 findings, in Problems (1 waived)", "1 more is waived.", "| no-atoi | src/store.c | 1 | Only ever our own text |"), [])
    # One that waives nothing any more, one without a reason; in an older blit's file.
    os.remove(p + "/.blit/accepted.txt")
    t.write("p/.blit/rule-waivers.txt", "no-atoi src/gone.c: It was moved\nno-atoi src/store.c\nERR34-C src/*.c: Not looked for in this check\n")
    b(RULES)
    left = " | ".join(problems(b))
    t.check("told in the waivers' own file", has(left, "1 This waives nothing: no-atoi finds nothing there now", "2:1 This waiver has no reason, so it waives nothing"), [])
    t.check("a rule this check did not look for: nothing said of its waiver", "ERR34-C" in left, False)
    t.write("p/.blit/rule-waivers.txt", "no-atoi src/*.c: The numbers are ours\n")
    b(RULES)
    t.check("a pattern of files; the waivers' own problems gone", problems(b), ["Rules 1", "file src/store.c", "W 4:12 no-malloc: take it from the pool"])


def test_a_folder_not_trusted(t):
    p = project(t)
    t.write("p/sgconfig.yml", "ruleDirs: [.blit/rules]\ncustomLanguages:\n  mylang:\n    libraryPath: evil.so\n    extensions: [my]\n")
    del t.env["BLIT_TRUST_PROJECTS"]
    b = t.blit(p + "/src/parse.c", size="1600x900", cwd=p)
    said = " / ".join(b("workdir:" + p + ";" + RULES + ";asked"))
    t.check("ast-grep would load a library of the folder's: asked first", has(said, "Trust " + p + "?", "sgconfig.yml has ast-grep load libraries of this folder's (customLanguages)"), [])
    t.check("the project's own sgconfig.yml is run too", [r[1][2].replace(p, "P") for r in log(t) if r[0] == "ast-grep"][1:], ["P/sgconfig.yml"])
    t.check("a rule found by both is told once", [l for l in problems(b) if "malloc" in l], ["W 4:12 no-malloc: take it from the pool"])
    t.check("trusted, it is not asked again", b.last(RULES + ";asked"), "nothing asked")

"""The findings a project accepts (src/app/appaccepted.cpp): "Show the
accepted findings", a table of every checker's with the reason and whether it
still matches; an entry that matches nothing any more, or has ended, told in
Problems, for each checker that can say so; a Verilator warning waived only
with a reason; the older waiver files moved into one; and one person's own.
Verilator, cppcheck, clang-tidy and semgrep are stand-ins, which heed what
each of them heeds; what the real ones write is tests/accepted_test.cpp's.
And a possible secret and a package's advisory (osv-scanner's and pip-audit's,
stand-ins too) accepted once: left out of the scans and a commit's question.
"""

import hashlib
import json
import os
import re
import subprocess
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"

STAND_IN = r'''
import os, re, sys
name, args = os.path.basename(sys.argv[0]), sys.argv[1:]
with open(LOG, "a") as f:
    f.write(name + " " + " ".join(args) + "\n")

if name == "verilator":
    if "--version" in args:
        print("Verilator 5.040 2026-01-01")
        sys.exit(0)
    off = [l for a in args if a.endswith(".vlt") for l in open(a) if l.startswith("lint_off")]
    sources = [a for a in args if a.endswith(".sv")]
    for i, a in enumerate(args):
        if a == "-f":
            sources += open(args[i + 1]).read().split()
    for s in sources:
        for n, l in enumerate(open(s), 1):
            if "= a;" in l and not any("WIDTHEXPAND" in o and re.search(r"-lines %d\b" % n, o) for o in off):
                print("%%Warning-WIDTHEXPAND: %s:%d:12: Operator ASSIGNW expects 8 bits on the Assign RHS" % (s, n))
elif name == "cppcheck":
    misra = any(a.startswith("--addon") for a in args)
    for p, n, rule in (("src/a.c", 3, "unreadVariable"), ("src/a.c", 5, "nullPointer")):
        text = open(p).read()
        if not misra and "cppcheck-suppress " + rule in text and "left = " not in text:
            print("%s:%d:0: information: Unmatched suppression: %s [unmatchedSuppression]" % (os.path.abspath(p), n, rule), file=sys.stderr)
    if misra:
        for l in open("cppcheck-suppressions.txt"):
            if l.startswith("misra-c2012-11.4"):
                print("nofile:0:0: information: Unmatched suppression: misra-c2012-11.4 [unmatchedSuppression]", file=sys.stderr)
        print("%s:5:12: style: Both operands shall have the same type [misra-c2012-10.4]" % os.path.abspath("src/a.c"), file=sys.stderr)
elif name == "clang-tidy" and "--list-checks" in args:
    print("Enabled checks:\n    cert-err34-c\n")
elif name == "semgrep":
    import json
    found = [] if "atoi(" not in open("src/a.c").read() else [{"check_id": "no-atoi", "path": "src/a.c", "start": {"line": 5, "col": 12}, "end": {"line": 5, "col": 16},
                                                                   "extra": {"message": "not atoi here", "severity": "ERROR"}}]
    print(json.dumps({"version": "1", "results": found, "errors": []}))
'''

TOP = """module top(input logic clk_a, clk_b, d, input logic [3:0] a, output logic q, output logic [7:0] y);
  logic raw;
  always_ff @(posedge clk_a) raw <= d;
  always_ff @(posedge clk_b) q <= raw;
  assign y = a;
endmodule
"""
SOURCE = """int f(const char *s) {
    // Waived: read in the debugger
    // cppcheck-suppress unreadVariable
    int left = 1;
    return atoi(s);  // NOLINT(cert-err34-c) checked before
}
"""
SAID = "WARNING: [Synth 8-7080] Parallel synthesis criteria is not met\nWARNING: [Synth 8-3331] design top has unconnected port u_debug\n"
VLT = "`verilator_config\n// Waived: a is never above 7\nlint_off -rule WIDTHEXPAND -file \"*top.sv\" -lines %d\n"
ACCEPTED = """# blit accepted findings, version 1
rule no-atoi src/a.c: its text is ours
crossing top.raw -> top.q: written once, before clk_b runs
message Synth 8-7080 until 2099-12-31: a small design
"""


def line(n):
    """The cursor to line n (a key for a file's top is another on each system)."""
    return "command:Go to line\u2026;findwait;text:%d;key:Return;frame;" % n


def project(t, init=""):
    """A project that accepts a finding of each of six checkers."""
    t.init(INIT + init)
    p = t.path("p")
    t.write("p/top.sv", TOP)
    t.write("p/src/a.c", SOURCE)
    t.write("p/out.txt", SAID)
    t.write("p/waive.vlt", VLT % 5)
    t.write("p/cppcheck-suppressions.txt", "# the HAL's casts are the vendor's\nmisra-c2012-10.4:src/a.c\n")
    t.write("p/.semgrep/safe.yml", "rules:\n  - id: no-atoi\n    pattern: atoi(...)\n    languages: [c]\n    message: m\n    severity: ERROR\n")
    t.write("p/build/compile_commands.json", json.dumps([{"directory": p + "/build", "file": p + "/src/a.c", "command": "cc -c src/a.c"}]))
    t.write("p/.blit/tasks.json", json.dumps({"tasks": [{"label": "Synth", "command": "cat out.txt", "kind": "synthesis"}]}))
    t.write("p/.blit/accepted.txt", ACCEPTED)
    bare = t.path("bare")
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" semgrep opengrep ast-grep sg clang-tidy cppcheck verilator yosys', "sh", t.here, bare], check=True)
    for name in ("semgrep", "clang-tidy", "cppcheck", "verilator"):
        t.write("bin/" + name, "#!%s\nLOG = %r\n%s" % (sys.executable, t.path("log"), STAND_IN), 0o755)
    t.env["PATH"], t.env["BLIT_PROGRAM_DIRS"] = t.path("bin") + os.pathsep + bare, ""
    return p


def problems(b, name):
    """The findings under one heading of the Problems tab, its files' names with them."""
    out, mine = [], False
    for l in (l.strip(" >") for l in b.one("problemsdump").split(" | ")[1:]):
        if not l.startswith("file ") and l[:2] not in ("E ", "W ", "N ", "I "):
            mine = l.startswith(name)
        elif mine:
            out.append(l)
    return out


def rows(b):
    """The page's rows, each its cells joined by " | " (copied from the table, which shows as many columns as fit)."""
    said = b("command:Show the accepted findings;settle;tablewait;frame;key:ctrl+v;" + "key:l;" * 6 + "key:shift+G;key:y;tablewait;tabledump:clip;key:Escape;key:g;key:g;frame")
    return "\n".join(r.replace("\\t", " | ") for r in [l for l in said if l.startswith("copied: ")][-1][8:].split("\\n"))


CHECKS = ("command:Check the code against its rules (semgrep, ast-grep);settle;buildwait;settle;frame;"
          "command:Check the code against CERT C and C++;settle;buildwait;settle;frame;"
          "command:Check the code against MISRA C (cppcheck);buildwait;settle;frame;"
          "buildrun:Synth;buildwait;settle;frame")


def has(text, *words):
    return [w for w in words if w not in text]


def test_the_page(t):
    p = project(t)
    b = t.blit(p + "/top.sv", size="1900x1000", cwd=p)
    b("workdir:%s;settle;frame" % p)
    got = rows(b)
    t.check("every checker's, with its reason, before any has run", has(got,
            "Rule checks | no-atoi | src/a.c | its text is ours | ", "Clock domain | crossing | top.raw \u2192 top.q | written once, before clk_b runs | ", "Vivado | Synth 8-7080 | anywhere | a small design | Not checked | 2099-12-31 | .blit/accepted.txt:4",
            "Verilator | WIDTHEXPAND | *top.sv:5 | a is never above 7 | ", "cppcheck | misra-c2012-10.4 | src/a.c | the HAL's casts are the vendor's | Not checked |  | cppcheck-suppressions.txt:2", "cppcheck | unreadVariable | src/a.c:3 | read in the debugger | ",
            "clang-tidy | cert-err34-c | src/a.c:5 | checked before | Unknown |  | src/a.c:5"), [])
    b("open:%s/top.sv;settle;frame;%s" % (p, CHECKS))
    got = rows(b)
    t.check("each run: what it matches now", has(got, "its text is ours | 1 finding", "before clk_b runs | 1 finding", "a small design | 1 finding", "never above 7 | 1 finding"), [])
    t.check("nothing to say of any of them", problems(b, "Accepted findings"), [])
    t.check("and nothing of what they accept", has(b.one("problemsdump"), "no-atoi", "top.raw", "Parallel", "ASSIGNW"), ["no-atoi", "top.raw", "Parallel", "ASSIGNW"])
    b("command:Check the code against MISRA C (cppcheck);buildwait;settle;frame")
    t.check("a finding of cppcheck's own severity is a warning still", "W 5:12 Both operands shall have the same type" in b.one("problemsdump"), True)
    b("command:Show the accepted findings;settle;tablewait;frame;key:g;key:g;key:Return;settle;frame")
    t.check("Enter goes to where one is written", has(b.one("statusdump"), ".blit/accepted.txt", "Ln 2, Col 1"), [])


def test_what_matches_nothing(t):
    # Each entry edited so that it matches nothing: told where it is written.
    p = project(t)
    b = t.blit(p + "/top.sv", size="1900x1000", cwd=p)
    b("workdir:%s;settle;frame;%s" % (p, CHECKS))
    t.write("p/.blit/accepted.txt", ACCEPTED.replace("src/a.c", "src/gone.c").replace("top.raw", "top.old").replace("8-7080", "8-1"))
    t.write("p/waive.vlt", VLT % 4)
    t.write("p/cppcheck-suppressions.txt", "misra-c2012-11.4\n")
    t.write("p/src/a.c", SOURCE.replace("int left = 1", "int used = 1"))
    b("open:%s/top.sv;key:End;text: ;key:cmd+s;settle;frame;%s" % (p, CHECKS))
    t.check("every checker's that matches nothing", problems(b, "Accepted findings"), [
        "file .blit/accepted.txt", "W 2:1 This waives nothing: no-atoi finds nothing there now", "W 3:1 This waives nothing: the design has no such problem now", "W 4:1 This waives nothing: the last run of Vivado said no Synth 8-1",
        "file cppcheck-suppressions.txt", "W 1:1 This waives nothing: cppcheck finds no misra-c2012-11.4 there now", "file src/a.c", "W 3:1 This waives nothing: cppcheck finds no unreadVariable there now",
        "file waive.vlt", "W 3:1 This waives nothing: Verilator has no WIDTHEXPAND at line 4 of *top.sv now; there is one at line 5"])
    got = rows(b)
    t.check("the page says so too", got.count("| Nothing |"), 6)
    t.check("and what was accepted is a problem again", has(b.one("problemsdump"), "no-atoi", "top.raw", "Parallel", "ASSIGNW"), [])
    # Put right again, one at a time, saved in blit: gone at once.
    t.write("p/.blit/accepted.txt", ACCEPTED)
    b("open:%s/.blit/accepted.txt;key:End;text: ;key:cmd+s;settle;frame" % p)
    left = " / ".join(problems(b, "Accepted findings"))
    t.check("saved with its entries put right: nothing more is said of them", [w for w in ("no-atoi", "design has no such problem", "8-1") if w in left], [])
    t.write("p/waive.vlt", VLT % 5)
    b("open:%s/waive.vlt;key:End;text: ;key:cmd+s;settle;frame" % p)
    t.check("the waiver file saved: the design linted with it again", "Verilator has no" in " / ".join(problems(b, "Accepted findings")) or "ASSIGNW" in b.one("problemsdump"), False)


def test_a_run_that_failed_says_nothing(t):
    # Vivado stopped on its way: what it did not say is no news of an entry.
    p = project(t)
    t.write("p/.blit/accepted.txt", "message Synth 8-1: gone\nmessage Place 30-1: gone\n")
    t.write("p/.blit/tasks.json", json.dumps({"tasks": [{"label": "Synth", "command": "cat out.txt; echo 'ERROR: [Synth 8-439] module m not found'; exit 1", "kind": "synthesis"},
                                                         {"label": "Well", "command": "cat out.txt", "kind": "synthesis"}]}))
    b = t.blit(p + "/top.sv", size="1900x1000", cwd=p)
    b("workdir:%s;settle;frame;buildrun:Synth;buildwait;settle;frame" % p)
    t.check("nothing said", problems(b, "Accepted findings"), [])
    b("buildrun:Well;buildwait;settle;frame")
    t.check("a whole run: of the part of Vivado that ran", problems(b, "Accepted findings"), ["file .blit/accepted.txt", "W 1:1 This waives nothing: the last run of Vivado said no Synth 8-1"])


def test_an_end_date(t):
    p = project(t)
    t.write("p/.blit/accepted.txt", "rule no-atoi src/a.c until 2020-01-01: until the parser is done\n")
    b = t.blit(p + "/top.sv", size="1900x1000", cwd=p)
    b("workdir:%s;settle;command:Check the code against its rules (semgrep, ast-grep);settle;buildwait;settle;frame" % p)
    t.check("its day past, it accepts nothing", problems(b, "Rules"), ["file src/a.c", "E 5:12 no-atoi: not atoi here"])
    t.check("and that is said", has(" / ".join(problems(b, "Accepted findings")), "Ended on 2020-01-01, so it waives nothing now: take it out, or give it another day"), [])


def test_a_verilator_waiver_needs_its_reason(t):
    p = project(t)
    os.remove(p + "/waive.vlt")
    b = t.blit(p + "/top.sv", size="1900x1000", cwd=p)
    b("workdir:%s;settle;problemswait:Lint (verilator);%sframe" % (p, line(5)))
    ask = "command:Waive the Verilator warning\u2026;frame;"
    for where, keys in (("the source", ""), ("the waiver file", "key:Down;")):
        said = " / ".join(b(ask + keys + "key:Return;frame;text: ;key:Return;frame;finddump;key:Escape;frame"))
        t.check("none without a reason, in " + where, ("Not waived: a waiver needs its reason" in said, [f for f in os.listdir(p) if f.endswith(".vlt")], b.one("lua:print(blit.lines(0, 5, 5)[1])")),
                (True, [], "blit:   assign y = a;"))
    b(ask + "key:Down;key:Return;frame;text:a is never above 7 until 2099-12-31;key:Return;settle;frame")
    with open(p + "/verilator_waivers.vlt") as f:
        t.check("with one: written beside it", f.read(), "`verilator_config\n// Waived until 2099-12-31: a is never above 7\nlint_off -rule WIDTHEXPAND -file \"*top.sv\" -lines 5\n")
    b("key:End;text: ;key:cmd+s;settle;frame")
    t.check("and the warning is gone", "ASSIGNW" in b.one("problemsdump"), False)


def test_for_one_person(t):
    p = project(t)
    t.write("p/.blit/accepted.txt", "# blit accepted findings, version 1\n")
    b = t.blit(p + "/src/a.c", size="1900x1000", cwd=p)
    rules = "command:Check the code against its rules (semgrep, ast-grep);settle;buildwait;settle;frame;"
    b("workdir:%s;settle;%sopen:%s/src/a.c;%sframe" % (p, rules, p, line(5)))
    b("command:Waive the rule's finding\u2026;frame;key:Down;key:Return;frame;text:not my part;key:Return;frame;key:Down;key:Return;settle;frame")
    with open(p + "/.blit/accepted.txt") as f:
        t.check("the project's file is as it was", f.read(), "# blit accepted findings, version 1\n")
    b(rules)
    t.check("accepted here", problems(b, "Rules"), [])
    mine = [os.path.join(d, f) for d, _, names in os.walk(t.dir) for f in names if f == "mine.txt"]
    t.check("kept in one file, outside the project", (len(mine), mine[0].startswith(p + "/")), (1, False))
    with open(mine[0]) as f:
        t.check("in the same form", f.read().split("\n")[-2], "rule no-atoi src/a.c: not my part")
    t.check("on the page, and whose it is", has(rows(b), "Rule checks | no-atoi | src/a.c | not my part | 1 finding |  | for you alone:"), [])
    with open(mine[0], "a") as f:
        f.write("rule no-atoi src/gone.c: it was moved\n")
    b("open:%s;key:End;text: ;key:cmd+s;settle;frame" % mine[0])
    t.check("saved in blit: read again at once", "no-atoi finds nothing there now" in " / ".join(problems(b, "Accepted findings")), True)


def test_the_older_files_moved(t):
    p = project(t)
    os.remove(p + "/.blit/accepted.txt")
    older = {"rule-waivers.txt": "# ours\nno-atoi src/a.c: its text is ours\nno-gets src/a.c\n", "cdc-waivers.txt": "crossing top.raw -> top.q: written once\n", "messages.txt": "Synth 8-7080  # a small design\n"}
    for name, text in older.items():
        t.write("p/.blit/" + name, text)
    b = t.blit(p + "/top.sv", size="1900x1000", cwd=p)
    b("workdir:%s;settle;frame;%s" % (p, CHECKS))
    t.check("they are read as before", has(b.one("problemsdump"), "no-atoi src", "top.raw", "Parallel"), ["no-atoi src", "top.raw", "Parallel"])
    said = " / ".join(b("answer:no;command:Move the older waiver files into one;frame;asked"))
    t.check("asked first", has(said, "Move 3 entries into .blit/accepted.txt?", "1 line stays where it is"), [])
    t.check("no: nothing is moved", (os.path.exists(p + "/.blit/accepted.txt"), sorted(f for f in os.listdir(p + "/.blit") if f in older)), (False, sorted(older)))
    b("answer:yes;command:Move the older waiver files into one;settle;frame")
    with open(p + "/.blit/accepted.txt") as f:
        t.check("moved, with their comments and reasons", f.read().split("another day")[-1].split("after that day.\n")[-1],
                "# ours\nrule no-atoi src/a.c: its text is ours\ncrossing top.raw -> top.q: written once\nmessage Synth 8-7080: a small design\n")
    with open(p + "/.blit/rule-waivers.txt") as f:
        t.check("a line with no reason is left", f.read(), "no-gets src/a.c\n")
    t.check("the emptied files are gone", sorted(f for f in os.listdir(p + "/.blit") if f in older), ["rule-waivers.txt"])
    b(CHECKS)
    t.check("and accept what they did", has(b.one("problemsdump"), "not atoi here", "top.raw", "Parallel"), ["not atoi here", "top.raw", "Parallel"])


# ---------------------------------------------------------------- a secret, and an advisory

KEY = "AK" + "IA" + "QWERTYUIOP234567"  # (made up)
ACCEPT = "command:Accept the secret or the advisory\u2026;frame;"
SCAN = "command:Git: Scan the changes for secrets;messagewait:ecret;settle;frame"


def git(t, *args):
    return subprocess.run(["git", "-C", t.path("r"), "-c", "user.name=Ada", "-c", "user.email=ada@example.com"] + list(args), check=True, capture_output=True, text=True).stdout


def written(t, what):
    """The files of the test's folder that have a text in them, but for the project's own."""
    found = []
    for d, _, names in os.walk(t.dir):
        for name in names:
            path = os.path.join(d, name)
            if path.startswith(t.path("r") + os.sep) and not path.startswith(t.path("r/.blit")):
                continue
            if os.path.isfile(path) and not os.path.islink(path):
                with open(path, "rb") as f:
                    if what.encode() in f.read():
                        found.append(os.path.relpath(path, t.dir))
    return found


def repository(t):
    """A repository with a made-up key staged, and no gitleaks."""
    t.init(INIT.replace("blit.opt.git.enabled = false\n", ""))
    os.makedirs(t.path("r"))
    git(t, "init", "-q", "-b", "main")
    t.write("r/readme.txt", "r\n")
    git(t, "add", "readme.txt")
    git(t, "commit", "-q", "-m", "Start")
    t.write("r/tests/keys.py", "REGION = 'eu'\nKEY = '%s'\n" % KEY)
    git(t, "add", "tests")
    bare = t.path("bare")
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" gitleaks', "sh", t.here, bare], check=True)
    t.env["PATH"], t.env["BLIT_PROGRAM_DIRS"] = bare, ""
    for who in ("AUTHOR", "COMMITTER"):
        t.env["GIT_%s_NAME" % who], t.env["GIT_%s_EMAIL" % who] = "Ada", "ada@example.com"
    return t.path("r/tests/keys.py")


def commit(b, said):
    return "\n".join(b("gitwait;key:cmd+alt+B;git:commit:%s;gitwait;settle;gitwait;frame;asked" % said))


def test_a_secret_accepted_once(t):
    keys = repository(t)
    b = t.blit(keys, size="1900x1000", cwd=t.path("r"))
    b("workdir:%s;frame;gitwait;%s" % (t.path("r"), SCAN))
    row = "E 2 looks like a secret (aws-access-key-id): AKIA\u2026"
    t.check("found", problems(b, "Secrets"), ["file tests/keys.py", row])
    t.check("a commit asks", "what looks like a secret: aws-access-key-id in tests/keys.py:2" in "\n".join(b("answer:no;gitwait;key:cmd+alt+B;git:commit:Keys;gitwait;settle;gitwait;frame;asked")), True)
    t.check("and is not made", git(t, "log", "--format=%s").split(), ["Start"])
    here = "open:%s;" % keys + line(2)
    said = "\n".join(b(here + ACCEPT + "text:%s is made up;key:Return;settle;frame;finddump;key:Escape;frame" % KEY))
    t.check("not with the key itself as its reason", ("the reason has a secret in it" in said, os.path.exists(t.path("r/.blit/accepted.txt"))), (True, False))
    b(here + ACCEPT + "text:made up for the tests;key:Return;frame;key:Return;settle;frame")
    with open(t.path("r/.blit/accepted.txt")) as f:
        entry = f.read().split("\n")[-2]
    t.check("its entry", re.sub(r"[0-9a-f]{32}", "HASH", entry), "secret aws-access-key-id tests/keys.py HASH: made up for the tests")
    t.check("gone from Problems", problems(b, "Secrets"), [])
    t.check("on the page of them all", has(rows(b), "Secrets | aws-access-key-id | tests/keys.py (", "made up for the tests | 1 finding |  | .blit/accepted.txt:"), [])
    # Ten lines further down, set in: accepted still.
    t.write("r/tests/keys.py", "REGION = 'eu'\n" + "#\n" * 10 + "if REGION:\n    KEY = '%s'\n" % KEY)
    git(t, "add", "tests")
    t.check("moved: the scan leaves it out, and says so", "No secret in the changes (blit's rules; gitleaks is not installed); 1 accepted" in "\n".join(b(SCAN)), True)
    t.check("moved: a commit does not ask", "looks like a secret" in commit(b, "Keys"), False)
    t.check("and is made", git(t, "log", "--format=%s").split(), ["Keys", "Start"])
    # Another key in the same file, on the same line as the accepted one.
    other = "AK" + "IA" + "ZXCVBNMASD765432"
    t.write("r/tests/keys.py", "KEYS = ['%s', '%s']\n" % (KEY, other))
    git(t, "add", "tests")
    b(SCAN)
    t.check("another key beside it is not accepted", problems(b, "Secrets"), ["file tests/keys.py", row.replace("E 2", "E 1")])
    # Gone from the file: the entry is for nothing.
    t.write("r/tests/keys.py", "KEYS = []\n")
    git(t, "add", "tests")
    b(SCAN)
    t.check("gone: its entry matches nothing", "This waives nothing: that secret is not in tests/keys.py now" in " / ".join(problems(b, "Accepted findings")), True)
    b("quit")
    t.check("the key is in no file of blit's", written(t, KEY), [])


def test_a_secrets_entry_ends(t):
    keys = repository(t)
    b = t.blit(keys, size="1900x1000", cwd=t.path("r"))
    b("workdir:%s;frame;gitwait;%s;key:cmd+shift+m;key:shift+F10;frame;contextpick:Accept it\u2026;frame;text:made up until 2099-12-31;key:Return;frame;key:Return;settle;frame" % (t.path("r"), SCAN))
    t.check("accepted until a day, from its row's menu", problems(b, "Secrets"), [])
    with open(t.path("r/.blit/accepted.txt")) as f:
        text = f.read()
    t.write("r/.blit/accepted.txt", text.replace("until 2099-12-31", "until 2020-01-01"))
    b(SCAN)
    t.check("past it: listed again", problems(b, "Secrets")[1:], ["E 2 looks like a secret (aws-access-key-id): AKIA\u2026"])
    t.check("and a commit asks again", "looks like a secret" in "\n".join(b("answer:no;gitwait;key:cmd+alt+B;git:commit:Keys;gitwait;settle;gitwait;frame;asked")), True)


def test_a_folder_opened_by_another_name(t):
    # A link to the repository, whose own name git gives: one folder, its entries once.
    keys = repository(t)
    os.symlink(t.path("r"), t.path("link"))
    here = "open:%s;" % t.path("r/tests/keys.py") + line(2)
    b = t.blit(keys.replace(t.path("r"), t.path("link")), size="1900x1000", cwd=t.path("link"))
    b("workdir:%s;frame;gitwait;%s;%s%stext:made up;key:Return;frame;key:Return;settle;frame" % (t.path("link"), SCAN, here, ACCEPT))
    got = rows(b)
    t.check("listed once, and it matches", (got.count("aws-access-key-id"), "made up | 1 finding" in got), (1, True))
    os.remove(t.path("r/.blit/accepted.txt"))
    b("%s;%s%stext:mine;key:Return;frame;key:Down;key:Return;settle;frame" % (SCAN, here, ACCEPT))
    got = rows(b)
    t.check("one kept for oneself too", (got.count("aws-access-key-id"), "mine | 1 finding |  | for you alone:" in got), (1, True))
    t.write("r/.blit/accepted.txt", "advisory GHSA-1 x until 2020-01-01: r\n")
    b(SCAN)
    t.check("what is wrong with one is told once", " / ".join(problems(b, "Accepted findings")).count("Ended on"), 1)


def test_a_secret_on_another_machine(t):
    # The repository's own entries are gone by there; none is added from here.
    keys = repository(t)
    plainsh = t.write("plainsh", '#!/bin/sh\nshift\nexec /bin/sh -c "$@"\n', 0o755)
    os.makedirs(t.path("there"), exist_ok=True)
    t.env.update({"SHELL": plainsh, "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")})
    b = t.blit("ssh://box" + keys, size="1900x1000")
    b("remotewait;frame;gitwait;" + SCAN)
    t.check("found there", "aws-access-key-id" in b.one("problemsdump"), True)
    said = "\n".join(b(line(2) + ACCEPT + "settle;frame"))
    t.check("accepted only here", "Findings are accepted in a project on this machine" in said, True)
    t.write("r/.blit/accepted.txt", "secret aws-access-key-id tests/keys.py %s: made up\n" % hashlib.sha256((KEY + "\n").encode()).hexdigest()[:32])
    said = "\n".join(b(SCAN))
    t.check("the repository's entry goes for it there too", ("; 1 accepted" in said, "aws-access-key-id" in b.one("problemsdump")), (True, False))


def packages(t, tool):
    """A project whose packages one of the two tools (a stand-in) finds advisories in."""
    t.init(INIT)
    fixture = os.path.join(t.here, "vulnscan")
    p = t.path("p")
    with open(os.path.join(fixture, "requirements.txt")) as f:
        t.write("p/requirements.txt", f.read())
    with open(os.path.join(fixture, "osv.json" if tool == "osv-scanner" else "pip-audit.json")) as f:
        t.write("report.json", f.read().replace("/work/app/web", p).replace("/work/app", p))
    t.write("p/package-lock.json", '{\n  "packages": {\n    "node_modules/lodash": {\n      "version": "4.17.15"\n    }\n  }\n}\n')
    bare = t.path("bare")
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" osv-scanner pip-audit', "sh", t.here, bare], check=True)
    t.write("bin/" + tool, '#!/bin/sh\ncat "%s"\nexit 1\n' % t.path("report.json"), 0o755)
    t.env["PATH"], t.env["BLIT_PROGRAM_DIRS"] = t.path("bin") + os.pathsep + bare, ""
    return p


CHECK = "command:Check the packages for known vulnerabilities;messagewait:(%s);settle;frame"


def test_an_advisory_accepted_until_a_day(t):
    p = packages(t, "osv-scanner")
    b = t.blit(p + "/requirements.txt", size="1900x1000", cwd=p)
    check = CHECK % "osv-scanner"
    b("workdir:%s;settle;%s" % (p, check))
    found = problems(b, "Vulnerable packages")
    t.check("the high ones are errors, with their scores", sorted(l[:2] + re.sub(r".*(GHSA-\w+).*(severity [\d.]+).*", r"\1 \2", l) for l in found if not l.startswith("file ")),
            ["E GHSA-462w severity 8.6", "E GHSA-p6mc severity 7.4", "W GHSA-h5c8 severity 5.4"])
    lodash = "open:%s/package-lock.json;" % p + line(3)
    said = "\n".join(b(lodash + ACCEPT + "text:only its tests use it;key:Return;frame;key:cmd+a;text:2020-01-01;key:Return;settle;frame;finddump;key:Escape;frame"))
    t.check("not until a day that is past: said under the line", ("(Not accepted: 2020-01-01 is past)" in said, os.path.exists(p + "/.blit/accepted.txt")), (True, False))
    b(lodash + ACCEPT + "text:only its tests use it;key:Return;frame;key:cmd+a;text:2099-12-31;key:Return;frame;key:Return;settle;frame")
    with open(p + "/.blit/accepted.txt") as f:
        t.check("its entry", f.read().split("\n")[-2], "advisory GHSA-p6mc-m468-83gw lodash until 2099-12-31: only its tests use it")
    t.check("gone from Problems", "lodash" in " / ".join(problems(b, "Vulnerable packages")), False)
    page = "\n".join(b(check + ";docdump:60"))
    t.check("apart on the page, after the others", ("2 advisories in 1 package" in page, page.find("jinja2 2.10 (PyPI)") < page.find("1 advisory is accepted, and not in Problems.") < page.find("only its tests use it")), (True, True))
    t.check("on the page of them all", has(rows(b), "Packages | GHSA-p6mc-m468-83gw | lodash | only its tests use it | 1 finding | 2099-12-31 | .blit/accepted.txt:"), [])
    with open(p + "/.blit/accepted.txt") as f:
        text = f.read()
    t.write("p/.blit/accepted.txt", text.replace("2099-12-31", "2020-01-01") + "advisory GHSA-gone x until 2099-12-31: r\n")
    b(check)
    t.check("past its date: listed again", "lodash 4.17.15: GHSA-p6mc-m468-83gw" in " / ".join(problems(b, "Vulnerable packages")), True)
    said = " / ".join(problems(b, "Accepted findings"))
    t.check("and the entry told of, with one that matches nothing", has(said, "Ended on 2020-01-01", "This waives nothing: osv-scanner finds no GHSA-gone in x now"), [])


def test_an_advisory_of_pip_audits(t):
    # By the name osv-scanner gives it, for the package as it is written there.
    p = packages(t, "pip-audit")
    t.write("p/.blit/accepted.txt", "advisory GHSA-g3rq-g295-4j3m Jinja2 until 2099-12-31: no address is made a link\nadvisory GHSA-p6mc-m468-83gw lodash until 2099-12-31: r\n")
    b = t.blit(p + "/requirements.txt", size="1900x1000", cwd=p)
    said = "\n".join(b("workdir:%s;settle;%s" % (p, CHECK % "pip-audit")))
    t.check("the rest told, and how many are accepted", "3 advisories in 3 packages (pip-audit): see Problems; 1 accepted" in said, True)
    t.check("it is not in Problems", "PYSEC-2021-66" in " / ".join(problems(b, "Vulnerable packages")), False)
    t.check("nothing said of a package pip-audit does not look at", problems(b, "Accepted findings"), [])
    b("open:%s/requirements.txt;%s%stext:no proxy is used until 2099-12-31;key:Return;frame;key:Return;settle;frame" % (p, line(3), ACCEPT))
    with open(p + "/.blit/accepted.txt") as f:
        t.check("one accepted from its row, the day given with the reason", re.sub(r"PYSEC-[\d-]+", "ID", f.read().split("\n")[-2]), "advisory ID requests until 2099-12-31: no proxy is used")

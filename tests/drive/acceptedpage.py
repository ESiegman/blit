"""The findings a project accepts (src/app/appaccepted.cpp): "Show the
accepted findings", a table of every checker's with the reason and whether it
still matches; an entry that matches nothing any more, or has ended, told in
Problems, for each checker that can say so; a Verilator warning waived only
with a reason; the older waiver files moved into one; and one person's own.
Verilator, cppcheck, clang-tidy and semgrep are stand-ins, which heed what
each of them heeds; what the real ones write is tests/accepted_test.cpp's.
"""

import json
import os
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
    b("workdir:%s;settle;problemswait:Lint (verilator);key:cmd+Up;%sframe" % (p, "key:Down;" * 4))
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
    b("workdir:%s;settle;%sopen:%s/src/a.c;key:cmd+Up;%sframe" % (p, rules, p, "key:Down;" * 4))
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

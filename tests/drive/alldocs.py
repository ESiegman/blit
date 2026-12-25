""""Search the documentation…" (appdocsearch.cpp): the docsets' names, the
man pages', the PDF library's pages, the project's own documents and the
notes, in one list as it is typed, the best first, each row saying where it
is from; a source left out with Option and its number or by
docs.search_without; one chosen opened as its source opens it; a document
changed since read again; and a project on another machine
(tests/fake-ssh.sh), whose man pages and documents are that machine's. The
scoring itself: tests/docsearch_test.cpp.
"""

import os
import re
import subprocess

import library
import workbench

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
WHERE = "lua:print(blit.info(0).name, blit.cursor())"
SEARCH = "command:Search the documentation…;settle;frame;"


def reads_pdfs(t):
    info = subprocess.run([t.binary, "--offscreen", "800x600", "--info"], capture_output=True, text=True, env=t.env).stdout
    return not re.search(r"^pictures    none", info, re.M)


def setup(t):
    """One of each source with the word "clock" in it."""
    t.write("bin/manpath", "#!/bin/sh\necho %s/mp\n" % t.dir, 0o755)
    t.write("bin/man", '#!/bin/sh\nif [ "$1" = -w ]; then echo "%s/mp/man3/clock.3"; exit 0; fi\nprintf \'CLOCK(3)  Library  CLOCK(3)\\n\\nNAME\\n       clock - processor time\\n\'\n' % t.dir, 0o755)
    t.write("bin/mandoc", "#!/bin/sh\ncat >/dev/null\n", 0o755)
    for page in ("man3/clock.3", "man3/clock_gettime.3", "man1/ls.1"):
        t.write("mp/" + page, "")
    workbench.docset(t, "Vectors", [("Timer::clock", "Method", "timer.html#clock"), ("Vec", "Type", "timer.html")],
                     [("timer.html", "<html><head><title>Timers</title></head><body><h1 id=clock>clock</h1><p>The time.</p></body></html>")])
    library.pdf(t.path("datasheets/RM0090_rev19.pdf"), library.MANUAL)
    t.write("notes/Lab.md", "# Lab\n\nThe clock was off by two.\n")
    t.write("proj/docs/board.md", "# Board\n\nSome words.\n\n## Clock\n\nEach prescaler divides the bus clock.\n")
    t.write("proj/third_party/lib/README.md", "# Lib\n\n## Clock\n")
    t.write("proj/clock.c", "int clock_ticks;\n")
    init(t)
    return dict(t.env, PATH=t.path("bin") + ":/usr/bin:/bin", BLIT_DOCSETS=t.path("docsets"))


def init(t, more=""):
    t.init(INIT + 'blit.opt.notes.folder = "%s"\nblit.opt.docs.pdfs = { "%s" }\n%s' % (t.path("notes"), t.path("datasheets"), more))


def run(t, script, env, file=None):
    file = file or t.path("proj/clock.c")
    return t.once("workdir:%s;librarywait;frame;%s" % (os.path.dirname(file), script), file, size="1500x900", env=env)


def picks(out):
    """The box's rows, without its footer."""
    return [re.sub(r" \((Alt|Option)\+.*?\) (?=\d+ :)", " ", l) for l in out if l.startswith("pick ")]


def feet(out):
    return [l for l in out if re.match(r"(Alt|Option)\+1 docsets", l)]


def test_every_source(t):
    env = setup(t)
    pdfs = reads_pdfs(t)
    out = run(t, SEARCH + "text:clock;settle;frame;finddump;findnotes;findfoot", env)
    row = picks(out)[-1]
    want = ["clock(3)", "Timer::clock", "docs/board.md:5   Board › Clock", "clock_gettime(3)"]
    at = [row.find(w) for w in want]
    t.check("the best first, whichever source it is from: %s" % row, -1 not in at and at == sorted(at), True)
    t.check("and the vendored document's heading, the note's line and the PDF's pages", int(re.search(r"\] (\d+) :", row).group(1)), 8 if pdfs else 6)
    t.check("each says where it is from", [l for l in out if "man page" in l and " | " in l][0].startswith("man page | Vectors docset | project | man page"), True)
    foot = feet(out)[-1]
    t.check("the footer: the keys, and how many each has", re.sub(r"^(Option|Alt)\+", "", foot), "1 docsets 1, 2 man 2, 3 PDFs %d, 4 project 2, 5 notes 1" % (2 if pdfs else 0))
    # (The best of a few, by when the answer was found: a machine busy with
    # other tests is slow to draw, and now and then to begin.)
    out = run(t, SEARCH + "".join("text:%s;settle;frame;docsearchdump;" % c for c in "clock"), env)
    took = [int(m.group(1)) for m in (re.match(r"found in (\d+) ms", l) for l in out) if m]
    t.check("the first answers within 100 ms (%s)" % took, len(took) == 5 and min(took) < 100, True)
    out = run(t, SEARCH + "text:prescaler clock;settle;frame;finddump;text: zzz;settle;frame;finddump", env)
    t.check("every word: the one section; none", picks(out)[-2:], ["pick [prescaler clock] 1 : >docs/board.md:7   Clock › Each prescaler divides the bus clock.", "pick [prescaler clock zzz] 0 :"])


def test_a_link_with_parentheses(t):
    # Enter on a link whose address has parentheses of its own goes to all of it.
    env = setup(t)
    workbench.docset(t, "Words", [("Lisp", "Type", "start.html")],
                     [("start.html", "<html><head><title>Start</title></head><body><p><a href='Lisp_(language).html'>Lisp</a> and <a href='odd).html'>Odd</a></p></body></html>"),
                      ("Lisp_(language).html", "<html><head><title>The language</title></head><body><p>Parentheses.</p></body></html>"),
                      ("odd).html", "<html><head><title>An odd name</title></head><body><p>One of them.</p></body></html>")])
    out = run(t, SEARCH + "text:lisp;settle;frame;key:Return;settle;frame;docdump:20;tabsdump", env)
    page = "command:Search the documentation…;settle;frame;text:lisp;settle;frame;key:Return;settle;frame;"
    go = lambda word: run(t, page + "command:Find in this file;text:%s;key:Return;key:Escape;frame;key:Return;settle;frame;tabsdump;docdump:12" % word, env)
    got = " / ".join(go("Lisp"))
    t.check("parentheses in pairs: %s" % got[-300:], "Parentheses." in got, True)
    got = " / ".join(go("Odd"))
    t.check("one alone: %s" % got[-300:], "One of them." in got, True)


def test_one_left_out(t):
    env = setup(t)
    find = SEARCH + "text:clock;settle;frame;"
    out = run(t, find + "key:alt+2;settle;frame;finddump;findfoot;key:alt+2;settle;frame;finddump;findfoot", env)
    p = picks(out)
    said = feet(out)
    t.check("Option+2: no man pages", ("clock(3)" in p[0], "man off" in said[0], "Timer::clock" in p[0]), (False, True, True))
    t.check("again: back", ("clock(3)" in p[1], "man 2" in said[1]), (True, True))
    out = run(t, find + "key:alt+4;key:Escape;frame;" + find + "findfoot", env)
    t.check("kept for the next search", "project off" in feet(out)[-1], True)
    init(t, 'blit.opt.docs.search_without = { "docsets", "man pages", "PDFs", "notes" }\n')
    out = run(t, find + "finddump;findfoot", env)
    t.check("docs.search_without: only the project's", picks(out)[-1], "pick [clock] 2 : >docs/board.md:5   Board › Clock third_party/lib/README.md:3   Lib › Clock")
    init(t, 'blit.opt.docs.search_without = { "web" }\n')
    out = run(t, "frame", env)
    t.check("a source there is none of: said", any("docs.search_without" in l and "web" in l for l in out), True)


def test_one_chosen(t):
    env = setup(t)
    go = lambda typed, off, after: run(t, SEARCH + "".join("key:alt+%d;" % k for k in range(1, 6) if k != off) + "text:%s;settle;frame;key:Return;settle;frame;%s" % (typed, after), env)
    t.check("a docset's: its page", go("clock", 1, "tabsdump")[-1], "Docs: Timer::clock")
    t.check("a man page", go("clock", 2, "tabsdump")[-1], "Docs: clock(3)")
    if reads_pdfs(t):
        out = go("apb1 clock", 3, "pdfwait;frame;pdfdump")
        t.check("a PDF: at its page, the word found there", any(l.startswith("RM0090_rev19.pdf: ready, 4 pages, page 4") and 'find "clock"' in l for l in out), True)
    out = go("prescaler", 4, WHERE)
    t.check("the project's: at its line", out[-1], "blit: board.md\t7\t6")
    out = go("off by", 5, WHERE)
    t.check("a note: at its line", out[-1], "blit: Lab.md\t3\t15")


def test_changed_since(t):
    env = setup(t)
    board = t.path("proj/docs/board.md")
    out = run(t, SEARCH + "text:oscillator;settle;frame;finddump;key:Escape;frame;"
              "lua:local f = io.open('%s', 'a') f:write('\\n## Oscillator\\n') f:close();" % board + SEARCH + "text:oscillator;settle;frame;finddump", env)
    t.check("a document changed: read again as the box opens", picks(out)[-2:], ["pick [oscillator] 0 :", "pick [oscillator] 1 : >docs/board.md:9   Board › Oscillator"])


def test_a_man_page_after_another_machines(t):
    # A man page read on another machine, its Docs tab left open: the next
    # one, asked for from a file of this machine's, is this machine's.
    env = setup(t)
    env.update(BLIT_SSH=os.path.join(t.here, "fake-ssh.sh"), BLIT_FAKE_HOME=t.path("there"))
    t.write("there/.profile", 'PATH="%s:$PATH"\n' % t.path("bin"))  # (a Mac's /etc/profile puts its own programs first)
    t.write("bin/man", "#!/bin/sh\nprintf 'CLOCK(3)\\n\\nhome is %s\\n' \"$HOME\"\n", 0o755)
    ask = "command:Open a man page;text:clock;key:Return;settle;frame;"
    there, here = "ssh://box" + t.path("proj/clock.c"), t.path("proj/clock.c")
    out = t.once("workdir:%s;frame;open:%s;remotewait;frame;%sdocdump:9;%sdocdump:9;open:%s;frame;%sdocdump:9" % (t.path("proj"), there, ask, ask, here, ask), t.path("proj/docs/board.md"), size="1500x900", env=env)
    homes = [l.split("home is ")[1].strip().replace("_", "") for l in out if "home is " in l]  # (as Markdown, two _ are none)
    t.check("there, from its page there too, then here", [h == t.path("there").replace("_", "") for h in homes], [True, True, False])


def test_another_machine(t):
    env = setup(t)
    env.update(BLIT_SSH=os.path.join(t.here, "fake-ssh.sh"), BLIT_FAKE_HOME=t.path("home"))
    t.write("home/.keep", "")
    r = "ssh://box" + t.path("proj")
    out = t.once("workdir:%s;frame;remotewait;frame;%stext:clock;settle;frame;finddump;key:Escape;frame;%stext:prescaler;settle;frame;finddump;key:Return;settle;remotewait;frame;tabsdump" % (r, SEARCH, SEARCH), r + "/clock.c", size="1500x900", env=env)
    p = picks(out)
    t.check("its man pages and its documents: %s" % p[0], "clock(3)" in p[0] and "docs/board.md:5   Board › Clock" in p[0], True)
    t.check("a section's text, there", p[-1], "pick [prescaler] 1 : >docs/board.md:7   Clock › Each prescaler divides the bus clock.")
    t.check("one chosen: opened there", "board.md" in out[-1], True)

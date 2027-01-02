"""Runbooks and export profiles. A checklist note's steps run one at a time:
a run is a note of its own, beside the runbook, with who did each step, when
and what came out written under it, so that one stopped (blit closed, a step
that failed) goes on at its step. And a document exported as its own profiles
say: to a PDF and to one file of HTML, each without what it leaves out, in a
template. (The reading and writing: tests/runbook_test.cpp and
tests/exportprofile_test.cpp; the pages: tests/docpdf_test.cpp and
tests/dochtml_test.cpp.)
"""

import glob
import os
import re
import subprocess

BOOK = """# Deploy

Read this first.

- [ ] Say that it starts
- [ ] Stop the service
  ```sh
  echo stopping; echo stop >> log.txt
  ```
- [ ] Copy the files
  ```sh
  echo copying; test -f ready || { echo "no space left" >&2; false; }
  ```
- [ ] Tell the team
- [ ] Look at it
"""

WHEN = r"\d{4}-\d\d-\d\d \d\d:\d\d"


def setup(t, text=BOOK, extra=""):
    """A notes folder of one runbook, in a repository whose user is Test Person: its path."""
    folder = t.path("Notes")
    os.makedirs(folder, exist_ok=True)
    subprocess.run(["git", "init", "-q", folder], check=True)
    subprocess.run(["git", "-C", folder, "config", "user.name", "Test Person"], check=True)
    t.init('blit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\nblit.opt.notes.folder = "%s"\n' % folder + extra)
    return t.write("Notes/Deploy.md", text)


def read(path, mode="r"):
    with open(path, mode) as f:
        return f.read()


def run_note(t):
    """The one run there is, its path and its text with its times as WHEN."""
    runs = [p for p in glob.glob(t.path("Notes/Deploy run *.md"))]
    if len(runs) != 1:
        return None, "%d runs" % len(runs)
    return runs[0], re.sub(r" \(<?\d[^)]*\)", " (TOOK)", re.sub(WHEN, "WHEN", read(runs[0])))


def records(text):
    return [l.strip() for l in text.split("\n") if re.match(r"\s+- (begun|done|failed|skipped) ", l)]


BEGIN = "frame;command:Start or continue the runbook;runbookwait;frame;"
STEP = "command:Do the runbook's next step;runbookwait;frame;"
ENV = {"SHELL": "/bin/bash"}


def test_stopped_and_gone_on_with(t):
    # A run begun, a step done by hand, one run, one that fails: then blit is
    # closed. Started again from the runbook, it goes on at that step.
    book = setup(t)
    log = t.path("Notes/log.txt")
    b = t.blit(book, env=ENV)
    b(BEGIN)
    path, text = run_note(t)
    t.check("a run of its own, beside it", (text.startswith("---\nrunbook: Deploy.md\nstarted: WHEN\nby: Test Person\n---\n"), read(book) == BOOK), (True, True))
    out = b(STEP + "text:said it;key:Return;runbookwait;frame;caretdump")
    t.check("by hand: what came out asked", records(run_note(t)[1]), ["- done WHEN by Test Person: said it"])
    t.check("ticked in the run alone", ("- [x] Say that it starts" in run_note(t)[1], read(book) == BOOK), (True, True))
    b(STEP + STEP + "messagewait:Step 3 failed: `no space left` (exit status 1)")
    text = run_note(t)[1]
    t.check("one run, one that failed", records(text)[1:], ["- done WHEN (TOOK) by Test Person", "- failed WHEN (TOOK) by Test Person: `no space left` (exit status 1)"])
    t.check("what it printed is under its code", ("stopping" in text, "```output run:" in text and "  no space left\n" in text, "- [ ] Copy the files" in text), (True, True, True))
    t.check("once", read(log), "stop\n")
    b.close()

    t.write("Notes/ready", "")
    b = t.blit(book, env=ENV)
    out = b("frame;command:Start or continue the runbook;runbookwait;frame;finddump")
    t.check("the run offered, at its step", any("Go on with the run of" in l and "at step 3 of 5: Copy the files" in l for l in out), True)
    b("key:Return;frame;settle;" + STEP)
    text = run_note(t)[1]
    t.check("goes on at the step it stopped at", records(text)[2:], ["- failed WHEN (TOOK) by Test Person: `no space left` (exit status 1)", "- done WHEN (TOOK) by Test Person"])
    t.check("those before it are not run again", read(log), "stop\n")
    b("command:Skip the runbook's step…;frame;text:nobody is in;key:Return;runbookwait;frame")
    b("command:Mark the runbook's step as failed…;frame;text:it is down;key:Return;runbookwait;frame")
    b(STEP + "key:Return;runbookwait;messagewait:The run is finished;frame")
    text = run_note(t)[1]
    t.check("skipped, failed by hand, done", records(text)[4:], ["- skipped WHEN by Test Person: nobody is in", "- failed WHEN by Test Person: it is down", "- done WHEN by Test Person"])
    t.check("finished, and says when", "finished: WHEN\n" in text, True)
    b("open:%s;" % book + BEGIN)
    t.check("the next one is a new run", len(glob.glob(t.path("Notes/Deploy run *.md"))), 2)
    b.close()


def test_cut_off_in_a_step(t):
    # blit gone while a step runs: that it was begun is in the note, and how
    # it ended is asked, not guessed.
    book = setup(t, BOOK.replace("echo stopping;", "touch began; echo waiting; while [ -f hold ]; do sleep 0.05; done;"))
    t.write("Notes/hold", "")
    b = t.blit(book, env=ENV)
    b(BEGIN + STEP + "key:Return;runbookwait;frame;command:Do the runbook's next step;noterunwait:started;frame")
    os.remove(t.path("Notes/hold"))
    b.proc.kill()
    b.proc.wait()
    t.check("begun is on disk", records(run_note(t)[1])[1:], ["- begun WHEN by Test Person"])
    b = t.blit(run_note(t)[0], env=ENV)
    out = b("frame;command:Do the runbook's next step;runbookwait;frame;finddump")
    t.check("asked", [w in " ".join(out) for w in ("Run it again", "It was done", "Skip it")], [True] * 3)
    b("key:Down;key:Return;runbookwait;frame")
    t.check("it was done: no second time", (records(run_note(t)[1])[1:], os.path.exists(t.path("Notes/log.txt")) and read(t.path("Notes/log.txt")).count("stop") > 1),
            (["- done WHEN by Test Person: said so after it was cut off"], False))
    b.close()


def test_what_is_no_runbook(t):
    book = setup(t, "# Plain\n\nNo steps.\n")
    b = t.blit(book, env=ENV)
    b(BEGIN + "messagewait:The note has no steps")
    b("command:Skip the runbook's step…;frame;messagewait:Not a run of a runbook")
    b("open:%s;frame;command:Start or continue the runbook;messagewait:this is neither" % t.write("a.c", "int x;\n"))
    b.close()
    t.check("nothing made", sorted(f for f in os.listdir(t.path("Notes")) if f.endswith(".md")), ["Deploy.md"])


# ---------------------------------------------------------------- export profiles

DOC = """---
title: Lab 3
author: Test Author
date: 24 December 2026
export:
  handout:
    format: pdf
    leave out: [code, "# Draft notes"]
    template: report.md
    paper: a4
  web:
    format: html
    leave out: [outputs, "[!solution]"]
    to: site/lab3.html
---

# Measure

Text with $x^2$ and ![a plot](plot.png).

```python
secret = 1
```
```output run:0011aabb
printed
```

> [!solution]
> It is 42.

```mermaid
flowchart LR
  A[Start] --> B[Stop]
```

## Draft notes

not yet

## After

- [x] read
"""

TEMPLATE = """---
margin: 2.5cm
header: "{{author}} | {{title}}"
footer: "Page {{page}} of {{pages}}"
---
*For the class*

{{contents}}

{{body}}
"""


def test_two_profiles(t):
    # One document, a PDF and a page of HTML from its two profiles, at once.
    setup(t, DOC)
    note = t.path("Notes/Deploy.md")
    t.write("Notes/templates/report.md", TEMPLATE)
    from documents import png
    with open(t.path("Notes/plot.png"), "wb") as f:
        f.write(png())
    b = t.blit(note, env=ENV)
    out = b("frame;noteswait;command:Export with a profile…;frame;finddump")
    rows = " ".join(out)
    t.check("the profiles, and what each does", [w in rows for w in ("handout: PDF, without code, # Draft notes, in report.md", "web: HTML, without outputs, [!solution]", "Every profile, 2 files", "New profile…")], [True] * 4)
    b("key:Down;key:Down;key:Return;docwait;messagewait:Exported lab3.html;frame")
    pdf = read(t.path("Notes/Deploy-handout.pdf"), "rb")
    t.check("the PDF", (pdf[:5], b"/Producer (blit)" in pdf, b"/MediaBox [0 0 595.276 841.89 ]" in pdf), (b"%PDF-", True, True))
    t.check("its outline has not what is left out", [bytes.fromhex(h.decode()).decode("utf-16") for h in re.findall(rb"/Title <([0-9A-Fa-f]+)> /Parent", pdf)], ["Measure", "After"])
    page = read(t.path("Notes/site/lab3.html"))
    t.check("the page has everything in it", [w in page for w in ("<!-- Written by blit -->", "<title>Lab 3</title>", "secret", "not yet", "data:image/png;base64,", 'class="tex"', "<svg", "<li class=\"task done\">")], [True] * 8)
    t.check("and not what its profile leaves out", [w in page for w in ("printed", "It is 42", "http-equiv", "<script")], [False] * 4)
    t.check("the document is as it was", read(note), DOC)
    # Another program's page there: asked about, and with nobody to ask, kept to the answer yes.
    b("command:Export with a profile…;frame;text:web;key:Return;docwait;frame")
    t.check("blit's own is written over", b("asked")[-1], "nothing asked")
    t.write("Notes/site/lab3.html", "<p>mine</p>")
    b("command:Export with a profile…;frame;text:web;key:Return;docwait;frame")
    t.check("another's is asked about", "lab3.html is there already, and blit did not write it" in b("asked")[-1], True)
    # Left out: the template that is not there.
    os.remove(t.path("Notes/templates/report.md"))
    before = os.stat(t.path("Notes/Deploy-handout.pdf")).st_mtime_ns
    b("command:Export with a profile…;frame;text:handout;key:Return;docwait;messagewait:its template report.md is not beside the document;frame")
    t.check("nothing written without it", os.stat(t.path("Notes/Deploy-handout.pdf")).st_mtime_ns, before)
    b.close()


def test_a_new_profile(t):
    # Made by answering: its name, its format, what it leaves out, a template
    # (here a page of HTML); kept in the document, and exported.
    note = setup(t, "# One\n\nHello.\n\n```c\nint x;\n```\n\n## Two\n\nLater.\n")
    t.write("Notes/templates/site.html", "<!doctype html>\n<title>{{title}}</title><body class=mine>{{contents}}{{body}}</body>\n")
    b = t.blit(note, env=ENV)
    b("frame;noteswait;command:Export with a profile…;frame;text:web;key:Return;frame;text:HTML;key:Return;frame")
    out = b("finddump")
    t.check("the parts, and the headings", [w in " ".join(out) for w in ("Nothing: all of it", "code: code blocks")], [True] * 2)
    t.check("a heading of it", "# Two" in " ".join(b("text:Two;frame;finddump")), True)
    b("key:BackSpace;key:BackSpace;key:BackSpace")
    b("text:code: code;key:Return;settle;frame")  # (the templates are listed beside the main loop, then asked about)
    b("key:Down;key:Return;docwait;messagewait:Exported Deploy-web.html;frame")
    t.check("written into the document", read(note).startswith("---\nexport:\n  web:\n    format: html\n    leave out: [code]\n    template: site.html\n---\n\n# One\n"), True)
    page = read(t.path("Notes/Deploy-web.html"))
    t.check("in the template", ("".join(page.split("\n")).startswith("<!doctype html><!-- Written by blit --><title>One</title><body class=mine><nav"), "Hello." in page, "int x" in page), (True, True, False))
    b.close()


HANDOUT = """---
export:
  handout:
    format: pdf
    leave out: ["[!solution]"]
  web:
    format: html
    leave out: [Draft]
    template: site.html
    to: site/lab3.html
---

# Measure

See [the question](https://example.org/question).

> [!solution]
> See [the answer](https://example.org/answer).

# Draft

See [the draft](https://example.org/draft).
""".replace("[Draft]", '["# Draft"]')


def links(path):
    """The pages a PDF has links to: what of the document is in it, without a reader of PDFs."""
    return sorted(u.decode() for u in re.findall(rb"/URI \(https://example.org/([^)]*)\)", read(path, "rb")))


def test_pdf_with_profiles(t):
    # "Export to PDF" of a document that has profiles offers them, and the
    # plain one; each makes a PDF, and none changes the document.
    note = setup(t, HANDOUT)
    b = t.blit(note, env=ENV)
    rows = " ".join(b("frame;noteswait;command:Export to PDF;frame;finddump"))
    t.check("the profiles, as PDFs, and the plain one", [w in rows for w in ("handout: PDF, without [!solution]", "web: PDF, without # Draft", "Plain PDF: all of it", "HTML", "New profile", "Every profile")], [True] * 3 + [False] * 3)
    b("key:Escape;docwait;frame")
    t.check("nothing written before one is chosen", [f for f in os.listdir(t.path("Notes")) if f.endswith(".pdf")], [])
    b("command:Export to PDF;frame;text:handout;key:Return;docwait;messagewait:Exported Deploy-handout.pdf;frame")
    t.check("the handout's leaves the solutions out", links(t.path("Notes/Deploy-handout.pdf")), ["draft", "question"])
    b("open:%s;frame;command:Export to PDF;frame;text:web;key:Return;docwait;messagewait:Exported Deploy-web.pdf;frame" % note)
    t.check("a page's profile leaves out of a PDF what it does of the page", links(t.path("Notes/Deploy-web.pdf")), ["answer", "question"])
    b("open:%s;frame;command:Export to PDF;frame;text:Plain;key:Return;docwait;messagewait:Exported Deploy.pdf;frame" % note)
    t.check("the plain one has all of it", links(t.path("Notes/Deploy.pdf")), ["answer", "draft", "question"])
    t.check("no page made by the way", os.path.exists(t.path("Notes/site")), False)
    b("open:%s;frame;command:Export to HTML;docwait;messagewait:Exported Deploy.html;frame" % note)
    t.check("a page in one step, of all of it", [w in read(t.path("Notes/Deploy.html")) for w in ("example.org/question", "example.org/answer", "example.org/draft")], [True] * 3)
    t.check("the document is as it was, to the byte", read(note, "rb"), HANDOUT.encode())
    b.close()


def test_pdf_with_a_profile_that_is_wrong(t):
    # A profile that cannot be read is said, and a PDF with what it was to
    # leave out is not made unasked.
    note = setup(t, HANDOUT.replace("format: pdf", "format: docx").replace("format: html", "format: odt"))
    b = t.blit(note, env=ENV)
    out = b("frame;noteswait;command:Export to PDF;docwait;messagewait:is not pdf or html;frame;finddump")
    t.check("said", any("nothing said" in l for l in out), False)
    t.check("only the plain one is offered", ("Plain PDF: all of it" in " ".join(out), "handout:" in " ".join(out)), (True, False))
    t.check("and not made yet", os.path.exists(t.path("Notes/Deploy.pdf")), False)
    b("key:Return;docwait;messagewait:Exported Deploy.pdf;frame")
    t.check("made once chosen", links(t.path("Notes/Deploy.pdf")), ["answer", "draft", "question"])
    b.close()

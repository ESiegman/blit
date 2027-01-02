"""Documents: citations from a .bib file (drawn in the preview in two
styles, a key completed after @, its entry in the hover and gone to, one
chosen from a list, the .bib file followed as it changes), a picture pasted
or dropped saved beside the document and linked, "Export to PDF", its
links, pictures and what it could not do, and "Export to HTML". (The reading and the pages
themselves: tests/citations_test.cpp and tests/docpdf_test.cpp.)
"""

import os
import re
import struct
import zlib

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"

BIB = """@book{knuth84, author = {Donald E. Knuth}, title = {The {\\TeX}book}, publisher = {Addison-Wesley}, year = 1984}

@article{dijkstra68,
  author = {Edsger W. Dijkstra}, title = {Go To Statement Considered Harmful},
  journal = {Communications of the ACM}, year = 1968, doi = {10.1145/362929.362947}
}
"""
PAPER = "# Paper\n\nAs [@dijkstra68; see @knuth84, p. 3] and [@nobody].\n\nLast\n"


END = "key:Down;" * 20 + "key:End;"  # the text's end, on every system (Cmd+End is the line's on a Mac)


def setup(t, lua=""):
    t.init(INIT + lua)
    t.write("doc/refs.bib", BIB)
    return t.write("doc/paper.md", PAPER)


def png(w=8, h=4):
    rows = b"".join(b"\0" + bytes([40 * y % 256, 90, 200] * w) for y in range(h))
    part = lambda k, d: struct.pack(">I", len(d)) + k + d + struct.pack(">I", zlib.crc32(k + d))
    return b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + part(b"IDAT", zlib.compress(rows)) + part(b"IEND", b"")


def bmp(w=3, h=2):
    pixels = (bytes([10, 20, 30] * w) + b"\0" * (-3 * w % 4)) * h
    return b"BM" + struct.pack("<IHHI", 54 + len(pixels), 0, 0, 54) + struct.pack("<IiiHHIIiiII", 40, w, h, 1, 24, 0, len(pixels), 2835, 2835, 0, 0) + pixels


def put(t, rel, data):
    path = t.path(rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)
    return path


def read(path, mode="r"):
    with open(path, mode) as f:
        return f.read()


def said(out):
    """A dump's rows as one text, however wide the preview was."""
    return " ".join(" ".join(out).split())


def test_preview(t):
    paper = setup(t)
    show = "frame;mdpreview;frame;mdwait;mddump"
    out = said(t.once(show, paper))
    t.check("numbers, in their order", "As [1], see [2, p. 3] and [nobody?]." in out, True)
    t.check("the references", "References ───" in out and "[1] E. W. Dijkstra, “Go To Statement Considered Harmful,” Communications of the ACM, 1968. https://doi.org/10.1145/362929.36" in out, True)
    t.init(INIT + 'blit.opt.markdown.citation_style = "author-year"\n')
    out = said(t.once(show, paper))
    t.check("by author and year", "As (Dijkstra, 1968; see Knuth, 1984, p. 3) and ([nobody?])." in out, True)
    t.check("the list by names", 0 < out.find("Dijkstra, E. W. (1968)") < out.find("Knuth, D. E. (1984)"), True)
    t.init(INIT)
    own = t.write("doc/own.md", "---\nbibliography: refs.bib\ncitations: author-year\n---\n\n@knuth84 says\n")
    t.check("a document's own style", "Knuth (1984) says" in said(t.once(show, own)), True)
    deep = t.write("doc/ch/one.md", "[@knuth84]\n")
    out = said(t.once(show, deep, cwd=t.path("doc"), args=[t.path("doc")]))
    t.check("a chapter in a folder of the open one: the .bib above it", "The TeXbook" in out, True)
    alone = t.write("alone/a.md", "Mail [@me] a@b.c\n")
    t.check("no .bib file: as it is", "Mail [@me] a@b.c" in said(t.once(show, alone)), True)


def test_the_bib_followed(t):
    paper = setup(t)
    b = t.blit(paper)
    t.check("not there yet", "[nobody?]" in said(b("frame;mdpreview;frame;mdwait;mddump")), True)
    b("open:" + t.path("doc/refs.bib") + ";frame;" + END + "text:@misc{nobody, title = Nothing};save;settle;frame")
    out = said(b("open:%s;frame;mdwait;mddump" % paper))
    t.check("saved: cited", "and [3]." in out, True)
    b.close()


def test_typed(t):
    paper = setup(t)
    b = t.blit(paper)
    b("frame;" + END + "text:See [;text:@;docwait;compwait:knuth84")
    out = b("compdump")[-1]
    t.check("every key after @", "knuth84" in out and "Dijkstra 1968, Go To Statement" in out, True)
    b("text:g;text:o;text: ;frame")
    b("key:Backspace;key:Backspace;key:Backspace;text:k;text:n;compwait:knuth84;key:Return;text:];save;settle;frame")
    t.check("one taken", read(paper), PAPER + "See [@knuth84]\n")
    b("key:Return;text:a@;frame")
    t.check("none in an address", "knuth84" in b("compdump")[-1], False)
    b.close()


def test_hover_and_follow(t):
    paper = setup(t)
    b = t.blit(paper)
    at = "frame;key:Down;key:Down;" + "key:Right;" * 6
    out = b(at + "key:cmd+I;docwait;key:Escape;frame;key:cmd+I;frame;hoverdump:text")[-1]
    t.check("its entry", out, "Go To Statement Considered Harmful / E. W. Dijkstra / Communications of the ACM, 1968 / https://doi.org/10.1145/362929.362947 / refs.bib:3")
    out = b("key:Escape;key:End;" + "key:Left;" * 4 + "key:cmd+I;frame;hoverdump:text")[-1]
    t.check("a key in no file", out, "nobody is not in refs.bib")
    out = b("key:Escape;key:Home;" + "key:Right;" * 6 + "key:F12;settle;frame;statusdump")[-1]
    t.check("gone to", "refs.bib" in out and "Ln 3" in out, True)
    b.close()


def test_chosen(t):
    paper = setup(t)
    b = t.blit(paper)
    out = b("frame;" + END + "command:Insert a citation…;docwait;frame;finddump")
    t.check("listed by names", any("Dijkstra 1968, Go To Statement Considered Harmful" in l for l in out), True)
    b("text:texbook;key:Return;frame;key:Left;command:Insert a citation…;docwait;text:dijk;key:Return;frame;save;settle")
    t.check("put in, a second beside it", read(paper), PAPER + "[@knuth84; @dijkstra68]\n")
    alone = t.write("alone/a.md", "x\n")
    out = b("open:%s;frame;command:Insert a citation…;docwait;messagewait:no .bib file;frame" % alone)
    t.check("none: said", any("nothing said" in l for l in out), False)
    b.close()


def test_pasted_pictures(t):
    paper = setup(t)
    pic, other = put(t, "from/shot.png", png()), put(t, "from/shot.bmp", bmp())
    b = t.blit(paper)
    b("frame;" + END + "clippicture:%s;key:cmd+V;docwait;frame;save;settle" % pic)
    t.check("linked where the cursor is", read(paper), PAPER + "![paper-1](paper-1.png)\n")
    t.check("and saved beside it, as it was", read(t.path("doc/paper-1.png"), "rb") == png(), True)
    b("clippicture:%s;key:cmd+V;docwait;frame;save;settle" % other)
    t.check("the next one its own name", read(paper), PAPER + "![paper-1](paper-1.png)![paper-2](paper-2.png)\n")
    t.check("a bitmap as a PNG", read(t.path("doc/paper-2.png"), "rb")[:8] == b"\x89PNG\r\n\x1a\n", True)
    b("key:cmd+Z;save;settle")
    t.check("undone as one", read(paper), PAPER + "![paper-1](paper-1.png)\n")
    b("clipfile:%s;key:cmd+V;docwait;frame;save;settle" % pic)
    t.check("a file copied keeps its name", read(paper), PAPER + "![paper-1](paper-1.png)![shot](shot.png)\n")
    code = t.write("doc/a.txt", "text\n")
    b("open:%s;frame;clippicture:%s;key:cmd+V;docwait;frame;save;settle" % (code, pic))
    t.check("nothing in what is not Markdown", read(code), "text\n")
    b.close()


def test_dropped_pictures(t):
    paper = setup(t)
    pic, inside = put(t, "from/my plot.png", png()), put(t, "doc/img/in.png", png())
    b = t.blit(paper)
    b("frame;dropfile:%s|5|5;docwait;frame;save;settle" % pic)
    t.check("where it was dropped", read(paper), PAPER.replace("Last", "Last![my plot](my%20plot.png)"))
    t.check("a copy beside it", read(t.path("doc/my plot.png"), "rb") == png(), True)
    b("dropfile:%s|2|1;docwait;frame;save;settle" % inside)
    t.check("one in its folder linked where it is", "# Paper\n![in](img/in.png)\n" in read(paper), True)
    b("dropfile:%s|1|1;settle;frame" % t.write("other.txt", "x\n"))
    t.check("another file opens", "other.txt" in b("tabsdump")[-1], True)
    b.close()


def test_export(t):
    paper = setup(t)
    put(t, "doc/p.png", png())
    with open(paper, "a") as f:
        f.write("\n![p](p.png) ![gone](gone.png)\n\n$$\\frac{a}{b}$$\n\n```mermaid\nflowchart LR\n  A --> B\n```\n\n| a | b |\n|---|---|\n| 1 | 2 |\n\nSee [the top](#paper) and [the web](https://example.org/x).\n")
    b = t.blit(paper)
    out = b("frame;command:Export to PDF;docwait;messagewait:Exported paper.pdf;frame;splitsizes")
    t.check("shown beside it", any("paper.pdf " in l for l in out), True)
    pdf = read(t.path("doc/paper.pdf"), "rb")
    t.check("a PDF of blit's", (pdf[:5], b"/Producer (blit)" in pdf, pdf.endswith(b"%%EOF\n")), (b"%PDF-", True, True))
    t.check("its picture, once", pdf.count(b"/Subtype /Image"), 1)
    t.check("links to the web", sorted(set(re.findall(rb"/URI \(([^)]*)\)", pdf))), [b"https://doi.org/10.1145/362929.362947", b"https://example.org/x"])
    t.check("links in it: two citations, the top", pdf.count(b"/Dest [") - len(re.findall(rb"/Title [^\n]*?/Dest \[", pdf)), 3)
    t.check("what is missing is said", any("nothing said" in l for l in b("messagewait:gone.png could not be read")), False)
    # Not saved: exported as it is in the tab. blit's own PDF written over without asking; another's asked about.
    b(END + "text:More words;command:Export to PDF;docwait;frame")
    t.check("again, without asking", (b("asked")[-1], read(t.path("doc/paper.pdf"), "rb") != pdf), ("nothing asked", True))
    put(t, "doc/paper.pdf", b"%PDF-1.4\nanother program's\n")
    b("command:Export to PDF;docwait;frame")
    t.check("another's: asked", "blit did not write it" in b("asked")[-1], True)
    b("open:%s;frame;command:Export to PDF;docwait;messagewait:this is neither" % t.write("a.txt", "x"))
    t.check("not of text", os.path.exists(t.path("a.pdf")), False)
    b.close()


def test_export_page(t):
    # To a page of HTML beside it, in one step: the document is not changed, nor saved.
    paper = setup(t)
    put(t, "doc/p.png", png())
    with open(paper, "a") as f:
        f.write("\n![p](p.png)\n\n```mermaid\nflowchart LR\n  A --> B\n```\n")
    before = read(paper, "rb")
    b = t.blit(paper)
    out = b("frame;command:Export to HTML;docwait;messagewait:Exported paper.html;frame;finddump")
    t.check("said", any("nothing said" in l for l in out), False)
    page = read(t.path("doc/paper.html"))
    t.check("one file with everything in it", [w in page for w in ("<!-- Written by blit -->", "<title>Paper</title>", "data:image/png;base64,", "<svg", "Go To Statement Considered Harmful")], [True] * 5)
    t.check("the document is as it was, to the byte", read(paper, "rb") == before, True)
    b(END + "text:More words;command:Export to HTML;docwait;frame")
    t.check("again, without asking, as it is in the tab", (b("asked")[-1], "More words" in read(t.path("doc/paper.html"))), ("nothing asked", True))
    t.check("and the document not saved by it", read(paper, "rb") == before, True)
    t.write("doc/paper.html", "<p>mine</p>")
    b("answer:no;command:Export to HTML;docwait;frame")
    t.check("another's: asked", "paper.html is there already, and blit did not write it" in b("asked")[-1], True)
    t.check("and kept, told no", read(t.path("doc/paper.html")), "<p>mine</p>")
    b.close()
    b = t.blit(t.write("a.txt", "x"))
    b("frame;command:Export to HTML;docwait;messagewait:this is neither;frame")
    t.check("not of text", os.path.exists(t.path("a.html")), False)
    b.close()


def test_export_look(t):
    # A4, author and year, and a note's own links and pictures.
    d = t.path("Notes")
    put(t, "Notes/pics/plot.png", png())
    t.write("Notes/refs.bib", BIB)
    note = t.write("Notes/math/Groups.md", "See [[Rings|the rings]] ![[plot.png|40]] [@knuth84]\n")
    t.init(INIT + 'blit.opt.markdown.paper = "a4"\nblit.opt.notes.folder = "%s"\n' % d)
    out = t.once("frame;command:Export to PDF;docwait;messagewait:Exported Groups.pdf, 1 page;frame", note)
    t.check("said", any("nothing said" in l for l in out), False)
    pdf = read(t.path("Notes/math/Groups.pdf"), "rb")
    t.check("A4", b"/MediaBox [0 0 595.276 841.89 ]" in pdf, True)
    t.check("a note's picture found by its name", pdf.count(b"/Subtype /Image"), 1)
    t.check("the .bib file above it", b"/Dest [" in pdf, True)
    t.init(INIT + 'blit.opt.markdown.paper = "napkin"\n')
    t.check("a paper there is not", any("nothing said" in l for l in t.once("frame;messagewait:markdown.paper should be", note)), False)

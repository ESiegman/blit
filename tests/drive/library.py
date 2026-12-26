"""The document library (doclib.hpp): the PDFs in docs.pdfs's folders (the
user's and the project file's, a relative one the working folder's) read
into a full-text index in blit's cache, kept from one run to the next (a
file read again only when it changes, one gone taken out); searched by
words ("Search the document library…", its rows the pages found, the
words in their place); K on a register's name (RCC_AHB1ENR, and AHB1ENR in
RCC->AHB1ENR) opening the page that is its section, the name found there;
and DOCID#page=N links (gx, the Markdown preview's) opening that page.

The PDFs are written here, one Helvetica line after another, as simple
as a PDF can be, so that the system's reader (PDFKit, or pdftotext) reads
their text as it is written.
"""

import os
import re
import shutil
import subprocess
import sys
import time

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = true\n"


def pdf(path, pages, outline=()):
    """A PDF of these pages, each a list of lines; its outline's entries, each a name and its page."""
    objs = []

    def add(body):
        objs.append(body)
        return len(objs)

    font = add(b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>")
    kids = []
    pages_at = len(objs) + 1 + 2 * len(pages)  # (the Pages object, after each page and its contents)
    for lines in pages:
        text = b"BT /F1 12 Tf 72 720 Td 16 TL " + b" ".join(b"(" + l.replace("\\", "\\\\").replace("(", "\\(").replace(")", "\\)").encode("latin-1") + b") '" for l in lines) + b" ET"
        contents = add(b"<< /Length %d >>\nstream\n" % len(text) + text + b"\nendstream")
        kids.append(add(b"<< /Type /Page /Parent %d 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 %d 0 R >> >> /Contents %d 0 R >>" % (pages_at, font, contents)))
    assert add(b"<< /Type /Pages /Kids [" + b" ".join(b"%d 0 R" % k for k in kids) + b"] /Count %d >>" % len(kids)) == pages_at
    if outline:
        top = len(objs) + 1
        add(b"<< /Type /Outlines /First %d 0 R /Last %d 0 R /Count %d >>" % (top + 1, top + len(outline), len(outline)))
        for k, (name, page) in enumerate(outline):
            beside = (b"/Prev %d 0 R " % (top + k) if k else b"") + (b"/Next %d 0 R " % (top + k + 2) if k + 1 < len(outline) else b"")
            add(b"<< /Title (%s) /Parent %d 0 R %s/Dest [%d 0 R /XYZ 0 792 0] >>" % (name.encode("latin-1"), top, beside, kids[page]))
    catalog = add(b"<< /Type /Catalog /Pages %d 0 R %s>>" % (pages_at, b"/Outlines %d 0 R " % top if outline else b""))
    out = b"%PDF-1.4\n"
    at = []
    for i, body in enumerate(objs):
        at.append(len(out))
        out += b"%d 0 obj\n" % (i + 1) + body + b"\nendobj\n"
    xref = len(out)
    out += b"xref\n0 %d\n0000000000 65535 f \n" % (len(objs) + 1) + b"".join(b"%010d 00000 n \n" % a for a in at)
    out += b"trailer\n<< /Size %d /Root %d 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (len(objs) + 1, catalog, xref)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(out)


# A reference manual: the RCC's registers in a table on page 2 and each in
# a section of its own on pages 3 and 4; a datasheet with one of them in
# its text.
MANUAL = [
    ["RM0090 Reference manual", "STM32F405 and STM32F407 microcontrollers"],
    ["RCC register map", "RCC_CR RCC_PLLCFGR RCC_AHB1ENR RCC_APB1ENR", "Table 34. RCC register map and reset values"],
    ["6.3.10 RCC AHB1 peripheral clock enable register (RCC_AHB1ENR)", "Address offset: 0x30", "Reset value: 0x0010 0000", "Bit 0 GPIOAEN: IO port A clock enable"],
    ["6.3.13 RCC APB1 peripheral clock enable register (RCC_APB1ENR)", "Address offset: 0x40", "Bit 17 USART2EN: USART2 clock enable"],
]
DATASHEET = [
    ["DS8626 Datasheet", "The GPIO ports are clocked when RCC_AHB1ENR says so.", "Electrical characteristics follow."],
    ["Pinout", "PA2 USART2_TX", "PA3 USART2_RX"],
]


def setup(t):
    info = subprocess.run([t.binary, "--offscreen", "800x600", "--info"], capture_output=True, text=True, env=t.env).stdout
    if re.search(r"^pictures    none", info, re.M):
        t.skip("blit reads no PDFs on this system yet")
    d = t.path("datasheets")
    pdf(os.path.join(d, "RM0090_rev19.pdf"), MANUAL)
    pdf(os.path.join(d, "st", "DS8626.pdf"), DATASHEET)
    with open(os.path.join(d, "notes.txt"), "w") as f:
        f.write("not a PDF\n")
    t.init(INIT + 'blit.opt.docs.pdfs = { "%s" }\n' % d)
    return d


def lines(out, start):
    return [l[len(start):] for l in out if l.startswith(start)]


def test_the_index(t):
    # Read into the index: both documents (one in a folder inside), their
    # pages; searched by words, the last as a word's start; kept: a second
    # run reads nothing again; a file that changes is read again, one gone
    # taken out.
    d = setup(t)
    out = t.once("librarywait;librarydump:status;librarydump:docs;librarydump:find:clock enable;librarydump:find:usart2;librarydump:find:electr;librarydump:find:nothinglikethis")
    got = lines(out, "library ")
    t.check("read: its documents and pages", got[:2], ["2 documents, 6 pages", "DS8626 2 | RM0090_rev19 4"])
    t.check("clock enable: the pages with both", sorted(re.findall(r"(\S+ p\d+):", got[2])), ["RM0090_rev19 p3", "RM0090_rev19 p4"])
    t.check("a snippet: the words in their place", "clock enable" in got[2], True)
    t.check("usart2: those pages", sorted(re.findall(r"(\S+ p\d+):", got[3])), ["DS8626 p2", "RM0090_rev19 p4"])
    t.check("a word's start", re.findall(r"(\S+ p\d+):", got[4]), ["DS8626 p1"])
    t.check("none", got[5], "none")
    # (Kept: nothing read again.)
    out = t.once("librarywait;librarydump:status")
    t.check("kept from one run to the next", lines(out, "library "), ["2 documents, 6 pages"])
    pdf(os.path.join(d, "st", "DS8626.pdf"), DATASHEET + [["Package information", "LQFP100"]])
    os.utime(os.path.join(d, "st", "DS8626.pdf"), (1, 1))
    os.remove(os.path.join(d, "RM0090_rev19.pdf"))
    out = t.once("librarywait;librarydump:docs;librarydump:find:lqfp100;librarydump:find:pllcfgr")
    t.check("changed: read again; gone: out", lines(out, "library "), ["DS8626 3", "DS8626 p3: Package information LQFP100", "none"])


def test_folders_in_one_another(t):
    # Two of docs.pdfs's folders, one in the other, and one of them said in
    # another way: each PDF is in the index once, its pages its own.
    d = setup(t)
    t.init(INIT + 'blit.opt.docs.pdfs = { "%s", "%s/st", "%s/st/../st/" }\n' % (d, d, d))
    got = lines(t.once("librarywait;librarydump:status;librarydump:docs;librarydump:find:usart2;librarydump:find:rm0090"), "library ")
    t.check("each once", got[:2], ["2 documents, 6 pages", "DS8626 2 | RM0090_rev19 4"])
    t.check("the pages under their own names", [sorted(re.findall(r"(\S+ p\d+):", g)) for g in got[2:]], [["DS8626 p2", "RM0090_rev19 p4"], ["RM0090_rev19 p1"]])


def test_a_folder_away(t):
    # A folder that is not there now (a drive not plugged in): what the index
    # has of it is kept, and nothing read again when it is back; one no
    # longer in docs.pdfs goes out of the index.
    d = setup(t)
    t.once("librarywait")
    os.rename(d, d + "-away")
    t.check("away: kept", lines(t.once("librarywait;librarydump:docs;librarydump:find:electr"), "library ")[0], "DS8626 2 | RM0090_rev19 4")
    os.rename(d + "-away", d)
    t.write("bin/pdftotext", "#!/bin/sh\n: >>%s\nexit 1\n" % t.path("asked"), 0o755)
    out = t.once("librarywait;librarydump:docs", env={"PATH": t.path("bin") + os.pathsep + t.env["PATH"]})
    t.check("back: as it was, no file read again", lines(out, "library ") + [os.path.exists(t.path("asked"))], ["DS8626 2 | RM0090_rev19 4", False])
    os.remove(os.path.join(d, "RM0090_rev19.pdf"))
    t.check("a file gone from a folder that is there: out", lines(t.once("librarywait;librarydump:docs"), "library "), ["DS8626 2"])
    os.makedirs(t.path("other"))
    t.init(INIT + 'blit.opt.docs.pdfs = { "%s" }\n' % t.path("other"))
    t.check("a folder no longer named: out", lines(t.once("librarywait;librarydump:status"), "library "), ["0 documents, 0 pages"])


def test_an_older_index(t):
    # An index of an older version of blit is made again, its tables with it.
    import sqlite3
    setup(t)
    t.once("librarywait")
    found = [os.path.join(at, f) for at, _, files in os.walk(t.dir) for f in files if f.endswith((".db", ".sqlite")) and b"fts5(text, doc" in open(os.path.join(at, f), "rb").read()]
    t.check("the index found", len(found), 1)
    db = sqlite3.connect(found[0])
    db.execute("UPDATE docs SET name = 'OLD'")
    db.execute("PRAGMA user_version = 1")
    db.commit()
    db.close()
    t.check("made again", lines(t.once("librarywait;librarydump:docs"), "library "), ["DS8626 2 | RM0090_rev19 4"])


def test_a_section_among_many_pages(t):
    # The page that is a register's section is found first though it says its
    # name once, in a long text, and hundreds of pages say it more.
    d = setup(t)
    busy = ["RCC_CFGR RCC_CFGR RCC_CFGR"]
    pdf(os.path.join(d, "BIG.pdf"), [busy] * 260 + [["6.3.3 RCC clock configuration register (RCC_CFGR)"] + ["Bits %d are kept at their reset value and other words follow here" % k for k in range(40)]] + [busy] * 20)
    t.check("its section", lines(t.once("librarywait;librarydump:name:RCC_CFGR"), "library ")[-1].split(" | ")[0], "BIG p261")


def test_a_long_document_read(t):
    # A long document's text is read some pages at a time, each once, so
    # that a page wanted meanwhile is not kept waiting for all of it.
    # (Linux: poppler's pdftotext, its runs written down.)
    if sys.platform == "darwin":
        t.skip("PDFKit reads a page at a time there")
    d = setup(t)
    pdf(os.path.join(d, "LONG.pdf"), [["Page word%d" % k] for k in range(1, 201)])
    t.write("bin/pdftotext", "#!/bin/sh\necho \"$@\" >>%s\nexec %s \"$@\"\n" % (t.path("runs"), shutil.which("pdftotext")), 0o755)
    got = lines(t.once("librarywait;librarydump:docs;librarydump:find:word137;librarydump:find:word200", env={"PATH": t.path("bin") + os.pathsep + t.env["PATH"]}), "library ")
    t.check("all of it read", ("LONG 200" in got[0], [re.findall(r"(\S+ p\d+):", g) for g in got[1:3]]), (True, [["LONG p137"], ["LONG p200"]]))
    with open(t.path("runs")) as f:
        runs = [(int(a), int(b)) for a, b in re.findall(r"-f (\d+) -l (\d+)", f.read())]
    # (The other two documents are shorter than a run.)
    long = [r for r in runs if r[1] > 4 or r == (1, 16)]
    t.check("in runs, one after another", (len(long) > 2, long[0][0], long[-1][1], all(a[1] + 1 == b[0] for a, b in zip(long, long[1:]))), (True, 1, 200, True))


def test_finding_in_a_pdf(t):
    # Find in a PDF: any letter's case is the same (not A to Z's alone), and
    # a whole word is one beside a dash or a curly quote (WinAnsi's 0x97,
    # 0x93, 0x94), not a part of a word with accents.
    d = setup(t)
    pdf(os.path.join(d, "words.pdf"), [["\xc9lan vital", "one\x97word\x97more", "\x93word\x94", "wordy \xe9word word\xe9"]])

    def found(script):
        out = [l for l in t.once("frame;pdfwait;frame;pdfwait;key:cmd+f;%s;pdfwait;pdfdump" % script, os.path.join(d, "words.pdf")) if l.startswith("words.pdf: ")]
        m = re.search(r": ([^:]*)$", out[-1]) if out else None
        return [at for at in m.group(1).split() if at != "none"] if m else out
    t.check("a small letter finds its capital", len(found("text:\xe9lan")), 1)
    t.check("a capital finds its small letter", len(found("text:\xc9WORD")), 1)
    t.check("anywhere", len(found("text:word")), 5)
    t.check("whole words", len(found("text:word;key:alt+w")), 2)


def test_an_outline_that_changes(t):
    # The outline open on its last entry and the file written again with
    # fewer: Enter goes to the last there is. A trackpad's small steps over
    # it add up to rows.
    d = setup(t)
    f = os.path.join(d, "book.pdf")
    pdf(f, [["one"], ["two"], ["three"]], [("Chapter %d" % k, k % 3) for k in range(90)])
    fewer = t.path("fewer.pdf")
    pdf(fewer, [["one"], ["two"]], [("First", 0), ("Second", 1)])
    picked = lambda out: [re.findall(r">\s*(.*?) \(page", l) for l in out if "(page " in l and l.startswith(("+", "Chapter", "First", ">"))]
    out = t.once("frame;pdfwait;frame;pdfwait;key:o;frame;%spdfoutline;lua:blit.fs.write('%s', blit.fs.read('%s'));reload;pdfwait;frame;pdfwait;frame;pdfoutline;key:Return;frame;pdfwait;pdfdump" % ("key:j;" * 89, f, fewer), f)
    t.check("the last, then the last of fewer", picked(out), [["Chapter 89"], ["Second"]])
    t.check("Enter: there", [re.search(r"page \d+", l).group(0) for l in out if l.startswith("book.pdf: ")][-1:], ["page 2"])
    pdf(f, [["one"], ["two"], ["three"]], [("Chapter %d" % k, k % 3) for k in range(90)])
    row = lambda wheel: picked(t.once("frame;pdfwait;frame;pdfwait;key:o;frame;mouse:60,150;%sframe;click:60,150;frame;pdfoutline" % wheel, f))[-1][0]
    at = int(row("").split()[1])
    t.check("five steps of 0.4 of a row: two rows", int(row("wheel:-0.4;" * 5).split()[1]) - at, 2)


def test_quitting_while_reading(t):
    # Quitting does not wait for the program that reads a whole document's
    # text. (Linux: poppler's pdftotext, a stand-in that takes a minute.)
    if sys.platform == "darwin":
        t.skip("PDFKit reads a page at a time there")
    setup(t)
    t.write("bin/pdftotext", "#!/bin/sh\n: >%s\nexec sleep 60\n" % t.path("reading"), 0o755)
    b = t.blit(size="800x600", env={"PATH": t.path("bin") + os.pathsep + t.env["PATH"]})
    b("frame")
    drive.wait_for(lambda: os.path.exists(t.path("reading")))
    began = time.monotonic()
    b.close()
    t.check("gone within a few seconds", time.monotonic() - began < 20, True)


def test_search_and_k(t):
    # "Search the document library…": the pages as rows, one chosen opens
    # at its page with the words found; K on a register's name: the page
    # that is its section (not the register map, nor the datasheet that
    # names it), the name found there; RCC->AHB1ENR: RCC_AHB1ENR's.
    d = setup(t)
    out = t.once("librarywait;command:Search the document library…;text:apb1 clock;librarywait;frame;finddump;key:Return;frame;pdfwait;frame;pdfdump")
    rows = [l for l in out if l.startswith("pick ") or l.startswith("rows ") or "p. " in l]
    t.check("its rows: the pages found", any("RM0090_rev19 p. 4" in l for l in out), True)
    pdfs = [l for l in out if l.startswith("RM0090_rev19.pdf: ")]
    t.check("chosen: that page, its longest word found there", re.sub(r", zoom.*?, find (\S+): .*?(\*p\d+)@.*", r", find \1 \2", pdfs[-1]) if pdfs else out, 'RM0090_rev19.pdf: ready, 4 pages, page 4, find "clock" *p4')
    out = t.once("librarywait;command:Search the document library…;librarywait;frame;finddump;text:usart2;key:BackSpace;text:2;librarywait;frame;finddump;key:ctrl+U;librarywait;frame;finddump")
    dumps = [l for l in out if l.startswith("pick ")]
    t.check("nothing typed: its documents; the rows are the last question's, however fast it was typed", [("DS8626   2 pages" in l, "RM0090_rev19 p. 4" in l) for l in dumps], [(True, False), (False, True), (True, False)])
    src = t.write("main.c", "void on(void) {\n    RCC->AHB1ENR |= 1;\n    x = RCC_APB1ENR;\n    y = NOT_IN_IT;\n}\n")
    out = t.once("librarywait;vim:2G12|K;frame;pdfwait;frame;pdfdump;librarydump:name:AHB1ENR", src)
    pdfs = [l for l in out if l.startswith("RM0090_rev19.pdf: ")]
    t.check("K on AHB1ENR in RCC->AHB1ENR: its section's page, RCC_AHB1ENR found", re.sub(r", zoom.*?, find (\S+): .*?(\*p\d+)@.*", r", find \1 \2", pdfs[-1]) if pdfs else out, 'RM0090_rev19.pdf: ready, 4 pages, page 3, find "RCC_AHB1ENR" *p3')
    t.check("its section first, then the map and the datasheet", sorted(lines(out, "library ")[-1].split(" | ")), ["DS8626 p1", "RM0090_rev19 p2", "RM0090_rev19 p3"])
    t.check("(its section first)", lines(out, "library ")[-1].split(" | ")[0], "RM0090_rev19 p3")
    out = t.once("librarywait;vim:3G9|K;frame;pdfwait;frame;pdfdump", src)
    t.check("K on RCC_APB1ENR: page 4", [re.search(r"page \d+", l).group(0) for l in out if l.startswith("RM0090_rev19.pdf: ")][-1:], ["page 4"])
    out = t.once("librarywait;vim:4G9|K;frame;tabsdump", src)
    t.check("K on a name it does not have: not the library's", any("RM0090" in l for l in out), False)


def test_links(t):
    # DOCID#page=N: gx on it (in a comment), and a link in the Markdown
    # preview; the id is the file's name, or its start (RM0090 for
    # RM0090_rev19.pdf), in any case; one with no document is not opened.
    setup(t)
    src = t.write("notes.c", "// see rm0090#page=4 and DS8626#2 and NOPE#page=1\n")
    out = t.once("librarywait;vim:1G9|gx;frame;pdfwait;frame;pdfdump", src)
    t.check("gx on rm0090#page=4: RM0090_rev19.pdf at page 4", [re.search(r"^\S+: ready, \d+ pages, page \d+", l).group(0) for l in out if ".pdf: ready" in l][-1:], ["RM0090_rev19.pdf: ready, 4 pages, page 4"])
    out = t.once("librarywait;vim:1G26|gx;frame;pdfwait;frame;pdfdump", src)
    t.check("DS8626#2: page 2", [re.search(r"^\S+: ready, \d+ pages, page \d+", l).group(0) for l in out if ".pdf: ready" in l][-1:], ["DS8626.pdf: ready, 2 pages, page 2"])
    out = t.once("librarywait;vim:1G40|gx;frame;tabsdump", src)
    t.check("NOPE#page=1: not the library's", any(".pdf" in l for l in out), False)


def test_packs(t):
    # "Find the pack for this chip…": the board's chip (STM32F407VGT6, the
    # run configuration's), the index of packs fetched (docs.packs: here a
    # server of the test's own), its packs to choose from with the chip's
    # family typed; the one chosen: its description fetched, the chip's
    # device found (its variant STM32F407VGTx), the pack fetched and its
    # book and SVD taken out of it, a book that is a web address fetched;
    # the books in the library, the SVD the board's board.svd.
    import http.server
    import threading
    import zipfile
    setup(t)
    web = t.path("web")
    os.makedirs(web, exist_ok=True)

    class Quiet(http.server.SimpleHTTPRequestHandler):
        def __init__(self, *a, **kw):
            super().__init__(*a, directory=web, **kw)

        def log_message(self, *a):
            pass
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Quiet)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    base = "http://127.0.0.1:%d/" % server.server_address[1]
    try:
        with open(os.path.join(web, "index.pidx"), "w") as f:
            f.write('<?xml version="1.0"?>\n<index><pindex>\n<pdsc url="%s" vendor="Acme" name="NRF52_DFP" version="2.0.0"/>\n<pdsc url="%s" vendor="Acme" name="STM32F4xx_DFP" version="1.0.0"/>\n</pindex></index>\n' % (base, base))
        with open(os.path.join(web, "Acme.STM32F4xx_DFP.pdsc"), "w") as f:
            f.write('<?xml version="1.0"?>\n<package><vendor>Acme</vendor><name>STM32F4xx_DFP</name><devices>\n'
                    '<family Dfamily="STM32F4 Series" Dvendor="STMicroelectronics:13"><book name="Documents\\RM0090.pdf" title="Reference manual"/>\n'
                    '<subFamily DsubFamily="STM32F407"><debug svd="SVD/STM32F407.svd"/>\n'
                    '<device Dname="STM32F407VE"><book name="%sds-ve.pdf" title="Datasheet"/></device>\n'
                    '<device Dname="STM32F407VG"><book name="%sds8626.pdf" title="Datasheet"/><book name="%serrata/ds8626.pdf" title="Errata"/><variant Dvariant="STM32F407VGTx"/></device>\n'
                    '</subFamily></family></devices></package>\n' % (base, base, base))
        pdf(os.path.join(web, "ds8626.pdf"), DATASHEET)
        os.makedirs(os.path.join(web, "errata"))
        pdf(os.path.join(web, "errata", "ds8626.pdf"), [["Errata"]])  # (another book of the same name)
        pdf(t.path("rm.pdf"), MANUAL)
        with zipfile.ZipFile(os.path.join(web, "Acme.STM32F4xx_DFP.1.0.0.pack"), "w") as z:
            z.write(t.path("rm.pdf"), "Documents/RM0090.pdf", compress_type=zipfile.ZIP_DEFLATED)
            z.writestr("SVD/STM32F407.svd", "<device><name>STM32F407</name><peripherals/></device>\n", compress_type=zipfile.ZIP_STORED)
            z.writestr("Other/big.bin", b"x" * 100000, compress_type=zipfile.ZIP_DEFLATED)
        proj = t.path("proj")
        t.write("proj/.blit/run.json", '{\n  "configurations": [\n    {\n      "name": "fw",\n      "program": "build/fw.elf",\n      "board": {"chip": "STM32F407VGT6"}\n    }\n  ]\n}\n')
        t.init(INIT + 'blit.opt.docs.pdfs = {}\nblit.opt.docs.packs = "%sindex.pidx"\n' % base)
        # What came for the index is no index (a sign-in page): said, and not kept.
        with open(os.path.join(web, "index.pidx")) as f:
            index = f.read()
        with open(os.path.join(web, "index.pidx"), "w") as f:
            f.write("<html>Sign in to this network</html>\n")
        t.once("workdir:%s;command:Find the pack for this chip…;packwait;frame;finddump" % proj)
        with open(os.path.join(web, "index.pidx"), "w") as f:
            f.write(index)
        out = t.once("workdir:%s;command:Find the pack for this chip…;packwait;frame;finddump;key:Return;packwait;librarywait;librarydump:docs;librarydump:name:RCC_AHB1ENR" % proj)
        picks = [l for l in out if l.startswith("pick ")]
        t.check("the packs, the chip's family typed", re.sub(r"\(.*?\) ", "", picks[-1]) if picks else out, "pick [STM32F4] 1 : >Acme.STM32F4xx_DFP   1.0.0")
        t.check("its books in the library, both of the one name", sorted(lines(out, "library ")[0].split(" | ")), ["RM0090 4", "ds8626 1", "ds8626 2"])
        t.check("K finds the register in them", lines(out, "library ")[1].split(" | ")[0], "RM0090 p3")
        t.check("said", [l for l in out if "Acme.STM32F4xx_DFP:" in l], ["blit: Acme.STM32F4xx_DFP: STM32F407VGTx, 3 books in the document library; fw's board.svd: STM32F407.svd"])
        with open(os.path.join(proj, ".blit", "run.json")) as f:
            run = f.read()
        svd = os.path.join(t.path("cache"), "docs", "packs", "Acme.STM32F4xx_DFP", "SVD", "STM32F407.svd")
        t.check("board.svd: the pack's, taken out of it", '"svd": "%s"' % svd in run, True)
        t.check("(and there)", os.path.exists(svd), True)
        t.check("the pack itself not kept, nor what was not wanted of it", sorted(os.listdir(os.path.dirname(os.path.dirname(svd)))), ["Acme.STM32F4xx_DFP.pdsc", "Documents", "SVD", "books"])
    finally:
        server.shutdown()


# ---------------------------------------------------------------- two pages, and passages in notes

# A longer manual: a page to pin, a passage of several lines, one on two pages.
CLOCKS = [
    ["Clock tree", "The HSE oscillator drives the PLL.", "Reserved", "Reserved bits keep their reset value."],
    ["6.2 Clocks", "The clock of a port has to be on before any of its", "registers is written, or the write is lost. This is", "easy to miss: nothing reports it, and the pin stays", "as it was after reset [31:0].", "A last line on this page"],
    ["goes on here, on the next.", "GPIO", "Each port has ten registers."],
    ["Appendix", "Revision history"],
    ["Index", "PLL 1"],
]
SETTLE = "frame;pdfwait;noteswait;frame;pdfwait;frame;"


def clocks(t, more=""):
    d = setup(t)
    pdf(os.path.join(d, "RM0400_rev1.pdf"), CLOCKS)
    notes = t.path("Notes")
    os.makedirs(notes)
    t.init(INIT + 'blit.opt.docs.pdfs = { "%s" }\nblit.opt.notes.folder = "%s"\n%s' % (d, notes, more))
    return os.path.realpath(d), notes


def dumps(out):
    """The PDF's dumps, without what depends on the window."""
    return [", ".join(p for p in l.split(", ")[2:] if not re.match(r"zoom |drawn |top ", p)) for l in out if ".pdf: ready" in l]


def rects(out, start):
    return [tuple(int(n) for n in l[len(start):].split(",")) for l in out if l.startswith(start) and re.search(r"\d+,\d+$", l)]


def passage(out):
    """The last dump's passage: its page, and that it is both chosen and lit
    (where it is on the page depends on what reads the PDF)."""
    m = re.search(r"^page (\d+), chosen (p\d+@\d+) to (p\d+@\d+)(?:, in notes (p\d+@\d+)-(p\d+@\d+))?$", (dumps(out) or [""])[-1])
    if not m:
        return "\n".join(out)
    lit = "" if not m.group(4) else ", lit" if m.group(2, 3) == m.group(4, 5) else ", another lit"
    return "page %s, %s-%s%s" % (m.group(1), m.group(2).split("@")[0], m.group(3).split("@")[0], lit)


def drag(rect):
    """Its text chosen with the mouse (which is in points, two pixels each)."""
    x0, y0, x1, y1 = rect
    return "click:%d,%d;drag:%d,%d;release;" % (x0 // 2 + 1, (y0 + y1) // 4, x1 // 2 + 1, (y0 + y1) // 4)


def read(*path):
    with open(os.path.join(*path)) as f:
        return f.read()


def test_two_side_by_side(t):
    # 2: pages 1 and 2 meet in the middle of the tab, both whole across it;
    # n goes on by two; the page on show stays when it is turned off again;
    # text is chosen from the right one. Ctrl+O and marks are of pages, not
    # of how far down the document it was.
    d, _ = clocks(t)
    b = t.blit(os.path.join(d, "RM0400_rev1.pdf"))
    b(SETTLE + "key:2;" + SETTLE)
    one, two, three = (rects([b.one("pdfpage:%d" % n)], "page %d at " % n)[0] for n in (1, 2, 3))
    t.check("the second beside the first", (one[1] == two[1], 0 < two[0] - one[2] < 40, one[3] - one[1] == two[3] - two[1]), (True, True, True))
    t.check("the third under the first", (three[0] == one[0], three[1] > one[3]), (True, True))
    t.check("said", dumps(b("pdfdump")), ["page 1, two side by side"])
    out = b(drag(rects(b("pdftextat:2:registers is written"), "2:registers is written at ")[0]) + "key:cmd+c;pdfwait;pdfclip")
    t.check("chosen from the right one", any(l.startswith("copied: ") and "is written" in l and len(l) < 34 for l in out), True)
    t.check("the next two", dumps(b("key:Escape;key:n;" + SETTLE + "pdfdump")), ["page 3, two side by side"])
    t.check("one under another again, on the same page", dumps(b("key:2;" + SETTLE + "pdfdump")), ["page 3"])
    t.check("back to a page after turning it on", dumps(b("key:m;key:a;key:g;key:g;key:2;" + SETTLE + "key:';key:a;" + SETTLE + "pdfdump;key:ctrl+o;" + SETTLE + "pdfdump")), ["page 3, two side by side", "page 1, two side by side"])


def test_a_page_pinned(t):
    # P: the page on show in the tab's right half, while the others go on
    # beside it; text chosen from it is copied; the wheel over it moves it
    # alone; read again when its file changes; P lets it go.
    d, _ = clocks(t)
    at = os.path.join(d, "RM0400_rev1.pdf")
    b = t.blit(at)
    b(SETTLE + "key:n;key:shift+p;" + SETTLE + "key:n;key:n;" + SETTLE)
    t.check("page 2 stays, page 4 beside it", dumps(b("pdfdump")), ["page 4, page 2 pinned"])
    page, where = b.one("pdfpin").split(" ")
    x0, y0, x1, y1 = (int(n) for n in where.split(","))
    four = rects(b("pdfpage:4"), "page 4 at ")[0]
    t.check("in the right half", (page, x0 >= four[2]), ("2", True))
    text = rects(b("pdfpin:The clock of a port"), "")[0]
    out = b(drag(text) + "key:cmd+c;pdfwait;pdfclip;pdfdump")
    t.check("chosen from it", (any(l.startswith("copied: ") and "clock of a port" in l and len(l) < 34 for l in out), dumps(out)), (True, ["page 4, page 2 pinned (chosen from)"]))
    before = b.one("pdfpin").split(" ")[1]
    out = b("mouse:%d,%d;wheel:-3;frame;pdfpin;pdfdump" % (text[0] // 2, text[1] // 2))
    t.check("the wheel moves it, and it alone", (out[0].split(" ")[1] != before, dumps(out)), (True, ["page 4, page 2 pinned (chosen from)"]))
    pdf(at, CLOCKS + [["A page more"]])
    os.utime(at, (5, 5))
    t.check("read again: still pinned", dumps(b("reload;" + SETTLE + "pdfdump")), ["page 4, page 2 pinned"])
    t.check("let go", dumps(b("key:shift+p;" + SETTLE + "pdfdump")), ["page 4"])


PASSAGE = "The clock of a port has to be on before any of its registers is written, or the write is lost. This is easy to miss: nothing reports it, and the pin stays as it was after reset \\[31:0\\]."


def test_a_passage_to_a_note(t):
    # s: what is chosen is a quote in the PDF's own note, with a link to its
    # page and words; it is lit on the page, and still is in the next run;
    # the link opens that page with the passage chosen, from the note, from
    # its preview and from a comment; and after the PDF has moved in the
    # library, been renamed, or has pages more before it.
    d, notes = clocks(t)
    at = os.path.join(d, "RM0400_rev1.pdf")
    out = t.once(SETTLE + "key:n;" + SETTLE + "key:v;key:j;key:0;key:v;key:j;key:j;key:j;key:shift+4;key:s;" + SETTLE + "toastdump;pdfdump", at)
    note = os.path.join(notes, "RM0400_rev1.md")
    t.check("said", any("Saved to the note RM0400_rev1" in l for l in out), True)
    text = read(note)
    m = re.fullmatch(r"# RM0400_rev1\n\n> (.*)\n>\n> \[RM0400_rev1, page 2\]\((.*)\)\n", text)
    t.check("a quote and its link", (m.group(1), re.sub(r"\d+-\d+$", "", m.group(2))) if m else text, (PASSAGE, at + "#page=2&text=The%20clock%20of%20a%20port%20has,as%20it%20was%20after%20reset%20%5B31%3A0%5D.&at="))
    lit = re.sub("^page 2, ", "", dumps(out)[-1])
    t.check("lit on its page", bool(re.fullmatch(r"in notes p2@\d+-p2@\d+", lit)), True)
    t.check("and in the next run", dumps(t.once(SETTLE + "pdfdump", at)), ["page 1, " + lit])
    link, chosen = m.group(2), "page 2, p2-p2, lit"
    follow = "librarywait;" + SETTLE + "vim:5G5|;command:Follow the link to a note;" + "librarywait;" + SETTLE + SETTLE + "pdfdump;toastdump"
    t.check("followed from the note", passage(t.once(follow, note)), chosen)
    src = t.write("main.c", "// see %s\n" % link)
    t.check("gx on it in a comment", passage(t.once("librarywait;vim:1G12|gx;" + SETTLE + SETTLE + "pdfdump", src)), chosen)
    os.makedirs(os.path.join(d, "st", "old"))
    moved = os.path.join(d, "st", "old", "RM0400_rev1.pdf")
    os.rename(at, moved)
    pdf(os.path.join(d, "st", "RM0400_rev1.pdf"), [["Another document of the name"], ["Nothing of that"]])
    t.check("moved in the library, with another of its name there", passage(t.once(follow, note)), chosen)
    os.remove(os.path.join(d, "st", "RM0400_rev1.pdf"))
    # (Moved while blit runs: the library is looked through again.)
    b = t.blit(note)
    b("librarywait;" + SETTLE)
    os.rename(moved, at + ".tmp")
    os.rename(at + ".tmp", os.path.join(d, "RM0400_rev1.pdf").replace("RM0400", "st/RM0400"))
    t.check("moved while it runs", passage(b("vim:5G5|;command:Follow the link to a note;librarywait;" + SETTLE + SETTLE + "pdfdump")), chosen)
    b.close()
    os.remove(os.path.join(d, "st", "RM0400_rev1.pdf"))
    pdf(os.path.join(d, "RM0400_rev2.pdf"), [["New", "Front matter"]] + CLOCKS)
    out = t.once(follow, note)
    t.check("a revision by another name, a page further on", (passage([l for l in out if ".pdf: ready" in l]), any("RM0400_rev1.pdf is RM0400_rev2.pdf now" in l for l in out)), ("page 3, p3-p3", True))
    os.remove(os.path.join(d, "RM0400_rev2.pdf"))
    t.check("gone: said", any("No RM0400_rev1.pdf where the link says, nor in the document library" in l for l in t.once(follow, note)), True)


def test_which_note(t):
    # S asks which note, those there are and a name for a new one, and that
    # note is the PDF's from then on, in the next run too; a passage on two
    # pages; with nothing chosen it is said; the Notes window, where the
    # note is open with changes, writes it itself.
    d, notes = clocks(t)
    at = os.path.join(d, "RM0400_rev1.pdf")
    with open(os.path.join(notes, "Clocks.md"), "w") as f:
        f.write("# Clocks")
    out = t.once(SETTLE + "key:s;frame;toastdump;key:v;key:shift+4;key:shift+s;noteswait;pdfwait;noteswait;frame;finddump;text:Clocks;key:Return;" + SETTLE + "toastdump", at)
    t.check("nothing chosen: said", any("Choose the passage first" in l for l in out), True)
    t.check("its own name first, then the notes", any("RM0400_rev1" in l and "Clocks" in l for l in out if l.startswith("pick ")), True)
    link = "](" + at + "#page=1&text=Clock%20tree&at=0-9)\n"
    first = "# Clocks\n\n> Clock tree\n>\n> [RM0400_rev1, page 1" + link
    t.check("in the note chosen", read(notes, "Clocks.md"), first)
    b = t.blit(at)
    b(SETTLE + "key:n;" + SETTLE + "key:v;" + "key:j;" * 5 + "key:0;key:v;" + SETTLE + "key:j;key:shift+4;key:s;" + SETTLE + SETTLE)
    got = read(notes, "Clocks.md")
    t.check("there again in the next run", got.startswith(first + "\n> "), True)
    t.check("on two pages", "[RM0400_rev1, pages 2-3](" in got and "&to=3&" in got, True)
    b.close()
    t.env["BLIT_INSTANCE_SOCKET"] = t.path("s")
    window = t.blit(args=["--notes", notes, os.path.join(notes, "Clocks.md")])
    window("vim:gg;text:imine ;key:Escape;frame")  # (a change not saved)
    b = t.blit(at)
    import threading
    asked = threading.Thread(target=lambda: b(SETTLE + "key:v;key:shift+4;key:s;" + SETTLE))
    asked.start()
    while asked.is_alive():
        window("wait:100")
    t.check("open with changes: not written under them", read(notes, "Clocks.md"), got)
    window("save;settle")
    t.check("put after them, saved with them", read(notes, "Clocks.md"), "mine " + got + "\n> Clock tree\n>\n> [RM0400_rev1, page 1" + link)

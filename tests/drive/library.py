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
import subprocess

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = true\n"


def pdf(path, pages):
    """A PDF of these pages, each a list of lines."""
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
    catalog = add(b"<< /Type /Catalog /Pages %d 0 R >>" % pages_at)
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


def test_search_and_k(t):
    # "Search the document library…": the pages as rows, one chosen opens
    # at its page with the words found; K on a register's name: the page
    # that is its section (not the register map, nor the datasheet that
    # names it), the name found there; RCC->AHB1ENR: RCC_AHB1ENR's.
    d = setup(t)
    out = t.once("librarywait;command:Search the document library…;text:apb1 clock;frame;finddump;key:Return;frame;pdfwait;frame;pdfdump")
    rows = [l for l in out if l.startswith("pick ") or l.startswith("rows ") or "p. " in l]
    t.check("its rows: the pages found", any("RM0090_rev19 p. 4" in l for l in out), True)
    pdfs = [l for l in out if l.startswith("RM0090_rev19.pdf: ")]
    t.check("chosen: that page, its longest word found there", re.sub(r", zoom.*?, find (\S+): .*?(\*p\d+)@.*", r", find \1 \2", pdfs[-1]) if pdfs else out, 'RM0090_rev19.pdf: ready, 4 pages, page 4, find "clock" *p4')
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
                    '<device Dname="STM32F407VG"><book name="%sds8626.pdf" title="Datasheet"/><variant Dvariant="STM32F407VGTx"/></device>\n'
                    '</subFamily></family></devices></package>\n' % (base, base))
        pdf(os.path.join(web, "ds8626.pdf"), DATASHEET)
        pdf(t.path("rm.pdf"), MANUAL)
        with zipfile.ZipFile(os.path.join(web, "Acme.STM32F4xx_DFP.1.0.0.pack"), "w") as z:
            z.write(t.path("rm.pdf"), "Documents/RM0090.pdf", compress_type=zipfile.ZIP_DEFLATED)
            z.writestr("SVD/STM32F407.svd", "<device><name>STM32F407</name><peripherals/></device>\n", compress_type=zipfile.ZIP_STORED)
            z.writestr("Other/big.bin", b"x" * 100000, compress_type=zipfile.ZIP_DEFLATED)
        proj = t.path("proj")
        t.write("proj/.blit/run.json", '{\n  "configurations": [\n    {\n      "name": "fw",\n      "program": "build/fw.elf",\n      "board": {"chip": "STM32F407VGT6"}\n    }\n  ]\n}\n')
        t.init(INIT + 'blit.opt.docs.pdfs = {}\nblit.opt.docs.packs = "%sindex.pidx"\n' % base)
        out = t.once("workdir:%s;command:Find the pack for this chip…;packwait;frame;finddump;key:Return;packwait;librarywait;librarydump:docs;librarydump:name:RCC_AHB1ENR" % proj)
        picks = [l for l in out if l.startswith("pick ")]
        t.check("the packs, the chip's family typed", re.sub(r"\(.*?\) ", "", picks[-1]) if picks else out, "pick [STM32F4] 1 : >Acme.STM32F4xx_DFP   1.0.0")
        t.check("its books in the library", lines(out, "library ")[0], "ds8626 2 | RM0090 4")
        t.check("K finds the register in them", lines(out, "library ")[1].split(" | ")[0], "RM0090 p3")
        t.check("said", [l for l in out if "Acme.STM32F4xx_DFP:" in l], ["blit: Acme.STM32F4xx_DFP: STM32F407VGTx, 2 books in the document library; fw's board.svd: STM32F407.svd"])
        with open(os.path.join(proj, ".blit", "run.json")) as f:
            run = f.read()
        svd = os.path.join(t.path("cache"), "docs", "packs", "Acme.STM32F4xx_DFP", "SVD", "STM32F407.svd")
        t.check("board.svd: the pack's, taken out of it", '"svd": "%s"' % svd in run, True)
        t.check("(and there)", os.path.exists(svd), True)
        t.check("the pack itself not kept, nor what was not wanted of it", sorted(os.listdir(os.path.dirname(os.path.dirname(svd)))), ["Acme.STM32F4xx_DFP.pdsc", "Documents", "SVD", "books"])
    finally:
        server.shutdown()

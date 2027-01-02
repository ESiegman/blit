"""Pictures: an image file in its tab (what it says of it, its pixels where
they should be, a see-through part over a checkerboard, zoomed by keys and
a pinch, moved by keys and by dragging), a very large one read smaller,
one that is not a picture, one whose file changes, the pixel under the
mouse, two compared wherever files are, one on another machine
(tests/fake-ssh.sh stands in for ssh), and pictures in the Markdown
preview (tests/images/pics.md), one of which a click opens; animations
played only while they are on show, and SVG drawn at the size shown. And
PDFs (tests/images/pages.pdf: a red and blue page, a green one, and one
turned on its side): pages drawn where they should be, the pages and zoom
keys, zoomed in far (the part on show drawn again), one that is not a
PDF, one on another machine; their text found, chosen and copied, their
links and outline (tests/images/text.pdf), and one locked with a password
(tests/images/locked.pdf).

The small files there were made by the system's own writers: anim.gif and
anim.png by ImageIO, locked.pdf by CoreGraphics (password "blit");
text.pdf, pages.pdf and shapes.svg are written by hand.
"""

import os
import re
import shutil
import math
import struct
import subprocess
import sys
import time
import zlib

import drive

# Where text.pdf's outline entry "Its last line" goes: 92 points down its page,
# or on Linux its page's top (pdftohtml, which reads it there, says no more).
LAST = "894" if sys.platform == "darwin" else "802"

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def setup(t):
    """init.lua, the pictures' folder; skipped where blit reads none."""
    info = subprocess.run([t.binary, "--offscreen", "800x600", "--info"], capture_output=True, text=True, env=t.env).stdout
    if re.search(r"^pictures    none", info, re.M):
        t.skip("blit reads no pictures or PDFs on this system yet")
    t.init(INIT)
    return os.path.join(t.here, "images")


def run(t, size, script, file=None, where=False):
    """What the run printed (where the picture was drawn left out, unless
    where), its lines joined by " ;; "."""
    out = t.once(script, *([file] if file else []), size=size)
    out = [l for l in out if not l.startswith("[")]
    if not where:
        out = [re.sub(r" at [-0-9,]*$", "", l) for l in out]
    return " ;; ".join(out)


def at(got):
    """The four numbers after the last " at " (x0, y0, x1, y1)."""
    return [int(n) for n in got.rsplit(" at ", 1)[1].split(",")]


def pixels(got):
    return re.sub(r"pixel [0-9,]*: ", "", got)


def test_the_tab(t):
    # The tab: what it is, fitted (a small one drawn larger by whole steps, to about half the room).
    pics = setup(t)
    t.check("an image file, in its tab", run(t, "800x600", "frame;imagewait;frame;imagedump", pics + "/quad.png"), "quad.png: ready PNG 64x48 read 64x48 clear zoom 200% middle 0.50,0.50")


def test_its_pixels(t):
    # Its pixels: each quarter's colour in the middle of it, and the clear
    # quarter a checkerboard (two squares side by side differ).
    pics = setup(t)
    quad = pics + "/quad.png"
    x0, y0, x1, y1 = at(run(t, "800x600", "frame;imagewait;frame;imagedump", quad, where=True))
    qx, qy = (x1 - x0) // 4, (y1 - y0) // 4
    got = run(t, "800x600", "frame;imagewait;frame;pixel:%d,%d;pixel:%d,%d;pixel:%d,%d" % (x0 + qx, y0 + qy, x1 - qx, y0 + qy, x0 + qx, y1 - qy), quad)
    t.check("its pixels: red, green and blue quarters", pixels(got), "255 0 0 ;; 0 255 0 ;; 0 0 255")
    got = run(t, "800x600", "frame;imagewait;frame;pixel:%d,%d;pixel:%d,%d" % (x1 - qx - 16, y1 - qy, x1 - qx, y1 - qy), quad)
    a, b = [p.split(": ", 1)[-1] for p in got.split(" ;; ")]
    t.check("the clear quarter: a checkerboard behind it", "checkerboard" if a != b and a != "0 0 0" else "%s / %s" % (a, b), "checkerboard")


def test_gpu_lost(t):
    # The GPU's device lost (a reset, a driver after suspend: gpulose, as no
    # GPU here can be broken): the next frame makes it again, says so, and
    # the picture is drawn again on the new one, its pixels as they were.
    pics = setup(t)
    quad = pics + "/quad.png"
    x0, y0, x1, y1 = at(run(t, "800x600", "frame;imagewait;frame;imagedump", quad, where=True))
    qx, qy = (x1 - x0) // 4, (y1 - y0) // 4
    probe = "pixel:%d,%d;pixel:%d,%d" % (x0 + qx, y0 + qy, x1 - qx, y0 + qy)
    driver = lambda got: re.sub(r"started again on .*?(?= ;; )", "started again on DRIVER", got)  # (the log's line names the driver)
    got = run(t, "800x600", "frame;imagewait;frame;gpulose;frame;imagewait;frame;gpudump;" + probe, quad)
    t.check("logged, said, made again once, drawing again, the picture's pixels as before", driver(pixels(got)),
            "blit: the GPU stopped working; started again on DRIVER ;; "
            "blit: The GPU stopped working (a reset, a suspend or its driver restarted): blit started it again ;; gpu: made again 1, failing 0, waiting no ;; 255 0 0 ;; 0 255 0")
    got = run(t, "800x600", "frame;imagewait;frame;gpulose;frame;gpulose;frame;imagewait;frame;gpudump;" + probe, quad)
    t.check("and again", pixels(got).split(" ;; ")[-3:], ["gpu: made again 2, failing 0, waiting no", "255 0 0", "0 255 0"])


def test_zoomed(t):
    # Zoomed: + and -, a pinch (about the mouse), 0 to fit it again.
    pics = setup(t)
    t.check(
        "zoomed by keys and a pinch, and fitted again",
        run(t, "800x600", "frame;imagewait;frame;key:=;frame;imagedump;key:-;frame;imagedump;mouse:200,150;pinch:2;frame;imagedump;key:0;frame;imagedump", pics + "/quad.png"),
        "quad.png: ready PNG 64x48 read 64x48 clear zoom 250% middle 0.50,0.50 ;; quad.png: ready PNG 64x48 read 64x48 clear zoom 200% middle 0.50,0.50 ;; quad.png: ready PNG 64x48 read 64x48 clear zoom 400% middle 0.50,0.50 ;; quad.png: ready PNG 64x48 read 64x48 clear zoom 200% middle 0.50,0.50",
    )


def test_very_large(t):
    # A picture wider than the GPU is asked to hold is read smaller; at its
    # own size (1) it is moved by the keys and by dragging it.
    pics = setup(t)
    t.check(
        "a very wide picture: read smaller, moved",
        run(t, "800x600", "frame;imagewait;frame;imagedump;key:1;frame;imagedump;key:Right;frame;imagedump;click:200,150;mouse:150,150;release;frame;imagedump", pics + "/wide.png"),
        "wide.png: ready PNG 5000x20 read 4096x16 zoom 8% middle 0.50,0.50 ;; wide.png: ready PNG 5000x20 read 4096x16 zoom 100% middle 0.50,0.50 ;; wide.png: ready PNG 5000x20 read 4096x16 zoom 100% middle 0.51,0.50 ;; wide.png: ready PNG 5000x20 read 4096x16 zoom 100% middle 0.52,0.50",
    )


def test_not_a_picture(t):
    # Not a picture, and no file at all: the tab says so.
    pics = setup(t)
    t.check("a file that is not a picture", run(t, "800x600", "frame;imagewait;frame;imagedump", pics + "/broken.png"), "broken.png: failed (not a picture this system can read)")
    t.check("a picture that is not there", run(t, "800x600", "frame;imagewait;frame;imagedump", t.path("gone.png")), "gone.png: failed (there is no such file)")


def test_its_file_changes(t):
    # Its file changes (written by another program): read again when blit comes back to the front.
    pics = setup(t)
    live = t.path("live.png")
    shutil.copy(pics + "/quad.png", live)
    t.check(
        "its file written again: read again",
        run(t, "800x600", "frame;imagewait;frame;imagedump;lua:blit.fs.write('%s', blit.fs.read('%s/wide.png'));reload;imagewait;frame;imagedump" % (live, pics), live),
        "live.png: ready PNG 64x48 read 64x48 clear zoom 200% middle 0.50,0.50 ;; live.png: ready PNG 5000x20 read 4096x16 zoom 8% middle 0.50,0.50",
    )


def preview_rows(got):
    """Its rows, the empty ones at the end left out and runs of them made one."""
    got = re.sub(r"( ;; )*$", "", got)
    return re.sub(r"( ;; ){2,}", " ;; ", got)


def test_markdown_preview(t):
    # The Markdown preview: pictures beside the file drawn (one in the middle,
    # at the width its <img> asks for), one on the web and one not there as
    # their text, one in a sentence as its text.
    pics = setup(t)
    t.check(
        "pictures in the Markdown preview",
        preview_rows(run(t, "1400x1000", "frame;mdpreview;frame;imagewait;frame;mddump", pics + "/pics.md")),
        "Pictures ;; ━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━ ;; picture: quad.png 8x4 ;; Text with ▣ an inline one in it. ;; picture: quad.png 4x2 ;; ▣ on the web ;; ▣ not there ;; picture: quad.png 8x4",
    )
    # A click on a picture there opens it, in a tab of its own. (The point is
    # from the splits' top left: wherever the frame puts them.)
    sp = drive.Layout(t.once("frame;mdpreview;frame;layoutdump", pics + "/pics.md", size="1400x1000")).splits[0]
    t.check(
        "a picture in the preview, clicked: its file opened",
        run(t, "1400x1000", "frame;mdpreview;frame;imagewait;frame;mdwait;click:%d,%d;frame;imagewait;frame;dump;imagedump" % (sp.x0 + 400, sp.y0 + 95), pics + "/pics.md"),
        "H([pics.md*] | >[Preview: pics.md quad.png*])0.50 ;; quad.png: ready PNG 64x48 read 64x48 clear zoom 200% middle 0.50,0.50",
    )


def test_a_pdf(t):
    # A PDF: its pages, fitted to the width of the widest, the first one's colours.
    pics = setup(t)
    pdf = pics + "/pages.pdf"
    got = run(t, "1200x900", "frame;pdfwait;frame;pdfdump", pdf)
    t.check("a PDF, in its tab", re.sub(r", drawn.*", "", got), "pages.pdf: ready, 3 pages, page 1, zoom 74%")
    x0, y0, x1, y1 = at(run(t, "1200x900", "frame;pdfwait;frame;pdfpage:1", pdf, where=True))
    got = run(t, "1200x900", "frame;pdfwait;frame;pixel:%d,%d;pixel:%d,%d" % (x0 + 40, y0 + 40, x0 + 40, (y0 + y1) // 2 + 40), pdf)
    t.check("its first page drawn: red at the top, blue at the bottom", pixels(got), "255 0 0 ;; 0 0 255")

    # n, n: the third page, turned on its side (what was its bottom left is at the top left).
    x0, y0, x1, y1 = at(run(t, "1200x900", "frame;pdfwait;key:n;key:n;frame;pdfwait;pdfpage:3", pdf, where=True))
    got = run(t, "1200x900", "frame;pdfwait;key:n;key:n;frame;pdfwait;frame;pdfdump;pixel:%d,%d;pixel:%d,%d" % (x0 + 20, y0 + 20, x1 - 20, y0 + 20), pdf)
    got = pixels(re.sub(r", drawn [0-9+,]*", "", re.sub(r", top [0-9]*", "", got)))
    t.check("the next page twice: the third, turned", got, "pages.pdf: ready, 3 pages, page 3, zoom 74% ;; 255 0 0 ;; 255 255 255")

    # Zoomed in far: the part on show drawn again (the + after the page); 0 fits it again; G the end.
    got = run(t, "1200x900", "frame;pdfwait;key:=;key:=;key:=;key:=;key:=;key:=;key:=;key:=;frame;pdfwait;pdfdump;key:0;frame;pdfwait;pdfdump;key:shift+g;frame;pdfwait;pdfdump", pdf)
    got = re.sub(r", top [0-9]*", "", got)
    got = re.sub(r", drawn ([0-9]*)\+[0-9+,]*", r", drawn \1+", got, count=1)
    got = re.sub(r", drawn [0-9,]*([ ;])", r"\1", got)
    got = re.sub(r", drawn [0-9,]*$", "", got)
    t.check("zoomed in far, fitted again, the end", got, "pages.pdf: ready, 3 pages, page 1, zoom 440%, drawn 1+ ;; pages.pdf: ready, 3 pages, page 1, zoom 74% ;; pages.pdf: ready, 3 pages, page 3, zoom 74%")

    # Not a PDF.
    bad = t.write("bad.pdf", "not a PDF\n")
    t.check("a file that is not a PDF", run(t, "800x600", "frame;pdfwait;frame;pdfdump", bad), "bad.pdf: failed (not a PDF this system can read)")


def test_a_pdf_page_not_drawn(t):
    # A page that cannot be drawn is tried once, not again at every frame,
    # and that is said; a new zoom is tried again. (Linux: poppler's
    # pdftoppm, a stand-in that fails.)
    if sys.platform == "darwin":
        t.skip("PDFKit draws there")
    pics = setup(t)
    log = t.path("drawn")
    t.write("bin/pdftoppm", "#!/bin/sh\necho x >>%s\nexit 1\n" % log, 0o755)
    b = t.blit(pics + "/pages.pdf", size="1000x700", env={"PATH": t.path("bin") + os.pathsep + t.env["PATH"]})

    def tries():
        with open(log) as f:
            return len(f.read().splitlines())

    try:
        out = b("frame;pdfwait;frame;pdfwait;frame;pdfwait;frame")
        n = tries()
        t.check("each page on show or next to it tried once", 1 <= n <= 3, True)
        out += b("".join("frame;pdfwait;wait:30;" for _ in range(10)) + "frame")
        t.check("and no more", tries(), n)
        t.check("said, once a page", sorted(set(l for l in out if "could not be drawn" in l)) != [] and sum("Page 1 of pages.pdf could not be drawn" in l for l in out), 1)
        b("key:=;frame;pdfwait;frame;pdfwait;frame")
        t.check("at another zoom: tried again", tries() > n, True)
    finally:
        b.close()


def test_animation(t):
    # An animation (tests/images/anim.gif: a red, a green and a blue frame,
    # shown 100, 200 and 100 ms, for ever; anim.png the same as an animated
    # PNG): played while its tab is on show, one frame drawn for each of its
    # frames and no other; the pixels those of the frame it says it shows;
    # none drawn while another tab is in front. (imageframes:MS runs the main
    # loop that long and counts what it drew: the time is what is measured.)
    pics = setup(t)
    gif = pics + "/anim.gif"
    # (Which of its frames it is at when dumped is how long the dump took after
    # its first was drawn: N. That each is drawn, and as it says, follows.)
    playing = lambda got: re.sub(r" frame [0-9] of 3 playing", " frame N of 3 playing", got)
    t.check("an animated GIF, in its tab", playing(run(t, "800x600", "frame;imagewait;frame;imagedump", gif)), "anim.gif: ready GIF 32x24 read 32x24 frame N of 3 playing zoom 400% middle 0.50,0.50")
    t.check("an animated PNG, in its tab", playing(run(t, "800x600", "frame;imagewait;frame;imagedump", pics + "/anim.png")), "anim.png: ready PNG 32x24 read 32x24 frame N of 3 playing zoom 400% middle 0.50,0.50")
    got = run(t, "800x600", "frame;imagewait;frame;imageframes:1200", gif)
    n = int(re.sub(r" frames drawn.*", "", got))
    t.check("its frames drawn as they come (about 9 in 1.2 s)", "a frame for each of its frames" if 4 <= n <= 14 else "%d frames drawn" % n, "a frame for each of its frames")
    got = run(t, "800x600", "frame;imagewait;frame;imageframes:150;imagedump;pixel:400,283;imageframes:260;imagedump;pixel:400,283", gif)
    got = re.sub(r", woken [0-9]* times", "", got)
    want = {"1": "255 0 0", "2": "0 255 0", "3": "0 0 255"}
    f, n, bad = None, 0, 0
    for rec in got.split(" ;; "):
        m = re.search(r" frame ([0-9]) of 3", rec)
        if m:
            f = m.group(1)
        if rec.startswith("pixel"):
            n += 1
            bad += want.get(f) != re.sub(r"^pixel [0-9,]*: ", "", rec)
    t.check("the frame drawn is the one it says it shows", "as it says" if n == 2 and not bad else "the frame and its pixels apart", "as it says")
    # (The other tab a new, empty file: one with text to read, parse and
    # check would wake blit for that, as it finishes, on a slow machine late.
    # And the folder's look for its tasks, which blit makes as it starts,
    # waited for: on GitHub's runner it can end in the second measured.)
    got = run(t, "800x600", "frame;imagewait;buildsettle;frame;command:New file;frame;imageframes:300;imageframes:800", gif)
    t.check("behind another tab: no frame drawn, nothing wakes blit", got.split(" ;; ", 1)[-1], "0 frames drawn, woken 0 times")
    # Gone behind while its next frame is a long way off (anim.gif with each
    # frame shown 1.5 s): the timer for that frame let go with it, so that
    # nothing wakes blit when it would have come.
    with open(gif, "rb") as fi:
        data = fi.read()
    slow = t.write("slow.gif", re.sub(rb"\x21\xf9\x04(.)..(.)\x00", lambda m: b"\x21\xf9\x04" + m.group(1) + b"\x96\x00" + m.group(2) + b"\x00", data, flags=re.S))
    got = run(t, "800x600", "frame;imagewait;buildsettle;frame;command:New file;frame;imageframes:300;imageframes:2500", slow)
    t.check("behind another tab with its next frame far off: its timer let go, nothing wakes blit", got.split(" ;; ", 1)[-1], "0 frames drawn, woken 0 times")


def test_svg(t):
    # An SVG (tests/images/shapes.svg: a red half and a blue circle, 40 by 30
    # points) is text: it opens as text, and Cmd+Shift+V shows its picture
    # beside it, drawn by the system at the size it is shown, and again when it
    # is zoomed (it stays sharp).
    pics = setup(t)
    svg = pics + "/shapes.svg"
    t.check("an SVG opens as text; Cmd+Shift+V shows its picture beside it", run(t, "800x600", "frame;keyof:Preview beside the file;frame;imagewait;frame;dump", svg), "H(>[shapes.svg*] | [Preview: shapes.svg*])0.50")
    SVG = "frame;keyof:Preview beside the file;frame;imagewait;frame;imagewait;frame"
    t.check(
        "an SVG, drawn at the size it is shown",
        run(t, "1200x600", SVG + ";imagedump;key:cmd+alt+Right;key:=;frame;imagewait;frame;imagedump", svg),
        "shapes.svg: ready SVG 40x30 read 240x180 clear zoom 300% middle 0.50,0.50 ;; shapes.svg: ready SVG 40x30 read 300x225 clear zoom 375% middle 0.50,0.50",
    )
    x0, y0, _, _ = at(run(t, "1200x600", SVG + ";imagedump", svg, where=True))
    got = run(t, "1200x600", SVG + ";pixel:%d,%d;pixel:%d,%d" % (x0 + 30, y0 + 90, x0 + 180, y0 + 90), svg)
    t.check("its shapes where they should be", pixels(got), "255 0 0 ;; 0 0 255")


def test_preview_svg_and_gif(t):
    # In the Markdown preview: an SVG at its own size and at the width its
    # <img> asks for, and an animated GIF, played while it is on show there
    # and not while the preview shows other rows.
    pics = setup(t)
    t.check(
        "an SVG and a GIF in the Markdown preview",
        preview_rows(run(t, "1400x1000", "frame;mdpreview;frame;imagewait;frame;imagewait;frame;mddump", pics + "/more.md")),
        "More pictures ;; ━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━ ;; picture: shapes.svg 5x2 ;; picture: shapes.svg 15x6 ;; picture: anim.gif 4x2",
    )
    shutil.copy(pics + "/anim.gif", t.path("anim.gif"))
    t.write("far.md", "# Far down\n\n" + "".join("line %d\n\n" % i for i in range(120)) + "![frames](anim.gif)\n")
    end = "cmd+Down" if t.mac else "ctrl+End"  # (the end of a file)
    got = run(t, "1400x1000", "frame;mdpreview;frame;imagewait;frame;mdwait;imageframes:300;imageframes:600;key:%s;frame;mdwait;frame;imagewait;frame;imageframes:900" % end, t.path("far.md"))
    recs = got.split(" ;; ")
    n = int(re.sub(r" frames drawn.*", "", recs[-1]))
    if re.match(r"^[0-9]* frames drawn[^;]*$", recs[-1]):
        recs = recs[:-1]
    got = " ;; ".join(recs[1:]) + (" ;; then played" if n >= 3 else "")
    t.check("a GIF in the preview: played only on show", got, "0 frames drawn, woken 0 times ;; then played")


def test_pdf_text(t):
    # A PDF's text (tests/images/text.pdf: two pages of text, a link to the web
    # and one to page two, and an outline). Cmd+F finds (Enter the next one,
    # Shift+Enter the one before, Esc done); a drag chooses text, two clicks a
    # word, three a line, Cmd+A all of it, and Cmd+C copies it (into blit's own
    # clipboard in a scripted run); a click on a link follows it (the web
    # address is opened, in a scripted run only said); the outline shows in a
    # box at the side (o), an entry clicked goes there.
    pics = setup(t)
    tp = pics + "/text.pdf"
    got = run(
        t,
        "1200x900",
        "frame;pdfwait;frame;pdfwait;key:cmd+f;text:fox;pdfwait;frame;pdfdump;key:Return;pdfwait;pdfdump;key:Return;pdfwait;frame;pdfdump;key:shift+Return;pdfwait;pdfdump;text:x;pdfwait;pdfdump;key:BackSpace;key:Escape;frame;pdfdump",
        tp,
    )
    got = re.sub(r", top [0-9]*", "", got)
    got = re.sub(r", drawn [0-9+]*(,[0-9][0-9+]*)*", "", got)
    got = got.replace("text.pdf: ready, 2 pages, ", "")
    t.check(
        "found with Cmd+F, Enter the next, Shift+Enter the one before, Esc done",
        got,
        'page 1, zoom 95%, find "fox": *p1@31 p1@84 p2@18 ;; page 1, zoom 95%, find "fox": p1@31 *p1@84 p2@18 ;; page 2, zoom 95%, find "fox": p1@31 p1@84 *p2@18 ;; page 1, zoom 95%, find "fox": p1@31 *p1@84 p2@18 ;; page 1, zoom 95%, find "foxx": none ;; page 1, zoom 95%',
    )
    got = run(t, "1200x900", "frame;pdfwait;frame;pdfwait;pdftextat:1:quick;pdftextat:1:lazy dog;pdftextat:1:Go to the web;pdftextat:1:Go to page two", tp, where=True)

    def where(w):
        for rec in got.split(" ;; "):
            if rec.startswith("1:%s at " % w):
                return [int(n) for n in rec[len("1:%s at " % w):].split(",")]
        return [0, 0, 0, 0]

    q = where("quick")
    qx, qy = q[0] // 2, (q[1] + q[3]) // 4
    l = where("lazy dog")
    lx, ly = l[2] // 2 + 2, (l[1] + l[3]) // 4
    w = where("Go to the web")
    wx, wy = (w[0] + w[2]) // 4, (w[1] + w[3]) // 4
    p = where("Go to page two")
    px, py = (p[0] + p[2]) // 4, (p[1] + p[3]) // 4
    t.check(
        "chosen by a drag, a word, a line, all of it, and copied",
        run(
            t,
            "1200x900",
            "frame;pdfwait;frame;pdfwait;click:%d,%d;drag:%d,%d;release;key:cmd+c;pdfwait;pdfclip;click:%d,%d,2;release;key:cmd+c;pdfwait;pdfclip;click:%d,%d,3;release;key:cmd+c;pdfwait;pdfclip;key:cmd+a;key:cmd+c;pdfwait;pdfclip"
            % (qx, qy, lx, ly, qx + 3, qy, qx, qy),
            tp,
        ),
        "copied: quick brown fox jumps over the lazy dog. ;; copied: quick ;; copied: The quick brown fox jumps over the lazy dog. ;;  ;; copied: A page of text ;; The quick brown fox jumps over the lazy dog. ;; A second line, with the fox in it again. ;; Go to the web ;; Go to page two ;; Page two ;; One more fox, at the end.",
    )
    got = run(t, "1200x900", "frame;pdfwait;frame;pdfwait;pdfopened;click:%d,%d;release;pdfopened;click:%d,%d;release;frame;pdfwait;pdfdump" % (wx, wy, px, py), tp)
    t.check("its links: to the web (not a documentation host: the browser), and to page two", re.sub(r", drawn [0-9+]*(,[0-9][0-9+]*)*", "", got), "opened: nothing ;; blit: opens https://example.org/blit ;; opened: https://example.org/blit ;; text.pdf: ready, 2 pages, page 2, zoom 95%, top 802")
    # (The outline's box at the split's top left, wherever the frame puts the split.)
    sp = drive.Layout(t.once("frame;pdfwait;frame;layoutdump", tp, size="1200x900")).splits[0]
    ox, oy = sp.x0, sp.y0
    got = run(t, "1200x900", "frame;pdfwait;frame;pdfwait;pdfoutline;key:o;frame;pdfoutline;click:%d,%d;release;frame;pdfwait;pdfdump;click:%d,%d;release;frame;pdfdump;key:o;frame;pdfdump" % (ox + 50, oy + 65, ox + 50, oy + 80), tp)
    t.check(
        "its outline, in a box at the side, an entry clicked",
        re.sub(r", drawn [0-9+]*(,[0-9][0-9+]*)*", "", got),
        "The first page (page 1) ;; Page two (page 2) ;;   Its last line (page 2) ;;  ;; +>The first page (page 1) ;; Page two (page 2) ;;   Its last line (page 2) ;;  ;; text.pdf: ready, 2 pages, page 2, zoom 65%, top 802 ;; text.pdf: ready, 2 pages, page 2, zoom 65%, top LAST ;; text.pdf: ready, 2 pages, page 2, zoom 95%, top LAST".replace("LAST", LAST),
    )


def test_pdf_going_about(t):
    # Going about a PDF from the keyboard (tests/images/text.pdf): `:` asks
    # for a page; the outline (o) is gone along with j and k, Enter going to
    # the entry; Ctrl-O goes back to where the view was before each jump, and
    # Ctrl-I forward again.
    pics = setup(t)
    tp = pics + "/text.pdf"
    tidy = lambda g: re.sub(r", drawn [0-9+]*(,[0-9][0-9+]*)*", "", g).replace("text.pdf: ready, 2 pages, ", "")
    got = tidy(run(t, "1200x900", "frame;pdfwait;frame;pdfwait;key:shift+semicolon;frame;finddump;text:2;key:Return;frame;pdfwait;pdfdump;key:ctrl+o;frame;pdfdump;key:ctrl+i;frame;pdfdump", tp))
    t.check("`:` asks for a page; 2: there; Ctrl-O back, Ctrl-I forward", got, "input [] 0 : ;; page 2, zoom 95%, top 802 ;; page 1, zoom 95%, top 0 ;; page 2, zoom 95%, top 802")
    got = tidy(run(t, "1200x900", "frame;pdfwait;frame;pdfwait;key:o;frame;pdfoutline;key:j;key:j;frame;pdfoutline;key:Return;frame;pdfwait;pdfdump;key:ctrl+o;frame;pdfdump;key:Escape;frame;pdfoutline", tp))
    t.check("the outline from the keyboard: j j, Enter there, Ctrl-O back; Esc puts it away", got,
            "+>The first page (page 1) ;; Page two (page 2) ;;   Its last line (page 2) ;;  ;; +The first page (page 1) ;; Page two (page 2) ;; >  Its last line (page 2) ;;  ;; page 2, zoom 65%, top LAST ;; page 1, zoom 65%, top 0 ;; The first page (page 1) ;; Page two (page 2) ;;   Its last line (page 2) ;; ".replace("LAST", LAST))


def test_locked(t):
    # Locked with a password (tests/images/locked.pdf, whose password is
    # "blit"): the box asks for it; a wrong one says so, and the right one
    # opens it (its blue page drawn). The password is never in what it says.
    pics = setup(t)
    got = run(
        t,
        "1200x900",
        "frame;pdfwait;frame;pdfdump;text:nope;pdfdump;key:Return;pdfwait;frame;pdfdump;text:blix;key:BackSpace;text:t;pdfdump;key:Return;pdfwait;frame;pdfwait;pdfdump;pixel:600,400",
        pics + "/locked.pdf",
    )
    t.check(
        "locked: a password asked for, a wrong one, the right one",
        pixels(got),
        "locked.pdf: locked, 0 typed ;; locked.pdf: locked, 4 typed ;; locked.pdf: locked, 0 typed (That password does not open it) ;; locked.pdf: locked, 4 typed (That password does not open it) ;; locked.pdf: ready, 1 pages, page 1, zoom 188%, drawn 1, top 0 ;; 0 128 255",
    )


def test_on_another_machine(t):
    # On another machine: read there, by blit's agent.
    pics = setup(t)
    there = t.path("there")
    os.makedirs(there + "/work")
    shutil.copy(pics + "/quad.png", there + "/work/")
    shutil.copy(pics + "/pages.pdf", there + "/work/")
    t.env["BLIT_SSH"] = os.path.join(t.here, "fake-ssh.sh")
    t.env["BLIT_FAKE_HOME"] = there
    box = "ssh://box" + there + "/work/"
    t.check("a picture on another machine", run(t, "800x600", "remotewait;frame;imagewait;frame;imagedump", box + "quad.png"), "quad.png: ready PNG 64x48 read 64x48 clear zoom 200% middle 0.50,0.50")
    got = run(t, "1200x900", "remotewait;frame;pdfwait;frame;pdfdump", box + "pages.pdf")
    t.check("a PDF on another machine", re.sub(r", drawn.*", "", got), "pages.pdf: ready, 3 pages, page 1, zoom 74%")
    # Their files written again there: read again when blit comes back to the front, as here.
    shutil.copy(pics + "/quad.png", there + "/work/live.png")
    t.check(
        "a picture there written again: read again",
        run(t, "800x600", "remotewait;frame;imagewait;frame;imagedump;lua:blit.fs.write('%s/work/live.png', blit.fs.read('%s/wide.png'));reload;imagewait;frame;imagedump" % (there, pics), box + "live.png"),
        "live.png: ready PNG 64x48 read 64x48 clear zoom 200% middle 0.50,0.50 ;; live.png: ready PNG 5000x20 read 4096x16 zoom 8% middle 0.50,0.50",
    )
    # A large one there comes in parts, the status bar saying how much has come
    # (over a connection that brings 4 MB a second back from the host: its
    # pace is what is tested). It is quad.png with 6 MB more in a chunk of its
    # own, which readers pass over (PNG, Third Edition, 5.3: a chunk is its
    # length, type, data and the CRC of type and data; 5.4: "blIt" is
    # ancillary, private and safe to copy).
    with open(pics + "/quad.png", "rb") as f:
        png = f.read()
    c = b"blIt" + b"\0" * (6 << 20)
    t.write("there/work/large.png", png[:-12] + struct.pack(">I", len(c) - 4) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF) + png[-12:])
    slow = t.write(
        "slow-ssh.sh",
        "#!/bin/sh\n# tests/fake-ssh.sh, with what comes back from the host coming at $BLIT_NARROW bytes a second.\n"
        "\"%s/fake-ssh.sh\" \"$@\" | exec perl \"%s/fake-narrow.pl\"\n" % (t.here, t.here),
        0o755,
    )
    out = t.once("remotewait;frame;fetchwait:1000000;frame;statusdump;imagewait;frame;imagedump;remoteframes", box + "large.png", size="800x600", env={"BLIT_SSH": slow, "BLIT_NARROW": "4000000"})
    out = [re.sub(r" at [-0-9,]*$", "", re.sub(r"loading [0-9]* of", "loading N of", l.replace(there, "~").replace("⇄ ", ""))) for l in out]
    t.check("a large picture there: in parts, said as it comes", " ;; ".join(out), "box ~/work/large.png loading N of 7 MB… | ;; large.png: ready PNG 64x48 read 64x48 clear zoom 200% middle 0.50,0.50 ;; box: no frame over 1 MB")
    shutil.copy(pics + "/pages.pdf", there + "/work/live.pdf")
    got = run(t, "1200x900", "remotewait;frame;pdfwait;frame;pdfdump;lua:blit.fs.write('%s/work/live.pdf', blit.fs.read('%s/text.pdf'));reload;pdfwait;frame;pdfwait;pdfdump" % (there, pics), box + "live.pdf")
    got = re.sub(r", zoom.*", "", re.sub(r", zoom.*;;", " ;;", got, count=1))
    t.check("and a PDF there", got, "live.pdf: ready, 3 pages, page 1 ;; live.pdf: ready, 2 pages, page 1")


def test_pdf_find_modes_marks_dark_and_keys(t):
    # The PDF tab (tests/images/text.pdf; table.pdf, a table groff set):
    # find's modes (Alt+C its case, Alt+W whole words, Alt+R a pattern);
    # marks (m{a-z}, '{a-z}); dark pages (i); the keyboard's selection (v,
    # its motions, y), and gy: what is chosen as a table.
    pics = setup(t)
    tp, tb = pics + "/text.pdf", pics + "/table.pdf"
    tidy = lambda g: re.sub(r", drawn [0-9+]*(,[0-9][0-9+]*)*", "", g).replace("text.pdf: ready, 2 pages, ", "")
    start = "frame;pdfwait;frame;pdfwait;"
    t.check("as typed, any case; Alt+C: its case", tidy(run(t, "1200x900", start + "key:cmd+f;text:FOX;pdfwait;pdfdump;key:alt+c;pdfwait;frame;pdfdump", tp)),
            'page 1, zoom 95%, top 0, find "FOX": *p1@31 p1@84 p2@18 ;; page 1, zoom 95%, top 0, find "FOX": none')
    t.check("Alt+W: whole words", tidy(run(t, "1200x900", start + "key:cmd+f;text:fo;key:alt+w;pdfwait;pdfdump", tp)), 'page 1, zoom 95%, top 0, find "fo": none')
    t.check("Alt+R: a pattern, Vim's", tidy(run(t, "1200x900", start + "key:cmd+f;text:f.x\\|dog;key:alt+r;pdfwait;pdfdump", tp)),
            'page 1, zoom 95%, top 0, find "f.x\\|dog": *p1@31 p1@55 p1@84 p2@18')
    got = tidy(run(t, "1200x900", start + "key:n;frame;key:m;key:a;key:g;key:g;frame;pdfdump;key:';key:a;frame;pdfdump;key:ctrl+o;frame;pdfdump", tp))
    t.check("a mark: set, gone to (and Ctrl-O back from)", got, "page 1, zoom 95%, top 0 ;; page 2, zoom 95%, top 802 ;; page 1, zoom 95%, top 0")
    got = run(t, "1200x900", start + "pixel:600,300;key:i;frame;pdfwait;frame;pdfwait;pixel:600,300;key:i;frame;pdfwait;frame;pdfwait;pixel:600,300", tp)
    px = [l.split(": ")[1] for l in got.split(" ;; ") if l.startswith("pixel")]
    t.check("i: dark pages (the page's white the theme's background), and back", (px[0], px[1] != px[0] and sum(int(c) for c in px[1].split()) < 200, px[2]), ("255 255 255", True, "255 255 255"))
    got = run(t, "1200x900", start + "key:v;key:w;key:shift+4;key:y;pdfwait;pdfclip;key:v;key:j;key:0;key:w;key:w;key:w;key:y;pdfwait;pdfclip", tp)
    t.check("v, motions, y: from the first line on show ($: its line's end)", got, "copied: A page of text ;;  ;; copied: A page of text ;; The quick brown f")
    got = run(t, "1200x900", "frame;pdfwait;frame;pdfwait;key:v;key:j;key:j;key:j;key:shift+4;key:g;key:y;pdfwait;pdfclip", tb)
    t.check("gy: a table, a tab between its columns", got, "copied: Register\tOffset\tReset ;; CTRL\t0x00\t0x00000000 ;; LOAD\t0x04\t0x00FFFFFF ;; VAL\t0x08\t0x0 ;; ")


# Pictures as data (texdata.hpp, milestone 9): read as the file has its
# values, not as 8-bit colour. Every file here is made by the test: PFM,
# Radiance HDR (flat lines and run-length ones) and .npy by Python below,
# OpenEXR by blit_exr_fixture (tests/exr_fixture.cpp) through the vendored
# OpenEXRCore, in each lossless compression it has, lines and tiles, half
# and float, HTJ2K among them. Its picture is 37 x 23, R = x/8 + y,
# G = -(x*y)/16, B = ((x + 2y) mod 7)/4, A = 1, R at (3, 4) NaN and G at
# (5, 6) +Inf: values exact in half and float.

TW, TH = 37, 23


def tex_value(x, y, c):
    if c == 0:
        return float("nan") if (x, y) == (3, 4) else x / 8 + y
    if c == 1:
        return float("inf") if (x, y) == (5, 6) else -(x * y) / 16
    if c == 2:
        return ((x + 2 * y) % 7) / 4
    return 1.0


def tex_want(fmt, chans, value, at):
    """What texdump prints for a picture of these values (value(x, y, c))."""
    vals = [value(x, y, c) for y in range(TH) for x in range(TW) for c in range(chans)]
    fin = [v for v in vals if v == v and abs(v) != float("inf")]
    lines = ["tex %s %dx%dx%d lo %.9g hi %.9g nans %d infs %d sum %.17g" % (fmt, TW, TH, chans, min(fin), max(fin),
                                                                           sum(1 for v in vals if v != v), sum(1 for v in vals if abs(v) == float("inf")), sum(fin))]
    names = ("grey", "A") if chans == 2 and fmt.startswith("PNG") else "RGBA"
    for (x, y), rgba in at:
        lines.append("tex at %d,%d%s  rgba %s" % (x, y, "".join("  %s %s" % ("" if chans == 1 else names[c], "%.6g" % value(x, y, c)) for c in range(chans)), rgba))
    return lines


def texdump(t, path, at):
    script = "texdump:" + path + "".join(",%d,%d" % xy for xy, _ in at)
    return [l for l in t.once(script, size="400x300") if l.startswith("tex ")]


def test_pictures_as_data(t):
    t.init(INIT)
    d = t.path("texdata")
    os.makedirs(d, exist_ok=True)
    # (NaN magenta, Inf yellow; (8, 2): R 3, G -1, B 1.25 shown as they are, clamped)
    marks = [((3, 4), "255,0,255,255"), ((5, 6), "255,255,0,255"), ((8, 2), "255,0,255,255")]

    # PFM, RGB: rows from the bottom, little-endian (scale -1).
    pfm = os.path.join(d, "p.pfm")
    with open(pfm, "wb") as f:
        f.write(b"PF\n%d %d\n-1.0\n" % (TW, TH))
        for y in reversed(range(TH)):
            f.write(b"".join(struct.pack("<3f", *(tex_value(x, y, c) for c in range(3))) for x in range(TW)))
    t.check("PFM", texdump(t, pfm, marks[:2] + [((8, 2), "255,0,255,255")]), tex_want("PFM RGB float32", 3, tex_value, marks))

    # .npy: float32 RGBA, and unsigned 16-bit grey.
    def npy(path, descr, shape, data):
        head = "{'descr': '%s', 'fortran_order': False, 'shape': %s, }" % (descr, shape)
        head += " " * (63 - (10 + len(head)) % 64) + "\n"
        with open(path, "wb") as f:
            f.write(b"\x93NUMPY\x01\x00" + struct.pack("<H", len(head)) + head.encode() + data)
    n1 = os.path.join(d, "rgba.npy")
    npy(n1, "<f4", "(%d, %d, 4)" % (TH, TW), b"".join(struct.pack("<f", tex_value(x, y, c)) for y in range(TH) for x in range(TW) for c in range(4)))
    t.check(".npy, float32 RGBA", texdump(t, n1, marks), tex_want("npy <f4 (%d, %d, 4)" % (TH, TW), 4, tex_value, marks))
    grey = lambda x, y, c: float(x * 1000 + y)
    n2 = os.path.join(d, "grey.npy")
    npy(n2, "<u2", "(%d, %d)" % (TH, TW), b"".join(struct.pack("<H", x * 1000 + y) for y in range(TH) for x in range(TW)))
    got = texdump(t, n2, [((36, 22), "")])
    t.check(".npy, uint16 grey (one channel: viridis)", got[:1] + [re.sub(r"  rgba .*", "", got[1]) if len(got) > 1 else ""],
            [tex_want("npy <u2 (%d, %d)" % (TH, TW), 1, grey, [])[0], "tex at 36,22   36022"])

    # Sizes no file of theirs could hold: said, at once, and no memory taken for them.
    for name, shape in (("huge", "(4611686018427387904, 4, 4)"), ("big", "(60000, 60000, 4)")):
        npy(os.path.join(d, name + ".npy"), "<f4", shape, bytes(64))
    with open(os.path.join(d, "big.hdr"), "wb") as f:
        f.write(b"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 60000 +X 60000\n" + bytes(64))
    with open(os.path.join(d, "big.pfm"), "wb") as f:
        f.write(b"PF\n60000 60000\n-1.0\n" + bytes(64))
    big_png = lambda k, b: struct.pack(">I", len(b)) + k + b + struct.pack(">I", zlib.crc32(k + b))
    with open(os.path.join(d, "big.png"), "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + big_png(b"IHDR", struct.pack(">IIBBBBB", 60000, 60000, 16, 6, 0, 0, 0)) + big_png(b"IDAT", zlib.compress(bytes(64))) + big_png(b"IEND", b""))
    for name in ("huge.npy", "big.npy", "big.hdr", "big.pfm", "big.png"):
        got = texdump(t, os.path.join(d, name), [])
        t.check(name + " with 64 bytes: not opened as a picture", any("60000" in l and "ready" in l for l in got), False)

    # Radiance HDR: RGBE, flat lines and run-length ones (the reader's two kinds).
    def rgbe(r, g, b):
        v = max(r, g, b)
        if v < 1e-32:
            return bytes(4)
        m, e = math.frexp(v)
        s = m * 256 / v
        return bytes([int(r * s), int(g * s), int(b * s), e + 128])
    hdr_v = lambda x, y, c: (x / 8, y / 4, 0.5)[c]
    pix = [[rgbe(*(hdr_v(x, y, c) for c in range(3))) for x in range(TW)] for y in range(TH)]
    decoded = lambda x, y, c: 0.0 if pix[y][x][3] == 0 else pix[y][x][c] * math.ldexp(1, pix[y][x][3] - 136)

    def rle(vals):
        out, i = b"", 0
        while i < len(vals):
            j = i
            while j < len(vals) and j - i < 127 and vals[j] == vals[i]:
                j += 1
            if j - i >= 3:
                out += bytes([128 + j - i, vals[i]])
                i = j
                continue
            j = i
            while j < len(vals) and j - i < 128 and not (j + 2 < len(vals) and vals[j] == vals[j + 1] == vals[j + 2]):
                j += 1
            out += bytes([j - i]) + bytes(vals[i:j])
            i = j
        return out
    for kind in ("flat", "rle"):
        p = os.path.join(d, kind + ".hdr")
        with open(p, "wb") as f:
            f.write(b"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y %d +X %d\n" % (TH, TW))
            for y in range(TH):
                if kind == "flat":
                    f.write(b"".join(pix[y]))
                else:
                    f.write(bytes([2, 2, TW >> 8, TW & 255]) + b"".join(rle([pix[y][x][c] for x in range(TW)]) for c in range(4)))
        at = [((8, 4), ""), ((36, 22), "")]
        got = [re.sub(r"  rgba .*", "", l) for l in texdump(t, p, at)]
        t.check("Radiance HDR, " + kind + " lines", got, [re.sub(r"  rgba .*", "", l) for l in tex_want("Radiance RGBE", 3, decoded, at)])

    # PNG, by blit's own reader: 16-bit kept, every colour type and bit depth,
    # all five row filters, Adam7; the values as stored over the largest,
    # with no gamma (a depth map reads as its numbers).
    f32 = lambda v: struct.unpack("<f", struct.pack("<f", v))[0]

    def png(path, ctype, depth, rows, interlace=False, chunks=b""):
        """rows[y][x] is a tuple of samples (a palette index for type 3)."""
        samples = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
        bpp = max(1, samples * depth // 8)

        def packed(row):
            if depth == 16:
                return b"".join(struct.pack(">%dH" % samples, *px) for px in row)
            if depth == 8:
                return bytes(v for px in row for v in px)
            bits = "".join(format(px[0], "0%db" % depth) for px in row)
            bits += "0" * (-len(bits) % 8)
            return bytes(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8))

        def filtered(lines):
            out, prev = b"", None
            for k, line in enumerate(lines):
                f = k % 5
                prev = prev or bytes(len(line))
                enc = bytearray()
                for i, v in enumerate(line):
                    a = line[i - bpp] if i >= bpp else 0
                    b, c = prev[i], (prev[i - bpp] if i >= bpp else 0)
                    if f == 4:
                        q = a + b - c
                        pa, pb, pc = abs(q - a), abs(q - b), abs(q - c)
                        pred = a if pa <= pb and pa <= pc else b if pb <= pc else c
                    else:
                        pred = (0, a, b, (a + b) // 2)[f]
                    enc.append((v - pred) & 255)
                out += bytes([f]) + bytes(enc)
                prev = line
            return out
        h, w = len(rows), len(rows[0])
        if interlace:
            raw = b""
            for x0, y0, dx, dy in ((0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)):
                sub = [[rows[y][x] for x in range(x0, w, dx)] for y in range(y0, h, dy)]
                if sub and sub[0]:
                    raw += filtered([packed(r) for r in sub])
        else:
            raw = filtered([packed(r) for r in rows])

        def chunk(kind, data):
            return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xffffffff)
        with open(path, "wb") as f:
            f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, ctype, 0, 0, 1 if interlace else 0)) + chunks
                    + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))
        return chunk

    deep = lambda x, y, c: (x * 1771 + y * 313 + c * 9001) % 65536
    at = [((0, 0), ""), ((36, 22), ""), ((17, 9), "")]
    for inter in (False, True):
        for ctype, name, n in ((0, "grey", 1), (4, "grey+alpha", 2), (2, "RGB", 3), (6, "RGBA", 4)):
            p = os.path.join(d, "%s16%s.png" % (name.replace("+", ""), "-adam7" if inter else ""))
            png(p, ctype, 16, [[tuple(deep(x, y, c) for c in range(n)) for x in range(TW)] for y in range(TH)], inter)
            got = [re.sub(r"  rgba .*", "", l) for l in texdump(t, p, at)]
            want = tex_want("PNG %s 16-bit%s" % (name, " interlaced" if inter else ""), n, lambda x, y, c: f32(deep(x, y, c) / 65535), at)
            t.check("PNG, %s 16-bit%s" % (name, ", Adam7" if inter else ""), got, [re.sub(r"  rgba .*", "", l) for l in want])
    # 8-bit RGB; 1, 2 and 4-bit grey; a palette with tRNS's alphas; a grey key colour.
    p = os.path.join(d, "rgb8.png")
    png(p, 2, 8, [[tuple((x * 7 + y * 3 + c * 50) % 256 for c in range(3)) for x in range(TW)] for y in range(TH)])
    got = [re.sub(r"  rgba .*", "", l) for l in texdump(t, p, at)]
    t.check("PNG, RGB 8-bit", got, [re.sub(r"  rgba .*", "", l) for l in tex_want("PNG RGB 8-bit", 3, lambda x, y, c: f32(((x * 7 + y * 3 + c * 50) % 256) / 255), at)])
    for depth in (1, 2, 4):
        p = os.path.join(d, "grey%d.png" % depth)
        top = (1 << depth) - 1
        png(p, 0, depth, [[((x + y) % (top + 1),) for x in range(TW)] for y in range(TH)], depth == 2)
        got = [re.sub(r"  rgba .*", "", l) for l in texdump(t, p, at)]
        t.check("PNG, grey %d-bit (rows ending mid-byte)" % depth, got,
                [re.sub(r"  rgba .*", "", l) for l in tex_want("PNG grey %d-bit%s" % (depth, " interlaced" if depth == 2 else ""), 1, lambda x, y, c: f32(((x + y) % (top + 1)) / top), at)])
    pal = [(10, 20, 30), (200, 100, 0), (255, 255, 255), (0, 128, 255)]
    alphas = [255, 0, 128]  # (the fourth entry: none given, opaque)
    chunk = png(os.path.join(d, "probe.png"), 0, 8, [[(0,)]])
    p = os.path.join(d, "pal.png")
    png(p, 3, 2, [[((x * 3 + y) % 4,) for x in range(TW)] for y in range(TH)], chunks=chunk(b"PLTE", bytes(v for e in pal for v in e)) + chunk(b"tRNS", bytes(alphas)))
    pv = lambda x, y, c: f32((pal[(x * 3 + y) % 4] + ((alphas + [255])[(x * 3 + y) % 4],))[c] / 255)
    got = [re.sub(r"  rgba .*", "", l) for l in texdump(t, p, at)]
    t.check("PNG, a palette with alphas", got, [re.sub(r"  rgba .*", "", l) for l in tex_want("PNG palette 2-bit", 4, pv, at)])
    p = os.path.join(d, "key.png")
    png(p, 0, 16, [[(x * 100,) for x in range(TW)] for y in range(TH)], chunks=chunk(b"tRNS", struct.pack(">H", 500)))
    got = [re.sub(r"  rgba .*", "", l) for l in texdump(t, p, at)]
    t.check("PNG, tRNS's key colour: an alpha of 0 there, 1 elsewhere", got,
            [re.sub(r"  rgba .*", "", l) for l in tex_want("PNG grey 16-bit", 2, lambda x, y, c: f32(x * 100 / 65535) if c == 0 else (0.0 if x == 5 else 1.0), at)])
    # Shown as stored, without sRGB's curve (a PNG's values are already for display): its own bytes back.
    t.check("a PNG shown as its bytes", texdump(t, os.path.join(d, "rgb8.png"), [((17, 9), "")])[1].split("  rgba ")[1], "146,196,246,255")
    with open(os.path.join(d, "cut.png"), "wb") as f:
        f.write(open(os.path.join(d, "RGBA16.png"), "rb").read()[:200])
    t.check("a PNG cut short", texdump(t, os.path.join(d, "cut.png"), []), ["tex not read: the PNG is cut short"])

    # OpenEXR, by the vendored OpenEXRCore: every lossless compression, lines and tiles, half and float.
    fixture = os.path.join(os.path.dirname(t.binary), "blit_exr_fixture")
    t.check("blit_exr_fixture beside blit", os.access(fixture, os.X_OK), True)
    if not os.access(fixture, os.X_OK):
        return
    simd = subprocess.run([fixture, "--simd"], capture_output=True, text=True).stdout.strip()
    print("    OpenJPH's SIMD here: " + simd)
    if simd.startswith("x86_64"):
        t.check("OpenJPH's SIMD chosen (x86_64: SSE at least)", simd not in ("x86_64 generic", "x86_64 mmx"), True)
    for comp in ("none", "rle", "zips", "zip", "piz", "zstd", "htj2k32", "htj2k256"):
        for storage in ("scan", "tile"):
            for ptype in ("half", "float"):
                if comp.startswith("htj2k") and ptype == "float":
                    continue  # (HTJ2K in OpenEXR: half and integer channels only)
                p = os.path.join(d, "%s-%s-%s.exr" % (comp, storage, ptype))
                r = subprocess.run([fixture, p, comp, storage, ptype], capture_output=True, text=True)
                t.check("written: " + os.path.basename(p), r.returncode, 0)
                if r.returncode:
                    print("    " + r.stderr.strip())
                    continue
                fmt = "OpenEXR RGBA" + (" tiled" if storage == "tile" else "")
                t.check("OpenEXR, %s, %s, %s" % (comp, "tiles" if storage == "tile" else "lines", ptype), texdump(t, p, marks), tex_want(fmt, 4, tex_value, marks))
    # Not one: said why.
    bad = os.path.join(d, "bad.exr")
    with open(bad, "wb") as f:
        f.write(b"v/1\x01 not an EXR")
    t.check("not an OpenEXR file", texdump(t, bad, []), ["tex not read: not an OpenEXR file, or one it cannot read"])


def test_inspector(t):
    # A picture read as data opens in the inspector: its tiles (512 texels a
    # side) made once, then made again in place as the view changes; zoomed
    # out, coarser tiles; the value under the mouse; c e r m s n.
    setup(t)
    d = t.path("insp")
    os.makedirs(d, exist_ok=True)
    W, H = 1100, 700
    pfm = os.path.join(d, "ramp.pfm")
    with open(pfm, "wb") as f:  # (grey, little-endian; rows from the bottom: the value is x / 1100 + a hundredth of y)
        f.write(b"Pf\n%d %d\n-1.0\n" % (W, H))
        for y in reversed(range(H)):
            f.write(struct.pack("<%df" % W, *(x / W + y / 100000 for x in range(W))))
    got = run(t, "800x600", "frame;imagewait;frame;imagedump", pfm, where=True)
    t.check("opened in the inspector, three by two tiles of it at step 1",
            re.sub(r" zoom .*", "", got), "ramp.pfm: inspect ready PFM grey float32 1100x700x1 step 1 tiles 6 made 6 updated 0 view grey   0 … 1.006   viridis")
    x0, y0, x1, y1 = at(got)
    scale = (x1 - x0) / W
    # (the pixel at picture column px, in the middle row)
    sx = lambda px: int(x0 + (px + 0.5) * scale)
    my = (y0 + y1) // 2

    def pix(script):
        out = run(t, "800x600", "frame;imagewait;frame;" + script, pfm)
        return [tuple(int(n) for n in p.split(": ")[1].split()) for p in out.split(" ;; ") if p.startswith("pixel")]
    # Grey and linear (m, s): each pixel its value over the range, as a byte.
    lo, hi = 0.0, (W - 1) / W + (H - 1) / 100000
    row = int((my - y0) / scale)  # (the picture's row there: the file's rows are from the bottom, the reader's from the top)
    want = [round(((px / W + row / 100000) - lo) / (hi - lo) * 255) for px in (100, 550, 1000)]
    got = pix("key:m;key:s;frame;" + ";".join("pixel:%d,%d" % (sx(px), my) for px in (100, 550, 1000)))
    t.check("grey and linear: each pixel its value over the range", all(abs(g[0] - w) <= 1 and g[0] == g[1] == g[2] for g, w in zip(got, want)), True)
    if not all(abs(g[0] - w) <= 1 for g, w in zip(got, want)):
        print("    got %s, wanted %s" % (got, want))
    # Exposure: the tiles made again in place, not made anew; the picture brighter.
    out = run(t, "800x600", "frame;imagewait;frame;key:m;key:s;frame;pixel:%d,%d;key:e;frame;imagedump;pixel:%d,%d" % (sx(300), my, sx(300), my), pfm)
    parts = out.split(" ;; ")
    # (m and s together: one frame, the six updated once; then e: again)
    t.check("m s, then e: the six tiles updated in place (Renderer::image_update), none made", re.search(r"tiles \d+ made \d+ updated \d+", parts[1]).group(0), "tiles 6 made 6 updated 12")
    t.check("e: half a stop brighter", "exposure +0.5" in parts[1], True)
    a, b = (int(p.split(": ")[1].split()[0]) for p in (parts[0], parts[2]))
    t.check("e: the pixel brighter by half a stop (x1.41)", abs(b - min(255, round(a * 2 ** 0.5))) <= 1, True)
    # Zoomed out: tiles of every other pixel (step 2), made once.
    got = run(t, "800x600", "frame;imagewait;frame;key:-;key:-;key:-;frame;imagedump", pfm)
    t.check("zoomed out: tiles at step 2, two more", re.search(r"step \d+ tiles \d+ made \d+", got).group(0), "step 2 tiles 8 made 8")
    # The value under the mouse.
    got = run(t, "800x600", "frame;imagewait;frame;mouse:%g,%g;frame;imagedump" % (sx(550) / 2, my / 2), pfm)
    m = re.search(r"under (\d+),(\d+)\s+(\S+)", got)
    # (The mouse goes by points, two pixels each: the column under it one either side of 550.)
    t.check("the value under the mouse", m and (abs(int(m.group(1)) - 550) <= 1, abs(float(m.group(3)) - (int(m.group(1)) / W + int(m.group(2)) / 100000)) < 1e-4), (True, True))
    # The range on show (r), the NaN marks (n).
    got = run(t, "800x600", "frame;imagewait;frame;key:r;key:n;frame;imagedump", pfm)
    t.check("r: the range on show; n: NaN unmarked", re.sub(r".* view ", "", re.sub(r" zoom .*", "", got)), "grey   0 … 1.006 on show   viridis   NaN unmarked")

    # A 16-bit PNG opens here; an 8-bit one in the picture tab.
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xffffffff)
    for depth in (8, 16):
        p = os.path.join(d, "d%d.png" % depth)
        raw = b"".join(b"\0" + (struct.pack(">%dH" % 64, *(x * 1000 for x in range(64))) if depth == 16 else bytes(x * 4 for x in range(64))) for y in range(32))
        with open(p, "wb") as f:
            f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 64, 32, depth, 0, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))
    got = run(t, "800x600", "frame;imagewait;frame;imagedump", os.path.join(d, "d16.png"))
    t.check("a 16-bit PNG: the inspector, shown as stored (no sRGB curve)", re.sub(r" step .* view ", " view ", re.sub(r" zoom .*", "", got)), "d16.png: inspect ready PNG grey 16-bit 64x32x1 view grey   0 … 0.9613   viridis   linear")
    t.check("an 8-bit PNG: the picture tab", run(t, "800x600", "frame;imagewait;frame;imagedump", os.path.join(d, "d8.png")).split(" zoom")[0], "d8.png: ready PNG 64x32 read 64x32")

    # OpenEXR: c goes through all, R, G, B, A and back.
    fixture = os.path.join(os.path.dirname(t.binary), "blit_exr_fixture")
    exr = os.path.join(d, "f.exr")
    subprocess.run([fixture, exr, "zip", "scan", "half"], check=True)
    got = run(t, "800x600", "frame;imagewait;frame;imagedump;key:c;frame;imagedump;key:c;key:c;key:c;key:c;frame;imagedump", exr)
    views = [re.sub(r" zoom .*", "", l).split(" view ")[1] for l in got.split(" ;; ")]
    t.check("OpenEXR: all, then R over its range, then all again", views, ["RGB", "R   0 … 26.5   viridis", "RGB"])
    # Not one: said why, in the tab.
    bad = os.path.join(d, "bad.npy")
    with open(bad, "wb") as f:
        f.write(b"not an array")
    t.check("a file that is not one", run(t, "800x600", "frame;imagewait;frame;imagedump", bad), "bad.npy: inspect failed (not a NumPy array (.npy))")


def png8(path, w, h, px, kind=2):
    """An 8-bit PNG (kind 0 grey, 2 RGB, 6 RGBA), px(x, y) its samples."""
    def chunk(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data) & 0xffffffff)
    raw = b"".join(b"\0" + bytes(v for x in range(w) for v in px(x, y)) for y in range(h))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, kind, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


def npy_grey(path, rows):
    """A float32 array of rows and columns as a .npy."""
    head = "{'descr': '<f4', 'fortran_order': False, 'shape': (%d, %d), }" % (len(rows), len(rows[0]))
    head += " " * (63 - (10 + len(head)) % 64) + "\n"
    with open(path, "wb") as f:
        f.write(b"\x93NUMPY\x01\x00" + struct.pack("<H", len(head)) + head.encode() + b"".join(struct.pack("<%df" % len(r), *r) for r in rows))


def test_pixel_under_the_mouse(t):
    # An ordinary picture's bottom row: the pixel under the mouse and its
    # values, the file's own (a PNG's see-through colours not multiplied by
    # their alpha); gone with the mouse; right after a zoom by the keys.
    pics = setup(t)
    d = t.path("under")
    os.makedirs(d, exist_ok=True)
    p = os.path.join(d, "soft.png")
    value = lambda x, y: (x * 5, y * 7, 200, 3 if x < 20 else 255)  # (an alpha of 3 leaves a colour multiplied by it nothing to be told from)
    png8(p, 40, 30, value, 6)

    def places(file, size="1200x700", before="frame;imagewait;frame;"):
        x0, y0, x1, y1 = at(run(t, size, before + "imagedump", file, where=True))
        return lambda u, v: "mouse:%g,%g;" % ((x0 + u * (x1 - x0)) / 2, (y0 + v * (y1 - y0)) / 2)
    look = "frame;imagewait;frame;imagedump:under"
    on = places(p)
    got = run(t, "1200x700", "frame;imagewait;frame;%s%s;%s%s;mouse:2,2;%s" % (on(3.5 / 40, 4.5 / 30), look, on(30.5 / 40, 20.5 / 30), look, look), p)
    say = lambda x, y: "%d,%d  R %d  G %d  B %d  A %d" % ((x, y) + value(x, y))
    t.check("the pixel under the mouse, two of them, and off the picture", got.split(" ;; "), [say(3, 4), say(30, 20), "nothing under the mouse"])
    b = t.blit(p, size="1200x700")
    b("frame;imagewait;frame;" + on(30.5 / 40, 20.5 / 30) + "frame;imagewait;frame")
    first = b.one("imagedump:under")
    b("key:=;key:=;key:=;key:=;frame;imagewait;frame")
    zoomed = b.one("imagedump:under")
    m = re.match(r"(\d+),(\d+)  R (\d+)  G (\d+)  B 200", zoomed)
    t.check("zoomed by the keys, the mouse still: the pixel now there", (first, zoomed != first, bool(m) and (int(m[3]), int(m[4])) == (int(m[1]) * 5, int(m[2]) * 7)), (say(30, 20), True, True))
    b.close()
    # An animation: the frame on show's. An SVG: its drawing's. A very wide
    # picture, read smaller for the GPU: its own pixels all the same.
    gif = pics + "/anim.gif"
    got = run(t, "1200x700", "frame;imagewait;frame;" + places(gif)(0.5, 0.5) + look, gif)
    t.check("an animation: a frame's colour", re.sub(r"^16,12  ", "", got) in ("R 255  G 0  B 0  A 255", "R 0  G 255  B 0  A 255", "R 0  G 0  B 255  A 255"), True)
    svg = pics + "/shapes.svg"
    show = "frame;keyof:Preview beside the file;frame;imagewait;frame;imagewait;frame;"
    got = run(t, "1200x600", show + places(svg, "1200x600", show)(5.5 / 40, 15.5 / 30) + look, svg)
    t.check("an SVG: its red half", got, "5,15  R 255  G 0  B 0  A 255")
    wide = os.path.join(d, "wide.png")
    png8(wide, 5000, 20, lambda x, y: (x % 251, x // 251, y))
    got = run(t, "1200x700", "frame;imagewait;frame;" + places(wide)(0.6, 0.5) + look, wide)
    m = re.match(r"(\d+),(\d+)  R (\d+)  G (\d+)  B (\d+)  A 255$", got)
    t.check("a picture read smaller: the pixel's own values", bool(m) and (int(m[3]), int(m[4]), int(m[5])) == (int(m[1]) % 251, int(m[1]) // 251, int(m[2])), True)


def test_colour_bar(t):
    # One channel through the colour map has a bar beside it: its ends the
    # array's least and most, its colours the picture's there, in grey too;
    # none for colours; the part on show's range with r; compared side by side, one
    # for each over its own range.
    setup(t)
    d = t.path("bar")
    os.makedirs(d, exist_ok=True)
    a, b = os.path.join(d, "a.npy"), os.path.join(d, "b.npy")
    W, H = 96, 64
    rows = [[x - 20.5 + y * 2 for x in range(W)] for y in range(H)]
    rows[0][0], rows[H - 1][W - 1] = -37.25, 36022.0
    npy_grey(a, rows)
    npy_grey(b, [[v / 4 for v in r] for r in rows])
    see = "frame;imagewait;frame;frame;"
    got = run(t, "1200x700", see + "imagedump:bar;imagedump;key:m;frame;imagedump;imagedump:bar", a, where=True).split(" ;; ")
    t.check("its ends: the array's least and most", re.sub(r" at .*", "", got[0]), "-37.25 … 36022")
    t.check("in grey: the same bar, the picture where it was", (got[3], at(got[2])), (got[0], at(got[1])))
    bar, pic = at(got[0]), at(got[1])
    t.check("beside the picture, as tall as it", (0 < bar[0] - pic[2] < 60, abs(bar[1] - pic[1]) <= 1, abs(bar[3] - pic[3]) <= 1), (True, True, True))
    mid = (bar[0] + bar[2]) // 2
    s = (pic[2] - pic[0]) / W
    got = run(t, "1200x700", see + "pixel:%d,%d;pixel:%d,%d;pixel:%d,%d;pixel:%d,%d" % (mid, bar[1] + 1, pic[2] - s / 2, pic[3] - s / 2, mid, bar[3] - 2, pic[0] + s / 2, pic[1] + s / 2), a)
    px = [tuple(int(n) for n in p.split()) for p in pixels(got).split(" ;; ")]
    near = lambda u, v: all(abs(i - j) <= 6 for i, j in zip(u, v))
    t.check("its top the colour of the most, its bottom of the least", (near(px[0], px[1]), near(px[2], px[3]), near(px[0], px[2])), (True, True, False))
    got = run(t, "1200x700", see + "key:1;key:=;key:=;key:=;key:=;key:=;key:=;key:=;key:=;key:=;key:=;key:=;key:=;key:r;frame;frame;frame;imagedump;imagedump:bar", a).split(" ;; ")
    shown = re.search(r"grey   (\S+) … (\S+) on show", got[0])
    ends = re.match(r"(\S+) … (\S+)", got[1])
    t.check("r, zoomed in: the range on show", bool(shown and ends) and [abs(float(shown[i]) - float(ends[i])) < 0.06 for i in (1, 2)] + [float(ends[2]) < 1000], [True, True, True])
    compare = "comparepics:%s|%s;imagewait;frame;" % (a, b)
    got = run(t, "1400x700", compare + "key:b;frame;frame;imagedump;imagedump:bar", a, where=True).split(" ;; ")
    bars, pic = got[1].split(" | "), at(got[0])
    t.check("side by side: a bar for each, over its own range", [re.sub(r" at .*", "", l) for l in bars], ["-37.25 … 36022", "-9.3125 … 9005.5"])
    t.check("A's on the left, B's on the right", len(bars) == 2 and (at(bars[0])[2] < pic[0], at(bars[1])[0] > pic[2]), (True, True))
    png8(os.path.join(d, "rgb.png"), 8, 8, lambda x, y: (x, y, 9))
    got = run(t, "1200x700", "comparepics:%s|%s;imagewait;frame;imagedump:bar" % ((os.path.join(d, "rgb.png"),) * 2), a)
    t.check("colours: none", got, "no bar")
    got = run(t, "260x200", see + "imagedump:bar", a)
    t.check("no room for one: none", got, "no bar")


def test_file_compares(t):
    # Two pictures compared as pictures wherever two files are: from a folder
    # compare, and by "Compare with another file…"; a picture and another kind
    # of file, or the bytes asked for, as they were.
    setup(t)
    A, B = t.path("A"), t.path("B")
    os.makedirs(A), os.makedirs(B)
    png8(A + "/dot.png", 16, 8, lambda x, y: (x * 16, y * 32, 100))
    png8(B + "/dot.png", 16, 8, lambda x, y: (x * 16, y * 32, 100 if (x, y) != (3, 2) else 151))
    png8(A + "/size.png", 16, 8, lambda x, y: (200, 0, 0))
    png8(B + "/size.png", 16, 24, lambda x, y: (0, 0, 200))
    pointer = "version https://git-lfs.github.com/spec/v1\noid sha256:%s\nsize 12\n"
    t.write("A/far.png", pointer % ("a" * 64)), t.write("B/far.png", pointer % ("b" * 64))
    t.write("A/notes.txt", "one\n")
    b = t.blit(cwd=t.dir, size="1400x800")
    folder = "settle;key:ctrl+U;text:%s/;settle;settle;key:Return;settle"
    b("command:Compare two folders…;" + folder % A + ";" + folder % B + ";foldercmpwait;settle")
    got = b.one("foldercmpdump:go:dot.png;key:Return;frame;imagewait;frame;tabsdump;imagedump")
    t.check("a folder compare's Enter on two PNGs: side by side", ("A/dot.png ⇄ B/dot.png" in got, "view A/dot.png ‖ B/dot.png" in got, "1 of 128 pixels differ" in got), (True, True, True))
    b("command:Close the tab;frame")
    got = b.last("foldercmpdump:go:size.png;key:Return;frame;imagewait;frame;imagedump")
    x0, y0, x1, y1 = at(got)
    t.check("two of different sizes: both whole, and why no difference", ("16 × 8 × 3 and B/size.png 16 × 24 × 3: not compared" in got, round((y1 - y0) / (x1 - x0) * 34)), (True, 24))
    got = pixels(b.one("pixel:%d,%d" % (x1 - 8, y1 - 8)))
    t.check("the taller one's last row drawn", got, "0 0 200")
    b("command:Close the tab;frame")
    got = b.last("foldercmpdump:go:far.png;key:Return;frame;hexdiffwait;hexdiffdump")
    t.check("two Git LFS pointers named as pictures: their lines", got.split(" | ")[0], "1 change")
    b.close()
    pick = "command:%s;frame;text:%s;frame;key:Return;frame;hexdiffwait;imagewait;frame;%s"
    got = run(t, "1400x800", "frame;imagewait;frame;" + pick % ("Compare with another file…", "size.png", "imagedump"), A + "/dot.png")
    t.check("Compare with another file…: the same", "view dot.png ‖ size.png" in got, True)
    got = run(t, "1400x800", "frame;imagewait;frame;" + pick % ("Compare with another file…", "notes.txt", "hexdiffdump"), A + "/dot.png")
    t.check("a picture and a text: their bytes", "no hex diff" not in got and " | at: " in got, True)
    got = run(t, "1400x800", "frame;imagewait;frame;" + pick % ("Compare the bytes with another file…", "size.png", "hexdiffdump"), A + "/dot.png")
    t.check("Compare the bytes…: still the bytes", "no hex diff" not in got and " | at: " in got, True)


def test_compare(t):
    # Two pictures compared in the inspector: A and B flipped between (f, the
    # space bar), their difference (d: |B − A|, again B − A signed), a swipe
    # (w) at the mouse, and the error figures; two of different sizes, said.
    # And a picture's diff in git: its version in the index (or at HEAD)
    # against the file (or the index's), not text.
    setup(t)
    d = t.path("cmp")
    os.makedirs(d, exist_ok=True)

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xffffffff)

    def png(path, w, h, px):
        raw = b"".join(b"\0" + bytes(v for x in range(w) for v in px(x, y)) for y in range(h))
        with open(path, "wb") as f:
            f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))
    base = lambda x, y: ((x * 16) % 256, (y * 32) % 256, 100)
    png(os.path.join(d, "a.png"), 16, 8, base)
    # (B: three pixels changed, by 51 in red (0.2), and one by 255 in blue)
    changed = {(1, 1): 51, (2, 2): 51, (3, 3): 51}
    png(os.path.join(d, "b.png"), 16, 8, lambda x, y: ((base(x, y)[0] + changed.get((x, y), 0)) % 256, base(x, y)[1], 255 if (x, y) == (15, 7) else 100))
    png(os.path.join(d, "small.png"), 8, 8, base)
    a, b = os.path.join(d, "a.png"), os.path.join(d, "b.png")
    # (the figures: over the three channels of the 128 pixels, 3 of 0.2 and one of 155/255)
    diffs = [0.2] * 3 + [155 / 255]
    mse = sum(v * v for v in diffs) / (16 * 8 * 3)

    def views(script, pa=a, pb=b):
        out = run(t, "800x600", "comparepics:%s|%s;imagewait;frame;" % (pa, pb) + script, a)
        return [re.sub(r" zoom .*", "", l).split(" view ", 1)[-1] for l in out.split(" ;; ") if " view " in l or "inspect" in l]
    got = views("imagedump;key:f;frame;imagedump;key:space;frame;imagedump;key:d;frame;imagedump;key:d;frame;imagedump;key:d;frame;imagedump;key:w;frame;imagedump")
    names = [g.split("   ")[0] for g in got]
    t.check("f, the space bar, d, d, d, w: A, B, A, |B − A|, B − A, A, a swipe", names, ["a.png", "b.png", "a.png", "|b.png − a.png|", "b.png − a.png", "a.png", "a.png | b.png"])
    fig = re.search(r"figures (.*?)(?: under|$)", got[0])
    want = "MSE %.3g   PSNR %.4g dB   largest %.4g   4 of 128 pixels differ" % (mse, 10 * math.log10(1 / mse), 155 / 255)
    t.check("the error figures", fig.group(1) if fig else "", want)
    t.check("the difference's range: 0 to the largest, then that each way", [re.search(r"(-?[0-9.]+ … [0-9.]+)", g).group(1) for g in got[3:5]], ["0 … 0.6078", "-0.6078 … 0.6078"])
    # Where the two are the same: no figures but that.
    got = views("imagedump", a, a)
    t.check("the same picture twice", "figures the same: no pixel differs" in got[0], True)
    got = views("imagedump", a, os.path.join(d, "small.png"))
    t.check("two of different sizes: said, A shown", "error a.png is 16 × 8 × 3 and small.png 8 × 8 × 3: not compared" in got[0], True)

    # A grey B beside a colour A: with A's green chosen, B shows the one
    # channel it has, over its own range.
    with open(os.path.join(d, "grey.png"), "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 16, 8, 8, 0, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(b"".join(b"\0" + bytes(51 + 9 * x for x in range(16)) for y in range(8)))) + chunk(b"IEND", b""))
    got = views("key:c;key:c;frame;imagedump;key:f;frame;imagedump;key:r;frame;frame;imagedump", a, os.path.join(d, "grey.png"))
    t.check("green of A; B, which has none: its grey, over its own range, the data's and the part's on show", [g.split("   viridis")[0] for g in got], ["a.png   G   0 … 0.8784", "grey.png   grey   0.2 … 0.7294", "grey.png   grey   0.2 … 0.7294 on show"])
    # An A that cannot be read: said, and nothing more waited for.
    t.write("cmp/bad.png", "not a picture")
    began = time.monotonic()
    out = run(t, "800x600", "comparepics:%s|%s;imagewait;frame;imagedump" % (os.path.join(d, "bad.png"), b), a)
    t.check("an A that is no picture: failed at once", ("inspect failed (bad.png: " in out, time.monotonic() - began < 9), (True, True))

    # A threshold (t, typed): the pixels that differ by more than it marked
    # red over A dimmed, and how many; t again, A.
    got = views("key:t;frame;text:0.1;key:Return;frame;imagedump;key:t;frame;imagedump;key:t;frame;text:0.3;key:Return;frame;imagedump")
    t.check("t 0.1, t, t 0.3: those past it marked, how many; A; again", [(g.split("   ")[0], re.search(r"\d+ past \S+$|pixels differ$", g.split(" under ")[0]).group(0)) for g in got],
            [("a.png, past 0.1 marked", "4 past 0.1"), ("a.png", "pixels differ"), ("a.png, past 0.3 marked", "1 past 0.3")])
    out = run(t, "800x600", "comparepics:%s|%s;imagewait;frame;imagedump" % (a, b), a, where=True)
    x0, y0, x1, y1 = at(out)
    s = (x1 - x0) / 16
    px = lambda x, y: "pixel:%d,%d" % (x0 + (x + 0.5) * s, y0 + (y + 0.5) * s)
    out = run(t, "800x600", "comparepics:%s|%s;imagewait;frame;key:t;frame;text:0.1;key:Return;frame;%s;%s" % (a, b, px(1, 1), px(0, 0)), a)
    t.check("marked red; the rest A at a third", pixels(" ;; ".join(l for l in out.split(" ;; ") if l.startswith("pixel"))), "255 40 40 ;; 0 0 35")
    # Side by side (b): B beside A beyond a gap, the two moved and zoomed
    # together; the value under the mouse of the side it is over.
    out = run(t, "800x600", "comparepics:%s|%s;imagewait;frame;key:b;frame;imagedump" % (a, b), a, where=True)
    x0, y0, x1, y1 = at(out)
    t.check("b: A ‖ B, as wide as both and the gap", (re.sub(r" zoom .*", "", out).split(" view ")[-1].split("   ")[0], round((x1 - x0) / (y1 - y0) * 8)), ("a.png ‖ b.png", 34))
    s = (x1 - x0) / 34
    bx, by = x0 + (18 + 15.5) * s, y0 + 7.5 * s
    out = run(t, "800x600", "comparepics:%s|%s;imagewait;frame;key:b;frame;pixel:%d,%d;mouse:%g,%g;frame;imagedump" % (a, b, bx, by, bx / 2, by / 2), a)
    t.check("B's last pixel at its place: blue", pixels(out.split(" ;; ")[0]).split()[2], "255")
    t.check("the mouse over B: B's value", re.search(r"under (\d+,\d+)\s+(\S+): R \S+\s+G \S+\s+B (\S+)", out).groups() if " under " in out else None, ("15,7", "b.png", "1"))

    # git: a changed PNG's diff, its version in the index against the file.
    if not shutil.which("git"):
        return
    repo = os.path.join(d, "repo")
    env = dict(t.env, GIT_CONFIG_GLOBAL="/dev/null", GIT_CONFIG_SYSTEM="/dev/null")
    g = lambda *args: subprocess.run(["git", "-C", repo] + list(args), env=env, capture_output=True, text=True)
    os.makedirs(repo, exist_ok=True)
    g("init", "-q", "-b", "main")
    g("config", "user.name", "t"), g("config", "user.email", "t@example.invalid"), g("config", "commit.gpgsign", "false")
    shutil.copy(a, os.path.join(repo, "pic.png"))
    g("add", "-A"), g("commit", "-q", "-m", "one")
    shutil.copy(b, os.path.join(repo, "pic.png"))
    pic = os.path.join(repo, "pic.png")
    t.init(INIT.replace("blit.opt.git.enabled = false\n", ""))  # (git on, for this part)
    out = run(t, "800x600", "workdir:%s;git:diff:pic.png;gitwait;imagewait;frame;imagedump;tabsdump" % repo, pic)
    lines = out.split(" ;; ")
    t.check("a PNG's diff: the index's against the file, compared", [re.sub(r" zoom .*", "", l).split(" view ")[-1].split("   ")[0] for l in lines if "inspect" in l], ["index"])
    t.check("its figures", any(want in l for l in lines), True)
    t.check("its tab", any("pic.png (changes)" in l for l in lines), True)
    g("add", "pic.png")
    out = run(t, "800x600", "workdir:%s;git:staged:pic.png;gitwait;imagewait;frame;imagedump;key:f;frame;imagedump" % repo, pic)
    t.check("staged: HEAD's against the index's", [re.sub(r" zoom .*", "", l).split(" view ")[-1].split("   ")[0] for l in out.split(" ;; ") if "inspect" in l], ["HEAD", "staged"])
    # One added, and one taken away: the version there is, alone, and why.
    shutil.copy(b, os.path.join(repo, "new.png"))
    g("add", "new.png"), g("rm", "-q", "--cached", "pic.png")
    for name, side, none in (("new.png", "staged", "HEAD"), ("pic.png", "HEAD", "staged")):
        out = run(t, "800x600", "workdir:%s;git:staged:%s;gitwait;imagewait;frame;imagedump;tabsdump" % (repo, name), pic)
        t.check(name + ": shown alone", ("Shown alone: %s. There is no picture for %s: " % (side, none) in out, " 16 × 8 × 3" in out or "16x8" in out, "failed" in out), (True, True, False))


def test_latex_build_and_synctex(t):
    # A LaTeX document built (a stand-in latexmk that writes a PDF and a
    # .synctex.gz, logging how it was run) from a chapter whose "% !TEX
    # root" names main.tex: the PDF in a split beside it. Then SyncTeX (a
    # stand-in synctex answering as TeX Live's does): the cursor's place
    # shown in the PDF (page 3), and Cmd+click on the PDF back to the
    # chapter's line 2.
    pics = setup(t)
    doc = t.path("doc")
    t.write("doc/main.tex", "\\documentclass{article}\n\\begin{document}\n\\input{chap}\n\\end{document}\n")
    t.write("doc/chap.tex", "% !TEX root = main.tex\nA chapter line\nand another\n")
    log = t.path("log")
    t.write("bin/latexmk", "#!/bin/sh\necho \"latexmk $*\" >> %s\ncp %s/pages.pdf main.pdf\n: > main.synctex.gz\n" % (log, pics))
    t.write(
        "bin/synctex",
        "#!/bin/sh\necho \"synctex $*\" >> %s\nif [ \"$1\" = view ]; then printf 'SyncTeX result begin\\nOutput:x\\nPage:3\\nx:10\\ny:20\\nSyncTeX result end\\n'; "
        "else printf 'SyncTeX result begin\\nInput:%s/./chap.tex\\nLine:2\\nColumn:-1\\nSyncTeX result end\\n'; fi\n" % (log, doc),
    )
    for n in ("latexmk", "synctex"):
        os.chmod(t.path("bin/" + n), 0o755)
    env = {"PATH": t.path("bin") + os.pathsep + t.env["PATH"]}
    b = t.blit(t.path("doc/chap.tex"), size="1400x900", env=env)
    b("frame;command:Build the document (LaTeX or Typst);buildwait;settle;frame;pdfwait;frame")
    got = re.sub(r", zoom.*", "", b.one("pdfdump"))
    t.check("built from the chapter: main.tex's PDF beside it", got, "main.pdf: ready, 3 pages, page 1")
    with open(log) as f:
        t.check("latexmk with SyncTeX, on the root", f.read(), "latexmk -pdf -synctex=1 -interaction=nonstopmode -file-line-error main.tex\n")
    b("command:Show the place in the PDF (SyncTeX);settle;frame;pdfwait;frame")
    t.check("the cursor's place in the PDF: page 3", re.sub(r", zoom.*", "", b.one("pdfdump")), "main.pdf: ready, 3 pages, page 3")
    x0, y0, x1, y1 = at(b.one("pdfpage:3"))
    b("click:%d,%d,1,cmd;release;settle;frame" % ((x0 + x1) // 4, (max(y0, 0) + 60) // 2))  # (pixels, at twice the points)
    t.check("Cmd+click on the PDF: the chapter at line 2", b.one("lua:print(blit.info().name);caretdump"), "blit: chap.tex|*2:1")
    with open(log) as f:
        lines = f.read().splitlines()
    t.check("synctex asked both ways", [re.sub(r"edit -o 3:[0-9.]+:[0-9.]+:", "edit -o 3:X:Y:", l.replace(doc + "/", "")) for l in lines[1:]],
            ["synctex view -i 1:1:chap.tex -o main.pdf", "synctex edit -o 3:X:Y:main.pdf"])
    # The document's .bib, .sty and .cls are parts of it: saved, or built from,
    # it is main.tex that is built; one of no document is not given to LaTeX.
    t.write("doc/refs.bib", "@book{a, title={A}}\n")
    b("open:%s;frame;text:x;save;buildwait;settle;frame;pdfwait;frame" % t.path("doc/refs.bib"))
    t.write("doc/house.sty", "\\ProvidesPackage{house}\n")
    b("open:%s;frame;command:Build the document (LaTeX or Typst);buildwait;settle;frame;pdfwait;frame" % t.path("doc/house.sty"))
    with open(log) as f:
        t.check("its .bib saved and its .sty built: main.tex, both times", [l.split()[-1] for l in f.read().splitlines() if l.startswith("latexmk")], ["main.tex"] * 3)
    t.write("alone/refs.bib", "@book{a, title={A}}\n")
    out = b("open:%s;frame;command:Build the document (LaTeX or Typst);frame" % t.path("alone/refs.bib"))
    t.check("one of no document: said", any("No document of refs.bib's in its folder" in l for l in out), True)
    # Typst: typst compile (a stand-in), its PDF beside it as well.
    t.write("doc/paper.typ", "= A paper\n")
    t.write("bin/typst", "#!/bin/sh\necho \"typst $*\" >> %s\ncp %s/pages.pdf paper.pdf\n" % (log, pics))
    os.chmod(t.path("bin/typst"), 0o755)
    b("open:%s;frame;command:Build the document (LaTeX or Typst);buildwait;settle;frame;pdfwait;frame" % t.path("doc/paper.typ"))
    with open(log) as f:
        t.check("typst compile, and its PDF", (f.read().splitlines()[-1], re.sub(r", page.*", "", b.one("pdfdump"))), ("typst compile paper.typ", "paper.pdf: ready, 3 pages"))


def test_latex_on_another_machine(t):
    # A document on another machine (tests/fake-ssh.sh): built there, once
    # what was typed is written there; its PDF from there beside it; its
    # places asked there, both ways; saved again, built again; and what
    # cannot be, said with the machine's name.
    pics = setup(t)
    doc, log, r = t.path("there/doc"), t.path("log"), "ssh://box" + t.path("there/doc")
    env = {"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")}
    t.write("there/.profile", 'PATH="%s:$PATH"\n' % t.path("bin"))
    t.write("there/doc/main.tex", "\\documentclass{article}\n\\begin{document}\n\\input{chap}\n\\end{document}\n")
    t.write("there/doc/chap.tex", "A chapter line\nand another\n")
    t.write("bin/latexmk", "#!/bin/sh\necho \"latexmk $HOME $(pwd) $5 $(head -1 chap.tex)\" >> %s\ncp %s/pages.pdf main.pdf\n: > main.synctex.gz\n" % (log, pics), 0o755)
    t.write(
        "bin/synctex",
        "#!/bin/sh\necho \"synctex $HOME $*\" >> %s\nif [ \"$1\" = view ]; then printf 'SyncTeX result begin\\nOutput:x\\nPage:3\\nx:10\\ny:20\\nSyncTeX result end\\n'; "
        "else printf 'SyncTeX result begin\\nInput:%s/./notes.tex\\nLine:2\\nColumn:-1\\nSyncTeX result end\\n'; fi\n" % (log, doc),
        0o755,
    )
    t.write("there/doc/notes.tex", "one\ntwo\n")

    def logged():
        with open(log) as f:
            return [l.replace(doc, "DOC").replace(t.path("there"), "HOME") for l in f.read().splitlines()]

    ready = "remotewait;buildwait;remotewait;settle;frame;pdfwait;frame"
    b = t.blit(r + "/chap.tex", size="1400x900", env=env)
    out = b("remotewait;frame;command:Show the place in the PDF (SyncTeX);remotewait;settle;frame")
    t.check("no PDF there yet: said", any("No PDF yet" in l for l in out), True)
    b("text:New ;command:Build the document (LaTeX or Typst);" + ready)
    t.check("built there, from the text just typed", logged(), ["latexmk HOME DOC main.tex New A chapter line"])
    t.check("its PDF beside it", re.sub(r", zoom.*", "", b.one("pdfdump")), "main.pdf: ready, 3 pages, page 1")
    b("command:Show the place in the PDF (SyncTeX);remotewait;settle;frame;pdfwait;frame")
    t.check("the cursor's place in it: page 3", re.sub(r", zoom.*", "", b.one("pdfdump")), "main.pdf: ready, 3 pages, page 3")
    x0, y0, x1, y1 = at(b.one("pdfpage:3"))
    b("click:%d,%d,1,cmd;release;settle;remotewait;frame" % ((x0 + x1) // 4, (max(y0, 0) + 60) // 2))
    t.check("Cmd+click on it: a file there not open yet, at line 2", b.one("lua:print(blit.info().name);caretdump"), "blit: notes.tex|*2:1")
    t.check("synctex asked there, by its paths", [re.sub(r"3:[0-9.]+:[0-9.]+:", "3:X:Y:", l) for l in logged()[1:]],
            ["synctex HOME view -i 1:5:DOC/chap.tex -o DOC/main.pdf", "synctex HOME edit -o 3:X:Y:DOC/main.pdf"])
    b("open:%s/chap.tex;frame;text:er;save;%s" % (r, ready))
    t.check("saved again: built again", logged()[-1], "latexmk HOME DOC main.tex New erA chapter line")
    t.write("bin/latexmk", "#!/bin/sh\necho './chap.tex:2: Undefined control sequence.'\nexit 1\n", 0o755)
    out = b("command:Build the document (LaTeX or Typst);" + ready)
    t.check("one that fails: said, with the machine", any("LaTeX could not build main.tex on box" in l for l in out), True)


def test_copying_the_picture(t):
    """y, or "Copy the picture": the picture in front on the clipboard as a PNG, whole at its own size; the inspector's as it shows it."""
    d = t.path("copy")
    os.makedirs(d, exist_ok=True)

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xffffffff)

    def png(path, w, h, px):
        raw = b"".join(b"\0" + bytes(v for x in range(w) for v in px(x, y)) for y in range(h))
        with open(path, "wb") as f:
            f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))
    a, b, out = (os.path.join(d, n) for n in ("a.png", "b.png", "out.png"))
    png(a, 16, 8, lambda x, y: (x * 16, y * 32, 100))
    png(b, 16, 8, lambda x, y: (x * 16, y * 32, 255 if (x, y) == (15, 7) else 100))

    def size():
        with open(out, "rb") as f:
            head = f.read(24)
        return struct.unpack(">II", head[16:24]) if head.startswith(b"\x89PNG") else head[:8]
    got = run(t, "800x600", "imagewait;frame;key:y;settle;frame;toastdump;clippicturesave:" + out, a)
    t.check("said", "Copied the picture (16 x 8)" in got, True)
    with open(a, "rb") as f, open(out, "rb") as g:
        t.check("a PNG: its own bytes", f.read() == g.read(), True)
    svg = os.path.join(d, "s.svg")
    with open(svg, "w") as f:
        f.write('<svg xmlns="http://www.w3.org/2000/svg" width="20" height="10"><rect width="20" height="10" fill="red"/></svg>')
    run(t, "800x600", "frame;command:Preview beside the file (Markdown, a notebook, or an SVG\'s picture);imagewait;frame;command:Copy the picture;settle;frame;clippicturesave:" + out, svg)
    w, h = size()
    t.check("an SVG: a PNG at least its own size, its shape kept", (w >= 20, w == 2 * h), (True, True))
    run(t, "800x600", "comparepics:%s|%s;imagewait;frame;key:b;frame;key:y;settle;frame;clippicturesave:%s" % (a, b, out), a)
    t.check("two compared side by side: both, and the gap", size(), (34, 8))
    run(t, "800x600", "comparepics:%s|%s;imagewait;frame;key:d;frame;key:y;settle;frame;clippicturesave:%s" % (a, b, out), a)
    t.check("their difference", size(), (16, 8))
    t.check("no picture in front: said", "No picture in front" in run(t, "800x600", "frame;command:Copy the picture;frame;toastdump", t.write("copy/x.txt", "x\n")), True)

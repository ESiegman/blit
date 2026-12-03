"""Pictures: an image file in its tab (what it says of it, its pixels where
they should be, a see-through part over a checkerboard, zoomed by keys and
a pinch, moved by keys and by dragging), a very large one read smaller,
one that is not a picture, one whose file changes, one on another machine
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
import struct
import subprocess
import zlib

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
    # A click on a picture there opens it, in a tab of its own.
    t.check(
        "a picture in the preview, clicked: its file opened",
        run(t, "1400x1000", "frame;mdpreview;frame;imagewait;frame;mdwait;click:400,95;frame;imagewait;frame;dump;imagedump", pics + "/pics.md"),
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
    got = run(t, "1200x900", "frame;pdfwait;frame;pdfwait;pdfoutline;key:o;frame;pdfoutline;click:50,65;release;frame;pdfwait;pdfdump;click:50,80;release;frame;pdfdump;key:o;frame;pdfdump", tp)
    t.check(
        "its outline, in a box at the side, an entry clicked",
        re.sub(r", drawn [0-9+]*(,[0-9][0-9+]*)*", "", got),
        "The first page (page 1) ;; Page two (page 2) ;;   Its last line (page 2) ;;  ;; +>The first page (page 1) ;; Page two (page 2) ;;   Its last line (page 2) ;;  ;; text.pdf: ready, 2 pages, page 2, zoom 65%, top 802 ;; text.pdf: ready, 2 pages, page 2, zoom 65%, top 894 ;; text.pdf: ready, 2 pages, page 2, zoom 95%, top 894",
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
            "+>The first page (page 1) ;; Page two (page 2) ;;   Its last line (page 2) ;;  ;; +The first page (page 1) ;; Page two (page 2) ;; >  Its last line (page 2) ;;  ;; page 2, zoom 65%, top 894 ;; page 1, zoom 65%, top 0 ;; The first page (page 1) ;; Page two (page 2) ;;   Its last line (page 2) ;; ")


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
        "\"%s\" \"$@\" | exec perl -e '$| = 1; my $rate = $ENV{BLIT_NARROW}; while ((my $n = sysread(STDIN, my $b, 16384)) > 0) { syswrite(STDOUT, $b) or exit 0; select(undef, undef, undef, $n / $rate) }'\n"
        % os.path.join(t.here, "fake-ssh.sh"),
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

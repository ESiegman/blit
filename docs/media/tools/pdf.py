#!/usr/bin/env python3
"""pdf.py NOTE.md SOURCE OUT.pdf: a two-page paper for the docs' PDF shot: the
note's words under a title, then the source as a listing. (Written by hand,
with the fonts every reader has, so that it needs nothing installed.)"""
import sys
import textwrap

note, source = open(sys.argv[1], encoding="utf-8").read(), open(sys.argv[2], encoding="utf-8").read()


def shown(text):
    return "(" + text.replace("\\", r"\\").replace("(", r"\(").replace(")", r"\)") + ") Tj"


def lines_at(lines, font, size, x, y, lead):
    return ["BT /%s %g Tf %g TL %g %g Td" % (font, size, lead, x, y)] + [shown(l) + " T*" for l in lines] + ["ET"]


words, fenced = [], False
for paragraph in note.split("\n\n")[1:]:
    fenced ^= paragraph.count("```") % 2 == 1
    if not fenced and paragraph[0] not in "`|#":
        words += textwrap.wrap(paragraph.lstrip("> ").replace("`", ""), 88) + [""]
table = [l.strip("| ").split("|") for l in note.splitlines() if l.startswith("|") and "--" not in l]
words += ["%-12s%-12s%s" % tuple(c.strip() for c in row) for row in table]
code = ["%3d  %s" % (i + 1, l) for i, l in enumerate(source.splitlines())]
pages = [
    lines_at([note.split("\n")[0].lstrip("# ")], "F2", 20, 64, 760, 24) + lines_at(words, "F1", 11, 64, 720, 16)
    + lines_at(["Listing 1: the step and the energy of the bodies"], "F2", 11, 64, 480, 16) + lines_at(code[:26], "F3", 9, 64, 456, 14),
    lines_at(code[26:], "F3", 9, 64, 760, 14),
]

objects = ["<< /Type /Catalog /Pages 2 0 R >>",
           "<< /Type /Pages /Count %d /Kids [%s] >>" % (len(pages), " ".join("%d 0 R" % (6 + 2 * i) for i in range(len(pages))))]
objects += ["<< /Type /Font /Subtype /Type1 /BaseFont /%s >>" % f for f in ("Helvetica", "Helvetica-Bold", "Courier")]
for i, page in enumerate(pages):
    stream = "\n".join(page)
    objects.append("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << /Font << /F1 3 0 R /F2 4 0 R /F3 5 0 R >> >> /Contents %d 0 R >>" % (7 + 2 * i))
    objects.append("<< /Length %d >>\nstream\n%s\nendstream" % (len(stream), stream))
out, places = "%PDF-1.4\n", []
for i, o in enumerate(objects):
    places.append(len(out))
    out += "%d 0 obj\n%s\nendobj\n" % (i + 1, o)
start = len(out)
out += "xref\n0 %d\n0000000000 65535 f \n" % (len(objects) + 1) + "".join("%010d 00000 n \n" % p for p in places)
out += "trailer << /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (len(objects) + 1, start)
open(sys.argv[3], "w", encoding="ascii").write(out)

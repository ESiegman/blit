"""Jupyter notebooks as notes: one imported by its command (its text, its
cells, what they gave, their pictures), and exported again with nothing
lost, changed or not; a note of blit's own given out as a notebook; what is
there already is asked about. How the one is written as the other is
tests/notebooknote_test.cpp.
"""

import base64
import json
import os
import re

import drive

RED = "iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAIAAAD91JpzAAAAEElEQVR4nGP4z8AARAwQCgAf7gP9i18U1AAAAABJRU5ErkJggg=="


def lines(s):
    return s.splitlines(True)


def notebook():
    """One with cells of each kind, and outputs a note has no words for."""
    code = lambda id, source, outputs=(), count=None: {"cell_type": "code", "execution_count": count, "id": id, "metadata": {"tags": [id]}, "outputs": list(outputs), "source": lines(source)}
    text = lambda id, source: {"cell_type": "markdown", "id": id, "metadata": {}, "source": lines(source)}
    return {"cells": [
        text("a1", "# Orbits\n\nThe first steps."),
        code("a2", "x = 20\nprint(x)", [{"name": "stdout", "output_type": "stream", "text": ["20\n"]}], 1),
        text("a3", "One text cell,"),
        text("a4", "and another under it:\n\n```python\nnot_a_cell()\n```"),
        code("a5", "%%bash\necho hi", [{"name": "stdout", "output_type": "stream", "text": ["hi\n"]}], 2),
        code("a6", "table", [{"data": {"text/html": ["<b>", "20</b>"], "text/plain": ["a table"]}, "execution_count": 3, "metadata": {"m": 1}, "output_type": "execute_result"}], 3),
        code("a7", "plot()", [{"data": {"image/png": RED + "\n", "text/plain": ["<Figure>"]}, "metadata": {}, "output_type": "display_data"}], 4),
        {"cell_type": "raw", "id": "a8", "metadata": {}, "source": ["as it is"]},
        code("a9", "1 / 0", [{"ename": "ZeroDivisionError", "evalue": "division by zero", "output_type": "error", "traceback": ["\x1b[31mZeroDivisionError\x1b[0m: division by zero"]}], 5),
        code("b1", ""),
    ], "metadata": {"kernelspec": {"display_name": "Python 3", "language": "python", "name": "python3"}, "language_info": {"name": "python", "version": "3.12.1"}, "mine": {"kept": True}}, "nbformat": 4, "nbformat_minor": 5}


def setup(t):
    folder = t.path("Notes")
    os.makedirs(folder, exist_ok=True)
    t.init("blit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\nblit.opt.notes.folder = \"%s\"\n" % folder)
    return t.write("work/Lab 3.ipynb", json.dumps(notebook(), indent=1) + "\n")


def read(path):
    with open(path) as f:
        return f.read()


def export_to(path):
    """The command, and its file typed over the one offered."""
    return "command:Export the note as a Jupyter notebook…;key:ctrl+U;text:%s;key:Return;messagewait:Exported" % path


def test_import_and_export(t):
    nb = setup(t)
    out = t.once("frame;docwait;command:Import a Jupyter notebook as a note…;docwait;frame;mdwait", nb)
    note = t.path("Notes", "Lab 3.md")
    text = read(note) if os.path.exists(note) else "\n".join(out)
    t.check("the note says what it was made of", text.startswith("---\nnotebook: Lab 3.ipynb\n---\n\n# Orbits\n\nThe first steps.\n"), True)
    t.check("its cells, in order", re.findall(r"^```(\w+)$", text, re.M), ["python", "python", "bash", "python", "python", "raw", "python", "python"])
    t.check("what one gave", re.search(r"```python\nx = 20\nprint\(x\)\n```\n```output run:[0-9a-f]{8}\n20\n```\n", text) is not None, True)
    pictures = [f for f in os.listdir(t.path("Notes", "attachments")) if f.endswith(".png")]
    t.check("its picture, linked", (len(pictures), "![[%s]]" % pictures[0] in text if pictures else ""), (1, True))
    t.check("the notebook as it was", json.loads(read(nb)), notebook())

    # Out again: the same file.
    os.makedirs(t.path("out"))
    t.once("frame;mdwait;" + export_to(t.path("out/Again")), note)
    t.check("exported: every byte as it was", os.path.exists(t.path("out/Again.ipynb")) and read(t.path("out/Again.ipynb")) == read(nb), True)

    # With a cell changed, and one of the text's: those alone are others.
    t.write("Notes/Lab 3.md", text.replace("print(x)", "print(x + 1)").replace("The first steps.", "The first two steps."))
    t.once("frame;mdwait;" + export_to(t.path("out/Changed.ipynb")), note)
    now, was = json.loads(read(t.path("out/Changed.ipynb"))), notebook()
    t.check("changed: the others are what they were", (len(now["cells"]), now["cells"][2:], now["metadata"]), (10, was["cells"][2:], was["metadata"]))
    t.check("and the two that changed", ["".join(c["source"]) for c in now["cells"][:2]], ["# Orbits\n\nThe first two steps.", "x = 20\nprint(x + 1)"])


def test_a_note_given_out(t):
    # A note no notebook was: its cells' languages, outputs and pictures.
    # It is offered beside the note.
    setup(t)
    t.write("Notes/attachments/cell-00000000-11111111.png", base64.b64decode(RED))
    note = t.write("Notes/Own.md", "# Own\n\n```python\n6 * 7\n```\n```output run:00000000\n42\n```\n![[cell-00000000-11111111.png]]\n\n```sh\necho hi\n```\n\n```json\n{}\n```\n")
    out = t.once("frame;mdwait;command:Export the note as a Jupyter notebook…;key:Return;docwait;frame", note)
    made = t.path("Notes", "Own.ipynb")
    cells = json.loads(read(made))["cells"] if os.path.exists(made) else out
    t.check("its cells", [(c["cell_type"], "".join(c["source"])) for c in cells], [("markdown", "# Own"), ("code", "6 * 7"), ("code", "%%bash\necho hi"), ("markdown", "```json\n{}\n```")])
    t.check("what one gave, its picture in it", [sorted(o.get("data", {}) or [o.get("text")]) for o in cells[1]["outputs"]], [[["42\n"]], ["image/png", "text/plain"]])
    t.write("Notes/Own.ipynb", "{}")
    out = t.once("frame;mdwait;command:Export the note as a Jupyter notebook…;key:Return;docwait;frame;askeddefault;asked", note)
    t.check("one there already: asked about", out[-2:], ["Cancel", "Own.ipynb is there already, and blit has no record of writing it. Write over it?"])


def test_what_cannot_be(t):
    setup(t)
    bad = t.write("work/Bad.ipynb", "no notebook\n")
    out = t.once("frame;docwait;command:Import a Jupyter notebook as a note…;key:ctrl+U;text:%s;key:Return;messagewait:not a Jupyter notebook" % bad, t.write("work/a.txt", "a\n"))
    t.check("not a notebook: said", [l for l in out if "messagewait" in l], [])
    t.check("and no note is made", os.listdir(t.path("Notes")), [])

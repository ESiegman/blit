"""Runnable cells in notes: a note's fenced code run in a kernel for each of
its languages (the folder's Python, a shell, a Jupyter kernel), which keep
their state side by side while the note is open; what each cell gives saved
in the note under it, and said to be out of date once its code, or that of
a cell above it, is another. Opening a note runs nothing.

The Jupyter kernels are stand-ins (a small jupyter_client of the test's own,
FAKE below); a real one is run where a Python has jupyter_client. How
outputs are written into a note and read back is tests/noteoutput_test.cpp,
the shell's side of its kernel tests/shellkernel_test.cpp, a language's
kernelspec tests/jupyterspecs_test.cpp.
"""

import os
import re
import shutil
import subprocess
import sys

import drive

NOTE = """# Three languages

```python
x = 20
```

```sh
y=5
```

Some prose between them.

```python
print(x + 1)
x * 2
```

```sh
echo "y is $y"
```

```js
no kernel runs this
```

```yaml
not: code
```
"""

# A jupyter_client with kernels of its own: a language of lines, "a <- 3 + b"
# and "say(a)", which can sleep, fail and be interrupted. Its kernelspecs
# say R and Julia (two of them: the later version is the one to take).
FAKE = r'''
import queue, sys, threading, time, uuid


class Specs:
    def get_all_specs(self):
        return {"ir": {"spec": {"display_name": "R", "language": "R"}}, "julia-1.9": {"spec": {"display_name": "Julia 1.9", "language": "julia"}},
                "julia-1.11": {"spec": {"display_name": "Julia 1.11", "language": "julia"}}}


class Client:
    def __init__(self, name):
        self.name, self.names, self.count, self.stop = name, {}, 0, threading.Event()
        self.iopub, self.shell, self.asked, self.stdin, self.typed = (queue.Queue() for _ in range(5))
        self.session = self.shell_channel = self.stdin_channel = self
        threading.Thread(target=self.work, daemon=True).start()

    def msg(self, kind, content):
        return {"header": {"msg_id": uuid.uuid4().hex, "msg_type": kind}, "content": content}

    def send(self, msg):
        (self.typed if msg["header"]["msg_type"] == "input_reply" else self.asked).put(msg)

    def get_iopub_msg(self, timeout=None):
        return self.iopub.get(timeout=timeout)

    def get_shell_msg(self, timeout=None):
        return self.shell.get(timeout=timeout)

    def get_stdin_msg(self, timeout=None):
        return self.stdin.get(timeout=timeout)

    def read(self, m, prompt):  # (readline(prompt), as a kernel asks its client for it)
        if not m["content"].get("allow_stdin"):
            raise RuntimeError("no input here")
        self.stdin.put({"msg_type": "input_request", "header": {"msg_type": "input_request"}, "parent_header": {"msg_id": m["header"]["msg_id"]}, "content": {"prompt": prompt, "password": False}})
        return self.typed.get()["content"]["value"]

    def work(self):
        while True:
            m = self.asked.get()
            to = {"msg_id": m["header"]["msg_id"]}
            tell = lambda kind, content: self.iopub.put({"msg_type": kind, "header": {"msg_type": kind}, "parent_header": to, "content": content})
            if m["header"]["msg_type"] == "kernel_info_request":
                self.shell.put({"parent_header": to, "content": {"language_info": {"name": "R" if self.name == "ir" else "julia"}, "implementation": self.name}})
                continue
            code, ok = m["content"]["code"], True
            if not m["content"].get("store_history"):
                tell("stream", {"name": "stdout", "text": "name,type,shape,value\n" + "".join('"%s","numeric","","%s"\n' % kv for kv in sorted(self.names.items()))})
            else:
                self.count += 1
                self.stop.clear()
                tell("execute_input", {"code": code, "execution_count": self.count})
                try:
                    for line in filter(None, code.split("\n")):
                        if " <- " in line:
                            name, value = line.split(" <- ")
                            self.names[name] = eval(value, {"readline": lambda p: self.read(m, p)}, self.names)
                        else:
                            eval(line, {"say": lambda v: tell("stream", {"name": "stdout", "text": "%s says %s\n" % (self.name, v)}), "sleep": self.sleep,
                                        "table": lambda: tell("display_data", {"data": {"text/plain": "a b", "text/html": "<table><tr><th>a</th><th>b</th></tr><tr><td>1</td><td>two</td></tr></table>"}, "metadata": {}})},
                                 self.names)
                except BaseException as e:
                    ok = False
                    tell("error", {"ename": type(e).__name__, "evalue": str(e), "traceback": ["%s: %s" % (type(e).__name__, e)]})
            tell("status", {"execution_state": "idle"})
            self.shell.put({"parent_header": to, "content": {"status": "ok" if ok else "error", "execution_count": self.count}})

    def sleep(self, seconds):
        if self.stop.wait(seconds):
            raise RuntimeError("interrupted")


class Manager:
    def __init__(self, client):
        self.client = client

    def interrupt_kernel(self):
        self.client.stop.set()

    def is_alive(self):
        return True

    def shutdown_kernel(self, now=False):
        pass


def start_new_kernel(kernel_name, cwd):
    c = Client(kernel_name)
    return Manager(c), c
'''


def setup(t, text=NOTE, extra="", modal=False, bare=True):
    """A notes folder with one note, whose Python is python3 (`bare`: without
    what is installed into it): the note's path."""
    folder = t.path("Notes")
    os.makedirs(folder, exist_ok=True)
    t.write("Notes/.venv/bin/python", '#!/bin/sh\nexec python3 %s"$@"\n' % ("-S " if bare else ""), 0o755)
    t.init(
        "blit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.lsp.enabled = false\n"
        + "blit.opt.editor.modal = %s\n" % ("true" if modal else "false")
        + 'blit.opt.notes.folder = "%s"\n' % folder
        + extra
    )
    return t.write("Notes/Runs.md", text)


def jupyter(t):
    """The stand-in's folder on the path of every Python started."""
    t.write("fake/jupyter_client/__init__.py", FAKE)
    t.write("fake/jupyter_client/kernelspec.py", "from jupyter_client import Specs as KernelSpecManager\n")
    t.write("fake/jupyter_client/manager.py", "from jupyter_client import start_new_kernel\n")
    return {"PYTHONPATH": t.path("fake"), "SHELL": "/bin/bash"}


def at(line, col=1):
    """To a line and column of a note from its start (both from 1)."""
    return ";".join(["key:ctrl+Home" if not sys.platform == "darwin" else "key:cmd+Up"] + ["key:Down"] * (line - 1) + ["key:Right"] * (col - 1))


def run(t, script, path, env=None, **kw):
    e = {"SHELL": "/bin/bash"}
    e.update(env or {})
    return t.once("frame;mdwait;" + script, path, env=e, **kw)


def read(path):
    with open(path) as f:
        return f.read()


def plain(text):
    """A note's text with its runs' names, which are hashes, as X."""
    return re.sub(r"run:[0-9a-f]{8}", "run:X", text)


def cells(out):
    """What noterundump:cells printed last."""
    i = max(k for k, l in enumerate(out) if l == "noterun cells:")
    return [l for l in out[i + 1:] if re.match(r"^\d+ [a-z+]+\d+ ", l)]


def cell(text, lang, nth):
    """What is saved under the nth block of a language (from 0)."""
    at = [m.end() for m in re.finditer(r"^```%s\n.*?^```\n" % re.escape(lang), text, re.M | re.S)][nth]
    rest = plain(text[at:])
    out = []
    while True:
        m = re.match(r"\n?(```output.*?^```\n|!\[[^\[\n][^\n]*?\)\n|!\[\[[^\n]*?\]\]\n)", rest, re.M | re.S)
        if not m:
            return "".join(out)
        out.append(m.group(1))
        rest = rest[m.end():]


DUMP = "noterunwait;frame;noterundump:cells;noterundump:kernels;save"


def kernels(out):
    i = max(k for k, l in enumerate(out) if l == "noterun kernels:")
    return [re.sub(r" \d+ ", " PID ", l) for l in out[i + 1:] if re.match(r"^[a-z+]+ (\d+|none|session) ", l)]


def test_opening_runs_nothing(t):
    # A note opened, looked at, edited and saved: no kernel is started, and
    # what is in it stays as it was. Then with outputs saved, too.
    text = NOTE.replace("x = 20\n", "x = 20\nopen('%s', 'w')\n" % t.path("ran")).replace("y=5\n", "y=5\ntouch '%s'\n" % t.path("ran"))
    p = setup(t, text)
    out = run(t, "frame;settle:500;mdview;frame;" + DUMP, p)
    t.check("no kernel", kernels(out), [])
    t.check("no cell ran", (os.path.exists(t.path("ran")), read(p) == text), (False, True))
    t.check("its cells: those a kernel could run", cells(out), ["3 python1 none", "8 bash1 none", "15 python2 none", "20 bash2 none", "24 javascript1 none"])


def test_side_by_side(t):
    # Every cell run: Python's and the shell's keep what theirs defined, and
    # the language with no kernel says so on its block.
    p = setup(t)
    out = run(t, "command:Run all the cells;" + DUMP + ";noterundump:marks", p, env=dict(jupyter(t)))
    text = read(p)
    t.check("Python: from the cell above", cell(text, "python", 1), "```output run:X\n21\n40\n```\n")
    t.check("the shell: likewise", cell(text, "sh", 1), "```output run:X\ny is 5\n```\n")
    t.check("what gives nothing has nothing under it", (cell(text, "python", 0), cell(text, "sh", 0)), ("", ""))
    t.check("a kernel for each, still there", sorted(k.split()[0] for k in kernels(out) if " PID idle" in k), ["bash", "python"])
    marks = out[max(k for k, l in enumerate(out) if l == "noterun marks:") + 1:]
    t.check("no kernel: said on the block", [l for l in marks if "no kernel" in l], ["29: no kernel for javascript: Jupyter has none installed (tslab or Deno is one)"])
    t.check("the prose and the rest of the note as they were", re.sub(r"```output.*?\n```\n", "", text, flags=re.S), NOTE)


def test_two_jupyter_languages(t):
    # R and Julia beside Python: each its own state; of two Julias the later.
    p = setup(t, "```r\na <- 3\n```\n\n```julia\na <- 7\n```\n\n```python\na = 1\n```\n\n```r\nsay(a)\n```\n\n```julia\nsay(a)\n```\n\n```python\nprint(a)\n```\n")
    out = run(t, "command:Run all the cells;" + DUMP + ";%s;command:Show the notebook's variables;noterunwait;tablewait;frame;tabledump" % at(14), p, env=jupyter(t))
    text = read(p)
    t.check("R", cell(text, "r", 1), "```output run:X\nir says 3\n```\n")
    t.check("Julia", cell(text, "julia", 1), "```output run:X\njulia-1.11 says 7\n```\n")
    t.check("Python", cell(text, "python", 1), "```output run:X\n1\n```\n")
    t.check("their kernels", kernels(out), ["julia PID idle julia-1.11 (julia) jupyter:julia-1.11", "python PID idle " + kernels(out)[1].split("idle ")[-1], "r PID idle ir (R) jupyter:ir"])
    t.check("R's variables in a table", [l.split("| rows ")[-1] for l in out if "Variables" in l and "rows" in l][-1:], ["1:a,numeric,,3"])


def test_a_jupyter_kernel_asks(t):
    # A cell of a Jupyter kernel that asks for a line: the same box, its
    # answer the kernel's; interrupted at one, the question goes.
    p = setup(t, "```r\na <- readline('Who? ')\nsay(a)\n```\n")
    out = run(t, "%s;command:Run the cell and stay;inputwait;inputdump;text:Ada;key:Return;noterunwait;inputdump;save" % at(2), p, env=jupyter(t))
    t.check("asked, and answered", [re.sub(r" at .*", "", l) for l in out if "Who?" in l], ["4 Who?{}"] * 2)
    t.check("what it read", cell(read(p), "r", 0), "```output run:X\nir says Ada\n```\n")


def test_keys(t):
    # Shift+Enter runs the cell and goes to the next, Ctrl+Enter stays; in
    # the prose, and in a Markdown file outside the notes, they are a new line.
    p = setup(t)
    where = lambda script: run(t, script + ";noterunwait;caretdump", p)[-1]
    t.check("Shift+Enter: to the next cell", where(at(4) + ";key:shift+Return"), "*8:1")
    t.check("past the last: after it", where(at(23) + ";key:shift+Return")[:4], "*25:")
    t.check("Ctrl+Enter stays", where(at(4, 3) + ";key:ctrl+Return"), "*4:3")
    out = run(t, at(4) + ";key:shift+Return;noterunwait;" + at(14) + ";key:ctrl+Return;" + DUMP, p)
    t.check("each ran", cells(out)[2], "13 python2 fresh T:21|40")
    before = read(p)
    run(t, at(1, 18) + ";key:shift+Return;" + DUMP, p)
    t.check("in the prose: a new line", read(p) == before.replace("# Three languages\n", "# Three languages\n\n", 1), True)
    other = t.write("Else/Other.md", NOTE)
    out = run(t, at(4) + ";key:End;key:shift+Return;" + DUMP, other)
    t.check("outside the notes: a new line", (read(other) == NOTE.replace("x = 20\n", "x = 20\n\n", 1), kernels(out)), (True, []))


def test_which_cells(t):
    p = setup(t, "".join("```python\nprint(%d)\n```\n\nand\n\n" % n for n in range(1, 5)))
    ran = lambda script: [int(re.search(r"T:(\d)", l).group(1)) for l in cells(run(t, script + ";" + DUMP.replace(";save", ""), p)) if "T:" in l]
    t.check("above the cursor's", ran(at(14) + ";command:Run the cells above"), [1, 2])
    t.check("above, from the prose", ran(at(11) + ";command:Run the cells above"), [1, 2])
    t.check("the cursor's and those below", ran(at(14) + ";command:Run the cell and those below"), [3, 4])
    t.check("the one", ran(at(14) + ";command:Run the cell and stay"), [3])
    t.check("the next and the one before", [run(t, at(8) + ";command:Go to the %s cell;caretdump" % w, p)[-1] for w in ("next", "previous")], ["*14:1", "*2:1"])


def test_out_of_date(t):
    # A cell's output is out of date once it, or one above it of its kernel,
    # has changed; not for another language's, nor for the prose. Put back,
    # it is right again. "Run the stale cells" makes them all right.
    p = setup(t)
    run(t, "command:Run all the cells;" + DUMP, p)
    state = lambda out: [" ".join(l.split()[1:3]) for l in cells(out) if " none" not in l]
    out = run(t, at(4, 7) + ";text:1;noterundump:cells;frame;noterundump:marks", p)
    t.check("Python's after it, not the shell's", state(out), ["python2 stale", "bash2 fresh"])
    t.check("said on the block", [l for l in out if l.endswith("out of date")], ["13: out of date"])
    out = run(t, at(4, 7) + ";text:1;key:BackSpace;noterundump:cells", p)
    t.check("put back", state(out), ["python2 fresh", "bash2 fresh"])
    out = run(t, at(1, 3) + ";text:So ;noterundump:cells", p)
    t.check("the prose", state(out), ["python2 fresh", "bash2 fresh"])
    out = run(t, at(4, 5) + ";text:1;key:shift+Return;noterunwait;command:Run the stale cells;" + DUMP, p)
    t.check("run again", [l for l in cells(out) if "python2" in l], ["13 python2 fresh T:121|240"])
    t.check("in the same place, once", (cell(read(p), "python", 1), read(p).count("```output")), ("```output run:X\n121\n240\n```\n", 2))


def test_an_error(t):
    # An error's text and where it is from; the cells after it are not run;
    # its link goes to the line in the note.
    p = setup(t, "# E\n\n```python\ndef f(n):\n    return 1 / n\n```\n\n```python\nprint('so far')\nf(0)\n```\n\n```python\nprint('not run')\n```\n")
    out = run(t, "command:Run all the cells;" + DUMP, p)
    text = cell(read(p), "python", 1)
    t.check("what was printed, then the error", (text.startswith("```output run:X\nso far\n```\n```output error\n"), "ZeroDivisionError: division by zero" in text), (True, True))
    t.check("the cells it names are the note's", re.findall(r"Cell In\[(\d+)\]|<cell (\d+)>", text), [("", "2"), ("", "1")] if "<cell" in text else [("2", ""), ("1", "")])
    there = run(t, "mdpreview;mdwait;mdclick:cell:1:2;frame;caretdump", p, size="1400x1400")
    t.check("a place it names, clicked in the preview", there[-1], "*5:1")
    t.check("the one after it: not run", cell(read(p), "python", 2), "")
    t.check("the kernel is still there", len(kernels(out)), 1)


def test_interrupt_and_restart(t):
    # (The shell's program says itself that it is there. A Ctrl+C between the
    # shell's fork and the program's start is lost, in any terminal: the
    # program has not begun, and the shell waits for it.)
    p = setup(t, "```python\nimport time\nx = 1\nprint('on', flush=True)\ntime.sleep(60)\n```\n\n```python\nprint(x)\n```\n\n```sh\nsh -c 'echo s; exec sleep 60'\n```\n\n```r\nsay(1)\nsleep(60)\n```\n")
    env = jupyter(t)
    for what, line, said in (("Python", 2, "KeyboardInterrupt"), ("the shell", 13, "s"), ("Jupyter", 17, "interrupted")):
        out = run(t, "%s;command:Run the cell and stay;noterunwait:started;command:Interrupt the kernel;" % at(line) + DUMP.replace(";save", "") + ";noterundump:marks", p, env=env, timeout=50)
        got = [l for l in cells(out) if " none" not in l]
        t.check(what + ": stopped, what it gave kept", (len(got), said in got[0] if got else out[-5:]), (1, True))
        t.check(what + ": said on the block", out[-1].split(": ")[-1], "interrupted")
        t.check(what + ": its kernel goes on", len([k for k in kernels(out) if " PID idle" in k]), 1)
    out = run(t, "%s;text:pass #;%s;command:Run the cell and stay;noterunwait;command:Restart the kernel;noterunwait;%s;command:Run the cell and stay;" % (at(5), at(2), at(12)) + DUMP.replace(";save", ""), p, env=env)
    t.check("restarted: nothing defined", "NameError" in cells(out)[1], True)


def test_undo(t):
    # What a run writes is no step to undo: that takes back what was typed.
    # The cursor stays on the text it was on.
    p = setup(t)
    out = run(t, at(4, 5) + ";text:1;" + at(19, 4) + ";command:Run all the cells;noterunwait;caretdump;key:%s+z;save" % ("cmd" if sys.platform == "darwin" else "ctrl"), p)
    t.check("the cursor stays by its text", [l for l in out if l.startswith("*")][:1], ["*23:4"])
    text = read(p)
    t.check("undone: what was typed", ("x = 20\n" in text, cell(text, "python", 1)), (True, "```output run:X\n121\n240\n```\n"))


def test_cleared(t):
    p = setup(t)
    run(t, "command:Run all the cells;" + DUMP, p)
    run(t, at(14) + ";command:Clear the cell's outputs;save", p)
    t.check("one", (cell(read(p), "python", 1), cell(read(p), "sh", 1) != ""), ("", True))
    run(t, "command:Clear all the outputs;save", p)
    t.check("all", read(p), NOTE)


def test_a_table_and_a_picture(t):
    # A table is saved as Markdown, a picture in a file beside the note's
    # others, linked; the next run's takes its place.
    show = "class P:\n    def _repr_png_(self):\n        import base64\n        return base64.b64decode('%s')\nP()"
    red = "iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAIAAAD91JpzAAAAEElEQVR4nGP4z8AARAwQCgAf7gP9i18U1AAAAABJRU5ErkJggg=="
    p = setup(t, "```r\ntable()\n```\n\n```python\n%s\n```\n" % (show % red))
    out = run(t, "command:Run all the cells;" + DUMP, p, env=jupyter(t))
    text = read(p)
    t.check("the table", cell(text, "r", 0), "```output md run:X\n| a | b |\n| ---: | ---: |\n| 1 | two |\n```\n")
    names = re.findall(r"!\[\[(cell-[0-9a-f-]+\.png)\]\]", text)
    folder = t.path("Notes", "attachments")
    t.check("the picture: linked, its file there", (len(names), sorted(os.listdir(folder)) if os.path.isdir(folder) else out[-4:]), (1, names))
    # Run again with other code: another picture, and the old one's file gone with the tab.
    run(t, at(10) + ";key:End;key:Return;text:#;command:Run the cell and stay;noterunwait;save;command:Close the tab;settle:300", p, env=jupyter(t))
    now = re.findall(r"!\[\[(cell-[0-9a-f-]+\.png)\]\]", read(p))
    t.check("run again: one, of its new code", (len(now), now != names, os.listdir(folder)), (1, True, now))


def test_may_not_run(t):
    # A folder of notes from elsewhere, whose code may not run.
    setup(t)
    other = t.write("Theirs/N.md", NOTE.replace("y=5", "touch '%s'" % t.path("ran")))
    out = t.once("frame;mdwait;command:Run all the cells;settle:300;noterundump:kernels", "--notes", os.path.dirname(other), other, env={"SHELL": "/bin/bash"})
    t.check("nothing runs", ([l for l in out if re.match(r"^\w+ \d+ (idle|busy)", l)], os.path.exists(t.path("ran"))), ([], False))
    t.check("and it is said why", any("may not run" in l or "may run" in l for l in out), True)


def test_c_and_cpp(t):
    # Cells compiled by the compilers there are: each language's keep what
    # theirs defined; a crash takes back that cell alone; an error names the
    # cell and its line; an endless loop is stopped.
    text = ("```%s\n#include <stdio.h>\nint n = 41;\nint next(void) { return n + 1; }\n```\n\n```%s\nn = next();\nprintf(\"now %d\\n\", n);\nn * 2\n```\n\n"
            "```%s\nn = 7;\n*(volatile int*)0 = 1;\n```\n\n```%s\nn\n```\n\n```%s\nint ok = 1;\nint bad = nothing;\n```\n\n```%s\n#include <stdio.h>\nputs(\"on\");\nfflush(stdout);\nfor (;;) {}\n```\n")
    for lang, names in (("cpp", ("g++", "g++-16", "clang++", "clang++-22")), ("c", ("gcc", "gcc-16", "clang", "clang-22"))):
        for cc in names:
            if not shutil.which(cc) or "-" in cc and shutil.which(cc[:cc.index("-")]):
                continue
            p = setup(t, text.replace("%s", lang))
            env = {"CXX" if lang == "cpp" else "CC": cc}
            out = run(t, at(2) + ";" + "key:shift+Return;noterunwait;" * 5 + DUMP + ";noterundump:marks", p, env=env, timeout=60)
            text_now = read(p)
            t.check(cc + ": from the cell above, and its last expression", cell(text_now, lang, 1), "```output run:X\nnow 42\n84\n```\n")
            t.check(cc + ": a crash", "Segmentation fault" in cell(text_now, lang, 2) or "Bus error" in cell(text_now, lang, 2), True)
            t.check(cc + ": and what it had changed is as it was", cell(text_now, lang, 3), "```output run:X\n42\n```\n")
            t.check(cc + ": an error, by its cell and line", re.search(r"Cell In\[5\], line 2", cell(text_now, lang, 4)) is not None, True)
            t.check(cc + ": its kernel", [k.split()[0] for k in kernels(out) if " PID idle" in k], [lang])
            last = max(k + 1 for k, l in enumerate(text_now.split("\n")) if l.startswith("puts("))
            out = run(t, "%s;command:Run the cell and stay;noterunwait:started;command:Interrupt the kernel;" % at(last) + DUMP.replace(";save", "") + ";noterundump:marks", p, env=env, timeout=60)
            t.check(cc + ": a loop, stopped", out[-1].split(": ")[-1], "interrupted")


def test_no_compiler(t):
    # None: said, and the cells of the languages there are go on.
    p = setup(t, "```cpp\nint x = 1;\n```\n```output run:00000000\n1\n```\n\n```sh\necho on\n```\n")
    out = run(t, at(2) + ";command:Run the cell and stay;noterunwait;" + at(10) + ";command:Run the cell and stay;" + DUMP + ";noterundump:marks", p, env={"CXX": "no-such-compiler"})
    whole = read(p)
    t.check("named beside the cell, what it gave before kept", ([l for l in out if l.startswith("1: ")], "```output run:00000000\n1\n```\n" in whole), (["1: no-such-compiler is not installed on " + t.machine], True))
    t.check("the shell's", cell(whole, "sh", 0), "```output run:X\non\n```\n")


def test_lua(t):
    # blit's own Lua, or the one $LUA names: a local is there in the next
    # cell, blit's own functions are not.
    text = "```lua\nlocal t = {1, 2, x = 'y'}\nfunction twice(n) return n * 2 end\n```\n\n```lua\nprint(blit)\ntwice(#t)\n```\n\n```lua\nlocal a = 1\nerror('no')\n```\n"
    for lua in [""] + [l for l in ("lua5.4", "luajit") if shutil.which(l)]:
        p = setup(t, text)
        run(t, "command:Run all the cells;" + DUMP, p, env={"LUA": lua})
        t.check("%s: from the cell above" % (lua or "blit's"), cell(read(p), "lua", 1), "```output run:X\nnil\n4\n```\n")
        t.check("%s: an error, by its cell and line" % (lua or "blit's"), re.search(r"Cell In\[3\], line 2: no", cell(read(p), "lua", 2)) is not None, True)
    out = run(t, at(7) + ";text:print('on') while true do end --;command:Run the cell and stay;noterunwait:started;command:Interrupt the kernel;" + DUMP.replace(";save", "") + ";noterundump:marks", p)
    t.check("a loop, stopped", "7: interrupted" in out or "6: interrupted" in out, True)


def test_matlab(t):
    # The MATLAB (or Octave) blit keeps running: one workspace for the note,
    # a cell's functions there for the next, an error, a figure.
    here = os.path.dirname(os.path.abspath(__file__))
    tests = os.path.dirname(here)
    for which in ("octave", "matlab"):
        folder = t.path(which + "-bin")
        os.makedirs(folder, exist_ok=True)
        for tool in ("sh", "bash", "env", "python3", "cat", "sed", "grep", "cp", "mv", "date", "sleep", "touch", "rm", "ls", "uname", "stty", "head"):
            if shutil.which(tool) and not os.path.lexists(os.path.join(folder, tool)):
                os.symlink(shutil.which(tool), os.path.join(folder, tool))
        if which == "octave":
            os.symlink(os.path.join(tests, "fake-octave.py"), os.path.join(folder, which))
        else:
            program = t.path("MATLAB/R2099a/bin/matlab")
            os.makedirs(os.path.dirname(program))
            shutil.copy(os.path.join(tests, "fake-matlab.sh"), program)
            os.chmod(program, 0o755)
            os.symlink(program, os.path.join(folder, which))
        p = setup(t, "```matlab\na = 6;\nfunction r = times7(n)\n  r = n * 7;\nend\n```\n\n```%s\ndisp(times7(a))\nplot([1 2 3])\n```\n\n```matlab\nnothing_there(1)\n```\n" % which)
        env = {"HOME": t.path("home"), "PATH": folder, "BLIT_PROGRAM_DIRS": "", "BLIT_MATLAB_SESSION": None, "FAKE_MATLAB_PY": os.path.join(tests, "fake-matlab-session.py"),
               "FAKE_OCTAVE_LOG": t.path("o.log"), "FAKE_MATLAB_LOG": t.path("m.log")}
        os.makedirs(t.path("home"), exist_ok=True)
        out = run(t, "command:Run all the cells;" + DUMP, p, env=env, timeout=60)
        text = read(p)
        t.check(which + ": from the cell above, and its figure", re.sub(r"cell-[0-9a-f-]+", "F", cell(text, which, 0 if which == "octave" else 1)), "```output run:X\n42\n```\n![[F.png]]\n")
        t.check(which + ": an error", "nothing_there" in cell(text, "matlab", 1 if which == "octave" else 2), True)
        t.check(which + ": its kernel is the session", kernels(out) or out[-6:], ["matlab session idle " + ("Octave" if which == "octave" else "MATLAB")])
    p = setup(t, "```matlab\na = 6;\n```\n\n```sh\necho on\n```\n")
    os.remove(t.path("octave-bin", "octave"))
    env["PATH"] = t.path("octave-bin")
    out = run(t, at(2) + ";command:Run the cell and stay;noterunwait;" + at(6) + ";command:Run the cell and stay;" + DUMP + ";noterundump:marks", p, env=env, timeout=60)
    t.check("neither: said, and the others go on", ([l for l in out if l.startswith("1: ")], cell(read(p), "sh", 0)), (["1: No MATLAB on this machine, and no Octave"], "```output run:X\non\n```\n"))


def test_a_real_jupyter_kernel(t):
    py = os.environ.get("BLIT_TEST_JUPYTER_PYTHON") or "python3"
    if subprocess.run([py, "-c", "import jupyter_client, ipykernel"], capture_output=True).returncode != 0:
        t.skip("no Python with jupyter_client and ipykernel")
        return
    p = setup(t, "```python\nx = 6\n```\n\n```python\nx * 7\n```\n", bare=False)
    out = run(t, "command:Run all the cells;" + DUMP, p)
    t.check("run", cell(read(p), "python", 1), "```output run:X\n42\n```\n")
    if shutil.which("Rscript") and subprocess.run(["Rscript", "-e", "library(IRkernel)"], capture_output=True).returncode == 0:
        p = setup(t, "```r\nx <- c(1, 2, 3)\n```\n\n```r\nsum(x)\n```\n\n```python\nprint('p')\n```\n", bare=False)
        out = run(t, "command:Run all the cells;" + DUMP + ";command:Show the notebook's variables;noterunwait;tablewait;frame;tabledump", p)
        t.check("R itself", (cell(read(p), "r", 1), cell(read(p), "python", 0)), ("```output md run:X\n6\n```\n", "```output run:X\np\n```\n"))
        t.check("and its variables", [l.split("| rows ")[-1] for l in out if "Variables" in l and "rows" in l][-1:], ["1:x,numeric,3,1 2 3"])

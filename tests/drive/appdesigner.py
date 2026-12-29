"""App Designer apps (.mlapp, src/app/appmlapp.cpp): the class shown, the
callbacks and the app's own functions edited and saved into both places an
app keeps its code, what App Designer writes itself kept as it is, and an
app blit cannot be sure of shown read only, its file untouched.

There is no MATLAB here and no app MATLAB saved: the apps are made by
`app()`, laid out as App Designer's are, and read back by a reader of the
suite's own (`code_in`, `model_in`). `mlappdump` prints the parts that can
be edited with their lines.
"""

import os
import struct
import zipfile
import zlib

import remote

INIT = "blit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.lsp.enabled = false\nblit.opt.editor.modal = %s\n"
SIZE = "1200x900"
OWN = "    properties (Access = private)\n        Count = 0 % presses\n    end"
PUSH = "            app.Count = app.Count + 1;\n            app.Label.Text = string(app.Count);"
SUBSYSTEM = b"what MATLAB keeps of its objects"


def element(kind, data):
    out = struct.pack("<II", kind, len(data)) + data
    return out if kind == 15 else out + b"\0" * (-len(out) % 8)


def matrix(cls, rows, cols, rest, name=b""):
    return element(14, element(6, struct.pack("<II", cls, 0)) + element(5, struct.pack("<ii", rows, cols)) + element(1, name) + rest)


def chars(s):
    return matrix(4, 1 if s else 0, len(s), element(4, s.encode("utf-16-le")))


def cells(text, row):
    lines = text.split("\n")
    return matrix(1, 1 if row else len(lines), len(lines) if row else 1, b"".join(map(chars, lines)))


def record(fields, name=b""):
    return matrix(2, 1, 1, element(5, struct.pack("<i", 32)) + element(1, b"".join(k.encode().ljust(32, b"\0") for k in fields)) + b"".join(fields.values()), name)


def class_text(name, own, push):
    return """classdef %s < matlab.apps.AppBase

    %% Properties that correspond to app components
    properties (Access = public)
        UIFigure  matlab.ui.Figure
        Button    matlab.ui.control.Button
        Label     matlab.ui.control.Label
    end

%s

    %% Callbacks that handle component events
    methods (Access = private)

        %% Button pushed function: Button
        function ButtonPushed(app, event)
%s
        end
    end

    %% Component initialization
    methods (Access = private)

        %% Create UIFigure and components
        function createComponents(app)
            app.UIFigure = uifigure('Visible', 'off');
            app.UIFigure.Name = 'Counter';
        end
    end

    %% App creation and deletion
    methods (Access = public)

        %% Construct app
        function app = %s
            createComponents(app)
        end

        %% Code that executes before app deletion
        function delete(app)
            delete(app.UIFigure)
        end
    end
end""" % (name, own, push, name)


def app(t, rel="counter.mlapp", release="R2024b", row=False, own=OWN, push=PUSH, model_push=None):
    """An app's file, in the test's folder: its path."""
    name = os.path.basename(rel).split(".")[0]
    path = t.path(rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    callback = record({"Name": chars("ButtonPushed"), "Code": cells(push if model_push is None else model_push, row)})
    var = element(15, zlib.compress(record({"ClassName": chars(name), "EditableSectionCode": cells(own, row), "Callbacks": callback}, b"code")))
    first = element(15, zlib.compress(matrix(4, 1, 1, element(4, b"c\0"), b"components")))
    mat = b"MATLAB 5.0 MAT-file".ljust(116) + struct.pack("<Q", 128 + len(first) + len(var)) + b"\0\1IM" + first + var + element(15, zlib.compress(matrix(9, 1, len(SUBSYSTEM), element(2, SUBSYSTEM))))
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("[Content_Types].xml", "<Types/>")
        z.writestr("appdesigner/appModel.mat", mat)
        z.writestr("matlab/document.xml", '<?xml version="1.0" encoding="UTF-8"?><w:document><w:body><w:p><w:pPr><w:pStyle w:val="code"/></w:pPr><w:r><w:t><![CDATA[%s]]></w:t></w:r></w:p></w:body></w:document>' % class_text(name, own, push))
        z.writestr("metadata/mwcorePropertiesReleaseInfo.xml", "<MathWorks_version_info><release>%s</release></MathWorks_version_info>" % release)
    return path


def code_in(path):
    with zipfile.ZipFile(path) as z:
        return z.read("matlab/document.xml").decode().split("<![CDATA[")[1].split("]]>")[0]


def model_in(path):
    """The model's `code`, unpacked, as the characters in it; and whether MATLAB's own part is where the header says."""
    with zipfile.ZipFile(path) as z:
        mat = z.read("appdesigner/appModel.mat")
        assert z.testzip() is None
    at, found = 128, ""
    while at < len(mat):
        size = struct.unpack_from("<I", mat, at + 4)[0]
        data = zlib.decompress(mat[at + 8:at + 8 + size])
        if b"EditableSectionCode" in data:
            found = data.replace(b"\0", b"").decode("latin-1")
        at += 8 + size
    sub = struct.unpack_from("<Q", mat, 116)[0]
    return found, SUBSYSTEM in zlib.decompress(mat[sub + 8:])


def data(path):
    with open(path, "rb") as f:
        return f.read()


def setup(t, modal=False):
    t.init(INIT % ("true" if modal else "false"))
    t.env["BLIT_STATE_DB"] = t.path("state/state.db")


def out(t, script, *files):
    return t.once(script, *files, size=SIZE)


def row_of(path, text):
    return code_in(path)[:code_in(path).index(text)].count("\n") + 1


def test_edited_and_saved(t):
    for row, release in ((False, "R2019b"), (True, "R2026b")):
        setup(t, modal=True)
        p = app(t, release=release, row=row)
        was = code_in(p)
        n = row_of(p, "app.Count + 1")
        got = out(t, "frame;mlappdump;text:%dGA %% one more;key:Escape;frame;text::w;key:Return;settle;dump" % n, p)
        t.check(release + ": what can be edited", got[0], "own:9-13 ButtonPushed:19-20")
        t.check("saved", got[-1], ">[counter.mlapp*]")
        t.check("the class has it, and is as it was else", code_in(p), was.replace("+ 1;", "+ 1; % one more"))
        model, whole = model_in(p)
        t.check("so has App Designer's model, MATLAB's own part in its place", ("+ 1; % one more" in model, whole), (True, True))
        again = out(t, "frame;mlappdump;toastdump", p)
        t.check("opened again: still to edit", again[0], "own:9-13 ButtonPushed:19-20")


def test_what_app_designer_writes_is_kept(t):
    setup(t, modal=True)
    p = app(t)
    was = code_in(p)
    made = row_of(p, "createComponents")
    got = out(t, "frame;text:%dGx;text:ddix;key:Escape;frame;toastdump;statusdump;text:ggVGd;text::%%s/app/APP/g;key:Return;text::w;key:Return;settle" % made, p)
    said = " ".join(got)
    t.check("an edit there: not made, and said", "App Designer writes that part" in said, True)
    t.check("the status bar says whose it is", "App Designer's, read only" in said, True)
    now = code_in(p)
    changed = [a for a, b in zip(was.split("\n"), now.split("\n")) if a != b]
    t.check(":%s changes only the lines that can be", changed, PUSH.split("\n"))
    t.check("and no line went", was.count("\n"), now.count("\n"))
    p = app(t)
    before = data(p)
    got = out(t, "frame;text:ggVGd;text:%dGdd;frame;text::w;key:Return;settle;dump" % made, p)
    t.check("nothing changed: the same file, byte for byte", data(p) == before, True)
    # A callback's only line cut, and typed again.
    p = app(t, push="            one;")
    n = row_of(p, "one;")
    out(t, "frame;text:%dGdd;text:i            two;key:Escape;text::w;key:Return;settle" % n, p)
    t.check("dd on a callback's only line leaves it a line", code_in(p), was.replace(PUSH, "            two"))
    # Undone and done again, several lines, then saved.
    p = app(t)
    n = row_of(p, "app.Count + 1")
    out(t, "frame;text:%dGddpoxx;key:Escape;text:uuu;key:ctrl+r;key:ctrl+r;key:ctrl+r;frame;text::w;key:Return;settle" % n, p)
    t.check("undo and redo keep the places", code_in(p), was.replace(PUSH, "\n".join(reversed(PUSH.split("\n"))) + "\n            xx"))


def test_a_new_function(t):
    setup(t, modal=True)
    p = app(t)
    was = code_in(p)
    out(t, "frame;text:12Go;text:    methods\n        function reset(app)\n            app.Count = 0;\n        end\n    end;key:Escape;frame;text::w;key:Return;settle", p)
    t.check("in the class", "function reset(app)" in code_in(p) and code_in(p).replace(" ", "").replace("\n", "").startswith((was.split("    % Callbacks")[0]).replace(" ", "").replace("\n", "")), True)
    t.check("in the model", "function reset(app)" in model_in(p)[0], True)
    t.check("still to edit", out(t, "frame;mlappdump", p)[0].startswith("own:9-"), True)


def refused(t, what, p, why):
    before = data(p)
    got = " ".join(out(t, "frame;frame;mlappdump;toastdump;text:zz;key:cmd+s;settle;dump", p))
    t.check(what + ": read only", "read only" in got, True)
    t.check(what + ": why", why if why in got else got, why)
    t.check(what + ": the file is as it was", data(p) == before, True)
    t.check(what + ": its code is shown", "classdef" in out(t, "frame;lua:print(blit.lines(0, 1, 1)[1])", p)[-1], True)


def test_not_sure_of_it(t):
    setup(t)
    refused(t, "a newer MATLAB's", app(t, release="R2027a"), "MATLAB R2027a saved it, and blit knows apps up to R2026b")
    refused(t, "copies that differ", app(t, model_push="            other;"), "its two copies of the code differ (ButtonPushed)")
    p = t.path("bad.mlapp")
    with open(p, "wb") as f:
        f.write(b"not a zip\n")
    t.check("no app at all: said in its place", out(t, "frame;lua:print(blit.lines(0, 1, 1)[1])", p)[-1].startswith("blit: % This app could not be read"), True)
    out(t, "frame;text:x;key:cmd+s;settle", p)
    t.check("and left alone", data(p), b"not a zip\n")


def test_saved_as(t):
    setup(t)
    p = app(t)
    q, m = t.path("other.mlapp"), t.path("plain.m")
    before = data(p)
    got = " ".join(out(t, "frame;command:Save as\u2026;key:ctrl+U;text:%s;key:Return;settle" % q, p))
    t.check("under another app's name: refused, for its class has the old one", ("An app's class is named as its file" in got, os.path.exists(q)), (True, False))
    out(t, "frame;command:Save as\u2026;key:ctrl+U;text:%s;key:Return;settle;mlappdump" % m, p)
    with open(m) as f:
        t.check("as a .m: the class as it is", f.read().rstrip("\n"), code_in(p))
    t.check("the app is as it was", data(p) == before, True)
    # Plain text is no app.
    text = t.write("words.txt", "x = 1\n") or t.path("words.txt")
    out(t, "frame;command:Save as\u2026;key:ctrl+U;text:%s;key:Return;settle" % q, text)
    t.check("text saved as an app: refused", os.path.exists(q), False)


def test_changed_outside(t):
    setup(t, modal=True)
    p = app(t)
    b = t.blit(p, size=SIZE)
    b("frame")
    # (Written beside it, and put in its place in the script that waits: heard of before, there would be nothing left to wait for.)
    new = app(t, "new/counter.mlapp", push="            three;\n            four;\n            five;")
    got = b("lua:os.rename('%s','%s');watchwait;frame;mlappdump" % (new, p))
    t.check("saved by App Designer meanwhile: read again", got[-1], "own:9-13 ButtonPushed:19-21")
    b("text:%dGA %% x;key:Escape;text::w;key:Return;settle" % row_of(p, "four;"))
    b.close()
    t.check("and edited as it is now", "            three;\n            four; % x\n            five;\n        end" in code_in(p), True)


def test_on_another_machine(t):
    there = remote.There(t)
    try:
        app(t, rel="there/work/counter.mlapp")
        path = os.path.join(there.work, "counter.mlapp")
        n = row_of(path, "app.Count + 1")
        with open(there.init, "w") as f:
            f.write(INIT % "true")
        got = remote.run(there, "remotewait;frame;mlappdump;text:%dGA %% there;key:Escape;text::w;key:Return;remotewait;settle;dump" % n, there.r + "/counter.mlapp")
        t.check("edited there too", "own:9-13 ButtonPushed:19-20" in got, True)
        t.check("its class", "+ 1; % there" in code_in(path), True)
        t.check("its model", ("+ 1; % there" in model_in(path)[0], model_in(path)[1]), (True, True))
        app(t, rel="there/work/newer.mlapp", release="R2031a")
        path = os.path.join(there.work, "newer.mlapp")
        before = data(path)
        remote.run(there, "remotewait;frame;text:ggx;text::w;key:Return;remotewait;settle", there.r + "/newer.mlapp")
        t.check("a newer MATLAB's there: untouched", data(path) == before, True)
    finally:
        there.end()


def test_kept_for_a_crash(t):
    # Changes not saved when blit was killed: back in their tab, still an app's
    # (the review of recovered text is in front of it).
    setup(t, modal=True)
    os.makedirs(t.path("work"), exist_ok=True)
    t.init((INIT % "true").replace("blit.opt.editor.restore = false\n", ""))
    t.env["BLIT_SNAPSHOT_MS"] = "1"
    p = app(t, rel="work/counter.mlapp")
    was = code_in(p)
    b = t.blit(t.path("work"), size=SIZE)
    b("frame;open:%s;frame;text:%dGA %% kept;key:Escape;frame;snapwait;frame" % (p, row_of(p, "app.Count + 1")))
    b.proc.kill()
    b.proc.wait(timeout=30)
    t.check("(not saved)", code_in(p), was)
    got = out(t, "frame;settle;frame;command:Accept every recovered change;command:Close the tab;frame;mlappdump;text::w;key:Return;settle", t.path("work"))
    t.check("its parts again", "own:9-13 ButtonPushed:19-20" in got, True)
    t.check("and saved now", code_in(p), was.replace("+ 1;", "+ 1; % kept"))


def test_compared_and_put_back(t):
    setup(t, modal=True)
    p = app(t)
    was = code_in(p)
    n = row_of(p, "app.Count + 1")
    got = " ".join(out(t, "frame;text:%dGA %% more;key:Escape;command:Compare with disk;frame;lsptext" % n, p))
    t.check("compared with the disk's: its code, the changed line only", ("+ 1; % more" in got, "PK" in got, "+            app.Label" in got), (True, False, False))
    # Its local history has the code, and an old state put back is saved as any change.
    history = "command:Show the file's local history;frame;key:Down;frame;key:Return;frame;"
    out(t, "frame;text:%dGA %% more;key:Escape;text::w;key:Return;settle" % n, p)
    t.check("saved", "% more" in code_in(p), True)
    got = out(t, "frame;" + history + "lsptext;dump:tabs", p)
    t.check("the history holds its code", "classdef counter" in " ".join(got) and "PK" not in " ".join(got), True)

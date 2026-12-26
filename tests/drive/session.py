"""Sessions: a project folder opened again brings back what was open in it
(the tabs and their order, the splits and their sizes, each file's cursor
and view, the side panel's tab and width, the Build tab's task), through
the real key and text events, the start screen, `blit DIR` and the box
that opens folders. Kept in a scratch folder beside the file
BLIT_RECENT_FILE names, never the real one; files on another machine are
read through tests/fake-ssh.sh, as tests/remote.sh does.

(A run here ends as a shell run of --script did: by its end, not by a
quit, so that what it opened is kept only when the script quits.)
"""

import os
import re
import shutil

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def setup(t):
    """work/ and other/, there/far on "another machine", and where sessions are kept."""
    t.write("work/long.txt", "".join("line %d\n" % i for i in range(1, 301)))
    t.write("work/notes.txt", "notes\nsecond line\nthird\n")
    t.write("work/src/main.cpp", "int main() {}\n")
    t.write("work/Makefile", "all:\n\techo all\ntest:\n\techo test\n")
    t.write("other/x.txt", "other\n")
    t.write("there/far/a.txt", "one\ntwo\nthree\n")
    t.write("home/.ssh/config", "Host box\n    HostName example.invalid\n")
    t.init(INIT)
    t.write("off.lua", INIT + "blit.opt.editor.restore = false\n")
    t.env["BLIT_SSH"] = os.path.join(t.here, "fake-ssh.sh")
    t.env["BLIT_FAKE_HOME"] = t.path("there")
    t.env["BLIT_TERM_SHELL"] = "exec env PS1='$ ' /bin/sh -i"  # (a shell that is the same everywhere, as tests/drive/term.py has)
    t.env["BLIT_SNAPSHOT_MS"] = "3600000"  # (the unsaved snapshots' timer: not in these runs, but where it is the test)
    # The end of the file: Cmd+Down on a Mac, Ctrl+End elsewhere.
    return "cmd+Down" if t.mac else "ctrl+End"


def plain(got):
    """(The status bar's icons beside a branch and another machine are the
    font's, where it has them: the words are what is compared.)"""
    for icon in ("⎇ ", "⇄ ", " "):
        got = got.replace(icon, "")
    return got


def check(t, what, got, want):
    t.check(what, plain(got), want)


def lines(t, script, arg=None, init=None, size="1000x700"):
    """Every line the run printed (the test's folder written ~). The run ends
    as a shell run did: when the script quits, by that; else by its end,
    which keeps nothing."""
    b = t.blit(*([arg] if arg else []), size=size, env={"BLIT_INIT": t.path(init + ".lua")} if init else None)
    a = b._send({"script": script})
    if "error" in a:
        raise drive.Failed(a["error"])
    try:
        b.proc.stdin.close()
    except BrokenPipeError:
        pass
    b.proc.wait(timeout=60)
    return [l.replace(t.dir, "~") for l in b.started + a.get("log", []) + a.get("out", [])]


def run(t, script, arg=None, init=None):
    """What the run printed, its lines joined by " ;; "."""
    return " ;; ".join(lines(t, script, arg, init))


def session_of(t, folder):
    """The file its session was written in ("" for none)."""
    s = t.path("sessions")
    for n in sorted(os.listdir(s)) if os.path.isdir(s) else []:
        if os.path.isdir(os.path.join(s, n)):
            continue  # (kept texts)
        with open(os.path.join(s, n)) as f:
            if "folder\t" + folder in f.read().split("\n"):
                return os.path.join(s, n)
    return ""


def kept_lines(t, folder):
    f = session_of(t, folder)
    if not f:
        return []
    with open(f) as h:
        # (Less the files used lately, with when: Go to file's ranking, which
        # tests/drive/finding.py looks at.)
        return [l.replace(t.dir, "~") for l in h.read().split("\n")[:-1] if not l.startswith("used\t")]


def kept(t, folder):
    """Its session as written, its lines joined."""
    return " ;; ".join(kept_lines(t, folder))


def sessions(t):
    s = t.path("sessions")
    return str(len(os.listdir(s)) if os.path.isdir(s) else 0)


def left(t, doc_end):
    """A folder worked in: two splits, the tabs and cursors, a task run, then quit."""
    W = t.path("work")
    run(t, "folder:{W};open:{W}/notes.txt;key:Down;key:End;open:{W}/long.txt;key:{e};key:cmd+\\;open:{W}/src/main.cpp;key:Right;key:Right;frame;buildrun:make test;buildwait;quit".format(W=W, e=doc_end))


def test_what_is_kept_and_when(t):
    doc_end = setup(t)
    W = t.path("work")
    run(t, "open:%s/notes.txt;quit" % W)
    check(t, "a file opened, no folder opened to work in: nothing kept", sessions(t), "0")
    run(t, "folder:{W};open:{W}/notes.txt;key:Down;key:End;open:{W}/long.txt;key:{e};key:cmd+\\;open:{W}/src/main.cpp;key:Right;key:Right;frame".format(W=W, e=doc_end))
    check(t, "not before it quits", sessions(t), "0")
    left(t, doc_end)
    check(
        t,
        "on quit: the splits, the tabs in order, the cursors and views, the panel, the Build tab's task",
        kept(t, W),
        "blit session 1 ;; folder\t~/work ;; tabs\t3 ;; panel\t0\tFiles\t32 ;; build\tMake\tmake test ;; H\t0.5000 ;; pane\t1\t0 ;; file\t1\t11\t0.00\t0.00\t~/work/notes.txt ;; file\t300\t0\t281.10\t0.00\t~/work/long.txt ;; pane\t0\t1 ;; file\t0\t2\t0.00\t0.00\t~/work/src/main.cpp",
    )


START = "start n:New file >p:New project… o:Open a file… f:Go to file s:Search in files d:Open a folder… r:Connect to a server… N:Notes c:Settings q:Quit "


def test_why_did_this_open(t):
    left(t, setup(t))
    got = " ".join(lines(t, "folder:%s;frame;openwhy" % t.path("work")))
    want = 'The tab "main.cpp" opened just now: the folder\'s session was brought back as you left it. blit.opt.editor.restore = false stops that.'
    check(t, "a tab brought back: said, with its setting", want if want in got else got, want)


def test_brought_back(t):
    doc_end = setup(t)
    W = t.path("work")
    left(t, doc_end)
    check(t, "blit DIR: as it was left", run(t, "frame;dump;statusdump;builddump", W), "H([notes.txt long.txt*]@282 | >[main.cpp*])0.50 ;; src/main.cpp | Ln 1, Col 3 Spaces: 4 LF C++ ;; Make: make make all >make test compile_commands.json")
    check(t, "each file's cursor", run(t, "frame;key:cmd+alt+Left;key:cmd+1;frame;statusdump", W), "notes.txt | Ln 2, Col 12 Spaces: 4 LF Plain text")
    check(t, "Recent says what will come back", run(t, "frame;startdump"), START + "1:~/work/(3) 2:~/work/src/main.cpp 3:~/work/long.txt 4:~/work/notes.txt")
    check(t, "and the start screen's Recent brings it back", run(t, "frame;text:1;frame;dump;startdump"), "H([notes.txt long.txt*]@282 | >[main.cpp*])0.50 ;; no start screen")
    check(t, "so does the box that opens folders (d)", run(t, "workdir:%s;frame;text:d;text:work;key:Return;key:Return;frame;dump" % t.dir), "H([notes.txt long.txt*]@282 | >[main.cpp*])0.50")
    check(t, "editor.restore = false: nothing comes back", run(t, "frame;dump", W, init="off"), ">[untitled*]")
    check(t, "and Recent says nothing of it", run(t, "frame;startdump", init="off"), START + "1:~/work/ 2:~/work/src/main.cpp 3:~/work/long.txt 4:~/work/notes.txt")


def test_what_the_problems_tab_hides(t):
    # What the Problems tab leaves out is the folder's: kept with its
    # session, and not carried into another folder.
    doc_end = setup(t)
    W, other = t.path("work"), t.path("other")
    left(t, doc_end)
    hides = lambda script, *arg: [l for l in run(t, script, *arg).split(" ;; ") if l.startswith("problems\t")]
    few = "frame;command:Show fewer kinds of problems;command:Show only this file's problems, or every file's;frame;"
    run(t, few + "quit", W)
    t.check("kept as the window closes", [l for l in kept_lines(t, W) if l.startswith("problems")], ["problems\t2\t1"])
    t.check("and as it comes back", hides("frame;sessiondump", W), ["problems\t2\t1"])
    t.check("another folder: all shown", hides("frame;folder:%s;frame;open:%s/x.txt;frame;sessiondump" % (other, other), W), [])


def test_the_panels_tab_and_width(t):
    # The panel's tab and width, as kept.
    doc_end = setup(t)
    W = t.path("work")
    left(t, doc_end)
    f = session_of(t, W)
    with open(f) as h:
        text = h.read()
    with open(f, "w") as h:
        h.write(re.sub(r"(?m)^panel\t.*", "panel\t1\tBuild\t40", text))
    got = re.sub(r" ;; build.*", "", run(t, "frame;sessiondump", W))
    check(t, "the side panel: shown, its tab, its width", got, "blit session 1 ;; folder\t~/work ;; tabs\t3 ;; panel\t1\tBuild\t40")

    # Not dragged to in this window: half of it at most; a width wider than
    # the settings' (kept from a wider window), two fifths.
    def share(cols, size):
        with open(f, "w") as h:
            h.write(re.sub(r"(?m)^panel\t.*", "panel\t1\tFiles\t%d" % cols, text))
        out = lines(t, "frame;panelwdump", W, size=size)
        return out[-1] if out else ""
    check(t, "the settings' width in a narrow window: half of it", share(32, "900x600"), "panel 50%")
    check(t, "a wide one kept from a wider window: two fifths", share(90, "900x600") + " ;; " + share(90, "2400x600"), "panel 40% ;; panel 40%")

def test_what_is_gone_stays_gone(t):
    doc_end = setup(t)
    W = t.path("work")
    left(t, doc_end)
    os.rename(t.path("work/notes.txt"), t.path("notes.txt"))
    check(t, "a file that is gone is left out", run(t, "frame;dump", W), "H([long.txt*]@282 | >[main.cpp*])0.50")
    os.rename(t.path("work/src/main.cpp"), t.path("main.cpp"))
    check(t, "a split left with nothing goes", run(t, "frame;dump", W), ">[long.txt*]@282")


def test_another_folder_opened(t):
    # Another folder opened: the last one's session is kept then, and the window is this one's.
    doc_end = setup(t)
    W, V = t.path("work"), t.path("other")
    left(t, doc_end)
    run(t, "folder:%s;open:%s/x.txt;quit" % (V, V))
    check(t, "another folder: its tabs in place of the last one's", run(t, "folder:%s;frame;key:cmd+alt+Left;key:Up;folder:%s;frame;dump" % (W, V)), ">[x.txt*]")
    got = re.sub(r".*(file\t[^;]*long.txt).*", r"\1", kept(t, W))
    check(t, "and the last one's kept as it was then", got, "file\t299\t0\t281.32\t0.00\t~/work/long.txt")
    check(t, "a file with changes not saved stays (in the split with the keyboard)", run(t, "folder:%s;frame;key:cmd+alt+Left;text:zz;folder:%s;frame;dump" % (W, V)), ">[x.txt* long.txt]")
    check(
        t,
        "the terminals' split along the bottom stays as it was, its shell still running",
        run(t, "folder:%s;key:ctrl+`;frame;termwait:$;key:space;text:echo kep''t;key:Return;termwait:kept;folder:%s;frame;dump;key:ctrl+`;frame;termwait:kept;dump" % (V, W)),
        "V(H(>[notes.txt long.txt*]@282 | [main.cpp*])0.50 / [Terminal*])0.70 ;; V(H([notes.txt long.txt*]@282 | [main.cpp*])0.50 / >[Terminal*])0.70",
    )


def test_a_folder_with_no_tabs(t):
    # A folder whose session has no file in it (every tab was closed): opened
    # from another, that one's tabs go all the same.
    setup(t)
    W, V = t.path("work"), t.path("other")
    run(t, "folder:%s;open:%s/x.txt;key:cmd+W;frame;quit" % (V, V))
    check(t, "the last folder's tabs gone", run(t, "folder:%s;open:%s/long.txt;open:%s/notes.txt;frame;folder:%s;frame;dump" % (W, W, W, V)), ">[untitled*]")


def top(got):
    return re.sub(r".* rows: ([0-9]*)@.*", r"\1", got)


def test_a_views_top(t):
    # A view's top is kept as a line and the part through it, not as rows: a
    # file that wraps comes back wider with the same line at the top, and one
    # with blocks folded above its top comes back (its folds open) with that
    # line at the top. A tab not in front keeps its line too.
    t.grammar("c", "markdown")
    setup(t)
    X = t.path("wraps")
    t.write("wraps/wrapped.md", "".join("Line %d of the file, which goes on with words for long enough that it wraps onto a second row and a third one in a view that is narrow\n" % i for i in range(1, 101)))
    t.write("wraps/blocks.c", "".join("int f%d() {\n    int a = 1;\n    int b = 2;\n    return a + b;\n}\n" % i for i in range(1, 61)))
    check(t, "a file that wraps: line 21 at the top, its second row", top(run(t, "folder:%s;open:%s/wrapped.md;line:62;frame;wrapdump;quit" % (X, X))), "21")
    out = lines(t, "frame;wrapdump", X, size="1600x700")
    check(t, "brought back wider (fewer rows to a line): line 21 at the top", top(out[-1] if out else ""), "21")
    run(t, "folder:%s;open:%s/blocks.c;command:Fold every block;line:21;frame;quit" % (X, X))
    got = re.sub(r".*;; pane[^;]*;; ", "", kept(t, X))
    check(t, "kept: each tab's top line (the one not in front's too)", got, "file\t0\t0\t20.33\t0.00\t~/wraps/wrapped.md ;; file\t0\t0\t50.00\t0.00\t~/wraps/blocks.c")
    check(t, "folded above the top, brought back open: line 51 at the top", run(t, "frame;dump", X), ">[wrapped.md blocks.c*]@51")
    out = lines(t, "frame;key:cmd+1;frame;wrapdump", X, size="1600x700")
    check(t, "and the tab behind it, wider: line 21 at the top", top(out[-1] if out else ""), "21")


def test_one_file_in_two_splits(t):
    # One file in two splits: both views come back, each where it was.
    setup(t)
    W = t.path("work")
    run(t, "folder:{W};open:{W}/long.txt;key:Down;key:Down;key:cmd+\\;text:long.txt;findwait;key:Return;key:Down;key:Down;key:Down;quit".format(W=W))
    check(t, "a file two splits showed: two views of it again, each with its own cursor", run(t, "folder:%s;frame;dump;views" % W), "H([long.txt*] | >[long.txt*])0.50 ;; views: [long.txt#3 2:0 line 3] [long.txt#3 5:0 line 6]<")


def test_the_reference_slot(t):
    # What was pinned in the reference slot: its files and tool tabs, the
    # one on show; the slot's lines, not a split's (appreference.cpp).
    setup(t)
    W = t.path("work")
    pin = "command:Pin to the reference slot"
    run(t, "folder:{W};open:{W}/long.txt;open:{W}/notes.txt;{p};command:Show Problems;{p};key:Escape;open:{W}/src/main.cpp;{p};command:Show the reference before;quit".format(W=W, p=pin))
    check(t, "kept as the slot's lines", " ;; ".join(l for l in kept_lines(t, W) if l.startswith("ref")), "ref\tfile\t~/work/notes.txt ;; ref\ttool\tProblems ;; ref\tfile\t~/work/src/main.cpp ;; reffront\t1")
    check(t, "brought back: the slot along the right, the one on show", run(t, "folder:%s;frame;refdump;dump" % W), "ref: notes.txt *@Problems main.cpp ;; H(>[long.txt notes.txt main.cpp*] | [notes.txt Problems* main.cpp])0.66")


def test_a_notebook(t):
    # A notebook: its view beside it again, the keyboard on its script.
    setup(t)
    W = t.path("work")
    t.write("work/n.ipynb", '{"cells": [{"cell_type": "code", "execution_count": 1, "metadata": {}, "outputs": [], "source": ["x = 1"]}], "metadata": {}, "nbformat": 4, "nbformat_minor": 5}\n')
    run(t, "folder:%s;open:%s/n.ipynb;mdwait;quit" % (W, W))
    check(t, "a notebook: its view beside it again", run(t, "folder:%s;frame;mdwait;dump" % W), "H(>[n.ipynb*] | [Notebook: n.ipynb*])0.50")


def test_another_machines_folder(t):
    # Another machine's folder: its files come back when the connection is up.
    setup(t)
    R = "ssh://box%s/far" % t.path("there")
    run(t, "folder:%s;open:%s/a.txt;remotewait;key:Down;key:Right;quit" % (R, R))
    check(t, "another machine's: back when it is here, the cursor where it was", run(t, "remotewait;frame;dump;statusdump", R), ">[a.txt*] ;; box a.txt | Ln 2, Col 2 Spaces: 4 LF Plain text")
    os.remove(t.path("there/far/a.txt"))
    check(t, "and one gone there goes quietly", run(t, "remotewait;frame;dump", R), ">[untitled*]")
    # An ILA capture's CSV there: its wave tab again (told by its first bytes
    # again), not its text, nor gone.
    shutil.copy(os.path.join(t.here, "wave", "ila_windows.csv"), t.path("there/far/cap.csv"))
    run(t, "folder:%s;open:%s/cap.csv;remotewait;wavewait;quit" % (R, R))
    got = re.sub(r" ;; >dut.*", "", run(t, "remotewait;frame;wavewait;dump;wavedump", R))
    check(t, "another machine's ILA capture: its waves again", got, ">[cap.csv*] ;; cap.csv: read, cursor 32, view 0 to 1023, triggers at 32 288 544 800, windows from 256 512 768")


def test_breakpoints_and_watches(t):
    # The breakpoints (with what each waits for: a condition with a backslash
    # in it, a message), the functions' and the expressions watched: kept, and
    # back; and another folder's in their place.
    setup(t)
    W, V = t.path("work"), t.path("other")
    C = r'breakif:3;text:s != "\t";key:Return;key:Return;text:x is {x};key:Return'
    run(t, "folder:%s;open:%s/notes.txt;break:2;%s;command:Break at a function…;key:ctrl+U;text:square;key:Return;debugpanel;debugpick:add;text:x * 100;key:Return;quit" % (W, W, C))
    got = " ;; ".join(l for l in kept_lines(t, W) if re.match(r"(break|function|watch)\t", l))
    check(t, "kept: the breakpoints, the functions' and the watches", got, 'break\t1\t\t\t\t~/work/notes.txt ;; break\t2\ts != "\\\\t"\t\tx is {x}\t~/work/notes.txt ;; function\tsquare ;; watch\tx * 100')
    check(t, "back: as they were", run(t, "debugbreaks;debugdump", W), 'notes.txt:2; notes.txt:3 if s != "\\t" log x is {x}; square() ;; idle; watch: x * 100')
    run(t, "folder:%s;open:%s/x.txt;break:1;quit" % (V, V))
    check(t, "another folder's in their place", run(t, "folder:%s;debugbreaks;folder:%s;debugbreaks;debugdump" % (W, V)), 'notes.txt:2; notes.txt:3 if s != "\\t" log x is {x}; square() ;; x.txt:1 ;; idle')
    # One disabled (Space on it in the Debug tab): kept so, and back so.
    run(t, "folder:%s;open:%s/notes.txt;break:1;debugpanel;debugpick:breaks:1;debugpanel;key:space;quit" % (W, W))
    kept_breaks = " ;; ".join(l for l in kept_lines(t, W) if re.match(r"break(off)?\t", l))
    got = kept_breaks + " ;; " + run(t, "debugbreaks", W)
    check(
        t,
        "a breakpoint disabled: kept so, and back so",
        got,
        'breakoff\t0\t\t\t\t~/work/notes.txt ;; break\t1\t\t\t\t~/work/notes.txt ;; break\t2\ts != "\\\\t"\t\tx is {x}\t~/work/notes.txt ;; notes.txt:1 off; notes.txt:2; notes.txt:3 if s != "\\t" log x is {x}; square()',
    )


def test_the_language_chosen(t):
    # The language chosen for a file from the status bar: kept, and back, in
    # each split that shows it; a file whose language is its name's keeps none.
    setup(t)
    W = t.path("work")
    t.write("work/link.txt", "SECTIONS { }\n")
    run(t, "folder:{W};open:{W}/link.txt;frame;statusclick:Plain;text:python;key:Return;key:cmd+\\;open:{W}/notes.txt;quit".format(W=W))
    check(t, "kept: the language chosen, once for the file", " ;; ".join(l for l in kept_lines(t, W) if l.startswith("lang\t")), "lang\tpython\t~/work/link.txt")
    got = run(t, "frame;key:cmd+alt+Left;frame;statusdump;lua:print(blit.info(0).language)", W)
    got = re.sub(r"^.* LF ", "", got, count=1).replace(" (no colours)", "", 1).replace("blit: ", "", 1)  # (whether its grammar is installed is this machine's)
    check(t, "back: the file is that language again", got, "Python ;; python")
    run(t, "folder:{W};open:{W}/link.txt;frame;statusclick:Python;text:plain;key:Return;quit".format(W=W))
    check(t, "plain text chosen is kept too", " ;; ".join(l for l in kept_lines(t, W) if l.startswith("lang\t")), "lang\t-\t~/work/link.txt")


def test_vims_state(t):
    # Vim's registers, macros, marks, history and jumps, kept with the
    # folder's session (a state file beside it), come back with it.
    setup(t)
    W = t.path("work")
    t.write("vim.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n")
    run(t, "folder:{W};open:{W}/notes.txt;vim:gg\"ayy;vim:jma;vim:/third<CR>;vim::1<CR>;vim:qbA!<Esc>q;vim:u;open:{W}/long.txt;vim:50Gmb;quit".format(W=W), init="vim")
    kept_state = open(session_of(t, W) + ".vim").read().replace(t.dir, "~")
    t.check("the state file: its registers, macro, history, marks and jumps",
            [l for l in kept_state.split("\n") if l.split("\t")[0] in ("reg", "macro", "hist", "mark") and (l[:6] in ("reg\ta\t", "macro\t") or l.startswith(("hist", "mark")))],
            ["reg\ta\tl\tnotes\\n", "macro\tb\t0:65 0:33 1:0", "hist\t/third", "hist\t:1", "mark\tb\t49\t0\t~/work/long.txt", "mark\ta\t1\t0\t~/work/notes.txt"])
    t.write("vim.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n")
    back = lines(t, "frame;key:cmd+1;frame;vim:<C-o>;frame;vimdump;statusdump", W, init="vim")
    t.check("<C-o> first thing: the last jump kept, in the other file", [l for l in back if l.startswith("NORMAL") or l.startswith("long")], ["NORMAL |  | 1:1 | line 1", "NORMAL long.txt | Ln 1, Col 1 Spaces: 4 LF Plain text"])
    got = lines(t, "frame;key:cmd+1;frame;vim:G\"ap;vimdump;vim:'a;vimdump;vim:ggn;vimdump;vim:@b;vimdump;key:cmd+2;frame;vim:'b;vimdump;vim:<C-o>;vimdump", W, init="vim")
    t.check("brought back: \"a put, 'a, n, @b; 'b in the other file (its mark given as it comes in front), <C-o>",
            [l for l in got if l.startswith("NORMAL")],
            ["NORMAL |  | 4:1 | notes", "NORMAL |  | 2:1 | second line", "NORMAL |  | 3:1 | third", "NORMAL |  | 3:6 | third!", "NORMAL |  | 50:1 | line 50", "NORMAL |  | 1:1 | notes"])
    t.check("and the jumps", [l for l in kept_state.split("\n") if l.startswith("jump")],
            ["jump\t1\t0\t~/work/notes.txt", "jump\t2\t0\t~/work/notes.txt", "jump\t0\t0\t~/work/long.txt"])


def test_unsaved_snapshots(t):
    # A blit ended without being asked (killed, or the machine went down):
    # the folder opened again has the changes it had not saved, a new file's
    # too, written a while after typing (BLIT_SNAPSHOT_MS here); a file
    # changed on disk since keeps its own text, and the changes wait in the
    # review of recovered text (tests/drive/recovery.py).
    setup(t)
    W = t.path("work")
    t.env["BLIT_SNAPSHOT_MS"] = "100"

    def killed(script):
        b = t.blit(W)
        a = b._send({"script": script})
        if "error" in a:
            raise drive.Failed(a["error"])
        b.proc.kill()
        b.proc.wait(timeout=30)

    killed("frame;key:cmd+1;frame;open:{W}/notes.txt;key:End;text: and more;key:cmd+n;text:a new one;frame;snapwait;frame".format(W=W))
    t.check("two snapshots kept, named in the run's list", unsaved(t, session_of(t, W) + ".unsaved"), ["", "~/work/notes.txt"])
    got = run(t, "frame;dump;key:cmd+1;frame;statusdump;lsptext;key:cmd+2;frame;statusdump;lsptext;key:cmd+1;key:cmd+z;frame;statusdump;lsptext;key:cmd+shift+z;snapwait", W)
    t.check("brought back: the file's changes in its tab, not saved; the new file's in a new tab; one undo, the text on disk", got,
            ">[notes.txt untitled Recovered text*] ;; notes.txt ● | Ln 1, Col 15 Spaces: 4 LF Plain text ;; notes and more / second line / third /  ;; "
            "untitled ● | Ln 1, Col 10 Spaces: 4 LF Plain text ;; a new one ;; notes.txt | Ln 1, Col 6 Spaces: 4 LF Plain text ;; notes / second line / third / ")
    t.check("(still kept, the undo put back: that run was ended by its script, not by quitting)", unsaved(t, session_of(t, W) + ".unsaved"), ["", "~/work/notes.txt"])
    # Changed on disk since: its own text, and the changes to look over.
    t.write("work/notes.txt", "notes changed elsewhere\n")
    got = run(t, "frame;dump;recoverdump;key:cmd+1;frame;lsptext;key:cmd+2;frame;lsptext", W)
    t.check("changed on disk since: the file as it is, the changes to look over", ("notes.txt  changed on disk since: not in its tab yet" in got, "+ notes and more" in got, got.split(" ;; ")[0], got.split(" ;; ")[2:]),
            (True, True, ">[notes.txt untitled Recovered text*]", ["notes changed elsewhere / ", "a new one"]))
    # Saved, and closed without saving: their snapshots go.
    killed("frame;command:Discard every recovered change;frame;key:cmd+1;frame;key:{top};key:End;text:!;key:cmd+s;snapwait;command:Close the tab;command:Close the tab;command:Close the tab;snapwait;frame".format(top="cmd+Up" if t.mac else "ctrl+Home"))
    t.check("saved, and closed unsaved: none kept", os.path.exists(session_of(t, W) + ".unsaved"), False)
    t.check("(what was saved)", open(t.path("work/notes.txt")).read(), "notes changed elsewhere!\n")
    # Quitting, the changes not saved ("Don't Save"): none kept.
    run(t, "frame;quit", W)
    t.check("quit with Don't Save: no snapshot kept", os.path.exists(session_of(t, W) + ".unsaved"), False)


def unsaved(t, folder):
    """The files whose text is kept in a folder of snapshots ("" a new one's), by the lists there; the texts that are not there named as missing."""
    out = []
    for f in sorted(os.listdir(folder)) if os.path.isdir(folder) else []:
        if f.endswith(".list"):
            for l in open(os.path.join(folder, f)).read().splitlines():
                out.append(l.split("\t")[5].replace(t.dir, "~") + ("" if os.path.exists(os.path.join(folder, l.split("\t")[1])) else " (missing)"))
    return sorted(out)


def end_hard(b):
    """As a crash or a power cut ends it."""
    b.proc.kill()
    b.proc.wait(timeout=30)


def test_two_on_one_folder(t):
    # Two blits with the same folder: each keeps its own unsaved text there
    # and takes away none of the other's; ended without being asked, both
    # texts come back.
    setup(t)
    W = t.path("work")
    t.env["BLIT_SNAPSHOT_MS"] = "50"
    one, two = t.blit(W), t.blit(W)
    one("frame;key:cmd+n;text:from the first;frame;snapwait")
    two("frame;key:cmd+n;text:from the second;frame;snapwait")
    one("text: and on;frame;snapwait")
    kept = session_of(t, W) + ".unsaved"
    t.check("both kept", unsaved(t, kept), ["", ""])
    end_hard(one)
    two("text:!;frame;snapwait")
    t.check("one gone: its text is left for the next, the other's its own", unsaved(t, kept), ["", ""])
    end_hard(two)
    got = run(t, "frame;key:cmd+1;frame;lsptext;key:cmd+2;frame;lsptext;key:cmd+3;frame;lsptext;snapwait", W)
    t.check("both back", ("from the first and on" in got, "from the second!" in got), (True, True))
    t.check("and kept again as this run's", unsaved(t, kept), ["", ""])


def test_a_window_with_no_folder(t):
    # A blit with no project folder, ended without being asked: what it had
    # not saved is there when blit starts again, whatever folder it is given;
    # the file it was started with in front. The scratch tabs too.
    setup(t)
    t.env["BLIT_SNAPSHOT_MS"] = "50"
    t.env["BLIT_SCRATCH_DIR"] = t.path("scratch")
    b = t.blit(t.path("work/notes.txt"))
    b("frame;key:End;text: and more;command:New scratch tab;text:a scratch;frame;snapwait")
    end_hard(b)
    got = run(t, "frame;dump;lsptext;key:cmd+1;frame;lsptext;key:cmd+2;frame;lsptext;key:cmd+3;frame;lsptext;snapwait", t.path("other/x.txt"))
    t.check("both back, the file blit was given in front, what to look over behind it", got,
            ">[x.txt* notes.txt untitled Recovered text] ;; other /  ;; other /  ;; notes and more / second line / third /  ;; a scratch")
    # Quit: the scratch tab is kept its own way, once.
    run(t, "frame;snapwait;quit")
    t.check("quit: the scratch tab with the others kept through quits, and no longer here",
            (sorted(os.listdir(t.path("scratch"))), unsaved(t, os.path.join(os.path.dirname(t.env["BLIT_RECENT_FILE"]), "sessions", "loose.unsaved"))), (["scratch-001.txt"], []))
    b = t.blit()
    b("frame;snapwait")
    t.check("a crash after a start: the scratch tab once, not twice", (b.last("dump"), os.listdir(t.path("scratch"))), (">[untitled*]", []))
    end_hard(b)
    t.check("back again", run(t, "frame;dump;lsptext"), ">[untitled*] ;; a scratch")


def test_snapshots_that_cannot_be_written(t):
    # A folder that cannot be written in (a full disk, as well as a test
    # can): said once, and written once it can be, with nothing typed since.
    if os.geteuid() == 0:
        return
    setup(t)
    t.env["BLIT_SNAPSHOT_MS"] = "50"
    W = t.path("work")
    run(t, "frame;key:End;frame;snapwait", W)
    kept = session_of(t, W) + ".unsaved"
    os.makedirs(kept)
    os.chmod(kept, 0o555)
    b = t.blit(W)
    try:
        b("frame;key:cmd+n;text:one;frame;messagewait:could not be kept;text: two;frame;wait:600;frame")
    finally:
        os.chmod(kept, 0o755)
    t.check("said, once", len([l for sent, a in b.transcript for l in a.get("log", []) + a.get("out", []) if "could not be kept" in l]), 1)
    b("wait:300;snapwait")
    end_hard(b)
    t.check("written once it could be", run(t, "frame;lsptext", W).split(" ;; ")[-1], "one two")


def test_unsaved_snapshots_there(t):
    # Another machine's file: its unsaved changes kept here too (the
    # snapshots are this machine's), put back once the file has come from
    # there; to be looked over, and said, if it has changed there since.
    setup(t)
    t.env["BLIT_SNAPSHOT_MS"] = "100"
    R = "ssh://box%s/far" % t.path("there")

    def killed(script):
        b = t.blit()
        a = b._send({"script": script})
        if "error" in a:
            raise drive.Failed(a["error"])
        b.proc.kill()
        b.proc.wait(timeout=30)

    killed("folder:%s;open:%s/a.txt;remotewait;frame;key:End;text: more;frame;snapwait;frame" % (R, R))
    t.check("kept, named in the run's list", unsaved(t, session_of(t, R) + ".unsaved"), ["ssh://box~/there/far/a.txt"])
    got = run(t, "remotewait;frame;settle;frame;lsptext", R)
    t.check("brought back once it has come", got.split(" ;; ")[-1], "one more / two / three / ")
    t.write("there/far/a.txt", "one changed there\ntwo\nthree\n")
    got = run(t, "remotewait;frame;settle;frame;dump;lsptext;command:Review the recovered text;frame;recoverdump", R)
    t.check("changed there since: said, the file as it is there", got.split(" ;; ")[:3],
            ["blit: Text blit kept differs from what is on disk: 1 change in 1 file", ">[a.txt*]", "one changed there / two / three / "])
    t.check("the changes to look over", ("a.txt  changed on its machine since: not in its tab yet" in got, "+ one more" in got), (True, True))


def test_folds_and_terminals(t):
    # Each file's folds that are closed are kept (by their lines), and the
    # terminals open, as the folder each shell was in: brought back with the
    # session, a shell in each, in the split along the bottom, the keyboard
    # left in the file. (key:space before typing in the terminal: see
    # tests/drive/term.py's test_the_terminals_split.)
    setup(t)
    W = t.path("work")
    t.write("work/f.py", "def f():\n    a = 1\n    return a\n\n\ndef g():\n    return 2\n")
    t.write("work/sub/x.txt", "x\n")
    fold = "command:Fold the block at the cursor"
    run(t, "folder:{W};open:{W}/f.py;frame;{f};key:Down;key:Down;key:Down;{f};frame;term;frame;termwait:$;text:cd sub && pwd;key:Return;termwait:/sub;termlast:$;quit".format(W=W, f=fold))
    got = [l for l in kept_lines(t, W) if l.startswith("fold\t") or l.startswith("term\t")]
    check(t, "kept: the folds closed, the terminal's folder", " ;; ".join(got), "fold\t0-2,5-6\t~/work/f.py ;; term\t~/work/sub")
    check(t, "brought back: the folds", run(t, "frame;folddump", W).split(" ;; ")[-1], "folds 1-3 6-7 | rows 1 4 5 6 8")
    # (The folder said from the test's own folder down: a Mac's temporary
    # folder is too long for the terminal's line.)
    pwd = "echo ${PWD#*%s/}" % os.path.basename(t.dir)
    check(
        t,
        "and a shell in the folder it was in, the keyboard in the file",
        run(t, "frame;dump;key:ctrl+`;frame;termwait:$;key:space;text:%s;key:Return;termwait:sub;termlast:$;termdump" % pwd, W),
        "V(>[f.py*] / [Terminal*])0.70 ;; %s|$ %s|work/sub|$ @3,2 4x61" % ("\u2303` back to the file" if t.mac else "Ctrl+` back to the file", pwd),
    )
    # A name given to the terminal: kept beside its folder, and on its tab again.
    run(t, "frame;key:ctrl+`;frame;termwait:$;command:Rename the terminal…;key:ctrl+U;text:web app;key:Return;frame;quit", W)
    check(t, "kept: the terminal's name", " ;; ".join(l for l in kept_lines(t, W) if l.startswith("term")), "termname\tweb app ;; term\t~/work/sub")
    check(t, "brought back under it", run(t, "frame;dump", W), "V(>[f.py*] / [web app*])0.70")


def test_several_folders(t):
    # "Add a folder beside the project…": another folder beside the first, a
    # top folder of its own in the Files tab (its own rows under it); its
    # files in Go to file (by their path from the first: ../other/x.txt) and
    # in Search in files, opened from there; kept in the first folder's
    # session and brought back with it; another folder opened in the
    # window has its own (none). Taken out again by "Remove a folder from
    # the session…". "Open a folder in a new window…": another blit (a
    # test run says so instead).
    setup(t)
    W, V = t.path("work"), t.path("other")
    add = "command:Add a folder beside the project…;text:other;key:Return;key:Return;treewait;frame;"
    got = lines(t, "folder:%s;panel;%s;treedump;key:cmd+P;text:x.txt;findwait;finddump;key:Return;frame;dump;key:cmd+shift+F;text:other;findwait;finddump;key:Escape;quit" % (W, add))
    t.check("the tree: the first folder's rows, then the other's, its own under it", [l for l in got if l.startswith("tree:")],
            ["tree: src/@95 long.txt@110 Makefile@126 notes.txt@141 ~/other/@157 ~/other/x.txt@172"])
    t.check("Go to file: the other folder's file, by its path from the first", [l for l in got if l.startswith("names [x.txt]")], ["names [x.txt] 1 of 1 : >../other/x.txt"])
    t.check("opened from there", any("x.txt*" in l for l in got if l.startswith(">[") or l.startswith("H(") or "[" in l), True)
    t.check("Search in files finds it there too", [l for l in got if l.startswith("text [other]")][:1], ["text [other] 1 of 1 : >../other/x.txt:1:1"])
    t.check("kept in the first folder's session", [l for l in kept_lines(t, W) if l.startswith("root\t")], ["root\t~/other"])
    got = lines(t, "folder:%s;panel;treewait;frame;treedump;key:cmd+P;text:x.txt;findwait;finddump" % W)
    t.check("brought back with it", [l for l in got if l.startswith("names [x.txt]")], ["names [x.txt] 1 of 1 : >../other/x.txt"])
    got = lines(t, "folder:%s;folder:%s;panel;treewait;frame;key:cmd+P;text:x.txt;findwait;finddump" % (W, V))
    t.check("another folder opened: its own session's, none", [l for l in got if l.startswith("names [x.txt]")], ["names [x.txt] 1 of 1 : >x.txt"])
    # (Taken out: its files no longer listed; x.txt, open since the first
    # run, is still found as any file open from outside the folder is.)
    t.write("other/y.txt", "why\n")
    got = lines(t, "folder:%s;panel;treewait;key:cmd+P;text:y.txt;findwait;finddump;key:Escape;command:Remove a folder added beside the project…;key:Return;frame;key:cmd+P;text:y.txt;findwait;finddump;key:Escape;key:cmd+P;text:x.txt;findwait;finddump;quit" % W)
    t.check("taken out: its files no longer found", [l for l in got if l.startswith("names [y.txt]")], ["names [y.txt] 1 of 1 : >../other/y.txt", "names [y.txt] 0 of 0 :"])
    t.check("but a file of it still open is, as one from outside the folder", [l for l in got if l.startswith("names [x.txt]")], ["names [x.txt] 1 of 1 : >../other/x.txt"])
    t.check("and no longer kept", [l for l in kept_lines(t, W) if l.startswith("root\t")], [])
    got = lines(t, "folder:%s;command:Open a folder in a new window…;text:other;key:Return;key:Return;frame;quit" % W)
    t.check("a folder in a new window: another blit on it", [l for l in got if "new window" in l], ["blit: opens ~/other in a new window"])


def test_a_folder_not_to_be_read(t):
    # A folder with no leave to read it: opened, and why it shows nothing said (not that it is empty).
    setup(t)
    if os.geteuid() == 0:
        t.skip("root reads every folder")
    shut = t.path("shut")
    t.write("shut/a.c", "int a;\n")
    os.chmod(shut, 0)
    try:
        got = lines(t, "folder:%s;panel;treewait;frame;treedump" % shut)
    finally:
        os.chmod(shut, 0o700)
    t.check("why", [l for l in got if l.startswith("tree:")], ["tree: (Permission denied)"])


def test_a_file_of_a_folder_beside(t):
    # A file of the second folder in front: shown in the Files tab, the rows
    # down to it opened, the folder's own too.
    setup(t)
    W, V = t.path("work"), t.path("other")
    t.write("other/deep/in/z.txt", "z\n")
    add = "command:Add a folder beside the project…;text:other;key:Return;key:Return;treewait;frame;"
    show = "open:%s/deep/in/z.txt;frame;treewait;frame;treewait;frame;treewait;frame;treedump" % V
    rows = lambda got: re.sub(r"@[0-9]+", "", [l for l in got if l.startswith("tree:")][-1]).split(" ")
    got = rows(lines(t, "folder:%s;panel;%s;%s;quit" % (W, add, show)))
    t.check("its rows opened", [r.lstrip(">") for r in got if "deep" in r], ["~/other/deep/", "~/other/deep/in/", "~/other/deep/in/z.txt"])

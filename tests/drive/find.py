"""Finding files, text and paths, through the real key and text events: what
the box lists, what choosing something does, and that the system's file
dialogs are no longer what opens, saves and chooses a folder.
"""

import os
import re
import shutil

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"


def fresh(t):
    """The working folder (work/), made afresh, and no file opened lately
    (each run its own, as each shell run was)."""
    w = t.path("work")
    shutil.rmtree(w, ignore_errors=True)
    if os.path.exists(t.path("recent")):
        os.remove(t.path("recent"))
    for d in ("src/deep", "docs", "build", "node_modules/x"):
        os.makedirs(os.path.join(w, d))
    t.write("work/src/main.cpp", "alpha line\nthe needle is here\nomega\n")
    t.write("work/src/helper.hpp", "int helper();\n// another Needle, with a capital\n")
    t.write("work/src/deep/inner.txt", "deep down\n    indented needle line\n")
    t.write("work/docs/notes.md", "notes about things\n")
    t.write("work/build/out.txt", "needle in a built file\n")
    t.write("work/node_modules/x/index.js", "needle in a module\n")
    t.write("work/run.log", "needle in a log\n")
    t.write("work/.gitignore", "*.log\n")
    t.write("work/README.md", "top\n")
    return w


def last(lines):
    return lines[-1] if lines else ""


def run(t, script, init=None, env=None):
    """The last line the script prints (finddump, dump or vimdump), in the
    working folder made afresh, README.md open."""
    w = fresh(t)
    e = dict(env or {})
    if init:
        e["BLIT_INIT"] = init
    return last(t.once("workdir:%s;frame;%s" % (w, script), w + "/README.md", size="1400x800", env=e))


def line(path, n):
    with open(path) as f:
        lines = f.read().split("\n")
    return lines[n - 1] if n <= len(lines) else ""


def test_left_out_and_passed_over(t):
    # What .git/info/exclude leaves out; and a file over 8 MB: said, whether anything was found or not.
    t.init(INIT)
    w = fresh(t)
    t.write("work/.git/info/exclude", "/docs/\n*.hpp\n")
    t.write("work/big.txt", "needle\n" * (9 * 1024 * 1024 // 7))
    go = lambda script: t.once("workdir:%s;frame;%s" % (w, script), w + "/README.md", size="1400x800")
    t.check("info/exclude heeded", last(go("key:cmd+P;text:.;finddump")), "names [.] 5 of 5 : >.gitignore README.md big.txt src/main.cpp src/deep/inner.txt")
    got = go("keyof:Search in files;text:needle;findwait;finddump;findfoot;command:Open Search in files' hits as a tab;settle;frame;toastdump")
    t.check("a file too large to be searched: said beside what was found", "src/main.cpp" in got[0] and got[0].endswith(" (1 file over 8 MB not searched)"), True)
    t.check("in the box's footer too", "1 file over 8 MB not searched" in got[1], True)
    t.check("and with the hits in a tab", "1 file over 8 MB not searched" in got[-1], True)
    t.check("and when nothing was", last(go("keyof:Search in files;text:nowhere at all;findwait;finddump")), "text [nowhere at all] 0 of 0 : (1 file over 8 MB not searched)")


def test_files_by_name(t):
    t.init(INIT)
    t.check("Cmd+P with nothing typed: the files open, then those opened lately", run(t, "key:cmd+P;finddump"), "names [] 1 of 6 : Open: >README.md")
    t.check("Cmd+P finds the files, without what .gitignore and the usual rules leave out", run(t, "key:cmd+P;text:.;finddump"), "names [.] 6 of 6 : >.gitignore README.md docs/notes.md src/helper.hpp src/main.cpp src/deep/inner.txt")
    t.check("what is typed narrows it", run(t, "key:cmd+P;text:main;finddump"), "names [main] 1 of 1 : >src/main.cpp")
    t.check("the letters need not be next to one another", run(t, "key:cmd+P;text:hlp;finddump"), "names [hlp] 1 of 1 : >src/helper.hpp")
    t.check("every word typed has to match; the best match is first", run(t, "key:cmd+P;text:src e;finddump"), "names [src e] 2 of 2 : >src/helper.hpp src/deep/inner.txt")
    t.check("Enter opens the one chosen, in a tab", run(t, "key:cmd+P;text:inner;key:Return;dump"), ">[README.md inner.txt*]")
    # The row chosen: its folder in an ink of its own, one that reads on that
    # row's background (4.5:1), where the muted ink of the others would not.
    t.check("the chosen row's folder in an ink that reads there, dark", run(t, "key:cmd+P;text:src e;findinks", env={"BLIT_APPEARANCE": "dark"}), "muted #7f848e 3.92, chosen #c4c8c8 4.85")
    t.check("and light", run(t, "key:cmd+P;text:src e;findinks", env={"BLIT_APPEARANCE": "light"}), "muted #75777e 4.03, chosen #535459 4.95")
    # (The muted ink of the two light themes is a step darker than it was, 4:1
    # on a box's background: blit-light's, and rose-pine-dawn's, its palette's
    # subtle.)
    dawn = t.write("dawn.lua", INIT + 'blit.opt.theme.light = "rose-pine-dawn"\n')
    t.check("and rose-pine-dawn", run(t, "key:cmd+P;text:src e;findinks", init=dawn, env={"BLIT_APPEARANCE": "light"}), "muted #797593 4.23, chosen #605b80 4.61")
    t.check("Down chooses the next", run(t, "key:cmd+P;text:s;key:Down;key:Return;dump"), ">[README.md helper.hpp*]")
    t.check("nothing found", run(t, "key:cmd+P;text:zzzz;finddump"), "names [zzzz] 0 of 0 :")
    t.check("Esc shuts it", run(t, "key:cmd+P;text:main;key:Escape;finddump"), "closed")
    t.check("and so does the key that opened it", run(t, "key:cmd+P;key:cmd+P;finddump"), "closed")
    t.check("what was typed went into the box, not the file", run(t, "key:cmd+P;text:top;key:Escape;vimdump"), "NORMAL |  | 1:1 | top")
    t.check("Backspace takes a letter back", run(t, "key:cmd+P;text:mainx;key:Backspace;key:Return;dump"), ">[README.md main.cpp*]")
    t.check("a click beside the box shuts it", run(t, "key:cmd+P;text:inner;click:5,5;release;finddump"), "closed")


def test_reopen_the_last_finder(t):
    # "Reopen the last finder": the last one shut, as it was (what was
    # typed, the row it was on), after Esc or after a row was chosen; a
    # list of blit's own too, its choice still doing what it did.
    t.init(INIT)
    t.check("Go to file again, its words and its row", run(t, "key:cmd+P;text:src e;key:Down;key:Escape;command:Reopen the last finder;finddump"), "names [src e] 2 of 2 : src/helper.hpp >src/deep/inner.txt")
    t.check("after a file was opened from it", run(t, "key:cmd+P;text:main;key:Return;command:Reopen the last finder;finddump"), "names [main] 1 of 1 : >src/main.cpp")
    t.check("a list of blit's own, chosen from again", run(t, "command:Change the encoding…;text:utf;key:Escape;command:Reopen the last finder;finddump").split(" : ")[0].startswith("pick [utf]"), True)
    t.check("none yet: said so", run(t, "command:Reopen the last finder;finddump"), "closed")


def test_text_in_files(t):
    t.init(INIT)
    t.check("Cmd+Shift+F: the lines a word is on, either case, in the order of the files", run(t, "key:cmd+shift+F;text:needle;finddump"), "text [needle] 3 of 3 : >src/deep/inner.txt:2:14 src/helper.hpp:2:12 src/main.cpp:2:5")
    t.check("a capital typed is a capital found", run(t, "key:cmd+shift+F;text:Needle;finddump"), "text [Needle] 1 of 1 : >src/helper.hpp:2:12")
    t.check("words in any order, all on the line", run(t, "key:cmd+shift+F;text:here needle;finddump"), "text [here needle] 1 of 1 : >src/main.cpp:2:5")
    t.check(
        "Backspace after searches typed onto each other finds what the shorter word finds",
        run(t, "key:cmd+shift+F;text:nee;findwait;text:d;findwait;text:le;findwait;text:sx;findwait;key:Backspace;findwait;key:Backspace;finddump"),
        "text [needle] 3 of 3 : >src/deep/inner.txt:2:14 src/helper.hpp:2:12 src/main.cpp:2:5",
    )
    t.check(
        "and back past where the words were typed: found again",
        run(t, "key:cmd+shift+F;text:here needle;findwait;key:Backspace;key:Backspace;key:Backspace;key:Backspace;key:Backspace;key:Backspace;key:Backspace;finddump"),
        "text [here] 1 of 1 : >src/main.cpp:2:15",
    )
    t.check("one letter is not searched for", run(t, "key:cmd+shift+F;text:n;finddump"), "text [n] 0 of 0 :")
    t.check("Enter goes to the line, with the cursor on the word", run(t, "key:cmd+shift+F;text:needle;key:Down;key:Down;key:Return;vimdump"), "NORMAL |  | 2:5 | the needle is here")
    t.check("and Ctrl-O comes back from it", run(t, "key:cmd+shift+F;text:indented;key:Return;key:ctrl+O;dump"), ">[README.md* inner.txt]")
    t.check(
        "Cmd+Shift+F turns a search for names into one for text, with what was typed",
        run(t, "key:cmd+P;text:needle;key:cmd+shift+F;finddump"),
        "text [needle] 3 of 3 : >src/deep/inner.txt:2:14 src/helper.hpp:2:12 src/main.cpp:2:5",
    )
    t.check("Tab does not (it has one meaning: on to the next)", run(t, "key:cmd+P;text:needle;key:Tab;finddump"), "names [needle] 0 of 0 :")
    t.check(":find", run(t, "text::;text:find helper;key:Return;finddump"), "names [helper] 1 of 1 : >src/helper.hpp")
    t.check(":grep", run(t, "text::;text:grep omega;key:Return;finddump"), "text [omega] 1 of 1 : >src/main.cpp:3:1")


def test_replacing_in_files(t):
    # Replacing in files: Cmd+Shift+H gives Search in files a second field
    # (Tab then goes from one to the other); the lines then show what they
    # would become, and what is typed is looked for as it stands (or as a
    # regular expression, Option+R).
    t.init(INIT)
    w = t.path("work")
    t.check(
        "Cmd+Shift+H: Replace with, and each line before and after",
        run(t, "key:cmd+shift+F;text:needle;key:cmd+shift+H;text:pin;findwait;finddump"),
        "text [needle] with> [pin] 3 of 3 : >src/deep/inner.txt:2:14=    indented pin line src/helper.hpp:2:12=// another pin, with a capital src/main.cpp:2:5=the pin is here",
    )
    t.check("Tab alone does not", run(t, "key:cmd+shift+F;text:needle;key:Tab;text:s;findwait;finddump"), "text [needles] 0 of 0 :")
    t.check("with it there, Tab goes to the other field", run(t, "key:cmd+shift+F;text:needle;key:cmd+shift+H;text:pin;key:Tab;text:s;findwait;finddump"), "text [needles] with [pin] 0 of 0 :")
    t.check("Cmd+Shift+H opens it with that field; a capital typed is a capital found", run(t, "key:cmd+shift+H;text:Needle;findwait;finddump"), "text [Needle] with [] 1 of 1 : >src/helper.hpp:2:12=// another , with a capital")
    t.check("with the field there what is typed is a phrase, as it stands", run(t, "key:cmd+shift+F;text:needle is;findwait;key:cmd+shift+H;findwait;finddump"), "text [needle is] with> [] 1 of 1 : >src/main.cpp:2:5=the  here")
    t.check(
        "Option+R: a regular expression",
        run(t, "key:cmd+shift+F;key:alt+R;text:ne\\+dle\\|omega;findwait;finddump"),
        "text [ne\\+dle\\|omega] .* 4 of 4 : >src/deep/inner.txt:2:14 src/helper.hpp:2:12 src/main.cpp:2:5 src/main.cpp:3:1",
    )
    t.check("Option+C: case as typed", run(t, "key:cmd+shift+F;key:alt+C;text:needle;findwait;finddump"), "text [needle] Aa 2 of 2 : >src/deep/inner.txt:2:14 src/main.cpp:2:5")
    t.check("what is not a pattern says why", run(t, "key:cmd+shift+F;key:alt+R;text:\\(;findwait;finddump"), "text [\\(] .* (E54: Unmatched \\() 0 of 0 :")
    t.check(
        "a back-reference",
        run(t, "key:cmd+shift+F;key:alt+R;text:n\\(e\\)\\1d;findwait;finddump"),
        "text [n\\(e\\)\\1d] .* 3 of 3 : >src/deep/inner.txt:2:14 src/helper.hpp:2:12 src/main.cpp:2:5",
    )
    t.check("look-behind", run(t, "key:cmd+shift+F;key:alt+R;text:\\(the \\)\\@<=needle;findwait;finddump"), "text [\\(the \\)\\@<=needle] .* 1 of 1 : >src/main.cpp:2:5")
    t.check(
        "groups in what it becomes",
        run(t, "key:cmd+shift+F;key:alt+R;text:\\(\\w\\+\\) \\(is\\);key:cmd+shift+H;text:\\2 \\u\\1;findwait;finddump"),
        "text [\\(\\w\\+\\) \\(is\\)] with> [\\2 \\u\\1] .* 1 of 1 : >src/main.cpp:2:5=the is Needle here",
    )
    t.check(
        "Cmd+Enter asks first",
        run(t, "open:%s/src/main.cpp;key:cmd+shift+F;text:needle;key:cmd+shift+H;text:pin;findwait;key:cmd+Return;finddump" % w),
        "text [needle] with> [pin] asking 3 in 3 3 of 3 : >src/deep/inner.txt:2:14=    indented pin line src/helper.hpp:2:12=// another pin, with a capital src/main.cpp:2:5=the pin is here",
    )
    t.check(
        "Esc: not now",
        run(t, "open:%s/src/main.cpp;key:cmd+shift+F;text:needle;key:cmd+shift+H;text:pin;findwait;key:cmd+Return;key:Escape;finddump" % w),
        "text [needle] with> [pin] 3 of 3 : >src/deep/inner.txt:2:14=    indented pin line src/helper.hpp:2:12=// another pin, with a capital src/main.cpp:2:5=the pin is here",
    )
    got = run(t, "open:%s/src/main.cpp;key:cmd+shift+F;text:needle;key:cmd+shift+H;text:pin;findwait;key:cmd+Return;key:Return;settle;vim:j;vimdump;dump" % w)
    got += " | %s | %s | %s" % (line(w + "/src/main.cpp", 2), line(w + "/src/helper.hpp", 2), line(w + "/src/deep/inner.txt", 2))
    t.check("Enter: a file open in a tab is changed there and saved, the others where they are", got, ">[README.md main.cpp*] | the pin is here | // another pin, with a capital |     indented pin line")
    got = run(t, "open:%s/src/main.cpp;vim:Ax<Esc>;key:cmd+shift+F;text:needle;key:cmd+shift+H;text:pin;findwait;key:cmd+Return;key:Return;settle;vimdump" % w)
    got += " | " + line(w + "/src/main.cpp", 2)
    t.check(
        "one with changes of its own: changed in its tab, not saved, and said",
        got,
        "NORMAL | Replaced 3 hits in 3 files; main.cpp changed, not saved (it has changes of its own) | 1:11 | alpha linex | the needle is here",
    )
    t.check(
        "and the bottom line says how many",
        run(t, "open:%s/src/main.cpp;key:cmd+shift+F;text:needle;key:cmd+shift+H;text:pin;findwait;key:cmd+Return;key:Return;settle;vimdump" % w),
        "NORMAL | Replaced 3 hits in 3 files | 1:1 | alpha line",
    )
    t.check(
        "u takes it back in the file that was open (the cursor back where it was, then down onto it)",
        run(t, "open:%s/src/main.cpp;key:cmd+shift+F;text:needle;key:cmd+shift+H;text:pin;findwait;key:cmd+Return;key:Return;settle;text:j;text:u;text:j;vimdump" % w),
        "NORMAL |  | 2:1 | the needle is here",
    )
    got = run(t, "open:%s/src/main.cpp;key:cmd+shift+F;text:needle;key:cmd+shift+H;text:pin;findwait;key:cmd+Return;key:Return;settle;command:Undo the last change to files (Replace in files, a rename);vimdump" % w)
    got += " | %s | %s | %s" % (line(w + "/src/main.cpp", 2), line(w + "/src/helper.hpp", 2), line(w + "/src/deep/inner.txt", 2))
    t.check(
        "Undo the last change to files: the files not open put back, and the open one (saved again)",
        got,
        "NORMAL | Replaced 3 hits in 3 files | 1:1 | alpha line | the needle is here | // another Needle, with a capital |     indented needle line",
    )


def test_changes_to_files_undone_and_redone(t):
    # Replace in files is one change to files (src/app/appfiletx.cpp):
    # undone and redone whole, through a restart (kept in blit's state,
    # BLIT_STATE_DB here); a file changed since stops it, and nothing is
    # changed; the list of changes undoes back to the one chosen.
    t.init(INIT)
    w = t.path("work")
    shutil.rmtree(t.path("state"), ignore_errors=True)
    env = {"BLIT_STATE_DB": t.path("state/state.db")}
    replace = "key:cmd+shift+F;text:needle;key:cmd+shift+H;text:pin;findwait;key:cmd+Return;key:Return;settle;"

    def files():
        return (line(w + "/src/main.cpp", 2), line(w + "/src/helper.hpp", 2), line(w + "/src/deep/inner.txt", 2))

    def said(out, start):
        return [l for l in out if l.startswith("blit: " + start)]

    was = ("the needle is here", "// another Needle, with a capital", "    indented needle line")
    now = ("the pin is here", "// another pin, with a capital", "    indented pin line")
    fresh(t)
    out = t.once("workdir:%s;frame;%scommand:Undo the last change to files;frame" % (w, replace), w + "/README.md", size="1400x800", env=env)
    t.check("undone: every file as it was", files(), was)
    t.check("said", said(out, "Undone"), ["blit: Undone: the replace in files: 3 files changed"])
    out = t.once("workdir:%s;frame;command:Redo the last change to files;frame" % w, w + "/README.md", size="1400x800", env=env)
    t.check("redone after a restart: kept in blit's state", files(), now)
    out = t.once("workdir:%s;frame;command:Show the changes to files;finddump" % w, w + "/README.md", size="1400x800", env=env)
    t.check("the changes listed", last(out), "pick [] 1 : >\u21b6 the replace in files: 3 files changed  \u00b7 just now")
    t.write("work/src/helper.hpp", "int helper();\n// changed by hand\n")
    out = t.once("workdir:%s;frame;command:Undo the last change to files;frame" % w, w + "/README.md", size="1400x800", env=env)
    t.check("a file changed since: nothing undone", files(), ("the pin is here", "// changed by hand", "    indented pin line"))
    t.check("and why", said(out, "Nothing undone"), ["blit: Nothing undone (the replace in files: 3 files changed), and it is let go: helper.hpp (changed since)"])
    out = t.once("workdir:%s;frame;command:Undo the last change to files;frame" % w, w + "/README.md", size="1400x800", env=env)
    t.check("let go: none left", said(out, "No change"), ["blit: No change to files to undo"])
    # Two changes; Enter on the older one in the list undoes both.
    fresh(t)
    second = "key:cmd+shift+F;text:pin;key:cmd+shift+H;text:nail;findwait;key:cmd+Return;key:Return;settle;"
    out = t.once("workdir:%s;frame;%s%scommand:Show the changes to files;key:Down;key:Return;frame" % (w, replace, second), w + "/README.md", size="1400x800", env=env)
    t.check("back to the one chosen: both undone", files(), was)
    t.check("said", said(out, "Undone 2"), ["blit: Undone 2 changes to files"])
    # Replace in files is all or nothing: a file it cannot write, and none is.
    fresh(t)
    os.chmod(w + "/src/helper.hpp", 0o444)
    out = t.once("workdir:%s;frame;%sframe;vimline" % (w, replace), w + "/README.md", size="1400x800", env=env)
    os.chmod(w + "/src/helper.hpp", 0o644)
    t.check("a read-only file: nothing replaced", files(), was)
    t.check("said", last(out), "Nothing replaced, as 1 file cannot be changed: helper.hpp (read-only) | ")


def test_find_and_replace_in_the_file(t):
    # Finding and replacing in the file in front: Cmd+Option+F (with Vim's modes as without).
    t.init(INIT)
    w = t.path("work")
    t.check("Cmd+Option+F: the word at the cursor, chosen, and Replace with", run(t, "open:%s/src/main.cpp;text:j;text:w;key:cmd+alt+F;finddump" % w), "file [needle] with [] 1 of 1 at 15-21")
    t.check(
        "Enter replaces the match chosen and chooses the next (small letters: either case)",
        run(t, "open:%s/src/main.cpp;key:cmd+alt+F;text:e;key:Tab;text:E;key:Return;key:Return;finddump" % w),
        "file [e] with> [E] 3 of 8 at 16-17",
    )
    got = run(t, "open:%s/src/main.cpp;key:cmd+alt+F;key:alt+R;text:\\<\\(\\w\\)\\(\\w*\\);key:Tab;text:\\u\\1\\2;key:cmd+Return;vimdump;key:Escape;key:cmd+S" % w)
    got += " | " + line(w + "/src/main.cpp", 2)
    t.check("Cmd+Enter replaces them all, with a regular expression's groups", got, "NORMAL | Replaced 7 matches | 1:1 | Alpha Line | The Needle Is Here")


def test_on_another_machine(t):
    # On another machine (tests/fake-ssh.sh stands in for ssh): replaced there.
    t.init(INIT)
    there = t.path("there")
    t.write("there/work/src/a.txt", "the needle\n")
    t.write("there/work/b.txt", "no\nneedle two needle\n")
    got = last(
        t.once(
            "remotewait;find:text;key:alt+R;text:ne\\+dle;key:cmd+shift+H;text:pin;findwait;key:cmd+Return;key:Return;settle;remotewait;settle;vimdump",
            "ssh://box%s/work" % there,
            size="1400x800",
            env={"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": there},
        )
    )
    with open(there + "/work/src/a.txt") as f:
        got += " | " + f.read().rstrip("\n")
    got += " | " + line(there + "/work/b.txt", 2)
    t.check("a folder on another machine: its files read and written there", got, "NORMAL | Replaced 3 hits in 2 files | 1:1 |  | the pin | pin two pin")
    # The preview of a line found there: read there by its agent.
    t.write("there/work/src/a.txt", "the needle\n")
    got = last(t.once("remotewait;find:text;text:needle;findwait;findpreview", "ssh://box%s/work" % there, size="1400x800",
                      env={"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": there}))
    t.check("its preview: the file around the line, read there", got, "under src/a.txt:1 plain: >1 the needle")


def test_a_line_put_there_is_selected(t):
    ask = "command:Capture with Tracy\u2026;"
    t.check("typing replaces what was put there", run(t, ask + "text:5;finddump").split(" ")[:2], ["input", "[5]"])
    t.check("an arrow key keeps it, to type onto", run(t, ask + "key:End;text:0;finddump").split(" ")[:2], ["input", "[100]"])
    t.check("Cmd+A selects it all again", run(t, ask + "key:End;text:0;key:cmd+A;text:3;finddump").split(" ")[:2], ["input", "[3]"])
    t.check("Cmd+A in Go to file: the typing selected", run(t, "key:cmd+P;text:main;key:cmd+A;text:help;finddump").split(" ")[:2], ["names", "[help]"])


def test_what_is_typed_over(t):
    # Pasting, and Ctrl+U and Ctrl+W, over what is selected in the field and
    # over keys looked up; a paste too long for the field cut between two
    # characters and said, but whole in "Replace with".
    t.init(INIT)
    keys = "key:cmd+shift+P;key:alt+K;key:cmd+S;"
    t.check("keys looked up, then Ctrl+U: words are typed again", run(t, keys + "key:ctrl+U;text:quit;finddump").split(" : ")[0].split(" ")[:2], ["commands", "[quit]"])
    t.check("the list is that of the words", run(t, keys + "key:ctrl+U;text:quit;finddump"), run(t, "key:cmd+shift+P;text:quit;finddump"))
    w = t.path("work")
    copied = "open:%s/docs/long.txt;vim:ggVG\"+y;" % w

    def pasted(text, script):
        fresh(t)
        t.write("work/docs/long.txt", text)
        return t.once("workdir:%s;frame;%s%s" % (w, copied, script), w + "/README.md", size="1400x800")

    t.check("pasted over keys looked up", last(pasted("quit", keys + "key:cmd+V;finddump")).split(" ")[1], "[quit]")
    long = "a" + "\u00e9" * 400
    out = pasted(long, "key:cmd+shift+F;key:cmd+V;finddump")
    t.check("cut between two characters", last(out).split("]")[0], "text [a" + "\u00e9" * 199)
    t.check("and said", [l for l in out if "pasted" in l], ["blit: Only the first 399 bytes of what is on the clipboard were pasted"])
    out = pasted(long, "key:cmd+shift+F;text:needle;key:cmd+shift+H;key:cmd+V;findwait;finddump")
    t.check("whole in Replace with", (long in last(out), [l for l in out if "pasted" in l]), (True, []))


def test_results_while_searching(t):
    # "Open Search in files' hits as a tab" pressed as soon as a letter is
    # typed: the hits of what is typed now, not of what was before.
    t.init(INIT)
    got = run(t, "key:cmd+shift+F;text:needle;findwait;key:ctrl+U;text:alpha;command:Open Search in files' hits as a tab;settle;dump")
    t.check("those of what is typed", "alpha" in got and "needle" not in got, True)


def test_a_path(t):
    # A path, where the system's dialogs used to be.
    t.init(INIT)
    w = t.path("work")
    t.check("Cmd+O: the working directory as it is on disk, folders first", run(t, "keyof:Open a file;finddump"), "open [%s/] 7 : >../ build/ docs/ node_modules/ src/ README.md" % w)
    t.check("Enter on a folder goes into it", run(t, "keyof:Open a file;text:sr;key:Return;finddump"), "open [%s/src/] 4 : >../ deep/ helper.hpp main.cpp" % w)
    t.check("Enter on a file opens it", run(t, "keyof:Open a file;text:src/he;key:Return;dump"), ">[README.md helper.hpp*]")
    t.check("Tab completes the name chosen", run(t, "keyof:Open a file;text:do;key:Tab;text:no;key:Tab;finddump"), "open [%s/docs/notes.md] 1 : >notes.md" % w)
    t.check("the first row of a folder is the one above it", run(t, "keyof:Open a file;text:src/;key:Return;finddump"), "open [%s/] 7 : >../ build/ docs/ node_modules/ src/ README.md" % w)
    t.check("a name that is not there opens a new file of that name", run(t, "keyof:Open a file;text:brand_new.txt;finddump;key:Return;dump"), ">[README.md brand_new.txt*]")
    t.check("names with a dot in front show once a dot is typed", run(t, "keyof:Open a file;text:.g;finddump"), "open [%s/.g] 2 : >.gitignore run.log" % w)
    t.check("Option+Backspace goes a folder back", run(t, "keyof:Open a file;text:src/deep/;key:alt+Backspace;finddump"), "open [%s/src/] 4 : >../ deep/ helper.hpp main.cpp" % w)


def test_saving_a_new_file(t):
    # Saving a new file asks for its name here.
    t.init(INIT)
    w = t.path("work")
    t.check(
        "Cmd+S in a new file asks for a name, starting in the working directory",
        run(t, "keyof:New file;text:ihello there;key:Escape;key:cmd+S;finddump"),
        "save [%s/] 7 : >../ build/ docs/ node_modules/ src/ README.md" % w,
    )

    def read(p):
        try:
            with open(p) as f:
                return f.read().rstrip("\n")
        except OSError:
            return ""

    got = run(t, "keyof:New file;text:ihello there;key:Escape;key:cmd+S;text:docs/new.txt;key:Return;dump")
    t.check("the name typed is the file's from then on, and it is saved", got + " / " + read(w + "/docs/new.txt"), ">[README.md new.txt*] / hello there")
    got = run(t, "keyof:New file;text:ireplaced;key:Escape;key:cmd+S;text:run.log;key:Return;dump")
    t.check("saving under a name that is there writes over it", got + " / " + read(w + "/run.log"), ">[README.md run.log*] / replaced")
    got = run(t, "keyof:New file;text:ikept;key:Escape;key:cmd+S;text:x.txt;key:Escape;dump")
    t.check("Esc: no name, nothing saved", got + " / " + (w + "/x.txt" if os.path.exists(w + "/x.txt") else ""), ">[README.md untitled*] / ")


def test_choosing_the_folder(t):
    # Choosing the folder to work in.
    t.init(INIT)
    w = t.path("work")
    t.check("a folder to work in: folders only, and this one first", run(t, "find:folder;finddump"), "folder [%s/] 6 : >./ ../ build/ docs/ node_modules/ src/" % w)
    t.check(
        "going into a folder and taking it makes it the working directory",
        run(t, "find:folder;text:sr;key:Return;key:Return;key:cmd+P;text:.;finddump"),
        "names [.] 4 of 4 : >deep/inner.txt helper.hpp main.cpp ../README.md",  # (README.md, open from the folder before, outside this one: last)
    )


def test_without_modes(t):
    # With Vim's modes off it is all the same.
    t.init(INIT + "blit.opt.editor.modal = false\n")
    t.check("modal = false: Cmd+P and Enter", run(t, "key:cmd+P;text:notes;key:Return;dump"), ">[README.md notes.md*]")


def test_cmd_f_without_modes(t):
    # Cmd+F without modes: the box that finds in the file, the word at the
    # cursor in it, selected; Enter the next match, Shift+Enter the one before.
    t.init(INIT + "blit.opt.editor.modal = false\n")
    r = t.path("r.txt")

    def runf(script):
        t.write("r.txt", "one two one\ntwo one\n")
        return last(t.once("frame;" + script, r, size="1400x800"))

    def now():
        with open(r) as f:
            return f.read().replace("\n", "/")

    t.check("Cmd+F: the word at the cursor, its match chosen, and how many there are", runf("key:cmd+F;finddump"), "file [one] 1 of 3 at 0-3")
    t.check("Enter: the next", runf("key:cmd+F;key:Return;finddump"), "file [one] 2 of 3 at 8-11")
    signs = t.path("signs.txt")
    t.write("signs.txt", "cache\u2014the \u201cna\u00efve\u201d one\n")
    word = lambda keys: last(t.once("frame;%skey:cmd+F;finddump" % keys, signs, size="1400x800")).split("]")[0]
    t.check("a word ends at a dash or a curly quote, not at an accent", (word("key:Right;"), word("key:End;" + "key:Left;" * 8), word("key:Right;" * 5), word("key:Right;" * 6)),
            ("file [cache", "file [na\u00efve", "file [cache", "file [the"))
    t.check("Shift+Enter: the one before, round the top", runf("key:cmd+F;key:shift+Return;finddump"), "file [one] 3 of 3 at 16-19")
    t.check("typing takes the place of what was there", runf("key:cmd+F;text:tw;finddump"), "file [tw] 1 of 2 at 4-6")
    t.check("a capital typed is a capital found", runf("key:cmd+F;text:ONE;finddump"), "file [ONE] - of 0")
    t.check("Option+C: case as typed, and off again", runf("key:cmd+F;key:alt+C;text:one;key:alt+C;finddump"), "file [one] 1 of 3 at 0-3")
    t.check("Option+R: a regular expression", runf("key:cmd+F;key:alt+R;text:o.e\\|t.o;finddump"), "file [o.e\\|t.o] .* 1 of 5 at 0-3")
    t.check("and one that is not says why", runf("key:cmd+F;key:alt+R;text:\\(;finddump"), "file [\\(] .* (E54: Unmatched \\()")
    t.check("Cmd+G goes on with it after the box has gone", runf("key:cmd+F;key:Return;key:Escape;keyof:Find the next match;keyof:Find the next match;vimdump"), "NORMAL |  | 1:4 | one two one")
    got = runf("key:cmd+F;text:two;key:cmd+alt+F;text:2;key:Return;finddump;save")
    t.check("Cmd+Option+F in it: Replace with; Enter replaces the one chosen and chooses the next", got + " | " + now(), "file [two] with> [2] 1 of 1 at 10-13 | one 2 one/two one/")
    runf("key:cmd+alt+F;key:Tab;text:1;key:cmd+Return;save")
    t.check("Cmd+Option+F, then Cmd+Enter: all of them", now(), "1 two 1/two 1/")
    runf("key:cmd+alt+F;key:alt+R;text:\\(o\\)\\(n\\)e;key:Tab;text:\\2\\1&;key:cmd+Return;save")
    t.check("a regular expression's groups, and & for the match", now(), "noone two noone/two noone/")
    runf("key:cmd+alt+F;key:Tab;text:1;key:cmd+Return;key:Escape;key:cmd+Z;save")
    t.check("all of them are one undo step", now(), "one two one/two one/")


def test_only_in_the_selection(t):
    t.init(INIT + "blit.opt.editor.modal = false\n")
    r = t.path("r.txt")
    text = "one two one\ntwo one, one\nand one more\none last\n"

    def runf(script):
        t.write("r.txt", text)
        return t.once("frame;" + script, r, size="1400x800")

    def now():
        with open(r) as f:
            return f.read().replace("\n", "/")

    lines = "key:Down;key:shift+Down;key:shift+Down;"  # (the second and third)
    find = lines + "key:cmd+F;text:one;key:alt+L;"
    t.check("Option+L: only the matches in what was selected", last(runf(find + "finddump")), "file [one] Sel 1 of 3 at 16-19")
    t.check("the footer says where", last(runf(find + "frame;findfoot")), "in the selection, lines 2 to 3 of r.txt")
    t.check("Enter: from the last of them round to the first", last(runf(find + "key:Return;key:Return;key:Return;finddump")), "file [one] Sel 1 of 3 at 16-19")
    t.check("Shift+Enter: the other way", last(runf(find + "key:shift+Return;finddump")), "file [one] Sel 3 of 3 at 29-32")
    t.check("again: all of the file", last(runf(find + "key:alt+L;finddump")), "file [one] 3 of 6 at 16-19")
    t.check("off when the box opens again", last(runf(find + "key:Escape;key:cmd+F;finddump")), "file [one] 3 of 6 at 16-19")
    t.check("a regular expression, no further than the selection's end", last(runf("key:Down;" + "key:shift+Right;" * 7 + "key:cmd+F;key:alt+R;text:one.*;key:alt+L;finddump")), "file [one.*] .* Sel - of 0")
    replace = lines + "key:cmd+alt+F;text:one;key:alt+L;key:Tab;text:three;"
    out = runf(replace + "key:cmd+Return;finddump;toastdump;save")
    t.check("Cmd+Enter: all of those, and no other", now(), "one two one/two three, three/and three more/one last/")
    t.check("said", "Replaced 3 matches in the selection" in " ".join(out), True)
    t.check("one undo step", (runf(replace + "key:cmd+Return;key:Escape;key:cmd+Z;save"), now())[1], text.replace("\n", "/"))
    runf(replace + "key:Return;" * 5 + "save")
    t.check("one at a time: the selection grows with them, and ends where it did", now(), "one two one/two three, three/and three more/one last/")
    runf(lines + "key:cmd+alt+F;text:e;key:alt+L;key:Tab;text:ee;key:cmd+Return;key:shift+Tab;save")
    t.check("replaced with something that has it: once each", now(), "one two one/two onee, onee/and onee moree/one last/")
    out = runf("key:cmd+F;text:one;key:alt+L;finddump;toastdump")
    t.check("nothing selected: said, and the whole file is searched", ("Sel" in out[-2], "Nothing was selected when Find opened" in " ".join(out)), (False, True))
    got = last(runf(lines + "command:Find: only in the selection (on or off);text:one;finddump"))
    t.check("by its command, with the box shut: Replace in the selection", got, "file [one] with [] Sel 1 of 3 at 16-19")
    # Vim's Visual mode: the lines selected there.
    t.init(INIT)
    runf("vim:jVj;key:cmd+alt+F;text:one;key:alt+L;key:Tab;text:1;key:cmd+Return;save")
    t.check("lines selected in Visual mode", now(), "one two one/two 1, 1/and 1 more/one last/")


def test_earlier_searches(t):
    t.init(INIT + "blit.opt.editor.modal = false\n")
    if os.path.exists(t.path("state/state.db")):
        os.remove(t.path("state/state.db"))
    env = {"BLIT_STATE_DB": t.path("state/state.db")}

    def got(script):
        return re.sub(r"\].*", "]", run(t, script, env=env))

    run(t, "key:cmd+shift+F;text:needle;settle;key:Return;key:cmd+shift+F;text:deep;settle;key:Escape", env=env)
    t.check("Search in files: Option+Up brings back what was looked for before", got("key:cmd+shift+F;key:alt+Up;finddump"), "text [deep]")
    t.check("and what before that", got("key:cmd+shift+F;key:alt+Up;key:alt+Up;finddump"), "text [needle]")
    t.check("the first is the last there is", got("key:cmd+shift+F;" + "key:alt+Up;" * 5 + "finddump"), "text [needle]")
    t.check("Option+Down: back to what was being typed", got("key:cmd+shift+F;text:om;key:alt+Up;key:alt+Up;key:alt+Down;key:alt+Down;finddump"), "text [om]")
    t.check("it is searched for", "3 of 3" in run(t, "key:cmd+shift+F;key:alt+Up;key:alt+Up;settle;finddump", env=env), True)
    t.check("Up alone still goes through the rows", got("key:cmd+shift+F;text:needle;settle;key:Up;finddump"), "text [needle]")
    # Go to file: only what led to a file; and none of the other box's.
    run(t, "key:cmd+P;text:main;key:Return;key:cmd+P;text:zz;key:Escape", env=env)
    t.check("Go to file has its own", got("key:cmd+P;key:alt+Up;finddump"), "names [main]")
    t.check("what found nothing is not kept", got("key:cmd+P;key:alt+Up;key:alt+Up;finddump"), "names [main]")
    # Find in the file, and Replace with.
    run(t, "key:cmd+alt+F;text:top;key:Tab;text:up;key:Return;key:Escape", env=env)
    t.check("Find in this file", got("key:cmd+F;text:x;key:alt+Up;finddump"), "file [top]")
    t.check("Replace with has its own", "with> [up]" in run(t, "key:cmd+alt+F;text:x;key:Tab;key:alt+Up;finddump", env=env), True)
    t.check("the word the box opened with, not looked for, is not kept", got("key:cmd+F;key:Escape;key:cmd+F;text:x;key:alt+Up;finddump"), "file [top]")
    run(t, "key:cmd+shift+F;text:needle;key:alt+G;text:*.hpp;settle;key:Return", env=env)
    t.check("In files", "in> [*.hpp]" in run(t, "key:cmd+shift+F;text:needle;key:alt+G;key:alt+Up;finddump", env=env), True)
    # Nothing that looks like a secret; and none with the setting off.
    run(t, "key:cmd+shift+F;text:token=abc123;settle;key:Escape", env=env)
    with open(t.path("state/state.db"), "rb") as f:
        t.check("a token looked for is not written down", b"abc123" in f.read(), False)
    t.init(INIT + "blit.opt.editor.modal = false\nblit.opt.history.answers = false\n")
    t.check("history.answers off: nothing kept is offered", got("key:cmd+P;key:alt+Up;finddump"), "names []")


def test_search_everywhere(t):
    # Search everywhere: files, commands and settings in one box, each kind
    # under its heading, a few of each. (The files listed by the worker that
    # finds them: findwait.)
    t.init(INIT + "blit.opt.editor.modal = false\n")
    t.check("Cmd+K with nothing typed: the files open and opened lately", run(t, "key:cmd+K;finddump"), "everywhere [] 1 : Open: >README.md")
    t.check("a file by its name", run(t, "key:cmd+K;text:help;findwait;frame;finddump"), "everywhere [help] 3 : Files: >src/helper.hpp Commands: Document the function (Doxygen, docstring or help block) Open the manual")  # (the manual by its other words, and the documentation command)
    t.check(
        "each kind under its heading",
        run(t, "buildsettle;key:cmd+K;text:wid;findwait;frame;finddump"),  # (the folder looked through first: no ESP-IDF commands without ESP-IDF)
        "everywhere [wid] 10 : Commands: >Make the split wider Lock the split's width (on or off) Remove the invisible characters Compare with disk Count the Profile tab's program by a group of CPU counters (LIKWID, perf)\u2026 Show what this process is doing\u2026 Settings: editor.tab_width=4 editor.indent_width=0 panel.width=32 window.width=1100",
    )
    # ("line_num": "line num" also finds "Plot the numbers in the tab's lines" by its words' starts.)
    t.check("a setting, with its value", run(t, "key:cmd+K;text:line_num;finddump"), "everywhere [line_num] 1 : Settings: >editor.line_numbers=true")
    t.check(
        "commands and settings by the starts of their words, not any letters in order",
        run(t, "key:cmd+K;text:tot;finddump"),
        "everywhere [tot] 6 : Commands: >Go to the next hit of Search in files Go to the previous hit of Search in files Go to the test, header or binding file\u2026 Add the next match to the carets Add to the numbers selected\u2026 Go to the next bookmark",
    )
    t.check("nothing", run(t, "key:cmd+K;text:qqqzzz;findwait;frame;finddump"), "everywhere [qqqzzz] 0 :")
    # A file open from outside the folder (init.lua, a plugin's) by its name
    # too, which the folder's search cannot list (UX round 2, report 11 N5).
    elsewhere = t.write("elsewhere/plugin_xq.lua", "return 1\n")
    t.check("an open file outside the folder", run(t, "open:%s;key:cmd+K;text:plugin_xq;findwait;frame;finddump" % elsewhere), "everywhere [plugin_xq] 1 : Files: >" + elsewhere)
    t.check(
        "Tab goes to the next kind",
        run(t, "buildsettle;key:cmd+K;text:wid;findwait;frame;key:Tab;finddump"),
        "everywhere [wid] 10 : Commands: Make the split wider Lock the split's width (on or off) Remove the invisible characters Compare with disk Count the Profile tab's program by a group of CPU counters (LIKWID, perf)\u2026 Show what this process is doing\u2026 Settings: >editor.tab_width=4 editor.indent_width=0 panel.width=32 window.width=1100",
    )
    t.check("Enter opens a file (the files waited for)", run(t, "key:cmd+K;text:help;key:Return;dump"), ">[README.md helper.hpp*]")
    t.check("runs a command (Go to file)", run(t, "key:cmd+K;text:gofile;key:Return;finddump"), "names [] 1 of 6 : Open: >README.md")
    t.check("and a setting is added to init.lua, its value selected", run(t, "key:cmd+K;text:line_num;key:Return;text:false;vimdump"), "NORMAL |  | 4:37 | blit.opt.editor.line_numbers = false")
    tmpl = t.write("tmpl.lua", INIT + '-- blit.opt.editor.tab_width = 4   -- columns\nblit.opt.editor.modal = false -- "x"\n')
    t.check("the template's line of it, a comment, made a setting", run(t, "key:cmd+K;text:tab width;key:Return;text:8;vimdump", init=tmpl), "NORMAL |  | 3:30 | blit.opt.editor.tab_width = 8   -- columns")
    # (Not "modal": elsewhere than macOS, Move the lines down's Alt+Down has its letters.)
    t.check("the line that sets it", run(t, "key:cmd+K;text:editor.modal;key:Return;text:true;vimdump", init=tmpl), 'NORMAL |  | 4:29 | blit.opt.editor.modal = true -- "x"')

    # The wheel turns the list, and it stays turned as the frames go (the
    # chosen row's preview read, the worker's answers taken), until what is
    # typed changes.
    w = fresh(t)
    got = [l for l in t.once("workdir:%s;frame;key:cmd+K;text:e;findwait;frame;frame;findscroll;wheel:-2;findscroll;frame;findwait;frame;frame;findscroll;text:x;findwait;frame;findscroll" % w, w + "/README.md", size="1400x420") if l.startswith("top ")]
    tops = [int(l.split()[1]) for l in got] + [0] * 4
    t.check("the wheel turns the list (%s)" % " / ".join(got), tops[0] == 0 and tops[1] > 0, True)
    t.check("and it stays turned over the frames after", tops[2], tops[1])
    t.check("until what is typed changes", tops[3], 0)


OPEN_HITS = "command:Open Search in files' hits as a tab;settle"


def test_results_as_a_tab(t):
    # Search in files' hits as a tab: a heading for each file, the lines of
    # its hits (numbered with ":") with a line on each side; ] and [ go
    # through them, Enter goes to one, dd drops one; replace then takes only
    # those left (resultsdump: the tab's lines, the cursor's >).
    t.init(INIT)
    w = t.path("work")
    search = "key:cmd+shift+F;text:needle;findwait;"
    t.check(
        "the hits as a tab, the cursor on the first",
        run(t, search + OPEN_HITS + ";resultsdump"),
        "Search: needle: src/deep/inner.txt  (1 hit)|  1  deep down|>  2:     indented needle line||src/helper.hpp  (1 hit)|  1  int helper();|  2: // another Needle, with a capital||src/main.cpp  (1 hit)|  1  alpha line|  2: the needle is here|  3  omega",
    )
    got = run(t, search + OPEN_HITS + ";key:];key:];key:Return;vimdump")
    t.check("] twice and Enter: the third, in its file, the cursor on the word", got.endswith("| 2:5 | the needle is here"), True)
    got = run(t, search + OPEN_HITS + ";key:];key:];key:[;resultsdump")
    t.check("[ the one before", ">  2: // another Needle" in got, True)
    t.check(
        "dd drops the hit, its file's heading with it",
        run(t, search + OPEN_HITS + ";key:d;key:d;resultsdump"),
        "Search: needle: src/helper.hpp  (1 hit)|  1  int helper();|>  2: // another Needle, with a capital||src/main.cpp  (1 hit)|  1  alpha line|  2: the needle is here|  3  omega",
    )
    t.check("dd on a heading: the file's", run(t, search + OPEN_HITS + ";vim:gg;key:d;key:d;key:d;key:d;resultsdump"), "Search: needle: src/main.cpp  (1 hit)|  1  alpha line|>  2: the needle is here|  3  omega")
    got = run(t, search + "key:cmd+shift+H;text:pin;findwait;" + OPEN_HITS + ";key:d;key:d;command:Replace in the hits left;resultsdump")
    got += " | %s | %s | %s" % (line(w + "/src/deep/inner.txt", 2), line(w + "/src/helper.hpp", 2), line(w + "/src/main.cpp", 2))
    t.check(
        "replace: only in the hits left, the tab showing what they are now",
        got,
        "Search: needle: src/helper.hpp  (1 hit)|  1  int helper();|>  2: // another pin, with a capital||src/main.cpp  (1 hit)|  1  alpha line|  2: the pin is here|  3  omega |     indented needle line | // another pin, with a capital | the pin is here",
    )
    t.check("asked first", run(t, search + "key:cmd+shift+H;text:pin;findwait;" + OPEN_HITS + ";command:Replace in the hits left;asked"), "Replace on the 3 lines left, in 3 files?")
    t.check("nothing to replace with: said", "blit: These results have nothing to replace with" in " ".join(t.once("workdir:%s;frame;%s%s;command:Replace in the hits left;frame" % (fresh(t), search, OPEN_HITS), size="1400x800")), True)
    # The problems as a tab: the message under its line.
    fresh(t)
    t.write("work/errs.txt", "%s/src/main.cpp:2:5: error: no needles here\n" % w)
    got = last(t.once("workdir:%s;frame;problemsread:%s/errs.txt;buildwait;command:Open the problems as a tab;settle;resultsdump" % (w, w), size="1400x800"))
    t.check("the problems as a tab", got, "Problems: src/main.cpp  (1 hit)|  1  alpha line|>  2: the needle is here|     ↳ error: no needles here|  3  omega")


def test_results_edited_in_place(t):
    # "Edit the results in place": the lines changed there, and saved, are
    # written to their files: one open in a tab changed there (one undo
    # step) and saved; any other where it is.
    t.init(INIT)
    w = t.path("work")
    edit = "key:cmd+shift+F;text:needle;findwait;" + OPEN_HITS + ";command:Edit the results in place;"
    got = run(t, edit + "vim:/needle<CR>cwpin<Esc>;save;resultsdump")
    t.check(
        "a line changed and saved: written to its file",
        got + " | " + line(w + "/src/deep/inner.txt", 2),
        "Search: needle editing: src/deep/inner.txt  (1 hit)|  1  deep down|>  2:     indented pin line||src/helper.hpp  (1 hit)|  1  int helper();|  2: // another Needle, with a capital||src/main.cpp  (1 hit)|  1  alpha line|  2: the needle is here|  3  omega |     indented pin line",
    )
    got = run(t, "open:%s/src/main.cpp;%svim:11G/needle<CR>cwpin<Esc>;vim:/deep down<CR>cwbeep<Esc>;save;open:%s/src/main.cpp;vim:2G;vimdump" % (w, edit, w))
    t.check("several files: each written, the open one in its tab, saved", (got.split(" | ")[-1], line(w + "/src/main.cpp", 2), line(w + "/src/deep/inner.txt", 1)), ("the pin is here", "the pin is here", "beep down"))
    got = run(t, "open:%s/src/main.cpp;%svim:11G/needle<CR>cwpin<Esc>;save;open:%s/src/main.cpp;vim:u2G;vimdump" % (w, edit, w))
    t.check("undone in its tab as one step", got.split(" | ")[-1], "the needle is here")
    out = t.once("workdir:%s;frame;%svim:Goadded<Esc>;save;frame" % (fresh(t), edit), w + "/README.md", size="1400x800")
    t.check("a line added: not written, said", any("Lines were added or taken out" in l for l in out), True)
    out = t.once("workdir:%s;frame;%svim:ggAx<Esc>;save;frame" % (fresh(t), edit), w + "/README.md", size="1400x800")
    t.check("a heading changed: not written, said", any("only the files' lines can be changed" in l for l in out), True)
    out = t.once("workdir:%s;frame;%svim:/needle<CR>0x<Esc>;save;frame" % (fresh(t), edit), w + "/README.md", size="1400x800")
    t.check("a line's number changed: not written, said", any("leave the numbers as they are" in l for l in out), True)
    t.check("read only again: its keys back", run(t, edit + "command:Edit the results in place;key:d;key:d;resultsdump").startswith("Search: needle: src/helper.hpp"), True)


def test_results_that_are_no_longer_so(t):
    # The hits as a tab, and then a file changed: its lines are other ones by
    # now, so nothing is replaced, in any file, and why is said.
    t.init(INIT)
    w = t.path("work")
    pin = "key:cmd+shift+F;text:needle;findwait;key:cmd+shift+H;text:pin;findwait;" + OPEN_HITS
    refused = "Nothing replaced, as 1 file cannot be changed: main.cpp (changed since these results were listed: search again)"

    def texts():
        return line(w + "/src/main.cpp", 3), line(w + "/src/main.cpp", 2), line(w + "/src/deep/inner.txt", 2), line(w + "/src/helper.hpp", 2)

    left = ("the needle is here", "a needle more", "    indented needle line", "// another Needle, with a capital")
    fresh(t)
    b = t.blit(w + "/README.md", size="1400x800")
    b("workdir:%s;frame;%s" % (w, pin))
    t.write("work/src/main.cpp", "alpha line\na needle more\nthe needle is here\nomega\n")
    out = b("command:Replace in the hits left;settle;frame")
    t.check("a line put in on disk: nothing replaced, said", (any(refused in l for l in out), texts()), (True, left))
    out = b("open:%s/src/main.cpp;vim:2Gdd;command:Go to the previous tab;command:Replace in the hits left;settle;frame" % w)
    t.check("open in a tab, and changed there back to what was listed: replaced there, and in the others", (any("Replaced 3 hits in 3 files" in l for l in out), line(w + "/src/deep/inner.txt", 2)), (True, "    indented pin line"))
    fresh(t)
    b = t.blit(w + "/README.md", size="1400x800")
    out = b("workdir:%s;frame;open:%s/src/main.cpp;%s;open:%s/src/main.cpp;vim:Oa needle more<Esc>;command:Go to the next tab;command:Replace in the hits left;settle;frame" % (w, w, pin, w))
    t.check("changed in its tab, not saved: the same", (any(refused in l for l in out), line(w + "/src/deep/inner.txt", 2)), (True, "    indented needle line"))


def test_results_in_a_large_file(t):
    # A hit past a file's first 4 MB: its lines shown, and replaced, the rest as it was.
    t.init(INIT)
    fresh(t)
    w = t.path("work")
    text = "x" * 99 + "\n"
    t.write("work/src/big.txt", text * 50000 + "before\nthe needle far down\nafter\n")
    b = t.blit(w + "/README.md", size="1400x800")
    got = b.last("workdir:%s/src;frame;key:cmd+shift+F;text:needle far;findwait;key:cmd+shift+H;text:pin far;findwait;%s;resultsdump" % (w, OPEN_HITS))
    t.check("shown with the lines beside it", got, "Search: needle far: big.txt  (1 hit)|  50001  before|>  50002: the needle far down|  50003  after")
    b("command:Replace in the hits left;settle;frame")
    with open(w + "/src/big.txt") as f:
        t.check("replaced, nothing cut off", f.read() == text * 50000 + "before\nthe pin far down\nafter\n", True)


def test_todos(t):
    # The project's TODO, FIXME, XXX, HACK and BUG comments, in the
    # quickfix list: in comments of any language (not in a string, nor a
    # name with TODO in it), who a TODO(name) names, the build folder and
    # node_modules left out (grep -r here: no repository).
    w = fresh(t)
    t.write("work/src/main.cpp", "int x; // TODO(ada): split this\nconst char* s = \"TODO in a string\";\nint TODO_LIST = 0;\n/* FIXME: leaks */\n")
    t.write("work/src/tool.py", "# HACK: until numpy 2\nprint('XXX')\n")
    t.write("work/build/gen.cpp", "// TODO generated\n")
    t.write("work/node_modules/x/index.js", "// FIXME theirs\n")
    t.init(INIT)
    got = last(t.once("workdir:%s;frame;command:Show the TODOs;settle;frame;qfdump" % w, w + "/README.md", size="1400x800"))
    t.check("listed: each in a comment, in its file's order", got.split(" : ")[0], "quickfix [TODOs: 3 (1 TODO, 1 FIXME, 1 HACK)] 3 at 0")
    t.check("where they are", sorted(got.split(" : ")[1].split(" ")), ["main.cpp:1", "main.cpp:4", "tool.py:1"])
    # What search.ignore leaves out of a search is left out here too.
    t.init(INIT + "blit.opt.search.ignore = {\"# theirs\", \"*.py\"}\n")
    got = last(t.once("workdir:%s;frame;command:Show the TODOs;settle;frame;qfdump" % w, w + "/README.md", size="1400x800"))
    t.check("without what search.ignore leaves out", got.split(" : ")[0], "quickfix [TODOs: 2 (1 TODO, 1 FIXME)] 2 at 0")
    t.init(INIT)
    # A search that could not look, or not everywhere, is not "none": said, with why.
    t.write("bin/grep", "#!/bin/sh\n[ \"$FAKE_GREP\" = some ] && echo './src/tool.py:1:# HACK: until numpy 2'\necho 'grep: src/deep: Permission denied' >&2\nexit 2\n", 0o755)
    out = lambda how: t.once("workdir:%s;frame;command:Show the TODOs;settle;frame;qfdump" % w, w + "/README.md", size="1400x800", env={"PATH": t.path("bin") + ":" + os.environ["PATH"], "FAKE_GREP": how})
    t.check("could not look: said, and why", any("The TODOs could not be looked for: grep: src/deep: Permission denied" in l for l in out("none")), True)
    got = out("some")
    t.check("not everywhere: what was found, and that", (any("quickfix [TODOs: 1 (1 HACK)]" in l for l in got), any("Not every file could be looked through for TODOs: grep: src/deep: Permission denied" in l for l in got)), (True, True))

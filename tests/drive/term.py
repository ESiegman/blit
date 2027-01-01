"""Terminals, through the real key and text events: a shell here and one on
"another machine" (tests/fake-ssh.sh, which runs it here), its screen, its
size, keys, the alternate screen, copying and pasting (a scripted run's
own clipboard, never the system's), and the tab going when the shell ends.
"""

import base64
import filecmp
import json
import os
import re
import shutil
import subprocess
import sys
import time

import drive

# The terminal's first line: its key back to the file, in the Mac's symbols there.
DOCK = "\u2303` back to the file" if sys.platform == "darwin" else "Ctrl+` back to the file"


def setup(t):
    """work/ (the folder worked in), there/proj (the other machine's), the shell and its prompt."""
    os.makedirs(t.path("work"), exist_ok=True)
    os.makedirs(t.path("there/proj"), exist_ok=True)
    t.env["BLIT_SSH"] = os.path.join(t.here, "fake-ssh.sh")
    t.env["BLIT_FAKE_HOME"] = t.path("there")
    # The same shell everywhere, with a prompt that is the same too: sh, or
    # on a Mac dash (its sh, bash 3.2, now and then says "child setpgid
    # (N to N): Operation not permitted" on the screen as its first command
    # starts, on a busy machine: in a pseudo-terminal of Python's own too).
    t.env["BLIT_TERM_SHELL"] = "exec env PS1='$ ' %s -i" % ("/bin/dash" if t.mac else "/bin/sh")
    # (Where sh is bash, as on Arch, it is the shell dash is: no bracketed
    # paste, which bash 5.1 and later ask for, so that a paste of lines is
    # asked about as in a shell that has not asked for it.)
    t.env["INPUTRC"] = t.write("inputrc", "set enable-bracketed-paste off\n")
    # The editor's keys in a terminal: Cmd's on a Mac; elsewhere Ctrl alone is
    # the program's, and copying, pasting and closing are Ctrl+Shift+C and V and
    # Ctrl+F4 (README.md, "Keys without Cmd").
    if t.mac:
        return {"copy": "cmd+c", "paste": "cmd+v", "close": "cmd+W"}
    return {"copy": "ctrl+shift+c", "paste": "ctrl+shift+v", "close": "ctrl+F4"}


def lines(t, script, size="1200x600", work=True, env=None):
    """Every line a run printed, the test's folder written @ (work: in work/)."""
    pre = "workdir:%s;" % t.path("work") if work else ""
    return [l.replace(t.dir, "@") for l in t.once(pre + script, size=size, env=env)]


def origin(t, script="term;frame;termwait:$;frame", size="1200x600", env=None):
    """Where the split in front starts, in window points: the frame's toolbar
    and strip come before it, so a test's points are counted from here."""
    sp = drive.Layout(lines(t, script + ";layoutdump", size=size, env=env)).splits[0]
    return sp.x0, sp.y0


def pts(o, script):
    """The script's click, drag and mouse points moved by the origin o."""
    return re.sub(r"\b(click|drag|mouse):(\d+),(\d+)", lambda m: "%s:%d,%d" % (m.group(1), int(m.group(2)) + o[0], int(m.group(3)) + o[1]), script)


def pixels(o, script):
    """The script's pixel points moved by the origin o (two pixels a point,
    offscreen), and a function that says them as they were written."""
    moved = re.sub(r"\bpixel:(\d+),(\d+)", lambda m: "pixel:%d,%d" % (int(m.group(1)) + 2 * o[0], int(m.group(2)) + 2 * o[1]), script)
    back = lambda l: re.sub(r"^pixel (\d+),(\d+)", lambda m: "pixel %d,%d" % (int(m.group(1)) - 2 * o[0], int(m.group(2)) - 2 * o[1]), l)
    return moved, back


def run(t, script):
    """The last line it printed (the folders made here written @)."""
    out = lines(t, script)
    return out[-1] if out else ""


def fifo(t, rel):
    """A named pipe in the test's folder: a program that reads it waits for the test."""
    p = t.path(rel)
    os.mkfifo(p)
    return p


def let_go(path):
    """A line into the named pipe: what reads it goes on."""
    with open(path, "w") as f:
        f.write("go\n")


def test_a_shell(t):
    k = setup(t)
    # (The tab is 15 rows of 74 columns at this size: its first frame tells the shell.)
    # (What is waited for is what the shell prints, not what is typed: hel''lo, then hello.)
    t.check("a shell in the folder being worked in: what it is told, it does", run(t, "term;frame;termwait:$;text:echo hel''lo;key:Return;termwait:hello;termlast:$;termdump"), "$ echo hel''lo|hello|$ @2,2 15x74")
    t.check(
        "it runs in the working folder, and knows the tab's size",
        run(t, "term;frame;termwait:$;text:basename $PWD;key:Return;termwait:work;termlast:$;text:stty size;key:Return;termwait:15 74;termlast:$;termdump"),
        "$ basename $PWD|work|$ stty size|15 74|$ @4,2 15x74",
    )
    got = run(t, "term;frame;termwait:$;text:sleep 30;key:Return;termfront:sleep 30;key:ctrl+c;termlast:$;text:echo after-$((1+1));key:Return;termwait:after-2;termlast:$;termdump")
    if "after-2|$ @" in got:
        got = "interrupted"
    t.check("Ctrl+C stops what runs", got, "interrupted")
    # A command chosen in Command search is the editor's, not a key for the
    # program (where Ctrl is the editor's key, its Ctrl+C and Ctrl+W are the
    # program's own): "Copy" stops nothing, "Close the tab" closes the tab.
    # (What runs reads a named pipe, let go once Copy has been chosen: it is
    # still running then.)
    go = fifo(t, "work/go")
    b = t.blit(size="1200x600")
    b("workdir:%s;term;frame;termwait:$;text:head -1 go >/dev/null && echo done-$((1+1));key:Return;termfront:head;command:Copy" % t.path("work"))
    let_go(go)
    got = b.last("termwait:done-2;termlast:$;termdump")
    if "|done-2|$ @" in got:
        got = "not interrupted"
    t.check("Copy from Command search: not the program's Ctrl+C", got, "not interrupted")
    t.check("Close the tab from Command search: closed", run(t, "term;frame;termwait:$;command:Close the tab;tabsdump"), "untitled")
    # (The prompt after what printf printed waited for too, on its row: the
    # screen is read with it.)
    t.check("the alternate screen (the cursor on the row it was on)", run(t, r"term;frame;termwait:$;text:printf '\033[?1049h\033[2J%s%s' FULL SCREEN;key:Return;termwait:FULLSCREEN;termlast:FULLSCREEN$;termdump"), "FULLSCREEN$ @1,12 15x74")
    got = run(t, r"term;frame;termwait:$;text:printf '\033[?1049h\033[2J%s%s' FULL SCREEN;key:Return;termwait:FULLSCREEN;text:printf '\033[?1049l%s%s' BA CK;key:Return;termwait:BACK;termlast:BACK$;termdump")
    if "FULL SCREEN|BACK$ " in got:
        got = "the shell's screen as it was"
    t.check("and back from it", got, "the shell's screen as it was")
    t.check(
        "a word chosen with a double click, copied, and pasted after the prompt",
        run(t, pts(origin(t), "term;frame;termwait:$;text:echo copy-m''e;key:Return;termwait:copy-me;termlast:$;click:24,52,2;release;key:%s;key:%s;termwait:$ copy-me;termdump" % (k["copy"], k["paste"]))),
        "$ echo copy-m''e|copy-me|$ copy-me @2,9 15x74",
    )
    t.check("the shell ends: its tab goes", run(t, "term;frame;termwait:$;text:exit;key:Return;termend;frame;dump"), ">[untitled*]")


def alllines(t, script):
    """Every line a run printed joined by " ;; ", the screen's rows of a termdump left out."""
    return " ;; ".join(re.sub(r"^.* @([0-9]*,[0-9]* [0-9]*x[0-9]*)", r"@\1", l) for l in lines(t, script))


def test_finding_in_a_terminal(t):
    # Cmd+F (and the command) in a terminal: the box that finds in a file, over
    # the lines the terminal keeps (its history and its screen). The match
    # nearest the bottom of the view is chosen first, of all of them counted;
    # Up and Down go through them, the view going back to show the one chosen,
    # each match lit in it (termdump: "lit" row:columns, the chosen *). What is
    # typed in the box never reaches the program, and Esc shuts it, the view
    # back on the screen.
    # (Elsewhere Ctrl+F and Ctrl+Alt+F are the program's: the commands, then.)
    setup(t)
    find, replace = ("key:cmd+F", "key:cmd+alt+F") if t.mac else ("command:Find in this file", "command:Replace in this file")
    forty = "term;frame;termwait:$;text:seq 1 40 | sed s/^/n/;key:Return;termwait:n40;termlast:$"
    t.check(
        "Cmd+F in a terminal: the newest match chosen, all those kept counted, the view gone back to it",
        alllines(t, "%s;%s;text:n1;finddump;termdump" % (forty, find)),
        "file [n1] 11 of 11 at 87-89 ;; @14,2 15x74 back 15 lit 0:0-2 lit 1:0-2 lit 2:0-2 lit 3:0-2 lit 4:0-2 lit 5:0-2 lit 6:0-2 lit 7:0-2*",
    )
    t.check(
        "Up and Down: the one before and the next (round from the last to the first), the view following",
        alllines(t, "%s;%s;text:n1;key:Up;finddump;termdump;key:Down;key:Down;finddump;termdump" % (forty, find)),
        "file [n1] 10 of 11 at 83-85 ;; @14,2 15x74 back 15 lit 0:0-2 lit 1:0-2 lit 2:0-2 lit 3:0-2 lit 4:0-2 lit 5:0-2 lit 6:0-2* lit 7:0-2 ;; file [n1] 1 of 11 at 24-26 ;; @14,2 15x74 back 27 lit 1:0-2* lit 10:0-2 lit 11:0-2 lit 12:0-2 lit 13:0-2 lit 14:0-2",
    )
    t.check(
        "the case as the editor's Find has it: either, as typed with a capital, exactly with Option+C",
        alllines(t, "term;frame;termwait:$;text:echo Ab''c ab''c;key:Return;termwait:Abc;%s;text:abc;finddump;key:alt+C;finddump;key:alt+C;key:Escape;%s;text:Abc;finddump" % (find, find)),
        "file [abc] 2 of 2 at 23-26 ;; file [abc] Aa 1 of 1 at 23-26 ;; file [Abc] 1 of 1 at 19-22",
    )
    t.check(
        "what is typed in the box never reaches the shell",
        run(t, "term;frame;termwait:$;%s;text:zz;key:BackSpace;key:Return;text:q;key:Up;key:Escape;text:echo do''ne;key:Return;termwait:done;termlast:$;termdump" % find),
        "$ echo do''ne|done|$ @2,2 15x74",
    )
    t.check("Esc: the box shut, the view back on the screen, nothing lit", alllines(t, "%s;%s;text:n1;key:Escape;finddump;termdump" % (forty, find)), "closed ;; @14,2 15x74")
    t.check(
        "with modes or without, and from Replace too: the box (nothing replaced in a terminal)",
        alllines(t, "%s;%s;finddump;key:Escape;%s;finddump;key:Escape;lua:blit.opt.editor.modal = false;%s;finddump" % (forty, find, replace, find)),
        "file [] ;; file [] ;; file []",
    )
    t.check(
        "a line the view wraps is found whole, lit on both its rows",
        alllines(t, "term;frame;termwait:$;text:printf '%%070d' 0 && echo wrapme;key:Return;termwait:wrapme;termlast:$;%s;text:rapme;finddump;termdump" % find),
        "file [rapme] 2 of 2 at 105-110 ;; @3,2 15x74 lit 0:28-33 lit 1:71-74* lit 2:0-2*",
    )


def test_the_terminals_lines_as_text(t):
    # "Open the terminal's lines as text": a tab of them as they are now, named
    # after the terminal, for reading: Vim's keys move, search and yank in it,
    # and it refuses changes as any tab for reading does (without modes, what is
    # typed goes nowhere).
    # (The prompt after three waited for, as the last row: the lines are taken
    # as they are, and the shell may not have printed it yet when three shows.)
    setup(t)
    three = r"term;frame;termwait:$;text:printf 'one\ntwo\nthree\n';key:Return;termwait:three;termlast:$;command:Open the terminal's lines as text"
    out = t.once("workdir:%s;lua:blit.opt.editor.modal = true;%s;dump;lsptext" % (t.path("work"), three), size="1200x600")
    t.check("the terminal's lines as a tab of text, beside it", "".join(l + "#" for l in out[-2:]), r">[untitled Terminal Terminal (lines)*]#$ printf 'one\ntwo\nthree\n' / one / two / three / $#")
    out = t.once("workdir:%s;lua:blit.opt.editor.modal = true;%s;text:/^tw;key:Return;text:yy;vimdump;text:dd;text:x;text:p;vimdump;lsptext" % (t.path("work"), three), size="1200x600")
    t.check(
        "Vim's keys in it; its text refuses changes",
        "".join(l + "#" for l in out[-3:]),
        r"NORMAL |  | 3:1 | two#NORMAL | E21: Cannot make changes, 'modifiable' is off | 3:1 | two#$ printf 'one\ntwo\nthree\n' / one / two / three / $#",
    )
    out = t.once("workdir:%s;lua:blit.opt.editor.modal = false;%s;text:xyz;key:Return;key:BackSpace;lsptext" % (t.path("work"), three), size="1200x600")
    t.check("and without modes", out[-1] if out else "", r"$ printf 'one\ntwo\nthree\n' / one / two / three / $")
    got = run(t, "term;frame;termwait:$;text:exit 3;key:Return;termend;frame;termdump")
    if "[exited with code 3]" in got and got.endswith(" ended 3"):
        got = "ended 3, tab kept"
    t.check("a shell that ends badly: the tab stays and says so", got, "ended 3, tab kept")
    t.check("with Vim's keys on, keys typed go to the shell", run(t, "lua:blit.opt.editor.modal = true;term;frame;termwait:$;text:dd;text:i;text::wq;termwait:ddi:wq;termdump"), "$ ddi:wq @0,8 15x74")


def test_a_sanitizers_report_as_problems(t):
    # A sanitizer's report a program printed in a shell: offered ("Read it as
    # problems"), and read into the Problems tab, at the first frame in the
    # project's files.
    setup(t)
    work = t.path("work")
    with open(os.path.join(work, "ring.c"), "w") as f:
        f.write("int main(void) {\n  return 0;\n}\n")
    with open(os.path.join(work, "report.sh"), "w") as f:
        f.write("printf '==9==ERROR: AddressSanitizer: heap-buffer-overflow on address 0x1 at pc 0x1 bp 0x2 sp 0x3\\nWRITE of size 8 at 0x1 thread T0\\n'\n"
                "printf '    #0 0x1 in main %s/ring.c:2\\n'\n" % work +
                "printf 'SUMMARY: AddressSanitizer: heap-buffer-overflow %s/ring.c:2 in main\\n'\n" % work)
    out = lines(t, "term;frame;termwait:$;text:sh report.sh;key:Return;termwait:SUMMARY;termlast:$;frame;messagewait:sanitizer;command:Read the terminal's report as problems;messagewait:(terminal);problemsdump")
    t.check("a sanitizer's report in a shell: offered, and read as problems", any("ring.c" in l and "AddressSanitizer: heap-buffer-overflow" in l for l in out), True)


def test_the_mouse(t):
    # The mouse, for a program that asks for it (cat -v shows what it is told):
    # presses, drags and releases, and the wheel, as SGR says them (1002, 1006),
    # and as X10 does (1000: no moves).
    # (cat started once stty has changed the terminal, as its "ready" says.)
    setup(t)
    # (What cat shows waited for whole: the last report to its last byte.)
    mouse = "stty -icanon -echo && echo rea''dy && cat -v;key:Return;termwait:ready"
    o = origin(t)
    t.check(
        "the mouse told as SGR: a press, two drags, the release, the wheel up and down",
        run(t, pts(o, r"term;frame;termwait:$;text:printf '\033[?1002h\033[?1006h' && %s;click:100,100;drag:150,100;drag:200,130;release;mouse:300,150;wheel:1;wheel:-1;termwait:^[[<65;38;9M;termdump" % mouse)),
        r"$ printf '\033[?1002h\033[?1006h' && stty -icanon -echo && echo rea''dy &&| cat -v|ready|^[[<0;13;5M^[[<32;19;5M^[[<32;25;7M^[[<0;25;7m^[[<64;38;9M^[[<65;38;9M @3,70 15x74",
    )
    t.check(
        "and as X10: a press and a release",
        run(t, pts(o, r"term;frame;termwait:$;text:printf '\033[?1000h' && %s;click:100,100;drag:150,100;release;termwait:^[[M#3%%;termdump" % mouse)),
        r"$ printf '\033[?1000h' && stty -icanon -echo && echo rea''dy && cat -v|ready|^[[M -%^[[M#3% @2,14 15x74",
    )


def test_reading_while_it_prints(t):
    # Output that comes while its history is read, or text in it is
    # selected: both stay on their lines. What is copied is the lines as the
    # program wrote them: one the width wrapped is one line, and a drag to
    # the left has the cell it started on.
    k = setup(t)
    fill = "term;frame;termwait:$;text:%s;key:Return;termwait:row 40;termlast:$;"
    t.write("work/more.sh", "i=1; while [ $i -le 40 ]; do echo row $i; i=$((i + 1)); done\n(while [ ! -f go ]; do sleep 0.05; done; echo new 1; echo new 2; echo new 3) &\n")
    go = "lua:io.open('%s', 'w'):close();termwait:new 3;frame;" % t.path("work/go")
    rows = lambda l: [r for r in l.split("|") if r.startswith("row")]
    got = lines(t, fill % "sh more.sh" + "mouse:300,300;wheel:3;frame;termrowsdump;termdump;" + go + "termrowsdump;termdump")
    t.check("scrolled back: the same rows after three more lines", (len(rows(got[-4])) > 5, rows(got[-2])), (True, rows(got[-4])))
    back = [int(re.search(r" back (\d+)", l).group(1)) for l in (got[-3], got[-1])]
    t.check("three lines further from the end", back[1] - back[0], 3)
    os.remove(t.path("work/go"))
    o = origin(t)
    # (Its columns and rows in points: found from where a program is told the mouse is.)
    at = lambda col, row: "%d,%d" % ((col * 100) // 12 + 4, (row * 100) // 4 - 12)
    copy = "key:%s;text:cat -v <<E;key:Return;termwait:>;key:%s;termlast:>;termtext" % (k["copy"], k["paste"])
    sel = "termmarks"
    got = lines(t, pts(o, fill % "sh more.sh" + "click:%s;drag:%s;release;%s;" % (at(0, 5), at(5, 5), sel) + go + sel))
    where = [int(re.search(r"selected (-?\d+)-", l).group(1)) for l in got[-2:]]
    t.check("a selection goes up with its line", where[1] - where[0], -3)


def test_what_is_copied(t):
    k = setup(t)
    word = "".join(chr(97 + i % 26) for i in range(100))
    say = "term;frame;termwait:$;text:printf '\\033[2J\\033[H%s\\nend\\n';key:Return;termwait:end;termlast:$;" % word
    put = ";text:cat > out;key:Return;key:%s;key:Return;key:ctrl+d;text:echo do''ne;key:Return;termwait:done" % k["paste"]
    paste = "lua:blit.opt.terminal.paste_confirm = false;"
    out = lambda: open(t.path("work/out")).read().split("\n")[0]
    # (All of the wrapped line, with copy mode's keys: its first row to its second's end.)
    run(t, paste + say + "key:ctrl+\\;key:ctrl+n;text:g;text:g;text:v;text:j;text:$;text:y;text:i" + put)
    t.check("a line the width wrapped: copied as one", out(), word)
    o = origin(t)
    run(t, pts(o, paste + say + "click:100,40;drag:40,40;release;key:%s" % k["copy"] + put))
    left = out()
    run(t, pts(o, paste + say + "click:40,40;drag:100,40;release;key:%s" % k["copy"] + put))
    t.check("dragged to the left: the same cells as to the right", (left, len(left) > 3), (out(), True))
    # Lines that end in CR LF, pasted: one Return each.
    t.write("work/crlf.sh", "printf '\\033]52;c;%s\\007'\n" % base64.b64encode(b"one\r\ntwo\rthree\nfour").decode())
    raw = "text:stty -icanon -icrnl -echo && echo rea''dy && cat -v;key:Return;termwait:ready;"
    got = run(t, paste + "term;frame;termwait:$;" + "text:sh crlf.sh;key:Return;termlast:$;" + raw + "key:%s;termwait:four;termdump" % k["paste"])
    t.check("CR LF pasted is one Return", got.split("ready|")[1].split(" @")[0], "one^Mtwo^Mthree^Mfour")


def test_every_key(t):
    # The keyboard protocol, for a program that asks for it (cat -v shows what
    # it is told). (Each run waits for its last key's report, then reads the row.)
    setup(t)

    def told(flags, keys, last, where="workdir:%s;" % t.path("work"), after=""):
        # (One program to the end, not the shell and then cat: a key told in
        # between is the shell's, as after a crash.)
        ask = r"""sh -c 'printf "\033[>%du" && stty -icanon -echo -isig && echo rea""dy && exec cat -v';key:Return;termwait:ready;""" % flags
        out = run(t, where + "term;frame;termwait:$;text:" + ask + keys + ";termwait:" + last + ";termdump" + after)
        return out[out.index("|ready|") + 7 :].split(" @")[0]

    ctrl_i = "key:ctrl+I;key:Tab;key:Escape"
    t.check("Ctrl+I told from Tab, and Esc from a sequence", told(1, ctrl_i, "[27u"), "^[[105;5u       ^[[27u")
    t.check("on another machine too", told(1, ctrl_i, "[27u", "workdir:ssh://box%s/proj;" % t.path("there")), "^[[105;5u       ^[[27u")
    t.check("asked for nothing, as ever", told(0, "key:ctrl+A;key:Up;key:Escape;key:x;text:x", "[x"), "^A^[[A^[x")
    t.check(
        "a key held and let go of, and one whose press was not told",
        told(3, "key:Up;keyrepeat:Up;keyup:Up;keyup:Down;key:a;text:a;keyup:a;key:ctrl+B;keyup:B;key:Escape", "[27u"),
        "^[[A^[[1;1:2A^[[1;1:3Aa^[[98;5u^[[98;1:3u^[[27u",
    )
    t.check(
        "every key, with its text; a dead key's accent only as the letter it makes",
        told(27, "key:shift+A;text:A;keyup:shift+A;key:U+00B4;keyup:U+00B4;key:e;text:\u00e9;key:Left Shift;text:\u65e5;key:Return", "[13u"),
        "^[[97;2;65u^[[97;2:3u^[[101;;233u^[[57441;2u^[[0;;26085u^[[13u",
    )
    t.check("another layout's key, and the one in its place on a US keyboard", told(5, "key:ctrl+U+0441@c;key:ctrl+Z;key:Escape", "[27u"), "^[[99;5u^[[122;5u^[[27u")
    # (Ctrl+Shift is the editor's off a Mac, Cmd on one: but for a chord no command has.)
    spare = ("gui+shift+F9", "^[[20;10~") if t.mac else ("ctrl+shift+F9", "^[[20;6~")
    t.check("a chord of the editor's that no command has", told(1, "key:%s;key:Escape" % spare[0], "[27u"), spare[1] + "^[[27u")


def test_a_crash_leaves_the_old_keys(t):
    # A program that asked for keys told apart and was killed: the shell's keys
    # are the old ones again (this shell marks nothing: seen by who is in front).
    setup(t)
    out = run(
        t,
        r'''term;frame;termwait:$;text:sh -c 'printf "\033[>1u" && echo arm""ed && read x && kill -9 $$';key:Return;termwait:armed;key:Return;termwait:illed;termlast:$;'''
        r"text:stty -icanon -echo && echo rea''dy && cat -v;key:Return;termwait:ready;key:Escape;key:ctrl+A;termwait:^A;termdump",
    )
    t.check("the old keys after a crash", out[out.index("|ready|") + 7 :].split(" @")[0], "^[^A")


def test_keys_broadcast(t):
    # Typed into two terminals, one whose program asked for keys told apart:
    # each is told as its own asked.
    setup(t)
    on = "command:Broadcast typing to this terminal (on or off)"
    cat = "stty -icanon -echo && echo rea''dy && cat -v;key:Return;termwait:ready;"
    asks = r"""sh -c 'printf "\033[>1u" && stty -icanon -echo && echo rea""dy && exec cat -v';key:Return;termwait:ready;"""  # (one program to the end: test_every_key)
    out = "\n".join(lines(t, "term;frame;termwait:$;text:" + cat + on + ";term;frame;termwait:$;text:" + asks + on + ";key:ctrl+A;key:x;text:x;termwait:ux;termdump;command:Go to the previous tab;frame;termwait:x;termdump"))
    t.check("each as its program asked", re.findall(r"ready\|(\S+)", out), ["^[[97;5ux", "^Ax"])


def test_a_new_width(t):
    # A new width wraps the lines again: a line of 60 is two rows in a split
    # half as wide, and one again when the tab is back where it was.
    setup(t)
    # (The prompt after the line waited for too: the screen is read with it.)
    sixty = r"term;frame;termwait:$;text:printf '%060d\n' 7;key:Return;termwait:0007;termlast:$;key:cmd+alt+shift+Right;frame;termdump"
    t.check("lines wrapped again when the width changes", re.sub("0+", "0", run(t, sixty + ";key:cmd+alt+shift+Left;frame;termdump")), r"$ printf '%060d\n' 7|07|$ @2,2 15x74")
    t.check("(and in the narrower split)", re.sub("0+", "0", run(t, sixty)), r"$ printf '%060d\n' 7|0|07|$ @3,2 15x36")


def test_a_closed_tabs_shell_ends_itself(t):
    # Its tab closed, a shell is hung up on and has a moment before it is
    # killed: it writes its history then.
    setup(t)
    t.write("work/ends.sh", "trap 'echo kept >kept.txt; exit' HUP\necho up\nwhile :; do sleep 0.01; done\n")
    run(t, "term;frame;termwait:$;text:exec sh ends.sh;key:Return;termwait:up;command:Close the tab;frame")
    t.check("it did what it does then", os.path.exists(t.path("work/kept.txt")), True)


def test_the_size_in_pixels(t):
    # A new terminal's program is told its size in pixels too, before any
    # resize (kitty's icat asks, and will not draw without it).
    setup(t)
    t.write("work/px.py", "import fcntl, struct, termios\nr, c, x, y = struct.unpack('HHHH', fcntl.ioctl(0, termios.TIOCGWINSZ, bytes(8)))\nprint('pixels', 'yes' if x >= c and y >= r > 0 else 'no')\n")
    t.check("in pixels from the start", run(t, "term;frame;termwait:$;text:python3 px.py;key:Return;termwait:pixels;termlast:$;frame;termdump").split("|")[1], "pixels yes")


def runall(t, script):
    """Every line a run printed joined by " ;; ", a pixel's colour said as red
    or not (its point counted from the split's corner)."""
    script, back = pixels(origin(t), script)
    out = []
    for l in map(back, lines(t, script)):
        l = re.sub(r": 255 0 0$", ": red", l)
        out.append(re.sub(r"^(pixel [0-9,]*): [0-9]* [0-9]* [0-9]*$", r"\1: not red", l))
    return " ;; ".join(out)


def test_pictures(t):
    # Pictures: sixel's (a red block 40 pixels by 12), and kitty's (two pixels
    # filling the four cells it asks for), where the cursor was, drawn over the
    # terminal; they go up with the text, and come back into view with it.
    setup(t)
    t.write("work/red.six", "\x1bPq#1;2;100;0;0#1!40~-!40~\x1b\\")
    t.write("work/kit.txt", "\x1b_Ga=T,f=24,s=2,v=1,i=5,c=4,r=1,q=2;/wAAAP8A\x1b\\")
    pics = "term;frame;termwait:$;text:cat red.six && cat kit.txt && echo do''ne;key:Return;termwait:done;termlast:$;frame"
    t.check(
        "pictures in the terminal, sixel's and kitty's",
        runall(t, pics + ";termdump;pixel:20,90;pixel:60,90"),
        "$ cat red.six && cat kit.txt && echo do''ne|    done|$ @3,2 15x74 picture 40x12@1,0 picture 2x1@2,0 ;; pixel 20,90: red ;; pixel 60,90: not red",
    )
    t.check(
        "they scroll with the text",
        runall(t, pics + ";text:seq 1 20 && echo fin''ished;key:Return;termwait:finished;termlast:$;frame;termdump;pixel:20,90;key:shift+PageUp;frame;pixel:20,90"),
        "8|9|10|11|12|13|14|15|16|17|18|19|20|finished|$ @14,2 15x74 picture 40x12@-10,0 picture 2x1@-9,0 ;; pixel 20,90: not red ;; pixel 20,90: red",
    )
    # (A PNG, in parts of 4096 bytes, as kitty's protocol has them sent: blit's own icon, 1024 pixels square, in eight columns.)
    with open(os.path.join(t.here, "..", "res", "blit.png"), "rb") as f:
        b64 = base64.b64encode(f.read()).decode()
    parts = [b64[i : i + 4096] for i in range(0, len(b64), 4096)]
    t.write("work/png.txt", "".join("\x1b_G%sm=%d;%s\x1b\\" % ("a=T,f=100,i=9,q=2,c=8," if i == 0 else "", 1 if i < len(parts) - 1 else 0, p) for i, p in enumerate(parts)))
    info = subprocess.run([t.binary, "--offscreen", "800x600", "--info"], env=t.env, cwd=t.dir, capture_output=True, text=True).stdout
    if any(l.startswith("pictures    none") for l in info.split("\n")):
        print("a PNG sent in parts: skipped, blit reads no pictures on this system yet")
    else:
        t.check("a PNG sent in parts", runall(t, "term;frame;termwait:$;text:cat png.txt && echo do''ne;key:Return;termwait:done;termlast:$;frame;termdump"), "$ cat png.txt && echo do''ne|        done|$ @5,2 15x74 picture 1024x1024@1,0")


def test_the_terminals_split(t):
    # Ctrl+`: the terminals' split along the bottom (the build's output's too).
    # (key:space before typing: a window sends a key before its text, and the
    # text Ctrl+` itself might bring is dropped until then. The program says
    # "running" once it runs, in the terminal's foreground; what is typed says
    # run''ning.)
    k = setup(t)
    open_ = "key:ctrl+`;frame;termwait:$;key:space"
    busy = "sh -c 'echo run''ning && exec sleep 30'"
    t.check("Ctrl+`: a terminal in a split below the text, with the keyboard", run(t, open_ + ";dump"), "V([untitled*] / >[Terminal*])0.70")
    t.check("the hint once, above the shell's first line", run(t, open_ + ";termdump"), DOCK + "|$ @1,2 3x74")
    t.check("again: the keyboard back to the text, and the split out of the way", run(t, open_ + ";key:ctrl+`;frame;dump"), ">[untitled*]")
    t.check("and again: the split back as it was", run(t, open_ + ";key:ctrl+`;frame;key:ctrl+`;frame;dump"), "V([untitled*] / >[Terminal*])0.70")
    t.check("with the same terminal, its shell still there", run(t, open_ + ";text:echo hel''lo;key:Return;termwait:hello;termlast:$;key:ctrl+`;frame;key:ctrl+`;frame;termdump"), "$ echo hel''lo|hello|$ @2,2 3x74")
    t.check("on show with the keyboard in the text: Ctrl+` gives the terminal the keyboard", run(t, open_ + ";click:300,100;release;frame;key:ctrl+`;frame;dump"), "V([untitled*] / >[Terminal*])0.70")
    t.check("Ctrl+Shift+`: another terminal there", run(t, open_ + ";key:ctrl+shift+`;frame;termwait:$;dump"), "V([untitled*] / >[Terminal Terminal*])0.70")
    # (The shell exits once the split is hidden: it reads a named pipe, let go then.)
    go = fifo(t, "work/go")
    b = t.blit(size="1200x600")
    b("workdir:%s;%s;text:head -1 go >/dev/null && exit;key:Return;key:ctrl+`;frame" % (t.path("work"), open_))
    let_go(go)
    t.check("a shell that exits while hidden goes; Ctrl+` then opens a new one", b.last("termend;termdump;key:ctrl+`;frame;termwait:$;dump"), "V([untitled*] / >[Terminal*])0.70")
    t.check("closing a terminal with only its shell: nothing asked", run(t, open_ + ";key:%s;asked" % k["close"]), "nothing asked")
    # (The shell execs sleep just after it prints "running": the question names the program in front.)
    t.check("closing one whose program still runs: asked first", run(t, open_ + ";text:%s;key:Return;termwait:running;termfront:sleep 30;key:%s;asked" % (busy, k["close"])), "'sleep 30' is still running in this terminal. Close it?")
    t.check(
        "quitting: the programs still running counted, hidden ones too",
        run(t, open_ + ";text:%s;key:Return;termwait:running;key:ctrl+shift+`;frame;termwait:$;key:space;text:%s;key:Return;termwait:running;key:ctrl+`;key:cmd+Q;asked" % (busy, busy)),
        "2 programs are still running in terminals. Quit and end them?",
    )
    t.check("and after the files to save", run(t, "key:Escape;text:i;text:x;%s;text:%s;key:Return;termwait:running;key:ctrl+`;key:cmd+Q;asked" % (open_, busy)), "Save the changes to a new file before quitting? 1 program is still running in a terminal.")
    # (With no working folder chosen, the terminal's folder is found from the file in front, not from the new split.)
    t.write("work/a.txt", "x\n")
    out = lines(t, "open:%s;%s;text:basename $PWD;key:Return;termwait:work;termlast:$;dump;termdump" % (t.path("work/a.txt"), open_), work=False)
    t.check("no working folder: Ctrl+` in the file's folder", "".join(l + " " for l in out[-2:]), "V([a.txt*] / >[Terminal*])0.70 $ basename $PWD|work|$ @2,2 3x74 ")
    t.write("mk/Makefile", "all:\n\t@echo built\n")
    t.check("the build's output and the terminal share the split", run(t, "workdir:%s;buildrun;buildwait;key:ctrl+`;frame;termwait:$;dump" % t.path("mk")), "V([untitled*] / >[make Terminal*])0.70")
    t.check("a build brings the hidden split back, the keyboard staying in the text", run(t, "workdir:%s;%s;key:ctrl+`;frame;buildrun;buildwait;dump" % (t.path("mk"), open_)), "V(>[untitled*] / [Terminal make*])0.70")


def test_a_name_of_its_own(t):
    # "Rename the terminal…": the name stays though the program says another
    # title (OSC 2), and an empty one shows the program's again.
    setup(t)
    t.write("work/say", "printf '\\033]2;%s\\007%s\\n' \"$1\" \"$2\"\n")
    say = lambda name, done: "text:sh say %s ''%s'';key:Return;termwait:%s;frame" % (name, "''".join(done), done)  # (what is typed is not what is waited for)
    rename = "command:Rename the terminal…;key:ctrl+U;%skey:Return;frame"
    open_ = "term;frame;termwait:$;key:space;"
    t.check("the program's title", run(t, open_ + say("server", "one") + ";dump"), ">[untitled server*]")
    t.check("a name given, and the program's next title not shown", run(t, open_ + say("server", "one") + ";" + rename % "text:web app;" + ";" + say("worker", "two") + ";dump"), ">[untitled web app*]")
    t.check("an empty name: what the program says now", run(t, open_ + rename % "text:web app;" + ";" + say("worker", "two") + ";" + rename % "" + ";dump"), ">[untitled worker*]")


def test_on_another_machine(t):
    # On another machine: the connection is made by the terminal itself.
    setup(t)
    T = t.path("there")
    t.check(
        "a terminal on another machine, in the folder there, at home there",
        run(t, "workdir:ssh://box%s/proj;term;frame;termwait:$;text:echo $(basename $PWD)-$(basename $HOME);key:Return;termwait:proj-;termlast:$;termdump" % T),
        "$ echo $(basename $PWD)-$(basename $HOME)|proj-there|$ @2,2 15x74",
    )
    t.check("and it knows the tab's size too", run(t, "workdir:ssh://box%s/proj;term;frame;termwait:$;text:stty size;key:Return;termwait:15 74;termlast:$;termdump" % T), "$ stty size|15 74|$ @2,2 15x74")


def test_addresses_printed(t):
    # The addresses a server prints (a notebook's token URL, "listening on
    # port N"): on another machine offered on the bottom line, to be reached
    # from here; here, a plain one opened with Cmd+click.
    setup(t)
    T = t.path("there")
    got = [l[len("blit: "):] if l.startswith("blit: ") else l for l in t.once(
        "portsprinted:    http://0.0.0.0:8888/lab?token=ab12cd.;"
        "portsprinted:[I 10:00] Jupyter Server is running at http://127.0.0.1:8889/tree?token=x (http://localhost:8889/tree?token=x);"
        "portsprinted:Listening on port 5000, pid 7;portsprinted:Serving on port: 4000;portsprinted:my.localhost:80 10.0.0.0:22 host:99999;"
        "portsprinted:INFO:     Uvicorn running on http://[::1]:8000 (Press CTRL+C to quit)", size="900x600")]
    t.check("the ports a line names, with its address when it has one", got[-6:], [
        "8888 http://0.0.0.0:8888/lab?token=ab12cd", "8889 http://127.0.0.1:8889/tree?token=x", "5000", "4000", "none", "8000 http://[::1]:8000"])
    t.write("there/proj/serve.sh", "printf 'Serving at \\033[1mhttp://0.0.0.0:%s/lab?token=abc\\033[0m\\n' 8899\n")
    out = lines(t, "workdir:ssh://box%s/proj;term;frame;termwait:$;text:sh serve.sh;key:Return;termwait:token;messagewait:printed;toastdump" % T, work=False)
    t.check("there: offered, with a button that reaches it", [l for l in out if "printed" in l][-2:],
            ["blit: http://0.0.0.0:8899/lab?token=abc was printed on box", "http://0.0.0.0:8899/lab?token=abc was printed on box [Reach it]"])
    t.write("work/web.sh", "printf 'Server ready at http://127.0.0.1:8000/docs, press Ctrl+C\\n'\n")
    out = lines(t, "term;frame;termwait:$;text:sh web.sh;key:Return;termwait:docs,;termlast:$;termclick:127.0.0.1:8000;frame")
    t.check("here: Cmd+click on a plain address opens it", [l for l in out if "opens" in l], ["blit: opens http://127.0.0.1:8000/docs"])
    t.check("and not one printed here: not offered", [l for l in out if "printed" in l], [])


def py(t, script, size="900x700"):
    """Every line a run of the Python cases printed (no folder chosen first)."""
    return t.once(script, size=size)


def test_the_python_console(t):
    # The Python console: lines sent from a file before it has started (kept
    # until it takes a paste), a block with a blank line in it whole; the
    # cursor's line alone, and the cursor to the next.
    setup(t)
    P = t.path("py")
    t.write("py/block.py", 'import math\n\ndef f(x):\n    y = x * 2\n\n    return y + math.floor(1.5)\n\nprint("got", f(20))\n')
    out = py(t, "workdir:%s;open:%s/block.py;vim:ggVG;command:Send the lines to the Python console;command:Open the Python console;termwait:>>>;termwait:got 41;termdump" % (P, P))
    t.check("lines sent whole, blank lines in them and between them kept", str(sum("got 41" in l for l in out)), "1")
    t.write("py/line.py", 'print("six", 6 * 7)\nprint("next")\n')
    out = py(t, "workdir:%s;open:%s/line.py;command:Send the lines to the Python console;docdump:0;command:Open the Python console;termwait:>>>;termwait:six 42;termdump" % (P, P))
    got = "".join(("six 42" if "six 42" in l else l) + " " for l in out if l.startswith(">") or "six 42" in l)
    t.check("the cursor's line, and the cursor to the next", got, '> |print("next") six 42 ')
    # Nothing chosen, in a def, a call over lines, or an if's else: the
    # top-level statement it is in, whole, and the cursor to the next.
    t.write("py/stmt.py", 'import math\n\n@staticmethod\ndef f(x):\n    y = x * 2\n\n    return y + math.floor(1.5)\n\nprint("got",\n      f(20))\nif f(1) > 100:\n    print("big")\nelse:\n    print("sm" + "all")\nprint("after")\n')
    out = py(t, "workdir:%s;open:%s/stmt.py;command:Send the lines to the Python console;vim:5G;command:Send the lines to the Python console;docdump:0;vim:10G;command:Send the lines to the Python console;docdump:0;vim:14G;command:Send the lines to the Python console;docdump:0;command:Open the Python console;termwait:>>>;termwait:small;termdump" % (P, P))
    got = [l for l in out if l.startswith(">")] + [w for w in ("got 41", "small", "big") if any("|%s|" % w in l or "|%s @" % w in l for l in out)]
    t.check("statements whole: a decorated def, a call over two lines, an if with its else", got, ['> |print("got",', '> |if f(1) > 100:', '> |print("after")', "got 41", "small"])
    # Lines that end in CR LF: the same; and a variable named as a word that
    # begins no statement of its own (case) starts one.
    t.write("py/crlf.py", b'def g(x):\r\n    y = x * 3\r\n\r\n    return y\r\n\r\nif g(1) > 100:\r\n    print("big")\r\nelse:\r\n    print("thr" + "ee")\r\ncase = 5\r\nprint("case", case * 2)\r\n')
    send = "command:Send the lines to the Python console;docdump:0;"
    out = py(t, "workdir:%s;open:%s/crlf.py;vim:4G;%svim:9G;%s%s%scommand:Open the Python console;termwait:>>>;termwait:case 10;termdump" % (P, P, send, send, send, send))
    got = [l.rstrip("\r") for l in out if l.startswith(">")] + [w for w in ("big", "three", "case 10") if any("|%s|" % w in l or "|%s @" % w in l for l in out)]
    t.check("CR LF, and case = 5 by itself", got, ['> |if g(1) > 100:', '> |case = 5', '> |print("case", case * 2)', '> |print("case", case * 2)', "three", "case 10"])
    # The console in the hidden split, and no room for that split (16 at
    # most): another one, in the split in front.
    hide = "command:Show or hide the terminal;frame;"
    out = py(t, "workdir:%s;command:Open the Python console;termwait:>>>;%s%scommand:Open the Python console;termwait:>>>;frame;dump" % (P, hide, "command:Split to the right;frame;" * 8 + "command:Split below;frame;" * 8), size="2400x1400")
    t.check("no room for the hidden split: a console in front", ">[" in out[-1] and "Python" in out[-1], True)
    # Which Python: a project's venv/ (not only .venv), and never uv's in a
    # project that is not uv's (uv run would make a .venv and a uv.lock there).
    V = t.path("pipproj")
    t.write("pipproj/pyproject.toml", '[build-system]\nrequires = ["setuptools"]\n\n[project]\nname = "pkg"\nversion = "0.1"\n')
    t.write("pipproj/venv/bin/python", '#!/bin/sh\necho "the venv/ Python"\nexec python3 "$@"\n', 0o755)
    out = py(t, "workdir:%s;open:%s/pyproject.toml;command:Open the Python console;termwait:>>>;termtext" % (V, V))
    t.check("the console in a project with venv/: its Python", str(sum("the venv/ Python" in l for l in out)), "1")
    shutil.rmtree(t.path("pipproj/venv"))
    out = py(t, "workdir:%s;open:%s/pyproject.toml;command:Open the Python console;termwait:>>>;termdump" % (V, V))
    got = "%d %s" % (sum(">>>" in l for l in out), "".join(n + " " for n in sorted(os.listdir(V))))
    t.check("and in one with no environment, not uv's: python3, nothing made in it", got, "1 pyproject.toml ")


IPYTHON = r'''#!/usr/bin/env python3
import codeop, sys
sys.stdout.write("\033[?2004h")
n = 1
def whole(src):  # (a block that ends indented wants an empty line)
    if src.split("\n")[-1][:1] in (" ", "\t"):
        return False
    try:
        return codeop.compile_command(src + "\n", "<in>", "exec") is not None
    except SyntaxError:
        return True
while True:
    try:
        lines = [input("In [%d]: " % n)]
        while "\033[200~" in lines[0] and "\033[201~" not in lines[-1]:
            lines.append(input())
        src = "\n".join(lines).replace("\033[200~", "").replace("\033[201~", "")
        while src.strip() and not whole(src):
            more = input("   ...: ")
            if not more:
                break
            src += "\n" + more
    except EOFError:
        break
    if src.strip():
        exec(compile(src + "\n", "<in>", "exec"))
        n += 1
'''

SLOW_IPYTHON = r'''#!/usr/bin/env python3
import codeop, contextlib, io, os, time, tty
tty.setraw(0)
def say(text):
    time.sleep(0.3)  # (deliberate: a console slow to answer, as one on another machine is; what the test is of)
    os.write(1, text.replace("\n", "\r\n").encode())
def whole(src):
    if src.split("\n")[-1][:1] in (" ", "\t"):
        return False
    try:
        return codeop.compile_command(src + "\n", "<in>", "exec") is not None
    except SyntaxError:
        return True
n, src, more, held = 1, "", False, b""
say("\033[?2004hIn [1]: ")
while True:
    got = os.read(0, 4096)
    if not got:
        break
    held += got
    while held:
        if held.startswith(b"\033[200~"):
            end = held.find(b"\033[201~")
            if end < 0:
                break
            src = held[6:end].decode().replace("\r", "\n")
            held = held[end + 6:]
            say(src.replace("\n", "\n   ...: "))
            continue
        c, held = held[:1], held[1:]
        if c != b"\r":
            continue
        if not src.strip():
            say("\nIn [%d]: " % n)
            continue
        if not more and not whole(src):
            more = True
            say("\n   ...: ")
            continue
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            exec(compile(src + "\n", "<in>", "exec"))
        n, src, more = n + 1, "", False
        say("\n" + out.getvalue() + "In [%d]: " % n)
'''

WHOLE = 'total = 10\nfor a in range(3):\n    print("got", a + total)\nprint("done")\n'
OPEN = 'total = 10\nfor a in range(3):\n    print("got", a + total)\n'


def prompts(out):
    """How many rows of the last termdump are IPython's second prompt."""
    last = out[-1] if out else ""
    return str(sum(1 for r in last.split("|") if r.startswith("In [2]:")))


def test_a_console_like_ipython(t):
    # A console that runs a whole pasted block on one Return, as IPython does
    # (here a few lines of Python that do the same): no second Return, so no
    # empty prompt after it. One that asks for more (a block that ends
    # indented) is given it.
    setup(t)
    I = t.path("ipy")
    t.write("ipy/.venv/bin/ipython", IPYTHON, 0o755)
    t.write("ipy/whole.py", WHOLE)
    t.write("ipy/open.py", OPEN)
    # (The prompt after the result waited for, then half a second more: time
    # itself, in which a second Return would show a second prompt.)
    for f in ("whole", "open"):
        out = py(t, "workdir:%s;open:%s/%s.py;vim:ggVG;command:Send the lines to the Python console;command:Open the Python console;termwait:got 12;termwait:In [2]:;wait:500;termdump" % (I, I, f))
        t.check("a block sent to a console like IPython (%s.py): run once, one prompt after it" % f, prompts(out), "1")
    # The same console slow to answer, as one on another machine is (here,
    # like IPython, in raw mode, each answer a third of a second late): the
    # second Return still waits for the prompt's answer to the first.
    D = t.path("slow")
    t.write("slow/.venv/bin/ipython", SLOW_IPYTHON, 0o755)
    t.write("slow/whole.py", WHOLE)
    t.write("slow/open.py", OPEN)
    # (The prompt after the result waited for, since it comes 0.3 s after it,
    # then a second more: time itself, in which a second run would show a
    # second prompt.)
    for f in ("whole", "open"):
        out = py(t, "workdir:%s;open:%s/%s.py;vim:ggVG;command:Send the lines to the Python console;command:Open the Python console;termwait:got 12;termwait:In [2]:;wait:1000;termdump" % (D, D, f))
        t.check("and one slow to answer (%s.py): run once, one prompt after it" % f, prompts(out), "1")


NOTEBOOK = r"""{
 "cells": [
  {
   "cell_type": "markdown",
   "id": "m1",
   "metadata": {},
   "source": [
    "# Sums"
   ]
  },
  {
   "cell_type": "code",
   "execution_count": 1,
   "id": "c1",
   "metadata": {},
   "outputs": [
    {
     "name": "stdout",
     "output_type": "stream",
     "text": [
      "total 10\n"
     ]
    }
   ],
   "source": [
    "total = sum(range(5))\n",
    "print('total', total)"
   ]
  },
  {
   "cell_type": "code",
   "execution_count": 2,
   "id": "c2",
   "metadata": {},
   "outputs": [
    {
     "data": {
      "text/plain": [
       "20"
      ]
     },
     "execution_count": 2,
     "metadata": {},
     "output_type": "execute_result"
    }
   ],
   "source": [
    "total * 2"
   ]
  }
 ],
 "metadata": {},
 "nbformat": 4,
 "nbformat_minor": 5
}
"""


def test_a_notebook(t):
    # A notebook: opened as the script of its cells, its saved outputs after
    # them; edited and saved, written back as a notebook (a changed cell's
    # outputs gone, the rest kept); Shift+Return runs a cell in the console
    # and goes to the next.
    setup(t)
    P = t.path("py")
    t.write("py/n.ipynb", NOTEBOOK)
    out = py(t, "workdir:%s;open:%s/n.ipynb;lsptext;nbdump" % (P, P))
    t.check("a notebook: the script of its cells, and their outputs after them", "".join(l + "#" for l in out[-2:]), "# %% [markdown] / # # Sums /  / # %% / total = sum(range(5)) / print('total', total) /  / # %% / total * 2 / #6: total 10 | 9: 20#")
    # The outputs hold the font's glyphs: with the font made again (for other
    # features, at the same size) they are made again too, and the frame is
    # the one drawn with that font from the start.
    zero = t.write("zero.lua", 'blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.font.features = { "zero" }\n')
    t.once("workdir:%s;open:%s/n.ipynb;frame;frame;settle;frame;shotnow:%s" % (P, P, t.path("nb-zero.bmp")), size="900x700", env={"BLIT_INIT": zero})
    t.once("workdir:%s;open:%s/n.ipynb;frame;frame;lua:blit.opt.font.features = { 'zero' };frame;frame;settle;frame;shotnow:%s" % (P, P, t.path("nb-rezero.bmp")), size="900x700")
    t.check("a notebook's outputs kept the glyphs of the font there was", filecmp.cmp(t.path("nb-zero.bmp"), t.path("nb-rezero.bmp"), shallow=False), True)
    py(t, "workdir:%s;open:%s/n.ipynb;vim:Gyyp;save" % (P, P))
    with open(t.path("py/n.ipynb")) as f:
        nb = json.load(f)
    got = " | ".join(c["cell_type"] + ":" + "".join(c["source"]) + ":" + str(len(c.get("outputs", []))) for c in nb["cells"])
    t.check("saved: still a notebook, a changed cell's outputs kept (as Jupyter keeps them)", got, "markdown:# Sums:0 | code:total = sum(range(5))\nprint('total', total):1 | code:total * 2\ntotal * 2:1")
    # "Run the cell" in a script with # %% cells (not a notebook): in the
    # console, the cursor to the next cell. (A notebook's run in its kernel: tests/drive/notebook.py.)
    t.write("py/cells.py", '# %%\ntotal = sum(range(5))\nprint("total", total)\n\n# %%\ntotal * 2\n')
    t.write("py/line.py", 'print("six", 6 * 7)\nprint("next")\n')
    out = py(t, "workdir:%s;open:%s/cells.py;vim:2G;command:Run the cell (# %%%%);docdump:0;command:Run the cell (# %%%%);command:Open the Python console;termwait:>>>;termwait:total 10;termwait:20;termdump" % (P, P))
    got = "".join(("total 10" if "total 10" in l else l) + " " for l in out if l.startswith(">") or "total 10" in l)
    t.check("Run the cell, in a script: in the console, the cursor to the next cell", got, "> |total * 2 total 10 ")
    out = [l for l in py(t, "workdir:%s;open:%s/line.py;command:Run the cell (# %%%%);frame" % (P, P)) if l.startswith("blit: ")]
    t.check("Run the cell, in a file with no cells: said", out[-1] if out else "", "blit: The file has no # %% cells")


def said(out):
    """What blit said on the bottom line, the lines of a run it printed as "blit: ..."."""
    return [l[6:] for l in out if l.startswith("blit: ")]


def test_prompts_marked(t):
    # OSC 133 (A the prompt, B its end, C the output, D;CODE the end): each
    # command's lines, which Go to the previous/next prompt step through and
    # Select the command's output selects (termmarks: each command's rows
    # from the screen's top, prompt $ input:column > output = exit code, the
    # one gone to *; and what is selected). A program printing them is the
    # shell here.
    setup(t)
    t.write("work/m.sh", "printf '\\033]133;A\\007P1 \\033]133;B\\007cmd\\n\\033]133;C\\007one\\ntwo\\n\\033]133;D;3\\007\\033]133;A\\007P2 \\033]133;B\\007\\n'\n")
    marks = "term;frame;termwait:$;text:sh m.sh;key:Return;termwait:P2;termlast:$"
    t.check("each command's prompt, input, output and exit code", run(t, marks + ";termmarks"), "prompt 1 $ 1:3 > 2 = 3 | prompt 4 $ 4:3")
    t.check(
        "the previous prompt, and the one before it; the output of that one selected",
        " ;; ".join(lines(t, marks + ";command:Go to the previous prompt;termmarks;command:Go to the previous prompt;termmarks;command:Select the command's output;termmarks")[-3:]),
        "prompt 1 $ 1:3 > 2 = 3 | prompt 4 $ 4:3 * ;; prompt 1 $ 1:3 > 2 = 3 * | prompt 4 $ 4:3 ;; prompt 1 $ 1:3 > 2 = 3 * | prompt 4 $ 4:3 | selected 2-3",
    )
    t.check(
        "the next prompt, and past the last: back to the screen",
        " ;; ".join(lines(t, marks + ";command:Go to the previous prompt;command:Go to the previous prompt;command:Go to the next prompt;termmarks;command:Go to the next prompt;termmarks")[-3:]),
        "prompt 1 $ 1:3 > 2 = 3 | prompt 4 $ 4:3 * ;; blit: No prompt after this one ;; prompt 1 $ 1:3 > 2 = 3 | prompt 4 $ 4:3",
    )
    t.check("with no output chosen: the last command's", run(t, marks + ";command:Select the command's output;termmarks"), "prompt 1 $ 1:3 > 2 = 3 | prompt 4 $ 4:3 | selected 2-3")
    if t.mac:
        t.check("Cmd+Up, Cmd+Shift+A", run(t, marks + ";key:cmd+Up;key:cmd+Up;key:cmd+shift+A;termmarks"), "prompt 1 $ 1:3 > 2 = 3 * | prompt 4 $ 4:3 | selected 2-3")
    else:
        t.check("Ctrl+Shift+Up", run(t, marks + ";key:ctrl+shift+Up;key:ctrl+shift+Up;termmarks"), "prompt 1 $ 1:3 > 2 = 3 * | prompt 4 $ 4:3")
    # Inside tmux: its passthrough, the ESCs doubled, unwrapped.
    t.write("work/tm.sh", "printf '\\033Ptmux;\\033\\033]133;A\\007\\033\\\\T1 \\033Ptmux;\\033\\033]133;B\\007\\033\\\\\\n'\n")
    t.check("the marks as tmux passes them through", run(t, "term;frame;termwait:$;text:sh tm.sh;key:Return;termwait:T1;termlast:$;termmarks"), "prompt 1 $ 1:3")
    # A screen cleared under the prompt (Ctrl+L's): the prompt drawn again marked from its end, B, its A gone with the screen.
    t.write("work/cl.sh", "printf '\\033]133;A\\007P0 \\033]133;B\\007\\n\\033[H\\033[2JQ1 \\033]133;B\\007\\n'\n")
    t.check("a prompt drawn again on a cleared screen", run(t, "term;frame;termwait:$;text:sh cl.sh;key:Return;termwait:Q1;termlast:$;termmarks"), "prompt 0 $ 0:3")
    # No marks: no prompt guessed at, and said so.
    out = lines(t, "term;frame;termwait:$;text:echo a;key:Return;termwait:a;termlast:$;termmarks;command:Go to the previous prompt;frame")
    t.check("a shell that marks nothing: no prompts, said", out[-2:], ["none", "blit: The shell marks no prompts (blit's shell integration, or the shell's own)"])
    # On the full screen of a program, its lines are its own.
    # (What has a ";" in it, in a script of its own: a drive script's items are split at semicolons.)
    t.write("work/alt.sh", "printf '\\033[?1049h\\033]133;A\\007X\\033[?1049l'\n")
    t.check("the alternate screen: no marks taken", run(t, "term;frame;termwait:$;text:sh alt.sh;termwait:$ sh alt.sh;key:Return;termlast:$;termmarks"), "none")


# A shell's marks for two commands, one that printed 40 lines (the 7th and 33rd
# with "error" in them) and one that printed two, then a prompt.
BLOCKS = r"""p() { printf '\033]133;A\007%s \033]133;B\007' "$1"; }
p P1; printf 'long\n\033]133;C\007'
i=1; while [ $i -le 40 ]; do case $i in 7|33) echo "an Error $i";; *) echo "row $i";; esac; i=$((i+1)); done
printf '\033]133;D;0\007'
p P2; printf 'short\n\033]133;C\007one\ntwo\n\033]133;D;1\007'
p P3; echo
"""


def test_blocks(t):
    # A command's output folded or filtered (termblocks: what is said at the
    # right of each prompt in the view, "timed" for a time; termrowsdump:
    # the rows as drawn, # for what is not ASCII).
    k = setup(t)
    t.write("work/b.sh", BLOCKS)
    ran = "term;frame;termwait:$;text:sh b.sh;key:Return;termwait:P3;termlast:$"
    view = lambda out: [re.sub(r" +(# [^|]*?)?(  )?<?[0-9.]+ m?s(?=\\||$)", lambda m: "  " + (m.group(1) or "(time)").strip(), l) for l in out]
    first = "command:Go to the previous prompt;command:Go to the previous prompt;command:Go to the previous prompt"
    fold = "command:Fold the command's output (or show it again)"
    t.check("each command's time beside its prompt", lines(t, ran + ";termblocks")[-1:], ["10 timed"])
    t.check("none with terminal.command_times off", lines(t, "lua:blit.opt.terminal.command_times = false;" + ran + ";termblocks")[-1:], ["nothing said"])
    out = lines(t, "%s;%s;%s;termblocks;termrowsdump" % (ran, first, fold))
    t.check("the long output folded: its prompt says how much", out[-2:-1], ["1 40 lines, timed | 2 timed"])
    t.check("and what comes after is under it", view(out[-1:]), ["$ sh b.sh|P1 long  # 40 lines|P2 short  (time)|one|two|P3|$"])
    t.check("the same again shows it", lines(t, "%s;%s;%s;%s;termblocks" % (ran, first, fold, fold))[-1:], ["1 timed"])
    out = lines(t, "%s;%s;command:Filter the command's output\u2026;text:error;key:Return;termblocks;termrowsdump" % (ran, first))
    t.check("filtered: how many of how many", out[-2:-1], ["1 2 of 40 lines with error, timed | 4 timed"])
    t.check("and only those lines on show", view(out[-1:]), ["$ sh b.sh|P1 long  # 2 of 40 lines with error|an Error 7|an Error 33|P2 short  (time)|one|two|P3|$"])
    pat = "command:Filter the command's output\u2026;text:%s;key:Return;"
    t.check("a pattern between slashes", lines(t, "%s;%s;%stermblocks" % (ran, first, pat % "/row 1[2-4]$/"))[-1:], ["1 3 of 40 lines with /row 1[2-4]$/, timed | 5 timed"])
    t.check("one that is not a pattern is said under the line, and nothing changes", lines(t, "%s;%s;%sframe;findfoot;key:Escape;frame;termblocks" % (ran, first, pat % "/(/"))[-2:],
            ["not a regular expression: ("] + lines(t, "%s;%s;termblocks" % (ran, first))[-1:])
    t.check("the filter language: text and not another", lines(t, "%s;%s;%stermblocks" % (ran, first, pat % "error and not 33"))[-1:], ["1 1 of 40 lines with error and not 33, timed | 3 timed"])
    t.check("nothing typed: every line again", lines(t, "%s;%s;%scommand:Filter the command's output\u2026;key:%s;key:Backspace;key:Return;termblocks" % (ran, first, pat % "error", "cmd+a" if t.mac else "ctrl+a"))[-1:], ["1 timed"])
    t.check("every output longer than the terminal", lines(t, ran + ";command:Fold the terminal's long outputs;termblocks")[-2:], ["blit: Folded 1 output", "1 40 lines, timed | 2 timed"])
    t.check("all shown again", lines(t, ran + ";command:Fold the terminal's long outputs;command:Show the terminal's folded outputs;termblocks")[-1:], ["10 timed"])
    t.check("terminal.fold_over: one of more lines folded as it ends", lines(t, "lua:blit.opt.terminal.fold_over = 20;" + ran + ";termblocks")[-1:], ["1 40 lines, timed | 2 timed"])
    # The mouse: a click on the time folds, on the fold opens it.
    at = lines(t, ran + ";layoutdump")
    sp = drive.Layout(at).splits[0]
    m = re.search(r"(\d+)x(\d+)$", lines(t, ran + ";termdump")[-1])
    ch, rows = sp.cell[1], int(m.group(1))
    x = sp.x1 - 25
    row = lambda r: int(sp.text_y + ((sp.y1 - sp.text_y) * 2 - rows * ch) / 4 + (r + 0.5) * ch / 2)  # (two pixels a point)
    out = lines(t, "%s;click:%d,%d;release;termblocks;%s;%s;termblocks" % (ran, x, row(10), first, fold))
    t.check("a click on the time folds that output", out[-2:-1], ["12 2 lines, timed"])
    # A fold is of the view alone: what is selected and copied has every line.
    copied = "lua:blit.opt.terminal.paste_confirm = false;%s;%s;%scommand:Select the command's output;termblocks;key:%s;text:sh take.sh;key:Return;termwait:taking;key:%s;key:Return;key:ctrl+d;termlast:$"
    # (It says when it reads: a shell that edits its line itself, as bash is
    # sh on Arch, has the terminal raw until it has started the program, and a
    # ctrl+d that comes before is a character like any other, not the end.)
    t.write("work/take.sh", "echo taking\nexec cat >got\n")
    want = "".join("%s %d\n" % ("an Error" if i in (7, 33) else "row", i) for i in range(1, 41))
    for what, folded in (("folded", fold + ";"), ("filtered", pat % "error"), ("shown", "")):
        out = lines(t, copied % (ran, first, folded, k["copy"], k["paste"]) + ";text:echo >>got;key:Return;termwait:>>got;termlast:$")
        with open(t.path("work/got")) as f:
            got = f.read()
        t.check("%s: the output copied is all of it" % what, got.rstrip("\n"), want.rstrip("\n"))
        if folded:
            t.check("%s: and its prompt shows it is selected" % what, [" selected" in l for l in out if "lines" in l][:1], [True])
    # Going to a line in a fold opens it: finding, and copy mode's search; j and k step over it.
    t.check("a match in a fold opens it", lines(t, "%s;%s;%s;command:Find in this file;text:row 12;key:Escape;termblocks" % (ran, first, fold))[-1:], ["10 timed"])
    copy = "key:ctrl+\\;key:ctrl+n"
    out = lines(t, "%s;%s;%s;%s;text:g;text:g;text:j;termdump;text:j;termdump;text:z;text:a;termblocks;text:z;text:R;termblocks;text:z;text:M;termblocks;text:?;text:row 12;key:Return;termdump;termblocks" % (ran, first, fold, copy))
    at = [int(re.search(r" copy (-?\d+),", l).group(1)) for l in out if " copy " in l]
    t.check("copy mode: j steps over the fold", at[1] - at[0], 41)
    marks = [l for l in out if "timed" in l]
    t.check("za folds the command the cursor is in, zR opens all, zM folds all", [len(re.findall(r"\d+ lines", l)) for l in marks[:3]], [2, 0, 2])
    t.check("a search for a line in a fold opens that one", ["40 lines" in l for l in marks[3:]], [False])


def test_blocks_pinned(t):
    # An output pinned: a tab of text beside, which stays; compared with a
    # later run of the same command.
    setup(t)
    big = lambda t, script: lines(t, script, size="1400x1400")
    t.write("work/run.sh", "printf '\\033]133;A\\007P1 \\033]133;B\\007make\\n\\033]133;C\\007'\ncat out\nprintf '\\033]133;D;0\\007\\033]133;A\\007\\n'\n")
    t.write("work/out", "same\nold\nend\n")
    ran = "key:ctrl+`;frame;termwait:$;key:space;text:sh run.sh;key:Return;termwait:end;termlast:$"
    pin = ran + ";command:Pin the command's output"
    out = big(t, pin + ";frame;key:ctrl+`;docdump:3")
    t.check("pinned: said", ["Pinned what make printed" in l for l in out if l.startswith("blit: ")], [True])
    t.check("its tab: what was printed", [x in " ".join(out) for x in ("Pinned: make", "same", "old", "end")], [True] * 4)
    t.check("the terminal kept on show, the keyboard in it", big(t, pin + ";frame;dump")[-1:], ["V([untitled Pinned: make*] / >[Terminal*])0.70"])
    beside = pin.replace("key:ctrl+`", "term", 1).replace("key:space;", "")
    t.check("with only a terminal on show: in a split beside it", big(t, beside + ";frame;dump")[-1:], ["H(>[untitled Terminal*] | [Pinned: make*])0.50"])
    t.check("nothing pinned: said", big(t, ran + ";command:Compare the command's output with the pinned one;frame")[-1:], ["blit: No output is pinned: Pin the command's output first"])
    cmp = ";command:Compare the command's output with the pinned one;frame"
    t.check("not run again: said", ["has not run again" in l for l in big(t, pin + cmp)[-1:]], [True])
    again = ";text:%ssh run.sh;key:Return;termwait:end;termlast:$"
    t.check("run again, the same: said", ["The same as pinned, line for line: make" in l for l in big(t, pin + again % "" + cmp)[-1:]], [True])
    out = big(t, pin + again % "sed -i.bak s/old/new/ out && " + cmp + ";key:ctrl+`;docdump:6")
    text = " ".join(out)
    t.check("run again, a line changed: the diff", [x in text for x in ("make (against the pinned)", "-old", "+new", " same")], [True] * 4)
    t.write("work/out", "same\nold\nend\n")


def test_blocks_in_real_shells(t):
    # The same in zsh, bash and fish, as blit starts each: here, and on
    # another machine through the agent. (fish's config says no greeting.)
    setup(t)
    for home in ("home", "there"):
        t.write(home + "/.bash_profile", "PS1='$ '\n")
        t.write(home + "/.zshrc", "PS1='$ '\nRPROMPT='at noon'\n")
        t.write(home + "/.config/fish/config.fish", "set -g fish_greeting\nfunction fish_prompt; printf '$ '; end\nfunction fish_right_prompt; printf 'at noon'; end\n")
    for sh in ("bash", "zsh", "fish"):
        path = shutil.which(sh)
        if not path:
            print("%s: skipped, not here" % sh)
            continue
        env = {"BLIT_TERM_SHELL": None, "SHELL": path, "HOME": t.path("home"), "BASH_SILENCE_DEPRECATION_WARNING": "1", "ZDOTDIR": None, "XDG_CONFIG_HOME": None, "XDG_DATA_HOME": None}
        for where, pre in (("here", ""), ("on another machine", "workdir:ssh://box%s/proj;" % t.path("there"))):
            out = lines(t, pre + "term;frame;termwait:$;text:seq 5 44;termwait:$ seq 5 44;key:Return;termmarkswait:= 0;termwait:44;command:Fold the command's output (or show it again);termblocks;command:Pin the command's output;frame", env=env)
            t.check("%s, %s: a command's output folded, its time said" % (sh, where), [re.sub(r"^\d+ ", "", l) for l in out if " lines" in l and "timed" in l][:1], ["40 lines, timed"])
            t.check("%s, %s: its line known, a right prompt or not" % (sh, where), [re.sub(r" \(it took .*", "", l) for l in out if l.startswith("blit: Pinned")], ["blit: Pinned what seq 5 44 printed"])


def from_first(marks):
    """termmarks' rows counted from its first prompt's."""
    m = re.match(r"prompt ([0-9]+)", marks)
    if not m:
        return marks
    first = int(m.group(1))
    return re.sub(r"(prompt |\$ |> )([0-9]+)", lambda x: x.group(1) + str(int(x.group(2)) - first), marks)


def test_a_real_shell_marked(t):
    # blit's shell integration, with the user's files left as they are: bash
    # started with blit's file (which reads theirs), zsh with a ZDOTDIR of
    # blit's (whose .zshenv reads theirs); each command marked, its exit code
    # with it. (SHELL the shell, HOME a folder of the test's.)
    setup(t)
    t.write("home/.bash_profile", "PS1='$ '\n")
    t.write("home/.zshrc", "PS1='$ '\nmine=yes\n")
    t.write("home/.zshenv", "export FROM_ZSHENV=yes\n")
    want = "prompt 0 $ 0:2 > 1 = 0 | prompt 1 $ 1:2 > 2 = 1 | prompt 2 $ 2:2 > 3 = 0 | prompt 4 $ 4:2"
    for sh in ("bash", "zsh"):
        path = shutil.which(sh)
        if not path:
            print("%s: skipped, not here" % sh)
            continue
        env = {"BLIT_TERM_SHELL": None, "SHELL": path, "HOME": t.path("home"), "BASH_SILENCE_DEPRECATION_WARNING": "1", "ZDOTDIR": None}
        # (Each typed command seen before Return, so that the prompt waited for is the next one; the rows
        # counted from the first prompt's, whatever the system's files printed above it.)
        out = lines(t, "term;frame;termwait:$;text:true;termwait:$ true;key:Return;termlast:$;text:false;termwait:$ false;key:Return;termlast:$;text:echo hi;termwait:$ echo hi;key:Return;termwait:hi;termlast:$;termmarks", env=env)
        got = from_first(out[-1] if out else "")
        t.check("%s: its commands marked, each exit code" % sh, got, want)
        if sh == "zsh":
            out = lines(t, "term;frame;termwait:$;text:echo $mine-$FROM_ZSHENV-${ZDOTDIR:-none};key:Return;termwait:yes-yes;termlast:$;termdump", env=env)
            t.check("zsh: the user's .zshenv and .zshrc read, ZDOTDIR as it was", out[-1].split("|")[1] if out and "|" in out[-1] else out, "yes-yes-none")
    out = lines(t, "lua:blit.opt.terminal.shell_integration = false;term;frame;termwait:$;text:true;key:Return;termlast:$;termmarks", env={"BLIT_TERM_SHELL": None, "SHELL": shutil.which("bash") or "/bin/sh", "HOME": t.path("home"), "BASH_SILENCE_DEPRECATION_WARNING": "1"})
    t.check("terminal.shell_integration off: nothing marked", out[-1] if out else "", "none")
    # A project with a venv: the terminal's shell has it activated, after its own files.
    t.write("venvp/.venv/bin/python", '#!/bin/sh\nexec python3 "$@"\n', 0o755)
    t.write("venvp/a.py", "x = 1\n")
    t.write("home/.bash_profile", "PS1='$ '\nPATH=/usr/bin:/bin\n")
    for sh in ("bash", "zsh"):
        path = shutil.which(sh)
        if not path:
            continue
        env = {"BLIT_TERM_SHELL": None, "SHELL": path, "HOME": t.path("home"), "BASH_SILENCE_DEPRECATION_WARNING": "1", "ZDOTDIR": None}
        out = lines(t, "workdir:%s;open:%s;pywait;term;frame;termwait:$;text:echo ${VIRTUAL_ENV##*/}-$(command -v python | grep -c /venvp/.venv/bin/python);key:Return;termwait:.venv-;termlast:$;termdump" % (t.path("venvp"), t.path("venvp/a.py")), work=False, env=env)
        got = [w for l in out for w in l.split("|") if w.startswith(".venv-")]
        t.check("%s: the project's venv activated" % sh, got[-1:], [".venv-1"])


def test_what_programs_ask(t):
    # OSC 52: the clipboard set (what is pasted next); OSC 8: a link, opened
    # with Cmd+click (a file: in the editor); OSC 9 and 777: a notification,
    # on the bottom line while blit is in front. (Each printf in a script of
    # its own: a drive script's items are split at semicolons.)
    k = setup(t)
    t.write("work/a.txt", "the file\n")
    clip = base64.b64encode(b"from-osc").decode()
    t.write("work/clip.sh", "printf '\\033]52;c;%s\\007'\n" % clip)
    t.write("work/link.sh", "printf '\\033]8;;file://%s\\033\\\\here\\033]8;;\\033\\\\ and not\\n'\n" % t.path("work/a.txt"))
    t.write("work/n9.sh", "printf '\\033]9;all done\\007'\n")
    t.write("work/n777.sh", "printf '\\033]777;notify;Built;no errors\\007'\n")
    t.write("work/behind.sh", "sleep 1; printf '\\033]9;behind\\007'\n")
    t.check("OSC 52: the clipboard set", run(t, "term;frame;termwait:$;text:sh clip.sh;termwait:$ sh clip.sh;key:Return;termlast:$;key:%s;termwait:$ from-osc;termdump" % k["paste"]), "$ sh clip.sh|$ from-osc @1,10 15x74")
    t.check("OSC 8: the link, where it is", run(t, "term;frame;termwait:$;text:sh link.sh;key:Return;termwait:here;termlast:$;termmarks"), "link 1:0 file://@/work/a.txt")
    out = lines(t, "term;frame;termwait:$;text:sh link.sh;key:Return;termwait:here;termlast:$;termclick:here;frame;tabsdump")
    t.check("and Cmd+click on it: the file opened", "a.txt" in (out[-1] if out else ""), True)
    out = lines(t, "term;frame;termwait:$;text:sh n9.sh;key:Return;termlast:$;messagewait:all done;frame")
    t.check("OSC 9: said", said(out)[-1:], ["Terminal: all done"])
    out = lines(t, "term;frame;termwait:$;text:sh n777.sh;key:Return;termlast:$;messagewait:no errors;frame")
    t.check("OSC 777: said", said(out)[-1:], ["Built: no errors"])
    # Behind another window: the system's notification (a stand-in on PATH writes down its words).
    said_to = t.path("said")
    os.makedirs(t.path("stub"))
    with open(t.path("stub/osascript" if t.mac else "stub/gdbus"), "w") as f:
        f.write('#!/bin/sh\nfor a in "$@"; do printf "%%s|" "$a"; done >>"%s"\nprintf "\\n" >>"%s"\n' % (said_to, said_to))
    os.chmod(t.path("stub/osascript" if t.mac else "stub/gdbus"), 0o755)
    lines(t, "term;frame;termwait:$;text:sh behind.sh;key:Return;blur;termwait:$ sh behind.sh;termlast:$;notifywait", env={"PATH": t.path("stub") + ":" + os.environ.get("PATH", "")})
    heard = open(said_to).read() if os.path.exists(said_to) else ""
    t.check("behind another window: the system told", "behind" in heard, True)


# A shell's marks for one command, "slow", that runs $1 seconds and ends with $2.
SLOW = r"""printf '\033]133;A\007P1 \033]133;B\007slow\n\033]133;C\007'
sleep $1
printf '\033]133;D;%s\007\033]133;A\007P2 \033]133;B\007\n' $2
"""


def test_a_terminal_nobody_looks_at(t):
    # A bell, or a command that ran long and has ended, in a terminal behind
    # another tab or in the hidden split: said, with a button that goes
    # there. In the terminal in front: nothing.
    setup(t)
    t.write("work/a.txt", "the file\n")
    t.write("work/ring.sh", "sleep 1; printf '\\007'; sleep 1; printf '\\007'\n")
    t.write("work/slow.sh", SLOW)
    t.write("work/both.sh", "sh slow.sh 1.2 0; printf '\\007'\n")
    after = "lua:blit.opt.terminal.notify_after = 1;"
    start = "term;frame;termwait:$;text:%s;key:Return;"
    behind = start + "open:" + t.path("work/a.txt") + ";frame;"
    told = lambda out: [re.sub(r"[0-9.]+ s$", "N s", l) for l in said(out) if l.startswith("Terminal")]
    t.check("a bell behind: said, once until it is looked at", told(lines(t, behind % "sh ring.sh" + "messagewait:the bell rang;frame;wait:2000;frame")), ["Terminal: the bell rang"])
    t.check("a long command behind that ended", told(lines(t, after + behind % "sh slow.sh 1.2 0" + "messagewait:ended after;frame")), ["Terminal: slow ended after N s"])
    t.check("one shorter than terminal.notify_after: nothing", told(lines(t, behind % "sh slow.sh 1.2 0" + "wait:2000;frame")), [])
    hide = "command:Show or hide the terminal;frame;"
    out = lines(t, after + hide + (start % "sh slow.sh 1.2 3").replace("term;", "", 1) + hide + "messagewait:failed;frame;tabsdump;command:Press the message's button;frame;termdump")
    t.check("in the hidden split, one that failed", told(out), ["Terminal: slow failed (exit 3) after N s"])
    t.check("its button: the split shown again, at that terminal", "P2" in out[-1], True)
    t.check("in front: nothing said", told(lines(t, after + start % "sh both.sh" + "wait:2000;frame")), [])
    off = "lua:blit.opt.terminal.notify_after = 0;lua:blit.opt.terminal.bell = false;"
    t.check("both settings off: nothing said", told(lines(t, off + behind % "sh both.sh" + "wait:2000;frame")), [])


def test_copy_mode_opens_what_is_under_the_cursor(t):
    # gf (gF, gx) in copy mode: what Cmd+click there opens.
    k = setup(t)
    t.write("work/a.txt", "one\ntwo\nthree\n")
    t.write("work/link.sh", "printf '\\033]8;;file://%s\\033\\\\here\\033]8;;\\033\\\\ and not\\n'\n" % t.path("work/a.txt"))
    copy = "command:Copy mode in the terminal;text:k;text:%s;frame;"
    out = lines(t, "term;frame;termwait:$;text:echo a.txt:3:2 no.txt:1;key:Return;termwait:a.txt;termlast:$;" + copy % "0" + "text:g;text:f;frame;tabsdump;dump")
    t.check("a path:line printed: the file opened there", "a.txt" in " ".join(out[-2:]), True)
    out = lines(t, "term;frame;termwait:$;text:sh link.sh;key:Return;termwait:here;termlast:$;" + copy % "0" + "text:g;text:x;frame;tabsdump")
    t.check("a program's link", "a.txt" in out[-1], True)
    out = lines(t, "term;frame;termwait:$;text:echo a.txt:3:2 no.txt:1;key:Return;termwait:a.txt;termlast:$;" + copy % "$" + "text:g;text:f;frame;tabsdump;termrowsdump")
    t.check("no such file: said, copy mode as it was", ["a.txt |" in out[-2], "no file or link under the cursor" in out[-1]], [False, True])


def test_the_theme_colours_of_a_terminal(t):
    # A theme's 16 terminal colours (themes.NAME.ansi): what a program's
    # colour 1 is drawn with; without them, the colours there were.
    setup(t)
    ansi = '{ "#000000", "#00ff00", "#00cd00", "#cdcd00", "#0000ee", "#cd00cd", "#00cdcd", "#e5e5e5", "#7f7f7f", "#ff0000", "#00ff00", "#ffff00", "#5c5cff", "#ff00ff", "#00ffff", "#ffffff" }'
    t.write("ansi.lua", 'blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.themes.mine = { background = "#101010", ansi = %s }\nblit.opt.theme = "mine"\n' % ansi)
    # (What printf printed waited for: its "done" after it, then the prompt.)
    red = "term;frame;termwait:$;text:printf '\\033[41m%60s\\033[0m\\n' '' && echo do''ne;key:Return;termwait:done;termlast:$;frame;pixel:200,90"
    red, back = pixels(origin(t), red)
    t.check("a theme's colour 1", back(t.once("workdir:%s;%s" % (t.path("work"), red), size="1200x600", env={"BLIT_INIT": t.path("ansi.lua")})[-1]), "pixel 200,90: 0 255 0")
    t.check("without: the colours there were", run(t, red).endswith(": 0 255 0"), False)
    out = t.once("lua:blit.opt.themes.bad = { ansi = { '#000000' } };frame")
    t.check("not 16 of them: said", any("16 terminal colours" in l for l in out), True)


def test_following_a_file(t):
    # "Follow the file as it grows": tail -F in a tab, read only, its lines
    # as they come (the file's last 64 KB first, from a line's start); the
    # problems in them in the Problems tab; typing goes nowhere.
    setup(t)
    log = t.write("work/log.txt", "first\nsecond\n")
    t.write("work/x.c", "one\ntwo\n")  # (the file a problem names, there: a problem is found only in a file that is)
    b = t.blit(size="1200x600")
    b("workdir:%s;follow:%s;frame;termwait:second" % (t.path("work"), log))
    with open(log, "a") as f:
        f.write("third\nx.c:2:1: error: it broke\n")
    t.check("its lines, and those added", b.last("termwait:it broke;termdump"), "first|second|third|x.c:2:1: error: it broke @4,0 15x74")
    t.check("its tab, read only", b.last("tabsdump"), "untitled | Follow: log.txt")
    t.check("the problem in its lines", "it broke" in b.last("problemswait:it broke;problemsdump"), True)
    t.check("typing: nothing for tail", b.last("text:abc;key:Return;frame;termdump"), "first|second|third|x.c:2:1: error: it broke @4,0 15x74")
    b.close()
    t.write("work/big.txt", "".join("line-%05d\n" % i for i in range(10000)))
    find = "key:cmd+F" if t.mac else "command:Find in this file"
    out = lines(t, "follow:%s;frame;termwait:line-09999;%s;text:line-;finddump" % (t.path("work/big.txt"), find))
    m = re.search(r" of ([0-9]+) ", out[-1] if out else "")
    # (110000 bytes: from the 65536th from the end, the line it falls in left off.)
    t.check("a long file: its last 64 KB, from a line's start", m.group(1) if m else out[-1:], str(65536 // 11))
    T = t.path("there")
    t.write("there/proj/r.log", "far away\n")
    t.check("a file on another machine", lines(t, "workdir:ssh://box%s/proj;follow:ssh://box%s/proj/r.log;frame;termwait:far away;tabsdump" % (T, T))[-1], "untitled | Follow: r.log (box)")
    # Its agent there killed three times (as restarts of that machine
    # are): followed on from where it had got to each time.
    far = t.path("there/proj/r.log")
    b = t.blit(size="1200x600")
    b("workdir:ssh://box%s/proj;follow:ssh://box%s;frame;termwait:far away" % (T, far))
    rounds = 3
    try:
        for i in range(rounds):
            subprocess.run(["pkill", "-9", "-f", T + "/.cache/blit/blit-agent"])
            with open(far, "a") as f:
                f.write("after restart %d.\n" % i)
            b("termwait:restart %d." % i)
        t.check("three restarts of the machine: every line, once", re.findall(r"after restart (\d+)\.", b.last("termdump")), [str(i) for i in range(rounds)])
    finally:
        b.close()
        subprocess.run(["pkill", "-9", "-f", T + "/.cache/blit/blit-agent"])


def test_copy_mode(t):
    # Copy mode (Ctrl+\ Ctrl+N, as Neovim's terminal has it): Vim's keys over
    # the lines the terminal keeps; termdump says "copy ROW,COL" (its cursor,
    # rows from the screen's top), "v"/"V" and what is selected. Nothing typed
    # reaches the shell until i, a, q or Esc go back to it.
    k = setup(t)
    two = r"term;frame;termwait:$;text:printf 'alpha beta\ngamma delta\n';key:Return;termwait:gamma delta;termlast:$"
    enter = "key:ctrl+\\;key:ctrl+n"
    screen = r"$ printf 'alpha beta\ngamma delta\n'|alpha beta|gamma delta|$ @3,2 15x74"
    t.check("Ctrl+\\ Ctrl+N: copy mode, its cursor on the terminal's", run(t, "%s;%s;termdump" % (two, enter)), screen + " copy 3,0")
    t.check("k and w move", run(t, "%s;%s;text:k;text:k;text:w;termdump" % (two, enter)), screen + " copy 1,6")
    t.check("v and e select, y yanks (a message on its row)", run(t, "%s;%s;text:k;text:k;text:w;text:v;text:e;termdump;text:y;termdump" % (two, enter)).split(" copy ", 1)[1], "1,6 [yanked]")
    t.check(
        "what was yanked pasted at the prompt once i went back to the shell",
        run(t, "%s;%s;text:k;text:k;text:w;text:v;text:e;text:y;text:i;key:%s;termwait:$ beta;termdump" % (two, enter, k["paste"])),
        r"$ printf 'alpha beta\ngamma delta\n'|alpha beta|gamma delta|$ beta @3,6 15x74",
    )
    t.check("? searches up, n again, N the other way", " ;; ".join(l.split(" copy ")[1] for l in lines(t, "%s;%s;text:?;text:gam;key:Return;termdump;text:n;termdump;text:n;termdump;text:N;termdump;text:/;text:zzz;key:Return;termdump" % (two, enter))[-5:]), "2,0 ;; 0,22 ;; 2,0 [search hit TOP, continuing at BOTTOM] ;; 0,22 [search hit BOTTOM, continuing at TOP] ;; 0,22 [Pattern not found: zzz]")
    t.check("gg the first line, G the last, 5l along", " ;; ".join(l.split(" copy ")[1] for l in lines(t, "%s;%s;text:g;text:g;termdump;text:G;text:k;text:5;text:l;termdump" % (two, enter))[-2:]), "0,0 ;; 2,5")
    t.check("Esc goes back to the shell", run(t, "%s;%s;key:Escape;termdump" % (two, enter)), screen)
    t.check(
        "what is typed in copy mode never reaches the shell",
        run(t, "%s;%s;text:x;text:z;key:Escape;text:echo o''k;key:Return;termwait:ok;termlast:$;termdump" % (two, enter)),
        r"$ printf 'alpha beta\ngamma delta\n'|alpha beta|gamma delta|$ echo o''k|ok|$ @5,2 15x74",
    )
    t.check("from the command search too", run(t, "%s;command:Copy mode in the terminal (Vim's keys over its lines);termdump" % two), screen + " copy 3,0")


def test_a_paste_of_lines(t):
    # Several lines pasted into a shell that has not asked for bracketed
    # paste: asked first (Paste / as one line / Cancel); terminal.paste_confirm
    # = false pastes at once.
    k = setup(t)
    two = r"term;frame;termwait:$;text:printf 'alpha beta\ngamma delta\n';key:Return;termwait:gamma delta;termlast:$"
    yank = "key:ctrl+\\;key:ctrl+n;text:k;text:V;text:k;text:y;text:i;key:%s" % k["paste"]
    t.check("asked first", run(t, "%s;%s;finddump" % (two, yank)), "pick [] 3 : >Paste the 2 lines Paste them as one line Cancel")
    t.check("as one line", run(t, "%s;%s;key:Down;key:Return;termwait:$ alpha beta gamma delta;termdump" % (two, yank)), r"$ printf 'alpha beta\ngamma delta\n'|alpha beta|gamma delta|$ alpha beta gamma delta @3,24 15x74")
    t.check("Cancel: nothing pasted", run(t, "%s;%s;key:Up;key:Return;frame;termdump" % (two, yank)), r"$ printf 'alpha beta\ngamma delta\n'|alpha beta|gamma delta|$ @3,2 15x74")
    t.check("terminal.paste_confirm = false: pasted at once", run(t, "lua:blit.opt.terminal.paste_confirm = false;%s;%s;finddump" % (two, yank)), "closed")


def test_text_dropped_on_a_terminal(t):
    setup(t)
    at = r"term;frame;termwait:$;"
    t.check("typed there as a paste, not run", run(t, at + "droptext:echo hi|1|1;termwait:$ echo hi;termlast:$ echo hi;termdump").split(" @")[0], "$ echo hi")
    t.check("several lines: asked about first", run(t, at + "droptext:echo a\necho b|1|1;finddump"), "pick [] 3 : >Paste the 2 lines Paste them as one line Cancel")


def test_the_middle_button(t):
    # On Linux what is selected in a terminal is PRIMARY, as in any terminal
    # there, and the middle button pastes it; the right button pastes the
    # clipboard. (Elsewhere both paste the clipboard.)
    k = setup(t)
    o = origin(t)
    at = lambda col, row: "%d,%d" % (col * 8 + 6, 23 + row * 16 - 8)  # (a column, from 0, and a row, from 1)
    # (Rows: what was typed, "alpha beta", "gamma", the prompt.)
    say = "term;frame;termwait:$;text:printf 'alpha be''ta\\ngam''ma\\n';key:Return;termwait:gamma;termlast:$;"
    word, copied = "click:%s,2;release;" % at(1, 2), "click:%s,2;release;key:%s;" % (at(1, 3), k["copy"])
    moved = lambda script: pts(o, script).replace("BUTTON:300,200", "%d,%d" % (300 + o[0], 200 + o[1]))
    mid, right = "mclick:BUTTON:300,200;", "rclick:BUTTON:300,200;"
    last = lambda script: run(t, moved(say + script + "termdump")).split(" @")[0].split("|")[-1]
    if sys.platform != "linux":
        t.check("not on Linux: both buttons paste the clipboard", last(copied + word + mid + right + "termwait:$ gammagamma;"), "$ gammagamma")
        return
    t.check("a word clicked twice, then the middle button and the right one", last(copied + word + mid + right + "termwait:$ alphagamma;"), "$ alphagamma")
    t.check("a drag", last("click:%s;drag:%s;release;" % (at(2, 2), at(6, 2)) + mid + "termwait:$ pha b;"), "$ pha b")
    t.check("another program's", last("primary:theirs;" + mid + "termwait:$ theirs;"), "$ theirs")
    t.check("and the same word selected again: taken back", run(t, moved(say + word + "primary:theirs;" + word + "primarydump")), "primary alpha")
    t.check("editor.primary_selection = false: the clipboard", last("lua:blit.opt.editor.primary_selection = false;" + copied + word + mid + "termwait:$ gamma;"), "$ gamma")
    f = t.write("work/words.txt", "one two\n")
    pick = "clickat:1,1,2;release;"
    t.check("in the editor, too", [l for l in lines(t, "open:%s;frame;%sprimarydump;primary:theirs;%sprimarydump" % (f, pick, pick)) if l.startswith("primary")], ["primary one", "primary one"])


def test_copies_in_the_clipboard_history(t):
    # What is copied in a terminal is in the clipboard history, as any copy
    # is; a long clipping's row there ends between two characters.
    k = setup(t)
    o = origin(t)
    out = run(t, pts(o, "term;frame;termwait:$;text:echo copy-m''e;key:Return;termwait:copy-me;termlast:$;click:24,52,2;release;key:%s;command:Show the clipboard history;finddump" % k["copy"]))
    t.check("copied in a terminal", out, "pick [] 1 : >copy-me")
    f = t.write("work/wide.txt", "a" + "\u65e5" * 100 + "\n")
    out = run(t, "open:%s;frame;text:yy;command:Show the clipboard history;finddump" % f)
    t.check("a long clipping of wide characters", out, "pick [] 1 : >a" + "\u65e5" * 79 + "\u2026")


def test_wide_characters(t):
    # A double click on the right half of a character two columns wide takes
    # the word it is in; a long title in the tab ends between characters.
    k = setup(t)
    o = origin(t)
    at = lambda col, row: "%d,%d" % (col * 8 + 6, 23 + row * 16 - 8)  # (a column, from 0, and a row, from 1)
    f = t.write("work/wide.sh", "printf 'x \u65e5\u672c\u8a9e y\\n'\n")
    got = [run(t, pts(o, "term;frame;termwait:$;text:sh wide.sh;key:Return;termwait: y;termlast:$;click:%s,2;release;key:%s;command:Show the clipboard history;finddump" % (at(col, 2), k["copy"]))) for col in (2, 5, 7)]
    t.check("the word, from any of its columns", got, ["pick [] 1 : >\u65e5\u672c\u8a9e"] * 3)
    t.write("work/title.sh", "printf '\\033]2;%s\\007titled\\n'\n" % ("\u00e9" * 80))
    out = run(t, "term;frame;termwait:$;text:sh title.sh;key:Return;termwait:titled;termlast:$;frame;tabsdump")
    t.check("a long title: its end, whole characters", "\u2026" + "\u00e9" * 59 in out and "\ufffd" not in out, True)


def test_small_wheel_moves(t):
    # A touchpad's moves of less than a row each add up; turned back, they start again.
    setup(t)
    t.write("work/rows.sh", "i=1; while [ $i -le 40 ]; do echo row $i; i=$((i + 1)); done\n")
    say = "term;frame;termwait:$;text:sh rows.sh;key:Return;termwait:row 40;termlast:$;mouse:300,300;"
    back = lambda script: int((re.search(r" back (\d+)", run(t, say + script + "frame;termdump")) or [0, "0"])[1])
    t.check("ten of a tenth of a notch: a notch's three rows", back("wheel:0.1;" * 11), 3)
    t.check("a notch at once", back("wheel:1;"), 3)
    t.check("less than a row, then the other way: nothing", back("wheel:0.3;wheel:-0.1;wheel:0.3;"), 0)


def test_a_hidden_terminals_report(t):
    # A sanitizer's report in a terminal of the hidden split, another
    # terminal on show: the message's button reads the one it is about.
    setup(t)
    t.write("work/a.c", "int main() { return 0; }\n")
    t.write("work/report.sh", "sleep 1\nprintf \"a.c:1:5: runtime error: signed integer overflow: 1 + 2 cannot be represented in type 'int'\\n\"\n")
    hide = "command:Show or hide the terminal;frame;"
    out = lines(t, "open:%s;frame;" % t.path("work/a.c") + hide + "termwait:$;text:sh report.sh;key:Return;" + hide
                + "term;frame;termwait:$;messagewait:sanitizer;toastclick;frame")
    t.check("read from the one hidden", out[-1], "blit: 1 problem from Terminal, in the Problems tab")


def test_a_file_dropped(t):
    # A file dropped on a terminal: its path typed at the prompt, quoted for
    # the shell where it has to be, a space after it; one after another. In
    # the Python console a string of Python's. On a terminal whose program
    # has ended, it is opened, as anywhere else.
    k = setup(t)
    plain, odd = t.write("work/a.txt", "x\n"), t.write("work/it's $HOME.txt", "x\n")
    got = lines(t, "term;frame;termwait:$;text:ls ;dropfile:%s;dropfile:%s;termwait:HOME.txt;key:Return;termlast:$;termtext" % (plain, odd), size="2800x700")[-1]
    t.check("typed, and read back by the shell as the two files", (got.count("@/work/a.txt"), "No such file" in got), (2, False))
    t.check("quoted", "'@/work/it'\\''s $HOME.txt'" in got, True)
    out = py(t, "workdir:%s;command:Open the Python console;termwait:>>>;text:len(;dropfile:%s;termwait:HOME.txt;text:) * 1000000;key:Return;termwait:%d000000;termtext" % (t.path("work"), odd, len(odd)), size="2000x700")
    t.check("a string in the Python console", any('len("%s" )' % odd in l and "%d000000" % len(odd) in l for l in out), True)
    out = lines(t, "term;frame;termwait:$;text:exit 3;key:Return;termend;frame;dropfile:%s;frame;dump" % plain)
    t.check("one that has ended: opened", "a.txt*" in out[-1] if out else out, True)


def test_typing_broadcast(t):
    # "Broadcast typing to this terminal" on two of them: what is typed in one
    # goes to both (termdump says "broadcast"); "Stop broadcasting typing" ends it.
    setup(t)
    on = "command:Broadcast typing to this terminal (on or off)"
    both = "term;frame;termwait:$;%s;term;frame;termwait:$;%s;text:echo bo''th;key:Return;termwait:both;termlast:$" % (on, on)
    t.check("typed into one, run in the other", run(t, both + ";command:Go to the previous tab;frame;termwait:both;termlast:$;termdump"), "$ echo bo''th|both|$ @2,2 15x74 broadcast")
    t.check("stopped: typed into one only", run(t, both + ";command:Stop broadcasting typing;text:echo on''ly;key:Return;termwait:only;command:Go to the previous tab;frame;termdump"), "$ echo bo''th|both|$ @2,2 15x74")


def test_lines_sent_from_a_file(t):
    # "Send the lines to the terminal": the cursor's line (then the next), or
    # those selected, to the terminal that last had the keyboard, and run.
    setup(t)
    f = t.write("work/cmds.sh", "echo sent-o''ne\necho sent-t''wo\n")
    got = run(t, "open:%s;term;frame;termwait:$;command:Go to the previous tab;frame;command:Send the lines to the terminal;command:Send the lines to the terminal;command:Go to the next tab;frame;termwait:sent-two;termlast:$;termdump" % f)
    t.check("each line run in the terminal", ("sent-one|" in got, "sent-two|" in got), (True, True))


def test_the_projects_environment_in_a_shell(t):
    # A new terminal's shell has the project's environment: the active CMake
    # preset's "environment", the folder's .env, the run configuration's env
    # and envFile; each turned off by its setting.
    setup(t)
    P = t.path("work")
    t.write("work/.env", 'FROM_DOTENV=dot\nexport QUOTED="a b"  \n# a comment\n')
    t.write("work/CMakePresets.json", '{"version": 3, "configurePresets": [{"name": "base", "hidden": true, "environment": {"FROM_PRESET": "base", "PRE2": "two"}},'
            ' {"name": "dev", "inherits": "base", "binaryDir": "${sourceDir}/build/dev", "environment": {"FROM_PRESET": "pre-${presetName}"}}]}\n')
    os.makedirs(t.env["BLIT_CACHE_DIR"], exist_ok=True)
    with open(os.path.join(t.env["BLIT_CACHE_DIR"], "cmake-active"), "w") as f:
        f.write("%s\tbuild/dev\n" % P)
    t.write("work/.blit/run.json", '{"configurations": [{"name": "app", "program": "/bin/echo", "envFile": "run.env", "env": {"FROM_RUN": "run", "OVER": "env"}}]}\n')
    t.write("work/run.env", "FROM_ENVFILE=ef\nOVER=file\n")
    echo = 'text:echo "[$FROM_DOTENV,$QUOTED,$FROM_PRESET,$PRE2,$FROM_RUN,$FROM_ENVFILE,$OVER]";key:Return;termwait:];termlast:$;termdump'

    def said(script):
        out = lines(t, script + ";term;frame;termwait:$;" + echo)
        m = re.findall(r"\[([^\]$]*)\]", out[-1] if out else "")
        return m[-1] if m else out[-1:]

    t.check("the preset's (what it inherits under it), .env's, the run configuration's (its envFile under its env)", said("buildsettle"), "dot,a b,pre-dev,two,run,ef,env")
    t.check("terminal.env_file = false: not .env's", said("lua:blit.opt.terminal.env_file = false;buildsettle"), ",,pre-dev,two,run,ef,env")
    t.check("terminal.env_preset = false: not the preset's", said("lua:blit.opt.terminal.env_preset = false;buildsettle"), "dot,a b,,,run,ef,env")
    t.check("terminal.env_run = false: not the run configuration's", said("lua:blit.opt.terminal.env_run = false;buildsettle"), "dot,a b,pre-dev,two,,,")


def test_paths_printed_by_a_build_elsewhere(t):
    # Cmd+click on a path:line of a file that is not here (a build in a
    # container printed /build/src/...): paths.map's folder, else (paths.auto)
    # the project's file by its last folders; neither: the click is the
    # terminal's, as on what is no place.
    setup(t)
    t.write("work/src/main.c", "int a;\nint b;\nint c;\n")
    t.write("work/lib/util.c", "int u;\nint v;\n")
    t.write("work/out.txt", "/build/src/main.c:3: error\n/opt/x/util.c:2: warning\n")
    out = "term;frame;termwait:$;text:cat out.txt;key:Return;termwait:warning;termlast:$;"
    place = lambda got: re.sub(r" Spaces.*", "", got)  # (the file's language and colours aside)
    t.check("by its last folders (paths.auto)", place(run(t, out + "termclick:main.c:3;frame;statusdump")), "NORMAL src/main.c | Ln 3, Col 1")
    t.check("by paths.map", place(run(t, 'lua:blit.opt.paths.map["/opt/x"] = "lib";' + out + "termclick:util.c:2;frame;statusdump")), "NORMAL lib/util.c | Ln 2, Col 1")
    t.check("paths.auto = false, no map: nothing opens", run(t, "lua:blit.opt.paths.auto = false;" + out + "termclick:main.c:3;frame;statusdump"), "Terminal |")


def test_a_login_shells_environment(t):
    # Started from a desktop's launcher (BLIT_LOGIN_ENV=1 says so here), blit
    # takes the environment a login shell has: its PATH, and the variables it
    # sets that blit was not given; kept for the next start (login-env in the
    # cache), which takes it at once. BLIT_LOGIN_ENV=0: never.
    setup(t)
    t.write("fake-shell", '#!/bin/sh\nwhile [ $# -gt 1 ]; do case "$1" in -c|-lc|-ic) shift; break;; esac; shift; done\nexport FROM_LOGIN=yes PATH="/opt/login/bin:$PATH"\nexec /bin/sh -c "$1"\n', mode=0o755)
    env = {"BLIT_LOGIN_ENV": "1", "SHELL": t.path("fake-shell")}
    echo = 'term;frame;termwait:$;text:echo "[$FROM_LOGIN ${PATH%%:*}]";key:Return;termwait:];termlast:$;termdump'
    t.check("the login shell's variables and PATH, in what blit starts", lines(t, echo, env=env)[-1], r'$ echo "[$FROM_LOGIN ${PATH%%:*}]"|[yes /opt/login/bin]|$ @2,2 15x74')
    with open(t.path("cache", "login-env"), "rb") as f:
        t.check("kept for the next start", b"FROM_LOGIN=yes" in f.read().split(b"\0"), True)
    t.check("BLIT_LOGIN_ENV=0: not taken", lines(t, echo, env=dict(env, BLIT_LOGIN_ENV="0"))[-1].split("|")[1], "[ " + os.environ.get("PATH", "").split(":")[0] + "]")


def test_the_python_console_reloads(t):
    # python.autoreload: a module from the console's folder changed on disk
    # is imported again before the next statement runs (off: as it was).
    setup(t)
    P = t.path("ar")
    at = int(time.time() - 60) * 10**9
    t.write("ar/mod.py", "def f():\n    return 1\n")
    t.write("ar/main.py", "")
    # (Written again in the second it was written in, as long as before.)
    os.utime(P + "/mod.py", ns=(at, at))
    steps = ["import mod, os", 'print("one", mod.f())', "[open('mod.py', 'w').write('def f():\\n    return 2\\n'), os.utime('mod.py', ns=(%d, %d))]" % (at + 5, at + 5), 'print("two", mod.f())']
    steps_again = steps
    # (The prompt after the last line said comes a moment later, or is there.)
    said = lambda got, line: any(line in l.split("|") for l in got)
    script = lambda last: "workdir:%s;open:%s/main.py;command:Open the Python console;termwait:>>>;" % (P, P) + ";".join(
        "text:%s;key:Return;termwait:%s" % (s, w) for s, w in zip(steps, (">>>", "one 1", ">>>", last))) + ";termtext"
    got = py(t, script("two 2"))
    t.check("changed on disk: imported again", said(got, "two 2"), True)
    # (Edited by the very statement after its import: seen at the next.)
    t.write("ar/mod.py", "def f():\n    return 1\n")
    steps = ["mod = [__import__('mod'), open('mod.py', 'w').write('def f():\\n    return 22\\n'), print('writ' + 'ten')][0]", 'print("now", mod.f())']
    got = py(t, "workdir:%s;open:%s/main.py;command:Open the Python console;termwait:>>>;" % (P, P) + ";".join("text:%s;key:Return;termwait:%s" % (s, w) for s, w in zip(steps, ("written", "now 22"))) + ";termtext")
    t.check("edited right after its import: imported again too", said(got, "now 22"), True)
    os.utime(P + "/mod.py", ns=(at, at))
    steps = steps_again
    t.write("ar/mod.py", "def f():\n    return 1\n")
    got = py(t, "lua:blit.opt.python.autoreload = false;" + script("two 1"))
    t.check("python.autoreload off: as it was", said(got, "two 1"), True)


def test_a_matlab_errors_place(t):
    # An error's stack names functions: only one with a file there is a place,
    # as MATLAB's own (interp1) have none in the project.
    setup(t)
    t.write("work/main.m", "x = 1;\ny = 2;\nsmooth(x);\n")
    t.write("work/said.sh", "printf 'Error using interp1 (line 128)\\nSample points must be unique.\\n\\nError in smooth (line 7)\\n    y = interp1(a, b, c);\\n\\nError in main (line 3)\\nsmooth(x);\\n\\n'; echo all said\n")
    read = "term;frame;termwait:$;text:sh said.sh;key:Return;termwait:all said;termlast:$;frame;command:Read the terminal's report as problems;messagewait:(terminal);problemsdump"
    for where, pre in (("here", ""), ("on another machine", "workdir:ssh://box%s;" % t.path("work"))):
        got = "\n".join(lines(t, pre + read))
        t.check(where, ("main.m" in got, "Sample points must be unique" in got, "interp1.m" in got, "smooth.m" in got), (True, True, False, False))


def test_a_folder_not_trusted_and_its_variables(t):
    # The variables a folder's own files set reach its terminals once it is
    # trusted; until then they are left out, which is said once.
    setup(t)
    P = t.path("work")
    t.write("work/.env", "FROM_DOTENV=dot\n")
    t.write("work/.vscode/launch.json", '{ "configurations": [ { "name": "app", "type": "cppdbg", "request": "launch", "program": "/bin/echo", "environment": [ { "name": "FROM_RUN", "value": "run" } ] } ] }\n')
    t.write("work/CMakePresets.json", '{"version": 3, "configurePresets": [{"name": "dev", "binaryDir": "${sourceDir}/build/dev", "environment": {"FROM_PRESET": "preset"}}]}\n')
    os.makedirs(t.env["BLIT_CACHE_DIR"], exist_ok=True)
    with open(os.path.join(t.env["BLIT_CACHE_DIR"], "cmake-active"), "w") as f:
        f.write("%s\tbuild/dev\n" % P)
    echo = "buildsettle;runconfchoose:app;term;frame;termwait:$;text:echo \"[$FROM_DOTENV,$FROM_PRESET,$FROM_RUN]\";key:Return;termwait:];termlast:$;termdump"
    real = {"BLIT_TRUST_PROJECTS": None}  # (not every folder trusted, as the other tests have it)
    said = lambda out: re.findall(r"\[([^\]$]*)\]", [l for l in out if "FROM_DOTENV" in l and "|" in l][-1])
    out = t.once("workdir:%s;%s" % (P, echo), size="1200x600", env=real)
    t.check("not trusted: none of them", said(out), [",,"])
    t.check("said", sum("is not trusted, so its terminals start without the variables of its own files (its CMake preset's, .env's and its run configuration's)" in l for l in out), 1)
    with open(os.path.join(t.env["BLIT_CACHE_DIR"], "trusted-folders"), "w") as f:
        f.write(os.path.realpath(P) + "\n")
    out = t.once("workdir:%s;%s" % (P, echo), size="1200x600", env=real)
    t.check("trusted: all of them", said(out), ["dot,preset,run"])

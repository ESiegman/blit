"""Modal editing through the real event handlers: key presses and typed text
as the window system delivers them, then where that leaves things. (What
each Vim command does to a text is tested key by key in tests/fuzz_buffer.cpp;
this is about the wiring: which keys reach Vim, and what the application
does when Vim asks it to save, close, split.)
"""

import os
import re
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.syntax.grammars.systemverilog = { extensions = { \"sv\" } }\n"


def fresh(t):
    """The files, as they were before any run changed them."""
    t.write("a.txt", "hello world\nsecond line\n    third\n")
    t.write("b.txt", "other\n")
    t.write("c.c", "int x;\n    int y;\n")
    t.write("d.py", "x = 1\n")
    t.write("e.txt", "a.b axb [a.b]\n")
    t.write("f.txt", "a" * 40 + " b\n")
    t.write("n.txt", "".join("line %d\n" % i for i in range(1, 301)))


def setup(t):
    t.init(INIT)


def lines(t, script, file=None, **kw):
    """Every line a run of the script printed, on fresh files."""
    fresh(t)
    return t.once(script, file or t.path("a.txt"), size="1200x700", **kw)


def run(t, script):
    """The last line the script prints (vimdump or dump)."""
    out = lines(t, script)
    return out[-1] if out else ""


def head(t, rel, n=1):
    with open(t.path(rel)) as f:
        return f.read().split("\n")[:n]


def test_shortcuts_on_the_command_line(t):
    # On a Mac, Cmd+V on the : or / line pastes there, the clipboard's first
    # line, and Cmd+X, A, Z and Y do nothing; elsewhere Ctrl's are Vim's
    # (Ctrl-R + pastes). The file behind it is left alone.
    setup(t)
    mac = sys.platform == "darwin"
    paste = "key:cmd+V" if mac else "key:ctrl+R;text:+"
    others = "key:cmd+X;key:cmd+A;key:cmd+Z;key:cmd+Y;" if mac else ""
    got = lines(t, "frame;vim:\"+yy;text::;text:s/;%s;frame;vimline;%sframe;vimline;key:Escape;frame;vimdump;lsptext" % (paste, others))
    t.check("the clipboard's line on the : line", got[0].split(" | ")[0].strip(), ":s/hello world")
    t.check("the others: the line as it was", got[1].split(" | ")[0].strip(), ":s/hello world")
    t.check("the file not changed", got[-1], "hello world / second line /     third / ")
    got = lines(t, "frame;vim:j\"+yiw;text:/;%s;frame;vimline" % paste)
    t.check("on the / line too", got[-1].split(" | ")[0].strip(), "/second")
    got = lines(t, "frame;text::;text:s/;key:cmd+V;key:cmd+X;key:cmd+A;key:cmd+Z;key:cmd+Y;frame;key:Escape;frame;lsptext")
    t.check("none of them changes the file", got[-1], "hello world / second line /     third / ")


def test_normal_insert_visual(t):
    setup(t)
    d = t.dir
    t.check("it starts in Normal mode, on the first character", run(t, "frame;vimdump"), "NORMAL |  | 1:1 | hello world")
    t.check("a typed character is a command, not text", run(t, "frame;text:x;vimdump"), "NORMAL |  | 1:1 | ello world")
    t.check("i, and typing types", run(t, "frame;text:w;text:i;text:big ;vimdump"), "INSERT | -- INSERT -- | 1:11 | hello big world")
    t.check("Esc is back to Normal mode, one character back", run(t, "frame;text:w;text:i;text:big ;key:Escape;vimdump"), "NORMAL |  | 1:10 | hello big world")
    t.check("Return in Insert mode makes a line; k moves up", run(t, "frame;text:A;text:!;key:Return;text:new;key:Escape;text:k;vimdump"), "NORMAL |  | 1:3 | hello world!")
    t.check("Backspace and the arrows in Insert mode", run(t, "frame;text:i;text:ab;key:Backspace;key:Left;text:X;key:Escape;vimdump"), "NORMAL |  | 1:1 | Xahello world")
    t.check("the arrow keys move in Normal mode; dd keeps the column", run(t, "frame;key:Down;key:Right;key:Right;text:d;text:d;vimdump"), "NORMAL |  | 2:3 |     third")
    t.check("Cmd+Z undoes", run(t, "frame;text:d;text:d;key:cmd+Z;vimdump"), "NORMAL |  | 1:1 | hello world")
    t.check("Visual mode", run(t, "frame;text:v;text:e;vimdump"), "VISUAL | -- VISUAL -- | 1:5 | hello world")
    t.check("and an operator on it", run(t, "frame;text:v;text:e;text:d;vimdump"), "NORMAL |  | 1:1 |  world")
    if not t.mac:  # (there Ctrl+Shift is nobody's: Cmd is the editor's)
        t.check("Ctrl+Shift+V in Insert mode pastes, as Ctrl+Shift+C copied", run(t, "frame;key:ctrl+shift+C;text:j;text:i;key:ctrl+shift+V;vimdump;text:!;key:Up;vimdump"), "INSERT | -- INSERT -- | 2:2 | hello world")
        t.check("Ctrl+Shift+A in Insert mode selects all", run(t, "frame;text:i;key:ctrl+shift+A;text:Z;vimdump"), "INSERT | -- INSERT -- | 1:2 | Z")
    t.check("a click puts the cursor on a character", run(t, "frame;clickat:3,9;release;text:x;vimdump"), "NORMAL |  | 3:8 |     thir")
    t.check("a double click selects a word: Visual mode", run(t, "frame;clickat:1,3,2;release;vimdump"), "VISUAL | -- VISUAL -- | 1:5 | hello world")
    t.check("a search being typed shows on the bottom line and moves the cursor", run(t, "frame;text:/;text:lin;vimdump"), "COMMAND | /lin | 2:8 | second line")
    t.check("Return keeps it; n wraps round to it again", run(t, "frame;text:/;text:lin;key:Return;text:n;vimdump"), "NORMAL | search hit BOTTOM, continuing at TOP | 2:8 | second line")
    t.check("Esc gives it up", run(t, "frame;text:/;text:lin;key:Escape;vimdump"), "NORMAL |  | 1:1 | hello world")
    t.check("Cmd+F: / with the word under the cursor on it, selected", run(t, "frame;text:j;text:w;keyof:Find in this file;vimdump"), "COMMAND | /[line] | 2:8 | second line")
    t.check("what is typed takes its place", run(t, "frame;text:j;text:w;keyof:Find in this file;text:th;vimdump"), "COMMAND | /th | 3:5 |     third")
    t.check("Backspace clears it, and the line stays open", run(t, "frame;text:j;text:w;keyof:Find in this file;key:Backspace;vimdump"), "COMMAND | / | 2:8 | second line")
    t.check("an arrow keeps it, to be typed onto", run(t, "frame;text:j;text:w;keyof:Find in this file;key:Right;text:s;vimdump"), "COMMAND | /lines | 2:8 | second line")
    t.check("from Visual mode it is what is selected; Enter looks for it", run(t, "frame;text:v;text:e;keyof:Find in this file;key:Return;vimdump"), "NORMAL | search hit BOTTOM, continuing at TOP | 1:1 | hello world")
    t.check("as it stands: a dot in it is a dot (it is put there as \\.)", run(t, "frame;open:%s/e.txt;text:v;text:2;text:l;keyof:Find in this file;key:Return;vimdump" % d), "NORMAL |  | 1:10 | a.b axb [a.b]")
    t.check("the pattern Cmd+F puts there", run(t, "frame;open:%s/e.txt;text:v;text:2;text:l;keyof:Find in this file;vimdump" % d), r"COMMAND | /[a\.b] | 1:10 | a.b axb [a.b]")
    t.check("a regular expression", run(t, r"frame;text:/;text:s\w\+d;key:Return;vimdump"), "NORMAL |  | 2:1 | second line")
    t.check(":s with groups", run(t, r"frame;text::;text:%s/\(\w\+\) \(\w\+\)/\2 \1/;key:Return;text:g;text:g;vimdump"), "NORMAL |  | 1:1 | world hello")
    t.check("a back-reference", run(t, r"frame;text:/;text:\(l\)\1;key:Return;vimdump"), "NORMAL |  | 1:3 | hello world")
    t.check(":s with a look-behind", run(t, r"frame;text::;text:s/\(hello \)\@<=world/there/;key:Return;vimdump"), "NORMAL |  | 1:1 | hello there")
    t.check(
        "a pattern that takes the backtracker too long says so",
        run(t, r"frame;open:%s/f.txt;text:/;text:\(a*\)*\1b;key:Return;vimdump" % d),
        "NORMAL | E363: The pattern took too long here and was stopped (back-references and look-around are tried one way at a time) | 1:1 | aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa b",
    )
    t.check("Cmd+Option+F, with modes too: replaced, in one step", run(t, "frame;key:cmd+alt+F;text:o;key:Tab;text:0;key:cmd+Return;vimdump"), "NORMAL | Replaced 3 matches | 1:5 | hell0 w0rld")
    t.check("and u takes all of it back", run(t, "frame;key:cmd+alt+F;text:o;key:Tab;text:0;key:cmd+Return;key:Escape;text:u;vimdump"), "NORMAL |  | 1:5 | hello world")
    t.check(":3 goes to line 3, in the same column", run(t, "frame;text::;text:3;key:Return;vimdump"), "NORMAL |  | 3:1 |     third")
    t.check(":%s", run(t, "frame;text::;text:%s/o/0/g;key:Return;vimdump"), "NORMAL | 3 substitutions on 2 lines | 2:1 | sec0nd line")
    t.check("an unknown command says so", run(t, "frame;text::;text:bogus;key:Return;vimdump"), "NORMAL | E492: Not an editor command: bogus | 1:1 | hello world")
    t.check("Ctrl-V: Visual Block mode", run(t, "frame;key:ctrl+V;text:j;text:l;vimdump"), "V-BLOCK | -- VISUAL BLOCK -- | 2:2 | second line")
    t.check("and an operator on the rectangle", run(t, "frame;key:ctrl+V;text:j;text:l;text:d;text:j;vimdump"), "NORMAL |  | 2:1 | cond line")
    t.check("I in a block types on every line of it", run(t, "frame;key:ctrl+V;text:j;text:I;text:# ;key:Escape;text:j;vimdump"), "NORMAL |  | 2:1 | # second line")
    t.check("Ctrl-O goes back to where a long move started", run(t, "frame;text:G;key:ctrl+O;vimdump"), "NORMAL |  | 1:1 | hello world")
    t.check("and Tab (Ctrl-I) forward again", run(t, "frame;text:G;key:ctrl+O;key:Tab;vimdump"), "NORMAL |  | 3:1 |     third")


def test_the_daily_commands_keys(t):
    # The daily commands' keys in Normal mode (g and a capital Vim leaves
    # free), named in the command search beside the commands they run.
    setup(t)
    d = t.dir
    # (Once the project has been looked through: until then no command is
    # kept from the search for want of a target, and a GPU's would be here.)
    import re

    # (The first few: others that match the words come and go with new commands.)
    got = run(t, "frame;buildsettle;key:cmd+shift+p;text:stage the change at;finddump")
    got = re.sub(r" Git: Show the old text.*", "", re.sub(r" [0-9]* : >", " : >", got, count=1), count=1)
    t.check("gS: stage the change at the cursor", got, "commands [stage the change at] : >Git: Stage the change at the cursor (gS) Git: Unstage the change at the cursor Git: Show all the changes")
    t.check("gL: the file's history", run(t, "frame;key:cmd+shift+p;text:the file's history;finddump"), "commands [the file's history] 2 : >Git: The file's history (gL) Show the file's local history")

    got = run(t, "frame;key:cmd+shift+p;text:run the tests;finddump")
    got = re.sub(r" Run the (failed|tests with|tests in this).*", "", re.sub(r" [0-9]* : >", " : >", got, count=1), count=1)  # (the first: the others after it, as they come)
    t.check("gX: run the tests", got, "commands [run the tests] : >Run the tests (gX)")
    t.check("gC: reconnect", run(t, "frame;key:cmd+shift+p;text:reconnect;finddump"), "commands [reconnect] 1 : >Reconnect to the servers that dropped (gC)")
    t.check("with nothing to stage, no history, no tests and no server, nothing moves", run(t, "frame;vim:gSgLgXgC;vimdump"), "NORMAL |  | 1:1 | hello world")
    t.check("the jump list is kept while another file is in front", run(t, "frame;text:G;open:%s/b.txt;key:cmd+1;key:ctrl+O;vimdump" % d), "NORMAL |  | 1:1 | hello world")
    t.check("a mark stays with its line when lines are added above", run(t, "frame;text:j;text:m;text:a;text:g;text:g;text:O;text:new;key:Escape;text:G;text:';text:a;vimdump"), "NORMAL |  | 3:1 | second line")
    t.check("Ctrl-T in Insert mode indents the line", run(t, "frame;text:i;key:ctrl+T;text:x;key:Escape;vimdump"), "NORMAL |  | 1:5 |     xhello world")
    t.check("Tab in Insert mode puts in the file's indentation: spaces to the next level", run(t, "frame;open:%s/d.py;text:o;key:Tab;text:y;key:Tab;text:z;key:Escape;vimdump" % d), "NORMAL |  | 2:9 |     y   z")
    t.check("and in Replace mode Backspace takes it back out", run(t, "frame;text:l;text:R;key:Tab;text:X;key:Backspace;key:Backspace;key:Backspace;key:Backspace;key:Escape;vimdump"), "NORMAL |  | 1:1 | hello world")


def typed(t, rel, script):
    """The file after the script and a save, its lines joined by "|" (a tab shown as ">")."""
    fresh(t)
    t.write("m.sv", "module m;\nendmodule\n")
    t.write("l.lua", "if x then\nend\n")
    t.once("frame;%s;save" % script, t.path(rel), size="1200x700")
    with open(t.path(rel)) as f:
        return f.read().replace("\t", ">").replace("\n", "|")


def test_indentation_as_typed(t):
    setup(t)
    t.check(
        "Python: Enter after a colon goes a level in, after return a level out; else and ] go out",
        typed(t, "d.py", "text:o;text:def f(rows):;key:Return;text:for r in rows:  # each;key:Return;text:if r:;key:Return;text:return 1;key:Return;text:else:;key:Return;text:pass;key:Return;text:y = [;key:Return;text:1,;key:Return;text:];key:Escape"),
        "x = 1|def f(rows):|    for r in rows:  # each|        if r:|            return 1|        else:|            pass|        y = [|            1,|        ]|",
    )
    t.check("C: after { a level in, } a level out; o goes in as Enter does", typed(t, "c.c", "text:o;text:if (x) {;key:Return;text:y();key:Return;text:};key:Escape;text:k;text:o;text:z;key:Escape"), "int x;|if (x) {|    y()|    z|}|    int y;|")
    t.check("blanks typed in front of a closer stay", typed(t, "c.c", "text:o;text:};key:Escape;text:I;text:  ;key:Escape"), "int x;|  }|    int y;|")
    t.check(
        "Lua: then, do and function open; end closes (Enter after it, or Esc)",
        typed(t, "l.lua", "text:o;text:for i = 1, 3 do;key:Return;text:f(i);key:Return;text:end;key:Return;text:g = function();key:Return;text:return 1;key:Return;text:end;key:Escape"),
        "if x then|    for i = 1, 3 do|        f(i)|    end|    g = function()|        return 1|    end|end|",
    )
    t.check(
        "Lua: a function closed on its line, or in a string, opens nothing",
        typed(
            t,
            "l.lua",
            'text:o;text:table.sort(t, function(a, b) return a < b end);key:Return;text:blit.map("n", "x", function() blit.feed("y") end);key:Return;text:print("no function here");key:Return;text:if ok then f(function() g() end);key:Return;text:h();key:Escape',
        ),
        'if x then|    table.sort(t, function(a, b) return a < b end)|    blit.map("n", "x", function() blit.feed("y") end)|    print("no function here")|    if ok then f(function() g() end)|        h()|end|',
    )
    t.check(
        "SystemVerilog: begin and case open, endcase and end close",
        typed(t, "m.sv", "text:o;text:always_comb begin;key:Return;text:unique case (s);key:Return;text:0: y = 1;key:Return;text:endcase ;key:Return;text:end else begin;key:Return;text:y = 0;key:Return;text:end;key:Escape"),
        "module m;|    always_comb begin|        unique case (s)|            0: y = 1|        endcase |    end else begin|        y = 0|    end|endmodule|",
    )
    t.check("a language chosen for the file: its rules from then on", typed(t, "b.txt", "text:A;key:Return;key:Escape;statusclick:Plain;text:python;key:Return;text:A;text:if y:;key:Return;text:z;key:Escape"), "other|if y:|    z|")


def test_motions_views_and_comments(t):
    setup(t)
    d = t.dir
    t.check("a search as an operator's motion", run(t, "frame;text:d;text:/;text:wor;key:Return;vimdump"), "NORMAL |  | 1:1 | world")
    t.check("a search in Visual mode moves the end of the selection", run(t, "frame;text:v;text:/;text:wor;key:Return;vimdump"), "VISUAL | -- VISUAL -- | 1:7 | hello world")
    t.check("G keeps the column (here the end of the line), as Neovim does", run(t, "frame;text:$;text:G;vimdump"), "NORMAL |  | 3:9 |     third")
    t.check("a search's match out of view is shown a third of the way down", run(t, "frame;open:%s/n.txt;text:/;text:line 150;key:Return;rowsdump:1" % d), "rows | line 145")
    t.check("above the view too", run(t, "frame;open:%s/n.txt;text:G;text:?;text:line 200;key:Return;rowsdump:1" % d), "rows | line 195")
    t.check("a move that is no jump takes the view only as far as it must", run(t, "frame;open:%s/n.txt;text:3;text:0;text:j;rowsdump:1" % d), "rows | line 14")
    t.check("editor.scrolloff keeps lines in view past the cursor", run(t, "frame;open:%s/n.txt;lua:blit.opt.editor.scrolloff = 3;text:3;text:0;text:j;rowsdump:1" % d), "rows | line 17")
    t.check("Backspace goes back onto the line before", run(t, "frame;text:j;key:Backspace;vimdump"), "NORMAL |  | 1:11 | hello world")
    t.check("and Space on to the next (Space is Vim's: the menu is on \\)", run(t, "frame;text:$;text: ;vimdump"), "NORMAL |  | 2:1 | second line")
    t.check("\\ opens the command menu by default", run(t, "frame;text:\\;leader:?")[:3], "\\: ")
    t.check("editor.leader none: \\ is Vim's again (the menu does not open)", run(t, 'lua:blit.opt.editor.leader = "none";frame;text:\\;leader:?'), "closed")
    oe = lambda script: run(t, 'lua:blit.opt.editor.leader = "\u00f6";frame;' + script)
    t.check("a key past ASCII opens it too", oe("text:\u00f6;leader:?")[:3], "\u00f6: ")
    t.check("the leader's keys are all commands the search has", run(t, "frame;leadercheck"), "leader ok")
    # (With the side panel open, a wide one: the card in the room beside it, not off the window's right edge.)
    box = run(t, "frame;lua:blit.opt.panel.width = 55;command:Show or hide the side panel;frame;text:\\;frame;leader:box")
    nums = [int(n) for n in box.split(" | height")[0].replace("card ", "").replace(" | room ", "-").replace(" | window ", "-").split("-")] if box.startswith("card ") else [0, 1, 1, 0, 0]
    t.check("the menu beside a wide side panel: in the room beside it (%s)" % box, nums[0] >= nums[2] and nums[1] <= nums[3] <= nums[4], True)
    # (A group of more keys than a short window has room for: a page at a time, the card inside the window.)
    short = lambda script: (fresh(t), (t.once(script, t.path("a.txt"), size="1000x500") or [""])[-1])[1]
    box = short("frame;lua:blit.opt.panel.width = 55;command:Show or hide the side panel;frame;text:\\;text:g;frame;leader:box")
    m = re.search(r"height (-?[0-9]+)-([0-9]+) of ([0-9]+) \| page 1 of ([0-9]+)", box)
    t.check("a long group in a short window: inside it, in pages (%s)" % box, bool(m) and int(m.group(1)) >= 0 and int(m.group(2)) <= int(m.group(3)) and int(m.group(4)) > 1, True)
    box = short("frame;lua:blit.opt.panel.width = 55;command:Show or hide the side panel;frame;text:\\;text:g;frame;key:Tab;frame;leader:box")
    t.check("Tab: its next page", " | page 2 of " in box, True)
    t.check("gcc in a file with no comment markers says so", run(t, "frame;text:g;text:c;text:c;vimdump"), "NORMAL | Option 'commentstring' is empty. | 1:1 | hello world")
    t.check("gcc in a C file", run(t, "frame;open:%s/c.c;text:g;text:c;text:c;vimdump" % d), "NORMAL |  | 1:1 | // int x;")
    t.check("gc with a motion: the markers line up", run(t, "frame;open:%s/c.c;text:g;text:c;text:j;text:j;vimdump" % d), "NORMAL |  | 2:1 | //     int y;")
    t.check("gc in Visual mode, in Python", run(t, "frame;open:%s/d.py;text:V;text:g;text:c;vimdump" % d), "NORMAL |  | 1:1 | # x = 1")
    t.check("[b is the tab before", run(t, "frame;open:%s/b.txt;text:[;text:b;dump" % d), ">[a.txt* b.txt]")
    t.check("[B the first, ]b the next", run(t, "frame;open:%s/b.txt;open:%s/c.c;text:[;text:B;text:];text:b;dump" % (d, d)), ">[a.txt b.txt* c.c]")
    t.check("]d with no diagnostics says so", run(t, "frame;text:];text:d;vimdump"), "NORMAL | No diagnostics in this file | 1:1 | hello world")


def test_diagnostics(t):
    # Diagnostics, from the test language server next to the editor (it marks the words ERROR, WARN, INFO and HINT).
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    if not os.access(fake, os.X_OK):
        t.skip("no blit_fakelsp beside blit")
    lsp = t.write("lsp.lua", 'blit.opt.git.enabled = false\nblit.opt.lsp.servers.fake = { command = { "%s", "--utf8" }, languages = { "cpp" } }\n' % fake)
    t.write("e.cpp", "int a;\nint b; // an ERROR here\nint c;\nint d; // and a WARN\n")

    def diag(script):
        out = t.once("ready;diagwait;frame;%s;vimdump" % script, t.path("e.cpp"), size="1200x700", env={"BLIT_INIT": lsp})
        return out[-1] if out else ""

    t.check("]d goes to the next diagnostic", diag("text:];text:d"), "NORMAL |  | 2:14 | int b; // an ERROR here")
    t.check("and to the one after", diag("text:];text:d;text:];text:d"), "NORMAL |  | 4:17 | int d; // and a WARN")
    t.check("going round at the end of the file (the server puts one on the first line too)", diag("text:];text:d;text:];text:d;text:];text:d"), "NORMAL |  | 1:1 | int a;")
    t.check("and on from there", diag("text:];text:d;text:];text:d;text:];text:d;text:];text:d"), "NORMAL |  | 2:14 | int b; // an ERROR here")
    t.check("[d goes back, round the start", diag("text:[;text:d"), "NORMAL |  | 4:17 | int d; // and a WARN")
    t.check("]D is the last, and Ctrl-O comes back from it", diag("text:];text:D;key:ctrl+O"), "NORMAL |  | 1:1 | int a;")


def gf(t, script, file=None):
    """The last two lines of a run from the file's folder, joined by " ":
    beside the file first, then the working folder; a name in neither is
    said so. (FILE as named.)"""
    fresh(t)
    t.write("gf/sh/include/common.glsl", "float x;\nfloat y;\n")
    t.write("gf/sh/a.frag", '#version 450\n#include "include/common.glsl"\n#include "missing.h"\nsh/include/common.glsl:2: here\ninclude\n')
    os.makedirs(t.path("gf/include"), exist_ok=True)
    out = t.once("workdir:%s;frame;%s;vimdump;dump" % (t.path("gf"), script), file or t.path("gf/sh/a.frag"), size="1200x700", cwd=t.path("gf/sh"))
    return "".join(l + " " for l in out[-2:])


def test_what_vim_asks_of_the_application(t):
    setup(t)
    d = t.dir
    out = lines(t, "frame;text:x;text::;text:w;key:Return;vimdump")
    t.check(":w saves", "%s / %s" % (out[-1] if out else "", head(t, "a.txt")[0]), "NORMAL |  | 1:1 | ello world / ello world")
    out = lines(t, "frame;text:x;text::;text:w|noh;key:Return;vimdump;tabsdump")
    got = "".join(l + " " for l in out[-2:]) + "/ %s %d" % (head(t, "a.txt")[0], sum("noh" in n for n in os.listdir(d)))
    t.check(":w|noh: two commands, the file written (no file named noh)", got, "NORMAL |  | 1:1 | ello world a.txt / ello world 0")
    out = lines(t, "frame;text:x;text::;text:noh|w;key:Return;vimdump")
    t.check("and the other way round", "%s / %s" % (out[-1], head(t, "a.txt")[0]), "NORMAL |  | 1:1 | ello world / ello world")
    t.check(":s with | after its flags: both run", run(t, "frame;text::;text:s/l/L/g|s/o/0/g;key:Return;vimdump"), "NORMAL | 3 substitutions on 1 line | 1:1 | heLL0 w0rLd")
    t.check("the first failing stops the rest", run(t, "frame;text::;text:s/zzz/y/|s/o/0/g;key:Return;vimdump"), "NORMAL | E486: Pattern not found: zzz | 1:1 | hello world")
    t.check("while | inside the pattern is the pattern's", run(t, r"frame;text::;text:s/x\|w/0/;key:Return;vimdump"), "NORMAL |  | 1:1 | hello 0orld")
    out = lines(t, "frame;text:x;text:j;text::;text:e!;key:Return;text:k;vimdump;tabsdump;statusdump")
    t.check(":e! reads the file again, its changes dropped (no new tab)", " ".join(l[:40] for l in out[-3:]).rstrip(" "), "NORMAL |  | 1:1 | hello world a.txt NORMAL a.txt | Ln 1, Col 1 Spaces: 4 LF")
    t.check(":e opens a file in a tab", run(t, "frame;text::;text:e b.txt;key:Return;dump"), ">[a.txt b.txt*]")
    out = lines(t, "frame;text::;text:saveas sv.txt;key:Return;tabsdump")
    t.check(":saveas NAME: written there, the tab that file", "%s / %s" % (out[-1], head(t, "sv.txt")[0] if os.path.exists(t.path("sv.txt")) else "none"), "sv.txt / hello world")
    t.check("gf on a quoted include: the file beside the one it is in", gf(t, "text:j;text:$;text:h;text:h;text:gf"), "NORMAL |  | 1:1 | float x; >[a.frag common.glsl*] ")
    t.check("a name found nowhere is said so, and no tab is opened", gf(t, "text:j;text:j;text:$;text:h;text:h;text:gf"), 'NORMAL | No file missing.h | 3:18 | #include "missing.h" >[a.frag*] ')
    t.check("nor for a folder (include is one, in the working folder)", gf(t, "text:G;text:gf"), "NORMAL | No file include | 5:1 | include >[a.frag*] ")
    t.check("path:line, from the working folder, at that line", gf(t, "text:4;text:G;text:gf"), "NORMAL |  | 2:1 | float y; >[a.frag common.glsl*] ")
    t.check(":e in a folder that is not there: a new file, its folder made when it is saved", gf(t, "text::;text:e /nonexistent/dir/x.c;key:Return"), "NORMAL | A new file: its folder is made when it is saved | 1:1 |  >[a.frag x.c*] ")
    t.check("and beside it when it was named from its own folder (blit a.frag)", gf(t, "text:j;text:$;text:h;text:h;text:gf", "a.frag"), "NORMAL |  | 1:1 | float x; >[a.frag common.glsl*] ")
    t.check("gT goes to the tab before", run(t, "frame;text::;text:e b.txt;key:Return;text:g;text:T;dump"), ">[a.txt* b.txt]")
    t.check(":q closes the tab", run(t, "frame;text::;text:e b.txt;key:Return;text::;text:q;key:Return;dump"), ">[a.txt*]")
    t.check(":q! closes without asking; the last tab leaves a new file", run(t, "frame;text:x;text::;text:q!;key:Return;dump"), ">[untitled*]")
    t.check("Ctrl-W v splits, the file shown in both (as Vim does)", run(t, "frame;key:ctrl+W;text:v;dump"), "H([a.txt*] | >[a.txt*])0.50")
    t.check("Ctrl-W h gives the keyboard to the split on the left", run(t, "frame;key:ctrl+W;text:v;key:ctrl+W;text:h;dump"), "H(>[a.txt*] | [a.txt*])0.50")
    t.check("Ctrl-W s splits below, Ctrl-W c closes it again", run(t, "frame;key:ctrl+W;text:s;key:ctrl+W;text:c;dump"), ">[a.txt*]")
    t.check("in Insert mode Ctrl-W deletes a word, and v and h are letters", run(t, "frame;text:i;text:typed;key:ctrl+W;text:v;key:ctrl+W;text:h;vimdump"), "INSERT | -- INSERT -- | 1:2 | hhello world")
    t.check("another file comes to the front: Normal mode there", run(t, "frame;text:i;text:abc;open:%s/b.txt;text:x;vimdump" % d), "NORMAL |  | 1:1 | ther")
    mod = "cmd" if sys.platform == "darwin" else "ctrl"
    t.check("a chord on a key that edits changes nothing in Normal mode (Cmd+Return, Cmd+Backspace)", run(t, "frame;text:l;key:%s+Return;key:%s+Backspace;key:%s+Delete;text:g;text:g;vimdump" % (mod, mod, mod)), "NORMAL |  | 1:2 | hello world")
    t.check("and the one left behind was left in Normal mode too", run(t, "frame;text:i;text:abc;open:%s/b.txt;key:cmd+1;vimdump" % d), "NORMAL |  | 1:3 | abchello world")


def test_a_name_that_is_another_file_s(t):
    # :w NAME and :saveas NAME do not write over another file without a "!".
    setup(t)
    exists = "E13: File exists (add ! to override)"

    def told(command, more=""):
        out = lines(t, "frame;text:x;text::;text:%s;key:Return;vimdump;settle;%stabsdump" % (command, more))
        return [l for l in out if l.startswith("NORMAL |")][-1].split(" | ")[1], out[-1], head(t, "b.txt")[0]

    t.check(":w NAME of a file that is there: refused, nothing written", told("w b.txt"), (exists, "a.txt", "other"))
    t.check(":saveas NAME too", told("saveas b.txt"), (exists, "a.txt", "other"))
    t.check("and by another way to say its name", told("w ./c/../b.txt"), (exists, "a.txt", "other"))
    t.check(":w! NAME writes over it", told("w! b.txt"), ("", "b.txt", "ello world"))
    t.check(":saveas! NAME too", told("saveas! b.txt"), ("", "b.txt", "ello world"))
    os.makedirs(t.path("folder"), exist_ok=True)
    t.check("a folder's name", told("w! folder")[1:], ("a.txt", "other"))
    t.check("its own name: a plain :w", (told("w a.txt"), head(t, "a.txt")[0]), (("", "a.txt", "other"), "ello world"))
    t.check("or ./ and its own name", (told("w ./a.txt"), head(t, "a.txt")[0]), (("", "a.txt", "other"), "ello world"))
    fresh(t)
    b = t.blit(t.path("a.txt"), size="1200x700")
    b("frame;text:x")
    t.write("a.txt", "another program's\n")
    os.utime(t.path("a.txt"), (1, 1))
    got = b.last("text::;text:w ./a.txt;key:Return;settle;frame;finddump")
    t.check("which asks, as :w does, where the file changed on disk", (got.split(" 3 :")[0], head(t, "a.txt")[0]), ("pick [] (a.txt changed on disk since it was read here)", "another program's"))


def test_one_file_one_tab(t):
    # However its name is typed: with ./ or ../, or from / with them.
    setup(t)
    d = t.dir
    os.makedirs(t.path("sub"), exist_ok=True)
    os.makedirs(t.path("far/in"), exist_ok=True)
    if not os.path.lexists(t.path("link")):
        os.symlink("far/in", t.path("link"))
    t.write("far/up.txt", "beside the folder\n")
    e = "text::;text:e %s;key:Return;"
    got = run(t, "frame;" + e % "b.txt" + e % "./b.txt" + e % "sub/../b.txt" + e % (d + "//sub/./../b.txt") + e % "../%s/a.txt" % os.path.basename(d) + "dump")
    t.check(":e", got, ">[a.txt* b.txt]")
    t.check("a split of it: the same document", run(t, "frame;text:x;text::;text:vs ./a.txt;key:Return;vimdump"), "NORMAL |  | 1:1 | ello world")
    t.check("link/.. is the folder above the link's own", run(t, "frame;" + e % "link/../up.txt" + "vimdump"), "NORMAL |  | 1:1 | beside the folder")
    t.check(":cd, then :e from there", run(t, "frame;text::;text:cd sub/..;key:Return;" + e % "./a.txt" + "dump"), ">[a.txt*]")


def test_with_modal_off(t):
    # With modal off it is the editor it was.
    setup(t)
    t.init("blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n")
    out = lines(t, "frame;text:x;key:End;text:!;save")
    t.check("modal = false: typing types", (out[-1] if out else "") + head(t, "a.txt")[0], "xhello world!")
    out = lines(t, "frame;key:Tab;text:x;key:Down;key:Down;key:Home;key:Tab;save")
    t.check("modal = false: Tab puts in the file's indentation too", (out[-1] if out else "") + "".join(l + "|" for l in head(t, "a.txt", 3)), "    xhello world|second line|        third|")


def test_the_command_menu_without_modes(t):
    # The \ menu with modal off: its chord opens it (and shuts it), keys
    # and clicks take its rows, Vim's own rows are left out, and the
    # toolbar's button opens it too.
    setup(t)
    t.init("blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n")
    t.check("Cmd+; (Ctrl+; off a Mac) opens it", run(t, "frame;key:cmd+semicolon;leader:?")[:3], "\\: ")
    t.check("...and again shuts it", run(t, "frame;key:cmd+semicolon;key:cmd+semicolon;leader:?"), "closed")
    t.check("the letters typed are its keys, not the text's", run(t, "frame;key:cmd+semicolon;text:f;leader:?").startswith("\\f: "), True)
    lines(t, "frame;key:cmd+semicolon;text:u;text:+;save")
    t.check("...none of them typed into the text (u + makes the text bigger)", head(t, "a.txt")[0], "hello world")
    t.check("Vim's rows are left out with modes off", " ww=" in run(t, "frame;key:cmd+semicolon;text:w;leader:?"), False)
    t.check("a click on a row goes into its group", run(t, "frame;key:cmd+semicolon;frame;leaderclick:g;leader:?").startswith("\\g: "), True)
    t.check("a click on the heading's first key goes back to the top", run(t, "frame;key:cmd+semicolon;text:g;frame;leaderclick:;leader:?")[:3], "\\: ")
    # (A row on the menu's first page, however many pages the window makes of it.)
    t.check("a click on a command's row runs it (u e: the side panel)", run(t, "frame;key:cmd+semicolon;text:u;frame;leaderclick:e;leader:?"), "closed")
    t.check("a click outside the card shuts it", run(t, "frame;key:cmd+semicolon;frame;click:5,300;leader:?"), "closed")
    studio = [l for l in lines(t, "frame;studiodump") if " | commands@" in l]
    at = studio[-1].split(" | commands@")[1].split(" |")[0] if studio else "0,0"
    t.check("the toolbar's button opens it", run(t, "frame;click:%s;leader:?" % at)[:3], "\\: ")
    t.check("every command has a key in it, and every key a command", run(t, "frame;leadercheck"), "leader ok")


def test_ex_commands_of_the_application(t):
    """Milestone 13's Ex side through the application: <C-^>, :! and its
    kin run by the shell, the lists, 'ignorecase' from the settings."""
    setup(t)
    d = t.dir
    t.check("<C-^>: the file shown before", run(t, "frame;text::;text:e b.txt;key:Return;key:ctrl+6;dump"), ">[a.txt* b.txt]")
    t.check("and back again", run(t, "frame;text::;text:e b.txt;key:Return;key:ctrl+6;key:ctrl+6;dump"), ">[a.txt b.txt*]")
    t.check(":e # is the same", run(t, "frame;text::;text:e b.txt;key:Return;text::;text:e #;key:Return;dump"), ">[a.txt* b.txt]")
    t.check("with none yet it says so", run(t, "frame;key:ctrl+6;vimdump"), "NORMAL | E23: No alternate file | 1:1 | hello world")
    t.check("a count: that tab", run(t, "frame;text::;text:e b.txt;key:Return;text:1;key:ctrl+6;dump"), ">[a.txt* b.txt]")
    out = lines(t, "frame;text::;text:%!LC_ALL=C sort -r;key:Return;settle;vimdump;text:j;vimdump;text:j;vimdump")
    t.check(":%!CMD: the lines through it, in their place", " / ".join(out[-3:]), "NORMAL | 3 lines filtered | 1:1 | second line / NORMAL |  | 2:1 | hello world / NORMAL |  | 3:1 |     third")
    t.check("one step to undo", run(t, "frame;text::;text:%!LC_ALL=C sort -r;key:Return;settle;text:u;vimdump"), "NORMAL |  | 1:1 | hello world")
    t.check("the ! operator: !jCMD", run(t, "frame;text:!;text:j;vimdump"), "COMMAND | :.,.+1! | 1:1 | hello world")
    t.check("and what it does", run(t, "frame;text:!;text:j;text:tr a-z A-Z;key:Return;settle;vimdump"), "NORMAL | 2 lines filtered | 1:1 | HELLO WORLD")
    t.check("!! on a line", run(t, "frame;text:j;text:!!;text:rev;key:Return;settle;vimdump"), "NORMAL | 1 line filtered | 2:1 | enil dnoces")
    t.check(":!CMD that prints a line: on the bottom line", run(t, "frame;text::;text:!echo hi there;key:Return;settle;vimdump"), "NORMAL | hi there | 1:1 | hello world")
    t.check("more: in a box", run(t, "frame;text::;text:!printf 'a\\nb\\n';key:Return;settle;floatdump"), ":!printf 'a\\nb\\n' / a / b")
    t.check("in the file's folder", run(t, "frame;text::;text:!ls b.txt;key:Return;settle;vimdump"), "NORMAL | b.txt | 1:1 | hello world")
    t.check("a failure says how it ended", run(t, "frame;text::;text:!exit 3;key:Return;settle;vimdump"), "NORMAL | shell returned 3 | 1:1 | hello world")
    t.check(":r !CMD: under the line", run(t, "frame;text::;text:r !echo new;key:Return;settle;vimdump;text:k;vimdump"), "NORMAL |  | 1:1 | hello world")
    out = lines(t, "frame;text::;text:r !echo new;key:Return;settle;vimdump")
    t.check(":r ! leaves the cursor on what came", out[-1], "NORMAL | 1 line read | 2:1 | new")
    # What a filter gives back is the text's, every byte but the line ends.
    def filtered(data, cmd):
        with open(t.path("bytes.txt"), "wb") as f:
            f.write(data)
        t.once("frame;text::;text:%s;key:Return;settle;save;frame" % cmd, t.path("bytes.txt"), size="1200x700")
        with open(t.path("bytes.txt"), "rb") as f:
            return f.read()
    odd = b"a\rb\x0cc\x1b[1md\x08e\nend\n"
    t.check(":%!CMD: control characters and a \\r in a line stay", filtered(odd, "%!cat"), odd)
    t.check(":%!CMD in a file of CRLF lines: they stay so", filtered(b"b\r\na\r\n", "%!LC_ALL=C sort"), b"a\r\nb\r\n")
    t.check(":%!CMD that gives CRLF lines to another file: its own line ends", filtered(b"a\nb\n", "%!awk '{printf \"%s\\r\\n\", $0}'"), b"a\nb\n")
    t.check(":w !CMD: the file's lines given to it, nothing written", run(t, "frame;text:x;text::;text:w !grep -c ^;key:Return;settle;vimdump"), "NORMAL | 3 | 1:1 | ello world")
    t.check(":ls", run(t, "workdir:%s;frame;text::;text:e b.txt;key:Return;text:x;text::;text:ls;key:Return;floatdump" % d),
            "Buffers / " + ('  1 #   "a.txt"'.ljust(40) + "line 1") + " / " + ('  2 %a+ "b.txt"'.ljust(40) + "line 1"))
    t.check(":reg", run(t, "frame;text:y;text:w;text:j;text:d;text:d;text::;text:reg;key:Return;floatdump"),
            'Registers / Type Name Content /   l  ""   second line^J /   c  "0   hello  /   l  "1   second line^J /   c  ":   reg')
    t.check(":reg with names: only those", run(t, "frame;text:y;text:w;text::;text:reg 0;key:Return;floatdump"), 'Registers / Type Name Content /   c  "0   hello ')
    t.check(":marks", run(t, "frame;text:j;text:m;text:a;text::;text:marks a;key:Return;floatdump"), "Marks / mark line  col file/text /  a      2    0 second line")
    t.check(":jumps", run(t, "frame;text:G;text:g;text:g;text::;text:jumps;key:Return;floatdump"),
            "Jumps /  jump line  col file/text /     2     1    0 hello world /     1     3    0     third / >")
    t.check(":set ic: a search in either case", run(t, "frame;text::;text:set ic;key:Return;text:/;text:SECOND;key:Return;vimdump"), "NORMAL |  | 2:1 | second line")
    t.check("off, as Vim has it", run(t, "frame;text:/;text:SECOND;key:Return;vimdump"), "NORMAL | E486: Pattern not found: SECOND | 1:1 | hello world")
    t.check(":set scs with it", run(t, "frame;text::;text:set ic scs;key:Return;text:/;text:Second;key:Return;vimdump"), "NORMAL | E486: Pattern not found: Second | 1:1 | hello world")
    t.check(":g and :normal through the application", run(t, "frame;text::;text:g/l/normal A!;key:Return;text:g;text:g;vimdump"), "NORMAL |  | 1:12 | hello world!")



def test_command_line_preview_and_completion(t):
    """:s shows what each match on show would become while it is typed;
    Tab completes a command's name and a file's."""
    setup(t)
    d = t.dir
    t.check(":s's preview: each match, and after it what it becomes", run(t, "frame;text::;text:%s/o/0/g;rowsdump:3"), "rows | hello0 wo0rld | seco0nd line |     third")
    t.check("only on its lines, the first match of each without g", run(t, "frame;text::;text:2,3s/i/I/;rowsdump:3"), "rows | hello world | second liIne |     thiIrd")
    t.check("a match that would go", run(t, "frame;text::;text:s/l//g;rowsdump:1").replace("#", "~"), "rows | hel~l~o worl~d")
    t.check("nothing changed by it, and Esc leaves it all", run(t, "frame;text::;text:s/o/0/;key:Escape;rowsdump:1;vimdump"), "NORMAL |  | 1:1 | hello world")
    t.check("Enter does it", run(t, "frame;text::;text:s/o/0/;key:Return;rowsdump:1"), "rows | hell0 world")
    t.check(":g's matches lit as it is typed", run(t, "frame;text::;text:g/sec;vimdump"), "COMMAND | :g/sec | 1:1 | hello world")
    t.check("Tab: a command's name", run(t, "frame;text::;text:sor;key:Tab;vimdump"), "COMMAND | :sort | 1:1 | hello world")
    t.check("again: the next that fits", run(t, "frame;text::;text:no;key:Tab;key:Tab;vimdump"), "COMMAND | :normal | 1:1 | hello world")
    t.check("after a range", run(t, "frame;text::;text:%sor;key:Tab;vimdump"), "COMMAND | :%sort | 1:1 | hello world")
    t.check("a file's name, from the project's folder", run(t, "workdir:%s;frame;text::;text:e b.t;key:Tab;vimdump" % d), "COMMAND | :e b.txt | 1:1 | hello world")
    os.makedirs(t.path("sub"), exist_ok=True)
    t.write("sub/inner.txt", "x\n")
    t.check("a folder with / after it, to go on into", run(t, "workdir:%s;frame;text::;text:e su;key:Tab;key:Tab;vimdump" % d), "COMMAND | :e sub/ | 1:1 | hello world")
    # :b's tabs: a name there are two of with its folder; that name alone then says the tab.
    t.write("deep/b.txt", "in deep\n")
    t.write("deep/far.txt", "far\n")
    tabs = "open:%s/b.txt;open:%s/deep/b.txt;open:%s/deep/far.txt;frame;text::;" % (d, d, d)
    t.check("Tab after :b: a tab's name", run(t, tabs + "text:b fa;key:Tab;vimdump").split(" | ")[1], ":b far.txt")
    t.check("a piece of its path: as much of it as names it alone", run(t, tabs + "text:sb ep/b;key:Tab;vimdump").split(" | ")[1], ":sb deep/b.txt")
    t.check("and Enter goes there", run(t, tabs + "text:b b.t;key:Tab;key:Tab;key:Return;frame;vimdump").split(" | ")[3], "in deep")
    # (A comma: the letters alone can be in the test's folder, whose name is random.)
    t.check("no tab has it: as typed", run(t, tabs + "text:b z,z;key:Tab;vimdump").split(" | ")[1], ":b z,z")
    t.check("and on into it", run(t, "workdir:%s;frame;text::;text:e sub/;key:Tab;vimdump" % d), "COMMAND | :e sub/inner.txt | 1:1 | hello world")


def bmp_columns(path):
    """The columns of a BMP (as SDL writes one: 32 bits, bottom up or top
    down) and its rows, as lists of (r, g, b)."""
    import struct
    with open(path, "rb") as f:
        data = f.read()
    off, = struct.unpack_from("<I", data, 10)
    w, h, = struct.unpack_from("<ii", data, 18)
    bpp, = struct.unpack_from("<H", data, 28)
    step = bpp // 8
    rows = []
    for y in range(abs(h)):
        base = off + y * w * step
        rows.append([tuple(data[base + x * step: base + x * step + 3]) for x in range(w)])
    if h > 0:
        rows.reverse()
    return w, rows


def test_reindent_whitespace_and_ruler(t):
    """= puts lines where the language's rules do; :set list shows spaces
    and tabs; :set cc=N draws a line down the text after column N."""
    setup(t)
    t.write("g.c", "int f() {\nint x;\nreturn x;\n}\n")
    out = t.once("frame;text:=G;vimdump", t.path("g.c"), size="1200x700")
    t.check("=G: the C function's lines a level in", out[-1], "NORMAL | 4 lines indented  | 1:1 | int f() {")
    out = t.once("frame;text:=G;text::w;key:Return;frame", t.path("g.c"), size="1200x700")
    with open(t.path("g.c")) as f:
        t.check("and written so (in the file's indent unit)", f.read().replace("\t", "    "), "int f() {\n    int x;\n    return x;\n}\n")
    t.write("w.txt", "a\tb c\n  d\n")
    t.check(":set list: a space a dot, a tab an arrow then blanks", t.once("frame;text::;text:set list;key:Return;rowsdump:2", t.path("w.txt"), size="1200x700")[-1], "rows | a#  b#c | ##d")
    t.check("without it, blanks", t.once("frame;rowsdump:2", t.path("w.txt"), size="1200x700")[-1], "rows | a   b c |   d")
    a, b = t.path("plain.bmp"), t.path("ruled.bmp")
    t.once("frame;shotnow:%s" % a, t.path("w.txt"), size="800x400")
    t.once("frame;text::;text:set cc=20;key:Return;frame;shotnow:%s" % b, t.path("w.txt"), size="800x400")
    w, ra = bmp_columns(a)
    _, rb = bmp_columns(b)
    y = len(ra) // 2  # (a row of the text area, below the lines)
    changed = [x for x in range(w) if ra[y][x] != rb[y][x]]
    t.check(":set cc=20: a line one or two pixels wide down the text", 0 < len(changed) <= 4 and max(changed) - min(changed) < 4, True)


def test_syntax_tree_objects(t):
    """an and in grow and shrink the selection by the syntax tree's nodes;
    af and if take a function as the tree has it; ]m goes to the next."""
    setup(t)
    t.write("x.c", "int f(int a, int b) {\n    return g(a + 1, b);\n}\n\nint h(void) {\n    return 0;\n}\n")
    tokens = t.once("frame;settle;tokensdump", t.path("x.c"), size="1200x700")
    if not tokens or not tokens[-1].startswith("c "):
        t.skip("the C grammar is not installed")
    def sel(script):
        return t.once("frame;settle;" + script + ";seldump", t.path("x.c"), size="1200x700")[-1]
    t.check("van: the node the cursor is on", sel("text:j;text:w;text:w;text:w;text:v;text:an"), "[(a + 1, b)]")
    t.check("anan: the one around that", sel("text:j;text:w;text:w;text:w;text:v;text:an;text:an"), "[g(a + 1, b)]")
    t.check("and in back", sel("text:j;text:w;text:w;text:w;text:v;text:an;text:an;text:in"), "[(a + 1, b)]")
    t.check("vaf: the function", sel("text:j;text:v;text:af"), "[int f(int a, int b) { /     return g(a + 1, b); / } / ]")
    t.check("vif: its body", sel("text:j;text:v;text:if"), "[    return g(a + 1, b); / ]")
    t.check("]m: the next function", t.once("frame;settle;text:]m;vimdump", t.path("x.c"), size="1200x700")[-1], "NORMAL |  | 5:1 | int h(void) {")
    t.check("daa", t.once("frame;settle;text:j;text:f;text:b;text:daa;vimdump", t.path("x.c"), size="1200x700")[-1], "NORMAL |  | 2:19 |     return g(a + 1);")


def test_surround_and_exchange(t):
    """ys, ds and cs through the keys as typed, a tag's name shown as it is
    typed; cx marks a word and a second swaps."""
    setup(t)
    t.check("ysiw) puts brackets round the word", run(t, "frame;text:ysiw);vimdump"), "NORMAL |  | 1:1 | (hello) world")
    t.check("a tag's name on the bottom line while it is typed", run(t, "frame;text:ysiwtdiv;vimdump"), "NORMAL | <div | 1:1 | hello world")
    t.check("and Enter puts it in", run(t, "frame;text:ysiwtdiv;key:Return;vimdump"), "NORMAL |  | 1:1 | <div>hello</div> world")
    t.check("cs changes them, ds takes them away", run(t, "frame;text:ysiw);text:cs)];text:ds];vimdump"), "NORMAL |  | 1:1 | hello world")
    t.check("cx and cx: the words change places", run(t, "frame;text:cxiw;text:w;text:cxiw;vimdump"), "NORMAL |  | 1:7 | world hello")


def test_multiple_cursors_neovims_way(t):
    """Q places a cursor and the primary goes on alone ('follow' off): a
    change is made at each; {Visual}Q a cursor a line, following; zq a
    cursor at each place a motion goes; g CTRL-A numbers them; CTRL-L ends
    them and gQ brings them back."""
    setup(t)
    t.write("m.txt", "aaa\nbbb\nccc\n")
    def go(script):
        return t.once("frame;" + script + ";caretdump", t.path("m.txt"), size="1200x700")[-1]
    def text(script):
        t.once("frame;" + script + ";text::w;key:Return", t.path("m.txt"), size="1200x700")
        with open(t.path("m.txt")) as f:
            body = f.read()
        t.write("m.txt", "aaa\nbbb\nccc\n")
        return body
    t.check("Q, j, Q, j: two cursors left behind, the primary below", go("text:Q;text:j;text:Q;text:j"), "1:1 2:1 *3:1")
    t.check("]C to the next cursor, round", go("text:Q;text:j;text:Q;text:j;text:]C"), "1:1 *1:1 2:1")  # (the primary on the first, which Q there would take away)
    t.check("zqw: a cursor at each word", go("text:zqw"), "*1:1 2:1 3:1")
    t.check("and x deletes at all three", text("text:Q;text:j;text:Q;text:j;text:x"), "aa\nbb\ncc\n")
    t.check("undone at once", text("text:Q;text:j;text:Q;text:j;text:x;text:u"), "aaa\nbbb\nccc\n")
    t.check("cw, typed, Esc: at each", text("text:Q;text:j;text:Q;text:j;text:cw;text:x;key:Escape"), "x\nx\nx\n")
    t.check("2Q takes one away", text("text:Q;text:j;text:Q;text:k;text:2Q;text:j;text:x"), "aaa\nbb\nccc\n")
    t.check("Visual Q: a cursor a line, and keys follow", text("text:V;text:j;text:j;text:Q;text:A;text:!;key:Escape"), "aaa!\nbbb!\nccc!\n")
    t.check("g CTRL-A: numbers counting up", text("text:V;text:j;text:j;text:Q;text:g;key:ctrl+A"), "1aaa\n2bbb\n3ccc\n")
    t.check("zqj: each line from here", text("text:zqj;text:I;text:-;key:Escape"), "-aaa\n-bbb\n-ccc\n")
    t.check("CTRL-L ends them", text("text:zqj;key:ctrl+L;text:x"), "aa\nbbb\nccc\n")
    t.check("gQ brings them back", text("text:zqj;key:ctrl+L;text:gQ;text:x"), "aa\nbb\ncc\n")


def test_jump_labels(t):
    """gs and a character: a letter over each place it is on screen, the
    nearest first; the letter goes there."""
    setup(t)
    t.check("the labels over the places", run(t, "frame;text:gsl;rowsdump:2"), "rows | heaso worfd | second gine")
    t.check("a label's letter: there", run(t, "frame;text:gslg;vimdump"), "NORMAL |  | 2:8 | second line")
    t.check("more of the text: fewer places, the labels again", run(t, "frame;text:gsli;rowsdump:2"), "rows | hello world | second line")
    t.check("and there when one is left", run(t, "frame;text:gsli;vimdump"), "NORMAL |  | 2:8 | second line")
    t.check("after an operator: up to it", run(t, "frame;text:dgswo;vimdump"), "NORMAL |  | 1:1 | world")


def test_vim_grammar_gaps(t):
    """g, U, a motion forced to another kind, \\%V and Ctrl-A on a
    selection, through the keys as typed (each is tested key by key in
    tests/fuzz_buffer.cpp)."""
    setup(t)
    t.check("g; back through the changes, g, on again", run(t, r"frame;text:x;text:2j;text:x;text:gg;lua:blit.feed('g\59g\59g,');frame;vimdump"), "NORMAL |  | 3:1 |    third")
    t.check("U: the line as it was", run(t, "frame;text:x;text:x;text:U;vimdump"), "NORMAL |  | 1:1 | hello world")
    t.check("dvj: forced charwise, up to the column below", run(t, "frame;text:w;text:dvj;vimdump"), "NORMAL |  | 1:7 | hello  line")
    t.check("d<C-v>j: a block", run(t, "frame;text:dl;text:d;key:ctrl+V;text:j;vimdump"), "NORMAL |  | 1:1 | llo world")
    t.check(r"\%V: :s only inside the selection", run(t, r"frame;text:v;text:e;key:Escape;text::;text:s/\%Vo/0/g;key:Return;vimdump"), "NORMAL |  | 1:1 | hell0 world")
    fresh(t)
    t.write("nums.txt", "0\n0\n0\n")
    out = t.once("frame;text:V;text:G;text:g;key:ctrl+A;lsptext", t.path("nums.txt"), size="1200x700")
    t.check("VG g Ctrl-A: counting up line by line", out[-1] if out else "", "1 / 2 / 3 / ")


def test_digraphs(t):
    """Ctrl-K and two characters in Insert mode, off a Mac too, where Ctrl+K is Search everywhere's elsewhere."""
    setup(t)
    t.check("e' is \u00e9, -> an arrow", run(t, "frame;text:i;key:ctrl+K;text:e;text:';key:ctrl+K;text:-;text:>;key:Escape;frame;vimdump"), "NORMAL |  | 1:3 | \u00e9\u2192hello world")


def test_written_over_once_formatted(t):
    """:w! with format.on_save: the file is formatted without waiting, then
    written with no question, read-only or changed on disk."""
    setup(t)
    init = t.write("fmt.lua", INIT + 'blit.opt.format.on_save = true\nblit.opt.format.programs.python = { "sh", "-c", "cat; echo end = 1" }\n')

    def wrote(command, before=lambda p: None):
        fresh(t)
        p = t.path("d.py")
        b = t.blit(p, size="1200x700", env={"BLIT_INIT": init})
        b("frame;text:A;text:0;key:Escape")
        before(p)
        got = b.last("text::;text:%s;key:Return;settle;frame;settle;frame;finddump" % command)
        b.close()
        os.chmod(p, 0o644)
        return got.split(" (")[0], " / ".join(head(t, "d.py", 2))

    def changed(p):
        t.write("d.py", "another program's\n")
        os.utime(p, (1, 1))

    asked = lambda got: got.startswith("pick [] 3 :") or got == "pick []"
    t.check(":w! on a read-only file", wrote("w!", lambda p: os.chmod(p, 0o444))[1], "x = 10 / end = 1")
    t.check("on one changed on disk", wrote("w!", changed)[1], "x = 10 / end = 1")
    got = wrote("w", changed)
    t.check(":w there still asks: %s" % got[0], (asked(got[0]), got[1]), (True, "another program's / "))


def test_wq_with_a_name(t):
    """:wq NAME, and :wq or :x where there is no file yet: written, and the
    tab closed."""
    setup(t)
    out = lines(t, "frame;open:%s/b.txt;frame;text:x;text::;text:wq new.txt;key:Return;settle;frame;tabsdump" % t.dir)
    t.check(":wq NAME", (out[-1], head(t, "new.txt")[0]), ("a.txt", "ther"))
    out = lines(t, "frame;open:%s/b.txt;frame;text:x;text::;text:w new2.txt;key:Return;settle;frame;tabsdump" % t.dir)
    t.check(":w NAME leaves it open", (out[-1], head(t, "new2.txt")[0]), ("a.txt | new2.txt", "ther"))
    for name in ("wq", "x"):
        out = lines(t, "workdir:%s;frame;key:cmd+n;frame;text:i;text:words;key:Escape;text::;text:%s;key:Return;frame;text:named-%s.txt;key:Return;settle;frame;tabsdump" % (t.dir, name, name))
        t.check(":%s in a tab with no file: once it is named" % name, (out[-1], head(t, "named-%s.txt" % name)[0]), ("a.txt", "words"))
    out = lines(t, "workdir:%s;frame;key:cmd+n;frame;text:i;text:words;key:Escape;text::;text:wq;key:Return;frame;key:Escape;frame;text::;text:w kept.txt;key:Return;settle;frame;tabsdump" % t.dir)
    t.check("the name box put away: nothing closes later", (out[-1], head(t, "kept.txt")[0]), ("a.txt | kept.txt", "words"))


def test_command_line_window(t):
    """q: lists the command lines typed before, in a split below; Enter runs
    the one the cursor is on, back in the split it came from. Ctrl-F opens
    it from the command line, with what was typed."""
    setup(t)
    out = lines(t, "frame;text::;text:s/hello/bye/;key:Return;text:u;text:q:;frame;dump;vimdump")
    t.check("q: a split below, the history in it, the cursor on its last line", "#".join(out[-2:]), "V([a.txt*] / >[Command-line history*])0.72#NORMAL |  | 2:1 | ")
    out = lines(t, "frame;text::;text:s/hello/bye/;key:Return;text:u;text:q:;text:k;key:Return;frame;dump;vimdump")
    t.check("Enter runs the line, in the file, and the window goes", "#".join(out[-2:]), ">[a.txt*]#NORMAL |  | 1:1 | bye world")
    out = lines(t, "frame;text::;text:s/world/there/;key:ctrl+F;frame;vimdump;key:Return;frame;vimdump")
    t.check("Ctrl-F: what was typed on its last line; Enter runs it", "#".join(out[-2:]), "NORMAL |  | 1:14 | s/world/there/#NORMAL |  | 1:1 | hello there")
    out = lines(t, "frame;text:/;text:third;key:Return;text:gg;text:q/;text:k;key:Return;frame;vimdump")
    t.check("q/: the searches; Enter looks for it", out[-1] if out else "", "NORMAL |  | 3:5 |     third")
    # (from the second line's "l", with one before it and one after)
    t.write("many.txt", "l one\nxx\nl two\nxx\nl three\n")
    go = "frame;text:3G;text:%sl;key:Return;text:3G;text:q%s;text:k;key:Return;frame;vimdump"
    t.check("q/ goes on down", t.once(go % ("/", "/"), t.path("many.txt"), size="1200x700")[-1], "NORMAL |  | 5:1 | l three")
    t.check("q? up", t.once(go % ("?", "?"), t.path("many.txt"), size="1200x700")[-1], "NORMAL |  | 1:1 | l one")


def test_clipboard_history_and_registers(t):
    """Yanks go to the clipboard history; one chosen is put at the cursor
    and is in the unnamed register after."""
    setup(t)
    out = lines(t, "frame;text:yiw;text:j;text:yiw;command:Show the clipboard history;finddump")
    t.check("the yanks, newest first", out[-1] if out else "", "pick [] 2 : >second hello")
    out = lines(t, "frame;text:yiw;text:j;text:yiw;text:G;command:Show the clipboard history;key:Down;key:Return;frame;vimdump;text:p;vimdump")
    t.check("the one chosen, put after the cursor as p puts; p puts it again", "#".join(out[-2:]), "NORMAL |  | 3:6 |  hello   third#NORMAL |  | 3:11 |  hellohello   third")


def test_numbers_and_calculator(t):
    """The number at the cursor in the next base; the scratchpad's answer
    put in."""
    setup(t)
    fresh(t)
    t.write("n.c", "int x = 0x10;\n")
    nb = lambda s: (t.once("frame;text:f0;" + s + ";lsptext", t.path("n.c"), size="1200x700") or [""])[-1]
    t.check("0x10 to 16", nb("command:Change the number's base (hex, decimal, binary, octal)"), "int x = 16; / ")
    t.check("and to 0b10000", nb("command:Change the number's base (hex, decimal, binary, octal);command:Change the number's base (hex, decimal, binary, octal)"), "int x = 0b10000; / ")
    base = "command:Change the number's base (hex, decimal, binary, octal)"
    v = t.write("third_party/n.c", "int x = 0x10;\n")
    out = t.once("workdir:%s;open:%s;frame;text:f0;%s;frame;lsptext" % (t.dir, v, base), size="1200x700")
    t.check("vendored code: refused, and said", (out[-1], any("endored" in l for l in out if l.startswith("blit: "))), ("int x = 0x10; / ", True))
    out = lines(t, "frame;text::;text:Calc (1<<4) + 0x10;key:Return;frame;calcdump")
    t.check(":Calc works it out in the scratchpad", out[-1] if out else "", "4: 32 (0x20)")
    out = lines(t, "frame;text::;text:Calc (1<<4) + 0x10;key:Return;frame;command:Put the scratchpad line's answer in the code\u2026;finddump;key:Return;frame;vimdump")
    t.check("its answer each way", out[-2] if len(out) > 1 else "", "pick [] 3 : >32 0x20 0b100000")
    t.check("Enter puts it in after the cursor", out[-1] if out else "", "NORMAL |  | 1:3 | h32ello world")
    out = lines(t, "frame;lua:print(blit.calc('6*7'), select(2, blit.calc('1+')))")
    t.check("blit.calc: the answer, or nil and why", out[-1] if out else "", "blit: 42\tthe expression ends too soon")


def test_undo_kept_and_the_tree(t):
    """Undo history kept through a close and back with the file; the undo
    tree lists a branch and goes to a state."""
    setup(t)
    fresh(t)
    env = {"BLIT_STATE_DB": t.path("state/state.db")}
    t.write("u.txt", "one\n")
    t.once("frame;text:A;text: two;key:Escape;text::;text:w;key:Return;frame", t.path("u.txt"), size="1200x700", env=env)
    out = t.once("frame;text:u;vimdump", t.path("u.txt"), size="1200x700", env=env)
    t.check("u, after the file was opened again: the last session's change undone", out[-1] if out else "", "NORMAL |  | 1:1 | one")
    t.write("other.txt", "one\n")
    out = t.once("frame;text:u;vimdump", t.path("other.txt"), size="1200x700", env=env)
    t.check("a file with none kept", out[-1] if out else "", "NORMAL |  | 1:1 | one")
    t.write("u.txt", "changed elsewhere\n")
    out = t.once("frame;text:u;vimdump", t.path("u.txt"), size="1200x700", env=env)
    t.check("a file changed elsewhere since: none", out[-1] if out else "", "NORMAL |  | 1:1 | changed elsewhere")
    out = lines(t, "frame;text:x;text:u;text:A;text:!;key:Escape;command:Show the undo tree;finddump")
    t.check("the undo tree: a branch, and where the text is", out[-1] if out else "", "pick [] 3 : \u25cb as opened  \u00b7 saved >\u25cf step 1  \u00b7 just now  \u00b7 1 byte   \u25c7 step 1  \u00b7 just now  \u00b7 1 byte")
    out = lines(t, "frame;text:x;text:u;text:A;text:!;key:Escape;command:Show the undo tree;key:Down;frame;lsptext;key:Escape;frame;lsptext")
    t.check("moving shows each state; Esc goes back", "#".join(out[-2:]), "ello world / second line /     third / #hello world! / second line /     third / ")
    # init.lua's undo limit and clipboard hold from the start: of three
    # steps two are left, and the tree's start is not the text as opened.
    env = {"BLIT_INIT": t.write("limits.lua", "%s\nblit.opt.editor.undo_levels = 2\nblit.opt.editor.clipboard = \"unnamedplus\"\n" % INIT)}
    out = lines(t, "frame;text:x;text:x;text:x;command:Show the undo tree;finddump", env=env)
    t.check("past the limit: as far back as undo goes", out[-1].split(" \u25cb step")[0] if out else "", "pick [] 3 : \u25cb as far back as undo goes")
    paste = "key:cmd+V" if sys.platform == "darwin" else "key:ctrl+R;text:+"
    out = lines(t, "frame;text:yiw;text::;text:s/;%s;frame;vimline" % paste, env=env)
    t.check("a plain yank is on the clipboard", out[-1].split(" | ")[0].strip() if out else "", ":s/hello")


def test_command_line_editing(t):
    """The command line can be edited where its cursor is: Left and Right,
    Home and End (Ctrl-B, Ctrl-E), typing, Backspace and Ctrl-W there."""
    setup(t)
    t.check("Left back into what was typed, a letter put in there", run(t, "frame;text::;text:s/wor/X/;key:Left;key:Left;key:Left;text:ld;key:Return;vimdump"), "NORMAL |  | 1:1 | hello X")
    t.check("Ctrl-B to its start, then on to its end with Ctrl-E", run(t, "frame;text::;text:/hello/Y;key:ctrl+b;text:s;key:ctrl+e;text:/;key:Return;vimdump"), "NORMAL |  | 1:1 | Y world")
    t.check("Backspace and Ctrl-W before the cursor, not at the end", run(t, "frame;text::;text:s/hello junk/Z/;key:Left;key:Left;key:Left;key:ctrl+w;key:BackSpace;key:Return;vimdump"), "NORMAL |  | 1:1 | Z world")


def test_global_marks(t):
    """A mark with a capital letter is one in all the files: 'A from another
    file goes back to the file it was set in, at its place."""
    setup(t)
    t.check("'A from another file: back in a.txt, at the mark's line", run(t, "frame;text:jwmA;open:%s;frame;text:'A;frame;vimdump" % t.path("b.txt")), "NORMAL |  | 2:1 | second line")
    t.check("`A: at its column", run(t, "frame;text:jwmA;open:%s;frame;text:`A;frame;vimdump" % t.path("b.txt")), "NORMAL |  | 2:8 | second line")
    t.check("set again in another file: it moves there", run(t, "frame;text:jwmA;open:%s;frame;text:mA;text:'A;vimdump" % t.path("b.txt")), "NORMAL |  | 1:1 | other")


def test_path_completion(t):
    """Ctrl-X Ctrl-F in Insert mode completes the path before the cursor
    from the file's folder: a folder's name with its slash."""
    setup(t)
    os.makedirs(t.path("sub"), exist_ok=True)
    t.write("sub/deep.txt", "x\n")
    t.check("a file beside it", run(t, "frame;text:ob.t;key:ctrl+x;key:ctrl+f;frame;key:Return;key:Escape;vimdump"), "NORMAL |  | 2:5 | b.txt")
    t.check("into a folder", run(t, "frame;text:osu;key:ctrl+x;key:ctrl+f;frame;key:Return;key:ctrl+x;key:ctrl+f;frame;key:Return;key:Escape;vimdump"), "NORMAL |  | 2:12 | sub/deep.txt")


def test_manual_folds(t):
    """zf{motion} folds the lines it goes over (Vim's manual folds); zo
    opens it and zc shuts it again; zd takes it away; zF folds count lines."""
    setup(t)
    t.check("zfj: the line and the next folded", run(t, "frame;text:zfj;frame;folddump"), "folds 1-2 | rows 1 3 4")
    t.check("zo then zc: the same fold again", run(t, "frame;text:zfj;text:zo;text:zc;frame;folddump"), "folds 1-2 | rows 1 3 4")
    t.check("zd: gone, zc has nothing to shut", run(t, "frame;text:zfj;text:zd;text:zc;frame;folddump"), "folds none | rows 1 2 3 4")
    t.check("Visual zf", run(t, "frame;text:Vjjzf;frame;folddump"), "folds 1-3 | rows 1 4")
    t.check("3zF", run(t, "frame;text:3zF;frame;folddump"), "folds 1-3 | rows 1 4")


def test_location_list(t):
    """:lvimgrep fills the split's location list from the file in front;
    ]l [l :lnext :lfirst go through it, as ]q and :cnext the quickfix list."""
    setup(t)
    t.check(":lvimgrep: to the first match", run(t, "frame;text::lvimgrep /e/ %;key:Return;vimdump"), "NORMAL | (1 of 2) hello world | 1:2 | hello world")
    t.check("]l: the next", run(t, "frame;text::lvimgrep /e/ %;key:Return;text:]l;vimdump"), "NORMAL | (2 of 2) second line | 2:2 | second line")
    t.check(":lfirst", run(t, "frame;text::lvimgrep /e/;key:Return;text:]l;text::lfirst;key:Return;vimdump"), "NORMAL | (1 of 2) hello world | 1:2 | hello world")
    # A command run in each entry may close the split the list is of: the
    # quickfix list is as it was, and the list goes with its split.
    got = lines(t, "frame;lua:blit.quickfix.set({{path='%s',line=1,col=1,text='x'}}, 'Kept');text::vsplit;key:Return;text::lvimgrep /hello/;key:Return;text::ldo close;key:Return;frame;qfdump;text:]l;frame;vimdump" % t.path("b.txt"))
    t.check(":ldo close: the quickfix list is as it was", [l for l in got if l.startswith("quickfix")], ["quickfix [Kept] 1 at 0 : b.txt:1"])
    t.check("and the split left has no list", got[-1].split(" | ")[1], "E776: No location list")
    t.check("none: E776", run(t, "frame;text:]l;vimdump"), "NORMAL | E776: No location list | 1:1 | hello world")


def test_vimgrep_and_smartcase(t):
    """:vimgrep and :lvimgrep with ignorecase and no smartcase find either
    case whatever is typed; with smartcase, a capital counts."""
    setup(t)
    for smart, found in (("true", "0"), ("false", "2")):
        init = t.write("case.lua", INIT + "blit.opt.editor.ignore_case = true\nblit.opt.editor.smart_case = %s\n" % smart)
        got = lines(t, "frame;text::lvimgrep /E/;key:Return;vimdump", env={"BLIT_INIT": init})
        t.check("smartcase " + smart, "(1 of 2)" in got[-1], found == "2")


def test_cdo_one_change_to_files(t):
    """:cdo runs the command in each entry's file; done, it is one change to
    files that "Undo the last change to files" takes back whole; stopped
    part way, what it did is taken back (src/app/appnav.cpp)."""
    setup(t)
    os.makedirs(t.path("dir"), exist_ok=True)
    entry = "{path='%s',line=1,col=1,text=''}"
    qf = "lua:blit.quickfix.set({%s}, 'Two');" % ",".join(entry % t.path(f) for f in ("a.txt", "b.txt"))
    lines(t, "frame;" + qf + "text::cdo s/o/0/g;key:Return;text::wa;key:Return;frame", env={"BLIT_STATE_DB": t.path("state/state.db")})
    t.check(":cdo: each file changed", (head(t, "a.txt")[0], head(t, "b.txt")[0]), ("hell0 w0rld", "0ther"))
    t.once("frame;command:Undo the last change to files;text::wa;key:Return;frame", t.path("c.c"), env={"BLIT_STATE_DB": t.path("state/state.db")})
    t.check("undone whole, after a restart", (head(t, "a.txt")[0], head(t, "b.txt")[0]), ("hello world", "other"))
    # One file changed, and it is still the last change to files: not the one before it.
    lines(t, "frame;lua:blit.quickfix.set({%s}, 'One');" % (entry % t.path("a.txt")) + "text::cdo s/o/0/g;key:Return;text::wa;key:Return;frame;"
             "command:Undo the last change to files;text::wa;key:Return;frame")
    t.check(":cdo in one file: undone as one too", head(t, "a.txt")[0], "hello world")
    lines(t, "frame;text::bufdo s/o/0/g;key:Return;command:Undo the last change to files;text::wa;key:Return;frame")
    t.check("and :bufdo", head(t, "a.txt")[0], "hello world")
    qf = "lua:blit.quickfix.set({%s}, 'Two');" % ",".join(entry % t.path(f) for f in ("a.txt", "dir"))
    out = lines(t, "frame;" + qf + "text::cdo s/o/0/g;key:Return;frame;vimdump;text::wa;key:Return;frame")
    t.check("stopped part way: said", out[-1] if out else "", "NORMAL | :cdo stopped at dir, which cannot be opened: nothing changed | 1:1 | hello world")
    t.check("and nothing changed", head(t, "a.txt")[0], "hello world")


def test_a_name_that_starts_with_a_tilde(t):
    """~/x is in the home folder; ~x is a file of that name, not the home
    folder's name with an x after it."""
    setup(t)
    home = t.home
    lines(t, "frame;text::w ~/tilde.txt;key:Return;frame")
    t.check(":w ~/x: in the home folder", os.path.exists(home + "/tilde.txt"), True)
    lines(t, "workdir:%s;frame;text::w ~tilde.txt;key:Return;frame" % os.path.dirname(t.path("a.txt")))
    t.check(":w ~x: a file of that name in the working folder", (os.path.exists(home + "tilde.txt"), os.path.exists(t.path("~tilde.txt"))), (False, True))

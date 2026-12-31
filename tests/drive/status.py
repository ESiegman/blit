"""The status bar and the window's title, through the real events: what the
bar's parts say, what a click on each does (Ln, Col goes to a line; the
indentation, the line ends and the language are chosen from a list for the
file), a language whose grammar is missing ("no colours") and the command
that gets it (grammars go in a scratch data folder, and a curl that fails
stands in for the network), and the title.
"""

import filecmp
import os
import re
import sys
import time

INIT = """blit.opt.lsp.enabled = false
blit.opt.git.enabled = false
blit.opt.editor.modal = false
blit.opt.syntax.grammars.wobble = { repo = "nobody/tree-sitter-wobble", rev = "v1", extensions = { "wob" } }
blit.opt.syntax.grammars.wibble = { extensions = { "wib" } }
"""
PLAIN = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.syntax.enabled = false\n"
STILL = (
    "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.minimap = false\n"
    "blit.opt.editor.spell_check = false\nblit.opt.look.animations = false\nblit.opt.look.cursor_glide_ms = 0\n"
)


def setup(t):
    """The project (work/), a curl that fails, a scratch data folder for grammars."""
    t.write("work/src/main.cpp", "int main() {\n  return 0;\n}\n")
    t.write("work/notes.txt", "one\ntwo\nthree\n")
    t.write("work/thing.wob", "wobble\n")
    t.write("work/thing.wib", "wibble\n")
    t.write("bin/curl", '#!/bin/sh\necho "curl: (6) Could not resolve host" >&2\nexit 6\n', 0o755)
    os.makedirs(t.path("data"), exist_ok=True)
    t.init(INIT)
    t.env["XDG_DATA_HOME"] = t.path("data")
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env["PATH"]


def run(t, script, file=None, init=None, folder=True, env=None):
    """The last line the run printed, the test's folder written ~ and "blit: " left off."""
    e = dict(env or {})
    if init:
        e["BLIT_INIT"] = t.write(init[0], init[1])
    pre = "workdir:%s;" % t.path("work") if folder else ""
    out = t.once(pre + "frame;" + script, *([file] if file else []), size="1400x700", env=e)
    last = out[-1] if out else ""
    return re.sub(r"^blit: ", "", last.replace(t.dir, "~"))


def test_what_it_says(t):
    setup(t)
    w = t.path("work")
    t.check("a language whose grammar is not installed: no colours", run(t, "statusdump", w + "/src/main.cpp"), "src/main.cpp | Ln 1, Col 1 Spaces: 2 LF C++ (no colours)")
    t.check("plain text has none to miss", run(t, "statusdump", w + "/notes.txt"), "notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text")
    t.check("nor has a file with colours turned off (syntax.enabled = false)", run(t, "statusdump", w + "/src/main.cpp", init=("plain.lua", PLAIN)), "NORMAL src/main.cpp | Ln 1, Col 1 Spaces: 2 LF C++")


def test_words(t):
    """A prose file's words, and how many of them are selected."""
    setup(t)
    w = t.path("work")
    for name, body, lang in (("essay.md", "# One two\n\n- three *four*\n", "Markdown"), ("essay.tex", "One two\nthree four\n", "LaTeX"), ("essay.typ", "= One two\nthree four\n", "Typst")):
        t.write("work/" + name, body)
        t.check(name, run(t, "statusdump", w + "/" + name).replace(" (no colours)", ""), "%s | Ln 1, Col 1 4 words Spaces: 4 LF %s" % (name, lang))
    f = w + "/essay.tex"
    words = lambda script, init=None: re.search(r"(?:\d+ of )?\d+ words?", run(t, script + ";frame;statusdump", f, init=init)).group(0)
    t.check("typed", words("frame;text:a new ;frame"), "6 words")
    t.check("selected, a key at a time", words("frame;key:shift+End;frame;key:shift+Down"), "4 of 4 words")
    t.check("and no longer", words("key:shift+End;frame;key:Down"), "4 words")
    t.check("Vim's Visual Line mode", words("text:V", init=("vim.lua", PLAIN)), "2 of 4 words")
    t.check("another file has none", "word" in run(t, "statusdump", w + "/src/main.cpp"), False)
    t.write("work/large.tex", "one two\n" * (1 << 17) + "three\n")
    t.check("nor a large one", "word" in run(t, "statusdump", w + "/large.tex"), False)


def test_the_cursor_a_key_at_a_time(t):
    # Where the cursor is, a key at a time (the bar made again only where it
    # says so, when nothing else changed), and what is drawn of it.
    setup(t)
    w = t.path("work")
    t.check(
        "typed, moved and selected a frame at a time",
        run(t, "text:x;frame;text:y;frame;key:Down;frame;key:Left;frame;key:shift+Right;frame;key:shift+Right;frame;statusdump", w + "/notes.txt"),
        "notes.txt ● | Ln 2, Col 4 (2 selected) Spaces: 4 LF Plain text",
    )
    still = {"BLIT_INIT": t.write("still.lua", STILL)}
    steps, once = t.path("steps.bmp"), t.path("once.bmp")
    t.once("workdir:%s;frame;text:x;frame;text:y;frame;key:Down;frame;key:Left;frame;key:shift+Right;frame;key:shift+Right;frame;settle;shotnow:%s" % (w, steps), w + "/notes.txt", size="1400x700", env=still)
    t.once("workdir:%s;text:x;text:y;key:Down;key:Left;key:shift+Right;key:shift+Right;settle;shotnow:%s" % (w, once), w + "/notes.txt", size="1400x700", env=still)
    t.check("the bar drawn a key at a time, as drawn once at the end", filecmp.cmp(steps, once, shallow=False), True)


def test_installing_a_grammar(t):
    # The command that gets a grammar, with the installer blit has.
    setup(t)
    w = t.path("work")
    t.check("the command, for a file with no language", run(t, "command:Install the grammar", w + "/notes.txt"), "This file has no language")
    t.check("a language nobody knows where to get a grammar for", run(t, "command:Install the grammar", w + "/thing.wib"), "No grammar is known for Wibble")
    t.check(
        "one fetched (here, a curl that fails): the bottom line says how it went",
        run(t, "command:Install the grammar;settle", w + "/thing.wob"),
        "The Wobble grammar was not installed: could not fetch https://github.com/nobody/tree-sitter-wobble/archive/v1.tar.gz: curl: (6) Could not resolve host",
    )
    without = t.path("without-curl")
    os.system('. "%s/without.sh" && without "%s" curl' % (t.here, without))
    t.check(
        "no curl here at all: said so",
        run(t, "command:Install the grammar;settle", w + "/thing.wob", env={"PATH": without, "BLIT_PROGRAM_DIRS": ""}),
        "The Wobble grammar was not installed: curl is not installed on %s" % t.machine,
    )


def test_no_colours_offered(t):
    # The first time a language shows plain for want of its grammar: said
    # once, with a button that installs it (here, with a curl that fails).
    # (Not in the tests' driven runs unless asked, BLIT_OFFER_COLOURS.)
    setup(t)
    w = t.path("work")
    offer = {"BLIT_OFFER_COLOURS": "1"}
    out = t.once("workdir:%s;frame;settle;toastdump" % w, w + "/thing.wob", size="1400x700", env=offer)
    toasts = [l for l in out if "[Install colours]" in l]
    t.check("offered, with its button", toasts[0].split(" | ")[0] if toasts else out, "Wobble shows no colours: its grammar is not installed (blit builds it with the C compiler, cc) [Install colours]")
    out = t.once("workdir:%s;frame;settle;toastclick;settle;frame" % w, w + "/thing.wob", size="1400x700", env=offer)
    t.check("the button: the grammar fetched", any("could not fetch https://github.com/nobody/tree-sitter-wobble" in l for l in out), True)
    out = t.once("workdir:%s;frame;settle;toastdump" % w, w + "/thing.wob", size="1400x700")
    t.check("not in a driven run that does not ask", any("[Install colours]" in l for l in out), False)


def test_a_click_on_each_part(t):
    setup(t)
    w = t.path("work")
    main, notes = w + "/src/main.cpp", w + "/notes.txt"
    t.check("Ln, Col: Go to file, for a line", run(t, "statusclick:Ln;finddump", main), "names [:] 0 of 4 :")
    t.check("a number and Enter: that line", run(t, "statusclick:Ln;text:3;key:Return;frame;statusdump", main), "src/main.cpp | Ln 3, Col 1 Spaces: 2 LF C++ (no colours)")
    t.check("the indentation: a list, what the file has chosen", run(t, "statusclick:Spaces;finddump", main), "pick [] 5 : Tabs >Spaces: 2 Spaces: 3 Spaces: 4 Spaces: 8")
    t.check("tabs chosen, for the file", run(t, "statusclick:Spaces;key:Up;key:Return;frame;statusdump", main), "src/main.cpp | Ln 1, Col 1 Tabs LF C++ (no colours)")
    t.check("CRLF chosen: the line ends made so, not saved", run(t, "statusclick:LF;key:Down;key:Return;frame;statusdump", notes), "notes.txt ● | Ln 1, Col 1 Spaces: 4 CRLF Plain text")
    t.check(
        "and Enter puts in the same",
        run(t, "statusclick:LF;key:Down;key:Return;key:End;key:Return;text:new;lua:print(((blit.text(0):gsub(string.char(13), '<CR>')):gsub(string.char(10), '|')))", notes),
        "one<CR>|new<CR>|two<CR>|three<CR>|",
    )
    t.check("the list then has CRLF chosen", run(t, "statusclick:LF;key:Down;key:Return;frame;statusclick:CRLF;finddump", notes), "pick [] 2 : LF >CRLF")
    t.check("the language: getting its grammar first, then every one (HIP among them; this one chosen, six rows down, as the last check here shows)", run(t, "statusclick:C++;finddump", main), "pick [] 55 : Install the C++ grammar Plain text Alloy Assembly BibTeX C")
    t.check("another chosen: for this file, and it says so", run(t, "statusclick:C++;text:python;key:Return;frame;statusdump", main), "src/main.cpp | Ln 1, Col 1 Spaces: 2 LF Python (no colours)")
    t.check("and the scripts hear of it", run(t, "statusclick:Plain;text:lua;key:Return;frame;lua:print(blit.info(0).language)", notes), "lua")
    got = re.sub(r"/archive/.*", "/archive/...", run(t, "statusclick:C++;key:Up;key:Up;key:Up;key:Up;key:Up;key:Up;key:Return;settle", main))
    t.check("the first row gets the grammar (and first the one it builds on)", got, "The C++ grammar was not installed: needs c first: could not fetch https://github.com/tree-sitter/tree-sitter-c/archive/...")


def test_the_menu_bar(t):
    """On a Mac, blit's commands in the menu bar with their keys, and a click on one runs it."""
    import sys
    if sys.platform != "darwin":
        return
    setup(t)
    main = t.path("work/src/main.cpp")
    file_menu = run(t, "menudump:File", main)
    t.check("File: its commands and their keys", file_menu.split(" | ")[:3], ["File: New file ⌘N", "Open a file… ⌘O", "Open a folder… ⇧⌘O"])
    t.check("a line between groups, none at the end", ("| - |" in file_menu, file_menu.endswith(" -")), (True, False))
    t.check("Run: the build; Debug: the debugger", "Run the chosen task" in run(t, "menudump:Run", main) and "Step over" in run(t, "menudump:Debug", main), True)
    t.check("a click runs the command: Save", run(t, "text:x;menu:File/Save;title", main), "main.cpp — blit (~/work)")
    code = run(t, "menudump:Code", main)
    t.check("a group of the command menu's is a submenu", "C and C++ >" in code, True)
    t.check("...with its commands in it", "Compile this file" in run(t, "menudump:Code/C and C++", main), True)
    t.check("a command for a place the keyboard is not is left out (the waves')", "Waves" in run(t, "menudump:View", main), False)
    t.check("the command menu in View and Help", ["Open the command menu" in run(t, "menudump:" + m, main) for m in ("View", "Help")], [True, True])
    t.check("a click on it opens the command menu", run(t, "menu:Help/Open the command menu;leader:?", main).startswith("\\:"), True)


def test_a_message_cut(t):
    """A message longer than its box shows: cut with "…", and its button
    shows all of it (as "Show the messages" and :messages do)."""
    setup(t)
    main = t.path("work/src/main.cpp")
    got = run(t, "lua:blit.notify(string.rep('a line of words\\n', 20));frame;toastdump;toastclick;frame;luadump", main)
    t.check("its button, and the messages' box it opens", re.sub(r".*floats ([0-9]+).*", r"floats \1", got), "floats 1")
    got = run(t, "lua:blit.notify(string.rep('a line of words\\n', 20));frame;toastdump", main)
    t.check("(the button on the cut one)", got.endswith("[All of it]"), True)
    t.check("one that fits has none", run(t, "lua:blit.notify('short');frame;toastdump", main), "short")
    t.check("the same said again while on show: one message, counted", run(t, "lua:blit.notify('again', 'warn');frame;lua:blit.notify('again', 'warn');frame;toastdump", main), "again")
    t.check("three at most on show", run(t, "lua:for i = 1, 5 do blit.notify('note ' .. i, 'warn') end;frame;toastdump", main), "note 3 | note 4 | note 5")


def test_what_is_under_way(t):
    """A note of what is under way ("Reading x…") is said by the bar's one
    progress, not in a box; several are one part, the newest and how many
    more; what is said next takes them down; a click opens them out with
    what was said (the plain frame's box); editor.quiet_progress = false
    puts the boxes back."""
    setup(t)
    main = t.path("work/src/main.cpp")
    t.check("not in a box", run(t, "lua:blit.notify('Reading the thing\\u{2026}');frame;toastdump", main), "no messages")
    got = run(t, "lua:blit.notify('Reading the thing\\u{2026}');frame;statusdump", main)
    t.check("in the bar", re.sub(r".* (\S+ Reading the thing) .*", r"\1", got)[2:], "Reading the thing")
    got = run(t, "lua:blit.notify('Reading one\\u{2026}');lua:blit.notify('Reading two\\u{2026}');frame;statusdump", main)
    t.check("two: the newest, and one more", re.sub(r".* \S+ (Reading two \+1) .*", r"\1", got), "Reading two +1")
    got = run(t, "lua:blit.notify('Reading the thing\\u{2026}');frame;lua:blit.notify('Read it');frame;statusdump;toastdump", main)
    t.check("what is said next takes it down, in a box", "Reading" in got, False)
    plain = {"BLIT_INIT": t.write("plain-frame.lua", INIT + "blit.opt.editor.toolbar = false\n")}
    shown = t.once("workdir:%s;frame;lua:blit.notify('Reading the thing\\u{2026}');frame;statusdump" % t.path("work"), main, size="1400x700", env=plain)
    symbol = re.sub(r".* (\S+) Reading the thing .*", r"\1", shown[-1] if shown else "")  # (the font's ⟳, or *)
    out = t.once("workdir:%s;frame;lua:blit.notify('Reading the thing\\u{2026}');frame;statusclick:%s;frame;luadump" % (t.path("work"), symbol), main, size="1400x700", env=plain)
    t.check("a click on it: a box of what is under way and what was said", re.sub(r".*floats ([0-9]+).*", r"floats \1", out[-1] if out else ""), "floats 1")
    loud = ("loud.lua", INIT + "blit.opt.editor.quiet_progress = false\n")
    t.check("quiet_progress off: in a box, as before", run(t, "lua:blit.notify('Reading the thing\\u{2026}');frame;toastdump", main, init=loud), "Reading the thing\u2026")


def test_everything_running(t):
    """An MPI run and a precision, a specification and a step check at once:
    each on the list of what runs by its name and with its time, in the bar
    too, and each stopped alone. Stand-ins that go on for a minute: for the
    MPI's launcher (tests/mpi/mpirun.py), Valgrind, TLC, and a Linux with a C
    compiler (the step check is for Linux alone)."""
    t.init(INIT)
    for f in ("Bank.tla", "Bank.cfg"):
        with open(os.path.join(t.here, "specs", f), encoding="utf-8") as text:
            t.write("p/" + f, text.read())
    t.write("p/prog", "#!/bin/sh\nexit 0\n", 0o755)
    t.write("bin/uname", "#!/bin/sh\ncase $1 in -s) echo Linux;; -m) echo x86_64;; *) echo Linux x86_64;; esac\n", 0o755)
    t.write("bin/cc", "#!/bin/sh\nexit 0\n", 0o755)
    t.write("bin/mpirun", '#!/bin/sh\nexec "%s" "%s" openmpi "$@"\n' % (sys.executable, os.path.join(t.here, "mpi", "mpirun.py")), 0o755)
    t.write("tools/bin/valgrind", '#!/bin/sh\ncase "$*" in *--help*) exit 0;; esac\nexec sleep 60\n', 0o755)
    t.write("tools/tlc", "#!/bin/sh\necho 'Progress(5) at 2026-12-24 13:28:49: 1,234 states generated, 1,000 distinct states found, 3 states left on queue.'\nexec sleep 60\n", 0o755)
    init = t.write("jobs.lua", INIT + 'blit.opt.debug.precision_path = "%s"\nblit.opt.spec.path = "%s"\n' % (t.path("tools"), t.path("tools")))
    d = t.path("p")
    b = t.blit(os.path.join(d, "Bank.tla"), cwd=d, size="1500x900", env={"BLIT_INIT": init, "PATH": t.path("bin") + os.pathsep + os.environ["PATH"]})
    names = {"mpi": "MPI run of mpirun -np 2 sleep 60", "precision": "Precision check of prog with Herbgrind",
             "spec": "Specification check: Bank.tla with TLC", "steps": "Step check, 5 runs"}

    def listed():
        """The jobs among those on the list: each one's time in seconds, and whether it can be stopped."""
        out = {}
        for l in b("command:Show blit's own state;frame;docdump:400"):
            m = re.match(r">? *(.*?)(?:: .*)? \((\d+):(\d\d)\)(  \(can be stopped\))?$", l.replace("\u2026", ""))
            for k, name in names.items():
                if m and l.lstrip("> ").startswith(name):
                    out[k] = (int(m.group(2)) * 60 + int(m.group(3)), bool(m.group(4)))
        return out

    def until(want):
        """The list once those on it are these (20 s at most)."""
        end = time.time() + 20
        while (got := listed()).keys() != want and time.time() < end:
            time.sleep(0.1)
        return got

    try:
        b("workdir:%s;frame;debug:program=%s" % (d, t.path("p/prog")))
        b("command:Check the specification")
        until({"spec"})
        b("command:Find the lines that lose precision")
        until({"spec", "precision"})
        b("command:Find the first step whose result changes\u2026;key:ctrl+U;text:sleep 60;key:Return;key:ctrl+U;text:5;key:Return")
        until({"spec", "precision", "steps"})
        b("command:Run an MPI program, its output by rank\u2026;frame;key:cmd+a;text:mpirun -np 2 sleep 60;key:Return")
        got = until(set(names))
        t.check("all four at once, each of which can be stopped", sorted(k for k, v in got.items() if v[1]), sorted(names))
        time.sleep(1.1)  # (deliberate: each one's time goes on)
        later = listed()
        t.check("each with its own time, which goes on", [k for k in names if k not in got or k not in later or later[k][0] <= got[k][0]], [])
        bar = b.last("frame;statusdump")
        t.check("the bar has the newest, and how many more", re.search(r"MPI run of mpirun -np 2\S* .*?\+3 ", bar) is not None, True)
        left = set(names)
        for k, name in (("precision", "Precision check"), ("mpi", "MPI run"), ("steps", "Step check"), ("spec", "Specification check")):
            b("command:Stop a background job\u2026;text:%s;key:Return" % name)
            left -= {k}
            t.check("%s stopped alone" % name, sorted(until(left)), sorted(left))
    finally:
        b.close()


def test_programs_of_plugins(t):
    """Two programs of a plugin's, alike in every word: a row each, not in
    the bar (they are the plugin's to say), and one stopped leaves the other."""
    setup(t)
    b = t.blit(t.path("work/src/main.cpp"), size="1400x900")

    def rows():
        return [l for l in b("command:Show blit's own state;frame;docdump:400") if re.search(r"sleep 60 .*\(can be stopped\)", l)]

    def until(n):
        end = time.time() + 20
        while len(got := rows()) != n and time.time() < end:
            time.sleep(0.1)
        return len(got)

    try:
        b("lua:for _ = 1, 2 do blit.system({ 'sleep', '60' }, {}, function() end) end;frame")
        t.check("a row each", until(2), 2)
        t.check("not in the bar", "sleep" in b.last("frame;statusdump"), False)
        b("command:Stop a background job\u2026;text:sleep;key:Return")
        t.check("one stopped, the other goes on", until(1), 1)
        b("frame;command:Stop a background job\u2026;text:sleep;key:Return")
        t.check("and that one", until(0), 0)
    finally:
        b.close()


def test_the_column_of_signs(t):
    """The gutter's column of signs takes no room in a file that has never
    had one (half a cell stands in for it); a breakpoint set there makes it,
    and it stays once the breakpoint goes; quiet_gutter = false keeps it."""
    setup(t)
    main = t.path("work/src/main.cpp")
    def gutter(script, init=None):
        return int(re.sub(r".* gutter ([0-9]+) .*", r"\1", run(t, script + ";frame;focusdump", main, init=init)))
    quiet = gutter("frame")
    loud = gutter("frame", init=("loud.lua", INIT + "blit.opt.editor.quiet_gutter = false\n"))
    t.check("none yet: half a cell narrower than with the column", loud > quiet, True)
    t.check("a breakpoint set: the column made", gutter("breakclick:2;frame"), loud)
    t.check("and kept once it goes", gutter("breakclick:2;frame;breakclick:2;frame"), loud)


def test_the_title(t):
    setup(t)
    main = t.path("work/src/main.cpp")
    t.check("the file, and the project folder", run(t, "title", main), "main.cpp — blit (~/work)")
    t.check("with a dot while it has unsaved changes", run(t, "text:x;title", main), "● main.cpp — blit (~/work)")
    t.check("no project folder yet: the one the file would open at", run(t, "title", main, folder=False), "main.cpp — blit (~/work/src)")
    t.check("the start screen", run(t, "title"), "blit (~/work)")

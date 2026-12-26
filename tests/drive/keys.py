"""The keyboard: the command search (every command, by name or by keys),
the keys for what had none (moving tabs, resizing splits), and Back and
Forward through the places jumps started from. Every command is run from
the search once, each in a run of its own: none may fail or crash.
"""

import re

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
MODAL = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"

# The keys as the commands' list writes them: a Mac's, or those of a system
# where Ctrl is the editor's key (README.md, "Keys without Cmd").
MAC = {
    "split_keys": "Split to the right (Cmd+\\) Go to the split on the right (Cmd+Option+Right) Move the tab to the split on the right (Cmd+Option+Shift+Right) Make the split wider (Cmd+Ctrl+Right)",
    "wider": "cmd+ctrl+Right",
    "panel_typed": "cmd+b",
    "panel_keys": "Show or hide the side panel (Cmd+B)",
    "panel_keys_modal": "Show or hide the side panel (Cmd+B)",
    "panel_map": "<D-b>",
    "panel_chord": "Cmd+B",
    "next_keys": "Go to the next tab (Ctrl+Tab  Cmd+Shift+])",
}
OTHER = {
    # (Make the split wider is Ctrl+Alt+Shift+L here: no "right" in its key, so not found by it.)
    "split_keys": "Split to the right (Ctrl+\\) Go to the split on the right (Ctrl+Alt+Right  Alt+Shift+L) Move the tab to the split on the right (Ctrl+Alt+Shift+Right)",
    "wider": "ctrl+alt+shift+l",
    "panel_typed": "ctrl+b",
    "panel_keys": "Show or hide the side panel (Ctrl+B  Alt+B)",
    "panel_keys_modal": "Show or hide the side panel (Alt+B  Ctrl+B)",  # (Ctrl+B is Vim's in Normal mode: the key that works first)
    "panel_map": "<C-b>",
    "panel_chord": "Ctrl+B",
    "next_keys": "Go to the next tab (Ctrl+Tab  Ctrl+Shift+]  Ctrl+PageDown)",
}


def setup(t):
    t.write("work/notes.txt", "notes\n")
    t.write("work/long.txt", "".join("line %d of long\n" % (i + 1) for i in range(60)))
    t.write("work/short.txt", "one\ntwo\nthe word\n")
    t.init(INIT)
    t.write("modal.lua", MODAL)
    t.env["BLIT_SSH"] = "/usr/bin/false"
    t.env["BLIT_TERM_SHELL"] = "exec env PS1='$ ' /bin/sh -i"
    return MAC if t.mac else OTHER


def run(t, script, file=None, modal=False):
    """The last line the run printed (the test's folder written @); modal: the init.lua with modes."""
    env = {"BLIT_INIT": t.path("modal.lua")} if modal else None
    out = t.once("workdir:%s;%s" % (t.path("work"), script), file or t.path("work/notes.txt"), size="1200x700", env=env)
    return (out[-1] if out else "").replace(t.dir, "@")


def test_the_command_search(t):
    k = setup(t)
    t.check("the search: commands by name, with their keys, the best first", run(t, "key:cmd+shift+p;text:split right;finddump"), "commands [split right] %d : >%s" % (k["split_keys"].count(" ("), k["split_keys"]))
    t.check("keys typed: the command they are", run(t, "key:cmd+shift+p;text:%s;finddump" % k["panel_typed"]), "commands [%s] 1 : >%s" % (k["panel_typed"], k["panel_keys"]))
    t.check("Option+K, then keys pressed: looked up", run(t, "key:cmd+shift+p;key:alt+K;key:ctrl+Tab;finddump"), "commands [Ctrl+Tab] 1 : >" + k["next_keys"])
    t.check("and Option+K again: back to typing", run(t, "key:cmd+shift+p;key:alt+K;key:alt+K;text:split right;finddump"), "commands [split right] %d : >%s" % (k["split_keys"].count(" ("), k["split_keys"]))
    got = run(t, "key:cmd+shift+p;key:Tab;key:ctrl+Tab;finddump")
    if got.startswith("commands [] "):
        got = "nothing looked up"
    t.check("Tab does not look keys up", got, "nothing looked up")


def test_blit_keys(t):
    # init.lua's blit.keys: a command's keys, wherever they are shown and run.
    k = setup(t)
    mine = "lua:blit.keys['Show Build'] = '<C-S-y>'"
    t.check("the command search shows the key init.lua gave it", "Show Build (Ctrl+Shift+Y)" in run(t, mine + ";key:cmd+shift+p;text:show build;finddump"), True)
    t.check("keys looked up: that command", run(t, mine + ";key:cmd+shift+p;key:alt+K;key:ctrl+shift+y;finddump"), "commands [Ctrl+Shift+Y] 1 : >Show Build (Ctrl+Shift+Y)")
    t.check("the key runs it", run(t, "lua:blit.keys['Dismiss the messages'] = '<C-S-y>';lua:blit.notify('hello there');frame;key:ctrl+shift+y;toastdump"), "no messages")
    t.check("false: no keys", "Show Build (" in run(t, "lua:blit.keys['Show Build'] = false;key:cmd+shift+p;text:show build;finddump"), False)
    gone = run(t, "lua:blit.keys['Show Build'] = '<C-S-y>';lua:blit.keys['Show Problems'] = '<C-S-y>';key:cmd+shift+p;text:show build;finddump")
    t.check("a key given to another command: no longer the first's", "Show Build (" in gone, False)
    t.check("a name that is no command: said", "no command is called" in " ".join(t.once("lua:blit.keys['No such thing'] = '<C-x>'", t.path("work/notes.txt"))), True)
    t.check("a key with no Ctrl, Alt or Cmd: said", "it is the text's" in " ".join(t.once("lua:blit.keys['Show Build'] = 'x'", t.path("work/notes.txt"))), True)


def test_blit_keys_in_the_trees_menu(t):
    # The file tree's menu names the keys as init.lua's blit.keys has them:
    # New file's moved, and none beside one whose keys another command took.
    setup(t)
    b = t.blit(t.path("work/notes.txt"), cwd=t.path("work"))
    b("key:cmd+shift+E;treewait;settle;frame")
    row = next((m.group(1) for m in [re.search(r"notes\.txt@([0-9]+)", b.one("treedump"))] if m), None)
    x = drive.Layout(b("frame;layoutdump")).panel[0] + 60
    menu = "rclick:%d,%s;frame;contextdump:keys" % (x, row)
    was = b.one(menu)
    b("key:Escape;lua:blit.keys['New file'] = '<C-S-y>';lua:blit.keys['Show Build'] = '<F2>'")
    now = b.one(menu)
    item = lambda s, name: next((i.strip(" >") for i in s.split(": ", 1)[1].split(" | ") if i.strip(" >").startswith(name)), "none")
    t.check("as they were", ("(" in item(was, "New file"), "(F2)" in item(was, "Rename")), (True, True))
    t.check("New file's, moved", (item(now, "New file") != item(was, "New file"), "(" in item(now, "New file")), (True, True))
    t.check("Rename's F2, another command's now", "(F2)" in item(now, "Rename"), False)


def test_desktop_keys(t):
    # The desktop's chords (gsettings, IBus) that are a command's too: in Show the key conflicts.
    if t.mac:
        return
    setup(t)
    t.env["BLIT_DESKTOP_KEYS"] = "the desktop's switch-to-workspace-left=<Control><Alt>Left;IBus's hotkey=<Control>period"
    out = " ".join(t.once("command:Show the key conflicts;frame;lua:print(table.concat(blit.lines(0, 1, -1), '|'))", t.path("work/notes.txt"), size="1200x700"))
    t.check("the workspace key over the split's: listed", "Ctrl+Alt+Left: the desktop's switch-to-workspace-left has it, before \"Go to the split on the left\"" in out, True)
    t.check("IBus's emoji key over Stop the build: listed", "IBus's hotkey has it, before" in out, True)


def test_a_mapping_that_takes_a_key(t):
    # A script's mapping that takes a command's key: keys looked up name it
    # first, and Enter runs it, as the key would.
    k = setup(t)
    mapped = "frame;lua:blit.map('n','%s',function() blit.notify('mine') end, { desc = 'mine' })" % k["panel_map"]
    named = "commands [%%s] 2 : >Mapping %s (n): mine (%s) %s" % (k["panel_map"], k["panel_chord"], k["panel_keys_modal"])
    t.check("a mapping that takes a command's key: named first", run(t, mapped + ";key:cmd+shift+p;key:alt+K;key:cmd+B;finddump", modal=True), named % k["panel_chord"])
    t.check("and the same for its keys typed", run(t, mapped + ";key:cmd+shift+p;text:%s;finddump" % k["panel_typed"], modal=True), named % k["panel_typed"])
    t.check("Enter on it runs the mapping", run(t, mapped + ";key:cmd+shift+p;key:alt+K;key:cmd+B;key:Return;frame", modal=True), "blit: mine")


def test_keys_that_work_here(t):
    # With modes on, Vim has Ctrl+W, Ctrl+K and others in Normal mode where
    # Ctrl is the editor's key: the search shows the key that works first,
    # and keys looked up that are Vim's say so, with the one that works.
    k = setup(t)
    got = run(t, "key:cmd+shift+p;text:close the tab;finddump", modal=True)
    t.check("the key that works here first", "Close the tab (%s)" % ("Cmd+W" if t.mac else "Ctrl+F4  Ctrl+W") in got, True)
    if not t.mac:
        t.check("keys looked up that are Vim's: said, with the one that works", run(t, "key:ctrl+shift+p;key:alt+K;key:ctrl+w;finddump", modal=True).split(" (Ctrl+W is")[-1], " Vim's in Normal mode here: Close the tab is Ctrl+F4)")
        t.check("Search everywhere has a key Vim leaves", run(t, "key:ctrl+shift+k;finddump", modal=True).split(" [")[0], "everywhere")
    t.check("a terminal's Copy: the key the terminal leaves first", "Copy (%s)" % ("Cmd+C" if t.mac else "Ctrl+Shift+C  Ctrl+C") in run(t, "key:ctrl+`;frame;key:cmd+shift+p;text:copy;finddump"), True)


def test_vims_window_keys(t):
    # Ctrl-W v and s split showing the same file, as Vim's do (n: an empty
    # one), and Ctrl-W > < + - size the split.
    setup(t)
    t.check("Ctrl-W v: the same file beside it", run(t, "vim:<C-w>v;frame;dump", modal=True), "H([notes.txt*] | >[notes.txt*])0.50")
    t.check("Ctrl-W s, then + twice: taller", run(t, "vim:<C-w>s;vim:<C-w>+;vim:<C-w>+;frame;dump", modal=True), "V([notes.txt*] / >[notes.txt*])0.40")
    t.check("Ctrl-W v, then <: narrower", run(t, "vim:<C-w>v;vim:<C-w><lt>;frame;dump", modal=True), "H([notes.txt*] | >[notes.txt*])0.55")
    t.check("Ctrl-W n: an empty one below", run(t, "vim:<C-w>n;frame;dump", modal=True), "V([notes.txt*] / >[untitled*])0.50")
    t.check(":vsplit: the same file", run(t, "vim::vsplit<CR>;frame;dump", modal=True), "H([notes.txt*] | >[notes.txt*])0.50")


def test_keys_for_tabs_and_splits(t):
    k = setup(t)
    w = t.path("work")
    t.check("a command run from the search: as its keys would", run(t, "key:cmd+shift+p;text:split below;key:Return;frame;dump"), "V([notes.txt*] / >[untitled*])0.50")
    t.check("the split wider (two twentieths)", run(t, "key:cmd+\\;key:Escape;keyof:Make the split wider;keyof:Make the split wider;frame;dump"), "H([notes.txt*] | >[untitled*])0.40")
    t.check("and by its keys", run(t, "key:cmd+\\;key:Escape;key:%s;key:%s;frame;dump" % (k["wider"], k["wider"])), "H([notes.txt*] | >[untitled*])0.40")
    t.check("no keys are two commands'", run(t, "frame;keyclashes"), "no clashes")
    t.check("the tab one place left", run(t, "key:cmd+t;key:cmd+t;key:ctrl+shift+pageup;frame;dump"), ">[notes.txt untitled* untitled]")
    t.check("the tab left with keys a MacBook has (Cmd+Option+Shift+[)", run(t, "open:%s/long.txt;open:%s/short.txt;key:cmd+alt+shift+[;key:cmd+alt+shift+[;frame;dump" % (w, w)), ">[short.txt* notes.txt long.txt]")
    t.check(
        "and right (Cmd+Option+Shift+]), and Cmd+Shift+] still goes to the next tab",
        run(t, "open:%s/long.txt;open:%s/short.txt;key:cmd+1;key:cmd+alt+shift+];frame;dump;key:cmd+shift+];frame;dump" % (w, w)),
        ">[long.txt notes.txt short.txt*]",
    )
    t.check("the tab into a split of its own, and back", run(t, "key:cmd+t;key:cmd+alt+shift+right;frame;dump;key:cmd+alt+shift+left;frame;dump"), ">[notes.txt untitled*]")
    t.check("the tab to a new split below", run(t, "key:cmd+t;key:cmd+alt+shift+down;frame;dump"), "V([notes.txt*] / >[untitled*])0.50")
    t.check("a split's only tab: the split goes beside the one next to it (the terminals' beside the file)", run(t, "key:ctrl+`;frame;keyof:Move the tab to the split on the right;frame;dump"), "H([notes.txt*] | >[Terminal*])0.50")
    t.check("a folder chosen by its path", run(t, "key:cmd+shift+o;finddump"), "folder [@/work/] 2 : >./ ../")


def test_back_and_forward(t):
    # Back (Ctrl+-) and forward (Ctrl+Shift+-) through one list of the places
    # jumps started from: Go to file, Search in files, Vim's G and marks, in
    # any mode, with no language server.
    setup(t)
    long_ = t.path("work/long.txt")
    to40 = "key:cmd+p;text:long.txt;findwait;key:Return;key:cmd+p;text::40;key:Return"
    t.check("Go to file and its :line go into the list", run(t, to40 + ";frame;jumpdump"), "notes.txt:1 long.txt:1 >")
    t.check("Ctrl+- back to where each began, the file before too", run(t, to40 + ";keyof:Go back;keyof:Go back;frame;statusdump"), "notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text")
    t.check(
        "Ctrl+Shift+- forward again, to where the walk back began",
        run(t, to40 + ";keyof:Go back;keyof:Go back;keyof:Go forward;keyof:Go forward;frame;jumpdump;statusdump"),
        "long.txt | Ln 40, Col 1 Spaces: 4 LF Plain text",
    )
    t.check("a line found by Search in files, and back", run(t, "key:cmd+shift+f;text:the word;findwait;key:Return;keyof:Go back;frame;statusdump"), "notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text")
    mark = "vim:G;key:cmd+p;text:short.txt;findwait;key:Return;vim:jjmagg'a"
    t.check("Vim's long moves go in too: G, a mark", run(t, mark + ";jumpdump", long_, modal=True), "long.txt:1 long.txt:60 short.txt:3 short.txt:1 >")
    t.check("Ctrl-O walks the same list, across files, and Ctrl-I comes back", run(t, mark + ";vim:<C-o>;vim:<C-o>;vim:<C-o>;vimdump;vim:<C-i>;vim:<C-i>;frame;vimdump", long_, modal=True), "NORMAL |  | 1:1 | one")
    t.check("Ctrl+- in Insert mode too, which it stays in", run(t, "vim:Ggg;vim:i;keyof:Go back;frame;vimdump", long_, modal=True), "INSERT | -- INSERT -- | 60:1 | line 60 of long")
    t.check(
        "and to another file from Insert mode (Vim starts there in Normal mode)",
        run(t, "vim:G;key:cmd+p;text:short.txt;findwait;key:Return;vim:i;keyof:Go back;frame;vimdump", long_, modal=True),
        "NORMAL |  | 60:1 | line 60 of long",
    )


@drive.split
def test_every_command(t):
    # Every command, from the search (Quit and Close the tab end the run; the
    # rest leave it going); run in parts, each part runs its share of them.
    setup(t)
    commands = [re.sub(r";.*", "", l.split("\t")[0]) for l in t.once("commands", size="1200x700")]
    bad = 0
    for c in t.part(commands):
        b = t.blit(t.path("work/notes.txt"), size="1200x700")
        try:
            out = b("workdir:%s;command:%s;frame;frame;key:Escape;frame" % (t.path("work"), c))
            b.close()
            code = b.proc.returncode
        except drive.Failed as e:
            out, code = [str(e)], b.proc.poll()
        if any("command: no" in l for l in out):
            code = 99
        if code != 0:
            print('FAIL: command "%s" (exit %s): %s' % (c, code, "\n".join(out[-2:])))
            bad += 1
        t.blits.remove(b)
    got = "%d commands, %d failed" % (len(commands), bad)
    if re.fullmatch(r"([6-9][0-9]|[1-9][0-9]{2,}) commands, 0 failed", got):
        got = "every command runs"
    t.check("every command runs from the search", got, "every command runs")

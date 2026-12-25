"""The messages' boxes (applua.cpp notify, appinstall.cpp): each has a
close button, and only its own button does what it offers; Esc and
"Dismiss the messages" shut them, "Press the message's button" presses the
newest one's; their time stands still under the pointer; three on show at
most, a plain note pushed out before an error or an offer, and an offer
that went untaken kept in the Messages list; and never over the newest
lines of the terminals' split.
"""

import re

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
APT_CACHE = "#!/bin/sh\ncase \"$1\" in show) echo 'Package: hunspell'; echo 'Size: 250000';; policy) echo '  Candidate: 1.7';; esac\n"
OS_RELEASE = 'PRETTY_NAME="Ubuntu 24.04.5 LTS"\nNAME="Ubuntu"\nID=ubuntu\nID_LIKE=debian\n'


def setup(t, modal=False):
    t.write("bin/apt-cache", APT_CACHE, 0o755)
    t.write("bin/apt-get", "#!/bin/sh\nexit 0\n", 0o755)
    t.write("os-release", OS_RELEASE)
    t.write("a.txt", "one\ntwo\n")
    t.init(INIT.replace("modal = false", "modal = true") if modal else INIT)
    t.env.update({"PATH": t.path("bin") + ":/usr/bin:/bin", "BLIT_OS_RELEASE": t.path("os-release"), "BLIT_INSTALL_MANAGERS": "apt-get"})


def run(t, script, **kw):
    return " ;; ".join(l.replace(t.dir, "@") for l in t.once(script, t.path("a.txt"), size="1200x700", **kw) if not l.startswith(("[", "blit: ")))


def test_close_button(t):
    setup(t)
    boxes = run(t, "lua:blit.notify('hello there');frame;toastboxes")
    t.check("a message has a close button, inside its box, and no button of its own", re.sub(r"[0-9]+", "#", boxes), "hello there: box #,# #x# close #,# #x# button none")
    t.check("its close button shuts it", run(t, "lua:blit.notify('hello there');frame;toastat:close;toastdump"), "no messages")
    t.check("a click on its body is the message's (it stays; nothing under it is clicked)", run(t, "lua:blit.notify('hello there');frame;toastat:body;toastdump"), "hello there")


def test_only_the_button_acts(t):
    setup(t)
    mine = "hunspell is not installed on %s [Install]" % t.machine
    t.check("a click on an offer's body does not do what it offers", run(t, "missing:hunspell;frame;toastat:body;toastdump;installdump"),
            mine + " ;; hunspell on %s" % t.machine)
    t.check("its close button shuts it without doing it", run(t, "missing:hunspell;frame;toastat:close;toastdump;installdump"), "no messages ;; hunspell on %s" % t.machine)
    t.check("its button does", ">Install Not now" in run(t, "missing:hunspell;frame;toastat:button;installwait;finddump"), True)


def test_keyboard(t):
    setup(t)
    t.check("Esc shuts the messages (no modes)", run(t, "lua:blit.notify('one');lua:blit.notify('two');frame;key:Escape;toastdump"), "no messages")
    t.check("Dismiss the messages does too", run(t, "lua:blit.notify('one');frame;command:Dismiss the messages;toastdump"), "no messages")
    t.check("Press the message's button presses the newest offer's", ">Install Not now" in run(t, "missing:hunspell;frame;command:Press the message's button;installwait;finddump"), True)
    t.check("...as its key does", ">Install Not now" in run(t, "missing:hunspell;frame;key:cmd+shift+Return;installwait;finddump"), True)
    t.check("an offer shut by Esc is still there to press", ">Install Not now" in run(t, "missing:hunspell;frame;key:Escape;toastdump;command:Press the message's button;installwait;finddump"), True)


def test_keyboard_vim(t):
    setup(t, modal=True)
    t.check("Esc in Normal mode shuts them", run(t, "lua:blit.notify('a long enough message that it is a box and not the bottom line, said here', 'warn');frame;key:Escape;toastdump"), "no messages")
    t.check("Esc that leaves Insert mode leaves them", run(t, "text:i;lua:blit.notify('a long enough message that it is a box and not the bottom line, said here', 'warn');frame;key:Escape;toastdump"),
            "a long enough message that it is a box and not the bottom line, said here")


def test_said_again(t):
    setup(t)
    wide = lambda script: int(re.search(r" box [0-9]+,[0-9]+ ([0-9]+)x", run(t, script + ";frame;toastboxes")).group(1))
    say = "lua:blit.notify('hello there')"
    t.check("said again while it is on show: its box has room for the count", wide(say + ";frame;" + say) > wide(say), True)


def test_wide_characters(t):
    # Wrapped at 60 columns, each of these characters two of them (no toolbar: the text's own boxes).
    setup(t)
    t.init(INIT + "blit.opt.editor.toolbar = false\n")
    out = run(t, "lua:blit.notify(('\u5b57'):rep(100));frame;toastboxes")
    w, h = map(int, re.search(r" box [0-9-]+,[0-9]+ ([0-9]+)x([0-9]+)", out).groups())
    t.check("60 columns of 8 points and what is round them, on four lines", (480 <= w <= 530, h > 60), (True, True))


def test_held_under_the_pointer(t):
    setup(t)
    t.check("the pointer over a message: its time stands still", run(t, "lua:blit.notify('hello there');frame;toastat:hover;toastboxes").endswith(" held"), True)
    t.check("...and runs again once it leaves", run(t, "lua:blit.notify('hello there');frame;toastat:hover;toastat:off;toastboxes").endswith(" held"), False)
    # (wait:4600: past a note's 4 s, time itself.)
    t.check("held, it outlives its time (4 s for a note)", run(t, "lua:blit.notify('hello there');frame;toastat:hover;wait:4600;frame;toastdump"), "hello there")


def test_what_goes_first(t):
    setup(t)
    notes = ";".join("lua:blit.notify('note %d')" % i for i in range(1, 4))
    t.check("three notes after an offer: the oldest note goes, the offer stays", run(t, "missing:hunspell;frame;%s;frame;toastdump" % notes),
            "hunspell is not installed on %s [Install] | note 2 | note 3" % t.machine)
    t.check("three notes after an error: the error stays", run(t, "lua:blit.notify('it broke', 'error');%s;frame;toastdump" % notes), "it broke | note 2 | note 3")
    pushed = ";".join("lua:blit.notify('bad %d', 'error')" % i for i in range(1, 4))
    t.check("an offer pushed out by errors is kept: its button still pressed from the keyboard",
            ">Install Not now" in run(t, "missing:hunspell;frame;%s;frame;toastdump;command:Press the message's button;installwait;finddump" % pushed), True)


def test_not_over_the_terminal(t):
    setup(t)
    out = run(t, "command:Show or hide the terminal;frame;settle;lua:blit.notify('hello there');frame;toastboxes;layoutdump")
    box = re.search(r"hello there: box (\d+),(\d+) (\d+)x(\d+)", out)
    splits = [tuple(int(v) for v in m.groups()) for m in re.finditer(r"split (\d+),(\d+)-(\d+),(\d+)", out)]
    t.check("the message and two splits (the file's, the terminals') are found", (bool(box), len(splits)), (True, 2))
    if box and len(splits) == 2:
        dock = max(splits, key=lambda s: s[1])
        t.check("the message is above the terminals' split", int(box.group(2)) + int(box.group(4)) <= dock[1], True)

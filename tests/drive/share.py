"""Live sharing: two headless blits on this machine, a host and a guest
(sometimes two guests), joined through the host's listener with its join
string, editing the same file: what each types reaches the other, edits
made at once come out the same on both (the host transforms the guest's,
the guest the host's), each sees where the other is and can follow them,
the host's terminal shown read only, saving through the host, and what is
left when the session goes (the guest's copies read only). The listener:
nothing before sharing, a wrong token refused, five and no more listening,
gone once sharing stops.

The transforms themselves are checked at random in C++ too (ctest:
share_ot, tests/share_test.cpp).
"""

import os
import re
import signal
import subprocess

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"
TEXT = "one\ntwo\nthree\n"


def setup(t, text=TEXT):
    t.init(INIT)
    t.env["BLIT_TERM_SHELL"] = "exec env PS1='$ ' %s -i" % ("/bin/dash" if t.mac else "/bin/sh")
    t.write("work/a.txt", text)
    t.write("work/b.txt", "".join("line %d\n" % i for i in range(300)))
    return t.path("work")


def host(t, work, how=""):
    """A host sharing a.txt from work/: the blit and its join string."""
    h = t.blit(os.path.join(work, "a.txt"), env={"BLIT_SHARE_NAME": "ada"})
    h("workdir:%s" % work)
    said = [l for l in h("share" + (":" + how if how else "")) if l.startswith("share: ")]
    return h, said[0][len("share: "):] if said else ""


def guest(t, join, name="bob", want="files: a.txt"):
    g = t.blit(env={"BLIT_SHARE_NAME": name})
    g("sharejoin:%s;sharewait:%s" % (join, want))
    return g


def text(b, name="a.txt"):
    return b.last("sharetext:" + name)


def dump(b, want=""):
    return b.last("sharewait:%s;sharedump" % want if want else "sharedump")


def dump_after(b, join):
    """What joining with a string that is not taken ends in."""
    return b.last("sharejoin:%s;sharewait:ended;sharedump" % join)


def synced(h, *guests):
    """Every guest's edits taken by the host, and every guest at the host's
    version of a.txt."""
    for g in guests:
        g("sharewait")
    v = re.search(r"a\.txt v(\d+)", dump(h)).group(1)
    for g in guests:
        g("sharewait:a.txt v%s" % v)


def test_the_transforms(t):
    t.init(INIT)
    b = t.blit()
    t.check("concurrent edits, transformed both ways and in sessions with messages held back, come out the same", b.last("shareot:300"), "ot: 1500 cases converged")


def test_the_join_string_offered(t):
    # The join string just copied is in the box: one through ssh too.
    t.init(INIT)
    for join in ("127.0.0.1:7000#" + "0" * 32, "ssh://box/7000#" + "0" * 32, "ssh://box/127.0.0.1:7000#" + "0" * 32):
        f = t.write("join.txt", join)
        got = t.once("key:cmd+A;key:cmd+C;command:Join a shared session…;finddump;key:Escape", f)
        t.check("offered: " + join, [l for l in got if join in l] != [], True)
    f = t.write("join.txt", "ssh://box/notes")
    got = t.once("key:cmd+A;key:cmd+C;command:Join a shared session…;finddump;key:Escape", f)
    t.check("what is none is not", [l for l in got if "ssh://box/notes" in l], [])


def test_joined_and_edited(t):
    work = setup(t)
    h, join = host(t, work)
    t.check("the join string: the loopback, a port, a token", re.sub(r":\d+#[0-9a-f]{32}$", ":PORT#TOKEN", join), "127.0.0.1:PORT#TOKEN")
    t.check("the host, before anyone joins", dump(h), "host ada | peers: | files: a.txt v0 | here: a.txt:0 top 0")
    g = guest(t, join)
    t.check("the guest: the host's file, fetched over the connection", text(g), "one|two|three|")
    t.check("the guest's state", re.sub(r" top \d+", "", dump(g)), "guest bob of ada | peers: ada@a.txt:0 | files: a.txt v0 | here: a.txt:0")
    t.check("the host sees the guest", dump(h, "bob@"), "host ada | peers: bob@a.txt:0 top 0 | files: a.txt v0 | here: a.txt:0 top 0")
    # The guest types; the host has it.
    g("text:G ;sharewait")
    t.check("what the guest typed, at the host", (dump(h, "v1"), text(h)), ("host ada | peers: bob@a.txt:2 top 0 | files: a.txt v1 | here: a.txt:2 top 0", "G one|two|three|"))
    # The host types on the second line; the guest has it.
    h("key:Down;key:End;text: 2")
    t.check("what the host typed, at the guest", (re.sub(r"peers: .* \| files", "peers: | files", dump(g, "v2")), text(g)), ("guest bob of ada | peers: | files: a.txt v2 | here: a.txt:2 top 0", "G one|two 2|three|"))
    # Neither has saved: the file on disk is as it was, the host's tab changed.
    with open(os.path.join(work, "a.txt")) as f:
        t.check("nothing written yet", f.read(), TEXT)
    # The guest saves: the host writes its file.
    g("key:cmd+s")
    drive.wait_for(lambda: open(os.path.join(work, "a.txt")).read() != TEXT, 10)
    with open(os.path.join(work, "a.txt")) as f:
        t.check("saved by the host when the guest saved", f.read(), "G one\ntwo 2\nthree\n")
    t.check("the guest is told", [l for l in g("messagewait:ada saved a.txt") if l.startswith("messagewait")], [])


def test_edits_made_at_once(t):
    work = setup(t, "abc\n")
    h, join = host(t, work)
    g = guest(t, join)
    # Each holds what comes, types, and only then takes it in: the guest's
    # first edit is sent as made against version 0 while the host has made
    # its own; its second waits for the first to be answered.
    h("sharehold:1")
    g("sharehold:1;key:Right;text:X;text:Y")
    h("key:Right;text:Z")
    h("sharehold:0;sharewait:v2")
    g("sharehold:0;sharewait:v3")
    dump(h, "v3")
    t.check("both the same, the host's insert first where both put text in at one place", (text(h), text(g)), ("aZXYbc|", "aZXYbc|"))
    # Typed inside what the other takes out: kept on both.
    h("sharehold:1")
    g("sharehold:1;key:End;key:Left;text:Q")  # (between b and c)
    h("key:Home;key:shift+End;key:BackSpace")  # (the whole line taken out)
    h("sharehold:0;sharewait")
    g("sharehold:0;sharewait")
    dump(h, "v")
    t.check("what one typed inside what the other took out survives, on both", (text(h), text(g)), ("Q|", "Q|"))
    # Many at once, unheld: whatever the order, the two come out the same.
    for i in range(6):
        g("text:g%d" % i)
        h("text:h%d" % i)
    synced(h, g)
    got_h, got_g = text(h), text(g)
    t.check("typed at once, both come out the same", got_g, got_h)
    t.check("and everything typed is there", sorted(re.findall(r"[gh]\d", got_h)), sorted(["g%d" % i for i in range(6)] + ["h%d" % i for i in range(6)]))


def test_undo_is_your_own(t):
    work = setup(t, "abc\n")
    h, join = host(t, work)
    g = guest(t, join)
    h("key:End;text:HHH")
    g("sharewait:v1;key:Home;text:G;sharewait")
    dump(h, "v2")
    h("key:cmd+z")
    g("sharewait:v3")
    t.check("the host's undo takes back its own typing, not the guest's", (text(h), text(g)), ("Gabc|", "Gabc|"))
    g("key:cmd+z;sharewait")
    dump(h, "v4")
    t.check("and the guest's its own", (text(h), text(g)), ("abc|", "abc|"))


def test_where_each_is(t):
    work = setup(t)
    h, join = host(t, work)
    g = guest(t, join)
    g("key:Down;key:Right;sharewait")
    t.check("the guest's cursor, at the host", dump(h, "bob@a.txt:5"), "host ada | peers: bob@a.txt:5 top 0 | files: a.txt v0 | here: a.txt:0 top 0")
    rows = h.last("rowsdump:3").split(" | ")
    t.check("drawn: the guest's name after its line", rows[2].rstrip() if len(rows) > 2 else rows, "two  # bob")
    h("key:Down;key:Down;key:shift+End")
    t.check("the host's selection, at the guest", re.sub(r" top \d+", "", dump(g, "ada@a.txt:13-8")), "guest bob of ada | peers: ada@a.txt:13-8 | files: a.txt v0 | here: a.txt:5")
    rows = g.last("rowsdump:3").split(" | ")
    t.check("drawn at the guest: the host's name", rows[3].rstrip() if len(rows) > 3 else rows, "three  # ada")
    # A second guest sees both.
    c = guest(t, join, "cy")
    t.check("a second guest: the host and the first guest", re.sub(r" top \d+", "", dump(c, "bob@")), "guest cy of ada | peers: ada@a.txt:13-8 bob@a.txt:5 | files: a.txt v0 | here: a.txt:0")
    t.check("and they see it", re.sub(r" top \d+", "", dump(g, "cy@")), "guest bob of ada | peers: ada@a.txt:13-8 cy@a.txt:0 | files: a.txt v0 | here: a.txt:5")
    c("text:C;sharewait")
    t.check("what one guest types reaches the other", text(g) if dump(g, "v1") else "", "Cone|two|three|")


def test_following(t):
    work = setup(t)
    h, join = host(t, work)
    g = guest(t, join)
    # The host opens another file: the guest has it, and stays where it is.
    h("open:%s" % os.path.join(work, "b.txt"))
    t.check("a file the host opens is shared", re.sub(r"peers: .* \| files", "peers: | files", dump(g, "b.txt v0")), "guest bob of ada | peers: | files: a.txt v0 b.txt v0 | here: a.txt:0 top 0")
    h("open:%s" % os.path.join(work, "a.txt"))
    g("sharefollow:ada")
    h("open:%s;key:PageDown;key:PageDown;sharewait" % os.path.join(work, "b.txt"))
    top = re.search(r"peers: ada@b\.txt:\d+ top (\d+)", dump(g, "ada@b.txt"))
    t.check("the host has scrolled", bool(top) and int(top.group(1)) > 10, True)
    want = "here: b.txt:0 top %s" % (top.group(1) if top else "?")
    t.check("following: the guest's view goes to the host's file, at its scroll", dump(g, want).split(" | ")[-2:], ["following ada", want])
    # Typing stops following.
    g("text:x;sharewait")
    t.check("typing stops following", "following" in dump(g), False)
    # And the host, who follows a guest.
    h("open:%s;sharefollow:bob" % os.path.join(work, "a.txt"))
    dump(h, "following bob")
    g("key:PageDown;sharewait")
    dump(h, "here: b.txt")
    t.check("the host follows a guest, and what the guest types does not stop it", (g("text:y;sharewait"), h("sharetextwait:b.txt|lyine"), "following bob" in dump(h))[2], True)
    h("text:z;sharewait")
    t.check("the host's typing does", "following" in dump(h), False)


def test_the_terminal_shown(t):
    work = setup(t)
    h, join = host(t, work)
    g = guest(t, join)
    h("term;frame;termwait:$;text:echo shared-$((40+2));key:Return;termwait:shared-42;termlast:$;shareterm")
    m = re.search(r"files: a\.txt v0 (.*) \(terminal\)", dump(g, "(terminal)"))
    name = m.group(1) if m else "?"
    t.check("the host's terminal at the guest, read only", (g.one("sharetextwait:%s|shared-42" % name), text(g, name).endswith(" (read only)")), ("", True))
    h("text:echo more-$((1+1));key:Return;termwait:more-2;termlast:$")
    t.check("what it prints next comes too", g.one("sharetextwait:%s|more-2" % name), "")
    t.check("the host's view of it", dump(h).split(" | ")[-2:], ["files: a.txt v0", "terminal shown"])
    h("shareterm")
    t.check("no longer shown: gone from the guest's session", dump(g, "!(terminal)").split(" | ")[2], "files: a.txt v0")


def test_left_and_ended(t):
    work = setup(t)
    h, join = host(t, work)
    g = guest(t, join)
    # The guest leaves: the host is told; the guest's copy stays, read only.
    g("sharestop")
    t.check("the host, once the guest has left", dump(h, "peers: |"), "host ada | peers: | files: a.txt v0 | here: a.txt:0 top 0")
    t.check("the guest's copy, read only", text(g), "one|two|three| (read only)")
    g("text:Q")
    t.check("typing there changes nothing", text(g), "one|two|three| (read only)")
    # A guest whose host stops sharing.
    g2 = guest(t, join, "cy")
    h("sharestop")
    t.check("the host stopped sharing: the guest is told", dump(g2, "ended"), "ended: the host stopped sharing")
    t.check("and its copy is read only, with a note", (text(g2), "disconnected" in g2.last("tabsdump")), ("one|two|three| (read only)", True))
    # The listener went with the sharing.
    g3 = t.blit()
    t.check("nothing listens once sharing stops", [l for l in g3("sharejoin:%s" % join) if "Cannot join" in l], ["blit: Cannot join %s: connection refused" % join[:join.rfind("#")]])
    # A host that goes away all at once.
    h2, join2 = host(t, work)
    g4 = guest(t, join2, "dee")
    h2.close()
    t.check("a host gone: the guest's copy read only", (dump(g4, "ended"), text(g4)), ("ended: closed by the other end", "one|two|three| (read only)"))


def test_the_token(t):
    work = setup(t)
    h, join = host(t, work)
    bad = re.sub(r"#.*", "#" + "0" * 32, join)
    g = t.blit(env={"BLIT_SHARE_NAME": "eve"})
    t.check("a wrong token: refused", [l for l in g("sharejoin:%s;sharewait:ended;sharedump" % bad) if l.startswith("blit: Could not") or l.startswith("ended")], ["blit: Could not join: wrong token", "ended: wrong token"])
    for _ in range(4):
        g("sharejoin:%s;sharewait:ended" % bad)
    t.check("five wrong tokens: the host listens no more", dump(h, "not listening"), "host ada (not listening) | peers: | files: a.txt v0 | here: a.txt:0 top 0")
    g2 = t.blit()
    t.check("not even the right token is taken now", [l for l in g2("sharejoin:%s" % join) if "Cannot join" in l], ["blit: Cannot join %s: connection refused" % join[:join.rfind("#")]])


def test_a_guest_who_reads_only(t):
    work = setup(t)
    h, join = host(t, work)
    g = guest(t, join)
    h("shareguest:read:bob")
    t.check("the guest is told, and its copy is read only", "a.txt v0 (read only)" in dump(g, "(read only)"), True)
    g("text:X;save;settle")
    t.check("what it types and saves changes nothing", (text(g), text(h), open(t.path("work/a.txt")).read()), ("one|two|three| (read only)", "one|two|three|", TEXT))
    h("text:H")
    t.check("it still sees the host's edits", g.one("sharetextwait:a.txt|Hone"), "")
    t.check("the host sees who reads only", "bob (read only)" in dump(h), True)
    h("shareguest:edit:bob")
    g("sharewait:!(read only);key:End;text:!;sharewait")
    synced(h, g)
    t.check("let edit again: its edit reaches the host", (text(h), text(g)), ("Hone!|two|three|",) * 2)


def test_a_guest_removed(t):
    work = setup(t)
    h, join = host(t, work)
    g, c = guest(t, join), guest(t, join, "cy")
    h("shareguest:remove:bob")
    t.check("the guest is told why", dump(g, "ended"), "ended: ada removed you from the session")
    t.check("the other one stays", ("cy" in dump(h), "bob" in dump(h)), (True, False))
    c("text:C")
    synced(h, c)
    t.check("and still edits", text(h), "Cone|two|three|")
    again = t.blit(env={"BLIT_SHARE_NAME": "bob"})
    t.check("the join string it had is refused", "wrong token" in dump_after(again, join), True)
    now = h.one("sharejoinstr")
    t.check("a new one at the same address", (now != join, now.split("#")[0]), (True, join.split("#")[0]))
    t.check("which works", text(guest(t, now, "dee")), "Cone|two|three|")


def test_a_unix_socket(t):
    work = setup(t)
    h, join = host(t, work, "unix")
    t.check("the join string: a socket", re.sub(r"blit-share-[^/]+/socket#[0-9a-f]{32}$", "blit-share-X/socket#TOKEN", join).split("/")[-2:], ["blit-share-X", "socket#TOKEN"])
    g = guest(t, join)
    g("text:U;sharewait")
    t.check("joined and edited through it", (dump(h, "v1") != "", text(h)), (True, "Uone|two|three|"))
    path = join[len("unix:"):join.rfind("#")]
    h("sharestop")
    t.check("the socket goes when sharing stops", os.path.exists(path), False)


def test_over_ssh(t):
    # A host working on another machine (the fake ssh's, which is this one)
    # shares over ssh: the port is listened on there, through blit's agent;
    # a guest there joins with the join string as that machine names it,
    # and a guest elsewhere through ssh (ssh://box/PORT#TOKEN).
    work = setup(t)
    home = t.path("there")
    t.write("there/work/notes.txt", "hello\n")
    t.write("home/.ssh/config", "Host box\n    HostName example.invalid\n")
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": home, "BLIT_FAKE_DOWN": t.path("down")})
    agent = os.path.join(home, ".cache", "blit", "blit-agent")
    try:
        h = t.blit("ssh://box" + home + "/work/notes.txt", env={"BLIT_SHARE_NAME": "ada"})
        h("remotewait;share:ssh=box")
        got = dump(h, "(over ssh: 127")
        m = re.search(r"\(over ssh: (127\.0\.0\.1:(\d+)#([0-9a-f]+))\)", got)
        t.check("the join string, as the machine there names it", bool(m), True)
        if not m:
            return
        g = guest(t, m.group(1), want="files: notes.txt")
        t.check("a guest there: the host's file", text(g, "notes.txt"), "hello|")
        c = guest(t, "ssh://box/%s#%s" % (m.group(2), m.group(3)), "cy", want="files: notes.txt")
        c("text:C;sharewait")
        t.check("a guest through ssh: its edit reaches the host and the other guest", (text(h, "notes.txt") if dump(h, "notes.txt v1") else "", g.one("sharetextwait:notes.txt|Chello")), ("Chello|", ""))
        h("sharestop")
    finally:
        r = subprocess.run(["pgrep", "-f", agent], stdout=subprocess.PIPE, text=True)
        for p in r.stdout.split():
            try:
                os.kill(int(p), signal.SIGKILL)
            except ProcessLookupError:
                pass

"""Git in the editor, end to end: scratch repositories with a "server" beside
them (a bare repository on this disk, so nothing leaves the machine), the
editor driven by scripted keys and by the Git tab's actions, and what git
then reports to the editor printed and compared. Where it matters the
repositories themselves are asked too.

(The shell suite ran its groups one after another on the same repositories;
here each test makes the state the groups before it left, with git itself,
where it builds on it.)
"""

import filecmp
import json
import os
import re
import shutil
import subprocess
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"
# The ends of the file: Cmd+Up and Cmd+Down on a Mac, Ctrl+Home and Ctrl+End elsewhere.
DOC_START, DOC_END = ("cmd+Up", "cmd+Down") if sys.platform == "darwin" else ("ctrl+Home", "ctrl+End")
POEM = "one\ntwo\nthree\nfour\nfive\n"


def setup(t):
    t.tool("git")
    t.init(INIT)
    t.env.update({"GIT_CONFIG_GLOBAL": "/dev/null", "GIT_CONFIG_SYSTEM": "/dev/null"})
    # (No sessions kept, as the shell suite's runs kept none: each run opens what it is given alone.)
    t.env.pop("BLIT_RECENT_FILE", None)


def git(t, who, *args, env=None):
    """git in t.dir/WHO (who None: t.dir): its output, its errors left out."""
    e = dict(t.env)
    e.update(env or {})
    cmd = ["git"] + (["-C", t.path(who)] if who else []) + list(args)
    return subprocess.run(cmd, env=e, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout


def short(t, who, rev):
    return git(t, who, "rev-parse", "--short", rev).strip()


def fresh(t):
    """A server and two people's copies of it, with one commit."""
    for d in ("server.git", "ada", "bo"):
        subprocess.run(["rm", "-rf", t.path(d)])
    git(t, None, "init", "-q", "--bare", "-b", "main", t.path("server.git"))
    for who in ("ada", "bo"):
        git(t, None, "clone", "-q", t.path("server.git"), t.path(who))
        git(t, who, "config", "user.name", who)
        git(t, who, "config", "user.email", who + "@example.invalid")
        git(t, who, "config", "commit.gpgsign", "false")
    t.write("ada/poem.txt", POEM)
    t.write("ada/other.txt", "keep\n")
    git(t, "ada", "add", "-A")
    git(t, "ada", "commit", "-q", "-m", "Start")
    git(t, "ada", "push", "-q", "-u", "origin", "main")
    git(t, "bo", "pull", "-q")


def read(path):
    with open(path) as f:
        return f.read()


def fix(got):
    # (The status bar's icons beside a branch and another machine are the
    # font's, where it has them: the words are what is compared.)
    return got.replace("⎇ ", "").replace("⇄ ", "").replace(" ", "")


def check(t, what, got, want):
    t.check(what, fix(got), want)


def lines(t, script, file=None, size="1200x700", init=None, env=None, args=()):
    """What the run printed, each line, but those git's own warnings ("blit: git ...")."""
    e = dict(env or {})
    if init:
        e["BLIT_INIT"] = t.path(init)
    out = t.once(script, *([file] if file else []), size=size, env=e, args=args)
    return [l for l in out if not l.startswith("blit: git")]


def run(t, file, script, **kw):
    """The last line printed by the script's dumps."""
    out = lines(t, script, file, **kw)
    return out[-1] if out else ""


def joined(out, sep="/"):
    return "".join(l + sep for l in out)


def path_without(t, *names):
    """A PATH of /usr/bin's and /bin's programs but not those named (tests/without.sh)."""
    p = t.path("without-" + "-".join(names))
    subprocess.run(["sh", "-c", '. "%s/without.sh" && without "$@"' % t.here, "sh", p] + list(names), check=True)
    return p


def test_blame(t):
    setup(t)
    fresh(t)
    poem = t.path("ada/poem.txt")
    check(t, "a clean copy, and no blame until it is asked for", run(t, poem, "frame;gitdump"), 'main | branches *main origin/main | commits 1 "Start" | lines')
    check(t, "Cmd+Option+B shows blame (and is not taken for Cmd+B, which hides the side panel)", run(t, poem, "frame;gitwait;key:cmd+alt+B;gitwait;gitdump"), 'main | branches *main origin/main | commits 1 "Start" | lines | blame ada: Start')
    check(t, "and again takes it away", run(t, poem, "frame;gitwait;key:cmd+alt+B;gitwait;key:cmd+alt+B;gitwait;gitdump"), 'main | branches *main origin/main | commits 1 "Start" | lines')
    check(t, "so does the Git tab's Blame", run(t, poem, "frame;git:blame;gitdump"), 'main | branches *main origin/main | commits 1 "Start" | lines | blame ada: Start')
    t.write("blame.lua", INIT + "blit.opt.git.blame = true\n")
    check(t, "blame is no setting: init.lua cannot turn it on everywhere", run(t, poem, "frame;gitdump", init="blame.lua"), 'main | branches *main origin/main | commits 1 "Start" | lines')


def test_blame_ignore_revs(t):
    # A reformatting commit named in .git-blame-ignore-revs is passed over:
    # its lines are blamed on the commit before it; with
    # git.blame_ignore_revs off they are its own.
    setup(t)
    fresh(t)
    poem = t.path("ada/poem.txt")
    t.write("ada/poem.txt", "ONE\ntwo\nthree\nfour\nfive\n")
    git(t, "ada", "commit", "-qam", "Reformat", "--author", "bo <bo@example.invalid>")
    t.write("ada/.git-blame-ignore-revs", "# the reformatting\n" + git(t, "ada", "rev-parse", "HEAD"))
    blame = "frame;gitwait;key:cmd+alt+B;gitwait;gitdump"
    check(t, "the reformatting passed over", re.sub(r".* \| blame ", "", run(t, poem, blame)), "ada: Start")
    t.write("noignore.lua", INIT + "blit.opt.git.blame_ignore_revs = false\n")
    check(t, "git.blame_ignore_revs off: its own", re.sub(r".* \| blame ", "", run(t, poem, blame, init="noignore.lua")), "bo: Reformat")


def test_permalink(t):
    # A link to the lines chosen on the server origin is on, at the commit
    # checked out: GitHub's form, GitLab's, Bitbucket's.
    setup(t)
    fresh(t)
    poem = t.path("ada/poem.txt")
    sha = git(t, "ada", "rev-parse", "HEAD").strip()
    copy = "frame;gitwait;key:Down;key:shift+Down;key:shift+Down;command:Git: Copy a link to the lines on the server"
    for url, want in (("git@github.com:ada/the-poem.git", "https://github.com/ada/the-poem/blob/%s/poem.txt#L2-L3"),
                      ("https://gitlab.example.com/group/sub/poem.git", "https://gitlab.example.com/group/sub/poem/-/blob/%s/poem.txt#L2-3"),
                      ("ssh://git@bitbucket.org:22/ada/poem.git", "https://bitbucket.org/ada/poem/src/%s/poem.txt#lines-2:3")):
        git(t, "ada", "remote", "set-url", "origin", url)
        got = [l for l in lines(t, copy, poem) if "Copied" in l]
        check(t, "a link to lines 2 and 3 on " + url, got[-1] if got else "", "blit: Copied " + want % sha)
    git(t, "ada", "remote", "set-url", "origin", "git@codeberg.org:ada/poem.git")
    got = [l for l in lines(t, "frame;gitwait;key:Down;command:Git: Copy a link to the lines on the server", poem) if "Copied" in l]
    check(t, "one line, on Codeberg (Gitea's form)", got[-1] if got else "", "blit: Copied https://codeberg.org/ada/poem/src/commit/%s/poem.txt#L2" % sha)


def test_blame_to_the_commit_and_back(t):
    # Blame to the commit: the commit that last changed the cursor's line,
    # shown (blame worked out first if it is not on); then the file as that
    # commit's parent had it, blamed, in a tab, and from there back again,
    # to the commit the line came in with. Enter in such a tab: the line's
    # commit.
    setup(t)
    fresh(t)
    poem = t.path("ada/poem.txt")
    t.write("ada/poem.txt", POEM.replace("two", "TWO"))
    git(t, "ada", "commit", "-q", "-am", "Louder")
    t.write("ada/poem.txt", POEM.replace("two", "TWO!"))
    git(t, "ada", "commit", "-q", "-am", "Loudest")
    start, louder, loudest = (short(t, "ada", r)[:7] for r in ("HEAD~2", "HEAD~1", "HEAD"))

    def tabs(out):
        return re.sub(r"([0-9a-f]{7})[0-9a-f]{3}", r"\1", out[-1] if out else "")

    check(t, "the commit of the line, with blame off: worked out, then shown", tabs(lines(t, "frame;gitwait;key:Down;command:Git: Show the commit of the line;gitwait;frame;tabsdump", poem)), "poem.txt | " + loudest)
    got = lines(t, "frame;gitwait;key:Down;command:Git: Blame the line's commit's parent;gitwait;frame;gitwait;tabsdump;gitdump;lsptext", poem)
    check(t, "the file as that commit's parent had it, blamed, in a tab, the cursor on the line", " ;; ".join(tabs([l]) for l in got[-3:]), "poem.txt | poem.txt at %s (blame) ;; main +2 | branches *main origin/main | commits 3 \"Loudest\" | blame tab %s:poem.txt | blame ada: Louder ;; one / TWO / three / four / five / " % (louder, louder))
    back2 = "frame;gitwait;key:Down;command:Git: Blame the line's commit's parent;gitwait;frame;gitwait;command:Git: Blame the line's commit's parent;gitwait;frame;gitwait;"
    got = lines(t, back2 + "tabsdump;gitdump", poem)
    check(t, "and back again from there", " ;; ".join(tabs([l]) for l in got[-2:]), "poem.txt | poem.txt at %s (blame) | poem.txt at %s (blame) ;; main +2 | branches *main origin/main | commits 3 \"Loudest\" | blame tab %s:poem.txt | blame ada: Start" % (louder, start, start))
    out = lines(t, back2 + "command:Git: Blame the line's commit's parent;gitwait;frame", poem)
    check(t, "to the commit it came in with: nothing before it, said", re.sub(r"[0-9a-f]{10}", "HASH", out[-1] if out else ""), "blit: That line came in with HASH, the first commit of the file: nothing before it")
    check(t, "Enter in a blame tab: the line's commit", tabs(lines(t, back2 + "key:Return;gitwait;frame;tabsdump", poem)), "poem.txt | poem.txt at %s (blame) | poem.txt at %s (blame) | %s" % (louder, start, start))


def test_edited_staged_committed_pushed(t):
    setup(t)
    fresh(t)
    poem = t.path("ada/poem.txt")
    got = run(t, poem, "frame;gitwait;key:cmd+alt+B;key:Down;key:End;text: changed;key:%s;text:six;key:Return;key:%s;gitdump" % (DOC_END, DOC_START))
    check(t, "edited and not saved: the changed lines show, git's own status does not", got, 'main | branches *main origin/main | commits 1 "Start" | lines 2~ 6+ | blame ada: Start')
    got = run(t, poem, "frame;gitwait;key:cmd+alt+B;key:Down;key:End;text: changed;key:%s;text:six;key:Return;key:cmd+S;key:%s;key:Down;gitdump" % (DOC_END, DOC_START))
    check(t, "saved: a change, and the changed line is nobody's yet", got, "main | changes M:poem.txt | branches *main origin/main | commits 1 \"Start\" | lines 2~ 6+ | blame Not committed yet")
    got = run(t, poem, "frame;gitwait;key:cmd+alt+B;git:stage:poem.txt;gitdump:a;git:unstage:poem.txt;gitdump:b;git:stage:poem.txt;git:commit:Second verse;gitdump")
    check(t, "staged, unstaged, staged, committed: one commit ahead of the server", got, 'main +1 | branches *main origin/main | commits 2 "Second verse" | lines | blame ada: Start | note Commit: done')
    got = run(t, poem, "frame;gitwait;key:cmd+alt+B;git:push;gitdump")
    check(t, "pushed", got, 'main | branches *main origin/main | commits 2 "Second verse" | lines | blame ada: Start | note Push: done')
    check(t, "the server has it", "".join(l + "," for l in git(t, "server.git", "log", "--format=%s").splitlines()), "Second verse,Start,")


def second_verse(t):
    """(The state the cases above left: Ada's "Second verse" pushed.)"""
    fresh(t)
    t.write("ada/poem.txt", "one\ntwo changed\nthree\nfour\nfive\nsix\n")
    git(t, "ada", "commit", "-q", "-a", "-m", "Second verse")
    git(t, "ada", "push", "-q")


def top_line(t):
    """Ada commits a line at the top, and pushes it."""
    t.write("ada/poem.txt", "zero\n" + read(t.path("ada/poem.txt")))
    git(t, "ada", "commit", "-q", "-a", "-m", "A line at the top")
    git(t, "ada", "push", "-q")


def test_bo_fetches_and_pulls(t):
    # Bo has not pulled yet; then does, with the file open: it is read again.
    setup(t)
    second_verse(t)
    poem = t.path("bo/poem.txt")
    check(t, "fetched (one behind), then pulled", run(t, poem, "frame;gitwait;key:cmd+alt+B;git:fetch;gitdump:fetched;git:pull;gitdump"), 'main | branches *main origin/main | commits 2 "Second verse" | lines | blame ada: Start | note Pull: done')
    check(t, "nothing new to fetch", run(t, poem, "frame;gitwait;key:cmd+alt+B;git:fetch;gitdump"), 'main | branches *main origin/main | commits 2 "Second verse" | lines | blame ada: Start | note Fetch: done')


def test_a_passphrase_asked_in_the_box(t):
    # git here has no terminal to ask at: blit is its GIT_ASKPASS and
    # SSH_ASKPASS, and what it (or the ssh it runs) asks comes to blit's box.
    # Here the ssh that reaches the server is a stand-in (core.sshCommand)
    # that asks for a key's passphrase through $SSH_ASKPASS, as ssh does, and
    # then runs git's command on this disk. A key's passphrase may be kept in
    # the keychain (Tab); the test does not keep it. (The passphrase is the
    # test's own, made up here.)
    setup(t)
    second_verse(t)
    ssh = t.write("askssh.sh", "#!/bin/sh\n"
                  'pw=$("$SSH_ASKPASS" "Enter passphrase for key \'/home/bo/.ssh/id_ed25519\': ") || { echo "bo@box: Permission denied (publickey)." >&2; exit 255; }\n'
                  '[ "$pw" = "sesame-42" ] || { echo "bo@box: Permission denied (publickey)." >&2; exit 255; }\n'
                  'while [ $# -gt 1 ]; do case "$1" in -o|-p) shift 2 ;; -*) shift ;; *) shift; break ;; esac; done\n'
                  'exec /bin/sh -c "$*"\n', 0o755)
    git(t, "bo", "config", "core.sshCommand", ssh)
    git(t, "bo", "config", "ssh.variant", "simple")
    git(t, "bo", "remote", "set-url", "origin", "box:" + t.path("server.git"))
    poem = t.path("bo/poem.txt")

    def note(out):
        m = re.search(r"note ([^|]*)", out[-1] if out else "")
        return m.group(1).strip() if m else joined(out)

    out = lines(t, "frame;gitwait;git:fetch;askwait;finddump;key:Tab;finddump;key:Tab;text:sesame-42;key:Return;gitwait;finddump;gitdump", poem)
    check(t, "a key's passphrase asked in the box (Tab: kept, or not), and git fetched with it", joined(out[:3], " ;; ") + note(out),
          "ask  \"Enter passphrase for key '/home/bo/.ssh/id_ed25519':\" [] (Tab: keep) ;; ask  \"Enter passphrase for key '/home/bo/.ssh/id_ed25519':\" [] keep ;; closed ;; Fetch: done")
    t.check("(origin/main is the server's main)", git(t, "bo", "rev-parse", "origin/main"), git(t, "server.git", "rev-parse", "main"))
    out = lines(t, "frame;gitwait;git:fetch;askwait;key:Escape;gitwait;finddump;gitdump", poem)
    check(t, "Esc: git is told nobody answered", out[-2] + " | " + note(out), "closed | Fetch: fatal: Could not read from remote repository.")
    t.write("quick.lua", INIT + "blit.opt.remote.askpass_timeout = 1\n")
    out = lines(t, "frame;gitwait;git:fetch;askwait;askgone:8000;finddump;gitwait", poem, init="quick.lua")
    # (git's failure, said on stderr, can come before or after the dump.)
    check(t, "unanswered (remote.askpass_timeout = 1): given up, and the box closes", "closed" if "closed" in out else joined(out), "closed")
    t.write("off.lua", INIT + "blit.opt.remote.askpass = false\n")
    out = lines(t, "frame;gitwait;git:fetch;askwait:3000;finddump", poem, init="off.lua")
    check(t, "remote.askpass = false: not asked", joined(out[-2:]), "askwait: none/closed/")


def test_pulled_under_an_open_tab(t):
    # A file changed under an open tab by git is read again: Ada commits, Bo
    # pulls with the file open, types at the end and saves. Both changes must
    # be in the file.
    setup(t)
    second_verse(t)
    git(t, "bo", "pull", "-q")
    top_line(t)
    poem = t.path("bo/poem.txt")
    got = run(t, poem, "frame;git:pull;key:%s;text:seven;key:Return;key:cmd+S;gitdump" % DOC_END)
    text = read(poem).split("\n")[:-1]
    got += " / %s ... %s" % (text[0], text[-1])
    check(t, "pulled under an open tab, then edited: nothing lost", got, 'main | changes M:poem.txt | branches *main origin/main | commits 3 "A line at the top" | lines 8+ | note Pull: done / zero ... seven')


def three_commits_bo(t):
    """(The state the cases above left: Bo up to date with Ada's three commits.)"""
    second_verse(t)
    git(t, "bo", "pull", "-q")
    top_line(t)
    git(t, "bo", "pull", "-q")


def test_branches(t):
    # Branches: a new one, a commit on it, back, merge, delete.
    setup(t)
    three_commits_bo(t)
    got = run(t, t.path("bo/other.txt"), "frame;gitwait;key:cmd+alt+B;git:branch:side;gitdump:made;key:End;text: and more;key:cmd+S;git:commit:On the side;git:switch:main;gitdump:back;git:merge:side;gitdump:merged;git:delete:side;gitdump")
    side = short(t, "bo", "side") or short(t, "bo", "HEAD")
    check(t, "a branch made, committed on, merged into main and deleted", got, 'main +1 | branches *main origin/main | commits 4 "On the side" | lines | blame bo: On the side | note Delete branch: Deleted branch side (was %s).' % side)


def test_switching_branches(t):
    # Switching branches changes the file under the open tab.
    setup(t)
    three_commits_bo(t)
    t.write("bo/other.txt", "keep and more\n")
    git(t, "bo", "commit", "-q", "-a", "-m", "On the side")
    git(t, "bo", "switch", "-q", "-c", "old", "HEAD~3")
    git(t, "bo", "switch", "-q", "main")
    poem = t.path("bo/poem.txt")
    got = run(t, poem, "frame;git:switch:old;key:%s;text:eight;key:Return;key:cmd+S;gitdump" % DOC_END)
    text = read(poem).split("\n")[:-1]
    got += " / %s ... %s" % (text[0], text[-1])
    check(t, "another branch checked out under an open tab", got, 'old | changes M:poem.txt | branches main *old origin/main | commits 1 "Start" | lines 6+ | note Switch: done / one ... eight')


def three(t, who, what):
    t.write(who + "/poem.txt", read(t.path(who + "/poem.txt")).replace("three", what, 1))


def both_threes(t):
    """Both change line three; Ada's is pushed first."""
    fresh(t)
    three(t, "ada", "three by ada")
    git(t, "ada", "commit", "-q", "-a", "-m", "Ada's three")
    git(t, "ada", "push", "-q")
    three(t, "bo", "three by bo")
    git(t, "bo", "commit", "-q", "-a", "-m", "Bo's three")
    git(t, "bo", "config", "pull.rebase", "false")


def test_a_conflict(t):
    # A conflict: both change line three; the second to pull has a merge to sort out.
    setup(t)
    both_threes(t)
    poem = t.path("bo/poem.txt")
    got = re.sub(r" \| note .*", "", run(t, poem, "frame;gitwait;key:cmd+alt+B;git:pull;gitdump"), count=1)
    check(t, "a pull that conflicts: a merge under way, the file in conflict, its markers as added lines", got, "main +1 -1 merging | conflicts U:poem.txt | branches *main origin/main | commits 2 \"Bo's three\" | lines 3+ 5+3 | blame ada: Start")
    check(t, "the merge given up", run(t, poem, "frame;gitwait;key:cmd+alt+B;git:abort;gitdump"), "main +1 -1 | branches *main origin/main | commits 2 \"Bo's three\" | lines | blame ada: Start | note Abort merge: done")


def test_merge_message_and_amend(t):
    # A merge that stopped: its message, as git wrote it (comments left
    # out), in the field to commit with; gone again when the merge is given
    # up. Amend: the last commit made again, with the field's words, or its
    # own message (with what is staged); with neither, its message put in the
    # field first; one already pushed is asked about.
    setup(t)
    both_threes(t)
    poem = t.path("bo/poem.txt")
    got = run(t, poem, "frame;gitwait;git:pull;gitwait;gitfield")
    check(t, "a merge that stopped for a conflict: git's message for it in the field", re.sub(r"^field 1 of [0-9]+: (Merge branch 'main' of ).*", r"\1", got), "Merge branch 'main' of ")
    check(t, "the merge given up: the field empty again", run(t, poem, "frame;gitwait;git:pull;gitwait;git:abort;gitwait;gitfield"), "field 1 of 1: ^")
    git(t, "bo", "reset", "-q", "--hard", "origin/main")
    fresh(t)
    poem = t.path("ada/poem.txt")
    t.write("ada/poem.txt", POEM + "six\n")
    git(t, "ada", "commit", "-q", "-am", "Six")
    check(t, "nothing staged, no words: the last commit's message in the field", run(t, poem, "frame;gitwait;git:amend;gitfield"), "field 1 of 1: Six^")
    got = run(t, poem, "frame;gitwait;git:amend:Six lines;gitwait;gitdump")
    check(t, "with words: the commit made again with them (no more commits than before)", got, 'main +1 | branches *main origin/main | commits 2 "Six lines" | lines | note Amend: done')
    t.write("ada/new.txt", "new\n")
    git(t, "ada", "add", "new.txt")
    got = run(t, poem, "frame;gitwait;git:amend;gitwait;gitdump") + " / " + git(t, "ada", "show", "--stat", "--format=%s", "HEAD").split("\n")[0] + " " + str("new.txt" in git(t, "ada", "show", "--stat", "HEAD"))
    check(t, "with what is staged and no words: its own message kept", got, 'main +1 | branches *main origin/main | commits 2 "Six lines" | lines | note Amend: done / Six lines True')
    git(t, "ada", "push", "-q")
    check(t, "one already pushed: asked first", run(t, poem, "frame;gitwait;git:amend:Again;asked"), "The last commit is on origin/main already. Amend it anyway? (Pushing it again then needs --force: Push offers a force push with a lease.)")


def six_commits_one_bad(t):
    """Ada's six commits after Start, one a second apart; from the fourth on, num.txt says "bug"."""
    fresh(t)
    for n in range(1, 7):
        d = "2099-01-01T00:00:0%d" % n
        t.write("ada/num.txt", "v%d\n%s" % (n, "bug\n" if n >= 4 else ""))
        git(t, "ada", "add", "num.txt")
        git(t, "ada", "commit", "-qm", "C%d" % n, env={"GIT_AUTHOR_DATE": d, "GIT_COMMITTER_DATE": d})


def hyperfine(t, name, times):
    t.write(name, '{"results": [{"command": "work", "mean": %f, "stddev": 0.01, "times": [%s]}]}' % (sum(times) / len(times), ", ".join(str(x) for x in times)))
    return t.path(name)


def test_bisect(t):
    # A bisect in the Git tab: started with the bad commit and a good one,
    # each commit's mark in History, the commit to try and how many are left
    # on its heading; marked by hand; run by a command; the first bad commit
    # found opens in its commit's tab; ended.
    setup(t)
    six_commits_one_bad(t)
    poem = t.path("ada/poem.txt")
    c1 = short(t, "ada", "HEAD~5")
    got = joined(lines(t, "frame;gitwait;git:bisect:HEAD %s;gitwait;gitgraph;gitdump" % c1, poem))
    tried = git(t, "ada", "log", "-1", "--format=%s", "HEAD").strip()
    want = "".join("%s/" % (("bad " if n == 6 else "good " if n == 1 else "try " if "C%d" % n == tried else "") + "C%d" % n) for n in range(6, 0, -1))
    check(t, "started: History the bad commit's, each commit's mark, the one checked out to try", re.sub(r"● +| \[[^]]*\]", "", got.split("Start")[0]), want)
    check(t, "how many may still be the first bad one", re.sub(r".*(\| bisect.*?) \| commits.*", r"\1", got.split("/")[-2]), '| bisect bad "C6" good "C1" left 5')
    # (Marked by hand: what git checked out, good or bad as it is.)
    git(t, "ada", "bisect", "reset")
    m = "bad" if int(tried[1:]) >= 4 else "good"
    got = run(t, poem, "frame;gitwait;git:bisect:HEAD %s;gitwait;git:%s;gitwait;gitdump" % (c1, m))
    check(t, "the commit checked out marked by hand", str(('%s "%s"' % (m, tried)) in got), "True")
    git(t, "ada", "bisect", "reset")
    c4 = git(t, "ada", "rev-parse", "main~2").strip()

    def named(s):  # (C4's hash, as short as git shortens it, by its name)
        return re.sub(r"\b([0-9a-f]{7,40})\b", lambda m: "C4" if c4.startswith(m.group(1)) else m.group(1), s)

    got = lines(t, "frame;gitwait;git:bisect:HEAD %s;gitwait;git:bisectrun:! grep -q bug num.txt;gitwait;gitdump;tabsdump" % c1, poem)
    check(t, "run by a command: the first bad one found, said, its commit's tab opened", named(re.sub(r".*(left [0-9]+).*(note .*)", r"\1 \2", got[-2]) + " " + str("First bad: C4" in named(got[-1]))),
          "left 1 note First bad commit: C4 True")
    check(t, "ended: back on main, no bisect", run(t, poem, "frame;gitwait;git:bisectreset;gitwait;gitdump").split(" | ")[0], "main +6")
    # Benchmark results deciding: a run kept as the base, and a command that
    # writes results (slower from the fourth commit on): blit --bisect-bench
    # compares each with it, slower beyond the noise bad, else good.
    base = hyperfine(t, "base.json", [1.0, 1.01, 0.99, 1.0, 1.02])
    hyperfine(t, "fast.json", [1.0, 0.99, 1.01, 1.0, 1.0])
    hyperfine(t, "slow.json", [2.0, 2.02, 1.99, 2.01, 2.0])
    bench = t.write("bench.sh", 'if grep -q bug num.txt; then cp %s "$1"; else cp %s "$1"; fi\n' % (t.path("slow.json"), t.path("fast.json")))
    line = "%s --bisect-bench %s %s sh %s %s" % (t.binary, base, t.path("now.json"), bench, t.path("now.json"))
    got = lines(t, "frame;gitwait;git:bisect:HEAD %s;gitwait;git:bisectrun:%s;gitwait;gitdump" % (c1, line), poem)
    check(t, "benchmark results deciding: the first slower commit found", named(re.sub(r".*(note .*)", r"\1", got[-1])), "note First bad commit: C4")


def test_format_only_the_changed_lines(t):
    # Formatting only the lines changed since the last commit: the command,
    # and format.changed_lines on save; a file with no committed version is
    # all new, and formatted whole.
    setup(t)
    fresh(t)
    t.write("ada/f.py", "x = 1\ny = 2\nz = 3\n")
    git(t, "ada", "add", "f.py")
    git(t, "ada", "commit", "-qm", "Code")
    prog = 'import sys; sys.stdout.write(sys.stdin.read().upper())'
    fmt = INIT + 'blit.opt.format.programs.python = { "python3", "-c", [[%s]] }\n' % prog
    t.write("fmt.lua", fmt)
    t.write("save.lua", fmt + "blit.opt.format.on_save = true\nblit.opt.format.changed_lines = true\n")
    f = t.path("ada/f.py")
    got = run(t, f, "frame;gitwait;key:Down;key:End;text:2;frame;command:Format the lines changed since the last commit;settle;frame;lsptext", init="fmt.lua")
    check(t, "the command: only the changed line formatted", got.split(" @ ")[0], "x = 1 / Y = 22 / z = 3 / ")
    run(t, f, "frame;gitwait;key:End;text:0;key:cmd+S;settle;frame", init="save.lua")  # (formatted off the main thread, then saved)
    check(t, "format.changed_lines: on save, only the changed line", read(f), "x = 10\ny = 2\nz = 3\n".replace("x = 10", "X = 10"))
    # Both asked for, one while the other is at work: each done in its turn, and saved after the last.
    slow = t.write("slow.lua", INIT + 'blit.opt.format.programs.python = { "python3", "-c", [[import time; time.sleep(0.5); %s]] }\nblit.opt.format.on_save = true\n' % prog)
    t.write("ada/f.py", "x = 1\ny = 2\nz = 4\n")
    changed = "command:Format the lines changed since the last commit;"
    run(t, f, "frame;gitwait;%skey:cmd+S;settle;settle;frame" % changed, init=slow)
    check(t, "a save during a changed-lines run: all formatted, then saved", read(f), "X = 1\nY = 2\nZ = 4\n")
    t.write("ada/g.py", "a = 1\nb = 2\n")
    got = run(t, t.path("ada/g.py"), "frame;gitwait;command:Format the lines changed since the last commit;settle;frame;lsptext", init="fmt.lua")
    check(t, "a file git does not know yet: all new, all formatted", got.split(" @ ")[0], "A = 1 / B = 2 / ")


def test_code_colours_in_diff_and_merge_tabs(t):
    # A diff tab's code coloured as its language is (in one column every
    # line of code, the gutter's bars saying which were added and taken
    # away); a merge tab's too. Looked at only where the Python grammar is
    # installed in the data folder blit uses; elsewhere, no colours and
    # nothing else changed.
    setup(t)
    fresh(t)
    t.write("ada/f.py", "def f(x):\n    return x + 1\n")
    git(t, "ada", "add", "f.py")
    git(t, "ada", "commit", "-qm", "Code")
    t.write("ada/f.py", "def f(x):\n    # add two\n    return x + 2\n")
    installed = re.search(r"^ *python +installed", subprocess.run([t.binary, "--grammars"], env=t.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True).stdout, re.M)
    out = lines(t, "frame;gitwait;git:diff:f.py;gitwait;codecolours;gitview", t.path("ada/f.py"))
    view = [l for l in out if l.startswith("changes f.py")]
    check(t, "the diff's lines, as they were coloured added and taken away", joined(out[out.index(view[0]):] if view else out, "/").split("/", 1)[1] if view else "", "diff --git a/f.py b/f.py/index/--- a/f.py/+++ b/f.py/@@ -1,2 +1,3 @@/ def f(x):/[--    return x + 1-]/{++    # add two+}/{++    return x + 2+}/".replace("index/", re.sub(r".*(index [^/]*/).*", r"\1", joined(out, "/"), flags=re.S)))
    colours = [l for l in out if l.startswith("code colours") or l.startswith("no code colours")]
    if not installed:
        print("code colours skipped: the python grammar is not installed")
        check(t, "no grammar: no code colours", colours[0] if colours else "", "no code colours")
        return
    got = colours[0] if colours else ""
    t.check("the code coloured (a keyword, a comment), and each line of code's bar", ("keyword" in got) and ("comment" in got) and got.endswith("| bars 7- 8+ 9+"), True)


def test_discarded_untracked_diff(t):
    # Throwing changes away; a file git does not know; a diff in a tab.
    setup(t)
    both_threes(t)
    t.write("ada/draft.txt", "draft\n")
    other = t.path("ada/other.txt")
    got = run(t, other, "frame;gitwait;key:cmd+alt+B;key:End;text: scribble;key:cmd+S;gitdump:dirty;git:discard:other.txt;gitdump")
    check(t, "changes discarded (the open tab reads the file again); an untracked file stays", got, "main | changes ?:draft.txt | branches *main origin/main | commits 2 \"Ada's three\" | lines | blame ada: Start | note Discard: done")
    check(t, "a diff opens in a tab of its own", run(t, other, "frame;key:End;text: scribble;key:cmd+S;git:diff:other.txt;gitwait;dump"), ">[other.txt other.txt (changes)*]")
    check(t, "everything staged and committed", run(t, other, "frame;gitwait;key:cmd+alt+B;git:stageall;git:commit:Everything;gitdump"), 'main +1 | branches *main origin/main | commits 3 "Everything" | lines | blame ada: Everything | note Commit: done')


def test_git_follows_the_working_directory(t):
    # Git follows the working directory (the folder the side panel shows), not
    # the file in front: a folder chosen there is the repository looked at,
    # whatever is open, and with nothing open at all.
    setup(t)
    both_threes(t)
    git(t, "bo", "fetch", "-q")  # (Bo's pull that conflicted, and was given up)
    t.write("ada/draft.txt", "draft\n")
    t.write("ada/other.txt", "keep scribble\n")
    git(t, "ada", "add", "-A")
    git(t, "ada", "commit", "-q", "-m", "Everything")
    alone = t.write("alone.txt", "alone\n")
    ada, bo = t.path("ada"), t.path("bo")
    check(t, "a repository's folder chosen as the working directory, a file from elsewhere open", run(t, alone, "frame;gitdump:before;workdir:%s;frame;gitdump" % ada), 'main +1 | branches *main origin/main | commits 3 "Everything" | lines')
    check(t, "the same with no file open at all", run(t, None, "frame;workdir:%s;frame;gitdump" % bo), "main +1 -1 | branches *main origin/main | commits 2 \"Bo's three\"")
    check(t, "another repository chosen, then a folder that is in none", run(t, t.path("ada/other.txt"), "frame;gitdump:own;workdir:%s;frame;gitdump:other;workdir:%s;frame;gitdump" % (bo, t.dir)), "no repository")
    check(t, "a file open from outside the working directory's repository has no marks", run(t, t.path("ada/other.txt"), "frame;workdir:%s;frame;gitdump" % bo), "main +1 -1 | branches *main origin/main | commits 2 \"Bo's three\" | lines")


def test_outside_any_repository(t):
    setup(t)
    alone = t.write("alone.txt", "alone\n")
    check(t, "a file in no repository", run(t, alone, "frame;gitdump"), "no repository")


def test_a_new_repository(t):
    setup(t)
    subprocess.run(["rm", "-rf", t.path("new")])
    git(t, None, "init", "-q", "-b", "trunk", t.path("new"))
    t.write("new/a.txt", "a\n")
    t.write("new/include/x.h", "x\n")
    check(t, "no commit yet: the branch it is on listed all the same, untracked folders with their slash", run(t, t.path("new/a.txt"), "frame;gitwait;gitdump"), "trunk | changes ?:a.txt ?:include/ | branches *trunk | commits 0 | lines")


LONG = "one\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine\nten\neleven\ntwelve\nthirteen\nfourteen\n"
CHANGED = "one\nTWO\nthree\nfour\nfive\nsix\nseven\neight\nnine\nten\nA\nB\nC\neleven\ntwelve\nthirteen\nfourteen\n"
CODE = "int parse(const char* s, int n) {\n    return n;\n}\n"


def long_committed(t):
    """A file of fourteen lines, committed."""
    t.write("ada/long.txt", LONG)
    git(t, "ada", "add", "long.txt")
    git(t, "ada", "commit", "-q", "-m", "Long")


def changed(t):
    """Changed in two places far enough apart to be two hunks: the second
    line, and three lines added after the tenth."""
    t.write("ada/long.txt", CHANGED)
    git(t, "ada", "reset", "-q")


def staged(t):
    return "".join(l + " " for l in git(t, "ada", "diff", "--cached").splitlines() if re.match(r"^[-+@][^-+]", l))


def summary(got):
    return got.split(" / ", 1)[0]


def view(t, file, script):
    """The dump of the diff tab (gitview), the lines after the first joined with " / "."""
    out, on = [], False
    for l in lines(t, script, file):
        if re.match(r"^(changes|staged|other) ", l):
            on = True
        if on:
            out.append(l)
    return " / ".join(out)


def beside(t, file, script, init=None):
    """In a window 2000 wide, how far in the first row of columns its last │ is."""
    for l in lines(t, script, file, size="2000x700", init=init):
        if "│" in l:
            return len(l) - len(l.split("│")[-1])
    return None


def narrower(a, b):
    return "narrower" if a is not None and b is not None and a < b else "as wide (%s, %s)" % (a, b)


def test_staging_part_of_a_file(t):
    # Staging part of a file. A file of fourteen lines, changed in two places
    # far enough apart to be two hunks: the second line, and three lines added
    # after the tenth.
    setup(t)
    fresh(t)
    long_committed(t)
    lng = t.path("ada/long.txt")
    changed(t)
    check(t, "a file's diff in a tab, the cursor on its first hunk", view(t, lng, "frame;gitwait;git:diff:long.txt;gitwait;gitview"), "changes long.txt, one column: 2 hunks, cursor in 1 / diff --git a/long.txt b/long.txt / index 1d1b431..eb3ad39 100644 / --- a/long.txt / +++ b/long.txt / @@ -1,5 +1,5 @@ /  one / [--two-] / {++TWO+} /  three /  four /  five / @@ -8,6 +8,9 @@ seven /  eight /  nine /  ten / {++A+} / {++B+} / {++C+} /  eleven /  twelve /  thirteen")
    got = summary(view(t, lng, "frame;gitwait;git:diff:long.txt;gitwait;key:Return;gitwait;gitview")) + " / " + staged(t)
    check(t, "Enter stages the hunk the cursor is in, and the cursor goes on to the next", got, "changes long.txt, one column: 1 hunks, cursor in 1 / @@ -1,5 +1,5 @@ -two +TWO ")
    changed(t)
    got = summary(view(t, lng, "frame;gitwait;git:diff:long.txt;gitwait;key:];key:Down;key:Down;key:Down;key:Down;key:shift+Down;key:Return;gitwait;gitview")) + " / " + staged(t)
    check(t, "a line selected (] to the next hunk), and Enter stages that line alone", got, "changes long.txt, one column: 2 hunks, cursor in 2 / @@ -8,6 +8,7 @@ seven +A ")
    got = summary(view(t, lng, "frame;gitwait;git:staged:long.txt;gitwait;key:u;gitwait;gitview")) + " / " + staged(t)
    check(t, "and from what is staged of it, u unstages it again", got, "staged long.txt, one column: 0 hunks, cursor in none / ")
    t.write("vim.lua", "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = true\n")
    got = run(t, lng, "frame;gitwait;git:diff:long.txt;gitwait;key:];vim:jjjjjV;key:s;gitwait", init="vim.lua") + staged(t)
    check(t, "with Vim: Visual mode's lines, and s stages them", got, "@@ -8,6 +8,7 @@ seven +B ")
    changed(t)
    check(t, "| shows it in two columns, each line beside the one it became", view(t, lng, "frame;gitwait;git:diff:long.txt;gitwait;key:shift+\\;gitwait;gitview"), "changes long.txt, two columns: 2 hunks, cursor in 1 / diff --git a/long.txt b/long.txt / index 1d1b431..eb3ad39 100644 / --- a/long.txt / +++ b/long.txt / @@ -1,5 +1,5 @@ /   1 one                           │   1 one /   2 [-two-]                           │   2 {+TWO+} /   3 three                         │   3 three /   4 four                          │   4 four /   5 five                          │   5 five / @@ -8,6 +8,9 @@ seven /   8 eight                         │   8 eight /   9 nine                          │   9 nine /  10 ten                           │  10 ten /                                   │  11 {+A+} /                                   │  12 {+B+} /                                   │  13 {+C+} /  11 eleven                        │  14 eleven /  12 twelve                        │  15 twelve /  13 thirteen                      │  16 thirteen")
    got = summary(view(t, lng, "frame;gitwait;git:diff:long.txt;gitwait;git:columns;gitwait;key:];key:Down;key:Down;key:Down;key:Down;key:Down;key:shift+Down;key:Return;gitwait;git:columns;gitwait;gitview")) + " / " + staged(t)
    check(t, "a row of two columns staged; and | again, one column", got, "changes long.txt, one column: 2 hunks, cursor in 2 / @@ -8,6 +8,7 @@ seven +B ")
    changed(t)
    t.write("ada/code.c", CODE)
    git(t, "ada", "add", "code.c")
    git(t, "ada", "commit", "-q", "-m", "Code")
    code = t.write("ada/code.c", "int parse(const char* text, int n) {\n    return n;\n}\n")
    got = view(t, code, "frame;gitwait;git:diff:code.c;gitwait;git:columns;gitwait;gitview")
    got = re.sub(r" / .*", "", re.sub(r".* / @@ -1,3 \+1,3 @@ / ", "", got, count=1), count=1)
    check(t, "within a line that changed, only what changed is marked", got, "  1 int parse(const char* [-s-], int  │   1 int parse(const char* {+text+}, i")
    # In a window wide enough for the minimap, the two columns are laid out
    # left of it, not under it: narrower than with no minimap.
    t.write("nomap.lua", INIT + "blit.opt.editor.minimap = false\n")
    script = "frame;gitwait;git:diff:code.c;gitwait;git:columns;gitwait;gitview"
    check(t, "two columns beside the minimap: laid out left of it", narrower(beside(t, code, script), beside(t, code, script, "nomap.lua")), "narrower")
    git(t, "ada", "checkout", "-q", "code.c")


def long_and_code(t):
    """(The state the cases above left: long.txt and code.c committed, long.txt changed.)"""
    fresh(t)
    long_committed(t)
    t.write("ada/code.c", CODE)
    git(t, "ada", "add", "code.c")
    git(t, "ada", "commit", "-q", "-m", "Code")
    changed(t)


def test_a_changes_mark(t):
    # A change's mark beside the line numbers: a click on it offers to stage
    # it, and once it is, to unstage it; and the diff, at that change.
    setup(t)
    long_and_code(t)
    lng = t.path("ada/long.txt")
    check(t, "a click on a change's mark offers to stage it, or to show the diff there", run(t, lng, "frame;gitwait;gutterclick:12;gitdump"), 'main +2 | changes M:long.txt | branches *main origin/main | commits 3 "Code" | lines 2~ 11+3 | offer stage, diff, old text, revert')
    got = run(t, lng, "frame;gitwait;gutterclick:12;key:Return;gitwait;gitdump") + " / " + staged(t)
    check(t, "Enter stages it, and it is marked staged", got, 'main +2 | staged M:long.txt | changes M:long.txt | branches *main origin/main | commits 3 "Code" | lines 2~ 11+3s | note Stage: done / @@ -8,6 +8,9 @@ seven +A +B +C ')
    check(t, "a staged change's mark offers to unstage it", run(t, lng, "frame;gitwait;gutterclick:11;gitdump"), 'main +2 | staged M:long.txt | changes M:long.txt | branches *main origin/main | commits 3 "Code" | lines 2~ 11+3s | offer unstage, diff, old text, revert')
    check(t, "and does", run(t, lng, "frame;gitwait;gutterclick:11;key:Return;gitwait;gitdump"), 'main +2 | changes M:long.txt | branches *main origin/main | commits 3 "Code" | lines 2~ 11+3 | note Unstage: done')
    check(t, "or shows the diff, at that change", summary(view(t, lng, "frame;gitwait;gutterclick:12;key:Down;key:Return;gitwait;gitview")), "changes long.txt, one column: 2 hunks, cursor in 2")
    check(t, "a click beside an unchanged line, or Esc, offers nothing", run(t, lng, "frame;gitwait;gutterclick:5;gitdump;gutterclick:2;key:Escape;gitdump"), 'main +2 | changes M:long.txt | branches *main origin/main | commits 3 "Code" | lines 2~ 11+3')
    got = run(t, lng, "frame;gitwait;key:Down;key:End;text: and more;command:Git: Stage the change at the cursor;gitwait;gitdump")
    got += " / " + git(t, "ada", "show", ":long.txt").split("\n")[1]
    check(t, "the change at the cursor staged from the command search, as the text is, saved or not", got, 'main +2 | staged M:long.txt | changes M:long.txt | branches *main origin/main | commits 3 "Code" | lines 2~s 11+3 | note Stage: done / TWO and more')
    # Lines taken away at the end of a file with no last newline: marked on
    # its last line, and staged from there.
    short_end = LONG.replace("\nthirteen\nfourteen\n", "")
    git(t, "ada", "reset", "-q")
    t.write("ada/long.txt", short_end)
    run(t, lng, "frame;gitwait;key:%s;key:Up;command:Git: Stage the change at the cursor;gitwait" % DOC_END)
    t.check("not from the line before the last", staged(t), "")
    run(t, lng, "frame;gitwait;key:%s;command:Git: Stage the change at the cursor;gitwait" % DOC_END)
    t.check("lines taken away at the end staged from the last line", git(t, "ada", "show", ":long.txt").rstrip("\n"), short_end)
    run(t, lng, "frame;gitwait;key:%s;command:Git: Unstage the change at the cursor;gitwait" % DOC_END)
    t.check("and unstaged", git(t, "ada", "show", ":long.txt"), LONG)
    # (With Vim's modes, gS.)
    t.write("vim.lua", "blit.opt.lsp.enabled = false\n")
    changed(t)
    got = run(t, lng, "frame;gitwait;vim:jA and more<Esc>gS;gitwait;gitdump", init="vim.lua")
    got += " / " + git(t, "ada", "show", ":long.txt").split("\n")[1]
    check(t, "and with gS in Normal mode", got, 'main +2 | staged M:long.txt | changes M:long.txt | branches *main origin/main | commits 3 "Code" | lines 2~s 11+3 | note Stage: done / TWO and more')
    # A changed line that wraps: the bar beside each of its rows, its number
    # on the first alone.
    changed(t)
    t.write("ada/long.txt", CHANGED.replace("TWO\n", "TWO" + " and a good many more words" * 8 + "\n", 1))
    got = " ".join(run(t, lng, "frame;gitwait;command:Soft wrap (on or off);frame;gutterdump").split(" ")[:9])
    check(t, "soft wrap: a change's bar beside each row of its line", got, "gutter 1 2~ ~ ~ ~ 3 4 5")


def test_changes_in_the_file(t):
    # A file's changes since the last commit, in the file: gone through
    # (Option+F5 and Shift+Option+F5, Vim's ]c and [c), each one's old text
    # in a box under it, and put back as it was committed (one undo takes
    # that back).
    setup(t)
    long_and_code(t)
    lng = t.path("ada/long.txt")
    t.write("ada/long.txt", CHANGED.replace("thirteen\n", ""))

    def at_line(out):
        m = re.search(r"Ln ([0-9]+),", " ".join(out))
        return m.group(1) if m else "?"

    def where(script, **kw):
        return " ".join(at_line([l]) for l in lines(t, "frame;gitwait;" + script, lng, **kw) if l.startswith("status") or "Ln " in l)

    got = where("key:alt+F5;frame;statusdump;key:alt+F5;frame;statusdump;key:alt+F5;frame;statusdump;key:shift+alt+F5;frame;statusdump")
    check(t, "Option+F5 to each change, Shift+Option+F5 back (lines taken away: on the line after them)", got, "2 11 16 11")
    out = lines(t, "frame;gitwait;key:%s;key:alt+F5;frame" % DOC_END, lng)
    check(t, "none after the last: round to the first, said", out[-1] if out else "", "blit: Round to the first change")
    t.write("vim.lua", "blit.opt.lsp.enabled = false\n")
    check(t, "with Vim: ]c, 2]c, [c", where("vim:]c;frame;statusdump;vim:gg2]c;frame;statusdump;vim:[c;frame;statusdump", init="vim.lua"), "2 11 2")
    check(t, "a change's old text, in a box under it", run(t, lng, "frame;gitwait;key:alt+F5;command:Git: Show the old text of the change at the cursor;frame;gitbefore"), "Changed since the last commit / - two / + TWO")
    check(t, "lines added: only those", run(t, lng, "frame;gitwait;key:alt+F5;key:alt+F5;command:Git: Show the old text of the change at the cursor;frame;gitbefore"), "Added since the last commit / + A / + B / + C")
    check(t, "n goes on to the next change's", run(t, lng, "frame;gitwait;key:alt+F5;command:Git: Show the old text of the change at the cursor;frame;key:n;frame;key:n;frame;gitbefore"), "Taken away since the last commit / - thirteen")
    check(t, "Esc puts it away", run(t, lng, "frame;gitwait;key:alt+F5;command:Git: Show the old text of the change at the cursor;frame;key:Escape;frame;gitbefore"), "no old text")
    got = run(t, lng, "frame;gitwait;key:alt+F5;command:Git: Show the old text of the change at the cursor;frame;key:Return;gitwait;gitdump;lsptext")
    check(t, "Enter in it reverts the change: the text as the last commit has it there", got, "one / two / three / four / five / six / seven / eight / nine / ten / A / B / C / eleven / twelve / fourteen / ")
    revert = "key:alt+F5;command:Git: Revert the change at the cursor;gitwait;"
    got = lines(t, "frame;gitwait;" + revert * 3 + "gitdump;lsptext", lng)
    check(t, "each reverted in turn (lines added taken away, lines taken away put back): the file as committed", " ;; ".join(got[-2:]), 'main +2 | changes M:long.txt | branches *main origin/main | commits 3 "Code" | lines ;; ' + LONG.replace("\n", " / "))
    check(t, "one undo takes a revert back", run(t, lng, "frame;gitwait;key:alt+F5;command:Git: Revert the change at the cursor;gitwait;key:cmd+Z;gitwait;lsptext"), CHANGED.replace("thirteen\n", "").replace("\n", " / "))
    got = run(t, lng, "frame;gitwait;gutterclick:12;key:Down;key:Down;key:Return;frame;gitbefore")
    check(t, "from a change's mark: its old text", got, "Added since the last commit / + A / + B / + C")
    check(t, "nothing to revert where nothing changed: said", run(t, lng, "frame;gitwait;command:Git: Revert the change at the cursor;frame"), "blit: No change at the cursor to revert")


def test_stashes(t):
    # Stashes: made, listed, shown, popped, applied, dropped.
    setup(t)
    long_and_code(t)
    lng = t.path("ada/long.txt")
    check(t, "stashed: the changes put away, and listed", run(t, lng, "frame;gitwait;git:stash;gitdump"), 'main +2 | stashes "WIP on main: %s Code" | branches *main origin/main | commits 3 "Code" | lines | note Stash: done' % short(t, "ada", "HEAD"))
    check(t, "a stash shown in a tab", run(t, lng, "frame;gitwait;git:showstash:stash@{0};gitwait;dump"), ">[long.txt stash@{0}*]")
    check(t, "popped: the changes back, the stash gone", run(t, lng, "frame;gitwait;git:pop;gitdump"), 'main +2 | changes M:long.txt | branches *main origin/main | commits 3 "Code" | lines 2~ 11+3 | note Pop stash: done')
    check(t, "applied, then dropped (after asking)", run(t, lng, "frame;gitwait;git:stash;git:apply;gitdump:applied;git:drop;asked;gitdump"), 'main +2 | changes M:long.txt | branches *main origin/main | commits 3 "Code" | lines 2~ 11+3 | note Drop stash: done')
    check(t, "asked whether to drop it, Return is Cancel's (Enter by habit loses nothing)", run(t, lng, "frame;gitwait;git:stash;git:drop;askeddefault"), "Cancel")


def side_branch(t):
    """(The state the cases above left, and a branch with a commit of its own.)"""
    long_and_code(t)
    git(t, "ada", "checkout", "-q", "long.txt")
    git(t, "ada", "switch", "-q", "-c", "side")
    t.write("ada/side.txt", "side\n")
    git(t, "ada", "add", "side.txt")
    git(t, "ada", "commit", "-q", "-m", "On the side")
    git(t, "ada", "switch", "-q", "main")


def test_history_cherry_pick_tags(t):
    # Another branch's history, a commit of it cherry-picked; tags made, in
    # order, pushed and deleted.
    setup(t)
    side_branch(t)
    poem = t.path("ada/poem.txt")
    check(t, "History shows the branch picked", run(t, poem, "frame;gitwait;git:history:side;gitdump"), 'main +2 | branches *main side origin/main | commits 4 of side "On the side" | lines')
    check(t, "a commit of it cherry-picked; then History is the branch checked out's again", run(t, poem, "frame;gitwait;git:history:side;git:pick:%s;git:history;gitdump" % short(t, "ada", "side")), 'main +3 | branches *main side origin/main | commits 4 "On the side" | lines | note Cherry-pick: done')
    got = run(t, poem, "frame;gitwait;git:tag:v1.9;git:tag:v1.10;git:tag:v1.0;git:pushtag:v1.10;gitdump")
    got += " / " + "".join(l + " " for l in git(t, "server.git", "tag").splitlines())
    check(t, "tags made, newest first; one pushed", got, "main +3 | branches *main side origin/main | tags v1.10 v1.9 v1.0 | commits 4 \"On the side\" | lines | note Push tag: done / v1.10 ")
    check(t, "a tag deleted (after asking)", run(t, poem, "frame;gitwait;git:deletetag:v1.0;asked;gitdump"), "main +3 | branches *main side origin/main | tags v1.10 v1.9 | commits 4 \"On the side\" | lines | note Delete tag: Deleted tag 'v1.0' (was %s)" % short(t, "ada", "HEAD"))


def test_rebase_and_cherry_pick_conflicts(t):
    # Rebase onto a branch: it stops at a conflict, settled as a merge's are
    # (the file fixed and staged), and is continued. A cherry-pick that
    # conflicts is given up.
    setup(t)
    side_branch(t)
    git(t, "ada", "cherry-pick", short(t, "ada", "side"))
    git(t, "ada", "tag", "v1.9")
    git(t, "ada", "tag", "v1.10")
    git(t, "ada", "push", "-q", "origin", "v1.10")
    git(t, "ada", "switch", "-q", "side")
    three(t, "ada", "three on the side")
    git(t, "ada", "commit", "-q", "-a", "-m", "Side three")
    git(t, "ada", "switch", "-q", "main")
    three(t, "ada", "three on main")
    git(t, "ada", "commit", "-q", "-a", "-m", "Main three")
    git(t, "ada", "switch", "-q", "side")
    poem = t.path("ada/poem.txt")
    got = re.sub(r" \| note .*", "", run(t, poem, "frame;gitwait;git:rebase:main;asked;gitdump"), count=1)
    check(t, "a rebase that stops for a conflict", got, '(no branch) rebasing | conflicts U:poem.txt | branches main side origin/main | tags v1.10 v1.9 | commits 5 "Main three" | lines 3+ 5+3')
    t.write("ada/poem.txt", "one\ntwo\nthree on both\nfour\nfive\n")
    got = joined(lines(t, "frame;gitwait;command:Git: Merge the file's conflicts;gitwait;docdump:9", poem, size="4000x700"))
    mine = short(t, "ada", "REBASE_HEAD")
    t.check("in the merge tab, each side is said to be what it is in a rebase", ("Theirs: your commit %s Side three" % mine in got, "Yours: main, which you rebase onto" in got), (True, True))
    got = run(t, poem, "frame;gitwait;git:stage:poem.txt;git:continue;gitdump")
    got += " / " + "".join(l + "," for l in git(t, "ada", "log", "--format=%s").splitlines())
    check(t, "settled, staged, continued: the branch's commits on top of the other's", got, 'side | branches main *side origin/main | tags v1.10 v1.9 | commits 6 "Side three" | lines | note Continue rebase: done / Side three,Main three,On the side,Code,Long,Start,')
    git(t, "ada", "switch", "-q", "main")
    root = git(t, "ada", "rev-list", "--max-parents=0", "HEAD").strip()
    git(t, "ada", "switch", "-q", "-c", "clash", root)
    three(t, "ada", "three clashing")
    git(t, "ada", "commit", "-q", "-a", "-m", "Clash")
    git(t, "ada", "switch", "-q", "main")
    got = re.sub(r" \| note .*", "", run(t, poem, "frame;gitwait;git:pick:%s;gitdump" % short(t, "ada", "clash")), count=1)
    check(t, "a cherry-pick that stops for a conflict", got, 'main +4 cherry-picking | conflicts U:poem.txt | branches clash *main side origin/main | tags v1.10 v1.9 | commits 5 "Main three" | lines 3+ 5+3')
    check(t, "a cherry-pick that conflicts, given up", run(t, poem, "frame;gitwait;git:abortpick;gitdump"), 'main +4 | branches clash *main side origin/main | tags v1.10 v1.9 | commits 5 "Main three" | lines | note Abort cherry-pick: done')


def test_the_commit_message(t):
    # The commit message: Enter makes a new line, Cmd+Enter commits. The
    # field grows with the message; past the 50th column of the first line
    # the text is muted (the "|"), and so past the 72nd of the others.
    setup(t)
    fresh(t)
    poem = t.write("ada/poem.txt", "one\nTWO\nthree\nfour\nfive\n")
    long = "Make the parser accept a trailing comma in lists of arguments"
    got = run(t, poem, "frame;gitwait;key:ctrl+shift+G;frame;text:%s;key:Return;key:Return;text:A body line.;gitfield" % long)
    check(t, "a message of three lines: the field grows, and the guide mutes the summary past 50", got, "field 5 of 5: Make the parser accept a  / trailing comma in lists o|f  / arguments /  / A body line.^")
    got = run(t, poem, "frame;gitwait;key:ctrl+shift+G;frame;text:Fix;key:Return;key:Return;text:Why.;key:Up;key:Up;key:End;text:ed it;key:cmd+Return;gitwait;gitfield")
    got += " / " + git(t, "ada", "log", "-1", "--format=%B").replace("\n", "/")
    check(t, "the caret goes up and back; Cmd+Enter commits all of it, and the field is empty again", got, "field 1 of 1: ^ / Fixed it//Why.//")
    out = t.once("frame;gitwait;key:ctrl+shift+G;frame;text:x;key:Return;gitwait;gitfield", poem)
    got = (out[-1] if out else "") + " / %d" % len(git(t, "ada", "log", "--format=%s").splitlines())
    check(t, "Enter alone commits nothing", got, "field 2 of 2: x / ^ / 2")


def history(t, file, script, init=None):
    """Its commits by their messages, the tab's title, and the lines added."""
    out = lines(t, script, file, init=init)
    title, m, a = (out[0] if out else ""), "", ""
    for l in out[1:]:
        if re.match(r"^ *    [A-Z]", l):
            m += (", " if m else "") + l.lstrip(" ")
        elif re.match(r"^ *\+[^+]", l):
            a += " " + l.lstrip(" ")
    return "%s | %s |%s" % (title, m, a)


def test_a_files_history(t):
    # A file's history (through a rename), and the history of the lines chosen:
    # each commit with its change, in a diff tab; Enter on one shows all of it.
    setup(t)
    fresh(t)
    t.write("ada/poem.txt", "one\ntwo\nTHREE\nfour\nfive\n")
    git(t, "ada", "commit", "-qam", "Shout three")
    git(t, "ada", "mv", "poem.txt", "verse.txt")
    git(t, "ada", "commit", "-qm", "Call it a verse")
    verse = t.write("ada/verse.txt", "one\ntwo\nTHREE\nfour\nFIVE\n")
    t.write("ada/other.txt", "keep\nx\n")
    git(t, "ada", "commit", "-qam", "Shout five")
    check(t, "a file's history, through its rename", history(t, verse, "frame;gitwait;command:Git: The file's history;gitwait;docdump:200"), "verse.txt (history) | Shout five, Call it a verse, Shout three, Start | +FIVE +THREE +one +two +three +four +five")
    t.write("vim.lua", "blit.opt.lsp.enabled = false\n")
    check(t, "the same with gL in Normal mode", history(t, verse, "frame;gitwait;vim:gL;gitwait;docdump:200", init="vim.lua"), "verse.txt (history) | Shout five, Call it a verse, Shout three, Start | +FIVE +THREE +one +two +three +four +five")
    check(t, "the history of a line", history(t, verse, "frame;gitwait;key:Down;key:Down;command:Git: The history of the lines chosen;gitwait;docdump:200"), "verse.txt:3 (history) | Shout three, Start | +THREE +three")
    out = lines(t, "frame;gitwait;command:Git: The file's history;gitwait;key:Down;key:Return;gitwait;docdump:0", verse)
    head = git(t, "ada", "log", "-1", "--format=%H")[:10]
    got = "".join(l + "|" for l in out[:2]) + " " + head
    if got.startswith(head + "|"):
        got = "its commit, all of it"
    check(t, "Enter on a commit in it: all of that commit", got, "its commit, all of it")


def test_history_as_a_graph(t):
    # History as a graph: a branch made, worked on beside main, merged back and
    # tagged (each commit a second after the one before, so that the order is
    # the same each time); what points at each commit beside it. Searched by
    # message, by author and by a path.
    setup(t)
    fresh(t)

    def step(n, *args):  # (after the first commit, made now)
        d = "2099-01-01T00:00:0%d" % n
        git(t, "ada", *args, env={"GIT_AUTHOR_DATE": d, "GIT_COMMITTER_DATE": d})

    step(1, "switch", "-q", "-c", "feature")
    t.write("ada/feature.txt", "new\n")
    step(1, "add", "feature.txt")
    step(1, "commit", "-qm", "Feature work")
    step(2, "switch", "-q", "main")
    t.write("ada/other.txt", "keep\nx\n")
    step(2, "commit", "-qam", "Main work")
    step(3, "merge", "-q", "--no-ff", "-m", "Merge feature", "feature")
    git(t, "ada", "tag", "v1")
    poem = t.path("ada/poem.txt")
    check(t, "History as a graph: a branch merged back, and what points at each commit", joined(lines(t, "frame;gitwait;gitgraph", poem)), "●─╮  Merge feature [main] [tag v1]/● │  Main work/│ ●  Feature work [feature]/●─╯  Start [origin/main]/")
    # (Drawn in the Git tab: a commit's dot with a lane's line beside it, a
    # merge's or a fork's, is the dot, not an ellipsis for it cut short.)
    cut = run(t, poem, "frame;command:Show Git;gitwait;frame;frame;uicut", size="1400x800").split(" | ")
    t.check("drawn: no dot cut short where a line follows it", [c for c in cut if "●" in c], [])

    def search(what):
        return joined(lines(t, "frame;gitwait;command:Git: Search the history…;text:%s;key:Return;gitwait;gitgraph" % what, poem))

    check(t, "searched by message (any case): no lanes", search("feature"), "Merge feature [main] [tag v1]/Feature work [feature]/")
    check(t, "by author", search("ADA"), "Merge feature [main] [tag v1]/Main work/Feature work [feature]/Start [origin/main]/")
    check(t, "by a path", search("feature.txt"), "Feature work [feature]/")


def test_history_when_commits_share_a_second(t):
    # The history's order when commits share a second (a rebase's, cherry-picks',
    # a script's): a child is never below its parents, as with git log --graph.
    # Without --topo-order git lists Start above M1 here.
    setup(t)
    git(t, None, "init", "-q", "-b", "main", t.path("same"))
    for k, v in (("user.name", "ada"), ("user.email", "ada@example.invalid"), ("commit.gpgsign", "false")):
        git(t, "same", "config", k, v)
    env = {"GIT_AUTHOR_DATE": "2099-01-01T00:00:01", "GIT_COMMITTER_DATE": "2099-01-01T00:00:01"}

    def commit(name, f):
        t.write("same/" + f, name + "\n")
        git(t, "same", "add", "-A", env=env)
        git(t, "same", "commit", "-qm", name, env=env)

    commit("Start", "a.txt")
    git(t, "same", "switch", "-qc", "side")
    commit("S1", "s.txt")
    git(t, "same", "switch", "-q", "main")
    commit("M1", "b.txt")
    commit("M2", "c.txt")
    git(t, "same", "merge", "-q", "--no-ff", "-m", "Merge side", "side", env=env)
    check(t, "same-second commits: children above their parents", joined(lines(t, "frame;gitwait;gitgraph", t.path("same/a.txt"))), "●─╮  Merge side [main]/● │  M2/│ ●  S1 [side]/● │  M1/●─╯  Start/")


def test_the_merge_tool(t):
    # The merge tool: a merge that stopped for conflicts, its file in three
    # columns. Both sides changed line two (a conflict); one changed line four
    # and the other line five (git's conflict too, but a simple one: each can
    # be taken). Theirs taken for the first, each side's for the simple ones,
    # then saved: the file as merged, and staged.
    setup(t)
    fresh(t)
    git(t, "ada", "switch", "-q", "-c", "feature")
    t.write("ada/poem.txt", "one\nTWO\nthree\nfour!\nfive\n")
    git(t, "ada", "commit", "-qam", "Theirs")
    git(t, "ada", "switch", "-q", "main")
    t.write("ada/poem.txt", "one\ntwo.\nthree\nfour\nFIVE\n")
    git(t, "ada", "commit", "-qam", "Yours")
    git(t, "ada", "merge", "-q", "feature")
    poem = t.path("ada/poem.txt")

    def merge(script):
        return joined(lines(t, "frame;gitwait;command:Git: Merge the file's conflicts;gitwait;" + script, poem))

    def quiet(script):
        """Without what blit says of it."""
        return re.sub(r"blit: [^/]*/", "", merge(script))

    check(t, "a conflicted file in three columns: two conflicts, one simple; the cursor at the first", merge("mergedump;docdump:1"), "conflict:open conflict(simple):open | open 2/poem.txt (merge)/  one                   │ one                   │ one/> |TWO                   │ <<<<<<< yours         │ two./                        │ two.                  │ /")
    check(t, "theirs taken, then each side's in the simple one; ] past the last stays", merge("key:t;mergedump;key:];key:x;key:a;mergedump;key:]"), "conflict:theirs conflict(simple):open | open 1/conflict:theirs conflict(simple):each | open 0/")
    check(t, "all taken as theirs, one settled already too; all as yours; opened again one at a time", quiet("key:y;key:shift+T;mergedump;key:shift+Y;mergedump;key:x;mergedump"), "conflict:theirs conflict(simple):theirs | open 0/conflict:yours conflict(simple):yours | open 0/conflict:open conflict(simple):yours | open 1/")
    check(t, "and by the commands", quiet("command:Git: Take all theirs in the merge;mergedump;command:Git: Take all yours in the merge;mergedump"), "conflict:theirs conflict(simple):theirs | open 0/conflict:yours conflict(simple):yours | open 0/")
    check(t, "in a tab that is no merge: said", lines(t, "frame;gitwait;command:Git: Take all theirs in the merge;frame;toastdump", poem)[-1], "Not in a merge tab (\"Git: Merge the file's conflicts\" opens one)")
    t.write("nomap.lua", INIT + "blit.opt.editor.minimap = false\n")
    script = "frame;gitwait;command:Git: Merge the file's conflicts;gitwait;docdump:1"
    check(t, "the three columns beside the minimap: laid out left of it", narrower(beside(t, poem, script), beside(t, poem, script, "nomap.lua")), "narrower")
    got = re.sub(r" \| branches.*", "", merge("key:t;key:a;key:cmd+s;gitwait;gitdump"), count=1) + " " + read(poem).replace("\n", "/")
    check(t, "saved: the file as merged, and staged", got, "blit: Saved and staged poem.txt/main +1 merging | staged M:poem.txt one/TWO/three/four!/FIVE/")


def conflicted(t):
    """A merge stopped for one conflict in ada's poem (line two), and a change of each side's beside it."""
    fresh(t)
    git(t, "ada", "config", "merge.conflictStyle", "zdiff3")
    git(t, "ada", "switch", "-q", "-c", "feature")
    t.write("ada/poem.txt", "one\nTWO\nthree\nfour\nFIVE\n")
    git(t, "ada", "commit", "-qam", "Theirs")
    git(t, "ada", "switch", "-q", "main")
    t.write("ada/poem.txt", "one\ntwo.\nthree\nfour\nfive\n")
    git(t, "ada", "commit", "-qam", "Yours")
    git(t, "ada", "merge", "-q", "feature")


def test_the_common_ancestor(t):
    # The merge tab's fourth column, the common ancestor: from git's
    # versions, from a file's markers with it (zdiff3) and without, in a
    # repository and out of one; and a file edited by hand since is merged
    # as it is.
    setup(t)
    conflicted(t)
    poem = t.path("ada/poem.txt")
    start = "frame;gitwait;command:Git: Merge the file's conflicts;gitwait;"

    def row(out):
        """The cursor's line in a docdump:0, its columns' words."""
        said = [l for l in out if l.startswith("> ")]
        return " │ ".join(c.strip() for c in said[-1][2:].replace("|", "", 1).split("│")) if said else joined(out)

    t.check("c shows it: the line as it was before either side", row(lines(t, start + "key:c;docdump:0", poem)), "two │ TWO │ <<<<<<< yours │ two.")
    t.check("and hides it", row(lines(t, start + "key:c;key:c;docdump:0", poem)), "TWO │ <<<<<<< yours │ two.")
    t.check("a wide tab has it from the start", row(lines(t, start + "docdump:0", poem, size="2800x700")), "two │ TWO │ <<<<<<< yours │ two.")
    written = read(poem)
    t.check("git's own markers have the ancestor", "||||||| " in written, True)
    lines(t, start + "key:cmd+s;gitwait", poem)
    t.check("left open and saved: its style kept", read(poem), "one\n<<<<<<< yours\ntwo.\n||||||| base\ntwo\n=======\nTWO\n>>>>>>> theirs\nthree\nfour\nFIVE\n")
    t.write("ada/poem.txt", written.replace("four", "4"))
    lines(t, start + "key:t;key:cmd+s;gitwait", poem)
    t.check("a line changed by hand since is kept, and the file staged", (read(poem), git(t, "ada", "show", ":poem.txt")), ("one\nTWO\nthree\n4\nFIVE\n",) * 2)

    # Markers git knows nothing of.
    old = "a\n<<<<<<< mine\nb1\n||||||| was\nb\n=======\nb2\n>>>>>>> other\nc\n"
    t.write("loose/with.txt", old)
    t.write("loose/without.txt", old.replace("||||||| was\nb\n", ""))
    t.write("loose/none.txt", "a\n")
    loose = lambda name, script: lines(t, "workdir:%s;frame;gitwait;command:Git: Merge the file's conflicts;frame;%s" % (t.path("loose"), script), t.path("loose/" + name))
    t.check("markers with the ancestor, in no repository", row(loose("with.txt", "key:c;docdump:0")), "b │ b2 │ <<<<<<< mine │ b1")
    t.check("and without it: said in its column", row(loose("without.txt", "key:c;docdump:0")), "(not in markers) │ b2 │ <<<<<<< mine │ b1")
    loose("without.txt", "key:b;key:cmd+s;frame")
    t.check("both taken and saved", read(t.path("loose/without.txt")), "a\nb1\nb2\nc\n")
    t.check("a file with none", "none.txt has no conflict markers" in joined(loose("none.txt", "dump")), True)
    t.write("ada/other.txt", old)
    git(t, "ada", "commit", "-qam", "Markers and all")
    out = lines(t, start + "key:c;docdump:0;key:y;key:cmd+s;gitwait", t.path("ada/other.txt"))
    t.check("a file committed with its markers", (row(out), read(t.path("ada/other.txt")), git(t, "ada", "diff", "--cached", "--name-only")), ("b │ b2 │ <<<<<<< mine │ b1", "a\nb1\nc\n", ""))


def test_a_hunk_edited(t):
    # A hunk edited before it is staged (e in a diff tab): what is staged is
    # what was typed, the file is left as it is, and whatever was done to
    # the lines of the file in it, it applies.
    setup(t)
    fresh(t)
    poem = t.path("ada/poem.txt")
    now = "one\nTWO\nand a half\nthree\nfour\nfive\n"
    t.write("ada/poem.txt", now)
    diff = "frame;gitwait;git:diff:poem.txt;gitwait;"
    index = lambda: git(t, "ada", "show", ":poem.txt")
    t.check("e: the hunk in a tab, the cursor on its first change", joined(lines(t, diff + "key:e;docdump:9", poem)), "poem.txt (hunk)/  @@ -1,5 +1,6 @@/   one/> |-two/  +TWO/  +and a half/   three/   four/   five/  /")
    t.check("the keys said after the hunk's heading", lines(t, diff + "frame;gitlinenote", poem)[-1], "Enter stage, e edit")
    t.check("and in a blamed file, who changed the line", re.sub(r", .* ·", ", … ·", lines(t, "frame;gitwait;key:cmd+alt+B;gitwait;frame;gitlinenote", poem)[-1]), "ada, … · Start")
    # (Down to "+TWO": a word after it; then the line after it taken out.)
    out = lines(t, diff + "key:e;key:Down;key:End;text:!;key:Down;key:Home;key:shift+Down;key:Backspace;key:cmd+s;gitwait;gitwait;dump", poem)
    t.check("Cmd+S: staged as it reads, the file as it was", (index(), read(poem)), ("one\nTWO!\nthree\nfour\nfive\n", now))
    t.check("said, and the tab gone", ("Staged the hunk as edited" in joined(out), "(hunk)" in out[-1]), (True, False))
    # What is staged, edited: "+TWO!" made "+2".
    lines(t, "frame;gitwait;git:staged:poem.txt;gitwait;key:e;key:Down;key:End;key:Backspace;key:Backspace;key:Backspace;key:Backspace;text:2;key:cmd+s;gitwait;gitwait", poem)
    t.check("a staged hunk edited: staged so", index(), "one\n2\nthree\nfour\nfive\n")
    git(t, "ada", "reset", "-q")
    # Lines of the file deleted from the hunk, and one typed with no sign.
    out = lines(t, diff + "key:e;key:Home;key:shift+Down;key:Backspace;key:Down;key:Down;key:shift+Down;key:Backspace;text:new;key:Return;key:cmd+s;gitwait;gitwait", poem)
    t.check("the file's lines the edit lost stay", index(), "one\ntwo\nTWO\nand a half\nnew\nthree\nfour\nfive\n")
    t.check("and are counted", "with 2 lines of the file put right" in joined(out), True)
    git(t, "ada", "reset", "-q")
    out = lines(t, "frame;gitwait;key:Down;command:Git: Edit the hunk, then stage it;gitwait;gitwait;docdump:0", poem)
    t.check("from the file: the hunk its change is in", joined(out[-2:]), "poem.txt (hunk)/> |-two/")
    t.write("vim.lua", "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = true\n")
    lines(t, diff + "key:e;vim:jA?<Esc>;vim::w<CR>;gitwait;gitwait", poem, init="vim.lua")
    t.check("Vim's keys and :w", index(), "one\nTWO?\nand a half\nthree\nfour\nfive\n")


def test_a_patch_file_edited(t):
    # A patch edited as text: saved, its headings count its lines, and git
    # applies it.
    setup(t)
    fresh(t)
    long = "".join("line %d\n" % n for n in range(1, 31))
    t.write("ada/long.txt", long)
    git(t, "ada", "add", "-A")
    git(t, "ada", "commit", "-qm", "Long")
    t.write("ada/long.txt", long.replace("line 5\n", "LINE 5\n").replace("line 25\n", "LINE 25  \n"))
    patch = git(t, "ada", "diff")
    git(t, "ada", "checkout", "-q", "--", "long.txt")
    t.write("fix.patch", patch)
    t.write("trim.lua", INIT + "blit.opt.editor.trim_trailing = true\nblit.opt.editor.trim_whole_file = true\n")
    # (On "+LINE 5": a line put in after it.)
    row = patch.split("\n").index("+LINE 5")
    keys = "frame;" + "key:Down;" * row + "key:End;key:Return;text:+and more;"
    lines(t, keys + "key:cmd+s;frame", t.path("fix.patch"), init="trim.lua")
    got = read(t.path("fix.patch"))
    t.check("the headings counted, the second moved", [l.split(" @@")[0] for l in got.split("\n") if l.startswith("@@")], ["@@ -2,7 +2,8", "@@ -22,7 +23,7"])
    t.check("white space at a line's end kept", "+LINE 25  \n" in got, True)
    git(t, "ada", "apply", t.path("fix.patch"))
    t.check("git applies it", read(t.path("ada/long.txt")), long.replace("line 5\n", "LINE 5\nand more\n").replace("line 25\n", "LINE 25  \n"))
    t.write("fix.patch", patch)
    t.write("off.lua", INIT + "blit.opt.git.recount_patches = false\n")
    lines(t, keys + "key:cmd+s;frame", t.path("fix.patch"), init="off.lua")
    t.check("git.recount_patches = false: as typed", [l.split(" @@")[0] for l in read(t.path("fix.patch")).split("\n") if l.startswith("@@")], ["@@ -2,7 +2,7", "@@ -22,7 +22,7"])


def four(t):
    """Four commits since the server's, each in a file of its own."""
    for n in range(1, 5):
        t.write("ada/f%d.txt" % n, "%d\n" % n)
        git(t, "ada", "add", "f%d.txt" % n)
        git(t, "ada", "commit", "-qm", "C%d" % n, "-m", "Body %d" % n)


def test_interactive_rebase(t):
    # Interactive rebase: four commits since the server's, each in a file of
    # its own. The second squashed into the first, the third reworded (its body
    # kept), the fourth dropped; and, again, one moved up.
    setup(t)
    fresh(t)
    four(t)
    poem = t.path("ada/poem.txt")

    def rebase(script):
        return joined(lines(t, "frame;gitwait;command:Git: Rebase interactively onto…;key:ctrl+U;text:origin/main;key:Return;gitwait;" + script, poem))

    check(t, "the commits since the base, oldest first", rebase("rebasedump"), "pick C1; pick C2; pick C3; pick C4/")
    t.check("the key that starts it, as this system has it", ("Cmd+S" if sys.platform == "darwin" else "Ctrl+S") + " or :w starts the rebase" in rebase("lsptext"), True)
    got = rebase("key:Down;key:alt+s;key:Down;key:alt+r;key:ctrl+U;text:Third, better;key:Return;key:Down;key:alt+d;rebasedump;key:cmd+s;gitwait")
    got += " " + git(t, "ada", "log", "--format=%s|%b", "origin/main..HEAD").replace("\n", "/") + " " + "".join(f + " " for f in sorted(os.listdir(t.path("ada"))) if f != ".git")
    check(t, "squashed, reworded (its body kept) and dropped", got, "pick C1; squash C2; reword Third, better; drop C4/ Third, better|Body 3//C1|Body 1//C2//Body 2// f1.txt f2.txt f3.txt other.txt poem.txt ")
    fresh(t)
    four(t)
    got = rebase("key:Down;key:Down;key:alt+Up;key:alt+Up;key:alt+Up;rebasedump;key:Up;key:alt+s;rebasedump;key:cmd+s;gitwait")
    got += " " + "".join(l + " " for l in git(t, "ada", "log", "--format=%s", "origin/main..HEAD").splitlines())
    check(t, "one moved up (not past the first); a first one cannot be squashed", got, "pick C3; pick C1; pick C2; pick C4/blit: Nothing before it to fold it into/pick C3; pick C1; pick C2; pick C4/ C4 C2 C1 C3 ")
    fresh(t)
    four(t)
    out = lines(t, "frame;gitwait;command:Git: Rebase interactively onto…;key:ctrl+U;text:origin/main;key:Return;gitwait;key:Down;key:alt+e;key:cmd+s;gitwait;gitdump;git:continue;gitwait;gitdump", poem)
    check(t, "an edit stops it there, as a rebase's stops are; Continue goes on", joined(re.sub(r" \| .*", "", l, count=1) for l in out), "(no branch) rebasing/main +4/")
    # The to-do is text: a word changed, a subject rewritten on a reword
    # line, a line taken out.
    fresh(t)
    four(t)
    word = "key:Home;" + "key:shift+Right;" * 4
    got = rebase("key:Down;" + word + "text:f;key:Down;" + word + "text:reword;key:End;text: (again);key:Down;key:Home;key:shift+End;key:BackSpace;rebasedump;key:cmd+s;gitwait")
    got += " " + git(t, "ada", "log", "--format=%s|%b", "origin/main..HEAD").replace("\n", "/")
    check(t, "edited as text: a fixup, a reword by its subject, one taken out", got, "pick C1; fixup C2; reword C3 (again)/ C3 (again)|Body 3//C1|Body 1//")
    fresh(t)
    four(t)
    got = rebase("key:Down;key:Home;text:nonsense ;rebasedump;key:cmd+s;gitwait;tabsdump")
    check(t, "a line that cannot be read: said, and nothing started", got, "line 2: \"nonsense\" is not something a rebase does/blit: Not started: line 2: \"nonsense\" is not something a rebase does/poem.txt | Rebase onto origin/main/")


def test_the_status_bar(t):
    # The status bar along the bottom: the branch and how it stands, this
    # file's changed lines, the files changed, the file, the cursor.
    setup(t)
    fresh(t)
    poem = t.path("ada/poem.txt")
    check(t, "status bar: a clean copy", run(t, poem, "frame;gitwait;frame;statusdump"), "main poem.txt | Ln 1, Col 1 Spaces: 4 LF Plain text")
    check(t, "lines added and taken out, not saved", run(t, poem, "frame;gitwait;key:Down;text:inserted;key:Return;key:Down;key:Down;key:shift+Down;key:Backspace;frame;gitwait;frame;statusdump"), "main +1 −1 poem.txt ● | Ln 5, Col 1 Spaces: 4 LF Plain text")
    check(t, "a line changed and saved: one file changed", run(t, poem, "frame;gitwait;key:End;text: more;key:cmd+S;frame;gitwait;frame;statusdump"), "main ~1 1 file changed poem.txt | Ln 1, Col 9 Spaces: 4 LF Plain text")
    fresh(t)
    check(t, "lines selected", run(t, poem, "frame;gitwait;key:Down;key:shift+Down;key:shift+Right;frame;statusdump"), "main poem.txt | Ln 3, Col 2 (2 lines) Spaces: 4 LF Plain text")
    check(t, "characters selected", run(t, poem, "frame;gitwait;key:shift+Right;key:shift+Right;frame;statusdump"), "main poem.txt | Ln 1, Col 3 (2 selected) Spaces: 4 LF Plain text")
    t.write("ada/other.txt", "keep\nx\n")
    git(t, "ada", "commit", "-qam", "Ahead")
    check(t, "a commit not pushed", run(t, poem, "frame;gitwait;frame;statusdump"), "main ↑1 poem.txt | Ln 1, Col 1 Spaces: 4 LF Plain text")
    t.write("nobar.lua", INIT + "blit.opt.editor.status_bar = false\n")
    out = t.once("frame;statusdump", poem, env={"BLIT_INIT": t.path("nobar.lua")})
    check(t, "status_bar = false: none", out[-1] if out else "", "no status bar")
    # A click on the branch opens the Git tab of the side panel; one on an
    # empty part of the bar does nothing.

    def shot(name, script):
        t.once("frame;gitwait;%s;frame;gitwait;frame;settle;shotnow:%s" % (script, t.path(name + ".bmp")), poem, args=("--scale", "1"))
        return t.path(name + ".bmp")

    # (300: between the file's name and "Ln 1, Col 1" with either system's
    # font; 600 is on LF where the font is wider, as Linux's DejaVu is.)
    none, branch, middle = shot("none", "frame"), shot("branch", "click:20,690;release"), shot("middle", "click:300,690;release")
    got = "%s %s" % ("same" if filecmp.cmp(none, branch, shallow=False) else "different", "same" if filecmp.cmp(none, middle, shallow=False) else "different")
    check(t, "a click on the branch opens the Git tab; one on nothing in the bar does nothing", got, "different same")


def test_compare_with_a_revision(t):
    # Compare the file with a revision chosen from a list (branches, tags,
    # commits): the diff of the file now against it, in a tab.
    setup(t)
    fresh(t)
    git(t, "ada", "tag", "v1")
    t.write("ada/poem.txt", POEM + "six\n")
    git(t, "ada", "commit", "-q", "-am", "Six")
    poem = t.write("ada/poem.txt", "one\nTWO\nthree\nfour\nfive\nsix\n")
    got = run(t, poem, "frame;gitwait;command:Git: Compare the file with;frame;finddump")
    got = re.sub(r"ada, (just now|now|[0-9]+ [a-z]+ ago)", "ada", re.sub(r"[0-9a-f]{7,}", "H", got))
    check(t, "the branches, the tags, the commits", got, "pick [] 5 : >origin/main  · the branch it follows v1  · tag HEAD  · the last commit H  Six  · ada H  Start  · ada")
    check(t, "one chosen: the file now against it", view(t, poem, "frame;gitwait;command:Git: Compare the file with;frame;text:v1;key:Return;gitwait;gitview"), "other poem.txt, one column: 1 hunks, cursor in 1 / diff --git a/poem.txt b/poem.txt / index b2f931a..9642008 100644 / --- a/poem.txt / +++ b/poem.txt / @@ -1,5 +1,6 @@ /  one / [--two-] / {++TWO+} /  three /  four /  five / {++six+}")
    check(t, "a revision typed that is none of the rows: compared with as it is", view(t, poem, "frame;gitwait;command:Git: Compare the file with;frame;text:HEAD~1;key:Return;gitwait;gitview"), "other poem.txt, one column: 1 hunks, cursor in 1 / diff --git a/poem.txt b/poem.txt / index b2f931a..9642008 100644 / --- a/poem.txt / +++ b/poem.txt / @@ -1,5 +1,6 @@ /  one / [--two-] / {++TWO+} /  three /  four /  five / {++six+}")
    check(t, "(the next list of blit's own: Enter with no row that matches does nothing)", run(t, poem, "frame;gitwait;command:Git: Compare the file with;frame;key:Escape;command:Choose a theme;frame;text:HEAD~1;key:Return;frame;finddump"), "pick [HEAD~1] 0 :")
    for c in ("Compare the file with", "The file's history", "Merge the file's conflicts"):
        check(t, "%s, from a new file not saved: said" % c, run(t, poem, "frame;gitwait;command:New file;command:Git: %s;frame" % c), "blit: Not a file in the repository")


CHOOSERS = ("Compare the file with…", "Compare the file by its syntax with a commit…", "Compare the project with…", "Compare the branch with…",
            "Browse the files of a commit…", "Fix up a commit with what is staged…", "Revert a commit…", "Rebase interactively onto…", "Rebase onto branch…",
            "Merge another branch…", "Switch branch…", "Delete a branch…", "Cherry-pick a commit…", "Bisect: start", "Save commits as patches…",
            "Review the changes in call order…", "Search in files at a revision…")


def previewed(got):
    """A findpreview's line, without what differs from run to run: hashes, times, where it is drawn."""
    got = re.sub(r"[0-9a-f]{7,40}", "H", got)
    return re.sub(r"ada, (just now|now|[0-9]+ [a-z]+ ago|in the future)", "ada", got)


def test_every_question_for_a_commit_has_a_preview(t):
    # Each of Git's questions for a commit, a branch or a tag is the one list,
    # and beside it are the message and the files of the row the choice is on.
    setup(t)
    long_and_code(t)
    git(t, "ada", "checkout", "-q", ".")
    git(t, "ada", "branch", "other", "HEAD~1")
    git(t, "ada", "tag", "v1", "HEAD~1")
    code = t.write("ada/code.c", CODE.replace("return n;", "return n + 1;"))
    git(t, "ada", "add", "code.c")
    for c in CHOOSERS:
        got = run(t, code, "frame;gitwait;command:Git: %s;gitwait;findwait;findpreview" % c, size="1600x800")
        t.check(c + ": the commit's author and its files, beside the list", bool(re.search(r"ada, .*\b[0-9]+ files?\b", got)) or got, True)
    # Arrows held faster than git answers: what comes late for a row that was
    # left is never shown, and the rows between are not asked of git at all.
    log = t.path("asked")
    t.write("slow/git", '#!/bin/sh\ncase "$*" in *--name-status*) echo "$*" >> "%s"; sleep 0.4;; esac\nexec "%s" "$@"\n' % (log, shutil.which("git")), 0o755)
    slow = {"PATH": t.path("slow") + os.pathsep + t.env["PATH"]}
    got = lines(t, "frame;gitwait;command:Git: Revert a commit…;frame;key:Down;key:Down;frame;findpreview;gitwait;findpreview;key:Up;gitwait;findpreview", code, env=slow, size="1600x800")
    subjects_at = [git(t, "ada", "log", "-1", "--format=%s", "HEAD~%d" % n).strip() for n in range(3)]
    t.check("no row's preview but its own", [[s for s in subjects_at if " " + s + " " in l + " "] for l in got[-2:]], [[subjects_at[2]], [subjects_at[1]]])
    first, last = (git(t, "ada", "rev-parse", r).strip() for r in ("HEAD", "HEAD~2"))
    asked = [a for l in read(log).splitlines() for a in l.split() if re.fullmatch("[0-9a-f]{40}", a)]
    t.check("git asked of the first and of the one stopped at", asked[:2], [first, last])


def test_a_revision_typed(t):
    # HEAD~1 is itself, whatever rows have its letters, with its preview; one
    # git does not know says so; the last one chosen is offered first.
    setup(t)
    fresh(t)
    poem = t.write("ada/poem.txt", POEM + "six\n")
    git(t, "ada", "commit", "-q", "-am", "HEAD~1 is named here")
    compare = "frame;gitwait;command:Git: Compare the file with…;frame;"
    got = previewed(run(t, poem, compare + "text:HEAD~1;gitwait;findwait;findpreview", size="1600x800"))
    t.check("its preview", "Start" in got and "named here" not in got.split(": ", 1)[-1] or got, True)
    t.check("taken as it is typed", "+six" in view(t, poem, compare + "text:HEAD~1;key:Return;gitwait;gitview"), True)
    got = run(t, poem, compare + "text:nothere;gitwait;findwait;findpreview", size="1600x800")
    t.check("one that is not there", "No revision nothere here" in got or got, True)
    got = run(t, poem, compare + "text:--output=x;key:Return;gitwait;tabsdump")
    t.check("an option is no revision", got, "poem.txt")
    got = run(t, poem, compare + "text:--output=x;key:Return;gitwait;frame;finddump")
    t.check("the list still open, with what was typed and why", ("[--output=x]" in got, "is no revision)" in got), (True, True))
    got = "\n".join(lines(t, "frame;gitwait;command:Git: Browse the files of a commit…;frame;text:nothere;key:Return;gitwait;frame;finddump;key:cmd+a;text:HEAD~1;gitwait;findwait;findpreview", poem, size="1600x800"))
    t.check("one git does not know: the same", ("[nothere]" in got, 'There is no revision "nothere" here)' in got), (True, True))
    t.check("and the list goes on: its preview", "Start" in got.split("\n")[-1] or got, True)
    got = run(t, poem, compare + "key:Down;key:Return;gitwait;command:Git: Compare the project with…;frame;finddump")
    t.check("the last chosen first, in the next question too", re.sub(r".*: >(\S+).*", r"\1", got), "HEAD")


def test_bisect_asks_for_both_commits(t):
    setup(t)
    six_commits_one_bad(t)
    poem = t.path("ada/poem.txt")
    got = run(t, poem, "frame;gitwait;command:Git: Bisect: start;frame;key:Return;gitwait;findwait;text:HEAD~5;key:Return;gitwait;gitwait;gitdump")
    t.check("the bad one (the last commit offered), then a good one", re.sub(r".*(\| bisect.*?) \| commits.*", r"\1", got), '| bisect bad "C6" good "C1" left 5')
    git(t, "ada", "bisect", "reset")
    got = run(t, poem, "frame;gitwait;command:Git: Bisect: start;frame;text:nothere;key:Return;gitwait;gitdump")
    t.check("one that is not there starts none", "bisect" in got.split("| note")[0], False)


def test_project_and_branch_diff(t):
    # The project's diff: every change not committed, in one tab (the files
    # changed, then their hunks); the project against another commit; and a
    # branch's diff since it left another (what it committed). Enter on a
    # file of the list: its diff below; on a hunk's line: the file there.
    setup(t)
    side_branch(t)
    changed(t)
    t.write("ada/code.c", CODE.replace("return n;", "return n + 1;"))
    lng = t.path("ada/long.txt")
    got = view(t, lng, "frame;gitwait;command:Git: Show all the changes;gitwait;gitview")
    check(t, "every change not committed, in one tab: the files, then their hunks", re.sub(r"index [0-9a-f]+\.\.[0-9a-f]+", "index X", got),
          "other All changes, one column: 3 hunks, cursor in 1 /  code.c   | 2 +- /  long.txt | 5 ++++- /  2 files changed, 5 insertions(+), 2 deletions(-) /  / diff --git a/code.c b/code.c / index X 100644 / --- a/code.c / +++ b/code.c / @@ -1,3 +1,3 @@ /  int parse(const char* s, int n) { / [--    return n;-] / {++    return n + 1;+} /  } / diff --git a/long.txt b/long.txt / index X 100644 / --- a/long.txt / +++ b/long.txt / @@ -1,5 +1,5 @@ /  one / [--two-] / {++TWO+} /  three /  four /  five / @@ -8,6 +8,9 @@ seven /  eight /  nine /  ten / {++A+} / {++B+} / {++C+} /  eleven /  twelve /  thirteen")
    got = summary(view(t, lng, "frame;gitwait;command:Git: Show all the changes;gitwait;key:%s;key:Down;key:Return;gitview" % DOC_START))
    check(t, "Enter on a file of the list: its diff, below", got, "other All changes, one column: 3 hunks, cursor in 2")
    # A renamed file's line ("{code.c => src/code.c}"), and one only renamed (no hunk: its heading).
    git(t, "ada", "stash", "-q")
    os.makedirs(t.path("ada/src"), exist_ok=True)
    git(t, "ada", "mv", "code.c", "src/program.c")
    git(t, "ada", "mv", "other.txt", "src/other.txt")
    t.write("ada/src/program.c", CODE.replace("return n;", "return n + 1;"))
    git(t, "ada", "add", "-A")
    renamed = "frame;gitwait;command:Git: Show all the changes;gitwait;key:%s;" % DOC_START
    got = lines(t, renamed + "docdump:2;caretdump;key:Return;caretdump;key:%s;key:Down;key:Return;caretdump" % DOC_START, lng)
    whole = lines(t, renamed + "lsptext", lng)[-1].split(" / ")
    at = lambda what: next(("*%d:1" % (i + 1) for i, l in enumerate(whole) if l.startswith(what)), what)
    carets = [l for l in got if re.fullmatch(r"\*\d+:\d+", l)]
    t.check("Enter on a renamed file: its hunk; on one only renamed, its heading", carets[1:], [at("@@"), at("diff --git a/other.txt")] if "program.c" in whole[0] else [at("diff --git a/other.txt"), at("@@")])
    git(t, "ada", "reset", "-q", "--hard")
    git(t, "ada", "stash", "pop", "-q")
    got = lines(t, "frame;gitwait;command:Git: Show all the changes;gitwait;key:];key:]%s;key:Return;frame;tabsdump;statusdump" % (";key:Down" * 4), lng)
    check(t, "Enter on a hunk's line: the file, at that line", got[-2] + " ;; " + re.sub(r".*(Ln [0-9]+), .*", r"\1", got[-1]) if len(got) > 1 else "", "long.txt | All changes ;; Ln 11")
    git(t, "ada", "checkout", "-q", ".")
    got = view(t, lng, "frame;gitwait;command:Git: Compare the project with\u2026;frame;text:side;findwait;key:Return;gitwait;gitview")
    check(t, "the project against a branch: what it has that the files do not", summary(got), "other Project (against side), one column: 1 hunks, cursor in 1")
    git(t, "ada", "switch", "-q", "side")
    got = view(t, lng, "frame;gitwait;command:Git: Compare the branch with\u2026;frame;finddump;key:Return;gitwait;gitview")
    check(t, "a branch's diff since it left another (the one it follows offered first, else the others)", re.sub(r"index [0-9a-f]+\.\.[0-9a-f]+", "index X", got),
          "other side since main (branch), one column: 1 hunks, cursor in 1 /  side.txt | 1 + /  1 file changed, 1 insertion(+) /  / diff --git a/side.txt b/side.txt / new file mode 100644 / index X / --- /dev/null / +++ b/side.txt / @@ -0,0 +1 @@ / {++side+}")


def test_worktrees_and_submodules(t):
    # Worktrees: listed (this one first), made for a branch beside the
    # repository, and opened as the folder worked in (its branch in the tab).
    setup(t)
    fresh(t)
    git(t, "ada", "worktree", "add", "-q", "-b", "feature", t.path("ada-feature"))
    poem = t.path("ada/poem.txt")
    m = re.match(r".*\| (worktrees [^|]*)", run(t, poem, "frame;gitwait;gitdump"))
    got = re.sub(r" $", "", m.group(1)) if m else ""
    check(t, "the worktrees, this one first", got, "worktrees main@ada feature@ada-feature")
    out = lines(t, "frame;gitwait;command:Git: New worktree;text:topic;key:Return;gitwait;frame;statusdump;lua:print(blit.workdir())", poem)
    check(t, "a new one, then opened: the folder worked in, the file in front that tree's", joined(l.replace(t.dir, "~") for l in out), "topic poem.txt | Ln 1, Col 1 Spaces: 4 LF Plain text/blit: ~/ada-topic/")
    got = str(sum(1 for l in git(t, "ada", "worktree", "list", "--porcelain").splitlines() if re.match(r"^worktree .*ada-topic$", l)))
    check(t, "one made for a new branch, beside the repository", got, "1")
    got = run(t, poem, "frame;gitwait;git:worktree:feature;gitwait;gitdump")
    m = re.match(r".* \| note (.*)", got)
    check(t, "one git will not make (its folder is there): the Git tab says why", m.group(1).replace(t.dir, "~") if m else "", "New worktree: fatal: '~/ada-feature' already exists")
    got = run(t, poem, "frame;gitwait;git:opentree:%s;gitwait;frame;gitwait;gitdump" % t.path("ada-feature"))
    m = re.match(r".*\| branches ([^|]*)", got)
    check(t, "opened: the folder worked in, its branch the one checked out", "\n".join(b for b in (m.group(1).split(" ") if m else []) if b.startswith("*")), "*feature")
    # Opened as a folder is: the file in front is then that tree's (at its
    # place there), not this one's under the other's name; one that tree does
    # not have goes. With sessions kept, each tree's own tabs come back to it.

    def tree(script, file=None, env=None):
        """What the run printed, its lines joined by "/"."""
        return joined(l.replace(t.dir, "~") for l in lines(t, script, file, env=env))

    feature = t.path("ada-feature")
    check(t, "another tree opened: the file in front is that tree's", tree("frame;gitwait;git:opentree:%s;gitwait;frame;dump;statusdump" % feature, poem), ">[poem.txt*]/feature poem.txt | Ln 1, Col 1 Spaces: 4 LF Plain text/")
    # The same with the folder opened through a link (as /tmp is /private/tmp):
    # git names the tree by its real path, the tabs by the one they were given.
    link = t.path("ada-link")
    os.symlink(t.path("ada"), link)
    check(t, "opened through a link: the file in front is still the other tree's", tree("folder:%s;open:%s/poem.txt;frame;gitwait;git:opentree:%s;gitwait;frame;dump;statusdump" % (link, link, feature)), ">[poem.txt*]/feature poem.txt | Ln 1, Col 1 Spaces: 4 LF Plain text/")
    t.write("ada/notes.txt", "notes\n")
    check(t, "opened through a link: one the other tree does not have, closed", tree("folder:%s;open:%s/notes.txt;frame;gitwait;git:opentree:%s;gitwait;frame;dump" % (link, link, feature)), ">[untitled*]/")
    os.remove(link)
    os.remove(t.path("ada/notes.txt"))
    notes = t.write("ada/notes.txt", "notes\n")
    check(t, "one the other tree does not have: closed", tree("frame;gitwait;git:opentree:%s;gitwait;frame;dump" % feature, notes), ">[untitled*]/")
    os.remove(notes)
    ada = t.path("ada")
    got = tree("folder:%s;open:%s/other.txt;frame;gitwait;git:opentree:%s;gitwait;frame;open:%s/poem.txt;frame;dump;git:opentree:%s;gitwait;frame;dump;git:opentree:%s;gitwait;frame;dump" % (ada, ada, feature, feature, ada, feature), env={"BLIT_RECENT_FILE": t.path("recent")})
    check(t, "with sessions: each tree's tabs back when it is opened again", got, ">[other.txt poem.txt*]/>[other.txt*]/>[other.txt poem.txt*]/")
    # Submodules: listed, one not checked out marked, and updated.
    git(t, None, "init", "-q", "-b", "main", t.path("lib"))
    git(t, "lib", "-c", "user.name=x", "-c", "user.email=x@example.invalid", "commit", "-q", "--allow-empty", "-m", "Lib")
    git(t, "ada", "config", "protocol.file.allow", "always")
    git(t, "ada", "-c", "protocol.file.allow=always", "submodule", "-q", "add", t.path("lib"), "lib")
    git(t, "ada", "commit", "-q", "-m", "Lib")

    def submodules(l):
        m = re.match(r".*\| (submodules [^|]*)", l)
        return re.sub(r" $", "", m.group(1)) if m else None

    check(t, "the submodules", submodules(run(t, poem, "frame;gitwait;gitdump")) or "", "submodules lib")
    git(t, "ada", "submodule", "-q", "deinit", "-f", "lib")
    out = t.once("frame;gitwait;gitdump;command:Git: Update the submodules;gitwait;gitdump", poem)
    check(t, "one not checked out, updated: checked out", "".join(s + "," for s in map(submodules, out) if s is not None), "submodules -lib,submodules lib,")
    check(t, "(git says so too)", "\n".join(l[:1] for l in git(t, "ada", "submodule", "status").splitlines()), " ")


def test_pull_requests(t):
    # Pull requests, through a stand-in for gh: listed; one's comments on its
    # lines (threads), checked out (its comments after their lines), its
    # changes, approved and answered (each asked first), as gh was told.
    setup(t)
    fresh(t)
    log = t.path("gh.log")
    t.env.update({"BLIT_GH": os.path.join(t.here, "fake-gh.sh"), "GH_LOG": log})
    t.write("gh.log", "")
    poem = t.path("ada/poem.txt")
    prs = "frame;gitwait;command:Git: Pull requests;luawait;frame"

    def gh(prefix):
        return [l for l in read(log).split("\n") if l.startswith(prefix)]

    check(t, "the open pull requests", run(t, poem, prs + ";finddump"), "pick [] 3 : >#12  Louder poem  · bo, loud #9  Draft idea  · cy, idea  · draft Closed and merged pull requests…")
    check(t, "the comments on its lines, as threads (one on a line taken out, so said)", run(t, poem, prs + ";key:Return;frame;key:Down;key:Down;key:Return;luawait;frame;finddump"), "pick [] 4 : >poem.txt:2  ada: Why shout?     poem.txt:2  bo: For effect. poem.txt:4  ada: Nice. poem.txt (taken out)  cy: Keep it.")
    check(t, "checked out: its comments after their lines (not one on a line taken out)", run(t, poem, prs + ";key:Return;frame;key:Return;luawait;luawait;frame;prdump"), "#12: poem.txt:2 ada poem.txt:2 bo(answer) poem.txt:4 ada poem.txt:3 cy(taken out) | notes 2")
    check(t, "(gh checked it out)", str(len([l for l in gh("pr checkout") if l == "pr checkout 12"])), "1")
    check(t, "its changes in a tab", run(t, poem, prs + ";key:Return;frame;key:Down;key:Return;luawait;frame;lsptext"), "diff --git a/poem.txt b/poem.txt / index 1111111..2222222 100644 / --- a/poem.txt / +++ b/poem.txt / @@ -1,3 +1,3 @@ /  one / -two / +TWO /  three")
    t.write("gh.log", "")
    check(t, "approved, asked first", run(t, poem, prs + ";key:Return;frame;key:Down;key:Down;key:Down;key:Return;luawait;asked"), "Approve #12 on GitHub?")
    check(t, "(gh approved it)", "\n".join(gh("pr review")), "pr review 12 --approve")
    t.write("gh.log", "")
    run(t, poem, prs + ";key:Return;frame;key:Down;key:Down;key:Return;luawait;frame;key:Down;key:Return;frame;key:Down;key:Return;frame;text:Fair enough;key:Return;luawait")
    check(t, "an answer, to its thread", "\n".join(gh("api -X POST")), "api -X POST repos/{owner}/{repo}/pulls/12/comments/101/replies -f body=Fair enough")
    # Its page in the browser: the menu's row, and the command, of the one
    # whose tab is open, else of the branch checked out (as the status bar has it).
    page = ["blit: opens https://github.com/o/r/pull/12"]
    browse = ";command:Git: Open the pull request in the browser;luawait;frame"
    t.check("its page in the browser, from the menu", lines(t, prs + ";key:Return;frame;key:Up;key:Return;frame", poem)[-1:], page)
    t.check("from its tab: the command, and Enter on its address", lines(t, prs + ";key:Return;frame;key:Up;key:Up;key:Return;luawait;luawait;frame" + browse + ";key:%s;key:Down;key:Down;key:Down;key:Return;frame" % DOC_START, poem)[-2:], page * 2)
    git(t, "ada", "remote", "set-url", "origin", "git@github.com:o/r.git")
    t.check("the branch's own, with no tab open", lines(t, "frame;gitwait;frame;luawait;frame" + browse, poem)[-1:], page)
    git(t, "ada", "remote", "set-url", "origin", t.path("server.git"))
    # gh not installed: said, naming it and this machine (and not as gh's own words).
    out = [l for l in t.once(prs, poem, env={"PATH": path_without(t, "gh"), "BLIT_GH": None, "GH_LOG": None}) if l.startswith("blit: ")]
    check(t, "gh not installed: said", out[-1] if out else "", "blit: gh is not installed on %s" % t.machine)


MAKE = "frame;gitwait;command:Git: Make a pull request of this branch\u2026;gitwait"


def new_branch_to_merged(t, poem, server, wait):
    """A branch made and committed to here, pushed and its pull request made
    and then merged from the list, all from blit (`wait`: for the server);
    what it said, and what it is to have said."""
    branch = "frame;gitwait;key:cmd+alt+B;git:branch:soft;key:End;text: softly;key:cmd+S;git:commit:Softly;gitwait;"
    made = lines(t, branch + MAKE + wait + ";key:Return;frame;text:Why;key:Return;gitwait" + wait + wait + ";asked;tabsdump", poem)
    listed = "frame;gitwait;command:Git: Pull requests" + wait + ";key:Return;frame"
    out = lines(t, listed + ";finddump;text:Merge;findwait;finddump;key:Return;frame;key:Down;key:Return" + wait + wait + ";asked;tabsdump;lsptext", poem)
    got = (made[-2:], "blit: Made #13" in made, out[0].split(" :")[0], ">Merge #13\u2026" in out[1], out[-3:-1], " \u00b7 merged" in out[-1].split(" / ")[2])
    return got, (["Push soft (1 commit) to origin, then make a pull request on %s of it: \u201cSoftly\u201d?" % server, "poem.txt | PR #13"], True,
                 "pick [] 9", True, ["Merge #13 on %s (squashed)?" % server, "poem.txt | PR #13"], True)


def merged(t, poem, wait, rows):
    """Merged on the server too; listed with the closed ones (from the open
    ones' last row), with nothing more to say of it; opened by its number."""
    t.check("the server's main has it", git(t, None, "--git-dir", t.path("server.git"), "log", "-1", "--format=%s", "main"), "Softly\n")
    closed = "frame;gitwait;command:Git: Pull requests" + wait + ";key:Up;key:Return" + wait
    t.check("the closed and merged ones", run(t, poem, closed + ";finddump"), "pick [] 3 : >" + rows if rows.count("#") == 3 else "pick [] 1 : >" + rows)
    t.check("what one offers: no verdict, no merge", run(t, poem, closed + ";key:Return;frame;finddump"),
            "pick [] 6 : >Check out #13 Show the changes of #13 The comments on its lines Comment on #13\u2026 Open #13 in a tab Open #13 in the browser")
    number = "frame;gitwait;command:Git: Open a pull request by number\u2026;frame;text:%s;key:Return" + wait + wait
    got = lines(t, number % "#13" + ";tabsdump;lsptext", poem)
    t.check("by its number", (got[-2], got[-1].split(" / ")[0], "merged" in got[-1]), ("poem.txt | PR #13", "# #13 Softly", True))
    got = run(t, poem, number % "soft" + ";finddump")
    t.check("not a number: said under it", ("[soft]" in got, "Not a pull request's number: soft)" in got), (True, True))


def push_refused(t, poem, wait, posts):
    """A push turned down, by a hook of the server's and for commits it has:
    why is said, nothing asked of the server's API, what was typed offered again."""
    git(t, "ada", "checkout", "-q", "-b", "soft")
    t.write("ada/poem.txt", POEM + "six\n")
    git(t, "ada", "commit", "-q", "-a", "-m", "Softly")
    hook = t.write("server.git/hooks/pre-receive", "#!/bin/sh\necho 'No soft poems.' >&2\nexit 1\n", 0o755)
    typed = ";key:Return;frame;text:Why;key:Return;gitwait" + wait
    kept = " (its title and description are kept)"
    out = lines(t, MAKE + wait + ";key:End;text: now" + typed + ";command:Git: Make a pull request of this branch\u2026;gitwait" + wait + ";finddump;key:Return;frame;finddump", poem)
    t.check("by a hook: its word", [l for l in out if l.startswith("blit: ")], ["blit: No pull request made: soft could not be pushed to origin: No soft poems. (pre-receive hook declined)" + kept])
    t.check("what was typed, offered again", [l for l in out if l.startswith("input")], ["input [Softly now] 0 :", "input [Why] 0 :"])
    t.check("no request", posts(), [])
    os.remove(hook)
    git(t, "bo", "fetch", "-q")
    git(t, "bo", "checkout", "-q", "-B", "soft", "origin/main")
    t.write("bo/other.txt", "his\n")
    git(t, "bo", "commit", "-q", "-a", "-m", "His")
    git(t, "bo", "push", "-q", "origin", "soft")
    out = lines(t, MAKE + wait + typed, poem)
    t.check("for commits it has", [l for l in out if l.startswith("blit: ")], ["blit: No pull request made: soft could not be pushed to origin: the branch there has commits this one does not" + kept])
    t.check("no request then either", posts(), [])
    # Two things more that end before anything is asked or pushed.
    git(t, "ada", "checkout", "-q", "main")
    t.check("the branch it would go into", lines(t, MAKE + wait, poem)[-1:], ["blit: main is the branch it would go into: make one for the change"])
    git(t, "ada", "checkout", "-q", "--detach")
    t.check("no branch", lines(t, MAKE + wait, poem)[-1:], ["blit: No branch checked out: make one for the change"])


def test_from_a_new_branch_to_merged(t):
    # A branch only here: pushed and its pull request made (one question);
    # merged from the list; then in the list of those closed and merged.
    setup(t)
    fresh(t)
    log = t.path("gh.log")
    t.env.update({"BLIT_GH": os.path.join(t.here, "fake-gh.sh"), "GH_LOG": log, "GH_SERVER": t.path("server.git")})
    poem = t.path("ada/poem.txt")
    t.check("made, merged from the list", *new_branch_to_merged(t, poem, "GitHub", ";luawait;frame"))
    told = [l for l in read(log).split("\n") if l.startswith(("pr create", "pr merge"))]
    t.check("(gh told)", told, ["pr create --title Softly --body Why", "pr merge 13 --squash"])
    merged(t, poem, ";luawait;frame", "#13  Softly  \u00b7 ada, soft  \u00b7 merged")


def test_a_push_refused(t):
    setup(t)
    fresh(t)
    log = t.path("gh.log")
    t.env.update({"BLIT_GH": os.path.join(t.here, "fake-gh.sh"), "GH_LOG": log, "GH_SERVER": t.path("server.git")})
    t.write("gh.log", "")
    push_refused(t, t.path("ada/poem.txt"), ";luawait;frame", lambda: [l for l in read(log).split("\n") if l.startswith("pr create")])


def test_an_answer_goes_to_its_own_comment(t):
    # The comments asked for again under what shows them: a row of the tab
    # stays its own comment's, or says that it is gone; and an answer goes to
    # the pull request it was begun on, whichever one's comments came since.
    setup(t)
    fresh(t)
    log, said = t.path("gh.log"), t.path("comments.json")
    ada = {"id": 101, "path": "poem.txt", "line": 2, "body": "Why shout?", "user": {"login": "ada"}}
    cy = {"id": 103, "path": "poem.txt", "line": 4, "body": "Nice.", "user": {"login": "cy"}}
    # (gh: the stand-in; its comments those of a file, which an answer to
    # cy's takes ada's out of; #9's checkout takes a moment.)
    own = t.write("gh", """#!/bin/sh
case "$*" in
    *pulls/12/comments*--paginate) printf '%%s\\n' "$*" >>"$GH_LOG"; cat "%s" ;;
    *pulls/9/comments*--paginate) echo '[{"id":901,"path":"poem.txt","line":1,"body":"Mine","user":{"login":"bo"}}]' ;;
    *comments/103/replies*) printf '%%s\\n' "$*" >>"$GH_LOG"; cp "%s.later" "%s"; echo '{}' ;;
    "pr checkout 9") sleep 2 ;;
    *) exec "%s" "$@" ;;
esac
""" % (said, said, said, os.path.join(t.here, "fake-gh.sh")), 0o755)
    t.env.update({"BLIT_GH": own, "GH_LOG": log})
    t.write("comments.json.later", json.dumps([cy]))
    poem = t.path("ada/poem.txt")
    tab = "frame;gitwait;command:Git: Pull requests;luawait;frame;key:Return;frame;text:in a tab;findwait;key:Return;luawait;luawait;gitwait;frame;"
    replies = lambda: [l for l in read(log).split("\n") if "replies" in l]
    answer = "key:Return;frame;key:Down;key:Return;frame;text:%s;"

    def begin():
        t.write("gh.log", "")
        t.write("comments.json", json.dumps([ada, cy]))
    begin()
    # (The tab's last line is cy's comment, three lines up ada's.)
    end = "key:%s;key:Home;" % DOC_END
    out = lines(t, tab + end + answer % "Thanks" + "key:Return;luawait;luawait;frame;" + end + answer % "Again" + "key:Return;luawait;luawait;frame;", poem)
    t.check("ada's gone meanwhile: cy's row still cy's", replies(), ["api -X POST repos/{owner}/{repo}/pulls/12/comments/103/replies -f body=" + w for w in ("Thanks", "Again")])
    begin()
    out = lines(t, tab + end + answer % "Thanks" + "key:Return;luawait;luawait;frame;" + end + "key:Up;" * 3 + "key:Return;frame", poem)
    t.check("ada's row: said to be gone", [l for l in out if "no longer" in l], ["blit: That comment is no longer on #12"])
    begin()
    other = "command:Git: Pull requests;luawait;frame;text:#9;key:Return;frame;key:Return;frame;"
    lines(t, tab + other + end + "key:Up;" * 3 + answer % "Because" + "luawait;luawait;frame;key:Return;luawait", poem)
    t.check("begun on #12, #9's comments in since: sent to #12", replies(), ["api -X POST repos/{owner}/{repo}/pulls/12/comments/101/replies -f body=Because"])


def test_tokens_kept_in_the_keychain(t):
    # "Keep a token in the keychain…": GitHub's chosen, the token typed
    # hidden (stars in the box), kept (here by a stand-in for secret-tool,
    # tests/fake-secret-tool.sh); then given to gh (a stand-in) in its
    # environment, never its arguments. "Forget a token…" takes it out.
    setup(t)
    fresh(t)
    log, env_log = t.path("gh.log"), t.path("gh-env.log")
    t.env.update({"BLIT_GH": os.path.join(t.here, "fake-gh.sh"), "GH_LOG": log, "GH_ENV_LOG": env_log})
    t.env.pop("GH_TOKEN", None)
    t.write("gh.log", "")
    t.write("gh-env.log", "")
    poem = t.path("ada/poem.txt")
    token = "ghp_" + "kEpTiNtHeKeYcHaInByAtEsT0123456789ab"
    out = t.once("frame;command:Keep a token in the keychain\u2026;findwait;finddump;key:Return;text:%s;finddump;key:Return;frame;finddump" % token, poem)
    out = [l for l in out if l.startswith("pick") or l.startswith("input") or l.startswith("closed") or l.startswith("blit: ")]
    check(t, "which, then the token hidden as typed, kept", " ;; ".join(out),
          "pick [] 4 : >GitHub (gh: pull requests, issues, CI runs)  (GH_TOKEN) GitLab (glab: merge requests, pipelines)  (GITLAB_TOKEN) Wokwi (wokwi-cli: simulations)  (WOKWI_CLI_TOKEN) Gitea or Forgejo (pull requests, Actions runs)  (one for each server)"
          " ;; input [%s] 0 : ;; blit: GH_TOKEN kept in the keychain: gh is given it from now on ;; closed" % ("*" * len(token)))
    t.check("(in the keychain)", read(t.path("secrets/token_github")), token)
    run(t, poem, "frame;gitwait;command:Git: Pull requests;luawait;frame")
    t.check("given to gh in its environment", read(env_log).strip(), "GH_TOKEN " + token)
    t.check("never among its arguments", token in read(log), False)
    out = [l for l in t.once("frame;command:Forget a token kept in the keychain\u2026;findwait;key:Return;frame", poem) if l.startswith("blit: ")]
    check(t, "forgotten", out[-1] if out else "", "blit: GH_TOKEN is no longer kept in the keychain")
    t.check("(not in the keychain)", os.path.exists(t.path("secrets/token_github")), False)
    t.write("gh-env.log", "")
    run(t, poem, "frame;gitwait;command:Git: Pull requests;luawait;frame")
    t.check("then none given", read(env_log), "")


def test_pull_request_tab(t):
    # A pull request's tab (through the stand-in for gh): what it is, its
    # description, checks, files, conversation and review threads; Enter on
    # a check, its CI run; a comment, a merge, a pending review's line
    # comments sent as one review, and a new pull request, each asked first.
    setup(t)
    fresh(t)
    log = t.path("gh.log")
    t.env.update({"BLIT_GH": os.path.join(t.here, "fake-gh.sh"), "GH_LOG": log})
    t.write("gh.log", "")
    pull(t, 12, POEM + "six\n")
    poem = t.path("ada/poem.txt")
    tab = "frame;gitwait;command:Git: Pull requests;luawait;frame;key:Return;frame;text:in a tab;findwait;key:Return;luawait;luawait;frame"

    def gh(prefix):
        return [l for l in read(log).split("\n") if l.startswith(prefix)]

    got = lines(t, tab + ";tabsdump;lsptext", poem)
    check(t, "its tab", got[-2] if len(got) > 1 else "", "poem.txt | PR #12")
    check(t, "what it says", got[-1] if got else "",
          "# #12 Louder poem /  / bo \u00b7 loud \u2192 main \u00b7 open \u00b7 review required \u00b7 +1 \u22121 \u00b7 mergeable / https://github.com/o/r/pull/12 /  / ## Description /  / Makes the second line louder. /  / "
          "## Checks /  / \u2717 tests / macos / \u2713 tests / lint /  / ## Files /  / poem.txt  +1 \u22121 /  / ## Conversation /  / ### cy \u00b7 2026-11-30 /  / Looks good to me. /  / "
          "## Review threads /  / ### poem.txt:2 / ada: Why shout? It is loud. /   bo: For effect. /  / ### poem.txt:4 / ada: Nice. /  / ### poem.txt (taken out) / cy: Keep it.")
    got = lines(t, tab + ";" + ";".join(["key:Down"] * 11) + ";key:Return;luawait;frame;tabsdump", poem)
    check(t, "Enter on a check: its CI run", got[-1] if got else "", "poem.txt | PR #12 | CI: run 7001")
    t.write("gh.log", "")
    t.check("a comment, asked first", "Post this comment on #12 on GitHub?" in lines(t, tab + ";command:Git: Comment on the pull request\u2026;text:Nice;key:Return;luawait;asked", poem), True)
    check(t, "(gh told)", "\n".join(gh("pr comment")), "pr comment 12 --body Nice")
    check(t, "merged (squashed), asked first", run(t, poem, tab + ";command:Git: Merge the pull request\u2026;frame;key:Down;key:Return;luawait;asked"), "Merge #12 on GitHub (squashed)?")
    check(t, "(gh merged it)", "\n".join(gh("pr merge")), "pr merge 12 --squash")
    t.write("gh.log", "")
    got = run(t, poem, tab + ";open:%s;key:Down;command:Git: Add a line comment to the pending review\u2026;text:Too loud;key:Return;gitwait;luawait;frame;command:Git: Send the pending review\u2026;frame;key:Down;key:Down;key:Return;text:Please;key:Return;luawait;asked" % poem)
    check(t, "a pending review's line comment, sent as one review, asked first", got, "Send a review of #12 with 1 line comment on GitHub?")
    check(t, "(gh told: one review, its line comment in it)", "\n".join(gh("api -X POST")), "api -X POST repos/{owner}/{repo}/pulls/12/reviews -f event=REQUEST_CHANGES -f body=Please -f comments[][path]=poem.txt -F comments[][line]=2 -f comments[][body]=Too loud")
    t.write("gh.log", "")
    git(t, "ada", "checkout", "-q", "-b", "soft")
    git(t, "ada", "push", "-q", "origin", "soft")
    check(t, "a new pull request, its title the last commit's, asked first", run(t, poem, "frame;gitwait;command:Git: Make a pull request of this branch\u2026;gitwait;luawait;frame;finddump;key:Return;frame;key:Return;gitwait;luawait;asked"), "Make a pull request on GitHub of this branch: \u201cStart\u201d?")


def ci_list(dump):
    """A list of CI runs as dumped, the same whenever and wherever it is: how long ago left out, a Mac's Option key as Alt."""
    return re.sub(r", (now|just now|[0-9]+ [a-z]+ ago)", ", AGO", dump).replace("Option+", "Alt+")


def ci_sums(page):
    """A run's tab as text: each job's name to the seconds it says it took, and what the lines under it add up to."""
    out, job = {}, None
    for l in page.split(" / "):
        m = re.fullmatch(r"( *)(?:[\u2713\u2717] )?(.*?)  (?:([0-9]+) min )?([0-9]+) s", l)
        if not m:
            continue
        took = int(m[3] or 0) * 60 + int(m[4])
        if not m[1]:
            job = m[2]
            out[job] = (took, 0)
        else:
            out[job] = (out[job][0], out[job][1] + took)
    return out


def test_ci_runs(t):
    # CI runs, through the stand-in for gh: listed; one's jobs and steps in
    # a tab; Enter on the failed job, its log in a tab, read as a build's
    # output, its paths on the runner (/home/runner/work/ada/ada/) taken as
    # the repository's here, so its error is a problem in poem.txt here;
    # run again, asked first.
    setup(t)
    fresh(t)
    log = t.path("gh.log")
    t.env.update({"BLIT_GH": os.path.join(t.here, "fake-gh.sh"), "GH_LOG": log})
    t.write("gh.log", "")
    poem = t.path("ada/poem.txt")
    runs = "frame;gitwait;command:CI: Show the runs;luawait;frame"
    got = run(t, poem, runs + ";finddump")
    LOUD, MAIN, OK = "\u2717 tests #13  Loudest poem  \u00b7 loud, pull_request, AGO", "\u2717 tests #12  Louder poem  \u00b7 main, push, AGO", "\u2713 tests #11  Quieter poem  \u00b7 main, push, AGO"
    check(t, "the branch's runs, the newest first, and the keys for the others", ci_list(got), "pick [] (Alt+A: all branches, Alt+F: only failed) 2 : >" + MAIN + " " + OK)
    A, F = ";key:alt+a;luawait;frame", ";key:alt+f;luawait;frame"
    t.check("Alt+A: every branch's; again: the branch's", [ci_list(l) for l in lines(t, runs + A + ";findprompt;finddump" + A + ";findprompt;finddump", poem)[-4:]],
            ["CI runs of all branches", "pick [] (Alt+A: only main, Alt+F: only failed) 3 : >" + LOUD + " " + MAIN + " " + OK, "CI runs of main", "pick [] (Alt+A: all branches, Alt+F: only failed) 2 : >" + MAIN + " " + OK])
    t.check("Alt+F: those that failed, of the branch, then of all (one timed out); again: the passed ones too", [ci_list(l) for l in lines(t, runs + F + ";findprompt;finddump" + A + ";findprompt;finddump" + F + ";findprompt", poem)[-5:]],
            ["Failed CI runs of main", "pick [] (Alt+A: all branches, Alt+F: passed ones too) 1 : >" + MAIN, "Failed CI runs of all branches", "pick [] (Alt+A: only main, Alt+F: passed ones too) 2 : >" + LOUD + " " + MAIN, "CI runs of all branches"])
    check(t, "what was typed stays", ci_list(run(t, poem, runs + ";text:loudest" + A + ";finddump")), "pick [loudest] (Alt+A: only main, Alt+F: only failed) 1 : >" + LOUD)
    t.check("one of another branch's opens", "CI: tests #13" in joined(lines(t, runs + A + ";key:Return;luawait;frame;tabsdump", poem)), True)
    t.check("closed while they are read: it stays closed", lines(t, runs + ";key:alt+a;key:Escape;luawait;frame;finddump", poem)[-1:], ["closed"])
    git(t, "ada", "checkout", "-q", "-b", "quiet")
    got = lines(t, runs + ";findprompt;finddump" + A + ";finddump", poem)
    t.check("a branch with no runs: an empty list, the keys still there", [ci_list(l) for l in got[-3:]],
            ["CI runs of quiet", "pick [] (Alt+A: all branches, Alt+F: only failed) 0 :", "pick [] (Alt+A: only quiet, Alt+F: only failed) 3 : >" + LOUD + " " + MAIN + " " + OK])
    git(t, "ada", "checkout", "-q", "main")
    git(t, "ada", "branch", "-q", "-D", "quiet")
    got = lines(t, runs + ";key:Return;luawait;frame;caretdump;lsptext", poem)
    check(t, "one's jobs and steps", got[-1] if got else "", "\u2717 tests #12  Louder poem / main, push, 0123456789 / https://github.com/o/r/actions/runs/7001 /  / \u2717 build  1 min 12 s /     \u2713 Set up job  2 s /     \u2717 Build  1 min 10 s / \u2713 lint  45 s /     \u2713 Lint  40 s /       outside its steps  5 s /  / Artefacts /     \U0001f4e6 reports  2 KB /     \U0001f4e6 old-logs  4.8 MB  (expired)")
    t.check("each job's steps add up to it", ci_sums(got[-1] if got else ""), {"build": (72, 72), "lint": (45, 45)})
    t.check("the cursor on the failed job", got[-2] if len(got) > 1 else "", "*5:1")
    t.check("its page in the browser: the command, and Enter on its address", lines(t, runs + ";key:Return;luawait;frame;command:CI: Open the run in the browser;key:Up;key:Up;key:Return;frame", poem)[-2:], ["blit: opens https://github.com/o/r/actions/runs/7001"] * 2)
    got = " ;; ".join(lines(t, runs + ";key:Return;luawait;frame;key:Return;luawait;frame;tabsdump;problemsdump;logdump", poem))
    t.check("Enter: the job's log, its error a problem in the file here", "CI log: tests #12 build" in got and "poem.txt | >E 2:1 the poem is too loud" in got, True)
    SAID = ["1 info 2026-11-30T10:00:01.000Z Current runner version step=Set up job", "2 info 2026-11-30T10:00:02.000Z [1/2] Building CXX object poem.o step=Build",
            "3 error 2026-11-30T10:00:03.000Z poem.txt:2:1: error: the poem is too loud step=Build", "4 info 2026-11-30T10:00:04.000Z ninja: build stopped: subcommand failed. step=Build"]
    log_of = lambda l: l.split(" | ")[1:]
    job = runs + ";key:Return;luawait;frame;key:Return;luawait;frame;tablewait;"
    t.check("in the log view: each line's time, level and step", log_of(got.split(" ;; ")[-1]), SAID)
    only = lambda typed: log_of(run(t, poem, job + "key:f;text:%s;key:Return;tablewait;frame;logdump" % typed))
    t.check("filtered by step", only('step="Set up job"'), SAID[:1])
    t.check("by step and level", only("step=Build and level>=warning"), SAID[2:3])
    t.check("v, its levels", log_of(run(t, poem, job + "key:v;key:v;tablewait;frame;logdump")), SAID[2:3])
    t.check("the cursor on the error, and Enter on it goes to it in the file", lines(t, job + "key:Return;frame;tabsdump;caretdump", poem)[-2:], ["poem.txt | CI: tests #12 | CI log: tests #12 build", "*2:1"])
    got = " ;; ".join(lines(t, job + "key:k;key:Return;frame;tabsdump;lsptext", poem))
    t.check("on a line that says no place: the line whole", "CI log: tests #12 build:2" in got and "[1/2] Building CXX object poem.o" in got, True)
    dump = run(t, poem, job + "key:t;tablewait;frame;tabledump")
    t.check("t: the times counted from the line the cursor is on", re.findall(r"Z,([^,]*),", dump), ["-2 s", "-1 s", "0", "+1 s"])
    got = lines(t, job + "key:f;text:step=Build;key:Return;tablewait;command:CI: Show the runs;luawait;frame;key:Return;luawait;frame;key:Return;luawait;frame;tablewait;tabsdump;logdump", poem)
    t.check("read again: the same tab, its lines anew", [got[-2].count("CI log:"), log_of(got[-1])], [1, SAID])
    lint = " ;; ".join(lines(t, runs + ";key:Return;luawait;frame;key:Down;key:Down;key:Down;key:Return;luawait;frame;tablewait;logdump", poem))
    t.check("steps gh does not know: told by their times", log_of(lint.split(" ;; ")[-1]), ["1 info 2026-11-30T10:00:01.000Z Waiting for a runner", "2 warning 2026-11-30T10:00:04.500Z a quiet word step=Lint"])
    lines(t, job, poem)
    check(t, "(gh asked for the job's log)", "\n".join(l for l in read(log).split("\n") if "--log" in l).split("\n")[-1], "run view 7001 --job 8001 --log")
    t.check("(every page of its artefacts)", "api repos/{owner}/{repo}/actions/runs/7001/artifacts?per_page=100 --paginate --jq .artifacts" in read(log).split("\n"), True)
    t.write("gh.log", "")
    check(t, "its failed jobs run again, asked first", run(t, poem, runs + ";key:Return;luawait;frame;command:Run the CI run's failed jobs again;luawait;asked"), "Run the failed jobs of tests #12 again?")
    check(t, "(gh told to)", "\n".join(l for l in read(log).split("\n") if l.startswith("run rerun")), "run rerun 7001 --failed")
    # Its artefacts: Enter on one, asked first, downloaded into the cache
    # (gh takes the zip apart), and what blit reads in it read: SARIF into
    # the Problems tab, JUnit into the Tests tab, coverage files as coverage; its
    # files in a tab, Enter opening one. An expired one: said, not asked.
    cache = t.path("cache")
    shutil.rmtree(cache, ignore_errors=True)
    env = {"XDG_CACHE_HOME": cache, "BLIT_CACHE_DIR": cache}
    t.write("gh.log", "")
    art = runs + ";key:Return;luawait;frame;key:" + DOC_END + ";key:Up;key:Return;luawait;frame"
    out = lines(t, art + ";asked;tabsdump;lsptext;problemsdump;coveragedump", poem, env=env)
    got = " ;; ".join(out)
    t.check("an artefact: asked first", "Download the artefact reports (2 KB) of tests #12 from GitHub?" in got, True)
    check(t, "(gh told to download it into the cache)", re.sub(r"-D .*/ci/7001/reports$", "-D CACHE/ci/7001/reports", "\n".join(l for l in read(log).split("\n") if l.startswith("run download"))), "run download 7001 -n reports -D CACHE/ci/7001/reports")
    t.check("its tab", "CI artefact: reports" in got, True)
    text = [l for l in out if l.startswith("\U0001f4e6 reports")]
    check(t, "what it holds and what was read", re.sub(r" / /[^ ]*/ci/7001/reports / ", " / DIR / ", text[-1] if text else ""),
          "\U0001f4e6 reports  from tests #12 / DIR / 1 problem in the Problems tab; 2 tests (1 failed); coverage of 3 files of the project /  / \u2717 poem.loud: too loud /  /     lcov.info  \u00b7 coverage of 1 file /     lint.sarif  \u00b7 1 problem /     notes.txt /     sub/coverage.json  \u00b7 coverage of 1 file /     sub/coverage.xml  \u00b7 coverage of 1 file /     sub/data.json /     sub/junit.xml  \u00b7 2 tests, 1 failed")
    t.check("the SARIF's problem, in the file here", "poem.txt | >W 3:1 a quiet word" in got, True)
    t.check("the lcov's coverage, in the file here, and Cobertura's and coverage.py's", [x in got for x in ("poem.txt=67%", "other.txt=50%", "rhyme.py=100%")], [True] * 3)
    t.write("gh.log", "")
    got = " ;; ".join(lines(t, art + ";asked;tabsdump", poem, env=env))
    t.check("downloaded once: not asked again", "Download the artefact" in got or bool(read(log).count("run download")), False)
    got = " ;; ".join(lines(t, runs + ";key:Return;luawait;frame;key:" + DOC_END + ";key:Return;luawait;frame;asked", poem, env=env))
    t.check("an expired one: said, not asked", "has expired on GitHub" in got and "nothing asked" in got, True)


def test_gitlab(t):
    # GitLab, through a stand-in for glab: origin on a GitLab, so "Git: Pull
    # requests" lists the merge requests; one's comments (those on lines in
    # the quickfix list), its changes, approved (asked first). "Show the CI
    # runs" lists the pipelines; one's jobs by stage in a tab, Enter on the
    # failed one its log, read as a build's output, its runner's paths
    # (/builds/group/ada/) the repository's here; run again, asked first.
    setup(t)
    fresh(t)
    git(t, "ada", "remote", "set-url", "origin", "git@gitlab.example:group/ada.git")
    log = t.path("glab.log")
    t.env.update({"BLIT_GLAB": os.path.join(t.here, "fake-glab.sh"), "GLAB_LOG": log})
    t.write("glab.log", "")
    poem = t.path("ada/poem.txt")
    mrs = "frame;gitwait;command:Git: Pull requests;settle;frame"
    check(t, "the open merge requests", run(t, poem, mrs + ";finddump"), "pick [] 2 : >!7  Louder poem  \u00b7 bo, loud \u2192 main !5  Draft idea  \u00b7 cy, idea \u2192 main  \u00b7 draft")
    got = " ;; ".join(lines(t, mrs + ";key:Return;frame;key:Down;key:Down;key:Return;settle;frame;qfdump;tabsdump", poem))
    t.check("its comments on lines, in the quickfix list", "quickfix [!7: 2 comments on lines] 2 at 0 : poem.txt:2 poem.txt:2" in got, True)
    t.check("and all of them on a page", "!7 comments" in got, True)
    got = " ".join(lines(t, "frame;gitwait;command:Git: Issues;luawait;frame;command:Git: New issue\u2026;luawait;frame;finddump", poem))
    t.check("issues: said to be GitHub's only, nothing asked for a new one", (got.count("Issues in blit are GitHub's only: origin is on a GitLab server"), "title" in got), (2, False))
    got = run(t, poem, mrs + ";key:Return;frame;key:Down;key:Return;settle;frame;lsptext")
    check(t, "its changes in a tab", got, "diff --git a/poem.txt b/poem.txt / --- a/poem.txt / +++ b/poem.txt / @@ -1,3 +1,3 @@ /  one / -two / +TWO /  three section_start: is a word here /  four")
    # Checked out from here: the branch's working set back without asking, as
    # a pull request's is, and the files read again.
    git(t, "ada", "branch", "loud")
    lines(t, "frame;gitwait;git:switch:loud;gitwait;frame;open:%s;frame;git:switch:main;gitwait;frame" % t.path("ada/other.txt"), poem)
    out = lines(t, mrs + ";key:Return;frame;key:Return;settle;gitwait;frame;tabsdump", poem)
    t.check("checked out: its branch's working set back", ([l for l in out if l.startswith("blit: On loud")], out[-1]), (["blit: On loud (from main): its working set back, 1 file (1 opened)"], "poem.txt | other.txt"))
    git(t, "ada", "switch", "-q", "main")
    t.write("glab.log", "")
    check(t, "approved, asked first", run(t, poem, mrs + ";key:Return;frame;key:Down;key:Down;key:Down;key:Return;settle;asked"), "Approve !7 on GitLab?")
    # (What the status bar asks by itself may come between: left out.)
    told = lambda: [l for l in read(log).splitlines() if "source_branch=" not in l and "&per_page=1" not in l][-1]
    t.check("(glab approved it)", told(), "mr approve 7")
    runs = "frame;gitwait;command:CI: Show the runs;settle;frame"
    got = run(t, poem, runs + ";finddump")
    check(t, "the pipelines", re.sub(r", [0-9]+ [a-z]+ ago", "", got), "pick [] 2 : >\u2717 pipeline #901  \u00b7 main, push \u2713 pipeline #900  \u00b7 main, push")
    got = lines(t, runs + ";key:Return;settle;frame;gitlabdump;caretdump", poem)
    t.check("its jobs by stage, the cursor on the failed one", (got[-2] if len(got) > 1 else "", (got[-1] if got else "").startswith("*6:")), ("5001 lint | 5002 build | 5003 deploy", True))
    got = " ;; ".join(lines(t, runs + ";key:Return;settle;frame;key:Return;settle;frame;tabsdump;problemsdump", poem))
    t.check("Enter: the job's log, its error a problem in the file here", "GitLab log: pipeline #901 build" in got and "poem.txt | >E 2:1 the poem is too loud" in got, True)
    t.write("glab.log", "")
    check(t, "its failed jobs run again, asked first", run(t, poem, runs + ";key:Return;settle;frame;key:r;settle;asked"), "Run the failed jobs of pipeline #901 again?")
    t.check("(glab told to)", told(), "api -X POST projects/:id/pipelines/901/retry")
    pipe = "https://gitlab.example/group/ada/-/pipelines/901"
    t.check("its page in the browser: the command, and Enter on its address", lines(t, runs + ";key:Return;settle;frame;command:CI: Open the run in the browser;key:%s;key:Down;key:Return;frame" % DOC_START, poem)[-2:], ["blit: opens " + pipe] * 2)
    # The branch's state on the status bar: with no merge request of its own
    # (a fork's of the same name is not), its latest pipeline's; a click
    # opens that. On one with a merge request, that and its pipeline's.
    bar = "frame;gitwait;frame;settle;frame;settle;frame;"
    got = lines(t, bar + "statusdump;statusclick:CI;settle;frame;gitlabdump", poem)
    t.check("the status bar: the branch's pipeline", "CI \u2717" in " ".join(got[:-1]), True)
    t.check("a click opens it", got[-1] if got else "", "5001 lint | 5002 build | 5003 deploy")
    git(t, "ada", "switch", "-q", "-c", "quiet/1")
    t.check("the status bar: a merge request and its pipeline", "!7 \u25cf" in run(t, poem, bar + "statusdump"), True)
    git(t, "ada", "switch", "-q", "main")
    os.makedirs(t.path("glabbin"), exist_ok=True)
    os.symlink(os.path.join(t.here, "fake-glab.sh"), t.path("glabbin/glab"))
    t.env["BLIT_GLAB"] = t.path("glabbin/glab")
    t.check("in the network log, with the server asked", bool(re.search(r"GitLab \(glab mr\).*gitlab\.example", " ".join(lines(t, mrs + ";key:Escape;command:Show the network log;frame;lsptext", poem)))), True)


def test_issues(t):
    # Issues, through the stand-in for gh: listed; one's tab (what it is,
    # its labels, who it is for, its description and conversation); a
    # comment, closed, opened again and a new one, each asked first, as gh
    # was told.
    setup(t)
    fresh(t)
    log = t.path("gh.log")
    t.env.update({"BLIT_GH": os.path.join(t.here, "fake-gh.sh"), "GH_LOG": log})
    t.write("gh.log", "")
    poem = t.path("ada/poem.txt")
    issues = "frame;gitwait;command:Git: Issues;luawait;frame"
    tab = issues + ";key:Return;luawait;frame"

    def gh(prefix):
        return [l for l in read(log).split("\n") if l.startswith(prefix)]

    check(t, "the open issues", run(t, poem, issues + ";finddump"), "pick [] 3 : >#7  The poem is too quiet  \u00b7 cy  \u00b7 bug, poem  \u00b7 1 comment #5  Rhymes  \u00b7 bo Closed issues\u2026")
    closed = "pick [] 2 : >#4  No title  \u00b7 cy #3  In prose  \u00b7 bo  \u00b7 not planned"
    check(t, "the closed ones, from the last row", run(t, poem, issues + ";key:Up;key:Return;luawait;frame;finddump"), closed)
    check(t, "the closed ones, by their command", run(t, poem, "frame;gitwait;command:Git: Closed issues\u2026;luawait;frame;finddump"), closed)
    number = "frame;gitwait;command:Git: Open an issue by number\u2026;frame;text:%s;key:Return;luawait;frame;tabsdump"
    t.write("gh.log", "")
    check(t, "one by its number", run(t, poem, number % "#7"), "poem.txt | Issue #7")
    t.check("(gh asked for it)", gh("issue view")[0].startswith("issue view 7 --json "), True)
    t.check("not a number: said, nothing asked for", ("Not an issue's number: seven)" in run(t, poem, number % "seven" + ";finddump"), len(gh("issue view"))), (True, 1))
    page = "https://github.com/o/r/issues/7"
    t.check("its page in the browser", lines(t, tab + ";command:Git: Open the issue in the browser;frame", poem)[-1:], ["blit: opens " + page])
    got = lines(t, tab + ";tabsdump;lsptext", poem)
    check(t, "one's tab", got[-2] if len(got) > 1 else "", "poem.txt | Issue #7")
    check(t, "what it says", got[-1] if got else "",
          "# #7 The poem is too quiet /  / cy \u00b7 open \u00b7 2026-11-30 \u00b7 bug \u00b7 for ada \u00b7 v1 / https://github.com/o/r/issues/7 /  / ## Description /  / Line two cannot be heard. /  / ## Conversation /  / ### bo \u00b7 2026-11-30 /  / Agreed.")
    t.write("gh.log", "")
    t.check("a comment, asked first", "Post this comment on issue #7 on GitHub?" in lines(t, tab + ";command:Git: Comment on the issue\u2026;text:Me too;key:Return;luawait;asked", poem), True)
    check(t, "(gh told)", "\n".join(gh("issue comment")), "issue comment 7 --body Me too")
    check(t, "closed as not planned, asked first", run(t, poem, tab + ";command:Git: Close the issue\u2026;frame;key:Down;key:Return;luawait;asked"), "Close issue #7 on GitHub (not planned)?")
    check(t, "(gh closed it)", "\n".join(gh("issue close")), "issue close 7 --reason not planned")
    check(t, "opened again, asked first", run(t, poem, tab + ";command:Git: Open the issue again;luawait;asked"), "Open issue #7 again on GitHub?")
    t.write("gh.log", "")
    # Two open, neither in front: the one opened last is meant, not the one with the highest number.
    two = tab + ";command:Git: Issues;luawait;frame;key:Down;key:Return;luawait;frame"
    got = lines(t, two + ";command:Go to the last tab;frame;command:Go to the next tab;frame;tabsdump;lsptext;command:Git: Comment on the issue\u2026;text:To you;key:Return;luawait;asked", poem)
    check(t, "both open", got[0] if got else "", "poem.txt | Issue #7 | Issue #5")
    t.check("the text in front of them", len(got) > 1 and not got[1].startswith("#"), True)
    t.check("of two open the last opened is the one a comment goes to", ("Post this comment on issue #5 on GitHub?" in got, gh("issue comment")), (True, ["issue comment 5 --body To you"]))
    t.write("gh.log", "")
    got = run(t, poem, "frame;gitwait;command:Git: New issue\u2026;frame;text:Louder;key:Return;frame;text:Much louder;key:Return;luawait;asked")
    check(t, "a new one, asked first", got, "Make an issue on GitHub: \u201cLouder\u201d?")
    check(t, "(gh made it)", "\n".join(gh("issue create")), "issue create --title Louder --body Much louder")


def test_gh_for_a_repository_on_another_machine(t):
    # A repository on another machine (tests/fake-ssh.sh stands in for ssh):
    # gh runs here, pointed at it by -R (its origin's GitHub name), gh api's
    # {owner}/{repo} spelt out; one whose origin is not GitHub's: said.
    setup(t)
    fresh(t)
    log = t.path("gh.log")
    t.write("gh.log", "")
    plainsh = t.write("plainsh", '#!/bin/sh\nshift\nexec /bin/sh -c "$@"\n', 0o755)
    os.makedirs(t.path("there"))
    env = {"SHELL": plainsh, "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there"), "BLIT_GH": os.path.join(t.here, "fake-gh.sh"), "GH_LOG": log}
    there = "ssh://box" + t.path("ada/poem.txt")
    out = [l for l in t.once("remotewait;frame;gitwait;command:Git: Issues;luawait;frame", there, env=env) if l.startswith("blit: ")]
    check(t, "an origin that is not GitHub's: said", out[-1] if out else "", "blit: The repository on box has no origin on GitHub, which gh needs")
    git(t, "ada", "remote", "set-url", "origin", "git@github.com:o/r.git")
    t.once("remotewait;frame;gitwait;command:Git: Issues;luawait;frame;command:CI: Show the runs;luawait;frame", there, env=env)
    # (The status bar's pull request and checks, asked as well: "pr view -R
    # o/r", when it comes; left out here, as it may come first or not yet.)
    got = [l for l in read(log).split("\n") if l and not l.startswith("pr view ")]
    check(t, "gh pointed at it with -R", " ;; ".join(got[:2]), "issue list -R o/r --limit 50 --search sort:updated-desc --json number,title,author,labels,comments,updatedAt ;; run list -R o/r --branch main --limit 30 --json databaseId,number,status,conclusion,workflowName,displayTitle,headBranch,event,createdAt")


def test_git_not_installed_there(t):
    # git not installed on the machine the folder is on (tests/fake-ssh.sh
    # stands in for ssh, and the login shell there keeps the PATH it is
    # given): the Git tab says so, not that it is no repository (nor offers to
    # make it one), and so does what needs a repository.
    setup(t)
    fresh(t)
    plainsh = t.write("plainsh", '#!/bin/sh\nshift\nexec /bin/sh -c "$@"\n', 0o755)
    os.makedirs(t.path("there"))
    env = {"SHELL": plainsh, "PATH": path_without(t, "git"), "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")}
    out = [l for l in t.once("remotewait;frame;gitwait;gitdump;command:Git: The file's history;frame", "ssh://box" + t.path("ada/poem.txt"), env=env) if not l.startswith("blit: git:")]
    check(t, "git not installed there: said, naming that machine", joined(out[-2:]), "no repository: git is not installed on box/blit: git is not installed on box/")


def test_what_git_said_in_full(t):
    # A git command that failed: why, whole, on the note's rows (not cut to
    # what fits one); where git said more, Enter on it shows all of it.
    setup(t)
    subprocess.run(["rm", "-rf", t.path("lone")])
    git(t, None, "init", "-q", "-b", "main", t.path("lone"))
    git(t, "lone", "config", "user.name", "ada")
    git(t, "lone", "config", "user.email", "ada@example.invalid")
    git(t, "lone", "config", "commit.gpgsign", "false")
    t.write("lone/a.txt", "a\n")
    git(t, "lone", "add", "-A")
    git(t, "lone", "commit", "-q", "-m", "Start")
    out = lines(t, "frame;gitwait;key:cmd+alt+B;git:pull;gitnote;toastdump", t.path("lone/a.txt"))
    note = [l for l in out if l.startswith("Pull: ") and " | " in l]
    check(t, "Pull with nothing to pull from: the reason whole, on the rows it takes, and all of it a key away", " ".join(note[0].split(" | ")) if note else "",
          "Pull: There is no tracking information for the current branch. Enter: all git said")
    t.check("(Enter: all of it, in a message)", "git branch --set-upstream-to=<remote>/<branch> main" in "\n".join(out[out.index(note[0]) + 1:]) if note else False, True)


HOOK = """#!/bin/sh
# Trims trailing spaces (as pre-commit's trailing-whitespace hook does): the
# commit stopped where it changed a file.
if grep -q ' $' poem.txt; then
    sed 's/ *$//' poem.txt > poem.tmp && mv poem.tmp poem.txt
    echo "trim trailing whitespace.................................................Failed"
    echo "- hook id: trailing-whitespace"
    echo "- exit code: 1"
    echo "- files were modified by this hook"
    echo
    echo "Fixing poem.txt"
    exit 1
fi
echo "trim trailing whitespace.................................................Passed"
"""


def test_a_commit_its_hook_stopped(t):
    # A commit its pre-commit hook stopped: what the hook said, in a tab,
    # the files the commit was of kept; "Re-stage the hook's fixes and
    # commit again" stages what the hook changed and commits, with the
    # same message.
    setup(t)
    fresh(t)
    t.write("ada/.git/hooks/pre-commit", HOOK, 0o755)
    poem = t.write("ada/poem.txt", "one  \nTWO\n")
    git(t, "ada", "add", "poem.txt")
    out = lines(t, "frame;gitwait;key:ctrl+shift+G;frame;text:Trim;key:cmd+Return;gitwait;pytools:hook;command:Git: Re-stage the hook's fixes and commit again;gitwait;gitwait", poem)
    hook = [l for l in out if l.startswith("files:")]
    t.check("the hook's tab, and the files kept", hook[0] if hook else "", "files: poem.txt | The commit's pre-commit hook stopped it. Fix what it says (a formatter's changes are made already), then \"Git: Re-stage the hook's fixes and commit again\" (\\ g k). |  | trim trailing whitespace.................................................Failed | - hook id: trailing-whitespace | - exit code: 1 | - files were modified by this hook |  | Fixing poem.txt")
    t.check("committed again, with the hook's fix and the message", (git(t, "ada", "log", "-1", "--format=%s").strip(), git(t, "ada", "show", "HEAD:poem.txt")), ("Trim", "one\nTWO\n"))


def subjects(t, who, n=5):
    return " / ".join(git(t, who, "log", "-%d" % n, "--format=%s").split("\n")[:-1])


def test_undo_and_the_reflog(t):
    # Undo the last git action: a commit taken back (its changes left
    # staged); a checkout of another branch, back to the one before. The
    # reflog: its entries listed, and the branch moved back to one.
    setup(t)
    fresh(t)
    poem = t.path("ada/poem.txt")
    t.write("ada/poem.txt", POEM.replace("two", "TWO"))
    git(t, "ada", "commit", "-q", "-am", "Louder")
    run(t, poem, "frame;gitwait;command:Git: Undo the last git action;gitwait;gitwait")
    t.check("a commit undone: gone, its change staged", (subjects(t, "ada"), git(t, "ada", "diff", "--cached", "--name-only").strip()), ("Start", "poem.txt"))
    git(t, "ada", "commit", "-q", "-m", "Louder again")
    git(t, "ada", "checkout", "-q", "-b", "side")
    run(t, poem, "frame;gitwait;command:Git: Undo the last git action;gitwait;gitwait")
    t.check("a checkout undone: the branch before", git(t, "ada", "branch", "--show-current").strip(), "main")
    got = run(t, poem, "frame;gitwait;command:Git: Where HEAD has been (reflog)…;gitwait;findwait;finddump")
    t.check("the reflog listed, newest first: the checkout undone", "checkout: moving from side to main" in got.split(" : ", 1)[-1].split(">", 1)[-1].split("  ·")[0], True)
    run(t, poem, "frame;gitwait;command:Git: Where HEAD has been (reflog)…;gitwait;findwait;key:Down;key:Down;key:Down;key:Return;findwait;text:keep;key:Return;gitwait;gitwait")
    t.check("the branch moved back to an entry (reset --keep)", subjects(t, "ada"), "Start")


def test_fixup_and_autosquash(t):
    # A fixup commit of what is staged for the commit chosen; then the
    # fixups folded into their commits.
    setup(t)
    fresh(t)
    poem = t.path("ada/poem.txt")
    t.write("ada/poem.txt", POEM.replace("two", "TWO"))
    git(t, "ada", "commit", "-q", "-am", "Two")
    t.write("ada/poem.txt", POEM.replace("two", "TWO").replace("four", "FOUR"))
    git(t, "ada", "commit", "-q", "-am", "Four")
    t.write("ada/poem.txt", POEM.replace("two", "TWO!").replace("four", "FOUR"))
    git(t, "ada", "add", "poem.txt")
    run(t, poem, "frame;gitwait;command:Git: Fix up a commit with what is staged…;findwait;key:Down;key:Return;gitwait;gitwait")
    t.check("a fixup commit for the one chosen", subjects(t, "ada"), "fixup! Two / Four / Two / Start")
    run(t, poem, "frame;gitwait;command:Git: Squash the fixups into their commits (autosquash);gitwait;gitwait")
    t.check("folded in", (subjects(t, "ada"), git(t, "ada", "show", "HEAD~1:poem.txt").split("\n")[1]), ("Four / Two / Start", "TWO!"))


ABSORB = "command:Git: Absorb staged fixes into their commits…"
VERSIONS = "command:Git: Compare two versions of the branch, commit by commit…"
UNDO = "command:Git: Undo the last git action"


def tab_lines(out, *hide):
    """A dumped tab's lines from the fourth on, each hash named by HIDE's (hash, name) pairs."""
    text = "|".join(out.split("|")[3:])
    for h, name in hide:
        text = text.replace(h, name)
    return text


def feature_branch(t):
    """ada on "side", pushed: three commits, one of them another's lines changed again."""
    fresh(t)
    git(t, "ada", "switch", "-q", "-c", "side")
    t.write("ada/poem.txt", POEM.replace("two", "TWO"))
    git(t, "ada", "commit", "-q", "-am", "Two")
    t.write("ada/poem.txt", POEM.replace("two", "TWO") + "six\n")
    git(t, "ada", "commit", "-q", "-am", "Six")
    git(t, "ada", "mv", "other.txt", "kept.txt")
    t.write("ada/more.txt", "more\n")
    git(t, "ada", "add", "-A")
    git(t, "ada", "commit", "-q", "-m", "Files", "--author", "Cy <cy@example.invalid>", "--date", "2001-02-03T04:05:06+0700")


def test_absorb(t):
    # Staged changes go into the commits that wrote their lines, after a
    # preview; one of older lines and a new file stay staged; the files are
    # not touched; one undo puts the branch back, everything staged again.
    setup(t)
    feature_branch(t)
    git(t, "ada", "push", "-q", "origin", "side~1:refs/heads/side")
    poem = t.path("ada/poem.txt")
    t.write("ada/poem.txt", "one\nTWO!\nthree\nFOUR\nfive\nsix!\n")
    t.write("ada/more.txt", "more!\n")
    t.write("ada/new.txt", "new\n")
    git(t, "ada", "add", "-A")
    t.write("ada/kept.txt", "not staged\n")
    named = [(short(t, "ada", r), n) for r, n in (("side~2", "A"), ("side~1", "B"), ("side", "C"))]
    before, staged = git(t, "ada", "rev-parse", "side"), git(t, "ada", "diff", "--cached")
    out = run(t, poem, "frame;gitwait;" + ABSORB + ";gitwait;absorbdump")
    t.check("each change under its commit, the unclear ones apart, and why", tab_lines(out, *named),
            "C  Files|  more.txt:1|    -more|    +more!||"
            "B  Six  · pushed to origin/side already|  poem.txt:6|     FOUR|     five|    -six|    +six!||"
            "A  Two  · pushed to origin/side already|  poem.txt:2|     one|    -two|    +TWO!|     three|     FOUR||".replace("-two", "-TWO") +
            "Stays staged|  new.txt  · a new file|  poem.txt:4  · its lines are older than the branch's own commits|     TWO!|     three|    -four|    +FOUR|     five|     six!")
    t.check("nothing is changed by looking", git(t, "ada", "rev-parse", "side"), before)
    out = lines(t, "frame;gitwait;" + ABSORB + ";gitwait;key:A;asked;gitwait;gitwait;absorbdump", poem)
    t.check("pushed commits: asked first", [out[-3], out[-1]],
            ["Commits already pushed to origin/side are written again. Pushing the branch then needs a force push. Go on?", "no absorb tab"])

    def show(rev, path):
        return git(t, "ada", "show", "%s:%s" % (rev, path)).replace("\n", "/")

    t.check("each in its commit", [show(r, "poem.txt") for r in ("side~3", "side~2", "side~1", "side")] + [show("side", "more.txt")],
            ["one/two/three/four/five/", "one/TWO!/three/four/five/", "one/TWO!/three/four/five/six!/", "one/TWO!/three/four/five/six!/", "more!/"])
    t.check("the commits as they were otherwise", (subjects(t, "ada"), git(t, "ada", "log", "-1", "--format=%an %ae %ad %cn", "--date=iso").strip(), git(t, "ada", "diff", "--name-status", "-M", "side~1", "side").split()),
            ("Files / Six / Two / Start", "Cy cy@example.invalid 2001-02-03 04:05:06 +0700 ada", ["R100", "other.txt", "kept.txt", "A", "more.txt"]))
    t.check("the unclear ones still staged, the files as they were",
            (git(t, "ada", "status", "--porcelain").split("\n")[:-1], read(poem), read(t.path("ada/kept.txt"))),
            ([" M kept.txt", "A  new.txt", "M  poem.txt"], "one\nTWO!\nthree\nFOUR\nfive\nsix!\n", "not staged\n"))
    t.check("no ref left, nothing broken", (git(t, "ada", "for-each-ref", "refs/blit"), git(t, "ada", "fsck", "--no-dangling", "--no-reflogs")), ("", ""))
    after = git(t, "ada", "rev-parse", "side")
    run(t, poem, "frame;gitwait;" + UNDO + ";gitwait;gitwait")
    t.check("one undo: the branch where it was, all of it staged", (git(t, "ada", "rev-parse", "side"), git(t, "ada", "diff", "--cached")), (before, staged))
    run(t, poem, "frame;gitwait;" + UNDO + ";gitwait;gitwait")
    t.check("undone again: absorbed", (git(t, "ada", "rev-parse", "side"), git(t, "ada", "diff", "--cached", "--name-only").split()), (after, ["new.txt", "poem.txt"]))


def test_absorb_left_out_and_refused(t):
    # A change left out with x stays staged; a branch moved while the tab is
    # open is not written over; and what there is to say when there is nothing.
    setup(t)
    feature_branch(t)
    poem = t.path("ada/poem.txt")
    t.check("nothing staged", run(t, poem, "frame;gitwait;" + ABSORB + ";gitwait"), "blit: Nothing is staged to put into the branch's commits")
    t.write("ada/poem.txt", "one\nTWO!\nthree\nfour\nfive\nsix!\n")
    git(t, "ada", "add", "-A")
    head = git(t, "ada", "rev-parse", "side")
    # (The cursor starts on the first change, six's; x leaves it out, and the cursor goes with it.)
    out = run(t, poem, "frame;gitwait;" + ABSORB + ";gitwait;key:X;absorbdump")
    t.check("left out: with those that stay", ("1 staged change goes into 1 commit, 1 stays staged" in out, "Stays staged|  poem.txt:6  · left out|" in out), (True, True))
    run(t, poem, "frame;gitwait;" + ABSORB + ";gitwait;key:X;key:A;gitwait;gitwait")
    t.check("the other alone goes in", (git(t, "ada", "show", "side~2:poem.txt").split("\n")[1], git(t, "ada", "show", "side:poem.txt").split("\n")[5], git(t, "ada", "show", ":poem.txt").split("\n")[5]), ("TWO!", "six", "six!"))
    git(t, "ada", "reset", "-q", "--soft", head.strip())
    t.write("ada/more.txt", "more!\n")
    git(t, "ada", "add", "-A")
    out = run(t, poem, "frame;gitwait;" + ABSORB + ";gitwait;git:unstage:more.txt;key:A;gitwait;gitwait;absorbdump")
    t.check("one unstaged meanwhile: nothing written, the tab read again", (git(t, "ada", "rev-parse", "side"), "2 staged changes go into 2 commits" in out, "more.txt" in out), (head, True, False))
    git(t, "ada", "stash", "-q")
    git(t, "ada", "switch", "-q", "main")
    t.write("ada/poem.txt", "ONE\n")
    git(t, "ada", "commit", "-q", "-am", "x")
    git(t, "ada", "push", "-q")
    t.write("ada/poem.txt", "one\n")
    git(t, "ada", "add", "-A")
    t.check("a branch with no commits of its own", run(t, poem, "frame;gitwait;" + ABSORB + ";gitwait"),
            "blit: The branch has no commits of its own to put them into: the last one is a merge, or on the server's branches already")


def test_absorb_signs(t):
    # With commit.gpgsign the commits written again are signed, as a rebase
    # would sign them (a stand-in for gpg here), and are otherwise the same.
    setup(t)
    feature_branch(t)
    t.write("bin/gpg", '#!/bin/sh\ncat >/dev/null\necho "[GNUPG:] SIG_CREATED " >&2\nprintf -- "-----BEGIN PGP SIGNATURE-----\\n\\nx\\n-----END PGP SIGNATURE-----\\n"\n', 0o755)
    for k, v in (("gpg.program", t.path("bin/gpg")), ("user.signingkey", "k"), ("commit.gpgsign", "true")):
        git(t, "ada", "config", k, v)
    poem = t.path("ada/poem.txt")
    t.write("ada/poem.txt", read(poem).replace("six", "six!"))
    git(t, "ada", "add", "-A")
    run(t, poem, "frame;gitwait;" + ABSORB + ";gitwait;key:A;gitwait;gitwait")
    signed = ["gpgsig" in git(t, "ada", "cat-file", "commit", r) for r in ("side~2", "side~1", "side")]
    t.check("those written again signed, the one before as it was", signed, [False, True, True])
    t.check("who wrote them, and when, kept", (git(t, "ada", "log", "-1", "--format=%an %ae %ad %s", "--date=iso").strip(), git(t, "ada", "show", "side~1:poem.txt").split("\n")[5]),
            ("Cy cy@example.invalid 2001-02-03 04:05:06 +0700 Files", "six!"))


def test_two_versions_compared(t):
    # A branch rebased, a commit of it changed, one dropped and one made,
    # against its version on the server: git range-diff's pairs, without the
    # commits the rebase brought along; one's difference closed; an earlier
    # version from the reflog; and two typed.
    setup(t)
    feature_branch(t)
    git(t, "ada", "push", "-q", "-u", "origin", "side")
    t.write("bo/bo.txt", "bo\n")
    git(t, "bo", "add", "-A")
    git(t, "bo", "commit", "-q", "-m", "Bo's")
    git(t, "bo", "push", "-q")
    old = {n: short(t, "ada", r) for r, n in (("side~2", "a"), ("side~1", "b"), ("side", "c"))}
    git(t, "ada", "fetch", "-q")
    git(t, "ada", "reset", "-q", "--hard", "origin/main")
    git(t, "ada", "cherry-pick", old["a"])
    t.write("ada/poem.txt", POEM.replace("two", "TWO") + "six!\n")
    git(t, "ada", "commit", "-q", "-am", "Six")
    t.write("ada/last.txt", "last\n")
    git(t, "ada", "add", "-A")
    git(t, "ada", "commit", "-q", "-m", "Last")
    names = [(h, n) for n, h in old.items()] + [(short(t, "ada", r), n) for r, n in (("side~2", "A"), ("side~1", "B"), ("side", "C"))]
    poem = t.path("ada/poem.txt")
    pick = "frame;gitwait;" + VERSIONS + ";gitwait;findwait;"
    out = run(t, poem, pick + "key:Return;gitwait;rangedump")
    head = out.split("|")
    t.check("the version on the server is offered first, and main's own commits are left out", (head[0].split(" (")[0], head[0].split("since it left ")[1], head[1]),
            ("origin/side", "origin/main", "4 commits: 1 changed, 1 new, 1 gone, 1 the same"))
    got = tab_lines(out, *names)
    t.check("the commits paired", [l[:2] + " ".join(l[2:].split()) for l in got.split("|") if l[:2] in ("= ", "! ", "- ", "+ ")],
            ["= 1 a 1 A Two", "! 2 b 2 B Six", "- 3 c - - Files", "+ - - 3 C Last"])
    t.check("and how the changed one differs", ("|    -+six|" in got, "|    ++six!|" in got), (True, True))
    out = run(t, poem, pick + "key:Return;gitwait;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Return;rangedump")
    t.check("closed with Enter", ("+six" in out, "Six  … " in out), (False, True))
    out = run(t, poem, pick + "text:after cherry;key:Return;gitwait;rangedump")
    t.check("a version of the reflog's", out.split("|")[1], "3 commits: 2 new, 1 the same")
    out = run(t, poem, pick + "text:%s..%s;key:Return;gitwait;rangedump" % (old["b"], old["c"]))
    t.check("two typed", out.split("|")[1], "3 commits: 1 new, 2 the same")
    t.check("one that is not there", run(t, poem, pick + "text:nowhere;key:Return;gitwait"), "blit: No commit is called nowhere")


def test_patches_out_and_in(t):
    # Commits saved as patches (format-patch), and the mailbox applied in
    # another copy as commits (am), their authors kept; a plain diff applied
    # to the files.
    setup(t)
    fresh(t)
    poem = t.path("ada/poem.txt")
    t.write("ada/poem.txt", POEM.replace("two", "TWO"))
    git(t, "ada", "commit", "-q", "-am", "Two")
    t.write("ada/poem.txt", POEM.replace("two", "TWO").replace("four", "FOUR"))
    git(t, "ada", "commit", "-q", "-am", "Four")
    out = t.path("out")
    run(t, poem, "frame;gitwait;command:Git: Save commits as patches…;findwait;key:Down;key:Return;findwait;key:cmd+a;text:%s;key:Return;gitwait;gitwait" % out)
    names = sorted(os.listdir(out)) if os.path.isdir(out) else []
    t.check("a patch a commit", names, ["0001-Two.patch", "0002-Four.patch"])
    t.write("mbox", "".join(read(os.path.join(out, n)) for n in names))
    run(t, t.path("bo/poem.txt"), "frame;gitwait;command:Git: Apply a patch or a mailbox…;findwait;key:cmd+a;text:%s;key:Return;gitwait;gitwait" % t.path("mbox"))
    t.check("the mailbox applied as commits, by their author", (subjects(t, "bo"), git(t, "bo", "log", "-1", "--format=%an").strip()), ("Four / Two / Start", "ada"))
    t.write("plain.diff", git(t, "ada", "diff", "HEAD~2", "HEAD"))
    git(t, "bo", "reset", "-q", "--hard", "HEAD~2")
    kept = {"BLIT_STATE_DB": t.path("state/state.db")}  # (blit's state kept, as a real run keeps it)
    run(t, t.path("bo/poem.txt"), "frame;gitwait;command:Git: Apply a patch or a mailbox…;findwait;key:cmd+a;text:%s;key:Return;gitwait;gitwait" % t.path("plain.diff"), env=kept)
    t.check("a plain diff applied to the files, not committed", (subjects(t, "bo"), read(t.path("bo/poem.txt")).split("\n")[3]), ("Start", "FOUR"))
    # (One change to files, src/app/appfiletx.cpp: undone, after a restart too.)
    run(t, t.path("bo/poem.txt"), "frame;command:Undo the last change to files;frame", env=kept)
    t.check("the plain diff undone", read(t.path("bo/poem.txt")), POEM)



def test_patches_sent_by_mail(t):
    # Saved patches sent by mail, through a stand-in for git send-email
    # (tests/fake-send-email.sh, in git's own place for it: nothing is ever
    # sent): who they would go to is looked at first, all of them shown, and
    # nothing goes without a yes.
    setup(t)
    fresh(t)
    real = git(t, None, "--exec-path").strip()
    os.makedirs(t.path("gitexec"))
    for name in os.listdir(real):
        if name != "git-send-email":
            os.symlink(os.path.join(real, name), t.path("gitexec/" + name))
    os.symlink(os.path.join(t.here, "fake-send-email.sh"), t.path("gitexec/git-send-email"))
    log = t.path("mail.log")
    t.env.update({"GIT_EXEC_PATH": t.path("gitexec"), "MAIL_LOG": log})
    git(t, "ada", "config", "sendemail.smtpserver", "/bin/false")  # (were it git's own after all: a program that sends nothing)
    t.check("(the stand-in is what git runs)", (git(t, "ada", "send-email", "--dry-run", "--to=x", "f").count("Dry-OK"), read(log)), (1, "--dry-run --to=x f\n"))
    poem = t.path("ada/poem.txt")
    for word in ("Two", "Four"):
        t.write("ada/poem.txt", read(poem).replace(word.lower(), word.upper()))
        git(t, "ada", "commit", "-q", "-am", word)
    out = t.path("out")
    files = [os.path.join(out, n) for n in ("0001-Two.patch", "0002-Four.patch")]
    save = "frame;gitwait;command:Git: Save commits as patches\u2026;findwait;key:Down;key:Return;findwait;key:cmd+a;text:%s;key:Return;gitwait;gitwait;frame" % out
    to = ";text:list@example.invalid;key:Return;frame;text:cy@example.invalid;key:Return;gitwait;gitwait;frame"
    words = "--confirm=never --8bit-encoding=UTF-8 --to=list@example.invalid --cc=cy@example.invalid " + " ".join(files)
    asked = ["Send 2 mails?", "From: ada <ada@example.invalid>", "To: list@example.invalid", "Cc: cy@example.invalid, Rev One <rev@example.invalid>", "Bcc: hid@example.invalid",
             "Through: smtp.example.invalid", "0001-Two.patch", "0002-Four.patch"]
    t.write("mail.log", "")
    got = [l for l in lines(t, save + ";answer:no;toastclick;gitwait;frame" + to + ";asked", poem) if l]
    t.check("saved, then its button: everyone they go to shown first", got[-len(asked):], asked)
    t.check("a no: only looked at", read(log).splitlines(), [words.replace(" /", " --dry-run /", 1)])
    pick = "frame;gitwait;command:Git: Send patches by mail\u2026;findwait;key:cmd+a;text:%s/;findwait;key:Return;settle;gitwait;frame" % out
    t.write("mail.log", "")
    t.write("out/notes.txt", "not a patch\n")
    got = lines(t, pick + to + ";gitwait;frame", poem)
    t.check("a folder's, after a yes: sent", (got[-1:], read(log).splitlines()), (["blit: Sent 2 patches to list@example.invalid"], [words.replace(" /", " --dry-run /", 1), words]))
    t.write("mail.log.half", "")
    got = lines(t, pick + to + ";gitwait;frame", poem)
    t.check("the server gone after the first: said", "blit: Only 1 of 2 patches went: The server hung up" in got, True)
    git(t, "ada", "config", "sendemail.to", "team@example.invalid")
    t.check("whom git's settings send to, to start with", lines(t, pick + ";findprompt;finddump", poem)[-2:], ["Send 2 patches to", "input [team@example.invalid] 0 :"])
    os.makedirs(t.path("none"), exist_ok=True)
    got = run(t, poem, pick.replace(out, t.path("none")) + ";findfoot")
    t.check("a folder with none: said", 'No patches (*.patch) in none: "Git: Save commits as patches\u2026" makes them' in got or got, True)


def test_remotes(t):
    # A repository's remotes: a push with none asks for one and goes there;
    # another added (its name offered), then listed, its address copied and
    # changed, renamed and removed (asked first).
    setup(t)
    fresh(t)
    poem, server = t.path("ada/poem.txt"), t.path("server.git")
    git(t, "ada", "remote", "remove", "origin")
    git(t, "ada", "commit", "-q", "--allow-empty", "-m", "More")
    remotes = lambda: git(t, "ada", "remote", "-v").replace(t.dir, "DIR").splitlines()
    got = lines(t, "frame;gitwait;command:Git: Push;gitwait;frame;finddump;key:Return;frame;text:%s;key:Return;gitwait;gitwait;gitwait;frame" % server, poem)
    check(t, "a push with none: one asked for", got[0] if got else "", "input [origin] 0 :")
    t.check("added, and pushed to", (remotes(), git(t, None, "--git-dir=" + server, "log", "-1", "--format=%s", "main").strip()),
            (["origin\tDIR/server.git (fetch)", "origin\tDIR/server.git (push)"], "More"))
    add = "frame;gitwait;command:Git: Add a remote\u2026;gitwait;frame;"
    got = lines(t, add + "finddump;key:Return;frame;text:https://ada:s3cret@example.invalid/up.git;key:Return;gitwait;gitwait;frame", poem)
    t.check("a second one: upstream offered, no password shown", [fix(l) for l in got], ["input [upstream] 0 :", "blit: Added the remote upstream: https://example.invalid/up.git"])
    t.check("a name there already, and one git does not take: said", (lines(t, add + "key:cmd+a;text:origin;key:Return;frame;finddump", poem)[-1:], lines(t, add + "key:cmd+a;text:a b;key:Return;frame;finddump", poem)[-1:]),
            (['input [origin] (There is a remote origin already: "Git: Remotes\u2026" changes it) 0 :'], ["input [a b] (Not a name git takes for a remote: a b) 0 :"]))
    pick = "frame;gitwait;command:Git: Remotes\u2026;gitwait;frame;"
    check(t, "listed", run(t, poem, pick + "finddump").replace(t.dir, "DIR"), "pick [] 3 : >origin  DIR/server.git upstream  https://example.invalid/up.git Add a remote\u2026")
    up = pick + "key:Down;key:Return;frame;"
    t.check("one with a password in its address: not shown to change it", fix(run(t, poem, up + "key:Down;key:Down;key:Return;frame;finddump")), "input [] 0 :")
    lines(t, up + "key:Down;key:Down;key:Return;frame;text:%s;key:Return;gitwait;gitwait;frame" % server, poem)
    got = lines(t, up + "key:Return;gitwait;gitwait;frame", poem)
    t.check("its address changed, and fetched", (remotes()[2:3], "upstream/main" in git(t, "ada", "branch", "-r").split()), (["upstream\tDIR/server.git (fetch)"], True))
    lines(t, up + "key:Up;key:Up;key:Return;frame;key:cmd+a;text:fork;key:Return;gitwait;gitwait;frame", poem)
    t.check("renamed", [r.split("\t")[0] for r in remotes()], ["fork", "fork", "origin", "origin"])
    gone = pick + "key:Return;frame;key:Up;key:Return;gitwait;gitwait;frame;asked"
    got = lines(t, "answer:no;" + gone, poem)
    t.check("removed: asked first", (len(remotes()), [l.replace(t.dir, "DIR") for l in got if l.startswith("Remove")]), (4, ["Remove the remote fork (DIR/server.git)?"]))
    lines(t, gone, poem)
    t.check("removed", [r.split("\t")[0] for r in remotes()], ["origin", "origin"])


def test_a_session_of_two_repositories(t):
    # A folder added to the session (another repository beside the first):
    # the Git tab is the repository of the file in front, the first's or
    # the other's; a tab of no file's leaves it as it was.
    setup(t)
    fresh(t)
    git(t, None, "init", "-q", "-b", "trunk", t.path("hw"))
    for k, v in (("user.name", "hw"), ("user.email", "hw@example.invalid"), ("commit.gpgsign", "false")):
        git(t, "hw", "config", k, v)
    t.write("hw/top.sv", "module top; endmodule\n")
    git(t, "hw", "add", "-A")
    git(t, "hw", "commit", "-q", "-m", "Top")
    A, H = t.path("ada"), t.path("hw")
    out = lines(t, "workdir:%s;panel;lua:blit.run('Add a folder beside the project…');text:hw;key:Return;key:Return;treewait;frame;gitwait;gitdump;open:%s/top.sv;frame;gitwait;gitdump;open:%s/poem.txt;frame;gitwait;gitdump;key:ctrl+`;frame;gitwait;gitdump" % (A, H, A))
    dumps = [l.split(" | ")[0] + " | " + l.split(" | ")[2] for l in out if l.startswith(("main |", "trunk |"))]
    check(t, "the first's, the other's with its file in front, the first's again, and a terminal leaves it", " ;; ".join(dumps),
          'main | commits 1 "Start" ;; trunk | commits 1 "Top" ;; main | commits 1 "Start" ;; main | commits 1 "Start"')


FAKE_GIT_LFS = r"""#!/bin/sh
# git-lfs as a stand-in (git runs git-lfs for "git lfs ..."): pull writes
# the file's content where its pointer was; ls-files and locks answer as
# git-lfs 3 does; lock and unlock are logged.
echo "$*" >> "$LFS_LOG"
case $1 in
  pull)
    for a in "$@"; do case $a in --include=*) f=${a#--include=}; printf 'the real bytes\n' > "$f" ;; esac; done ;;
  ls-files)
    if grep -q '^version https://git-lfs' data/big.bin; then h=-; else h='*'; fi
    echo "4d7a214614ab2935c943f9e0ff69d22eadbb8f32b1258daaa5e2ca24d17e2393 $h data/big.bin"
    echo "9c2e3a7f1b0d5e6f8a9b0c1d2e3f4a5b6c7d8e9f0a1b2c3d4e5f6a7b8c9d0e1f * fw/image.hex" ;;
  locks)
    echo '[{"id":"3","path":"fw/image.hex","owner":{"name":"bo"},"locked_at":"2026-12-08T10:00:00Z"}]' ;;
  lock|unlock) echo "Locked $2" ;;
esac
"""


def test_git_lfs(t):
    # A Git LFS pointer opened (a picture's name, say): as text, said to be
    # one, with its size; fetched (git lfs pull --include, a stand-in for
    # git-lfs here): opened again as what it is now; the files LFS keeps
    # and the locks shown; the file in front locked.
    setup(t)
    fresh(t)
    ptr = "version https://git-lfs.github.com/spec/v1\noid sha256:4d7a214614ab2935c943f9e0ff69d22eadbb8f32b1258daaa5e2ca24d17e2393\nsize 4194304\n"
    t.write("ada/data/big.bin", ptr)
    t.write("bin/git-lfs", FAKE_GIT_LFS, 0o755)
    log = t.path("lfs.log")
    env = {"PATH": t.path("bin") + ":" + os.environ["PATH"], "LFS_LOG": log}
    got = lines(t, "workdir:%s;frame;open:%s;frame;settle;docdump:2" % (t.path("ada"), t.path("ada/data/big.bin")), env=env)
    t.check("a pointer opened: said, with its size", any("A Git LFS pointer: big.bin (4 MB) is not fetched" in l for l in got), True)
    got = lines(t, "workdir:%s;frame;settle;command:Fetch the Git LFS file;settle;frame;docdump:4" % t.path("ada"), t.path("ada/data/big.bin"), env=env)
    t.check("fetched: git lfs pull for it alone", read(log).strip().split("\n")[-1], "pull --include=data/big.bin")
    t.check("opened again as what it now is (a raw binary: the binary inspector)", any("Fetched big.bin" in l for l in got) and any("big.bin · binary · firmware image · 15 B in memory" in l for l in got), True)
    t.write("ada/data/big.bin", ptr)
    got = lines(t, "workdir:%s;frame;command:Show the Git LFS files and locks;settle;frame;vim:gg;docdump:30" % t.path("ada"), env=env)
    text = "\n".join(got)
    t.check("the files: one not fetched", "2 files kept by LFS, 1 of them not fetched" in text, True)
    t.check("the locks: who holds which", "fw/image.hex" in text and "bo" in text and "2026-12-08T10:00:00Z" in text, True)
    lines(t, "workdir:%s;frame;command:Lock the file (Git LFS);settle" % t.path("ada"), t.path("ada/other.txt"), env=env)
    t.check("the file in front locked", read(log).strip().split("\n")[-1], "lock other.txt")


def test_a_working_set_per_branch(t):
    # The files and places visited on a branch kept for it: switching back
    # brings them back (opened, the latest in front at its place), Go to
    # file lists them, and the tree narrows to them; kept from one run to
    # the next.
    setup(t)
    fresh(t)
    for i in range(12):
        t.write("bo/src/deep/c.txt" if i == 0 else "bo/notes/n%d.txt" % i, "".join("line %d\n" % k for k in range(1, 80)))
    git(t, "bo", "add", "-A")
    git(t, "bo", "commit", "-q", "-m", "More")
    git(t, "bo", "branch", "feature")
    poem = t.path("bo/poem.txt")
    c, other = t.path("bo/src/deep/c.txt"), t.path("bo/other.txt")
    out = lines(t, "frame;gitwait;git:switch:feature;frame;open:%s;vim:60G;frame;open:%s;frame;open:%s;vim:5G;frame;worksetdump;git:switch:main;frame;worksetdump" % (c, other, c), poem)
    t.check("on feature: two files, two places in c.txt", [l for l in out if l.startswith("workset feature")], ["workset feature: src/deep/c.txt@5,60 other.txt@1"])
    t.check("back on main: its own", [l for l in out if l.startswith("blit: On ")], ["blit: On feature (from main): nothing visited on it yet", "blit: On main (from feature): its working set back, 1 file"])
    t.check("main's: poem.txt", [l for l in out if l.startswith("workset main")], ["workset main: poem.txt@1"])
    out = lines(t, "frame;gitwait;git:switch:feature;frame;tabsdump;worksetdump;key:cmd+W;frame;key:cmd+P;finddump;key:Escape;command:Git: Narrow the tree to this branch's working set (on or off);treewait;panel;frame;treedump", poem)
    t.check("feature again, in a new run: its files opened", [l for l in out if l.startswith("blit: On ")], ["blit: On feature (from main): its working set back, 2 files (2 opened)"])
    t.check("the latest in front, at its place", [l for l in out if l.startswith("workset feature")], ["workset feature: src/deep/c.txt@5,60 other.txt@1"])
    t.check("all three open", [l for l in out if "|" in l and "poem.txt" in l], ["poem.txt | other.txt | c.txt"])
    found = [l for l in out if l.startswith("names")]
    t.check("c.txt closed, Go to file: it, in a section of the branch's files", re.sub(r"^.*?: ", "", found[-1]) if found else "", "Open: >poem.txt other.txt This branch: src/deep/c.txt")
    tree = [l for l in out if l.startswith("tree:")]
    t.check("the tree narrowed: their folders and them", re.sub(r"@\d+", "", tree[-1]) if tree else "", "tree: src/ src/deep/ src/deep/c.txt other.txt")
    # Narrowed, and to a branch nothing was visited on: every file, not none;
    # narrowed again back on the one that has a working set.
    git(t, "bo", "branch", "-f", "fresh", "feature")
    narrow = "command:Git: Narrow the tree to this branch's working set (on or off);treewait;frame"
    out = lines(t, "frame;gitwait;key:cmd+B;panel;%s;git:switch:fresh;gitwait;treewait;frame;treedump;git:switch:feature;gitwait;treewait;frame;treedump" % narrow, poem)
    tree = [re.sub(r"@\d+", "", l) for l in out if l.startswith("tree:")]
    t.check("a branch with none: every file, and said", (" notes/" in tree[0] if tree else out, any("nothing visited on it yet, so the tree shows every file" in l for l in out)), (True, True))
    t.check("back: narrowed again", " notes/" in tree[-1] if tree else out, False)


SYN_OLD = """#include <stdio.h>

static int square(int x) { return x * x; }

static int cube(int x) {
    return x * x * x;
}

/* Adds them up. */
static int sum(int a, int b) {
    return a + b;
}

static int gone(void) { return 0; }

int main(void) {
    printf("%d\\n", sum(square(2), cube(3)));
    return 0;
}
"""

SYN_NEW = """#include <stdio.h>

static int cube(int x) {
    return x * x * x;
}

static int square(int x)
{
    return x*x;
}

/* Adds the two of them up. */
static int sum(int a, int b) {
    return a + b;
}

static int twice(int x) { return 2 * x; }

int main(void) {
    printf("%d\\n", sum(square(2), twice(cube(3))));
    return 0;
}
"""


def test_a_diff_by_syntax(t):
    # The file against the last commit, definition by definition: one
    # reformatted, one moved, one whose comment alone changed, one changed
    # (its tokens counted, its lines shown), one added and one removed.
    t.grammar("c")
    setup(t)
    fresh(t)
    f = t.write("ada/calc.c", SYN_OLD)
    git(t, "ada", "add", "-A")
    git(t, "ada", "commit", "-q", "-m", "Calc")
    t.write("ada/calc.c", SYN_NEW)
    out = lines(t, "frame;gitwait;command:Git: Compare the file by its syntax with a commit…;key:Return;messagewait:by its syntax;mdwait;docdump:40", f)
    said = [l for l in out if l.startswith("blit: calc.c")]
    t.check("said", said, ["blit: calc.c: 5 definitions differ from HEAD, by its syntax"])
    rows = [l.strip() for l in out if l.strip().startswith("| `")]
    t.check("each, as it changed", rows, [
        "| `square` | moved from line 3, reformatted only | 7 |",
        "| `sum` | only its comments | 13 |",
        "| `twice` | added | 17 |",
        "| `main` | 3 of 31 tokens changed | 19 |",
        "| `gone` | removed | 14 |",
    ])
    t.check("the changed one's lines, white space aside", [l.strip() for l in out if l.strip().startswith(("+", "-")) and "printf" in l], ['-    printf("%d\\n", sum(square(2), cube(3)));', '+    printf("%d\\n", sum(square(2), twice(cube(3))));'])


def test_a_diff_by_syntax_of_verilog(t):
    # The same for SystemVerilog: its modules, one moved and reformatted, one changed.
    t.grammar("systemverilog")
    setup(t)
    fresh(t)
    f = t.write("ada/top.sv", "module a(input logic x, output logic y);\n  assign y = x;\nendmodule\n\nmodule b(input logic x, output logic y);\n  assign y = ~x;\nendmodule\n")
    git(t, "ada", "add", "-A")
    git(t, "ada", "commit", "-q", "-m", "Top")
    t.write("ada/top.sv", "module b(input logic x, output logic y);\n  assign y = x ^ 1'b1;\nendmodule\n\nmodule a(input  logic x,\n         output logic y);\n  assign y = x;\nendmodule\n")
    out = lines(t, "frame;gitwait;command:Git: Compare the file by its syntax with a commit…;key:Return;messagewait:by its syntax;mdwait;docdump:40", f)
    rows = [l.strip() for l in out if l.strip().startswith("| `")]
    t.check("a moved and reformatted, b changed", rows, ["| `b` | 3 of 20 tokens changed | 1 |", "| `a` | moved from line 1, reformatted only | 5 |"])


CALLS_OLD = {
    "srv/server.c": """#include "server.h"

int parse(const char *s)
{
    return s[0] - '0';
}

int handle(const char *req)
{
    return parse(req) + 1;
}

int other(int x)
{
    return x * 2;
}
""",
    "srv/main.c": """#include "server.h"

int main(void)
{
    return handle("4") + other(1);
}
""",
    "srv/server.h": "int parse(const char *s);\nint handle(const char *req);\nint other(int x);\n",
    "srv/tests/test_server.c": """#include "../server.h"

int test_parse(void)
{
    return parse("3") == 3;
}
""",
}


def test_a_review_in_call_order(t):
    # A branch's changes against main, in call order: handle and the parse
    # it calls, with parse's test after it, one part; other alone, another.
    # Each with its callers outside the change (the header's declarations
    # are none). One marked reviewed: kept, and shown so.
    t.grammar("c")
    setup(t)
    fresh(t)
    for rel, text in CALLS_OLD.items():
        t.write("ada/" + rel, text)
    git(t, "ada", "add", "-A")
    git(t, "ada", "commit", "-q", "-m", "Server")
    git(t, "ada", "checkout", "-q", "-b", "faster")
    t.write("ada/srv/server.c", CALLS_OLD["srv/server.c"].replace("return s[0] - '0';", "return s[0] - '0' + 0;").replace("parse(req) + 1", "parse(req) + 2").replace("x * 2", "x << 1"))
    t.write("ada/srv/tests/test_server.c", CALLS_OLD["srv/tests/test_server.c"].replace('parse("3") == 3', 'parse("7") == 7'))
    git(t, "ada", "commit", "-q", "-am", "Faster")
    f = t.path("ada/srv/main.c")
    out = lines(t, "frame;gitwait;command:Git: Review the changes in call order…;settle;gitwait;key:Return;messagewait:Review in call order;mdwait;docdump:40", f, size="1600x900")
    said = [l for l in out if l.startswith("blit: Review")]
    t.check("said", said, ["blit: Review in call order: 4 functions, 2 independent parts, 0 reviewed"])
    body = [re.sub(r"\]\([^)]*\)", "]", l.strip("| >").rstrip()) for l in out]
    t.check("the summary", [l for l in body if l.startswith("The changes since")], ["The changes since `main` (" + git(t, "ada", "rev-parse", "main").strip()[:7] + "): 4 functions changed in 2 files, 2 independent parts. 0 of 4 reviewed."])
    rows = [l for l in body if l.lstrip().startswith(("- ", "called", "no callers", "## Part"))]
    t.check("in call order, each with its reach", rows, [
        "## Part 1 of 2",
        "- \u2610 **handle** \u00b7 [srv/server.c:8] \u00b7 1 line changed",
        "called from outside the change: 1 place (srv/main.c:5)",
        "- \u2610 **parse** \u00b7 [srv/server.c:3] \u00b7 1 line changed",
        "no callers outside the change",
        "- \u2610 test **test\\_parse** \u00b7 [srv/tests/test\\_server.c:3] \u00b7 1 line changed",
        "## Part 2 of 2",
        "- \u2610 **other** \u00b7 [srv/server.c:13] \u00b7 1 line changed",
        "called from outside the change: 1 place (srv/main.c:5)",
    ])
    out = lines(t, "frame;gitwait;command:Git: Review the changes in call order…;settle;gitwait;key:Return;messagewait:Review in call order;mdwait;"
                "command:Git: Mark a function of the review as reviewed (on or off)…;text:parse;key:Return;messagewait:1 reviewed;mdwait;docdump:40", f, size="1600x900")
    body = [re.sub(r"\]\([^)]*\)", "]", l.strip("| >").rstrip()) for l in out]
    t.check("marked: kept, and shown", [l for l in body if " **parse**" in l or "reviewed." in l], [
        "The changes since `main` (" + git(t, "ada", "rev-parse", "main").strip()[:7] + "): 4 functions changed in 2 files, 2 independent parts. 1 of 4 reviewed.",
        "- \u2713 **parse** \u00b7 [srv/server.c:3] \u00b7 1 line changed",
    ])



def test_call_order_of_a_large_change(t):
    # A repository whose default branch is trunk: offered as what to compare
    # with. More functions changed than one git grep is asked about: the
    # callers of the last are found too, and a line that calls two of them,
    # found by two greps, is one place.
    t.grammar("c")
    setup(t)
    fresh(t)
    names = ["fn_%03d" % i for i in range(230)]
    old = "".join("int %s(int x) {\n    return x;\n}\n" % n for n in names)
    t.write("ada/many.c", old)
    t.write("ada/use.c", "int use(void) {\n    return fn_000(1) + fn_229(2);\n}\n")
    git(t, "ada", "add", "-A")
    git(t, "ada", "commit", "-q", "-m", "Many")
    git(t, "ada", "branch", "-m", "main", "trunk")
    git(t, "ada", "update-ref", "-d", "refs/remotes/origin/main")
    git(t, "ada", "checkout", "-q", "-b", "faster")
    t.write("ada/many.c", old.replace("return x;", "return x + 1;"))
    git(t, "ada", "commit", "-q", "-am", "Faster")
    f = t.path("ada/use.c")
    ask = "frame;gitwait;command:Git: Review the changes in call order…;settle;gitwait;"
    t.check("trunk offered", re.sub(r".*>(\S+).*", r"\1", lines(t, ask + "finddump", f)[-1]), "trunk")
    out = lines(t, ask + "key:Return;messagewait:Review in call order;mdwait;docdump:2000", f, size="1600x900")
    body = "\n".join(re.sub(r"\]\([^)]*\)", "]", l.strip("| >").rstrip()) for l in out)
    found = [re.search(r"\*\*%s\*\*[^\n]*\n([^\n]*)" % n.replace("_", r"\\_"), body) for n in ("fn_000", "fn_228", "fn_229")]
    t.check("the first's caller, none, and the last's", [m and m[1] for m in found],
            ["called from outside the change: 1 place (use.c:2)", "no callers outside the change", "called from outside the change: 1 place (use.c:2)"])


def test_call_order_with_gits_settings(t):
    # diff.noprefix and diff.mnemonicPrefix leave the review as it is; an
    # operator changed in it, whose name is no pattern git can read, takes
    # no other function's callers away, and its own are said to be unknown.
    t.grammar("cpp")
    setup(t)
    fresh(t)
    old = "struct Vec {\n    int at[4];\n    int operator[](int i) const {\n        return at[i];\n    }\n};\n\nint total(const Vec &v) {\n    return v[0];\n}\n"
    t.write("ada/vec.hpp", old)
    t.write("ada/main.cpp", '#include "vec.hpp"\nint main() {\n    Vec v{};\n    return total(v);\n}\n')
    git(t, "ada", "add", "-A")
    git(t, "ada", "commit", "-q", "-m", "Vec")
    git(t, "ada", "checkout", "-q", "-b", "wide")
    t.write("ada/vec.hpp", old.replace("return at[i];", "return at[i & 3];").replace("return v[0];", "return v[0] + v[1];"))
    git(t, "ada", "commit", "-q", "-am", "Wide")
    for setting in ("diff.noprefix", "diff.mnemonicPrefix"):
        git(t, "ada", "config", setting, "true")
        out = lines(t, "frame;gitwait;command:Git: Review the changes in call order…;settle;gitwait;key:Return;messagewait:Review in call order;mdwait;docdump:40", t.path("ada/main.cpp"), size="1600x900")
        body = [re.sub(r"\]\([^)]*\)", "]", l.strip("| >").rstrip()) for l in out]
        t.check("the review, with " + setting, [l for l in body if "caller" in l or l.startswith("called")],
                ["callers outside the change not known: an operator is used by its sign", "called from outside the change: 1 place (main.cpp:4)"])
        git(t, "ada", "config", "--unset", setting)


def test_a_secret_before_a_commit(t):
    # An AWS key staged (AWS's own example key, in its documentation):
    # "Scan the changes for secrets" puts it in Problems at its line, and a
    # commit from the Git tab asks first (here nobody is there to ask, so
    # what would have been asked is printed). git.secret_scan = false: not
    # asked.
    setup(t)
    fresh(t)
    t.write("ada/settings.py", "REGION = 'eu-west-1'\nAWS_ACCESS_KEY_ID = 'AKIAIOSFODNN7EXAMPLE'\n")
    git(t, "ada", "add", "settings.py")
    poem = t.path("ada/poem.txt")
    out = lines(t, "frame;gitwait;command:Git: Scan the changes for secrets;messagewait:possible secret;problemsdump", poem)
    t.check("the key in Problems at its line, cut short", out[-1].split("| file ")[-1].replace(t.dir, "~"),
            "~/ada/settings.py | >E 2 looks like a secret (aws-access-key-id): AKIA\u2026")
    out = lines(t, "frame;gitwait;key:cmd+alt+B;git:commit:Settings;asked;gitdump", poem)
    asked = "\n".join(out)
    t.check("the commit asked about it first", "yes" if "This commit has what looks like a secret" in asked and "settings.py" in asked else asked, "yes")
    git(t, "ada", "reset", "-q", "--soft", "HEAD~1")
    t.write("off.lua", INIT + "blit.opt.git.secret_scan = false\n")
    out = lines(t, "frame;gitwait;key:cmd+alt+B;git:commit:Settings;asked;gitdump", poem, init="off.lua")
    t.check("git.secret_scan = false: not asked", "yes" if "nothing asked" in "\n".join(out) else "\n".join(out), "yes")
    t.check("and committed", subjects(t, "ada"), "Settings / Start")
    # gitleaks (a stand-in: what its rules find is a line with "leak" in what
    # it is asked to look at) sees the same changes blit does: with nothing
    # staged, those that are not.
    t.write("bin/gitleaks", """#!/bin/sh
echo "$*" >>"$LEAKS_LOG"
staged=
for a in "$@"; do [ "$a" = --staged ] && staged=--cached; [ "$last" = -r ] && report=$a; last=$a; done
if git diff $staged | grep -q '^+.*leak'; then echo '[{"File":"poem.txt","StartLine":2,"RuleID":"a-leak","Secret":"leaked-words","Match":"leaked-words"}]'; else echo '[]'; fi >"$report"
""", 0o755)
    env = {"PATH": t.path("bin") + ":" + os.environ["PATH"], "LEAKS_LOG": t.path("leaks.log")}
    scan = "frame;gitwait;command:Git: Scan the changes for secrets;messagewait:ecret;problemsdump"
    t.write("ada/poem.txt", POEM.replace("two", "a leak"))
    for what in ("not staged", "staged"):
        t.write("leaks.log", "")
        got = "\n".join(lines(t, scan, poem, env=env))
        t.check("gitleaks, on what is " + what, ("(a-leak)" in got, "--staged" in read(t.path("leaks.log"))), (True, what == "staged"))
        git(t, "ada", "add", "poem.txt")
    # A commit is looked at by the same rules, gitleaks' too; and one on
    # another machine is scanned as here.
    asked = "\n".join(lines(t, "frame;gitwait;key:cmd+alt+B;git:commit:Leak;gitwait;asked", poem, env=env))
    t.check("a commit asks about what gitleaks finds", "looks like a secret: a-leak in poem.txt:2" in asked, True)
    git(t, "ada", "reset", "-q", "--soft", "HEAD~1")
    plainsh = t.write("plainsh", '#!/bin/sh\nshift\nexec /bin/sh -c "$@"\n', 0o755)
    os.makedirs(t.path("there"), exist_ok=True)
    env.update({"SHELL": plainsh, "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")})
    got = "\n".join(lines(t, "remotewait;" + scan, "ssh://box" + poem, env=env))
    t.check("scanned on another machine", ("(a-leak)" in got, "poem.txt" in got.split("(a-leak)")[0]), (True, True))


WORKFLOW = """on: push
jobs:
  build:
    name: Build it
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4
      - name: Say
        run: echo "${{ github.event.pull_request.title }}"
      - run: echo ${{ matrix.nope }}
  mac:
    runs-on: macos-latest
    needs: [biuld]
    steps:
      - run: echo hi
"""
# What actionlint 1.7 printed for WORKFLOW, in blit's format (run by hand).
ACTIONLINT = r"""#!/bin/sh
case "$*" in *"{{range"*) ;; *) echo "actionlint: not blit's format: $*" >&2; exit 3 ;; esac
cat <<'EOF2'
.github/workflows/ci.yml:9:24: error: "github.event.pull_request.title" is potentially untrusted. avoid using it directly in inline scripts. instead, pass it through an environment variable. see https://docs.github.com/en/actions/reference/security/secure-use#good-practices-for-mitigating-script-injection-attacks for more details [expression]
.github/workflows/ci.yml:10:23: error: property "nope" is not defined in object type {} [expression]
.github/workflows/ci.yml:11:3: error: job "mac" needs job "biuld" which does not exist in this workflow [job-needs]
EOF2
exit 1
"""


def test_workflows_checked_and_a_job_run_here(t):
    # actionlint's findings are Problems rows at their lines (here a
    # stand-in printing what actionlint printed for this workflow); act runs
    # the job chosen (a stand-in that writes down what it was asked), with
    # act's runner images when the user has no .actrc; a macOS job is
    # refused, as act runs Linux jobs only.
    setup(t)
    fresh(t)
    wf = t.write("ada/.github/workflows/ci.yml", WORKFLOW)
    # (BLIT_REAL_ACTIONLINT=PATH: the real one instead, which should print the same.)
    real = os.environ.get("BLIT_REAL_ACTIONLINT")
    t.write("bin/actionlint", '#!/bin/sh\nexec "%s" "$@"\n' % real if real else ACTIONLINT, 0o755)
    log = t.path("act.log")
    t.write("bin/act", '#!/bin/sh\necho "$*" > "%s"\necho "[CI/Build it] \\u2705  Success - Main Say"\n' % log, 0o755)
    env = {"PATH": t.path("bin") + ":" + os.environ["PATH"], "HOME": t.path("home")}
    os.makedirs(t.path("home"), exist_ok=True)
    out = lines(t, "frame;gitwait;command:CI: Check the workflows (actionlint);buildwait;scandump", wf, env=env)
    got = [l for l in out if l.startswith(("problems:", "E ", "blit:"))]
    want = ["blit: actionlint found problems in the workflows: see Problems", "problems: 3",
            'E .github/workflows/ci.yml:9:24 "github.event.pull_request.title" is potentially untrusted. avoid using it directly',
            'E .github/workflows/ci.yml:10:23 property "nope" is not defined in object type {} [expression]',
            'E .github/workflows/ci.yml:11:3 job "mac" needs job "biuld" which does not exist in this workflow [job-needs]']
    t.check("actionlint's findings, at their lines", "\n".join(l[:90] for l in got), "\n".join(l[:90] for l in want))
    out = lines(t, "frame;gitwait;key:%s;command:CI: Run a workflow's job here (act)…;finddump;text:mac;key:Return;messagewait:Linux jobs" % DOC_END, wf, env=env)
    t.check("the jobs, the one at the cursor first", [l for l in out if l.startswith("pick")][:1],
            ["pick [] 2 : >mac  \u00b7 .github/workflows/ci.yml  \u00b7 macos-latest (act runs Linux jobs only) build \u2014 Build it  \u00b7 .github/workflows/ci.yml  \u00b7 ubuntu-latest"])
    t.check("a macOS job: refused", [l for l in out if l.startswith("blit:")][-1:], ["blit: mac runs on macos-latest: act runs Linux jobs only, in Docker"])
    out = lines(t, "frame;gitwait;command:CI: Run a workflow's job here (act)…;text:build;key:Return;buildwait;messagewait:act:", wf, env=env)
    t.check("act ran it", [l for l in out if l.startswith("blit: act")][-1:], ["blit: act: build passed"])
    t.check("with the job and act's images", read(log).strip(),
            "-W .github/workflows/ci.yml -j build -P ubuntu-latest=catthehacker/ubuntu:act-latest -P ubuntu-24.04=catthehacker/ubuntu:act-24.04 -P ubuntu-22.04=catthehacker/ubuntu:act-22.04")
    t.write("home/.actrc", "-P ubuntu-latest=node:20-bookworm\n")
    lines(t, "frame;gitwait;command:CI: Run a workflow's job here (act)…;text:build;key:Return;buildwait;messagewait:act:", wf, env=env)
    t.check("an .actrc of the user's: its images", read(log).strip(), "-W .github/workflows/ci.yml -j build")


def lines_marked(got):
    """The marks beside the lines gitdump names ("lines 2~ 5+3"), alone."""
    m = re.search(r"\| lines([^|]*)", got)
    return m.group(1).strip() if m else "?"


def test_line_ends_and_filters(t):
    # The committed text a file is compared with is the one the working
    # tree has (git's filters): a file git checks out with CRLF line ends
    # (.gitattributes eol=crlf), and one a filter turns into other text (as
    # Git LFS turns its pointer into the file), show no changes when there
    # are none, the one line that changed when one does, and Revert puts
    # back the line as the file has it, CRLF and all.
    setup(t)
    fresh(t)
    t.write("ada/.gitattributes", "crlf.txt text eol=crlf\nfake.txt filter=fake\n")
    # (A stand-in for LFS: what is committed is upper case, what is checked out lower.)
    git(t, "ada", "config", "filter.fake.clean", "tr a-z A-Z")
    git(t, "ada", "config", "filter.fake.smudge", "tr A-Z a-z")
    t.write("ada/crlf.txt", POEM)
    t.write("ada/fake.txt", POEM)
    git(t, "ada", "add", "-A")
    git(t, "ada", "commit", "-q", "-m", "Filtered")
    for f in ("crlf.txt", "fake.txt"):
        os.remove(t.path("ada/" + f))
    git(t, "ada", "checkout", "--", "crlf.txt", "fake.txt")
    crlf, fake = t.path("ada/crlf.txt"), t.path("ada/fake.txt")
    t.check("(git checks them out as the working tree has them)", (open(crlf, "rb").read(), git(t, "ada", "show", "HEAD:fake.txt")),
            (POEM.replace("\n", "\r\n").encode(), POEM.upper()))
    t.check("(and says nothing has changed)", git(t, "ada", "status", "--porcelain"), "")
    check(t, "CRLF: no line marked as changed", lines_marked(run(t, crlf, "frame;gitwait;gitdump")), "")
    check(t, "a filter's: none either", lines_marked(run(t, fake, "frame;gitwait;gitdump")), "")
    with open(crlf, "wb") as f:
        f.write(POEM.replace("two", "TWO").replace("\n", "\r\n").encode())
    t.write("ada/fake.txt", POEM.replace("four", "FOUR"))
    check(t, "CRLF: the one line changed", lines_marked(run(t, crlf, "frame;gitwait;gitdump")), "2~")
    check(t, "a filter's: the one line changed", lines_marked(run(t, fake, "frame;gitwait;gitdump")), "4~")
    run(t, crlf, "frame;gitwait;key:alt+F5;command:Git: Revert the change at the cursor;gitwait;key:cmd+S;frame;gitwait")
    t.check("Revert puts back the line with the file's own line end", open(crlf, "rb").read(), POEM.replace("\n", "\r\n").encode())


def test_a_file_in_a_submodule(t):
    # A file in a submodule is compared with the submodule's own commit,
    # blamed in it, and its lines staged there: not taken for a file the
    # repository around it does not know.
    setup(t)
    fresh(t)
    git(t, None, "init", "-q", "-b", "main", t.path("lib"))
    t.write("lib/lib.txt", POEM)
    git(t, "lib", "add", "-A")
    git(t, "lib", "-c", "user.name=libby", "-c", "user.email=l@example.invalid", "commit", "-q", "-m", "Lib poem")
    git(t, "ada", "config", "protocol.file.allow", "always")
    git(t, "ada", "-c", "protocol.file.allow=always", "submodule", "-q", "add", t.path("lib"), "lib")
    git(t, "ada", "commit", "-q", "-m", "Lib")
    sub = t.path("ada/lib/lib.txt")

    def in_ada(script):  # (the folder worked in is the repository around it: its Git tab is ada's)
        out = lines(t, "folder:%s;open:%s;frame;gitwait;" % (t.path("ada"), sub) + script)
        return out[-1] if out else ""

    got = in_ada("key:cmd+alt+B;gitwait;gitdump")
    t.check("(the Git tab is the repository around it)", 'commits 2 "Lib"' in got, True)
    check(t, "unchanged: no line marked, and blamed on the submodule's commit", got.split("| lines", 1)[-1].strip(), "| blame libby: Lib poem")
    t.write("ada/lib/lib.txt", POEM.replace("three", "THREE"))
    check(t, "changed: the line marked", lines_marked(in_ada("gitdump")), "3~")
    in_ada("key:alt+F5;command:Git: Stage the change at the cursor;gitwait;gitwait")
    t.check("its change staged in the submodule", git(t, "ada/lib", "diff", "--cached", "--name-only").strip(), "lib.txt")


def test_undo_after_a_pull_that_rebased(t):
    # With pull.rebase, a pull rebases the commits here onto the server's:
    # Undo puts the branch back where it was before the pull, not on the
    # commit the rebase's last step left it at (which would change nothing).
    setup(t)
    fresh(t)
    t.write("bo/other.txt", "theirs\n")
    git(t, "bo", "commit", "-q", "-am", "Theirs")
    git(t, "bo", "push", "-q")
    t.write("ada/poem.txt", POEM.replace("one", "ONE"))
    git(t, "ada", "commit", "-q", "-am", "Mine")
    before = git(t, "ada", "rev-parse", "HEAD").strip()
    git(t, "ada", "config", "pull.rebase", "true")
    poem = t.path("ada/poem.txt")
    run(t, poem, "frame;gitwait;git:pull;gitwait;gitwait")
    t.check("(the pull rebased Mine onto Theirs)", subjects(t, "ada", 3), "Mine / Theirs / Start")
    run(t, poem, "frame;gitwait;command:Git: Undo the last git action;gitwait;gitwait")
    t.check("Undo: back where the branch was before the pull", git(t, "ada", "rev-parse", "HEAD").strip(), before)
    run(t, poem, "frame;gitwait;command:Git: Undo the last git action;gitwait;gitwait")
    t.check("and undone again (a reset is undone too): the pull's result back", subjects(t, "ada", 3), "Mine / Theirs / Start")


def test_force_push_after_an_amend(t):
    # After an amend of a commit already pushed, Push is turned down: a
    # force push with a lease is offered, and replaces the server's branch.
    setup(t)
    fresh(t)
    t.write("ada/poem.txt", POEM.replace("one", "ONE"))
    git(t, "ada", "commit", "-q", "-am", "Loud")
    git(t, "ada", "push", "-q")
    git(t, "ada", "commit", "-q", "--amend", "-m", "Louder")
    poem = t.path("ada/poem.txt")
    out = lines(t, "frame;gitwait;git:push;gitwait;finddump;key:Return;gitwait;gitwait", poem)
    t.check("the push turned down, and a force push offered first", any("Force push (with lease)" in l for l in out if l.startswith("pick")), True)
    t.check("the force push replaced the server's branch", git(t, "server.git", "log", "-1", "--format=%s", "main").strip(), "Louder")


def test_push_to_the_only_remote(t):
    # A branch that follows nothing is pushed to the repository's only
    # remote, whatever it is called (not to an "origin" that is not there).
    setup(t)
    fresh(t)
    git(t, "ada", "remote", "rename", "origin", "upstream")
    git(t, "ada", "switch", "-q", "-c", "topic")
    poem = t.path("ada/poem.txt")
    run(t, poem, "frame;gitwait;git:push;gitwait;gitwait")
    t.check("pushed to upstream, and followed from then on",
            (git(t, "server.git", "branch", "--list", "topic").strip(), git(t, "ada", "rev-parse", "--abbrev-ref", "@{u}").strip()), ("topic", "upstream/topic"))


def test_ignore_escapes_the_name(t):
    # Ignore writes the one file's name, its wildcards escaped: a[1].txt
    # leaves out a[1].txt and not a1.txt.
    setup(t)
    fresh(t)
    t.write("ada/a[1].txt", "x\n")
    t.write("ada/a1.txt", "y\n")
    poem = t.path("ada/poem.txt")
    run(t, poem, "frame;gitwait;git:ignore:a[1].txt;gitwait;gitwait")
    t.check("the line, escaped", read(t.path("ada/.gitignore")), "/a\\[1\\].txt\n")
    t.check("and git leaves out that file alone", git(t, "ada", "status", "--porcelain", "--untracked-files=all").split(), ["??", ".gitignore", "??", "a1.txt"])


def test_the_configuration_committed_and_pushed(t):
    # blit's configuration kept in a repository (dotfiles), reached by a
    # symlink to the file or to its folder: how many of its files are not
    # committed, how far ahead and behind; nothing outside a repository, and
    # nothing said of an upstream there is none of. Nothing is fetched.
    setup(t)
    fresh(t)
    t.write("ada/blit/init.lua", INIT)
    os.makedirs(t.path("home/.config"))
    os.symlink(t.path("ada/blit"), t.path("home/.config/blit"))
    os.makedirs(t.path("home/single"))
    os.symlink(t.path("ada/blit/init.lua"), t.path("home/single/init.lua"))
    t.write("plain/init.lua", INIT)
    t.write("plain/a.txt", "x\n")
    folder, single = {"BLIT_INIT": t.path("home/.config/blit/init.lua")}, {"BLIT_INIT": t.path("home/single/init.lua")}

    def word(script="", env=folder):
        return run(t, t.path("plain/a.txt"), "frame;%sconfigsync" % script, env=env)

    t.check("not in a repository: nothing", word(env={"BLIT_INIT": t.path("plain/init.lua")}), "no config repository")
    t.check("in one's folder, none of it committed: nothing", word(), "no config repository")
    git(t, "ada", "add", "blit")
    git(t, "ada", "commit", "-q", "-m", "blit's")
    t.check("a commit to push", word(), "config: ↑1")
    git(t, "ada", "push", "-q")
    t.check("in sync, through the folder's link", word(), "config: in sync")
    t.check("and the file's", word(env=single), "config: in sync")
    # Another file of the repository's is not the configuration's.
    t.write("ada/other.txt", "changed\n")
    t.check("the rest of the dotfiles not counted", word(), "config: in sync")
    t.write("ada/blit/plugin.lua", "-- new\n")
    t.write("ada/blit/init.lua", INIT + "-- more\n")
    t.check("two not committed", word(), "config: 2 changed")
    t.check("the setting off", word(env={"BLIT_INIT": t.write("ada/blit/off.lua", INIT + "blit.opt.git.config_status = false\n")}), "no config repository")
    os.remove(t.path("ada/blit/off.lua"))
    # Bo pushes: not known here until it is fetched, and blit does not.
    t.write("bo/more.txt", "bo\n")
    git(t, "bo", "pull", "-q")
    git(t, "bo", "add", "more.txt")
    git(t, "bo", "commit", "-q", "-m", "Bo's")
    git(t, "bo", "push", "-q")
    t.check("not fetched by blit", word(), "config: 2 changed")
    git(t, "ada", "fetch", "-q")
    t.check("fetched: one to pull", word(), "config: 2 changed ↓1")
    # Committed elsewhere while blit is open: seen as it comes to the front.
    b = t.blit(t.path("plain/a.txt"), size="1400x700", env=folder)
    try:
        first = b.last("frame;configsync")
        git(t, "ada", "commit", "-qam", "Mine")
        t.check("looked at again at the front", (first, b.last("focus;configsync")), ("config: 2 changed ↓1", "config: 1 changed ↑1 ↓1"))
        bar = b.last("frame;statusdump")
        t.check("on the status bar", "config: 1 changed ↑1 ↓1" in bar, True)
        said = b.last("statusclick:config;messagewait:blit's configuration;toastdump")
        t.check("a click says it in full", said.replace(os.path.realpath(t.dir), "@"), "blit's configuration is in @/ada (main): 1 file is not committed, 1 commit to push to origin/main, 1 commit to pull (as last fetched)")
    finally:
        b.close()
    git(t, "ada", "checkout", "-q", "-b", "alone")
    t.check("no upstream: only what is not committed", word(), "config: 1 changed")
    git(t, "ada", "add", "blit")
    git(t, "ada", "commit", "-q", "-m", "All")
    t.check("and never called in sync", word(), "config: committed")


def test_a_merge_does_not_write_over_hand_edits(t):
    # A conflicted file settled by hand (no marker left), or changed after
    # its merge tab was opened: Cmd+S there asks before it writes over that,
    # and leaves the file as it is when told not to.
    setup(t)
    conflicted(t)
    poem = t.path("ada/poem.txt")
    hand = "one\nmine\nthree\nfour\nFIVE\n"
    t.write("ada/poem.txt", hand)
    start = "frame;gitwait;command:Git: Merge the file's conflicts;gitwait;key:t;"
    got = lines(t, start + "answer:no;key:cmd+s;gitwait;asked", poem)
    t.check("settled by hand: asked first", got[-1].split(":")[-1].strip() if got else "",
            "poem.txt was settled by hand before this merge was opened, and the merge does not have that. Write the merge over it?")
    t.check("told not to: as it was, and not staged", (read(poem), git(t, "ada", "ls-files", "-u") != ""), (hand, True))
    lines(t, start + "key:cmd+s;gitwait", poem)
    t.check("told to: the merge", read(poem), "one\nTWO\nthree\nfour\nFIVE\n")
    conflicted(t)
    theirs = 'lua:local f = io.open("%s", "w") f:write("one\\nlater\\n") f:close();' % poem
    got = lines(t, start + theirs + "answer:no;key:cmd+s;gitwait;asked", poem)
    t.check("changed since it was opened: asked first", got[-1] if got else "", "poem.txt has changed since this merge was opened, and the merge does not have that. Write the merge over it?")
    t.check("and kept", read(poem), "one\nlater\n")
    conflicted(t)
    t.check("saved twice: nothing to ask", lines(t, start + "key:x;key:cmd+s;gitwait;key:t;key:cmd+s;gitwait;asked", poem)[-1], "nothing asked")


def test_a_click_beside_an_old_text(t):
    # The box of a change's old text is open (where r puts the change back):
    # a click on another change's mark puts it away, and what the click's own
    # box offers is what is done.
    setup(t)
    long_and_code(t)
    lng = t.path("ada/long.txt")
    was = read(lng)
    old = "frame;gitwait;gutterclick:12;key:Down;key:Down;key:Return;frame;gitbefore;"
    out = lines(t, old + "gutterclick:2;frame;gitbefore;gitdump", lng)
    t.check("the old text's box, then only the offer's", (len(out) > 2, "offer stage, diff, old text, revert" in out[-1], out[-2]), (True, True, "no old text"))
    lines(t, old + "gutterclick:2;frame;offerclick:0;gitwait", lng)
    t.check("Stage clicked: staged, the file not touched", (read(lng) == was, "+TWO" in staged(t)), (True, True))


def test_names_git_reads_as_patterns(t):
    # A file whose name git would read as a pattern ("a[1].txt" matches
    # a1.txt): what is done to it is done to it alone.
    setup(t)
    fresh(t)
    odd, plain = "ada/a[1].txt", "ada/a1.txt"
    for f in (odd, plain):
        t.write(f, "one\ntwo\n")
    git(t, "ada", "add", "-A")
    git(t, "ada", "commit", "-q", "-m", "Both")
    for f in (odd, plain):
        t.write(f, "one\nTWO\n")

    def state():
        return sorted(git(t, "ada", "status", "--porcelain").splitlines())

    run(t, t.path(odd), "frame;gitwait;git:stage:a[1].txt;gitwait")
    t.check("staged: it alone", state(), [" M a1.txt", "M  a[1].txt"])
    git(t, "ada", "add", "a1.txt")
    run(t, t.path(odd), "frame;gitwait;git:unstage:a[1].txt;gitwait")
    t.check("unstaged: it alone", state(), [" M a[1].txt", "M  a1.txt"])
    git(t, "ada", "reset", "-q")
    run(t, t.path(odd), "frame;gitwait;git:discard:a[1].txt;gitwait")
    t.check("discarded: it alone", (read(t.path(odd)), read(t.path(plain))), ("one\ntwo\n", "one\nTWO\n"))
    t.write(odd, "one\nTWO\n")
    got = joined(lines(t, "frame;gitwait;git:diff:a[1].txt;gitwait;gitview", t.path(odd)))
    t.check("its changes: its own", ("1 hunk" in got, "a1.txt" in got), (True, False))


def test_every_commit_is_looked_at_for_secrets(t):
    # What the Git tab's Commit asks about (a secret in what is staged), an
    # amend, a fixup and an absorb ask too; and where the changes could not
    # be read to be looked at, that is asked instead of nothing.
    setup(t)
    fresh(t)
    poem = t.path("ada/poem.txt")
    t.write("ada/poem.txt", POEM.replace("two", "TWO"))
    git(t, "ada", "commit", "-q", "-am", "Two")
    t.write("ada/poem.txt", POEM.replace("two", "key = 'AKIAIOSFODNN7EXAMPLE'"))
    git(t, "ada", "add", "poem.txt")
    before = git(t, "ada", "rev-parse", "HEAD")
    asks = {
        "an amend": "git:amend",
        "a fixup": "command:Git: Fix up a commit with what is staged…;findwait;key:Down;key:Return",
        "an absorb": ABSORB + ";gitwait;key:A",
    }
    for what, do in asks.items():
        out = "\n".join(lines(t, "frame;gitwait;answer:no;%s;gitwait;asked" % do, poem))
        t.check(what + ": asked first", "yes" if "This commit has what looks like a secret" in out else out, "yes")
        t.check(what + ": told not to, not made", git(t, "ada", "rev-parse", "HEAD"), before)
    # (A git whose diff of what is staged, as it is read for this, fails.)
    real = subprocess.run(["sh", "-c", "command -v git"], stdout=subprocess.PIPE, text=True).stdout.strip()
    t.write("bin/git", '#!/bin/sh\ncase " $* " in *" diff "*" -U0 "*|*" -U0 "*" --cached "*) echo "fatal: the index is not to be read" >&2; exit 128 ;; esac\nexec %s "$@"\n' % real, 0o755)
    env = {"PATH": t.path("bin") + ":" + os.environ["PATH"]}
    out = "\n".join(lines(t, "frame;gitwait;key:cmd+alt+B;answer:no;git:commit:Unread;gitwait;asked;gitdump", poem, env=env))
    t.check("not read: said, and asked", "The changes could not be looked at for secrets: " in out and "Commit them anyway?" in out and "Not committed" in out, True)
    t.check("told not to: not made", git(t, "ada", "rev-parse", "HEAD"), before)


def test_large_patches_are_whole(t):
    # A diff and a mailbox of more than 4 MB: all of each is applied.
    setup(t)
    fresh(t)
    poem = t.path("bo/poem.txt")
    big = "".join("line %07d of a large file, long enough\n" % i for i in range(130000))
    t.write("ada/big.txt", big)
    git(t, "ada", "add", "-A")
    git(t, "ada", "commit", "-q", "-m", "Big")
    t.write("ada/last.txt", "the last\n")
    git(t, "ada", "add", "-A")
    git(t, "ada", "commit", "-q", "-m", "Last")
    apply = "frame;gitwait;command:Git: Apply a patch or a mailbox…;findwait;key:cmd+a;text:%s;key:Return;gitwait;gitwait"
    t.write("mbox", git(t, "ada", "format-patch", "--stdout", "HEAD~2"))
    run(t, poem, apply % t.path("mbox"))
    t.check("the mailbox's commits, every one", (subjects(t, "bo"), read(t.path("bo/big.txt")) == big), ("Last / Big / Start", True))
    git(t, "bo", "reset", "-q", "--hard", "HEAD~2")
    t.write("plain.diff", git(t, "ada", "diff", "HEAD~2", "HEAD"))
    kept = {"BLIT_STATE_DB": t.path("state/state.db")}
    got = run(t, poem, apply % t.path("plain.diff"), env=kept)
    t.check("the diff's files, every one", (got, read(t.path("bo/big.txt")) == big, os.path.exists(t.path("bo/last.txt"))), ("blit: Applied the patch: 2 files", True, True))
    run(t, poem, "frame;command:Undo the last change to files;frame", env=kept)
    t.check("undone, every one", git(t, "bo", "status", "--porcelain"), "")


def test_a_rebase_with_nothing_to_replay(t):
    # An interactive rebase onto where the branch is: said, naming it.
    setup(t)
    fresh(t)
    name = "origin/" + "a-branch-whose-name-is-long-enough-to-be-kept-on-the-heap"
    git(t, "ada", "push", "-q", "origin", "main:" + name.split("/", 1)[1])
    git(t, "ada", "fetch", "-q")
    got = lines(t, "frame;gitwait;command:Git: Rebase interactively onto…;key:ctrl+U;text:%s;key:Return;gitwait;docdump:0" % name, t.path("ada/poem.txt"))
    t.check("said", "Nothing to rebase onto " + name in joined(got), True)


def test_a_workflow_outside_the_repository(t):
    # A workflow in front that is in no repository, or another's: the jobs
    # listed are the repository's.
    setup(t)
    fresh(t)
    t.write("ada/.github/workflows/ci.yml", WORKFLOW)
    t.write("w.yml", WORKFLOW)
    far = t.write("a/.github/workflows/ci.yml", WORKFLOW.replace("mac:", "elsewhere:"))
    for f in (far, t.path("w.yml")):
        out = lines(t, "workdir:%s;frame;gitwait;command:CI: Run a workflow's job here (act)…;finddump" % t.path("ada"), f)
        picks = [l for l in out if l.startswith(("pick", "blit:"))]
        t.check("the repository's own jobs, or that there are none", "elsewhere" in "".join(picks) or not picks, False)


def test_a_pending_review_is_its_pull_requests(t):
    # A review's line comments wait for their own pull request: one on
    # another's line leaves them; each is sent alone. A line is the pull
    # request's own: where the file here has it elsewhere, it is found; one
    # the pull request does not have as it is here is not commented on.
    setup(t)
    fresh(t)
    log = t.path("gh.log")
    t.env.update({"BLIT_GH": os.path.join(t.here, "fake-gh.sh"), "GH_LOG": log})
    t.write("gh.log", "")
    pull(t, 12, POEM.replace("two", "TWO"))
    pull(t, 9, POEM.replace("four", "FOUR"))
    poem = t.path("ada/poem.txt")

    def tab(n):
        return "command:Git: Pull requests;luawait;frame;text:#%d;key:Return;frame;text:in a tab;findwait;key:Return;luawait;luawait;gitwait;frame;" % n

    def on(line, text):
        return "open:%s;key:%s;%scommand:Git: Add a line comment to the pending review…;text:%s;key:Return;gitwait;luawait;frame;" % (poem, DOC_START, "key:Down;" * (line - 1), text)

    send = "command:Git: Send the pending review…;frame;key:Return;text:Please;key:Return;luawait;asked;frame;"

    def posts():
        return [re.sub(r".*pulls/(\d+)/reviews.*?-f body=Please", r"#\1", l) for l in read(log).split("\n") if l.startswith("api -X POST")]

    out = lines(t, "frame;gitwait;" + tab(12) + on(1, "First") + on(3, "Third") + tab(9) + on(2, "Two of nine") + send + send, poem)
    asked = [l for l in out if l.startswith("Send a review")]
    t.check("each asked about, its own comments", asked, ["Send a review of #9 with 1 line comment on GitHub?", "Send a review of #12 with 2 line comments on GitHub?"])
    each = " -f comments[][path]=poem.txt -F comments[][line]=%d -f comments[][body]=%s"
    t.check("each sent whole", posts(), ["#9" + each % (2, "Two of nine"), "#12" + each % (1, "First") + each % (3, "Third")])
    t.write("gh.log", "")
    out = lines(t, "frame;gitwait;" + tab(12) + on(2, "Too loud") + send, poem)
    t.check("a line that is not the pull request's: said, not kept", [l for l in out if "poem.txt:2" in l or "pending" in l],
            ["blit: Not added: poem.txt:2 is not a line of #12 as it is here (check out #12 to comment on its lines)", "blit: No pending review"])
    t.write("ada/poem.txt", "zero\n" + POEM)
    lines(t, "frame;gitwait;" + tab(12) + on(4, "Third") + send, poem)
    t.check("a line further down here: the pull request's own line", posts(), ["#12" + each % (3, "Third")])


def pull(t, n, text):
    """A pull request's head on the server: `text` as the poem."""
    git(t, "bo", "switch", "-q", "-C", "pull-%d" % n, "origin/main")
    t.write("bo/poem.txt", text)
    git(t, "bo", "commit", "-q", "-am", "Pull %d" % n)
    git(t, "bo", "push", "-q", "-f", "origin", "HEAD:refs/pull/%d/head" % n)


def test_a_pull_request_on_another_machine_keeps_your_branch(t):
    # A pull request checked out in a repository on another machine: its
    # branch pr-N made, brought up to it later, and left as it is where it
    # has commits of its own.
    setup(t)
    fresh(t)
    t.write("gh.log", "")
    plainsh = t.write("plainsh", '#!/bin/sh\nshift\nexec /bin/sh -c "$@"\n', 0o755)
    os.makedirs(t.path("there"))
    env = {"SHELL": plainsh, "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there"), "BLIT_GH": os.path.join(t.here, "fake-gh.sh"), "GH_LOG": t.path("gh.log")}
    there = "ssh://box" + t.path("ada/poem.txt")
    # (origin named as GitHub's, and git told where it is.)
    git(t, "ada", "remote", "set-url", "origin", "https://github.com/o/r.git")
    git(t, "ada", "config", "url.%s.insteadOf" % t.path("server.git"), "https://github.com/o/r.git")
    pull(t, 12, POEM.replace("two", "TWO"))

    def check_out():
        out = lines(t, "remotewait;frame;gitwait;command:Git: Pull requests;luawait;frame;key:Return;frame;key:Return;gitwait;luawait;gitwait;luawait;gitwait;frame", there, env=env)
        return git(t, "ada", "branch", "--show-current").strip(), subjects(t, "ada"), [l for l in out if l.startswith("blit: ")][-1:]

    t.check("made", check_out()[:2], ("pr-12", "Pull 12 / Start"))
    git(t, "ada", "commit", "-q", "--allow-empty", "-m", "Mine")
    git(t, "ada", "switch", "-q", "main")
    pull(t, 12, POEM.replace("two", "TWO!"))
    t.check("with a commit of yours: kept, and said", check_out(),
            ("pr-12", "Mine / Pull 12 / Start", ["blit: pr-12 has commits of its own, or was rebased on the server: checked out as it was, not brought up to #12"]))


def slow_git(t, what, seconds, first=":"):
    """A git whose command with `what` in its words takes that long first, then writes "over" to slow.log (first: a shell command done as it begins): the environment for it."""
    real = subprocess.run(["sh", "-c", "command -v git"], stdout=subprocess.PIPE, text=True).stdout.strip()
    log = t.write("slow.log", "")
    t.write("bin/git", '#!/bin/sh\ncase " $* " in *"%s"*) %s; echo begun >>"%s"; sleep %d; echo over >>"%s" ;; esac\nexec %s "$@"\n' % (what, first, log, seconds, log, real), 0o755)
    return {"PATH": t.path("bin") + ":" + os.environ["PATH"]}


def test_a_stage_outlives_its_tab(t):
    # A change staged while a fetch has git's hands full, its tab closed (or
    # its file read again) before the fetch is done: staged all the same.
    setup(t)
    fresh(t)
    long_committed(t)
    lng = t.path("ada/long.txt")
    begin = "frame;gitwait;gutterclick:12;gitnow:fetch;filewait:%s|begun;key:Return;" % t.path("slow.log")
    for what, do in (("its tab closed", "key:cmd+W"), ("its file read again", "reload")):
        changed(t)
        git(t, "ada", "reset", "-q")
        env = slow_git(t, " fetch ", 2, ":" if do == "key:cmd+W" else "echo zero | cat - '%s' >'%s.new' && mv '%s.new' '%s'" % (lng, lng, lng, lng))
        lines(t, "open:%s;frame;" % lng + begin + do + ";frame;gitwait", t.path("ada/poem.txt"), env=env)
        t.check(what + ": the change is staged", staged(t), "@@ -8,6 +8,9 @@ seven +A +B +C ")


def test_a_fetch_for_a_pull_request_is_cancelled(t):
    # The fetch a line comment asks for has the lane of actions: Cancel ends
    # it, and a commit does not wait for the server.
    setup(t)
    fresh(t)
    t.env.update({"BLIT_GH": os.path.join(t.here, "fake-gh.sh"), "GH_LOG": t.path("gh.log")})
    pull(t, 12, POEM.replace("two", "TWO"))
    env = slow_git(t, "+refs/pull/12/head", 15)
    poem = t.path("ada/poem.txt")
    tab = "command:Git: Pull requests;luawait;frame;text:#12;key:Return;frame;text:in a tab;findwait;key:Return;luawait;luawait;gitwait;frame;"
    out = lines(t, "frame;gitwait;" + tab + "open:%s;key:ctrl+Home;command:Git: Add a line comment to the pending review…;filewait:%s|begun;key:Escape;gitnow:cancel;gitwait;git:commit:After;gitdump" % (poem, t.path("slow.log")), poem, env=env)
    t.check("ended before the server answered", read(t.path("slow.log")), "begun\n")
    t.check("nothing left running", "note" in out[-1], True)


def test_offered_again_the_way_that_does_it(t):
    # A branch not merged, deleted: git turns it down, and it is offered
    # anyway. A rebase with changes in its way: offered with them stashed.
    setup(t)
    fresh(t)
    poem = t.path("ada/poem.txt")
    git(t, "ada", "switch", "-q", "-c", "side")
    t.write("ada/side.txt", "side\n")
    git(t, "ada", "add", "-A")
    git(t, "ada", "commit", "-q", "-m", "On the side")
    git(t, "ada", "switch", "-q", "main")
    delete = "frame;gitwait;git:delete:side;frame;finddump;"
    out = lines(t, delete + "key:Down;key:Return;gitwait", poem)
    check(t, "not merged: offered anyway", out[-1], "pick [] 2 : >Delete it anyway: no branch here has its commits then Leave it")
    t.check("left", "side" in git(t, "ada", "branch"), True)
    got = run(t, poem, delete + "key:Return;gitwait;gitdump")
    t.check("deleted anyway", ("side" in git(t, "ada", "branch"), "note Delete branch: Deleted branch side" in got), (False, True))
    git(t, "ada", "switch", "-q", "-c", "work")
    t.write("ada/work.txt", "work\n")
    git(t, "ada", "add", "-A")
    git(t, "ada", "commit", "-q", "-m", "Work")
    git(t, "ada", "switch", "-q", "main")
    t.write("ada/main.txt", "main\n")
    git(t, "ada", "add", "-A")
    git(t, "ada", "commit", "-q", "-m", "Main")
    git(t, "ada", "switch", "-q", "work")
    before = short(t, "ada", "HEAD")
    for what, add in (("not staged", []), ("staged", ["add", "poem.txt"])):
        t.write("ada/poem.txt", POEM.replace("two", "TWO"))
        if add:
            git(t, "ada", *add)
        out = lines(t, "frame;gitwait;git:rebase:main;frame;finddump;key:Return;gitwait;gitdump", poem)
        picks = [l for l in out if l.startswith("pick")]
        check(t, "changes %s in a rebase's way: offered with them stashed" % what, picks[-1] if picks else "", "pick [] 2 : >Stash them, rebase, then put them back Leave it")
        t.check("rebased, the changes back", (subjects(t, "ada"), read(poem)), ("Work / Main / Start", POEM.replace("two", "TWO")))
        git(t, "ada", "reset", "-q", "--hard", before)


def test_a_menu_of_a_row_that_moved(t):
    # A row's menu, and git reporting before one of it is chosen: it is done
    # to that row where it is now, and to nothing where it has gone.
    setup(t)
    fresh(t)
    for b in ("aside", "beside", "side"):
        git(t, "ada", "branch", b)
    poem = t.path("ada/poem.txt")

    def change():
        t.write("ada/poem.txt", POEM + "six\n")
        t.write("ada/other.txt", "keep\nmore\n")

    change()
    menu = "frame;command:Show Git;gitwait;frame;frame;git:menu:%s;frame;finddump;gitnow:stash;gitwait;key:Return;gitwait;gitdump"
    out = lines(t, menu % "beside", poem, size="1400x900")
    t.check("the branch the menu is of, first of all to switch to", any("Switch to beside" in l for l in out), True)
    t.check("switched to, with the rows moved up", git(t, "ada", "branch", "--show-current").strip(), "beside")
    git(t, "ada", "switch", "-q", "main")
    change()
    out = lines(t, menu % "other.txt", poem, size="1400x900")
    t.check("a file no longer changed: said, nothing done", "note Not done: the repository changed while the menu was open" in out[-1], True)


def test_all_the_changes_staged_on_another_machine(t):
    # "All changes" of a repository on another machine, its title with the
    # machine's name after it: a hunk of it is staged as one here is.
    setup(t)
    fresh(t)
    plainsh = t.write("plainsh", '#!/bin/sh\nshift\nexec /bin/sh -c "$@"\n', 0o755)
    os.makedirs(t.path("there"))
    env = {"SHELL": plainsh, "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")}
    t.write("ada/poem.txt", POEM.replace("two", "TWO"))
    lines(t, "remotewait;frame;gitwait;command:Git: Show all the changes;gitwait;key:];command:Git: Stage the change at the cursor;gitwait;gitwait;frame", "ssh://box" + t.path("ada/poem.txt"), env=env)
    t.check("staged", git(t, "ada", "diff", "--cached", "--name-only").strip(), "poem.txt")


def test_a_search_of_the_history_cut_short(t):
    # More commits with the words in their message than are listed at first,
    # and none by an author of that name: there are more to ask for.
    setup(t)
    fresh(t)
    stream = "".join("commit refs/heads/main\ncommitter cy <cy@example.invalid> %d +0000\ndata 8\nTidy %03d%s" % (4000000000 + i, i, "\nfrom refs/heads/main^0\n" if i == 0 else "\n") for i in range(120))
    subprocess.run(["git", "-C", t.path("ada"), "fast-import", "--quiet"], input=stream, env=t.env, text=True, check=True)
    git(t, "ada", "reset", "-q", "--hard")
    find = "frame;gitwait;git:find:tidy;%sgitdump"
    poem = t.path("ada/poem.txt")
    t.check("a hundred, and more", 'commits 100 found "tidy" and more' in run(t, poem, find % ""), True)
    t.check("the rest", 'commits 120 found "tidy" "' in run(t, poem, find % "git:morehistory;"), True)


def said(out):
    """Without git's own words and blit's messages: the dumps alone."""
    return [l for l in out if not l.startswith(("hint: ", "Could not apply", "blit: "))]


def commits_on_line_two(t):
    """On main, two commits on the same line; on `work`, from the first commit, one on that line and one on another."""
    fresh(t)
    git(t, "ada", "switch", "-q", "-c", "work")
    t.write("ada/poem.txt", POEM.replace("two", "2"))
    git(t, "ada", "commit", "-qam", "Clashes")
    t.write("ada/other.txt", "keep\nmore\n")
    git(t, "ada", "commit", "-qam", "Fits")
    git(t, "ada", "switch", "-q", "main")
    t.write("ada/poem.txt", POEM.replace("two", "TWO"))
    git(t, "ada", "commit", "-qam", "Main two")
    git(t, "ada", "switch", "-q", "work")


def test_a_stopped_commit_is_skipped(t):
    # A rebase that stops at a commit goes on without it (asked first); so
    # does a cherry-pick. One told to stop after a commit has none to skip.
    setup(t)
    commits_on_line_two(t)
    poem = t.path("ada/poem.txt")
    out = said(lines(t, "frame;gitwait;git:rebase:main;gitwait;gitfield;answer:no;git:skipcommit;asked;gitwait;gitdump;answer:yes;git:skipcommit;gitwait;gitdump", poem))
    t.check("its message in the field", out[0].endswith(": Clashes^"), True)
    t.check("asked, with the commit's subject", out[1], 'Skip "Clashes"? The rebase goes on without it, and what was done to settle its conflicts is lost.')
    t.check("no: still stopped", out[2].startswith("(no branch) rebasing | conflicts U:poem.txt"), True)
    t.check("yes: the rest is rebased", (subjects(t, "ada"), read(poem), "note Skip commit" in out[-1]), ("Fits / Main two / Start", POEM.replace("two", "TWO"), True))
    git(t, "ada", "rebase", "-i", "HEAD~1", env={"GIT_SEQUENCE_EDITOR": "sed -i.bak s/^pick/edit/"})
    out = said(lines(t, "frame;gitwait;git:skipcommit;gitwait;gitdump", poem))
    t.check("stopped after a commit: none to skip", (out[-1].startswith("(no branch) rebasing"), "note Nothing has stopped at a commit to skip" in out[-1]), (True, True))
    git(t, "ada", "rebase", "--abort")
    commits_on_line_two(t)
    git(t, "ada", "switch", "-q", "main")
    out = said(lines(t, "frame;gitwait;git:pick:work~1;gitwait;gitdump;git:skipcommit;asked;gitwait;gitdump", poem))
    t.check("a cherry-pick stopped", "cherry-picking" in out[0], True)
    t.check("and skipped", (out[1].startswith('Skip "Clashes"? The cherry-pick goes on'), "cherry-picking" in out[-1], subjects(t, "ada")), (True, False, "Main two / Start"))


def test_a_commit_is_reverted(t):
    # A commit taken back by a new one: by its key, its menu and the command.
    # One that conflicts is given up, or settled and continued; a merge is
    # offered with the side to keep.
    setup(t)
    fresh(t)
    poem = t.path("ada/poem.txt")
    t.write("ada/other.txt", "keep\nmore\n")
    git(t, "ada", "commit", "-qam", "More")
    more = short(t, "ada", "HEAD")
    t.write("ada/poem.txt", POEM.replace("two", "TWO"))
    git(t, "ada", "commit", "-qam", "Two")
    before = git(t, "ada", "rev-parse", "HEAD").strip()
    menu = "frame;command:Show Git;gitwait;frame;frame;git:menu:%s;frame;finddump" % more
    out = said(lines(t, menu, poem, size="1400x1400"))
    t.check("in a commit's menu", ("Revert it" in out[-1], "Copy its hash" in out[-1]), (True, True))
    lines(t, menu + ";text:Revert;key:Return;gitwait", poem, size="1400x1400")
    t.check("chosen there", (subjects(t, "ada"), read(t.path("ada/other.txt"))), ('Revert "More" / Two / More / Start', "keep\n"))
    git(t, "ada", "reset", "-q", "--hard", before)
    lines(t, "frame;gitwait;command:Git: Revert a commit…;frame;text:More;key:Return;gitwait", poem)
    t.check("by the command, found by its words", subjects(t, "ada"), 'Revert "More" / Two / More / Start')
    git(t, "ada", "reset", "-q", "--hard", before)
    lines(t, "frame;gitwait;command:Git: Revert a commit…;frame;text:HEAD~1;key:Return;gitwait", poem)
    t.check("or a revision typed", subjects(t, "ada"), 'Revert "More" / Two / More / Start')
    git(t, "ada", "reset", "-q", "--hard", before)
    t.write("ada/poem.txt", POEM.replace("two", "2"))
    git(t, "ada", "commit", "-qam", "Two again")
    out = said(lines(t, "frame;gitwait;git:revert:HEAD~1;gitwait;gitdump;command:Git: Abort the merge, rebase or cherry-pick;gitwait;gitdump", poem))
    t.check("one that conflicts: said", out[0].startswith("main +3 reverting | conflicts U:poem.txt"), True)
    t.check("and given up", (out[-1].startswith("main +3 | branches"), read(poem)), (True, POEM.replace("two", "2")))
    lines(t, "frame;gitwait;git:revert:HEAD~1;gitwait;command:Git: Merge the file's conflicts;gitwait;key:shift+T;key:cmd+s;gitwait;git:continue;gitwait", poem)
    t.check("or settled, and continued", (subjects(t, "ada"), read(poem)), ('Revert "Two" / Two again / Two / More / Start', POEM))
    git(t, "ada", "switch", "-q", "-c", "side", before)
    t.write("ada/side.txt", "side\n")
    git(t, "ada", "add", "side.txt")
    git(t, "ada", "commit", "-qm", "Side")
    git(t, "ada", "switch", "-q", "main")
    git(t, "ada", "merge", "-q", "--no-ff", "--no-edit", "side")
    out = said(lines(t, "frame;gitwait;git:revert:HEAD;gitwait;frame;finddump;key:Return;gitwait", poem))
    t.check("a merge: offered with the branch it was made on kept", "Take back what it merged" in joined(out), True)
    t.check("and what it brought taken back", (subjects(t, "ada").split(" / ")[0].startswith('Revert "Merge branch'), os.path.exists(t.path("ada/side.txt")), read(poem)), (True, False, POEM))


def test_a_name_is_copied(t):
    # A commit's whole hash and a branch's name, on the clipboard (as its history has it).
    setup(t)
    fresh(t)
    git(t, "ada", "branch", "feature/long-name")
    poem = t.path("ada/poem.txt")
    full = git(t, "ada", "rev-parse", "HEAD").strip()
    show = "frame;command:Show Git;gitwait;frame;frame;git:menu:%s;frame;text:Copy;key:Return;frame;gitdump;command:Show the clipboard history;frame;finddump"
    for row, want in ((full[:7], full), ("feature/long-name", "feature/long-name")):
        out = lines(t, show % row, poem, size="1400x1400")
        t.check("copied: " + ("a hash" if want == full else want), (out[0].endswith("note Copied " + want), want in out[-1]), (True, True))


def test_a_repository_is_cloned(t):
    # A URL (here a folder's) and the folder to put it in: cloned in the
    # terminal, then opened. The user having gone on with something else by
    # then, it is offered.
    setup(t)
    fresh(t)
    server, poem = t.path("server.git"), t.path("bo/poem.txt")
    os.makedirs(t.path("work"))
    clone = "frame;gitwait;command:Git: Clone a repository…;frame;text:%s;key:Return;frame;finddump;key:cmd+A;text:%s/;frame;key:Return;%sbuildwait;settle;frame;gitwait;toastdump;lua:print(blit.workdir())"
    out = lines(t, clone % ("git clone " + server, t.path("work"), ""), poem)
    t.check("cloned, its commit there", subjects(t, "work/server"), "Start")
    t.check("and opened", out[-1], "blit: " + t.path("work/server"))
    out = lines(t, clone % (server, t.path("new/deeper"), "text:x;"), poem)
    t.check("into a folder that was not there", subjects(t, "new/deeper/server"), "Start")
    t.check("the file typed in meanwhile: offered, not opened", ("[Open it]" in joined(out), out[-1]), (True, "blit: " + t.path("bo")))
    out = lines(t, clone % (t.path("none.git"), t.path("work"), ""), poem)
    t.check("one that is not there: said", "Could not clone none: its terminal says why" in joined(out), True)
    out = lines(t, "frame;gitwait;command:Git: Clone a repository…;frame;text:https://me:t0ken@example.invalid;key:Return;frame;findfoot", poem)
    t.check("an address with no repository: said, its token not", ("Not a repository's address: https://example.invalid" in out[-1], "t0ken" in out[-1]), (True, False))


def test_what_is_typed_while_a_commit_runs_stays(t):
    # The commit's hook takes a while: the next message, begun meanwhile, is
    # not cleared with the one committed.
    setup(t)
    fresh(t)
    log = t.write("hook.log", "")
    t.write("ada/.git/hooks/pre-commit", '#!/bin/sh\necho begun >>"%s"\nsleep 2\n' % log, 0o755)
    poem = t.write("ada/poem.txt", POEM + "six\n")
    got = run(t, poem, "frame;gitwait;key:ctrl+shift+G;frame;text:Six;key:cmd+Return;filewait:%s|begun;text: and then;gitwait;gitfield" % log)
    t.check("the commit's own message, and the field as typed", (subjects(t, "ada"), got), ("Six / Start", "field 1 of 1: Six and then^"))


def test_ignore_keeps_all_of_a_long_gitignore(t):
    # A .gitignore larger than what is read at a glance (4 MB), and one that
    # cannot be read: a line is added to the first, the second left alone.
    setup(t)
    fresh(t)
    long = "# a line of a long list of what is left out here, and why it is\n" * 80000
    t.write("ada/.gitignore", long)
    t.write("ada/new.txt", "x\n")
    poem = t.path("ada/poem.txt")
    run(t, poem, "frame;gitwait;git:ignore:new.txt;gitwait;gitwait")
    t.check("every line kept, one added", read(t.path("ada/.gitignore")) == long + "/new.txt\n", True)
    t.write("ada/.gitignore", "*.o\n")
    t.write("ada/new2.txt", "x\n")
    os.chmod(t.path("ada/.gitignore"), 0o200)
    got = run(t, poem, "frame;gitwait;git:ignore:new2.txt;gitdump")
    os.chmod(t.path("ada/.gitignore"), 0o600)
    if os.getuid():  # (root reads it all the same)
        t.check("one that cannot be read: said, and left as it is", ("note Could not read .gitignore" in got, read(t.path("ada/.gitignore"))), (True, "*.o\n"))


def test_refresh_while_a_push_waits(t):
    # Refresh, asked for by hand while a push waits on its server: the status
    # is read then, not once the push is over. And git is asked to speak the
    # English its answers are known by, whatever the person's language.
    setup(t)
    fresh(t)
    real = subprocess.run(["sh", "-c", "command -v git"], stdout=subprocess.PIPE, text=True).stdout.strip()
    log = t.write("order.log", "")
    t.write("bin/git", '#!/bin/sh\ncase " $* " in\n*" push "*) echo "begun $LANGUAGE" >>"%s"; n=0; while [ $n -lt 100 ] && ! grep -q again "%s"; do sleep 0.1; n=$((n+1)); done; echo over >>"%s" ;;\n'
            '*" status "*) grep -q begun "%s" && echo again >>"%s" ;;\nesac\nexec %s "$@"\n' % (log, log, log, log, log, real), 0o755)
    env = {"PATH": t.path("bin") + ":" + os.environ["PATH"], "LANGUAGE": "de"}
    run(t, t.path("ada/poem.txt"), "frame;gitwait;gitnow:push;filewait:%s|begun;gitnow:refresh;gitwait" % log, env=env)
    t.check("read before the push was over", read(log).split("\n")[:3], ["begun C", "again", "over"])


def test_a_patch_that_copies_is_undone(t):
    # A patch that makes a file as a copy of another: undone, the copy goes
    # and the file it was made from is as it was.
    setup(t)
    fresh(t)
    t.write("ada/copy.txt", POEM.replace("two", "TWO"))
    git(t, "ada", "add", "-A")
    git(t, "ada", "commit", "-q", "-m", "Copy")
    diff = git(t, "ada", "diff", "--find-copies-harder", "-C", "HEAD~1", "HEAD")
    t.check("a patch that copies", "copy from poem.txt" in diff, True)
    t.write("copy.diff", diff)
    poem = t.path("bo/poem.txt")
    kept = {"BLIT_STATE_DB": t.path("state/state.db")}
    run(t, poem, "frame;gitwait;command:Git: Apply a patch or a mailbox…;findwait;key:cmd+a;text:%s;key:Return;gitwait;gitwait" % t.path("copy.diff"), env=kept)
    t.check("applied", read(t.path("bo/copy.txt")), POEM.replace("two", "TWO"))
    run(t, poem, "frame;command:Undo the last change to files;frame", env=kept)
    t.check("undone", (git(t, "bo", "status", "--porcelain"), read(poem)), ("", POEM))


def test_a_merge_of_a_file_not_in_utf8(t):
    # A conflict in a Latin-1 file: shown as the text it is, and written back
    # in Latin-1. Where theirs has what Latin-1 cannot say, it is asked
    # whether to save it as UTF-8.
    setup(t)
    fresh(t)
    poem = t.path("ada/poem.txt")

    def put(text, encoding="latin-1"):
        with open(poem, "wb") as f:
            f.write(text.encode(encoding))

    def raw():
        with open(poem, "rb") as f:
            return f.read()

    put("caf\u00e9\ntwo\nthree\n")
    git(t, "ada", "commit", "-qam", "Latin")
    git(t, "ada", "switch", "-q", "-c", "side")
    put("caf\u00e9\nd\u00e9j\u00e0\nthree\n")
    git(t, "ada", "commit", "-qam", "Theirs")
    git(t, "ada", "switch", "-q", "main")
    put("caf\u00e9\n\u00e9t\u00e9\nthree\n")
    git(t, "ada", "commit", "-qam", "Yours")
    git(t, "ada", "merge", "-q", "side")
    merge = "frame;gitwait;command:Git: Merge the file's conflicts;gitwait;"
    got = joined(lines(t, merge + "docdump:1;key:t;key:cmd+s;gitwait", poem))
    t.check("its letters shown", [w in got for w in ("caf\u00e9", "d\u00e9j\u00e0", "\u00e9t\u00e9")], [True] * 3)
    t.check("saved in Latin-1", raw(), "caf\u00e9\nd\u00e9j\u00e0\nthree\n".encode("latin-1"))
    git(t, "ada", "reset", "-q", "--hard")
    git(t, "ada", "switch", "-q", "side")
    put("caf\u00e9\n5 \u20ac\nthree\n", "utf-8")
    git(t, "ada", "commit", "-qam", "Euro")
    git(t, "ada", "switch", "-q", "main")
    git(t, "ada", "merge", "-q", "side")
    git(t, "ada", "checkout", "-q", "--ours", "poem.txt")
    got = joined(lines(t, merge + "key:shift+T;answer:no;key:cmd+s;asked;gitwait", poem))
    t.check("what Latin-1 cannot write: asked, and left", ("1 character of the merge cannot be written in Latin-1" in got, raw()), (True, "caf\u00e9\n\u00e9t\u00e9\nthree\n".encode("latin-1")))
    lines(t, merge + "key:shift+T;key:cmd+s;gitwait", poem)
    t.check("or saved as UTF-8", raw(), "caf\u00e9\n5 \u20ac\nthree\n".encode("utf-8"))


def test_a_keychain_that_waits_does_not_hold_up_a_script(t):
    # The keychain waits for the person: a script is told so after a few
    # seconds, in place of waiting as long.
    setup(t)
    fresh(t)
    slow = t.write("secrets.slow", "")
    got = run(t, t.path("ada/poem.txt"), "frame;lua:print(blit.secret.get('mine'))")
    os.remove(slow)  # (and the stand-in ends)
    t.check("told that it waits", "the keychain has not answered yet" in got, True)

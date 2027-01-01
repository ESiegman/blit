"""Jujutsu repositories in the Git tab, end to end: a repository with a
"server" beside it (a folder on this disk), the editor driven by scripted
keys and by the Git tab's actions, and what jj then reports to the editor
printed and compared. jj is a stand-in (tests/fake-jj.py), a small repository
of its own; with BLIT_TEST_JJ=/path/to/jj the same is asked of a real one
(0.38 or newer).
"""

import os
import re
import subprocess
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"
MODAL = "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = true\n"
POEM = "one\ntwo\nthree\nfour\nfive\n"


def setup(t, init=INIT):
    t.tool("git")
    t.init(init)
    real = os.environ.get("BLIT_TEST_JJ")
    t.write("bin/jj", '#!/bin/sh\nexec %s "$@"\n' % ('"%s"' % real if real else '"%s" -S -E "%s"' % (sys.executable, os.path.join(t.here, "fake-jj.py"))), 0o755)
    config = t.write("jj.toml", '[user]\nname = "Ada"\nemail = "ada@example.invalid"\n')
    t.env.update({"PATH": t.path("bin") + os.pathsep + t.env["PATH"], "JJ_CONFIG": config, "GIT_CONFIG_GLOBAL": "/dev/null", "GIT_CONFIG_SYSTEM": "/dev/null"})
    t.env.pop("BLIT_RECENT_FILE", None)


def jj(t, *args, who="ada"):
    r = subprocess.run([t.path("bin/jj"), "--no-pager", "--color=never"] + list(args), env=t.env, cwd=t.path(who), stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if r.returncode:
        raise RuntimeError("jj %s: %s" % (" ".join(args), r.stderr))
    return r.stdout


def fresh(t):
    """A repository beside git's, one commit in it that its server has too,
    and a change on that with nothing in it."""
    os.makedirs(t.path("ada"))
    subprocess.run(["git", "init", "-q", "--bare", "-b", "main", t.path("server.git")], env=t.env, check=True)
    jj(t, "git", "init", "--colocate", ".")
    t.write("ada/poem.txt", POEM)
    t.write("ada/other.txt", "keep\n")
    jj(t, "commit", "-m", "Start")
    jj(t, "bookmark", "create", "-r", "@-", "main")
    jj(t, "git", "remote", "add", "origin", t.path("server.git"))
    jj(t, "--config", 'remotes."origin".auto-track-bookmarks="*"', "git", "push", "--remote", "origin", "--bookmark", 'exact:"main"')


def clean(got):
    """What is the same whichever jj ran: no change's or commit's own id."""
    got = re.sub(r"\b[0-9a-f]{8,40}\b", "HASH", got)
    got = re.sub(r"(@@ [-+0-9, ]+ @@).*", r"\1", got)  # (jj names a hunk by a line above it)
    return re.sub(r"\b[k-z]{8,32}\b", "CHANGE", got)


def lines(t, script, file="ada/poem.txt", size="1200x700", **env):
    out = t.once(script, t.path(file), size=size, env=env or None)
    return [clean(l) for l in out if not l.startswith("blit: git")]


def run(t, script, file="ada/poem.txt", **env):
    out = lines(t, script, file, **env)
    return out[-1] if out else ""


def state(t, script="", file="ada/poem.txt", **env):
    """The repository as blit has it, after the script."""
    return run(t, "frame;gitwait;" + (script + ";gitwait;" if script else "") + "gitdump", file, **env)


def graph(t, script=""):
    out = lines(t, "frame;gitwait;" + (script + ";gitwait;" if script else "") + "gitgraph")
    return " / ".join(out)


def read(t, rel):
    with open(t.path(rel)) as f:
        return f.read()


def test_status_and_history(t):
    setup(t)
    fresh(t)
    t.check("one with git beside it is Jujutsu's: an empty change", state(t), 'main | change "" empty | bookmarks *main | commits 2 "" | lines')
    t.write("ada/poem.txt", POEM.replace("two", "TWO"))
    t.write("ada/new file.txt", "new\n")
    os.remove(t.path("ada/other.txt"))
    t.check("its files, with nothing to stage, and the lines that changed", state(t), 'main | changes A:new file.txt D:other.txt M:poem.txt | change "" | bookmarks *main | commits 2 "" | lines 2~')
    t.check("history: the change worked on, what the server has set apart", graph(t), "@  (no description set) [@] / ◆  Start [main]")
    t.write("ada/sub/x.txt", "x\n")
    t.check("a commit takes all of it, and a new change is on it", state(t, "git:commit:Second"), 'main | change "" empty | undo commit HASH | bookmarks *main | commits 3 "" | lines | note Commit: done')
    t.check("history has it", graph(t), "@  (empty) (no description set) [@] / ○  Second / ◆  Start [main]")
    t.check("the bookmark did not go along: moved, then pushed", state(t, "git:movebookmark;gitwait;git:push"), 'main | change "" empty | bookmarks *main | commits 3 "" | lines | note Push: done')
    t.check("the last thing done was a push: not undone", run(t, "frame;gitwait;git:undo;gitwait;gitnote"), "Undo: The last thing done was a push, | which the server keeps: it is not undone | from here")
    t.check("a search of the history", graph(t, "git:find:start"), "Start")


def test_describe_and_message(t):
    setup(t)
    fresh(t)
    t.write("ada/poem.txt", POEM + "six\n")
    field = "frame;gitwait;key:ctrl+shift+G;frame;"
    t.check("words typed and Ctrl+Enter: a commit", lines(t, field + "text:Six;key:cmd+Return;gitwait;gitfield;gitdump")[-2:], ['field 1 of 1: ^', 'main | change "" empty | undo commit HASH | bookmarks *main | commits 3 "" | lines | note Commit: done'])
    t.write("ada/poem.txt", POEM + "six\nseven\n")
    t.check("described: the message stays the change's", lines(t, field + "text:Sev;git:describe;gitwait;gitfield;gitdump")[-2:], ['field 1 of 1: Sev^', 'main | changes M:poem.txt | change "Sev" | undo describe commit HASH | bookmarks *main | commits 3 "Sev" | lines 7+ | note Describe: done'])
    t.check("which another window shows", run(t, field + "gitfield"), "field 1 of 1: Sev^")
    t.check("and adds to", lines(t, field + "text:en;git:describe;gitwait;gitfield;gitdump")[-2:], ['field 1 of 1: Seven^', 'main | changes M:poem.txt | change "Seven" | undo describe commit HASH | bookmarks *main | commits 3 "Seven" | lines 7+ | note Describe: done'])


def test_changes(t):
    setup(t)
    fresh(t)
    t.write("ada/poem.txt", POEM.replace("one", "ONE"))
    t.write("ada/other.txt", "kept\n")
    t.check("one file squashed into the parent it may not change: said", run(t, "frame;gitwait;git:squash:other.txt;gitwait;gitnote"), "Squash: Error: Commit HASH is | immutable … Enter: all git said")
    state(t, "git:commit:A")
    t.write("ada/poem.txt", POEM.replace("one", "ONE").replace("five", "FIVE"))
    t.write("ada/other.txt", "kept!\n")
    t.check("one file squashed into the change before", state(t, "git:squash:other.txt"), 'main | changes M:poem.txt | change "" | undo squash commits into HASH | bookmarks *main | commits 3 "" | lines 5~ | note Squash: done')
    t.check("then the rest, and undone", state(t, "git:squash;gitwait;git:undo"), 'main | changes M:poem.txt | change "" | undo squash commits into HASH | redo squash commits into HASH | bookmarks *main | commits 3 "" | lines 5~ | note Undid: squash commits into HASH')
    t.check("a new change on another, and back to edit the one left", graph(t, "git:new:main"), "@  (empty) (no description set) [@] / │ ○  (no description set) / │ ○  A / ◆─╯  Start [main]")
    t.write("ada/third.txt", "3\n")
    t.check("a second line of work", graph(t, "git:describe:Third"), "@  Third [@] / │ ○  (no description set) / │ ○  A / ◆─╯  Start [main]")
    t.check("rebased on the first", graph(t, "git:rebase:description(substring:A)"), "@  Third [@] / │ ○  (no description set) / ○─╯  A / ◆  Start [main]")
    t.check("the first edited", state(t, "git:edit:description(substring:A)"), 'main | changes M:other.txt M:poem.txt | change "A" | undo edit commit HASH | bookmarks *main | commits 4 "Third" | lines 1~ | note Edit: done')
    t.write("ada/poem.txt", POEM.replace("one", "Uno"))
    t.check("and what is on it follows", graph(t), "○  Third / │ ○  (no description set) / @─╯  A [@] / ◆  Start [main]")
    t.check("one abandoned", graph(t, "git:abandon:description(substring:Third)"), "○  (no description set) / @  A [@] / ◆  Start [main]")
    t.check("a file's changes discarded, and undone", [state(t, "git:discard:poem.txt"), read(t, "ada/poem.txt"), state(t, "git:undo"), read(t, "ada/poem.txt")], ['main | changes M:other.txt | change "A" | undo restore into commit HASH | bookmarks *main | commits 3 "" | lines | note Discard: done', 'one\ntwo\nthree\nfour\nfive\n', 'main | changes M:other.txt M:poem.txt | change "A" | undo abandon commit HASH | redo restore into commit HASH | bookmarks *main | commits 3 "" | lines 1~ | note Undid: restore into commit HASH', 'Uno\ntwo\nthree\nfour\nfive\n'])


def test_undo_keeps_edits(t):
    # An undo takes the action back and leaves the files as they were edited
    # since: jj's own would take the edits along.
    setup(t)
    fresh(t)
    t.write("ada/poem.txt", POEM.replace("one", "ONE"))
    state(t, "git:commit:First")
    t.write("ada/other.txt", "edited since\n")
    t.check("undone: the commit is a change again, with the edit made since", state(t, "git:undo"), 'main | changes M:other.txt M:poem.txt | change "" | redo commit HASH | bookmarks *main | commits 2 "" | lines 1~ | note Undid: commit HASH')
    t.check("the files", [read(t, "ada/poem.txt"), read(t, "ada/other.txt")], ["ONE\ntwo\nthree\nfour\nfive\n", "edited since\n"])
    t.check("redone", state(t, "git:redo"), 'main | changes M:other.txt | change "" | undo commit HASH | bookmarks *main | commits 3 "" | lines | note Redid: commit HASH')
    t.check("the files still", [read(t, "ada/poem.txt"), read(t, "ada/other.txt")], ["ONE\ntwo\nthree\nfour\nfive\n", "edited since\n"])
    t.check("Git's Undo is it too, twice over", state(t, "command:Git: Undo the last git action;gitwait;command:Jujutsu: Undo"), 'main | changes M:other.txt M:poem.txt | change "" | redo commit HASH | bookmarks *main | commits 2 "" | lines 1~ | note Undo: The last thing done was a push, which the server keeps: it is not undone from here')


def test_views(t):
    setup(t)
    fresh(t)
    t.write("ada/poem.txt", POEM.replace("two", "TWO"))
    state(t, "git:commit:Second")
    t.write("ada/poem.txt", POEM.replace("two", "TWO").replace("four\n", "four\nfour and a half\n"))
    view = lambda script: " / ".join(re.sub(r"index \w+\.\.\w+", "index X", l).rstrip() for l in lines(t, "frame;gitwait;" + script + ";gitwait;gitview"))
    t.check("a file's changes", view("git:diff:poem.txt"), "changes poem.txt, one column: 1 hunks, cursor in 1 / diff --git a/poem.txt b/poem.txt / index X 100644 / --- a/poem.txt / +++ b/poem.txt / @@ -2,4 +2,5 @@ /  TWO /  three /  four / {++four and a half+} /  five")
    t.check("Enter there goes to the line, as nothing is staged", run(t, "frame;gitwait;git:diff:poem.txt;gitwait;key:];key:Return;frame;tabsdump"), "poem.txt | poem.txt (changes)")
    t.check("a commit", re.sub(r"Date: .*?/", "Date: /", view("git:show:description(substring:Second)")), "other description(substring:Second), one column: 1 hunks, cursor in 1 / commit HASH / Change: CHANGE / Author: Ada <ada@example.invalid> / Date: /  /     Second /  / poem.txt | 2 +- / 1 file changed, 1 insertion(+), 1 deletion(-) / diff --git a/poem.txt b/poem.txt / index X 100644 / --- a/poem.txt / +++ b/poem.txt / @@ -1,5 +1,5 @@ /  one / [--two-] / {++TWO+} /  three /  four /  five")
    t.check("the file's history", re.sub(r"Date: .*?/", "Date: /", view("command:Git: The file's history")), "other poem.txt (history), one column: 3 hunks, cursor in none / commit HASH / Change: CHANGE / Author: Ada <ada@example.invalid> / Date: /  /     (no description set) /  / diff --git a/poem.txt b/poem.txt / index X 100644 / --- a/poem.txt / +++ b/poem.txt / @@ -2,4 +2,5 @@ /  TWO /  three /  four / {++four and a half+} /  five /  / commit HASH / Change: CHANGE / Author: Ada <ada@example.invalid> / Date: /  /     Second /  / diff --git a/poem.txt b/poem.txt / index X 100644 / --- a/poem.txt / +++ b/poem.txt / @@ -1,5 +1,5 @@ /  one / [--two-] / {++TWO+} /  three /  four /  five /  / commit HASH / Change: CHANGE / Author: Ada <ada@example.invalid> / Date: /  /     Start /  / diff --git a/poem.txt b/poem.txt / new file mode 100644 / index X / --- /dev/null / +++ b/poem.txt / @@ -0,0 +1,5 @@ / {++one+} / {++two+} / {++three+} / {++four+} / {++five+}")
    t.check("every change", view("command:Git: Show all the changes"), "other All changes, one column: 1 hunks, cursor in 1 / poem.txt | 1 + / 1 file changed, 1 insertion(+), 0 deletions(-) / diff --git a/poem.txt b/poem.txt / index X 100644 / --- a/poem.txt / +++ b/poem.txt / @@ -2,4 +2,5 @@ /  TWO /  three /  four / {++four and a half+} /  five")
    t.check("the file against a bookmark", view("command:Git: Compare the file with\u2026;frame;text:main;findwait;key:Return"), "other poem.txt, one column: 1 hunks, cursor in 1 / diff --git a/poem.txt b/poem.txt / index X 100644 / --- a/poem.txt / +++ b/poem.txt / @@ -1,5 +1,6 @@ /  one / [--two-] / {++TWO+} /  three /  four / {++four and a half+} /  five")
    chooser = "frame;gitwait;command:Git: Compare the file with\u2026;frame;"
    t.check("its bookmarks and changes in the list", "main  \u00b7 bookmark" in run(t, chooser + "finddump") and "@-  \u00b7 the parent change" in run(t, chooser + "finddump"), True)
    got = t.once(chooser + "text:Second;findwait;gitwait;findpreview", t.path("ada/poem.txt"), size="1600x800")[-1]
    t.check("a change's message and files beside it", "Second" in got and "1 file" in got or got, True)
    got = t.once(chooser + "text:@-;findwait;gitwait;findpreview", t.path("ada/poem.txt"), size="1600x800")[-1]
    t.check("a revision of its own typed", "1 file" in got or got, True)
    t.check("the branch since main", view("command:Git: Compare the branch with\u2026;frame;text:main;findwait;key:Return"), "other main since main (branch), one column: 1 hunks, cursor in 1 / poem.txt | 3 ++- / 1 file changed, 2 insertions(+), 1 deletion(-) / diff --git a/poem.txt b/poem.txt / index X 100644 / --- a/poem.txt / +++ b/poem.txt / @@ -1,5 +1,6 @@ /  one / [--two-] / {++TWO+} /  three /  four / {++four and a half+} /  five")
    t.check("blame, a line not committed too", [run(t, "frame;gitwait;%skey:cmd+alt+B;gitwait;gitdump" % ("key:Down;" * n)) for n in (0, 1, 4)], ['main | changes M:poem.txt | change "" | undo commit HASH | bookmarks *main | commits 3 "" | lines 5+ | blame Ada: Start', 'main | changes M:poem.txt | change "" | undo commit HASH | bookmarks *main | commits 3 "" | lines 5+ | blame Ada: Second', 'main | changes M:poem.txt | change "" | undo commit HASH | bookmarks *main | commits 3 "" | lines 5+ | blame Ada: (no description set)'])
    t.check("the blamed line's commit", run(t, "frame;gitwait;key:Down;key:cmd+alt+B;gitwait;command:Git: Show the commit of the line;gitwait;tabsdump"), "poem.txt | HASH")
    t.check("the parent's blame", run(t, "frame;gitwait;key:Down;key:cmd+alt+B;gitwait;command:Git: Blame the line's commit's parent;gitwait;gitdump"), 'main | changes M:poem.txt | change "" | undo commit HASH | bookmarks *main | commits 3 "" | blame tab HASH:poem.txt | blame Ada: Start')
    t.check("the old text of a change, with no key to stage it", run(t, "frame;gitwait;key:alt+F5;command:Git: Show the old text of the change at the cursor;frame;gitbefore"), "Added since the parent change / + four and a half")
    t.check("a mark clicked offers no staging", run(t, "frame;gitwait;gutterclick:5;frame;gitdump"), 'main | changes M:poem.txt | change "" | undo commit HASH | bookmarks *main | commits 3 "" | lines 5+ | offer diff, old text, revert')
    t.check("reverted", run(t, "frame;gitwait;key:alt+F5;command:Git: Revert the change at the cursor;frame;gitwait;text;dump"), ">[poem.txt*]")


def test_bookmarks(t):
    setup(t)
    fresh(t)
    t.write("ada/poem.txt", POEM + "six\n")
    t.check("a new bookmark, on the change", state(t, "git:branch:topic/a-b"), 'topic/a-b | changes M:poem.txt | change "" | undo create bookmark topic/a-b pointing to commit HASH | bookmarks main *topic/a-b | commits 2 "" | lines 6+ | note New bookmark: Created 1 bookmarks pointing to CHANGE HASH topic/a-b | (no description set)')
    t.check("described and pushed: it follows the server's", state(t, "git:describe:Six;gitwait;git:push"), 'topic/a-b | changes M:poem.txt | change "Six" | bookmarks main *topic/a-b | commits 2 "Six" | lines 6+ | note Push: done')
    t.check("a new change on main", state(t, "git:switch:main"), 'main | change "" empty | undo new empty commit | bookmarks *main topic/a-b | commits 3 "" | lines | note New change: done')
    t.write("ada/other.txt", "more\n")
    t.check("pushed with a bookmark of its own", re.sub(r"push-\w+", "push-CHANGE", state(t, "git:describe:More;gitwait;git:pushchange")), 'push-CHANGE | changes M:other.txt | change "More" | bookmarks main *push-CHANGE topic/a-b | commits 3 "More" | lines | note Push: done')
    t.check("the other merged with it", re.sub(r"push-\w+", "push-CHANGE", graph(t, "git:merge:topic/a-b")), "@─╮  (empty) (no description set) [@] / ○ │  More [push-CHANGE] / │ ○  Six [topic/a-b] / ◆─╯  Start [main]")
    t.check("a tag", re.sub(r"push-\w+", "push-CHANGE", state(t, "git:tag:v1")), 'push-CHANGE | change "" empty | undo set tag v1 to commit HASH | bookmarks main *push-CHANGE *topic/a-b | tags v1 | commits 5 "" | lines | note New tag: done')
    t.check("the bookmark deleted, then on the server", re.sub(r"push-\w+", "push-CHANGE", state(t, "git:delete:topic/a-b;gitwait;git:pushdeleted")), 'push-CHANGE | change "" empty | bookmarks main *push-CHANGE | tags v1 | commits 5 "" | lines | note Push the deletions: done')
    t.check("one there already is not made again: jj says so", run(t, "frame;gitwait;git:branch:main;gitwait;gitnote"), "New bookmark: Error: Bookmark already | exists: main … Enter: all git said")


def test_fetch(t):
    # Another copy of the repository pushes; a fetch brings it here.
    setup(t)
    fresh(t)
    os.makedirs(t.path("bo"))
    jj(t, "git", "init", "--colocate", ".", who="bo")
    jj(t, "git", "remote", "add", "origin", t.path("server.git"), who="bo")
    jj(t, "git", "fetch", who="bo")
    jj(t, "bookmark", "track", "main", "--remote=origin", who="bo") if os.environ.get("BLIT_TEST_JJ") else None
    jj(t, "new", "main", who="bo")
    t.write("bo/bo.txt", "bo\n")
    jj(t, "commit", "-m", "Bo's", who="bo")
    jj(t, "bookmark", "set", "-r", "@-", "main", who="bo")
    jj(t, "git", "push", "--remote", "origin", "--bookmark", 'exact:"main"', who="bo")
    t.check("fetched: main is where the server's is", state(t, "git:fetch"), '(no branch) | change "" empty | undo fetch from git remote(s) origin | bookmarks main | commits 2 "" | lines | note Fetch: done')
    t.write("ada/ada.txt", "ada\n")
    t.check("a change with no bookmark near: pushed with a new one", re.sub(r"push-\w+", "push-CHANGE", state(t, "git:describe:Ada's;gitwait;git:push")), 'push-CHANGE | changes A:ada.txt | change "Ada\'s" | bookmarks main *push-CHANGE | commits 2 "Ada\'s" | lines | note Push: done')
    t.check("rebased on it", re.sub(r"push-\w+", "push-CHANGE", graph(t, "git:rebase:main")), "@  Ada's [@] [push-CHANGE] / ◆  Bo's [main] / ◆  Start")


def test_conflicts(t):
    setup(t)
    fresh(t)
    t.write("ada/poem.txt", POEM.replace("two", "TWO"))
    state(t, "git:commit:Loud")
    state(t, "git:new:main")
    t.write("ada/poem.txt", POEM.replace("two", "2"))
    state(t, "git:describe:Digits")
    t.check("a rebase finishes, its conflict kept in the change", re.sub(r"lines [-+~0-9 ]+", "lines", state(t, "git:rebase:description(substring:Loud)")), 'main | conflicts U:poem.txt | change "Digits" conflict | undo rebase commit HASH and descendants | bookmarks *main | commits 3 "Digits" | lines| note Rebase: done. New conflicts appeared in 1 commits (Undo takes it back)')
    merge = "frame;gitwait;command:Git: Merge the file's conflicts;gitwait;"
    t.check("in three columns", run(t, merge + "mergedump"), "conflict:open | open 1")
    got = lines(t, merge + "key:t;key:cmd+s;gitwait;gitdump")
    t.check("one side taken and saved: settled, nothing staged", [got, read(t, "ada/poem.txt")], [['blit: Saved poem.txt: its conflicts are settled', 'main | changes M:poem.txt | change "Digits" | undo rebase commit HASH and descendants | bookmarks *main | commits 3 "Digits"'], 'one\n2\nthree\nfour\nfive\n'])


def test_what_git_alone_has(t):
    setup(t)
    fresh(t)
    t.write("ada/poem.txt", POEM + "six\n")
    for what, want in (
        ("git:stash", "Jujutsu needs no stash: New change | leaves this one as it is, and Edit on | its row in History comes back to it"),
        ("git:stageall", "Jujutsu stages nothing: the change has | every edit as it is saved. Squash on a | file's row moves only that file's into | the parent"),
        ("git:pull", "Jujutsu has no pull: Fetch, then Rebase | onto the server's bookmark (r on its | row)"),
        ("git:bisect", "Bisecting from the tab is for Git | repositories (jj bisect run in a | terminal finds a bad change)"),
        ("git:worktree:x", "Worktrees are for Git repositories (jj | workspace add makes another folder of | this one)"),
        ("git:submodules", "Jujutsu leaves submodules alone: git | submodule update in a terminal checks | them out"),
        ("git:abort", "Nothing is ever halfway in a Jujutsu | repository: a merge or a rebase | finishes, its conflicts kept in the | change, and Undo takes it back"),
        ("command:Git: Stage the change at the cursor", "blit: Jujutsu stages nothing: the change has every edit as it is saved. Squash on a file's row moves only that file's into the parent"),
        ("command:Git: Fix up a commit with what is staged\u2026", "blit: Jujutsu stages nothing: Edit (e on a change's row in History) works on that change itself, and Squash moves this one into its parent"),
        ("command:Git: Rebase interactively onto\u2026", "blit: In a Jujutsu repository commits are changed one at a time: on a row in History, s squashes, n starts one, Backspace abandons"),
        ("command:Git: Apply a stash\u2026", "blit: Jujutsu needs no stash: New change leaves this one as it is, and Edit on its row in History comes back to it"),
    ):
        t.check(what, run(t, "frame;gitwait;" + what + ";gitwait" + ("" if what.startswith("command") else ";gitnote")), want)
    t.check("where HEAD has been: jj's operations", run(t, "frame;gitwait;command:Git: Where HEAD has been (reflog)\u2026;gitwait;tabsdump"), "poem.txt | Operations")


def test_no_jj(t):
    # A jj too old, or none: git's view of the same repository, and why; one
    # git has no view of names what is missing.
    setup(t)
    fresh(t)
    quiet = {k: "/dev/null" for k in ("GIT_CONFIG_GLOBAL", "GIT_CONFIG_SYSTEM")}
    git = lambda *a: subprocess.run(["git", "-C", t.path("ada"), "-c", "user.name=Ada", "-c", "user.email=ada@example.invalid"] + list(a), env=dict(t.env, **quiet), check=True, stdout=subprocess.DEVNULL)
    if not os.environ.get("BLIT_TEST_JJ"):
        git("add", "-A")
        git("commit", "-qm", "Start")
        t.check("one too old", run(t, "frame;gitwait;gitnote", FAKE_JJ_VERSION="0.37.0"), "jj 0.37.0 is too old for blit, which | needs 0.38 or newer: git's view of this | Jujutsu repository is shown")
        t.check("with git's view", state(t, FAKE_JJ_VERSION="0.37.0"), 'master | branches *master | commits 1 "Start" | lines | note jj 0.37.0 is too old for blit, which needs 0.38 or newer: git\'s view of this Jujutsu repository is shown')
    # (On a PATH without one, wherever this machine keeps its own.)
    without = t.path("without-jj")
    subprocess.run(["sh", "-c", '. "%s/without.sh" && without "$@"' % t.here, "sh", without, "jj"], check=True)
    env = {"PATH": without, "BLIT_PROGRAM_DIRS": ""}
    t.check("none", run(t, "frame;gitwait;gitnote", **env).replace(" | ", " "), "jj is not installed on %s: git's view of this Jujutsu repository is shown" % t.machine)
    os.rename(t.path("ada/.git"), t.path("gone"))
    t.check("and no git's either", state(t, **env), "no repository: jj is not installed on " + t.machine)


def test_a_changes_files(t):
    # Browsed as a folder (tests/drive/addresses.py): jj says which commit, git's store has its files.
    setup(t)
    fresh(t)
    said = lines(t, "frame;gitwait;git:browse:main;remotewait;settle;remotewait;settle;frame;treedump")
    if os.environ.get("BLIT_TEST_JJ"):
        t.check("a bookmark's files", re.findall(r"ada/(\S*)@", said[-1])[-2:], ["other.txt", "poem.txt"])
    else:  # (the stand-in has no git store)
        t.check("a bookmark's commit asked of git", [l for l in said if l.startswith("blit: There")], ["blit: There is no ada at HASH: git knows no such revision there"])


def test_keys(t):
    # The tab's own keys, on its rows.
    setup(t)
    fresh(t)
    t.write("ada/poem.txt", POEM + "six\n")
    tab = "key:ctrl+shift+G;frame;key:Tab;frame;"
    t.check("n on history's last row: a new change on it", graph(t, tab + "key:End;key:n"), "@  (empty) (no description set) [@] / │ ○  (no description set) / ◆─╯  Start [main]")
    t.check("e on the one left: back to it", graph(t, tab + "key:End;key:Up;key:e"), "@  (no description set) [@] / ◆  Start [main]")
    t.check("s on a file's row: its changes in the parent, which may not change", run(t, "frame;gitwait;" + tab + "key:End;key:Up;key:Up;key:Up;key:s;gitwait;gitnote"), "Squash: Error: Commit | HASH is immutable | Enter: all git said")
    t.check("Backspace there throws them away", state(t, tab + "key:End;key:Up;key:Up;key:Up;key:Backspace"), 'main | change "" empty | undo restore into commit HASH | bookmarks *main | commits 2 "" | lines | note Discard: done')
    t.init(MODAL)
    t.check("the command menu's: a new change, then undone", [state(t, "text:\\;text:g@n"), state(t, "text:\\;text:g@u")], ['main | change "" empty | undo new empty commit | bookmarks *main | commits 3 "" | lines | note New change: done', 'main | change "" empty | undo restore into commit HASH | redo new empty commit | bookmarks *main | commits 2 "" | lines | note Undid: new empty commit'])


def test_a_change_is_reverted(t):
    # v on a change in the history: another under this one takes it back; y copies its id.
    setup(t)
    fresh(t)
    t.write("ada/poem.txt", POEM.replace("two", "TWO"))
    jj(t, "commit", "-m", "Two")
    t.write("ada/other.txt", "keep\nmore\n")
    tab = "key:ctrl+shift+G;frame;key:Tab;frame;key:End;key:Up;"
    t.check("its id copied", run(t, "frame;gitwait;" + tab + "key:y;frame;gitnote"), "Copied CHANGE")
    t.check("said", state(t, tab + "key:v").endswith("note Revert: done"), True)
    t.check("taken back, and this change kept", (read(t, "ada/poem.txt"), read(t, "ada/other.txt")), (POEM, "keep\nmore\n"))

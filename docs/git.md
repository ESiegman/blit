# Git

Git is built in: changed lines in the gutter, blame, the Git tab for staging, history, merges, rebases and the rest, pull requests on GitHub, Gitea and Forgejo and merge requests on GitLab, and blit as Git's difftool and mergetool. Jujutsu repositories work in the same tab.

![the Git tab and a diff in two columns](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/git.png)

blit shows what git knows about the files it has open, and does the
everyday things from the side panel. It runs the `git` program for all of
it, so whatever your git does in a terminal (credential helpers, ssh keys,
hooks, your settings) it does here. In a folder you have not trusted
(see *Trusting a folder* in [Plugins](plugins.md)) git runs none of what
the folder's own `.git/config` and hooks name: no fsmonitor or hooks, and
its pager, editor, ssh, diff and merge drivers, filters and credential
helpers set back to your own settings' (or none). Nothing git does ever holds up the
editor: a push that takes ten seconds takes them on a thread of its own.
What git would ask at a terminal (an HTTPS server's name and password, a
key's passphrase for the ssh it runs, whether to trust a new host) is
asked in blit's box instead: blit is git's `GIT_ASKPASS` and
`SSH_ASKPASS`, unless you have set your own, here and on another machine
(see *Passwords asked there* under Working on another machine, which says
how Tab keeps a key's passphrase in the keychain, how long a question
waits, and `blit.opt.remote.askpass = false`). Esc tells git nobody
answered. Where git is not installed on the folder's machine, the Git tab says so
("git is not installed on lab") in place of "Not a git repository", and
so does what needs a repository.

On this page: [In the text](#in-the-text) · [The Git tab](#the-git-tab) · [Jujutsu](#jujutsu) · [A file's history](#a-files-history) · [A commit's files as a folder](#a-commits-files-as-a-folder) · [Cloning a repository](#cloning-a-repository) · [Merging](#merging) · [Rebasing interactively](#rebasing-interactively) · [Fixups](#fixups) · [Absorbing fixes](#absorbing-fixes) · [Comparing two versions of a branch](#comparing-two-versions-of-a-branch) · [Where HEAD has been](#where-head-has-been) · [Patches](#patches) · [Git's difftool and mergetool](#gits-difftool-and-mergetool) · [Pull requests](#pull-requests) · [Issues](#issues) · [CI runs](#ci-runs) · [Workflows written here](#workflows-written-here) · [CI on the status bar](#ci-on-the-status-bar) · [Gitea and Forgejo](#gitea-and-forgejo) · [GitLab](#gitlab) · [A link to the lines](#a-link-to-the-lines) · [Which kind of server](#which-kind-of-server) · [Compare the file by its syntax](#compare-the-file-by-its-syntax) · [Review in call order](#review-in-call-order) · [A working set per branch](#a-working-set-per-branch) · [Code colours in diffs and merges](#code-colours-in-diffs-and-merges) · [Git LFS](#git-lfs) · [Secrets before a commit](#secrets-before-a-commit)

## In the text

Lines changed since the last commit have a mark beside
their number: one colour for added lines, one for changed ones, and a dash
where lines were taken out. A change that is staged just as it is has a
thinner bar (a staged removal, a quiet dash); one with anything not yet
staged keeps the full one. The marks follow the text as you type; nothing
has to be saved first. A click on a mark offers **Stage this change** (or,
once it is staged, **Unstage this change**) and **Show the diff**, which
opens the file's diff at that change, then **Show the old text** and
**Revert this change**; Up, Down and Enter pick, Esc or a click elsewhere
puts the offer away. What is staged is the text as it is in the editor,
saved or not.

Option+F5 goes to the next change in the file and Shift+Option+F5 to the
one before (Alt on Linux), as do `]c` and `[c` with Vim's keys (with a
count, that many on); there is no going round from the last to the first,
and blit says when there is no change further on. In a diff tab they go
from hunk to hunk. **Git: Show the old text of the change at the cursor**
opens a box under the change with what the last commit had there, taken
away (−), and what is there now, added (+): Enter in it reverts the
change, `s` stages it, `n` and `p` go to the next change and the one
before and show theirs, and Esc (or any other key) puts it away. **Git:
Revert the change at the cursor** puts the change's lines back as the last
commit has them, as one step that undo takes back: lines added go, lines
taken away come back, changed lines are as they were. Nothing is saved or
staged by it. Blame is shown only when asked for: Cmd+Option+B
(or Blame in the Git tab) turns it on for the file in front, and again
off. It is a column beside the line numbers (commit, author and age, once
for each run of lines from one commit) and, quietly at the end of the
cursor's line, who last changed it and when, with the commit's summary.
**Git: Show the commit of the line** opens the commit that last changed
the cursor's line in a tab (its message, files and diff), working out the
blame first if it is not on. **Git: Blame the line's commit's parent**
goes back past that commit: the file as the commit's parent had it (by its
name there, through renames), blamed, in a read-only tab named "poem.txt at
1a2b3c4d5e (blame)", in the file's colours, the cursor on the line's place
there. The same command in that tab goes back again, until the commit the
line came in with (blit says there is nothing before it); Enter in it
shows the commit that last changed the line there.

Commits named in the repository's `.git-blame-ignore-revs` (reformatting,
a rename across the tree) are passed over by blame, as `git blame
--ignore-revs-file` does: a line is put down to the commit before them.
`blit.opt.git.blame_ignore_revs = false` shows them as they are.

## The Git tab

**The Git tab** (Ctrl+Shift+G, or click "Git" at the top of the side panel)
is for the repository the working directory is in: the folder the Files tab
shows (with several folders in the session, see Sessions, the one the file
in front is in). Choose another folder there and git follows. (Before the panel has
ever been opened, that is the project of the file in front.) A file open
from outside that repository gets no marks and no blame. From the top:

![a hunk staged, a message written, and the commit made](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/commit.webp)

- The branch, with how many commits it is ahead (↑) of and behind (↓) the
  branch it follows.
- The commit message, a field that has the keyboard when the tab opens;
  Tab goes between it and the list below. Enter starts a new line and
  Cmd+Enter commits. The field grows with the message (to a third of the
  tab, then it scrolls), and the arrows, Home and End move about in it.
  Past the 50th column of the first line, and the 72nd of the others, the
  text is muted: git's usual widths for a summary and a body. While a
  merge, a cherry-pick or a rebase has stopped (for conflicts), an empty
  field is given the message git wrote for its commit ("Merge branch
  'main' of …", its comment lines left out), to commit with or change;
  given up, the field is emptied again if it was not changed.
  A commit the repository's pre-commit hook stopped (git's own hook, or
  the pre-commit framework's, Husky's, Lefthook's) keeps its message, and
  what the hook said opens in a tab of its own, each check's line coloured
  as it went (pre-commit's Passed, Failed, Skipped). A hook that fixes
  what it finds (a formatter, trailing whitespace) has changed the files
  already: "Git: Re-stage the hook's fixes and commit again" (`\` g k)
  stages the files the commit was of again, with those changes, and
  commits with the same message.
- **Commit**, which says what it will commit: "Commit 3 staged" with files
  staged, "Commit all 54 changes" with none (every change to files git
  already knows), "Stage to commit: 7 new" with only new files git does
  not know yet. **Amend the last commit** makes the last commit again
  with what is staged: with the field's words as its message, or, with the
  field empty, its own message; with nothing staged and the field empty it
  puts the last commit's message in the field to change first (then Amend
  again). A commit already on the branch it follows is asked about first,
  as pushing it again needs `--force`. Then **Pull, Push, Fetch, Stage all
  (with new files), Stash, New branch…, New tag…** and **Blame**, each a row
  that Up and Down reach. **Stash**
  puts the changes to files git knows away (files it does not know stay);
  a right click on it also has **Stash, with the new files too** (`stash
  -u`) and **Stash, keeping what is staged** (`--keep-index`), and on Stage
  all, **Unstage all**. A new tag is made on the commit checked out. While
  one runs its name shows there, with Cancel; the marks beside the lines,
  blame and the rest go on meanwhile (a push waiting on the network or on
  a password runs on a thread of its own). A branch that follows nothing
  yet is pushed under its own name to `remote.pushDefault`, the only
  remote, or `origin` (the row says which; with several and none of
  those, which is asked), and follows that from then on. With no remote at
  all, Push asks for [one](#remotes) and then pushes there. A push the server
  turns down because its branch has commits this one has not (after an
  amend, a fixup or a rebase here) offers a **force push with a lease**
  (`--force-with-lease --force-if-includes`: it stops if the server has
  commits not fetched here), or a pull first; a right click on Push, and
  "Git: Force push (with lease)", ask for one directly. Pull, Push
  and Fetch are offered only where there is a remote, and Amend, Stash and
  New tag… only once there is a commit; until then the branch is listed as
  having "no commits yet". How it went
  (or git's complaint, if it did not) appears on the line below. A folder
  that is not a repository gets a row that makes it one.
- **Conflicts**, **Staged** and **Changes**: the files, each with git's
  letter for what happened to it, in git's colours (changed, added,
  removed). Click `+` at the end of the row picked or under the mouse to
  stage the file and `−` to unstage it. Pick a file to get **Stage / Unstage**,
  **Discard** (throws away what is not staged, after asking), **Diff** and
  **Open**; a double click opens its diff.
- **Stashes**, when there are any: newest first. Pick one to **Show** it
  (its diff, in a tab), **Pop** it (`p`: back into the files, and gone from
  the list), **Apply** it (`a`: back, and kept) or **Drop** it (Delete,
  after asking). One that does not go back cleanly leaves its conflicts
  under Conflicts, as a merge does, and is kept.
- **Branches**: the one checked out is starred. Pick another for **Switch**,
  **Merge** (into the one checked out), **Rebase onto** (`r`: the branch
  checked out is rebased onto it, after asking) and **Delete**; a double
  click switches. Where changes not committed are in the way of a merge or
  a rebase, it offers to stash them, do it, and put them back; a branch git
  will not delete, as its commits are not merged, it offers to delete anyway. Switching to a branch on the server makes a local one that
  follows it. `h` on a branch shows its commits under History instead
  (History then says whose they are), and `h` again goes back.
- **Tags**, when there are any, folded to start with (click the heading):
  newest version first ("v1.10" before "v1.9"). Pick one to **Show** it, **Push** it (`p`: to the server the
  branch follows, or `origin`) or **Delete** it here (after asking).
- **Worktrees**, when the repository has another than this one: this one
  first (marked), each with its branch and where it is. Enter on another
  opens it as a folder is opened to work in (the side panel, the Git tab
  and the rest follow it): its session comes back, or, the first time, the
  tabs open here go there, each file at its place in that tree (one it
  does not have closes; one with changes not saved stays, as with any
  folder). Backspace removes it, after asking (its branch stays).
  "Git: New worktree…" makes one for a branch, beside the repository and
  named after it and the branch (`blit-feature` for `feature`), the branch
  made from the one checked out if there is none, and opens it as Enter
  does. A git command that fails leaves why in the Git tab (git's
  `fatal:` or `error:` line).
- **Submodules**, when there are any: each one's path, how it stands (●
  as the repository wants it, `+` at another commit, ○ not checked out,
  `U` in a conflict) and its commit. Enter opens one that is checked out as
  the folder worked in; `u` (and "Git: Update the submodules") checks them
  all out at the commits the repository wants, the ones in them too.
- **History**: the last hundred commits (scrolled to its end, the next
  hundred, and so on: **More history…**), as a graph: before each, the
  lanes of the lines of descent it is on, worked out from the commits'
  parents (a branch meeting the line it started from, a merge's other
  parent joining), each in a colour of its own; beside it, the branches
  and tags that point at it (the one checked out bold, the server's
  quieter). A double click shows one, with its diff, and `f` opens [its
  files as a folder](#a-commits-files-as-a-folder). While History shows
  another branch's commits, `c` cherry-picks the one picked onto the branch
  checked out. `v` (or "Git: Revert a commit…", `\ g - r`) takes the commit
  back with a new one (of a merge, what it merged into the branch it was
  made on, asked first), and `y` copies its whole hash, as it copies a
  branch's name; on the branch checked out, `i` rebases from that commit on,
  interactively (below). "Git: History of all branches" shows every
  branch's commits together (again: the one checked out's), and "Git:
  Search the history…" lists those whose message or author has the text
  in it, any case, or that changed it as a path, newest first and without
  lanes (nothing searched for: all of them again).
- **Searching the changes.** "Git: Commits that added or removed text…"
  (`\ g S`, git's pickaxe, `git log -S`) asks for the text (what is
  selected is there to start with) and lists the commits that changed how
  many times it appears: added it, took it out, or moved it between files.
  "Git: Commits whose changes match a regular expression…" (`\ g X`,
  `git log -G`) lists those with a changed line that matches. Each row has
  the commit's short hash, date, subject and author; Enter shows the
  commit with its diff.
- **Searching another revision.** "Git: Search in files at a revision…"
  (`\ g x`, `git grep`) asks for the revision (`HEAD~1` to start with; a
  branch, a tag or a hash), then the text, looked for as it stands (small
  letters match either case). The lines found are listed with their files
  and numbers; Enter opens the file as it was at that revision, read only,
  at the line.

![History as a graph: branches side by side, merged back and tagged, a commit open beside it, and the history being searched](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/gitgraph.png)

From the keyboard: Up and Down (or `j` and `k`) pick, Enter does the usual
thing with what is picked (a file's diff, switch to a branch, show a
commit, a stash or a tag), `o` opens the file and `m` merges the branch,
Right stages and Left unstages, Delete discards a file's changes or deletes
a branch, a stash or a tag, Cmd+Enter commits, Cmd+R looks again, Esc goes
back to the text. The line at the bottom says the keys for what is picked.
The command search has them too: "Git: Commit", "Git: Pull", "Git: Push",
"Git: Fetch", "Git: Stage all", "Git: Stash", "Git: Pop the latest stash",
"Git: New branch…", "Git: Switch branch…", "Git: New tag…", "Git: Rebase
onto branch…", "Git: Cherry-pick a commit…", "Git: Continue the rebase or
cherry-pick", "Git: Stage the change at the cursor", "Git: Unstage the
change at the cursor", "Git: Diffs in two columns or one", "Git: The
file's history", "Git: The history of the lines chosen", "Git: History of
all branches", "Git: Search the history…", "Git: Rebase interactively
onto…", "Git: Merge the file's conflicts", "Git: Resolve the simple
conflicts", "Git: Take all theirs in the merge", "Git: Take all yours in the
merge", "Git: Revert a commit…", "Git: Skip the commit the rebase stopped
at", "Git: Clone a repository…", "Git: Compare the file with…", "Git: New
worktree…", "Git: Update the submodules" and "Git: Pull requests…"; and the Git tab's own,
on the file or branch in front or asked for: "Git: Abort the merge,
rebase or cherry-pick", "Git: Delete a branch…", "Git: Discard the file's
changes", "Git: Unstage all", "Git: Apply a stash…", "Git: Pop a stash…",
"Git: Drop a stash…", "Git: Show a stash…", "Git: Stash including new
files", "Git: Stash, keeping what is staged" and "Git: Force push (with
lease)" (in the menu under `\g$`, the stashes, and `\g-`, force /
undo).

### Choosing a commit, a branch or a tag

Every action that needs one asks with the same list: comparing, browsing,
fixing up, reverting, rebasing, merging, switching, cherry-picking,
bisecting, saving patches, reviewing in call order and searching at a
revision. It has the branches (the one yours follows first), the tags, then
History's commits, and above them the few you chose last, for as long as
blit runs. Each action lists only what it can take: a fixup, say, only
commits. Beside the list, or under it in a narrower window, are
the message (its first lines) and the files of the one the choice is on.

Anything else git takes can be typed: `HEAD~3`, `main^`, a hash, or an older
commit than History has read. In place of the
rows the list then says that Enter takes it as it is typed, and the preview
shows which commit that is. In a
[Jujutsu](#jujutsu) repository the list has its bookmarks and changes, and
takes its revisions (`@-`).

### Comparing with any revision

"Git: Compare the file with…" opens a diff
tab of the file as it is now against the [commit, branch or tag
chosen](#choosing-a-commit-a-branch-or-a-tag), or HEAD.

### The whole project's diff

"Git: Show all the changes" opens every
change not committed (staged or not, against the last commit) in one diff
tab: the files changed and how much, then each one's hunks. "Git: Compare
the project with…" does the same against a branch, a tag or a commit (the
files as they are against it), and "Git: Compare the branch with…" shows
what the branch checked out has committed since it left another (`git
diff main...HEAD`; the branch it follows is offered first). In these tabs
(and a commit's), Enter on a file of the list goes to its diff below, and
Enter on a hunk's line opens the file at that line as it is now (a line
taken away: the line after where it was). Files git does not know yet are
not in them.

### Bisect

Which commit broke something, found by halves. On a commit
in History, `b` starts a bisect with it as the bad one, and `g` with it as
good and the commit checked out as bad ("Git: Bisect: start" asks which
commit is bad, the last one to begin with, and then which was good). While it runs, History is the bad commit's, each commit
marked: ✗ bad, ✓ good, `~` skipped, and `?` the one git has checked out
to try; its heading says which that is and how many commits may still be
the first bad one. The Git tab's rows mark the commit checked out
**Good**, **Bad** or **Skip** (one that cannot be tried), and in History
`g`, `b` and `s` mark the commit picked; git then checks out the next to
try, and what it said is on the line under them. **Bisect run…** has a
command decide each commit (`git bisect run`): a task of the folder's
(run from the folder, as the Build tab runs it) or a command typed (run
by `sh` at the top of the repository), decided by its exit status (0
good, 125 skip, any other bad), or by the benchmark results it writes,
compared with a run kept (above, under Benchmark results, the same way:
a commit is bad where any benchmark is slower beyond the noise; one whose
run fails or writes no results is skipped; only for a repository on this
machine). It asks for the task, what decides, and for benchmarks the run
kept and the file the task writes. Once the first bad commit is found it
is said, and opens in its commit's tab. **End bisect** goes back to where
it started. The command search has "Git: Bisect: start", "…: the commit
checked out is good", "…is bad", "…: skip the commit checked out", "…:
run a task or a command…" and "…: end".

## Jujutsu

A folder kept with [Jujutsu](https://jj-vcs.github.io/jj/) (`jj`) works in
the same tab, with Jujutsu's own actions: blit runs the `jj` program as it
runs git, and it needs jj 0.38 or newer. A folder with both (`jj git init
--colocate` keeps git's own folder beside Jujutsu's) shows Jujutsu's view.
Where jj is not installed, or is too old, the tab says so and shows git's
view of the folder, if there is one.

From the top, the tab has:

- The bookmark nearest to the change you are working on, with how many
  commits it is ahead of (↑) and behind (↓) its server's, and the change's
  own id.
- The message: the description of the change. Cmd+Enter commits: the change
  is given the message, and a new, empty one is started on it.
- **Commit** takes everything that is changed, as nothing is staged in a
  Jujutsu repository. **Describe the change** saves the message and stays on
  the change. **New change** starts another on it, and **Squash into the
  parent** moves what it changes into the one before.
- **Fetch** and **Push**, where there is a server. Push sends the bookmark
  named at the top, and follows it on the server from then on. With no
  bookmark near, it makes one for the change, as `jj git push --change`
  does. A right click on Push has **Push the change as a new bookmark** for
  when there is one, and sends the deletion of bookmarks deleted here.
- **Move NAME to this change** (or to its parent, when this one is empty)
  shows when the bookmark was left behind: a bookmark does not go along with
  new changes as a git branch does.
- **New bookmark…** and **New tag…** name the change, or its parent when it
  is empty.
- **Undo** and **Redo**, each saying what it takes back or does again.
- The files changed, the bookmarks, the tags and the history, which shows
  the changes that may still be rewritten and all they are made on. In it
  `@` is the change you are working on and `◆` one that may not be rewritten
  (it is on the server's main branch, or tagged); one with a conflict, or
  with nothing in it, says so.

Each row has its keys, which the foot of the tab lists, and a right click
offers the same by name:

| Row | Keys |
| --- | --- |
| A file | Enter its changes, `s` squash them into the parent, Backspace discard them, `i` ignore a new one, `o` open it |
| A bookmark | Enter a new change on it, `m` merge it with this change, `r` rebase this change onto it, `b` move it here, `h` its history, `y` copy its name, Backspace delete it |
| A change in the history | Enter show it, `n` a new change on it, `e` edit it, `s` squash it into its parent, `r` rebase this change onto it, `b` move the bookmark there, `c` copy it under this change, `v` revert it in a change under this one, `y` copy its id, Backspace abandon it |
| A tag | Enter show it, `p` push it, Backspace delete it |

**Undo takes back an action and keeps your edits.** `jj undo` puts the
files back to how they were before the action, and what you typed since goes
with it. blit's Undo puts back the repository, then puts the files you
edited since into the change again. Undo again goes one action further back,
and Redo goes forward. A push is not undone, as the server keeps it.

A merge or a rebase always finishes: what conflicts is kept in the change,
its files marked in the list, and you settle it when you want to. Enter on
one opens it in [three columns](#merging), and saving is all it takes.

The marks beside the lines, their old text and **Revert this change**
compare with the change's parent. Blame, diffs, a file's history and the
comparisons work as in a Git repository. Where one asks for a commit, its
list has the bookmarks and the changes, with each one's message and files
beside it; or type a change's id, a bookmark, or anything else `jj` takes as a revision, such as
`description(substring:"parser")`.

The command search has "Jujutsu: Describe the change", "Jujutsu: New
change", "Jujutsu: New change on…", "Jujutsu: Edit a change…", "Jujutsu:
Squash the change into its parent", "Jujutsu: Rebase the change onto…",
"Jujutsu: Abandon a change…", "Jujutsu: Undo", "Jujutsu: Redo", "Jujutsu:
Move the bookmark here", "Jujutsu: Push the change as a new bookmark" and
"Jujutsu: Push the bookmarks deleted here"
(`\ g @` in the command menu). The commands named for Git do what Jujutsu has
for them: Commit, Push, Fetch, Merge, Rebase and Undo work, and "Git: Where
HEAD has been (reflog)…" shows jj's log of operations.

What Git alone has says so and names Jujutsu's own way: staging, stashes,
fixups, an interactive rebase, bisecting, worktrees and submodules. The
history of chosen lines and patches come from git, and need git's folder
beside Jujutsu's.

New files are part of the change at once, unless `.gitignore` leaves them
out. One too large for jj (`snapshot.max-new-file-size`) or left out by
`snapshot.auto-track` is listed as new, and `s` on it tracks it.

## A file's history

"Git: The file's history" opens a tab of the
commits that changed the file in front, newest first, followed through
renames, each with its change; "Git: The history of the lines chosen" does
the same for the lines selected (or the cursor's line), as `git log -L`
follows them back. Enter on a commit there shows all of it.

## A commit's files as a folder

"Git: Browse the files of a commit…" (`\ g ^`) lists the commits, branches
and tags (anything else git takes, `HEAD~3` say, can be typed) and opens the
one chosen as a folder beside the project, with nothing checked out. In the
Git tab, `f` on a commit, a branch, a tag or a stash does the same, and so
does its menu's **Browse its files**; on a change of Jujutsu's too. The
folder stays until it is taken out as any added folder is ("Remove a folder
added beside the project…"), and is there again the next time the project is opened.

- **In the file tree** its folders open and shut as the project's do, its
  files open in tabs, read only, and a program in it opens in the
  [inspector](binaries.md).
- **Go to file** (Cmd+P) and **Search in files** (Cmd+Shift+F) look through
  the commit while a file of it is in front, or when they are opened from its
  folder's menu (**Search in this folder**); from a file of the project, the
  project. What `.gitignore` names is not left out: it was committed.
- **Compare two folders…** (`\ f F`) takes it as either side, against the
  project, another commit or a folder of either
  ([how](files.md#two-folders)).

It is never written to: making, renaming, moving and deleting files in it,
and saving one, are refused, and say so. No language server, build or
terminal runs in it, and the Git tab stays the project's.

It has an address, which "Open a file…", "Open a folder…" and the command
line take: `git://REVISION/PATH` for the repository blit is in,
`git://REPOSITORY@REVISION/PATH` for another (a branch's or a tag's name is
looked up again as it moves):

```bash
blit git://v1.2/src/main.c
blit git://~/code/other@main/README.md
```

The files are read from the repository as they are asked for, a few at a
time; one of 50,000 files is listed in well under a second. Submodules are
empty folders, and with Git LFS a file is the pointer that was committed.

## Cloning a repository

"Git: Clone a repository…" (`\ f +`) asks for its address (a URL, ssh's
`git@host:owner/name.git`, a path; the `git clone` before it, copied with it
from a page, is left out), then for the folder to put it in: beside the
folder open, to start with, or any other, a new one too. `git clone` runs in
the build panel's terminal, on the machine that folder is on, where its
progress shows and it asks for a password if it needs one. The repository is
opened once it is there; if you have typed or gone elsewhere by then, a
message offers **Open it** instead. An address with a token in it is not
kept among the answers blit remembers, nor written to the network log.

## Remotes

"Git: Remotes…" (`\ g G O`) lists the repository's remotes, each with its
address (and the one it pushes to, where that is another); the one chosen
is fetched, its address copied or changed, renamed, or removed (asked
first: the server keeps all it has). "Git: Add a remote…" (`\ g G A`) asks
for a name (`origin` for the first, `upstream` for the second, or any
other) and an address, and offers to fetch it. In a Jujutsu repository `jj
git remote` does the same. An address with a password or a token in it is
shown without it, and is not kept among the answers blit remembers.

## Merging

A merge or pull that conflicts leaves the files under
Conflicts and "merging" beside the branch. Enter on one (or "Git: Merge the
file's conflicts" in the file) opens it in a merge tab of three columns:
theirs (what is merged in), the result, and yours (the branch checked out),
merged line by line from git's three versions of it. What only one side
changed is taken from it, the same change by both once; where both
changed the same lines, or lines next to each other's, there is a
conflict, red, between git's markers in the result. On a conflict `t` takes
theirs, `y` yours, `b` both (yours first; `B` theirs first) and `x` opens
it again; where the two sides' changes only touch (git calls those
conflicts too) `e` takes each side's, and `a` (or "Git: Resolve the simple
conflicts") does that for all of them. `T` takes theirs for every conflict in
the file and `Y` yours, those settled already too ("Git: Take all theirs in
the merge", `\ g <`; "Git: Take all yours in the merge", `\ g >`): for a lock
file or a generated one. What the result has of each side is
green, what it leaves muted. `]` and `[` go to the next conflict and the one
before. Cmd+S writes the result to the file (with any conflict still open
between markers), in the encoding the file is in, and, once none is, stages
it. Where the file's encoding cannot write all of the merge (theirs has a
`€`, and the file is in Latin-1), blit asks whether to save it as UTF-8. A file that was settled by
hand before the tab was opened (no marker left in it), or that changed since,
is not written over without asking. Then commit; or **Abort merge**.

In a rebase git has the two sides the other way around: yours is the branch
you rebase onto, and theirs is your own commit, being made again on top of
it. The columns' titles say so, with the branch and the commit ("Yours:
main, which you rebase onto", "Theirs: your commit 1a2b3c4 Fix the parser").

`c` ("Git: Show or hide the merge's common ancestor", `\ g |`) shows a
fourth column before the others: the common ancestor, the lines as they
were before either side changed them. A wide tab (132 columns of text or
more) has it from the start.

A file edited since git wrote its markers (a conflict settled by hand, a
line changed beside them) is merged from the file as it is, so that what
was done there is kept. The markers may be in any of git's styles
(`merge.conflictStyle`): `merge`, or `diff3` and `zdiff3`, which have the
ancestor's lines between them too; a conflict left open is written back in
the style the file has. "Git: Merge the file's conflicts" also opens a file
git has no conflict for, committed with its markers in, written by another
program or in no repository at all, from its markers alone: there Cmd+S
saves and stages nothing, and where the markers leave the ancestor out its
column says so.

![a merge stopped for conflicts, in three columns: theirs, the result, and ours](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/merge.png)

## Rebasing interactively

"Git: Rebase interactively onto…" (the branch
followed is its list's first) or `i` on a commit in History opens the to-do as
text, as git's own editor would: a line a commit, oldest first, each an
action, the short commit and its subject (`pick 1a2b3c4 Fix the parser`).
It is edited as any text is: the action changed by its word or its letter
(`p` pick, `r` reword, `e` edit, `s` squash, `f` fixup, `d` drop), lines
moved (Alt+Up and Alt+Down) or taken out (a commit whose line is gone is
dropped), and `exec` (`x`) and `break` (`b`) lines added. A reword line
whose subject is changed there gives the commit that subject, the rest of
its message kept. On a line, Alt+P, Alt+R, Alt+E, Alt+S, Alt+F and Alt+D put
that action in one key (Alt+R asks for the new subject). Lines starting
with `#` are not read. Cmd+S (or `:w`) starts the rebase; a line that
cannot be read is said (*line 3: "pik" is not something a rebase does*,
*no commit 9f9f9f9 in this rebase*, a squash with nothing before it) and
nothing is started. It stops where it was told to, or at a conflict, as
below.

## Fixups

"Git: Fix up a commit with what is staged…" (`\ g F`) lists the
branch's recent commits; the one chosen gets a `fixup!` commit of what is
staged (`git commit --fixup`). "Git: Squash the fixups into their
commits (autosquash)" (`\ g a`) then folds every `fixup!` and `squash!`
commit into its commit, with `git rebase -i --autosquash` onto the branch
followed (or from the first commit), without opening the to-do.

A rebase, a cherry-pick or a revert that conflicts, or a rebase told to
stop, stops with "rebasing", "cherry-picking" or "reverting" beside the
branch: change or settle the files (a merge tab settles a conflict here too)
and stage them, then **Continue rebase** (or **Continue cherry-pick**,
**Continue revert**), or give it up with **Abort rebase** (**Abort
cherry-pick**, **Abort revert**). **Skip this commit** (or "Git: Skip the
commit the rebase stopped at", `\ g - s`) goes on without the commit it
stopped at, after asking: what was done to settle its conflicts is lost. A
rebase told to stop after a commit (`edit`, `break`) has none to skip.

## Absorbing fixes

"Git: Absorb staged fixes into their commits…" (`\ g +`) finds the
commit each staged change belongs to, so that a review's fixes can be
staged together and go where they should have been from the start. The
**Absorb** tab shows them before anything is changed: a commit after
another, each with the changes that go into it, then what stays staged and
why. In it, `x` leaves the change at the cursor out (or takes it in again),
Enter goes to the change in its file, or shows the commit, and `a` absorbs
them.

A change belongs to the commit that wrote the lines it changes; one that
only adds lines, to the commit whose line it is beside, or that took lines
out there. It is unclear, and stays staged, when those lines are of several
commits, or older than the branch. A new, deleted or binary file, or a
change of mode, stays staged too.

Only the branch's own commits are changed: those since the last merge that
are on no server's branch but the branch's own copy, nor on `main` or
`master` here (the last 200 at most). Where some are pushed already the
tab says so, and `a` asks first, as pushing them again needs a force push.

The commits are written again with their fixes in them: their authors,
dates and messages are kept, and they are signed if `commit.gpgsign` is
set. The files and what else is staged are not touched, so nothing can
conflict and no hooks run. "Git: Undo the last git action" (`\ g U`) puts the
branch back, with the changes staged again.

## Comparing two versions of a branch

"Git: Compare two versions of the branch, commit by commit…" (`\ g =`)
shows what a rebase, an amend or absorbed fixes did to a branch. It lists
the versions to compare the branch checked out with: the branch it follows
(what was pushed), where the branch was before (its reflog), and the other
branches. Any two can be typed instead, as `OLD..NEW`; one alone is
compared with the branch checked out.

The **Versions** tab pairs the commits of the two, as `git range-diff`
does: `=` the same, `!` changed, `-` gone, `+` new, each with its place and
its hash in both. Under a changed one is how its patch differs: the first
sign is what changed between the versions, the second the commit's own.
Enter opens or closes that, or shows a commit that has none; `s` shows the
commit. Each version is compared from where it left the branch both were
made from (the server's default branch, or `main`), so the commits a rebase
brought along are not listed. Merges are left out.

## Building two versions in copies

"Git: Build and test two versions in copies…" (`\ g 2 b`) answers whether
a change broke something without a checkout, a stash or a wait. It asks for
a base (a commit, a branch or a tag), for what to hold against it (the files
as they are now, those git does not track too, or another commit), and for
the two commands. They are proposed from the project's files (CMake as its
newest build folder is configured, Cargo, Go, Meson, make, pytest), then
from the last run. In them, `{build}` is the copy's own build folder,
`{jobs}` how many jobs it may use (half of the machine's), and `{junit}` the
file a JUnit report goes in. With a report, blit counts the tests and names
those that fail; without one it goes by the exit status.

Each version is copied into a folder of its own in blit's cache, then built
and tested there, one after the other. The project is only read: its files,
its index, its branches and its worktrees stay as they are, and it can be
worked in meanwhile, as both copies are made first. Each is the commit
it was as the run began, wherever its branch goes. What runs in a copy can
write in that copy's folders and nowhere else, and reaches neither the
network nor a board. So a build that downloads its dependencies has to
have them already. A folder that is not trusted is asked about before
anything is copied.

The **Comparison** tab (`\ g 2 s` shows an earlier one) says how each
version ended: it does not build, tests failed (and which fail only in the
second), its tests could not be run at all, it took too long (an hour a
command), or all went well. Enter opens a command's output, `x` stops it,
`r` runs it again (the files as they are then, where it was made of them),
and `d` takes its copies away. Nothing is taken away by itself: with eight
kept, blit asks you to remove some before it makes more. `d` removes only
what that run made. It leaves, and names, anything else in its folder.

Files that Git LFS or a partial clone has not downloaded are not fetched for
a copy. Projects on another machine, and Jujutsu repositories with no `.git`,
cannot be compared this way.

## Where HEAD has been

"Git: Where HEAD has been (reflog)…" (`\ g L`)
lists the reflog, newest first: each place HEAD was, when, and what put it
there (a commit, a checkout, a rebase, a reset). The one chosen offers to
show that commit, check it out (detached), move the branch back to it
(`git reset --keep`, which keeps changes not committed, or `--hard`,
which does not), or make a branch there. Moving the branch first says
which commits leave it and which come back, and asks. "Git: Undo the last
git action" (`\ g U`) undoes what the reflog's latest entry did, asking
first, as above: a commit or an amend (`reset --soft HEAD@{1}`, its changes
left staged), a checkout (the branch before checked out again), a rebase
(back to before it began), changes absorbed (their commits as they were, the changes staged), and a
merge, pull, cherry-pick, revert, reset or `am` (back to before it). Anything else is said, and left.

## Patches

"Git: Save commits as patches…" (`\ g O`) asks for the first
commit and a folder, and writes each commit from there to HEAD as a mail
(`git format-patch`). "Git: Apply a patch or a mailbox…" (`\ g I`) takes a
file: a mailbox (one `git format-patch` or a mail program wrote) is
applied as commits with `git am --3way`, keeping their authors and
messages; a plain diff is checked first and applied to the files with `git
apply`. Either may be up to 256 MB; one that cannot be read whole is not
applied at all. A mailbox that stops at a conflict stops as a rebase does;
"Git: Stop applying the mailbox (am --abort)" gives it up.

Saved patches can be sent by mail: the message that says they are saved
has **Send by mail…**, and "Git: Send patches by mail…" (`\ g G e`) asks for
a folder of them (every `*.patch` in it, by name). Who they go to is asked
for, a comma between two (`sendemail.to` to start with, or whom the last
ones went to), then who gets copies. `git send-email` sends them, from the
machine the repository is on, the way git is set up there
(`sendemail.smtpServer` and the like: `git help send-email`). It adds the
people a patch names (its author, `Cc:` and `Signed-off-by:` lines), so
blit first has it say, with nothing sent, who each mail would reach, and
asks with all of them shown. If it stops part of the way, blit says how
many had gone. On most systems it is a package of its own (`git-email`).

A patch file (`.patch`, `.diff` or `.rej`) can be edited by hand: as it is
saved, each hunk's heading (`@@ -12,3 +12,4 @@`) is made to count the lines
under it as they are now, and the hunks after it in the file are moved by as
much, so that git does not call the patch corrupt. Headings already right
are left alone, white space at the ends of its lines is never trimmed, and
undo takes the counts back too. `blit.opt.git.recount_patches = false`
leaves the headings as they are typed. Whether the lines it names are in
the file it is for is still the patch's own affair.

### Editing a hunk

In a file's diff tab, of its changes or of what is staged, `e` opens the
hunk the cursor is in as text in a tab of its own ("Git: Edit the hunk, then
stage it", `\ g ~`, does so from the file too, at a change that is saved),
to stage something other than what the file has, as `git add -p`'s `e` does.
A line to be added starts with `+`, one taken away with `-`, one that stays
with a space. Cmd+S (or `:w`) stages it; the file itself is not touched. A
staged hunk edited so is staged as it reads then.

An edited hunk always applies, whatever was typed in it: a line of the file
that the edit lost stays in the file, a context line typed over is that line
changed, and a line with no sign before it is added; blit says how many
lines it put right. The heading's numbers need no care: they are counted
again.

## Git's difftool and mergetool

`blit --diff A B` compares two
files as "Compare with another file…" does (two folders as "Compare two
folders…" does; see [Comparing files](files.md#comparing-files)) in the blit running, and waits until that tab is closed;
a third name, the file's own, is shown in place of git's temporary names.
`blit --merge LOCAL REMOTE BASE MERGED` opens the three in a merge tab, as
a conflicted file's (theirs, the result, yours, with the same keys: t, y,
b, e, a, ] and [), and Cmd+S writes the result to MERGED; closing the tab
hands it back to git. Nothing is staged: `git mergetool` does that.

```sh
git config --global diff.tool blit
git config --global difftool.blit.cmd 'blit --diff "$LOCAL" "$REMOTE" "$MERGED"'
git config --global merge.tool blit
git config --global mergetool.blit.cmd 'blit --merge "$LOCAL" "$REMOTE" "$BASE" "$MERGED"'
git config --global mergetool.blit.trustExitCode false
```

`git difftool -d` hands it two folders, compared as above.

## Pull requests

**Pull requests** go through GitHub's own command, `gh`, signed in as it
is (`gh auth login`, or a token [kept in the keychain](remote.md#tokens-in-the-keychain)),
in the repository it takes this one to be; those on a Gitea or a Forgejo
go through [its own API](#gitea-and-forgejo), with the same commands and
tabs. "Git: Pull
requests…" lists the open ones (number, title, author, branch, and a draft
or a review's verdict), and at the end **Closed and merged pull requests…**,
which lists those, the most lately changed first; "Git: Open a pull request
by number…" opens the tab of one that is in neither list. The one chosen
offers:

- **Check out**: its branch, made or brought up to date by `gh`, and its
  comments asked for: each comment on a line then shows after that line in
  the file (◆, who, its first line, and how many answers it has). One on a
  line the pull request takes out is not shown in the file, which no longer
  has that line; it is in the list below, marked "(taken out)".
- **Show the changes**: its diff, as GitHub has it, in a tab coloured as a
  diff.
- **The comments on its lines**, as threads (each answer under what it
  answers); one chosen is gone to (its file, at its line, if it is still
  there) or answered (the answer goes to its thread).
- **Approve**, **Ask for changes…** (what should change asked for) and
  **Comment…**.
- **Merge…**: a merge commit, squashed, or rebased, then asked about; its tab
  then says that it is merged. (One closed or merged offers no merge, no
  approval and no asking for changes.)
- **Open it in a tab**: the pull request's tab, as Markdown: its title, who
  wants what merged into what, its state, the review's verdict, how much
  it changes and whether it merges cleanly; its description; its checks,
  each marked; its files; its conversation; and its review threads (each
  line's comments, answers under them). Enter on a check opens its CI run
  (below); on a file, its diff in blit's own diff tab, against where the
  pull request branches from its base (both fetched as the tab opens, the
  pull request's head as `refs/blit/pr/N`); on a review thread's comment,
  what can be done with it (go to its line, answer it); and on its address,
  its page in the browser.
- **Open it in the browser**: its page.

With a pull request's tab open (in front, or the last one opened), Command
search has **Git: Comment on the pull request…**, **Git: Approve the pull
request**, **Git: Ask for changes to the pull request…** and **Git: Merge
the pull request…** (a merge commit, squashed, or rebased). **Git: Add a
line comment to the pending review…** keeps a comment on the line the
cursor is on in a file of the repository (listed in the tab under "Pending
review"). The line is looked for in the pull request's own version of the
file, wherever it is there; one it does not have as it is here (another
branch is checked out, or the line was changed) is not commented on, and
what was typed is offered again at the next. **Git: Send the pending
review…** sends them all as one review, with its verdict (a comment, an
approval, changes asked for) and its own words. Each pull request has a
pending review of its own, kept until it is sent or blit quits. **Git: Open
the pull request in the browser** (`\ g G b`) opens its page, or with no tab
open that of the branch's own. **Git: Make a pull request of this branch…** asks for its title (the
last commit's, to change) and its description, and makes it, into the
repository's default branch. Where the server does not have the branch as it
is here, the question that is asked first says so, with how many commits it
is, and a yes pushes it (under its own name, which it then follows) before
the pull request is made. A push that is refused says why, in the server's own
words where it has some, and no pull request is asked for; the title and the
description are kept for the next time, until blit quits. The default branch
itself is not pushed: make a branch for the change. (In a Jujutsu repository,
push the bookmark from the Git tab first.) The Git tab's
branch line names the branch's pull request and its checks (`#12 ✓3 ✗1
●1`: passed, failed and not over yet, skipped and cancelled ones left out),
asked of `gh` in the background (again a minute later, or when the
branch changes), for a repository whose remote is on GitHub, or of the
server itself on a Gitea or a Forgejo. On a GitLab it names [the merge
request and its pipeline](#ci-on-the-status-bar).

## Issues

**Issues** go through `gh` too. "Git: Issues…" lists the open ones (number,
title, who opened it, its labels and how many comments), and at the end
**Closed issues…**, which lists those (as does the command of that name,
`\ g G I`); "Git: Open an issue by number…" (`\ g G #`) goes to one that is in
neither list. The one chosen
opens its tab, as Markdown made readable: what it is, who opened it, its
state and date, labels, who it is for and its milestone, its address, then its
description and its conversation. With an issue's tab in front, **Git:
Comment on the issue…**, **Git: Close the issue…** (completed, or not
planned) and **Git: Open the issue again** do that, **Git: Open the issue
in the browser** (`\ g G B`) opens its page, and **Git: New
issue…** asks for a title and a description and makes one, its tab opened;
each is asked about first.

What posts to the server (an answer, a review, a comment) is asked about
first, by its name.
Each runs in the background; what goes wrong is what `gh` said. A
repository on another machine (a folder opened over ssh) is GitHub's to
`gh` through its origin: `gh` runs here, pointed at it by `-R owner/name`,
and a pull request is checked out there by git: its head fetched as the
branch `pr-N`, which is brought up to date the next time, unless it has
commits of its own. Issues are GitHub's only: in a
repository whose origin is elsewhere, that is said.

## CI runs

**CI runs** go through `gh` too (Gitea's and Forgejo's Actions through
[their own API](#gitea-and-forgejo)). "CI: Show the runs" lists the latest
of the branch checked out, the newest first: ✓ passed, ✗ failed, ⊘ cancelled
or skipped, ● running, ○ waiting, with the workflow and its number, the
commit's title, the branch, what started it and when. Two keys change what
is listed, and change it back when pressed again: **Option+A** (Alt+A on
Linux) lists the runs of all branches, and **Option+F** (Alt+F) only those
that failed or ran out of time. Both may be on at once, and what is typed
stays.

The run chosen opens a tab of its jobs and their steps, each marked, with
how long it took (or has been running), the cursor on the first failed job.
Where a job took longer than its steps together, the rest is a line of its
own, *outside its steps*, so that the lines under a job add up to its time.

Enter on a job (or one of its steps) opens its log as [a structured
log](files.md#structured-logs) is shown: each line with its time (UTC), its
level, its text and its *step*, the repository's files by their paths in it. All that such a log has works here: `f`
filters (`step="Set up job"`, `step=Build and level>=warning`), `v` chooses
the levels shown, `gb` groups by the column, `/` finds and `o` shows a line
whole. The level is the runner's own mark (`##[error]`) or the line's words.
Where the server does not say which step wrote a line, its time tells; a
step's times are known to the second, so a line of its last second may be
given to the next step.

The log is also read as a build's output is:
the runner's checkout (`/home/runner/work/REPO/REPO/`, macOS's
`/Users/runner/work/…`, Windows's `D:\a\REPO\REPO\`) is taken as the
repository here, so that a compiler's error on CI is a row of the Problems
tab, under "CI:" and the job, that F8 goes to in the file here; the cursor
starts on the first such line, and Enter on one goes to its place in the
file. With a run's tab in front, "Run the CI
run's failed jobs again" and "CI: Cancel the run" do that, each asked first,
and "CI: Open the run in the browser" (`\ g G u`), or Enter on its address,
opens its page.

## Workflows written here

"CI: Check the workflows (actionlint)" (`\ g G w`)
runs `actionlint` over `.github/workflows` in the output terminal, and
each of its findings (a wrong expression, an untrusted value used in a
script, a job that needs one that does not exist, and the shell scripts'
own mistakes when shellcheck is installed) is a row of the Problems tab
at its line. "CI: Run a workflow's job here (act)…" (`\ g G j`) lists the
jobs of the workflow in front (the one the cursor is in first), else of
all of them, and `act` runs the one chosen in Docker on this machine,
its output in the terminal. With no `.actrc` (yours or the project's),
act's "medium" runner images are named for it, so that it does not stop
to ask. act runs Linux jobs only: a `macos-*` or `windows-*` job is
listed and says so. (Tested against actionlint 1.7 itself and, by hand,
act 0.2 with a local image.)

A run's **artefacts** are listed under its jobs, with their sizes (an
expired one says so). Enter on one asks before downloading it, then `gh run
download` brings it into blit's cache (`ci/RUN/NAME`), already taken out of
its zip; asked again, it is not downloaded again. What blit reads in it is
read, the runner's paths in it taken as the repository's here: SARIF
(`.sarif`, `.sarif.json`) into the Problems tab under "CI:" and its name,
JUnit reports (`.xml`) into the Tests tab, each test that is one of its
marked as it went on CI, and coverage files of every kind blit loads (lcov's
`.info` and `.lcov`, Cobertura's XML, coverage.py's JSON, gcov's JSON and
`.gcov`) as the coverage of the project's files, shown as a run's with
coverage is. Its tab says what was read, names the tests that failed, and lists its files, each
a line Enter opens (a zip or tar among them opens as a folder in Files).

## CI on the status bar

On a branch with a pull request, the status bar
shows its number and its checks as the Git tab does (`#12 ✓3 ✗1 ●1`, in
red while one has failed), asked of `gh` once a minute; a click opens the
pull request. On a GitLab it shows the branch's merge request and how its
latest pipeline went (`!7 ✓` passed, `✗` failed, `●` not over yet, `○`
waiting for someone to start it, `⊘` cancelled or skipped), or for a branch
with no merge request the branch's pipeline (`CI ✗`), asked of `glab`; a
click opens the pipeline. "Git: Read the
failed CI jobs' logs into Problems" (`\ g G f`) reads the log of each
failed job of the branch's latest runs, as Enter on a job does, so that
their compilers' errors are rows of the Problems tab together.

**Diffs** open in a tab of their own, coloured, to read and copy from, with
the cursor on the first hunk. A file's diff is staged from there a hunk or
a line at a time: in the diff of its changes, Enter (or `s`) stages the hunk
the cursor is in, or with lines selected (Visual mode's, with Vim), just
those lines; in the diff of what is staged of it, Enter (or `u`) unstages
them. After the heading of the hunk the cursor is in, the key that does it
is shown. `]` and `[` go to the next hunk and the one before; the tab is
read again as what is staged changes, and after a hunk goes the cursor is
on the next. `|` shows any diff in two columns, the old lines on the left
and each beside the line it became on the right, with their numbers and
within a changed line what stayed the same muted; lines too long for a
column go on in the rows below. `|` again goes back to one column, and
diffs open the way the last one was turned. Two columns stage the same way:
a row selected is both its lines.

## Gitea and Forgejo

The pull requests and the Actions runs of a **Gitea** or a **Forgejo**
(Codeberg, a school's or a company's own) are listed, read, answered and
merged with the commands above, in the same tabs: blit asks the server's
own API, through `curl`, and no other program is needed. Which server is
`origin`'s: `https://HOST` for an ssh address. One whose web address is
another (a port, a path, plain http on a network of your own) is said in
init.lua:

```lua
blit.opt.git.forges["git.example.edu"] = "gitea"                              -- what it is, where its name does not say
blit.opt.git.forge_urls["git.example.edu"] = "https://git.example.edu:3000"   -- where its web pages are
```

**The token.** What is public can be read without one. To read a private
repository, and to post, make a token on the server (Settings →
Applications, with leave to read and write repositories and issues) and
keep it with **Keep a token in the keychain…** (`\ R t`), "Gitea or
Forgejo": it asks for the server's address (`origin`'s is there already),
then the token, hidden as it is typed. Each server has its own, sent to
that address only ([Tokens in the keychain](remote.md#tokens-in-the-keychain)).
Where the server sends blit on to another (a storage it keeps files in),
the token does not go along.

What differs from GitHub:

- A pull request is checked out by git: its head fetched
  (`refs/pull/N/head`) as the branch `pr-N`, which is brought up to date
  the next time, unless it has commits of its own.
- A pull request is made of a branch of `origin`'s own, which is where it is
  pushed; on GitHub it may be a fork's, pushed where the Git tab pushes.
- An answer to a line's comment is a new comment on the same line, which
  is how these servers thread them.
- Runs need Gitea 1.25 or Forgejo 16. To run them again needs Gitea 1.26
  or Forgejo 17, to cancel one Forgejo 16 or the Gitea after 1.26. An
  older one has no such thing in its API, and blit says so.
- Forgejo does not say when a job or a step ran, so its runs show no times
  and the lines of its logs no steps.
- Forgejo has no "failed jobs only": each failed job is run again by
  itself.
- In a job's log the runner's checkout (`/workspace/OWNER/REPO/`, or
  `~/.cache/act/HASH/hostexecutor/` where it runs without a container) is
  taken as the repository here.

(Met recorded answers of both only so far, never a real server.)

## GitLab

**GitLab** goes through its own command, `glab` (its sign-in or a token
[kept in the keychain](remote.md#tokens-in-the-keychain), and the
GitLab it is set up for, a school's or a company's own too). **Show the
merge requests (GitLab)** (`\ g G g`) lists the open ones; for the one
chosen: check it out, its changes in a tab, its comments (those on lines
in the quickfix list, gone to with Enter, `]q` and `[q`; every one, as
threads, on a page in the Docs tab), approve it or comment on it (each
asked first), its pipelines, or its page in the browser. **Show the
pipelines (GitLab)** (`\ g G P`) lists the latest; the one chosen opens
a tab of its jobs by stage, the cursor on the first that failed. Enter on
a job opens its log in a tab of its own, read as a build's output is, its
runner's paths (`/builds/GROUP/PROJECT/...`) taken as the repository's
here, so a compiler's error on CI is a problem in the file here; r runs
its failed jobs again and x cancels it, each asked first; Enter on its
address, or "CI: Open the run in the browser", opens its page. Where origin is
on a host named `gitlab` (gitlab.com, gitlab.example.edu), or one
`git.forges` says is GitLab's, "Git: Pull requests" and "CI: Show the
runs" come here by themselves.

## A link to the lines

"Git: Copy a link to the lines on the server" (`\
g y`) copies a link to the selected lines (or the cursor's line) as the
server shows them, at the commit checked out, so that it still points at
the same text after later commits: GitHub's `/blob/COMMIT/PATH#L2-L3`,
GitLab's `/-/blob/…#L2-3`, Bitbucket's `/src/…#lines-2:3`, Gitea's and
Forgejo's `/src/commit/…`, and sourcehut's. The remote is the branch's,
else `origin`. The notice says when the file has changes not committed
(the lines there may not be the same) or the commit is not pushed yet (the
link does not work until it is). In a blame tab the link is to that
commit's file.

## Which kind of server

blit tells GitHub, GitLab, Bitbucket, Gitea,
Forgejo, Codeberg and sourcehut by the host's name; any other host (a
school's or a company's own, `git.example.edu`) is taken for GitHub's,
the commonest form, and the link's notice says so. Say which it is in
init.lua: `blit.opt.git.forges["git.example.edu"] = "gitlab"` for one
host, or `blit.opt.git.forge = "gitea"` for every remote (`auto`, the
default, goes by the name; then `github`, `gitlab`, `gitea`, `bitbucket`,
`sourcehut`). Links to lines, "Git: Pull requests…" and "CI: Show the
runs" go by it: GitLab's through `glab`, GitHub's through `gh`, Gitea's and
Forgejo's (both `gitea`) through [their API](#gitea-and-forgejo), and the
others say that blit has no pull requests or CI runs for them.

## Compare the file by its syntax

"Git: Compare the file by its syntax
with a commit…" (`\gq`) compares the file in front, as it is, with a
commit's version of it (HEAD, or the commit, branch or tag chosen),
definition by definition as its grammar finds them (functions, classes,
modules: C, C++, SystemVerilog, MATLAB, Python and the rest). Each is
compared by its tokens, so the report (in the project's state folder,
shown) says which were only reformatted, which only had their comments
changed (a comment just above a definition counts as its), which moved
among the others (from which line), which changed (how many of their
tokens, with their lines shown, white space aside), and which were added
or removed.

## Review in call order

"Git: Review the changes in call order…"
(`\gGv`) lists the functions changed since a branch or a commit (from
another branch, the default one: the one `origin/HEAD` names, else `main`,
`master`, `develop` or `trunk`; else HEAD, what is not committed),
in chains by the calls between them: each chain starts at a function no
other changed function calls, and goes down what it calls, each test
right after the first changed function it calls. Chains that share no
call are listed as independent parts. Each function says where it is
called from outside the change (git grep's places that call it, not
declarations, and how many are in tests) and, after "Run the tests with
coverage", how many of its changed lines the tests ran. "Git: Mark a
function of the review as reviewed (on or off)…" (`\gGV`) marks one ✓: the
marks are kept for the branch, and a function's mark goes once its
changed lines change again. Calls are found by name (`name(`, or a
module's instance), so two functions of the same name are taken as one.

## A working set per branch

The files and the places in them you visit
while a branch is checked out are kept for that branch (up to 40 files
and four places in each, in the project's state folder). Checking out
another branch from blit (the Git tab, a command, a pull request checked
out) brings its set back: its files open again, the one you were last in
comes to the front at the place you left it, and the status bar says so
("On feature (from main): its working set back, 2 files"). A branch
checked out elsewhere (`git switch` in a terminal, a script) does not take
the editor away from what you are reading: a message offers the set, and
its **Bring Back** button opens it.
Go to file lists them under **This branch**. "Git: Go to a place in this
branch's working set…" (`\bWg`) lists each place, "Git: Narrow the tree
to this branch's working set (on or off)" (`\bWn`) shows only those files
and the folders that hold them (every file, on a branch nothing was
visited on yet), and "Git: Forget this branch's working
set" (`\bWf`) starts it again. Two blits open on one repository keep the
visits of both. `blit.opt.git.working_set = false` keeps
none.

## blit's own configuration

Where blit's configuration is kept in a git repository (dotfiles), the
status bar says how it stands: `config: 2 changed ↑1 ↓3` for two files not
committed, a commit to push and three to pull; `config: in sync`; or
`config: committed` where the branch follows none on a server, or one not
known here, so there is nothing to compare it with. A click on it, or
"Git: Is blit's configuration committed and pushed?" (`\ g .`), says it in
full, with the repository and the branch.

The repository is the one `init.lua` is in once its symlinks are followed
(a dotfiles manager may link the file, or the whole folder), else the one
its folder is in. Only that folder's files are counted, not the rest of
the dotfiles; ahead and behind are the branch's. Outside a repository, or
in a folder of one with nothing committed there, nothing shows.

blit only looks: it never fetches, pulls, commits or pushes here, so
"to pull" is as of your last fetch. It looks when it starts, when the
window comes to the front, when a file is saved, when a setting changes,
and when the Git tab's repository is that one and has news.
`blit.opt.git.config_status = false` leaves it out of the status bar.

## Code colours in diffs and merges

Where its file's language has a
grammar installed, a diff tab's code is coloured as that language is,
each file's lines as they were and as they are coloured on their own (a
diff of several files, each its own way). In one column every line of
code has its colours: the `+` or `-` before it, and a bar in the gutter,
green or red, say it was added or taken away. In two columns, and in a
merge tab's three, the code that did not change has its colours, and what
changed (and what a merge takes or leaves) keeps the colours that say so.
The colours are worked out on a thread of their own and come a moment
after the text; `blit.opt.syntax.enabled = false` leaves the code plain.

## Git LFS

A file Git LFS keeps that was not fetched is only its
pointer (three lines: LFS's version, the object's id, its size). blit
opens one as text, whatever its name says it is (a `.png`, a `.bit`, a
`.vcd`), and says so with the size of what it stands for. **Fetch the Git
LFS file** gets the one in front (`git lfs pull --include=PATH`) and
opens it again as what it now is (a picture, a dump's waves, a firmware
image); **Fetch the Git LFS files** gets them all. **Show the Git LFS
files and locks** (`\ g K s`) lists the files LFS keeps (`git lfs ls-files
--long`), which are only pointers here, and who holds a lock on which
(`git lfs locks`); **Lock the file (Git LFS)** and **Unlock the file (Git
LFS)** lock the one in front. These need `git-lfs` installed. (Tested
with a stand-in for git-lfs.)

## Secrets before a commit

A commit from the Git tab, an amend, a fixup or an absorb first looks at
the lines it adds for what looks like a key or token: an AWS key id, a
private key's header, GitHub's, Slack's, Google's, Stripe's, Anthropic's
and OpenAI's tokens, and a password or key assigned a long string that
looks random. When it finds one the box asks first, naming the file and
the line ("Commit it anyway?"); Cancel leaves it staged and says why. Where
the changes could not be read to be looked at (git failed, or took more than
10 seconds), it says so and asks too.
`blit.opt.git.secret_scan = false` stops asking. "Git: Scan the changes
for secrets" (`\ g !`) looks at what is staged (else every change) and
puts each one found in the Problems tab at its line, cut short to its
first four characters. Both look in the same way, on the machine the
repository is on: where `gitleaks` is installed there, its rules are used on
the same changes too.

One that is no secret, as a key made up for a test, is accepted once:
scan the changes, pick it in the Problems tab (or put the cursor on its line)
and choose **Accept the secret or the advisory…** (`\ x a`, or *Accept it…* in
the row's menu). blit asks why, and keeps the answer with the project's
[accepted findings](c-cpp.md#accepted-findings):

```text
secret aws-access-key-id tests/keys.py 0123456789abcdef0123456789abcdef: made up for the tests
```

From then on neither the scan nor a commit tells of it. It is known by the
rule, the file and a hash of its text, so it stays accepted wherever it
moves in the file, and another key on the same line is still found. A private
key's hash is of the whole key, as all of a kind begin with the same line.
The secret itself is not written there, and a reason with the secret in it is
refused. A hash does not hide a short password from somebody who guesses at
it: accept only what may be read by all who have the code. On another machine,
blit goes by the repository's entries but adds none.

**Files that change on disk** under an open tab (git switched branches,
pulled, merged or discarded; or another program wrote them) are read again
when that happens and when the window gets focus, keeping the cursor's
place. A tab with unsaved changes of its own is left alone, and a notice
says so. Its next save asks first, in the box, whether to save over what
is on disk now; **Compare with disk** (there, or as a command) shows what
the tab has against what is on disk, in a tab beside it, and **Revert to
disk** (there, or as a command, `\ f!`) takes what is on disk, for any file
with unsaved changes. Undo brings your changes back; for a notebook, a live
script or a file over 256 MB it cannot, so blit asks first. **Save all** asks
about each such file in turn, and the question of a save on another
machine that comes back while another box is open waits for that box to
close. Closing such a tab with **Save** (or Vim's `:wq`), or quitting
with **Save**, asks the same (quitting, about each file in turn): **Save over it** saves, and
the tab closes or blit quits once it is written; **Compare with disk**,
**Revert to disk** or Esc keeps the tab open, and nothing closes or quits.

```lua
blit.opt.git.enabled = false   -- no git at all
```

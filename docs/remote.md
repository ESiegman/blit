# Another machine, a container

A folder on another machine (`ssh://`), in a container (`docker://`, `podman://`, `k8s://`), in a local Linux environment (`distrobox://`, `lima://`, `orbstack://`, `nix://`), on the node of a batch job (`slurm://`, `condor://`) or in a WSL distribution (`wsl://`) opens as a project, with everything running there through a small agent blit copies over.

On this page:

- [Working on another machine](#working-on-another-machine): [Every machine in one list](#every-machine-in-one-list) · [What a save there finds](#what-a-save-there-finds) · [Saved while the machine is away](#saved-while-the-machine-is-away) · [How far away it is](#how-far-away-it-is) · [Each machine's colour](#each-machines-colour) · [Room on its disk](#room-on-its-disk) · [The agent outlives the connection](#the-agent-outlives-the-connection) · [Through another machine](#through-another-machine) · [Ports on that machine](#ports-on-that-machine) · [The Ports tab](#the-ports-tab) · [Files a build sends back](#files-a-build-sends-back) · [A host's own settings](#a-hosts-own-settings) · [Passwords asked there](#passwords-asked-there) · [On a cluster's compute node](#on-a-clusters-compute-node) · [Batch jobs](#batch-jobs) · [An interactive allocation](#an-interactive-allocation) · [Dev containers](#dev-containers) · [Local Linux environments](#local-linux-environments) · [A throwaway container](#a-throwaway-container) · [Windows machines](#windows-machines) · [A WSL distribution](#a-wsl-distribution) · [Sharing a session](#sharing-a-session) · [Limits there](#limits-there)
- [The network](#the-network): [Sharing a session is the one thing that listens](#sharing-a-session-is-the-one-thing-that-listens)

## Working on another machine

blit edits files on another machine over ssh, with the tree, the finder,
git and the language server all working there, and nothing to install on
it first:

![a HIP project on another machine over ssh, with its tree and a terminal there](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/remote.png)

```bash
./build/blit ssh://devbox/home/me/project      # a folder there: the working directory
./build/blit ssh://devbox/home/me/notes.txt    # or one file
```

The host is anything `ssh` itself takes (a name from `~/.ssh/config`, or
`user@host`), with a port after a colon if it is not ssh's own
(`ssh://devbox:2222/home/me`, given to ssh as `-p 2222`). With no `ssh`
on this machine (no `docker`, for a container), the status bar says so
where it would name the host. From the start screen, `r` (Connect to a
server…) lists [every machine there is to open](#every-machine-in-one-list),
ssh's hosts first. The box that opens folders then lists the host's home
folder, and Enter on its first row ("this folder") works there. In that box, and
in the one that opens files, `ssh://` typed anywhere starts the path again
there, and `~` is the home folder on the other machine.

The first time it connects, blit copies its agent (a small static program,
about 2 MB) to `~/.cache/blit` on that machine and starts it; blit carries
one for Linux on x86_64, on 64-bit ARM, on 32-bit ARM (a Raspberry Pi's
32-bit system: armv7l, and armv8l) and on RISC-V (riscv64), for
[Windows](#windows-machines) on x86_64, for Macs (Apple silicon and Intel,
macOS 14 on), and for the machine blit itself runs on. After that
it is only started. A new build of blit brings a new agent, kept next to
the old one. The agents of older builds are deleted as blit connects,
in the background, once none has been used for a day and nothing there is
running one (where the machine has `/proc` to tell). Everything blit does with those files goes through the agent,
over the one ssh connection:

- **Files** are read and written whole by the agent. The tab appears at
  once, read only and marked *loading*, and fills in when the text has
  come. Saving writes the text on a thread: the status bar says *saving…*
  until it is written there, typing goes on meanwhile (what is typed after
  stays unsaved), and a save that fails says why on the bottom line.
  Closing the tab or quitting while a save is under way waits for it in a
  box: Enter goes on without waiting (the save still lands), Esc stays.
  The text is kept until it is written there: if that save then fails, or
  the file there turns out to have changed, blit says so and opens the tab
  again with the text not saved. Quit so, and what was not written comes
  back the next time blit starts.
  Nothing on the main thread waits for the network. A big file goes in
  parts, with what else is sent going between them, so that keys typed into
  a terminal there are not held up behind a save. A big file read from
  there comes the same way, in parts of about 1 MB, with a terminal's
  output and the language server's answers going between them: the status
  bar says how much has come (*loading 12 of 40 MB…*, or *fetching
  name 12 of 40 MB…* for a picture, a PDF or another file that is not
  the one in front), and a click there stops it, as closing a file's tab
  does. No message from the agent is larger than a few MB.
  Writing goes through a temporary file and keeps the
  file's permissions. One you may not write there can be saved with that
  machine's sudo ([Saving files that are not yours](install.md#saving-files-that-are-not-yours)).
  A file changed there (a `git pull` in a terminal on
  that machine) is read again when blit's window comes back to the front,
  as a local one is; under unsaved changes it is left alone, as a local
  one is, and saving asks first ([What a save there finds](#what-a-save-there-finds)). The agent there watches the working
  folder for what changes in it (see [Side panel](code.md#side-panel)),
  so a file another program writes there is read again a moment later.
  "Save a copy on this machine…" saves the file in front, as it is on
  disk there, under a name here (`~/Downloads` to start with), and "Save
  a copy on another machine…" saves one from here (or from a third
  machine) there; the tab keeps its own file. A name that is taken is
  [asked about first](editing.md#a-name-that-is-taken), and the file that was
  there comes back with one undo. The copy is made on a
  thread, the bottom line says when it is done, and a picture, a PDF or
  any other file goes as it is, up to 4 GB. From one name to another on
  the same machine it is copied there, with nothing sent here. A
  read-only file is not written over.
  Files dragged from the system's file manager onto a folder there in the
  tree are copied into it (a folder with all it holds), on a thread,
  said when done; dropped elsewhere they open, as ever. "Download from
  another machine…" (`\ R u`) copies the file or folder there chosen in the
  tree (or the file in front) into a folder here, `~/Downloads` to start
  with. Either way, where one of that name is there already, a list asks
  first: keep both (the copy is numbered, `notes (2).txt`), or replace it
  (a folder: the files of the same names in it). Links to folders are left
  out of a copied folder, and counted.
  The end of something blit ran there (a task or run configuration, the
  tests, a debug session, a notebook cell) is looked for too: a moment
  later (once for all that end meanwhile) the tree's open folders there
  are read again, the open files there are looked at (on a thread) and
  read again if the program wrote them, and git there is asked again. A save also
  looks first whether the file there changed since it was read, and asks
  if it has.
- **The tree** lists folders there; new, rename and delete work as they do
  here (delete moves to the freedesktop Trash of the user the agent runs
  as, on a Mac to that user's Trash; "Undo the last change to files" takes a change's things back out
  of it, editing.md), on the tree's own thread: the tree shows them when they are done,
  and one that fails says why on the bottom line. A folder there in the
  tree, and in the boxes that open files and folders, says *Listing…*
  until its names come. One that cannot be listed for want of the
  connection says why (*The connection to box was lost*), not that it is
  empty, and the tree keeps what it last knew of its folders meanwhile.
- **Finding files and text** (Cmd+P, Cmd+Shift+F): the agent walks the
  folder and searches the files on that machine, on as many threads as it
  has cores, and sends back the names and the lines found; the files
  themselves never cross the connection. With no connection to it, they
  say why (*The connection to box was lost*), not that nothing matches;
  Search everywhere (Cmd+K) says so above what it can still find (the
  commands and settings), and finds the files there again once the
  connection is back.
- **Git** is that machine's own git, run there. A worktree opened from
  the Git tab, or made by New worktree, is a folder there too.
- **Programs** run there (a terminal, a build, a language server) send
  their output as they write it. Their tabs name the machine (`Terminal:
  box`, `make (box)`, `notes.txt (changes, box)`, `notes.txt (against
  disk, box)`). A terminal, a task, a profiling run and the notebook's
  kernel keep running there while the connection is down (see below); one
  whose program the machine lost meanwhile (it restarted, or its agent
  was stopped) ends with *[connection to box lost]*, not an exit code,
  and one opened while the connection is down says *the connection to box
  was lost*. One that writes faster than blit reads it
  (`yes` in a terminal) is paused there after a few MB rather than filling
  memory, and a language server's error output stays there. The other way
  round too: a program there that does not take what it is sent (a paste
  into a terminal whose program is busy) has a few MB of it held there, and
  the rest waits here.
- **An editor there opens here.** A terminal there has `EDITOR` and
  `VISUAL` set to blit's agent, so `git commit`, `crontab -e` or a
  pager's `v` opens the file as a tab in this window, and goes on once
  the tab is closed, as `blit -w` does here. One that your shell's own
  files set (`export EDITOR=vim` in `~/.bashrc`) is kept. With no blit
  connected to the terminal (a shell that outlived its agent), the file
  opens in `vi` there.
- **Language servers** are found and run there: the first server for the
  file's language that is on the `PATH` a login shell there would have, and
  the project folder is found there too. The status bar names it with its
  host (`clangd@devbox`).

The status bar starts with the host of the tab in front (a file's own, a
terminal's, none for one on this machine; for a tab with neither, the
working folder's), and says while
it is connecting (and copying the agent, the first time). A connection
that is lost is made again by itself while something is open there (a
tab, the folder) or running there: at once, then after 2, 5, 10, 20, 30
and then every 60 seconds, and at once when blit's window comes back to
the front or the Mac wakes. No more than four connections are begun in 30
seconds, the first one counted, since a firewall's limit on new
connections (ufw's `LIMIT` blocks after six) counts them too. Meanwhile
the status bar says *reconnecting to box…*; click it to try now. A
connection that was refused (the key, a password, a second factor) is not
tried again by itself, so that a login that asks is not asked over and
over: it says so in red, and a click connects again. "Reconnect to the
servers that dropped" connects again to every machine whose connection
failed, and asks again what was asked of them. A save made just
after the connection went waits for it to come back (ten seconds at most),
and goes then. One that could not be made when a file or folder there was
opened (from the command line, say): connected again, it opens then
(unless another file or folder has been opened since, which the status
bar then shows instead).

### Every machine in one list

"Open a machine…" (`\ R e`) lists every machine blit can find, one a row,
under a heading for each kind and for the machine it is on:

| | Listed by | A command that lists it first |
|---|---|---|
| Servers | `~/.ssh/config` (and the files it includes), `remote.hosts`, those connected, and those gone to lately, each with the last three folders opened there | "Connect to a server…" (`\ R c`) |
| Containers that run | `docker ps`, `podman ps` | "Open a container…" (`\ R K`) |
| Kubernetes pods that run | `kubectl get pods`, in every namespace, or in kubectl's own where the cluster refuses that | |
| [Jobs' nodes](#on-a-clusters-compute-node) | `squeue`, `condor_q` | "Open a job's node…" (`\ R n`) |
| [Linux environments](#local-linux-environments) | `distrobox`, `limactl`, `orbctl`, and the folder's Nix files | |
| [WSL distributions](#a-wsl-distribution) | `wsl.exe --list` | "Open a WSL distribution…" (`\ R L`) |

Each program is asked on this machine, on the machine of the tab in front
and on those connected, all at once, and its rows come as it answers. No
other machine is connected to for it, but the Windows machine whose WSL
distributions are asked for. A program that could not list its own is named
under their heading, with the reason; one that is not installed only when its
kind was the one asked for, and a `kubectl` with no cluster set up not at all. Type to narrow the list. An address is
taken as typed: a host (`me@box`, `box:2222/work`), or a whole one
(`k8s://dev+api/srv`).

The machine chosen opens in the box that chooses a folder, at its home. A
row that names a folder opens it, and a job's node, a Distrobox and a Nix
shell open at the folder in front, which they have too.

In the Targets tab, each machine connected or in `remote.hosts` has a card
that says what it is, and its Connect goes straight to it.

### What a save there finds

Every save says what it goes over: the file as it was when it was last read
or written. The agent there looks as the writing begins, and again when it
has the whole text and is about to put it in the file's place. What is there
is left as it is, and your changes stay in the tab, if the file

- **has changed**: a list asks whether to save over it, compare the two, or
  revert to what is there. What is saved over is kept in the
  [local history](editing.md#local-history) (up to 16 MB). A file that
  changed to the very text being saved is taken for saved.
- **is no longer there** (deleted, renamed, or its folder is): it is not made
  again until you choose *Make it again there*.
- **was made read-only**: *Save anyway* writes it, and it stays read-only.
  One you could not write even so can be saved with that machine's sudo.
- **cannot be looked at**, its folder shut to you, say: the save fails and
  says why. That is never taken for a deleted file.
- **is there, where there was none** when its tab was opened: asked about as
  a changed one is.

With `blit.opt.editor.autosave` nothing is asked: the bottom line says it once, and
the next save you make yourself asks.

What this cannot see:

- Another program that writes the file in the moment between the last look
  and the new text taking its place. No system has a "replace it only if it
  is still that file". A new file is safe from this (it is made only if there
  is none), but not on Windows, nor on a file system with no hard links.
- A change made before the save began that leaves the file's time as it was.
  The time is as fine as the file system keeps it: two seconds on FAT, a
  second over some network mounts.
- A file with more than one name (a hard link), or one that belongs to
  someone else, is written where it is, not replaced. A program that reads it
  in that moment can see part of the text, and a full disk or a lost machine
  can leave part of it.
- An agent from before this (level 19 or older, which blit meets only until
  its own is rebuilt) is asked what is there first, and then told to write:
  a change between those two messages is not seen.
- *Save with sudo* looks just before the password is asked for, not again
  after it, and cannot tell that a file in a folder shut to you has gone.

### Saved while the machine is away

A save that cannot be made because
the connection is down (after the ten seconds above) is kept: the bottom
line says *box cannot be reached: notes.txt is saved there once it is back
(its changes stay here meanwhile)*, the status bar says *saved once box is
back*, and the tab keeps its changes. When the connection is back it is
saved then (*box is back: saving notes.txt*), looking first, as every save
there does, whether the file there is still the one that was read: if not,
blit asks ([above](#what-a-save-there-finds)) rather than writing over it or
making it again. A tab
closed meanwhile is saved then too, and one whose file there changed is
opened again, its changes to be
[looked over](editing.md#recovered-text-looked-over).

### How far away it is

While connected, blit asks the agent something
small every three seconds, and the time the answer took is after the
host's name on the status bar (`box 38 ms`), in the warning colour from
300 ms.

*Show the agent's messages as a sequence diagram* (`\ R A`, or Command search) opens
a [diagram tab](files.md#diagram-tabs) of the last 2,000 messages blit
and the agent passed, drawn by blit as a sequence diagram: each request with its
number and size (`stat #12 (40 B)`), its reply with the time it took
(`stat #12 reply (1.2 KB, 1.4 ms)`), and what the agent sent unasked, a
program's output or its end, a run of the same message shown once with a
count (`output ×40`). It is for the machine of the tab in front (or of the
folder), else the only connection, else the one you pick.

### Each machine's colour

Each machine has a colour, made from its name
(the same each time and on every computer), which tints its tabs' icons
on the tab bar (they have a small server's icon as well, or `⇄` without the
toolbar, whatever the colours are), a line along the foot of its tabs in the toolbar frame,
its name on the toolbar ([where a run takes
place](editing.md#where-a-run-takes-place)) and over the Build and Debug
tabs, and on the status bar, so that a file on `prod` is not taken for
one on `dev`. `blit.opt.remote.hosts.NAME.color` gives one of your own
(`"#d04040"`, or `"none"`), and `blit.opt.remote.host_colors = false`
turns them off.

### Room on its disk

As each connection is made, blit looks (on a
thread) at the disk under home, the working folder and `/tmp` there with
`df`, and at the user's quota with `quota` where there is one, and says
so when one has less than 1 GB free or is 95% full, or a quota is 90% used
or past it: *box: 820 MB left on /home (97% full)*. Said once a
connection.

### The agent outlives the connection

What ssh runs is only a go-between
(`blit-agent --attach`): the agent itself runs apart from it, in a session
of its own (and on Linux, where systemd would end it with the login, in a
`systemd-run --user` scope of its own), and the go-between finds it by a
socket in `/tmp/blit-UID`, a folder only that user can enter. Where that
folder cannot be made so, the agent is the connection's own, as it was
before, and ends with it. Terminals, tasks (the Build tab, run
configurations, the tests), profiling runs and the notebook's kernel keep
running while the connection is down: what they write is kept there, the
latest 4 MB of each, and when blit connects again they are its own again,
with what they wrote meanwhile shown as if it had come at once (a task's
problems read from it, its paths clicked as usual) and what they write
from then on following. What is typed into such a terminal while the
connection is down goes when it is back. What else blit started there (a
language server, git, the debugger) ends with the connection, as before,
and is started again when needed. Each program's environment is the
connection's, so a `PATH` changed in a login file there is seen by what is
started once connected again.

### Through another machine

A container, a pod, a job's node or a WSL distribution can be on another
machine: its address then ends with that machine, as `NAME@HOST`:

```bash
./build/blit docker://dev@devbox/work             # a container on devbox
./build/blit slurm://48211@login/home/me/train    # the node job 48211 runs on, by the login node
./build/blit docker://dev@slurm:48211@login/work  # a container on that node
```

HOST is anything blit reaches, with a user and a port as ssh has them
(`docker://dev@me@devbox:2222/work`), or another of these written
`KIND:NAME` as in the last line. That machine's agent, over the connection
blit has to it, runs `docker exec` (or `srun`, or the like) there, so nothing
is asked twice (a second ssh login, a second code) and nothing need be open
between this computer and the last machine. The remote log says *docker exec
on devbox, by its agent*. Everything works there as it does one machine away:
terminals, language servers, the debugger, builds, the tree.

When a machine on the way drops, the ones past it go with it, and blit
connects to each again by itself: the last one as soon as the one before it
is back. The agent on each machine outlives its connection (above), so a
terminal two machines away goes on where it was. A machine that refuses
the connection (a key it does not take) is not tried again, nor is what lies
past it, until you connect again by hand; that connects each on the way.

### Ports on that machine

A board plugged into it is reached as one
here. Its serial ports are listed by "Open a serial port…", and a serial
tab on one is as one here is (see "The serial monitor"): the agent runs
there as the port's pump (`blit-agent --serial PORT SPEED`), which opens
it, finds it again by its serial number after a hang-up, lets go of it
for a flash there, and sets its lines and speed, each at its time there.
A TCP port there (a gdb server's, OpenOCD's telnet and RTT ports, a
server on the board's network) is reached from here with "Reach a port on
the project's machine…": `8000` listens at `localhost:8000` here (at a
port the system gives, said, when 8000 is taken here, by a program on
`127.0.0.1` or one on `::1`), `host:8000` is a
host as that machine names it, and `9000:localhost:8000` names the port
here first, as `ssh -L` takes it. Each connection made to it here starts
the agent there as a pump (`blit-agent --connect HOST:PORT`), joined to it
over blit's own connection, each way on its own; it lasts until "Stop
reaching a port on another machine…" (which lists them) or quitting, and
a connection that cannot be made there is said (`box: Cannot connect to
localhost:8000: Connection refused`). A pump is not kept while the
connection is down, so the port there is let go of meanwhile, and is not
work: quitting does not ask about it.

The other way, as `ssh -R`: `-R 9000` listens at `localhost:9000` there
and joins each connection made to it to `localhost:9000` here; `-R
9000:3000` to `localhost:3000` here, `-R 9000:host:3000` to a host as
this machine names it (`-R 0:3000`: a port that machine gives). The agent
there listens (`blit-agent --accept PORT`), and every connection to it
comes over blit's own connection; it says *localhost:9000 on box reaches
localhost:3000 here* once it listens, listens again when the connection
is made again, and says why when the port there cannot be listened on
(*box: Cannot listen on port 9000: Address already in use*) or nothing
answers here.

### The Ports tab

"Show the ports" (`\ R o`) opens a tab of the ports
listening on the project's machine (with the program, where it can be
seen) and the ports reached from here, each way. Enter on a port reached
opens it in the browser when it serves HTTP, and on one listening there
reaches it; Delete stops reaching one; `a` reaches another; `s` saves the
port at the cursor under a name, as `remote.ports.NAME` in overrides.conf
(below), so that "Reach a port…" offers it from then on. The ports reached
are kept with the folder's session and reached again when it comes back, at
the same port here, or at one the system gives, said, when that is taken by
then. While a
machine is connected blit looks every five seconds (on a thread) at the
ports listening there, and one that starts listening after it first
looked (a dev server, Jupyter, TensorBoard just started) is said with a
**Reach it** button: *Port 8888 (jupyter) is listening on box*.
What a terminal or a run there prints is read for addresses too: a local
one (`http://localhost:PORT`, `127.0.0.1`, `0.0.0.0:PORT`, a notebook's
URL with its token) or *listening on port N* is said at once, before the
next look, with the same button, which reaches the port and opens the
address in the browser here, its token kept:
*http://0.0.0.0:8888/lab?token=… was printed on box*.
`blit.opt.remote.ports_detect = false` stops the looking.

The box lists, as you type, what you have typed (when it is a port), the
named ports that have it, and the ports listening on that machine, with
the program listening where it can be seen (`ss -ltnp` on Linux, `lsof`
on a Mac): Enter on one reaches it. Named ports are those saved with `s` in
the Ports tab, and init.lua's:

```lua
blit.opt.remote.ports.jupyter = { host = "gpu", forward = "8888" }
blit.opt.remote.ports.web = { forward = "-R 9000:3000" }  -- no host: the project's machine
```

The machine's USB devices are listed
by `blit-agent --usb` (the probe picker's rows, and the port picker's); a
USB device there is not passed through to tools here, as usbip would:
the tools (flashing, a gdb server) run on the machine the board is on.

A notebook's kernel, or a note's, goes on even when blit quits or the agent
ends, and is joined again when its file is opened ([Kernels that
keep running](python.md#kernels-that-keep-running)).

The agent ends:

- when nothing has been working and no blit has been attached for
  `blit.opt.remote.agent_idle` minutes (10). Working: a task while it
  runs, a profiling run, a terminal while
  a program is in front of its shell (a shell at its prompt is not
  working, and is closed then);
- when blit quits, at once if nothing is working there. If something is,
  quitting asks *2 jobs are running on box: keep them running, or end
  them?*: Keep Running leaves them to their end (the agent then ends as in
  the first case), End Them ends them (a terminal hung up on, and the
  program in front of its shell, whatever the shell), Cancel stays;
- on *Stop the agent on the server* (Command search), which asks first
  and ends everything the agent runs there but notebooks' kernels, for
  every blit (the server of
  the tab in front, or of the folder). It is not made again by itself
  then: the status bar says *agent stopped*, and a click connects again,
  with a new agent;
- with a new build of blit: the new agent is another program, so the old
  one finishes its own jobs and ends as in the first case, while the new
  one takes what is started from then on;
- with the machine;
- and in any case once no blit has been attached for
  `blit.opt.remote.agent_keep` hours (24), what it kept running ended
  first, so that a forgotten run does not keep an hourly machine's bill
  going.

When it ends, or the connection does with the agent of one connection,
it ends what it started there, each program with all that program
started in turn, and kills what has not ended two seconds later.

**Show the remote log** (Command search) opens, in a tab of its own, each
host's connection as it went since blit started: the ssh command (but for
the script it runs there), connecting, the agent copied, up (the agent's
version, the machine, whether it outlives the connection, and how long its
first answer took), gone or failed and why, and every line ssh wrote on its
error stream. Asked again, it is read again in the same tab.

### Files a build sends back

A project on another machine says in its `.blit/sync.toml` which of the
files its builds make come back to this one: the programs, the
bitstreams. "Choose which files a remote build sends back" (`\ R F`) opens
the file, written first with each of its keys explained where there is
none.

```toml
to = "~/boards/blinky"
flash = "here"
after = ["Build", "Bitstream"]

[[files]]
path = ["build/*.elf", "*.bit"]
except = "build/test_*"
```

| Key | What it says |
|---|---|
| `to` | the folder here they go into, a whole path or one from `~/`, laid out as the project is; without it, blit's own for the project (`fetched` in its [state folder](install.md#where-blit-keeps-things)) |
| `flash` | `"here"`: the project's boards are plugged into this machine, and are [flashed from here](embedded.md#built-on-another-machine-flashed-from-this-one); `"there"` (the default): into the project's |
| `after` | the tasks after which they are fetched, by name; without it, every task that goes well but a flash; `[]`: only when asked |
| `[[files]]` | which files: `path`, a glob or a list of them from the project's folder, as `.gitignore` has them (one with no slash is of any folder), less those of `except`. As many tables as you like. `.git`, `.blit` and `node_modules` are not looked in |

They are fetched once a task there has gone well (nothing after one that
failed or was stopped), and by "Fetch the build's files from the
project's machine" (`\ R f`). Only those that changed are copied: a file is
the same when its SHA-256 is, never by its size or its time, as two
machines' clocks differ. It is summed there with `sha256sum`, `shasum`
or `openssl`, the first that machine has; with none of them blit says so
and fetches nothing. A copy is read back against the sum before it takes
the old one's place, so a connection lost half way leaves no half file, and
one written again meanwhile is copied again.

The folder here never keeps an older build's files: what is no longer
made there, or that no rule names any more, is taken away here too
(but not a file you changed here since). Nor does blit write over a file it did not
put there, or into a folder that holds another project's: it says
which. What it fetched is noted in the folder's `.blit-fetched.json`.

The rules work wherever blit reaches a project: over ssh, in a
container, in a pod. Until the folder is
[trusted](plugins.md#trusting-a-folder), nothing is put in a folder it names
(`to`), nor flashed from here. Source folders are not kept in step: the
files are edited where they are.

### A host's own settings

In init.lua, `blit.opt.remote.hosts.NAME`
(NAME as `ssh://NAME/` writes it: `me@box:2222`, `box`, or
`login.cluster.org`) gives that machine:

```lua
blit.opt.remote.hosts.gpu = {
    env = { HSA_OVERRIDE_GFX_VERSION = "11.0.0" },  -- every program blit starts there has these
    wrap = { "apptainer", "exec", "--rocm", "/scratch/me/rocm.sif" },  -- and is started under this
    agent_dir = "/scratch/$USER/blit",  -- the agent and blit's cache there, in place of ~/.cache/blit
}
```

`env` and `wrap` are every program's there: language servers, the
debugger, the kernel, tasks, terminals, tests, git, `blit.system`, and the
project's environment as it is asked (a run configuration's own `env` is
over the host's). The agent's own pumps are not wrapped. `agent_dir` is a
whole path, or one from home; `$USER` and the like are the shell's there.
It takes effect at the next connection; `env` and `wrap`, for each
program started from then on. The remote log says what a connection was
given (*the agent kept in /scratch/$USER/blit*, *programs started under
apptainer exec … with 1 variable*).

Three more: `control_master = true` (below, under what it needs),
`color` (above) and `forward_agent = true`, which has ssh
forward the ssh agent here (`ForwardAgent=yes`), so that git there pushes
and pulls over ssh, and signs, with the keys on this computer, which
never leave it. Only for machines you trust: whoever is root there can
use the forwarded agent while the connection lasts.

### Passwords asked there

What blit starts on another machine (git,
tasks and builds, run configurations, `blit.system`, language servers) is
given blit's agent as its askpass: `GIT_ASKPASS`, `SSH_ASKPASS` (with
`SSH_ASKPASS_REQUIRE=force`, so that ssh asks through it with or without a
terminal) and `SUDO_ASKPASS`. What such a program asks, git's password for
an HTTPS server, a key's passphrase when git there pushes over ssh,
whether to trust a host ssh there has not seen, `sudo -A`'s password,
comes to blit's own box (the one ssh's questions come to when connecting),
with the host in its footer and the program that asks before the
question; the typing is hidden but for a yes or no, or a name. Enter sends
it to the program there, over the connection; Esc tells it nobody
answered, and it fails as it would at a terminal left alone. A question
left unanswered for `blit.opt.remote.askpass_timeout` seconds (120) is
given up, and one whose program went meanwhile (ssh gave up, a task was
stopped) closes its box. A key's passphrase can be kept in the system's
keychain, as `blit.opt.remote.remember_passwords` keeps ssh's own: Tab in the box
says so before Enter (with `remember_passwords` on, it starts that way),
and the next time it is asked it is answered from there; a wrong one is
taken out and asked for again. Interactive terminals there keep their own
prompts unless `blit.opt.remote.askpass_terminals = true`;
`blit.opt.remote.askpass = false` gives no program an askpass, here or
there. A program's own askpass, set in its environment, is kept. ssh
there must be OpenSSH 8.4 or later for `SSH_ASKPASS_REQUIRE`; an older one
asks through the askpass only when `DISPLAY` is set.

gpg's passphrase for signing commits there can come to the box too: in
`~/.gnupg/gpg-agent.conf` there, `pinentry-program
/home/me/.cache/blit/blit-pinentry` (the agent's folder there, `agent_dir`
if the host has one), then `gpgconf --kill gpg-agent`. That pinentry is a
link to the agent, kept pointing at the newest one; it asks the blit
attached there that connected last. With no blit attached it answers
"cancelled", and gpg fails: it is for a machine you work on through blit.

### Tokens in the keychain

The tools blit runs for a service sign in with a token. blit can keep
each in the system's keychain (the login keychain on a Mac, with
`security`; the Secret Service elsewhere, GNOME Keyring or KWallet, with
`secret-tool`) rather than in a shell's profile:

| Token | Kept as | Given to | In |
|---|---|---|---|
| GitHub's | `token:github` | `gh`: [pull requests](git.md#pull-requests), [issues](git.md#issues), [CI runs](git.md#ci-runs) | `GH_TOKEN` |
| GitLab's | `token:gitlab` | `glab`: [GitLab](git.md#gitlab)'s merge requests and pipelines | `GITLAB_TOKEN` |
| A Gitea's or a Forgejo's, one for each server | `token:gitea:ADDRESS` | nothing: blit asks that server itself, for [its pull requests and runs](git.md#gitea-and-forgejo) | an `Authorization` header |
| Wokwi's | `token:wokwi` | `wokwi-cli`: [Wokwi](embedded.md#wokwi)'s simulations, and debugging one | `WOKWI_CLI_TOKEN` |

**Keep a token in the keychain…** (`\ R t`) asks which (for a Gitea or a
Forgejo, its address too), then the token, the typing
hidden (it is never shown, and the box keeps nothing of it once answered).
**Forget a token kept in the keychain…** (`\ R T`) takes one out. Each is kept under
the service `blit`, as the passwords above are.

blit gives a kept token to the tool in its environment only: never on its
command line, where any program could see it in the list of processes,
never in a file, a log or a crash report. It goes to the tool when blit
runs it itself, and to a command in a terminal tab that runs it (a task,
"Simulate the board in Wokwi"), but not to a shell you open, and not to a
program on another machine. If blit was started with the variable set
already, that one is used and the keychain is not read. The keychain is
read once in a session for each token, the first time a tool needs it, so
the system asks at most once whether blit may read it. One that cannot be
read (the keychain is locked, or you turned the question down) is asked for
again when a tool needs it five minutes later or more. A terminal tab does
not wait more than three seconds for the keychain: the command then runs
without the token, and blit says so. Keeping a token and forgetting one
wait no longer either: when the keychain has not answered by then (it may
be asking you in a window of its own), blit says so, and the token is kept
or forgotten once you have answered there.

### On a cluster's compute node

`slurm://JOB/path` is a file or a folder on the node a running job of yours
is on (an `salloc`, an `sbatch`), and `slurm://JOB@LOGIN/path` the same
through the cluster's login node, which is the usual way: the compute nodes
then need no ssh of their own.

```bash
./build/blit slurm://48211@login.cluster.org/home/me/train
```

"Open a job's node…" (`\ R n`) lists your running jobs on the machine of
the file in front (or of the open folder) and on those connected, each with its
node, queue and time, and opens the one chosen at the same folder there. A job on several
nodes has a row for each: `slurm://48211+n2@login/path` is its node `n2`
(without one, Slurm chooses the first). An array's task is its own number or
`48211_3`.

blit's agent is a step of the job, beside what it already runs (`srun
--jobid=48211 --overlap`): what you start there has the job's GPUs, its
memory limit and its `$SLURM_*` variables, and ends when the job does. Each
job has an agent of its own, two on one node too. A second step holds the agent, as
Slurm ends all that a step started once the step is over: so a terminal
there outlives a lost connection, as on any machine. The node is given the
login node's [settings](#a-hosts-own-settings) (`env`, `wrap`, `agent_dir`,
`color`), or its own under `blit.opt.remote.hosts["slurm:48211@login"]`. When the
job has ended, blit says so in srun's words and doesn't ask again.

HTCondor's jobs are `condor://JOB/path` and `condor://JOB@SUBMIT/path`
(`condor://7.0@submit/home/me/fit`), reached with `condor_ssh_to_job` from the
machine they were submitted on; "Open a job's node…" lists them beside
Slurm's. `$BLIT_SRUN` and `$BLIT_CONDOR_SSH` name another program in place of
either.

For another batch system, or an address of your own, `via` starts blit's
agent under other words there, so that everything blit does on that host
happens where they put it:

```lua
blit.opt.remote.hosts["gpu-node"] = { via = { "srun", "--jobid=48211", "--overlap", "--unbuffered" } }
```

`ssh://gpu-node/...` then connects to the login node as `gpu-node` is
reached (a `Host gpu-node` in `~/.ssh/config` naming the login node), and
the agent runs where those words put it; the remote log says *the agent
started under srun --jobid=48211 --overlap --unbuffered*. What they start
has to pass bytes on as they come: srun without `--unbuffered` holds them
until a line ends, and blit would wait for them in vain. A notebook's kernel can go
there alone with `blit.opt.python.kernel_wrap` (see
[Notebooks](python.md#notebooks)).

### Batch jobs

The Build tab's Jobs section lists every job of yours that Slurm or
HTCondor has on the project's machine, whether blit submitted it or not:
its id, its state in the letters squeue or condor_q has for it (`PD`, `R`;
`I`, `R`, `H`), its name and its node. They are asked for when the tab is
first shown and again at Cmd+R. "Show the batch jobs" (`\ R j`) opens the
tab and asks the machine of the file in front, with jobs of another machine
than the project's under a heading of their own (*Jobs on box*); it says so
when there is no batch system there, or no job. On a job's row:

- Enter opens its log, which is read again as it grows (scontrol's
  `StdOut=`, HTCondor's `Out`). HTCondor may bring a job's output back only
  once the job has ended: until then the log is not there yet, and blit says so.
- Delete cancels it with `scancel` or `condor_rm`, after asking.
- N opens its node ([above](#on-a-clusters-compute-node)) at the folder the
  job works in.
- The right mouse button lists these.

An array's tasks (`48211_%a`), or the jobs of one HTCondor cluster (`7.*`),
are one row, counted by state (`2 R 8 PD`): Enter and N then ask which
task's, and Delete cancels them all.

"Slurm: Submit the file as a job" (`\ r j`) runs `sbatch --parsable`, and
"HTCondor: Submit the file as a job" (`\ R J`) `condor_submit -terse`, on the
file in front (saved), in its folder, on its machine: the bottom line says
*Submitted batch job 48211*, and one word on the status bar shows the job
while it is in the queue (`48211 R`). blit asks the queue (`squeue --me
--json`, `condor_q USER -json`) every few seconds (`blit.opt.slurm.poll`, 5)
for a minute after a job was submitted or changed, then every 15 s while
one runs, and every 30 s, after ten minutes every minute, while they only
wait; and not at all after. Jobs submitted elsewhere are asked about only
while the Build tab shows, every 15 s at the quickest. Once the queue lets a
job go, `scontrol show job` or `condor_history` says how it ended (*Job
48211 (train): done*, or its state, on the bottom line for one submitted
from blit), and `sacct` once scontrol has forgotten it too, which it does
after some minutes; a cluster that keeps no accounts leaves *ended; Slurm
no longer says how*. An `#SBATCH` line after the script's first command,
which sbatch takes no notice of, is said when the file is submitted. Slurm
21 and later are read (their JSON changed in 23; both forms are), and
HTCondor 8.6 and later. (HTCondor's part is tested with stand-ins that
answer as its programs are documented to, not against a real pool.)

For a GPU job whose kernel hangs, *Dump a batch job's GPU waves* sends a
running Slurm job's steps SIGQUIT (`scancel --signal=QUIT`, after asking):
a program run with ROCm's rocr-debug-agent (`HSA_TOOLS_LIB` in the
script) writes every wave to its log, which then opens as a *GPU dump*,
its places problems; one without the agent ends.

### An interactive allocation

"Slurm: An interactive allocation…" (`\ R
a`) asks for salloc's options (`blit.opt.slurm.salloc`, `--nodes=1
--time=1:00:00`, to start with; the last ones typed after that) and opens a
terminal on the project's machine running `salloc OPTIONS srun --pty
$SHELL -l`: once the queue grants it, that terminal is a shell on the
node, and the allocation ends with it.

What it needs:

- ssh. Without a key, what ssh asks (a password, a key's passphrase,
  whether to trust a new host) is asked in a box in blit, the typing
  hidden for secrets; Esc cancels connecting. With
  `blit.opt.remote.remember_passwords = true`, a password or passphrase
  typed there is kept in the system's keychain (the login keychain on a
  Mac, with `security`; the Secret Service elsewhere, GNOME Keyring or
  KWallet, with `secret-tool`) and answered from it the next time without
  asking; one that turns out wrong is taken out and asked for again (a
  keychain that waits to be unlocked holds nothing up: the box asks after
  three seconds, and whichever answers first is taken). A
  one-time code (a verification code, Duo's, an OTP or a token) is never
  kept.
  A `ControlMaster` in `~/.ssh/config` is not used: after a change of
  network a master kept from before holds its dead connection, and
  connecting again would wait on it (blit keeps one ssh, and its agent
  outlives it, so connecting again is quick without one).
  `blit.opt.remote.hosts.NAME.control_master = true` uses it all the same.
- A Linux machine (x86-64, ARM64, 32-bit ARM, armv7, as a Raspberry Pi's
  32-bit system is, or RISC-V, riscv64), a [Windows](#windows-machines) one
  (x86-64) or a Mac (Apple silicon or Intel, macOS 14 or later), whatever blit
  itself runs on. The agents are built by
  `src/agent/build.sh` (Linux's and Windows's with GCC 16 in Docker, the Macs' on a Mac), published as a GitHub release and fetched, each
  checked against its SHA-256, when blit is configured
  (`cmake/agents.cmake`); blit carries them inside itself (`#embed`). A Mac's blit builds the one for its own kind of Mac itself.
- `/bin/sh`, `uname`, `head`, `mkdir` and `cksum` there, which every Linux
  machine and Mac has (without `cksum`, only the copied agent's size is checked).
- A home there that programs may be run from. Where it is mounted
  `noexec`, `blit.opt.remote.hosts.NAME.agent_dir` (above) puts the agent
  in a folder that is not, such as `/scratch/$USER/blit`.

### Dev containers

A running container is another machine too: `docker://NAME/path` is a
file or a folder in it, reached through `docker exec` instead of ssh, with
blit's agent copied in the same way (into the container's `$HOME`, so the
first open in a new container takes a moment). A container on another
machine is `docker://NAME@HOST/path` ([Through another machine](#through-another-machine)).

![a folder opened inside the dev container its devcontainer.json makes](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/container.png)

Podman's containers are `podman://NAME/path` (and `podman://NAME@HOST/path`),
reached through `podman exec` the same way (`$BLIT_PODMAN` names another
program). A Kubernetes pod is `k8s://POD/path`, reached through `kubectl
exec -i` with kubectl's current context and namespace. `k8s://NAMESPACE+POD/path`
names its namespace, and `k8s://NAMESPACE+POD+CONTAINER/path` also names
which of its containers (`kubectl exec -n NAMESPACE POD -c CONTAINER`).
blit's agent is copied into the pod's `$HOME` as into a container's, so the
container needs a shell and a writable home. kubectl exec has no user to
give, so it runs as the container's own user. (Tested with stand-ins for
podman and kubectl that answer as their command lines do; neither was run
against a real Podman or cluster here.)

"Open in the dev container" opens the working folder in the container its
`.devcontainer/devcontainer.json` (or `.devcontainer.json`) describes. The
first time, the container is made: its `image`, or one built from its
`build.dockerfile` (`dockerFile`) with `build.context` (`context`; by
default the Dockerfile's folder). The folder is mounted at
`workspaceFolder` (by default `/workspaces/NAME`, or as `workspaceMount`
says), with `mounts`, `containerEnv`, `containerUser`, `privileged`,
`init`, `capAdd`, `securityOpt` and `runArgs`; with `overrideCommand`
false the image's own command runs, else one that waits. After that the
same container is started again if it has stopped, and opened as it is if
it runs. "Rebuild the dev container" removes it and makes it anew. A
folder on another machine has its container made there, by docker there,
and is opened as `docker://NAME@HOST/workspace`. Where there is no docker,
Podman does all of this if it is there, and the folder is
`podman://NAME/workspace` (the container is run with
`--security-opt label=disable`, without which it could not read the folder
where SELinux is on). Tested with a stand-in, not with a real Podman.

The lifecycle commands run in turn, each a string (for a shell), a
program and its arguments, or an object of either: `initializeCommand` on
the folder's machine before anything else; in the container, as
`remoteUser`, in the workspace, `onCreateCommand`, `updateContentCommand`
and `postCreateCommand` once, when it is made, `postStartCommand` each
time it is started, and `postAttachCommand` each time it is opened. One
that fails is said, and the rest go on. `remoteEnv` and `remoteUser` are
blit's agent's there, and so every program blit starts in it;
`forwardPorts` are reached from here as "Reach a port…" reaches one
(`3000`, or `db:5432`). The keys blit takes no notice of (`features`,
`customizations`, a `dockerComposeFile`, `hostRequirements`) are named
when it is opened. When docker's daemon is not running, opening says
*docker is not running* (and docker's own words), not that the image did
not build. Comments and trailing commas in devcontainer.json are fine.

### Local Linux environments

The Linux environments this machine has beside its containers are listed
in the same tab as those ("Show the containers", [Containers](files.md#containers)),
each kind under its name, and open as folders the same way: `o` on one,
or its path given to blit.

| | Listed by | Its paths |
|---|---|---|
| [Distrobox](https://distrobox.it)'s boxes | `distrobox list` | `distrobox://NAME/path` |
| [Lima](https://lima-vm.io)'s virtual machines | `limactl list` | `lima://NAME/path` |
| [OrbStack](https://orbstack.dev)'s machines | `orbctl list` | `orbstack://NAME/path` |
| The folder's [Nix](https://nixos.org) shells | its `flake.nix`, `shell.nix` or `default.nix` | `nix://FOLDER/path` |

`o` opens the folder that is open here where the environment has it at the
same path (Distrobox shares your home, Lima and OrbStack mount it, a Nix
shell is this machine), and says so and opens the environment's home folder
where it has not. The tree, the terminals, the language servers, builds and
the debugger are then the environment's. Each is listed by its own tool,
on the machine of the file in front; a tool that is not installed there is
named on the tab's last line, and the others are listed all the same.
`NAME@HOST` is one on another machine, as for a container.

- **Nix shells**: the shells the flake of the folder open (or of the
  nearest folder above it that has one) gives for this system, and its
  `shell.nix`. Opening one runs `nix develop` with the flake's shell, which
  builds or fetches what it needs the first time, so it may take minutes; the
  shell's `PATH`, variables and `shellHook` are what every program blit
  starts there has. The terminals are your own shell, but never a login
  shell, whose files would set `PATH` anew. In a path the flake's folder
  is written with `%2F` for each `/` (`nix://%2Fhome%2Fme%2Fapp%23ci/home/me/app`:
  the shell `ci` of `/home/me/app`); blit writes it so, and shows it as
  `nix:app#ci`. Flakes need not be turned on in Nix's own settings.
  The shell is as the flake was when blit connected: after a change to it,
  open the folder in it again ("Stop the agent on the server" first).
- **Distrobox** starts a box that is stopped as it is entered. Its first
  start installs what it needs, and is waited for (up to ten minutes).
- **Lima** and **OrbStack**: `s` starts a machine that is stopped.

`$BLIT_DISTROBOX`, `$BLIT_LIMACTL`, `$BLIT_ORBCTL` and `$BLIT_NIX` name
another program in place of each. (Nix and Distrobox were tried for real.
Lima and OrbStack were tested with stand-ins that answer as their command
lines do, not yet with the real ones.)

### A throwaway container

"Open a throwaway container…" (`\ R w`) makes a container to try a problem
in: choose an image from those docker (or podman) has, or type another's
name (`debian:12`), and blit starts it with a copy of the folder open
in `/work`, and opens that. Build there, install what you like, break it:
the folder on this machine is not mounted, so nothing in it changes. The
copy has what git tracks as it is on disk now, new files that git does not
ignore, and `.git`; a folder that is not a repository is copied whole.

"Close the throwaway container" (`\ R W`) asks, opens the folder it was a
copy of again, and the container goes with everything in it. It goes as well when
blit quits, and when blit is killed: the container's only program ends when
blit does. Nothing is left behind: not the container, its volumes, nor the
image, where it was fetched for this; and blit keeps no session, recent
folder or typed path of it. To keep a change, copy it out first ("Save a copy on
this machine…").

### Windows machines

A Windows machine that runs OpenSSH's server is opened like any other, its
drives as folders:

```bash
./build/blit ssh://me@winbox/C:/Users/me/project
./build/blit ssh://winbox/                        # its drives
```

Nothing is installed on it by hand: blit finds no `sh` there, asks
PowerShell instead (whatever shell sshd gives commands to), copies its agent
to `%LOCALAPPDATA%\blit` and starts it, and remembers that the host is a
Windows one. The tree, the finder, search, git, saving, the Recycle Bin,
[Show the machine](#working-on-another-machine), the ports listening there
and downloads work as elsewhere, and a program started there goes on when
the connection drops.

- **Paths and line endings.** A path is written `/C:/Users/me/x.c` in blit
  and `C:\Users\me\x.c` to the programs there; one a program prints
  (`C:\Users\me\x.c(12)`) opens from the terminal and from the build's
  output. A file keeps the line endings it has.
- **The terminal** is PowerShell (`pwsh` where it is installed, else
  Windows's own).
- **Tasks and builds** run through the `sh` of
  [Git for Windows](https://git-scm.com/download/win) (or MSYS2's), as their
  commands are written for one; without it blit says *cannot run sh: it comes with Git
  for Windows, which is not installed there*. A program with a name of its
  own needs no `sh`. A `tasks.json`'s or `launch.json`'s `windows` part is
  the one that counts for a project there.
- **MSVC.** What blit starts there has the environment of Visual Studio's
  developer prompt (the newest Visual Studio or Build Tools that has the C++
  tools, found with `vswhere`), so `cl`, `link`, `cmake` and `ninja` that
  come with it are found. A CMake project configures and builds as anywhere
  (for a generator with several configurations, with `--config`), and the
  errors of `cl`, `link` and MSBuild are listed as problems at their lines.

What a Windows machine does not have, each said by name when it is asked for:

- the debugger, and profiling (a [WSL distribution](#a-wsl-distribution) on
  it has the debugger, and profiling where `perf` is installed in it);
- its serial ports, its USB devices, its load figure, its CPUs' topology and who
  holds a file or a port;
- a [clean environment](build-and-test.md#build-in-a-clean-environment) to run a task in;
- a mark at each command in PowerShell's terminal, which bash, zsh and fish
  have ([Terminal](editing.md#terminal));
- an ARM processor: the agent is x86-64's, which Windows on ARM runs by
  emulation.

blit itself runs on Linux and the Mac, not on Windows.

### A WSL distribution

A Linux distribution in a Windows machine's WSL is a machine of its own,
opened through that machine: `wsl://NAME@HOST/path`.

```bash
./build/blit wsl://Ubuntu-24.04@winbox/home/me/project
```

"Open a WSL distribution…" (`\ R L`) lists those of the Windows machine of
the file in front (or of the open folder; with neither, of the Windows
machine blit has been to, or a row for each to ask it by), each with whether it
runs and its WSL version. The one chosen opens in the box that chooses a folder,
at its home, or straight at the folder in front, which it has under `/mnt` (`C:\Users\me\x` is `/mnt/c/Users/me/x`).

The agent there is Linux's, run by `wsl.exe` on the Windows machine, so
everything works as on a Linux machine: a shell, tasks, language servers, git
and the debugger, with the distribution's own tools (`sudo apt install g++ gdb cmake`,
once, for a CMake project). WSL stops a distribution that nothing on the
Windows side uses, so blit keeps a program running there for as long as its
agent does: a terminal there outlives a lost connection, as on any machine.

### Sharing a session

Two blits can edit the same files at once: one shares its session (the
host), the other joins it (a guest). There is no account and no server in
between: the guest connects to the host's blit. The commands are under
`\RS` in the command menu (share / pair) and in the command search.

#### Sharing

"Share this session…" (`\RSs`) asks how it is reached:

- on this machine, at 127.0.0.1 on a port the system gives, or on one you
  choose (for a guest on the same machine, or one that comes in through
  its own ssh tunnel: `ssh -L 4000:127.0.0.1:PORT you@here`);
- on a Unix socket, in a folder of its own that only your user can enter;
- over ssh to a host: a port on that machine's loopback reaches the
  listener here, through blit's agent there (as "Reach a port…" with `-R`
  does), for a colleague logged in on that machine;
- on the local network: every address of this machine, after asking.

blit then listens, and says the join string, which it also copies:
`127.0.0.1:41234#9f3c…` (the address, and a token made for this sharing
alone), `unix:/tmp/blit-share-x1Yz/socket#…`, or for ssh the address as
that machine names it. "Copy the join string" (`\RSc`) copies it again.
The status bar says *Sharing*, and how many guests have joined.

#### Joining

"Join a shared session…" (`\RSj`) takes the join string
(one just copied is offered). `ssh://HOST/PORT#TOKEN` joins a host's
session that listens on HOST's loopback, through ssh from here. The host's
open files come over the connection as tabs of their own (`main.c · ada`),
not from the guest's disk; files the host opens later come too, but for one over 380 MB, which blit
says is too large to share, and one it
closes is left read only, *(closed)*. Typing in a copy goes to the host,
which applies it and sends it on to everyone; saving a copy (Cmd+S) asks
the host to save its file, and says so when it has. Undo takes back your
own edits, not the others': it stops at an edit someone else made over
yours.

#### How edits meet

The host's file is the true one. Each edit is sent
as what it puts in and takes out at byte offsets, with the version of the
file it was made on. An edit made on an older version is moved over the
edits the host has applied since (two pieces of text put in at one place:
the host's first; text typed inside what someone else took out is kept),
then numbered and sent to the others, who move it over what they have
typed meanwhile. A guest has one edit at a time on its way; what it types
meanwhile follows when that one is answered. An edit the host cannot place
(older than the last few thousand it keeps), or a file read again from
disk at the host, is not guessed at: the file is sent whole again, and
what a guest had typed that was not yet taken is lost.

#### Seeing each other

Each one's cursor and selection is drawn in the
others' views of the same file, with their name after the line their
cursor is on, in their own colour. "Follow someone in the session…"
(`\RSf`) makes your view go to the file they are in and keep their
scroll; typing in a file that is shared, or choosing "Stop following"
there, ends it.

#### The terminal

"Show the terminal to the session's guests, or stop"
(`\RSt`), with a terminal in front at the host, shows it to the guests as
a read-only tab (`Terminal · ada`): what it prints, sent again whenever it
changes. Nothing a guest types reaches it.

#### Who may do what

At the host, "Make a guest of the session read only, or let them edit…"
(`\RSo`) chooses a guest who may from then on read the session's files but
not change or save them: their copies turn read only, and the host takes
nothing they send. Chosen again, the same guest may edit again. "Remove a
guest from the session…" (`\RSr`) ends one guest's connection: they are told,
and their copies stay as they were, read only. The token changes with it, so
the join string they came with no longer works. The other guests stay, and
"Copy the join string" copies the new one for anyone who joins later. A
guest who joins again starts as one who may edit.

#### Ending

"Stop sharing, or leave the shared session" (`\RSx`): at the
host, every guest is told and nothing listens any more; at a guest, the
session is left. When a guest's connection goes for any reason (the host
stopped, quit, or the network went), its copies stay as they were, read
only, *(disconnected)*, and it is said why. `blit.opt.share.name` is the
name the others see you by (your user name unless set). The listener and
its token are described under [The network](#the-network); the Lua side
is `blit.share` (see [Scripts and plugins](plugins.md#scripts-and-plugins)).

### Limits there

- The finder lists the whole folder again when it opens, across the
  connection.
- A language server's own output there is not kept (`BLIT_LSP_LOG` is for
  local ones).
- Programs a script starts run on this machine unless it asks for that one
  (`blit.system(cmd, { host = ... })`).
- A file opened there on its own has its own folder as its project folder;
  opening the project's folder sets it.

## The network

blit sends no telemetry, has no account and works offline. Nothing it
does needs the network, and it asks for nothing until something you do
needs it. Every request blit itself makes is in the network log (**Show
the network log**, `\ xN`; kept across runs in blit's cache as
`network.log`, the last megabyte), with when, what asked and where:

- the update check: blit.app's look for a newer release on GitHub
  (`blit.opt.updates.check = false` turns it off);
- grammars fetched for highlighting a language
  (see [Syntax highlighting](code.md#syntax-highlighting));
- documentation pages and docsets, devdocs, the document library's
  downloads (only when asked for);
- chip packs and their pins, CubeMX's data, libraries and Python's
  debugpy, the validation spec (each when a feature needs it, and asked);
- plugins installed or updated with `:PlugInstall` (git clone, pull,
  fetch) and pictures from the web in Markdown;
- what scripts ask for with `blit.http` and `blit.tcp` (see
  [Web pages](plugins.md#web-pages)), without the address's query, name
  or password;
- requests you send from a `.http` file (see
  [Network requests](files.md#network-requests)), without the address's query
  or password;
- GitHub through `gh` (issues, pull requests, CI runs), GitLab through
  `glab` (merge requests, pipelines), a Gitea or a
  Forgejo that is `origin`'s (the same but issues) and git's own pull,
  push and fetch from the Git tab;
- connections to other machines with ssh, and blit's agent copied there.

### Sharing a session is the one thing that listens

Nothing in blit
accepts a connection until "Share this session…" is chosen
([Sharing a session](#sharing-a-session)), and the listener closes when
sharing stops (or blit quits). By default it listens on 127.0.0.1 alone,
or on a Unix socket in a folder only your user can enter; every address of
the machine only when asked for, after a warning. Each connection must
prove within three seconds that it knows the token in the join string: a
random 128-bit one from the system's random source, made anew for each
sharing; proofs are compared in a time that does not depend on how much
of a guess was right. After
five wrong tokens the listener closes for good (those joined stay; share
again for a new token).

The token itself never goes over the connection, and nothing goes over it
in the clear. The guest's first message holds a key made for this
connection alone (X25519) and a proof that it knows the token (BLAKE2b
keyed by the token); the host checks the proof and answers with a key and
a proof of its own; every message after that is sealed with
XChaCha20-Poly1305, with a key for each way made from the two keys and the
token. Someone on the network who watches sees how much goes and when, but
not what; one who does not know the token can neither read a message nor
put one in, and since the connection's keys go with it, learning the
token later does not open a session that was recorded. Guests and hosts
from before this (sharing's version 1, which sent the token as it is) are
told "another version of blit's sharing" and not let in. What goes over it is the shared files' text, the edits, where each one's
cursor is, and the terminal shown, if one is; nothing is kept anywhere
but in the two blits.

Programs blit starts (a language server, a build, a terminal's shell) and
what plugins run with `blit.system` reach the network or not as they
would anywhere; they are not in the log. Installing a missing program goes
through the system's package manager, which says what it fetches first.

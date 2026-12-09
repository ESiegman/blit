# blit: the manual

Everything blit does and every key it has, section by section. The
[README](../README.md) is the tour; [BENCH.md](../BENCH.md) has every speed
decision with its numbers.

- [Getting it](#getting-it)
- [Using it](#using-it)
- [Modal editing](#modal-editing)
- [The window](#the-window)
- [Tabs, line numbers, indent lines, the status bar](#tabs-line-numbers-indent-lines-the-status-bar)
- [Splits](#splits)
- [Git](#git)
- [Finding files and text](#finding-files-and-text)
- [Scrolling](#scrolling)
- [Looks](#looks)
- [Settings](#settings)
- [Scripts and plugins](#scripts-and-plugins)
- [Syntax highlighting](#syntax-highlighting)
- [Side panel](#side-panel)
- [Language servers](#language-servers)
- [Working on another machine](#working-on-another-machine)
- [Profiling](#profiling)
- [Terminal](#terminal)
- [Debugging](#debugging)
- [Building](#building)
- [New projects](#new-projects)
- [Markdown preview](#markdown-preview)
- [Pictures](#pictures)
- [PDFs](#pdfs)
- [Waves](#waves)
- [SystemVerilog verification](#systemverilog-verification)
- [How it is fast](#how-it-is-fast)
- [Layout](#layout)
- [Shaders and GPU backends](#shaders-and-gpu-backends)
- [Testing](#testing)
- [Limits](#limits)

## Getting it

**The installer.** On an Apple silicon Mac or x86-64 Linux:

```bash
curl -fsSL https://github.com/ESiegman/blit/releases/latest/download/install.sh | sh
```

It fetches the latest release, checks its SHA-256 against the `.sha256`
published beside it, and puts it where you alone can write, so that blit
can update itself there (see Updates below):

- macOS: blit.app in `/Applications` (or `~/Applications` when
  `/Applications` cannot be written to). Fetched by curl, it carries no
  quarantine, so it starts without macOS's question.
- Linux: the release's tarball unpacked as `~/.local/opt/blit`, with its
  entry in the applications menu and its icon in `~/.local/share`. It
  says which of the libraries blit takes from the system are missing,
  and on Arch the `pacman` line that installs them (`vulkan-icd-loader`,
  `fontconfig`, `freetype2`, and the GPU's Vulkan driver).

Either way the `blit` command is linked into `/usr/local/bin`, or
`~/.local/bin` when that cannot be written to (it says so if that is not
on the PATH). What it put in place is listed in
`~/.local/share/blit/installed`. Running it again installs the latest
over what is there; `sh -s -- --version v0.2.0` installs that release,
`--dir` and `--bin` choose other folders, `--no-menu` leaves out the
Linux menu entry, and `--system` (as root, Linux) installs for everyone
in `/opt/blit` and `/usr/local` (blit cannot update itself there; run the
installer again for a new release).

**Uninstalling.** `blit --uninstall` takes out what the installer put in:
blit.app or `~/.local/opt/blit`, the `blit` command (only if it is a link
to that blit), and the menu entry and its icons. Your settings
(`~/.config/blit`) and blit's data (`~/.local/share/blit`: grammars, local
history, plugins) stay unless `--purge` is given too, which takes them and
blit's cache out as well. Without a blit to run it, the installer does the
same: `curl -fsSL https://github.com/ESiegman/blit/releases/latest/download/install.sh | sh -s -- --uninstall`.
A blit from Homebrew is `brew uninstall blit`; an AppImage is deleted as
it is.

**From its sources.**

```bash
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=g++-16
cmake --build build
./build/blit path/to/file
```

Needs SDL3 and FreeType. On macOS: `brew install sdl3 freetype gcc`, and
Apple's Command Line Tools (`xcode-select --install`), whose clang builds
the Metal side. Lua 5.5, tree-sitter, HarfBuzz (ligatures), Hunspell
(spelling on Linux, with an en_US dictionary), Vulkan's headers, SQLite,
lexbor, libfst and OpenEXR are in `third_party`, at pinned versions (each
folder's `VERSION` says which, where from and its checksum), and are
compiled in.

**On Linux** the same commands build it with the system's GCC 16
(`-DCMAKE_CXX_COMPILER=g++`). It needs the Vulkan loader and a
Vulkan driver (Mesa's RADV for AMD, ANV for Intel, NVIDIA's own), and
fontconfig, which says which font is the system's monospace one and which
fonts have the characters it lacks; and for pictures libpng,
libjpeg-turbo, giflib and libwebp, linked in, and, loaded only when an SVG
is first shown (only its headers are needed to build), librsvg, which
draws through cairo; PDFs are read by poppler's programs (`pdfinfo`,
`pdftoppm`, `pdftotext`, `pdftohtml`: poppler-utils, or `poppler` on
Arch), run apart from blit; on Arch:
`pacman -S gcc cmake ninja sdl3 freetype2 fontconfig vulkan-icd-loader
vulkan-radeon libpng libjpeg-turbo giflib libwebp librsvg poppler` (`vulkan-intel` for Intel; built
without librsvg's headers it has no SVG). Web
pictures in the Markdown preview are fetched by `curl`.
`vulkan-validation-layers` lets `--debug-gpu` check every Vulkan call.
There is no app bundle; `blit` in a terminal and "Put the blit command on
the PATH" work as below. The window is a Wayland (or X11) one through SDL.

Syntax colours need grammars, which blit installs itself when asked:
`./build/blit --install-grammar all` (see [Syntax highlighting](#syntax-highlighting)).

That build is the editor and nothing else. The tests, the benchmark tools and
the editor's own benchmark and screenshot modes are compiled only in a Debug
build; see [Testing](#testing).

**blit.app.** The same build makes `build/blit.app` beside the program: its
icon in the Dock, Spotlight and Launchpad, and "Open With" in the Finder
for text, source code, pictures, PDFs and folders (blit is offered there,
never made the default). `cmake --install build --prefix /Applications`
puts it in Applications (or drag it there). It is signed for this Mac only
(ad hoc). Started from the Dock, blit has launchd's bare PATH, which has
none of Homebrew's programs; it takes the environment your login shell has
instead: its PATH, and the variables it sets that blit was not given (kept
in `~/Library/Caches/blit/login-env` and asked for again in the background
each time, so only the first start waits for the shell). On Linux, a blit
started from the desktop's launcher (with no terminal) does the same, from
`~/.cache/blit/login-env`. `BLIT_LOGIN_ENV=1` asks for it however blit was
started, `=0` never.

**From the Releases page.** Each version tag (`v0.2.0`) builds blit on
GitHub (`.github/workflows/release.yml`) and attaches, with their SHA-256:

- `blit-VERSION-macos-arm64.zip`: blit.app, with the libraries Homebrew
  gave the build copied inside it, so it runs on a Mac without them. It is
  signed ad hoc, so macOS stops the first start of a downloaded copy:
  right-click it and choose Open, or `xattr -dr com.apple.quarantine
  /Applications/blit.app`.
- `blit-VERSION-x86_64.AppImage` and `blit-VERSION-linux-x86_64.tar.gz`:
  the same files for any Linux as new as the glibc they need (2.38: Ubuntu
  24.04, Fedora 39, Debian 13 and newer). They carry SDL3, Lua 5.5 and
  tree-sitter beside the program and take glibc, the Vulkan loader,
  fontconfig and FreeType from the system; the workflow starts both on
  stock Ubuntu and Fedora before it releases them. Unpack the tarball
  anywhere and run `bin/blit` (`bin/`, `lib/` and `share/` stay together).

A release can also be made by hand, `gh workflow run release.yml -f
tag=v0.3.0`, and with `-f publish=false` everything is built and kept with
the run, and nothing is released (run from a branch, it builds that
branch). Each release carries `install.sh` too, which is what the
installer's address (`releases/latest/download/install.sh`) fetches.

**Updates.** A blit from the Releases page looks for a newer release on
GitHub when it starts, and again each day it is left open
(`blit.opt.updates.check = false` stops that); "Check for updates" looks
at any time. None of it holds up the start or the typing: curl, the
checksum and the swap are programs run apart. If there is a newer
release, blit fetches the file for this blit, checks its SHA-256 against
the `.sha256` published beside it, checks its minisign signature (the
`.minisig2` beside it) against the release key built into this blit, and
puts it in place: blit.app is
unpacked beside the one there and the two swapped, the installer's
`~/.local/opt/blit` the same from the tarball, the AppImage written
beside it and renamed over it. The new version is the one that starts
next time. A blit the installer put in place, an AppImage, or blit.app
in an Applications folder is updated without asking
(`blit.opt.updates.auto = false` asks first: at the start, with a
message whose Install button installs it); any other blit.app (one built
here) is asked about first. A blit installed some other way (Homebrew,
the tarball unpacked by hand, a build of your own) is only told that a
new release is out; a build of your own never looks by itself.

The signature is what makes an update safe: the `.sha256` comes from the
same release as the file, so anyone who could publish a release could
match it, but the release key's secret half is kept off GitHub. The key
is minisign 2.0's default kind, SLH-DSA (post-quantum: a `.minisig2`
signature), and blit takes minisign's older Ed25519 keys and `.minisig`
signatures too. A blit built with the key (`packaging/release-key.pub`,
built in when it is in the sources) installs only a file signed by it, and signed as that very
file (its name, with its version, in the signature's trusted comment, so
an older release's file cannot pass for a newer one); a release without a
signature is not even fetched, and one whose signature is not good is
deleted, each said. `blit --verify-release FILE NAME` makes the same
check by hand. A build without the key (`packaging/release-key.pub`
taken out) goes by the SHA-256 alone. How a release is signed: `packaging/sign.sh` (the release
workflow leaves the release a draft until it is). The release builds take their version from the tag
(`-DBLIT_VERSION`); other builds say they are `project()`'s version in
CMakeLists.txt.

**From Homebrew.** This repository is a tap of its own:

```bash
brew tap ESiegman/blit https://github.com/ESiegman/blit
brew install --HEAD ESiegman/blit/blit
```

That builds blit.app from `main` and puts `blit` on the PATH (the
repository is private: brew's git needs to reach it, which `gh auth
setup-git` sees to).

**`blit` in a terminal.** With a blit already running, `blit file` opens
the file as a tab in its window and returns at once; with none running it
starts one. `blit a.cpp b.cpp` opens both, `blit src/main.cpp:42` (or
`:42:7`) opens at a line and column as compilers and grep print them, and
`blit DIR` opens a folder to work in. `blit -w file` waits until the file's
tab is closed, for git (`git config --global core.editor "blit -w"`), and
`blit -n` starts a blit of its own even with one running. `blit -` reads
what comes on stdin into a new untitled tab (`make 2>&1 | blit -`), in the
blit running if there is one. The command
"Put the blit command on the PATH" (Cmd+Shift+P) links this program as
`/usr/local/bin/blit`, or `~/.local/bin/blit` when that cannot be written
to. Each program file has its own: a build being worked on never hands its
files to the blit in Applications. (A socket in the user's temporary
folder, `blit-UID-HASH.sock`, readable by that user alone.)

**Scripts asking a running blit.** `blit --remote-query state` prints the
running blit's state as a line of JSON: the working folder, every tab
(path, split, which is in front, modified, terminal), the cursor's file,
line and column, and what is working. `blit --remote-command NAME` runs a
command as the command search names it (or the start of its name; one that
starts with `:` is an Ex command, with Vim's modes on), and `blit
--remote-eval LUA` runs Lua there as init.lua runs and prints what it
returns (`blit --remote-eval "blit.info().path"`). Each prints
`{"ok":true,...}` and exits 0, or `{"ok":false,"error":"..."}` and exits
1; with no blit running it says so and exits 1. They go through the same
socket, which takes them only from the account blit runs as (the socket's
mode is the user's alone, and blit checks the caller's user id too): what
`--remote-eval` runs is no more than init.lua could. `--remote-query
network` gives the network log (below) as JSON.

### Where blit keeps things

Settings are in `~/.config/blit` (`$XDG_CONFIG_HOME/blit`), data blit
installs (grammars, local history, plugins) in `~/.local/share/blit`
(`$XDG_DATA_HOME`), what can be made again in `~/.cache/blit`
(`$XDG_CACHE_HOME`; `~/Library/Caches/blit` on a Mac), and what blit makes
for a project in its state folder, `~/.local/state/blit`
(`$XDG_STATE_HOME`; `~/Library/Application Support/blit` on a Mac):
`projects/NAME-HASH/`, named for the project's folder and a hash of its
whole path, holds its kept profiles, benchmark results, size maps, ILA
captures, wave views, GPU dumps and captures. Nothing of that is written
into the project, so there is nothing to keep out of git.

Older blits kept these in the project's own `.blit/` folder. Where that
folder is there already (`.blit/profiles`, `.blit/bench`, ...), blit goes on
reading and writing it, so nothing kept is lost; `blit.opt.project.state_in_repo
= true` keeps all of it there for every project, as before. A project on
another machine keeps it in its `.blit/` there. `.blit/run.json`,
`.blit/tasks.json`, `.blit/init.lua` and `.blit/env` are the project's own
settings, written by you, and stay where they are. `blit --doctor` prints
the folders and, for the folder it is started in, its state folder.

### When blit crashes

`blit.opt.crash.reports = true` keeps a report of each crash of blit's
own (a bad address, an abort, an exception nobody caught): what ended it
and what was running, written into `crashes/` in blit's cache
(`~/.cache/blit/crashes`, `~/Library/Caches/blit/crashes` on a Mac) as
it ends. The next start says so once ("blit crashed the last time it
ran (SIGSEGV)") with **Open**, which shows the report with its frames
named by atos or addr2line (and their files and lines where blit was
built with debug information), written beside it as a `.txt`. It is off
unless turned on. Nothing is sent anywhere: the report stays on this
machine until you attach it to a bug report yourself. The system's own
report is made as before (macOS's `.ips` in Console, a core where the
system keeps them). Not on Windows yet.

### On a Linux desktop

**Typing with an input method.** Chinese, Japanese and Korean input
methods (fcitx5, IBus) work in the text and in the terminal: what is being
composed is drawn at the cursor, underlined, its chosen part as a
selection, and the input method's list of candidates is told where the
cursor is, so it opens beside it, and follows the cursor as it moves. Dead
keys and the Compose key come to blit as the letters they make. SDL picks
the input method up from the usual variables (`XMODIFIERS`,
`GTK_IM_MODULE`; on Wayland the text-input protocol); `blit --doctor` says
which are set and whether fcitx5 or IBus is running.

**Shortcuts on other keyboard layouts.** A shortcut is the key in its
place: on AZERTY, QWERTZ, Dvorak or Colemak, Ctrl+Z is the key that says Z
on that keyboard, and with a Cyrillic, Greek, Hebrew or Arabic layout it
is the key where a US keyboard has Z, so Ctrl+С (the key of C) copies.
Typing is not changed: the text gets the layout's letters. blit never
takes the Super (Windows) key on Linux, so a tiling window manager
(i3, Sway, Hyprland, GNOME's) can have all of it; no keymap of its own is
needed for that.

**Many folders, and folders on the network.** On Linux the tree and the
open files are watched with inotify, which has a limit on the folders one
user may watch (`fs.inotify.max_user_watches`, as low as 8192 on some
systems). When it is reached blit says so once, with the `sysctl` line
that raises it, and looks at the folders it could not watch every two
seconds instead. Folders on NFS, SMB, sshfs and other FUSE mounts, 9p (a
virtual machine's or WSL's shared folders) and the like are looked at the
same way, since inotify does not hear what other machines change there:

```lua
blit.opt.panel.watch_poll = "network"  -- "always": every folder looked at, never heard; "never": inotify alone
```

**Saving files that are not yours.** Saving keeps the file's owner and
group (as far as you may), its mode, extended attributes (SELinux's label,
`user.` ones) and ACL, writes through a symbolic link to the file it names,
and writes a file with more than one hard link in place, so every name
still sees it. When the file cannot be written (`/etc/hosts`), the save
asks whether to **Save with sudo** (also in the command search, `\ f R`
in the command menu, and `blit.run("Save with sudo")` from Lua): blit writes the text to a file of
its own and copies it over with `pkexec` (in a desktop session where there
is one; its own dialog asks for the password), else `sudo`, whose password
blit asks for in its own box and passes on without keeping it
(`BLIT_SUDO` names another program that takes the same arguments as
sudo). On a Mac it is macOS's administrator dialog. The file is copied
with `cat`, so it keeps its owner, mode and the rest.

**The system's file dialogs.** With `blit.opt.files.native_dialogs =
true`, Open a file, Open a folder and Save as use the desktop's dialogs
(through the XDG desktop portal, or zenity) instead of blit's box. blit's
box completes paths as they are typed (Tab completes the folder or name,
`~/` starts at home) and is what is used when the portal is not there or
the file is on another machine. When neither the portal nor zenity can
show one, blit says why on the bottom line and asks in its own box.
SDL chooses the way (the portal, else zenity); `SDL_FILE_DIALOG_DRIVER=zenity`
(or `portal`) in the environment makes it use that one. A run with no
window (`blit --script`) shows none unless that variable is set.

**When the GPU cannot be used.** blit draws with Vulkan. Where there is no
Vulkan driver for the GPU (a virtual machine, a remote desktop, an old
card), blit tries again with Mesa's lavapipe, which draws with the CPU,
and says so; `blit --software` (or `BLIT_SOFTWARE=1`) uses it from the
start. When lavapipe is not installed either, blit says which package has
it (`mesa-vulkan-drivers` on Debian, Ubuntu and Fedora, `vulkan-swrast` on
Arch). Drawing with the CPU is slower but everything works.

**`blit --doctor`** prints what blit sees of this machine and stops: the
video driver (Wayland or X11) and each display's size, scale and refresh
rate, the input method, whether it draws with the GPU or the CPU, the
monospace font fontconfig gives, the inotify limits, the folders above,
what the login shell's PATH has that blit's lacks, whether motion is
reduced, how Save with sudo would ask, and whether the desktop portal is
running. Paste it into a bug report.

## Using it

Started with no file, blit shows its start screen: its name, what can be
done first, and the files and folders opened lately (Recent, with their
icons). Each has a key, in one column at the left, and its shortcut at the
right: `n` a new file (or Cmd+N), `p` a new project (the New project tab:
see [New projects](#new-projects)), `o` a file opened by its path, `f` Go
to file, `s` Search in files, `d` a folder to work in, `r` a server to
connect to, `c` the settings, `q` quit, and `1` to `9` what was
opened lately (a folder becomes the project folder and the side panel shows
it). The arrows and Enter, or the mouse, do the same. On the welcome page
(the studio frame's) the keys start on New Project, and each arrow (or `h`
`j` `k` `l`) goes to what is beside the chosen thing that way, as the page
is laid out: along the big buttons and the small ones under them, down
Recent Projects, across to the templates beside it and around their grid,
where Enter starts a project of that kind; a run of Up and Down keeps to
the column it began in. Tab and Shift+Tab (and on a Mac Ctrl+N and Ctrl+P;
elsewhere those are New file and Go to file, as everywhere) go in the order
the page reads in, Home and End to its first and last. In the plain frame
the page is one column, and Up and Down (`j` and `k`) go down it. Esc
leaves an empty file to type into. The status bar shows the project folder
and the settings file (a click opens it). It goes once something is
opened. The files and folders opened lately (up to 30) are kept in
`recent` in blit's data folder (`~/.local/share/blit`, or under
`$XDG_DATA_HOME`). `blit.opt.editor.start_screen = false` starts with an
empty file instead. Ctrl+Tab goes between its two tabs, Start and New
project.

**Sessions.** A folder opened to work in (from Recent, with `d` or
Cmd+Shift+O, by `blit DIR`, made by New project, or another worktree from
the Git tab) comes back as it was left when it is opened again: the tabs
of each split in their order, the splits and their sizes, each file's
cursor and view and the language chosen for it from the status bar, the
side panel (shown or not, its tab, its width: in a window narrower than
the one it was dragged in, half the window at most, or two fifths if it
is wider than `panel.width`), the Build tab's task, the
Python chosen for the project, and
the breakpoints (with their conditions, hit counts and messages, and
those disabled), the
functions' and the expressions watched, Vim's registers, marks,
history and jumps (see "Kept with the project" under Modal editing), each
file's folds that are closed (by their lines), the terminals open (a shell
in the folder each was in when blit quit, which a session with no
terminal of its own opens in the split along the bottom), each run
configuration's last arguments, and the path mappings chosen (see
Debugging). A folder's row
in Recent says what will come back (`blit  ~/Dev · 7 tabs`). The session
is written when blit quits and when another folder is opened, one small
file per folder in `sessions` beside `recent`. A file that is gone is left out
(and a split left with nothing goes); a folder on another machine
(`ssh://`) gets its tabs at once and their text when the connection is up,
as any file there does. Opening another folder takes the window over:
tabs it already has keep their changes and undo, and a file with changes
not saved, a terminal still running or a profile stays, in the split with
the keyboard; the rest close (they are in the last folder's session). A
file opened on its own (`blit FILE`) leaves the sessions alone.
`blit.opt.editor.restore = false` turns all of it off.

**Several folders in one session.** "Add a folder beside the project…" (`\`
f A) puts another folder beside the one open (a firmware repository
beside the FPGA's and the host tool's, say), as VS Code's multi-root
workspaces do. The Files tab shows it after the first folder's rows, as
a top folder of its own with its name in bold; Go to file and Search in
files take in its files too, named by their path from the first folder
(`../fpga/rtl/top.sv`). The Git tab is the repository of the file in
front: the first folder's, or the other's while one of its files is in
front (a terminal or another tab of no file's leaves it as it was). The
folders added are kept in the first folder's session and come back with
it; opening another folder takes them away with the last one's session.
"Remove a folder added beside the project…" (`\` f D) takes one out, its tabs
left open. A folder added on another machine is shown in the Files tab,
but Go to file and Search in files take in only those on the machine the
first folder is on.

**A folder in a new window.** "Open a folder in a new window…" (`\` f W)
starts another blit on the folder chosen, with that folder's own
session, and this window keeps its own. (A tab moved to a window of its
own is another thing: see below.)

**Unsaved snapshots.** A few seconds after a change, the session is written
again (on the same thread, only when something in it has changed), and
with it the text of each tab with changes not saved, a new file's too:
one file each in a folder beside the session, written again only when
its text has changed, and gone once the tab is saved or closed. So when
blit ends without being asked (killed, a crash, the machine going down),
opening the folder again brings those changes back: a file's in its tab,
not saved, as one edit (one undo goes back to the text on disk), and a new
file's in a new tab. A file changed on disk since keeps the text it has,
and its changes come in a new tab, which is said. Quitting and choosing
"Don't Save" keeps none. Files on another machine, and those over 64 MB,
are not kept.

**Programs it runs.** Much of what blit does is done by another program
(git, gh, a language server, a debugger, a build's tools, a flash tool,
curl, docker, ssh), on the machine the work is on. When that program is
not there, blit says so where the feature shows how it went, naming the
program and the machine: `gh is not installed on this Mac`, `cmake is not
installed on lab`.

When something you'd see the result of needs a program that isn't there
(a build, a flash, a profile, a command typed in a terminal, a language
server's errors in a file you open, spelling, git's marks, the start
screen's facts), and blit knows how to install it on that machine, the
message that says it is missing has an **Install** button, each time it
is needed again. "Install a missing program…" in the command search lists
every one found missing so far. Choosing one asks the machine what it
installs with (pacman, apt, dnf or yum, zypper, apk, Homebrew or MacPorts,
and uv for Python's tools) and whether its package lists have the program,
then asks you first, saying where it comes from and how much it fetches
with what it needs ("hunspell hunspell-en-us from archive.ubuntu.com
(0.8 MB, 5 packages with what they need)"). blit installs only through
those: where none of the machine's package managers has the program, it
says so and installs nothing. A step that needs root runs as it is where
blit is root, with sudo where sudo asks nothing, with doas where doas asks
nothing, and otherwise asks for sudo's password in blit's box, the way
ssh's questions are asked. A program that needs Python packages it can't
find (rocprof-compute's analyze step) gets a venv of blit's own,
`~/.local/share/blit/venvs/NAME`, made with uv where it is there (with
Python 3.12) and else with the newest `python3.N` there; blit runs that
program with it from then on. ROCm's tools come from AMD's repository
where the machine has it (`amdrocm-profiler10.1` for ROCm 10.1's
rocprof-compute), so they match the ROCm there. What it ran and printed
is in `:messages`.

A message (bottom right) wraps to as many lines as it has, twelve at
most, broken between words or after a path's `/`, the home folder as `~`;
one longer than that ends in "…" and has an **All of it** button. Three
are on show at most, and one said again while it is on show is counted
("(2×)") rather than shown twice.
Every message is kept whole: **Show the messages** (in the command search
and the Help menu; `:messages` with Vim's keys) shows the last forty. The
Git tab's line on how a command went wraps too, and where git said more
than its reason, Enter (or a click) on it shows all git said.

**Muting a kind of message.** A right click on a message (bottom right)
offers "Mute messages like this"; in the Messages tool window, Mute (or
`m`) does the same for the one chosen; "Mute messages like…" in the
command search picks from the kinds said lately, and "Unmute messages…"
takes one back. A kind is the message with its numbers as `#`, its quoted
words as `"..."` and its paths as `...`, so "Built in 3.2 s" and "Built in
41 s" are one. The kinds are kept in `notify.muted` in init.lua (a list;
an entry also mutes every message that starts with it, so `"Git:"` mutes
all of Git's). A muted message is still kept for Show the messages and
`:messages`; a message with a button (one that asks something) is never
muted. No message takes the keyboard: typing goes on where it was.

Everything blit does can be done from the keyboard. **Cmd+Shift+P**
(Ctrl+Shift+P elsewhere) searches every command by its name or its keys,
shows the keys of each, and runs the one chosen; typing `cmd+b` finds what
Cmd+B does, and Option+K (Alt+K elsewhere), then any keys, looks those keys
up. The scripts' commands are there too.

blit is a modal editor: it starts in Normal mode, where keys are commands,
and `i` is what makes typing type. The modes and keys are Neovim's defaults;
[Modal editing](#modal-editing) says what is there. `blit.opt.editor.modal = false`
in init.lua makes it an editor without modes, where the table below is
all there is to know. With modes on, the table is still true of Insert mode,
and everything in it that has Cmd in it works in every mode. Without a Cmd
key (Linux), Vim's own Ctrl keys come first in its modes, and the editor's
commands they would take are on Ctrl+Shift or Alt there: see [Keys without
Cmd](#keys-without-cmd). The "elsewhere" column is without modes.

| | macOS | elsewhere |
|---|---|---|
| Move | arrows, Home/End, Page Up/Down | same |
| By word | Option+Left/Right | Ctrl+Left/Right |
| Line start/end | Cmd+Left/Right | Home/End |
| Document start/end | Cmd+Up/Down | Ctrl+Home/End |
| Select | Shift with any movement, drag, double-click (word), triple-click (line) | same |
| Delete word | Option+Backspace/Delete | Ctrl+Backspace/Delete |
| Delete to line start | Cmd+Backspace | |
| Copy / cut / paste | Cmd+C / X / V | Ctrl+C / X / V (or Ctrl+Shift+C / X / V) |
| Undo / redo | Cmd+Z / Shift+Cmd+Z | Ctrl+Z / Ctrl+Y or Ctrl+Shift+Z |
| Select all | Cmd+A | Ctrl+A (or Ctrl+Shift+A) |
| Expand the selection to what the syntax tree has around it / shrink it back | Ctrl+Shift+Cmd+Right / Left | Alt+Shift+= / - |
| Fold / unfold the block at the cursor | Cmd+Option+[ / ] | Ctrl+Alt+[ / ] |
| Move the line (or the lines chosen) up / down; copy them below / above | Option+Up / Down; Option+Shift+Down / Up | Alt+Up / Down; Alt+Shift+Down / Up |
| Select the word, then add the next match as a caret / add every match | Cmd+D / Cmd+Shift+L | Ctrl+D or Alt+D (Ctrl+D is Vim's in its modes) / Ctrl+Shift+L |
| Add a caret on the line above / below | Ctrl+Shift+Up / Down | Ctrl+Alt+K / J |
| Add a caret (or take one away) / a column of carets | Option+click / Option+drag | Alt+click / Alt+drag |
| Skip this match for the next / take back the caret added last | Cmd+Option+Shift+D / Cmd+U | Ctrl+Alt+Shift+D / Ctrl+U or Alt+U |
| A caret at the end of each line selected | Option+Shift+I | Alt+Shift+I |
| Save / open (in a new tab) | Cmd+S / Cmd+O | Ctrl+S / Ctrl+O (or Alt+O) |
| Save as… / save all | Cmd+Shift+S / Cmd+Option+S | Ctrl+Shift+S / Ctrl+Alt+S |
| Open a folder | Cmd+Shift+O | Ctrl+Shift+O |
| Command search: every command, by its name or its keys; in it, look up the keys pressed next | Cmd+Shift+P; Option+K | Ctrl+Shift+P; Alt+K |
| Search everywhere: files, the project's symbols, commands and settings | Cmd+K | Ctrl+K or Ctrl+Shift+K (Ctrl+K is Vim's in Normal mode) |
| Go to file / Search in files (from one to the other, keeping what is typed) | Cmd+P / Cmd+Shift+F | Ctrl+P / Ctrl+Shift+F |
| Pin the file in front (or unpin it) / go to pinned file 1 to 4 | Option+0 / Option+1 ... Option+4 | Alt+0 / Alt+1 ... Alt+4 |
| Find in this file; the next / previous match | Cmd+F; Cmd+G / Cmd+Shift+G | Ctrl+F (or Alt+F); F3 / Shift+F3 |
| Replace in this file / in files (in Find or Search in files, the field Replace with) | Cmd+Option+F / Cmd+Shift+H | Ctrl+Alt+F / Ctrl+Shift+H |
| The next / previous hit of Search in files (or of the references found, after them) | F4 / Shift+F4 | F4 / Shift+F4 |
| The next / previous problem: the open runs' of the Build tab, across runs and files (else the language servers', across files) | F8 / Shift+F8 | F8 / Shift+F8 |
| Go to the definition; peek at it; find references; rename | F12; Option+Shift+F12; Shift+F12; F2 | F12; Alt+Shift+F12; Shift+F12; F2 |
| Soft wrap on or off, for the file in front | Option+Z | Alt+Z |
| Go to the implementation / the type definition; the header or source | Cmd+F12 / Cmd+Shift+F12; Option+F12 | Ctrl+F12 / Ctrl+Shift+F12; Alt+F12 |
| The file's outline / a symbol in the project | Cmd+Option+O / Cmd+Option+P | Ctrl+Alt+O / Ctrl+Alt+P |
| Format the file (or the lines selected); fixes and refactorings here | Option+Shift+F; Option+Enter | Alt+Shift+F; Alt+Enter |
| New file / close tab | Cmd+N (or Cmd+T) / Cmd+W | Ctrl+N (or Ctrl+T) / Ctrl+W (or Ctrl+F4) |
| Next / previous tab | Ctrl+Tab / Ctrl+Shift+Tab, or Cmd+Shift+] / [ | Ctrl+Tab / Ctrl+Shift+Tab, or Ctrl+PageDown / PageUp |
| Tab 1 to 8, last tab | Cmd+1 ... Cmd+8, Cmd+9 | Ctrl+1 ... Ctrl+8, Ctrl+9 |
| Move the tab left / right | Cmd+Option+Shift+[ / ], or Ctrl+Shift+PageUp / PageDown | Ctrl+Alt+Shift+[ / ], or Ctrl+Shift+PageUp / PageDown |
| Split right / split down (Go to file for what goes in it) | Cmd+\ / Cmd+Shift+\ | Ctrl+\ / Ctrl+Shift+\ |
| Close the split (its tabs join the one beside it) | Cmd+Shift+W | Ctrl+Shift+W |
| Keyboard to the split on that side | Cmd+Option+arrow | Ctrl+Alt+arrow |
| The tab to the split on that side (a new one if there is none; a split's only tab takes its split beside the one next to it) | Cmd+Option+Shift+arrow | Ctrl+Alt+Shift+arrow |
| The split wider / narrower, taller / shorter | Cmd+Ctrl+Right / Left, Down / Up | Ctrl+Alt+Shift+L / H, J / K (Vim's Ctrl-W > <, + - too) |
| The terminal along the bottom, with the keyboard; from there, back to the text (it hides, still running) | Ctrl+\` | Ctrl+\` |
| Another terminal there | Ctrl+Shift+\` | Ctrl+Shift+\` |
| The Problems / Git / Profile tab of the side panel (again: the keyboard back to the text) | Cmd+Shift+M / Ctrl+Shift+G / Cmd+Shift+R | Ctrl+Shift+M / G / R |
| The Build tab; run its chosen task (the Run button); stop it | Cmd+Shift+U; Cmd+Shift+B; Cmd+. | Ctrl+Shift+U; Ctrl+Shift+B; Ctrl+. |
| Flash the board (the run configuration's) | Cmd+Ctrl+B | Alt+Shift+B |
| A new project (the start screen's New project tab, in a tab of its own) | Cmd+Option+N | Ctrl+Alt+N |
| Markdown preview, a notebook's view, or an SVG's picture, beside the file | Cmd+Shift+V | Ctrl+Alt+V (Ctrl+Shift+V pastes) |
| Blame column on or off | Cmd+Option+B | Ctrl+Alt+B |
| Back / forward through the places jumps started from (Go to file, Search in files, a problem, a definition or any place a name leads, Vim's G, a search, a mark) | Ctrl+- / Ctrl+Shift+- | Alt+Left / Alt+Right |
| Font size | Cmd+= / Cmd+- / Cmd+0 | Ctrl+= / Ctrl+- / Ctrl+0 |
| The split with the keyboard's own text size (see [Splits](#splits)) | Cmd+Option+= / Cmd+Option+- / Cmd+Option+0 | Ctrl+Alt+= / Ctrl+Alt+- / Ctrl+Alt+0 |
| The settings | Cmd+, | Ctrl+, |
| Quit | Cmd+Q | Ctrl+Q |

The [side panel](#side-panel):

| | macOS | elsewhere |
|---|---|---|
| Show or hide it | Cmd+B | Ctrl+B (or Alt+B) |
| Keyboard to the file tree, and back | Cmd+Shift+E (Esc goes back) | Ctrl+Shift+E |
| In the tree | Up/Down, Page Up/Down, Home/End; Right opens a folder, Left closes it; Enter opens; a name's first letters pick it | same |
| New file / new folder | Cmd+N / Cmd+Shift+N | Ctrl+N / Ctrl+Shift+N |
| Rename (the name is selected, not its extension: typing replaces it; an arrow key types onto it; Cmd+A selects it all) | F2 | F2 (Ctrl+A) |
| Move to Trash (all those chosen) | Delete or Cmd+Backspace | Delete |
| Choose one more / the rows from the selected one | Cmd+click / Shift+click | Ctrl+click / Shift+click |
| Read the folders again | Cmd+R | Ctrl+R |
| The menu a right click opens (then Up/Down, Enter) | Shift+F10 or the Menu key | same |
| The folder above the working folder | Cmd+Up | Ctrl+Up |
| Next tab of the panel (while it has the keyboard) | Ctrl+Tab | Ctrl+Tab |

With a [language server](#language-servers) running:

| | macOS | elsewhere |
|---|---|---|
| Complete here | Ctrl+Space or Option+Esc | Ctrl+Space or Alt+Esc |
| In the list | Up/Down, Page Up/Down; Enter or Tab accepts; a click picks | same |
| Describe what is under the cursor | Cmd+I | Ctrl+I (or Ctrl+Shift+I) |
| Signature of the call being typed | Ctrl+Shift+Space | same |
| Go to definition (Ctrl+- comes back, Alt+Left elsewhere) | F12 or Cmd+click | F12 or Ctrl+click |
| Close popups | Esc | Esc |

**Back.** Every jump goes into one list, across files, with or without a
language server: Go to file (and its `:120`), Search in files and F4, a
problem (F8, or a row of the Problems tab), a file opened from the side
panel, a definition, and Vim's own long moves (`G`, `gg`, a search, `%`,
a mark). Ctrl+- walks back through it in any mode, and Ctrl+Shift+-
forward again (Alt+Left and Alt+Right elsewhere); Vim's Ctrl-O and Ctrl-I
walk the same list. As in Vim, a
line is in it once, and walking back from the end first notes where the
cursor is, for forward to come back to.

In a profile's tab: Up/Down choose a function, Enter opens its source,
Space zooms the flame graph into it (again: back out), Esc zooms out. In a
terminal: Cmd+A selects all of it, history included, for Cmd+C (elsewhere
Ctrl+Shift+A and Ctrl+Shift+C: Ctrl alone is the program's there).

### Keys without Cmd

Where there is no Cmd key (Linux), Ctrl is the editor's key, as Cmd is on a
Mac, and Ctrl also moves by words (Ctrl+Left and Right, Ctrl+Backspace and
Delete), as Option does on a Mac. Vim needs Ctrl as well, and the rule is
the one Zed and VS Code's Vim extension keep: **with modes on, while the
text has the keyboard, a Ctrl key Vim knows is Vim's**, in Normal, Visual,
Insert and Command-line mode. In Normal and Visual mode those are Ctrl-O and
Ctrl-I, Ctrl-W (then h, j, k, l, s, v, c ...), Ctrl-V, Ctrl-R, Ctrl-F, B,
D, U, E and Y, Ctrl-A and Ctrl-X, Ctrl-T, Ctrl-C, Ctrl-[ and Ctrl-]; in
Insert mode Ctrl-W, U, H, R, O, J, M, N, P, T, D, A, V, Q, E and Y; on the
command line Ctrl-W, U, H, R, J, M and C. Ctrl+N and Ctrl+P outside Insert
mode are the exception: in Vim they are only j and k by other names, so
they stay a new file and Go to file. An editor's command whose Ctrl key
Vim takes is on **Ctrl+Shift** as well, as a terminal's copy and paste
are, or on **Alt** where Ctrl+Shift already has a command of its own; those
work without modes too. In the box that finds things, the side panel, the
start screen, and with modes off, Ctrl is the editor's throughout, and a
command run from the command search is always the editor's. The command
search lists first the key that works in the tab in front, and keys looked
up there (Alt+K) that are Vim's say so: "Ctrl+W is Vim's in Normal mode
here: Close the tab is Ctrl+F4".

| | Without modes | In Vim's modes |
|---|---|---|
| Copy / cut / paste | Ctrl+C / X / V | Ctrl+Shift+C / X / V (or y, d, p) |
| Select all | Ctrl+A | Ctrl+Shift+A |
| Redo | Ctrl+Y or Ctrl+Shift+Z | Ctrl+Shift+Z (or Ctrl-R) |
| Close the tab | Ctrl+W | Ctrl+F4 (or `:q`) |
| Open a file | Ctrl+O | Alt+O |
| Find in this file | Ctrl+F | Alt+F (or `/`) |
| Show or hide the side panel | Ctrl+B | Alt+B |
| Describe what is under the cursor | Ctrl+I | Ctrl+Shift+I |
| New file / Go to file | Ctrl+N or Ctrl+T / Ctrl+P | Ctrl+N / Ctrl+P (not in Insert mode, where they complete) |

Ctrl+Shift+V pastes in any tab, the terminals' too, so the Markdown preview
is Ctrl+Alt+V; every arrow chord is taken (Ctrl with one moves by words,
Ctrl+Alt between splits, Alt+Shift copies lines), so a split is made wider
or taller with Ctrl+Alt+Shift and H, J, K, L, the selection is expanded
and shrunk with Alt+Shift+= and Alt+Shift+-, and a caret is added above or
below with Ctrl+Alt+K and J; Ctrl+Home and Ctrl+End go to
the ends of the file (Vim's gg and G outside Insert mode). In a terminal
tab Ctrl alone is the program's: copying, pasting, choosing all and
clearing are Ctrl+Shift+C, V, A and K there, Ctrl+Shift and Ctrl+Alt+Shift
keys are the editor's, as are Ctrl+Alt and the arrows (the splits),
Ctrl+Tab, Ctrl+\` and Ctrl+F4. Shortcuts the editor shows are written in
words (Ctrl+Shift+P), not in a Mac's symbols.

Scroll with the wheel or touchpad, or drag the bar at the right edge. Drop a
file on the window to open it in a tab, or a folder to work in it (as `d`
does). `blit --help` lists the options (`--config`, `--font`, `--size`,
`--line`, `--info`, `-n`, `-w`).

## Modal editing

Normal, Insert, Replace, Visual, Visual Line and Visual Block modes and a
command line, with the keys Neovim has out of the box. The status bar
starts with the mode (NORMAL, INSERT, VISUAL…; without the status bar the
bottom line says `-- INSERT --`), and the bottom line of the window shows
the command line while one is typed (`:`, `/`, `?`), messages, the keys of a command under way, and the
cursor's line and column. The cursor is a block on a character in Normal and
Visual mode, a bar in Insert mode, and a line under the character in Replace
mode or while an operator waits for its motion.

Commands take a character as it is drawn: a letter and its marks, an emoji
sequence, a flag, a Hangul syllable written in jamo or an Indic conjunct
is one character to `x`, `r`, `~`, `f` and `t`, the word and sentence
motions and Visual `r`. A block counts columns: a wide character is two,
and a block `r` fills each column. The command line's cursor and Backspace
go by whole characters.

**Where Neovim's defaults are not Vim's**, blit follows Neovim. `G`, `gg`,
`H M L` and `:{number}` keep the cursor's column, and so do `dd`, `>>` and
`<<` (Neovim's `'startofline'` is off; Vim goes to the first character of
the line). Space and Backspace go on to the next line and back to the one
before. `Y` is `y$`, `&` does the last `:s` again with its flags, `Q`
places a cursor (Neovim 0.13's: [Multiple cursors](#multiple-cursors)),
Ctrl-L puts out the search highlight (and ends the cursors), `*` and `#`
in Visual mode look for what is selected, `@` in Visual Line mode runs a
macro on each line. Ctrl-A and Ctrl-X count in hexadecimal after `0x`
and in binary after `0b`, and keep zeros in front (`007` to `008`). On a
selection they change the first number of each line selected (in a block,
the first in its columns), and `g Ctrl-A` counts up line by line: `VGg`
Ctrl-A on lines of zeros makes them 1, 2, 3 and so on.

**Counts and registers** come first, as in Vim: `3dw`, `d3w`, `"ayy`, `"Ayy`
(append), `"_dd` (to nowhere), `"+y` and `"+p` (the system clipboard; `"*`
is the same). Yanks also go to `"0`; deleted lines go to `"1` and push what
was there along to `"2` ... `"9`; a delete of less than a line goes to `"-`.
`".` is what was last typed, `"/` the last search, `":` the last command.

**Motions**: `h j k l` and the arrows, `w W b B e E ge gE`, `0 ^ $ g_ |`,
`gg G` and `{count}G`, `f F t T` with `;` and `,`, `%`, `{ }`, `( )`
(sentences), `H M L`, `+ -` and Enter, `n N * #` and `g* g#`, `[( [{ ]) ]}`
(out to the bracket around the cursor), `[[ ]] [] ][` (to a `{` or `}` in
the first column), `]m [m ]M [M` (to where the next or the last function
starts or ends, as the syntax tree has them), `gs` (jump labels, below),
`]C [C` (to the next or the last cursor), and the marks: `` `a `` and `'a` (set with `ma`), and the
ones Vim keeps, ``` `` ``` and `''` (where the last jump started), `` `. ``
(the last change), `` `^ `` (where Insert mode was
last left), `` `< `` and `` `> `` (the last selection). Marks move with their
text when text before them changes. `g;` and `g,` go back and on through
the change list, the places of the last 100 changes in the file (a change
on the line of the one before takes its place), as Vim's do.

**The jump list**: `G`, `gg`, a search, `%`, `( ) { }`, `[[ ]]`, `H M L`, a
mark and `gd` remember where they started. Ctrl-O goes back through those
places and Ctrl-I (or Tab) forward again, a line being in the list once, as
in Vim. Each file has its own list, kept while another file is in front.
When there is nowhere to go back to in the file, Ctrl-O asks the language
server's "go to definition" history, which can lead back to another file.

**Operators**: `d c y`, `> <`, `=`, `!`, `g~ gu gU g?`, each with a motion or a text
object, doubled for whole lines (`dd`, `3>>`, `guu`, `g??`), or on a Visual
selection. A search is a motion too (`d/word` Enter), and `gn` is the next
match of the last search (`cgn`, then `.` for each one after). Text
objects: `iw aw iW aW`, `is as` (sentences), `ip ap`, `i( a(` (also `)` and
`b`), `i[ a[`, `i{ a{` (also `B`), `i< a<`, `it at` (tags), `i" a" i' a'`
and the backtick ones. A count takes more of them (`d2aw`, on past the end
of a line) or goes further out (`d2i(`); with fewer left than it asks for,
nothing is done, as in Vim.

A `v`, `V` or Ctrl-V between the operator and its motion forces the motion
to another kind, as in Vim: `dv}` deletes up to the empty line but not the
line's end, `dvj` from the cursor to the same column on the next line, `dve`
leaves the word's last character, `dVw` takes the whole lines, and
`d<C-v>}` a block from the cursor to the motion's end (`y<C-v>j` then `P`
puts it back as a block).

The syntax tree gives more: `af if` a function (all of it, its lines whole
when it has them to itself; inside, its body: between its braces, or the
lines under its header in Python and Lua, `end` left out), `ac ic` a class,
`aa ia` an argument (between the commas of the brackets around the cursor;
`aa` takes its comma along, `d2ia` the brackets around those), and `an`
the syntax tree's node around the cursor: in Visual mode `an` grows the
selection to the node around it and `in` shrinks it back, as Neovim's do.
With the cursor in no function, `af` takes the next one.

`=` puts each line as far in as the language's rules say, worked out from
the code line above as Enter after it would (a closer a level out; in
Python a line after `return` further out than that stays there); with no
rules for the language it asks the language server to format the lines,
as `gq` does. `==` is the line, `=G` the rest of the file, `{Visual}=` the
lines selected. `!` with a motion opens the command line with those lines
as its range (`:.,.+2!`): what you type after it is run with them as its
input, and its output takes their place (`!!` the line, `!ip` a
paragraph: `!ipsort` Enter).

**Surround and exchange**, as vim-surround and vim-exchange have them:
`ys{motion}{char}` puts a pair round what the motion goes over (`ysiw)` a
word in brackets, `ysiw(` with a blank inside each, `ys$"` in quotes,
`ysiwt` and a tag's name then Enter for a tag (`ysiw<em>` too), `ysiwf`
and a name for a function call: `print(word)`), `yss` the line's text,
`yS` and `ySS` the text on lines of its own between the two, a level in;
whole lines (`ysj{`) get the pair on lines of their own. `ds{char}` takes
away the pair round the cursor (`ds(` the blanks inside too, `dst` a tag,
`dsf` a function call, keeping its argument), `cs{old}{new}` changes it
(`cs'"`, `cs])`, `cst<b>`). `{Visual}S{char}` surrounds what is selected.
`cx{motion}` marks a piece of text (lit until the second), and a second
`cx{motion}` swaps the two; `cxx` is a line, `{Visual}X` what is selected,
`cxc` forgets the first. One inside the other: the larger becomes the
smaller. A count and `.` work as with any operator.

**Comments**: `gc` with a motion or on a selection, and `gcc` for the line
(`3gcc` for three), turn lines into comments or back, the way Neovim's own
`gc` does: if every line that is not blank is a comment already the markers
come off, otherwise they go on, lined up at the smallest indentation among
the lines. After an operator `gc` is the comment the cursor is in (`gcgc`
takes the markers off all of it, `dgc` deletes it). The markers are the
language's (`// `, `# `, `-- `, `<!-- -->`, ...; `/* */` in linker scripts
and assembly, which GNU as reads on every machine), or what a grammar's
`comment` in init.lua says; a file of no known language has none and says
so.

**Other Normal-mode commands**: `i a I A o O` and `gi` (insert where Insert
mode was last left), `x X s S D C Y` (`Y` is `y$`, as in Neovim), `r` and
`R`, `J` and `gJ`, `~`, `p P gp gP`, `u` and Ctrl-R, `U` (the last line changed put back as it was before
its changes there; `U` again undoes that, and both are steps for `u`), `.`, Ctrl-A and Ctrl-X
on numbers, `q` and `@` for macros (`@@` again),
`v V` Ctrl-V and `gv`, `&` and `g&` (the last `:s` again), `gt gT` and
`[b ]b` (the tab before and after; `[B ]B` the first and last), `gf` (the
file named under the cursor: beside the file it is in first, as a quoted
include is, then in the working folder; `path:line` at that line; "No file
NAME" when it is in neither), `gx` (the link under the cursor: the
language server's document link, else an address written there, opened
with the system's opener, or a file's name, as `gf` takes it),
`[<Space>` and `]<Space>` (an empty line
above or below), `ZZ ZQ`, Ctrl-D Ctrl-U Ctrl-F Ctrl-B Ctrl-E Ctrl-Y,
`zz zt zb`, `zc zo za zM zR` (folding, below), Ctrl-L (as `:noh`, and the cursors go), Ctrl-^ (the file this split showed before, as `:e #`), Ctrl-W with `h j k l w` (to another split),
`v s` (split, showing the same file; `n` an empty one), `> < + -` (the split's size) and `c q` (close), and with a language server `gd` (or
Ctrl-], and Ctrl-T back), `gD` (the declaration), `gy` (the type
definition), `gO` (the file's outline), `K`, Neovim's `gr` keys (`grr` the references,
in a list; `grn` rename; `gra` the code actions; `gri` the implementations;
`grt` the type definition), `gq` with
a motion (`gqq` a line; on a Visual selection, its lines) to format, and
`]d [d` to the next and the previous diagnostic (`]D [D` the last and
first), going round at the ends of the file.

**The editor's daily commands** have keys of their own in Normal mode, `g`
and a capital that Vim and Neovim leave free: `gS` stages the change at the
cursor (Git), `gL` shows the file's history (Git), `gX` runs the tests,
`gC` reconnects to the servers that dropped, `gB` flashes the board
(see [Flashing the board](#flashing-the-board)), and `gW` opens the last
simulation run's waves (see [Waves](#waves)). The command search shows these
keys beside the commands; the other commands are there, and `blit.map`
gives any of them a key (or takes one of these over).

**Insert mode**: Esc (or Ctrl-[ or Ctrl-C) leaves it; Tab puts in the
file's indentation (what the status bar says: a tab, or spaces to the next
level, as with Vim's `expandtab` and `softtabstop`); Ctrl-W, Ctrl-U and
Ctrl-H delete a word, to the start of the line, a character; Ctrl-T and
Ctrl-D indent the line a level more or less; Ctrl-R and a register's name
puts its text in, Ctrl-A what was typed last time; Ctrl-V (or Ctrl-Q) takes
the next key as it is (a real tab), or a character by its number: up to
three decimal digits, `o` and three octal ones, `x` and two hex ones, `u`
and four hex ones or `U` and eight (Ctrl-V `u00e9` is é); Ctrl-Y and
Ctrl-E copy the character above or below; Ctrl-O does one Normal-mode
command; Ctrl-S asks the
language server for the signature of the call being typed. Ctrl-U and
Ctrl-W start an undo step of their own, as Neovim's do, so `u` brings back
what they took. A new line starts as
far in as the one before (autoindent), and in a language whose blocks are
known a level further after a line that opens one: one that ends in `{`,
`(` or `[`, in `:` in Python, in `then`, `do` or `begin`, or starts with
`module`, `case`, `function` and the like (SystemVerilog, Lua, the shell,
Ruby, CMake). In Lua a line with `function` anywhere in it opens one,
unless its `end` is on the line too
(`blit.map("n", "x", function() ... end)`); a word in a string does not
count. In Python a line after `return`, `pass`, `raise`, `break` or
`continue` starts a level out. A closer typed at the start of a line
(`}`, `)`, `]`, `end` and its kin, `else`, `fi`, `done`) takes it a level
out from the line above, when the sign or blank after it, Enter or Esc is
typed; `o` indents as Enter does. Everything typed in one stay in
Insert mode is one step for `u`. A count repeats the text (`3ix` Esc, `3o`).
In Replace mode Backspace puts back what was typed over.

**Visual mode**: `v`, `V` and Ctrl-V (each changes to the other kind, or
ends it), any motion, search or text object to extend (`viwiw`, `vi(i(`
take the next one, or the one around), `o` for the other end, then an
operator, or `x s r J gJ p ~ u U`, `D Y` (whole lines), `R C` (change
whole lines), `I` and `A` (insert before the first line, after the last),
`*` and `#` (search for what is selected), `gc` (comments), `S` and `X`
(surround and exchange, above; in Visual Block mode `S` is Vim's), `Q` (a
cursor on each line), or `:` for a command on those lines. After `$` the selection takes the end of the line
with it, as in Vim (`v$d` joins the next line on). `P` puts over the
selection without losing what the register holds; `p` leaves what was
replaced in it. A selection dragged out with the mouse is a Visual selection. Cmd+C,
Cmd+X and Cmd+V copy, cut and paste it by way of the system clipboard.
Outside Insert mode a chord on a key that edits (Cmd+Return,
Cmd+Backspace, Cmd+Delete, Cmd+Tab; Ctrl's and Alt's on Linux) changes
nothing: the text is Vim's to change there.

![Visual Block mode: a block chosen across four lines](media/vim.png)

**Visual Block mode** (Ctrl-V) selects a rectangle; `$` takes it to the end
of every line, `o` and `O` move the cursor to another corner. `d x y c s r`
`~ u U g?` work on the rectangle, `D` and `C` from its left edge to the end
of each line, `>` and `<` shift what is right of its left edge, and Ctrl-A and
Ctrl-X change the first number in each line's part of it. `I` and `A`
type on the first line and Esc puts the same text on the others (`A`
fills out lines that stop short). What a block operation yanks or deletes
goes back in as a rectangle: `p` and `P` put its rows on the lines from the
cursor down, at the cursor's column.

**Search**: `/` and `?` find as you type (the cursor goes to the first
match; Esc puts it back), Enter keeps it, `n` and `N` go on, `*` and `#`
look for the word under the cursor. Matches stay lit until `:noh` or Ctrl-L.
Cmd+F opens `/` with the word under the cursor (or what is selected) on
it, selected: the first character typed takes its place, Backspace clears
it, an arrow keeps it to be typed onto (it is put there as a pattern that
finds it as it stands: `a\.b` for `a.b`).

What is typed is a regular expression, as Vim and Neovim read one: "magic"
(`.` `*` `[abc]` `[^abc]` `~` `^` `$` as they stand; `\+` `\=` `\?`
`\{n,m}` `\{-n,m}` (as few as may be) `\(\)` `\%(\)` `\|` `\<` `\>` with a
backslash), or after `\v` very magic (all of those without one: `\v(ab|c)+`),
`\m`, `\M`, or `\V` (nothing special but a backslash). The classes `\s \S
\d \D \w \W \a \A \l \L \u \U \x \X \o \O \h \H \i \k \f \p` and
`[:alpha:]` and the rest in a collection; `\n` is a line's end (a match may
run across lines), `\_s`, `\_.`, `\_[...]` take one too; `\zs` and `\ze` set
where the match is said to start and end; `\%^` `\%$` are the file's start
and end, `\%d123` `\%x2a` `\%u20AC` a character by number; `\c` and `\C`
anywhere ignore case or not. Case counts unless
`blit.opt.editor.ignore_case` is on (Vim's `:set ic`); with
`blit.opt.editor.smart_case` too (`:set scs`) a search typed with a capital
in it minds case after all. They go for `/`, `?`, `:s` and `*`. `.` and the classes take a character, not a byte (`é` is
one). Back-references (`\1` to `\9` in the pattern: `\(\w\+\) \1` finds
a word said twice), look-ahead and look-behind (`\@=` `\@!` `\@<=` `\@<!`,
`\@12<=` to look no further back than 12 bytes, `\@>`), `\&`
(`foobeep\&...` finds "foo" in "foobeep"), `\%[...]` (`fu\%[nction]`),
and a line or column by number (`\%23l`, `\%<23l`, `\%>23l`, `\%5c`) work
as in Vim. `\%V` matches only inside the last Visual selection (the
selection under way, in Visual mode), by its lines, columns or block:
`:'<,'>s/\%Va/b/g` changes the `a`s in a block selected and none beside
it. A pattern with nothing special in it is looked for as text, the
fastest way (about 5 ms for something not there in 1 GB, on several
threads); any other runs on blit's own engine, where the text lies: a DFA
built as it goes finds the lines (about 0.7 GB a second a core), and a
Pike VM where on them, so no pattern can take exponential time. Those with
back-references or look-around (and any after `\%#=1`) run on a
backtracker, with lines ruled out first by the text every match must have
or by the DFA; it has a budget of steps, and a pattern that would take too
long stops with E363 instead of holding the editor.

**The command line**: `:w`, `:q` (closes the tab), `:q!`, `:wq`, `:x`, `:wa`,
`:qa`, `:wqa`, `:e FILE` (a new file, made when it is saved, but not in a
folder that is not there: "No file NAME"), `:e!` (the file read again from
disk, its changes here dropped), `:e #` and `:b#` (the file this split
showed before; Ctrl-^ too), `:bn :bp :bd`, `:tabnew`, `:sp`, `:vs`, `:noh`,
`:{number}`, `:d` and `:y` (with a register and a count: `:d a 3`), `:>`,
`:<` (`:>>` two levels), `:u`, `:red`, `:j` and `:j!`, `:k` (a mark), `:p`
`:nu` `:#` `:l`, `:m` and `:t` (or `:co`: `:m0`, `:t.`, `:'<,'>m$`), and
`:s/this/that/` with
the flags `g` (every match on a line), `c` (asks of each: `y` `n` `a` `q`
`l`), `i` and `I` (case ignored or not), `n` (only counts them), `e` (says
nothing when there is none) and `&` (the last one's flags first). In what a
match becomes, `&` and `\0` are the match, `\1` to `\9` its groups, `~`
what the last `:s` put in, `\r` and `\n` a new line, `\u` `\l` the next
character in upper or lower case, `\U` `\L` all that follows until `\E`
(`:%s/\(\w\+\)(\(\d\+\))/\2:\u\1/g`; `:%s/\n/,/` joins every line; `:s` or
`:&` alone does the last one again, `:&&` with its flags). A `:s` changes
only the lines it matched, all in one undo step. While a `:s` is typed,
each match on screen shows what it would become after it (`∅` where it
would go), and nothing changes until Enter.

Lines are given as numbers, `.`, `$`, `%`, a mark (`'a`, `'<,'>`, which `:`
in Visual mode fills in), or a pattern (`/foo/` the next line with it,
`?foo?` the last, `\/` `\?` `\&` the last search or substitute), each with
offsets after it (`.+3`, `$-1`, `/foo/+1`, `.5` is `.+5`); `;` between two
makes the second count from the first (`/start/;/end/d`).

`:g/pattern/command` runs a command on every line with a match (`:v` and
`:g!` on every line without one), all one undo step: `:g/^$/d`,
`:g/TODO/t$`, `:g/x/s/a/b/g`, `:g/^/m0` (the lines turned round); with no
command it says how many lines match. `:normal keys` (`:norm`) types keys
in Normal mode, on each line of a range (`:%norm A;`, `:g/x/normal ddp`).
`:sort` sorts lines (`!` backwards, `i` case ignored, `u` one of each, `n`
by the number in each, `x` hexadecimal, `f` floating point, `b` binary,
`o` octal, `/pattern/` by what follows the match, or with `r` by the match
itself). `:!command` runs a shell command in the file's folder (on its
machine): its output on the bottom line, or in a box when it is more than
a line. With a range (`:'<,'>!sort`, `:%!jq .`) the lines go to it and
its output takes their place; `:r !command` puts its output under the
line, `:w !command` gives it the lines and shows what it said. `:saveas
NAME` (`:sav`) writes the file there and the tab becomes that file (with
no name it asks for one); `:e` of a file in a folder not there yet opens
it new, and saving it makes the folder. `:ls`
(`:buffers`, `:files`), `:reg` (`:di`), `:marks` and `:jumps` show their
lists in a box.

**Kept with the project.** A folder worked in keeps its Vim state with
its session, in a file beside it: the registers (`"a` to `"z`, `"0` to
`"9`, `"-` and `""`; one over a megabyte is not kept), the macros, the
last 200 command lines and searches (`n` finds the last search again),
each file's marks (`ma` in a file comes back in it, given to its tab as it
comes in front, a closed tab's too) and the jump list across files
(`<C-o>` goes back to where the last run left off). Opening the folder
again brings it back; opening another folder takes that one's, where it
has one. `blit.opt.editor.restore = false` keeps none.

`|` starts another command on the same line (`:w | noh`); `:g`, `:normal`, `:!`, `:r !`, `:w !`, `:lua`, the mappings,
`:command`, `:grep` and a script's command keep the rest as part of what
they are given, and in `:s` a `|` is the pattern's or the replacement's. A
command that fails stops those after it. Up and Down recall earlier lines;
Tab completes a command's name (again: the next that fits; Shift+Tab back)
or after `:e`, `:sp`, `:vs`, `:tabe`, `:w`, `:r`, `:so` and `:find` a
file's name from the project's folder (a folder with `/` after it, to go
on into).

**The command-line window**: `q:` opens the command lines typed before in a
split below, the newest last with an empty line after it, and `q/` and
`q?` the searches; Ctrl-F while a command line is typed opens it with what
was typed so far on its last line. It is a file to edit like any other,
with every Vim key; Enter runs the line the cursor is on (as a command, or
as a search forwards or backwards) in the split it came from, and the
window closes. `:q` closes it without running anything.

**Pasting**: `]p` and `[p` put the register after or before the line and
move its lines in or out to the cursor line's indentation, keeping how
far in each is from the first (`]P` and `[P` are `[p`).
`blit.opt.editor.paste_reindent = true` does that for `p`, `P` and Cmd+V
too, when what is put is whole lines. Lines that all start with a prompt
lose it as they are pasted (`blit.opt.editor.paste_strip_prompts`, on):
Python's `>>> ` and `... ` in a Python file, when the first line starts
with `>>> `; a shell's `$ ` anywhere, when there are two lines or more and
every one that is not empty has it. A single line is pasted as it is.

**The clipboard.** `"+` and `"*` are the system clipboard; on Linux `"*`
is the PRIMARY selection, which is what is selected (with the mouse, or in
Visual mode) and what the middle button pastes, as X11 and Wayland
programs do (`blit.opt.editor.primary_selection = false` leaves PRIMARY
alone and makes `"*` the clipboard again). The last 50 yanks and copies
(`blit.opt.editor.clipboard_history`; 0 keeps none) are listed by "Show
the clipboard history" (`\sy`, `:Clipboard`), newest first: Enter pastes
the one chosen (in Normal mode after the cursor, as `p` does), and in Vim
it goes into the `"` register too, so `p` puts it again. On Linux what blit put on the clipboard is
handed to `wl-copy` (Wayland), `xclip` or `xsel` (X11) as blit quits, so it
is still there to paste afterwards; with none of those installed it goes
with blit, as with any X11 program that owns the clipboard when it ends.

An operator followed by a key that is not a motion is cancelled, as in Vim
(`d!` waits for a motion; `dq` does nothing).

What Neovim has and this does not, yet: in patterns, `\z(`, and the `\%`
items that are about the cursor, marks or display columns
(`\%#`, `\%'m`, `\%23v`); Ctrl-E and Ctrl-Y while `:s///c`
asks; `gw`; folds made by hand (`zf`, `zd`) and fold levels; digraphs and Ctrl-X completion in
Insert mode (completion is the language server's); Select mode and
`virtualedit`; some seldom used `g` and `z` commands (`gI`, `ga`,
`zh`, `zl`); `U` across more than the one line last changed; Ctrl-W beyond the keys named above. Of the keys newer
versions of Neovim set up by default, those that need something blit does
not have are missing: `[l ]l [t ]t [a ]a` (there are no location, tag or
argument lists), and Ctrl-W `d`. (`[q ]q` go through the quickfix list:
see [Finding files and text](#finding-files-and-text).) `gd`
and `gD` ask the language server; Neovim's look for a declaration in the file.
On the command line the cursor stays at the end (no moving back into what
was typed). A block that cuts through a tab or a wide character takes
the whole character. Marks with capital letters belong to their file like
the others. `>` and `<` shift by the file's own indentation (the same step
the indent lines use), a tab where the file uses tabs. Where Ctrl is the
key for the application's own shortcuts (everywhere but on a Mac), Ctrl-V
stays paste.

### Multiple cursors

Neovim 0.13's keys for them. `Q` places a cursor where the cursor is (or
takes away the one there; `1Q` only places, `2Q` only takes away), and the
cursor goes on alone: a motion moves only it, and a command that changes
the text (`x`, `dw`, `cw` and what is typed, `.`, a Visual change such as
`viwU`) is done again at each cursor, Vim as it was before the command
there, all one step for `u`. `{Visual}Q` puts a cursor on each line
selected, in the cursor's column, and turns 'follow' on: every key at
every cursor, motions too, as with the carets Cmd+D adds. `q=` turns
'follow' on or off (`1q=` on, `2q=` off). `zq{motion}` places a cursor at
each place the motion goes to, again and again from the cursor to the end
(`zqw` every word, `zqj` every line, `zq*` or `zqn` every match, round past
the end); `{Visual}zq{motion}` only within what is selected (`vipzqw` each
word of the paragraph). `g` Ctrl-A puts a number at each cursor, counting
up from 1 (or the count). `]C` and `[C` go to the next and the last cursor
(`]CQ` takes them away one at a time); Ctrl-L or Esc ends them, `gQ` brings
the last ones back, and with none `]C` and `[C` go to where they were.
Neovim's Ctrl+click is not here (on a Mac it is the right click):
Option+click adds a caret.

### Jump labels

`gs` and a character or two: each place on screen that text is (in either
case, unless what you type has a capital) is lit, and the nearest ones get
a letter over them; type the letter to go there. Typing more of the text
leaves fewer places (no letter is one that could be the next character at
any of them), one place left is gone to at once, and Enter goes to the
nearest. After an operator it is a motion (`dgs` and the letter deletes up
to there), and in Visual mode it takes the selection there. Esc gives up.

## The window

The window is framed by a toolbar along its top, a strip of tool buttons
down each side and the status bar along the bottom; the splits fill the
middle. Every colour in the frame is the theme's: its accent marks what is
lit (the tool shown, the tab in front, the main button), its selection what
is chosen, and its own hues tell kinds of thing apart (targets, templates,
tabs). Its lists, menus and boxes are written in the system's typeface;
code, what is typed, commands and paths stay in the editor's font.

**The toolbar**, left to right: the menu button (three bars: the command
menu, every command a click at a time); the project's folder (a click chooses
another) and Git branch (a click switches it); the activity field, which
says what the Build tab's chosen task is doing (Ready, its stage and
percent while it runs, its errors after), and opens the Build tool on a
click (Problems after a failure); the task and
the target it runs on, each a menu; Build, Run, Debug and Stop (Run is the
**Run button** the rest of this manual means; Flash for a board, when the
project has one that is set up); Search everywhere (Cmd+K); and buttons that
show or hide the side panel and the bottom panel, and open Settings.

On Linux the window's Wayland app_id and X11 class are `blit` (as
`blit.desktop` names it, for a window manager's rules and the dock's icon),
and its frame is the window manager's own (server-side decorations) where
there is one.

**The left strip** has the side panel's tools: Project, Targets, Git,
Problems, Build, Debug, Tests and Profile, each with its count or lamp
(Git's changed files, Problems' errors). A click shows that tool in the
side panel, a second click hides the panel. At its foot, Terminal, Serial
and Console show the bottom panel's terminals, the serial monitor and the
debug console; each is lit while the bottom panel shows it, and a second
click hides it. Serial with no port chosen in a run configuration docks a
picker along the bottom of the window instead: the USB serial ports
plugged in (Rescan looks again), the speeds as chips, Open, and "Open a
port by path…".

**The right strip** opens docked tool windows down the right of the
splits: the **Inspector** (what is under the cursor: the symbol and what
the language server says of it, a pin or clock of a CubeMX project, an
HDL module and its ports, a peripheral's registers), the **Outline** (the
file's symbols as a tree, namespaces over classes over their members:
the chevron by a symbol folds it, and with the keyboard in it `j` and `k`
move, `h` (Left) folds or goes to the parent and `l` (Right) opens; the
cursor's symbol is lit, or the folded one it is inside; Enter or a click
goes to it), **History** (the file's local history with a diff of each
version against the file, Compare and Restore: see [Local
history](#local-history)) and **Messages** (blit's own messages as they
come, by level). A button is lit while its window shows; a second press
hides it.

What is offered follows the project: a target appears when its kind of
code is in the folder (STM32 sources or an `.ioc`, an ESP-IDF
`sdkconfig`, HDL with constraints, `.hip` or `.cu` files), and its flash,
program and debug commands are offered (on the toolbar, in the command
search, on the command menu and in the macOS menu bar's Hardware menu)
only once it can be used. A target whose tools are not here (no Arm
toolchain, no Vivado or openFPGALoader, no ROCm here or on a machine
connected) says "Not set up" and offers to set them up. On macOS the menu
bar's items for kinds of target the project has none of are hidden.

**The command menu.** `\` in Normal mode opens a menu of keys grouped by
what they are for: `f` files, `E` editing, `b` tabs, `g` Git, `c` code, `C` C and C++, `r` run and
build, `d` debug, `y` Python, `n` notebook cells, `h` hardware, `s` search, `w` windows, `t`
terminals, `W` waves and more. Every command blit has is in it (the tests
fail for one that is not), and only what can be used where the keyboard
is: the waves' keys with waves in front, an FPGA's with an FPGA project.
Each key runs a command or opens a group of further keys, and the
menu shows what the next key does, so the keys are learnt by using them;
`\ :` is the command search. Cmd+; (Ctrl+; off a Mac) opens it in any mode,
with Vim's modes off too (Vim's own keys are left out of it then), and
shuts it again; so do the toolbar's menu button and View ▸ Open the
command menu. Each row is a button as well: a click takes its key, a
click on a key in its heading goes back up to it, and a click outside it
shuts it. Space stays Vim's: `<leader>` in your
mappings is Space (`blit.opt.keys.leader`). `blit.opt.editor.leader` sets
another key for the menu, or `"none"`; set to the same key as
`keys.leader`, the menu does not open and the mappings have the key.
Vim's own prefixes (`g`, `z`, `[`, `]`, Ctrl-W, `gr` and the operators)
show the same kind of menu once they have waited a moment, of what can
follow them; the keys still go to Vim as they always did.

`blit.opt.editor.toolbar = false` (or `tab_bar = false`) gives the plain frame instead: no
toolbar or strips, the side panel's tools as a row of tabs along its top,
and the Run button at the right of the tab bar. Distraction-free and
presentation modes hide the frame altogether.

## Tabs, line numbers, indent lines, the status bar

Every open file has a tab in the bar along the top. Click a tab to bring it
to the front, drag it along the bar to move it, and close it with the cross
at its right (a dot there instead means unsaved changes, which are asked
about first) or a middle click. The `+` at the end, or a double click on the
empty part of the bar, starts a new file. When the tabs do not all fit, the
bar slides: turn the wheel over it. Two files with the same name show their
folders too. Opening a file that is already open goes to its tab. Each tab
keeps its own undo history, selection and place in the file. Closing the
last tab leaves a new empty file; Cmd+W never closes blit itself (Cmd+Q
does, and Vim's `:q` in the last window).

Line numbers run down the left of the text, with the cursor's line picked
out; a click on a number selects its line. As Vim has them with `number`
and `relativenumber`, the cursor's line shows its own number and every
other line how far it is from the cursor, the count to put before `j` or
`k` to get there (with Vim's modes on; without them every line has its own
number); `blit.opt.editor.relative_numbers = false` (or `:set nornu`) gives
every line its own.

A status bar runs along the bottom of the window, under the splits and the
side panel. On its left, the repository and the file: the branch (and how
many commits it is ahead of and behind the branch it follows), this file's
lines added, changed and taken out since the last commit (`+3 ~4 −1`, as
the marks beside the line numbers count them, saved or not), how many files
differ from the last commit (saved ones: what git sees), then the file's
path in the repository, with a dot while it has unsaved changes. On its
right: what a script put there (`blit.ui.status`), the errors and warnings
(the language servers' in the open file and the open runs' in all of
them, one that both found on the same line counted once), for a Python
file its project's Python (`Python 3.12 (.venv)`; a click chooses another:
see [The project's Python](#the-projects-python)), the cursor's
line and column (and what is selected:
characters, or lines), the indentation, the encoding (shown when it is
not UTF-8: `UTF-16 LE`, `Latin-1`, `UTF-8 BOM`), the line endings, and the language
with its server (and what the server says it is busy with: `C++ · clangd
(indexing 31/72)`); `C++ (no colours)` when that language's grammar is not
installed (see [Syntax highlighting](#syntax-highlighting)). A click on the
repository part opens the side panel's Git tab, one on the problems its
Problems tab, and one on the line and column Go to file with `:` typed, for
a line. A click on the indentation, the line endings or the language opens
a short list that changes it for that file: tabs or 2, 3, 4 or 8 spaces
(what the indent lines, the Tab key and Vim's `>` go by; the file's text
stays as it is), LF or CRLF (every line end made so, as one step to undo, and Enter
puts that in), the encoding (below), or another language (its colours and the scripts'
`FileType` follow; its language server stays the one its name says; the
folder's session keeps the choice), with getting its grammar first when it
has none. When the
window is narrow a long path is shortened from its start first, then the
least needed parts go.

**Encodings.** A file with a UTF-16 byte order mark, or one whose bytes are
mostly UTF-16 without one, is read as UTF-16 (little or big endian); one
that is not valid UTF-8 is read as Latin-1, and says so as it opens. It
is edited as text and saved in the encoding it came in, byte order mark
and all. "Change the encoding…" (`\fE`, or a click on it in the status
bar) saves it as another from then on ("Save as UTF-16 LE": the tab is
unsaved until it is), or reads it again as another ("Reopen as Latin-1",
when it has no unsaved changes); a save that would lose characters the
encoding has no place for is refused and says which. "Change the line
endings…" (`\fl`) is the status bar's LF or CRLF. Neither is ever
changed without being asked. With Vim's modes on, the command line is just above
it.

The window's title names the file in front and the project folder:
`render.cpp — blit (~/Dev/blit)`, with a dot first while the file has
unsaved changes (on a Mac the dot is the system's, in the close button,
and Cmd-click on the title shows where the file is). Before the side panel
has a folder, it is the one the panel would open at for that file.

On a Mac the menu bar has every command of the command menu, by what they
are for: File, Edit, View, Search, Go, Code, Git, Run, Debug, Terminal,
Hardware and Help, each with its keys beside it. The command menu's groups
inside them are submenus (Code ▸ C and C++, Git ▸ GitHub, Hardware ▸ FPGA
and Vivado), and what cannot be used where the keyboard is, or in this
project, is hidden, as it is in the command menu. A click
runs the command as the command search would; the keys themselves stay
the window's, so Cmd+C in a terminal or a box still does what it does
there. Settings… and Quit in the blit menu are blit's own (Quit asks about
unsaved files first).

Each level of indentation has a thin coloured line down it, a different
colour per level, carried through the blank lines inside a block. How many
columns make a level is worked out from each file (two spaces, four, a
tab...); `indent_width` sets it by hand. The colours are the theme's
`guides`.

```lua
blit.opt.editor.tab_bar = true         -- each of these can be switched off
blit.opt.editor.toolbar = true         -- the toolbar, tool window strips and headers (false: the plain frame)
blit.opt.editor.leader = "\\"          -- the key that opens the command menu in Normal mode ("none": off; Space stays Vim's)
blit.opt.editor.status_bar = true
blit.opt.editor.line_numbers = true
blit.opt.editor.relative_numbers = true  -- false: every line its own number
blit.opt.editor.indent_guides = true
blit.opt.editor.indent_width = 0       -- 0: from the file
blit.opt.editor.whitespace = false     -- true: a faint dot for each space, an arrow for each tab (Vim's :set list)
blit.opt.editor.ruler = 0              -- a column: a faint line down the text after it (Vim's :set cc=80)
blit.opt.themes["rose-pine"].guides = { "#786168", "#7c6449", "#546a75" }   -- one to six colours, first level first
```

### Distraction-free and presentation modes

"Toggle distraction-free mode" leaves the text alone: the window goes full
screen (if it was not), and the tab bars, the breadcrumbs, the line
numbers, the status bar, the side panel and the minimap go, each coming
back as it was when the mode is left. "Toggle presentation mode" does the
same with the text larger, for showing: `blit.opt.look.presentation_size`
points, or 1.6 times its size (0, the default). Either command goes from
one mode to the other; the same one again leaves it. Asking for the side
panel (showing it, or one of its tabs) leaves the mode too, so that the
panel is there to be used.

## Local history

Each file's text is kept, by its path, at every save (and at the first
save of a session, the text it had on disk before it), and every five
minutes while it is being typed in: in blit's data folder
(`~/.local/share/blit/history`, a folder for each file named by a hash of
its path, each version a gzip file), written on a thread of its own. A
text is not kept again while it is the newest; the 200 newest versions of
a file are kept. A file on another machine (`ssh://host/path`,
`docker://NAME/path`) has one too, kept on this machine by its whole path
(the same path on two hosts is two histories), from the text blit has:
at the first save of a session, the text as it was last read from there,
so the machine is never asked for it. Putting a version back is an edit
like any other; saving it writes it there as any save does.

"Show the file's local history" lists the versions, newest first: how long
ago, whether at a save or while typing, and when. Moving through them
shows each as a diff against the text as it is now, in a tab beside the
file (what the version had and the text has not in red, the other way in
green). Enter puts the one chosen back, as one edit that one undo takes
back; Esc closes the list and the tab. `blit.opt.editor.local_history =
false` keeps none.

### Undo that lasts, and the undo tree

A file's undo history is kept when its tab closes, when it is saved and
when blit quits, and comes back when the file is opened again with the
same text: `u` goes on back through the last session's changes. It is kept
in blit's cache folder (`~/.cache/blit/undo`, a file for each file, named
by a hash of its path, with a hash of its text to tell whether it changed
since): up to 4 MB a file, none for files over 16 MB, and 64 MB for all
of them, the oldest going first. A file changed elsewhere in the meantime
starts with no history. `blit.opt.editor.persistent_undo = false` keeps
none.

Undo is a tree, as in Vim: undoing some changes and then typing keeps the
changes undone as a branch rather than losing them. "Show the undo tree"
(`\fu`, `:Undotree`) lists every state the file has been in, each branch
under the state it left from, a step further in: its number, how long ago,
its size, and which one is now and which is saved. Moving through the
list shows the file in each state as it goes; Enter keeps the one chosen
(an undo and redo like any other, so `u` and Ctrl-R go on from there), and
Esc goes back to where it was.

**Undo in one place only.** "Undo in the selection only (later edits
elsewhere kept)" (`\EU`) undoes the newest edit in the selection (with
none, on the cursor's line), wherever it has moved since, and keeps every
edit made after it elsewhere in the file: a fix tried in one function
taken back while what you wrote in another since stays. Again undoes the
edit before it there; Undo takes it back, as it is an edit like any
other. An edit that a later one wrote over is left alone, and said so:
undo the later one first.

## Spelling

The words in the comments and strings on show (as the syntax colours find
them), in a Markdown file's text (not its code, between backticks or in
blocks), and in all of a plain text file are checked, in English, by the
system's checker: NSSpellChecker on a Mac, and elsewhere Hunspell, which
is compiled into blit, with the system's English dictionary where it has
one (`en_US`, `en_GB` or `en` in `/usr/share/hunspell` and the other usual
folders) and otherwise blit's own `en_US` (SCOWL's, installed beside blit
in `share/blit/hunspell`), read when first wanted. Without any, nothing
is checked, and nothing is said as files open: Option+Enter on a word
says what is missing ("there is no English dictionary for Hunspell"), and
so does the `editor.spell_check` row in Settings. A word that
looks like a name in code (a digit, an underscore, a capital after its
first letter), one in capitals, and part of an address or a path are left
out. The check runs on a thread of its own once the text and the view
have been still a moment.

A word the checker does not know is underlined as a problem is. Option+Enter
on it lists what it might be (Enter puts one in its place) and, last,
adds it to the dictionary: the system's own on a Mac, blit's
(`~/.local/share/blit/words`) elsewhere. `blit.opt.editor.spell_check =
false` turns it off.

## Splits

![three splits, each with its own tabs, and a terminal](media/splits.png)

The window can be divided into splits, side by side or one above the other,
and each of those divided again (up to sixteen in all). Every split has its
own tabs, line numbers and scroll position; the side panel is shared.
Cmd+\ makes a split to the right of the one with the keyboard and
Cmd+Shift+\ one below it, and opens Go to file for it: the file chosen
opens there (one open in another split moves there), and Esc leaves it
with a new file. A click gives a split the keyboard (its front tab is the
one in bold), and Cmd+Option with an arrow moves the keyboard to the split
on that side. The wheel scrolls whichever split the mouse is over. Drag the
line between two splits to resize them. A split goes when its last tab is
closed, or with Cmd+Shift+W: its tabs then join the split beside it, after
that split's own and with the one that was in front still in front (a new
file with nothing in it goes with it). The terminals' split along the
bottom is hidden instead, its programs still running; the last split
cannot go, and Cmd+Shift+W closes its tabs, asking about unsaved changes
as Cmd+W does.

Things are moved by dragging them. While something is being dragged, the
place it would land is washed with colour: one half of a split means "a new
split here", the whole of it means "in with this split's tabs". Esc puts it
back.

- **A tab** dragged out of its bar goes to another split's tabs (drop it on
  the bar to choose its place among them, or anywhere in the middle), or
  becomes a new split at whichever edge of a split it is dropped on.
- **A whole group of tabs** is dragged by the empty part of its tab bar, or
  by any tab with Option (Alt) held. Dropped on an edge of another split,
  the group moves there as a split; dropped in the middle, its tabs join
  that split's.
- **A file from the tree** in the side panel can be dragged onto a split to
  open it there, or onto an edge to open it in a new split.
- **A file or folder in the tree** dragged onto a folder of the tree moves
  there on disk (below the last row: to the working folder), and so do the
  others chosen with it. One whose name is already there stays where it is
  (the others move all the same), and one notice says which did not. A file
  open in a tab follows it.

**More windows.** Drag a tab out of the window and let go: it gets a
window of its own there, one that can go to another screen (let go over
another of blit's windows, it joins the split under the pointer there; Alt
while dragging takes the split's whole group of tabs). The toolbar's
monitor button, a tab's right-click menu and "Move the tab to a new
window" (Cmd+Shift+P) do the same without the mouse: waves on one monitor
and the code on the other, say. It is the same blit (one GPU device draws
every window, so pictures and glyphs are not made twice), and the window has splits of its own, made, closed and dragged
between as in the first window; the side panel, the toolbar and strips,
the status bar and Vim's command line stay in the first window. Keys go to
the split with the keyboard, in whichever window it is; a click, or bringing
a window to the front, moves the keyboard there. "Move the tab to the first
window" brings a tab back. A window goes when its last tab closes, and its
close button moves its tabs back to the first window. A session does not
keep windows: tabs that were in another window come back beside the first
window's splits. The side panel's tool windows (the debugger's, Git, the
tree) cannot move to another window yet.

**One file in two splits.** A file can show in several splits at once,
the same text in each: what is typed in one shows in the others, and each
split keeps its own cursor, selection and scroll in it (a change above
another split's cursor moves that cursor along with its line). Choosing a
file that another split shows (Go to file, Cmd+\, the tree, a drop) shows
it in the split with the keyboard too; closing one of its tabs asks
nothing while another split still shows it. A terminal, a profile, a
preview, a picture or a PDF has one view: choosing it goes to its tab.

**Layouts by name.** "Keep the layout as…" (`\ wS`) keeps the splits, the
files in each, the side panel (open, its tab, its width) and whether the
dock is open, under a name, for the working folder (in blit's cache, so
nothing is written into the project). "Switch to a layout…" (`\ wr`) puts
one back: its files open in its splits, and the files open now that it
does not have stay open, in the split with the keyboard. "Forget a
layout…" (`\ wD`) drops one. `blit.layout.save(name)` and the rest do the
same from Lua.

**A split's own text size.** Cmd+Option+= and Cmd+Option+- (Ctrl+Alt+=
and Ctrl+Alt+- elsewhere; `\ u>` and `\ u<`) make the text of the split
with the keyboard a point larger or smaller than the rest, and
Cmd+Option+0 (`\ u=`) gives it the window's size again: a file read from
across the room in one split while another stays small, a terminal along
the bottom larger for a demonstration. Everything in that split's text
goes with it: its line numbers, the notes after its lines, its sticky
lines, its cursor and the clicks in it; its tab bar keeps the window's
size, and so do the side panel and the status bar. The terminals' split
is zoomed the same way when it has the keyboard, and its programs are
told the rows and columns that now fit. Cmd+= and Cmd+- still change the
window's size, and a zoomed split stays as many points from it. Each
split's size is kept in the folder's session and comes back with it.
`blit.pane.zoom(n)` sets it from Lua (`n` points more, or fewer below 0;
0: the window's size), and `blit.pane.get()` says what it is.

Each size in use is a font of its own, drawn into a part of the one glyph
atlas the GPU has (a page below the window's glyphs: see [How it is
fast](#how-it-is-fast)); a size no split has any more is kept half a
minute, for a split zoomed back to it, then let go. A zoomed split's
colour emoji are drawn from an outline font when one has them (the colour
pictures are the window's size's alone). Up to four sizes fit beside the
window's at usual sizes; past that blit says so and the split keeps the
size it had.

When a debug session starts, blit switches to the folder's layout called
`debug` if there is one, else opens the side panel on its Debug tab; when
the session ends it puts back the layout from before. Keep a layout as
`debug` to choose what debugging looks like; `blit.opt.layout.debug =
false` leaves the layout alone.

## Git

![the Git tab and a diff in two columns](media/git.png)

blit shows what git knows about the files it has open, and does the
everyday things from the side panel. It runs the `git` program for all of
it, so whatever your git does in a terminal (credential helpers, ssh keys,
hooks, your settings) it does here. Nothing git does ever holds up the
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

**In the text.** Lines changed since the last commit have a mark beside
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

**A link to the lines.** "Git: Copy a link to the lines on the server" (`\
g y`) copies a link to the selected lines (or the cursor's line) as the
server shows them, at the commit checked out, so that it still points at
the same text after later commits: GitHub's `/blob/COMMIT/PATH#L2-L3`,
GitLab's `/-/blob/…#L2-3`, Bitbucket's `/src/…#lines-2:3`, Gitea's and
Forgejo's `/src/commit/…`, and sourcehut's. The remote is the branch's,
else `origin`. The notice says when the file has changes not committed
(the lines there may not be the same) or the commit is not pushed yet (the
link does not work until it is). In a blame tab the link is to that
commit's file.

**The Git tab** (Ctrl+Shift+G, or click "Git" at the top of the side panel)
is for the repository the working directory is in: the folder the Files tab
shows (with several folders in the session, see Sessions, the one the file
in front is in). Choose another folder there and git follows. (Before the panel has
ever been opened, that is the project of the file in front.) A file open
from outside that repository gets no marks and no blame. From the top:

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
  as pushing it again needs `--force`. Then **Pull, Push, Fetch, Stage all,
  Stash, New branch…, New tag…** and **Blame**, each a row that Up and Down
  reach. **Stash**
  puts the changes to files git knows away (files it does not know stay);
  a new tag is made on the commit checked out. While one runs its name
  shows there, with Cancel. A branch that follows nothing yet is pushed to
  `origin` under its own name and follows that from then on. Pull, Push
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
  click switches. Switching to a branch on the server makes a local one that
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
- **History**: the last hundred commits, as a graph: before each, the
  lanes of the lines of descent it is on, worked out from the commits'
  parents (a branch meeting the line it started from, a merge's other
  parent joining), each in a colour of its own; beside it, the branches
  and tags that point at it (the one checked out bold, the server's
  quieter). A double click shows one, with its diff. While History shows
  another branch's commits, `c` cherry-picks the one picked onto the branch
  checked out; on the branch checked out, `i` rebases from that commit on,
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
conflicts", "Git: Compare the file with…", "Git: New worktree…", "Git:
Update the submodules" and "Git: Pull requests…".

**Comparing with any revision**: "Git: Compare the file with…" lists the
branches (but the one checked out), the tags, History's commits and
HEAD; the one chosen opens a diff tab of the file as it is now against it.
A revision typed that no row has (`HEAD~3`, a commit's hash) is compared
with as it is, on Enter.

**The whole project's diff**: "Git: Show all the changes" opens every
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

**Bisect**: which commit broke something, found by halves. On a commit
in History, `b` starts a bisect with it as the bad one, and `g` with it as
good and the commit checked out as bad ("Git: Bisect: start" starts one
with neither). While it runs, History is the bad commit's, each commit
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

**Compare the file by its syntax.** "Git: Compare the file by its syntax
with a commit…" (`\gq`) compares the file in front, as it is, with a
commit's version of it (HEAD, or the commit, branch or tag typed),
definition by definition as its grammar finds them (functions, classes,
modules: C, C++, SystemVerilog, MATLAB, Python and the rest). Each is
compared by its tokens, so the report (in the project's state folder,
shown) says which were only reformatted, which only had their comments
changed (a comment just above a definition counts as its), which moved
among the others (from which line), which changed (how many of their
tokens, with their lines shown, white space aside), and which were added
or removed.

**Review in call order.** "Git: Review the changes in call order…"
(`\gGv`) lists the functions changed since a branch or a commit (the
default branch from another branch, else HEAD: what is not committed),
in chains by the calls between them: each chain starts at a function no
other changed function calls, and goes down what it calls, each test
right after the first changed function it calls. Chains that share no
call are listed as independent parts. Each function says where it is
called from outside the change (git grep's places that call it, not
declarations, and how many are in tests) and, after "Run the tests with
coverage", how many of its changed lines the tests ran. "Git: Mark a
function of the review as reviewed (or not)…" (`\gGV`) marks one ✓: the
marks are kept for the branch, and a function's mark goes once its
changed lines change again. Calls are found by name (`name(`, or a
module's instance), so two functions of the same name are taken as one.

**A working set per branch.** The files and the places in them you visit
while a branch is checked out are kept for that branch (up to 40 files
and four places in each, in the project's state folder). Checking out
another branch brings its set back: its files open again, the one you
were last in comes to the front at the place you left it, and the status
bar says so ("On feature (from main): its working set back, 2 files").
Go to file lists them under **This branch**. "Git: Go to a place in this
branch's working set…" (`\gKg`) lists each place, "Git: Narrow the tree
to this branch's working set (or not)" (`\gKn`) shows only those files
and the folders that hold them, and "Git: Forget this branch's working
set" (`\gKf`) starts it again. `blit.opt.git.working_set = false` keeps
none.

**Pull requests** go through GitHub's own command, `gh`, signed in as it
is (`gh auth login`), in the repository it takes this one to be. "Git: Pull
requests…" lists the open ones (number, title, author, branch, and a draft
or a review's verdict); the one chosen offers:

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
- **Open it in a tab**: the pull request's tab, as Markdown: its title, who
  wants what merged into what, its state, the review's verdict, how much
  it changes and whether it merges cleanly; its description; its checks,
  each marked; its files; its conversation; and its review threads (each
  line's comments, answers under them). Enter on a check opens its CI run
  (below); on a file, its diff in blit's own diff tab, against where the
  pull request branches from its base (both fetched as the tab opens, the
  pull request's head as `refs/blit/pr/N`); on a review thread's comment,
  what can be done with it (go to its line, answer it).

With a pull request's tab open (in front, or the last one opened), Command
search has **Git: Comment on the pull request…**, **Git: Approve the pull
request**, **Git: Ask for changes to the pull request…** and **Git: Merge
the pull request…** (a merge commit, squashed, or rebased). **Git: Add a
line comment to the pending review…** keeps a comment on the line the
cursor is on in a file of the repository (listed in the tab under "Pending
review"); **Git: Send the pending review…** sends them all as one review,
with its verdict (a comment, an approval, changes asked for) and its own
words. **Git: Make a pull request of this branch…** asks for its title (the
last commit's, to change) and its description, and makes it. The Git tab's
branch line names the branch's pull request and its checks (`#12 ✓3 ✗1
●1`), asked of `gh` in the background (again a minute later, or when the
branch changes), for a repository whose remote is on GitHub.

**Issues** go through `gh` too. "Git: Issues…" lists the open ones (number,
title, who opened it, its labels and how many comments); the one chosen
opens its tab, as Markdown made readable: what it is, who opened it, its
state and date, labels, who it is for and its milestone, then its
description and its conversation. With an issue's tab in front, **Git:
Comment on the issue…**, **Git: Close the issue…** (completed, or not
planned) and **Git: Open the issue again** do that, and **Git: New
issue…** asks for a title and a description and makes one, its tab opened;
each is asked about first.

What posts to GitHub (an answer, a review, a comment) is asked about first.
Each runs in the background; what goes wrong is what `gh` said. A
repository on another machine (a folder opened over ssh) is GitHub's to
`gh` through its origin: `gh` runs here, pointed at it by `-R owner/name`,
and a pull request is checked out there by git (its head fetched as the
branch `pr-N`, then switched to). One whose origin is not on GitHub is
said to be.

**CI runs** go through `gh` too. "Show the CI runs" lists the repository's
latest, the newest first: ✓ passed, ✗ failed, ⊘ cancelled or skipped, ●
running, ○ waiting, with the workflow and its number, the commit's title,
the branch, what started it and when. The one chosen opens a tab of its
jobs and their steps, each marked, the cursor on the first failed job.
Enter on a job (or one of its steps) opens its log in a tab of its own,
each step's name before its lines, and reads it as a build's output is
read: the runner's checkout (`/home/runner/work/REPO/REPO/`, macOS's
`/Users/runner/work/…`, Windows's `D:\a\REPO\REPO\`) is taken as the
repository here, so that a compiler's error on CI is a row of the Problems
tab, under "CI:" and the job, that F8 goes to in the file here; the cursor
starts on the first such line. With a run's tab in front, "Run the CI
run's failed jobs again" and "Cancel the CI run" do that, each asked first.

**Workflows written here.** "CI: Check the workflows (actionlint)" (`\ g G w`)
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
marked as it went on CI, and lcov tracefiles (`.info`, `.lcov`) as the
coverage of the project's files, shown as a run's with coverage is. Its tab
says what was read, names the tests that failed, and lists its files, each
a line Enter opens (a zip or tar among them opens as a folder in Files).

**GitLab** goes through its own command, `glab` (its sign-in, and the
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
its failed jobs again and x cancels it, each asked first. Where origin is
on a host named `gitlab` (gitlab.com, gitlab.example.edu), "Git: Pull
requests" and "Show the CI runs" come here by themselves.

**CI on the status bar.** On a branch with a pull request, the status bar
shows its number and its checks as the Git tab does (`#12 ✓3 ✗1 ●1`, in
red while one has failed), asked of `gh` once a minute; a click opens the
pull request. "Git: Read the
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

**Code colours in diffs and merges.** Where its file's language has a
grammar installed, a diff tab's code is coloured as that language is,
each file's lines as they were and as they are coloured on their own (a
diff of several files, each its own way). In one column every line of
code has its colours: the `+` or `-` before it, and a bar in the gutter,
green or red, say it was added or taken away. In two columns, and in a
merge tab's three, the code that did not change has its colours, and what
changed (and what a merge takes or leaves) keeps the colours that say so.
The colours are worked out on a thread of their own and come a moment
after the text; `syntax.enabled = false` leaves the code plain.

**A file's history.** "Git: The file's history" opens a tab of the
commits that changed the file in front, newest first, followed through
renames, each with its change; "Git: The history of the lines chosen" does
the same for the lines selected (or the cursor's line), as `git log -L`
follows them back. Enter on a commit there shows all of it.

**Merging.** A merge or pull that conflicts leaves the files under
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
conflicts") does that for all of them. What the result has of each side is
green, what it leaves muted. `]` and `[` go to the next conflict and the one
before. Cmd+S writes the result to the file (with any conflict still open
between markers) and, once none is, stages it. Then commit; or **Abort
merge**.

**Rebasing interactively.** "Git: Rebase interactively onto…" (the branch
followed, to start with) or `i` on a commit in History opens the to-do as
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

**Fixups.** "Git: Fix up a commit with what is staged…" (`\ g F`) lists the
branch's recent commits; the one chosen gets a `fixup!` commit of what is
staged (`git commit --fixup`). "Git: Squash the fixups into their
commits (autosquash)" (`\ g a`) then folds every `fixup!` and `squash!`
commit into its commit, with `git rebase -i --autosquash` onto the branch
followed (or from the first commit), without opening the to-do.

A rebase or a cherry-pick that conflicts, or a rebase told to stop, stops
with "rebasing" or "cherry-picking" beside the branch: change or settle the
files (a merge tab settles a conflict here too) and stage them, then
**Continue rebase** (or **Continue cherry-pick**), or give it up with
**Abort rebase** (**Abort cherry-pick**).

**Where HEAD has been.** "Git: Where HEAD has been (reflog)…" (`\ g L`)
lists the reflog, newest first: each place HEAD was, when, and what put it
there (a commit, a checkout, a rebase, a reset). The one chosen offers to
show that commit, check it out (detached), move the branch back to it
(`git reset --keep`, which keeps changes not committed, or `--hard`,
which does not), or make a branch there. Moving the branch first says
which commits leave it and which come back, and asks. "Git: Undo the last
git action" (`\ g U`) undoes what the reflog's latest entry did, asking
first, as above: a commit or an amend (`reset --soft HEAD@{1}`, its changes
left staged), a checkout (the branch before checked out again), a rebase
(back to before it began), and a merge, pull, cherry-pick, revert, reset or
`am` (back to before it). Anything else is said, and left.

**Patches.** "Git: Save commits as patches…" (`\ g O`) asks for the first
commit and a folder, and writes each commit from there to HEAD as a mail
(`git format-patch`). "Git: Apply a patch or a mailbox…" (`\ g I`) takes a
file: a mailbox (one `git format-patch` or a mail program wrote) is
applied as commits with `git am --3way`, keeping their authors and
messages; a plain diff is checked first and applied to the files with `git
apply`. A mailbox that stops at a conflict stops as a rebase does;
"Git: Stop applying the mailbox (am --abort)" gives it up.

**Git LFS.** A file Git LFS keeps that was not fetched is only its
pointer (three lines: LFS's version, the object's id, its size). blit
opens one as text, whatever its name says it is (a `.png`, a `.bit`, a
`.vcd`), and says so with the size of what it stands for. **Fetch the Git
LFS file** gets the one in front (`git lfs pull --include=PATH`) and
opens it again as what it now is (a picture, a dump's waves, a firmware
image); **Fetch the Git LFS files** gets them all. **Show the Git LFS
files and locks** (`\ g K`) lists the files LFS keeps (`git lfs ls-files
--long`), which are only pointers here, and who holds a lock on which
(`git lfs locks`); **Lock the file (Git LFS)** and **Unlock the file (Git
LFS)** lock the one in front. These need `git-lfs` installed. (Tested
with a stand-in for git-lfs.)

**Secrets before a commit.** A commit from the Git tab first looks at
the lines it adds for what looks like a key or token: an AWS key id, a
private key's header, GitHub's, Slack's, Google's, Stripe's, Anthropic's
and OpenAI's tokens, and a password or key assigned a long string that
looks random. When it finds one the box asks first, naming the file and
the line ("Commit it anyway?"); Cancel leaves it staged and says why.
`blit.opt.git.secret_scan = false` stops asking. "Git: Scan the changes
for secrets" (`\ g !`) looks at what is staged (else every change) and
puts each one found in the Problems tab at its line, cut short to its
first four characters; with `gitleaks` installed, gitleaks' rules are used
too. (blit's own rules are tested; gitleaks only with a report of the
shape it writes.)

**Files that change on disk** under an open tab (git switched branches,
pulled, merged or discarded; or another program wrote them) are read again
when that happens and when the window gets focus, keeping the cursor's
place. A tab with unsaved changes of its own is left alone, and a notice
says so. Its next save asks first, in the box, whether to save over what
is on disk now; **Compare with disk** (there, or as a command) shows what
the tab has against what is on disk, in a tab beside it. **Save all** asks
about each such file in turn, and the question of a save on another
machine that comes back while another box is open waits for that box to
close. Closing such a tab with **Save** (or Vim's `:wq`), or quitting
with **Save**, asks the same (quitting, about each file in turn): **Save over it** saves, and
the tab closes or blit quits once it is written; **Compare with disk**
or Esc keeps the tab open with its changes, and nothing closes or quits.

```lua
blit.opt.git.enabled = false   -- no git at all
```

### The project's shape

Questions about how the project hangs together, answered from its files
and its git history (`\cq`). Each answer is a Markdown report in the
project's state folder, shown in the preview: a link to a line opens it
there.

**What a file changes with.** The status bar says what the file in front
usually changes with, by the history: "usually changes with regs.sv (14
of 17 commits)" (a file changed with it in at least three commits and a
third of its own; commits of more than 40 files, sweeping renames, left
out). `blit.opt.git.change_coupling = false` leaves it out. "Show the
files that change together" (`\cqc`) lists every such pair, those with
no `#include`, import, call or instance between them first: the coupling
only the history shows (a firmware header and the RTL behind its
registers, a MATLAB model and its C port).

**The dependency structure matrix.** "Show the dependency structure
matrix" (`\cqm`) counts the dependencies between folders: C and C++
`#include`s of the project's own files, Python imports of its modules,
MATLAB calls of its functions, and Verilog instances of its modules. The
folders are ordered so that what is depended on comes after what depends
on it, so dependencies fall below the diagonal; one above it is part of
a cycle, marked `↻`. A number links to the lines behind it.

**The architecture against its sketch.** "Check the architecture
against its sketch" (`\cqa`) reads `docs/architecture.md` (or
`ARCHITECTURE.md`): a Mermaid flowchart of the parts and the arrows
allowed between them, and a ` ```map ` block that says which files are
in which part, `glob -> Part` a line (`src/hal/** -> HAL`; the first
that matches wins). It draws the sketch again from the code (a reflexion
model): an arrow as it was where the code has it, a red arrow where the
code has a dependency the sketch does not allow (its lines listed, and
in Problems), a dotted one where the sketch allows one the code never
uses. With no sketch it writes one to start from, a part for each top
folder.

**The hotspot map.** "Show the hotspot map" (`\cqh`) lists the files by
their lines and their commits in the last 12 months, the big ones that
change often first, and draws a treemap of the project in a tab beside
it: area is lines, red is commits.

**Docs that stay true.** "Check the docs' code references" (`\cqd`)
reads the project's Markdown for references in backticks that no longer
resolve: a path that is not a file beside the document or under the
project, and a `function()` or `Type::name` that no source file has.
Each is a warning in Problems. "Go to the decision record named here"
(`\cqg`) opens the decision record that `ADR-7` at the cursor names
(`docs/adr/0007-….md`), and "Show the code that cites this decision"
(`\cqC`), in a decision record, lists the lines that name it.

## Finding files and text

![Cmd+P narrowing the files as letters are typed](media/find.gif)

**Cmd+P**, Go to file, finds a file by name. With nothing typed it lists
the files pinned (Pinned, below), the files open (Open, the one used last
first and the one in front last) and those opened lately (Recent). Type some of its letters, in order but not necessarily together (`appcp` finds `app.cpp`, `rcpp` finds `render.cpp`):
the list narrows as you type and the best match is first. Letters that
follow one another, and letters at the start of a word (after a slash, a
dot, an underscore, a capital after a small letter) count for more than
letters scattered about; a match in the file's own name counts for more
than one that needs its folders. Several words may be typed, separated by
spaces, and every one has to match (`src grid`). Small letters match
either case; a capital matches only itself. Among matches as good as each
other, files open or opened lately come first, and a file you have used
often and lately (frecency, kept with the folder's session) ranks above
one that matches as well but has not been. `name:120` (or `name:120:5`)
opens the file at that line (and column); `:120` alone goes to line 120 of
the file in front. Enter opens the file chosen, Cmd+Enter opens it in the
split to the right (making one if there is none).

The box is up to 60% of the window wide. Go to file, Search in files and
Search everywhere show the file chosen in a preview, in its colours where
its language has a grammar, with the line found lit: beside the list when
the box is 100 columns wide or more, else under it when there is room. A
binary file, or one on another machine, is named and not shown.
`search.preview = false` leaves the preview out. Where the box starts
with a line put there for you (a value to change, the history's last
search, the branch to rebase onto), it is selected: typing replaces it, an
arrow key keeps it to type onto, and Cmd+A (Ctrl+A elsewhere) selects all
that is typed in any of the box's fields. (A script's `blit.ui.input`
default is typed onto, as Neovim's is.) The command search
lists the commands run lately first, before the rest, with nothing typed;
with something typed, among matches as good as each other. Those with
each word typed as a word of their name come first, then as the start of
one, then with its letters at the starts of words; those that only have
the letters scattered, last.

**Pinned files.** **Option+0** (Alt+0 elsewhere) pins the file in front,
or unpins it, and **Option+1** to **Option+4** go to the files pinned, in
the order they were pinned (with Vim's modes on, `g1` to `g4` too). Up to
four are pinned in each project folder, kept with its session, and Go to
file lists them first with nothing typed, each with its key.

**Cmd+K**, Search everywhere, finds four kinds of thing at once, each
under its heading: files (as Go to file finds them, the best eight), the
project's symbols (from the language server, as Cmd+Option+P has them),
commands (as the command search has them, with their keys) and settings
(with what each is now), with how many it found at the right of the
field. With nothing typed it lists the files open and opened lately (or
says what to type, with none); with only commands and settings found
there is no file to preview, and the list takes the preview's room. Commands and settings need closer matches than the command
search asks for: the letters typed together somewhere, or each just after
the one before or at the start of a word (`lnum` finds
`editor.line_numbers`). Tab goes to the next kind. Enter opens the file,
goes to the symbol, runs the command, or opens init.lua at the line that
sets the setting, with its value selected; a setting the file does not set
yet is added (the template's commented line made a setting, else a new
line at the end), and saving it applies it.

![Cmd+Shift+F: the lines that have both words](media/search.png)

**Cmd+F**, with Vim's modes off, opens the box that finds in the file,
at the top right of its split, with the word at the cursor (or what is
selected) in it, selected so that typing replaces it: the match from the
cursor on is chosen (selected in the text) as it is typed, the others lit
up, and the field says which of how many it is ("3 of 12"). Enter (or Down,
or Cmd+G) chooses the next, Shift+Enter (or Up) the one before, round the
ends; Esc leaves the one chosen selected, and Cmd+G and Cmd+Shift+G go on
from it. Small letters match either case; a capital typed is a capital
found. **Cmd+Option+F** (with Vim's modes as without) opens it with a second
field, Replace with (and adds that field to a box Cmd+F opened; Tab
goes from one field to the other): Enter replaces the match chosen and
chooses the next, Cmd+Enter replaces them all, in one undo step. With
modes on, the match chosen is
selected as in Visual mode, and when the box shuts what it found is the
last search (`n` goes on with it).

In both boxes (this one and Search in files) **Option+R** (or a click on
`.*` in the field) turns regular expressions on, Vim's as `/` reads them
(above), and **Option+C** (or `Aa`) makes case count as typed; each is lit
when on, and stays on until turned off. With regular expressions on, what a
match becomes is read by `:s`'s rules: `&` and `\0` the match, `\1` to `\9`
its groups, `\n` a new line, `\u` and `\U` upper case; without, it is put
in as it stands. A pattern that is not one says why, in the footer.
**Option+W** (or `W`) finds whole words only: `count` then finds `count`
and `count()` but not `counter` or `recount` (a letter, a digit, `_` or a
letter beyond ASCII on either side is part of a word). With Replace with
open, **Option+P** (or `Ab` at the right of that field) keeps each match's
case: a match all in capitals is replaced in capitals, one all in small
letters in small letters, one with a capital first with a capital first
(`foo` to `bar` replaces `Foo` with `Bar` and `FOO` with `BAR`); any other
mix is replaced as typed. Each is in the command search too (**Find: whole
words on or off**, **Replace: keep each match's case, or not**).

**Cmd+Shift+F**, Search in files, finds text in files: the lines that have
every word typed on them, in any order, with the file and line number of
each. It opens with what was searched for last (or what is selected),
selected, so that typing replaces it; F4 and Shift+F4 then go to the next
and the previous hit without the box, and the bottom line says which ("Hit
4 of 37"). The words
are looked for as they stand, not as patterns; small letters match either
case, and one letter alone is not searched for. Enter opens the file at
that line with the cursor on the first of the words, and Ctrl-O (or
Option+Left) comes back. The search runs on several threads and shows what
it has found so far while it goes on; it stops at 100,000 lines (the list
is filled less often once it is long, so the box keeps up).

**Which files.** **Option+G** shows a third field, In files, under what is
typed (Tab goes round the fields): globs, separated by spaces, that a file
must match, each with `!` (or `-`) in front for those it must not
(`*.cpp *.hpp !test/`). A name with no slash matches the file's name or any
folder's anywhere (`*.py`, `docs`); one with a slash is from the project
folder (`src/net/*.cpp`); a trailing slash means a folder and all in it
(`third_party/`). Option+G again goes back to what is typed, and the field
stays while it has something in it. **Option+S** goes round where to look:
every file, **the changed files** (those git says are changed, staged or
new), **the open files** (their text as it is in the tabs, changes not yet
saved included) and, after the file tree's **Search in this folder** (its
menu on a folder or a file), that folder. **Option+V** leaves vendored
code out (`search.vendor`, below) and files that say they were generated
(`@generated`, `DO NOT EDIT`, `Code generated ... DO NOT EDIT` in their
first lines). The footer says where it looks ("Changed files in ~/proj,
vendored code left out"), and the command search has each: **Search in
files: only some files (globs)**, **in the changed files**, **in the open
files**, **in every file**, **in a folder…**, **leave vendored code out,
or not**.

**Vendored and generated code.** A file under one of `search.vendor`'s
folders (`third_party/`, `vendor/`, `external/`, `_deps/` and the like), or
one whose first lines say it was generated, opens read only: the status bar
says "vendored, read only" (or "generated, read only"), and typing in it
says why and changes nothing. The language server, git and saving work as
in any file. **Allow editing this vendored file** lets you change it until
it is closed (again: read only again).
`blit.opt.search.vendor_read_only = false` opens them as any other file.

**The quickfix list.** Search in files' hits, once the box shuts or a hit
is opened, are the quickfix list, as Vim's `:grep` makes it; so are a
build's problems when it ends with any, and a structural search's matches
(below). With Vim's modes on, `]q` and `[q` go to the next entry and the
one before (with a count, that many), `]Q` and `[Q` to the last and the
first, and the bottom line says which ("(4 of 37) main.cpp: ..."); `:cnext`,
`:cprev`, `:cfirst`, `:clast` and `:cc N` do the same. `:copen` opens the
list as a results tab (as **Open Search in files' hits as a tab** does) and
`:cclose` closes it; `:clist` lists it in a float. `:cdo CMD` runs an ex
command at each entry (`:cdo s/old/new/`), and `:cfdo CMD` once in each
file (`:cfdo %s/old/new/g`), each file's entries from the last up so that
a change does not move the ones still to come; a command that fails stops
there and says where. `:cfilter /pat/` keeps the entries whose text (or
file) matches the pattern, `:cfilter! /pat/` those that do not. Without
modes, the command search has **Quickfix: next entry**, **previous**,
**first**, **last**, **open the list**, **close the list** and **the
build's problems**.

**Structural search.** **Structural search…** (`\ s a`) asks for an
[ast-grep](https://ast-grep.github.io) pattern (`foo($A, $B)`,
`if ($C) { return $R; }`) and runs `ast-grep` (or `sg`, its other name)
over the project: its matches are a results tab and the quickfix list.
**Structural replace…** (`\ s A`) asks for the pattern and a rewrite
(`bar($B, $A)`), shows the matches, asks "Rewrite 12 matches in 4 files?"
and then lets ast-grep rewrite them; open files are read again. Without
ast-grep on the PATH it says so, and how to get it.

Both look under the working directory (the folder the [side
panel](#side-panel) shows). Files a `.gitignore` leaves out are left out,
and so, whatever `.gitignore` says, are `.git`, `node_modules`, `target`,
`build`, `build-*` and compiled files; `blit.opt.search.ignore` adds more, in
`.gitignore`'s syntax. A search for text also passes over files that are
not text and files over 8 MB. The folder is read again in the background
when the box opens, if the last reading is more than 2 seconds old, the
window has come back to the front since, or the file tree has seen a
change; the list as it was is searched meanwhile, and again when the new
one is in (switching between names and text reads nothing).

**Replacing in files**: **Cmd+Shift+H** opens Search in files with a
second field, Replace with, or in Search in files adds it (again: takes it
away); Tab goes from one field to the other. What is typed is then looked
for as it stands, spaces and all (or as a pattern, Option+R), the count is
of matches, and each line
found shows what it is and, after an arrow, what it would become, the parts
that change lit. Cmd+Enter asks first, in the box: "Replace 37 hits in 5
files?" (Enter yes; anything else no). A file open in a tab is changed
there, in one undo step, and saved; the others are read, changed and
written where they are, on another machine through its connection, so
that a build straight after sees the whole change. An open file that had
changes of its own is changed but not saved (they are yours to save),
and the bottom line names it. It says how it went: "Replaced 37 hits in
5 files", or "...; main.cpp changed, not saved (it has changes of its
own)". (When a search has stopped at 100,000 lines, it asks for
a narrower one first.)

**Results as a tab.** **Open Search in files' hits as a tab** (in the
command search, with the box open or after it: the hits last shown) opens
them in a tab for reading, the way a diff tab shows changes: a heading for
each file with its count, then each line with a hit, numbered with a `:`,
what matched lit, and a line of the file on each side (`⋯` where lines are
left out). **Open the references as a tab**, **Open the call hierarchy as
a tab** (each row under its caller's name) and **Open the problems as a
tab** (each message under its line) do the same for those. In the tab,
`]` and `[` go to the next hit and the one before, Enter goes to it in its
file, and `dd` drops it (on a heading, every hit in that file), so that
**Replace in the hits left** (for a search made with Replace with there)
replaces only on the lines still listed, asked first, a file open in a tab
changed in one undo step and saved, as above; the tab then shows what the
lines have become.

**Edit the results in place** makes the tab one to type in: change the
lines (leave their numbers, the headings and the rest as they are), and
save (Cmd+S, `:w`): each changed line is written to its file, a file open
in a tab changed there in one undo step and saved (unless it had changes
of its own), any other read, changed and written where it is. A file whose
line is no longer what the tab showed is not written, and the bottom line
says so; a line added or taken out in the tab is refused until it is put
back. The command again makes the tab one for reading again, its keys
back.

In the box: Up and Down (or Ctrl-P and Ctrl-N, Ctrl-K and Ctrl-J) choose,
Page Up and Page Down go by a page, Enter opens, Esc (or a click beside the
box, or the key that opened it) shuts it. Cmd+Shift+F turns a search for
names into one for text, keeping what is typed, and Cmd+P goes back to
names. Tab has one meaning in the box, on to the next: the other field,
the next kind, the name chosen completed. Option+Backspace (or
Ctrl-W) takes a word back, Cmd+Backspace (or Ctrl-U) all of it, Cmd+V puts
in what the clipboard holds. A row can be clicked, and the wheel turns the
list. In Vim's command line, `:find NAME` and `:grep WORDS` open the box
with that typed.

**No system file dialogs.** Opening a file (Cmd+O), naming a new file when
it is first saved, and choosing a folder to work in (the side panel's
menu) all happen in the same box: a path is typed, starting from the
working directory, and what is in the folder typed so far is listed under
it, narrowed by the rest of what is typed. Enter on a folder goes into it
and Tab completes the row chosen; `..` is the first row, and `~` is the
home folder. Enter on a file opens it; a name that is not there opens a
new file of that name (or, when saving, is the name saved under: saving
over a file that is there asks first). To choose a folder, go into it and
take its first row, "Use this folder".

**TODOs.** **Show the TODOs** (`\ f z`) finds the project's `TODO`,
`FIXME`, `XXX`, `HACK` and `BUG` comments (with `git grep` in a
repository, else `grep -r`, on another machine too) and puts them in the
quickfix list, titled with how many of each: a word counts only on its
own, in capitals, inside a comment (after `//`, `#`, `--`, `;`, `%`, `/*`
or `<!--`), so a variable named `todo_list` or the word in a string is left
out. A name in brackets after it (`TODO(eren):`) is shown beside the
text; FIXME and BUG are marked as errors, the rest as notes. Enter goes to
one, `]q` and `[q` step through them.

```lua
blit.opt.search.ignore = { "*.log", "/dist/" }  -- more to leave out, as in a .gitignore
blit.opt.search.gitignore = true                -- false: .gitignore files are not heeded
blit.opt.search.hidden = true                   -- false: names that start with a dot are left out
blit.opt.search.preview = true                  -- false: no preview of the file chosen
blit.opt.search.vendor = { "third_party/", "vendor/", "external/", "_deps/" }  -- vendored code: read only, and Option+V leaves it out
blit.opt.search.vendor_read_only = true         -- false: vendored and generated files open as any other
```

## Scrolling

A wheel notch moves three lines (`blit.opt.scroll.lines`) and eases into place. A
touchpad moves the text exactly with the fingers; on macOS a flick then
glides on and slows to a stop, as it does in other applications
(`momentum = false` turns that off, at the next start). The view stops at
the text's edges.

Sideways, the view goes as far as the widest line in the file and no
further. With no line wider than the window it does not move sideways at
all.

When the cursor goes out of view the view follows it only as far as it
must, keeping `blit.opt.editor.scrolloff` lines (0, Vim's `:set so=3`)
above and below it. A jump out of view (a search's match, a definition, a
reference, Ctrl-O, Vim's `G`, `%` or a mark) puts its line a third of the
way down instead, so that what follows it is in view (and never past the
text's end: after `G` the last line is at the bottom).

### Soft wrap

A line longer than the view can go on in the rows under it instead: it
breaks after the last space that fits (a space past the edge hangs there;
a word longer than the width breaks where the width ends; a wide
character is kept whole, on the next row). Markdown files wrap as they
open (`blit.opt.editor.soft_wrap_languages = {"markdown"}`, a list of
languages as the status bar names them, `text` for plain text);
`blit.opt.editor.soft_wrap = true` wraps every file, and **Option+Z**
("Toggle soft wrap", Alt+Z elsewhere) turns it on or off for the file in
front, whatever the settings say. A file larger than 16 MB does not wrap.
While a file wraps, nothing scrolls sideways.

A wrapped line's rows are moved through as rows: the arrows up and down,
and Vim's `gj` and `gk`, go to the row above or below, keeping the column
along the row (and stopping at its end, not going on into the next part
of the line). Vim's `j` and `k` go by lines, over a wrapped line's other
rows, and so do the counts the relative numbers show. A line's number is
on its first row only. A click lands where it is along its row; a
selection, the underlines and the notes after a line follow the line from
row to row. Folded lines take no rows, wrapped or not. Inlay hints take
room in the rows as the text does, each on the row of the character it
comes before; on the cursor's line, where they are not drawn, they keep
that room, so that the line's rows stay as they are as the cursor comes
and goes.

Each split keeps its own wrap, for its own width (the same file in two
splits of other widths wraps in each as fits), made again line by line
as the text changes.

### The minimap

Down the right of a split wide enough for it (80 columns of text besides),
the file small: each line a couple of pixels high, each character a pixel
in its syntax colour (the text's colour where the colours are not in
yet: they are worked out for what has been on show). It goes over the
ends of long lines (a diff's two columns and a merge's three are laid out
left of it) and over the scroll bar, whose place the view's box on it
takes: a lighter box shows the lines on show. A click there brings
that place into the middle of the view; dragging scrolls with the mouse.
A file that fits is all there from its top; a longer one moves down the
column as the view moves down the file.

It is drawn in tiles of 1024 lines, each a picture on the GPU, made again
from where the text changed (or all of them, when the colours do) once
typing pauses; a tile made again the same is not sent again, and tiles
far from the view are let go of. `blit.opt.editor.minimap = false` turns
it off.

## Looks

![the side panel's file tree beside the code and a Markdown preview](media/hero.png)

Every box is laid out by the same rules (`src/look.hpp`): text starts 11
points from the edge of its box or of the window, in every box and bar; a
lit row's rounded bar reaches to 4 points from its box's edge, and a
floating box is rounded by that bar's radius and those 4 points, so the two
curves share a centre. The accent colour means "you are here, or yours":
the caret, matched letters, the item in front, the active tab of a panel,
the one button that does it. Headings are muted and bold, secondary text
muted (on the chosen row of a list, a colour between the muted one and the
text's, as far toward the text's as it takes to read there), and keys are
written as macOS writes them (⇧⌘P) where the font, or a
fallback, has the symbols; a box's hints are a line of keys and what they
do. Nothing is cut off without an ellipsis, and the chrome has no italics.

The status bar starts with the mode, while Vim's modes are on: NORMAL on a
quiet tone, INSERT, VISUAL and REPLACE on the accent. The line above it, the
command line, takes the bar's colour while it shows something.

Everything that floats (completion lists, hover text, the side panel's
menu, the name of a tab being dragged) has round corners and casts a soft
shadow, darker on a dark theme than on a light one so that it shows. The
row lit in a list is a rounded bar; so is the tab in front, in the colour
of the text under it, and so are the tab, the row of the side panel and the
panel's own tab that the mouse is over, in a fainter tone. A tab shows its
cross only when it is in front or under the mouse.

In the text, what is selected has round corners: outward ones at its ends,
and inward ones where a longer line meets a shorter. That goes for Visual
Block mode's rectangle and for the matches of a search. The cursor's
corners are a little round too, and the scroll thumb is a bar with round
ends.

Shadows also say that something has slid under something: the tab bar
casts one on the text once the view is scrolled down, and the line numbers
cast one once it is scrolled sideways. The side panel casts one on what is
beside it.

And things move. A popup fades in and rises a few pixels as it does. The
cursor glides from one place to the next instead of jumping (it still jumps
when it comes to another file, or would have further to go than the view is
wide or high). The scroll thumb shows while the view moves or the mouse is
by it, and fades away when left alone. The place where a dragged tab would
land is a rounded box with a rim.

```lua
blit.opt.look.rounding = 6          -- corner radius in points that all of it is sized from; 0 = square corners
blit.opt.look.shadows = true
blit.opt.look.animations = true     -- popups fade in, the scroll thumb fades away
blit.opt.look.cursor_glide_ms = 60  -- how long the cursor takes from one place to the next; 0 = it jumps
blit.opt.look.dim_inactive = 0      -- how far a split without the keyboard is dimmed (0 to 0.6)
```

With `rounding = 0`, `shadows = false`, `animations = false` and
`cursor_glide_ms = 0` blit draws as it did before any of this, and as fast:
[How it is fast](#how-it-is-fast) and BENCH.md say what each part costs
when it is on.

### High contrast, colour and motion

Two themes are made for contrast: **high-contrast-dark** (white and bright
colours on black) and **high-contrast-light** (black and deep colours on
white), each with the text's colours at 7:1 against the background or more
(`blit.opt.theme = "high-contrast-dark"`, or Choose a theme…).

`blit.opt.look.colour_blind = true` changes, in any theme, the colours
that would otherwise be told apart only as green and red: added lines,
git's marks in the gutter and the tree, and problems are drawn in Okabe
and Ito's palette (blue for added, orange for removed and errors, yellow
for warnings, reddish purple for changed), which the common kinds of
colour blindness keep apart.

Things that move (popups fading in, the cursor's glide, eased scrolling,
the scroll thumb fading) stop when the desktop asks for less motion:
GNOME's "Reduce animation" (`enable-animations`), KDE's animation speed
set to instant, or macOS's Reduce motion. `blit.opt.look.reduce_motion =
"on"` stops them whatever the desktop says, `"off"` keeps them, and
`BLIT_REDUCE_MOTION=1` does the same as `"on"` for one run.

**Screen readers.** blit does not work with a screen reader yet. It draws
its own text with the GPU, and SDL3, which it is built on, has no way to
tell the system's accessibility tree (AT-SPI on Linux, NSAccessibility on a
Mac) what is on the screen, so Orca and VoiceOver hear nothing in its
window. `blit --doctor` says so too.

## Settings

There is no settings file: settings are made in `init.lua`
(`~/.config/blit/init.lua`; `$XDG_CONFIG_HOME` is honoured, and
`--config FILE` or `$BLIT_INIT` names another), with `blit.opt` and the
same names throughout. Without an `init.lua` everything is at its default.
"Open init.lua" opens it in blit, making it the first time from a template in which
every setting is listed with its default and commented out. Saving it in
blit applies it at once, and the bottom line says "Settings applied", or
what is wrong and on which line (`init.lua:12: unknown setting
editor.tabbar (did you mean editor.tab_bar?)`); edits made in another program apply the next time a blit
window gets focus.

Cmd+, (Ctrl+,) opens the settings screen: a tab of every setting, under
the template's headings, each with its value (in green where it is not the
default) and what it does. Enter (or Space) changes the one under the
cursor: a switch flips, a theme is picked from a list, anything else is
typed (a list's items with commas between). Delete puts it back to its
default, and O opens init.lua at its line. A change is written into
init.lua as a line, over the statement that sets it (on a line of its own,
after another statement, or inside an `if`; the value as far as Lua takes
it, over lines if it goes on), else over the template's commented-out one
(its comment kept), else at the end, and applied at once; Delete comments
the statement out (what follows it on its line goes to a line of its own).
With init.lua open and changes in it not saved, the line is put there
instead, to be saved with them. init.lua stays what counts: the screen
only reads and writes it.

After a setting's value the screen says where it was set: `init.lua:12`,
`.blit/init.lua:3` or `.blit/local.lua:2` for the project's own files, or
`system /etc/xdg/blit/init.lua:4` for the system's. `:set NAME?` says it
too (`editor.tab_width=2 (set in .blit/local.lua:2)`).

**The system's settings.** Before init.lua, blit runs a system-wide
`init.lua` if there is one, for an administrator or a lab's machines to
set defaults: `/etc/xdg/blit/init.lua` (each folder of
`$XDG_CONFIG_DIRS`, the first that has one), or `/Library/Application
Support/blit/init.lua` on macOS (`$BLIT_SYSTEM_INIT` names another, or
none when empty). What it sets, init.lua and the project's files can set
over.

**A project's own settings.** When the working folder becomes a project's
(at start, or with a folder opened), its `.blit/init.lua`, if it has one,
runs after init.lua, with the same `blit`, and then its
`.blit/local.lua`: settings of your own for that project that are not to
be shared (where the project's `.blit/init.lua` is in git, for everyone).
When git would commit `.blit/local.lua`, blit offers to ignore it (it
writes `local.lua` into `.blit/.gitignore`); "Open the project's private
settings (.blit/local.lua)" (`\ fL`) makes it, ignored from the start.
What they set with
`blit.opt` is over init.lua's while that folder is the working folder,
and taken away when another is; what else it sets up (keys, commands,
handlers, servers) stays until init.lua runs again, which runs the
project's file again too.

**A folder from elsewhere.** A folder that came from elsewhere (a git work
tree with a remote: a clone) does not run its own files until you trust
it: its `.blit/init.lua` and `.blit/local.lua`, the environment of
`.blit/env`, and the tasks and run configurations of `.blit/tasks.json`
and `.blit/run.json`, as with VS Code's. blit says what is held back, with
a **Trust** button, once a run; closing the message is "not now", and
nothing is run. "Trust this folder" (`\ fT`) asks again. A folder trusted
is remembered (in blit's cache, by the work tree's top folder), with every
folder in its work tree. A folder made here (no remote) is yours and runs as it is.
`blit.opt.trust.projects = false` trusts every folder, as before.

**.editorconfig.** A file's `.editorconfig` properties (from the
`.editorconfig` files in its folder and those above it, up to one with
`root = true`; the nearest file's last matching section wins, a section
with no `/` matching its name at any depth) are taken when it is first
shown: `indent_style` and `indent_size` (`tab`: as wide as a tab) over
`editor.indent_width` and the guess from its text, as if chosen from the
status bar (which still changes them); `tab_width` its tabs' width;
`end_of_line` a new, empty file's line ends (a file with lines keeps its
own); and, as it is saved, `trim_trailing_whitespace` takes the spaces and
tabs off the ends of the lines changed (since the last commit, in a
repository, or else since it was read; a new file's every line) and `insert_final_newline` puts a newline
at its end (`false` leaves a file without one as it is). With no
`.editorconfig` saying, a file is saved with a newline at its end, as
Vim's `fixendofline` has it; `blit.opt.editor.final_newline = false`
saves it as typed. `blit.opt.editor.trim_trailing = true` trims the lines
changed where no `.editorconfig` says (one that says `false` wins), and
`blit.opt.editor.trim_whole_file = true` makes either trim every line of
the file, not only those changed. Globs: `*`, `**`, `?`, `[abc]`, `[!abc]`, `{a,b}`, `{1..9}`.

```lua
blit.opt.font.family = "Victor Mono"   -- a family name, or the path of a font file
blit.opt.font.size = 14
blit.opt.font.ligatures = true
blit.opt.theme.dark = "rose-pine"       -- while the system is in dark mode
blit.opt.theme.light = "rose-pine-dawn" -- while it is in light mode
```

[init.example.lua](../init.example.lua), the template, documents every
setting: font family, style, size, line height, ligatures and OpenType
features; themes and token styles; tab width, the tab bar, line numbers
and indent lines; scrolling; window size. The same file holds mappings,
commands and anything else that needs a program; see
[Scripts and plugins](#scripts-and-plugins). `:set` changes a setting
while blit runs (`:set tab_width=2`), until it starts again. Tab completes
the setting's name there (Tab again: the next that fits, Shift+Tab the one
before; `no` before a switch's), and after `=` its value: true or false,
a theme's name, or what it is now.

**Fonts** are found by family name in the system font folders, so the name
you would type in any other editor works; close matches count ("Victor Mono"
finds "VictorMono Nerd Font Mono"). The font has to be monospace. With
none set, the Mac's is SF Mono; on Linux it is the desktop's own monospace
font (GNOME's "Monospace text" setting, or KDE's fixed-width font), else
fontconfig's `monospace`, unless that is one of the print faces a bare
system falls back to (FreeMono, Courier): then the first of JetBrains Mono,
Adwaita Mono, Cascadia, Fira Code, Source Code Pro, Hack, DejaVu Sans Mono
and Noto Sans Mono that is installed. `blit --info` says which, and why.

Box-drawing lines, block elements and Powerline's arrows (`─ ┼ ━ ╭ ▀ █ ░`)
are drawn by blit to fill the cell whatever the font, so frames and tables
join without gaps, in the text and in terminals (htop, tmux, lazygit).
Other icons in the private use area, a prompt's (starship's, Nerd Fonts'),
come from the font, else from a Nerd Font installed anywhere in the font
folders, found by its file's name (Symbols Nerd Font Mono is the one made
for this).

**Themes** built in: `blit-dark`, `blit-light` (the defaults), `rose-pine`,
`rose-pine-moon`, `rose-pine-dawn`, `graphite` and `paper` (a warm ground and
its ink). The window's frame takes its colours from the theme too: its
accent marks what is lit, its selection what is chosen. `blit.opt.themes.NAME = { ... }` defines your own from
five colours (background, foreground, selection, cursor, scrollbar), or
changes single colours of a built-in one. "Choose a theme…" in the command
search lists every theme, each marked light or dark (by its background)
and the one in use so; each is put on as the choice comes to it, Esc
puts back the one there was, and Enter keeps it and writes
`blit.opt.theme.dark = "…"` (or `light`, by the system's appearance) into
init.lua, in its tab and not saved: over the line that sets it, else over
the template's commented-out one, else at the end.

**Ligatures** are shaped with HarfBuzz, compiled in; a font is read for it
only when the font asks for them. `blit.opt.font.features = { "ss01", "zero" }` turns on other OpenType features.

**Syntax colours and styles** come from tree-sitter (see below). Each theme
says, per kind of token, a colour and whether it is italic, bold,
underlined or struck through (`underline`, `strikethrough`):

```lua
blit.opt.themes["rose-pine"].syntax = {          -- one theme
  comment = "#908caa italic",
  ["keyword.return"] = "bold",                   -- keeps the colour it had
}
blit.opt.syntax.styles = {                       -- every theme (a theme's own wins)
  keyword = "italic",
  variable = "regular",                          -- neither italic nor bold
}
```

A dotted name takes whatever it does not set itself from its parent
(`keyword.return` from `keyword`). `blit.opt.syntax.italic = false` or
`bold = false` switches one of them off everywhere. The Rosé Pine themes use the styles the
theme's editor ports use: italic comments, variables, parameters and properties, bold builtins.
Every built-in theme underlines a link's address (`markup.link.url`) and
strikes struck-out text (`markup.strikethrough`); the Markdown preview
underlines its links and strikes `~~text~~`, and a terminal draws SGR 4 and 9
(underlined, struck) as programs ask.

**Italic and bold** use the font family's own faces ("Victor Mono Italic"),
found next to the regular one. Where a family has no bold face but the font
has a weight axis, the axis is used; failing that, the regular outlines are
slanted or thickened. `blit --info` says which it was. Ligatures work in
every style.

## Scripts and plugins

blit runs Lua 5.5. At startup it runs `init.lua`
(`~/.config/blit/init.lua`; `$BLIT_INIT` names another), then every file in
`plugin/` there, then each plugin's. Modules are required from `lua/`
beside `init.lua` and from each plugin's `lua/`. Without any of these there
is no Lua in the process at all, and nothing costs anything.

```lua
-- ~/.config/blit/init.lua
blit.opt.font.size = 14                 -- every setting (init.example.lua lists them)
blit.opt.keys.leader = " "

blit.map("i", "jk", "<Esc>")            -- keys to keys
blit.map("n", "<leader>w", ":w<CR>")
blit.map("n", "<leader>t", function()   -- keys to a function
  print(blit.info().name .. ", line " .. (blit.cursor()))
end, { desc = "where am I" })

blit.command("Upper", function(a)       -- :Upper, :'<,'>Upper
  local lines = blit.lines(0, a.line1, a.line2)
  for i, l in ipairs(lines) do lines[i] = l:upper() end
  blit.set_lines(0, a.line1, a.line2, lines)
end, { range = true })

blit.on("BufWritePre", { pattern = "*.lua" }, function(e)   -- trailing spaces go on save
  local lines = blit.lines(e.buf)
  for i, l in ipairs(lines) do lines[i] = l:gsub("%s+$", "") end
  blit.set_lines(e.buf, 1, -1, lines)
end)

blit.plug("someone/a-plugin")           -- :PlugInstall fetches it
```

Saving `init.lua` (or anything in `lua/` and `plugin/` beside it) in blit
runs it all again from the start (a plugin's own files run just that
plugin again: see [Reloading a plugin](#reloading-a-plugin)), and so do `:Reload` and an `init.lua` edited elsewhere
once the window has focus again. Each time, settings start from their
defaults and what `blit.opt` sets goes on top.

**Mappings** work as Neovim's do: a run of keys in some modes (`n`, `i`,
`v` or `x`, `o`, `c`; `""` for n, v and o) stands for other keys or calls
a function. Keys are written in Vim's notation: `<leader>`, `<C-s>`,
`<M-j>` (Option), `<D-k>` (Cmd), `<S-Tab>`, `<F5>`, `<Space>`, `<CR>`,
`<Esc>`. The first keys of a mapping wait up to `keys.timeout_ms` for the
rest, and go through as typed if the rest does not come; while they wait,
the bottom line shows them on its right (`<Space>f`), as it does the keys
of a Vim command under way. A count typed
before a mapping is `blit.count()`. Keys a mapping types are not mapped
again unless `{ remap = true }`. With `modal = false` the `i` mappings are
the ones that apply. All the changes a function makes to a document are
one undo step. A mapping of one chord (`<D-b>`, `<F5>`, `<M-j>`) is in the
command search as "Mapping <D-b> (n): …", its description or its keys,
and keys looked up there name it first: where it takes a command's key,
the command comes after it. To find what a key does, Option+K (Alt+K) in
the command search, or `\ ?`, then the keys.

**Keys in one place (contexts).** `blit.map("n", "<C-y>", fn, { context =
"terminal" })` maps the keys only where that has the keyboard, beside (not
over) the text's mapping of the same keys. A context is `terminal` (a
terminal tab), a side panel tab by its name (`files` or `tree`, `git`,
`problems`, `debug`, `build`, `tests`, `profile`), a plugin's panel by its
id, or a kind of tab (`image`, `pdf`, `table`, `wave`, `profile`); `text`
(or none) is the text, in the modes given. A context's mapping takes a
plain letter too, before the panel or the terminal sees it, so map only
what you mean to take there. `blit.unmap` takes the same `context`, and
`blit.maps()` says each mapping's.

**Key conflicts.** "Show the key conflicts" (`\ sK`) opens a tab of what
each mapping takes from another: a mapping made over one of a plugin's (or
init.lua's), one that is the start of a longer one (and so waits
`keys.timeout_ms` before it runs), one over a key of blit's own commands,
one over a key of Vim's own, a plugin's key in the command menu over
blit's, and two of blit's commands on one chord.

**The API**, in the table `blit` (lines are numbered from 1, -1 is the
last; columns are bytes from 1; `buf` is a number, 0 or nil for the file in
front):

| | |
|---|---|
| `blit.opt.SECTION.NAME` | read and set any setting (`blit.opt.lsp.servers.x = { command = {...} }`) |
| `blit.map(mode, lhs, rhs, opts)`, `blit.unmap(mode, lhs, opts)`, `blit.maps()` | mappings; opts: `desc`, `remap`, `context` (where: `terminal`, `files`, `git`, a panel's id; see above), `buffer` (`true` or a buffer: only in it, over everyone's; they go when it shuts) |
| `blit.command(name, fn_or_line, opts)`, `blit.delcommand(name)` | `:Name`; opts: `nargs` (`0`, `1`, `?`, `+`, `*`), `bang`, `range`, `desc`, `title` (its name in the command search, which `blit.run` and the command menu find it by); fn gets `args`, `fargs`, `bang`, `line1`, `line2` |
| `blit.snippet(trigger, body, opts)` | a snippet of one's own (Tab after `trigger` puts it in); opts: `lang` (a language or a list of them; none: every one), `desc` |
| `blit.on(events, opts, fn)` → id, `blit.off(id or group)`, `blit.group(name)`, `blit.emit(name, data)` | events; opts: `pattern`, `once`, `group`; fn gets `event`, `buf`, `file`, `match`, `data` |
| `blit.cmd(line)`, `blit.normal(keys)`, `blit.feed(keys, remap)` | a command line, Vim keys, keys as if typed |
| `blit.run(name)` | a command of the command search's, by its name (or the start of it); false if there is none |
| `blit.mode()`, `blit.count()` | `n`, `no`, `i`, `R`, `v`, `V`, `"\x16"`, `c` |
| `blit.buf()`, `blit.bufs()`, `blit.info(buf)` | info: `id`, `path`, `name`, `language`, `lines`, `bytes`, `modified`, `readonly` |
| `blit.lines(buf, first, last)`, `blit.set_lines(buf, first, last, lines)`, `blit.text(buf)` | `set_lines` with `last = first - 1` puts lines in before `first` |
| `blit.cursor()`, `blit.set_cursor(line, col)`, `blit.selection()`, `blit.insert(text)` | |
| `blit.open(path)`, `blit.save(buf)`, `blit.close(buf, force)` | |
| `blit.workdir()`, `blit.set_workdir(dir)`, `blit.fs.list(dir)`, `blit.fs.exists(path)` | |
| `blit.fs.read(path, most)`, `blit.fs.write(path, text)`, `blit.fs.mkdir(path)` | a file's text, written, a folder made (with those above it); here or `ssh://`; nil and why when they cannot |
| `blit.build.add(name, spec)`, `blit.build.remove(name)`, `blit.build.systems()`, `blit.build.tasks()`, `blit.build.run(name)` | build systems for the Build tab; see [Building](#building) |
| `blit.build.matcher(name, spec)` | a pattern for a tool's messages, read as problems; see [Patterns of your own](#patterns-of-your-own) |
| `blit.build.compile_command(path)` | the command a C or C++ file is compiled with (a header's through its context): its words, and `dir`, `source`, `header`; nil and why for none. See [One C or C++ file](#one-c-or-c-file) |
| `blit.serial.decoder(name, fn)` | a decoder of a serial port's bytes into frames, chosen with "Decode the port's frames…": `fn(bytes)` gives back its frames and the bytes it used; see [Binary frames](#the-serial-monitor) |
| `blit.serial.decoders()` | the names of the decoders given |
| `blit.debug.view(type, fn)`, `blit.debug.views()` | a view of a debugged program's values of a type, and the types given one; see [A value in its own view](#debugging) |
| `blit.project.add(name, spec)`, `blit.project.remove(name)` | kinds of project for the New project tab; see [New projects](#new-projects) |
| `blit.tests.add(name, spec)`, `blit.tests.remove(name)`, `blit.tests.runners()` | test runners for the Tests tab; see [HDL tests and formal runs](#hdl-tests-and-formal-runs) |
| `blit.share.start(opts)`, `blit.share.join(join)`, `blit.share.stop()`, `blit.share.follow(name)`, `blit.share.state()` | a shared session (see [Sharing a session](#sharing-a-session)): start takes `port`, `lan`, `unix` or `ssh` (a host) and gives the join string (`""` while the ssh host is still to listen; nil when it could not); state gives `role` (`host`, `guest` or `none`), `join`, `host`, `peers` and `files` (names) |
| `blit.vivado.explain(id, says, why)`, `blit.vivado.messages()` | a Vivado message explained (or one of blit's said in your words), and those explained: `{["Synth 8-327"] = {says =, why =}}`; see [FPGA build results](#fpga-build-results) |
| `blit.defer(ms, fn)`, `blit.every(ms, fn)`, `blit.schedule(fn)`, `blit.stop(id)` | timers |
| `blit.system(argv, opts, on_exit)`, `blit.kill(id)` | a program in the background, on this machine, or with `host` (a host as `ssh://HOST/…` names it) on that one, by blit's agent there; opts: `cwd` (a folder here, or there; one that is not there is said), `stdin`, `env`, `stdout` and `stderr` (functions: output as it comes, a line at a time from a host), `timeout`; on_exit gets `code`, `stdout`, `stderr`. Without on_exit it is waited for and that is returned |
| `blit.machine(opts)` | one look at this machine, or with `host` at another (by blit's agent there): `cpu` (percent of all its cores since the look before; the first look measures a tenth of a second), `cores` (each one's), `memory` and `swap` (`total`, `used`, and memory's `cached`, in bytes), `load` (1, 5 and 15 minutes), `procs` (how many), and `by_cpu` and `by_mem` (the `most` processes using most of each, 5 unless said: `pid`, `user`, `command`, `cpu`, `rss`) |
| `blit.secret.get(key)`, `blit.secret.set(key, value)`, `blit.secret.delete(key)` | a secret (a token, a password) kept by the system: the login keychain on a Mac (`security`), the Secret Service elsewhere (`secret-tool`, GNOME Keyring or KWallet), under the service `blit`; get gives nil when there is none; each gives nil and why when the keychain cannot be asked |
| `blit.notify(text, level)`, `print(...)`, `blit.messages()` | levels `info`, `warn`, `error`; `:messages` shows the last ones |
| `blit.ui.float(text_or_lines, opts)` → id, `blit.ui.set(id, text)`, `blit.ui.close(id)` | a box; opts: `title`, `at` (`cursor`, `center`, `editor` with `row`/`col`, `top-right`, `bottom-right`), `width`, `height`, `close` (`esc`, `move`, `never`), `timeout`, `ink` |
| `blit.ui.select(items, opts, fn)`, `blit.ui.input(opts, fn)` | the finder box as a picker (fuzzy, as Cmd+P) or a line to type; opts: `prompt`, `format`, `default` |
| `blit.ui.status(text)` | text on the right of the status bar (of Vim's bottom line, with the bar off) |
| `blit.ns(name)`, `blit.mark(buf, ns, line, col1, col2, opts)`, `blit.clear_marks(buf, ns)` | marks over the text; opts: `kind` (`match`, `select`, `error`, `warning`, `info`, `hint`), `note` (text after the end of the line; after a line longer than the split is wide, moved back to a cell after its text and cut at the edge, never drawn over it), `note_ink`, `sign` (a character in the gutter beside the line; a click on it is `SignClick`) and `sign_ink` |
| `blit.panel.add(id, spec)` and the rest of `blit.panel` | a view of a plugin's own: a tab of the side panel or a tool window of the right strip; see [Panels, buttons and the menu](#panels-buttons-and-the-menu) |
| `blit.toolbar.add(id, spec)`, `blit.toolbar.set(id, fields)`, `blit.toolbar.remove(id)` | a button on the toolbar (the studio frame's); spec: `icon`, `text`, `tip`, `ink`, `run`, `lit`, `enabled` |
| `blit.status.add(id, text_or_spec)`, `blit.status.set(id, text_or_fields)`, `blit.status.remove(id)` | an item of the status bar; spec: `text`, `ink`, `side` (`right`, the default, or `left`), `priority` (0 to 9: on the right, the lowest goes first when there is no room), `run` (a click) |
| `blit.menu.add(keys, label, fn_or_title)`, `blit.menu.group(keys, label)`, `blit.menu.remove(keys)` | a key of the command menu (\\ in Normal mode), after the menu's key; also `blit.menu.add(keys, { label =, run = fn or command = title or vim = keys })` |
| `blit.menu.context(where, id, spec)`, `blit.menu.context_remove(where, id)` | an item of a right-click menu (`editor` or `tree`); see [Menus, the gutter and the tree](#menus-the-gutter-and-the-tree) |
| `blit.doc.new(opts)` → buf, `blit.doc.show(buf, opts)`, `blit.doc.is_open(buf)` | a document of the plugin's: in a tab, a split, or the dock along the bottom; see [Documents, completion and hover](#documents-completion-and-hover) |
| `blit.complete.add(id, fn_or_spec)`, `blit.complete.remove(id)` | words to complete with, beside the server's (or the file's words) |
| `blit.hover.add(id, fn_or_spec)`, `blit.hover.remove(id)` | lines for the hover box (Cmd+I, `K`, the mouse resting on a word) |
| `blit.tree.decorate(path, spec)`, `blit.tree.clear()`, `blit.tree.root()`, `blit.tree.selected()`, `blit.tree.refresh()` | words beside a file in the tree; spec: `text`, `ink`, `name_ink`; nil takes it away |
| `blit.layout.save(name)`, `blit.layout.restore(name)`, `blit.layout.names()`, `blit.layout.delete(name)` | layouts by name, the working folder's (see [Splits](#splits)); true if done |
| `blit.pane.zoom(n)` → n, `blit.pane.get()` | the split with the keyboard's own text size, n points more than the window's (fewer below 0; 0: the window's size; no n: as it is); get gives `zoom`, `size` (points) and `cell` (`w`, `h`, in pixels); see [Splits](#splits) |
| `blit.layout.get()`, `blit.layout.set(spec)`, `blit.layout.equalize()` | what is on show: `panel` (`open`, `tab`, `width`), `right`, `dock`, `splits`; set takes `panel` (true, false or a tab: `files`, `git`, a plugin's panel), `width`, `right` (`outline`, `history`, `messages`, a plugin's panel, or false), `dock` |
| `blit.quickfix.get()`, `blit.quickfix.set(items, title)`, `blit.quickfix.go(n)` | the quickfix list (`]q`, `:cnext`): get gives `title`, `index` (the entry gone to last, from 1; 0 none) and `items`, each `{path, line, col, text}` (from 1); set makes the list from such items (a linter's output, a script's search); go goes to entry n |
| `blit.theme.name()`, `blit.theme.dark()`, `blit.theme.colors(name)`, `blit.theme.list()` | the theme in use, whether the system is dark, a theme's colours as `#rrggbb` (`background`, `foreground`, `accent`, `muted`, `error`, …, and `syntax` by capture) |
| `blit.theme.add(name, colours)`, `blit.theme.use(name, mode)` | a theme of one's own (the fields of `[themes.NAME]`; what it leaves out is blit-dark's), and the theme used (`mode` `dark` or `light`; none: both) |
| `blit.plugin.name()`, `blit.plugin.dir(name)`, `blit.plugin.list()` | the plugin calling (nil from init.lua), a plugin's folder, every plugin (`name`, `dir`, `loaded`, `by_path`) |
| `blit.plugin.reload(name)`, `blit.plugin.unload(name)`, `blit.plugin.load(name_or_folder)` | a plugin run again or taken out (no name: the one calling), or one loaded; see [Reloading a plugin](#reloading-a-plugin) |
| `blit.plugin.state(defaults)`, `blit.plugin.on_unload(fn)` | the calling plugin's table that is kept when it is run again; a function called before it is taken out |
| `blit.plug(spec)`, `blit.reload()`, `blit.inspect(v)`, `blit.split(s, sep)`, `blit.trim(s)`, `blit.g` | |
| `blit.calc(expr)` → number or nil, why; `blit.clipboard_history()` → texts | the calculator's answer (see [Numbers and the calculator](#numbers-and-the-calculator)); what was copied and yanked, newest first |

**Events**, by Neovim's names: `BufReadPost`, `BufNewFile`, `BufEnter`,
`BufLeave`, `BufWritePre`, `BufWritePost`, `BufDelete`, `FileType`,
`ModeChanged` (`match` is `"n:i"`), `InsertEnter`, `InsertLeave`,
`TextChanged`, `TextChangedI`, `CursorMoved`, `CursorMovedI`, `VimEnter`,
`VimLeavePre`, `FocusGained`, `FocusLost`, `DirChanged`, `User` (from
`blit.emit`, and blit's own `ShareJoined`, `ShareLeft` and `ShareEnded`
from a shared session, `data.name` being who joined or left, or why it
ended; see [Sharing a session](#sharing-a-session)), and blit's own `BuildStart` and `BuildDone` (a task of the
Build tab's; see [The folder's own tasks](#the-folders-own-tasks)),
`ColorScheme` (the theme in use changed; `match` is its name),
`PanelShow` and `PanelHide` (a plugin's panel; `match` is its id),
`PluginLoad` and `PluginUnload` (`match` is the plugin's name), and
`SignClick` (a click on a mark's sign; `match` is its namespace's name,
`data` is `{ line =, ns = }`). A
pattern is a glob on the file's name (`*.lua`), on its path if it has a
slash, on the language for `FileType`, on the name for `User` and on the
task's name for `BuildStart` and `BuildDone`, and on the name for the
rest of blit's own. `BufWritePre` runs before the file is written, so what it changes
is saved; the others run just after the input that caused them.

**Commands on the `:` line**: `:lua CODE`, `:lua =EXPR` and `:=EXPR`
(prints it), `:'<,'>lua` (runs those lines), `:luafile FILE`, `:source
FILE`, `:messages` (the scripts' messages, the editor's notices and Vim's
errors, E492 and the like); `:set name=value` (`:set tab_width=2`, `:set
noligatures`, `:set font.size?`, and Vim's `ts`, `sw`, `nu`); `:map`,
`:nmap`, `:inoremap`, `:nunmap` and the rest; `:command Name line`.

**Plugins** are folders in `~/.local/share/blit/plugins/` (beside the
grammars), each with `plugin/*.lua` to run and `lua/` to require from.
`blit.plug("owner/name")` (GitHub), `blit.plug("https://…")` or
`blit.plug({ "owner/name", rev = "v1.2" })` names one; `:PlugInstall`
clones the ones that are not there with git (in the background) and runs
them, `:PlugUpdate` pulls them all, `:PlugList` shows them. Each one's
commit is kept in `plugins.lock` beside init.lua (JSON, a line each: keep
it in git with init.lua): `:PlugInstall` writes it, and on another machine
fetches each plugin at the commit it has (a `rev` given wins), not
whatever its branch has by then; `:PlugUpdate` locks the commits it comes
to and says what changed (`a-plugin: 1c2d3e4 to 5f6a7b8`); `:PlugRestore`
puts every plugin back at the commit locked (after an update that broke
something, or a lock file changed in git). `:PlugLoad
NAME` loads one from that folder, and `:PlugLoad ~/Dev/my-plugin` one from
anywhere (a plugin being written, kept in its own repository). Plugins are
trusted as init.lua is: they can do anything Lua and blit can.

### Reloading a plugin

Everything a plugin makes is its own: mappings, commands, snippets,
handlers of events, timers, programs it started, boxes, its picker, marks
of its namespaces, settings it set, build systems, test runners and kinds
of project, its panels, buttons, status items and menu keys, its items of
the right-click menus, completion and hover sources, the tree's words it
put beside files, and its documents (they are shut). Running
it again takes all of that out first, so a plugin is reloaded while blit
runs, with nothing left over from the run before:

- saving one of a plugin's `.lua` files in blit runs that plugin again
  (and only it; init.lua's own files still run everything again);
- a plugin whose files changed elsewhere runs again when blit's window has
  focus again;
- `:PlugReload NAME` and `:PlugUnload NAME` do it by hand (with no name,
  they offer the plugins to choose from), and so do
  `blit.plugin.reload(name)` and `blit.plugin.unload(name)`.

Before it is taken out, `PluginUnload` fires and the plugin's own
`blit.plugin.on_unload` functions are called; its modules are forgotten
(`package.loaded`), so `require` runs their new text. A panel of its that
was on show is shown again, at the row that was chosen, if the new run
makes it again. What should outlive a reload (a cache, a count, where a
connection got to) goes in `blit.plugin.state()`:

```lua
local st = blit.plugin.state({ seen = {} })  -- the same table on every run
st.seen[#st.seen + 1] = os.time()
```

A reload asked for from inside the plugin's own Lua waits until that Lua
has finished.

### Panels, buttons and the menu

A plugin's view is a panel: a tab of the side panel (`side = "left"`, the
default) or a tool window of the right strip (`side = "right"`), each with
a button on the studio frame's strips. What it shows is rows. The panel's
`render` function gives them when the panel is shown and when
`blit.panel.refresh(id)` asks; `blit.panel.set(id, { rows = … })` gives
them at any time.

```lua
local servers = {}

blit.panel.add("servers", {
  title = "Servers", icon = "server", subtitle = "3 running",
  render = function()
    local rows = { { text = "Running", heading = true } }
    for _, s in ipairs(servers) do
      rows[#rows + 1] = { text = s.name, detail = s.region, icon = "server", icon_ink = "added", id = s.id }
    end
    return rows
  end,
  open = function(row) blit.notify("open " .. row.id) end,        -- Enter, a double click
  select = function(row, i) end,                                 -- the arrows moved to it
  menu = function(row)                                           -- m, a right click
    return { { "Reboot", function(r) reboot(r.id) end }, { label = "Destroy", run = function(r) destroy(r.id) end } }
  end,
  keys = { { "r", function(row) reboot(row.id) end, "reboot" },  -- the third: in the hint line
           { "<C-r>", function() blit.panel.refresh("servers") end } },
  actions = { { icon = "refresh", tip = "Refresh", run = function() blit.panel.refresh("servers") end } },
  empty = "No servers",
})

blit.toolbar.add("servers", { icon = "server", tip = "Servers", run = function() blit.panel.toggle("servers") end })
blit.status.add("servers", { text = "3 up", ink = "added", run = function() blit.panel.show("servers", { focus = true }) end })
blit.menu.group("S", "servers")
blit.menu.add("Ss", "show servers", function() blit.panel.show("servers", { focus = true }) end)
```

A row is text, or a table: `text`, `detail` (after it, quieter), `icon`
(below), `ink` and `detail_ink` and `icon_ink`, `indent` (levels),
`heading` (a row the arrows pass over: bold and muted unless `ink` says otherwise), `spans` (text in pieces of
their own ink: `{ {"main", "strong"}, {" 3 files", "muted"} }`), and any
fields of one's own; the functions are given the row as it was given and
its number. The panel's options: `title`, `icon`, `side`, `order` (among
the plugins' panels on that side), `subtitle` (the line over the rows),
`empty`, `badge` and `badge_ink` (on its button), `render`, `rows`, `open`,
`select`, `menu`, `keys` (a list as above, or `{ x = fn }`), `actions`
(buttons in its header), `hints` (`{ {"Enter", "open"}, … }`; none: the
keys' third fields), `on_show` and `on_hide`. `blit.panel.add` again with
the same id makes it again (the row chosen stays); `blit.panel.set(id,
fields)` changes what it is given; `blit.panel.show(id, { focus = true })`,
`hide`, `toggle` and `visible` show it; `select(id, n)` and `selected(id)`
are the row chosen; `badge(id, text, ink)`; `remove(id)`; `list()`. With
the keyboard in a panel the arrows, `j` and `k`, Home, End and the page
keys move, Enter opens, `m` is the menu, and Esc leaves it.

**Inks** are the theme's, by name: `muted`, `accent`, `error`, `warning`,
`info`, `hint`, `added`, `changed`, and for text `heading`, `strong`,
`removed`, `accent-strong`. **Icons**, by name: `folder`, `folder-open`,
`file`, `branch`, `warning`, `error`, `hammer`, `play`, `bug`, `bolt`,
`stop`, `terminal`, `plug`, `flask`, `chart`, `search`, `gear`, `list`,
`bell`, `close`, `plus`, `minus`, `more`, `refresh`, `chip`, `cube`, `gpu`,
`monitor`, `check`, `download`, `server`, `dot`, `book`, `wave`, `history`,
`inspect`, `keyboard`, `sidebar`; any other text is drawn as its first
letter.

### Menus, the gutter and the tree

```lua
-- The editor's right-click menu: blit's items (Cut, Copy, Paste, Go to the
-- definition, Find references, Rename), then the plugins'.
blit.menu.context("editor", "blame-line", {
  label = "Who wrote this line",
  when = function(c) return c.file ~= "" end,   -- offered only when true (or nil)
  run = function(c) blit.notify(c.file .. ":" .. c.line) end,
})
-- The file tree's: after New file, Rename and the rest.
blit.menu.context("tree", "size", {
  label = "Show its size", when = function(c) return not c.dir end,
  run = function(c) blit.notify(c.path) end,
})

-- A sign in the gutter beside a line, and what a click on it does.
local bm = blit.ns("bookmarks")
blit.mark(0, bm, 12, 1, 0, { sign = "\u{25CF}", sign_ink = "accent", note = "bookmark" })
blit.on("SignClick", { pattern = "bookmarks" }, function(e) blit.clear_marks(e.buf, bm) end)

-- Words beside a file in the tree (a path from the project's folder, or whole).
blit.tree.decorate("src/main.c", { text = "2 TODO", ink = "warning" })
```

What a menu item's functions are given: in the editor `buf`, `file`,
`line`, `col` and `selection` (the text chosen, if any: a right click in it
keeps it); in the tree `path`, `dir` and `root`. An item runs `run`, or
`command`, a command's title as the command search has it; `keys` is shown
on its right. The menu is moved through with the arrows (or `j` and `k`),
Enter or a click runs the item, and Esc shuts it.

A sign is the first character of `sign`, drawn in the gutter's first cell
(a breakpoint or a test's mark drawn there wins, and gets the click).

The **command menu**'s keys of a plugin go on top of blit's: a key blit
has is the plugin's while the plugin is there, and a key under a group
blit has joins that group. A key's function is called, a command's title
is run as the command search would, and `vim` keys are typed.

### Documents, completion and hover

```lua
-- A document of the plugin's: in front, for reading (the plugin still fills it).
local out = blit.doc.new({
  name = "Report", where = "bottom", filetype = "markdown",
  lines = { "# Report", "", "Nothing yet" },
  keys = { { "q", function() blit.close(out) end, "close" },     -- only in it
           { "r", function() refresh(out) end, "refresh" } },
})
blit.set_lines(out, 3, -1, { "Done" })

-- Completions: given back, or later to done (from a program's output).
blit.complete.add("emoji", { filetypes = { "markdown", "text" }, provide = function(c)
  if c.word:sub(1, 1) ~= "e" then return {} end
  return { { label = "emoji", detail = "\u{1F600}", insert = "\u{1F600}", kind = "text" } }
end })
blit.complete.add("tickets", function(c, done)
  blit.system({ "tickets", "--prefix", c.word }, {}, function(r) done(blit.split(r.stdout, "\n")) end)
end)

-- Hover: lines for the box, under the server's (and a problem's).
blit.hover.add("units", function(c)
  if c.word == "MHz" then return { "megahertz", { text = "10^6 Hz", ink = "muted" } } end
end)
```

`blit.doc.new`'s options: `name` (its tab's), `lines` or `text`,
`readonly` (true unless said: the user cannot change it, the plugin can),
`where` (`tab`, the default: in the split in front; `right` or `below`: a
split of its own; `bottom`: the dock along the bottom, with the
terminals), `filetype` (a language, for its colours), `focus` (false:
made behind), and `keys` (`{lhs, fn or keys, desc}`, mappings in Normal
mode only in it; `mode =` for others). It is a buffer like any other:
`blit.set_lines`, `blit.mark`, `blit.close` and `BufDelete` work on it.

A completion source is called whenever the list is (as one types in code,
or with Ctrl+Space) with `buf`, `file`, `filetype`, `line`, `col`, `word`
(typed so far) and `before` (the line up to the cursor), and its `done`.
An item is a string or a table: `label`, `detail`, `doc`, `insert` (what
goes in; a snippet with `snippet = true`), `filter`, and `kind` (the
protocol's names: `function`, `variable`, `keyword`, `snippet`, …). Its
items go after the server's, and before the file's words where there is no
server. A hover source is given `buf`, `file`, `filetype`, `line`, `col`,
`word` and `mouse`; a line is a string (`---` is a rule) or `{ text =,
ink = }`. Either kind of source takes `{ filetypes = {...}, provide = fn }`
in place of the function, for some languages only.

**When a script goes wrong** the editor carries on. An error is shown at
the bottom right with where it happened, and the traceback is in
`:messages`. A script that runs longer than `script.timeout_ms` (3 s) in
one go is stopped, and the message names the plugin it was ("stopped: the
plugin demo ran for longer than script.timeout_ms"). That holds for a
command it waits for too: `blit.system` without a callback, and Lua's own
`os.execute` and `io.popen`, which blit runs the same way (the command
stopped at that limit, an error saying so; `io.popen`'s handle has the
command's whole output, and one opened with `"w"` runs it when it is
closed, with what was written as its input). `io.read` reads nothing:
blit's own input is not a script's. A script that took
long enough to hold up typing (`diag.slow_ms`) is in "Show blit's own
state". A mapping that types itself is stopped 20 deep. Things
`init.lua` asks for that need the window (`blit.open`, `blit.cmd`) happen
once the window is there.

## Syntax highlighting

Files are coloured with [tree-sitter](https://tree-sitter.github.io) when a
grammar for their type is installed. blit ships no grammars; it fetches and
builds them itself. A grammar comes from its own repository on GitHub at a
fixed commit, is compiled with the system's C compiler, and is kept with its
highlight query under `~/.local/share/blit`:

```bash
blit --grammars                      # what blit knows where to get, and what is installed
blit --install-grammar cpp,python    # fetch and build these ("all" for every one)
```

or from the settings, where the editor does it in the background and colours
the file when the grammar arrives:

```lua
blit.opt.syntax.install = { "cpp", "python", "lua" }   -- have these installed
blit.opt.syntax.auto_install = true                    -- and the grammar of any file that is opened
```

Nothing is fetched unless one of these asks for it, or the command "Install
the grammar for this file's language" (in the command search, and first in
the list a click on the status bar's language opens). A file whose
language has no grammar installed says so there: `C++ (no colours)`. The
bottom line says when a grammar is in (the file is coloured then), or why
it could not be. It needs `curl`, `tar` and a C compiler (`cc`), which
macOS has once the command line tools are installed.

Built in are C, C++, HIP and Python, and what the files around them are
written in: CMake, Make, JSON, TOML, YAML, Markdown, shell scripts (Bash)
and Lua (init.lua); and hardware, shader, GPU and firmware languages. These
are the grammars blit knows where to get and the only file types it
recognises by itself:

| Language | Grammar | Files |
|---|---|---|
| C, C++ (HIP, Objective-C and C++ too) | `c`, `cpp` | `.c`, an Objective-C `.m` (below); `.cpp`, `.cc`, `.cxx`, `.h`, `.hpp`, `.hh`, `.hxx`, `.ipp`, `.inl`, `.hip`, `.mm` |
| Python | `python` | `.py`, `.pyi`, notebooks |
| CMake, Make, JSON, TOML, YAML, Markdown, Shell, Lua | `cmake`, `make`, `json`, `toml`, `yaml`, `markdown`, `bash`, `lua` | their usual endings and names |
| SystemVerilog | `systemverilog` | `.sv`, `.svh` |
| Verilog | SystemVerilog's | `.v`, `.vh` |
| Tcl (with XDC and SDC constraints) | `tcl` | `.tcl`, `.tk`, `.tm`, `.xdc`, `.sdc`, a `#!` line for `tclsh` |
| GLSL | `glsl` | `.glsl`, `.vert`, `.frag`, `.comp`, `.geom`, `.tesc`, `.tese`, `.mesh`, `.task`, `.rgen`, `.rint`, `.rahit`, `.rchit`, `.rmiss`, `.rcall`, `.vsh`, `.fsh` |
| HLSL | `hlsl` | `.hlsl`, `.hlsli`, `.fx`, `.fxh` |
| WGSL | `wgsl` | `.wgsl` |
| Slang | `slang` | `.slang` |
| Metal | C++'s | `.metal` |
| CUDA | `cuda` | `.cu`, `.cuh` |
| Assembly | `asm` | `.s`, `.S`, `.asm` |
| Linker script | `linkerscript` | `.ld`, `.lds` |
| Devicetree | `devicetree` | `.dts`, `.dtsi`, `.dtso`, `.overlay` |
| Kconfig | `kconfig` | `Kconfig`, `Kconfig.*`, and the configurations made with it: `sdkconfig`, `sdkconfig.*`, `defconfig`, `*_defconfig` |
| MATLAB | `matlab` | `.m` (a MATLAB one), `.mlx` and `.mlapp` (shown as their code, read only: see "MATLAB" under Building) |

A `.m` file is MATLAB's or Objective-C's, told apart by its first line:
Objective-C's starts with `//`, `/*`, a `#` directive or an `@` keyword,
or ends in a brace (`int main() {`); anything else (`% comment`,
`function y = f(x)`, `x = 1;`, an empty file) is MATLAB's. A file it gets
wrong takes its language from the status bar, as any file can.

Verilog and Metal use another language's grammar under their own names
(see `parser` below): installing either installs that grammar, and
neither gets a server of that language. Each is installed when asked for,
as any grammar is; until then the status bar says `(no colours)` beside
the language. A file of any other type, a `.rs` or a `.ts` say, opens as
plain text.

Any other language is added in init.lua: where its grammar comes from, and
which file endings are that language.

```lua
blit.opt.syntax.grammars.rust = {
  repo = "tree-sitter/tree-sitter-rust",   -- "owner/name" on GitHub
  rev = "v0.24.2",                         -- a commit or a tag
  extensions = { "rs" },                   -- files ending in .rs are Rust
}
-- Two more fields when a grammar needs them: path, the folder in the
-- repository that holds src/parser.c when it is not the top, and inherits,
-- the languages whose highlight queries come before its own.
blit.opt.syntax.grammars.c = { extensions = { "h" } }   -- .h files as C rather than C++
```

The name (`rust`) is the language's name everywhere in blit: a language
server's `languages` use it, and `blit --install-grammar rust` gets the
grammar. A grammar named like a built-in one changes only what it
lists. Endings from init.lua win over the built-in ones. Once init.lua
names a language, `extensions` alone is enough to have its files picked
out, even with no grammar: that is all a language server needs.

Four more fields say how a language is treated, whether its grammar is
its own or not:

```lua
blit.opt.syntax.grammars.ldc = {
  parser = "c",               -- C's grammar and colours, under this name
  extensions = { "ld" },
  name = "Linker script (C)", -- as the status bar and its list of languages show it
  comment = "/* %s */",       -- what gc wraps a line in ("#": a line comment)
}
blit.opt.syntax.grammars.kc = { filenames = { "Kconfig", "Kconfig.*", "*_defconfig" }, comment = "#" }
```

- `parser` makes the language an alias: its files are parsed and coloured
  with the named language's grammar (installing the alias installs that
  grammar), but they are this language to everything else. Language
  servers go by the language's name, so an alias gets no server of the
  language whose grammar it borrows: a linker script coloured as C does
  not start clangd. An alias with no `comment` of its own comments as
  that language does, and indents as it does.
- `filenames` are whole file names, with `*` for any run of characters
  and `?` for any one, for files that a name says more of than an ending.
  They are tried before endings.
- `name` is what the status bar and its list of languages call the
  language; without one it is the key with a capital (`Kc`).
- `comment` is what gc and `gcc` make a comment with: what starts a line
  comment (`"//"`, `"#"`), or both ends around `%s` as Vim's
  `commentstring` writes them (`"/* %s */"`).

`.m` and `.mm` files (Objective-C and Objective-C++) are C and C++ to
blit, so clangd takes them from the same compilation database.

Grammars put by hand into `~/.config/blit/parsers` (`LANGUAGE.so`) and
`~/.config/blit/queries` (`LANGUAGE/highlights.scm`), beside `init.lua`, or
into folders listed in `blit.opt.syntax.parser_dirs` and `query_dirs`, are
found too; for a language that is not built in, `extensions` in init.lua
still say which files it is for. The language is picked from the file name
(or a `#!` line for Python, shell and Lua scripts). `blit --info FILE` shows
what was found.

The colours come from each grammar's own `queries/highlights.scm`; for
HLSL and Slang, whose grammars keep none, from Neovim's (nvim-treesitter,
at a fixed commit too). Queries
may use `; inherits:` lines, the `#eq?`, `#any-of?`, `#match?`,
`#lua-match?`, `#contains?`, `#has-parent?` and `#has-ancestor?` tests and
their `not-` forms, and `#set! priority`. A pattern that uses a test blit
does not know is left out rather than guessed.

**A language inside another** is coloured with its own grammar, where it
is installed: a Markdown file's fenced code blocks by the language after
the fence (`` ```python ``); SQL in a string that starts as a statement
does (`SELECT ... FROM`, `INSERT INTO`, `UPDATE ... SET`, `DELETE FROM`,
`WITH ... AS (`, `CREATE TABLE`, ..., the first word in capitals or in
small letters, so that a sentence is not taken for one) in C, C++,
Python, Rust, Go, Java, JavaScript, TypeScript, Lua and the like; and in C++ a raw string with the language
named in a comment just before it, `/* glsl */ R"(...)"` or `// hlsl` on
the line above (`glsl`, `hlsl`, `wgsl`, `sql`, `metal`). Up to 64 strings
or blocks of up to 64 KB each are coloured in the part of the file
highlighted at a time; a grammar whose query is still being compiled
colours them at the next change.

**Brackets** the tree has (not those in a string or a comment) are
coloured by how deep they are, in the theme's `brackets` colours round and
round (three for the built-in themes), and the one that pairs with the
bracket at the cursor, or just before it, is marked as a match is. Both
come with the colours, from the same worker, for any language with a
grammar.

```lua
blit.opt.syntax.bracket_colors = false                   -- brackets as punctuation (on)
blit.opt.themes["rose-pine"].brackets = { "#f6c177", "#c4a7e7", "#9ccfd8" }   -- up to six
```

**Expand the selection** (Ctrl+Shift+Cmd+Right; elsewhere Alt+Shift+=) selects the smallest thing
the tree has around the selection or the cursor (a name, then the
expression it is in, the statement, the block, the function...), larger at
each press; in brackets, what is between them comes before the brackets
with it. **Shrink the selection** (Ctrl+Shift+Cmd+Left; elsewhere Alt+Shift+-) goes back the way it
came. With Vim's modes on it is Visual mode. Without a grammar it is the
word, then its line, then the whole text.

**Breadcrumbs** under each split's tabs say where the cursor is: the
file's folders (from the project's) and its name, then the definitions it
is in, outermost first (`src › render.cpp › blit › Renderer › draw()`).
Too long for the split, the first folders give way to `…`. A click on a
folder or the name opens Go to file in that folder; one on a definition
opens the file's outline with it chosen. **Sticky scroll** pins, over the
top of the view, the lines that open the scopes the top of the view is in
(a namespace, a class, a function, a loop: any block the tree has), five
at most, with their line numbers; a click on one goes to it. The
definitions are the tree's (any node whose type says it is a function, a
method, a class, a struct, a namespace and so on, and that has a body),
so both work for any language with a grammar, without a language server.

**Enter indents** without modes as Insert mode's does (see [Modal
editing](#modal-editing)): the new line starts as far in as the one it
leaves (at the text after the cursor, the blanks before that left out), in
a language whose blocks are known a level further after a line that opens
one, and a level out after Python's `return` and its kin. A closer typed at
the start of a line (`}`, `end`, `else`...) takes it a level out, when the
sign or blank after it, or Enter, is typed. A line left holding only blanks
is left empty. Enter is one step to undo, and so is a closer with its move;
with more carets than one, each indents its own line.

**Brackets and quotes close themselves**: `(`, `[`, `{`, `"`, `'` and a
backtick typed put their closer after the cursor, when what follows is
nothing, a space or another closer (a quote not just after a letter, and
none in a string or a comment). Typing the closer steps over the one put
in, Backspace right after the opener takes both, and Enter between two
brackets opens an indented line between them. With text selected, the
two go round it. `blit.opt.editor.close_pairs = false` turns it off.

**More carets than one.** Cmd+D selects the word at the cursor; again, it
adds the next place that text is (past the end, round from the top) as a
caret of its own, selected, and goes there; Cmd+Shift+L adds every place
at once. A word Cmd+D took from the cursor is looked for as a whole word
(`foo` does not stop in `food`); text you selected yourself, anywhere.
Cmd+Option+Shift+D skips the match the last caret has for the next one, and
Cmd+U takes back the caret added last. Option+Shift+I puts a caret at the
end of each line selected, and "Select each match of a pattern…" and
"Split the selection by a pattern…" in the command search select each match of a pattern (Vim's kind, as `:s` takes) in what is
selected, or what lies between them. "Line the carets up" puts blanks
before each line's first caret until all are in one column. Ctrl+Shift+Up and Down (Ctrl+Alt+K and J away from a Mac) add a caret on the line above or below,
Option+click adds one where you click (on one, it goes), and Option+drag
makes a column of them, a caret on each line between, selecting the
columns between. Then typing, Backspace, Delete, Enter, Tab and the
moves happen at every caret, and one undo takes back all of it (and
leaves one caret). Carets that meet become one. Copying gives what each
has selected, a line each; pasting as many lines as there are carets
puts a line at each, and anything else all of it at each. Esc (or a plain
click) leaves only the caret you were at. The others are thin bars in the
cursor's colour, and the status bar says how many there are. Brackets
are not closed for you while there are several. With Vim's modes on, each
caret takes the command: `dw`, `A;`, `ciw`, a count, `.`, typing in Insert
mode; the matches Cmd+D adds are Visual mode's, so `c` changes them all.
What is not about a place runs once, at the caret you were at: the `:`
line, a search, `u` and Ctrl+R (after which one caret is left), macros.
Neovim's own keys for carets work too (see [Multiple cursors](#multiple-cursors)).

**Snippets.** A language server's completion that is a snippet goes in
with its tab stops: the first placeholder selected, so that typing takes
its place; Tab goes on to the next, Shift+Tab back. A stop in more than
one place shows its placeholder in each (`${2:rst_n}` and a later `$2` both
read `rst_n`) and has a caret at each, so what is typed goes in at all of
them; a stop with choices offers them. The stops still to come are marked. The
last stop (where the snippet says the cursor ends), Esc, an undo, or Tab
with the cursor gone from the snippet ends it. With Vim's modes on the
stops are filled in from Insert mode. Snippets of your own are made in
`init.lua`, each with the word that puts it in when Tab is pressed after
it, and the languages it is for:

```lua
blit.snippet("fn", "int ${1:name}(${2:void})\n{\n\t$0\n}", {lang = "cpp", desc = "a function"})
blit.snippet("todo", "// TODO($TM_FILENAME_BASE): $0")
blit.snippet("wrap", "(${TM_SELECTED_TEXT})$0")
```

The body is in the servers' form: `$1`, `${1:default}` (with stops inside
it), `${1|one,two|}`, `$0`; variables (`$TM_FILENAME`, `$TM_SELECTED_TEXT`,
`$TM_CURRENT_LINE`, `$CLIPBOARD`, `$CURRENT_YEAR` and the rest of the
date, `${NAME:default}` where one has no value); `\$` and `\}` for the
characters themselves. A tab in it is one level of the file's indentation,
and its lines after the first start as far in as the line it goes into.
"Insert a snippet…" lists those for the file in front; one chosen over a
selection has it as `TM_SELECTED_TEXT`. A trigger inside a longer word
does nothing.

**Marks along the scroll bar**, down the right edge of a file longer than
its view, show where in the whole file the cursor is, and the problems,
breakpoints, matches of Find in this file and lines changed since the last
commit: each a thin bar at its place, the one that matters most where
several meet (the cursor, an error, a breakpoint, a warning, a match, a
change).

**Folding** hides a block's lines under its first line: Cmd+Option+[
folds the block that starts on the cursor's line, or else the innermost
the cursor is in (Vim's `zc`), and Cmd+Option+] unfolds it (`zo`; `za`
switches). "Fold every block" and "Unfold every block" in the command
search (`zM`, `zR`) do the whole file. The blocks are the tree's: anything
in brackets over three lines or more (the closing line stays), an
indented block, a comment of several lines, a `#if`; a file with no
grammar folds by indentation. A folded line has `›` beside its number and
`⋯ 12 lines` after its text; a click on either unfolds it. Up and Down
(and `j` and `k`) go past folded lines as one; a search, a jump or an edit
that takes the cursor into them opens them. Typing on a folded line keeps
it folded; an edit across a fold's edges opens it. Folds are the file's,
the same in every split that shows it.

```lua
blit.opt.editor.breadcrumbs = false    -- no breadcrumbs (on)
blit.opt.editor.sticky_scroll = false  -- nothing pinned (on)
```

`blit --info` prints which `init.lua`, theme and font were picked, the
cell size, which characters the font can join, and where the italic and bold
faces come from. A setting that is wrong is reported with the line of
`init.lua` it is on, and the default is used.

## Side panel

Cmd+B opens a panel down the left side of the window (pictured under
[Looks](#looks), with its menu open). Its tools are the buttons of the
left strip (see [The window](#the-window)); in the plain frame a row of
tabs runs along its top instead, and when their names do not all fit, the
others shrink to their icons and the active one keeps its name, always in
view; the mouse over an icon shows its name under it. Ctrl+Tab and
Ctrl+Shift+Tab go to the next and the previous tab. Every list in it moves
with Up and Down, `j` and `k`, Home and End (`gg` and `G`), and the row
picked stays lit, more quietly, while the panel does not have the keyboard.
Drag the panel's edge to change its width.

**Files** is a tree of the working directory. Folders come first, each kind
of file has its icon, and the file in front is picked out. Click a file to
open it in a tab (or go to the tab it already has); click a folder to open
or close it. A right click offers New file, New folder, Rename, Move to
Trash, Make it the project folder, Go to the parent folder, Choose a
folder…, Refresh, Extract to… and Reveal in the file manager (the Finder on
macOS; elsewhere the file manager's own way of showing a file in its
folder, else the folder opened), each with its key. "Reveal in the file
manager" (`\ fr`) in the command search does it for the file in front.
A new name is typed right in the tree: Enter keeps it, Esc gives up.

The working directory starts as the project the open file belongs to: the
nearest folder above it under version control, else the nearest one with a
build file (`CMakeLists.txt`, `meson.build`, `Makefile`, `configure.ac`,
`pyproject.toml` or `setup.py`), else the
file's own folder. The home folder is never picked this way. Click its
name at the top of the tree, or use the right-click menu, to choose another.
Deleting moves to the system's Trash (macOS and Linux), so it can be undone
from there. `.git` and `.DS_Store` are not shown.

An archive opens in the tree like a folder: zip and what is a zip by
another name (`.whl`, `.jar`, a CMSIS `.pack`), `.tar`, `.tar.gz` (`.tgz`)
and `.tar.zst`, here or on another machine, up to 512 MB. Enter on a file
in one takes it out to blit's cache and opens it there, read only (it is a
copy: what is typed in it would not reach the archive). Extract to… on the
right-click menu, or "Extract the archive chosen in Files to…", writes all
of it, or the folder or file of it chosen, to a folder you pick, a new one
by the archive's name beside it to begin with; a folder on another machine
is written by blit's agent there. Nothing in it that would land outside
that folder (`../`) is written. New, Rename, Trash and dragging leave what
is inside an archive alone.

The tree marks what changed: Git's letter at the right of each file it
has news of (`U` untracked, `A` added, `M` changed, `R` renamed, `D`
removed, `!` a conflict), how many errors (`2e`) or else warnings (`3w`)
the language servers and the last build report in it, and a dot on each
folder with any of those under it, in the colour of the worst. What
`.gitignore` leaves out is dimmed. The folders down to the file in front
open as it changes, and the tree scrolls to show it, without moving the
row picked (`panel.reveal = false` leaves the tree as it is). With the
tree in front, typing a name's first letters picks the next row that
starts so (either case); letters typed within a second of each other make
one name, and the same letter again goes on to the next row it starts.
While a name is being typed, `j`, `k` and `g` are letters of it.

Cmd+click (Ctrl+click off a Mac) chooses one row more, or one fewer;
Shift+click chooses the rows from the selected one to it. Esc lets them
go. Move to Trash and dragging act on all of them.

The tree keeps up with the disk by itself: what another program, a build or
git makes, removes or renames in the working folder shows at once (FSEvents
on a Mac, inotify on Linux), and an open file written elsewhere is read
again, with git's view, a moment later. A folder on another machine is
watched there by blit's agent (inotify, on Linux), the folders the tree
has open and the open files; where it cannot be (an agent on a Mac, or a
machine out of inotify's watches) they are looked at every few seconds,
`blit.opt.remote.poll` (5), and only what changed is read again. Cmd+R
reads the tree again by hand. What tools write to their caches
in the project's `.cache` folder (clangd's index, for minutes while it is
built) is left alone, unless that folder is open in the tree.
`blit.opt.panel.watch = false` turns it off.

A folder can also be edited as text. "Edit the folder as text" (the
command palette) opens a tab on the folder of the file in front (from a
folder's tab, the one above it; with no file, the working directory),
named for it with a `/`: its entries a line each, folders first and
ending in `/`, then files, hidden ones too. Edit it as any text, with
Vim's keys or not, and save it (Cmd+S) to have what the edit asks done:

- a line whose name is changed: that entry renamed (`docs/a.txt` moves
  it into `docs`, made if it is not there);
- a line deleted, or emptied: that entry moved to the Trash (deleted
  where there is none); a line moved, or deleted and put back, is left as
  it is;
- a new line: a new empty file, or a folder when it ends in `/`.

Each line is followed through the edits, undo included, so a rename is
the line that was that entry's, wherever it went. Before anything is
done, blit asks, with all of it listed; then it is done in order (what
goes to the Trash, the renames, what is made), stopping at the first that
fails, and the bottom line says how it went; the tab is read again from
the disk, saved. What cannot be done is said and nothing is done: a name
on two lines, a name that is not one in the folder (`..`, from `/`), two
lines made one, a file renamed to a folder or the other way round, a
name already there, or names that change places (rename one to a free
name first). Enter on a line in Vim's Normal mode (Cmd+Enter, Ctrl+Enter
off a Mac, either way) opens it: a file in its tab, a folder in this tab,
or a tab of its own while this one has changes not saved. A folder on
another machine (`ssh://`) is read and changed there by blit's agent.

Renaming a Python module there (a `.py` file, or a package's folder)
offers, once it is done, to update its imports in the project's other
`.py` files (the project: the nearest folder up with `pyproject.toml`,
`setup.py`, `setup.cfg` or `.git`; virtual environments, caches and
`build` passed over): the list says how many edits in which files, and
Enter makes them, saving the files (an open file with changes of its own
is changed but not saved). What follows: `import pkg.old` and its uses
(`pkg.old.f()`), `from pkg.old import f`, `from pkg import old` and the
uses of `old`, and `from .old import f` in the same package; comments and
strings are left as they are, and `import pkg.old as o` keeps `o`.

**Problems** lists what the language servers report, for every file they
report on (each open file, and with a server that offers it the whole
project's): each file with its icon and folder (one that is not open in
quieter ink), and under it its problems by line; click one to go to it.
While a build runs (see [Building](#building)) the problems its output
reports come in at the top, under a heading for the run: its name, how
many, and how it goes (`Build (debug) 3 · running…`, then `done`,
`stopped` or, in red, `failed (exit 2)`). Under it each file with its
icon and folder, and under that its errors (`E`) and warnings (`W`) by
line, the files in the order the run came to them. Each run whose tab is
open has its group, the runs in the order they came, a blank line between
them: a simulation's problems stay while a build runs beside it. A run's
group goes when its tab is closed; run again, its new problems take its
place. Enter or a click goes to one, in its file; the language servers'
follow under them all. A problem with
notes (a compiler's notes, the include chain and template instantiation
that led to it, a sanitizer's stacks) has a small triangle before it:
Right or a click on the triangle shows them under it, further in (each
with its file, where that is another, and line), and Left hides them
again, as folders open and shut in the Files tab. Up and Down go through
the notes on show too; Enter or a click on one goes to its place. **F8** and **Shift+F8** go to the next and the previous
problem from anywhere: the open runs', in the tab's order, across runs
and files, while there are any,
else the language servers', from the cursor on and across files (opening
the next one if it is not open); the tab picks the one gone to and the
bottom line says which of how many it is.

Icons come from the font when it is a [Nerd Font](https://www.nerdfonts.com);
with any other font blit draws a small set of its own.

```lua
blit.opt.panel.open = true   -- show it when blit starts
blit.opt.panel.width = 32    -- in characters
blit.opt.panel.reveal = true -- open the tree's folders down to the file in front
```

## Language servers

When a language server for a file's type is installed, blit starts it and
shows what it says. Every tab's file is open on its server, not just the
one in front, and several servers run at once: one for each language and
project, so a project of C++ and Python has clangd and pyright side by side.
A server whose last file has been closed stops half a minute later. When
none of the servers set up for a file's language is installed on its
machine, opening the file says so, once for the language: "No language
server for C++: clangd is not installed on this Mac (lsp.servers in
Settings)"; turning those servers off there says nothing more.

**The project's environment.** A project's servers, its debugger, its
notebook kernel, its terminals (and the tasks, runs and tests run in
them), the finding of its tests and the profiler's runs are started with
what the project's folder adds to a login shell there, asked once a folder (by your shell, `$SHELL -lc`, on
the machine the folder is on) and kept; a PATH it puts folders before or
after is those around blit's own. What it adds comes from
`.blit/env`, a shell snippet blit
sources there (`module load rocm`, `export CUDA_HOME=...`), direnv's
`.envrc` as direnv allows it (`direnv allow` is its own trust), and mise's
tools and variables as mise trusts its file. The project's folder is the
nearest one up with `.blit`, `.envrc`, `mise.toml`, `.tool-versions` or
`.git`. A server is looked for on that PATH first, so a clangd or a ruff
that direnv or mise puts there is the one used. A file waits for its
project's environment before its server starts, three seconds at most.
It is asked again when one of those files changes (an `.envrc` edited,
then allowed, a `mise.toml`, a `.env`): what starts next has the new one
once it has come, and meanwhile the one before.
A terminal's shell has its variables; a command a terminal runs (a task,
a run configuration, the tests) exports them on its line, after the login
shell's files, so a PATH they set is the one it runs with.
In `.blit/run.json`, `$NAME` and `${NAME}` in a configuration's program,
arguments (a list of them), folder and variables are the project's, then
blit's own (on another machine, the project's there; any other is left
as it is written, `$$` for a `$`).

**Show the language servers** (`\ xl`, or a click on the status bar's
server) lists every server running: its state (starting, what it says it
is doing, indexing, ready), its project folder and program, how many
files it has and how many errors it found, and where its log is; then the
servers that would not start or stopped. "Show a language server's log…"
opens any one's log. **Show the files the language servers could not
read** (`\ xf`) lists the files whose server gave up on them (a fatal
error: a header not found, too many errors), with why, and the errors each
server's log has (clangd's `E[...]` lines), the last thirty.

**Restart the language server** (in the command palette) stops every
server and starts the open files' servers again, trying once more any
that would not start, for a server that has lost its way, one just
installed, or a setting a server reads only when it starts. **Show the language server's log** opens what the front
file's server wrote to its error output and the messages it sent to be
logged, kept in blit's cache folder (`lsp/clangd.log`) and started afresh
each time the server starts.

A server that asks to hear of files changing on disk (pyright and
basedpyright for Python files and their settings, rust-analyzer for
`Cargo.toml`, and others) is told of each file its patterns match as it
is made, changed or taken away by another program: a git checkout, a
build, a script. blit hears of them through the folder watching the side
panel's file tree does, so only in the folder the tree is rooted at, on
this machine, with `panel.watch` on in Settings. On Linux that is the
folders the tree has read (a folder made in one is looked into as it is
made); on a Mac, every folder under it.

![clangd: a completion list, a problem underlined, inlay hints and colours from the server](media/lsp.png)

- **Problems** get a wavy underline in the colour of their kind (error,
  warning, information, hint). The line the cursor is on shows its first
  error in words at its end. That note is left out while you type (in
  Insert mode, and for a moment and a half after a key typed), since it
  would change with every key. When the note doesn't say everything (the
  line has several problems, only warnings, or a message longer than the
  room there), the line's problems are shown in full under it, except
  while typing or when another box is open. Resting the mouse on an
  underline, or Cmd+I with the cursor there, shows all of it.
- **clangd without a compile command.** When a C or C++ source clangd has
  isn't in the `compile_commands.json` clangd would find (beside it, in a
  folder above, in a build folder, or the one `.clangd` names), or there
  is none, blit says so once, since clangd then guesses the file's flags.
- **Every file's problems.** The Problems tab of the
  [side panel](#side-panel) lists every file's, and F8 / Shift+F8 go
  through them. What the server relates to a problem (its
  `relatedInformation`: clangd's notes, such as the candidate a call did
  not match or where a template was instantiated) shows under it there,
  as a build problem's notes do, and under its message in the hover. A
  light bulb in the line numbers marks a problem the server has a fix for.
- **Completions** appear while typing and narrow as more is typed; the
  letters that matched are picked out, and the selected item's type and
  documentation show beside the list (asked of the server as it is
  selected, from one that sends its list without them). An item that needs something added
  elsewhere, such as an import, adds it; where the server says where it
  is from (the module an auto-import takes it from), each row says so.
  Where no server completes the file (none for its language, none
  installed, `lsp.enabled = false`), the list is made of the words of
  the file, the nearest to the cursor first, then those of the other open
  files of its language with each file's name, and one's own snippets for
  the language (`blit.snippet`, see Snippets), which go in with their
  stops. In code it comes from the third letter of a word typed; in plain
  text and Markdown only on Ctrl+Space, since Return there ends a line.
  `blit.opt.editor.word_completion = false` leaves it out.
- **Hover**: rest the mouse on a name (or press Cmd+I) for its type and
  documentation, above the line or below it; one taller than the room
  on either side is cut short to the room there is, with "…" at its end.
  In Vim, `K` shows it, and a second `K` on the same place opens what it
  says in the Docs tab (as does "Show the hover in the Docs tab").
- **The Docs tab**: documentation in a tab of its own to the right, one
  for the window: a hover, and **man pages** ("Open a man page…": `printf`,
  `printf(3)` or `3 printf`), read on the machine the file in front is on
  (else the working folder's): mandoc's Markdown where mandoc is there
  (macOS's `man` is mandoc), else `man`'s text, else groff's of the page's
  file, as on a Linux box with no `man`. Its pages are Markdown made easy
  to read as text (a paragraph's lines joined, emphasis's marks left out,
  code as it is); a man page's text is put in mandoc's form, so a page
  reads the same on every machine: its title line, its sections as
  headings, paragraphs under them (an option and what it does apart), and
  SYNOPSIS, EXAMPLES and columns as they are set out. It is a read-only tab like any other, so
  `/`, Visual mode and its yank work there, and `gO` lists its headings
  (as it does in any Markdown file with no outline of a server's). Its
  pages are a history: Ctrl-O goes back a page and Ctrl-I forward, each
  page where it was left; `K` on `name(3)` opens that man page in it.
  With no server to answer (or nothing from it), `K` looks the word up by
  the file's language: C's and C++'s in the man pages' sections 3 then 2,
  a shell script's or a Makefile's in 1 then 8, Python's (its dotted name)
  with `pydoc` and the project's Python. **Search the documentation…**
  lists every man page there (the files in the folders man looks in) to
  choose from, after the DevDocs sets' and docsets' entries (below): with
  a C or C++ file in front, sections 3, 2 and 1 first; otherwise 1 and 8;
  names that do not start with a letter (`4ccconv(1)`) last.
- **Web pages in the Docs tab**: a documentation page's HTML is read into
  it (blit's HTML reader, on lexbor): the page's main part (its sidebar,
  navigation, header, footer and scripts left out), its headings, code
  blocks (in the page's language), lists, definitions and tables, its
  links made whole. **Open documentation at an address…** opens one (a
  `file://` page too), and a link followed elsewhere (in the Markdown
  preview, a PDF, a server's link, `gx` on an address) to a documentation
  host's page opens there: cppreference, docs.python.org, NumPy's,
  PyTorch's, ROCm's, Espressif's, Khronos's registry, man7.org, Read the
  Docs and others, and those `docs.hosts` names in Settings. Such a page
  is fetched with curl and kept in blit's cache, so it opens again with no
  network. Enter on a link in the Docs tab follows it there; Shift+Enter,
  and a link to any other site, opens the browser.
- **Python's library documentation**: `K` on a name of a package whose
  Sphinx documentation has an inventory (`objects.inv`: NumPy, SciPy,
  pandas, Matplotlib, PyTorch, and those `docs.sphinx` names as
  `"package=address"`) opens the name's page there (the inventory fetched
  once, then kept); in a notebook whose kernel is running, `K` documents
  the value the name has there (pydoc's, from the kernel); else pydoc's.
- **DevDocs**: **Download a DevDocs set…** lists DevDocs' sets (its
  `docs.json`) and downloads the one chosen into blit's cache (only then:
  nothing is fetched otherwise). From then on, with no network, its
  entries are in "Search the documentation", `K` in C and C++ finds a
  name (`std::vector`, `printf`) in its C and C++ sets before the man
  pages, and its pages, links and all, are read from it. `docs.devdocs`
  names another place to fetch from (a mirror).
- **Signature help** appears after `(` and follows the argument being typed.
- **Go to definition** with F12 or Cmd+click, and Ctrl+- to come back. A
  definition in another file opens that file.
- **Document links**: where the server marks a stretch of text as a link
  (an `#include`'s file, an address in a comment), Cmd+click on it (Ctrl+click
  off a Mac) or Vim's `gx` follows it, rather than going to a definition. A
  file opens in a tab, at the line its link names (`#L12`, `#L12,3`); an
  address goes to the system's opener. One the server fills in only when
  asked is asked for then. With no link of the server's there, Cmd+click
  goes to the definition as before, and `gx` takes the address or file
  name written under the cursor (a full stop or comma after it, or a
  bracket around it, left out; `www.` is taken as `https://www.`).
- **Peek at the definition** with Option+Shift+F12: the definition in a
  box under the cursor's line (above it, when there is more room there),
  a dozen lines or so across the split; the split under it is dimmed. The
  box is a split of its own: its own tab, cursor and scroll, the text
  editable as anywhere (the same file in both shows each edit in both).
  Esc (in Vim, from Normal mode) closes it and gives the keyboard back;
  so does a click in the split under it, or going to another split. A
  file only the box had open, with changes, goes to a tab of the split
  it was asked from, so that nothing typed is lost.
- **Find references** with Shift+F12 (Vim's `grr`): a list of every place
  the name is used, each with its file, line and text, as Search in files
  shows them. When they are of more than one kind they are grouped, each
  group under a heading with its count: **Writes** (the name assigned to,
  `x = `, `x += `, `++x`, or declared with a value), **Calls** (the name
  followed by `(`) and **Reads** (the rest); the kind is read from the
  line's text. Enter goes to one; afterwards F4 and Shift+F4 go to the next
  and the previous, until another list is made. While clangd knows only
  the open files (its index not built yet, or turned off: see below),
  the list's heading says so: `References (3, open files only)`.
- **Implementations, type definitions and declarations** with Cmd+F12,
  Cmd+Shift+F12 and "Go to the declaration" in the command search (Vim's
  `gy` and `gD`). One place is gone to; several are listed as references
  are. A server that has no declarations gives the definition.
- **The header or the source** with Option+F12: clangd's answer, which it
  knows from what includes what; otherwise a file of the same name beside
  this one, then in an `include`, `src`, `source`, `inc` or `lib` folder
  beside each of the four folders above it, then the one anywhere in the
  project whose path is most like this one's. (For a file on another
  machine, looked for there, on a thread: it opens when it is found.)
- **The file's outline** with Cmd+Option+O (Vim's `gO`): its classes,
  functions and the rest, nested, each with its kind, starting at the one
  the cursor is in. Typing narrows them, moving through them shows each,
  Enter goes there and Esc goes back. Without a server (or one that gives
  no outline) it is the definitions the syntax tree has.
- **Calls and types**: "Show the calls to this function", "Show the calls
  from this function", "Show the supertypes of this type" and "Show the
  subtypes of this type" (the server's call and type hierarchies) list
  them as a tree in the find box, the first level opened. **Right** on a
  row asks for its level (▸ not asked yet, ▾ open), **Left** closes an
  open one or goes to the row it is under, Enter goes to the row's place:
  for a call coming in, the line where it calls; otherwise where the
  function or type is. clangd gives both hierarchies (its calls going out
  from version 20).
- **A symbol in the project** with Cmd+Option+P: the server is asked again
  as the name is typed. A kind and a colon first narrow it to that kind:
  `fn:` (or `function:`, `method:`) functions and methods, `type:`
  (`class:`, `struct:`) types, `var:` (`field:`, `constant:`) variables,
  `macro:` macros, `ns:` (`module:`) namespaces and modules (`type: Widget`).
  **Option+D** (Alt+D elsewhere) leaves out symbols from outside the
  project folder (the standard library, dependencies) or brings them back;
  the footer says which.
- **The test, header or binding file** with "Go to the test, header or
  binding file…" (`\ c T`): the files that go with the one in front. For
  `foo.cpp`, its tests (`foo_test.cpp`, `foo_tests.cpp`, `test_foo.cpp`,
  `foo.test.cpp`, `foo_unittest.cpp`, `fooTest.cpp`; for `foo.py`,
  `test_foo.py` and `foo_test.py`) beside it, or in a `tests`, `test`,
  `unittests` or `testing` folder beside it or above it, as deep as it is
  (`src/net/foo.cpp`: `tests/net/test_foo.cpp`); from a test, the file it
  tests; its header or source; and its pybind11 or nanobind bindings (a C++
  file: the binding files that include its header; a Python module: the
  binding files that make a module of its name; a binding file: those
  Python modules). One is opened at once; several are listed, each with
  what it is.
- **pybind11 and nanobind.** The project's C++ files that bind C++ to
  Python are read (on a thread, again when a definition is asked for more
  than half a minute later) for what they give Python:
  `PYBIND11_MODULE(name, m)` and `NB_MODULE`, `m.def("foo", &cpp_foo)`,
  `py::class_<Widget>(m, "Widget")` (and `enum_`, `exception`) with its
  `.def("draw", &Widget::draw)`, `.def_static`, `.def_readwrite`,
  `.def_property`, nanobind's `.def_rw` and `.def_prop_ro`; then the C and
  C++ files for where the C++ named is defined. In a Python file, Go to
  definition on a bound name goes to that C++ when the server finds
  nothing (or there is no server); when the server finds only a stub
  (`.pyi`) or a library's file, its place and the C++ are listed together.
  The project's own Python is gone to as ever. From C++, "Find the Python
  name of this C++" (`\ c P`) lists where the function, class or member
  at the cursor is bound, and under what name in which module. These are
  read from the text, not compiled: a name bound through a macro, or a
  lambda (`m.def("f", [](int x) { ... })`, which has no C++ to go to but
  the binding's line), is found only as far as its text says.
- **The other uses** of the name under the cursor are marked in the file
  once the cursor has stopped on it for a moment (not while there is a
  selection, nor for a name used once).
- **Rename** with F2 (Vim's `grn`, for a desktop that keeps F2 for itself,
  as some Linux window managers do): the new name is typed in the box, then the box shows
  how many changes that makes in which files, and Enter makes them. A file
  open in a tab is changed there (one undo takes the whole change back)
  and saved, unless it had changes of its own (then it is changed but not
  saved, and the bottom line names it); any other is changed on disk, on
  another machine too. If a file open in a tab has been typed in since the
  changes were found, none is made.
  While clangd knows only the open files, the count of changes ends
  `(open files only)`, and a name declared or defined in a file that is
  not open, or in a header, is not renamed (the bottom line says where):
  open that file, or wait for the index.
- **Formatting** with Option+Shift+F: the whole file, or the lines of the
  selection (Vim's `gq` with a motion, `gqq` for a line, or `gq` on a
  Visual selection). One undo takes it back. With `lsp.format_on_save`
  the file is formatted before it is written. A language can have a
  program of its own that formats it instead, reading the file on its
  input and writing it formatted, `{file}` in its words standing for the
  file's path. It formats the whole file, on the file's machine, and
  `format.on_save` runs it before the file is written (as
  `lsp.format_on_save` also does):

  ```lua
  blit.opt.format.programs.python = { "ruff", "format", "--stdin-filename", "{file}", "-" }
  blit.opt.format.programs.cpp = { "clang-format", "--assume-filename={file}" }
  blit.opt.format.programs.systemverilog = { "verible-verilog-format", "-" }
  blit.opt.format.on_save = true
  ```

  Only what changed is replaced, so the cursor stays where it was.

  **Format the lines changed since the last commit** formats the file (by
  its program, else its server) and takes only what touches the lines that
  differ from the last commit (as the gutter marks them): a line the
  formatter changes for a line is taken where that line was changed, a run
  it makes longer or shorter whole where it touches one. A file with no
  committed version (new, or outside a repository) is all new, and is
  formatted whole. With `format.changed_lines`, formatting on save
  (`format.on_save`, `lsp.format_on_save`) does the same, so that a file
  never formatted is not reformatted all over by a one-line fix:

  ```lua
  blit.opt.format.changed_lines = true
  ```
- **Fixes and refactorings** (code actions) with Option+Enter: a menu of
  what the server offers at the cursor or for the selection, fixes for the
  problems there first. Choosing one makes its change or runs its command.
- **Inlay hints**, with `lsp.inlay_hints`: parameter names before
  arguments and deduced types after names, in the quiet ink, between the
  characters on every line on show but the cursor's.
- **Reference counts**, with `lsp.reference_counts`: after each function,
  method, class and struct on show (as the syntax tree finds them), how
  many references the server finds to it, muted ("3 references", the
  definition itself not counted). They are asked for once typing has
  paused for a moment, each as its definition comes into view, and again
  when the text changes or a file is saved. A click on one lists those
  references, as Find references does. None are shown while clangd knows
  only the open files (they would count those alone), and all come once
  its index is built.
- **Code lenses**, with `lsp.code_lenses`: what a server says about a
  stretch of the file (rust-analyzer's "Run" and "Debug" over a test, a
  count of implementations) after its line, muted, beside the reference
  count. They are asked for once typing has paused, and one the server
  fills in later is asked for as it comes into view. A click runs its
  command: by the server, where the server runs it; showing references
  (VS Code's `editor.action.showReferences`) as Find references does;
  slang-server's own client commands are carried out here: `slang.quickPick`
  shows its list, and the command it names is run with the item chosen;
  `slang.showLocation` goes to its place; `slang.showInHierarchy` goes to
  the hierarchical path's declaration (the path map, see Schematics). A
  code action naming one of those does the same. Any other command of
  VS Code's own is named, since blit has no such command. (clangd, pyright
  and ruff send none.)
- **Run a language server command…** lists the commands the file's servers
  run (their `executeCommand` list; a server beside the file's own is
  named), asks for the arguments as JSON (a list, or values with commas;
  nothing for none) and runs the one chosen. An answer that names places
  (Locations, as slang-server's `slang.getDriversWithLocation` gives) is a
  list to choose from (with the hierarchical name of each, where the answer
  gives one), one place gone to; any other answer is said.
- **A server asking to show a file** (`window/showDocument`, as
  slang-server's "Go to Instantiation" lens does): it is opened at the
  place it names; an address that is not a file is said.
- **The server's colours** (semantic tokens) over tree-sitter's, where they
  say more: a type, a parameter, a macro, a namespace, a member of an enum.
  A file that tree-sitter does not colour gets the server's alone. Lines
  the preprocessor leaves out (clangd's inactive code, under an `#if` not
  taken) are drawn as comments are, but for a HIP device branch's: clangd
  reads a HIP file as the host's compile sees it, so a branch of a
  conditional any of whose conditions, up to that branch, names
  `__HIP_DEVICE_COMPILE__` or `__CUDA_ARCH__` keeps its colours.

Hints and colours are asked for once the text has stood still a quarter
of a second, for what is on show.

```lua
blit.opt.lsp.format_on_save = true   -- the server formats a file before it is saved (off)
blit.opt.lsp.inlay_hints = true      -- parameter names and deduced types between the characters (off)
blit.opt.lsp.semantic_colors = false -- tree-sitter's colours alone (on)
blit.opt.lsp.highlight_uses = false  -- no marks on the other uses of the name under the cursor (on)
blit.opt.lsp.reference_counts = false -- no counts of references after the definitions (on)
blit.opt.lsp.code_lenses = false     -- no code lenses after their lines (on)
```

The server's colours use the theme's colour for what tree-sitter calls the
same thing (`type`, `variable.parameter`, `function.macro`, `module`,
`constant`, `property`, `function`, `function.method`, `attribute`,
`comment`), unless
the theme has one of its own for the kind, as `lsp.KIND`:

```lua
blit.opt.syntax.styles["lsp.parameter"] = "#d19a66 italic"
blit.opt.themes["rose-pine"].syntax["lsp.macro"] = "#c4a7e7"
```

The kinds are the protocol's: `namespace`, `type`, `class`, `enum`,
`interface`, `struct`, `concept`, `typeParameter`, `parameter`, `property`,
`enumMember`, `function`, `method`, `macro` and `decorator`.

blit knows how to start the servers for the languages it has built in, and
uses the first one for the file's language that it finds on `PATH` or in
`/opt/homebrew/bin`, `/usr/local/bin`, `~/.local/bin`, `~/.cargo/bin` or
`~/go/bin`. `blit --info FILE` says which. Nothing is downloaded or
installed.

| Language | Servers, the first one found is used |
|---|---|
| C, C++, HIP, CUDA (told it as `cuda-cpp`) | `clangd` |
| Python | `pyright`, `basedpyright`, `pylsp`; `ruff` beside |
| CMake | `neocmakelsp`, `cmake-language-server` |
| JSON | `vscode-json-language-server` |
| TOML | `taplo` |
| YAML | `yaml-language-server` |
| Markdown | `marksman` |
| Shell | `bash-language-server` |
| Lua | `lua-language-server` |
| SystemVerilog, Verilog | `slang-server`; `verible-verilog-ls` (verible) beside |
| VHDL | `vhdl_ls` (rust_hdl) |
| LaTeX, BibTeX | `texlab` |
| Typst | `tinymist` |
| GLSL | `glsl_analyzer`, `shader-language-server` |
| WGSL | `wgsl-analyzer`, `shader-language-server` |
| HLSL | `shader-language-server` |
| Slang | `slangd` |
| Devicetree | `dts-lsp` |
| MATLAB | `matlab-language-server` (MathWorks'), with the MATLAB blit finds |

Tcl, Metal, assembly, linker scripts and Kconfig have none.

**TOML and YAML against their schemas.** taplo is told to check
`pyproject.toml`, `Cargo.toml`, `ruff.toml` and `pixi.toml` against their
schemas from SchemaStore (and any other TOML file its catalog knows), and
yaml-language-server GitHub's workflows and actions, `.pre-commit-config.yaml`,
`.gitlab-ci.yml`, `.clang-format`, `.clangd`, conda's `environment.yml`
and rattler-build's `recipe.yaml`: a misspelt key or a value of the wrong
kind is a problem, completion offers the keys there can be, and hovering
over one says what it is for. The server fetches a schema the first time
and keeps it; offline, it checks only the syntax. Settings of your own
for the server (`lsp.servers.taplo.settings`) win.

**MATLAB's server** is MathWorks' own, which runs a MATLAB (R2021b or
later) for what it knows: the Code Analyzer's problems and fixes,
completion, hover, signatures, go to definition and references, rename,
formatting, the outline and folds. No package manager has it (npm's
package of that name is not MathWorks'): build it from [its
repository](https://github.com/mathworks/MATLAB-language-server) as its
README says (`npm install`, `npm run package`) and put a
`matlab-language-server` on the `PATH` that runs `node
/path/to/out/index.js "$@"`. blit gives it the MATLAB it finds as
`MATLAB.installPath`: the `matlab` on the `PATH`, else the newest
`/Applications/MATLAB_R*.app` on a Mac, `/usr/local/MATLAB/R*`,
`/opt/MATLAB/R*` or `~/MATLAB/R*` elsewhere. A MATLAB is heavy (about
1.5 GB, and a licence's seat), so a project has one server: its folder is
the nearest with a `buildfile.m`, a MATLAB Project's `.prj`, a
`startup.m`, a `.blit` or a `.git`, never a package's (`+pkg`), a
class's (`@Shape`) or a `private` folder; where nothing marks one, the
folder worked in. When a server stops (blit quits, the settings change),
the MATLAB it started goes too: a few seconds later, any still there are
ended. Settings of its own win, and its usage data stays off unless they
say otherwise:

```lua
blit.opt.lsp.servers["matlab-language-server"] = {
  settings = { MATLAB = { installPath = "/Applications/MATLAB_R2025b.app", indexWorkspace = true } },
}
```

**Servers beside the file's own.** A server can have `roles`: what it is
for beside the file's own server, of `"diagnostics"`, `"formatting"`,
`"actions"` and `"navigation"`. Ruff's are all three, and so are verible's. A file is open on
its own server (the first installed one with no roles) and on every
installed server with roles for its language as well, and the status bar
names them all (`basedpyright + ruff`):
- the problems are those of every server, each server's replacing only
  its own as it sends new ones (the Problems tab, the squiggles, the
  status bar's counts);
- formatting is done by a server beside it that is for `"formatting"` and
  can format (Ruff, verible), else by the file's own;
- Option+Enter lists the actions of the file's own server first, then
  those of each server beside it that is for `"actions"`, once all have
  answered. Each is filled in and run by the server that offered it, and
  each server is given only the problems it found;
- hover, definitions and the other places a name leads to, references,
  the uses of a name, the outline, the project's symbols, hierarchies and
  links are asked of the file's own server, or, where it cannot answer
  that question, of a server beside it for `"navigation"`;
- the rest (completion, signatures, rename, hints, lenses, colours) is
  the file's own server's.

Where no server without roles is installed, a server with roles is the
file's own and does everything it can: verible alone for SystemVerilog,
Ruff alone for Python. A file on another machine is open on its own server
alone. `roles = { "all" }` makes one a file's own server
wherever it is first, and `enabled = false` leaves it out:

```lua
blit.opt.lsp.servers.ruff = { enabled = false }   -- basedpyright alone
blit.opt.lsp.servers.mylint = {                   -- a linter of your own beside clangd
  command = { "mylint-ls" },
  languages = { "cpp" },
  roles = { "diagnostics" },
}
```

**SystemVerilog's structure.** In SystemVerilog and Verilog, the
outline, breadcrumbs and sticky lines know modules, interfaces, programs,
packages, classes, functions, tasks, `always`, `initial` and named
`begin : label` blocks, generate blocks and instances (by their instance
names). Blocks of words fold as braces do: `module`…`endmodule`,
`begin`…`end`, `case`…`endcase`, `fork`…`join`, `function`…`endfunction`
and the like. `%` on either word goes to the other, and with the cursor
in one, both words are marked as a bracket and its pair are. In Vim,
`aB` and `iB` take the block of such words around the cursor (`case`
to `endcase`, `begin` to `end`) where it is nearer in than the braces
around it: `iB` takes the lines inside whole when the words are on lines
of their own (a `begin : label`'s label stays with it), and a count the
block around that.

**Verilog file lists.** A project's file list (the one
`blit.opt.hdl.filelist` names, a path or a name in the working folder such
as `"lists/sim.f"`; else `files.f`, `rtl.f`, `sources.f`, `filelist.f`, or
any other `.f` in the working folder) is read
as simulators read one: sources, `+incdir+`, `-I`, `+define+`, `-D`, `-y`,
`-v`, `+libext+`, `--top`, nested `-f` (paths from the first list's
folder) and `-F` (from its own), `$VAR` and comments. verible is handed
what it says (a flat copy in blit's cache, as `--file_list_path`, since
verible's own lists have no `-f`), unless the list is `verible.filelist`,
which it reads itself. slang-server is given a flat copy too, a `.f` it
reads, with its `slang.setBuildFile` command once it is up (and again
when the list changes), so its macros, include folders and files are the
list's. In a list, `gf` on a word opens what it names
(`+incdir+rtl/inc` names its folder, `-F sub.f` the list). A file or
folder a list names that isn't there, a list that includes itself, and a
switch without its value are problems, under "File list" and the list's
name, found as the list is opened and each time it is saved. Another
machine's list (a working folder there, `ssh://host/...`) is read there,
with its design's sources, so that the hierarchy, the path map and the
schematic work on its design as they do here; its servers there are not
handed it (slang-server and verible find a list there themselves).
A project with simulation configurations (`.blit/sim.json`) has the
active configuration's lists as its file list instead (see
[SystemVerilog verification](#systemverilog-verification)).

**Checks of Verilog sources.** A `.sv` or `.v` file is checked as it is
opened and each time it is saved, its problems in the Problems tab (and
at their lines) under three headings:

- **Checks** and the file's name: blit's own, of its `always` blocks. A
  combinational block (`always @*`, `always @(*)`, `always @(a or b)`,
  `always_comb`) that leaves a variable unassigned on some path keeps its
  value there, a latch: said at the `if` with no `else` or the `case` with
  no `default` that lets it through, unless the variable was given a value
  before them. A blocking assignment (`=`) in a clocked block
  (`always_ff`, `always @(posedge clk)`) and a non-blocking one (`<=`) in a
  combinational block are said too; a variable the block declares itself
  is left alone. `blit.opt.hdl.checks = false` turns them off.
- **Instances' ports**: each instance of a module the design has, against
  that module's ports as they are now: a port the instance leaves out
  (one added to the module since, say), and one it connects that the
  module has not got. An instance connected by position is only checked
  for its count; one with `.*` for the ports it names. They are the
  whole design's, looked at again whenever one of its sources is saved.
- **Lint**: Verilator's `--lint-only -Wall` on the project's file list
  (`-f`, in the list's folder), else on the file, with the modules beside
  it found by `-y`; where Verilator is not installed, verible's
  `verible-verilog-lint` on the file. It runs on a worker; a file saved
  while it runs is linted once it ends. Each line is a problem with
  Verilator's code (`UNUSEDSIGNAL`) or verible's rule. The project's
  waiver files (`.vlt`, Verilator's configuration, in its folder or one
  below) are given to Verilator with the sources.
  **Waive the Verilator warning…** (`\ h u W`), on a warning picked in
  Problems or on its line, writes the waiver either in the source,
  `// verilator lint_off CODE` before the line and `lint_on` after it,
  indented as it is, or in the project's waiver file (a `.vlt` it has, else
  a new `verilator_waivers.vlt` at its root): `lint_off -rule CODE -file
  "*PATH" -lines N`. A build of your own takes that file when it is given
  to Verilator with the sources.
  `blit.opt.hdl.lint` is `"auto"` (the default: Verilator, else verible,
  else none, quietly), `"verilator"` or `"verible"` (said when it is not
  installed) or `"none"`.

**Instances.** **Insert an instance of a module…** (`\ h v I`) lists the
design's modules (the index the hierarchy is read from, with their ports)
and writes the one chosen at the cursor's line (on it, when it is blank,
indented as the line above; else after it): its parameters with their
defaults by name (`.W(4)`), its name `u_MODULE` (with a number where the
file has one already), and its ports by name, each connected to a signal
of its own name, lined up. **Connect the instance's ports to same-named
signals** (`\ h v C`), with the cursor in an instance, adds each port it
leaves out that the module around it has a signal of the same name for
(`.irq(irq)`), after its last connection, as that one is written (a line
each, or on its line). **Add the instance's missing ports** (`\ h v M`)
adds the others too, left open (`.irq()`): the fix for an Instances' ports
problem.

**VHDL.** `.vhd`, `.vhdl` and `.vho` files are VHDL: coloured by the
tree-sitter grammar (`blit --install-grammar vhdl`), `--` the comment for
`gc`, and given to `vhdl_ls` (rust_hdl) where it is installed. blit
writes `vhdl_ls` a configuration of its own (in its cache, as
`VHDL_LS_CONFIG`) unless the project has a `vhdl_ls.toml`: the
project's VHDL files as the `work` library and, where Vivado is
installed, its `unisim` library as a third party's, so `BUFG` and
`MMCME2_ADV` are found. A VHDL design is simulated through a simulation
configuration whose simulator is `ghdl` or `nvc` (see [SystemVerilog
verification](#systemverilog-verification)).

**Testbenches.** A module written with no ports (`module counter_tb;`,
parameters allowed) in a file that has an `initial` block is a
testbench: an open triangle in the gutter beside its `module` line runs
it when clicked, as **Run this testbench** (`\ h v b`) does for the one
the cursor is in. It is simulated in the Build tab's output terminal, in
the working folder, with the design's sources: the file list's (and its
include folders) where there is one, else the Verilog sources beside it
and in the project's `rtl/`, `src/` and `hdl/`. `blit.opt.hdl.simulator`
says by what: `"auto"` (the default: Icarus Verilog where it is
installed, else Verilator, else Vivado's xsim), `"icarus"` (`iverilog
-g2012 -s TB`, then `vvp`), `"verilator"` (`--binary`, its program run)
or `"xsim"` (`xvlog`, `xelab -debug typical`, then `xsim -tclbatch` with
a script of blit's that logs every signal into `build/TB.vcd`, runs it to
the end and quits). The run is a
simulation: what it says is read for problems, and the dump it writes
(`$dumpfile`, or xsim's VCD) opens in a wave tab as it ends (see [Waves](#waves)).

**Rerun on save.** **Rerun the simulation on each save** (`\ h u s`, again
to turn it off) does the last simulation run again (a testbench's, or a
task's that simulates) whenever a Verilog source is saved. Just before,
the run on show in its wave tab is kept to compare with (as **Waves:
keep this run to compare** keeps it), so as the new dump is read in the
same tab, with its view, cursor and markers, each signal that changed is
marked `differs`, its old value beside the new one at the cursor, and
`]c` and `[c` go to the differences. Each run is a whole run from the
start: there are no checkpoints to start from near the cursor.

**Fuzzing a design.** **Fuzz the design with coverage (Verilator)…**
(`\ h u z`) asks for a module with inputs (the one the cursor is in
first) and how many seconds, then writes a harness for it in the
project's state folder (`hdl/fuzz-MODULE`), builds it with Verilator
(`--coverage-line --assert --trace`) and runs it as a simulation task,
as RFUZZ fuzzes RTL. Each input is 32 clock cycles of bytes driving the
module's inputs (clocks toggled, a reset held for two cycles then let go,
as a written testbench does); an input that reaches a branch no other
did (an `if`'s, a `case` item's) is kept and mutated in turn: bits
flipped, bytes changed, and the design's own constants (`8'h42`, `255`)
put into an input at a cycle, which is how it gets past comparisons with
them. The Build tab says how far it has got each second. As it ends, the
coverage over time opens as a table plotted, the coverage of the inputs
kept shows in the sources' gutters, and when an assertion failed (or
`$error`, `$stop`), the inputs that failed it are kept (`crash-N.bin`)
and the shortest is run again: its message is said with its place, and
its waves open. Inputs of a type it cannot size (a struct) are left 0.

**Write a testbench for a module…** (`\ h v B`) lists the design's
modules that have ports and writes `MODULE_tb` for the one chosen, in the
project's `tb/` where it has one, else beside the module: its parameters
as localparams (given to the instance), its ports as signals with their
ranges as written, the instance by name, a clock input (`clk`, `clock`,
`*_clk`) toggled every 5 ns, a reset (`rst*`, `reset*`; low when its name
ends in `_n`) held for two clock edges then let go, its other inputs 0,
its waves to `build/MODULE_tb.vcd`, and a place for its checks before
`$finish`. It is added to the file list where there is one, and opened.

**Clocks and IP.** **Make a clock (MMCM)…** (`\ h v k`) asks for the
clock in and those wanted out, in MHz (`100 -> 25, 40`; up to seven out),
and works out a 7-series MMCM's settings for them within the -1 speed
grade's limits (the VCO 600 to 1200 MHz, the phase detector 10 to 450,
the multiplier 2 to 64 in eighths, the first output's divider in eighths,
the others' whole): those whose outputs come nearest, then with the
fastest VCO. It writes them as a module of their own, `clk_mmcm.v` beside
the file in front (an `MMCME2_BASE`, each output through a `BUFG`, and
`locked`), its first line saying what each output gives (and what was
asked where that differs), adds it to the file list, and puts an instance
of it at the cursor, its clock in the module's clock input and a wire for
each output named by its frequency (`clk_25mhz`). An FPGA project's
`build.tcl` reads IP made in Vivado's catalog and kept as sources
(`ip/NAME/NAME.xci`) with `read_ip`; **Regenerate the IP (.xci)** (`\ h v
G`) makes the IP's output products again: the `.xci` in front, else every
one under the working folder, read into an in-memory project for the part
it names (else `build.tcl`'s), upgraded where it is an older Vivado's,
generated and synthesized out of context, by `vivado -mode batch` in the
output terminal (`.blit/ip.tcl`, the script, is left for a look).

In init.lua a built-in server can be changed or switched off, and a server
for any other language described. That language is named in
`blit.opt.syntax.grammars` (see [Syntax highlighting](#syntax-highlighting)),
which also says which files are that language:

```lua
-- blit.opt.lsp.enabled = false   -- no language servers at all

blit.opt.lsp.servers.clangd = {   -- change a built-in server: only what is listed
  command = { "clangd", "--background-index=false", "--clang-tidy" },
  init_options = '{"fallbackFlags": ["-std=c++23"]}',
}
blit.opt.lsp.servers.marksman = { enabled = false }   -- never start this one

-- A language blit does not have built in: its files, then its server.
blit.opt.syntax.grammars.rust = { extensions = { "rs" } }   -- (add repo and rev for colours too)
blit.opt.lsp.servers["rust-analyzer"] = {
  command = { "rust-analyzer" },
  languages = { "rust" },
  roots = { "Cargo.toml", ".git" },
}
```

The server is told the language by that name, unless its `language_id`
says another (`typescriptreact`, `csharp`, ...): one name for every
language it takes, or a table of them by language, the rest keeping
theirs. Without one, blit's one translation is `bash` to `shellscript`.

```lua
blit.opt.lsp.servers.tsserver = {
  command = { "typescript-language-server", "--stdio" },
  languages = { "typescript", "tsx" },
  language_id = { tsx = "typescriptreact" },   -- or language_id = "typescript" for both
}
```

The project folder handed to the server is the nearest one above the file
that holds one of the server's `roots`; files in two projects get a server
each. clangd is started with its background index on, so that references,
rename and the reference counts reach files that are not open:
`--background-index -j=4`, at clangd's own low priority (the lowest on
Linux) and on four threads at most, whatever the machine; those four
threads are also the ones it answers the open files with. (clangd 15 and
later take `--background-index-priority=background` too, for the lowest
on macOS as well; blit leaves it out because clangd 14, Ubuntu 22.04's and
Debian 12's, stops at a flag it does not know.) While
it indexes, the status bar says how far it has got beside its name
(`clangd (indexing 31/72)`). It keeps the index in `.cache/clangd` in the
project's folder (a `.gitignore` entry for `.cache/` keeps it out of git),
so the next start reads it rather than building it again. A command of
your own replaces those flags; the example above turns the index off.
Until its first indexing has ended, and always with the index off (or in
a project with no compile database, which it cannot index), clangd knows
only the open files: references and rename say `open files only`, the
reference counts are not shown, and a name is not renamed when it is
declared or defined in a file that is not open, or in a header, whose
users clangd cannot see in the files that are not open: let the index
finish (or turn it on) to rename those.

The server's own output goes nowhere; `BLIT_LSP_LOG=/some/file blit ...`
keeps it for when a server misbehaves.

### C and C++ with clangd

A header has no command of its own in `compile_commands.json`; clangd
guesses one from a source near it, and a header used by more than one
program may be read with the wrong flags. "Choose the header's context…"
(`\Ch`) lists the translation units that include the header, nearest
first, and the one chosen is the one the header is read with: clangd is
told at once (`compilationDatabaseChanges` in
`workspace/didChangeConfiguration`) and at each start (its
`initializationOptions`), and blit keeps the choice for the project. "As
clangd chooses" at the top of the list goes back to clangd's guess.
"Compile this file" and "Show this file's compile command" use the same
context for a header.

Define sets are named lists of `-D` flags kept in `.blit/defines.json`
in the project's folder:

```json
{
  "sets": {
    "release": ["-DNDEBUG"],
    "feature-x": ["-DFEATURE_X=1", "-DLOG_LEVEL=2"]
  }
}
```

"Choose the preprocessor defines…" (`\Cd`) picks one (or none, the
build's own flags); its last entry makes the file with the example above
if there is none. clangd is started again with every command of its
compile database given the set's flags (a copy of the database in blit's
cache), so the code `#if` leaves out is dimmed as that set has it; with no
database, the flags become clangd's `fallbackFlags`. "Compile this file"
and "Show the struct's layout" use the set too.

"Add the missing #include" (`\Ca`) offers clangd's fixes that include a
header for the name at the cursor (one alone is made at once). "Remove the
unused #includes" (`\Cu`) deletes, as one undo step, each line clangd
marks as an include not used directly. "Refactor…" (`\cx`) lists the
server's refactorings at the cursor, by name, without its fixes. "Rename
the symbol, showing each edit…" (`\cv`) asks for the new name as Rename
does, then shows each edit as a hit in a results tab (each with the text
it becomes): `dd` drops one, and "Replace in the hits left" makes those
left.

"Expand the macro here" (`\Ce`) opens a box at the cursor with the macro
call at the cursor expanded a step at a time (each step one round of
replacement, from the definitions the preprocessor has at that line with
the file's own command), then the whole expansion as `-E` gives it.

"Show the struct's layout" (`\Cl`) lays out the struct, class or union
whose name is at the cursor (or whose body the cursor is in) with Clang's
`-fdump-record-layouts` and the file's own flags, and shows a table of
each field's offset, size and type, bases and nested members indented
under it, and a row for each hole of padding; the notice says the size,
alignment and the padding in all. It needs `clang` (or `clang++`) on the
PATH, or a database whose compiler is Clang.

"Show who includes this file" (`\Cw`) reads the project's `#include`
lines (from the files of the compile database, with each one's include
folders, on a background thread) and lists in a results tab the files that
include this one, directly and through others; the notice says how many
translation units a change to it rebuilds. "Show the file's include tree"
(`\Ct`) shows, in a read-only tab, the project headers the file includes,
indented by depth, a header met again marked `(above)` and the system's
headers quieter.

## Working on another machine

blit edits files on another machine over ssh, with the tree, the finder,
git and the language server all working there, and nothing to install on
it first:

```bash
./build/blit ssh://devbox/home/me/project      # a folder there: the working directory
./build/blit ssh://devbox/home/me/notes.txt    # or one file
```

The host is anything `ssh` itself takes (a name from `~/.ssh/config`, or
`user@host`), with a port after a colon if it is not ssh's own
(`ssh://devbox:2222/home/me`, given to ssh as `-p 2222`). With no `ssh`
on this machine (no `docker`, for a container), the status bar says so
where it would name the host. From the start screen, `r` (Connect to a
server…) opens the box that chooses a folder at `ssh://` (its field says
Server), which lists the
hosts `~/.ssh/config` names, each with ⇄ (not a folder's sign) (and the files it includes, `Include`): those
gone to lately first, each followed by the last three folders opened
there, then the rest by name; one it does not name is typed
(`ssh://me@devbox`) and offered as it is.
Going into a host (Enter or Tab) connects and lists
its home folder, and Enter on its first row ("this folder") works there. In that box, and
in the one that opens files, `ssh://` typed anywhere starts the path again
there, and `~` is the home folder on the other machine.

The first time it connects, blit copies its agent (a small static program,
about 2 MB) to `~/.cache/blit` on that machine and starts it; blit carries
one for Linux on x86_64, on 64-bit ARM, on 32-bit ARM (a Raspberry Pi's
32-bit system: armv7l, and armv8l) and on RISC-V (riscv64), and for the
machine blit itself runs on. After that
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
  file's permissions. A file changed there (a `git pull` in a terminal on
  that machine) is read again when blit's window comes back to the front,
  as a local one is; under unsaved changes it is left alone, as a local
  one is, and saving asks first. The agent there watches the working
  folder for what changes in it (see [Side panel](#side-panel)),
  so a file another program writes there is read again a moment later.
  "Save a copy on this machine…" saves the file in front, as it is on
  disk there, under a name here (`~/Downloads` to start with), and "Save
  a copy on another machine…" saves one from here (or from a third
  machine) there; the tab keeps its own file. The copy is made on a
  thread, the bottom line says when it is done, and a picture, a PDF or
  any other file goes as it is, up to 4 GB.
  Files dragged from the system's file manager onto a folder there in the
  tree are copied into it (a folder with all it holds), on a thread,
  said when done; dropped elsewhere they open, as ever. "Download from
  another machine…" (`\ R u`) copies the file or folder there chosen in the
  tree (or the file in front) into a folder here, `~/Downloads` to start
  with.
  The end of something blit ran there (a task or run configuration, the
  tests, a debug session, a notebook cell) is looked for too: a moment
  later (once for all that end meanwhile) the tree's open folders there
  are read again, the open files there are looked at (on a thread) and
  read again if the program wrote them, and git there is asked again. A save also
  looks first whether the file there changed since it was read, and asks
  if it has.
- **The tree** lists folders there; new, rename and delete work as they do
  here (delete moves to the freedesktop Trash of the user the agent runs
  as), on the tree's own thread: the tree shows them when they are done,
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
over: it says so in red, and a click connects again. A save made just
after the connection went waits for it to come back (ten seconds at most),
and goes then. One that could not be made when a file or folder there was
opened (from the command line, say): connected again, it opens then
(unless another file or folder has been opened since, which the status
bar then shows instead).

**Saved while the machine is away.** A save that cannot be made because
the connection is down (after the ten seconds above) is kept: the bottom
line says *box cannot be reached: notes.txt is saved there once it is back
(its changes stay here meanwhile)*, the status bar says *saved once box is
back*, and the tab keeps its changes. When the connection is back it is
saved then (*box is back: saving notes.txt*), looking first, as every save
there does, whether the file there changed since it was read: if it did,
blit asks (save over it, or compare) rather than writing over it.

**How far away it is.** While connected, blit asks the agent something
small every three seconds, and the time the answer took is after the
host's name on the status bar (`box 38 ms`), in the warning colour from
300 ms.

**Each machine's colour.** Each machine has a colour, made from its name
(the same each time and on every computer), which tints its tabs' icons
on the tab bar, a line along the foot of its tabs in the studio frame,
and its name on the status bar, so that a file on `prod` is not taken for
one on `dev`. `blit.opt.remote.hosts.NAME.color` gives one of your own
(`"#d04040"`, or `"none"`), and `blit.opt.remote.host_colors = false`
turns them off.

**Room on its disk.** As each connection is made, blit looks (on a
thread) at the disk under home, the working folder and `/tmp` there with
`df`, and at the user's quota with `quota` where there is one, and says
so when one has less than 1 GB free or is 95% full, or a quota is 90% used
or past it: *box: 820 MB left on /home (97% full)*. Said once a
connection.

**The agent outlives the connection.** What ssh runs is only a go-between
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

**Ports on that machine.** A board plugged into it is reached as one
here. Its serial ports are listed by "Open a serial port…", and a serial
tab on one is as one here is (see "The serial monitor"): the agent runs
there as the port's pump (`blit-agent --serial PORT SPEED`), which opens
it, finds it again by its serial number after a hang-up, lets go of it
for a flash there, and sets its lines and speed, each at its time there.
A TCP port there (a gdb server's, OpenOCD's telnet and RTT ports, a
server on the board's network) is reached from here with "Reach a port on
the project's machine…": `8000` listens at `localhost:8000` here (at a
port the system gives, said, when 8000 is taken here), `host:8000` is a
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

**The Ports tab.** "Show the ports" (`\ R o`) opens a tab of the ports
listening on the project's machine (with the program, where it can be
seen) and the ports reached from here, each way. Enter on a port reached
opens it in the browser when it serves HTTP, and on one listening there
reaches it; Delete stops reaching one; `a` reaches another. While a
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
on a Mac): Enter on one reaches it. Named ports are init.lua's:

```lua
blit.opt.remote.ports.jupyter = { host = "gpu", forward = "8888" }
blit.opt.remote.ports.web = { forward = "-R 9000:3000" }  -- no host: the project's machine
```

The machine's USB devices are listed
by `blit-agent --usb` (the probe picker's rows, and the port picker's); a
USB device there is not passed through to tools here, as usbip would:
the tools (flashing, a gdb server) run on the machine the board is on.

The agent ends:

- when nothing has been working and no blit has been attached for
  `blit.opt.remote.agent_idle` minutes (10). Working: a task while it
  runs, a profiling run, the kernel while it runs a cell, a terminal while
  a program is in front of its shell (a shell at its prompt is not
  working, and is closed then);
- when blit quits, at once if nothing is working there. If something is,
  quitting asks *2 jobs are running on box: keep them running, or end
  them?*: Keep Running leaves them to their end (the agent then ends as in
  the first case), End Them ends them (a terminal hung up on, and the
  program in front of its shell, whatever the shell), Cancel stays;
- on *Stop the agent on the server* (Command search), which asks first
  and ends everything the agent runs there, for every blit (the server of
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

**A host's own settings.** In init.lua, `blit.opt.remote.hosts.NAME`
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

Two more: `color` (above) and `forward_agent = true`, which has ssh
forward the ssh agent here (`ForwardAgent=yes`), so that git there pushes
and pulls over ssh, and signs, with the keys on this computer, which
never leave it. Only for machines you trust: whoever is root there can
use the forwarded agent while the connection lasts.

**Passwords asked there.** What blit starts on another machine (git,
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
keychain, as `remote.remember_passwords` keeps ssh's own: Tab in the box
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

**On a cluster's compute node.** `via` starts blit's agent itself under
other words there, so that everything blit does on that host happens on a
node of a job you hold (an `salloc`, or a job that sleeps):

```lua
blit.opt.remote.hosts["gpu-node"] = { via = { "srun", "--jobid=48211", "--overlap" } }
```

`ssh://gpu-node/...` then connects to the login node as `gpu-node` is
reached (a `Host gpu-node` in `~/.ssh/config` naming the login node), and
the agent runs where srun puts it, with the job's GPUs and its
`$SLURM_*` variables; the remote log says *the agent started under srun
--jobid=48211 --overlap*. A notebook's kernel can go there alone with
`blit.opt.python.kernel_wrap` (see [Notebooks](#notebooks)).

**Batch jobs.** "Submit the file as a Slurm job" runs `sbatch --parsable`
on the file in front (saved), in its folder, on its machine: the bottom
line says *Submitted batch job 48211*, and the job is a row of a Jobs
section in the Build tab (its id, its state as squeue writes it short,
`PD`, `R`, `CD`, and its name), with one word on the status bar while it
is in the queue (`48211 R`). blit asks `squeue --me --json` every few
seconds while one of its jobs is in the queue, and not at all after: once
the queue lets a job go, `scontrol show job` says how it ended (*Job
48211 (train): done*, or its state). Enter on a job's row opens its log
(scontrol's `StdOut=`), which is read again as it grows; Delete cancels
it with `scancel`, after asking. An array's tasks are one row,
`48211_%a`, counted by state (`2 R 8 PD`). An `#SBATCH` line after the
script's first command, which sbatch takes no notice of, is said when the
file is submitted. Slurm 21 and later are read (their JSON changed in 23;
both forms are). For a GPU job whose kernel hangs, *Dump a batch job's GPU
waves* sends its steps SIGQUIT (`scancel --signal=QUIT`, after asking):
a program run with ROCm's rocr-debug-agent (`HSA_TOOLS_LIB` in the
script) writes every wave to its log, which then opens as a *GPU dump*,
its places problems; one without the agent ends.

**An interactive allocation.** "Slurm: An interactive allocation…" (`\ R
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
  asking; one that turns out wrong is taken out and asked for again.
  (A `ControlMaster` in `~/.ssh/config` makes connecting again quicker.)
- A Linux machine (x86-64 or ARM64) or a Mac of the same kind as this one.
  The Linux agents are built with GCC 16 in Docker by `src/agent/build.sh`
  and kept in `src/agent/bin/`; blit carries them inside itself (`#embed`).
  The Mac's own is built with blit.
- `/bin/sh`, `uname`, `head` and `mkdir` there, which every such machine has.

### Dev containers

A running container is another machine too: `docker://NAME/path` is a
file or a folder in it, reached through `docker exec` instead of ssh, with
blit's agent copied in the same way (into the container's `$HOME`, so the
first open in a new container takes a moment). A container on another
machine is `docker://NAME@HOST/path` (`docker://dev@me@box:2222/work`):
that machine's agent, over the connection blit has to it, runs `docker
exec` there, so nothing is asked twice (a second ssh login, a second
code); the remote log says *docker exec on box, by its agent*.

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

A board or a machine too small for blit's agent can be worked on by copying
instead. `.blit/sync.json` in the folder names the machine (`host`, as ssh
takes it, with `port` if not 22) and the folder there (`path`, which may
start with `~/`); "Edit the sync settings" (Space R Y) writes one to fill in.
Then each file saved is copied there with rsync over ssh (`"on_save":
false` stops that), and "Sync the folder to its machine (rsync)" (Space R y)
copies the whole folder, without what `exclude` names (rsync's patterns:
`build`, `*.o`, `/top-only`), deleting files there that are gone here only
with `"delete": true`. "Build on the synced machine" (Space R b) syncs, then
runs `build` there in the folder; its output's paths there are read as the
folder's here, so its problems open the files here. "Run on the synced
machine" (Space R x) syncs, then runs `run` there in a terminal. A copy that
fails says so once, not at each save. Both machines need rsync; blit is
not needed there. (Tested with real rsync, over a stand-in for ssh that
runs here.)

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
and is opened as `docker://NAME@HOST/workspace`.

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

### Sharing a session

Two blits can edit the same files at once: one shares its session (the
host), the other joins it (a guest). There is no account and no server in
between: the guest connects to the host's blit. The commands are under
`\RS` in the command menu (share / pair) and in the command search.

**Sharing.** "Share this session…" (`\RSs`) asks how it is reached:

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

**Joining.** "Join a shared session…" (`\RSj`) takes the join string
(one just copied is offered). `ssh://HOST/PORT#TOKEN` joins a host's
session that listens on HOST's loopback, through ssh from here. The host's
open files come over the connection as tabs of their own (`main.c · ada`),
not from the guest's disk; files the host opens later come too, and one it
closes is left read only, *(closed)*. Typing in a copy goes to the host,
which applies it and sends it on to everyone; saving a copy (Cmd+S) asks
the host to save its file, and says so when it has. Undo takes back your
own edits, not the others': it stops at an edit someone else made over
yours.

**How edits meet.** The host's file is the true one. Each edit is sent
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

**Seeing each other.** Each one's cursor and selection is drawn in the
others' views of the same file, with their name after the line their
cursor is on, in their own colour. "Follow someone in the session…"
(`\RSf`) makes your view go to the file they are in and keep their
scroll; typing, or choosing "Stop following" there, ends it.

**The terminal.** "Show the terminal to the session's guests, or stop"
(`\RSt`), with a terminal in front at the host, shows it to the guests as
a read-only tab (`Terminal · ada`): what it prints, sent again whenever it
changes. Nothing a guest types reaches it.

**Ending.** "Stop sharing, or leave the shared session" (`\RSx`): at the
host, every guest is told and nothing listens any more; at a guest, the
session is left. When a guest's connection goes for any reason (the host
stopped, quit, or the network went), its copies stay as they were, read
only, *(disconnected)*, and it is said why. `blit.opt.share.name` is the
name the others see you by (your user name unless set). The listener and
its token are described under [The network](#the-network); the Lua side
is `blit.share` (see [Scripts and plugins](#scripts-and-plugins)).

## Profiling

The side panel's **Profile** tab records a program with the system's
profiler and shows where its time went, where its memory came from, or
where its threads waited:

![a profile of the demo program: its flame graph and the functions by time](media/profile.png)

- **perf** on Linux, **xctrace** (Instruments' Time Profiler) on macOS.
  Nothing else is needed; on a Mac, xctrace comes with Xcode.
- A **Python program** (a `.py` file, or a run configuration's
  `"module"`) is recorded by Python's own profilers instead, run with the
  [project's Python](#the-projects-python): its time on the CPU by
  **Tachyon** (`python -m profiling.sampling run`, in Python 3.15 and
  later) where that Python has it, else by **py-spy** (`py-spy record
  --subprocesses`, so a `uv run` is followed into its Python; looked for
  on the PATH and in `~/.local/bin`; on Linux, x86-64 and ARM64, with
  `--native` too, so a C extension's frames are in the flame graph between
  the Python ones that call it and that it calls; `BLIT_PY_SPY_NATIVE=0`
  leaves them out); its memory by **memray** (`python -m
  memray run`, then `memray transform speedscope`: the allocations that
  make up its high-water mark), installed in that Python or on the PATH.
  Where neither can, its time is recorded by the standard library's
  **cProfile** (`python -m cProfile`), which every Python has: it times
  every call, so calls cost more than they do, and the profile's heading
  says so. Tachyon and py-spy are passed over on a Mac unless blit runs
  as root (they must read the program's memory), so there cProfile is
  what records; `BLIT_PY_PROFILER=py-spy`, `tachyon` or `cprofile` in
  blit's environment chooses one. The Profile tab says which will record
  (and has no Call stack row: the stacks are Python's). Where memray is
  not installed, Record says what to install. **Measure** offers only
  the program's time and its memory.
- **Program**: chosen in the box that opens files. An `ssh://host/path`
  program is recorded on that machine, with that machine's profiler (see
  [Working on another machine](#working-on-another-machine)).
- **Arguments** and **Working directory** (the program's folder unless
  set), then **Record**. **Stop** ends the recording early and keeps what
  was recorded. Where the folder has a build (its run configuration's
  `build`, else the Build tab's Build), Record runs it first, and records
  only if it went well.
- **Call stack**: frame pointers (the default) or DWARF, for perf and
  programs built without frame pointers.
- **Inline performance labels**: on or off.
- **Measure**: what the next recording is of, chosen in turn:
  - **Time on the CPU**: samples of what runs (the Time Profiler; perf).
  - **Memory first touched**: every page the program writes for the
    first time, by where it was written, in bytes: its new memory, as the
    system sees it (Instruments' Virtual Memory Trace, its "zero fill"
    faults; perf's page faults, a page each, with transparent huge pages
    off for the program run here). Neither needs Developer Mode on a Mac,
    as Instruments' Allocations would; and what is counted is memory
    used, not every allocation.
  - **Time waiting**: where the threads were blocked, and for how long.
    On a Mac, Instruments' System Call Trace: each system call by how
    long it took (a sleep, a read, a lock's wait). On Linux, perf's
    context switches, each by the time until its thread ran again (a
    thread only preempted is left out); this needs
    `kernel.perf_event_paranoid` at 1 or lower, and blit says so when it
    is not.
  - **Every allocation**: blit's own sampler put in front of the
    program's allocator (`DYLD_INSERT_LIBRARIES` on a Mac, `LD_PRELOAD`
    on Linux; a small library blit carries and writes out when it is
    wanted). It samples allocations by bytes, one about every 64 KB, a
    larger block always, each with its stack, and forgets a sampled block
    that is freed again; when the program ends (or Stop ends it) blit
    names the stacks with `atos` or `addr2line`, source lines and all
    (where that is not installed, each profile's heading says so, and its
    stacks have the names the sampler found alone), and opens two
    profiles: **Allocations**, every allocation by where it was
    made, in bytes, and **Held at the end**, those never freed: the leaks.
    `BLIT_ALLOC_RATE` in the program's environment sets another rate. On
    this machine only, and not for a program the system protects (one in
    `/usr/bin`, or signed to refuse it).

  - **GPU trace**, **GPU PC samples**, **GPU counters**: offered after
    those four for a program with HIP's code in it (its file has a
    `.hip_fatbin`), on its machine. Each runs one of ROCm's tools there:
    - **GPU trace**: `rocprofv3 --runtime-trace --kernel-trace
      --memory-copy-trace --marker-trace --output-format rocpd`. It opens
      as **GPU time**, the same as a rocpd database opened with "Open a
      profile…" (below).
    - **GPU PC samples**: rocprofv3's PC sampling, stochastic where the GPU
      can (an MI300, every 65,536 cycles: fewer lose samples there), else
      by host traps (an MI200), with the kernels traced beside them. Each
      sample counts once for the kernel it was in, at its source line (the
      kernel's own line where the code was inlined into it), so the source gets `●` labels as a CPU profile's
      does (with the code built with `-g`). Its tab is "GPU samples". A GPU
      that cannot be sampled (a Radeon RX 7900, say) gets rocprofv3's own
      words for why.
    - **GPU counters**: rocprof-compute's `profile` step, which runs the
      program once for each pass of counters and measures the roofline,
      then its `analyze` step into a database. The database opens as the
      [Compute tab](#the-compute-tab). rocprof-compute's errors are shown
      without their colours: "gfx1100 is currently NOT supported by the
      profile mode", for one.

    What they make is kept on the program's machine: in the `profiles/gpu`
    of [the folder blit keeps for the project](#where-blit-keeps-things) when the program runs on this one, else in the project's
    `.blit/profiles/gpu` there (or beside the working directory): the rocpd database, the CSV files, or the
    analysis database with the workload folder beside it, which
    [comparing runs](#the-compute-tab) uses. blit looks for the tools on
    the PATH and then in `/opt/rocm/bin`, and says which is missing, and on
    which machine, with an Install button where blit can install it there.
    rocprof-compute runs with blit's venv of its Python packages where
    blit made one, and with `ROCM_VER` set from ROCm's own version file
    where ROCm 10's layout keeps it (`/opt/rocm/core-10.1/.info`) and
    `/opt/rocm/.info` is missing. `blit.gpu.engines` in init.lua gives a
    machine's own commands, by the machine's name (`here` for this one):

    ```lua
    blit.gpu.engines.mi300 = {
      rocprof_compute = { "env", "ROCM_VER=10.1.0", "rocprof-compute" },
      analyze = { "/root/rcvenv/bin/python3", "/opt/rocm/bin/rocprof-compute" },
    }
    ```

    Each is the words a command starts with: `rocprofv3`, `rocprof_compute`,
    and `analyze` (rocprof-compute's analyze step, which may want a Python
    environment of its own; without one it is `rocprof_compute`'s).

  The command search has "Record a memory profile…" and "Record a
  profile… waiting" beside "Record a profile…". A memory or waiting
  profile is a profile like the others: a flame graph and the functions
  by their share, its tab named "Memory: …" or "Waiting: …", its summary
  in megabytes or seconds waited.

Each recording opens in a tab of its own:

- A **flame graph**: each function above what called it, as wide as its
  share of the time. Click a frame to zoom into it; Esc zooms back out.
  The line at the bottom names the frame under the mouse with its total
  and self time. A graph deeper than its rows starts scrolled past the
  trunk every sample goes through (`_start`, the runtime, `main` when it
  only calls one thing), so what it branches into and the hottest frames
  are in view; the line above the graph says how many levels are out of
  view, and the wheel over the graph scrolls it. A frame's name is short:
  no namespaces, classes or arguments (an operator keeps its class,
  `vector::operator[]`).
- The **functions**, by self time, with total time and source line. Up
  and Down choose one (its frames light up in the graph); Enter or a
  double click opens its source. A name is whole, without libc++'s
  `__1::` and `[abi:…]` or a container's default allocator; in a narrow
  tab the source column goes before the name is cut short.
- **Bottom-up**: `b` turns the graph over: the functions the time was
  spent in at the bottom, each as wide as its own time, with what called
  them above, out to the outermost caller. `b` again goes back.
- **Callers and callees**: `c` shows, in place of the list, the chosen
  function's callers and the functions it calls, each with the share it
  had there; Enter on one (or a double click) makes it the function
  chosen. `c` or Esc goes back to the list.
- **The timeline**, under the heading: a lane for each of the heaviest
  threads (six at most) across the time recorded, how much each ran in
  each stretch as a bar, a dot where it did not. Drag across it to choose
  a stretch: the graph and the list are then of that stretch alone (the
  heading says which); a click or Esc gives all of it back.
- **Comparing**: "Compare with a profile…" in a profile's tab chooses
  another of those made or opened as the earlier, and opens the two
  compared. The heading says what it came to in all ("0.72 s → 0.09 s
  (−87%)"). They are compared by time: the later's flame graph has each
  frame coloured by how much more or less time it took: red where it
  grew, blue where it shrank, the stronger the more, grey where it stayed
  about the same (a path the earlier had not counts as grown), so a
  program made 8x faster is blue all over. In place of the list, each
  function's own time before and after and the change, those that moved
  most first, with any the later no longer has. `s` compares by share
  instead (where the time went, whatever it came to: after a speedup,
  what was left takes a bigger share), and back. Profiles that count
  different things (time and bytes) are compared by share only.
- **Threads.** The Profile tab lists the threads of the profile shown
  (when it has more than one), the heaviest first, with each one's share:
  Enter on one shows its own flame graph and its own functions in the
  profile's tab (the heading says which, and its share); *All threads*
  shows them all together again. Thread names are the program's own
  (`pthread_setname_np`), or what the profiler calls them.
- **Other tools' profiles.** "Open a profile…" reads a file, here or on
  another machine, as whichever of these it is, and opens it as blit's own,
  so every view above works on it, Compare included:
  - a rocpd database (rocprofv3's, or rocprof-sys's): the GPU's time, each
    kernel dispatch weighing how long it ran, with a lane for each GPU
    queue, and each memory copy on a lane of copies. The heading names the
    GPU. rocprof-sys's CPU samples are read too: each sample's stack, without
    rocprof-sys's own frames and its signal handler, weighing its thread's
    time between samples, on a lane for the thread (a trace with no GPU
    work opens as CPU time). Another machine's is asked there by blit's
    agent. Comparing two runs shows which kernel got slower.
  - rocprofv3's PC samples (`…_pc_sampling_stochastic.csv` or
    `…_host_trap.csv`), the kernels' names read from the
    `…_kernel_trace.csv` beside them.
  - speedscope's JSON: each profile in it a thread, sampled or evented.
  - collapsed stacks (`outer;inner;leaf 12`, a line each), as perf's
    stackcollapse, py-spy and `heaptrack_print -F` write them; a frame
    written `name (file.py:12)` keeps its file and line.
  - perf script's text, and blit's own kept profiles.
  - Python's own: cProfile's pstats file (`.prof`, `.pstats`), as a call
    tree shared out among each function's callers by what each call of it
    took; line_profiler's `.lprof`, each line's time and how often it ran
    beside its label (`● 48% · 5000 hits`); and Scalene's JSON, its stacks
    with their Python and native time (an older Scalene's, its lines),
    its memory's peak in the note. The first two are read by a small
    helper run with the Python where the file is (its folder's venv, else
    `python3`): line_profiler need not be installed to read its file.
  - a recording as the profiler left it: `perf.data` (read with `perf
    script`) or an Instruments `.trace` folder (chosen whole; its Time
    Profiler, Virtual Memory or System Call table exported with `xctrace
    export`, and the frames xctrace left unnamed named with `atos`).
  - Valgrind's: massif's `massif.out.*` (where the heap's peak came from,
    with the heap over time as a memory lane under the timeline) and
    callgrind's `callgrind.out.*` (its call graph as stacks, weighed in
    instructions).
  - heaptrack's `heaptrack.*.gz` or `.zst`, through `heaptrack_print`: the
    peak heap by where it was allocated.
  - Tracy's: a `.tracy` capture (exported with `tracy-csvexport`) or that
    CSV, each zone on its thread's lane.

**Attaching.** "Attach the profiler to a running program…" lists your
processes and records the one chosen (`perf record -p`, `xctrace record
--attach`) until **Stop**; the profile opens as a recording does.

**Causal profiling.** "Profile with Coz: which lines would speed the
program up (causal profiling)…" (`\pC`, Linux) asks for the program and
its arguments (the Debug tab's, else the one the build made) and runs it
under [Coz](https://github.com/plasma-umass/coz) as a task, in the
program's folder. A sampling profile says where the time goes; a causal
profile says what making a line faster would do to the whole program, which
differs wherever threads wait for each other. Coz measures it by slowing
everything else down while a line runs, a different line and amount each
half second. The program says what progress is with Coz's `COZ_PROGRESS`
(from `coz.h`, a request done, a frame drawn) and is built with `-g`;
the longer it runs, the surer the result. As it ends, a report opens (the
project's state folder, `profile/causal-profile.md`), read as Coz's own
viewer reads it: the line to optimize first, every line by impact (the
largest normalized area under its speedup curve, as the viewer sorts them),
the best speedup measured and its samples, each linked to its place, then
each line's curve as a sparkline with its points ("50% → +33%": that line
made 50% faster, the progress point 33% faster). A line made faster that
slows the program (contention) shows its lowest point too. Few
measurements are shown, as the viewer's slider lowers to them, and said
so. "Open a Coz profile…" (`\pQ`) shows one made before
(`profile.coz` or `profile.jsonl`, either of Coz's formats, or several
runs' appended); "Open a profile…" passes a `.coz` file to it.

**Counting events.** "Count the Profile tab's program's events (perf
stat)" (Linux) runs the program under `perf stat` and opens its counters
(cycles, instructions, branch and cache misses, each with its rate) as a
table.

**Energy.** "Measure the Profile tab's program's energy (RAPL)" (`\pe`,
Linux) runs the program five times under `perf stat -a`. It reads every
energy counter the CPU's power PMU has: `energy-pkg` (the whole package),
`energy-cores`, `energy-ram`, `energy-gpu` and `energy-psys`. Then it
counts them again while the machine sits idle for as long as one run
took. RAPL measures the whole machine, so the idle reading is subtracted.
The page shows, for each domain, the joules per run and their spread, the
idle's share, the program's own share, and its mean power. When the same
program was measured before, it also shows the change since then, so a
change can be judged in joules as well as in time. Counting the whole
machine needs `kernel.perf_event_paranoid` at 0 or lower, or root; when
it isn't, the page says so. Virtual machines often expose the counters
but read them as 0. (The script's parsing was tested with perf 7.0's own
output; the counts themselves were not read on a real RAPL machine.)

**Where the pipeline's slots go.** "Show where the Profile tab's
program's pipeline slots go (top-down)" (`\pT`, Linux) runs the program
under `perf stat -M` with the CPU's top-down metrics, two levels of them:
on AMD's Zen, perf's `PipelineL1` and `PipelineL2` groups (frontend
bound, bad speculation, backend bound, retiring, then what each of those
comes to); on Intel's, `TopdownL1` and `TopdownL2`. It opens them as a
table, each with its share and a bar, the second level under the first,
and says which first-level one is largest. A CPU perf has neither for is
said to have none.

**OpenMP.** "Show the profile's OpenMP regions" (`\pO`) reads the CPU
profile in front for OpenMP: its parallel regions (the functions the
compiler outlines for each, GCC's `main._omp_fn.0` and Clang's
`.omp_outlined.`) and the OpenMP runtime (GCC's libgomp, LLVM's libomp,
Intel's libiomp5, known by the library each sample was in, so a runtime
without symbols is still found). It opens a report with a row for each
region: its time, the work done in its own code, the time spent waiting
in the runtime (spinning at a barrier or a lock, or the runtime's own
work), and its imbalance, (most − mean) / most of the threads' work, so
0% is an even share. Below that, each region's threads are drawn as bars
of work and waiting. A worker that waits at the barrier that ends a
region, after the region's function has returned, is counted to the
region it was last in. A CPU profile sees a thread only while it runs:
with `OMP_WAIT_POLICY=passive`, or once a thread's spin has run out and
it sleeps, its waiting is not counted. Kernels offloaded with `omp
target` run on the GPU, and the GPU's trace shows them (their names start
with `__omp_offloading_`).

**The CPU's layout, and where threads ran.** "Show the CPU topology"
(`\pU`) opens a tab that describes the machine's CPUs, read from Linux's
`/sys/devices/system/cpu`. The cores are grouped by the last-level cache
they share (on AMD's Ryzen and EPYC, each CCD's L3). Each core is listed
with its hardware threads (the CPU numbers the system gives them) and
its L2 and L1 caches, followed by the NUMA nodes. When the groups' caches
differ, as on a 9950X3D, where one CCD has 96 MB of L3 and the other 32
MB, the tab says so and gives the `taskset -c` CPU list that keeps a
program on the larger. With a CPU profile in front, the tab is about the
machine the profile was recorded on (another machine's, over its
connection), and adds where each of the profile's threads ran: its share
in each group and the CPUs it ran on most. blit's perf recordings keep
each sample's CPU (`--sample-cpu`); a `perf.data` recorded elsewhere
without it says so. On a Mac the tab lists the kinds of core (performance
and efficiency) and their caches from `sysctl`. macOS chooses where each
thread runs and has no CPU numbers to pin to.

**What each instruction cost.** perf records where in its function each
sample was (`symoff`), and xctrace where in its image; **I** in a
profile's tab (or "Show the profiled function's instructions by cost")
disassembles the function chosen in its list from its program
(`nm` finds it, `objdump -d -l` disassembles it, with its source lines)
and opens it with each instruction's share of the function's own time
before it. A program built since the recording disassembles as it is now,
so record again after building.

**A build's times.** "Read the build's times…" reads a build folder: every
Clang `-ftime-trace` JSON in it as one profile, each file compiled on a
lane of its own and what its compile spent its time on (parsing which
header, instantiating which template, which optimisation pass) as the
flame graph; and ninja's `.ninja_log` as another, its steps (compiles,
archives, links) on lanes as they ran at once.

**Sweeping parameters.** "Sweep a command over parameters…" runs a
command over a grid of values, for the work-group size or the problem
size that runs fastest: the grid and the command typed as
`BLOCK=64,128,256 N=1000..100000*10 : ./bench -n {N}` (each parameter a
name and its values, a range as `1..8` or `1..8+2` counting, `64..1024*2`
doubling; `{NAME}` in the command its value, and each also in the run's
environment as `$NAME`), then a [Lua pattern](https://www.lua.org/manual/5.4/manual.html#6.4.1)
for a number to read from each run's output (`GB/s: ([%d.]+)`, its last
line that has it; empty for the time alone). Each point runs in turn, in
the project's folder on its machine with the project's environment, and
a *Sweep* tab shows each as it ends: its values, its time, the number
read and how it exited, the fastest in the accent. At the end the table
is written as CSV in the project's `.blit/sweeps` (another machine's in
blit's cache) and opened as a table, where `p` plots a column against
the rows. "Stop the sweep" stops it after the run going.

**A sweep of FPGA builds.** When the runs are FPGA builds (Vivado,
nextpnr, yosys, Lattice: their utilization and timing in the run's
output, or in reports it wrote under the project's folder), the sweep
also shows their trade-offs. Each point's resources (LUTs, FFs, BRAM,
URAM, DSPs) and timing (the design's WNS, else the slowest clock's Fmax)
are read as the Results tab reads them, and the points no other beats on
every count, the Pareto front, are marked ★. A report (`pareto.md`)
lists the front first, each point linked to its own results, and its
table (`pareto.csv`) opens plotted as a scatter of the first resource
against timing, the front a series of its own. Only for a project on
this machine.

**Tuning a GPU kernel.** "Sweep a GPU kernel over parameters…" (`\dgK`)
is the same sweep with each run's kernels traced (`rocprofv3
--kernel-trace --output-format csv`, from the PATH or `$ROCM_PATH/bin`):
beside its time, each point has the kernel that took the most GPU time,
its dispatches and GPU milliseconds, its VGPRs, SGPRs, LDS and
work-group size, and the occupancy they allow (waves a SIMD, and what
limits them) on the project's architecture (`blit.opt.gpu.arch`, or the
first the build names). The CSV has them all as columns (`kernel`,
`dispatches`, `gpu_ms`, `vgprs`, `agprs`, `sgprs`, `lds`, `scratch`,
`workgroup`, `occupancy`). (Tested with a stand-in for rocprofv3 written
to its documented CSV columns.)

**Comparing two arrays.** "Compare two arrays…" (`\dgA`) checks a result
against a reference, a GPU's against the CPU's or a run's against one
saved: two files (NumPy's `.npy`; `.csv`, `.txt` or `.tsv` of numbers, a
header line skipped, rows by lines; raw `.f32`, `.f64` or `.bin`, float32
unless `dtype=f8`, `i4`, `u2`... is typed), then a tolerance:
`rtol=1e-5 atol=1e-8` (numpy's `allclose`, and its defaults: |A - B| ≤
atol + rtol · |B|, B being the reference), or `ulp=4` (within so many
units in the last place, for two float32 or two float64 arrays); NaN
equals NaN unless `nan=0`. The report opens in the Docs tab: how many
values differ and what share, how many are NaN in one alone, the largest
absolute and relative differences with their index in the array's shape
(`[1, 17]`) and both values, the most ULPs apart, the mean difference,
and the worst twenty. For two dimensions or more, |A - B| is written as a
`.npy` in blit's cache and opened as a picture, where the differences
are.

**Tracy.** "Capture with Tracy…" asks how many seconds, runs
`tracy-capture` against a program built with Tracy on this machine, and
opens the capture.

Each profile is **kept** in the `profiles` of [the folder blit keeps for the project](#where-blit-keeps-things)
being worked in (or the program's folder when none is), as
`program-date-time.blitprofile`. The Profile tab lists those it finds there
under the ones made since blit started, and Enter opens one again in its
tab, threads and source labels and all.

The profile shown also labels the code: a function that took time gets
`◆ 52% total, 48% self` after its definition, and a line that took more
than half a percent gets `● 52%`. Labels need debug information (build
with `-g`); without it the tab still shows the functions.

perf records user-space call stacks only (`--user-callchains`), which
works at the default `perf_event_paranoid` of 2 without root.

## Terminal

**Ctrl+\`** opens a terminal in a split along the bottom (the one the
[Build tab](#building)'s output uses), in the folder being worked in, with
the keyboard; its first line says "Ctrl+\` back to the file". Pressed there
again, it gives the keyboard back to the text and the split goes out of the
way, its programs still running; the next press brings it back as it was,
the same terminal in it. With the split on show and the keyboard in the
text, Ctrl+\` gives the terminal the keyboard. **Ctrl+Shift+\`** opens
another terminal there. Each is a tab like a file's: reorder it, close it,
or drag it into a split of its own.

- Closing a terminal whose program is still running asks first ("'npm run
  dev' is still running in this terminal. Close it?"), and so does quitting
  ("2 programs are still running in terminals."), counting the hidden ones.
  A shell at its prompt is closed without asking. What a shell on another
  machine runs cannot be seen from here, so only a build's command counts
  there.
- The shell is your login shell. When the folder is on another machine
  (`ssh://host/...`), the terminal runs there, through blit's agent, on
  the same connection as the files; it connects by itself if it has to.
  "New terminal on this machine" opens one here instead, in the folder on
  this machine opened last (or the home folder).
- Programs see an xterm (`TERM=xterm-256color`, 24-bit colour): full-screen
  programs (vim, htop, less) work, and the tab's size follows the split.
  `LANG` is set to UTF-8 when nothing sets it.
- Keys go to the program, Vim's keys included. The editor keeps its Cmd
  shortcuts (switching tabs, closing one), except: **Cmd+C** copies what is
  selected, **Cmd+V** pastes, **Cmd+K** clears the history. (On Linux:
  Ctrl+Shift+C and Ctrl+Shift+V.)
- **Cmd+F** (or Find in this file from the command search; on Linux Ctrl+F
  is the program's) finds in the lines the terminal keeps, its history and
  its screen, with the box that [finds in a file](#finding-files-and-text),
  its keys and its rules for case (with Vim's modes on too): the match
  nearest the bottom of the view is chosen first, the field says which of
  how many it is, Enter or Down chooses the next and Shift+Enter or Up the
  one before. Each match is lit, the one chosen as what is selected, and the
  view goes back through the history to show it. A line the tab's width
  wrapped is found whole. What is typed in the box is the box's, never the
  program's; Esc shuts it, and the view is the screen again. The lines are
  looked at as they are when a key is typed in the box: what the program
  writes meanwhile is found at the next key.
- **Open the terminal's lines as text** (in the command search) opens what
  the terminal in front (else one on show) keeps, as it is then, in a tab
  of its own named after it ("Terminal (lines)"): a tab for reading, where
  Vim's keys move, search (`/`) and yank (`y`) as in a file, and changes
  are refused as in any tab for reading. It does not follow what the
  terminal writes after.
- Drag to select; double-click a word, triple-click a line; middle or
  right click pastes.
- A program that asks for the mouse (htop, less with `--mouse`, vim with
  `mouse=a`, tmux) gets it: clicks, drags and the wheel, as xterm sends
  them (modes 1000, 1002 and 1003, told in SGR's form when it asks, 1006).
  With **Shift** held, the mouse is the terminal's own again: dragging
  selects.
- The wheel and **Shift+PageUp/PageDown** scroll back through the last
  10,000 lines. In a full-screen program the wheel is its arrow keys.
- Pictures: sixel (`img2sixel`, `chafa -f sixel`) and the kitty graphics
  protocol (`kitten icat`, `chafa -f kitty`, `timg -pk`): RGB, RGBA or PNG,
  compressed or not, sent within the escape codes (not as files). Each is
  drawn where the cursor was, a pixel to a pixel of the screen (or filling
  the cells it asks for), and goes up with the text into the history and
  off its top with its line; clearing the screen takes those on it away. A
  program can ask the size of a cell in pixels (`CSI 16 t`), and is told it
  with the tab's size.
- A line keeps being one line when the tab's width changes: what was
  wrapped is wrapped again at the new width (in the history too), and a
  narrower tab wraps long lines rather than cutting them. The row at the top
  of the tab stays there, unless the cursor's line would go below the tab.
- The tab is named after the program's title (or the shell's folder), and
  closes when the shell exits; if it exits with an error, the tab stays
  and says so.
- A file's `name:line` a program prints is opened with Cmd+click (see
  Building). One built elsewhere (in a container, on a build machine,
  `/build/src/main.cpp:12`) that is not there is opened by its place in
  the project: `paths.map` in Settings says which folder stands for which
  (`blit.opt.paths.map["/build/src"] = "src"`, a folder of the project or a
  whole path), and with `paths.auto` (on by default) a path that is not
  mapped is looked for in the project by its last folders
  (`src/main.cpp`), and the folder it was found in is mapped from then on.
  The same mapping serves `gf` and the [debugger](#debugging).

### The shell's environment

A terminal's shell starts with what your login shell sets, then, each
over those before:

- the [project's environment](#language-servers) (`.blit/env`, direnv's
  `.envrc`, mise's), `terminal.env_project`;
- the active CMake configuration's preset's `environment` (with its
  `inherits`, `$env{}`, `$penv{}` and `${sourceDir}`),
  `terminal.env_preset`;
- the project folder's `.env` (`NAME=value` lines, `export` before them,
  `#` comments, values in `'...'` as they are and in `"..."` with `\n`
  and `$NAME`), `terminal.env_file`;
- the [run configuration](#run-configurations) the Run button runs: its
  `env`, with its `envFile`, `terminal.env_run`.

Each is on, and `= false` in Settings leaves it out. Tasks and runs started
in a terminal have the project's environment and their own, as before.

### Copy mode

**Ctrl+\ Ctrl+N** (as in Neovim's terminal), or "Copy mode in the
terminal" in the command search (`\tc`), stops the terminal's view where
it is and puts a cursor on its lines, history and screen, which Vim's
keys move; what the program writes meanwhile comes in below, the view
staying put. The bottom row says `COPY` and where the cursor is (line of
lines).

- `h` `j` `k` `l`, `w` `b` `e` `W` `B` `E` `ge`, `0` `^` `$`, `gg` `G`,
  `H` `M` `L`, Ctrl+U/D/B/F/Y/E, with counts; the arrows, PageUp/PageDown,
  Home and End.
- `v` and `V` select (by characters, by lines; `o` goes to the other
  end), `y` copies the selection, `yy` or `Y` copies lines (`3yy`); the
  clipboard has it, and copy mode stays.
- `/` and `?` search down and up (with smartcase), `n` and `N` again.
- `q`, Esc, Ctrl+C, `i` or `a` go back to the program, the view to the
  screen. Ctrl+\ typed twice sends one Ctrl+\; Ctrl+\ then another key
  sends both.

### Typing over a slow connection

In a terminal on another machine, once an echo has been seen to take 30
ms or more, what you type shows at once, underlined, where its echo will
be, and loses the underline as the echo comes (as Mosh does). A guess the
echo contradicts, or one with no echo in time (a password's prompt),
stops the guessing until Return; Backspace takes back the last guess, and
any other key leaves the screen to the program. Nothing is guessed in a
full-screen program. `terminal.predict = "on"` guesses from the first
key, `"off"` never.

### Pasting, sending and broadcasting

- Pasting several lines into a shell that does not ask for pastes
  bracketed (where each line would run as it comes) asks first, "Paste the
  N lines", "Paste them as one line" (the line breaks as spaces) or
  "Cancel". `terminal.paste_confirm = false` pastes them as they are.
- **Send the lines to the terminal** (`\tr`) sends the lines selected in
  the file (in Vim, Visual mode's), else the cursor's line (and the cursor
  to the next), to the terminal that had the keyboard last, and runs them;
  a terminal opens in the split along the bottom if none is open. The
  keyboard stays in the file.
- **Broadcast typing to this terminal** (`\tb`) marks the terminal in
  front: what is typed (and pasted) in one marked terminal goes to every
  marked one, each with ` BROADCAST ` in its top right corner. The same
  again unmarks it. **Broadcast typing to every terminal** (`\tB`) marks
  every shell open, and **Stop broadcasting typing** (`\tx`) unmarks them
  all.
- The terminals open when blit quits come back with the folder's session,
  as shells in the folders they were in (a folder gone: the project's), in
  the split along the bottom.

### Prompts, links and notifications

blit loads a small file into zsh, bash and fish as it starts them (not on
another machine's agent alone: it writes the same files under
`~/.cache/blit/shell` there), so that the shell marks each prompt, what is
typed after it, what the command printed and how it ended (OSC 133). Your
own files are read as they always are, and are never changed: zsh is
started with a `ZDOTDIR` of blit's whose `.zshenv` puts yours back and reads
your `.zshenv`, `.zshrc` and the rest; bash with blit's file as its
`--init-file`, which reads `/etc/profile` and your `.bash_profile` (or
`.bash_login`, or `.profile`) as a login shell would; fish through a
`vendor_conf.d` on `XDG_DATA_DIRS` (fish 4 marks its prompts itself).
`terminal.shell_integration = false` starts the shell as it was. A shell
that marks its prompts itself (a prompt theme, iTerm2's or WezTerm's
integration, tmux passing them on) works the same. With no marks, nothing
is guessed.

- Each command has a mark in the left margin at its prompt, coloured by how
  it ended (green, red for a failure, grey while it runs), and the scroll
  bar marks the commands in the history, red for those that failed.
- **Go to the previous prompt** and **Go to the next prompt** (Cmd+Up and
  Cmd+Down; Ctrl+Shift+Up and Down on Linux) bring each prompt to the top
  of the view, the history included; past the last, the view is the screen
  again.
- **Select the command's output** (Cmd+Shift+A) selects what the command
  gone to last printed, else the last command that printed, ready for Cmd+C.
- A link a program writes (OSC 8: `ls --hyperlink`, `gcc`'s diagnostics,
  `delta`) opens with Cmd+click: a `file://` link in the editor (on the
  terminal's machine), anything else in the browser. So does a web
  address printed as plain text (`http://127.0.0.1:8000/`); on another
  machine, a local one (`localhost`, `127.0.0.1`, `0.0.0.0`) is reached
  from here first and opened at the port here that reaches it.
- A program can set the clipboard (OSC 52, as tmux, vim and ssh sessions
  do): what it sets is pasted next. It cannot read it, and what it sets is
  at most 1 MB.
- A program's notification (OSC 9, OSC 777 `notify`) is the system's while
  blit is behind another window, else said on the bottom line.
  `terminal.notify = false` keeps them all on the bottom line.
- A theme's `ansi` (16 colours, black to white and then the bright ones)
  is what programs' colours are drawn with; without it, blit's own.

### Following a file

**Follow the file as it grows** (in the command search) opens a tab beside
the one in front that shows the file in front (or a log you name) as
`tail -F` does: its last 64 KB first, from the start of a line, then each
line as it is written, through a file being replaced or truncated. It is a
tab for reading (the history's keys, Cmd+F, Cmd+K to clear it; nothing
typed goes anywhere), and the problems in its lines are in the Problems tab
under its name, as a build's are. A file on another machine is followed
there, through blit's agent; when the connection drops, the tab says so and
goes on from the byte it had got to once the connection is back.

### The Plots tab

What a Python process blit starts shows (matplotlib's figures, PIL's
`Image.show()`, OpenCV's `imshow`) comes to the **Plots tab**, to the
right, instead of a window of its own. Every process blit starts on this
machine (a terminal and what runs in it: Run, the tasks, the tests, the
Python console; the debugger's debugpy) inherits `MPLBACKEND=
module://blit_mpl`, a small backend blit writes to its cache with a
`sitecustomize` beside it (on `PYTHONPATH`) that hooks PIL and OpenCV as
each is imported (and then runs the `sitecustomize` the process had, if
any), and `BLIT_PLOTS`, the folder the pictures go to. A figure is drawn by
Agg at the Plots tab's size in pixels (else half the split in front's), as
it is when `plt.show()` runs. When the tab's size changes (the window, a
split made wider), a figure is drawn again at the new size by the process
that showed it, while that process is still running (a Python console, a
script waiting at `input()`, a debugger stopped in it): a thread of
blit_mpl's waits until the size holds, then draws its last eight figures
again, and the tab shows them as drawn now. A figure whose process has
ended, and a picture from PIL or OpenCV, is scaled instead. OpenCV's
`waitKey` does not wait (there is no window to wait on). A notebook's
kernel keeps its own, inline.

The processes blit starts on another machine (its terminals, Run, the
tasks, the kernel and debugpy there) get the same. The first time one
starts on a connection, blit writes blit_mpl and the `sitecustomize` to
its folder there (`~/.cache/blit/python`), makes a folder for this blit's
figures beside them (`~/.cache/blit/plots/`), writes the tab's size in it,
and gives every program it starts there the three variables (under the
host's own from `remote.hosts` and the program's own). blit watches that
folder through its agent, fetches each figure into the Plots tab here as
it comes, and writes the tab's new size there as it changes, so that a
figure there is drawn again too; dropping one with `x` puts its file there
aside, and its process draws it no more. Where the folder is not there (a
Python blit did not start, with blit_mpl on its path), a figure is written
to the terminal as a kitty picture.

MATLAB's figures come too, from the runs blit starts (the MATLAB tasks
and a run configuration's `matlab`, under Building): each ends with
`blit_figures`, a function blit writes to its cache and puts on
`MATLABPATH` for every process it starts, which exports each figure the
run left open, whole, at the Plots tab's size (`print`), titled by its
`Name`, else its first axes' title, else its number. Outside blit, or with no
Plots tab, it does nothing; a script of your own can call it to show its
figures part way through.

The tab keeps every picture: `[` and `]` step to the one before and after,
`x` drops the one shown, `y` copies its file's path. Its title says which of
how many it is, and the figure's window title. `blit.opt.python.plots =
false` leaves all of it out.

A matplotlib figure stays **live** while its process goes on, as a
window's would: dragging in one of its axes pans it, the wheel zooms
about the mouse, two clicks (or `h`) go back to its first limits, and
the bottom row says where the mouse is in the data (`x=4.93 y=50.4`).
Each change is drawn again by matplotlib in the process (a thread
blit_mpl starts there), so ticks, labels and lines are as matplotlib
draws them; a logarithmic axis pans and zooms as one. A script that
showed figures waits at its end for them, as `plt.show()` with a window
does, saying so in its terminal, until `q` in the Plots tab lets the
figure go (or `x` drops it, or Ctrl+C); `plt.show(block=False)`, an
interactive session (IPython, `python -i`, `plt.ion()`) and pytest do not
wait. A figure whose process has ended is a picture. `BLIT_PLOTS_LIVE=0`
in a process's environment leaves its figures pictures from the start.

**Data tips.** blit_mpl writes what each figure's axes draw beside it
(its lines' data, its scatters' points, 200,000 a series at most). A click
by a point (within 12 pixels) shows its data tip after the figure's
title: the line's label (else "Line 1"), x and y, and which point it is,
on a live figure or one whose process has ended. Dragging with Shift
held brushes the points in the rectangle drawn out: they are copied, x
and y a line each, separated by a tab (a MATLAB figure's go to MATLAB's
workspace: see [MATLAB](#matlab)).

### The project's Python

Each project has one Python, which everything that runs Python takes: the
Python console, the debugger's debugpy, a notebook's kernel, pytest and
coverage.py in the Tests tab, and the language server (pyright's and
basedpyright's `python.pythonPath`, pylsp's jedi environment; a setting of
your own for the server that names one wins). A folder in the project
with its own `pyproject.toml`, `.venv`, `venv` or `uv.lock` is a
subproject with a Python of its own: a file takes the nearest one at or
above its folder. The Python is, first to last:

- the one chosen for the project (below);
- `blit.opt.python.interpreter`, for every project: a path (`~/` for the
  home folder; one with a `/` that is not whole, such as
  `env/bin/python`, in the project's folder) or a command (`python3.12`,
  `uv run python`);
- the folder's `.venv`'s (or `venv`'s), IPython for the console where it
  has it;
- pixi's default environment (`.pixi/envs/default`) for a pixi project (a
  `pixi.toml`, or a `pyproject.toml` with `[tool.pixi]`);
- Poetry's for a Poetry project (a `poetry.lock`, or `[tool.poetry]` in
  `pyproject.toml`), as `poetry env info -p` names it;
- Hatch's default environment for a Hatch project (a `hatch.toml`, or
  `[tool.hatch.envs]` in `pyproject.toml`), as `hatch env find` names it;
- `uv run python` for a uv project (a `uv.lock`, or a `pyproject.toml`
  that names `uv_build` or `[tool.uv]`, as the Build tab knows one);
- the active conda environment's (`$CONDA_PREFIX`);
- else `python3`.

It is found on a thread, by asking it its version and where it is (for a
folder on another machine, there, through blit's agent), and kept: it is
looked for again when a venv is made or taken away in the folder (as the
side panel hears of it), when blit comes to the front (it is asked again
only if it is another one), and when asked: "Find the project's Python
again". Nothing waits for it: what needs it first (the console, a
debugging session, a kernel) starts once it is known, a moment later.

For a Python file, the status bar names it, "Python 3.12 (.venv)" (with
what chose it: `.venv`, `venv`, `uv`, `conda NAME`, `pinned`, `chosen`,
`pixi`, `poetry`, `hatch`, or nothing for the PATH's), or, where what would run it is not installed,
that (`python3 is not installed on this Mac`, `uv is not installed on
lab` for a uv project); a click on it, or "Choose the project's
Python…", lists the Pythons there are: the project's venvs (any folder
in it with a `pyvenv.cfg`, pixi's environments in `.pixi/envs`), Poetry's
and Hatch's for a project of theirs, uv's for a uv project and those uv has
installed, conda's (the active environment's base and its `envs`),
pyenv's and those on the PATH. The one chosen is the project's (or the
subproject's) from then on, kept in its session; Automatic, the first
row, gives the choice back.

A terminal opened in a project whose Python is its folder's venv
(`.venv` or `venv`, a uv project's `.venv` too) has it activated, as `source .venv/bin/activate`
would: bash, zsh and fish (with blit's shell integration) set
`VIRTUAL_ENV` and put its `bin` first on the PATH at the first prompt,
after the shell's own files have run, so a PATH they set does not hide
it. `blit.opt.python.activate = false` leaves terminals as the shell
makes them.

### The project's packages

These are in the `\` leader's **y** (python) group and the command palette:

- **Show the Python packages** (`\` y p) opens a tab of what the project's
  Python has installed (`pip list`, or `uv pip list` for a venv without
  pip), beside the version its lock file pins (`uv.lock`, `poetry.lock`,
  `pylock.toml`, `requirements.lock`, else `requirements.txt`'s `==`
  pins): *differs* where they do not agree, `-` where the lock does not
  have it, and those locked but not installed at the foot. Asked again,
  it reads them again.
- **Add the import's package to the project** (`\` y a) adds the package
  of the `import` or `from` on the line to the project, the project's way:
  `uv add` for a uv project, `poetry add`, `pixi add --pypi`, else `pip
  install` into its Python; the name is the distribution's where it is not
  the module's (`cv2` is `opencv-python`, `yaml` is `PyYAML`, `sklearn` is
  `scikit-learn`, `PIL` is `pillow`). It runs as a task in the Build tab,
  and the project's Python is looked for again after it. It is offered as
  a fix too: on a line whose import the language server could not resolve
  (pyright's and basedpyright's `reportMissingImports`, pylint's
  `import-error` through pylsp, mypy's `import-not-found`), the line has
  the fix mark in the gutter and Option+Enter's actions start with "Add
  the import's package to the project (yaml)".
- **Build the Python package** (`\` y b) runs `uv build` for a uv project,
  else `python -m build`, as a task; when it has built a wheel, **Show what
  is in the wheel** (`\` y w, also for any `.whl` or `.tar.gz` chosen)
  opens a tab of its metadata (name, version, dependencies) and each file
  in it with its size, so a file left out or one put in by mistake shows.
- **Go to the pytest fixture** (`\` y f) goes to where the fixture named
  at the cursor (a test's argument, say) is defined: in the file, then in
  each `conftest.py` from the file's folder up to the project's. pytest's
  own (`tmp_path`, `monkeypatch`, `capsys`...) are said to be its.
- **Strip notebook outputs in commits** (`\` y s): see
  [Notebooks](#notebooks).
- **Annotate the Cython file (cython -a)** (`\` y C) runs `cython -a` (the
  project's `.venv`'s, else the one on the PATH; `--cplus` for a file that
  says `# distutils: language = c++`) on the `.pyx`, or `.py` in Cython's
  pure Python mode, in front, into blit's cache, and puts each line that calls into Python
  in Problems as a warning with Cython's score, the worst first on a page.
  The yellow lines of Cython's HTML, without leaving the editor.
- **Show a Python program's asyncio tasks…** (`\` y A) lists the Python
  processes running here; the one you pick is read with its own Python's
  `python -m asyncio pstree PID` (Python 3.14 and later), and the tree of
  its tasks, each with the coroutines it is awaiting in and where, opens
  on a page. A cycle of tasks awaiting each other is said first: that is
  the hang.
- **Show the Python import graph** (`\` y I) draws the project's modules
  and the imports between them (whole module names, else packages to as
  many levels as can be drawn), its import cycles with the line of each
  import in them, and the contracts of an import-linter configuration
  (`.importlinter`, `setup.cfg`, or `pyproject.toml`'s
  `[[tool.importlinter.contracts]]`: `layers` and `forbidden`), each kept
  or broken. The imports that break one are errors in Problems.
- **Try a regular expression (Python's re)…** (`\` y R) asks for a
  pattern and runs it with the project's Python's own `re` over the
  selection, else the whole file: a page of each match with its line
  (a link to it) and each group, named groups by name. A pattern that does
  not compile says why, with a caret at the place.

### The Python console

"Open the Python console" starts the [project's
Python](#the-projects-python) in the terminals' split, as a tab named
Python (IPython, where a venv has it), in the project's folder (the
subproject's, for a Python file in front that is in one). Once started it
is used again, until it ends.

As a notebook's kernel does, the console imports again, before each
statement you type or send, the modules from its folder (not a venv's or
the system's) that have changed on disk since: edit a module, save, and
call it again without restarting. Python's own prompt does it through a
startup file of blit's (`PYTHONSTARTUP`, your own still run first) that
listens for each statement being compiled; IPython by its `%autoreload
2`. `blit.opt.python.autoreload = false` turns it off. A console on
another machine does not reload.

"Send the lines to the Python console" sends the lines selected (in Vim,
Visual mode's), or, with none chosen, the whole top-level statement the
cursor is in (a decorated `def` with its decorators, a call over several
lines, an `if` with its `elif`s and `else`), after which the cursor goes
to the line after it; the console is started if it is not. The lines go as a
bracketed paste, which Python's own prompt (from 3.13) and IPython take
whole, so a block keeps its indentation and the blank lines in it. Each
Return after the paste is sent a moment later, in a read of its own (one
in the same read as the paste is taken as part of it): one runs a line,
and for more than one a second is sent if the prompt then asks for more
(a continuation prompt with nothing on it: Python's own prompt, or a
block that ends indented) once the console has answered the first (for a
few seconds at most: one on another machine answers a round trip later),
never leaving an empty prompt after a block IPython ran on the first. Lines sent before the console has started
wait for it. A Python that never asks for pastes is sent the lines one by
one after five seconds, without their blank lines.

"Show the Python console's variables" (`\` y v) lists the names the
console has made, as "Show the notebook's variables" lists a notebook's
(what each is, its shape or length, the start of its value), in a table
tab named `Variables: Python console (N)`; Enter on one shows its value
as a table (a DataFrame, an array, a dict of columns, a list of rows),
written to a CSV by the console itself. The console is asked by a line
sent to it, so it must be at its prompt, not running something; the
answer is not printed.

The console is `\` y c on the command menu (and the project's Python is
chosen with `\` y i); sending lines has no key of its own: map it in
init.lua, for example
`blit.map("nx", "<leader>r", function() blit.run("Send the lines to the Python console") end)`.

## Debugging

**F9** puts a breakpoint on the cursor's line (a red dot in the gutter),
or takes it away; so does a click in the gutter left of a line's number,
where the dot goes (on a test's mark or a fold's, the mark's own click).
The breakpoints and the expressions watched are kept in the folder's
session. **F5** starts debugging: the first time it asks which
program, and the side panel's **Debug** tab (Cmd+Shift+D) keeps it, with
its arguments and working directory. Where no run configuration or choice
says, and the folder's build has made a program (the newest under
`build*/`, `cmake-build-*/`, `builddir/` or `out/` that this machine runs,
not a library and not a test by its name), that is what F5 debugs, and
the tab shows it as `build/debug/ring · the build's`; the Profile tab's
Record takes it too. Where the folder has a build (the
[run configuration](#run-configurations)'s `build`, else the Build tab's
Build, or make's `make`), F5 runs it first, in the output terminal, and
debugs only if it went well (one that fails says so, and nothing starts).

![stopped at a breakpoint: the call stack, the variables and the line in front](media/debug.png)

| | |
|---|---|
| Start, or continue | F5 |
| Stop | Shift+F5 |
| Restart | Cmd+Shift+F5 |
| Pause | F6 |
| Step over / into / out | F10 / F7 or F11 / Shift+F11 (F11 is macOS's Show Desktop unless that is turned off) |
| Breakpoint on this line, or not | F9 |
| A breakpoint's condition, hit count and log message | Shift+F9 |
| A breakpoint disabled, or enabled again | Space on it in the Debug tab, Alt+click on its dot |
| Run to the cursor | Ctrl+F10 |
| Evaluate an expression where it stopped (Tab completes what is typed) | Cmd+Shift+Y |
| The Debug tab | Cmd+Shift+D |
| The debug console (and from there, back to the file) | Cmd+Option+Y |
| In the Debug tab, on a variable: set its value / watch its writes / its memory / as a table | F2 / W / M / T |

The Debug tab's top says what F5 debugs and with what: under
**Configuration**, the run configuration it is from and the file it is
written in (*inventory (run.json)*, *app (launch.json)*, a CMake target's
*inventory (CMake)*), then the debugger (*· gdb*, *· lldb-dap*, *·
debugpy*, a board's *· gdb with probe-rs*); a program chosen in the box
has the debugger beside **Program**. A run configuration written in
`.blit/run.json` (or `.vscode/launch.json`) while the Run button runs a
build task or one of CMake's targets becomes what Run and F5 run, and blit
says so; one chosen with Space is kept.

Where it stops, the line has an arrow in the gutter and says why, and its
file comes to the front. The Debug tab shows the threads (when there is
more than one: Enter on one shows its call stack, and the steps step it),
the call stack (Enter on a frame shows its source and its variables), the
variables (Right or Enter opens one a level, Left shuts it; gdb gives a
scope's members all or none, so where one cannot be read, a register
QEMU's RISC-V does not give, the rest are read in pages and that one is
shown as *cannot be read*, with the debugger's reason), the
expressions watched, the breakpoints (Enter goes to one, Space disables
it, Delete takes it away), and what the program printed.

- **Restart** (Cmd+Shift+F5, or the Debug tab's Restart) starts the
  program again as the session began, built again first as F5 builds (a
  build that fails leaves the session as it was): in the same session,
  its breakpoints and watches kept, where the debugger can restart one
  (lldb-dap), else the session is ended and begun again.
- **A program that reads what is typed to it** (C's `stdin`, `scanf`,
  `getchar`, C++'s `std::cin`, Python's `input()`) is given a terminal tab
  in the terminals' split: its input and output are the tab's, and what
  is typed there is the program's (the keyboard stays where it was: click
  the tab to type). Other programs' output is in the Debug tab, as it was.
  A run configuration's `debug.console` says which (`"terminal"`,
  `"debug"`). With lldb-dap or gdb on this machine the program is started
  on the tab's terminal itself (lldb's `target.input-path` and the like,
  gdb's `inferior-tty`); debugpy, and a debugger on another machine, are
  asked to run it in one and ask blit for the tab (`runInTerminal`). Once
  the session is over the tab says it is done.
- **A condition and a hit count.** Shift+F9 asks for a breakpoint's
  condition (`x == 2`: it stops only where that holds), then its hit count
  (`3`: it stops the third time it gets there), each as it is now; nothing
  typed in either is a plain breakpoint. On the cursor's line (which gets
  a breakpoint if it has none), or, with the Debug tab's keyboard on one,
  on that breakpoint. One that waits for something is a diamond in the
  gutter, and the tab says what it waits for (`count.c:8 if x == 2, hit 3`).
  A condition the debugger cannot evaluate (lldb and gdb then stop there as
  if there were none) is said as the stop's reason, *Stopped (the condition
  strlen(name) >= 16 could not be evaluated: 'strlen' has unknown return
  type; ...)*, and on the breakpoint's row, until Shift+F9 changes it.
- **What the debugger says of them.** A breakpoint it has not verified
  (in a library not loaded yet, or on a line it has no code for) is
  hollow in the gutter and in the Debug tab, which says *not verified*
  and why, where the debugger says; it fills in when the debugger says it
  is (a library loaded as the program runs). One the debugger puts on
  another line (a blank line's goes on the next that has code) is on
  that line from then on, kept there, and the tab says *moved from line
  N*; one moved onto a line that has one is one with it.
- **Disabled.** Space on a breakpoint in the Debug tab, Alt and a click on
  its dot, or *Enable or disable the breakpoint* (the cursor's line's)
  disables it: it stays, quiet in the gutter and *disabled* in the tab,
  and is not given to the debugger, until it is enabled the same way.
- **Watch.** *Add expression…* in the Debug tab keeps an expression there,
  evaluated each time the program stops, in the frame shown (and again
  when another frame is chosen); one that cannot be says why. Enter on one
  changes it (nothing typed takes it away), Delete takes it away.
- **Logpoints.** Shift+F9's third question is a message: a breakpoint
  with one does not stop, it says the message (each `{expression}` in it
  filled in with its value) in what the program printed. A diamond in a
  diamond in the gutter.
- **A function's breakpoint.** *Break at a function…* stops where the
  function named starts, wherever it is; the Debug tab lists them under
  *Function breakpoints* (Enter changes the name, Delete takes one away).
- **Setting a value.** F2 on a variable in the Debug tab asks for its new
  value; the program goes on with it, and the watches are evaluated again.
- **Watching a variable's writes.** W on a variable stops the program where
  it is next written, wherever that is (W again, or Delete under *Writes
  watched*, no longer). The machine has only a few of these (four on most).
- **A Python value as a table.** T on a variable of a Python program
  stopped under debugpy (one of the frame's, not a member of one) opens it
  in the table view, as a notebook's value at the cursor opens: a pandas or
  polars DataFrame, a Series, a NumPy array or a tensor of one or two
  dimensions, a dict of columns, a list of rows or of values. The program
  writes it, in the frame it stopped in, to a CSV in the temporary folder.
  "Show the value at the cursor" does the same for the expression chosen
  (else the name under the cursor) while the program is stopped, and "Plot
  the array at the cursor" plots it.
- **Run to the cursor** (Ctrl+F10) goes on to the cursor's line and stops
  there, the breakpoints as they were. *Jump to the cursor's line* moves
  the program there without running what is between, where the debugger
  can (gdb can; Apple's `lldb-dap` cannot, and says so).
- **Attaching and core files.** *Attach the debugger to a process…* lists
  your processes, narrowed by name as you type; it stops at the
  breakpoints as one started with F5 would, and Shift+F5 lets the process
  go on. *Debug a core file…* asks for the program, then the core: it shows
  where it stopped, the stack and the variables, as a stop would.
- **Sharing what the debugger shows.** *Save the debug state as a bundle
  to share…* (`\ d X`) asks where (`blit-debug-WHEN.tar.gz` in the project,
  or in home for one on another machine, to start with) and writes one file to attach to a bug report or send to a
  colleague: the Debug tab as text (threads, the stack, the variables as
  they are open), the breakpoints and watches, the project's
  `.blit/run.json`, `CMakePresets.json` and `.vscode/launch.json`, the
  build folder and its last output, the run's output and the debug
  console, and blit's messages, with a README that says what each is
  and blit's version. Nothing is sent anywhere: look at it before you
  share it, since a program's output can hold anything.
- **Python, attached to.** *Attach to debugpy listening…* asks for
  `host:port` (nothing: `localhost:5678`) and connects to a program
  started with `python -m debugpy --listen 5678` (here, or on the
  folder's machine), stopping at its breakpoints; its paths are taken to
  be the folder's, unless the run configuration's `debug` maps them
  (`"pathMappings": [{"localRoot": ".", "remoteRoot": "/app"}]`), or
  `paths.map` does (below).
  *Attach debugpy to a Python process…* lists your Python processes there
  and puts debugpy into the one chosen (debugpy does that through gdb or
  lldb, which must be installed and allowed to attach: on Linux,
  `kernel.yama.ptrace_scope` 0). A child process the program starts
  (`subprocess`, `multiprocessing`) is a session of its own in the Debug
  tab, beside its parent's, stopping at the same breakpoints. *Attach the
  native debugger to the Python program* attaches lldb-dap or gdb to the
  process the Python session in front runs, as another session beside it,
  for the C and C++ code under the Python.
- **Sources built elsewhere.** A program built in another folder (a
  container's `/build/src`, a build machine's) names its sources there.
  The folders in `paths.map` (see [Terminal](#terminal)), and those learnt
  from the project's files, are told to the debugger as it starts (gdb's
  `set substitute-path`, lldb's `target.source-map`, debugpy's
  `pathMappings`), so its breakpoints are found and its frames open here.
  A frame whose source is still not here asks, once a session, "Where is
  count.c here?", with the box that opens a file: the folders the two
  paths differ in are mapped from then on, kept in the folder's session,
  told to the debugger, and the frame opens.
- **What a Python process is doing.** *Show what this process is doing…*
  lists your Python processes on the folder's machine and shows py-spy's
  dump of the one chosen (`py-spy dump --json --locals`) as a stop is
  shown: its threads, each one's stack, each frame's locals. Nothing is
  attached and the process goes on; ask again for another look. py-spy
  must be installed (`pip install py-spy`, or `uv tool install py-spy`;
  `~/.local/bin` is looked in), and one that may not read the process
  says why.
- **Python and native together.** *Debug Python and native together*
  (`\` d N) starts the Python program under debugpy as F5 would, and once
  debugpy says which process it is, attaches lldb-dap or gdb to it too, a
  second session beside the first (its stop as it attaches is gone on
  from). While the Python side is stopped, the native side is paused a
  moment to read the stack of the same thread (debugpy tells which, as
  the system numbers it), and the Debug tab's *Call stack (Python and
  native)* is the two as one, inner first: the Python frames where the
  interpreter frames that run them are, the C and C++ of an extension
  between the Python frames it calls and is called by, marked `py` and
  `C`, and the interpreter's own frames folded into a quiet row
  ("3 interpreter frames"; debugpy's own, as it waits, are left out).
  Enter on a frame of the session's own chooses it, its variables shown;
  on the other side's, its source opens. Stopped at a breakpoint in the C
  code, the native session comes to the front, and its stack is merged
  with the Python frames py-spy reads of the process (`py-spy dump
  --nonblocking`, as debugpy cannot answer while the process is held; it
  must be installed, and the Debug tab's stack is the native one alone
  where it is not). Before Python 3.11 each Python frame has an
  interpreter frame of its own; from 3.11 one runs the Python calls
  Python makes itself, which are told apart by the caller's line calling
  the callee by name. *Attach the native debugger to the Python program*,
  with a Python session under way, makes the same pair.
- **Values that changed.** At a stop, a variable (or a member opened)
  whose value is not what it was at the stop before, in the same frame,
  is in the accent colour in the Variables, as is a watched expression
  whose value changed, and so is the value in the notes after the lines
  of the code. The first stop in a frame has nothing to differ from.
- **Signals.** *Show the signals the debugger stops at* (`\` d s) opens a
  tab of gdb's `info signals` (lldb's `process handle`): each signal,
  whether the debugger stops at it, says it, and passes it to the
  program. On a signal's line **s**, **p** and **a** toggle stop, print
  and pass (gdb's `handle SIGUSR1 nostop`; stopping at one says it, too),
  **r** reads the table again. What was changed is given to each session
  as it starts.
- **Holding the other threads.** *Hold the other threads while stepping
  (on or off)* (`\` d z) makes a step or a continue run the thread shown
  alone (DAP's `singleThread`; gdb's `set scheduler-locking on` too), so
  another thread's breakpoint does not take the stop away from the one
  being followed. While it is on, the Debug tab's Threads say so; Enter
  there turns it off.
- **A program that hangs.** Pause it (F6), then *Show the threads by
  stack and their locks* (`\` d T): a page of its threads grouped as
  Visual Studio's Parallel Stacks groups them (the threads that share the
  outer part of their stacks in one box, split where they go different
  ways; the system's frames between the program's own folded away). Each
  thread waiting in a mutex's lock is listed with the mutex and the thread
  that holds it (glibc's mutexes name their owner; libstdc++'s
  `std::mutex` is read in the program's own debug information, a bare
  `pthread_mutex_lock` needs glibc's), and where in the program it locks.
  Threads that wait for mutexes each other holds are said first, as the
  deadlock they are. On macOS the waits are found but not their holders
  (its mutexes do not say).
- **Sanitizer reports.** A program built with AddressSanitizer,
  UndefinedBehaviorSanitizer or ThreadSanitizer (its runtime is looked
  for in it) stops where the sanitizer reports, at a breakpoint blit puts
  on the runtime's report hooks (`__asan_on_error`, `__ubsan_on_report`,
  `__tsan_on_report`, `__sanitizer::Die`); the stop is called *sanitizer
  report*, and the frame shown is the project's own one it is about, past
  the runtime's. The report itself is printed as the program goes on
  (UBSan's before the stop). The Debug tab's Exceptions have *Sanitizer
  reports*, on or off (Enter); *Stop at sanitizer reports (on or off)*
  (`\` d S) does the same, for a program whose runtime was not found too.
- **Debug info from debuginfod.** Where `DEBUGINFOD_URLS` names servers
  (as Fedora, Ubuntu, Debian and Arch set it), gdb is told to fetch the
  debug info and source that a system library was shipped without, so a
  stop in libc has names and lines; a fetch is said at the window's
  foot as it happens. `blit.opt.debug.debuginfod = false` turns it off;
  without servers, gdb is told it is off (it would otherwise ask, and
  nothing can answer it). lldb uses debuginfod by its own settings.
- **Valgrind.** *Run the program under Valgrind's memcheck* (`\` d V)
  runs the program the Debug tab would start (else the build's), after
  building it, under `valgrind --leak-check=full --track-origins=yes`, as
  a task in the Build tab. Each error it reports (an invalid read, a use
  of an uninitialised value, a leak) is put in the Problems tab at its
  stack's first frame in a file of the project's, with the rest of the
  stack under it. Valgrind runs on Linux; where it is not installed, the
  task says so.
- **The disassembly.** *Show the disassembly* opens a tab of the
  instructions around where it stopped, under headings of the source lines
  they are of (the function, the file and line, and its text), the
  instruction it stopped at marked as the line is. There F10 and F11 step
  an instruction at a time, and F9 puts a breakpoint at an instruction (the
  Debug tab lists them under *Instruction breakpoints*). It follows the
  frame chosen. *Show the disassembly at…* shows it at an address, a
  function or what an expression points to instead, until the next stop.
- **Memory.** *Show memory at…* opens a page of memory (4 KB) where an
  expression points (`&total`, `p`, `0x16fdfe0c8`), the cursor on that
  byte; a length after a comma shows that much instead (`buf, 64`,
  `0x20000000, 0x400`). M on a variable in the Debug tab opens where the
  variable is. Each line is sixteen bytes, as numbers and as characters,
  `??` where it cannot be read. It is read again at each stop, what changed
  since in the accent. *Show memory as bytes or words…* shows it as bytes
  or as words of 2, 4 or 8 bytes (little-endian, the most significant digit
  first). *Write to memory at the cursor…* writes bytes typed as hex (`2a
  00`) where the cursor is, or with words shown, the word under it typed as
  a number; *Next page of memory* and *Previous page of memory* turn the
  pages, as long as what is shown; *Save the memory shown…* writes its
  bytes to a file (those that could not be read as 0, and said).
- **Registers.** A frame's Registers scope shows whole numbers in hex, and
  a core's status registers in words after their values: on a Cortex-M
  `xpsr` as its flags (upper case set, lower case clear: `nZCvq`), T and
  the exception it is in (`Thread mode`, `HardFault (3)`, `IRQ 21`),
  `control` (`privileged, MSP`), `primask`, `basepri` and `faultmask`; on
  RISC-V `mstatus` (`MIE mpie MPP=M`) and `mcause` (`illegal
  instruction`). A scope the debugger calls expensive is listed shut, and
  read only when it is opened.
- **The values in the code.** While it is stopped, each line of the
  function it stopped in, from its start to where it stopped, has after it
  the values of the variables it names (those of the frame shown; not in a
  comment or a string, not a member's), quietly. `debug.inline_values =
  false` leaves them out.
- **Several sessions at once.** "Start another debugging session" (or
  attaching to a process, or opening a core file, while a session is
  under way) keeps the session under way aside and starts another. The
  Debug tab lists them under *Sessions*: Enter shows one as it was left,
  Delete stops one. The breakpoints are every session's; one that stops
  while another is shown comes to the front, and one that ends gives its
  place to another. Each has its own threads, stack, variables, output,
  writes watched and breakpoints at instructions.
  *Debug each MPI rank* attaches a session to each rank of a running MPI
  job, named for its rank (`rank 0`, `rank 1`…): the processes whose
  environment names their rank (Open MPI's `OMPI_COMM_WORLD_RANK`, PMIx's,
  MPICH's `PMI_RANK`, Slurm's `SLURM_PROCID`), launchers and shells left
  out, of the Run button's program (else the one most of them run), on
  the project's machine; a HIP program's with rocgdb. On Linux.
- **Completing what is evaluated.** Tab in the Evaluate box completes
  what is typed as the debugger would: one answer goes in, several that
  share more than is typed that much, else a list of them to choose from.
  (lldb-dap and debugpy complete; gdb does not.)
- **The debug console.** *Show the debug console* (Cmd+Option+Y) opens a
  tab in the terminals' split (Ctrl+` hides it and brings it back with
  them): what the program and the debugger print (the program's errors in
  red, the debugger's own word quieter: what it says of itself before the
  program runs, as lldb-dap's greeting, is the console's alone, not in the
  Debug tab's output), and at the bottom a line for the debugger's own
  command line. Enter sends it, in the frame shown (lldb-dap takes an
  expression or one of lldb's commands, gdb its commands alone, so an
  expression goes with `print`, debugpy Python), and the answer comes
  under it; a value with members is opened a level, and Enter on a member,
  from the lines above, opens it further or shuts it. Up and Down go
  through the lines typed before (kept in the folder's session), Tab
  completes as the debugger would (lldb's commands too), Cmd+F finds in
  the lines. A line that starts `monitor` goes to the gdb server as it is
  (OpenOCD's or a probe's own commands: `monitor reset halt`): gdb passes
  it on, and to lldb-dap it goes as lldb's
  `process plugin packet monitor`. The function keys stay the debugger's:
  F10 there steps, the source showing in the split above (and so they do
  in a terminal tab while a session is under way: F5 to F7, F10, F11,
  with Shift or Cmd, are the debugger's, not the terminal's). With Vim's keys,
  Esc leaves the line for the lines above (Vim's keys move over them), and
  i or a comes back to it.
- **Exceptions.** The Debug tab lists the exceptions the debugger can stop
  at under *Exceptions* (lldb-dap: C++'s, Objective-C's and Swift's throws
  and catches; gdb: Ada's assertions and exceptions, C++'s thrown,
  re-thrown and caught; debugpy: those raised, those uncaught, and those
  that reach a library's code): Enter turns one on or off, and Shift+F9
  gives it a condition where the debugger takes one (lldb-dap, gdb). Each
  is as the debugger has it (debugpy: uncaught on, raised off) until it is
  changed; those changed are kept in the folder's session. Stopped at an
  exception, the Debug tab says what it is (at one of these, its name, at
  gdb's too, which calls its stop a breakpoint) and what the debugger says
  of it (its message, its stack trace, the exceptions it was raised while
  handling), and the line it stopped on says so after it.
- **The standard library's containers** read as they should: a vector's
  or a map's size, its elements under it, a string as text (lldb's
  formatters for libc++ and libstdc++, gdb's printers as the system
  installs them). With lldb, a value whose type has no summary of its own
  gets one made from its members (a map's entries read `{first:"a",
  second:1}`); with gdb, a map's entries read `["a"] = 1`.
- **Breakpoints move with their lines** as the file is edited, as marks
  do: a line put above one takes it down, lines taken away above it take it
  up, and one whose own line is taken away stays where that line was. A
  session under way keeps the lines it was given (the program running is
  the one built from the file as it was); the next start, or F9 in the file,
  gives it the new ones.

The debugger is the one the machine has: Xcode's `lldb-dap` on a Mac
(full Xcode), `lldb-dap` on Linux where there is one, else gdb 14 or
later (`gdb -i dap`: it speaks the Debug Adapter Protocol itself; a
run configuration's `debug.adapter` asks for one or the other, below),
and debugpy for a `.py` program, run
with the [project's Python](#the-projects-python) (the program's
folder's: its project's or subproject's), which runs the program too.
Where none is installed on the program's machine, starting says which
(`No debugger: neither lldb-dap nor gdb is installed on this Mac`, or
`arm-none-eabi-gdb is not installed on lab` for a `debug.adapter` of
another, or the Python or uv a `.py` program's adapter needs).
Where that Python has no debugpy of its own, blit fetches its own copy
the first time one is needed (debugpy's wheel from PyPI, at the version
blit names, checked against its SHA-256, its Python files only) into
blit's data folder (`~/.local/share/blit/debugpy/VERSION`), and runs
debugpy from there; for a program on another machine, the wheel is
copied there and unpacked in blit's cache there
(`~/.cache/blit/debugpy/VERSION`). Where the copy cannot be had (no
network), starting says why. "Debug the test at the cursor", the Tests
tab's **d** and Option-click on a test's mark debug a pytest test this
way too: debugpy runs pytest on it in the project's folder
(`python -m pytest path::Class::test -x -q`; a parametrised test at the
cursor, all its cases, as running it there does), and it stops at
breakpoints in the test and in the code it calls. A program with HIP's code for the GPU in it is debugged with
ROCm's `rocgdb`, where there is one (on the PATH, in `$ROCM_PATH/bin`,
`/opt/rocm/bin` or the newest `/opt/rocm-*/bin`): a breakpoint in a kernel stops a GPU wave there, with the
kernel's frame and variables. The GPU's waves, named by their work-group
and number ("GPU wave (0,0,0)/0"), are one row under the program's own
threads, *GPU waves* and how many (there may be thousands): Right or Enter
lists them below the variables (Left shuts the list), and the wave that
stopped, and the one whose stack is shown, are under that row all the
same. While it is stopped in a wave, the status bar says which, and its
lane: `wave (3,0,0)/1 lane 5`. *Show memory at…* reads a GPU address
space too, written as rocgdb writes one (`local#0x10` for the work-group's
LDS, `private_lane#0x0` for the lane's scratch, `private_wave#`), at the
current wave and lane; a pointer rocgdb prints in one opens there.
"Show the GPU's waves" lists them in a tab of their own, grouped by
dispatch, kernel and place (file and line) with how many are at each, the
one that stopped first, and under the heading the current wave's lanes as
a row of cells, lit where its exec mask has the lane; Enter on a wave
makes it the current thread, Enter on a lane's cell the current lane (its
variables then that work-item's), and `/` keeps only the waves whose
work-group has what is typed. "Show the GPU's vector registers" shows the
current wave's `v` registers as rows and its lanes as columns (`f` as
floats, `x` hex again), the lanes exec leaves out muted. "Show the GPU's
dispatches" lists rocgdb's dispatches, agents and queues.

**A value in each lane.** "Show a value in each GPU lane…" asks for
expressions (`i; a[i]; acc`, `;` between them) and prints each for every
active lane of the current wave, in a *GPU lanes* tab: a lane a line,
with its work-item (`[5,0,0]`, from rocgdb's `info lanes`) and its
values, a value that differs from what most lanes have in the accent, so
that the lane that went its own way stands out, and the lanes the exec
mask leaves out muted, with no value. Each lane is chosen in turn
(rocgdb's `lane N`) and the expressions printed there, then the lane it
was on chosen again; at each stop while the tab is open it is asked
again. Enter on a lane makes it the current lane. A program on another machine (`ssh://host/...`) is
debugged there, with that machine's debugger, its source opened from
there; F5 waits for nothing there: the Debug tab says *Starting on host…*,
and F5 again (or Shift+F5) calls it off. Stopping never waits for the
debugger to end. Build what is debugged with `-g` (and `-O0` to step
through it as written).

**The project's own debugger commands.** A `.lldbinit` in the project's
folder is read by lldb-dap as it starts (its `initCommands`), and a
`.gdbinit` there by gdb before the program runs: breakpoints, settings and
pretty printers of the project's own.

**Watches opened.** A watch with members (a struct, a class, an array)
opens as a variable does: Right or Enter shows its members under it, Left
shuts it, and it stays open at the next stop.

**A value in its own view.** Stopped, "Show the value at the cursor in its
own view" (`\ d T`) reads the name at the cursor (or what is selected)
whole: its members, and what each pointer points at, each place once (a
pointer back to one already read is left closed), 400 values at most. A
script gives a type a view of its own with `blit.debug.view(type, fn)`:
`fn(value)` gets the value as a table (`name`, `type`, `value`, `address`,
`points` for a pointer, `members` in order and `fields` by name, each the
same again) and gives back what to show: text, or a table with a `kind`.

| `kind` | what else it has | shown as |
| --- | --- | --- |
| `"table"` | `columns`, and `rows`: lists of cells, or tables of them by column | a table |
| `"plot"` | `values` (a list of numbers, with `title`), or `columns` and `rows` | a table, its columns plotted against the first |
| `"tree"` | `label` and `children` (each the same, or a string), or a list of them | a tree |
| `"text"` | `text` | text as it is |

A type's name is given without `const`, `struct` or `*`, and takes any
template's arguments and namespace: `"Ring"` is `dsp::Ring<int, 8>` too.
With no view for its type, the value is shown as a tree. A ring buffer
shown from its head:

```lua
blit.debug.view("ring", function(v)
  local rows, data = {}, v.fields.data.members
  local head, count = tonumber(v.fields.head.value), tonumber(v.fields.count.value)
  for i = 0, count - 1 do
    rows[#rows + 1] = {i, data[(head + i) % #data + 1].value}
  end
  return {kind = "table", columns = {"#", "value"}, rows = rows}
end)
```

**Linked structures as a graph.** "Show the value at the cursor as a graph
of its links" (`\ d G`) reads it the same way and draws a diagram: each
place a box (its type, address and the members that are not pointers),
and each pointer an arrow to the place it points at, named by the
member. A list's next and prev, a tree's children and parent, a graph's
edges: each node once, however many point at it (60 at most).

**Memory as values.** "Show the memory as…" shows the memory tab as values
of a type (`i8` to `u64`, `f32`, `f64`, little-endian), from the address
asked for, or as bytes again. "Show memory as a table…" and "Show memory
as a picture…" read what an expression points at, whole, as a shape:
`f32 8x8` (columns by rows) opens as a table, `u8 640x480x3` (width by
height by channels) as a NumPy array in the picture inspector. Both are
files in blit's cache (`memory/`).

**rr** (Linux). "Record the program with rr" records a run of the program
F5 debugs in a terminal tab (its input and output are the terminal's),
into blit's cache; "Replay an rr recording…" replays one in gdb, the same
run every time, as often as you like. Breakpoints, stepping and continuing
work as they do in a live program, and so does going backwards: **Step
back**, **Step back into**, **Step back out of the function** and
**Continue backwards** (gdb's `reverse-next`, `reverse-step`,
`reverse-finish` and `reverse-continue`). rr needs gdb 14 or later, and
`perf_event_paranoid` at 1 or less to record.

**Recording without rr.** Stopped in a gdb session (`debug.adapter` set to
`gdb`, on Linux), "Record the run from here, to step back" turns on gdb's
own recording (`record full`): from then on, Step back and Continue
backwards go back as far as where it started. It is much slower than rr
(every instruction is recorded), so it suits a function or a short loop,
not a whole program; the same command again stops it.

**Where did this value come from?** In a replay or a recording,
"Where did this value come from?" (`\ d R w`) on a name at the cursor, or
`O` on a variable or watch in the Debug tab, goes back to the last line
that wrote it: gdb watches where the value is in memory (`watch -l`) and
continues backwards, with the other breakpoints let be on the way. The
Debug tab's *Where it came from* keeps the trail: each value with the
line that wrote it, and under the last one the names that line read
(`total += last` read `total` and `last`). Enter on one of those asks
where *it* came from, one more step back; Enter on a step of the trail
opens its line, and Delete forgets the trail. A value never written
since the recording began says so (its first value was what it started
with). It also finds "who wrote this garbage?": the store that last
touched a corrupted field.

**A logpoint over the whole recording.** A logpoint (Shift+F9 gives a
breakpoint a message, with values in `{braces}`) in a replay or recording
can be run over all of it: "Run the logpoint over the whole recording"
(`\ d R l`) goes back to the start and forward to the end with the
logpoint's expressions read at every hit, through gdb's Python, nothing
stopping on the way. The hits are listed in the Debug tab (*Logpoint
hits*: one row a hit, its values), Enter on one goes to that moment (back
to the start, then forward to that hit), and "Open the logpoint's hits as
a table" opens them as a `.csv` in the table view, where a column can be
plotted. A breakpoint without a message counts its hits.

**Until it fails, recorded.** "Record the program until it fails (rr chaos
mode)" records the program F5 debugs under rr's chaos mode (threads
scheduled at random, so a failure that comes once in a hundred runs comes
within a few), again and again, `test.max_runs` times at most, until a
run fails; only that run's recording is kept, and "Replay an rr recording"
replays it (newest first). "Record the test until it fails (rr chaos
mode)" does the same for a C or C++ test (a test program's, or CTest's:
the test's own process is what is replayed), as "Run the test until it
fails" does. Linux, where rr can record.

**Stop at the first NaN.** "Stop at the first NaN (on or off)" (`\ d F`)
makes the next sessions stop at the first floating-point operation that
makes a NaN, divides by zero or overflows, at its line: on x86-64 those
exceptions are unmasked as `main` starts (in MXCSR, which the program's
later threads inherit), and the program stops on the signal (SIGFPE), with
gdb and lldb-dap alike. A Python program's NumPy raises
`FloatingPointError` there instead (blit puts a `sitecustomize` of its own
first on the path for the session), which stops as an uncaught exception
does. Apple's and most Arm processors have no trap for it, so a native
program there runs on (Python's NumPy still raises). MATLAB has its own,
"MATLAB: stop on NaN or Inf".

**Crashes.** "Open a crash…" lists macOS's crash reports
(`~/Library/Logs/DiagnosticReports/*.ips`) and opens the one chosen in the
Problems tab: the crash at the program's own frame, why it crashed (the
exception and signal), and the crashed thread's frames under it. On Linux
it lists systemd's cores (`coredumpctl`), and debugs the one chosen as a
core file.

A run configuration with a [board](#the-board-probe-and-port) is
debugged on the board, through its preset: F5 builds it, flashes it,
resets it and runs to `main`, and *Attach to the running board* looks at
it as it is ([Debugging the board](#debugging-the-board)).

## Building

The side panel's **Build** tab (Cmd+Shift+U) lists what the working
folder builds with, found from its files: CMake (its presets, and each
folder it was configured in: `build*`, `cmake-build-*`, `out`), Meson,
make (with its targets), autotools and Ninja for C, C++ and HIP,
[ESP-IDF and PlatformIO](#esp-idf-and-platformio) for firmware, and uv
or pip for Python (its `.venv`, `pytest` when there are tests, `python -m`
for a package with a `__main__`, and `uv run --script` for a script with
PEP 723's `# /// script` block, which names its own dependencies). Other languages' build systems are
init.lua's to add, with `blit.build.add` (below). A build preset whose
folder has not been configured yet (a fresh clone) configures it first
(`cmake --preset debug && cmake --build --preset debug`). Its folder may
be outside the project (an absolute `binaryDir`), and its configure
preset may be the other presets file's; one whose `binaryDir` has a macro
blit cannot know (`$env{}`, `$penv{}`) is built alone.
A make project also has a `compile_commands.json` task, for clangd:
`compiledb -n make` (make's dry run: nothing is built) where compiledb is
installed, else Bear watching a build of everything (`bear -- make -B`);
with neither, it says so.

Each task is a command run by the shell. Enter runs the one chosen; Space
makes it the one the **Run button** on the toolbar runs
(`▶ Build (debug)`, or `■ Stop` while it runs), and **Cmd+Shift+B** runs
that one from anywhere. Only Space (and a folder's first run, when none is
chosen yet) changes what the button runs: a task run with Enter, a
configure blit runs for a CMake configuration, or the tests' build leave
it as it was. A configuration whose program is for another machine (a
board's firmware) is never run here: one with a `board` is flashed and its
console opened. The output is in a terminal tab in the
[terminals' split](#terminal) below the text (brought back if Ctrl+\` hid
it), used again by the next run (a run still going there is ended), and the
keyboard stays where it was. When it ends the tab says how, and
the folder is looked at again (a configure makes a build folder, whose
tasks then show). Each task's row says how its last run went ("running…",
"done", "failed: exited with code 2"), with what its output said it came
to (below: "done · 12 passed, 1 failed, 2 skipped").

When a run fails and its first problem has scrolled off the top of the
output, the output is scrolled back to show the line that says it, two
rows below the top. The output's end is a scroll away (or a key typed to
the terminal). The terminals' split opens at 30% of the space it is put
under; `terminal.split_height` sets that, as a share (`0.5`) or a number
of rows (`20`). A height you set by dragging or "Make the split
taller" is kept for the next runs.

**Stop** (`■ Stop`, or Cmd+.) ends the run's program as Ctrl+C in a
terminal would (a tool's own way to stop, which lets go of a probe), and
a second Stop kills one that will not end. Its tab stays, with what it
wrote and the problems found in it, and says `[stopped after 4.2 s]`;
its row says "stopped", and a run that was stopped is not a failure.

When a run ends while blit is behind another window, the system says so
in a notification: the task's name, and "Done in 3.2 s" or "Failed with
exit code 2 after 3.2 s · 3 errors". On macOS blit.app's own (the first
one asks for leave to show them, as the system does); a blit that is no
app bundle (one run from its build folder) hands it to `osascript`. On
Linux freedesktop's Notify over D-Bus, through `gdbus` (or else
`notify-send`), found on PATH. Where there is none of those, blit says
so once, in its own window. `blit.opt.build.notify = false` stops
them. A click on the notification brings blit to the front with the run's
tab (on Linux through the notification's default action, which gdbus
listens for; on macOS through blit.app's notification centre). A profile
recording that ends behind another window says so too, once it has run for
`notify.job_seconds` (10; 0 turns these off).

**Where a file came from.** Each run of a task or a script from blit, in
a folder on this machine, is kept if it wrote any of the project's files.
Those are the files changed while it ran, leaving out build folders and
dot folders. Each run is kept with its command, the git commit (and
whether the tree had changes not committed), and the variants its scripts
had active. It also keeps a hash of each file it read and each file it
wrote. What it read is the scripts it ran, the files its command names,
and the files named in quotes in those scripts' text. The last thousand
runs are kept in the project's state folder. "Where did this file come
from?" (`\` n W), on a figure, a CSV or any other file, opens a report.
It names the run that last wrote the file, and says whether the file is
still as that run left it. It lists what that run read, and whether each
file is the same now or has changed. Against the run before that wrote
the file, it shows what differs: the command, the commit, the variants,
each input's hash, and the file's own. When only the file differs, what
it depends on is something blit does not see. `blit.opt.build.provenance
= false` keeps no runs.

What the build prints is read for problems as it comes, on the terminal's
own reading thread (nothing per frame): GCC's and Clang's
`path:line:col: error: message` (and `warning`, `fatal error`; Clang's
message wrapped to the terminal's width onto the lines under it is
joined, but not the source line above the carets, which without line
numbers looks the same), CMake's
`CMake Error at path:line (command):` with the paragraph under it (one in
a file outside the project, as a module of CMake's own, is placed at the
first frame of its `Call Stack` in the project, saying where it was), make's
`path:line: *** message`, Python's tracebacks (the innermost frame in a
file of the program's own, with the exception) and its warnings, and
pytest's `path.py:line: AssertionError`, and the sanitizers' reports
(below). Colours are no matter, nor
Ninja's progress line written over itself; the same problem twice (a
header's, from each file that includes it) is one. A relative path is
taken from the folder the task runs in, or one make or Ninja says it
entered, or one `make -C` was told to go into: the one the file is in.
They fill the run's group in the side panel's Problems tab (above), F8
goes through them (and every other open run's), the status bar counts
all the open runs', and the Run button says how many its last run has:
`▶ Build (debug) · 3 errors` (warnings, when there are no errors). A run
that failed with no error in its output says so instead: `▶ make · failed
(exit 2)` on the Run button (with its warnings' count, if it has some),
`make · failed (exit 2)` over "no problem found in its output" in the
Problems tab (with warnings, "no error found in its output", over them),
and "make failed with exit code 2: no problem found in its output" from
F8, which then has nowhere to go; never "No problems" under a red button.
One whose program the shell could not find (its exit code 127) names it
instead: `▶ Build · failed (cmake is not installed)`, "cmake is not
installed on this Mac" (or on the host the folder is on) under its
heading in the Problems tab, "Build failed: cmake is not installed on
this Mac" from F8 and at the end of its tab, and "cmake is not installed"
on its row; a program behind `nice`, `env`, `timeout`, `taskset` or
`time` is named the same way. A file that is not there is said as that
(`failed (build/inventory is not there (not built yet?))`), and one that
cannot be run (126) as that (`failed (run.py cannot be run (not
executable; ...))`). A task or a run on this machine also finds the
programs blit finds by itself where they are installed though the PATH has
not got them (MATLAB in `/Applications`, Vivado in `/tools/Xilinx`): their
folders go after its PATH. On another machine, `~/.local/bin`,
`~/.cargo/bin` and the like go after the login shell's PATH there where
it has not got them. In the text they are marked as
the language server's problems are, in the split with the keyboard: a
wavy underline in the colour of the kind, from the column the tool gave
over the word there (the line's text, where it gave no column), and the
cursor's line's first error in words after it (the server's, where the
server has one on that line; `blit.opt.lsp.inline_diagnostics = false`
leaves the words out). A mark moves with its line as lines are put in or
taken out above it, and goes once its own line is changed: what the build
said of it no longer stands. A run's marks go with its problems: when
its tab is closed, or it runs again (and the next run in the shared
terminal closes the last one's tab). A compiler's notes (`note:`), the include chain before
its problem (`In file included from c.h:2`, GCC's lines of `from` under
it, Clang's a line each) and GCC's instantiation context (`In
instantiation of ...`, `required from here`) are that problem's notes, in
the Problems tab under it (where a chain comes just before a note, it is
the note's, and so the problem's). Validation messages (below) with no
place are listed under **No file**; one whose file is nowhere (Metal's
run-time `program_source` with no `.metal` file to be, below) is listed
and counted, and F8 says it without going anywhere. **Cmd+click**
on a `path:line` (or `path:line:col`, or Python's `File "path", line N`)
in any terminal tab opens the file there, in a split with text: a
relative path from the shell's folder, the folders the build went into,
or the one the terminal started in. A file that is not there is said so
("No file NAME"; on another machine, when its answer comes) and opens no
tab. While a wave tab is open, a simulation time there (`@ 306500000`,
`93.00 ns`) sets its cursor instead (Waves, below). Cmd+R in the
tab looks again by hand; with nothing found the tab says so, and how to
add a system (below). On another
machine (`ssh://`) the folder is looked at, and the tasks run, there.

A sanitizer's report, in a build's output or a run's, is a problem too:
AddressSanitizer's, LeakSanitizer's, ThreadSanitizer's and
MemorySanitizer's (`==4242==ERROR: AddressSanitizer: heap-buffer-overflow`)
at the first frame of its stack in the program's own files (not the
system's or the compiler's), saying what was wrong and what was read or
written ("READ of size 4"); each leak of a leak report is one of its own.
Every frame of its stacks is a note of it, under the line over each stack
("READ of size 4 thread T0", "allocated by thread T0 here"): a
ThreadSanitizer data race is one problem, with both accesses' stacks (and
where each thread was made). UndefinedBehaviorSanitizer's `path:line:col: runtime error:` lines are
read as they come. Each frame of a stack is a `path:line` to Cmd+click. A
bare file name in none of the folders tried (macOS's ASan symbolises with
`atos`, into `ring.cpp:16`) is the project's one file of that name, from
a list of the folder's files made on the reading thread the first time
one is needed (none when several have it).

A program a task, a run configuration or a terminal's build runs may
print **validation** messages, and each is a problem too. Vulkan's (on
Linux) come from the Khronos validation layer
(`VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation`), as it prints them
(`Validation Error: [ VUID-vkCmdDraw-None-08606 ] ...` with the message on
the lines under it; before layer 1.3.290 all on one line; after a
messenger's own words, as `validation layer: `) or as JSON
(`VK_LAYER_MESSAGE_FORMAT_JSON=1`). An error is an error, a warning or a
performance warning a warning; information is left out. The layer knows
the call, not where in the program it was made, so a Vulkan message has
no place in a file: it is listed under **No file**, without a line. GPU-assisted
validation (`VK_LAYER_GPUAV_ENABLE=1`) names the shader's own line when
the shader was built with debug info (`glslangValidator -g`): the problem
is at that line. Metal's (on the Mac) are its API validation's
(`MTL_DEBUG_LAYER=1`: the failed assertion, or with
`MTL_DEBUG_LAYER_ERROR_MODE=nslog` each logged one) and its shader
validation's (`MTL_SHADER_VALIDATION=1` with
`MTL_SHADER_VALIDATION_REPORT_TO_STDERR=1`, at the first frame of the GPU
stack). The same message again, as one said every frame (its objects'
handles aside), is the one row, its count at the row's end (`×120`), and
counted once on the Run button. Enter (or a click) on a Vulkan message's row
shows the spec's own statement of its VUID in a read-only tab: the VUID,
its command, the statement, and where it was read from. **Show the Vulkan
spec's statement of the picked problem's VUID** does the same for the row
picked, one with a place (a shader's line, where Enter goes) included.
Statements are read from Vulkan-Headers' `registry/validusage.json`: the
system's (`/usr/share/vulkan/registry`, `/usr/local` or `/opt/homebrew`'s,
`$VULKAN_SDK`'s, the newest `~/VulkanSDK`'s), else a copy of Vulkan-Headers'
own (tag v1.4.363) fetched once, the first time one is asked for, into
blit's data folder (`~/.local/share/blit/vulkan`); `BLIT_VALIDUSAGE` names
another file. Where the copy cannot be had blit says why: curl's own
words (a host it could not find, the server's status), or `curl is not
installed on this Mac`. It is indexed once, on a thread of its own, and statements
read from it there. Metal's messages have no such file: their row is what
there is.

The other tools a build runs are read too, each problem with the tool's
own code for it where it gives one (shown in brackets) and the other
places it names as notes:

- **Linkers and assemblers.** GNU ld's `undefined reference`, `multiple
  definition` (the first definition a note) and its other errors and
  warnings, at the source line the debug information names, else the
  object's source (CMake's `CMakeFiles/app.dir/src/a.c.o` is `src/a.c`; a
  bare `a.c` the project's one file of that name) with the function; macOS's
  ld's `Undefined symbols` and `duplicate symbol` listings, a problem for
  each symbol. collect2's `ld returned 1 exit status` and Clang's `linker
  command failed` are a problem only when no line of the linker's was. GNU
  as's `a.s:5: Error:` and `Warning:`.
- **HDL tools.** Verilator's `%Warning-WIDTH: a.v:3:5:` (code `WIDTH`; its
  `In instance` and other locations notes), Yosys's `a.v:3: ERROR:` and
  `Warning:`, Icarus's `syntax error`, `sorry:` and `error:`, vvp's
  `ERROR:`, `WARNING:` and `FATAL: a.v:12:` (from `$error`, `$warning`,
  `$fatal`), verible-verilog-lint's lines (its rule the code), Vivado's
  `ERROR: [Synth 8-439] message [path:line]` and `CRITICAL WARNING` (as
  warnings), nextpnr's `ERROR:` and `Warning:` (an `(on line 3)` at that line
  of the `.pcf` its command named).
- **Shader compilers.** glslang's `ERROR: a.frag:12: 'x' : message`, qsb's
  (glslang's, with no file: the one its command named), spirv-val's `error:
  line 12:` (its VUID the code, the instruction a note, the module its
  command named), Metal's run-time `program_source:12:5:` (the `.metal`
  file a command named, or the project's one `.metal` file), slangc's
  `a.slang(12): error 30015:`, DXC's and FXC's MSVC form `a.hlsl(12,5):
  error X3000:`, naga's diagrams (`┌─ a.wgsl:12:5` under the message, its `=`
  lines notes) and tint's `a.wgsl:12:5 error:` with its notes.
- **Python's tools.** Ruff's concise, full and pylint forms (its rules as
  warnings, `invalid-syntax` as errors), `ruff format --check`, pyright's
  `path:line:col - error:` (its rule the code, a message's lines joined) and
  pre-commit's failed hooks: the files a fixing hook fixed, and the
  `path:line:` lines a hook printed.

What names no file at all is listed under the tool's name (`ld`, `yosys`,
`nextpnr`, `vivado`): ld's `cannot find -lfoo`, Yosys's `ERROR:` with no
place (taken only after Yosys's banner or command, as a bare `ERROR:` line
is anybody's). Yosys's warnings that name no place are not listed. The
commands named are those make echoes, or Ninja shows under `FAILED:`.

A test framework's output is read too, from a task that runs a test
program: GoogleTest's (`path:line: Failure` and the expectation under it),
Catch2's (v3: `path:line: FAILED:` with the expression and its expansion),
doctest's (`path:line: ERROR: CHECK( x ) is NOT correct!` with its values,
and `path(line):` as it writes it for MSVC) and Unity's
(`path:line:test:FAIL: message`). Each failure is a problem at its place,
the test's name and what its framework said under it in the message
("Math.Breaks: Expected equality of these values: add(1, 2); Which is: 3;
4"). Each test's result goes to the [Tests tab](#tests) as it comes, and
their count (GoogleTest's `[  PASSED  ] 1 test.`, Catch2's and doctest's
`test cases: 3 | 1 passed | 1 failed | 1 skipped`, Unity's `3 Tests 1
Failures 1 Ignored`; CTest's own count when it ran them, theirs not added
to it) is what the run came to: "1 passed, 1 failed, 1 skipped".

So are sizes and timing. size's table (`text data bss dec hex filename`,
GNU's or arm-none-eabi's: the last file's row, or `-t`'s totals) comes to
"text 4 KB, data 4 B, bss 3 KB"; the linker's `--print-memory-usage`
table, where there is one, to "FLASH 4.1 KB / 256 KB (1.6%), RAM 3 KB /
64 KB (4.7%)". Each size says how much it grew or shrank since the same
task's last run that printed it ("+120 B"): kept in memory for the
session, so a run's first after blit starts has nothing to set itself
against. nextpnr's `Max frequency for clock 'clk': 122.73 MHz (PASS at
12.00 MHz)` (the last of its two, after routing) comes to "clk 122.7 MHz,
slack +75.19 ns", and Vivado's timing summary (its `WNS(ns) TNS(ns) ...`
table) to "WNS -0.842 ns, TNS -12.375 ns, WHS +0.124 ns". Timing that is
not met is a problem: nextpnr's clock that failed ("Timing not met: clock
'clk' at 122.73 MHz, 400.00 MHz asked for (slack -5.65 ns)"), an error
where nextpnr stopped for it (its `ERROR: Max frequency ...`), a warning
where it was let fail (`--timing-allow-fail`); Vivado's `Timing
constraints are not met.`, a warning, with its worst slack. Neither names a
place in the design: it is at the constraints file the output named
(Vivado's `Parsing XDC File [path]`, not an IP's own; nextpnr's `--sdc`,
`--pre-pack` or `--pcf`, as make echoes its command), else under the
tool's name, a file that is nowhere (as Metal's `program_source` above).
What a run came to shows on its task's row, and after the Run button's
words where that leaves the tabs beside it room (`▶ make test · 2 errors ·
1 passed, 1 failed`); it goes when the task runs again, and comes back as
the new run's output says it.

A task that flashes a board or programs an FPGA shows how far it has got
while it runs, read from the tool's output as it comes, the bar it is
redrawing in place included: OpenOCD's `program` (and Espressif's
`program_esp`), probe-rs's download, J-Link Commander's `loadfile`,
esptool's write-flash (each file of ESP-IDF's under way again from 0%),
openFPGALoader's loads into SRAM and flash, picotool's `load` (`Reboot ✓
· Program 52%` when `-f` rebooted the board into BOOTSEL first) and blit's
own copy of a `.uf2` to a boot ROM's volume, dfu-util's download, pyOCD's
`load`, STM32CubeProgrammer's (its lines saying the download is complete
and verified: its bar is not read), iceprog and ecpprog (into SRAM, or
the flash written and read back), and
Vivado's hardware manager (its steps: `Connect ✓ · Load`, and into the
FPGA's flash `Load ✓ · Erase ✓ · Program`, then `Boot`). The Run button reads the stage under way, its percent
and the bytes where the tool prints them (`■ Program 62% 12.0/22.0 KB`;
a click still stops it), and the task's row the stages done before it
(`Erase ✓ · Program 62% 25.0 KB`); both are drawn again only when the
stage or its percent changes. Where the side panel is too narrow for
the whole row, the stage under way and its percent stay: the stages done
are counted first (`flash · ✓ 2 · Program 62%`), then left out, then the
kind of work, then the stage's bytes. After, what it came to is kept on the row
and the button: `Flashed 40.2 KB in 1.8 s, verified` (the tool's own time
where it says one), `Loaded into SRAM in 2.1 s`, `Unchanged, verified`
(the tool found all of it there already, as Espressif's OpenOCD says), or,
for a failed or stopped one, where it stopped (`stopped in Program at
38%`). (The button has a third of the window at most: when
the whole does not fit, it has it without the time, `Flashed 40.2 KB,
verified`, else the words before the time, `Flashed 40.2 KB`.) A failure is a problem with the tool's own words
(`OpenOCD init failed: open failed`, `JTAG init failed with: unable to
open ftdi device`), placed at the program's name; where the tool goes on
after it (picotool's devices it saw, and its advice), that is a note on
the problem. Lattice's pgrcmd prints nothing documented: its return code
is said in Lattice's words after it (`pgrcmd: cable not detected (return
code -5)`). Whose output it is
comes from the task's command (or the command make echoes), and from the
tool's own first lines.

A Vivado build (batch or Tcl mode, `synth_design` to `write_bitstream`)
shows its stages the same way: `Synth`, `Opt`, `Place`, `Phys opt`,
`Route` and `Bitstream`, each begun at its `Command: ...` line and done at
its "completed successfully". The percent is the step under way among
the stage's (synthesis's `Start ...` steps, about 19; the other commands'
`Phase N ...`, Place's 5, Route's about 10), and the task's row has that
step's name after it: `Synth ✓ · Opt ✓ · Place 20% (Global Placement)`.
A build's `ERROR:` lines are problems at their file and line (the HDL
tools' reading), not at the program's name.

**Builds in the Tcl console's Vivado.** Vivado takes half a minute or
more to start. While the [Tcl console](#the-tcl-console) runs Vivado on
this machine, a task's `vivado -mode batch -source build.tcl` (written
in the task or run by its Makefile) is sourced in that session, which
has Vivado loaded already: what it had open is closed first (as a fresh
Vivado has nothing open), the script is sourced in the task's folder with
its `-tclargs` as `argv`, and the session goes back to its folder after.
The build's log comes in the task's terminal as it is printed (its first
line says the session builds it), with its progress, problems and results
as for any build, and an error in the script fails the task (exit 1). The
console says that a task's build is running in it; while one does, what
is typed there waits behind it. The task's command finds Vivado through a
stand-in `vivado` that blit puts first on its PATH: anything other than
a batch run with `-source` is the real vivado's, as is a build the session
does not take within five seconds. `blit.opt.fpga.warm_build` says when:
`"auto"` (the default) while a Vivado session runs, `"always"` also
starting one for a task whose command or Makefile names `vivado`, and
`"never"`. A task on another machine always runs its own Vivado.

Under **CMake** the tab has two rows of its own. **Build type**: Enter goes
from the project's own (what the build folder was configured with) to
Debug, Release, RelWithDebInfo, MinSizeRel and round. **Target**: Enter
lists the build folder's targets, as CMake's `help` target has them
(CMake's own, and one for each file, left out; with Ninja, whose `help`
has phony names alone, the executables `ninja -t targets` adds); the first, "all", builds
everything. CMake's tasks run with them: a configure is given
`-DCMAKE_BUILD_TYPE`, a build `--target` (and, with a type chosen, is
configured first, so that the folder has that type), and each task's row
shows its command as it will run. A preset's tasks keep the preset's
build type; a preset's build is given the target
(`cmake --build --preset debug --target app`). The targets are listed on
a thread of their own (on another machine, a round trip), and the
picker opens once they are.

**Choose the CMake configuration…** (Command search) makes one of the
project's build folders its active configuration: a configure preset (as
`cmake --list-presets` lists them, else as the presets files name them)
or a folder it was configured in. blit leaves a query of its own in that
folder for CMake's file API (`.cmake/api/v1/query/client-blit`), which
CMake answers at each configure; a folder configured before the query was
there is configured again at once, with its Configure task, so that it
does. From the answer, and kept per project until another is chosen:
clangd is given the folder's `compile_commands.json` (one written from
the answer into blit's cache when the folder exports none) and
`--query-driver` for its compilers, so a cross compiler's own headers and
target are clangd's too; the test list has that folder's CTest tests
alone; the assembly view takes that folder's commands first; each of its
executables has a **Run NAME** task under CMake, which F5 debugs; and the
Target row lists its targets from the answer, without running anything.

### C++20 modules

Module units (`.cppm`, `.ixx`, `.mpp`, `.cxxm`, `.ccm`) are C++ to the
editor. "Show the C++ module graph" (`\CU`) reads every source's module
declaration and imports (`export module math;`, `module math:ops;`,
`module math;` for an implementation unit, `import :ops;` as the module's
own partition) and lists each module with its interface, partitions and
implementation units, linked, and the files that import it; then any
cycle between modules (which the build cannot order) and any import no
unit in the project declares. `import std;` is said to need C++23 and a
standard library that ships it. "Go to the imported module" (`\CO`) opens
the interface the import at the cursor names. The project's dependency
model counts imports as it counts includes, so "Run the tests the change
touches" and the architecture views follow a module's importers. Where the
compile database builds modules (CMake's `.modmap` files, `-fmodule-file`,
a module unit's entry) and clangd is 19 or newer, clangd is started with
`--experimental-modules-support`, so that it understands the imports;
an older clangd is started as before. (Tested against a project clang 21
and CMake 4.2 build; clangd itself was not run with it here.)

### Profile-guided optimization and BOLT

"Build with profile-guided optimization (PGO, BOLT)" (`\CP`) takes the
run configuration's program, if a CMake build makes it, and in
`build-pgo` beside the source: builds it as it is in Release (the
baseline); builds it instrumented (`-fprofile-generate`) and runs it once
with the configuration's arguments as the training workload; builds it
again with the profile (`-fprofile-use`: clang's `.profraw` merged by
`llvm-profdata`, GCC's `.gcda` read in the same build folder, built
again); and on Linux, where `llvm-bolt` is installed, has BOLT instrument
that binary, runs it, and lays it out by what it saw. Each is timed on the
same workload (three runs, the median), and a page compares them against
the baseline. The compilers and generator are the build's own, from its
CMakeCache.txt. (Tested with GCC 16 and clang 21; BOLT was not available
to test.)

### One C or C++ file

"Compile this file" (`\Cc`) compiles the file in front alone, with its own
command from the compile database (the active CMake configuration's
first), in the output terminal as a build is: its problems are read into
the Problems tab, its notes under them. Nothing is written: the object goes
to `/dev/null` and no dependency file is made. A header is compiled
through a source that includes it (its chosen context, see "C and C++ with
clangd", else one the include index finds, else the source with its name),
and the run's title says which. The file is saved first. In Lua,
`blit.build.compile_command(path)` gives the same command as a table of
its words. "Show this file's
compile command" (`\Cm`) opens a read-only tab with the command as a shell
line (to copy), the folder it runs in, the database it came from and, for
a header, the source it was read through.

The run asks the compiler for its fixes (`-fdiagnostics-parseable-fixits`,
which GCC and Clang both take); a problem with a fix can then be fixed with
"Apply the compiler's fix" (`\Cf`), on the problem's line in the file or
on its row in the Problems tab. "Show the problem's line in the build
output" (`\Cr`) brings the output terminal to the line the problem was
read from, to see it as the compiler wrote it.

The standard library's types are given by the names code writes them with:
`std::string` for `std::__cxx11::basic_string<char, std::char_traits<char>,
std::allocator<char> >`, `std::vector<int>` without its allocator, libc++'s
`std::__1::` as `std::`. A problem with a long chain of template
instantiation notes ("required from", "in instantiation of") shows the
first and the last of the run and a row `⋯ N more "required from"` between;
Enter (or a click) on it shows them all. "Show the overload's candidates"
(`\Co`) opens a table of an overload resolution's candidates, from the
problem's notes: each one's signature, where it is declared and why it was
not viable; Enter on a row goes to the candidate.

"Merge the build's and the language servers' problems, or keep them apart"
(`\xb`) lists every problem in one list by file and line, each row tagged
with what said it (the run's name, or the server's name or source, such as
`clang-tidy`); a problem that the build and a server both say, on the same
line and in much the same words, is listed once (the build's). Again goes
back to the runs' groups.

When the build goes through ccache or sccache (a `*_COMPILER_LAUNCHER` in
the CMake cache, or the tool named in the command), a run's summary in the
Build tab ends with the cache's hits for that run, such as `ccache 41/45
hits (91%)`.

"Find the library that defines the undefined symbol" (`\Cs`), on a
linker's "undefined reference" (or with one among the problems), runs `nm`
over the build folder's objects and libraries and lists those that define
the symbol, each with the `target_link_libraries` line that would link it
(the target the failing file belongs to, and the target that makes the
library or object); Enter copies the line.

"Inspect an ELF file" (`\Ci`) shows the file in front, or one chosen, as a
table: its sections (address, size, type, flags), segments, the libraries
it needs and its functions and objects, largest first. "Compare two
builds' sizes…" (`\CI`) asks for two ELF files (the older first) and
lists each allocated section and each symbol whose size changed, the
largest change first; the notice says the change in all.

"Compare compilers' assembly…" (`\Cx`) asks for two compilers from
those on the PATH (`g++`, `clang++`, `gcc-14`, ...) and shows the
assembly each makes of the text in front (saved or not, a scratch buffer
too), side by side in splits to its right, with the file's own `-I`, `-D`,
`-std`, `-O`, `-m` and `-f` flags (`-O2` without one). "Add a compiler to
the comparison…" (`\CX`) adds a column: a compiler, then options of its
own after the file's (`-O3 -march=native`); the same compiler again with
other options compares those (`g++ -O0` beside `g++ -O3`). "Change the
compiler's options for the assembly…" in a column changes its options,
and "Remove the compiler from the comparison" (`\CR`) takes the column in
front out (with the file in front, one chosen). Each column is an
assembly tab of the file, as "Show the assembly" makes: made again when
the file is saved, and linked to it line by line; the cursor on a line of
one column marks the file's line and that line's code in every other
column.

### CMake's cache, variables and targets

"Show CMake's cache" (`\Ck`) shows the active configuration's
`CMakeCache.txt` as a table (name, value, type, whether it is advanced,
its help); Enter on a variable asks for a new value (`ON`/`OFF` for a
`BOOL`) and configures again with `-DNAME:TYPE=value` in the output
terminal. In a CMake file, "Show the CMake variable's value" (`\Cv`) shows
the cached value of the `${VARIABLE}` (or the name) at the cursor, and
"Work out the generator expression" (`\Cg`) works out the `$<...>` at the
cursor for the configuration's build type and this platform (`$<CONFIG>`,
`$<IF:...>`, `$<BOOL:...>`, `$<AND:...>`, `$<STREQUAL:...>` and the
like); what depends on a target's properties is left as written.

"Show the CMake targets and their sources" (`\CT`) lists each target's
sources with its type and what it makes; Enter opens the source. "Add this
file to a CMake target…" (`\CA`) adds the file in front to the
`target_sources`, `add_executable` or `add_library` call of the target
chosen, in the `CMakeLists.txt` nearest the file, on a line of its own
where the sources are one to a line, named from that file's folder.

A project with `conanfile.txt` or `conanfile.py` has a "Conan install"
task (`conan install . --output-folder=build --build=missing`, given `-s
build_type=` as the Build menu's type is), also "Install the Conan
dependencies" (`\Cn`); with Conan's CMake toolchain, the presets it writes
are offered as the other presets are. A project with `vcpkg.json` has each
configure given vcpkg's toolchain file when `VCPKG_ROOT` is set.

**Debugging the configure.** "Debug the CMake configure" (`\` C D) runs the
active build folder's configure (else `build`) under CMake's own
debugger (`cmake --debugger`, CMake 3.27 and later) as a debug session:
breakpoints in `CMakeLists.txt` and `.cmake` files stop it, its call
stack is the files and functions it is in, its variables (the cache's,
the directory's, a target's properties) are read as a program's are, and
it is stepped and continued as one is. cmake's own output goes to the
Debug console as it configures.

### The assembly beside the file

"Show the assembly beside the file" opens a read-only tab in a split to
its right with what the compiler makes of the file (C, C++, Objective-C,
and what a `compile_commands.json` has a command for): the file's own
command, from a `compile_commands.json` in its folder, one above it, or a
`build*` folder of one or a folder in that (a preset's `build/debug`; the
one a `.clangd` beside it names first), with `-S -g` and its object, its dependency files
and link-time optimization left out; with none, `cc` or `c++ -O2`. The
compiler runs in the background, and its output is read on a thread of
its own (a large file's is many megabytes). Shown are the code's labels
and instructions, each instruction's name and then its operands, its
comment quieter; the directives, the debug information's sections and
the compiler's own labels for them are left out. Each time the file is
saved, it is made again. A file that does not compile shows the
compiler's errors instead.

The two are linked: with the cursor in the file, the instructions of its
line are marked in the assembly, and the first of them is brought into
view; with the cursor in the assembly, its line of the file is marked and
brought into view. (Instructions of an inlined function from a header are
of the header's lines, so none of the file's.) The command again, from
the assembly, goes back to the file.

C++'s names are demangled as the source writes them ("Show the
assembly's names mangled or demangled" switches). "Change the compiler's
options for the assembly…" adds options of your own after the file's
(`-O3 -march=native`), kept for the file until changed. "Show the file
preprocessed beside it" opens what the preprocessor makes of it (`-E`, the
same command), linked to the file line by line as the assembly is, by its
line markers, which are taken out.

**Throughput.** "Analyze the throughput of the selected instructions
(llvm-mca)" (`\` C M) gives LLVM's machine-code analyzer the instructions selected
in the assembly tab (with none selected, the block the cursor is in, from
its label to the next), or, from the file, the instructions of its
selected lines (with none selected, the cursor's line), once the assembly
is shown beside it. They are modelled
for the CPU the file's command builds for (its `-mcpu`, `-march` or
`-mtune`; `native` where it builds for this machine; for an Arm
Cortex-M's, an AArch64's or a RISC-V's command, that target), a hundred
iterations of them. What it comes to is said (cycles an iteration, the
best it could be, instructions a cycle, and what holds it back most: a
dependency on a register or memory, or a busy unit), and its whole
report opens in a tab: the resources each instruction uses, its
bottlenecks, and a timeline of the first iterations. llvm-mca is looked
for on the PATH, with its version after its name too (`llvm-mca-21`).
An ESP32's Xtensa is not one llvm-mca models, and is said so.

### The ISA beside a HIP file

"Show the assembly beside the file" on a HIP file (a `.hip` file, or one
whose command compiles HIP: `-x hip`, an `--offload-arch`, hipcc or
amdclang++ as its compiler) opens its **ISA tab**: the GPU's code alone,
for one architecture, named in the tab's title (`ISA: kernels.hip
(gfx90a)`). The file's command is made device-only for it
(`--cuda-device-only --offload-arch=gfx90a -S -g`, its `-fgpu-rdc` left
out) with clang's resource remarks asked for
(`-Rpass-analysis=kernel-resource-usage`); hipcc is looked for in ROCm's
folders too (`$ROCM_PATH/bin`, `/opt/rocm/bin`). The architecture is
`blit.opt.gpu.arch` in init.lua where it names one, else the first of
those chosen to build for (below), else the command's first; a command
that names none is compiled for `native`, clang's own look at the
machine's GPU, and on a machine with none the tab says so and what to
set. As with the assembly, it is made again each time the file is saved,
and its lines and the file's are linked both ways.

"Show a program's GPU code (ISA)…" does the same for a built program (or
a code object, or a library), on the machine it is on: its code objects
listed (`clang-offload-bundler --list`, or the `.hip_fatbin` section's
bundle), the first's (or `blit.opt.gpu.arch`'s) taken out and
disassembled with its source lines (`llvm-objdump -d -l`), its kernels'
counts from its AMDGPU metadata (`llvm-readelf --notes`): what actually
ran, ROCm's LLVM programs found in `/opt/rocm/llvm/bin` when not on the
PATH.

**Triton kernels.** "Show a Triton kernel's GPU code…" (`\dgT`) lists
the kernels in Triton's cache (`$TRITON_CACHE_DIR`, else
`~/.triton/cache`), newest first, by name, architecture, the Python file
and line they were written at, and warps. The one chosen opens as an ISA
tab beside its Python file: Triton's AMDGCN assembly (the `.amdgcn` it
keeps), each instruction tied to the Python line it came from (its
`.loc`), with the same kinds, labels and keys as a HIP file's. Triton
compiles a kernel on its first call, so the program has to have run
once. A kernel compiled for an NVIDIA GPU (its PTX) is said to be one.
(Tested with a cache written as Triton 3 writes it on ROCm, not with
Triton itself.)

**Each kernel's registers and memory.** A kernel's heading in the tab has
its counts after it, and its definition in the HIP file has them as a
label at the end of its line (the remarks of the device-only compile, or
of a build whose output has them: a compile given
`-Rpass-analysis=kernel-resource-usage` prints them, and the build's
are read when it ends):

```
_Z5saxpyifPKfPf:   ; VGPR 4 · SGPR 18 · LDS 0 B · scratch 0 · occ 16
```

- **VGPR**, **AGPR** and **SGPR**: the vector registers (a lane's), the
  accumulation registers MFMA keeps its results in, and the scalar
  registers (the wave's) the kernel takes. Each wave is given its VGPRs
  in steps (8 on gfx90a and later), so 65 costs as much as 72.
- **LDS**: the bytes of `__shared__` memory a work-group takes.
- **scratch**: bytes of a lane's private memory in VRAM: what did not fit
  in registers (an array indexed at run time, a large local, a spill).
- **spills**: VGPRs and SGPRs spilled (`spills 33v/0s`), each a store and
  a load to scratch where a register would have done.
- **occ**: the occupancy the compiler worked out: the waves a SIMD can
  hold of this kernel, at most 8 (CDNA 2 and 3) or 10 (GCN, CDNA 1) or 16
  (RDNA). Fewer waves hide less of each other's memory waits.

A kernel that spills or uses scratch has its label in the warning's
colour, in the tab and in the file: the **spill warning**, the one to
look at first when a kernel is slower than its arithmetic says. Where
the counts come from a program's metadata there is no occupancy (the
metadata does not say it): the occupancy calculator (below) works it out.

**The instructions.** Each instruction is its name and its operands, its
comment quieter. The line the cursor is on has a note beside it saying
what its instruction does, in a sentence (`s_waitcnt`: "Waits until few
enough memory operations are still outstanding…"); **K** says all of it,
with what its family has to say of its forms (`_dpp`: an operand read
from another lane). blit has words for the families of CDNA's and RDNA's
instructions: waits and barriers (`s_waitcnt` and its counters, RDNA 4's
`s_wait_*`, `s_barrier`), branches and the exec mask (`s_cbranch_execz`,
`s_and_saveexec`), scalar memory and ALU (`s_load`, `s_mov`, `s_cmp`),
the vector ALU (`v_add`, `v_fma`, `v_cndmask`, `v_cmp`, `v_cvt`,
`v_readfirstlane`, `v_mbcnt`, the shifts and bit operations), the
matrix cores (`v_mfma`, `v_smfmac`, `v_wmma`, `v_accvgpr_*`), LDS
(`ds_read`, `ds_write`, their RDNA names `ds_load` and `ds_store`, the
atomics, `ds_bpermute` and `ds_swizzle`), and global, buffer, flat and
scratch memory (`global_load`, `global_store`, `global_atomic`,
`buffer_load`, `buffer_store`, `flat_load`, `scratch_load`). An
instruction of no family it knows gets no note. `blit.gpu.insns` in
init.lua gives words of your own, by the start of the instructions'
names (the longest that fits wins, yours before blit's):

```lua
blit.gpu.insns.v_mfma_f32_32x32x8 = "Our GEMM's inner step: 64 cycles, 4 in flight hide it."
blit.gpu.insns.s_sleep = "The spin-wait in our queue's back-off."
```

**Keys in the tab** (in Vim's Normal mode, or any time without it):

- **t** tones each kind of instruction in a colour of its own: the
  vector ALU, scalar memory, vector memory, LDS, the matrix cores,
  branches and waits, so that a loop's loads and its waits stand out.
- **a** compiles it for the next architecture the file's command names
  (`--offload-arch=gfx90a,gfx942`); for a program, the next of its code
  objects.
- **d** compares it with the next architecture's: a tab of the two as a
  diff, each with its registers numbered afresh (below).
- **K** what the instruction does, and with a profile of PC samples
  shown, its stalls.
- **]s** and **[s** the next and the previous hottest instruction, by PC
  samples.

**PC samples beside the instructions.** With a profile of GPU PC samples
open (rocprofv3's, the Profile tab's *GPU PC samples*) or a thread
trace's instruction statistics (`rocprofv3 --att`), each instruction has
columns before it: its share of the samples (and a bar of it), how many
of its samples issued, and the reason most of them stalled
(`waitcnt`, `arbiter not win`, `ALU dependency`). An instruction with a
twentieth of them or more is in the warning's colour. K on one says each
reason's count and how many issued; on a line of no single instruction,
its source line's instructions together.

**Comparing.** Two builds of a kernel seldom differ in their registers
alone, and a diff of them as they are is all register names. These
compare the code with each function's registers numbered in the order
they are first used (`v12` becomes `v0`, `s[4:5]` becomes `s[0:1]`), its
local labels likewise, branch offsets and comments left out, so that only
the instructions that changed are marked:

- "Compare the ISA with its build before": the ISA tab in front against
  what it was before it was last made (the file saved since, or other
  options given).
- "Compare two kernels of the ISA…": two of its kernels chosen, the
  second against the first (a template's two instances, or a kernel and
  its rewrite).
- **d** in the tab: against the next architecture's.

**The occupancy calculator.** "Work out a kernel's occupancy…" asks for a
line such as `gfx90a vgpr=128 agpr=0 sgpr=40 lds=16k group=256`,
already filled in with the kernel at the cursor of an ISA tab (or of a
HIP file with its labels) and its architecture; any of it can be changed
to ask "what if" (fewer VGPRs, another work-group size, another GPU).
Its answer, in an *Occupancy* tab: how many waves a SIMD and work-groups
a CU (a WGP on RDNA) run at once, which resource limits them (VGPRs,
SGPRs, LDS or the waves themselves), each resource's own limit and what
it is given (VGPRs in their steps, LDS in blocks of 512 bytes), then the
most VGPRs that allow each count of waves and the most LDS that allows
each count of work-groups, the kernel's own place in each marked. The
limits are those AMD documents for each architecture (and LLVM's AMDGPU
backend uses): wave64 and 512 registers a lane, VGPRs and AGPRs
together, from gfx90a on; gfx908's 256 AGPRs apart; RDNA's 1024 or 1536
VGPRs a lane in wave32 (half that in wave64) with SGPRs that do not
limit; LDS 64 KB a CU (160 KB on gfx950, 128 KB a WGP on RDNA). "Show the
GPU architectures' figures" lists each architecture blit knows (gfx906
to gfx950, gfx1030 to gfx1201) with its family, wave size, SIMDs,
waves, registers, LDS and the products that have it, and under them
rocminfo's view of the project machine's GPUs (compute units, clock,
wave size, waves a CU, LDS, the largest work-group), their architectures
marked in the list.

"Run the static analyzer on the file" and "…on the project" (every file
the `compile_commands.json` has) run Clang's (`--analyze`) where the
compiler is Clang, else GCC's (`-fanalyzer`), in the output terminal: its
warnings are problems, each step of the path it found a note under its
warning.

"Read the optimisation remarks…" reads a Clang `-fsave-optimization-record`
file (`.opt.yaml`), or every one in a build folder (a HIP program's
device's among them, by its GPU): what the optimiser did not do (an
inlining it missed, a loop it did not vectorise) as warnings at their
places, its pass as their code; and every remark, done or not, as a table
by pass.

```lua
-- In init.lua: a system of your own (files that say it is there, its tasks).
blit.build.add("Cargo", {
  detect = {"Cargo.toml"},             -- or function(root, files) return true end
  tasks = {
    {name = "Build", cmd = "cargo build", default = true},
    {name = "Test", cmd = "cargo test"},
    "cargo clippy",                     -- a command alone is its own name
  },                                    -- or function(root, files) return {...} end
  first = false,                        -- true: before the built-in ones
})
blit.build.remove("Autotools")          -- a built-in one (or your own) not looked for
blit.map("n", "<leader>t", function() blit.build.run("Test") end)
```

`files` is the folder's entries (`{name =, type = "file" | "dir"}`). A
task's `cwd` (relative to the folder) is where it runs, and its
`problems` which of init.lua's patterns (below) its output is read with.

### Patterns of your own

A tool whose messages blit does not read is init.lua's to describe, with
`blit.build.matcher(name, spec)`: a [Lua pattern](https://www.lua.org/manual/5.4/manual.html#6.4.1)
for its lines, and which of the pattern's captures (by number, from 1)
are the problem's `file`, `line`, `col`, `severity`, `message` and
`code` (the tool's own name for it). `file` may instead be the one file
every problem is in (for a tool that names none), and `severity` how bad
each is (`"error"`, the default, or `"warning"`); a captured severity is
an error when it says error, fatal or fail (or is `E` or `F`), a warning
when it says warn (or is `W`), and anything else (`Note`, `UVM_INFO`) is
no problem at all, so that the line is left to the next pattern. With no
`message` the line is the message. `next` is a pattern for the lines
after the first that go on with it (as many as 16): what they capture
fills in what the first did not (a simulator's message, with its file
and line on the line under it), and their `message` goes after the
first's; a problem no line gave a file to is none. The patterns are
made ready once, when init.lua runs (a pattern that is not one is said
so there), and run on the thread that reads the output, before the
built-in kinds, in the order they were given; a line taken by one is
read no further. A line without the pattern's plain text (`"** "`
below, or `UVM_`) costs a search for that text, so a pattern with some is
cheap. A task's output is read with all of them, unless the task names
some (`problems = {"questa", "uvm"}`, in `blit.build.add` or
`.blit/run.json`) or none at all (`problems = "none"`: nothing in its
output is a problem, the built-in kinds' included).

These are for the commercial simulators, which blit does not read itself:

```lua
-- Questa and ModelSim: "** Error: tb.sv(12): (vlog-2730) Undefined variable: 'x'."
-- (also "** Error (suppressible):", and "# ** Error:" in vsim's transcript)
blit.build.matcher("questa", {
  pattern = "^#? ?%*%* (%a+)[^:]*: ([^:(]+)%((%d+)%): (.*)$",
  severity = 1, file = 2, line = 3, message = 4,
})
-- Its run-time messages, the place on the line under them:
-- "# ** Error: Assertion error." then "#    Time: 50 ns ... File: tb.sv Line: 12"
blit.build.matcher("questa-run", {
  pattern = "^# %*%* (%a+): (.*)$", severity = 1, message = 2,
  next = {pattern = "^#%s+Time: .- File: (.-) Line: (%d+)", file = 1, line = 2},
})
-- Xcelium: "xmvlog: *E,UNDIDN (./tb.sv,12|5): 'x': undeclared identifier [12.5(IEEE)]."
blit.build.matcher("xcelium", {
  pattern = "^%w+: %*(%u),(%w+) %(([^,]+),(%d+)|?(%d*)%): (.*)$",
  severity = 1, code = 2, file = 3, line = 4, col = 5, message = 6,
})
-- UVM (any simulator): "UVM_ERROR ./tb.sv(42) @ 100: uvm_test_top.env [SCBD] got 3, expected 4"
blit.build.matcher("uvm", {
  pattern = "UVM_(%u+) ([^%s%(]+)%((%d+)%) @ [^:]*: [^%[]*%[([^%]]+)%] (.*)$",
  severity = 1, file = 2, line = 3, code = 4, message = 5,
})
```

**Porting CUDA.** A task that runs `hipify-clang --print-stats` has its
statistics in a *HIPIFY statistics* tab when it ends (the one tab, filled
again by the next such run): references converted and not, for each file
and all of them, then by API, by kind and by name, those not converted
first. What hipify-clang could not convert it says as clang's warnings,
which are problems at their places as any compiler's are.

"Port the file from CUDA (hipify, shown first)" ports the file in front
with hipify-perl (else hipify-clang) on its machine, and shows what it
would make of it as a diff against the file, in a *HIPIFY* tab, before
anything is changed; in that tab **a** applies it to the file (one change,
which undo takes back as one) and **w** writes it beside the file as
`NAME.hip` and opens that. Either way the result is linted. The file must
be saved first, as hipify reads it from disk.

hipify converts names; it leaves what CUDA's code assumes of the
hardware, which on AMD's GPUs is wrong without a word: a warp is 32
lanes, where a CDNA wavefront is 64. "Look for CUDA's assumptions in the
file (porting lint)" finds them in the file in front, as warnings in the
Problems tab under *Porting lint*, each with its code:

| code | what | why it is wrong on a wave64 GPU |
| --- | --- | --- |
| `warp-32` | `__shfl*(…, 32)` with a width of 32; `WARP_SIZE 32`; `warpSize == 32` | shuffles within each half of the wave; the wave is not 32 |
| `lane-mask` | `0xffffffff` as a `*_sync` or ballot mask | leaves lanes 32 to 63 out; HIP's masks are 64 bits |
| `lane-math` | `threadIdx.x % 32`, `& 31`, `/ 32`, `>> 5` | the lane and the warp's number for a warp of 32 (`% warpSize`, `__lane_id()`) |
| `mask-32bit` | `unsigned int m = __activemask()` (or `__ballot`) | the mask is 64 bits: its top half is lost |
| `popc-32` | `__popc` or `__ffs` of a mask | count 32 bits of it (`__popcll`, `__ffsll`) |
| `compute-capability` | `prop.major`, `prop.minor` | the GPU's own version (9.0 for gfx90a), not a CUDA compute capability (`gcnArchName`) |
| `cuda-arch` | `__CUDA_ARCH__ >= 700` | not defined for AMD's GPUs: the branch is left out (`__HIP_DEVICE_COMPILE__`) |

Comments are left out; each kind is said once a line.

### The project's ROCm and GPUs

blit keeps a few GPU choices for each project (in its cache, by the
project's folder, until changed), and lays the variables they make over
the project's environment (under [Language servers](#language-servers)): its tasks and
builds, Run, Debug and Profile, the tests, its terminals and clangd all
have them.

- **"Choose the project's ROCm…"** lists the ROCm installs on the
  project's machine (`$ROCM_PATH`, `/opt/rocm`, each `/opt/rocm-*`, ROCm
  10's `/opt/rocm/core-*`), each with its version (its `.info/version`,
  else its folder's name) and where a link really goes. The one chosen
  is pinned: `ROCM_PATH`, `HIP_PATH`, `HIPCXX` (its
  `llvm/bin/clang++`, CMake's HIP compiler), its folder first in
  `CMAKE_PREFIX_PATH`, and its `bin` and `llvm/bin` first on the PATH, so
  that its hipcc, clang, rocgdb and rocprofv3 are the ones found. clangd
  is started again with them (clang finds ROCm's device libraries by
  `ROCM_PATH`). *None pinned* takes them away.
- **"Choose the GPU architectures to build for…"** offers the project
  machine's GPUs (rocminfo's agents, else `amdgpu-arch`'s), each
  architecture blit knows, or several typed (`gfx90a;gfx942`). They are
  given each CMake configure the Build tab runs as
  `-DCMAKE_HIP_ARCHITECTURES` and `-DGPU_TARGETS` (ROCm's libraries' own
  name), after its CMake options (so a build configures again with
  them), and builds that are not CMake's as `HIPARCHS`,
  `HIPCC_COMPILE_FLAGS_APPEND` (`--offload-arch=` each, which hipcc adds
  to every compile) and `PYTORCH_ROCM_ARCH`. The first is the ISA tab's
  architecture where `blit.opt.gpu.arch` names none.
- **"Switch clangd between the host's and the GPU's view of HIP files"**:
  clang compiles a HIP file twice, once for the host and once for each
  GPU, and clangd reads it as the host's compile does, so code under
  `#if __HIP_DEVICE_COMPILE__` (or a `__gfx90a__` branch) is greyed out
  and a device builtin's misuse goes unseen. Switched, clangd is given its
  database with each HIP command made the GPU's compile alone
  (`--cuda-device-only --offload-arch=`, the first architecture chosen
  above, else `blit.opt.gpu.arch`, else the command's first), and
  restarted; switched again, the host's. The database is the active CMake
  configuration's, else the project's own `compile_commands.json` (or
  `build/`'s).
- **"Choose the GPUs the runs see…"** lists the project machine's GPUs
  (rocminfo's), all of them, or several typed (`0,2`); in the Machine
  tab, **Enter** on a GPU's line chooses it alone, and Enter on it again
  all of them. The runs then have `ROCR_VISIBLE_DEVICES` (ROCm's own
  filter, by the GPUs' numbers on the machine) and `HIP_VISIBLE_DEVICES`
  and `CUDA_VISIBLE_DEVICES` numbering what is left from 0, so that a
  program that asks for device 0 gets the GPU chosen; the Machine tab's
  GPUs heading says which.

**Memory accesses (Omniprobe).** "Check the GPU kernels' memory
accesses (Omniprobe)…" asks for the program and its arguments (the Debug
tab's, else the one the build made) and runs it under AMD Research's
[Omniprobe](https://github.com/AMDResearch/omniprobe) memory analysis
(`omniprobe -i -a MemoryAnalysis -t json`) as a task, in the program's
folder. Omniprobe swaps each kernel for an instrumented copy that reports
every access's addresses, so the program is built with its pass plugin
(`-fpass-plugin=OMNIPROBE/lib/plugins/libAMDGCNSubmitAddressMessages-rocm.so`)
and `-g`; a program built without it gets no kernel instrumented, and is
said so. As it ends, each line that wastes something is a warning in the
Problems tab under *Omniprobe: memory accesses*, at its line and column: a
global access not coalesced (`uncoalesced`: "it uses 65,536 cache lines
where 2,048 would do (32×)", a strided or scattered index) and an LDS
access with bank conflicts (`bank-conflict`: lanes waiting on the same
bank), the same line in several dispatches of a kernel summed. A report
opens too (the project's state folder, `gpu/memory-accesses.md`): the
findings, the worst first, then each dispatch's accesses with their cache
lines and runs. "Open an Omniprobe report of the GPU's memory accesses…"
reads a JSON report written before. Omniprobe's device code knows AMD's
data-center GPUs (gfx90a, gfx942: an MI200 or MI300), not the Radeon ones,
and needs a ROCm it supports (7.2 ran it; 10.1 instrumented no kernel).

`\dg` in the command menu has these: `R` ROCm, `a` the architectures,
`p` clangd's view, `g` the GPUs, and `o` the occupancy calculator, `s`
the architectures' figures, `c` and `k` the ISA compared, `H` hipify
shown first, `L` the porting lint, `M` Omniprobe's memory accesses (`O`
opens a report), `S` a sweep, `l` a value in each lane.

### Problems from a file

**Read the problems from this file…** (in the command search) reads a
file a tool wrote into the Problems tab, as a group of its own under the
file's name after the open runs' (the box that opens files starts at the file in front,
so a SARIF file open in a tab is Enter away; the file is read on a
thread of its own, here or on another machine). It may be:

- **SARIF 2.1** (`g++ -fdiagnostics-format=sarif-file`,
  `clang --analyze --analyzer-output sarif`, Verilator's
  `--diagnostics-sarif`, cppcheck, clang-tidy): each result at its first
  location, its rule as its code, its level as how bad (a `note` result
  is a note of the one before it, as GCC writes them), and its related
  locations (GCC's include chain among them) and code flows (the
  analyzer's path) as its notes. A relative path is from its
  `originalUriBaseIds` folder when the file is there, else from the
  folder of the file read (one made on another machine, or in CI).
- **GCC's JSON diagnostics** (`-fdiagnostics-format=json` and
  `json-file`, GCC 15 and before): each diagnostic, its option as its
  code, its children (and a `note` after it) as its notes; paths from
  the file's folder. A build's log of them (an array for each file
  compiled, make's lines between) is read too.
- **a macOS crash report** (`.ips`): the crash at the program's own
  frame, as an error, why it crashed (the exception, the signal, the
  address) as its message, and the crashed thread's frames as its notes.
- **a folder**: every SARIF file and optimisation record in it, at once.
- **anything else**, a log (a run in tmux, a CI step's, a Vivado log),
  read as a build's output is, from the log's folder.

The bottom line says what it was read as and how many it had. Another
file read, or the next run, takes their place.

### MISRA C

**Check the packages for known vulnerabilities** (`\ x v`) runs
`osv-scanner` over the project, which reads every lockfile it knows
(requirements.txt, poetry.lock, uv.lock, package-lock.json, Cargo.lock,
go.sum and others) and asks OSV's database; without it, `pip-audit` over
the project's requirements files (else its pyproject.toml), which asks
PyPI's. A pinned requirements file is checked as it is; one with ranges is
resolved by pip-audit first. Each advisory is a row of the Problems tab
at the line that names its package, with its CVE and the versions that
fix it, and a page lists them by package, each linked to its page on
osv.dev. Both need the network. (pip-audit's report is a real one's;
osv-scanner's is the shape its documentation gives, not yet checked
against a run.)

**Check the code against MISRA C (cppcheck)** (`\ x C`) runs cppcheck's
misra addon over the project as a build runs: over its
compile_commands.json (the active CMake build's, else `build/`'s or the
folder's, as ESP-IDF, STM32CubeMX's CMake projects and the Pico SDK
write it), else over the folder. Vendor folders and builds are left out,
and so are their findings in headers: `Drivers` and `Middlewares`
(STM32Cube's HAL and middleware), `managed_components`, `pico-sdk`,
`CMSIS`, `third_party`, `vendor`, `external`, and `build*`. Each
finding goes into the Problems tab under its rule (`misra-c2012-10.4`),
and once cppcheck ends a page lists them by rule, in the rules' order:
how many, where the first is, in how many files, and what the rule
says.

cppcheck can't print a rule's words without MISRA's own rule texts,
which come with the MISRA C PDF and can't be shipped with blit. Put them
in `misra.txt` (or `misra_rules.txt`, `.misra.txt`) in the project, as
cppcheck's `misra.py --rule-texts` reads them, or name the file in
`BLIT_MISRA_RULES`; blit writes the addon's JSON for it. A deviation is
kept with the code as `// cppcheck-suppress misra-c2012-R.N` on the line
before (cppcheck is run with `--inline-suppr`), or in
`cppcheck-suppressions.txt` (or `.cppcheck-suppressions`) in the
project, which blit passes as `--suppressions-list`. cppcheck isn't a
certified checker, and its addon covers most of MISRA C:2012's rules,
not all of them. Install cppcheck from your package manager; its misra
addon comes with it.

### The folder's own tasks

Commands of the project's own (flash the board, program the FPGA, run
the simulation) live beside it in `.blit/tasks.json`, read with the rest
when the folder is looked at (Cmd+R in the Build tab looks again). They
are the Build tab's first tasks, under **Tasks**:

```json
{ "tasks": [
  { "label": "Flash", "command": "esptool.py --chip esp32s3 write_flash 0x0",
    "args": ["build/app.bin"], "kind": "flash" },
  { "label": "Program", "command": "openFPGALoader -b basys3",
    "args": ["build/${fileBasenameNoExtension}.bit"], "kind": "program" },
  { "label": "Simulate", "command": "make sim TOP=${word}", "cwd": "sim",
    "env": { "SEED": "7" }, "long": true, "kind": "simulation" }
] }
```

(A list of tasks alone, as Zed writes it, is read too.)

- `label` and `command` are needed: the command is a line for the shell,
  as written.
- `args`: words put after it, each one word whatever is in it (quoted as
  it needs).
- `cwd`: the folder it runs in, from the project's; `env`: its
  environment, on top of blit's; `problems`: the patterns its output is
  read with, as a task's (above).
- `long`: see below.
- `kind`: the kind of work it is: `flash`, `program` (an FPGA),
  `synthesis`, `simulation` or `gpu-profile`, shown on its row before its
  command (and given to `BuildStart` and `BuildDone`). A task whose
  command runs Verilator (`verilator --binary`, or the program it built,
  `obj_dir/Vtop`), Icarus (`iverilog`, `vvp`), SymbiYosys (`sby`) or
  Vivado's xsim (`xvlog`, `xelab`, `xsim`) is a `simulation` without
  saying so; as a run of one ends, the waves it
  wrote open (see [Waves](#waves)).

A file that is not JSON, a task without its `label` or `command`, or a
`kind` that is none of those is said, as for `run.json`.

**Variables** in a command or its arguments are put in as it runs:
`${file}` (the file in front, or, with a terminal in front, the first
split's file), `${fileDirname}`, `${fileBasename}`,
`${fileBasenameNoExtension}`, `${line}` (the cursor's, from 1), `${word}`
(the word at the cursor), `${selection}` (what is selected; empty when
nothing is) and `${workdir}` (the project's folder). In a project on
another machine the paths are the ones there. Each is quoted for the
shell as the place it is in needs: bare, it is one word (a name with
spaces or quotes in it stays whole); inside `'...'` or `"..."` it is
part of that string. `\${file}` and names that are not these
(`${HOME}`) are left for the shell.

**A long task** (`"long": true`: a simulation, a synthesis, a GPU
profile) has an output tab of its own beside the other runs' terminal:
the next run does not end it or take its place, its row keeps
saying how it goes, and its problems keep their group in the Problems
tab. While it runs the Run button and its row show its time
(`■ Stop Simulate 1:23`, "running… 1:23"), drawn again when a line comes
or once a second while blit is in front (nothing ticks behind another
window). Once it has run more than 10 s, anything that would end
it asks first: Stop, running it again (its last run's tab goes with
it), closing its tab or quitting.

**Events** for init.lua: `BuildStart` as a task of the Build tab starts,
`BuildDone` as it ends. The pattern is matched against the task's name,
and `e.data` has `name`, `kind` and `command`, and for `BuildDone` also
`status` (the exit code; -1 for a run whose tab was closed while it ran,
which ends it with no code to give), `errors`, `warnings`, `stopped` and
`seconds`:

```lua
blit.on("BuildDone", { pattern = "Flash" }, function(e)
  if e.data.status == 0 then blit.notify("Flashed in " .. string.format("%.1f s", e.data.seconds)) end
end)
```

### Run configurations

What to run, with what, lives beside the project in `.blit/run.json`
(made with one to fill in by "Edit the run configurations"; saving it
reads it again):

```json
{ "configurations": [
  { "name": "orbits", "program": "build/orbits",
    "args": ["--steps", "100"],
    "env": { "ORBITS_LOG": "debug" },
    "cwd": ".",
    "build": "Build" }
] }
```

A Python module is run as `python -m` runs it: `"module": "pkg.tool"` in
place of `program` (with the [project's Python](#the-projects-python);
under F5, debugpy's `-m`).

`program` and `cwd` are from the project's folder (in a project on
another machine, a whole path for `program` is one there, and it runs
there); `args` may also be one
line (`"--steps 100"`), split as a shell splits it; `build`, a task of
the Build tab's to run first, may be left out; `problems` names the
patterns its output is read with, as a task's (above); `crash`, a
firmware's own panic format (see "Crash dumps decoded").
`envFile` names a file of variables (`.env`'s lines: `NAME=value`,
`export`, `#` comments, quoted values) from the project's folder, read
each time the configurations are, under `env` (which wins); one that is
not there is a problem in `.blit/run.json`. VS Code's `launch.json` may
have one too.

**Run with arguments…** (in the command search, `\ra`) runs the
configuration chosen with other arguments, once: it lists those it was run
with last (the configuration's own among them) and "New arguments…", which
asks for a line of them (split as a shell splits it). Its `build` runs
first, as for Run. The last twelve of each configuration's are kept in the
folder's session.

They are the Build tab's first tasks, under **Run**, and the first is the
Run button's: Cmd+Shift+B runs its `build` task, then, if that went well,
the program, in the output terminal. The one chosen is also what
**Debug** (F5) and **Profile** run, with its arguments, folder and
environment (given to the debugger, which the program inherits; to perf
through `env`, to Instruments with `--env`), and the environment the
tests run with.

How F5 debugs it is its `debug`, where it has one (all of it may be left
out):

```json
{ "name": "orbits", "program": "build/orbits", "build": "Build",
  "debug": {
    "adapter": "gdb",
    "arguments": { "stopAtBeginningOfMainSubprogram": true },
    "after": ["set print pretty on"],
    "console": "terminal" } }
```

- `adapter`: the debugger. `"lldb-dap"` or `"gdb"` (`gdb -i dap`, 14 or
  later) for that one, wherever the machine has it; `"debugpy"`; or a
  command line of your own, run by the shell as written
  (`"arm-none-eabi-gdb -i dap"`, or a list of its words). Left out: the
  machine's own, as above.
- `request`: `"launch"` (the default: blit starts the program) or
  `"attach"` (to what `arguments` name: a process, a gdb server; Shift+F5
  then lets it go rather than ending it).
- `arguments`: laid over what blit sends the debugger for the
  configuration (`program`, `args`, `cwd`, and `env`: an object for gdb and
  debugpy, a list of `NAME=value` for lldb-dap), in the debugger's own
  names: yours take the place of blit's, and an object yours and blit's
  both have is merged member by member. So `"stopOnEntry": true` for
  lldb-dap, `"stopAtBeginningOfMainSubprogram": true` for gdb,
  `"justMyCode": false` for debugpy, lldb-dap's `"initCommands"`.
- `after`: commands for the debugger once the session has started (for a
  launch, before the breakpoints are set and the program runs; for an
  attach, once it is attached, to the target it names too, so that
  `monitor ...` and `load` reach the gdb server), each run as if typed at
  its console (DAP's `evaluate`, in its `repl` context): lldb's
  `settings set ...`, gdb's `set ...`, `monitor ...`. What each says, or
  why it could not, is among what the program printed.
- `console`: where the program's input and output go: `"terminal"`, a
  terminal tab; `"debug"`, the Debug tab. Left out: a terminal for a
  program that reads what is typed to it, the Debug tab for others.

A board on a gdb server (OpenOCD's, on port 3333), flashed and halted as
the session starts:

```json
{ "name": "blinky", "program": "build/blinky.elf", "build": "Build",
  "debug": {
    "adapter": "arm-none-eabi-gdb -i dap",
    "request": "attach",
    "arguments": { "target": "localhost:3333" },
    "after": ["monitor reset halt", "load"] } }
```

(gdb's `attach` connects to its `target` as `target remote` would. With
lldb-dap, the same board is `"arguments": { "gdb-remote-port": 3333 }`,
or `"attachCommands": ["gdb-remote 3333"]`. A configuration with a
`board` needs none of this: its [preset](#debugging-the-board) says it.)

**Environments.** Sets of variables kept once, beside the
configurations, and laid over whichever configuration runs, so that
validation, a HUD or a trace is a choice rather than a copy of each
configuration:

```json
{ "environments": {
    "validation": { "VK_INSTANCE_LAYERS": "VK_LAYER_KHRONOS_validation",
                    "VK_LAYER_ENABLES": "VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT" },
    "hud": { "MTL_HUD_ENABLED": "1" },
    "frames": { "capture": "metal" } },
  "configurations": [ ... ] }
```

The Build tab's **Environment** row, under Run, chooses one (Enter: none,
then each in turn). Its variables go after the configuration's own `env`
(one of the same name takes its place, as `env` would) for what the Run
button runs, Debug, Profile and the tests. One kind is a capture preset,
`"capture": "metal"`: the program runs with `MTL_CAPTURE_ENABLED=1`, and
*Capture a frame* (Command search) takes one of it, as it runs from the
Run button, with Xcode's `gpucapture` (`gpucapture start -p PID -o
FILE`), into `captures/NAME-DATE-TIME.gputrace` in [the folder blit keeps for the project](#where-blit-keeps-things), and says where.
The program must be using a Metal device; on a Mac only.

The other, `"capture": "rocm"`, is for a HIP program on an AMD GPU: the
Run button runs it with ROCm's rocr-debug-agent (`HSA_TOOLS_LIB` names
`librocm-debug-agent.so.2`, looked for under `$ROCM_PATH/lib` (the
environment's own `ROCM_PATH`, if it sets one),
`/opt/rocm*/lib` and `/opt/rocm/core-*/lib` on the machine it runs on,
after any tools already named), which writes every wave of a GPU fault to
`gpu-dumps/NAME.txt` in [the folder blit keeps for the project](#where-blit-keeps-things) (`.blit/gpu-dumps` of the
project on another machine). When the run fails, that dump opens as a *GPU
dump* tab, as *Open a GPU dump…* would: the waves grouped by kernel,
reason and place, each group a problem at its line (F8). For a kernel
that hangs instead, *Dump the GPU's waves* (Command search) sends the
running program SIGQUIT, on which the agent writes every wave there, and
opens that dump the same way (on Linux, where the agent is). Debug runs
without it, since rocgdb does the agent's work there. A configuration
whose own `env` runs the agent (`HSA_TOOLS_LIB`, and
`ROCM_DEBUG_AGENT_OPTIONS` with `--output=FILE`) has its dump opened the
same way.

### MATLAB

A folder with a `buildfile.m` (MATLAB's build tool), or a MATLAB `.m` file
at its top, has MATLAB's tasks in the Build tab, each run with `matlab
-batch` (as its `PATH` has it) in the output terminal:

| Task | What it runs |
|---|---|
| Build | `buildtool` (a `buildfile.m` only; the Run button's then) |
| Run the file | the file in front, in its own folder: `matlab -batch 'NAME; blit_figures'` (`blit_figures` only where it is: not on another machine) |
| Test | `runtests` over the folder and those in it, failing if any test does (with a `tests` or `test` folder, or a `buildfile.m`) |

A run configuration can run MATLAB too: `matlab` in place of `program`, a
statement for `-batch`, run with the MATLAB blit finds (as its language
server's, above) and ending with `blit_figures`, so that the figures it
leaves come to the [Plots tab](#the-plots-tab):

```json
{ "configurations": [
  { "name": "orbits", "matlab": "orbits(100)", "cwd": "src" }
] }
```

MATLAB takes ten seconds and more to start, so while a MATLAB file is open
in a tab, or the folder worked in is a MATLAB project (it has MATLAB's
tasks), blit keeps a MATLAB running in the background, started as soon as
one is opened. Nothing in blit waits for it. A run of `matlab -batch` (Run
the file, Test, Build, a run configuration's statement) is run in it once
it is ready, and starts at once; a run while it is still starting waits
for it, which is sooner than a MATLAB of the run's own would be ready. Each
run starts as a new MATLAB would: the workspace, globals, functions and
figures cleared, the path, the warnings and the folder as they were, the
random numbers from the start; what it prints, its problems, its figures
and how it ends are what `matlab -batch` would give. A run with variables
of its own (a run configuration's `env`), on another machine, or while
another run is in it, has a MATLAB of its own as before. Stopping a run
(Cmd+.) interrupts the statement as Ctrl+C in MATLAB does (SIGINT), and
MATLAB stays; one that has not stopped five seconds later is ended, and
another started. Once blit's own features below have been used, the
MATLAB kept running is theirs, its workspace kept, and runs have MATLABs
of their own again. It goes a minute after the last MATLAB file is closed
and the folder is no MATLAB project, and when blit quits.
`blit.opt.matlab.session = false` keeps none.

**Which MATLAB.** blit finds the MATLABs installed: the `PATH`'s, and
each release under `/Applications` and `~/Applications` (on a Mac),
`/usr/local/MATLAB`, `/opt/MATLAB`, `~/MATLAB` and `~/.local/MATLAB`, the
newest first. "Choose the project's MATLAB…" (`\ m r`) lists them and
pins the one chosen in the project's `.blit/init.lua`:

```lua
blit.opt.matlab.release = "R2024b"   -- a release's name, or the folder it is in
```

Runs, tasks, the language server's and blit's own MATLAB then use it, and
the MATLAB kept running is started again with it. "Unpin" there takes it
away: the `PATH`'s again, else the newest.

**The command window.** "Open the MATLAB command window" (`\ m c`) opens
a tab of MATLAB at its prompt, in the terminals' split: a line typed after
`>>` runs when Enter is pressed, in MATLAB's workspace, which stays from
one command to the next; what it prints comes under it, an error's report
in red, and a figure it draws goes to the Plots tab (Enter on its line
there shows it). Up and Down go through the lines typed before, as
MATLAB's own window does: only those that start with what is typed (type
`plo`, then Up, for the last line that started with `plo`). The history is
kept in blit's cache, for the next blit too. Ctrl+C interrupts what runs
(SIGINT: MATLAB and its workspace stay), "Interrupt MATLAB" (`\ m i`) the
same; `clc` clears the tab; `exit` ends MATLAB, and the next line starts
another; "Restart MATLAB" (`\ m R`) does both. "Run the lines in MATLAB"
(`\ m l`) runs the selection, or the line, of the file in front. MATLAB
starts at the project's folder and runs its `startup.m`, if it has one.

**Sections.** A script's `%%` lines divide it into sections, run as a
Python script's `# %%` cells are ([Notebooks](#notebooks)): Ctrl+Enter
(Cmd+Enter on a Mac) runs the section the cursor is in, in the command
window's MATLAB (its variables are the command window's), and Shift+Enter
runs it and goes to the next. The first run opens the script's view
beside it, as a notebook's is: what each section printed is shown under
it there, a figure as its picture and an error as its report, and the
last line of it after the section's code in the script, until the section
is changed. "Run the MATLAB
section" (`\ m s`) and "Run all the MATLAB sections" (`\ m S`) do the
same from the command menu.

**The workspace.** "Show MATLAB's workspace" (`\ m w`) lists its
variables in a table tab: each one's name, size, class, a glance at its
value, and for numbers the least, the greatest and the mean. It is listed
again after each command or section. Enter on a variable opens it as a
table of its own: a matrix's rows and columns; an array of more than two
dimensions asks which slice first (`:,:,2`, as MATLAB indexes it); a
struct's fields and a cell array's cells as a list, each opening in turn,
Backspace going back up. `string`, `table`, `datetime` and other objects
come as MATLAB's plain values of them (text, a struct of columns).

**The path.** "Show MATLAB's path" (`\ m p`) lists its folders in a table
tab, each said to be the project's, added (since MATLAB started) or
MATLAB's own. Enter on one offers to take it off the path (`rmpath`), put
it at the top (`addpath`), or save the path. "Add a folder to MATLAB's
path…" (`\ m a`) asks for one. "Save MATLAB's path in the project's
startup.m" (`\ m P`) writes the folders added there, between two `% blit:`
lines (the project's own folders relative to `startup.m`), so that MATLAB
started in the project has them; what else `startup.m` has is kept. "Find
the project's functions that shadow MATLAB's" (`\ m h`) lists each `.m`
of the project that has the name of another function on the path (as
`which -all` finds it), and the one it hides.

**Stopping at errors.** "MATLAB: stop on errors" (`\ m e`), "on warnings"
(`\ m W`) and "on NaN or Inf" (`\ m n`) turn MATLAB's `dbstop if error`,
`warning` and `naninf` on and off for the command window's MATLAB. Where
one stops it, the prompt is `K>>`, the file opens at the line, and the
command window says where: what is typed runs in that function's
workspace, `dbup` and `dbdown` move to the caller's and back (and the
lines typed after run there), `dbstep`, `dbcont` and `dbquit` are
MATLAB's, and Ctrl+C quits the debugger.

**Figures.** A figure drawn in the command window's MATLAB (or a
section's) is drawn by MATLAB, off the screen, at the size of the Plots
tab, and shown there live: dragging pans it, the wheel zooms it about the
mouse, and two clicks go back to where it started, MATLAB drawing it again
at the new limits each time; `q` lets it go, and `x` closes it in MATLAB
too. "Export the figure…" (`\ m x`) has MATLAB draw the one shown into a
file at one of a few sizes: PNG at 800 × 600 for the screen (96 dpi),
1600 × 1200 for print (300 dpi) or a 3:2 slide (1920 × 1280), SVG, or PDF
of one column (6 × 4.5 inches) or half of one. A figure from a run (no
MATLAB keeps it) is saved as its picture.

**Data tips and brushing.** MATLAB writes what each figure's axes draw
(its lines', scatters' and bars' data) beside the picture, as matplotlib's
figures do too (see [The Plots tab](#the-plots-tab)). A click by a point
(within 12 pixels of it) shows its data tip after the figure's title:
its line's name (its `DisplayName`, else "Line 1"), x and y, and which
point it is. Dragging with Shift held brushes the points of that axes
in the rectangle drawn out, counted as it grows; let go, they are put
into the workspace of the MATLAB that drew the figure (the command
window's) as `brushed`, a row each, x then y. A figure from another
process has them copied instead, a line each. A figure whose process has
ended still has its data tips.

**MEX files.** A MATLAB project with a MEX function's C or C++ (a file
with a `mexFunction`, or `mex.hpp`'s `MexFunction`) at its top or in a
`mex` or `src` folder has two more tasks in the Build tab: "Build the MEX
files" (each one, `mex -g` beside its source) and "Build the MEX file"
(the file in front). "Debug the MEX file in MATLAB" (`\ m M`) builds the
one in front (else the project's first) in the command window's MATLAB
(`clear mex`, so that the one loaded lets go of its file, then `mex -g`,
its folder put on the path), then attaches the native debugger to that
MATLAB (lldb-dap, or gdb), a session beside any under way. A breakpoint
in the C or C++ stops MATLAB when the command window calls the function,
with its stack and variables read as a program's are; F5 lets MATLAB go
on, and the command window has its prompt again. MATLAB's own `SIGSEGV`
and `SIGBUS` (its Java's, which it handles) pass without a stop. Built
again after a change, it is used at once by the MATLAB already attached
to. On a Mac, `mex -g` leaves the debug information in the `.o` files
beside the MEX file, so keep them.

**Systems and signals.** "Plot a system's step, Bode and pole-zero…"
(`\ m t`) lists the workspace's systems (`tf`, `ss`, `zpk`, `frd`, `pid`
and the System Identification Toolbox's) and has MATLAB plot the one
chosen with `step`, `bode` and `pzmap`, three figures in the Plots tab.
"Plot a filter's response or a signal's spectrum…" (`\ m f`) takes a
`digitalFilter`, a struct with `b` and `a`, a matrix of second-order
sections (`freqz`), or a vector (`pspectrum`, at the workspace's `fs` or
`Fs` if it has one). They need the Control System and Signal Processing
Toolboxes.

**Publishing.** "Publish the MATLAB script as HTML" (`\ m H`) or "as PDF"
(`\ m D`) has MATLAB's `publish` run the saved script in front and write
it, its sections as headings, its comments as text, its output and
figures after the code, into an `html` folder beside it (a PDF opens in
blit). "Import the live script as a .m" (`\ m m`) writes the `.mlx` in
front as a plain script beside it: its code, its title and headings as
`%%` sections, its text as `%` comments, and the outputs it was saved
with, as text, under a last section.
"Save the live script as plain text (.m)…" (`\ m L`) writes it as
MATLAB's plain-text live script instead (the Live Code file format of
R2025a and later): its code as written, its title as `%[text] # `, its
headings as `%[text] ## `, its text as `%[text] ` lines (Markdown's
marks escaped), and the appendix MATLAB keeps at the end. It is a `.m`,
so blit edits and saves it as text, git diffs it line by line, and it
runs in MATLAB section by section as any script does here; MATLAB opens
it in the Live Editor. Its name is asked for, `NAMELive.m` first: a
`.m` of the same name as the `.mlx` would shadow it on MATLAB's path.
Equations, pictures, controls and the saved outputs are left out (MATLAB
makes the outputs again when it runs it).

**Toolboxes.** "Package the MATLAB toolbox (.mltbx)" (`\ m T`) has
MATLAB package the project (its `toolbox` folder, if it has one) with
`matlab.addons.toolbox.packageToolbox` into `release/NAME.mltbx`. A
toolbox packaging project (`.prj`, the Package a Toolbox app's) in the
project's folder is used as it is; otherwise the name is the folder's, the
version the one `Contents.m` says (`% Version 1.3 ...`, made `1.3.0`),
hidden files, `release/` and `build/` are left out, and the identifier is
made from the name, the same each time, so that installing a newer one
replaces the older. The products its code calls are listed on the page
that opens (and, in R2026b and later, written into the toolbox as what it
needs), with every file it holds.
"Show what the MATLAB function needs (files and toolboxes)" (`\ m d`)
asks MATLAB (`matlab.codetools.requiredFilesAndProducts`, the Dependency
Analyzer's reading) about the `.m` or `.mlx` in front: the project's files
it calls and theirs, files from outside the project it would need too, and
the toolboxes, each linked.

**Simulink.** "Show the Simulink model" (`\ m k`) reads the `.slx` in
front, or the project's (one picked when it has several), without
Simulink: each system, the top one first and then each subsystem under
it, drawn as its blocks and the lines between their ports, with a table
of each block's type and the parameters set on it (where it is drawn left
out). "Run the Simulink model (sim)" (`\ m K`) has the MATLAB kept at its
prompt run `sim` on it, its folder on the path: each signal it logs
(`logsout`) and each output (`yout`) is plotted, a figure each, in the
Plots tab, and the run's output is left in `blit_out`. Running it needs
Simulink; reading it does not.

The command menu's `\ m` group has all of these. Each is a command, so a
script runs it by its name (`blit.run("Open the MATLAB command window")`).

What MATLAB says when a run ends in an error is read as a problem: at
`Error using solve (line 4)` where `solve` is the project's, else at the
first frame of the stack (`Error in main (line 7)`) in a file of the
project's, with its message; a file MATLAB could not read at its `Error:
File: ... Line: 3 Column: 9`; and each warning at the first of its stack's
frames (`> In solve (line 9)`) that is the project's. A frame names a
function, not a file: `solve>helper` is in `solve.m`, `pkg.solve` in
`+pkg/solve.m`, `Shape.area` in `Shape.m` or `@Shape/area.m`, looked for in
the folder the run is in, then as the project's one file of that name. An
error none of whose frames is the project's is listed under `matlab`, with
nowhere to go.

A live script (`.mlx`) opens read only, as the script it holds: its code
as written, a title or a heading as a `%%` section line, its text as `%`
comment lines (equations, pictures and the outputs saved with it are left
out; "Import the live script as a .m", above, keeps those outputs' text).
An App Designer app (`.mlapp`) opens the same way, read only, as its
classdef: its components as `createComponents` makes them, its callbacks
and properties, to read, search and go to definitions in. Edit it in App
Designer, which keeps the layout beside the code.
A MAT-file opens as a table ("Tables", below).

**Debugging and profiling a MATLAB run configuration** are MATLAB's
own, not a native debugger's or profiler's on its launcher:

- **F5** debugs it in the Debug tab, through blit's own debug adapter for
  MATLAB (`blit --matlab-dap`), which starts a MATLAB of its own at its
  prompt: the breakpoints in `.m` files are set there (`dbstop`, with
  their conditions), and the exceptions the Debug tab has on (errors, by
  default; caught errors, warnings, NaN or Inf: `dbstop if ...`), then the
  statement runs. Where it stops, the Debug tab has MATLAB's call stack
  (`dbstack`), each frame's variables (a struct's fields and a cell's
  cells under it), and its stepping: Step over is `dbstep`, Step into
  `dbstep in`, Step out `dbstep out`, Continue `dbcont`. Choosing a frame
  moves MATLAB there (`dbup`, `dbdown`), so that its variables and what is
  evaluated (the watches, a value under the mouse) are that frame's.
  Pause is not MATLAB's (Ctrl+C would end the run): a breakpoint is. The
  run ends when MATLAB is back at `>>`; stopping the session quits its
  debugger and ends that MATLAB.
- **Record** (the Profile tab) runs the statement with `matlab -batch`
  under MATLAB's profiler (`profile on`, the statement, `profile off`),
  and `blit_profile` (beside `blit_figures`) writes what it timed for
  blit: a profile of the functions, each one's time shared out among its
  callers, with each line's time and how often it ran beside the code.

### Another editor's tasks and launch configurations

A folder with VS Code's `.vscode/tasks.json` or `.vscode/launch.json` (as
STM32Cube's, ESP-IDF's and PlatformIO's extensions write them) has them
in the Build tab too, under **VS Code**: each task a task (a shell task's
command as a line, a process's words quoted, `options.cwd` and
`options.env`, its first `dependsOn` run first), and each launch
configuration a run configuration F5 debugs: `cppdbg` with gdb (its
`miDebuggerPath`, `-i dap`; a `miDebuggerServerAddress` is a target
attached to, `setupCommands` run once it has; `MIMode: lldb` is
lldb-dap), `lldb` (lldb-dap), `debugpy` and `python`, and `cortex-debug`
against an `external` server (`gdbTarget`, `gdbPath`, its `svdFile` for
the Peripherals tab); its `preLaunchTask` runs first. They are read as VS
Code reads them: comments and trailing commas, the platform's own part
(`osx`, `linux`) over the rest, `${workspaceFolder}`,
`${workspaceFolderBasename}`, `${userHome}`, `${env:NAME}` filled in, and
`${file}` and the rest of the file in front's at run time. A task that
names `${input:...}` or `${command:...}`, or a configuration of a
debugger blit has not, says so on its row and is not run.

They are not yours, so none runs before the folder is trusted: the first
time one is run (or F5 debugs one), blit asks, showing what it runs, and
remembers the answer for that folder (and those in it) on that machine,
in its cache (`trusted-folders`). Your own `.blit/` files run without
asking.

### ESP-IDF and PlatformIO

A folder that is an ESP-IDF project, a PlatformIO one, an Arduino sketch or a MicroPython board's files has its tasks
in the Build tab with nothing to set up: blit reads the project's own
files, and finds the SDK on the folder's machine (here, or the host of
an ssh project) without its export script being sourced first.

**ESP-IDF.** A project is ESP-IDF's when a line of its `CMakeLists.txt`,
spaces left out, begins with `include($ENV{IDF_PATH}/tools/cmake/project.cmake)`
(or v2's `tools/cmakev2/idf.cmake`), as idf.py itself tests (v6.1). Such a
`CMakeLists.txt` is not offered to CMake as well. Its tasks, under
**ESP-IDF**:

| Task | What runs |
|---|---|
| Build (the Run button's) | `idf.py build` |
| Flash | "Flash the board" (below): esptool with the files and addresses the build wrote in `build/flasher_args.json`, built first |
| Monitor | the board's serial port in a [serial tab](#the-serial-monitor), at the project's speed (its sdkconfig's `CONFIG_ESPTOOLPY_MONITOR_BAUD`, else `CONFIG_ESP_CONSOLE_UART_BAUDRATE`, else 115200) |
| Menuconfig | `idf.py menuconfig`, in a tab of its own that has the keyboard (a long task) |
| Size | `idf.py size` |
| Set target | `idf.py set-target TARGET`, the target chosen from ESP-IDF's own list (its preview ones with `--preview`) |
| Reconfigure, Clean, Full clean | `idf.py reconfigure`, `clean`, `fullclean` |

ESP-IDF is looked for in `IDF_PATH` (blit's environment here; the login
shell's on a host), then where Espressif's installation manager says it
put it (`~/.espressif/eim_idf.json`, the one chosen there first), then
`~/esp/esp-idf`, then `~/esp/esp-idf-v6.1` or `~/esp/v6.1/esp-idf` (the
newest); its Python environment where `install.sh` makes it
(`~/.espressif/python_env/idf6.1_py3.14_env`, for that ESP-IDF's version
and the newest Python, or where `IDF_TOOLS_PATH` says), or the manager's.
Each command then runs after ESP-IDF's environment is set up as
`export.sh` would (`idf_tools.py export`, run by that Python, puts its
toolchains, its Python environment and its own tools on the PATH; about a
tenth of a second, where sourcing `export.sh` takes most of one; what it
says besides is shown when it fails, as a toolchain not installed, and
not on every run). What
was found is kept for the machine while blit runs (looked for again
a few seconds on if it was not). Where it is not installed, that is said once, under
the ESP-IDF heading, and again on a task's row when it is run: `ESP-IDF is not installed on this
Mac (not in IDF_PATH, ~/esp or ~/.espressif)`, or `ESP-IDF's Python
environment is not installed on lab: ~/esp/esp-idf/install.sh sets it
up`. Errors in the build's output (GCC's, the linker's, CMake's) are
problems, as any build's.

**PlatformIO.** A folder with a `platformio.ini`. It is read as
PlatformIO reads it: sections, `key = value` (or `key: value`), values
going on over indented lines, `;` and `#` comments (inline ones after a
space), each env's options through its `extends` and `[env]`,
`${section.option}`, `${this.option}`, `${this.__env__}` and
`${sysenv.NAME}` put in, and `[platformio]`'s `extra_configs` (paths from
the folder, a wildcard in the last part). Each `[env:NAME]` has its
tasks, those of `default_envs` first, the first env's Build the Run
button's; with more than one env, each is named after its task, `Build
(pico)`:

| Task | What runs |
|---|---|
| Build | `pio run -e NAME` |
| Upload | for an RP2040 or RP2350 (the `raspberrypi` platform, or a board whose MCU is one) uploaded with picotool (PlatformIO's default for it) or `mbed`: "Flash the board", picotool with `.pio/build/NAME/firmware.elf` (or the `.uf2` copied to the boot ROM's volume, for `mbed`), built first; any other: `pio run -e NAME -t upload` |
| Monitor | the board's serial port in a serial tab, at the env's `monitor_speed` (PlatformIO's default, 9600, when none), its port its `monitor_port`, else `upload_port` (when either is a path and no wildcard) |
| Test | `pio test -e NAME` (when the project has a `test` folder, or its `test_dir`) |
| Clean | `pio run -e NAME -t clean` |
| Compile database | `pio run -e NAME -t compiledb`, the `compile_commands.json` clangd reads |

A board whose manifest (in the installed platform:
`~/.platformio/platforms/raspberrypi/boards/pico.json`) says
`use_1200bps_touch`, as Arduino's cores for the RP2040 do, runs firmware
picotool cannot reset into BOOTSEL. Its upload first opens and closes its
serial port at 1200 baud (`Resetting into BOOTSEL: /dev/cu.usbmodem1101
at 1200 baud`), which such firmware takes as "into the boot ROM", and
waits for the boot ROM (5 s at most) before picotool loads it.

pio is the one on the PATH, else PlatformIO's own
(`~/.platformio/penv/bin/pio`, as its installer and VS Code's extension
put it) or `~/.local/bin/pio` (uv tool's, pipx's), put on the PATH for
each task. Where there is none, its heading says (and a task run says again) `PlatformIO is not
installed on this Mac (no pio on the PATH, nor in
~/.platformio/penv/bin)`.

**Flash and Monitor** are blit's own: the board flashed as [Flashing the
board](#flashing-the-board) says, progress and all, and its port opened as
"Open the board's serial monitor" does. With no run configuration that
has a board, the project's own is the board: its chip (ESP-IDF's target,
or the PlatformIO board's MCU), its ELF and speed, and no probe; "Flash
the board" and "Open the board's serial monitor" take it too. A board
chosen with "Choose the probe…" (a run configuration's) is the one
flashed and monitored, its probe and port first, what it does not say
(its ELF, chip, speed) the project's. With no port known, Monitor opens
the one port plugged in that a board of that chip could be on (for an
ESP32, Espressif's USB-Serial/JTAG or a CP210x or CH34x bridge; for an
RP2040 or RP2350, Raspberry Pi's devices); with several, they are offered
to choose from (the choice kept for the folder while blit runs); with
none, it says `No serial port of an ESP32's is plugged in to this Mac`.
esptool with no port given is left to find the board itself, unless just
one such port is plugged in. ESP-IDF's own esptool, in its Python
environment (the version its build wrote `flasher_args.json` for, as
`idf.py flash` takes it), is run before the PATH's. A serial tab on the
board's port lets go of it while a flash runs, and has it back after; so
it does while PlatformIO's own upload (`pio run -t upload`) or its tests
on the board (`pio test`, any env but a `native` one) run, the port being
the board's as Monitor finds it.

**Arduino sketches.** A folder holding `NAME.ino`, `NAME` the folder's
own name, as arduino-cli and the Arduino IDE make a sketch (and with no
`platformio.ini`, whose `src` may hold one), is built by arduino-cli.
`.ino` files are C++ to the editor and to clangd. Its board is
`sketch.yaml`'s (`default_fqbn`, `default_port`, and
`default_port_config`'s `baudrate`), as `arduino-cli board attach`
writes it; or each of its `profiles`, the `default_profile`'s first,
built with `--profile NAME` and named after its task (`Build (pico)`).
The build goes to `build/` in the sketch, its `compile_commands.json`
there, where clangd looks for it. Its tasks, under **Arduino**:

| Task | What runs |
|---|---|
| Build (the Run button's) | `arduino-cli compile --build-path build --fqbn FQBN .` |
| Upload | an RP2040's or RP2350's (Earle Philhower's `rp2040` core, Arduino's `mbed_rp2040`): "Flash the board", picotool with `build/NAME.ino.elf`, built first (its core's firmware reset into BOOTSEL by a 1200 baud touch); any other: `arduino-cli upload --input-dir build --fqbn FQBN -p PORT .` |
| Monitor | the board's serial port in a serial tab, at `sketch.yaml`'s baud rate, else 115200 |
| Compile database | `arduino-cli compile --only-compilation-database --build-path build ...` |
| Install the core | `arduino-cli core update-index` and `core install VENDOR:ARCH`, with the core's package index where it is not Arduino's own (Espressif's for `esp32`, Earle Philhower's for `rp2040`, STMicroelectronics' for `STMicroelectronics`) |
| Choose the board | (when `sketch.yaml` names none) `arduino-cli board attach -b FQBN .`, the board chosen from an ESP32's, an ESP32-S3's, -C3's and -C6's, the Pico's, Pico W's and Pico 2's, and STM32 ones, written to `sketch.yaml` |
| Clean | `rm -rf build` |

The board's chip, for debugging and the serial port's choice, is its
FQBN's (`esp32:esp32:esp32s3` an ESP32-S3; `rp2040:rp2040:rpipico2` an
RP2350), its ELF `build/NAME.ino.elf`. arduino-cli is the PATH's, else
`~/bin`'s or `~/.local/bin`'s (where its install script leaves it, and a
login shell finds it but blit may not); where there is none, its heading
says so.

**MicroPython.** A folder whose `main.py`, `boot.py` or `code.py` imports
`machine` (or `micropython`, or CircuitPython's `board`), or a MicroPico
or Pymakr project (`.micropico`, `pymakr.conf`), is a board's files,
run on it by mpremote. Its tasks, under **MicroPython**, each letting go
of the board's port while it runs (a serial tab on it has it back
after):

| Task | What runs |
|---|---|
| Run main.py on the board (the Run button's) | `mpremote run main.py`: the board runs it from here, its output in the task's tab, nothing written to its flash |
| Run the file on the board | `mpremote run FILE`, the file in front |
| Copy to the board | `mpremote cp -r FILES :`: the folder's `.py`, `.mpy` and `.json` files and its `lib` folder, onto the board's filesystem |
| Files on the board | `mpremote fs ls :` |
| Reset the board | `mpremote reset` |
| REPL | the board's serial port in a serial tab, at 115200 baud: its `>>>` prompt, what is typed going to the board as it is |

mpremote finds the board itself (the first USB serial port that answers
as one); it is the PATH's, else `~/.local/bin`'s (pipx's, uv tool's).

These replace the `blit.build.add` systems the embedded trial wrote for
PlatformIO in init.lua; `blit.build.remove("ESP-IDF")` or
`blit.build.remove("PlatformIO")` turns either off (an ESP-IDF project's
`CMakeLists.txt` is then CMake's).

### The board: probe and port

"Choose the probe…" (Command search, or Enter on **Board** in the Debug
tab) lists what is plugged in over USB, read by blit itself (IOKit on a
Mac, `/sys/bus/usb` on Linux; no tool is run), one row each:

```
ST-LINK V3E  004D00283133510F37363734  /dev/cu.usbmodem14203
Black Magic Probe  7BB180B4  /dev/cu.usbmodem7BB180B43  gdb /dev/cu.usbmodem7BB180B41
Digilent FT2232 (FPGA)  210183A8F2C1  /dev/cu.usbserial-210183A8F2C11
CP210x serial bridge (CP2102N USB to UART Bridge Controller)  0001  /dev/cu.usbserial-0001
```

Debug probes and FPGA programmers come first (ST-LINK V1 to V3 and the
ST-LINKs on Nucleo and Discovery boards, SEGGER J-Link, the Raspberry Pi
Debug Probe and any other CMSIS-DAP, Espressif's USB-Serial/JTAG on the
ESP32-S3, C3 and C6, Black Magic, FTDI chips and Digilent's boards), then
the RP2040's and RP2350's boot ROMs (an RP2040's with no serial number:
its boot ROM's is its version, the same on every RP2040) and an STM32's
DFU boot ROM, then serial ports alone (CP210x,
CH340, FTDI's serial chips, a Pico's USB serial, any other). A probe and
its serial port are one row: its name, its serial number (with two of
the same probe, that is what tells them apart), and its port; a Black
Magic Probe's GDB server port follows. Hubs never show, and other
devices (a keyboard, a camera) only when nothing else is plugged in. In
a project on another machine the devices are that machine's, listed by
blit's agent there (`blit-agent --usb`), each row ending `on HOST`.

Enter writes the one chosen into the `board` of the run configuration
the Run button runs (else the file's first; a folder with no
`.blit/run.json` gets one), keeping the rest of the file as you wrote
it:

```json
{ "name": "fw", "program": "build/fw.elf",
  "board": {
    "probe": { "kind": "stlink", "serial": "004D00283133510F37363734", "usb": "0483:374e" },
    "serial": { "port": "/dev/cu.usbmodem14203", "baud": 115200 },
    "chip": "STM32F411CEUx",
    "elf": "build/fw.elf",
    "svd": "svd/STM32F411.svd",
    "flash": "probe-rs",
    "debug": "probe-rs" } }
```

- `probe`: the probe's `kind` (`stlink`, `jlink`, `cmsis-dap`,
  `esp-usb-jtag`, `blackmagic`, `ftdi`, `rp-boot`, ...), its `serial`
  number as the tools take it (an ST-LINK V2's binary one in hex, as
  probe-rs writes it), its `usb` vendor and product ids, and for Black
  Magic its `gdb` port. `"probe": "stlink"` (a kind's name) is read
  as its kind, and `"probe": "SERIAL"` as its serial number.
- `serial`: its console's `port`, and the `baud` you give it
  (`"serial": "PORT"` is read too). Choosing a serial port alone (a
  CP210x on an ESP32 board) sets the port and takes the probe out;
  choosing a probe with no port takes the port out, and keeps the baud.
  A Pico's USB serial (the Pico SDK's) is the board itself: choosing it
  sets the port and a probe of kind `pico-serial` with its serial number,
  which picotool finds the board by.
- `chip`, `elf`, `svd` (paths from the folder), `flash` (the tool:
  `"esptool"`, `"openocd"`, `"probe-rs"`, `"jlink"`, `"picotool"`,
  `"uf2"`, `"dfu-util"`, `"pyocd"`, `"stm32cubeprogrammer"`,
  `"openfpgaloader"`, `"vivado"`, `"iceprog"`, `"ecpprog"` or `"pgrcmd"`;
  `{ "tool": ... }` too) and `debug` (a preset's
  name; `{ "preset": ... }` too) are yours to write; choosing a probe
  leaves them as they are.
- `rtt` and `semihosting` (`true`, or an object) open the board's RTT
  channels and its semihosting output as tabs with its debug session:
  see "RTT, semihosting and defmt".
- The `flash` object may also say where a raw `.bin` goes (`"address":
  "0x08000000"`), openFPGALoader's `board` (`"basys3"`) or `cable`
  (`"digilent"`), OpenOCD's `interface` and `target` scripts
  (`"interface/stlink.cfg"`, `"target/stm32f4x.cfg"`), J-Link's and
  pyOCD's `device` (else the `chip` is), dfu-util's `alt` (the alternate
  setting, else 0), pgrcmd's `xcf` (its chain file, else the newest
  `.xcf` under the folder) and the chip's erase `sectors` (see "Only the
  sectors that changed" under Flashing the board); `bitstream` beside it
  is an FPGA's.

The Debug tab shows the board's probe, its serial number and its port
under **Board** for a configuration that has one, each on a row of its own,
and **Firmware** (its ELF) in place of a program's arguments and folder. A
board whose probe has no debugger to go through (a DFU or other boot ROM)
says so there, and F5 says what to do (a `"debug"` on the board, or an SWD
probe) rather than debug the firmware as a program of this machine's.

**The Boards view**: where openFPGALoader is installed (on the project's
machine), the same list has the FPGA boards and cables it sees, each
after the row of the USB device it is on. Its `--scan-usb` lists the
cables; for each FTDI chip (and each JTAG cable of another maker's it
knows) its `--detect` (through Digilent's cable for a Digilent board, by
the chip's serial number) says which FPGA is on it, and each board in
openFPGALoader's own list with that FPGA on a Digilent cable is a row of
its own, as no USB string tells a Basys 3 from a Cmod A7-35T. Where an
FPGA's cable is plugged in and openFPGALoader is not installed, the list
has the cable alone and blit says so (`openFPGALoader is not installed on
this Mac: the boards on its cables are not named`):

```
Digilent FT2232 (FPGA)  210183A8F2C1  /dev/cu.usbserial-210183A8F2C11
Basys 3 (xc7a35t)  210183A8F2C1  /dev/cu.usbserial-210183A8F2C11
Arty A7-35T (xc7a35t)  210183A8F2C1  /dev/cu.usbserial-210183A8F2C11
Cmod A7-35T (xc7a35t)  210183A8F2C1  /dev/cu.usbserial-210183A8F2C11
```

Enter on one writes it as the probe picker writes a probe, and its
`flash` too: `{ "tool": "openfpgaloader", "board": "basys3" }` (an FPGA
on a board openFPGALoader does not name: its `cable`), keeping the flash
object's other members. A cable with no FPGA answering adds nothing.

**Permissions on Linux.** A probe or a serial adapter that is not yours
to open fails with `LIBUSB_ERROR_ACCESS`, `insufficient permissions` or
`Permission denied`; after a flash fails that way blit points to **Check
the probe and serial port permissions** (`\hn`). It opens a
**Permissions** tab that lists the probes and serial adapters plugged in
(ST-LINK, J-Link, CMSIS-DAP and the Raspberry Pi Debug Probe, FTDI,
Espressif's USB-Serial/JTAG, WCH and Silicon Labs bridges), whether each
is yours to open and whether a udev rule covers it; the serial ports
(`/dev/ttyACM*`, `/dev/ttyUSB*`) and their group; whether you are in
that group (`dialout`, or `uucp` on Arch) and in `plugdev`; and the
commands that fix what is missing:

```
sudo cp ~/.cache/blit/60-blit-probes.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger
sudo usermod -aG dialout,plugdev $USER
```

with the rules themselves (written to that file, `MODE="0660"`,
`GROUP="plugdev"`, `TAG+="uaccess"`). blit runs none of them: they need
`sudo`, and a group joined counts from the next login.

### Flashing the board

"Flash the board" (Command search; **Cmd+Ctrl+B**, Alt+Shift+B where
Ctrl is the editor's key; `gB` in Normal mode) flashes the board of the
run configuration the Run button runs (else the first configuration that
has a board). Its build runs first (the configuration's `build`, else
the Build tab's Build or `make`; when there is none, nothing), and if
that went well, the board's tool, in the output terminal, as a task of
kind `flash`: the Run button and the configuration's row show its stage
and percent as it goes, then what it came to (`Flashed 40.2 KB in 1.8 s,
verified`), and a failure is a problem in the tool's own words.

The tool is the board's `flash`, else the one its probe's kind says:
esptool for Espressif's USB-Serial/JTAG (and for a board with no probe
whose `chip` is an ESP32, or that is only a serial port, such as the
DevKit's USB serial bridge chosen in the probe picker, when an ESP-IDF
build wrote `flasher_args.json`, whose chip it takes), openFPGALoader for an FTDI
chip (a Digilent board), probe-rs for an ST-LINK or a CMSIS-DAP, J-Link
Commander for a J-Link, picotool for an RP2040 or RP2350 (its boot ROM,
or a Pico SDK program's USB serial; and for a board with no probe, or
only a serial port, whose ELF a Pico SDK build made: its `CMakeCache.txt`
says so), dfu-util for an STM32's DFU boot ROM. pyOCD,
STM32CubeProgrammer, iceprog, ecpprog and pgrcmd are run where the
board's `flash` names them. Each is run by its path on the machine the
project is on, and blit says so when it is not there. **Program the
FPGA's flash** asks first ("Don't" the first answer), with the command it
runs under the question: what is written stays, and the board starts
from it from then on.

| Tool | What runs |
|---|---|
| esptool | `esptool --chip esp32s3 -p PORT --before default-reset --after hard-reset write-flash --flash-mode dio … 0x0 build/bootloader/bootloader.bin 0x8000 … 0x10000 build/app.bin` (write-flash reads back what it wrote) |
| OpenOCD | `openocd -f interface/stlink.cfg -c 'adapter serial SERIAL' -f target/stm32f4x.cfg -c 'program build/fw.elf verify reset exit'`; an ST-LINK V2 by where it is plugged in, `adapter usb location 6-3`, found by its serial number when the run starts (its serial number is binary, which OpenOCD reads otherwise than the system does: a clone gives it another one); for an ESP32, Espressif's `openocd-esp32` with `program_esp FILE ADDRESS verify` for each file |
| probe-rs | `probe-rs download --chip CHIP --probe VID:PID:SERIAL --non-interactive --verify --reset build/fw.elf` (a `.bin` with `--binary-format bin --base-address ADDRESS`) |
| J-Link | `JLinkExe -NoGui 1 -ExitOnError 1 -USB SERIAL -CommandFile FILE`, the file made for the run: `device CHIP`, `si SWD`, `speed 4000`, `connect`, `loadfile build/fw.elf`, `r`, `g`, `exit` (loadfile reads back what it wrote) |
| openFPGALoader | `openFPGALoader -b basys3 --usb-serial-num SERIAL build/top.bit` (or `-c digilent`), into SRAM; `-f --verify` for the FPGA's flash |
| Vivado (`"flash": "vivado"`) | `vivado -mode batch -nojournal -nolog -notrace -source FILE`, the file made for the run: the hardware manager, the cable whose name has the probe's serial number, the device whose part begins the board's `chip` (`xc7a35t` for `xc7a35tcpg236-1`; else the first of AMD's), `program_hw_devices` with the bitstream into SRAM; for the FPGA's flash, `write_cfgmem` (an `.mcs` beside the file, the bitstream's own SPI bus width as `-interface`), `create_hw_cfgmem` with the board's flash part, `program_hw_cfgmem` (erase, program, verify), then `boot_hw_device` |
| picotool | `picotool load -v -x build/blinky.elf --ser SERIAL -f`: read back, then run; `--ser` the board's serial number (left out for an RP2040's boot ROM, which has none of its own); `-f` always, which reboots a board running the Pico SDK's USB serial into BOOTSEL first and leaves one in BOOTSEL as it is; a `.uf2`, or a `.bin` with `-o ADDRESS` (the flash object's `address`, else the start of flash) |
| UF2 copy (`"flash": "uf2"`) | the `.uf2` beside the ELF copied to the boot ROM's volume, then done once the board restarts (below) |
| dfu-util | `dfu-util -d VID:PID -S SERIAL -a 0 -s ADDRESS:leave -D build/fw.bin` (DfuSe, the flash object's `address`; without one, `-R` after), the `.bin` (or `.dfu`) beside the ELF; it reads nothing back. For an STM32's DFU boot ROM (DfuSe) with no `address`, where the ELF loads first (`objcopy -O binary` starts the `.bin` there: 0x08000000 on most); the board gone to run what was written before dfu-util's last question, which dfu-util then calls an error (exit code 74), is flashed, the code said in the tab |
| pyOCD (`"flash": "pyocd"`) | `pyocd load -W -t TARGET -u SERIAL build/fw.elf` (a `.bin` with `-a ADDRESS --format bin`), the target the flash object's `device`, else the `chip`, in lower case; it reads nothing back |
| STM32CubeProgrammer (`"flash": "stm32cubeprogrammer"`) | `STM32_Programmer_CLI -c port=SWD sn=SERIAL -w build/fw.elf [ADDRESS] -v -rst` |
| iceprog, ecpprog | `iceprog -d s:0x0403:0x6010:SERIAL -S build/top.bin` into SRAM; without `-S` the flash, read back after (ecpprog the same, for an ECP5 or a CrossLink-NX) |
| pgrcmd (`"flash": "pgrcmd"`) | `pgrcmd -infile impl/top.xcf`: what it does (the device, the bitstream, the cable, SRAM or flash) is the chain file's to say, so it is run every time |

What is written is the board's `elf` (else the configuration's
`program`); for an ESP-IDF project (esptool, or OpenOCD for an ESP32),
the files and addresses its build wrote in `flasher_args.json` beside the
ELF (else in `build/`), with its flash options and chip; a `.bin` goes to
the flash object's `address`. An FPGA's is the board's `bitstream`, else
the newest `.bit` under the folder (else the newest `.bin`). A tool that
writes another kind of file than the ELF takes the one beside it of the
same name, as the Pico SDK writes them (`build/blinky.uf2` and
`build/blinky.bin` beside `build/blinky.elf`); a configuration's program
named without its `.elf` (`build/blinky`, as one made for a folder is)
is the `.elf` beside it. What is written is read before the tool runs:
one that is not there is said, and the board is not touched (picotool
with `-f` would have rebooted it into BOOTSEL first).

**The UF2 copy.** Where picotool is not installed (or the board's
`flash` is `"uf2"`), an RP2040 or RP2350 in BOOTSEL is flashed by copying
the `.uf2` to its boot ROM's volume, found by the `INFO_UF2.TXT` its boot
ROM writes (`Board-ID: RPI-RP2`, `RP2350`), not by its name: in
`/Volumes` on a Mac, `/media`, `/media/USER` and `/run/media/USER` on
Linux. It is copied a piece at a time, each flushed, the Run button
showing the bytes that go into the flash (`Program 52% 16.0/30.8 KB`,
half the file's: a UF2 block carries 256 bytes of flash), and is done
when the volume goes, the boot ROM restarting the board once it has every
block (`Flashed 30.8 KB in 3.0 s`); still there 10 s after, it failed. A
`.uf2` that is not a UF2, or that has no block of the RP2040's family
for an RP2040, is said before anything is copied. With no picotool and no
volume, blit says so (`picotool is not installed on this Mac, and no
RPI-RP2 volume is mounted: hold BOOTSEL while plugging the board in`);
with two such volumes, which one is the board's is not known, and it
says that. macOS may say the volume was not ejected properly as the
board restarts.

Vivado, when it is not on the PATH (its `settings64.sh` not sourced),
is looked for where AMD installs it, the newest version there:
`/tools/Xilinx/VERSION/Vivado/bin/vivado` (2025.1 on) or
`/tools/Xilinx/Vivado/VERSION/bin/vivado` (before), and the same under
`/opt/Xilinx`. A `hw_server` it starts (none was running) is ended with
it, so that openFPGALoader can use the cable at once; one that was
running already is left as it was, and one left by a run that failed or was
stopped keeps the cable for about a minute. Choosing
the board again in the probe picker keeps a board set to Vivado so.

OpenOCD's, esptool's, openFPGALoader's, Vivado's, picotool's,
dfu-util's and iceprog's output reaches the terminal through a pipe, where
each prints the same progress as on a terminal; probe-rs (whose bars are
not drawn at all when its output is not a terminal), pyOCD (whose bar has
no percent there), ecpprog (whose IDCODE and status lines a pipe holds
back until it ends), J-Link Commander, STM32CubeProgrammer and pgrcmd are
given the terminal itself.


**Only if changed.** A flash that went well is remembered for the board,
for as long as blit runs: a hash of what the image puts into the target
(an ELF's loadable segments, so a build that changed only its debug
information is the same image; any other file whole), with the tool,
the probe and the target. "Flash the board" with the same again does
not run the tool, and the row and the button say `Not flashed: unchanged
since the last flash`. "Flash anyway" flashes it whatever was flashed
before. A flash that failed, was stopped or whose tab was closed is never
remembered as done, and the board's flash before it is forgotten too.

**Only the sectors that changed.** Flashed once well, a board flashed
again with a changed image (the same tool, probe and target) has only
the flash sectors written whose contents changed. Each sector the new
image puts bytes into is compared with the same sector as the last image
left it (the image's bytes, 0xff where it has none, as an erased sector
reads); those that differ are written whole as `.bin` files in the
project's `.blit/flash/` (ignored by git), next ones joined, and the
summary says how many: `Flashed 40.2 KB in 1.2 s, verified · 1 of 3
sectors written, 2 unchanged`. OpenOCD is given `program FILE ADDRESS
verify` for each run of sectors (each erases only the sectors it
covers), probe-rs a download of each `.bin` at its base address, pyOCD
`FILE@ADDRESS` for each, STM32CubeProgrammer `-w FILE ADDRESS -v` for
each. When every sector changed, none did, the image has bytes outside
the flash (an ELF that loads into RAM), or the tool is another
(esptool, J-Link, picotool, dfu-util, OpenOCD for an ESP32), the image
is flashed whole, as is the first flash after blit starts (what is on
the board is not known before) and "Flash anyway".

The sectors are those blit knows for the board's `chip`: an
STM32H742/743/750/753's 128 KB sectors, eight a bank, bank 2 at
0x08100000 (H72x/H73x one bank; H7A3/B3 8 KB), F2/F4's 16, 64 and 128
KB, F7's, and for the families with small pages (F0, F1, F3, G0, G4,
L0 to L5, U0, U5, WB, WL, C0, H5) 8 KB, a multiple of each of their
pages; an RP2040's and RP2350's 4 KB from 0x10000000; an nRF5x's 4 KB
from 0. The flash object's `sectors` gives another layout, as spans of
COUNTxSIZE from a start, a bank after a `;`
(`"0x08000000:4x16K,1x64K,7x128K;0x08100000:4x16K,1x64K,7x128K"`), and
`"sectors": false` always flashes the whole image.

**Connecting under reset.** Firmware that turns its SWD pins into GPIO,
sleeps in a low-power mode, or faults as soon as it starts leaves the
probe nothing to connect to: the tool says so (`unable to connect to the
target`, `Error: init mode failed`, `No STM32 target found`,
`DP initialisation failed`). When a flash fails that way, blit says that
**Flash the board, connecting under reset** (`\hU`) holds the chip in
reset while the probe connects, so that none of the firmware has run.
That command flashes the whole image once, through the board's tool's own
words for it: OpenOCD `reset_config srst_only srst_nogate
connect_assert_srst`, probe-rs `--connect-under-reset`, pyOCD
`--connect under-reset`, STM32CubeProgrammer `mode=UR`. The probe's
reset line has to reach the chip's NRST (an ST-LINK on a Nucleo's does).
For a board that always needs it, the flash object's `"under_reset":
true` does it on every flash. A tool with no such word (esptool,
picotool, dfu-util) says so instead of flashing. When even that cannot
reach the chip, **Board actions…** has **Mass-erase a chip that will not
connect** (below).

**Programming an FPGA.** For a board flashed with openFPGALoader,
"Flash the board" and "Program the FPGA (SRAM)" load the bitstream into
its SRAM (a task of kind `program`), every time: what is in SRAM is gone
when the board's power is, which blit cannot see. "Program the FPGA's
flash" writes it into the board's flash (`-f --verify`), and is not run
again with the same bitstream, as a flash is not.

Through Vivado, the board's flash is written as the part it is, which
Vivado cannot find out by itself: the flash object's `cfgmem`, named as
Vivado's `get_cfgmem_parts` lists it, else the one blit knows for the
board (`"board": "basys3"`: `mx25l3273f-spi-x1_x2_x4`, the Macronix
MX25L3233F of today's Basys 3, which Vivado names so; an older Basys 3
has a Spansion `s25fl032p-spi-x1_x2_x4`). With neither, blit says the
flash part is needed. A part that is not the one on the board fails
before anything is erased, in Vivado's words (`Flash Programming
Unsuccessful. Part selected s25fl032p, but part mx25l3273f detected.`).
The bitstream is written for the SPI bus width it was made with
(`BITSTREAM.CONFIG.SPI_BUSWIDTH`, 1 unless set), which blit reads from it,
as `write_cfgmem` takes no other. After, the FPGA boots from its flash,
and the summary is `Flashed in 54.0 s, verified` (the time
`program_hw_cfgmem` gives itself).

```json
"board": {
  "probe": {"kind": "ftdi", "serial": "210183BF7C78", "usb": "0403:6010"},
  "chip": "xc7a35tcpg236-1",
  "flash": {"tool": "vivado", "board": "basys3", "cfgmem": "mx25l3273f-spi-x1_x2_x4"}
}
```

### Debugging the board

F5 on a run configuration with a board (one whose `debug` names no
debugger of its own) debugs the board through its **preset**: the board's
`debug`, else the one its probe's kind says (probe-rs for an ST-LINK or a
CMSIS-DAP probe, `jlink` for a J-Link, `esp` for Espressif's
USB-Serial/JTAG, `blackmagic` for a Black Magic Probe). It builds the
configuration (its `build`, as Run does), flashes the board as [Flashing
the board](#flashing-the-board) does (only if the image changed: else the
row says `Not flashed: unchanged since the last flash`), then starts the
preset's gdb server and the cross gdb, resets and halts the board, and
runs to `main` (`app_main` on an ESP32), where it stops. The Debug tab
says *Flashing the board…* meanwhile, and a flash that fails starts
nothing. After a flash the probe is waited for, up to 10 s, until it is
on the USB again (an ESP32's USB-Serial/JTAG comes back only once the
program flashed has started). A board with no flash tool is loaded by gdb itself (`load`,
after the reset). From there it is a debugging session as any other:
breakpoints, steps, the call stack, the variables and the registers, the
debug console (where `monitor ...` reaches the gdb server). An RTOS's
tasks that the gdb server lists (OpenOCD's FreeRTOS support, on by default
in Espressif's) are the Debug tab's threads. Restart builds, flashes (if
changed), resets and runs to `main` again, the breakpoints kept (the last
session's gdb server is gone before the next starts). Shift+F5 lets the
board go, and it runs on; the gdb server ends with the session: none is
left behind.

*Attach to the running board* (Command search, or **Attach to the board**
in the Debug tab) connects to the board as it is: nothing built, flashed
or reset; it stops where it is, to look at a hung program, and Shift+F5
lets it run on. (On an ESP32, Espressif's OpenOCD resets the chip as gdb
connects when the program has turned on memory protection, as ESP-IDF's
do, unless it is told the flash's size is 0; attaching tells it so, which
leaves only the core's own breakpoints, two on an ESP32-S3.)

```json
"board": {
  "probe": { "kind": "stlink", "serial": "004D00283133510F37363734", "usb": "0483:374e" },
  "chip": "STM32F411CEUx",
  "elf": "build/fw.elf",
  "debug": { "preset": "openocd", "gdb": "arm-none-eabi-gdb", "port": 3333, "main": "main" }
}
```

| Preset | What it starts |
|---|---|
| `probe-rs` | `probe-rs gdb --chip CHIP --probe VID:PID:SERIAL --non-interactive --gdb-connection-string 127.0.0.1:1337`, gdb attached to it; reset with `monitor reset halt` |
| `openocd` | started by gdb itself through a pipe (`target remote \| openocd -c 'gdb_port pipe' -c 'tcl_port disabled' -c 'telnet_port disabled' -f INTERFACE -c 'adapter serial SERIAL' -f TARGET`, an ST-LINK V2 by `adapter usb location` as in flashing, and the target resumed when gdb lets go), the same scripts as flashing takes (the flash object's `interface` and `target`, else the probe's and the chip's) |
| `jlink` | `JLinkGDBServerCLExe -device CHIP -if SWD -speed 4000 -port 2331 -swoport 2332 -telnetport 2333 -select USB=SERIAL -singlerun -nogui`; reset with `monitor reset` |
| `esp` | Espressif's OpenOCD (`openocd-esp32`, else `openocd`) through a pipe, as `openocd`, with `interface/esp_usb_jtag.cfg` and `target/esp32s3.cfg`; Espressif's gdb for the chip (`xtensa-esp32s3-elf-gdb`, `riscv32-esp-elf-gdb`); two hardware watchpoints; to `app_main` |
| `blackmagic` | no server: the probe's own GDB port (`probe.gdb`, which the probe picker writes) as `-iex 'target extended-remote PORT' -iex 'monitor swd_scan'` on gdb's command line, then `attach 1`; loaded by gdb |
| `pyocd` | `pyocd gdbserver -t CHIP -u SERIAL -p 3333 -T 3334` (the chip as pyOCD's target type, in lower case) |
| `qemu` | QEMU started by gdb through a pipe: `qemu-system-arm -M MACHINE -nographic -monitor none -serial none -kernel ELF -S -gdb stdio` (`qemu-system-riscv32` for a RISC-V ELF); ended with the session. With semihosting or RTT shown, QEMU runs beside gdb with its gdb stub on a Unix socket of the session's own in `/tmp` on the machine it runs on (`debug.port` given: that TCP port), so that two sessions at once never meet. Attaching: to a QEMU already running with its gdb port (`-s`, or `-gdb tcp::PORT`) |
| `renode` | `renode --disable-gui SCRIPT -e 'machine StartGdbServer 3333'`, or with no script `-e 'mach create' -e 'machine LoadPlatformDescription @PLATFORM' -e 'sysbus LoadELF @ELF'`; `monitor start`; ended with the session |
| `wokwi` | `wokwi-cli --timeout 0 --gdb-server-port 3333 --elf ELF .` from the project's folder (its `wokwi.toml` and `diagram.json`): Wokwi's simulator on its servers, with the token in `WOKWI_CLI_TOKEN`, paused until gdb attaches (gdb waits up to a minute for its port); ended with the session. Attaching: to a `wokwi-cli -g PORT` already running |

The `debug` object's other members: `gdb`, the gdb to use (else the one
for the ELF's machine: `arm-none-eabi-gdb` or `gdb-multiarch` for Arm,
Espressif's for the chip for Xtensa, `riscv32-esp-elf-gdb`,
`riscv64-unknown-elf-gdb`, `riscv-none-elf-gdb`, `riscv64-elf-gdb` or
`gdb-multiarch` for RISC-V, and last the plain `gdb` where it is built
for that architecture too, as Arch Linux's and Fedora's are; read from
the ELF's header, else guessed from
the chip); `port`, the gdb server's (the defaults above); `machine`,
QEMU's machine (`mps2-an385`, `netduinoplus2`, `olimex-stm32-h405`, ...)
or Renode's platform (a `.repl`), else the chip; `script`, Renode's
`.resc`, which loads the ELF; `main`, where F5 runs to; and `symbols`,
another image's ELF (from the project's folder) whose symbols gdb adds
once attached (`add-symbol-file`), so that a TrustZone project's secure
and non-secure images are debugged together: `elf` the one flashed and
run, `symbols` the other (flashed by its own run configuration). The run
configuration's own `debug.arguments` and `debug.after`, where it has
them, are laid over the preset's and run after its commands.

**Time travel under QEMU.** *Record the firmware under QEMU* (`\dRq`)
runs the run configuration's board (its debug preset `qemu`) in QEMU's
record mode in a terminal tab: the guest runs deterministically
(`-icount shift=auto,rr=record`), its inputs logged to a file and its
first state kept as a snapshot in a small qcow2 of its own, until the
run is stopped (*Stop the build*) once the bug has happened. The ELF it
ran is kept beside the log, in blit's cache (`qemu-rr/`), so a rebuild
does not spoil the recording. *Replay a QEMU recording…* (`\dRQ`, the
newest, or chosen where there are several) debugs it again with QEMU in
replay mode: the run goes as it went, and Step back, Step back into,
Step back out and Continue backwards work as for rr, QEMU going back to
the snapshot and replaying forward to the step before. A HardFault
caught in a recording can be stepped back to the store that caused it.
QEMU models few of an STM32's peripherals, so this suits logic more
than drivers; ESP32 and RP2040 are not in upstream QEMU. It needs
`qemu-img` beside QEMU.

**Chained sessions.** A run configuration's `debug.chain` names other
run configurations, in order, whose sessions start after its own: a
second core, the network core of an nRF53, a bootloader and its
application. F5 starts the configuration's session; once it has first
stopped (at `main`), it is kept aside and the next one in the chain is
built, flashed and started as F5 would start it, and so on. All of them
are then listed under *Sessions* in the Debug tab, with the last in
front, and the configuration that began the chain is chosen again. If a
session in the chain ends before it stops, the rest are not started, and
blit says which one ended.

```json
{ "name": "m7", "program": "build/cm7.elf", "board": { ... },
  "debug": { "chain": ["m4"] } },
{ "name": "m4", "program": "build/cm4.elf", "board": { ... } }
```

The gdb must be 14 or later, built with Python (gdb's DAP is written in
it): where it is not installed, too old, or built without Python, F5 says
so with the machine (`arm-none-eabi-gdb is not installed on this Mac (nor
gdb-multiarch, a gdb built for Arm)`, `arm-none-eabi-gdb on this Mac was built without
Python, which gdb -i dap needs`: the Arm GNU Toolchain's own
`arm-none-eabi-gdb` is one; its `arm-none-eabi-gdb-py`, or a package
manager's `arm-none-eabi-gdb`, has Python), and the same for the gdb
server. When the attach fails, what the server last said as an error
follows gdb's words. In a project on another machine the gdb, the server
and the probe are that machine's.

#### The fault report

When the board stops in a fault, wherever it stopped (paused in a hung
board's fault handler, at a breakpoint there, or on its own), a **Fault**
section at the top of the Debug tab says what it is in a line, and the
line that faulted says it too:

```
UsageFault: UNDEFINSTR, undefined instruction; thread stack (PSP); no FPU frame; stacked PC 0x08001a3c in motor.c:212
```

**Peripherals.** A board whose run configuration names its SVD (`"svd":
"STM32H743.svd"` in its `board`, from the folder) has its peripheral
registers to look at while it is stopped. **Show the peripherals** opens a
tab of the chip's peripherals (from the SVD: `derivedFrom`, `dim` arrays
and clusters as it says), a line each with its base address. Enter on one
opens it: each register read with the debugger (`readMemory`, the word it
is in), its value, and under it each field, its bits, its value and the
name the SVD gives that value (`IMPLEMENTER [31:24] = 0x41  ARM`). A
register that reading changes (the SVD's `readAction`: a status register
that clears as it is read) is never read, and says so; a write-only one is
not either. Those open are read again at each stop. While the board is
stopped, **Cmd+I** (Vim's `K`) on `PERIPH->REG` in the source (as CMSIS's
headers name them: `USART2->CR1`) shows that register: its address, size,
access and description, its value now and its fields (in hex, as the tab
writes them).

Without `board.svd`, the SVD of the chip's pack is used when *Find the
pack for this chip…* has fetched it before. On a Cortex-M (as the SVD's
`<cpu>` says, else as its registers say at a stop) the core's own
peripherals are added after the chip's, at the architecture's addresses,
so a board with no SVD at all still has them: **NVIC**, each interrupt's
enable, pending, active and priority (as wide as the SVD's
`nvicPrioBits`), named from the SVD's interrupts (`USART2`); **SCB**, with
CPUID, ICSR, VTOR, AIRCR, the handler priorities and the fault status
registers; **SysTick**; and the **MPU** (the v6-M, v7-M or v8-M layout:
RNR chooses the region RBAR and the rest show). A chip's own SCB, SysTick
or MPU, where its SVD has one, stays in their place; its NVIC gives way.

The tab's keys, while the board is stopped:

- **F2** on a register writes it whole (a number: `0x1234`, `0b101`,
  `42`); on a field, its named values to choose from (or a number), and
  only that field is written: the register is read, the field changed in
  it, and written back, with the bits of the other fields that a 1 clears
  or a 0 sets (the SVD's `modifiedWriteValues`: `oneToClear`, ...)
  written as the value that leaves them as they are. Read-only fields and
  registers, and a field of a register that cannot be read, say why not.
  The register is read again after.
- **Right** and **Left** open and shut a peripheral (Enter too); **Enter**
  on a register reads it again, even one that reading changes.
- **r** reads the open peripherals again, and the register under the
  cursor even where reading it changes it.
- **h** shows values in hex, binary or decimal in turn.
- **p** pins the peripheral to the top (kept in the folder's session).
- **/** filters by the name of a peripheral, its group or a register;
  nothing typed shows them all.

Values that changed since the stop before are in the accent colour.

**Live watch.** **Watch live…** adds an expression, a global's or a
static's (`motor.speed`, `samples[3]`, `state`), to the **Live watch**
tab, whose values update by themselves while the board runs:

```
Live watch · 10 Hz · OpenOCD's Tcl port · running
total  = 2726724423  unsigned int  0x20000000
mode   = RUN (1)  enum mode  0x20000004
gains  = {1, 0.5, 0.25}  float [3]  0x20000008
```

At a stop, the debugger says what each expression is: its address, its
size and its type (gdb's `ptype`, typedefs resolved); then its bytes are
read through a second connection to the board's server, which gdb cannot
give while the board runs: OpenOCD's Tcl port (`read_memory`; OpenOCD
serves gdb and this at once, and a Cortex-M reads its memory while it
runs), or QEMU's QMP (`xp`). A session started while the tab has
expressions opens that connection; one started with none reads from the
next session on. probe-rs's gdb server holds the probe alone, so for an
ST-LINK or CMSIS-DAP board live watch needs `"debug": "openocd"` in its
`board`; J-Link and pyOCD are not had yet. Values are read only while the
tab is in front, and the tab is drawn again only when one changes; those
that changed in the last read are in the accent colour. Expressions are
kept in the folder's session.

The tab's keys: **a** adds an expression, **Enter** changes the one under
the cursor (nothing typed takes it away), **d** or **Delete** takes it
away, **h** shows values in hex or not, **+** and **-** change the rate
(1, 2, 5, 10, 20, 50, 100, 200, 500 or 1000 reads a second; 10 at
first; how fast the server answers is the real limit), **p** plots the
values (or stops plotting them), **t** sets the trigger, **r** arms a
single capture again.

**Probes in the source.** **Probe this** (`\dl`) on a global or a
static in the editor (the name the cursor is in, a member's path with
it, or the selection) adds it to the live watch and draws it in the
source: while the board runs, each line in view that names it ends with
its value, the least and most it has been since the session began, and a
sparkline of its last 24 reads, taken at the live watch's rate. At a
stop the inline values take their place. Probes are read whatever tab is
in front. A local can't be probed, since its address is only its frame's
or it lives in a register: blit asks gdb where the name lives and says
so on its lines instead of showing a stale value. **Probe this** on a
probed name removes it; **Remove the probes** (`\du`) removes them all.
Probes last as long as blit runs, as the live watch's expressions do.

**The live watch as a scope.** **Plot the live watch** (**p** in its tab,
`\hw`) writes every read's values to a VCD in blit's cache, which a wave
tab beside it follows, each value an analog lane (an array's elements one
each, `gains_0`, `gains_1`, ...; a struct's bytes are not plotted). While
it is plotted, the values are read whatever tab is in front. With no
trigger it rolls: each read is added at the end, as the serial monitor's
plot does. **Set the live watch's trigger…** (**t**, `\hW`) takes one of
its expressions, an edge and a level, and how many samples to keep
before the edge and to take from it:

```
total rises 2147483648 pre 50 post 200 single
motor.speed falls 0
error crosses 10 pre 0 post 500
```

`rises` is a read below the level followed by one at or above it,
`falls` the other way, `crosses` either. The plot then shows only the
capture: the samples before the edge (as many as were read, up to
`pre`), the one that met it and those after it, its time 0 the first of
them, with a `trigger` lane that steps to 1 at the edge. In normal mode
(the default) each new edge's capture takes the last one's place; with
`single` the first is kept and the trigger waits until **r** arms it
again. An empty trigger goes back to rolling. The tab's first line says
the trigger, how many samples were read and how many captures made.
Reads come no faster than the server answers each (a few hundred a
second through OpenOCD's Tcl port at best), so an edge shorter than
that between two reads is not seen.

**Show the fault report** (that section's row, or Command search) opens
it wide in a tab: every bit set in words, the stacked frame and the
faulting address where it is valid. Enter on the stacked PC (or LR,
mepc, EPC1, A0) shows its source and its instructions: the faulting
frame chosen in the call stack where gdb unwound through the exception,
else the line the ELF names, with the disassembly in the tab beside it.
The section goes when the board runs on.

- **Cortex-M.** A stop with IPSR 3 to 7 (HardFault, MemManage, BusFault,
  UsageFault, SecureFault), or in a fault handler by its name (CMSIS's
  `HardFault_Handler` and the rest, the Pico SDK's `isr_hardfault`,
  libopencm3's `hard_fault_handler`). The report reads CPUID, CFSR, HFSR,
  MMFAR, BFAR and AFSR (`0xE000ED28` to `0xE000ED3C`), and on ARMv8-M
  with the Security Extension SFSR and SFAR; EXC_RETURN from LR, else
  from gdb's frame for the exception: which stack the core stacked the
  frame on (PSP, or MSP at the exception's entry) and whether it stacked
  the FPU's state (26 words, not 8); then the stacked R0 to R3, R12, LR,
  PC and xPSR, and the stack pointer before the exception. A HardFault
  forced from a configurable fault says which. An imprecise bus fault
  on a Cortex-M3 or M4 says that `ACTLR.DISDEFWBUF` makes such faults
  precise (or that it is set already). A Cortex-M0, M0+ or M23 has no
  fault status registers: the report says so and gives the stacked
  frame.
- **RISC-V.** A stop in the trap handler (its PC in the function at
  mtvec's base) for an exception: mcause named from the privileged
  specification, mepc, and mtval (the faulting address, or the
  instruction's bits, as the cause has it).
- **Xtensa (ESP32, ESP32-S3).** With a debugger attached, ESP-IDF's panic
  handler sets a breakpoint at the instruction that faulted and returns
  to it, so the board stops there: EXCCAUSE (named as ESP-IDF names it,
  `StoreProhibited`), EPC1 and EXCVADDR, from the core's registers.
  Stopped in the panic handler itself, they come from the frame it was
  given (`xt_unhandled_exception`'s or `panicHandler`'s `frame`), with
  A0's return address; ESP-IDF's own causes (an interrupt watchdog, a
  double exception) are named. On a RISC-V ESP32 (C3, C6) the same:
  stopped at the breakpoint ESP-IDF's panic handler has the debugger set
  (the PC at mepc, by a trigger), mcause, mepc and mtval from the core's
  registers; in the panic handler, from its frame.

The registers come from the debugger's Registers scope and the memory
from its readMemory, so any of the presets' gdbs gives them; the names
come from the board's ELF, read off the main thread. On QEMU every bus
fault is precise, a store's too (a real Cortex-M3's write buffer makes a
store's imprecise).

#### Cycles, pins and clocks

**Count cycles between stops (DWT), or stop counting** (`\hy`), at a
stop of a board's session, starts the Cortex-M's cycle counter (DEMCR's
TRCENA, DWT_CTRL's CYCCNTENA) from zero; at the next stop (F5 on to a
breakpoint on the second line) blit says how many cycles ran, and the
time at the core's clock: `Since the last stop: 12345 cycles, 30.9 µs at
400 MHz`. The counter is zeroed again at each stop, so each breakpoint
after says the cycles since the one before, until the command is run
again. The clock is the board's `swo.cpu_hz`, else the firmware's
`SystemCoreClock` read at the first stop. The counter runs through
interrupts and is 32 bits (10.7 s at 400 MHz); an M0 or M0+ has none.

**Measure cycles over the selected lines (DWT)** (`\hY`) does the same
between two lines without placing breakpoints by hand: it puts
breakpoints of its own (hollow until the debugger takes them, and never
saved with the folder's session) on the first and the last line selected.
At the stop on the first it starts the counter and goes on by itself; at
the stop on the second it says the count after that line, *4210 cycles,
10.5 µs at 400 MHz from line 12*, and takes its breakpoints away. Its breakpoint on the first line goes as
soon as counting starts, so a line that runs again before the second,
such as a `for` line whose loop test is at the bottom (at `-O1` gdb puts
that line at the loop's start and at its back edge), does not stop on
each pass: every stop's halt and resume would add some 35 cycles to the
count. A line that already had a breakpoint of yours keeps it; its stops
before the second line go on counting, and the count says how many there
were. The count includes the few
cycles the core takes to leave the first line's breakpoint: on an H743,
26005 from the `for` line of a loop the chip itself timed at 25997, and
26012 from the line before it. **Measure cycles from this line**
(`\hA`) and **Measure cycles to this line** (`\hE`) choose the two
lines one at a time, from the cursor, for lines too far apart to select.
If the session is already stopped on the first line, counting starts at
once. Ending the session takes the breakpoints away too.

**Show the GPIO pins** (`\hg`) opens a **GPIO** tab that reads each
port's registers at every stop (MODER, OTYPER, OSPEEDR, PUPDR, IDR, ODR,
AFRL, AFRH) and lists each pin: its mode (input, output, analog, an
alternate function by number), output type, speed and pull, and its
input and output levels (`PA5   output push-pull, low speed  in 1  out
1`). The addresses are those of the board's `chip` (STM32H7, F2/F4/F7,
and the families with GPIO on AHB2); `r` reads them again.

**Show the PIO state machines** (`\hI`) opens a **PIO** tab for an
RP2040 or RP2350 (the board's `chip`; or any chip whose SVD names PIO0,
PIO1 and PIO2), read at every stop: for each block its IRQ flags, and for
each of its four state machines whether it runs (or is stalled), its
program counter and the instruction there, disassembled as pioasm's
disassembler writes it with the side-set and delay the machine is set up
for (`jmp !x, 11 side 1 [1]`), its FIFOs' levels against their depth (8
when joined), its clock divider, wrap and autopush or autopull
thresholds, and what FDEBUG says has gone wrong since it was cleared (a
pull from an empty TX FIFO, a push to a full RX one). The RX FIFOs are
never read (a read pops one), nor the instruction memory (it cannot be
read). The program a machine runs is found among the project's: pioasm's
headers (`ws2812.pio.h`, which the Pico SDK's `pico_generate_pio_header`
writes in the build folder, or one kept beside the source), and a `.pio`
with none, assembled by pioasm for this; the one whose wrap the
machine's lies at, holding the machine's instruction where the machine is
(a jump's target moved by where it was loaded). Its name and its
instruction's line in the `.pio` follow (`· ws2812 +1 (ws2812.pio:12)`);
Enter goes there. `r` reads it all again.

**PIO programs.** A `.pio` file is coloured by the assembly grammar (its
directives, labels, instructions, `;` comments), and checked by pioasm
as it is opened and saved: its errors in the Problems tab, under
"PIO (pioasm)", at their line and column. pioasm is the PATH's, else the
one the Pico SDK's CMake built in the build folder (`build/pioasm`), the
Pico extension for VS Code's (`~/.pico-sdk/tools/VERSION/pioasm`), or
PlatformIO's (`tool-pioasm-rp2040-earlephilhower`); with none, nothing is
said.

**Show the clock tree** (`\hc`) opens a **Clock tree** tab: the CubeMX
project's RCC settings in the folder (the oscillators, PLL1's /M, ×N and
P, Q, R, SYSCLK and its source, the AHB and APB dividers, with the
frequencies CubeMX stored), and, at a stop of an STM32H7 board's
session, the same worked out from RCC's registers as the firmware left
them (CR, CFGR, D1CFGR to D3CFGR, PLLCKSELR, PLL1DIVR, read at every
stop): what CubeMX was told and what the chip runs at, one above the
other. HSE's frequency comes from the .ioc's `HSE_VALUE`.

### Where the bytes are

**Show where the bytes are** reads the board's firmware (the run
configuration's `board.elf`, else its program) and the map the linker
wrote beside it (`fw.map` or `fw.elf.map`, else the newest `.map` in its
folder; GNU ld's and LLD's are both read), and shows them in a **Sizes**
tab as a tree, with a **Treemap** tab beside it:

```
FLASH 4.0 KB of 512.0 KB (0.8%) · RAM 352 B of 128.0 KB (0.3%)
from fw.map (GNU ld map)
▾ FLASH  4.0 KB
  ▾ .text  3.9 KB  97.7%
    ▾ libg_nano.a(libc_a-nano-svfprintf.o)  1.1 KB  27.1%
        pulled in by libg_nano.a(libc_a-snprintf.o) (_svfprintf_r)
      ▸ .text  1.0 KB  94.7%
    ▸ main.o  74 B  1.9%
    .data (its load copy)  84 B  2.1%
▾ RAM  352 B
  ▸ .bss  268 B  76.1%
  ▸ .data  84 B  23.9%
▸ Discarded input sections  390 B
```

Each memory region holds its output sections, each section the objects
and archive members in it (a member says which file and symbol pulled it
in), each of those its input sections, and those their symbols. A
section copied from flash to RAM at startup is in both: where it runs,
and as its load copy where it is stored. With no map, the ELF's sections
and symbols are shown.

In the Sizes tab, **Enter** opens or shuts a node, and the treemap shows
the children of the one opened, two levels deep; on a symbol or input
section it opens the source the ELF says it is from. **Backspace** shows
the treemap's parent, **s** sorts by name or by size, and **/** shows only
the nodes whose names have what is typed, with those above them.

Each showing keeps the map in `sizes/<configuration>/` of [the folder blit keeps for the project](#where-blit-keeps-things)
(the last ten that differ). **Compare the sizes with an earlier build…**
lists them by when they were made; the one chosen is compared with this
build, and each node says how much it grew or shrank (new or gone), the
biggest movers first.

### Linker scripts

In a GNU ld script (`.ld`, `.lds`), the Outline lists its MEMORY
regions, each with its origin and length, and its output sections, each
with the region it goes to and the one it is loaded from (`.data  >
RAM_D1 AT> FLASH`). Go to definition (F12, Vim's `gd`) goes from a
region's name after `>` or in `ORIGIN(RAM)` to its line in MEMORY, from a
symbol to where the script assigns it (`_estack = ...`, `PROVIDE(end =
.)`). The hover over a region says its origin, length and end, how much
of it the newest linker map uses (beside the board's ELF, else under the
folder: `used 212.4 KB of 512.0 KB (41.5%)`), and the sections in it; over
a section, where it is placed and loaded from; over a symbol, what it is
set to. Completion offers the script's own regions, sections and symbols
first (each with what it is: `RAM_D1  region 0x24000000, 512K`), then
ld's commands and functions (`KEEP`, `ALIGN`, `ORIGIN`, `PROVIDE`...). No
language server is needed.

### Board actions

**Board actions…** lists what can be done to the board without a debug
session, using the tool the board's run configuration flashes with:

| Tool | Actions |
|---|---|
| probe-rs | erase the chip; recover a locked chip (`--allow-erase-all`); reset |
| OpenOCD | erase (`flash erase_sector 0 0 last`); reset; halt; resume |
| J-Link | erase; reset; halt; resume |
| pyOCD | erase; reset |
| esptool (ESP32) | erase the flash; reset; show the eFuses (`espefuse summary`) |
| STM32CubeProgrammer | erase (`-e all`); reset (`-rst`) |

An STM32 board also gets **Show the option bytes** and **Remove
read-out protection** (level 1 to 0, which erases the flash), through
STM32CubeProgrammer's CLI. An nRF board gets **Recover a locked chip**
(`nrfutil device recover`). Each action runs in the Build tab's
output. The probe and port are the board's.

The option bytes and eFuses each open as a table of name, value and
meaning, grouped as the tool groups them. Press `r` to read them again.
In the option bytes, Enter writes the value you type (`-ob NAME=VALUE`),
then reads the table again.

**Actions that cannot be undone are not listed unless the board opts
in.** These are read-out protection level 2 (RDP `0xCC`, which turns the
debug port off for good) and burning an eFuse; the list says which it
leaves out, and why. Opting in means adding
`"actions": { "irreversible": true }` to the board in `.blit/run.json`.
Even then blit asks once, stating the effect in words, with "Don't" as
the first answer and the command it runs under the question. Without the
opt-in, the eFuses table is read only, and writing RDP `0xCC` in the
option bytes is refused. An erase (and Remove read-out protection, which
erases) asks first too, the command shown. A board flashed through the
STM32 DFU boot ROM gets its STM32 actions over USB (`-c port=usb1`), not
through a probe it may not have.

**Mass erase, connecting under reset.** For a board flashed with
probe-rs, OpenOCD, pyOCD or STM32CubeProgrammer, Board actions… also lists
**Mass-erase a chip that will not connect**: the whole flash erased with
the probe connecting under reset (probe-rs `erase --allow-erase-all
--connect-under-reset`, OpenOCD `connect_assert_srst` then `flash
erase_sector 0 0 last`, pyOCD `erase --chip --connect under-reset`,
STM32CubeProgrammer `mode=UR -e all`), which gets past firmware that
locks the probe out as it starts. blit asks first: "Mass erase: the
whole flash goes, the program and any data or keys kept in it, and
cannot be had back", with "Don't" first and the command under it.
STM32CubeProgrammer also gets **Reset the board, connecting under
reset** (`mode=UR -rst`).

### An ESP32's partition table and NVS

**Show the partition table (ESP-IDF)** (`\ h e p`) shows the
project's partition table on a page: the CSV in front, else the one
sdkconfig names (`CONFIG_PARTITION_TABLE_CUSTOM_FILENAME`) or ESP-IDF's
built-in table it picks (single app, large single app, two OTA), else
`partitions.csv`. Offsets left out are worked out as ESP-IDF's
`gen_esp32part.py` does (after the table at `CONFIG_PARTITION_TABLE_OFFSET`,
apps on 64 KB boundaries, data on 4 KB), sizes may have K and M, and each
row has its offset, end and size; partitions that overlap, an app not on a
64 KB boundary, and one that runs past the flash's end (sdkconfig's
`CONFIG_ESPTOOLPY_FLASHSIZE`) are said on their rows.

**Read the NVS from the board (ESP-IDF)** (`\ h e n`) reads the nvs
partition off the board with esptool (`read_flash`, with the board's port
and chip from its run configuration) in a terminal tab, then shows its
keys on a page: namespace, key, type and value (numbers, strings, and
blobs as their first bytes in hex with their size), and how many pages
are active, full and empty. **Show an NVS image…** (`\ h e N`) does
the same for a file: a dump, or one `nvs_partition_gen.py` made.

### Bench instruments (SCPI)

**Connect to an instrument (SCPI)…** (`\ h h c`) opens a tab on a
bench supply, multimeter, scope or load that speaks SCPI. Type its address:

- a LAN instrument by its host (`192.168.1.50`, port 5025 unless you give
  one: `scope.lab:5555`), or VISA's `TCPIP0::HOST::PORT::SOCKET`. This needs
  nothing installed;
- a USBTMC device file (`/dev/usbtmc0`, Linux) or a serial port
  (`/dev/ttyUSB0@9600`; 9600 baud unless given);
- any other VISA resource (`USB0::0x1AB1::0x04CE::DS1ZA1::INSTR`,
  `TCPIP::host::INSTR`, `GPIB0::5::INSTR`), opened through PyVISA (`pip
  install pyvisa pyvisa-py`; `BLIT_VISA_BACKEND=@py` picks pyvisa-py over a
  system VISA, `BLIT_SCPI_PYTHON` the Python).

The tab asks `*IDN?` first, and keeps a transcript. `i` (or Enter) sends a
command; a query (one whose header ends with `?`) has its answer shown under
it, with a 3-second timeout. **Send the lines to the instrument**
(`\ h h s`) sends the editor's selection, or the line the cursor is on
(the cursor then moves down a line), to the instrument connected last.
That way a file of SCPI lines is a script you step through; `#` starts a
comment. `l` logs a reading: type a query and how often (`MEAS:VOLT? every
0.5`). Its number goes into a wave tab beside the transcript as it comes,
to measure and compare there (a supply's current next to the firmware's
own trace); `x` stops. Each instrument's link runs on its own thread, so a
slow one never holds up the window. Closing its tab closes the link.

### A USB device's descriptors

**Show a USB device's descriptors…** (`\ h h u`) lists the USB devices
plugged in (the board's first, when its run configuration names its serial
port) and shows what the one picked enumerated as. On Linux the
descriptors come from sysfs; on macOS from the device through IOKit. No
tool is needed either way. The page has the device (vendor and product ids,
strings, USB version and speed, class, EP0's size), each configuration
(length, power, attributes), its interface associations, interfaces (class
named: CDC ACM, HID, mass storage, DFU, USBTMC…), their class-specific
descriptors (CDC's header, call management, ACM and union, HID's report
length, DFU's transfer size) and endpoints (address, type, packet size,
interval).

Above the tree come the mistakes device firmware makes, as errors and
warnings: lengths that don't add up (`wTotalLength`, a `bLength` past the
end), counts that don't match (`bNumInterfaces`, `bNumEndpoints`,
`bNumConfigurations`), interface numbers that skip, an endpoint used by
two interfaces, packet sizes and intervals the speed doesn't allow (a
full-speed bulk endpoint on a high-speed device), a CDC function in a
composite device without an interface association (the serial port that
never appears on Windows), a CDC union naming an interface that isn't
there, and a missing serial number string.

### BLE devices

**Scan for BLE devices…** (`\ h h b`) listens for five seconds and
lists what is advertising nearby: name, address, signal strength (the
nearest first) and the services it advertises. The one picked is connected
to in a tab of its GATT: each service, and under it each characteristic
with its UUID, name and properties. In the tab, Enter (or `r`) reads the
characteristic at the cursor, and its value is shown in hex, as text when
it is text, and as a number when it is 1 to 4 bytes. `w` writes one (bytes
in hex, `01ff`, or `"text"`), and `n` turns its notifications on or off,
the values coming in as they change, with a count. One device at a time:
connecting to another lets the first go, as does closing the tab. This is
for checking an ESP32's or a Pico W's GATT server from the machine you
work on.

The radio is reached through bleak (MIT), in a helper of blit's own
(`blit_ble.py`), run with a Python venv blit makes for it
(`~/.local/share/blit/venvs/blit-ble`) when you first scan and agree to
install it. On macOS the first scan asks for Bluetooth permission for
blit; on Linux it goes through BlueZ.

### Filesystem images

**Build the filesystem image…** (`\ h H b`) makes a LittleFS, SPIFFS or
FAT image from a folder of files (`data/` when there is one, else the one
picked) for the board's flash:

- In an ESP-IDF project it is for a partition of the table that holds a
  filesystem (a `data` partition of subtype `spiffs`, `littlefs` or `fat`;
  the one picked, when there are several), which gives its size and offset.
  A `spiffs` partition holds LittleFS when the project uses esp_littlefs
  (its component in `idf_component.yml`, `managed_components` or
  `components`). The image is built with `mklittlefs`, ESP-IDF's
  `spiffsgen.py` (else `mkspiffs`), or ESP-IDF's `wl_fatfsgen.py` (FAT in
  its wear-levelling layer, as `esp_vfs_fat_spiflash` mounts it).
- For an RP2040 or RP2350 (or any other board) type its kind, size and
  flash address (`littlefs 1M 0x10100000`, for arduino-pico's or
  littlefs-lib's region). FAT without ESP-IDF is made with mtools.

The image goes in `build/`, and **Flash the filesystem image**
(`\ h H f`) writes the last one built to the board: with esptool at the
partition's offset (the board's chip and port from its run configuration),
or with picotool at the flash address.

**Show a filesystem image…** (`\ h H s`) unpacks an image (LittleFS and
FAT are told by their bytes; for SPIFFS, which has no magic, you're asked)
with mklittlefs, mkspiffs or mtools into a folder of blit's, and lists its
files with their sizes; each opens with a click. **Read the filesystem from
the board (ESP-IDF)** (`\ h H r`) reads the partition off the board
with esptool first. A FAT partition the board has written to may be
shifted by wear levelling, and then can't be read as it is.

### Signed images and MCUboot's slots

**Sign the image (MCUboot)…** (`\ h V s`) runs MCUboot's `imgtool
sign` on the board's image. Its command line is guessed from the project
and shown in the box first, to change before Enter runs it: the `.pem` key
in the project, the `.bin` beside the board's ELF, a 0x200-byte header,
version 1.0.0 and a 0x60000-byte slot. Set these to your bootloader's
layout; add `--confirm` for an image that needs no test boot, or `--pad`
to fill the slot. The line is remembered for next time. When it's signed,
the image is shown as **Show an MCUboot image…** (`\ h V i`) shows one:
its version, sizes, flags (encrypted, non-bootable, RAM-loaded…) and its
TLVs in a table. Its SHA-256 is checked against its bytes here, and with
imgtool and a key in the project its signature is checked by `imgtool
verify`, which is said at the bottom of the window. (`pip install imgtool`
installs it; `imgtool keygen -k root-ec-p256.pem -t ecdsa-p256` makes a
key.)

**Read the MCUboot slots from the board…** (`\ h V r`) asks for the
primary slot's address, the secondary's and their size (from your
bootloader's flash map), and reads each slot's header and trailer: through
the debugger while the board is stopped in a session, else OpenOCD, or
esptool for an ESP32. The page says what is in each slot (its version, or
erased), each trailer's magic, `image_ok` and `copy_done`, and what MCUboot
does at the next reset: nothing, a test swap (reverted unless the new image
confirms itself), a permanent one, or a revert of an unconfirmed test.

### Wokwi

[Wokwi](https://wokwi.com) simulates ESP32, STM32 and RP2040 boards
with the parts wired to them in its `diagram.json` (LEDs, displays,
buttons, sensors). blit runs it through `wokwi-cli`, from the project's
folder, which needs a `wokwi.toml` (`wokwi-cli init` writes it and the
diagram) and the token from Wokwi's CI dashboard in `WOKWI_CLI_TOKEN`:
the simulation runs on Wokwi's servers. blit says so when either is
missing.

- **Simulate the board in Wokwi** (`\ h h w`) runs it in a terminal
  with its serial port shown there, and what you type goes to it, until
  you stop it.
- **Run a Wokwi scenario…** (`\ h h W`) offers the project's scenarios
  (YAML files of a `name`, a `version` and `steps`) and runs the one
  picked, for 2 minutes of simulated time at most. When it ends, blit
  says whether it passed, failed or timed out, and opens what the
  diagram's logic analyser captured (`build/wokwi.vcd`) as waves.
- **F5** on a board whose `debug` is `"wokwi"` debugs the simulation,
  as any board is (see the presets above).

### TrustZone's two images

**Check the TrustZone images (secure and non-secure)…** (`\ h V t`)
checks an Armv8-M project's two images against each other (STM32L5, U5
and H5; RP2350's Arm cores). They are the board's `elf` and
`debug.symbols` where its run configuration has both, else the two asked
for, in either order: the secure one is the one with entry functions.
A page says:

- **Entry functions**: each `cmse_nonsecure_entry` function
  (`__acle_se_NAME` in the secure image), its veneer (`NAME`), whether
  the veneer starts with an SG instruction and is in `.gnu.sgstubs`,
  and where the non-secure image calls it. A function with no veneer
  means the secure image wasn't linked with `--cmse-implib`.
- **Stale calls**: the non-secure image has each veneer's address from
  the import library it was linked against (`--out-implib`). When the
  secure image is built again and its veneers move, a non-secure image
  not linked again calls where a veneer no longer is, and faults with
  INVEP. blit marks such a call stale and says to build the non-secure
  image again.
- **Where they load**: each image's code, data and RAM. Overlap is a
  problem; STM32's secure alias (address bit 28 set: flash at
  `0x0C000000`, SRAM at `0x30000000`) counts as the same memory as its
  non-secure address.
- **The SAU**, as the project's CMSIS partition header sets it up
  (`partition_<device>.h`'s `SAU_INIT_*`, as STM32CubeMX writes it; one
  under a `Secure` folder first): each veneer must be in a non-secure
  callable region, and the non-secure image's memory in non-secure
  regions. Where the SAU is set up in code instead (the Pico SDK's
  RP2350), this part is left out.

### A CAN bus

**Watch the CAN bus…** (`\ h q w`) asks for the interface and records
what goes by on it: a SocketCAN one (`can0`, `vcan0`) through can-utils'
`candump -L`, or an adapter python-can drives, typed as
`INTERFACE:CHANNEL` (`slcan:/dev/tty.usbmodem1`, `pcan:PCAN_USBBUS1`,
`gs_usb:0`; on a Mac, where there is no SocketCAN, this is the way).
**Open a CAN log…** (`\ h q o`) reads a log instead: `candump -L`'s
lines, candump's own layout, python-can's logger's, or a Vector ASC log.

Either way the frames go through the project's DBC (the `.dbc` there is,
or the one picked when there are several; with none they are shown raw)
into the **CAN bus** tab: a row for each id, with its message's name, how
many frames came, their period and the last one's bytes, and under it its
signals decoded (Intel and Motorola byte orders, signed ones, factor,
offset and unit, multiplexed signals by their multiplexer's value, and
value tables' names: `Gear = Drive`). The same frames go into a VCD in a
wave tab beside it, each message's signals a trace (with the bus's id,
length and data), so a signal can be measured and compared there as any
other. While watching, the tab and the wave read on as frames come.

In the tab, `s` (or **Send a CAN frame…**, `Space h q s`) sends one, typed
as cansend takes it (`123#DEADBEEF`, `18FEF100#01`, `123#R`; put the
interface first for another bus), with `cansend` or python-can; `x` (or
**Stop watching the CAN bus**) stops watching.

**Show the ULP programs (ESP-IDF)** (`\ h e u`) shows the programs
the project's build made for the ultra-low-power coprocessor (the
ESP32's FSM ULP, the S2's and S3's ULP RISC-V, the LP core on the C5,
C6 and P4), each from its folder under `build/esp-idf` (what
`ulp_embed_binary` makes: `NAME.ld` and `NAME.elf`). For each, the page
says how much RTC memory it takes against what sdkconfig reserves
(`CONFIG_ULP_COPROC_RESERVE_MEM`; more is a problem), and lists the
variables it shares with the main core (`ulp_NAME`) with their
addresses, sizes and the lines of the main core's code that use them.
On the FSM ULP, which writes only the low 16 bits of a variable (the
high half holds the address of the instruction that wrote it), a read
in the main core's code that doesn't mask it (`& UINT16_MAX`,
`& 0xFFFF`, a `uint16_t` cast) is warned of. **Watch the ULP's
variables live (ESP-IDF)** (`\ h e U`) puts them all in the live
watch, so you can see them change while the board runs.

**Show the heap trace (ESP-IDF)** (`\ h e h`) reads what ESP-IDF's
heap tracing printed. Have the firmware call `heap_trace_init_standalone()`
with a buffer of records, then `heap_trace_start(HEAP_TRACE_LEAKS)` (or
`HEAP_TRACE_ALL`) and `heap_trace_stop()` around the code in question, then
`heap_trace_dump()`; with the serial monitor (or a saved log) in front, the
command takes the last dump in it. Each record's callers are found in the
board's ELF, and the records are put together by call site: the first
caller outside the heap's own functions (malloc, heap_caps_*, operator
new…). The page has a row for each site (allocations, bytes, and how many
are still allocated, the leaks first) and the largest site's callers. The
sites with allocations not freed go in the quickfix list, to step through
in the source. When the records filled up, the page says so: later
allocations were not recorded.

**Check secure boot and flash encryption (ESP-IDF)** (`\ h e s`)
puts what the project's sdkconfig asks for (secure boot v1 or v2, or
signed apps alone; flash encryption in development or release mode) next
to what the chip has burnt, read with `espefuse summary` when there is an
ESP32 board in the run configurations. Under that come plain findings,
dangers first:

- a chip that will not boot this build (secure boot or encryption burnt,
  and the project built without it);
- what the next boot burns for good (secure boot's key digest, release
  mode's encryption key), and how many turns development mode's count
  has left;
- the signing key not there, or committed to git, or in the folder and
  not in `.gitignore`;
- a partition table too early for a secure boot bootloader, `nvs` marked
  encrypted, NVS left unencrypted, and the insecure options left on.

Nothing here burns an eFuse. **Make a secure boot signing key
(espsecure)** (`\ h e K`) makes the key sdkconfig names (the
`espsecure` command line shown first), and never over a key that's
already there, which boards may trust.

### DMA buffers, caches and the MPU (STM32H7)

**Check the DMA buffers, caches and MPU (STM32H7)** (`\hC`) finds the
mistakes that make an H7's DMA transfers read stale or wrong bytes
without any fault, and lists them in the Problems tab, each at the HAL
call that uses the buffer, with why:

- a buffer in DTCM (0x20000000), which DMA1, DMA2 and MDMA's AXI port
  cannot reach (an error);
- a buffer used by BDMA (LPUART1, SPI6, I2C4, SAI4, ADC3, DFSDM2, as the
  handle's `Instance` says) outside SRAM4 (0x38000000), the only RAM
  BDMA reaches (an error);
- with the data cache on (`SCB_EnableDCache` in the sources), a buffer
  in cacheable RAM (AXI SRAM, SRAM1 to SRAM4) that no non-cacheable MPU
  region covers (the regions `HAL_MPU_ConfigRegion` sets, read from the
  assignments before each call) and that is not 32-byte aligned and
  sized, or that the sources never clean (`SCB_CleanDCache_by_Addr`,
  before a transmit) or invalidate (`SCB_InvalidateDCache_by_Addr`,
  after a receive) (warnings);
- a buffer that is not a global or static in the ELF (a local's address
  given to DMA, gone by the time the transfer ends: a warning).

The buffers' addresses and sizes come from the board's ELF (else the
newest `.elf` under the folder); the calls (`HAL_xxx_..._DMA(&h, buf,
n)`, `HAL_DMA_Start`'s source and destination), MPU regions and cache
calls from the project's own `.c` and `.cpp` files (ST's `Drivers/` and
`Middlewares/` left out), read off the main thread. The check knows an
H7's memory map; another chip is read as one, which blit says.

### Stack depth

**Show the stack depth** reads the stack usage files that GCC writes
when the firmware is compiled with `-fstack-usage` (a `.su` file for
each object, with each function's frame) and `-fcallgraph-info=su` (a
`.ci` file for each object, with its calls; GCC 10 and later). blit looks
for them under the build folder of the board's ELF (else the folder's
`build/`, else the folder itself). For CMake, add
`add_compile_options(-fstack-usage -fcallgraph-info=su)`.

The **Stack depth** tab lists each entry point, meaning each function that
nothing calls (`main`, the interrupt handlers), with its worst-case
depth: its own frame plus the deepest path through what it calls. The
deepest entry point is opened along the path that reaches that depth.
Each function also shows its own frame. Next to a depth, blit says when it
cannot be bounded:

- recursive (a call back into a function on the path, marked `↻`);
- a frame of unbounded size (`alloca`, a variable-length array);
- calls through a pointer (not followed);
- calls code with no stack data (a library built without `-fstack-usage`,
  counted as zero).

Enter goes to the function in its source, and Tab opens or shuts its
calls. `/` filters by name and also lists matching functions that are
called from elsewhere. With only `.su` files, the tab lists each
function's frame, largest first.

### A register's number as its fields

**Show the bit fields of the number at the cursor** (`\cB`) splits a
number written to a peripheral's register (`USART1->CR1 = 0x200C;`,
`WRITE_REG(USART1->CR1, 0x200C)`, `SET_BIT`, `CLEAR_BIT`, `MODIFY_REG`)
into the register's fields from the board's SVD (the session's, else
the run configuration's `board.svd`): each field's bits, its value, the
SVD's name for it and its description, the highest bits first. Choosing
a field flips a one-bit field, offers a field's named values, or asks
for a wider field's number; the number is written again as it was (`0x`
and its digits, more where needed, `u` or `UL`; C++'s `'` groups), as
one step to undo, and the list comes back for the next field.

The same works in SystemVerilog for a constant of a packed struct's type
(`localparam cfg_t CFG = 7'h2D;`, `cfg_t c = ...`, `cfg_t'(...)`): its
fields from the typedef in the files open, an enum's names for a field of
that enum type, the number written again as `7'h..`.

### Which interrupts and tasks share which globals

**Show which interrupts and tasks share which globals** (`\hh`) reads the
project's C and C++ and finds its entry points:

- `main`, `app_main`, and Arduino's `setup` and `loop`.
- Interrupt handlers by name (`*_IRQHandler`, `*_Handler`, `*_isr`), by
  an interrupt attribute, or by registration (`irq_set_exclusive_handler`,
  `gpio_set_irq_enabled_with_callback`, `add_repeating_timer_ms`,
  `gpio_isr_handler_add`, `esp_intr_alloc`, `attachInterrupt`, ...).
  STM32 HAL callbacks (`HAL_*Callback`) count too, since they run in the
  interrupt that calls them.
- Tasks: `xTaskCreate` and its forms, `osThreadNew`, `k_thread_create`,
  `multicore_launch_core1`, and a FreeRTOS timer's callback.

From each entry point it follows the calls to the project's functions
and notes every global read and written on the way, and whether
interrupts were off (a critical section) or a mutex was held. The report
lists the candidate races first: a global an interrupt writes and a task
reads or writes with interrupts on, one that isn't `volatile` though an
interrupt writes it, two tasks using one with no critical section or
mutex, and, as worth a look, a task writing one an interrupt reads (a
problem for anything wider than one word). Then comes a grid of entry
points against the globals two or more of them use, with R and W, `!`
where some use is with interrupts on and `·` where all of it is
protected. Each line links to its place in the source. `_Atomic`
globals are left out of the candidates.

These are candidates, not proof. The sources are read by their words,
with no preprocessor and no types, so code under `#if` counts whichever
branch it's in, calls through function pointers aren't followed, and a
local is told from a global only by being declared in the function.

### RTOS tasks and queues

**Show the RTOS's tasks and queues** opens the **Kernel** tab, which
reads FreeRTOS's state (or Zephyr's or ThreadX's, below) each time a
board's session stops. gdb is asked
for the layouts of the kernel's structures from the firmware's debug
information, and the kernel's lists are then read from the board's
memory. The tab lists:

- each task, highest priority first, with its state (running, ready,
  blocked, suspended, deleted) and priority. An inherited priority is
  shown with the task's own priority beside it.
- what a blocked task waits on: receiving from or sending to a queue,
  taking a semaphore or mutex, a notification, or a delay.
- each task's stack: the bytes free now, the least it has had free (the
  part of FreeRTOS's 0xA5 fill still untouched), and its size where the
  build records `pxEndOfStack`.
- the queues, semaphores and mutexes that the queue registry names
  (`vQueueAddToRegistry`, with `configQUEUE_REGISTRY_SIZE` above 0): how
  many items each holds, who waits on it, and which task holds a mutex.

**Enter** on a task goes to what it waits on, and on a mutex to the task
that holds it. **r** reads everything again. Once the session ends, the
tab keeps what it read at the last stop. Builds with more than one core
(ESP-IDF's FreeRTOS, FreeRTOS SMP) mark the task running on each core.
tasks.c must be built with debug information (`-g`), and the board must
use gdb, as all of blit's board presets do.

Under **Heap** it shows FreeRTOS's heap, found by the variables each
heap_N.c keeps:

- heap_4 and heap_5: the bytes free now (`xFreeBytesRemaining`), the
  least there have ever been (`xMinimumEverFreeBytesRemaining`), the
  allocations and frees made, and the free list walked from `xStart` to
  `pxEnd`, each free block with its address and size, the largest and the
  sum. heap_4's size is its `ucHeap`'s; heap_5's regions are given at run
  time, so its size is not known. FreeRTOS 11's heap protector
  (`configENABLE_HEAP_PROTECTOR`) is undone with the build's
  `xHeapCanary`. A list that runs into a block that was given out, or
  past 4096 blocks, is cut there and said to be.
- heap_2: the bytes free and its free list (which it keeps by size and
  never joins); it keeps no least-ever free.
- heap_1: the bytes left of `ucHeap`; it never frees.
- heap_3 is the C library's `malloc`, which keeps nothing FreeRTOS's own
  that can be read: the tab says so, as for a build with no heap.

The same tab lists **Zephyr**'s and **ThreadX**'s threads. For Zephyr,
the list in `_kernel.threads` (kept only with `CONFIG_THREAD_MONITOR=y`,
which `CONFIG_DEBUG_THREAD_INFO` turns on; without it the tab says so),
each thread's name (`CONFIG_THREAD_NAME`; else its address), priority
(below 0 a cooperative thread), state (running, ready, blocked on a wait
queue, sleeping, suspended, dead) and stack (free now from its saved
stack pointer, and the least it has had free from the 0xAA fill of
`CONFIG_INIT_STACKS`). For ThreadX, the ring of created threads from
`_tx_thread_created_ptr`, each with its priority, state, the queue,
semaphore, mutex, event flags or pool it waits on by name, and its stack
(the 0xEF fill of ThreadX's stack checking). Both are sorted with the
most urgent first, the lowest number. Their queues and heaps are not
read.

### GPU traces across processes, and GPU memory

"Open a trace…" also reads rocprofv3's CSV output (`--output-format
csv`): any of its files (`PID_kernel_trace.csv`, `…_hip_api_trace.csv`,
`…_rccl_api_trace.csv`, `…_memory_copy_trace.csv`,
`…_marker_api_trace.csv`, `…_memory_allocation_trace.csv`) opens all of
them in its folder, and those of the other processes of the run in the
folders beside it (rocprofv3's `%hostname%/%pid%`), on one timeline. A
multi-GPU job run as `mpirun -np 8 rocprofv3 --kernel-trace
--hip-runtime-trace --rccl-trace --memory-allocation-trace
--output-format csv -d out -- ./train` is read from any one of its files:

- **RCCL collectives**, first: a lane for each process with its RCCL
  calls (`ncclAllReduce`, `ncclAllGather`...), so a rank that comes late
  to a collective, or spends longer in it, stands out against the
  others. The link traffic between GPUs is not in rocprofv3's CSV, and is
  not shown.
- **Each process**: its threads' HIP, RCCL and marker calls, its GPUs'
  queues with their kernels (a kernel's VGPRs, SGPRs, LDS, scratch,
  work-group and grid in its fields), its copies, and a counter lane for
  each GPU's memory in use (MiB) over time, from its allocations and
  frees.

**Show the trace's GPU memory** (`\pM`) opens what the allocations came
to in the Docs tab: for each process, its allocations and frees, each
GPU's peak in use and what was left at exit, and what was never freed,
largest first, with its address, size, GPU and the call that allocated it
(`hipMalloc`, `hipMallocManaged`..., by its correlation id). (Read from
CSV files written to rocprofv3's documented columns, not from a real
multi-GPU run.)

### RTOS timeline (SystemView)

The Kernel tab shows the tasks as they are when the board stops. To see
them over time, as the program runs, blit reads SEGGER SystemView's
recordings. The program records with SEGGER's SystemView target code
(FreeRTOS, Zephyr, embOS and ThreadX all have its hooks; ESP-IDF's
`apptrace` writes the same format) and sends its packets over RTT, on a
channel named `SysView`.

- **Live, over RTT.** "Open the board's RTT" opens the `SysView` channel
  as a tab like the others, but sends it SystemView's start command (and
  asks for the task list and the system's description, as SEGGER's own
  host does) and keeps the packets instead of printing them. The tab
  shows one line that counts what has come: `SystemView: 1,834 events, 5
  tasks, 2.40 s`. It keeps 256 MB at most. With probe-rs, whose RTT
  cannot send down a channel before it is open, the program must call
  `SEGGER_SYSVIEW_Start()` itself.
- **Show the RTOS timeline (SystemView)** (Space h L) writes what the
  channel has sent so far to blit's cache, as a `.SVDat` file that
  SystemView itself opens too, and opens it in the **Trace** tab. With no
  SysView channel open, it asks for a recording to open. Opening a
  `.SVDat` file (from the tree, Go to file, or the command line) does the
  same.
- **Restart the SystemView recording** (Space h Q) stops the recording on
  the target, drops what was kept, and starts it again: a timeline from
  now.

In the Trace tab, the system (from the description's `N=`) is a group
with a track for each task, in the order they were created, named from
the task list. A task's track has two rows: the times it was ready, and
inside them the times it ran. A ready span says why the task stopped
being ready (`blocked, cause N`, SystemView's cause code). Interrupts
have a track of their own, named from the description (`I#15=SysTick`)
or by number. There are tracks for the timers (when there are any),
idle time, the program's marks (`SEGGER_SYSVIEW_MarkStart`/`Stop`, and
`SEGGER_SYSVIEW_Mark` as instants), and a **CPU load %** counter: the
time not idle in each millisecond. What a task printed with
`SEGGER_SYSVIEW_Print*` is an instant on its track, and the target's
overflow (packets it dropped) is an instant on the group, with the
count in the tab's line.

The reader was written from SEGGER's published target source (the
packet IDs, the variable-length numbers, the timestamp deltas). The
tests feed it recordings encoded by blit's own test code from that
source, not ones made by SystemView on a board, so a recording that
reads wrongly is worth a report with the `.SVDat`.

### Firmware images

An ELF (`.elf`, `.axf`), Intel HEX (`.hex`), S-records (`.srec`, `.s19`,
`.s28`, `.s37`, `.mot`), a UF2 or a `.bin` opens as what it is: a tab of
the address ranges it puts bytes into, with its size and entry, and what
its header says (a UF2's family and blocks, an S-record's header; an
ESP32 app image, a `.bin` starting with 0xE9, its chip, flash mode and
size, and each segment's load address and where that is). An ELF's tab
also lists its loadable segments, its sections (code, data, read-only,
zeroed) and its symbols, biggest first (**s** sorts them by address).
**Enter** on a range, a section or a symbol shows its bytes in a hex tab;
a section's as it is where it runs. A `.hex` or `.srec` that is not one
opens as text.

**Compare with another image…** compares the image in front (else the
board's firmware) with one chosen: a tab says they are the same, or lists
the address ranges where bytes differ and those only one of them has.
Enter on one shows both images' bytes there.

**Read the flash back and compare** reads what the board holds where its
firmware goes, and compares the two: through the board's session while it
is stopped (F5, then F6), else through OpenOCD's `dump_image` (the board
running on), with the probe and target its flash settings name. It
answers "is what is on the chip what I built".

### Kconfig (ESP-IDF)

**Configure the project (Kconfig)** shows an ESP-IDF project's
configuration in a tab, the way menuconfig does, without a terminal:
blit runs `idf.py confserver` (ESP-IDF's JSON server for IDEs) with the
same environment as the Build tab's ESP-IDF tasks, reads the menus from
`build/config/kconfig_menus.json` (which CMake writes as it configures,
the first thing confserver does), and asks the server for every value.

Each line is a menu (`▸` shut, `▾` open), a choice (its option chosen
after it, the options under it as `( )` and `(•)`), a switch (`[ ]`,
`[x]`), or a number or text (`Title: value`), with its symbol's name
after it; `•` marks a value that is not its default. Only what the
server says is visible is shown, so a setting that depends on a switch
appears when the switch is turned on.

| Key | What it does |
|---|---|
| Enter | turns a switch on or off, chooses an option, opens or shuts a menu or choice, or asks for a number or text (checked against its range) |
| Tab | opens or shuts the line's children (a switch that has some, too) |
| `/` | filters by title or symbol name; the menus above each match are opened |
| `?` | shows the line's help, whether it has its default value, and what it depends on |
| `d` | puts its default back (ESP-IDF's confserver protocol 3) |
| `s` | saves to `sdkconfig` |

Each change is sent to the server as it is made and the tab shows what
it changed; nothing is written until `s`. The first line says whether
there are changes not saved. Closing the tab ends the server. A project
on another machine is configured with its Menuconfig task instead.

### STM32CubeMX projects (.ioc)

Opening a `.ioc`, or **Show the CubeMX project's pins and clocks** (the
`.ioc` in front, else the folder's), shows the project in two tabs.
**Pins** lists every pin of the package in order of position, with what
CubeMX assigned it (`GPIO_Output`, `USART2_TX`, `SYS_JTMS-SWDIO`), its
label, and its mode; power, reset and boot pins are dimmed. Below them
come the modes that have no pin (SysTick), the peripherals in use, and
the clocks as CubeMX stored them in the file (`SYSCLK 72 MHz`, `APB1
36 MHz`), followed by RCC's sources, multipliers and dividers. blit does
not solve the clock tree: these are the values CubeMX worked out when it
last saved the project. **Package** draws the chip, with each pin in its
place, coloured by what it is used for (GPIO, a peripheral, the system's
debug and oscillator pins, power), and its name and label beside it; a
BGA's or WLCSP's balls are drawn as a grid. "Open as text" shows the
file itself.

| Key (in Pins) | What it does |
|---|---|
| Enter | assigns the pin: `GPIO_Output`, `GPIO_Input`, `GPIO_Analog`, one of the signals the pin can carry, or `Reset_State` to free it |
| `l` | sets the pin's label (its `GPIO_Label`) |
| `g` | runs CubeMX's code generator on the project (`STM32CubeMX -q` with `config load` and `project generate`), its output in the Build tab |
| `f` | fetches the MCU's pin data, when it is not here (it asks first) |

Each change is written to the `.ioc` at once. Only the pin's own keys
and the pin list change; every other line is kept as it was, so CubeMX
opens the file as before. A peripheral signal assigned this way still
needs its peripheral's mode set in CubeMX.

The package and each pin's signals come from ST's pin data: the MCU's
file from [STM32_open_pin_data](https://github.com/STMicroelectronics/STM32_open_pin_data)
(BSD-3-Clause), which holds the same files as CubeMX's own `db/mcu`.
blit looks for it in `BLIT_STM32_PIN_DATA`, in
`~/.local/share/blit/stm32-pins`, and where CubeMX is installed
(`~/STM32CubeMX`, `/Applications/STMicroelectronics/STM32CubeMX.app`,
`/opt/st/stm32cubemx`). If none has it, the Pins tab still lists the
assigned pins, and `f` offers to fetch the one file (15 to 150 KB) into
`~/.local/share/blit/stm32-pins`, naming it and where it comes from
before anything is fetched. CubeMX itself is found on the `PATH`, in
those same places, or through `BLIT_CUBEMX`; ST's installer needs an
account on st.com, so blit does not offer to install it.

**USER CODE blocks.** In a C file CubeMX generates (one with
`/* USER CODE BEGIN ... */` and `/* USER CODE END ... */` lines), the
lines inside each block are marked in the gutter with a green bar: what
is kept when CubeMX generates the code again. The first edit outside the
blocks in such a file says that it will be lost, once a file.

**Preview CubeMX's generation** (`\hG`) generates the code from a copy
of the project's .ioc into a folder of its own under blit's cache (the
project's `Core` copied in first, so that its USER CODE is kept as it
would be), then compares it with the project's files (`diff -ru`, ST's
`Drivers` and `Middlewares` left out) in the Build tab: what the next
"Generate code" would change, without changing anything.

**KiCad schematics.** **Show the schematic (KiCad)** (`\hhk`) takes the
project's root schematic: the `.kicad_sch` beside the folder's
`.kicad_pro`, or the one in front (its project's root if it is a sheet).
It lists the parts and nets on a page and, where KiCad's `kicad-cli` is
installed (on the PATH, or in KiCad's Mac app), opens the root sheet drawn
as SVG in an image tab. **Check the schematic against the CubeMX pins
(KiCad)** (`\hhK`) finds the MCU (the part with the most port pins, `PA0`
and on, preferring one whose value names the `.ioc`'s part) and compares
each of its pins with the `.ioc`. A pin the `.ioc` assigns that the
schematic connects to nothing, and a pin wired in the schematic that the
`.ioc` leaves free, are warnings. So are SDA and SCL, or MOSI and MISO,
crossed between net name and signal. A UART net named TX on an RX pin
(often named from the other end), and a net whose name doesn't match the
pin's label, are notes. They show on a page and as problems on the
`.ioc`'s line for the pin. The nets come from `kicad-cli sch export
netlist` when it is there. Without it, blit reads the schematic files
itself:

- symbols from the schematic's embedded library, rotated, then mirrored;
- wires joined at their ends and at junctions (a wire end on another wire's middle needs a junction, as in KiCad);
- labels local to their sheet, global labels everywhere;
- power symbols named by their value;
- hierarchical labels joined to their sheet's pins, with sheets followed.

Buses are not followed. On the test project (KiCad 9, two sheets) the
files read this way give the same nets as `kicad-cli`.

### Power traces (PPK2)

**Record the board's current with a PPK2…** records a Nordic Power
Profiler Kit II: the board's current, and the PPK2's eight logic inputs,
in a wave tab beside what you were in that follows them as they come.
Choose the way the PPK2 is wired: as an ampere meter (the board powered
on its own, at the voltage you choose, which the PPK2's calibration
takes) or as a source meter (the PPK2 powers the board at that voltage,
and stops powering it when the recording stops); `source 1800` or
`ampere 3000` typed sets any voltage from 0.8 V to 5 V. **Stop recording
the PPK2** ends it; the tab keeps what it has.

The current is the PPK2's 100,000 samples a second averaged to 10,000,
in microamps (`current_uA`), with the lowest and highest sample of each
(`lowest_uA`, `highest_uA`) so that a spike shorter than 0.1 ms still
shows; each is a plot (see "Plots" under Waves), and the logic inputs
are `D0` to `D7`. The markers, `v` and the cursor measure between
edges as in any dump; the recording is a VCD in blit's cache
(`numbers/`, dropped after a day).

The PPK2 is talked to through [ppk2-api](https://github.com/IRNAS/ppk2-api-python)
(IRNAS, GPL-2.0), run by a helper of blit's (`blit_ppk2.py`, written to
`~/.local/share/blit/ppk2/`) in a process of its own: blit neither links
nor ships it. The first time, blit offers to install it and pyserial
(ppk2-api 0.9.2, 16 KB, and pyserial 3.5, 91 KB, from PyPI) into a venv
of its own (`~/.local/share/blit/venvs/blit-ppk2`), saying so before
anything is fetched. The first PPK2 plugged in is used.

**Energy per region.** To measure what a piece of code costs, drive a
GPIO high around it and wire the GPIO to one of the PPK2's logic inputs:

```c
HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_SET);    // STM32 HAL
radio_send(packet);
HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_RESET);
// ESP-IDF: gpio_set_level(GPIO_NUM_5, 1) ... 0; Pico SDK: gpio_put(5, 1) ... 0
```

The board can name the inputs in its run configuration, `"board": { ...,
"ppk2": { "D0": "radio send", "D3": "sensor read" } }`. **Show the
energy per region** (`\he`) reads the last recording (this session's, or
the newest in blit's cache) and writes a table. For each input that went
high it gives the passes, the energy of each on average, the time high,
the energy in all, its share and the mean current. A last row covers the
time in no region. The voltage is the one the recording was made at,
and energy is current times that voltage over time, from the samples
averaged to 0.1 ms, so a region shorter than that is measured only as
well as its share of a 0.1 ms bin. This works the same on ESP32, RP2040
and STM32, since it needs only a GPIO. Energy per function, from the
SWO's PC samples lined up against the current, isn't done yet: blit's
SWO reader hasn't been tried on a board.

### Crash dumps decoded

When a firmware crashes and its dump comes out in a task's or a run's
output, or in a serial tab (see "The serial monitor"), each address in
it is told as its function and line of source,
in dim lines under the line that gave it, and the innermost frame of the
project's own code is a problem (`Crash at motor.c:9 in store
(StoreProhibited)`), its frames the problem's notes:

```
Backtrace: 0x4200d676:0x3fc9a0a0 0x42009135:0x3fc9a0c0 0x42009121:0x3fc9a0e0
0x4200d676: store at /home/me/crash/main/motor.c:8
 (inlined by) pid_step at /home/me/crash/main/motor.c:14
0x42009135: motor_run at /home/me/crash/main/motor.c:21
0x42009121: app_main at /home/me/crash/main/crash_main.c:10
```

The lines are written into the terminal after the dump's, as `idf.py
monitor` writes its own, so the transcript and a saved log keep them;
Cmd+click on one opens its place. The dumps read:

- **ESP-IDF** (and Arduino-ESP32, which is ESP-IDF underneath): `Guru
  Meditation Error: Core  0 panic'ed (...)`, every PC of its `Backtrace:`
  on Xtensa (ESP32, -S2, -S3), the register dump's `MEPC` and `RA` on
  RISC-V (-C3, -C6, -H2, -P4), and `abort() was called at PC 0x...`. A
  backtrace with no crash (the task watchdog's, `esp_backtrace_print`'s)
  is decoded too, and is no problem.
- **Your own format**: `crash` in a run configuration, a Lua pattern
  (as `blit.build.matcher` takes them) or a list of them. A line one of
  them takes is a dump's, and the hexadecimal numbers in its first
  capture (the whole match, with no capture) are its addresses,
  innermost first; lines one after another that they take are one dump:

```json
{ "name": "fw", "program": "build/fw.elf",
  "board": { "elf": "build/fw.elf" },
  "crash": "^bt:(.*)$" }
```

The ELF is the board's `elf` of the task's run configuration (for a
task of the Build tab's, of the one the Run button runs, else the first
with a board; for a serial tab, of the configuration whose board's port
it is), else the newest `*.elf` or `*.axf` the build made in the
project (`.pio` included). blit reads it itself (ELF32 and ELF64,
DWARF 2 to 5, sections compressed with zlib; no `addr2line` is run), when
a dump first needs it, and keeps it until it changes; a unit's line
table and functions are read the first time an address in it is asked
about (a 4 MB ESP32 ELF: under a millisecond to open, a few microseconds
an address). In a project on another machine the ELF is read through
the connection. An address the ELF has no code at (the ROM's) is left
out; with no ELF at all, one line under the first dump says why. A
frame's file is the project's own when it is under the project and not
in `build`, `managed_components`, `.pio` or `_deps`; with none of its
own, the problem is at the innermost frame with a place. The same crash
again (a board that crashes at each start) is the one problem, its count
on its row. A task whose command is `idf.py ... monitor` (or
esp-idf-monitor), which decodes its own, has no lines added, and a
program whose own decoded lines are seen after a dump has none added to
the dumps after; the problems are still added.

### The serial monitor

A serial port is a terminal tab whose program is the device: what the
board sends is drawn as a terminal draws it (ANSI colours, Cmd+click on a
`file:line`, Cmd+F, Shift+Page Up into the history, "Open the terminal's
lines as text"), and what you type goes to the board. It opens in the
terminals' split along the bottom, with the keyboard on it. blit opens
the port itself, through termios, on both systems; no monitor program is
run.

- **"Open a serial port…"** lists the ports of the USB devices plugged
  in, named as the probe picker names them, with their serial numbers
  (`cu.usbmodem1101  Pico SDK USB serial (RP2040) (Pico)
  A58565170D696C53`). On Linux each row ends with its
  `/dev/serial/by-id` name, which the tab opens it by. A port already
  open in a tab says `(open)`, and Enter on it shows that tab. A path
  typed (`/dev/ttyAMA0`) opens that port. On a project on another machine
  that machine's ports come first, each ending `on box` (listed by blit's
  agent there), then this machine's; a path typed is on the project's
  machine, and `ssh://box/dev/ttyUSB1` names a port there from anywhere.
- **"Open the board's serial monitor"** opens the port of the board of
  the run configuration the Run button runs (`serial.port`, else the
  port of the device with the probe's serial number), at `serial.baud`,
  in one step; a second time, it shows the tab it opened. On a project on
  another machine the board's port is that machine's.

The tab is named for its port and speed (`cu.usbmodem1101 115200`;
`ttyACM0 230400 8E1` when the framing is not 8N1; `ttyACM0 on box
115200` for a port on another machine), and says `(opening)`,
`(gone)` or `(released)` while the port is not open. A line from the
board ending in LF alone starts a new line, as CR LF does; CR alone goes
back along the line (a count written over itself). The port is opened
for blit alone: another program that opens it (esptool, a second
monitor) is refused, and a port another program has is said on the tab
(`[ttyACM0 is in use by another program, trying again]`) and tried again
until it is free. A port the user may not open says which group owns it
(`it belongs to the uucp group, and eren is not in it`).

**Resets and flashing.** When the board leaves USB (a reset, a flash, a
cable pulled) the tab stays, says `[gone at 14:02:03.120 (hung up);
waiting for A58565170D696C53]`, and waits for a device with the same
serial number (and the same interface) to come back, at whatever path it
comes back at, then opens it again; that line becomes `[gone from
14:02:03.120 to 14:02:05.880, 2.8 s (hung up)]`. "Flash the board" lets
go of the board's port (by its probe's serial number, or its port) before
the flash tool starts, so the tool can open it, and opens it again when
the tool has ended (`[released for flashing from ... to ..., 6.3 s]`).

**On another machine.** A port on the machine of an ssh project (the lab
box the board is plugged into) is as one here: blit's agent there runs as
the port's pump (`blit-agent --serial PORT SPEED`, see "Working on
another machine"), which opens the port there, waits there for the same
serial number after a hang-up, lets go of it for a flash run there (the
board's flash runs its tool on that machine) and takes it again, and
sets DTR, RTS, the speed and breaks as they are asked for, each step of a
reset at its own time there, whatever the connection's delay. What the
board sends comes back as the pump's output, under the connection's flow
control, and what is typed goes as it is (a 0xFF byte too). When the
connection goes, the pump goes with it, so the port is free there
meanwhile; once connected again the tab opens it again, and one line
marks the gap (`[gone from ... to ..., 4.1 s (connection to box lost)]`).

**Commands** (Command search; they act on the serial tab in front, else
the one on show, else the only one open):

| Command | |
|---|---|
| Change the port's speed and framing… | the speed (74880 typed, or any other), the framing (`8N1`, `8E1`, `7E1`, ...) and flow control (none, RTS/CTS, XON/XOFF); `115200 8E1` typed sets both |
| Change what Return sends to the port… | CR (a terminal's own), LF, or CR LF, for this tab; a paste's line ends are sent the same way |
| Show or hide the serial port's times | the host's time before each line (`14:02:03.120`), taken as the line's first byte came, so turning it on shows the times of what came before too |
| Show the serial port's bytes as hex, or as text | the same bytes as hex rows (16 a row, 8 in a narrow tab, a row ending at the line's LF), with the place and the bytes as text after each |
| Log the serial port to a file… | from now on, each line with its date and time before it (`2026-11-23 14:02:03.120 tick 5`), and the gaps' lines; "Stop logging the serial port" ends it |
| Plot the numbers in the tab's lines | its lines of numbers plotted in a wave tab beside it (see "Plots of its numbers" below); "Save the plot's numbers as CSV…", "Stop plotting the tab's numbers" |
| Send a file to the serial port… | the file's bytes, raw, as fast as the port takes them |
| Turn the port's DTR on or off, Turn the port's RTS on or off | the modem lines (both on when a port opens); set again when the port comes back |
| Reset the board through DTR/RTS (ESP32) | both off, then RTS on with DTR off (EN low, IO0 high) for 0.2 s, then RTS off: esptool's hard reset, through a bridge's transistors (a CH343, a CP2102) or the ESP32-S3's USB-Serial/JTAG |
| Reset the board through DTR (Arduino) | DTR and RTS off for 0.25 s, then on: the auto-reset capacitor's edge, as avrdude makes it |
| Send a break to the serial port | a break condition |

**Crash dumps** the board prints are decoded in place, as in a run's
output (see "Crash dumps decoded"): each address of an ESP-IDF panic's
backtrace (or of the board's own format, `crash` in its run
configuration) told as its function and line, in dim lines under the
dump's line, each a Cmd+click place; they are kept with what the tab
keeps, drawn again with times or hex turned off and on, and written
into its log right under the dump's line. The ELF is the board's `elf`
of the run configuration whose board's monitor the tab is ("Open the
board's serial monitor"), or, for a port chosen from the picker or
typed, of the configuration whose board's `serial.port` (or probe's
serial number) it is; else the newest ELF the build made. The crash is
a problem in the Problems tab under the tab's own heading
(`cu.usbmodem1101 115200`), apart from the runs', counted again each
time it comes again (a board that crashes at each start), counted in
the status bar and gone to with F8 (F8 is blit's in a serial tab, not
the board's); its problems stay while the tab is open, the port gone or
not, and go when it closes. The dump is read on the port's own thread,
before the tab is drawn, so reading a large ELF the first time never
holds up drawing.

**Plots of its numbers.** "Plot the numbers in the tab's lines" (a
serial tab's, or an RTT channel's) plots each line of numbers the board
prints from then on, in a wave tab beside it that follows them as they
come. A line of numbers is one the Arduino IDE's serial plotter draws
(numbers apart by spaces, tabs or commas, each alone or after a label
and `:` or `=`: `21.5 40`, `temp:21.5, hum:40`) or Teleplot's
(`>temp:21.5`, `>temp:TIME:21.5`, a unit after `§` and flags after `|`
left out); other lines are left out, so a board's log and its numbers
can share the port. Each name is a row (one with no label is named for
its place: `value1`, `value2`), drawn as a plot (see "Plots" under
Waves), at the time the host had the line (Teleplot's own times are
not used). A name that first comes later adds its row. "Save the plot's
numbers as CSV…" writes every line's numbers so far (the seconds from
the first line, then a column a name), and "Stop plotting the tab's
numbers" stops (the wave tab keeps what it has). The numbers go to a VCD
in blit's cache (`numbers/`, dropped after a day), so the wave tab's
markers, zoom and cursor work on them as on any dump.

Cmd+K clears the tab and what it keeps (the board is sent nothing). The
tab keeps the last 8 MB the board sent, with when each part came, which
is what times and hex draw from; Cmd+F never sends what you type in the
box to the board. There is no default key for any of these.

**Binary frames.** **Decode the port's frames…** (`\hj`) chooses a
decoder for the tab's bytes: one described in the project's
`.blit/serial.json`, or one a script gives (`blit.serial.decoder`). Each
frame found is a dim line after what brought it (`telemetry  id=3
temp=21.5 volts=3.31`, and `(CRC wrong)` when its CRC does not match);
**Show the port's frames** (`\hD`) opens them as a table (a CSV under
blit's cache: the seconds since the first, each field, the CRC), the
last 20000 kept. A decoder describes a frame's layout:

```json
{
  "decoders": {
    "telemetry": {
      "start": "AA 55",
      "fields": [
        {"name": "len", "type": "u8", "length": true},
        {"name": "id", "type": "u8"},
        {"name": "temp", "type": "i16le", "scale": 0.1},
        {"name": "volts", "type": "f32be"},
        {"name": "rest", "type": "bytes", "size": "rest"}
      ],
      "crc": {"type": "crc16-ccitt", "endian": "big"}
    }
  }
}
```

`start` is the bytes a frame starts with (hex); each field has a type,
`u8`, `i8`, `u16`, `i16`, `u32`, `i32`, `u64`, `i64`, `f32` or `f64`,
little-endian unless it ends in `be` (`le` may be written), or `bytes`
(as hex), `text` or `skip` with a `size` in bytes or `"rest"` (what is
left before the CRC); `scale` multiplies a number as shown. A field with
`"length": true` counts the bytes after it up to the CRC (`"adjust"`
added, for a count that includes itself or the CRC). `crc` is `crc8`
(poly 0x07), `crc16-ccitt` (0x1021, from 0xFFFF), `crc16-xmodem`
(0x1021, from 0), `crc16-modbus` or `crc32` (IEEE), over the bytes after
the start (`"start": true` in the crc object: from the start bytes), in
the frame little-endian unless `"endian": "big"`. Bytes before a start
are skipped; a frame with a wrong CRC is shown, and the search goes on
from the byte after its start; a frame longer than `most` (1024) is
none.

A script's decoder is given what has come and not yet been used, and
gives back its frames and how many bytes it used (what is left comes
again with the next bytes):

```lua
blit.serial.decoder("lines of key=value", function(bytes)
  local frames, used = {}, 0
  for line, stop in bytes:gmatch("([^\n]*)\n()") do
    local f = {}
    for k, v in line:gmatch("(%w+)=(%S+)") do f[k] = v end
    frames[#frames + 1] = f
    used = stop - 1
  end
  return frames, used
end)
```

Each frame is a string (shown as it is) or a table of named values
(shown by name, in order of name).

**Macros.** `.blit/serial.json`'s `macros` names bytes to send:

```json
{
  "macros": [
    {"name": "status", "send": "AT+STATUS?\r\n", "key": "F2"},
    {"name": "ping", "send": "hex: AA 55 01 00 3C", "key": "Ctrl+F3"},
    {"name": "heartbeat", "send": "\\x02HB\\x03", "every": 500}
  ]
}
```

`send` is text with `\r`, `\n`, `\t`, `\0`, `\\` and `\xNN`, or
`hex:` and hex bytes. **Send a macro to the port…** (`\hM`) lists them;
a macro's `key` (as blit writes keys: `F2`, `Ctrl+Shift+1`, `Cmd+1` on a
Mac) sends it while its serial tab is in front, before the key would go
to the port. One with `every` (milliseconds) is sent again and again from
when it is chosen until it is chosen again ("Stop sending heartbeat") or
the tab closes. Each one-off send is a dim `sent status` line in the
tab. The file is read again when it changes.

**Settings:** `blit.opt.serial.baud` (115200: the speed when the board's
configuration gives none) and `blit.opt.serial.line_end` (`"cr"`, `"lf"`
or `"crlf"`: what Return sends in a new tab).

**Limits:** USB serial ports are listed, other ports (a Pi's
`/dev/ttyAMA0`) are opened by typing their path, and such a port, having
no serial number, is waited for at its path after a hang-up. A port on
another machine is that of the machine the agent runs on: a port on a
third machine beyond it is not reached.

### RTT, semihosting and defmt

A board's RTT channels and its semihosting output are tabs of the same
kind as the serial monitor's: a terminal tab whose program is the
stream, in the terminals' split, its ANSI colours drawn, Cmd+click on a
`file:line`, the host's times, hex, a log to a file and Cmd+K as the
serial tab's commands give them (those commands act on whichever of
these tabs is in front), and crash dumps decoded in place with the
board's ELF, their crashes in Problems under the tab's heading.

- **An RTT channel** is a tab of its own, named from the control block
  (`RTT 0: Terminal`, `RTT 1: defmt`) where the tool reads the names, else
  by number (`RTT 0`). What you type goes down the matching down-channel
  (a shell over RTT), Return as LF ("Change what Return sends to the
  port…" changes it for the tab).
- **The board's semihosting output** (the program's `SYS_WRITE0`,
  `SYS_WRITEC`, and `SYS_WRITE` to `:tt`: newlib's rdimon `printf`) is a
  tab called `Board output`.
- **defmt.** When the ELF has a `.defmt` section, the channel named
  `defmt` goes through `defmt-print -e ELF --json` (the engine: `cargo
  install defmt-print`; its JSON is schema 1), and each log is drawn as
  a line: the target's timestamp, the level in its colour (as defmt
  colours it: trace grey, debug white, info green, warn yellow, error
  red), the message, and its place, dim, a Cmd+click place. defmt-print
  is looked for on the PATH, then where `cargo install` puts it
  (`$CARGO_HOME/bin`, else `~/.cargo/bin`). In that tab
  the keys `1` to `5` show trace and up, debug and up, info and up, warn
  and up, or errors alone; the logs hidden are kept, and come back. A
  `defmt-print` missing or ending (a defmt version it does not read) is
  said on the tab's last line.

**With a debug session.** In the board object of `.blit/run.json`:

```json
"board": { ..., "rtt": true, "semihosting": true }
"board": { ..., "rtt": { "port": 19021, "channels": [0, 1], "address": "0x20000400", "defmt": true },
               "semihosting": { "port": 19020, "defmt": true } }
```

F5 (or "Attach to the running board") then tells the preset's server to
serve them, and opens the tabs before the debugger starts. Each server
a tool is told to start is on a port no one listens on, chosen as the
session starts, so that two boards at once (or another program on
J-Link's 19021) are not in each other's way; a board's `port` puts
channel *n* on `port` + *n* instead, and `semihosting.port` its
semihosting.

**An ST-LINK board** names no preset of its own and is debugged through
probe-rs; with `rtt` or `semihosting` on, it is debugged through
`openocd` instead (`interface/stlink.cfg` and the chip's target script),
which serves them while gdb debugs. A `"debug": "probe-rs"` written in
the board is kept, and the session says RTT cannot run beside it.

| Preset | RTT | Semihosting |
|---|---|---|
| `openocd` | its Tcl port opened on a free port; blit sets RTT up there at the ELF's `_SEGGER_RTT` (`rtt setup`), starts it again every 0.3 s until the program has made its control block (`rtt start` looks once), lists the channels and starts a server for each (`rtt server start`), and a tab connects to each. An OpenOCD whose RTT has only its server (Espressif's for the ESP32 chips) is said to have none, once | `arm semihosting enable` and `arm semihosting_redirect tcp PORT stdio` once attached, and the tab connects there |
| `pyocd` | a config file for its gdb server (`--config`) with the control block and a server per channel in `channels` (pyOCD looks for the block itself while the board runs) | `-S`, its console on the telnet port (the gdb port + 1) |
| `jlink` | `-RTTTelnetPort` on a free port (its own 19021 is left alone); `monitor exec SetRTTAddr` at the ELF's block; a tab per channel in `channels`, a channel other than 0 chosen by J-Link's config string as the tab connects | `monitor semihosting enable` and `monitor semihosting IOClient 1`, its output on the telnet port (the gdb port + 2) |
| `qemu` | none (QEMU has no RTT) | QEMU runs beside gdb with semihosting its own, its output in a file the tab reads as it grows (QEMU sends a `SYS_WRITE` to `:tt` to its own stdout alone) |
| `probe-rs` (named in the board) | none: its gdb server has neither, and one probe-rs at a time has the probe; said as the session starts | none |

`address` gives the control block's address where the ELF has no
`_SEGGER_RTT`; `channels` the up-channels a tool that does not list them
serves (pyOCD, J-Link: `[0]` unless said); `defmt` makes channel 0 (or the
one named `defmt`) a defmt tab, or not, whatever the ELF has;
`semihosting.defmt` makes the board's output defmt's frames
(defmt-semihosting). The tabs stay when the session ends: each says it
is waiting (`RTT 0: Terminal (waiting)`, and a dim last line, `[gone at
14:02:03.120 (closed by the other end); trying 127.0.0.1:52817]`), and
takes up again, one line marking the gap, when the next session serves
it (at the ports that session chose).

**On their own.** "Open the board's RTT" starts the preset's tool for RTT
alone, for a board that runs, not halted and not reset: OpenOCD with its
Tcl port and no gdb port, J-Link's GDB server with `-nohalt`, pyOCD's
gdb server with `-M attach`, or probe-rs's DAP server (its RTT and
semihosting come as events; its defmt channels are decoded by probe-rs
itself, and its down-channels take nothing). With the board's debug
session under way, it shows that session's tabs. "Stop the board's RTT
server" ends it. A tool that is not installed is said, naming it and the
machine (`openocd is not installed on this Mac`).

**Settings:** `blit.opt.rtt.line_end` (`"lf"`: what Return sends down an
RTT channel in a new tab).

**On another machine.** A board plugged into the machine of an ssh
project is reached as one here: its tool runs there (the session's
server, or the one "Open the board's RTT" starts, its missing program
said with that machine's name), and each tab, and OpenOCD's driver,
connects to its port there through blit's agent run as a TCP pump
(`blit-agent --connect`; a channel nothing serves yet says `[waiting
for 127.0.0.1:19021: connection refused on box, trying again]`). Its ELF
is fetched here first, on a thread of its own, for the block's address,
`defmt-print` and crash dumps; pyOCD's config is written there, in the
agent's cache. The ports are chosen free here and taken to be free there
too: a tool that finds one taken says so (`couldn't bind`), which is
said. QEMU's output, written to a file there, and probe-rs's RTT, which
comes as its DAP server's events, are not reached there: blit says so.

**Limits:** checked against stand-ins shaped as each tool serves its
ports, and on QEMU's mps2-an385 (semihosting, and defmt over it through
`defmt-print`); a board on another machine against the stand-ins through
the stand-in ssh.

### SWO: ITM text, exception trace, PC sampling

A Cortex-M's SWO pin, read through OpenOCD (the `openocd` preset; an
ST-LINK board with `swo` on gets it by default):

```json
"board": { ..., "swo": { "cpu_hz": 168000000 } }
```

`cpu_hz` is the core's clock, which the TPIU divides down to the pin's
speed (`baud`, 2,000,000 unless given); `port` is where OpenOCD serves
the trace (else a free one), and `"pc_sampling": false` or
`"exceptions": false` leaves either out. Once the session's gdb has
attached (or with "Open the board's RTT", once OpenOCD has started), blit
has OpenOCD serve what comes out of the pin on that port (its TPIU
`configure -protocol uart -formatter off -output :PORT`, then `enable`),
turns the ITM's ports on, and sets the DWT to send an exception's entries
and exits and a PC sample every 16,384 cycles, with local timestamps.

The **SWO** tab shows what the program writes to the ITM's stimulus
ports: port 0's characters as they are (`ITM_SendChar`, a `_write` that
calls it), another port's lines after `[N] `; it has the serial tab's
times, hex, log and crash decoding. **Show the SWO trace's exceptions and
PC samples** opens a tab of what the DWT has said since the session
began: each exception by its entries (`SysTick`, `HardFault`, `IRQ 37`)
and, where timestamps came, the ticks spent inside it; and where the PC
samples fell, by the ELF's functions, the most first (`(asleep)`: the
core in WFI or WFE). Ask again to see it brought up to date.

**Limits:** checked against a stand-in OpenOCD that serves ITM packets as
the ARMv7-M manual lays them out; not yet on a board. J-Link's,
pyOCD's and probe-rs's SWO are not read yet (said, when `swo` is on with
their preset).

## Tests

The side panel's **Tests** tab lists the project's tests, found on a
thread: CTest's in every build folder that has been configured (the
project's own folders, and one level into `build*`, `cmake-build*` and
`out`, as a preset's `build/debug`; so the
GoogleTest, Catch2 and doctest tests registered with it too:
`ctest --show-only=json-v1`), and pytest's (`--collect-only`; `-m
pytest` of the [project's Python](#the-projects-python), so its
`.venv`'s or `uv run`'s; with none, the `pytest` on the PATH, else
`python3 -m pytest`). A Build tab task that runs the tests (`make
test`, `make check`, `npm test`: one whose name ends in "test", "tests"
or "check", not CMake's or Python's, whose runners list theirs) is an
entry of its own, under "Build tab": running it runs the task, and it is
marked by how the task ended. They are
grouped by build folder and by file, each with how its last run went: a
tick, a cross with the failure's message, a dash for one skipped, a dot
for one not run. Where none are found, the tab says what pytest (or the
Python) last said. Where a build folder has been configured and ctest is
not installed, the tab says so (`ctest is not installed on this Mac`),
above pytest's tests when it found some.

Enter runs the test chosen, **a** all of them,
**f** the failed ones again, **v** shows its failure (below), **u** runs
it until it fails, **w** shows its waves (below), **d** debugs a CTest test (its own command,
as CTest has it) or a pytest test (under debugpy: see
[Debugging](#debugging)), **c** runs them all with coverage, **v** shows a
failed test's values in a tab of their own (for a matlab.unittest
comparison such as `verifyEqual`: the elements that differ, as its failure
table lists them or as found from the Actual and Expected values, then
those values, then what the report said; for another, what its report
said, whole), and Cmd+R looks for them again. The commands "Run the tests", "Run the failed tests again",
"Run the test at the cursor" and "Debug the test at the cursor" do the
same from anywhere. "Run the tests the change touches" (`\ r g`) runs only
those that what changed since the last commit reaches: the files git
says changed (and new source files), a C or C++ source's own header with
it, every file that includes or imports one of those however indirectly,
and the tests defined in them. A change to `core.py` runs the tests whose
files import a module that imports it, and none of the others. A run goes to the output terminal, where its output
shows, after the folder's build where it has one (as F5's: below), and
only if that went well; each runner writes a JUnit report, read when it ends (a module
pytest could not collect, which stops its run, is said, with why). Where
a test is defined (`TEST(A, B)`, `TEST_F`, `TEST_CASE("x")`, `SCENARIO`;
`def test_x`, in a `Test` class or not: each its own, though a module and
its class have one of the same name) its mark beside the line number
shows how it went, and a click on it runs it (Option-click debugs it); a
parametrised test's mark is all its cases', a cross if one failed, and
they all run. The test at the cursor is the one defined nearest above it
("No test here" if that is not one the runner has). A run
asked for before the tests are found runs once they are; opening a file
with tests in it looks for them. In a project on another machine they
are found and run there, and the reports are written in blit's cache
there and read back (on a thread) when the run ends.

**Mutation testing.** "Run mutation testing (mutmut, mull)" (`\ r m`)
changes the code on purpose, one small change at a time, runs the tests
on each change, and shows which changes no test noticed. Coverage only
says a line ran; a surviving change means the tests ran that line without
checking what it does. In a Python project (one with a `pyproject.toml`,
`setup.cfg` or `setup.py`), it runs `mutmut run`, found on the PATH or in
`.venv`/`venv`, in a terminal. Configure mutmut as usual, under
`[tool.mutmut]`. Elsewhere, it runs mull's `mull-runner` on the run
configuration's program, which must be a test built with mull's compiler
plugin (`clang -fpass-plugin=mull-ir-frontend-N`); mull writes an Elements
report. Each surviving change becomes a warning on its line, showing what
the line was changed to. A change no test reaches at all becomes a note.
A page scores the tests (the share of changes they caught) and gives each
survivor's change, the tests that ran its code, and per-file counts. "Show
a mutation report (Stryker, mull)" (`\ r M`) opens any
mutation-testing-elements JSON the same way: the one in front, or
Stryker's `reports/mutation/mutation.json`. (Tested with mutmut 3.10 and
a StrykerJS report; mull itself was not run here, only the schema it
writes was read.)

pytest's results come as each test ends, not only when the run does: blit
gives pytest a small plugin of its own (`-p`, written to blit's cache, and
on another machine there) that says each test's outcome to the terminal
as it ends, so the tab's marks and the marks beside the line numbers move
while the run goes on, and a failure is put at the line it failed at
(its assertion's, in the test's file) in the file and in the Problems
tab, with its message. In the tab a test class's tests, and a
parametrised test's cases, are a level in under it, each case with its
own mark. "Test on each save" (again: no longer) runs them again
whenever a file in the project is saved: those that failed in the last
run, else all that it ran. `blit.opt.python.pytest_args` adds words of
your own to each pytest run (`"-x --tb=short"`, `"-k 'not slow'"`, `"-p
xdist -n 4"`), after blit's and before the tests' ids; a test debugged
(**d** in the tab, "Debug the test at the cursor") gets them too, after
blit's `-x -q`.

**A failure as a diff.** **v** on a failed test, or "Show the test's
failure" (`\` r F: the failed test at the cursor, else the one chosen,
else the first), opens a tab with the two values its assertion compared,
as its report says them: pytest's `assert L == R`, unittest's `X != Y`,
GoogleTest's "Expected equality of these values" (each expression and
what it is) and its older "Actual / Expected", Catch2's "with expansion",
numpy.testing's `x:` and `y:`, pandas' `[left]` and `[right]`. Two short
values are each on a line, under each other, the part where they differ
lit; longer ones, or values over several lines (a long list or dict a line
an item), are a line diff, `-` the first's and `+` the second's. The
failure's whole text (the traceback, what the test printed) is below.

**Until it fails.** **u**, or "Run the test until it fails" (`\` r u),
runs the test at the cursor (or the one chosen in the tab) again and
again, at most `blit.opt.test.max_runs` times (100), stopping at the first
run that fails; then it says which run that was ("test_x failed on run
37 of 100"), or that all passed. A test that fails after passing the runs
before it is marked *flaky* in the tab, as is one that passed after
failing with nothing saved in between.

**On-target tests and other reports**: "Read test results from a JUnit
report…" reads a JUnit XML file into the tab, listing its tests under the
file's name. Examples are the report from `pio test
--junit-output-path`, Zephyr's twister, or a board's test runner. blit
remembers the report and reads it again after any task's run that
changes it, so a task that runs the tests on the board updates the
marks. Twister's own report (`twister-out/twister_report.xml` in the
folder) is read whenever a run writes it, without being asked.
Running such a test from the tab says what wrote the report, since blit
cannot run those tests itself.

**Coverage**: "Run the tests with coverage" runs them, then reads what
they ran. For C and C++ that is GCC's gcov, over a build folder built
with `--coverage` (`-DCMAKE_CXX_FLAGS=--coverage`; its old `.gcda` files
are cleared first, and the gcov is the one beside the compiler CMake
chose; with Clang, Apple's included, a build with
`-fprofile-instr-generate -fcoverage-mapping` has each test's profile
merged with `llvm-profdata` and exported as lcov with `llvm-cov`, from the
PATH or else Xcode's, and one built with `--coverage` is read through
LLVM's gcov's text); for Python, coverage.py, with the same Python as pytest
(and the run configuration's environment). Lines that ran have green
numbers and lines that did not red, while the file is as it was then; the
Tests tab lists each file's share, Enter opening it, and "Show or hide
coverage" switches it. On another machine the build folder's compiler is
read there first, and a run asked for while that is on its way is not
started again.

MATLAB's tests run with coverage through matlab.unittest's
`CodeCoveragePlugin`, over the folder the tests are in (or the one above
it, where that is `tests` or `test`), written as Cobertura's XML; the test
files themselves, which it counts as code, are left out.

"Load coverage from a file…" shows coverage made elsewhere (in CI, by
another tool) as a run's is: an lcov tracefile, Cobertura's XML
(coverage.py's `coverage xml`, gcovr's `--cobertura`, MATLAB's), gcov's
JSON or its text (`.gcov`), or coverage.py's JSON, here or on another
machine, the project's own files of it.

**Locate the fault.** "Locate the fault (each test alone, with coverage)"
(`\` r L) runs each test that coverage can be read for, one at a time:
CTest's, pytest's, and a test program's own. It reads what each one ran.
Each line then gets an Ochiai score, *ef* / √(*F* × (*ef* + *ep*)). Here
*ef* and *ep* are the failing and passing tests that ran the line, and *F*
is all the failing ones. A line that only the failing tests ran scores
1.00. A line that every test ran scores less. The line numbers show the
result as a heat: red for the most suspect lines, amber and blue for less.
A "Most suspect lines" tab lists the top ten, each with its score and how
many failing and passing tests ran it, and the Tests tab lists the files
they are in. It says how many tests it used. More than 200 are not run:
those that failed last come first, and it says how many it left out. The
build needs coverage, as for "Run the tests with coverage". A fault that
one test alone shows, as when every test runs the same lines, gets no
clear answer. More tests, each covering less, give a sharper one.

**The lines only one test runs.** "Show the lines only this test runs…"
(`\` r o) takes the test at the cursor (or the one chosen in the Tests
tab). It asks what to compare that test with: another test, or all the
others. Each test runs alone with coverage. The lines the first test ran
and the others did not are numbered in the accent colour and listed in a
tab. Those lines are its feature's own code, a place to start reading
when changing what it tests.

**Property-based tests.** A pytest run from the Tests tab sets
`HYPOTHESIS_EXPERIMENTAL_OBSERVABILITY`, so Hypothesis writes each test
case it tries to `.hypothesis/observed/` in the project. Afterwards blit
reads the cases from that run. Beside each property in the Tests tab, it
shows how many cases ran, how many differed, and how many gave up (an
`assume()` or a filter turned them away). "Show the property-based tests'
statistics" (`\` r h) opens a report. It lists each property's cases by
phase, and its `event()`s as a histogram with each one's share of the
cases. It also lists each `target()`'s highest value, and how often each
`assume()` held. It warns when more than a tenth of the cases gave up, or
when fewer than nine in ten differ, since a strategy like that tests less
than it seems to. `blit.opt.test.hypothesis_stats = false` leaves
observability off. On another machine, the run's time is this machine's
clock, so a clock far off there can miss cases.

**Reduce a failure.** "Reduce this failure…" (`\` r z) makes the file in
front as small as it can be while a command still fails the same way. It
first asks for the command, filled in from the failed test: its pytest
node, or its CTest test after a build. It then asks for text the output
must have, filled in from the test's message (with none, any failure
counts). blit writes an interestingness script from the two. A candidate
counts if the command exits with an error and its output has the text.
The reduction runs in a terminal. A C or C++ file uses C-Vise and a
SystemVerilog file uses sv-bugpoint, where they are installed. Anything
else, or where they are not installed, uses delta debugging over the
file's lines (ddmin). Each candidate is written over the file and tried.
The file is put back as it was however the run ends, even when it is
stopped. What is left is written beside it as FILE.reduced and shown
against the original in a "Reduced" tab. When the file as it is doesn't
fail that way, it says so and reduces nothing. It works on this machine's
files only.

A CTest test that is a GoogleTest, Catch2 or doctest program (registered
whole, with `add_test`) is listed as its own tests, as the program lists
them (`--gtest_list_tests`, `--list-tests`, `--list-test-cases`); each
runs alone by the program's own filter, and the program's JUnit report
says how each went.

A task of the [Build tab](#building)'s that runs a GoogleTest, Catch2,
doctest or Unity program (or CTest) marks its tests here as its output
says how each went: the folder's CTest test of that name, or one listed
under the task's name and its framework ("make test (GoogleTest)") if no
runner here has it. Catch2 and doctest name only the tests that failed or
were skipped, unless told to say more (Catch2's `--durations yes` names
each, doctest's `-s` each assertion's). Running one of those (Enter, a
click on its mark) runs its task again; with tests of the runners here,
they run and it is left out.

### Fuzzing

"Fuzz a target…" (`\ C F`) lists the project's fuzz targets: the
programs in its build folders (`build*`, `cmake-build-*`, `out`) that
have libFuzzer's entry point, `LLVMFuzzerTestOneInput`, built with
`-fsanitize=fuzzer` (libFuzzer) or with AFL++'s `afl-clang-fast` (run by
`afl-fuzz`). It asks how long to fuzz the one picked (0: until it is
stopped) and runs it in a terminal. Its corpus is the project's
(`fuzz/corpus/NAME`, or one it has already under `fuzz/NAME/corpus`,
`corpus/NAME` or `NAME_corpus`), so each run starts where the last left
off; `fuzz/seeds/NAME`, if there is one, is read as well and never
written. What crashed it is kept in `fuzz/crashes/NAME` (AFL++'s whole
output in `fuzz/afl/NAME`). A sanitizer's report goes into Problems as
any run's does. When it ends, a page says how many runs it made, how far
its coverage grew and when, and lists each input that crashed it, leaked,
or ran out of time or memory. "Debug a fuzzing crash…" (`\ C G`) lists
those inputs and runs the target on the one picked in the debugger.

### HDL tests and formal runs

**Formal runs**: each SymbiYosys file (`*.sby`) in the project's folder,
or a folder in it, is listed under its name with a row for each of its
`[tasks]` (`bmc`, `prove`, `cover`; a file without tasks is one row).
Running them runs `sby -f FILE TASK…` in the file's folder (one sby for
each file's tasks chosen), in the output terminal. How each went is
read from the task's own folder sby writes beside the file
(`counter_bmc/status`, and its `logfile.txt`): PASS a tick; FAIL, ERROR,
TIMEOUT and UNKNOWN a cross, with the property that failed and its step
("Assertion failed at counter.sv:9 in step 3"), or sby's error. A failed
assertion is a problem in the [Problems tab](#side-panel) at its line, in
the file as `[files]` names it ("Assertion failed: counter.no_wrap in
step 3"; a failure in an induction step is not one, as it is not the
design's). **w** on a task's row, or "Show the test's waves" (the Tests
tab's test chosen, else the first that failed), opens its counterexample
(`engine_0/trace.vcd`) in a [wave tab](#waves), the cursor at its end,
the step that failed.

**Test runners**: VUnit's tests (a `run.py` with `vunit` in it, listed
with `run.py --list`, run with `--xunit-xml`, by the [project's
Python](#the-projects-python)) and SVUnit's (the `` `SVTEST``s of each
`*_unit_test.sv`, named `module_ut.test` as its report names them, run
with `runSVUnit`, `--filter` for those chosen, its `tests.xml` read) are
listed under the runner's name and its folder (the project's, or one in
it), and run in that folder, each runner's in one command. **w** on one
of their rows opens the dump (`.vcd`, `.fst`) its last run wrote under
that folder, one whose path names the test first (VUnit's folder for
each test under `vunit_out/test_output`), else the newest; one that
wrote none says so. Dumps are written as the testbench or the simulator
is told to (VUnit with GHDL's `--wave` in `ghdl.sim_flags`, say).

**cocotb**: a folder whose `Makefile` includes cocotb's makefiles
(`include $(shell cocotb-config --makefiles)/Makefile.sim`) has its
test modules' tests listed under "cocotb": the modules its
`COCOTB_TEST_MODULES` names (`MODULE` before cocotb 2.0), each a Python
file beside it, each `@cocotb.test()` function in them a test, named
`module.test` as cocotb's `results.xml` names it. All of them run with
`make WAVES=1` (so Icarus, Verilator, Questa and Riviera write waves;
**w** opens the newest dump the run wrote, `sim_build/counter.fst`), and
each is marked as `results.xml` says, a failure with its assertion's
message and traceback (**v**). Those chosen run one at a time, each by a
make run of its own with `COCOTB_TEST_FILTER` (cocotb's makefiles put it
in a shell command unquoted, so it can hold one name and no
alternatives); before cocotb 2.0, all at once with `TESTCASE`. **d**
debugs one: blit runs it as Enter does, its simulator's Python given a
`sitecustomize.py` of blit's (on `PYTHONPATH`) that has debugpy listen
on a port of its own and wait, in the simulator only (not in the
`cocotb-config` runs make starts), and the debugger attaches as soon as
it listens (waiting up to two minutes for the design to be built and
the simulation to start). Breakpoints in the testbench then stop it, its
coroutine's frames and variables (`dut`, the values read from it) in the
Debug tab. debugpy must be installed in the Python cocotb uses (`pip
install debugpy`); without it the terminal says so. A cocotb test run
through pytest (cocotb's Python runner, `cocotb_tools.runner`) is a
pytest test, listed and debugged as pytest's are.

Other runners are added in init.lua, as shell commands blit runs:

```lua
blit.tests.add("Mine", {
    detect = "tests.cfg",            -- a file's name or a glob, or a list of them: in the folder or a folder in it
    contains = nil,                  -- text that file has in it, if it must
    list = "cat tests.cfg",          -- prints the tests, a name a line (a line with a space is not one)
    run = "./go.sh {junit}",         -- runs them all, writing a JUnit report to {junit}
    some = "./go.sh {junit} {tests}",-- runs those chosen (without it: run, with their names after)
    junit = nil,                     -- or the report run writes itself, in that folder
})
blit.tests.remove("SVUnit")          -- a built-in runner (or one of init.lua's) no longer looked for
blit.tests.runners()                 -- the runners looked for
```

In the commands `{tests}` is the tests chosen, each a word, `{tests:SEP}`
the same joined by SEP into one word (SVUnit's `--filter {tests::}`),
`{junit}` the report's path and `{python}` the project's Python. A
runner's tests are matched to the report's by name, or by its
`classname.name`. Where a runner is found and lists none, the tab says
what its list said last.

## New projects

The start screen's **New project** tab (`p`, or Ctrl+Tab) makes a project
from a form; once the start screen has gone, Cmd+Option+N (or "New
project…" in the command search) brings it back in a tab of its own. The
form has its kind, name, location (any folder, or `ssh://host/...` to
make it on another machine), whether it is a git repository, and the
kind's own choices. Up and Down move, Left and Right (or Space) change a
choice or a switch, Enter types into a line or looks up libraries, and
Cmd+Enter (or Enter on Create) makes it. Under the chosen row, set in a
little, is what that row is for (a kind's description, what a choice
does). Under the form it says which
files it writes and what it runs once they are written. Creating happens on
a thread: Create says *Creating…*, the form keeps answering, and the main
file opens when the project is made; one that cannot be made says why on
the form's bottom line. On another machine a Libraries row says
*Looking…* until what the machine has has come, and Enter there opens the
search when it does.

![the New project form](media/newproject.png)

| Kind | What it is | Its choices |
|---|---|---|
| C++ | CMake | program or library (static, shared, header-only), standard, libraries from vcpkg, tests (CTest, Catch2, GoogleTest, doctest), warnings, sanitizers, release tuning, link-time optimization, generator, presets, install rules, clangd, clang-tidy, clang-format |
| HIP | CMake with `LANGUAGES HIP` | program or library, GPU targets (those of the machine's GPUs, from `rocm_agent_enumerator`), standard, ROCm libraries (those installed), host libraries from vcpkg, GPU tests (skipped where there is no GPU), sanitizers, a rocprofv3 script |
| C | CMake, Meson or make | program or library, standard, libraries from vcpkg (CMake) or pkg-config, tests, warnings, sanitizers, hardening |
| Python | uv or pip | application, library or script (PEP 723), Python version, layout, build backend, dependencies and dev dependencies from PyPI, a command, pytest or unittest, Ruff, a type checker |
| Verilog | RTL and a testbench, no board: make | SystemVerilog or Verilog, Icarus Verilog, Verilator or Vivado's xsim (run in `build/`), waves (a VCD), Verilator's lint |
| FPGA | a Digilent board, Vivado in non-project mode, make | the board (Basys 3, Nexys A7-100T or -50T, Arty A7-35T or -100T, Cmod A7-35T, Zybo Z7-20 or -10), its peripherals (switches, LEDs, buttons, the 7-segment display, the USB-UART, VGA, a Pmod port: those it has), SystemVerilog or Verilog, a testbench run by Icarus Verilog, Verilator or Vivado's xsim, Verilator's lint |
| STM32 | STM32H743 firmware, CMake with Arm's GCC | the LED's pin, flashed through the DFU boot ROM (dfu-util) or an ST-LINK (probe-rs), clangd |
| ESP-IDF | Espressif's IDF | the chip (ESP32-S3, ESP32, ESP32-C3, ESP32-C6), clangd |
| MATLAB | a package, `buildtool` | tests (`functiontests`), code checks, a run configuration |

Headers go in `include/NAME/`, sources in `src/`; a program is a library
of what it does and a small `main`, so its tests have something to link.
Flags are a target's own (never global), and a CMake project has presets
(debug with the sanitizers, release, and ci with warnings as errors; a
HIP project's release comes first, the one it configures, builds with the
Run button and points `.clangd` at).
Once the files are written blit runs `git init` and the configure (or
the venv, or `uv add`) in the Build tab's output terminal, opens the main
file, and makes the folder the working folder.

**Verilog without a board.** A Verilog project is a counter in `rtl/`
and its testbench in `tb/` (it counts, holds, wraps and resets, and says
`PASS`, or each check that failed), a Makefile (`make` runs the
testbench, `make lint` Verilator's lint) and a **Simulate** task in
`.blit/tasks.json` of kind `simulation`, so the VCD the testbench writes
opens in a wave tab as it ends.

**The boards' kinds.** An FPGA project is for the board chosen, and its
top module has a port for each of the board's peripherals ticked (a
peripheral the board has not got is not offered): the switches on the
LEDs, the last blinking once a second (buttons flip their switches'
LEDs, or are on the LEDs where there are no switches); the seconds
counted in hex on the 7-segment display, a digit at a time; what comes
in on the USB-UART sent back out; colour bars on VGA (640x480 at 60
Hz); the seconds on a Pmod port's eight pins (JA, the Zybo's JB). The
board's pins for them are in `constraints/BOARD.xdc`, as Digilent's
master file has them (a 1.8 V bank's pins LVCMOS18), with its clock's
`create_clock` (12 MHz on the Cmod A7, 125 on the Zybo, else 100) and,
but on a Zynq, the configuration's voltage and SPI flash. Then
`build.tcl` (synthesis for the board's part to `build/top.bit`, with
the timing and utilization reports the Build tab reads: see FPGA build
results), a testbench that checks the LEDs (and the UART's echo), and
a Makefile: `make` builds the bitstream with Vivado (`VIVADO=...` for
another), `make test` runs the testbench, `make lint` Verilator's lint.
Its run configuration has the board, so the Run button builds, then
programs the FPGA with openFPGALoader (`-b basys3`, `-b nexys_a7_100`,
`-b arty_a7_35t`, `-b cmoda7_35t`, `-b zybo_z7_20`...).

An STM32 project is firmware with no vendor library: a linker script
for the STM32H743's flash and DTCM, a startup file (the FPU on, `.data`
and `.bss` set up), and a `main` that blinks the LED's pin (PB0, the
Nucleo-H743ZI's LD1, unless another is typed). Its CMake toolchain file
finds `arm-none-eabi-gcc` on the `PATH`, under `$ARM_TOOLCHAIN`, or where
Arm's installers put it (`~/.local/opt/arm-gnu-toolchain-*`,
`/Applications/ArmGNUToolchain/*`, `/opt/arm-gnu-toolchain-*`); the
build writes the `.bin` beside the ELF. Its run configuration has the
board: Run builds and flashes it, by dfu-util (BOOT0 high and a reset
first) or by probe-rs, which F5 debugs it with too.

An ESP-IDF project is the IDF's own layout (`main/`, `sdkconfig.defaults`
with the chip), which the Build tab finds with its Flash and Monitor; it
needs `IDF_PATH` (the IDF's `export.sh`) as `idf.py` does. A MATLAB
project is a package (`+NAME/`), `main.m` (the run configuration's), tests
in `tests/` and a `buildfile.m` whose default tasks check the code and
run the tests.

**Libraries are looked up, not ticked from a list of a few.** Enter on a
Libraries row opens a search of them; choosing one adds it (or takes it
away) and the search comes back for the next. Where they come from:

- **vcpkg**: its ports, from its folder (`VCPKG_ROOT`, or `~/vcpkg`,
  `~/Dev/vcpkg`, `/opt/vcpkg`, the one on the `PATH`). Each chosen port
  goes in `vcpkg.json` (with the commit vcpkg is at as its baseline), and
  its `find_package` and `target_link_libraries` come from the port's
  usage notes; a port without them gets a line saying vcpkg will say what
  to write when it installs it. The CMakeLists uses vcpkg's toolchain when
  `VCPKG_ROOT` is set.
- **ROCm**: the packages in its `lib/cmake` (`ROCM_PATH`, `/opt/rocm`, the
  newest `/opt/rocm-*`), each linked by the targets its targets file
  makes, to the GPU code alone.
- **pkg-config**: its modules (`pkg-config --list-all`), as
  `pkg_check_modules`, Meson's `dependency()`, or make's flags. The row
  says `pkg-config is not installed on this Mac` where neither it nor
  pkgconf is, and "pkg-config has no modules" where it lists none.
- **PyPI**: its 15,000 most downloaded packages (fetched once a week into
  blit's data folder), and any other by its exact name. Where the list
  cannot be fetched, the search says why under it (curl's own words, or
  `curl is not installed on this Mac`).

A kind whose tools the machine has not got says so beside the kind and
under it, once what the machine has has been looked at: HIP where ROCm
is not (`No ROCm on this Mac`); FPGA without Vivado; Verilog and FPGA
without the testbench's simulator, or without Verilator while its lint is
on; STM32 without Arm's GCC (where its toolchain file looks for it, below)
or the flasher chosen (dfu-util, probe-rs); ESP-IDF without the IDF (in
`IDF_PATH`, `~/esp` or `~/.espressif`); MATLAB without MATLAB. Such a
project is made all the same; a Location of `ssh://host/...` makes it on
a machine that has them.
A Python project's manager is uv where uv is installed, else pip, and the
Manager row then says so (`uv is not installed on this Mac, so pip is
used`). On another machine all of this is that machine's: its vcpkg,
ROCm, GPUs, uv and pkg-config.

**vcpkg in a project.** "Show vcpkg's state" opens a table of what
`vcpkg.json` asks for (each port's version constraint or override, its
features and platform) beside what each build folder's `vcpkg_installed`
has, a column for each triplet, ports pulled in by others under them.
"Chain-load a preset's toolchain through vcpkg…" lists the configure
presets with a toolchain file of their own (a cross compiler's) and adds,
for the one chosen, a preset `NAME-vcpkg` to `CMakeUserPresets.json`: it
inherits the preset, uses vcpkg's toolchain, loads the preset's own after
it (`VCPKG_CHAINLOAD_TOOLCHAIN_FILE`), and builds the libraries for the
triplet the toolchain says (`CMAKE_SYSTEM_NAME` and
`CMAKE_SYSTEM_PROCESSOR`: `arm64-linux`). The Build tab then has its
Configure.

```lua
-- In init.lua: a kind of your own, and a built-in one taken away.
blit.project.add("Notes", {
  description = "Markdown notes",
  fields = {
    {key = "title", label = "Title", default = "untitled"},
    {key = "toc", label = "Contents", kind = "switch", default = true},
    {key = "style", label = "Style", kind = "choice", choices = {"plain", "fancy"},
     when = {toc = true}},              -- shown only while Contents is on
  },
  create = function(dir, values)        -- dir is made already; values.name, values.git too
    blit.fs.write(dir .. "/notes.md", "# " .. values.title .. "\n")
    return "notes.md", "echo made"      -- the file to open, a command to run there
  end,
})
blit.project.remove("Python")
```

A field's `kind` is `text` (the default), `switch`, `choice`, or
`libraries` with a `source` (`vcpkg`, `rocm`, `pkg-config`, `pypi`).

## Markdown preview

**Cmd+Shift+V** in a Markdown file opens its preview in a split to the
right: the file drawn, in the theme's colours. It is drawn again as the
file is typed in, and scrolls to where the file's cursor is. Cmd+Shift+V
again brings it to the front; from the preview, it (or Esc) goes back to
the file. In the preview the arrows, `j` and `k`, Page Up and Page Down
(or Space and `b`), Home and End (or `g` and `G`) and the wheel scroll it;
a click on a link opens a web address in the browser, another file beside
this one in a tab, and `#heading` goes to that heading. In a file that is
not Markdown (by its name, or the language chosen in the status bar), a
notebook or an SVG, it draws nothing and says so on the bottom line; a new
file of no language yet is taken as Markdown.

![the preview of a note: a sequence diagram, a table, coloured code and a pie](media/markdown.png)

It draws headings (each level its own, below), **bold**, *italic*, `code`,
~~struck~~ text, links and autolinks (and links defined elsewhere with
`[name]: url`), lists (nested, numbered from any number in a column,
`- [ ]` tasks as a square, crossed when done),
quotes (nested), tables (aligned as their `:--:` says, cells wrapped to
fit, below), fenced and indented code (on a tinted band, the language at its
top right; a block in a language blit has a grammar for, by its name,
`c++`, `py`, `sh`, `yml` or another file ending, is coloured by that
grammar in the theme's colours, on the preview's thread; a `diff` or
`patch` block has its added lines in the colour the Git views give them,
its removed ones in the errors' colour, a hunk's `@@` header in the accent
and a file's header quiet), rules, line breaks, HTML (below; comments
left out), math (below), `==highlighted==` text, definition lists (a
term on a line of its own, then `: what it means` lines: the term bold,
each definition indented under it, numbered quietly when there are more
than one), and leaves out front matter.

**Headings** are told apart by what a grid of cells has. The top three
levels have a colour each and the lower three share a fourth. Levels one
to four are bold, the fifth bold and slanted, the sixth slanted only. The
first has a heavy line under it in its own colour, the second a light,
quiet one; those two have two blank rows above them, the others one. The
colours are the theme's: `markup.heading.1` to `markup.heading.4` (the
last for levels four to six) where it names them. Where it names only
`markup.heading`, as the built-in themes do, or none, the first level has
that colour and each level under it the first of the theme's other
colours (its functions', types', keywords', strings') that no level above
has taken.

**Tables** have quiet lines (the theme's muted colour) and a tinted
header, one band across all its cells. One too wide for the preview
gives each column room for its longest word and shares out the rest as
each would take it, so that a column of long text wraps least. When a
cell's text wraps, a line
between the rows below the header keeps each row's lines apart; a table
whose cells all fit on a line has none. Columns stay in line with wide
characters and emoji (a family or a flag in one cell's width) in them.

**Math** is drawn as text, in italics, by GitHub's rules: `$...$` and
`` $`...`$ `` within a paragraph, not past a hard line break (not `$5
and $6`, nor with a space just inside a `$`, nor in code), `\(...\)` too, and display math (`$$...$$` or
`\[...\]`, on lines of their own) on rows of its own, each of its rows
(TeX's `\\`) in the middle. Greek letters, operators, relations and
arrows are Unicode's (`\alpha` α, `\le` ≤, `\to` →, `\int` ∫); a power or
an index is raised or lowered where Unicode has a character for all of
it and the font draws them (x², aᵢⱼ, ∑ₙ₌₁), else written `x^(n+1)`;
`\frac{a}{b}` is a/b (in brackets where a part needs them), `\sqrt` √
(∛, ∜), `\mathbb{R}` ℝ, `\binom{n}{k}` C(n,k), `\text{...}` its words, and
accents go over one letter (x̂, v⃗). Sizing, `\left`/`\right` and
environments' names go; what blit does not know stays as it was written.

**HTML** in the text is drawn as GitHub draws it, in blit's own way:
`<kbd>` is a key, on the code's tint; `<sub>` and `<sup>` are lowered and
raised in Unicode's characters where it has them all and the font draws
them (H₂O, x², 1ˢᵗ), else written `_2` and `^2`; `<mark>` (and
`==text==`) is on a highlighter's tint; `<b>`, `<strong>`, `<i>`, `<em>`,
`<u>`, `<ins>`, `<s>`, `<del>` and `<code>` look as their Markdown does;
`<a href>` is a link; `<br>` breaks the line; other tags go and their
text stays. In blocks of HTML, `<h1>` to `<h6>` are headings, a `<p>`,
`<div>` or heading with `align="center"` (and `<center>`) is in the
middle, `<hr>` is a rule, and `<details>` is open: its `<summary>` bold
after a `▾`, what it holds under that, indented (Markdown in it too).

**Alerts** (GitHub's: a quote whose first line is `[!NOTE]`, `[!TIP]`,
`[!IMPORTANT]`, `[!WARNING]` or `[!CAUTION]`, in any case, alone on its
line) are callouts: a heavier bar and a bold title, both in the kind's
colour (the theme's blue, green, purple and yellow, and its colour for
errors), and what the alert says under the title in the text's colour,
its lists and code as anywhere else. A quote with any other tag, or with
nothing after its tag, stays a quote.

**Footnotes** (`[^1]` or `[^name]` in the text, and `[^1]: what it says`
anywhere, with more lines or paragraphs indented under it) are numbered
in the order the text first refers to them, whatever they are called.
Each reference is a small raised number (`¹`; `[1]` in a font that has
no raised digits), and a link: a click on it goes to the footnote. The
footnotes are drawn at the end under a short rule, each with its number
and its text as Markdown, then `↩`, a link back to the first place that
referred to it. A footnote nothing refers to is not shown, as on GitHub;
a reference to one that is not defined stays as it was typed.

**Pictures** that are a paragraph of their own (`![alt](file.png)`, or a
row of them; one inside a link too) and HTML's `<img src=... width=...>`
are drawn, from files beside the Markdown file or anywhere on its machine
(another machine's, for a file opened over ssh): one pixel of the picture
to a point, or the size `width`/`height` ask for, made smaller to fit
across the preview and within its height, in the middle where the HTML
says `align="center"`. A click opens the picture in its own tab (or
follows the link it is in). An SVG is drawn at the size it takes there; an
animation plays while its rows are on show, and waits where it was while
they are not. A picture in the middle of a sentence shows its alt text, as
a link, and so does one that cannot be read.

**Pictures on the web** (`![](https://...)`) are not fetched unless
`blit.opt.markdown.web_pictures = true`: until then their alt text shows,
as a link. With it, the system fetches them (on a thread of their own,
20 seconds at most, no cookies kept) and blit keeps them in its cache
folder (`~/Library/Caches/blit/pictures`), fetching one again after a day;
one that cannot be fetched then is shown from the copy kept.

**Graphviz's DOT** files (`.dot`, `.gv`: CMake's `--graphviz`, a
compiler's call graph) preview as the flowchart they say, drawn as Mermaid's
are (below): their nodes with their shapes and labels, their edges with
theirs, `rankdir`, and each `cluster` subgraph as a subgraph. A file that
is not a graph says why.

**Mermaid diagrams** (` ```mermaid ` blocks) are laid out and drawn by
blit itself, with no browser, no JavaScript and no SVG library.
The kinds below are pictures, in the middle of the preview:
blit lays them out in points, draws the shapes with its own anti-aliased
rasterizer and the text from the editor's font's own outlines, at the
size they are shown at (the display's density, the preview's width), so
they are the same pixels on a Mac and on Linux. Their colours are the
theme's (the boxes in its type colour, the text in its text colour, the
lines a little quieter), the text the editor's font at its size, and a
character it lacks from the editor's fallback fonts (one in no font, an
emoji, is a box). One wider than the preview is made smaller to fit (a
left-to-right one is laid out top to bottom first, and then closer
together, if that fits better), never cut off; it is drawn again when
the width, the theme, the font or the display changes.
The pictures drawn lately are kept, so that typing elsewhere in the file
never lays one out again. A click on one does nothing.

- `graph` / `flowchart`, in any direction (TD/TB, BT, LR, RL): every node
  shape (`[ ]` rectangle, `( )` rounded, `([ ])` stadium, `[[ ]]`
  subroutine, `[( )]` cylinder, `(( ))` circle, `((( )))` double circle,
  `{ }` diamond, `{{ }}` hexagon, `[/ /]` and `[\ \]` parallelograms,
  `[/ \]` and `[\ /]` trapezoids, `> ]` flag; `A@{ shape: ... }` by
  name), edges plain, dotted (`-.->`), thick (`==>`), hidden (`~~~`),
  without heads (`---`), with circles or crosses, both ways (`<-->`),
  longer for each dash more (`--->`), with text (`-->|yes|`,
  `-- yes -->`, on a pill over the line), chains (`A --> B --> C`) and
  `&`. Subgraphs are titled boxes round their nodes, nested (32 deep at
  most), each in its own `direction` when no edge goes into it (as
  Mermaid's rule is); an edge may go to a subgraph itself, from it to
  something in it, or round from it to itself, and edges that come in at
  its title pass beside it. `classDef`, `class`, `:::name`,
  `style` and `linkStyle` colours (fill, stroke, its width and dashes, the
  text's colour) are used; `%%` comments and a front matter `title:` too.
  Nodes go in ranks (Sugiyama's way, as Mermaid's dagre does), ordered to
  cross as little as they can and placed in balance with their
  neighbours; edges are smooth curves that leave and meet their nodes'
  borders (a decision's from its tip, or a corner when they go off to
  the side), spread along a side when several share it, and go round
  what is in their way; an edge back up a loop goes round beside the
  others, and a loop on a node is a round one beside it. Long text
  wraps; a Markdown string's `**bold**` and `*italic*` are drawn so. One
  too large to lay out in good time (many thousands of edges' worth of
  ranks) says so.
- `stateDiagram` / `stateDiagram-v2`: states (`state "..." as X`,
  `X : text`), `[*]` as start and end dots (each composite state's its
  own), transitions with what they say, composite states as boxes with
  their name in a band (nested, with their own `direction`), choices as
  small diamonds, forks and joins as bars, notes (`note left of`,
  `note right of`, on one line or up to `end note`) beside their state,
  `classDef` and `class` colours. (Concurrent regions, `--`, are laid out
  as one.)
- `classDiagram`: classes as boxes of three parts (the name, with its
  annotations such as `<<interface>>` over it; the attributes; the
  methods, `name(args) : type`), visibility marks as written, generics
  (`List~T~` as `List<T>`), static members underlined and abstract ones
  (and an `<<abstract>>` class's name) slanted. Members come from
  `class A { ... }` blocks or `A : +member` lines; `class A["Label"]`
  names one. Every relation, with its ends: inheritance (`<|--`) and
  realization (`<|..`) with a hollow triangle, composition (`*--`) a
  filled diamond, aggregation (`o--`) a hollow one, association (`-->`)
  and dependency (`..>`) an arrowhead, an interface (`()--`) a ring,
  links (`--`, `..`); dotted ones dashed; both ends at once
  (`<|--|>`); how many at either end (`A "1" --> "*" B`, beside the line
  by its box) and what it says (`: label`, on a pill). `namespace`s are
  titled boxes round their classes; `note` and `note for A` are notes
  (beside their class); `direction`, `style`, `classDef`, `cssClass` and
  `:::` colours too. Laid out in ranks as flowcharts are, each parent
  over its children.
- `erDiagram`: entities as tables (the name in a band, then a row for
  each attribute: its type, name, keys `PK`, `FK`, `UK` and comment, in
  columns, rows in turn a little stronger), `p[Person]` and `"a name"`
  names. Relations end in crow's feet for each cardinality (`||` only
  one, `|o` zero or one, `}|` one or more, `}o` zero or more; or in
  words, `one or more`, `zero or one`, `1+`, ...), solid when
  identifying (`--`, `to`), dashed when not (`..`, `optionally to`),
  with what they say on a pill. `direction`, `style`, `classDef` and
  `class` too.
- `sequenceDiagram`: participants in a row across the top and again at
  the bottom, a lifeline down from each; `participant`, `actor` (a stick
  figure), `as` names, `A@{ "type": "database" }` (a cylinder) and
  `"collections"`; `box` round participants, in its colour, with its
  label; `create` (the box drawn where the message that makes it arrives)
  and `destroy` (its lifeline ended with a cross). Messages of every
  kind: solid and dotted, with an arrowhead (`->>`), none (`->`), a cross
  (`-x`), an open head (`-)`, async), both ways (`<<->>`); to oneself, a
  loop out and back. Activations (`+` and `-` on a message, `activate`
  and `deactivate`) are bars on the lifeline, nested ones beside each
  other, and messages end on their edges. Notes left of, right of or over
  one or two participants; `loop`, `alt`/`else`, `opt`, `par`/`and`,
  `critical`/`option` and `break` frames, nested, with a tab saying what
  they are and their conditions; `rect` colours behind what is in them;
  `autonumber` (with a start and a step, and `off`) in circles at each
  message's start; `title`. The gaps between participants are as wide as
  what passes between them needs; long text wraps; a lifeline stops for
  the text over it. Colours a box or a `rect` names are made quieter in a
  dark theme, so that the text on them stays readable. One too wide for
  the preview is laid out narrower (text wrapped shorter, boxes and gaps
  smaller) before it is made smaller.
- `pie`: wedges round from the top, each slice's share on it where it
  fits, a legend beside it (under it, when that fits the preview better)
  with each slice's colour, name and share, the title over it (`pie title
  ...` or `title ...`, wrapped to the preview); `showData` puts each
  value in the legend too. The colours are the theme's own, those not too
  like one another (then the same again, quieter).
- `gantt`: a task a row, as a bar from its start to its end against a
  date axis, in its section's band (the sections' names at the left, the
  bands in turn lighter and darker, each in a colour of its own); `title`,
  `dateFormat` (Day.js's tokens: `YYYY-MM-DD`, `DD/MM/YYYY HH:mm`, `X`,
  `MMM D YYYY`, ...), `axisFormat` (strftime's: `%Y-%m-%d`, `%b %e`,
  `%H:%M`, ...), `tickInterval` (else the ticks are as close as their
  labels let them be, on days, weeks, months or years), `topAxis`. Tasks
  are `done` (grey), `active` (outlined), `crit` (red) or `milestone` (a
  diamond at its date); they start at a date, `after` other tasks (the
  latest of their ends) or after the task before, and end at a date,
  `until` other tasks, or after a length (`3d`, `2w`, `12h`, `30m`, `1M`).
  `excludes` (`weekends`, days' names, dates) shades those days, and a
  length skips them (as Mermaid's does); `includes`, `weekend friday`,
  `weekday`, `inclusiveEndDates` too. A task's name is in its bar when it
  fits, else beside it (wrapped if it must be). Today is marked only when
  `todayMarker` asks for it (with its `stroke`, `stroke-width` and
  `opacity`). Dates are the calendar's own, with no time zones.
- `mindmap`: nested by indentation, from the root out to both sides (half
  of its branches to the right, by how tall each is), or to the right
  only when that is narrower and both do not fit; each branch in a colour
  of the theme's, joined by curves thinner the further out. Shapes:
  `[square]`, `(rounded)`, `((circle))`, `))bang((`, `)cloud(`,
  `{{hexagon}}`, and plain text (a box with a line under it). Long text
  wraps, narrower while the mindmap is too wide. (`::icon()` is left out.)
- `timeline`: a `title`, `section`s as bands over their periods, periods in
  a row along an arrow, each with its events (`2004 : Facebook : Google`,
  or `: Google` on a line of its own) in boxes under it, joined by a dashed
  line. Columns are as wide as the text needs (within bounds; longer text
  wraps), and a timeline wider than the preview goes on in rows under it,
  a section kept whole on a row where it can be.

A `wavedrom` block is a WaveDrom timing diagram, its WaveJSON written as
WaveDrom's own examples write it (keys bare, strings in single quotes,
comments, a comma after the last element all read). Each signal is a row,
its name at the left and its wave a cell a character: `0` `1` (`l` `h`,
and `L` `H` with an arrow at the edge) its levels, `p` `n` (`P` `N`) a
clock's period, `x` not known (hatched), `z` floating (the middle line),
`=` and `2` to `9` a value in a box with its text from `data` in turn
(smaller in a narrow box, left out where it does not fit), `.` the one
before held, `|` a gap. `period` stretches a character over several cells,
`phase` moves it left, `config`'s `hscale` widens the cells. `{}` is an
empty row, a list in `signal` a group (its name first, over its rows,
which are set in), and `head`'s and `foot`'s text go above and under.
A diagram source that is WaveJSON in a `mermaid` block is drawn the same.

A diagram with a mistake in it shows its code, under a line that says
what and where (`mermaid: line 3: ...`). Other kinds show as code, with a
line that says so.

## Notebooks

A Jupyter notebook (`.ipynb`) opens as the script of its cells, as
Python, each cell after a `# %%` line (the percent format):

```python
# %% [markdown]
# # Orbits
#
# The first hundred steps.

# %%
import numpy as np
steps = np.arange(100)

# %%
steps.mean()
```

A Markdown cell's lines are commented, under `# %% [markdown]`; a raw
cell is under `# %% [raw]`. A blank line separates the cells, and is not
part of them. Text before the first `# %%` is a code cell. Cells are
added, moved and taken away by typing the lines. The language server
sees the script; its word that the expression a cell ends with is unused
(basedpyright's `reportUnusedExpression`, Ruff's `B018`) is left out,
that being the value the cell shows.

Saving writes the notebook back, as Jupyter writes one (two members a
line, keys in order, one space an indent), so that what changed is all
that differs. Each cell keeps everything the notebook had of it: its
outputs, its count, its id and metadata. One changed since it ran keeps
its outputs and count too, as Jupyter keeps them, until it runs again; a
new one is given an id. The notebook's own metadata (its kernel, its
language) stays. A new `.ipynb`, typed in blit, is saved as a notebook
too. When the file changes on disk it is read again, as any file is (a
kernel running goes on). A notebook on another machine (`ssh://`, or a
container's) is read and saved as one too.

Each code cell's outputs are shown after its last line, quieter, in a
line: the last line it printed, its result, `[image/png]` for a picture,
`[table]` for a table (or the size pandas says of a long one), or the
error's name and message. A cell changed since it ran shows none.

Outputs are saved as Jupyter saves them: a stream's text, and the text,
SVG and JavaScript in a result's data, as lists of their lines.

`blit.opt.python.strip_outputs = true` saves notebooks without their
outputs and counts (those of this session's runs stay on show).
To keep them in the file but out of git, "Strip notebook outputs in
commits" (`\` y s) sets the repository up to take them out as each
notebook is committed: by `nbstripout --install` where nbstripout is
installed, else by a small git filter of blit's (in `.git`, named in
`.git/info/attributes`, so nothing in the project changes). `git diff`
then shows only the cells' sources.

### The notebook's view

Opening a notebook (from the side panel, the finder, the command line or
a session) shows the notebook itself in a split to the right of its
script, as Jupyter shows it, read only: the script is what is typed in.
**Cmd+Shift+V** (Ctrl+Alt+V off a Mac), in the script or the view, closes
the view and opens it again; closing the script closes it too. A second
notebook's view goes beside the first's.

- A Markdown cell is drawn as the [Markdown preview](#markdown-preview)
  draws a file: headings, tables, code, math, pictures beside the
  notebook.
- A code cell is a block of code coloured by the notebook's language (its
  metadata says which), with Jupyter's `In [n]:` beside it (`In [ ]:` if
  it has not run, `In [*]:` while it runs or waits to). One changed since
  it ran says `edited` under its label, and its outputs are quieter: they
  are of other code (saving keeps them, as Jupyter does).
- A raw cell is its text, as it is.
- Under a code cell, every output in full, in order. Text a program
  printed is plain, what it wrote to stderr is tinted as an error is. A
  result has `Out[n]:` beside it. Of the kinds of data an output has, the
  richest blit draws is shown: an HTML table (a pandas DataFrame: its
  header, its index in bold, its columns aligned as it says, else to the
  right) as a table, with any text around it; a PNG or JPEG as a picture;
  an SVG as a picture where the system reads SVG (on Linux, with
  librsvg), else its text; Markdown drawn; other HTML as its text; LaTeX
  as display math (in the middle, as the preview draws it); plain text as text; JSON indented. Data
  blit cannot draw (a widget, a PDF) is named, `[application/pdf]`, never
  shown as its base64.
- A table too wide for the view is not squeezed into it: its output's
  plain text (pandas' own) is shown instead when that fits, else the
  columns that fit and how many more there are.
- An error is its traceback, in the theme's colours: the colours IPython
  writes in (16 of them, 256, or any) are each the theme's colour nearest
  them in hue, on the tint for errors.
- An output longer than 60 rows is cut, with a line that says how many
  more lines there are. Long lines go on in the next row after a space,
  as Jupyter wraps them; a code cell's do too.

When the view is narrower than 50 columns the labels go above the cells
instead of beside them (and a count longer than four digits goes above
its cell).

The view follows the script's cursor: moving into another cell brings
that cell to the top of the view (if it is taller than the view, the
cursor's line a third of the way down); moving within a cell scrolls only
when the cursor's line is not on show. A click on a cell puts the
cursor on that line of the script (on an output, the cell's first line)
and gives the keyboard back to the script; the view stays where it is.
The wheel, the arrow keys, Page Up and Page Down scroll it, as the
preview's do.

**Jupyter's command mode.** With the keyboard in the view (Escape in the
script, where Vim's keys are off and nothing is selected, gives it the
keyboard, as Jupyter's Escape leaves edit mode; so does a click on the
view's tab), Jupyter's keys act on the cell the script's cursor is in,
and the view follows: **a** and **b** put a cell above and below, **d
d** deletes it, **m** makes it Markdown and **y** code, **j** and **k**
go to the next cell and the one before, **Shift+Enter** runs it and goes
to the next, **Ctrl+Enter** runs it and stays, **z** undoes, and
**Enter** edits it (the keyboard back to the script, at the cell).

The view is drawn on a thread of its own, as the preview is, so typing
never waits for it; typing in one cell draws only that cell again, the
rest being kept as drawn. An output's picture is written once to blit's
cache (`~/Library/Caches/blit/pictures` on a Mac, `~/.cache/blit/pictures`
on Linux), named by what is in it, and shown from there as any picture
is; one not shown for 30 days is removed from there.

The cells read from the notebook are its model: each code cell's outputs
as the file has them, and its count. Outputs a cell is given when it runs
replace its own in the model, are drawn in the view and the line after
the cell, and are what saving writes.

### Running cells

**Show the value at the cursor** (Command search) in a notebook works out
the expression chosen, else the name under the cursor (with its dots:
`df.head`), in the notebook's kernel, after the cells before it have run,
and shows it as a table in the table view, to scroll, sort and filter: a
pandas or polars DataFrame (pandas's index as columns of its own), a
Series, a pyarrow table, a NumPy array of one or two dimensions (an index
column first), a dict of columns, a list of rows (dicts, a column each
key; or lists) or of values. Its tab is named by the expression and its
rows; up to a million rows are written (to a CSV in the temporary folder
of the kernel's machine), more said with a "+". A value that is no table
is said, with its kind.

A DataFrame (pandas's, or what pandas makes one of: a Series, polars's
and pyarrow's tables, a NumPy array) is not written out: it is kept in
the kernel, and the table view asks the kernel for its rows a block at a
time as they come on show, its columns typed as pandas has them. Sorting,
filtering, finding (`/`) and a column's figures (`i`) are done in the
kernel too, so a frame of millions of rows opens at once and only what
is drawn crosses (from a kernel on another machine as well). The tab
lasts while the kernel does.

"Plot the array at the cursor" (`\` n P) works the value out the same way and
plots it, as the table view's plot does (the first column across, the
rest each a line): a NumPy array, a list of numbers, a Series, a
DataFrame's columns.

"Show the notebook's variables" lists, in a table tab named
`Variables: NAME (N)`, each name the cells have made (not a module, a
function or a class, nor one starting with `_`): what it is, its shape
or length, and the start of its value (a frame's columns, an array's
dtype). It is asked again after each cell runs, in the same tab. Enter on
a row shows that value as "Show the value at the cursor" would.

In a notebook whose kernel is running and idle, completion asks the
kernel too (IPython's completer, else `rlcompleter` over its names): a
value's attributes after a dot, a DataFrame's columns, a module's names
join the list, marked `kernel`, after the language server's own (or
before the file's words where no server completes).

**Shift+Return** in a notebook (or "Run the cell (# %%)") runs the cell
the cursor is in, in the notebook's kernel, and the cursor goes to the
next cell's first line; in a Markdown cell only the cursor goes. "Run all
the cells" runs each code cell in turn. As in Jupyter:

- Cells wait their turn and run one at a time, each with its code as it
  was when it was run (typing in it meanwhile changes nothing). A cell
  running or waiting is `In [*]:`.
- When a cell starts, its outputs go; what it gives comes into the view
  as it comes (what it prints, a few times a second), and its count is
  the kernel's next. Printed text joins the text printed before it, and a
  carriage return writes over its line (a progress bar stays one line).
  What C code or a program the cell runs prints is caught too. While it
  runs, a long text is shown as its first lines, how many more there
  are, and its last; all of it when it ends (or the notebook is saved).
- The cell's terminal is as wide as the view draws its outputs
  (`COLUMNS`): a traceback's rules, a progress bar, a DataFrame's text fit
  it.
- Its outputs and count are put in the notebook, as Jupyter's JSON (what
  saving writes), the line after the cell shows the last of them, and
  the notebook has changed.
- An error (an interrupt is one) ends the run: the cells still waiting do
  not run.

The cells of a script with `# %%` (a notebook's, or any Python file's)
have Jupyter's commands too, in Command search: "Run the cell and stay"
(Ctrl+Return in a notebook, Cmd+Return on a Mac), "Run the cell and
insert one below", "Run the cells above", "Run the cell and those below",
"Insert a cell above" and "below", "Delete the cell" (its text to the
clipboard, as a cut), "Move the cell up" and "down", "Split the cell at
the cursor", "Merge the cell with the next", "Make the cell code" and
"Make the cell Markdown" (a Markdown cell's lines are its comments),
"Go to the next cell" and "the previous cell", "Clear the cell's
outputs" and "Clear all the outputs". Each edit is one step to undo.

In the view, a traceback's places are links: Python's `File "path", line
N`, IPython's `File path:N` and `Cell In[N], line L`, blit's kernel's
`<cell N>`, and a warning's `path:N`. A click goes to the file's line, or
to that line of the cell that ran as `[N]`.

A widget's output (ipywidgets') is shown in a line, from the state the
notebook kept of it (Jupyter's "Save widget state"): a slider as
`IntSlider n = 7 (0 to 10)`, tqdm.notebook's bar as tqdm's own text bar;
with none kept, as it shows itself. In blit's kernel `tqdm.notebook` and
`tqdm.auto` draw text bars that move, not a widget that stays at 0%.

"Open the cell's outputs in the browser" writes the outputs of the cell
the cursor is in as a page, `NAME-cellN.html` in blit's cache
(`~/Library/Caches/blit/outputs` on a Mac, `~/.cache/blit/outputs` on
Linux), and opens it in the browser: for what blit draws only in part, such as HTML
with scripts (an interactive plot whose library is in the output, a
styled table), or a page too wide for the view. Each output is there as
Jupyter would show it, its richest kind: HTML as it is, scripts and all
(open only a notebook you trust, as Jupyter asks), SVG, a picture inline,
else its text; streams as text, stderr set apart, and an error's
traceback. A widget needs its kernel and is not drawn there either. The
page is the output as the notebook has it now: run the cell again and
open it again for a new one.

Before each cell, the kernel imports again the modules from the
notebook's folder that have changed since they were imported (as
IPython's `%autoreload 2`), so a change to a helper module is in the next
cell run without restarting. `blit.opt.python.autoreload = false` leaves
modules as they were first imported.

**Stale cells.** As each cell runs, the kernel reads the names it uses
and sets from its text, statement by statement. An augmented assignment,
an item or attribute set, a method such as `append` or `update`, and
`inplace=True` count as changing a name in place. Names that changed by
other means, such as `exec` or a star import, are compared before and
after the cell. A cell that read a name another cell has set since it
ran is *stale*. Its first line says so in amber, for example "⟳ stale: x
changed since it ran". "Run the stale cells" (`\` n x) runs those cells,
then the cells after them that read what they set, in order.
`blit.opt.notebook.reactive = true` does that by itself: after a cell
runs, the stale cells below it run. All of this is by name, so it is
approximate. A function that changes an object it was passed is not
seen. A restart forgets what the cells read and set.

**Gather the code for a result.** "Gather the code for this output"
(`\` n g) starts from the cell at the cursor's last run. It goes back
through the runs before it and keeps only the statements that set or
changed what the cell read, and what those read in turn. It writes them
in the order they ran to a new script beside the notebook
(`NAME-gathered.py`, with `# %%` cells), which it opens. A cell that
changed a needed name without its text saying so is kept whole.

**Projection boxes.** "Show the values beside the function (projection
boxes)" (`\` n p) runs the Python function the cursor is in on an
example call. Each line then shows the values it set, one column for
each pass through it (`x=1 │ x=2 │ x=3`). The `def` line shows the
arguments, and the `return` line shows what the function returned (↦).
Arrays show their dtype, shape and range, not their contents. An error
is shown in red on the line that raised it. The function runs again each
time typing pauses, on the text as it is then. The example is a
`# example: total([1, 2, 3])` comment in the function or just above it.
Without one, blit asks for one and keeps it in `.blit/examples.json`.
The run imports the module's own code first, but not its `if __name__ ==
"__main__":` part. It runs with the project's Python and stops after
five seconds. It only runs on the function it is turned on for, since
code with side effects (writing files, a GPU) runs each time. The same
command turns it off. It works on files on this machine.

**Code variants.** "Wrap the lines in variants" (`\` n u) turns the
lines chosen in a Python or MATLAB script into a block of two variants.
The second is a commented copy to change:

```python
# @variant fast
y = fast(x)
# @variant slow
# y = slow(x)
# @end
```

"Switch the variant…" (`\` n U), in a block, lists its variants with
the active one marked. The chosen one is commented in and the others
out, with indentation kept. Rename one on its `@variant` line, or add one
with another `@variant` line. A notebook cell's output line names the
variants it ran with ("→ 42 · variant fast"). Benchmark results a task
keeps note them in their `.meta` file. Each kept run notes them too
([where a file came from](#building)).

"Interrupt the kernel" stops the cell running (Ctrl+C in it:
`KeyboardInterrupt`). "Restart the kernel" ends it, with what it was
running and what was waiting (their outputs so far stay), and starts it
again, its counts from 1. None of the three has a key of its own; map
them in init.lua.

The kernel is a small Python program blit carries, written to blit's
cache folder the first time it is needed, started the first time a cell
of the notebook runs. It runs with the [project's
Python](#the-projects-python) (the notebook's folder's: its project's or
subproject's), in the folder being worked in if the notebook is in it,
else in the notebook's own; it works in the notebook's folder (the
notebook's imports are found there).
`blit.opt.python.kernel_wrap` gives words that Python is run under, for a
kernel on a cluster's compute node or in a container. A project's
`.blit/init.lua` can set it for that project alone:

```lua
blit.opt.python.kernel_wrap = { "srun", "--partition=gpu", "--gres=gpu:1" }
-- or { "apptainer", "exec", "--nv", "/scratch/me/torch.sif" }
```

blit and it talk in lines of JSON over its input and output: no Jupyter
server, no ZMQ. If it can import IPython, cells run in IPython's shell:
its rich results (a DataFrame's table, Markdown, pictures), `display()`,
`%` and `%%` magics, `!` commands, and tracebacks in colour; with
`matplotlib-inline` installed a plot is shown as Jupyter shows one, a
PNG under its cell. Without IPython the cell is run by plain Python: the
last line's value is its result (and what it says of itself, an object
with a `_repr_html_`, say), what it prints is caught, and an error is its
traceback, the cell's own lines in it. A cell cannot read input.

**A Jupyter kernel.** "Choose the notebook's kernel…" (`\` n E)
lists blit's own kernel, the Jupyter kernels the project's Python knows
(`jupyter_client`'s kernelspecs: an IPython of another venv, R's IRkernel,
Julia's IJulia), and "A Jupyter server…", which asks for the server's URL
(with its token, as `jupyter server list` prints it; else
`JUPYTER_TOKEN` is used) and the name of a kernel there (empty: the
server's default). The kernel running ends, and the next cell starts the
one chosen. blit's kernel program still runs, with the project's Python,
as a bridge: it starts the kernelspec through `jupyter_client`, or a
kernel on the server through its REST API and talks to it over its
websocket (Python's own library alone: nothing to install for a server),
and the notebook runs as it does in blit's kernel: outputs, pictures,
errors, interrupting, restarting. Completion and `K` ask that kernel; the
value at the cursor and the notebook's variables are asked of a Python
kernel only. The choice is kept in blit's cache by the notebook's path,
not in the notebook (a server's token stays out of the file), and the
status bar reads `Jupyter NAME (LANGUAGE)`, with `on the server` for a
server's. A kernel on a server is shut down when the notebook's tab
closes; one blit did not start (a server's other sessions) is not
touched.

The status bar of the notebook (or its view) says which kernel it has:
`no kernel` before a cell has run, then IPython or Python, the Python's
version and what it runs in (`.venv`, or the program), and `busy` while a
cell runs or waits, else `idle`.

The kernel ends with the notebook's tab and with blit, with everything a
cell started (it runs as a group of its own); if blit itself is killed,
it ends of itself as soon as its input closes. One that ends on its own
(it could not start, or a cell ended it) is said, with the last line of
what it wrote; the next cell run starts another.

For a notebook on another machine the kernel runs there, through blit's
agent as everything else there does: the program is written to
`~/.cache/blit` there, and the Python is chosen there as above. If the
connection is lost, the kernel goes with it: that is said, and the status
bar reads `kernel lost with HOST` in red until a cell is run again.

"Run the cell (# %%)" in any other script with `# %%` cells sends the
cell to the [Python console](#the-python-console) instead (started if it
is not), and what it prints is shown there. "Run the cell in a kernel
(# %%)" runs it in a kernel of the script's own, as a notebook's cell,
with the notebook's view opened beside the script: its outputs are shown
there, and the script is saved as its text, the outputs left out. From
then on Shift+Return and the cell commands run the script's cells in
that kernel, until its tab is closed.

## Pictures

An image file (PNG, JPEG, GIF, BMP, TIFF, WebP, HEIC, AVIF, ICO, PSD and
the other kinds macOS reads; on Linux PNG, JPEG, GIF and WebP) opens in a tab of its own, from the side
panel, the finder, a drop, the command line or a link in the Markdown
preview, here or on another machine. The picture is fitted to the tab; a
small one (an icon, pixel art) is drawn larger by whole steps, its pixels
sharp squares, to about half the room; see-through parts show over a
checkerboard; the row at the bottom says what it is, how large, and how
far it is zoomed.

| | |
|---|---|
| Zoom in / out | `+` / `-` (or Cmd+= / Cmd+-), a pinch, Cmd+wheel (about the mouse) |
| Fit it to the tab / its actual size | `0` (or Cmd+0) / `1`; a double click switches between them |
| Move it (zoomed in) | drag it, the wheel, the arrows or `h` `j` `k` `l` |

Zoomed in far, its pixels show as squares. Pictures are read on a thread
of their own (the system's ImageIO; on Linux libpng, libjpeg-turbo, giflib
and libwebp), turned the right way up as the camera says, and drawn by the GPU from textures of their own, with smaller copies
for when they are drawn small. A picture whose file changes is read again
when blit comes back to the front. A picture larger than 4096 pixels on a
side is read at 4096 (the row at the bottom says its own size), and one
not drawn for a minute is let go.

**Animations** (GIF, animated PNG and WebP, HEIC sequences on a Mac) play, as many
times as the file says, each frame for as long as it says (one that says
10 ms or less, as browsers do, for 100). Their frames are read together on
the pictures' thread (smaller, if all of them would take more than 128 MB)
and go up to the GPU as each is first shown. A timer wakes blit for the
next frame only while one is on show, in its tab in front or in the rows
of a Markdown preview on show: then the frame drawn is the only work done,
and nothing at all while it is not on show (it goes on from where it was
when it comes back). The row at the bottom says how many frames it has.

**SVG** is text, and opens as text; **Cmd+Shift+V** (Ctrl+Alt+V
elsewhere) shows its picture in a split beside it (as it does a Markdown
file's preview), drawn again each time the file is saved, and the same key
there goes back to the text. The picture is drawn by macOS itself
(AppKit's own SVG, nothing added to blit), or on Linux by librsvg (loaded
the first time an SVG is shown), on the pictures' thread, at the size it is shown, and again at the
new size when it is zoomed, so that it stays sharp (up to 4096 pixels a
side); the drawing it had stands in, stretched, meanwhile. Its own size is
the one its `width` and `height` (or `viewBox`) give, a pixel of it to a
point.

### Pictures as data: the inspector

A picture whose values matter more than its colours opens in the
**inspector** instead: OpenEXR (`.exr`: every lossless compression, lines
and tiles, half and float; OpenEXR is in `third_party`), Radiance HDR
(`.hdr`), PFM (`.pfm`), NumPy arrays (`.npy`: float, integer and bool,
either byte order, C or Fortran order, rows and columns with up to four
channels) and a 16-bit PNG (blit's own PNG reader, which keeps the 16 bits
and applies no gamma, so a depth map or a mask reads as its numbers). It
is the same tab as a picture's, with the same keys to zoom and move it,
and these:

| | |
|---|---|
| The channels shown | `c`: all of them, then R, G, B and A each alone (one channel through viridis), then all again |
| Exposure | `e` / `E`: half a stop brighter / darker |
| The range | `r`: the data's own (one channel's alone), or that of the part on show |
| Colour map / sRGB's curve / NaN marks | `m` viridis or grey, `s` sRGB's curve or the values as they are, `n` NaN magenta and Inf yellow, or not |

The row at the bottom says its size and channels, the value of the pixel
under the mouse (with its place), the view (the channel, the exposure, the
range, the colour map) and what the file is. Values are kept as floats;
the colour ones are shown as they are, scaled by the exposure (HDR values
above 1 are white until it is brought down), through sRGB's curve unless
the file's values are already for display (a PNG's or a JPEG's).

The file is read on a thread of its own, here or on another machine. What
is on show is made into tiles of 512 texels a side, each a texture of its
own, on as many threads as there are cores (up to sixteen): zoomed out,
tiles of every second, fourth... pixel, so that a texel is drawn at least
a pixel wide; zoomed in, each pixel a square (its value, not a blend of
its neighbours'). A change of the view makes the tiles on show again in
place on the GPU (their textures kept, not made anew), and those not on
show when they come into view. A picture whose file changes is read again
when blit comes back to the front.

**Arrays as pictures.** "Show the array at the cursor as a picture" works
out the expression chosen (or the name under the cursor) and shows it in
the inspector, named by it and its shape: in a notebook (or a file of `#
%%` cells), in its kernel; with a Python program paused in the debugger,
in the program itself, in the frame chosen (by an evaluate of numpy's
`save`, so it needs numpy there). Rows and columns, or rows, columns and
up to four channels; channels first (3 × H × W, as torch has them) are
moved last; a torch tensor is taken from wherever it is (the GPU too).
On another machine the array is saved there and fetched; one from a
notebook's kernel there that is larger than 1024 pixels a side is kept
there, and only what is on show is fetched: first the whole of it at
every second, fourth... pixel (an overview no larger than 1024 a side),
then, zoomed in, the part on show at the step it is drawn at (and an
eighth of it more each way), drawn over the overview. The range keys use
the whole array's range; the value under the mouse is the finest one
fetched there.

**Comparing two pictures.** "Compare the picture with another…" (from a
picture's tab, or with a picture's file in front) shows it and the one
chosen in an inspector tab of their own, A and B; the diff of a picture
in git (a changed PNG in the Git tab, its staged changes, or "Git: Compare
the file with" a commit) shows its two versions the same way, the
index's (or HEAD's, or the commit's) against the file now (or the
index's), instead of text. Any picture can be compared: those the
inspector reads, and the others as the system reads them.

| | |
|---|---|
| A, then B | `f` or the space bar |
| Their difference | `d`: \|B − A\| over 0 to the largest difference; again, B − A signed, over that each way; again, A |
| A swipe | `w`: A left of the mouse, B right of it |
| Side by side | `b`: B beside A, moved and zoomed together; the value under the mouse is that of the side it is over |
| A threshold | `t`, then a number: the pixels that differ by more than it in any channel marked red over A dimmed, and how many; `t` again, A |

The row at the bottom says the error figures: the mean squared
difference (MSE), the PSNR (over A's range of values, or 1 for a PNG's or
a JPEG's), the largest difference, and how many pixels differ in any
channel; "the same" where none does. Two of different sizes are not
compared (A is shown, and the row says why).

## PDFs

A PDF opens in a tab of its own too (here or on another machine): its
pages one under another, fitted to the width of the widest, on the
theme's background. The row at the bottom says which page is in the
middle of the view, of how many, and the zoom.

![a PDF with the matches of Cmd+F lit up](media/pdf.png)

| | |
|---|---|
| Scroll | the wheel or touchpad, `j` `k` and the arrows, Space and `b` (or Page Down and Page Up) a screen, `gg` / `G` (or Home / End) the start and the end |
| The next / previous page | `n` / `p` |
| Go to a page | `:` (or "Go to page…"), its number, Enter |
| Back / forward | Ctrl-O to where the view was before a jump (a page gone to, a link, an outline's entry, `g` / `G`), Ctrl-I forward again |
| Zoom in / out | `+` / `-` (or Cmd+= / Cmd+-), a pinch, Cmd+wheel (about the mouse) |
| Fit the width / the whole page / its own size | `0` (or Cmd+0) / `9` / `1` |
| Move it | drag it where there is no text; `h` `l` and Left / Right sideways when it is wider than the tab |
| Choose text | drag over it; two clicks a word, three a line; Cmd+A all of it; Esc lets go |
| Copy it | Cmd+C |
| Find | Cmd+F, then Enter / Shift+Enter (or Cmd+G / Cmd+Shift+G) the next / the one before; Esc done; while finding, Alt+C its case as typed, Alt+W whole words only, Alt+R a pattern (Vim's, as `/` takes it), each marked after Find while it is on |
| Marks | `m` and a letter marks where the view is; `'` (or `` ` ``) and the letter goes back there (a jump, as Ctrl-O knows), while blit runs |
| Dark pages | `i`: the pages drawn with their colours turned, white the theme's background and black its text, a colour's hue kept (pictures too: `i` again turns them back) |
| Choose text by keys | `v` from the first line on show; `h` `l` a character, `j` `k` a line (to the next page's too), `w` `b` a word, `0` `$` the line's start and end; `y` copies it, `gy` copies it as a table (its columns by where they start across the page, a tab between them, a row a line: a register map or a pin table for the table view or a C array); Esc lets go |
| Follow a link | click it |
| The outline | `o` shows it in a box at the side, or hides it; `j` / `k` (or the arrows) along it from the entry the view is in, Enter (or a click) to go there, Esc puts it away |

A thread of its own reads the document and draws the pages as they come
into view, at the size they are shown (macOS's own PDF drawing; on Linux
poppler's `pdftoppm`, run for each, a file of blit's own holding the
document for it while it is open): a page
not drawn yet is white, and one drawn at another zoom stands in, stretched,
until it is drawn again. A page is drawn whole up to 4096 pixels on a side;
zoomed in further, the part of it on show is drawn again, sharp, over it.
Pages more than three away from the view are let go. A PDF whose file
changes is read again (keeping the page) when blit comes back to the front.

The same thread reads each page's text as it comes into view (PDFKit's,
or on Linux `pdftotext`'s word boxes, each character a word's share of
its box as wide as Helvetica has it, and its links from `pdftohtml`, which on Linux go to the top of
their page, as its outline's entries do; a locked document's password is
given to them on their command line):
where each character and line is, and the links on it. What is chosen is
washed in the theme's selection colour, a box a line; Cmd+C copies it
(the thread puts it together, from pages on show or not). **Cmd+F** opens a
field in the row at the bottom: what is typed is found in all the pages
(A to Z in either case), on the thread a few milliseconds at a time between
the pages it draws; the row says which of how many is the current one, the
matches on the pages on show are washed in the theme's warning colour and
the current one in its accent, and the view moves to it. A **link** within
the document goes to its place; one to the web opens in the browser (the
system's own opener). The **outline**, when the document has one, is a
list in a box at the left, each entry indented by how deep it is, the one
the view is in lit; the wheel scrolls it.

A PDF **locked with a password** asks for it in its tab (a dot a letter):
Enter tries it on the reading thread, and the tab says so if it does not
open it. The password is not written anywhere, said in any message, kept
in the session, or kept in memory once tried (its bytes are wiped).

### The document library

Datasheets, reference manuals and errata kept as PDFs can be searched
from blit, and opened where a name is. `docs.pdfs` in Settings names the
folders (or files) they are in:

```lua
blit.opt.docs.pdfs = { "~/Documents/Datasheets", "docs/vendor" }
```

Each setting of it adds its folders (a project's `.blit/init.lua` to the
user's own); a relative one is the working folder's. The PDFs in them
(and in the folders inside, eight deep) are read in the background, page
by page (PDFKit's text, or `pdftotext`'s, all of a document's pages in one run), into a full-text index in blit's
cache, which is kept from one run to the next: a file is read again only
when its size or time changes, and one no longer there is taken out. A
locked one, or one that cannot be read, is left until it changes (the
search's footer, which says what the library holds or is reading, names
the last). Folders on another machine are not read.

- **Search the document library…** lists the pages that have every word
  typed (the last one as the start of a word, as it is being typed), the
  best first, each with its document, its page and its words in their
  place; with nothing typed, the documents. One chosen opens at its page,
  with its longest word found there.
- **`K` on a register's name** (capitals, digits and `_`, as datasheets
  write them: `RCC_AHB1ENR`, `MODER`, `CR1`) opens the page that is its
  section: of the pages that have it, those where it is in brackets or
  after a `_` (the heading "… register (RCC_AHB1ENR)") first, then where it
  is most. On `AHB1ENR` in `RCC->AHB1ENR` (or `RCC.AHB1ENR`), `RCC_AHB1ENR`
  is tried first. The page opens in a split to the right (where the Docs
  tab is, if there is one), the name found on it. A name the library does
  not have goes on to the language server's hover as before.
- **`DOCID#page=N` links** (or `DOCID#N`), in a comment or a Markdown
  file, open that page of the document whose file's name is `DOCID`, or
  starts with it and then `_`, `-`, `.` or a space (`RM0090#page=123` opens
  page 123 of `RM0090_rev19.pdf`), in any case: `gx` on one, or a click on
  one in the Markdown preview.

**Find the pack for this chip…** brings a chip's books and SVD file from
its CMSIS-Pack (the packs Arm's index lists, which chip makers publish
their datasheets, reference manuals and register descriptions in). The
chip is the board's of the run configuration the Run button runs (or the
folder's first; see Debugging), else it is asked for. The index is
fetched (and kept a day), and its packs are listed with the start of the
chip's name typed (`STM32F4` for `STM32F407VGT6`). The one chosen: its
description is fetched and the chip found in it (its device, or the
variant whose name it fits, an `x` there standing for any character);
then the pack, of which only that chip's books and SVD file are kept
(the pack itself is not), and its books that are web addresses. They go
into blit's cache, whose packs folder the document library reads with
its own folders, and the SVD file becomes that configuration's
`board.svd` in `.blit/run.json`. Nothing is fetched but on this command.
`docs.packs` in Settings is another index's address (a mirror's):

```lua
blit.opt.docs.packs = "https://mirror.example/pack/index.pidx"
```

### LaTeX and Typst

`.tex`, `.sty`, `.cls`, `.ltx`, `.dtx` and `.bib` files are LaTeX's (and
BibTeX's), with `texlab` as their language server; `.typ` files are
Typst's, with `tinymist`. Neither has colours of its own yet (no
tree-sitter grammar is built in for them); tinymist's semantic colours
show where `lsp.semantic_colors` is on.

**Build the document (LaTeX or Typst)** (`\ r d`) saves the file and
builds the document it is part of in a terminal tab, its problems in the
Problems (LaTeX's `file:line: message`, Typst's errors and warnings), and
shows the PDF in a split beside the source (in the other split, if there
is one), read again each time it changes. The document is the file's
`% !TEX root = main.tex` (in its first lines, relative to its folder),
else the file itself where it has a `\documentclass`, else the folder's
`main.tex` (or first `.tex` that has one); `% !TEX program = xelatex` (or
`lualatex`) picks the engine. LaTeX is built with `latexmk -pdf -synctex=1
-interaction=nonstopmode -file-line-error` where latexmk is on the PATH,
else the engine once; Typst with `typst compile`. Once a document has been
built, saving any of its files builds it again, for as long as its PDF is
open (closing the PDF stops that).

With SyncTeX (LaTeX's: TeX Live's `synctex` program, and the
`.synctex.gz` the build writes), **Show the place in the PDF (SyncTeX)**
(`\ r P`) shows the cursor's line in the PDF, a third of the way down
its split, and **Cmd+click** (Ctrl+click elsewhere) on the PDF goes to
the line of the source it came from. A Typst PDF has no SyncTeX: Typst
files are built and shown, not jumped between.

## Tables

A CSV or TSV file opens as a table in a tab of its own (here or on another
machine): the columns' names along the top with a mark for what each
holds (`#` whole numbers, `.` numbers, `T` text), each row's number in the
file down the left, numbers to the right in the theme's colour for them,
and empty cells left blank. The separator is found from the first line (a
comma, a tab, a semicolon or a bar outside quotes; a `.tsv` is tab
separated), and quoted fields may hold separators, quotes written twice
and line breaks. The row at the bottom says where the cursor is, of how
many rows, how they are sorted and filtered, and what is being worked on.

| | |
|---|---|
| Move | `h` `j` `k` `l` and the arrows (`w` / `b` a column too), a count before them; `0` / `$` the first and last column; `gg` / `G` the first and last row, `NG` row N; Ctrl+D / Ctrl+U half a screen, Ctrl+F / Ctrl+B and Page Down / Up a screen; the wheel (Shift, or sideways, the columns) |
| Find | `/` in every column, `g/` in the cursor's (smart case: a capital makes it exact), then `n` / `N` |
| Sort | `s` on a column: up, then down, then the file's order again; or click its name |
| Filter | `f` on a column, then what to keep: `> 3`, `<= 1e-3`, `== Rome` (or `== "two words"`), `!= x`, `~ regex`, `null`, `!null`; filters add up, and `F` clears them |
| A column's figures | `i`: its rows, empty ones, distinct values, and of numbers the least, most, mean and spread with a histogram; `i` again or Esc hides them |
| Widths, hiding | `<` / `>` narrower and wider; `-` hides the column, `=` shows them all |
| Copy | `y` the cell, `Y` the row (tab separated), Ctrl+V then a move and `y` a block; `gy` the block (or the row) as a Markdown table |
| Open | Enter (or two clicks) on a cell naming `path:line` goes there; on one longer than its column, its text opens in a tab of its own; `gd` in a report's table goes to what the cell names in the design (see FPGA reports) |
| Plot | `p` on a column, or on a Ctrl+V block, plots it under the rows; `p` again or Esc closes it |

The command "Show the CSV or TSV file as a table, or as text" opens the
same file the other way, beside it.

The file is read on a thread of its own: where each row starts is found
once (about a second for 1 GB), and a row's cells are read when it comes
into view. Sorting, filtering, finding and counting run on another thread,
a newer one stopping the one before, with what is under way on the bottom
row; the rows sorted or filtered keep the cursor on the row it was on.
Another machine's file up to 64 MB is fetched whole, in parts, as its
text would be. A larger one is read there, by blit's agent: it indexes
the file, and sorts, filters, finds and counts there, and only the rows
on show come here, a few hundred at a time as they come into view (a row
on its way is drawn empty for that moment). A plot or a copied cell
fetches the rows it needs. An agent from an older blit's build can't do
that, and the table says so.

### The Compute tab

A rocprof-compute analysis database (`rocprof-compute analyze
--output-format db`) opens as its report, in a tab named "Compute:" and
the workload. The heading gives the GPU and its arch, the partition
modes, and ROCm's and rocprof-compute's versions, then the kernels,
dispatches and GPU time. Under it is the kernel list, the most time first:
each kernel's share of the GPU time with a bar, its dispatches, and its
total and mean time, with the least and most when there is room. Its first
row is all kernels, the workload's own values. Under the list are the
report's blocks, each with its tables, in rocprof-compute's order. Each
table's columns are the values the database holds for it (Avg, Min, Max,
Peak, and so on). A Percent of Peak column has a bar. Where the database
holds a value and its peak but no percent of it (rocprof-compute 3.9's
don't), the percent is worked out from them, as rocprof-compute's report
shows it.

| | |
|---|---|
| The kernel list | `j` / `k` choose a kernel, and the blocks follow it; `gg` / `G` the first and last |
| The blocks | Tab or Enter moves between the list and the blocks; `j` / `k` a metric; a number key jumps to that block (`2` speed of light); `]` / `[` the next and previous block |
| Description | `K` on a metric shows its description from the database; `K` again or Esc hides it |
| Memory chart | `3` goes to it; there, `j` / `k` choose a metric or an arrow, Enter goes to its row in block 3's table, `K` shows its description |
| Roofline | `4` goes to it; there, `j` / `k` choose kernels, `l` shows one memory level's points (then the next, then all), `t` the next data type |
| Copy | `y` the metric's row, or the kernel's whole name |
| Compare | `b` compares with another workload; `t`, while compared, shows only the metrics that changed, and again all |
| Tables | Backspace shows the database's tables, as any database's, and Backspace there comes back; `:` asks it in SQL |

Block 3 is the memory chart, drawn from the layout rocprof-compute stores
with the analysis (from its schema 2.4.0): the compute units, the caches,
the fabric and memory as blocks in columns, a block above or below the
grid where the GPU has one (xGMI), the hit rates and utilisations with
bars, and the traffic between them as arrows with their values, coloured
by kind (read, write, atomic). It shows the chosen kernel's values. Block
3's own table follows it. A database without a layout (older ones) shows
block 3 as that table alone.

Block 4 is the roofline, when the analysis has one (`rocprof-compute
profile --roofline`). Both axes are log scales: arithmetic intensity in
FLOPs per byte along the bottom, GFLOP/s up the side (GOP/s for integer
types). The bandwidth ceilings the roofline benchmark measured slope up
to the peaks, and the VALU and MFMA peaks for one data type run flat
(FP32 first, as rocprof-compute draws it). MALL is measured but not
drawn, as in rocprof-compute's own plot. Each kernel has a point at
each memory level (HBM, L2, L1, LDS), coloured by level. The chosen
kernel's points are ringed. Point at a point to see its kernel, level,
intensity and rate on the bottom row; click it to choose that kernel. The
picture is drawn on a thread of its own, at the tab's width and as tall
as the blocks have room for.

The blocks come from the database's metric definitions, so a metric a
newer rocprof-compute adds shows up as it is. A schema version this
reader wasn't written for is named in the heading, and what it knows is
shown. Another machine's database is asked there, as any database is.
The chosen kernel's values are read on a thread of their own.

**Comparing runs.** A database of several workloads (`rocprof-compute
analyze -p A -p B`) shows the last, compared with the first as its
baseline, as rocprof-compute compares them. The heading says "against"
the baseline, with its GPU time and the change. The kernel list gives each
kernel's baseline time and the change in place of the least and most,
kernels matched by name ("none" for one the baseline didn't run; the
heading counts those only in the baseline). Each table gains three
columns for its first value column (Avg, or Value): the baseline's value,
the change, and the change in percent. A change under 2% is drawn muted,
and `t` leaves only the metrics that changed (and the blocks that have
any), then all again.

`b` chooses what to compare with: another workload in the database, no
baseline, or a workload folder beside the database (the GPU counters kind
keeps each run's, `profiles/gpu/NAME/workload`), each with its GPU's
arch, "(another GPU)" when it isn't this one's. A folder chosen is
compared by rocprof-compute's `analyze -p THAT -p THIS --output-format db`
on the database's machine, with `blit.gpu.engines`' `analyze` command
there; the database it makes, `THIS-vs-THAT.db` beside the others, opens
in a tab of its own. rocprof-compute compares workload folders, so a
database whose own folder isn't beside it can be compared with its own
workloads only, and blit says so.

### Plots

`p` plots the cursor's column under the rows, the table taking the top
half of the tab. A column of numbers is drawn as a line against the rows'
places. A text column is drawn as bars counting its 30 commonest values.
On a Ctrl+V block, the block's first column runs along the bottom and
each column of numbers after it is a series, with a legend. Numbers along
the bottom are joined by a line while they rise, and are drawn as points
when they don't. A text column along the bottom names each bar, for up to
400 rows. The plot follows the rows as they are sorted and filtered, and
a ring marks the cursor's row on it. Point at a point to read its row and
numbers on the bottom row; click it to put the cursor on its row. The plot
is drawn on a thread of its own, in the Markdown preview's colours and
the editor's font. A long line is thinned to the points that change its
shape at the plot's width.

### TensorBoard's logs

"Open TensorBoard's logs…" asks for a folder (the project's `runs/`,
`logs/`, `lightning_logs/` or `tb_logs/` offered, where it has one) and
reads the TensorBoard events files under it (`events.out.tfevents.*`)
without TensorFlow: the scalars PyTorch's `SummaryWriter` and TF1 log,
and TF2's `tf.summary.scalar` tensors. Each folder they are in is a run.
They open in the table view, a row for each step and a column for each
run's tag (`run/tag`; the tag alone for one run), empty where a run
logged nothing at that step: `p` plots a column, and a Ctrl+V block from
`step` across the columns plots them together with a legend (see Plots,
above). A run still writing is read as far as it has got; open the logs
again for its newer steps (the same tab is read again). Opening an events
file itself (from the side panel, the finder or the command line) reads
its folder's. Images, histograms and graphs are left out.

### Benchmark results

**Keep the benchmark results…** keeps a run's results (the file in front,
else one asked for) in `bench/` of [the folder blit keeps for the project](#where-blit-keeps-things), named by when,
the commit and whether the tree was dirty, with the machine's power state
then beside it: on a Mac whether it ran on battery and in Low Power Mode
(`pmset`), on Linux the CPU's governor, the platform profile and whether
it was on AC. blit reads Google Benchmark's JSON (`--benchmark_out`, each
repetition a run of its own), hyperfine's `--export-json`,
pytest-benchmark's `--benchmark-json` and blit's own bench tool's JSONL
(`bench/run.sh`: each case's timings' means; its "before" and "after"
sides are two runs).

A task's run (the Build tab's, or `.blit/tasks.json`'s) that ends well
and wrote benchmark results has them kept the same way by itself, with
the power state as it ends: the file its command names for them
(`--benchmark_out`, `--export-json`, `--benchmark-json`) where this run
wrote it, else its output, where that is a run's JSON (Google Benchmark's
`--benchmark_format=json`) or blit's bench tool's lines. blit says what
it kept. A run on another machine keeps nothing by itself.

**Compare benchmark results…** asks for the base and the new run (the
kept ones, the newest first, or a file; a file of blit's bench tool with
two sides is compared with itself, before against after) and shows each
benchmark in the table view: its base and new means, the unit, the change
in percent, and a verdict, faster or slower only beyond the noise, else
the same. The change and the verdict are drawn in the theme's colours:
faster in its colour for added lines, slower in its colour for errors,
the same muted. With at least five runs a side it is a Mann-Whitney U test (p
under 0.05, as Google Benchmark's `compare.py`); else a band of twice
their spread (at least 1%), or 2% where no spread is known; the last
column says which. The tab's name says how many got faster and slower,
and when the two runs were made in different power states, which.

### Databases

A SQLite database (`.db`, `.db3`, `.sqlite`, `.sqlite3`) opens in the same
kind of tab, as a list of its tables and views: each one's name, kind,
rows (a table's, counted) and columns. Enter on one opens it as a table,
with all that tables have above; Backspace goes back to the list, the
cursor where it was. `:` asks the database in SQL, one statement that
reads, and shows its answer as a table (an error is said on the bottom
row). A column's mark comes from the values in it: SQLite's whole
numbers, other numbers or text; an empty cell is a null, and a blob shows
its first bytes as hex. The database is opened read only, and nothing is
written to it. Up to 5,000,000 rows of a table or an answer are held,
the bottom row saying so when there were more. Another machine's database
is asked there, by blit's agent: only the answers cross, however large
the file is. (An agent from before this, from an older blit's build, can't
do that: the file is fetched whole then, up to 512 MB, and asked here.)

`Q` in a database's tab opens its query buffer: a `.sql` file in blit's
cache whose first line, `-- blit: query PATH`, names the database (any
`.sql` file whose first line says so is one). Cmd+Enter (Ctrl+Enter off
a Mac) runs the statement the cursor is in, its answer in the database's
tab in a split under it, the keyboard left in the buffer. Statements end
at a `;` outside quotes and comments; on a blank line between two, the
one before it runs, and so does the one a `;` ends when the cursor is
after it on its line. "Query this database in a buffer" does the same from
the command list. The database is still opened read only: a statement
that would write is answered "only what reads".

### Arrays and data files

NumPy's `.npy` opens as a table: one dimension a column named `value`,
two its rows and columns, more a slice at a time (the last two axes),
`]` and `[` stepping through the slices (a count before them: that many),
the bottom row naming the slice. Its numbers, booleans, complex numbers
and fixed-length text are read; an array of Python objects (or dates, or
named fields) is said not to be. A picture-shaped array (two dimensions,
or three with 1 to 4 channels last) opens in the inspector instead, as a
picture of data (see Pictures); in a table, `P` shows the array, or the
slice, there. An `.npz` opens as a list of its arrays (name, type, shape):
Enter reads one, Backspace goes back.

Parquet, Feather and Arrow files are read through DuckDB's command line
where `duckdb` is installed, else Python's pyarrow, polars or pandas;
spreadsheets (`.xlsx`, `.xlsm`) through Python's openpyxl (DuckDB's
excel extension where it is already installed; blit installs nothing), a
workbook's sheets listed first; HDF5 through a short h5py script (libhdf5
is not linked): its groups and datasets listed with their types, shapes
and attributes, Enter reading a dataset's rows (a slice at a time, as an
array's, past two dimensions), `P` its picture. Each runs where the file
is, here or on its machine through blit's agent, and hands over the first
1,000,000 rows (the bottom row says how many there were). The Python is
the project's (see The project's Python), else `python3`. A module that is
not there is said, with what to install, and not installed.

### MAT-files

A MATLAB MAT-file (`.mat`, of MATLAB 5 to 7: what `save` writes unless
told `-v7.3` or `-v4`, compressed or not) opens in a table tab as a list
of its variables: each one's name, class, size and a glance at its value
(a number, a short vector, a row of characters, a struct's fields). Enter
on one opens it: a matrix (numbers, logicals, characters, complex
numbers) as a table of its rows and columns, a row vector as a column, an
N-D array's pages side by side (`(:,:,2) 1` the second page's first
column), a struct's fields and a cell array's cells (`{2,1}`) as a list
like the variables', a struct array's elements (`(3)`) as one of those
each, a sparse matrix as its rows, columns and values. Backspace goes back
up, the cursor where it was, and the bottom row says where the table is
(`s.data{2}`). All that tables have works in each. MATLAB 4's files
(`save -v4`: matrices, text and sparse matrices) are read the same way. A
v7.3 file is an HDF5 file, and opens as one does ([Arrays and data files](#arrays-and-data-files), through
Python's h5py), read as MATLAB has it: its variables listed with their
MATLAB class and size (`2x3`, not HDF5's reversed shape; MATLAB's own
`#refs#` and `#subsystem#` left out), each matrix the right way round, its
pages one at a time (`]` and `[`), text as rows of text, a logical as
`true` and `false`, a row vector as a column, a cell array's items read
through their references (text as text, a number as itself, anything
larger as `<3x3 double>`), and a struct as a group. MATLAB's newer objects
(`string`, `datetime`, `duration`, `categorical`, `table`), which MATLAB
keeps in a part of the file of its own (each variable a reference into
it), are read from there in both kinds of file and shown as MATLAB shows
them: a string in quotes (`<missing>` for a missing one), a datetime in
its own format and time zone (with none, `dd-MMM-uuuu HH:mm:ss`, or the
date alone when every one is at midnight; `NaT` for none), a duration's
digits (`01:30:15`), a categorical's category (`<undefined>` for none),
and a table as a table: its row names, then its variables as columns,
each value as MATLAB writes it in one (`{'p'}` a cell's). A scalar's value
is on its row; Enter on an array or a table opens it; inside a struct or a
cell they read the same. An object of another class opens as its
properties. Another machine's file is fetched whole first, up to 64 MB.

## The workbench

### JSON as a tree

"Show as a tree", or the preview key (Cmd+Shift+V) on a `.json` file,
opens its values as a tree in a tab, a line each: an object's or array's
line says how many keys or items it has, and its children are made only
when it is opened (up to 5,000 of them shown). The status bar's place
says the path of the line, `$.modules.top.cells[3]`.

| | |
|---|---|
| Open, close | Enter or `za` the line's object or array; `zo` / `zc`; `zR` all (to a limit), `zM` none |
| Copy | `yp` the line's path, `yy` its value as JSON |
| Filter | `f`: a jq expression, where jq is installed on the file's machine (the file's text given it), else blit's own paths (`.a.b[3]`, `.a[].name`, `.["a key"]`, `.[]`); `F` the whole file again |
| Table | `t` on an array of objects: a table, their keys its columns |

### The system log

"Show the system log" follows this machine's log, or the machine of the
file in front through blit's agent: `journalctl -f -o json` where there
is journalctl, else macOS's `log stream --style ndjson`, the last 200
entries first. Each entry is a line: its time, level, process and
message, the last 20,000 kept. `v` steps through the least level shown,
`f` shows only entries with some text in their process's name or message
(`F` all again), Space pauses and goes on, and Enter opens an entry whole
in a tab to read. The lines
are made again only while the tab is on show.

### Containers

"Show the containers" opens docker's containers, compose projects and
images on the machine of the file in front, through docker's command line
(`$BLIT_DOCKER` names another program), never its socket. Where there is
no docker but there is podman (`$BLIT_PODMAN`), Podman's containers and
images are listed instead, read from its own JSON. The tab then says
Podman, and every key asks podman. While the tab is
open docker's events are followed and the list looked at again when one
comes; while it is on show (and the window is), each running container's
CPU and memory are asked every 2 seconds, and not otherwise.

| | |
|---|---|
| Enter | a container's logs (`docker logs -f`) in a terminal tab; a compose project's; an image's history |
| `x` | a shell in the container, in a terminal tab |
| `o` | the container opened as a folder (`docker://NAME/`, or `podman://NAME/`) |
| `s`, `r` | start or stop it, restart it (a compose project too) |
| `D` | remove the container or image, asked first |
| `i` | `docker inspect` as a JSON tree |
| `R` | look again |

### The machine

"Show the machine" opens a tab of this machine, or of a host blit is
connected to (asked which, when there is one): its CPU in all and each
core's, the load, memory used and cached, swap, the free space where the
project is, the last ten minutes of CPU and memory as a strip, and the
twelve processes using most CPU and most memory (pid, user, CPU, memory,
command). It is looked at once a second while the tab is on show and the
window is, and not at all otherwise. `K` on a process's line ends it
(SIGTERM), `9K` kills it (SIGKILL), each asked first with the process
named; on a host, through `kill` there.

Where the machine has AMD GPUs, a **GPUs** section comes after the disk:
each GPU's busy (and the last ten minutes of it as a strip), memory busy,
VRAM used of all, power, temperature and clock, from `amd-smi metric
--json`, then the processes on the GPUs (pid, GPU, VRAM, CU occupancy,
command) from `amd-smi process --json`, looked at every other second;
`K` ends one of those as it does any process, for the forgotten kernel
holding the GPU. **Enter** on a GPU's line makes it the one the project's
runs see ([the project's ROCm and GPUs](#the-projects-rocm-and-gpus)).
Where amd-smi is not there, the driver's own files say
the busy and VRAM. A machine with neither (a Mac) has no such section.

"Show the GPU machine's report" looks at the project's machine once, for
telling a changed machine from a regression: ROCm's version (`$ROCM_PATH/.info/version`),
the GPU agents rocminfo names (`gfx942 × 8`), amd-smi's version, then
`amd-smi static` (devices, partitions, driver and firmware), its bad
pages, its ECC counts, and the driver's last lines in the kernel's log,
in a tab of its own.

### Comparing files

"Compare with another file…" compares the file in front with one chosen
(from its own folder), as suits it: two notebooks as their cells (in the
percent format, each code cell's output in a `#>` line under it, so that
the JSON's lines and execution counts do not show), counted as changed,
added and taken out (a cell whose output alone changed is not counted
changed); two PDFs as their text page by page (PDFKit's on a Mac,
poppler's `pdftotext` elsewhere), the pages counted likewise; two binary
files as their bytes; and other files as their lines. "Compare the bytes
with another file…" compares any two as bytes. Git's diff of a notebook,
a PDF or a binary file (one with a NUL in its first 8,000 bytes, or an
object, library or program by its name) is shown the same way, rather
than as git's own.

A bytes diff finds where they part and meet again (bytes put in or taken
out do not make all that follows differ), each change's rows of both in
hex and as text, its bytes in the accent where they differ, and what is
the same between changes folded to a line. Two ELF files also get the
sections whose sizes changed, the symbols whose sizes changed (most
first, new and gone ones too) and their build ids, and each change says
the section it is in and the function at it (`.text · in main+0x10`).
`]c` and `[c` go to the next change and the one before.

**Two folders.** "Compare two folders…" (`\ f F`) asks for one folder,
then the other, and lists in a tab of its own (from `diff -rq`, where the
folders are, another machine too, leaving `.git` out) the files that differ,
those only in A, those only in B, and any name that is a file on one side
and a folder on the other. Enter on a file that differs compares the two as
above; on one that is only on one side, opens it. r compares them again.

**blit as git's difftool and mergetool.** `blit --diff A B` compares two
files as "Compare with another file…" does (two folders as "Compare two
folders…" does) in the blit running, and waits until that tab is closed;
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

### The hex view

"Open the file as hex" (`\fX`, `:Hex`, `:Hex PATH`) shows a file's bytes
in a tab of their own, a row of 16 to a line: the offset, the bytes in hex
and the same bytes as text (a `.` for one that is not printable). The hex
digits can be typed over, with every key of the editor and Vim (`r`, `R`,
`.`); Cmd+S writes the bytes back, the file's text tab, if open, reading
them again. The text column is only to be read: a row's bytes are its hex.
"Go to an offset in the hex view…" takes an offset as an expression
(`0x1f40`, `512+16`). "Lay a C struct over the bytes…" takes a struct's
name, looked for in the open files and then in the project's sources
(the file's own folder, when no folder is open; `hdr big` reads it
big-endian), or
a struct typed out (`struct { u32 magic; u16 version; u8 flags[2]; }`),
and lists in a tab beside it each field's offset, type and value read
from the byte at the cursor on; `packed` and `big` before the brace
lay it out without padding or read it big-endian. The fields' types are
C's and `<stdint.h>`'s (`uint32_t`, `u32`, `int16_t`, `float`, `double`,
`char`, arrays of them, pointers as 8 bytes); a struct with a field of
another struct's type, or an enum's, is refused, naming the type. The
fields are drawn over the bytes too: each field's hex digits and its
characters in the text column in an ink of their own, the fields taking
turns, every other one on a tint, so where one ends and the next starts
is seen; and after each row, beside it, the fields that start on that row
with their values (`magic=0x7f454c46  version=2`), in the same inks. They
follow the bytes as they are typed over. "Take the struct off the bytes"
stops drawing it; laying another moves it to the cursor's byte.

### Numbers and the calculator

The hover over a number literal (Vim's `K`, or the mouse) shows it in
hexadecimal, decimal, binary and octal, signed and unsigned, and as a
character where it is one, under what the language server says.
"Change the number's base" (`\cb`) writes the literal at the cursor in the
next base: `0x10` to `16` to `0b10000` to `0o20` and back (`020` in C and
C++, Verilog's `8'h10` to `8'd16` and on). "Calculator…" (`\c=`,
`:Calc 1<<12`, or the command search) works out an expression: `+ - * / %`,
`**`, `<< >> & | ^ ~` and brackets, numbers in any base, integers as 64
bits, or floating point once one number has a point. The answer is listed
in decimal, hexadecimal and binary; Enter puts the one chosen in at the
cursor (after it, in Vim's Normal mode).

### Scratch tabs

An untitled tab (Cmd+N, "New scratch tab", `\f.`, `:Scratch`) with text in
it is kept when blit quits, without asking whether to save it, and is back
at the next start, as it was. Closing the tab, and saying not to save it,
is what lets it go. They are kept in blit's data folder
(`~/.local/share/blit/scratch`), up to 16 MB each;
`blit.opt.editor.keep_scratch = false` asks about them at quit as about any
other unsaved tab.

### Docsets

The docsets Dash or Zeal has downloaded (Dash's `DocSets` folder on a
Mac, Zeal's `docsets` folder) are read where they are: their entries are
among "Search the documentation"'s, "Search the docsets…" lists them
alone, and K looks a name up in them after DevDocs' sets. A page is read
as the Docs tab reads HTML, its links to the docset's other pages
followed in it. blit downloads none: Dash or Zeal does.

### Other markups

The preview key on reStructuredText (`.rst`) reads it through docutils'
`rst2html` (else pandoc), on Org, Textile and MediaWiki files through
pandoc, and on AsciiDoc through asciidoctor, each run where the file is,
its HTML shown in the Docs tab. One that is not installed is said to be,
and not installed.

## FPGA reports

A tool's report (`.rpt`, `.twr`, `.mrp`, `.summary`, `.utilization`,
`.par`, `.tws`) opens as text, and blit reads it as its sections and
tables: Vivado's and Radiant's boxed tables (`+---+` and `|`) and the
`| Key : Value` block at their top, Quartus's tables (`;`), columns set out
under a row of dashes (Vivado's timing summary), blocks of `Key : Value`
lines (Vivado's settings; Diamond's and Radiant's `.mrp`, "Number of ...: N
out of M (P%)" as used, available and percent), nextpnr's "Device
utilisation" (used of total) and yosys's stat (each module's counts and
its cells). Its sections are the numbered headings ("1. Slice Logic",
"1.1 ..."), an underlined line ("Design Summary"), a heading in a box of
dashes ("| Timer Settings") and yosys's `=== name ===`.

- `gO` lists the sections; one chosen is gone to.
- **Enter** on a table's line opens that table in the table view, to sort
  and filter, named by the report and its section. Enter on another line
  goes to what the word under the cursor names in the design's sources (a
  cell, a net, a register; a pin's `/C` left off), as the path map finds
  it (see Waves).
- **`gd`** on a cell of such a table goes to what the cell names in the
  design's sources, as Enter on that word in the report does: an
  instance in a utilization's hierarchy (`u_cnt`), a register or a net
  (`u_cnt/q_reg[2]/Q`). A cell of words names nothing and is said so.
- **Show the report's tables** (and Cmd+Shift+V in a report) lists every
  table, its section, rows and line; one chosen opens.

## FPGA build results

When an FPGA build ends (a task of kind `synthesis` in `.blit/tasks.json`,
or one whose command runs `vivado`, `yosys`, `nextpnr-*`, `radiantc`,
`diamondc` or `pnmainc`, or whose output gave nextpnr's or Vivado's
timing), blit reads what it came to from its output and the reports it
wrote during the run (under the folder it ran in, six folders deep:
`.rpt`, `.twr`, `.mrp`, `.json`, `.txt`, `.summary`, `.log`, `.stat`,
`.utilization`; on another machine through its `find`):

| Tool | Timing | Resources |
|---|---|---|
| Vivado | `report_timing_summary`: the design's WNS, TNS, WHS and THS and failing endpoints, each clock's (the Intra Clock Table) and its frequency (the Clock Summary) | `report_utilization`: each table's top rows (Slice or CLB LUTs and Registers, Block RAM Tile, URAM, DSPs, Bonded IOB, BUFGCTRL), used of available |
| nextpnr | `--report` JSON's `fmax` (achieved and asked for, by clock), else its log's "Max frequency for clock" | its `utilization` (used and available by bel type), else its log's "Device utilisation" |
| yosys | | `stat` (text or `-json`): the cells by type, counted |
| Radiant, Diamond | Diamond's `.twr`: each `FREQUENCY` preference's maximum, its timing errors | the `.mrp`'s "Number of ...: N out of M" |

Of reports from several stages of one run (Vivado's after synthesis,
placing and routing), the latest stage's is taken, by its Design State.

Vivado's checks are read too, where the run wrote them: `report_power`
(the total on-chip power, its dynamic and the device's static part, the
junction temperature and how confident Vivado is in the figure),
`report_methodology` and `report_drc` (each rule's ID, severity, what it
checks and how many times it was broken) and `report_cdc` (the clock
domain crossings found, by ID and severity). The project template and
the generated `build.tcl` write all three to `build/`. (The readers were
written from Vivado 2026.2's documented layout; the test reports are
written by hand in it, not saved by Vivado.)

The task's row (and the Run button, where it has room) then reads, for
example, `WNS +6.900 ns (-0.516), TNS +0.000 ns, WHS +0.280 ns · LUT 0.04%
(+2), FF 0.07%`: the design's slacks (nextpnr's: each clock's fastest and
its slack), then the use of LUTs, registers, block RAM, URAM and DSPs
(those with none used left out), each with its change since the task's
run before, then the power (`0.072 W`) and how many critical and other
CDC and methodology findings there were. What each task's last run came to is kept in blit's cache, so
the first run after blit starts is set against the last one before.

**Show the run's results** opens them whole in the Docs tab (the Run
button's task's, else the last FPGA build's): the tool, part and stage;
timing for the design and per clock; every resource used, with what is
available, its percent, the run before's figure and the change; the power
(now, and its change); the clock domain crossings, methodology and DRC
findings, each rule with its count and change; the run's
errors and warnings; and the files read. `gO` lists its headings.

**Show the placed design** and **Show the routed design** show nextpnr's
pictures of the device (what `--placed-svg FILE` and `--routed-svg FILE`
wrote during the run; a name with "rout" in it is the routed one) in a
tab of their own, as pictures that zoom and move as an image's do. blit
keeps a copy of each in its cache, so another machine's are shown too,
and an open tab is drawn again when the next run writes them.

**Vivado's messages.** **Explain the Vivado message** (`\hve`) opens the
problem picked in the Problems tab (or the build's at the cursor's line)
in a tab of its own: its ID and words, what it means in plain words and
what to do about it, then the 45 or so common messages blit explains
(latches, unconnected ports, multi-driven nets, unplaced or
unstandardised ports, a clock on a pin that is not clock-capable, failed
timing, `get_ports` that matched nothing...). **Show Vivado's messages
explained** opens that list alone. A message blit does not know is said
to be not, with its ID to look up. init.lua adds its own, or says one of
blit's its own way: `blit.vivado.explain("Synth 8-7137", "register has
both set and reset", "Our flops have one or the other: ...")`.

A project hides the messages it does not want to see in
`.blit/messages.txt`, a rule a line: an ID (`Synth 8-7080`), or an ID and
words its message must have (`Synth 8-3331: u_debug`, or as Vivado
writes it, `[Synth 8-3331] u_debug`); `#` starts a comment. A build's
problems are read through them: those hidden are left out, and the run's
heading in the Problems tab says how many (`Synth (2 hidden)`). **Hide
the picked Vivado message in the project** (`\hvH`) adds the picked
problem's ID. **Write the hidden messages for Vivado (set_msg_config)**
writes the rules as Vivado's own (`set_msg_config -id {Synth 8-3331}
-string {u_debug} -suppress`) to `.blit/msg_config.tcl`, for the build's
script to `source` first, and sends them to the Tcl console's Vivado
where one runs, so Vivado's own log and reports leave them out too.

**Importing a Vivado project.** **Import a Vivado project (.xpr)…**
(`\ h v X`) reads the `.xpr` in front, else the one under the working
folder (asked which where there are several): its part, its design's
and simulation's tops, and its files by their file sets (`$PPRDIR` and
`$PSRCDIR` as Vivado has them, a file outside the project's folder
too). Beside it, it writes `files.f` (the Verilog sources, then the
simulation's, and `--top`), so the hierarchy, the checks and the
testbenches find the design; `build.tcl`, the project in non-project mode
(its part, `read_verilog`, `read_vhdl`, `read_ip` for its IP, `read_xdc`,
to `build/TOP.bit` with the reports the Build tab reads; block designs
and other files it names but cannot read that way are listed in it as
comments); and `.blit/tasks.json` with **Vivado build** (that script),
**Vivado project's runs** (`open_project`, then `launch_runs impl_1
-to_step write_bitstream`, the `.xpr` kept as it is and still Vivado's
to open) and **Simulate TB** (its simulation's top in xsim). A file that
is there already is kept, and said.

## High-level synthesis (Vitis HLS)

A project with Vitis HLS's `hls_config.cfg` (or another `.cfg` with a
`[hls]` section; the shallowest one), or a classic Vitis HLS or Vivado
HLS project (its `hls.app` and a solution folder beside it), runs its
steps in the output terminal:

| Command | Unified flow (2024.1 on) | Classic project |
|---|---|---|
| **Run the HLS C simulation** (`\hvj`) | `vitis-run --mode hls --csim --config hls_config.cfg --work_dir hls` | `csim_design` |
| **Run HLS synthesis** (`\hvy`) | `v++ -c --mode hls --config hls_config.cfg --work_dir hls` | `csynth_design` |
| **Run the HLS C/RTL co-simulation** (`\hvz`) | `vitis-run --mode hls --cosim --config hls_config.cfg --work_dir hls` | `cosim_design` |

The unified flow's steps run in the config's folder; a classic project's
opens the project and its solution in a script given to `vitis_hls -f`
(`vivado_hls` for a `vivado_hls.app`). The C simulation says whether it
passed. Synthesis and co-simulation open what they reported in the Docs
tab, as **Show the HLS report** (`\hvx`) does for the last run:

- the top function, the tool's version, the part and the solution;
- **To look at**: each loop or module whose initiation interval (II)
  asked for was not met, or whose timing was not, and each loop that is
  not pipelined, with how many iterations it runs one after another;
- **Modules and loops**: each module and its loops, nested, with their
  latency in cycles and ns, iteration latency, II, trip count, whether
  pipelined, the tool's issue and slack, and BRAM, DSP, FF, LUT and URAM;
- **C/RTL co-simulation**: each RTL simulated, passed or failed, its
  latency and interval (min, average and max) and total cycles.

(Tested with stand-ins for `v++` and `vitis-run` and reports written by
hand in Vitis HLS's layout, not with Vitis HLS itself.)

## The Tcl console

**Open the Tcl console…** starts an FPGA tool's Tcl shell in the project's
folder (on the project's machine, if it is on another) and keeps it
running, so that what it has open (a checkpoint, a design) stays open
between commands: Vivado (`vivado -mode tcl`, from the PATH or else the
newest in `/tools/Xilinx` or `/opt/Xilinx`), yosys (`yosys -C`), Radiant
(`radiantc`) or `tclsh`. A tool that is not installed is said to be not,
and on which machine. Its tab is in the terminals' split:

- The bottom line is typed on; **Enter** sends it, **Up** and **Down** go
  through what was typed before, **Tab** completes a command's name from
  the session's own (`info commands`, asked once). With Vim's keys, Esc
  leaves the line and `i` or `a` comes back to it.
- What a command printed comes under it, then what it came to; an error in
  the error colour. What the tool says between commands is quieter.
- What `get_cells`, `get_nets`, `get_ports`, `get_pins` or `get_clocks`
  gives is a list of objects, one a line, and how many. **Enter** on one
  goes to its place in the sources: a Vivado cell's `FILE_NAME` and
  `LINE_NUMBER`, asked of the session; else where the HDL path map finds
  its name.
- What a `report_` command prints, with tables in it, opens in the Report
  view too (see FPGA reports).

**Send the lines to the Tcl console** sends a file's selected lines (or the
cursor's line, the cursor then going to the next) as one command; with no
session yet, it asks which tool, starts it, and sends them. **End the Tcl
session** ends it (its input closed, then ended if it lingers).

While Vivado's session runs, a task's Vivado build is run in it rather than
in a fresh Vivado (see [Building](#building): builds in the Tcl console's
Vivado).

## The Timing tab

**Show the timing paths** lists a design's worst paths in the Timing tab:
those of the timing report in front (Vivado's `report_timing` or
`report_timing_summary`, or nextpnr's `--report` JSON), else those the
last FPGA build wrote (the Run button's task's, else the last one's). A
tab that shows a build's paths shows the next build's when it ends.

Setup's paths come first, then hold's, the worst first. Each line is a
path: its slack (in the error colour when it fails; nextpnr's from the
clock's constraint), a bar of ten cells for how its delay is split (logic
solid, routing light), its logic levels, where it starts and where it
ends, and its clock.

- **Enter** on a path opens its hops under it, and closes them: each its
  delay, the path's time after it, the cell's pin or the net, and what
  the tool calls it (nextpnr's also where in the sources it was made).
  **Right** (`l`) opens them too, and **Left** (`h`) closes them, on the
  path or on one of its hops.
- **F8** goes to the next path that fails (Shift+F8 the one before), and
  opens it; with none failing it says so.
- **Enter** on a hop, or `gd` on any line, goes to its place in the
  sources: where nextpnr says (yosys's source places), else where the HDL
  path map finds the cell or net (`n_reg[1]/Q` is the register `n`). A
  path's is where it ends.
- `g w` adds the path's registers (or the hop's) to the wave tab, as the
  schematic's `g w` does.
- `g s` opens the schematic's gate view as a cone back from where the path
  ends (or from the hop), in the instance its name is in.

## The Pins tab

**Show the pins** lists the top module's ports in the Pins tab, a row for
each bit (`led[3]`), with what the project's constraint files set for it:
its pin, I/O standard, bank, drive and slew, and the line that set its pin.
The files are every `.xdc`, `.sdc`, `.pcf`, `.lpf`, `.pdc`, `.cst` and
`.qsf` under the working folder, read as their tabs have them when they
are open: XDC and SDC as Tcl (`set_property PACKAGE_PIN`, `-dict`, a
pattern such as `{sw[*]}`, lines continued with `\`), nextpnr's `set_io`,
Lattice's `LOCATE COMP` and `IOBUF PORT`, Radiant's `ldc_set_location`
and `ldc_set_port`, Gowin's `IO_LOC` and `IO_PORT`, Quartus's
`set_location_assignment` and `IO_STANDARD`.

Under the ports come the checks, which are in the Problems tab too: a name
the constraints use that no port of the top has, a port with no pin, a
port an XDC file gives a pin but no I/O standard (`write_bitstream` stops
at that, as `NSTD-1`), two ports on one pin, a pin the package does not
have or that is not a user I/O, and two I/O standards in one bank that
need different voltages. They are made again each time a constraint file
in the working folder is saved, whether the Pins tab is open or not.

**XDC files and the RTL.** In an `.xdc` or `.sdc` file, the top's ports
complete first (with their direction and range), then XDC's commands
(`set_property`, `create_clock`, `get_ports`...), properties
(`PACKAGE_PIN`, `IOSTANDARD`, `SLEW`...) and values (`LVCMOS33`...). The
hover (`K`, Cmd+I) on a port's name says its declaration as the source
writes it and where; `gd`, or **Go to the port's declaration in the RTL**
(`\ h v g`), goes there.

The part is the one the project names (in a Vivado project, a Tcl script,
a Makefile or a task). Its package is drawn under the checks: a BGA's
balls in their rows (A to Y, then AA, without I, O, Q, S, X and Z) and
columns, each a cell coloured by its bank: a port's initial where one is
assigned, a dot where a user I/O is free, `+` and `-` for power and
ground. A 7-series part's pins (Artix-7, Kintex-7, Zynq-7000,
Spartan-7) are fetched from prjxray-db (f4pga's, on GitHub) the first
time the part is shown, its own speed grade's or, where prjxray-db has
not got that one, another grade's of the same package (the pins are the
same), and kept in blit's cache (`parts/` in it): blit asks for nothing
after that. **Read the part's pins from Vivado** asks Vivado's Tcl
session (started if it is not running) for the package's pins and keeps
them in blit's cache, for any part.

| | |
|---|---|
| Enter | on a port: the line that set its pin; on a ball: the line that put a port there |
| `a` | on a port: choose it, and go to its ball (or the first) |
| Enter | on a ball, with a port chosen: put the port there |
| `h` `j` `k` `l`, arrows | over the balls |
| a port's row dragged onto a ball or a board's element | put the port there |

**The board.** Where the project is for a board blit knows (its run
configuration's openFPGALoader board, `basys3`, `nexys_a7_100`,
`arty_a7_35t`, `cmoda7_35t`, `zybo_z7_20`...; else a constraint file named
as the new project's are, or the first of those boards with its part),
the board is drawn above the package: a line for each group of its
elements (the LEDs and switches the leftmost first, as they sit on it;
the buttons; the 7-segment display's segments and digits; the USB-UART;
VGA; a Pmod port's pins), each a cell with a port's initial where one is
on its pin. The line under it says what the element at the cursor is
(`LD3 · V19 · led[3]`); Enter on one with a port chosen (`a`) puts the
port there, and Enter on one without goes to the line that put a port on
it. A port's row dragged with the mouse onto an element, or onto a ball
of the package, puts it there too.

Putting a port on a ball changes the line that set its pin (or adds one
at the end of the constraint file it is set in, else the first one) in
that file's tab, unsaved: one undo, and in the diff. The line under the
package says what the ball at the cursor is: its name, function, bank and
port.

## The ILA tab

**Marking signals.** **Mark the signal for debug** (`\ h v D`), with the
cursor on a signal's name, puts `(* mark_debug = "true" *)` before the
statement that declares it in the module around it (a port in the
module's header too); on one marked, it takes it off. The other names
that statement declares are marked with it, as Verilog has it. **Set up an
ILA for the signals marked for debug…** (`\ h v L`) asks which clock the
ILA samples on (the top's clock input to begin with) and writes `ila.tcl`
in the working folder: after `synth_design` it makes an ILA (1024
samples deep, `u_ila_0`) of every net Vivado has marked, each signal a
probe with its bits in order, on that clock's net (`clk_IBUF_BUFG`, else
the first global buffer's). Where `build.tcl` has a `synth_design`, it
is made to `source ila.tcl` after it, and to `write_debug_probes` the
probes file beside the bitstream (`build/top.ltx`), in its tab, unsaved,
so the ILA tab finds both after the next build.

**Show the ILA** opens the ILA tab: an ILA (Vivado's Integrated Logic
Analyzer) in the FPGA on the board, through Vivado's
[Tcl session](#the-tcl-console) (started if none is running). It
connects to the hw_server (started by Vivado if none is running), opens
the first hardware target and its first FPGA, and gives it the project's
newest probes file (`.ltx`). The first line names the ILA, the FPGA, its
part and the ILA's status; the second the probes file and the bitstream
beside it (the `.bit` of the same name, else the newest).

Each probe is a row: its name, its bits, and its trigger condition as
the ILA has it: `any`, `== 0x40`, `!= 0b1x0x`, `< 12`, and for a one-bit
probe `rising`, `falling` or `either edge`; a probe for data only says
`data`. Left and Right (h and l) step the operator; Enter types the
value: `0x40`, `0b1x0x` (an x is any), `8'h4x`, or decimal digits. Under
the probes, Samples (the data depth), Windows, Trigger at (the trigger's
place in a window) and Wait (how many minutes to wait for the trigger),
Enter typing each. Each change is sent to Vivado as it is made
(`set_property TRIGGER_COMPARE_VALUE eq8'h40` on the probe, and the
ILA's `CONTROL.` properties), then read back: what the tab shows is what
the ILA has.

**r** arms the ILA and waits for the trigger (`run_hw_ila`, then
`wait_on_hw_ila`; the seconds waited are shown), **t** captures at once
(`-trigger_now`). The capture is written in Vivado's CSV form in the
`ila` folder of [the folder blit keeps for the project](#where-blit-keeps-things) (`capture-001.csv`, the next number each
time) and opened in a [wave tab](#waves), the cursor at the trigger; the
captures are listed under the form, newest first, Enter opening one.
**p** programs the FPGA with the bitstream (its configuration memory: a
power cycle brings back what the board's flash has), and **R** connects
and reads it all again. Vivado's errors are said on the line above the
captures. Vivado's Basic licence allows an ILA of five probes.

**VIO.** A design with a VIO (Virtual Input/Output) has its probes under
the ILA's settings in the same tab, a heading for each VIO: each probe's
name, bits, `in` or `out`, and its value in the probe's radix (`0xA`,
`0b1`, `12`). An input's value is read from the FPGA (`refresh_hw_vio`)
each time the tab reads the board; Enter on one reads them again. Enter
on a one-bit output flips it; on a wider one it asks for the value
(`0x40`, `0b0110`, `8'h40` or decimal), which is set in that radix
(`OUTPUT_VALUE_RADIX`, `OUTPUT_VALUE`) and committed (`commit_hw_vio`).
**Show the VIO probes** (`\hvv`) opens the tab with the cursor on them.
(Tested with a stand-in for Vivado's Tcl, not a board.)

## Schematics and state machines

**Show the schematic** draws a Verilog or SystemVerilog design as yosys
reads it. Its sources are the project's file list (see Verilog file
lists, under Language servers), with its include folders, defines and
`--top`, or else the `.sv` and `.v` files beside the file in front. The
top is the list's, else the module of the file in front, else the one
yosys finds. yosys runs with `read_slang` where it has that front end,
keeping each module as its own (`--keep-hierarchy`), and otherwise with
its own `read_verilog -sv`, which reads less of SystemVerilog (blit says
so once). yosys-slang keeps no names for an enum's values; a state
machine's states are then named from the source's `typedef enum` that
the state signal is declared with. Then it runs `hierarchy`, `proc` and
`opt`, and blit reads the netlist. Where yosys isn't installed, blit says
so, with Install where it can install it. Another machine's design
(the working folder or the file in front there) is read there first,
which blit says, and yosys runs there, on that machine's paths; `gd`
goes to its sources there.

The tab shows one module, left to right:
- its inputs at the left edge and its outputs at the right;
- each cell as its symbol: gates, a multiplexer with its inputs' select
  values, a flip-flop with its pins and a clock wedge, operators (+, ==,
  <<), and a submodule as a box with its module, parameters, instance and
  pins;
- wires from the pin that drives a net to each pin it drives, a bus
  thicker with its width, and a part of one with its bits (`[7:4]`),
  leaving the bus at a ripper: the corner where it turns off the bus cut
  at 45 degrees, the bus's width before it and the part's after (where
  the part runs on straight to its pin, it narrows where it parts from
  the bus);
- a constant as its value at the pin it drives (`8'h55`);
- clocks, resets and nets that drive more than 16 pins as a stub with the
  net's name at each pin, not wired.

Wires run across and down, each finding its way around the boxes and the
words beside them: none crosses a box or a word, and two nets cross but
never run along each other. A net's wires share a trunk, with a dot where
three or more ways meet; one that goes back to the left (a register's
output feeding what feeds it) finds its way around too. A pin fed from
several places (parts of a bus from different drivers, constants between
them) has a row for each, the most significant at the top. A module's
inputs are a column at the left and its outputs one at the right, each
level with what it is wired to where there is room. (In a very large
module, the wires past what the search has time for are drawn across and
down without it.) The picture moves and zooms as a picture's tab does.

| | |
|---|---|
| `h` `j` `k` `l` | choose the cell or port that way |
| Enter | on a submodule: its own schematic; Backspace comes back out |
| `gd` | the chosen one's place in the source |
| `g w` | the chosen port's net, or a cell's output net, in the waves (see the path map below) |
| `v` | the gate view, or back to the RTL view |
| `+` | (gate view) the cone one level deeper |
| `>` | (gate view) what drives the chosen cell, added to the cone |

**Show the name at the cursor in the schematic**, from a source, shows the
schematic of the module the cursor is in (gone into from the top) with
the signal or instance at the cursor chosen: a port, an instance's box,
or else the cell that drives the signal's net. A signal yosys optimised
away is said to be.

The **gate view** (`v`) is the same module after yosys's `synth`, made
the first time it is asked for (the hierarchy kept, so Enter and
Backspace work as before): its gates (AND, NAND, OR, XOR, NOT,
multiplexers) and flip-flops. A module synthesised is too large to read
whole, so it opens as a cone: the cells within two levels of what drives
the chosen port or cell's nets (with nothing chosen, the module's
outputs). A pin fed from a cell outside the cone shows a stub with the
net's name and an ellipsis. `+` takes the cone a level deeper, and `>`
adds what drives the chosen cell; the cone is laid out again each time.
The bottom line says how many of the module's cells it shows, and what
it is drawn back from. Going into a submodule opens a cone of its own,
back from its outputs.

**Show the design hierarchy** lists the design from each top (a module
no other instantiates) down through its instances, `instance : module`,
read from the sources' text (the file list's, else the files beside the
one in front, open tabs as they are), as a tree in the find box: each
top's first level open, **Right** on an instance making its level (▸ not
made yet, ▾ open), **Left** closing an open one or going to the row it
is under. Where slang-server runs for the file in front, the levels are
its elaborated ones (`slang.getScope`): a generate loop's blocks each a
row (`g[0]`, `g[1]`, ...), as the text alone cannot give them. Enter goes
to the instance. Each row has its instance's parameters after its module:
those the instance sets, as it sets them (`.W(16)`, by name or by
position), and the others' defaults (`N=4`), each worked out where it can
be from the values above it (`.W(N)` with the outer N 5 is `.W(5)`, a
default `D = W * 2` then `D=10`; `$clog2` too); a value that is not a
number is shown as written. The same
index is the **path map**: in a wave tab, `gd` on a signal goes to where
the sources declare it, whatever wrote the dump (`top.u_rx.state`,
Verilator's `TOP.top…`, Vivado's `top/u_rx/state_reg[1]`, Quartus's
`top|u_rx`, generate blocks' `gen[3]`), or to its module when no
declaration of it is found.

The path map works the other way too, with a wave tab open (the first one
on show, else the first open):
- **Add the signal at the cursor to the waves** (in a Verilog source)
  adds the signal under the cursor to the wave tab, after its row chosen,
  and chooses it; a signal already there is chosen. Where the design has
  several instances of the module, a list asks which. A schematic's `g w`
  does the same for its chosen port's net, or a cell's output net.
- **Show the drivers and loads of the signal at the cursor**, and `gD` on
  a signal in a wave tab, follow the signal through the elaborated
  design. yosys reads the design's sources (through slang, where the
  yosys there has `read_slang`; else its own reader), elaborates and
  flattens it, and the list has, for each instance of the signal's
  module:
  - its own module's lines that drive it (`q <=`, `q =`, `assign q`, a
    part of it, an instance's output wired to it);
  - what drives it from elsewhere in the design, through ports however
    deep (`drives  top.u_cnt  counter.sv:2: always_ff …`);
  - the names its bits have in other instances (`wired   top.u_cnt.q`,
    `wired   top.odd n[0]` for a part of it);
  - its module's lines that read it, then what reads it elsewhere, the
    design's own outputs among them.

  It comes in a moment, once yosys has run (on the design's machine, for
  another machine's). Enter goes to the line. Where yosys is not
  installed, cannot read the design, or the signal is not in what it
  made (an instance never made, optimised away), the list has the
  module's own lines, and says why. `blit.opt.hdl.drivers = "text"` asks
  for the module's own lines alone, at once. A type's name (`state_t`)
  or an enum's value (`IDLE`) is said to be one, not taken for a signal.
- After each line on show of a module's source, the values at the wave
  cursor of the signals the line names, muted (`odd = 1, n = 1`), for
  the instance the row chosen in the waves is of (else the module's first
  in the dump). They follow the cursor. `blit.opt.wave.source_values =
  false` leaves them out.

**Show the block diagram** (`\hvf`) draws the module the cursor is in
(else the design's top) one level deep: a box per instance, and the
module's own ports as one box. Ports that share a prefix (`s_axis_*`,
`m_axi_*`, `rx_*`) are a bundle, and so is an interface's port. A bundle
between two instances is one thick edge, labelled with its protocol
(AXI-Stream, AXI, AXI-Lite, APB, Wishbone, valid/ready, req/ack, or the
interface's name, from the ports' last words) and its width, pointing
the way most of its bits go. Each box's border is its clock's colour,
named under the diagram. Clocks and resets (`clk`, `aclk`, `*_clk`,
`rst_n`, `aresetn`, ...) aren't drawn as edges. The lists below the
diagram link each instance and each connection to its place in the
source, and an instance whose module has instances of its own has a link
a level down. It is read from the sources, not elaborated, so a width
written with a parameter (`[W-1:0]`) counts as `?`.

**Show the clock domains and their crossings** (`\hvK`) has yosys
elaborate and flatten the design (as for the drivers and loads above),
then sorts every flip-flop by its clock. A flip-flop fed, through logic,
from one on another clock is a crossing, and each crossing is listed
with the synchronizer recognized there:

- flip-flops in a row in the receiving domain, the first fed straight
  from the other domain and feeding only the next (one bit);
- the same for a bus whose name says it is Gray-coded (`gray`, `gry`);
- a bus taken in under an enable that comes through such a synchronizer
  (a handshake, or a mux that holds the data).

Anything else is flagged with a ✗: no synchronizer, logic between the
domains before the first flip-flop (it can catch a glitch), or a bus
through two-flop synchronizers that isn't Gray-coded. Each crossing
links to the receiving register's place. The asynchronous resets follow:
the domains each one resets, and whether its release goes through a
reset synchronizer there (flip-flops it resets that are fed a constant,
whose output resets the rest). The shapes are recognized, not proved,
and run from source before synthesis, so Vivado's `report_cdc` (see
*Vivado's reports*) is still the word after it.

**Show the state machines** runs yosys's `fsm_detect` and `fsm_extract`
on the same sources and draws each state machine it finds as a state
diagram (a list to choose from when there are several). States are
named by the enum the state signal is. The input that sends every state
to the reset state is drawn as where it starts. Each transition is
labelled with its condition on the inputs, a comparison yosys made shown
as written in the source (`n == 3'd7`), and a state staying where it is
isn't drawn. `j` and `k` choose a state, and Enter or `gd` goes to its
`case` item in the source. With a wave tab open whose dump has the state
signal, the state the machine is in at the wave cursor is the one lit,
following the cursor (for the instance the row chosen there is of, else
the first). `g w` adds the state signal to the waves and chooses it.

### Block designs

A Vivado block design (`.bd`, the JSON Vivado has written since 2017)
opens in the Markdown preview as a picture and tables. **Show the block
design…** (`\hvu`) opens the one in front, else the project's (a list to
choose from when there are several). The picture is a flowchart: each
block with its IP (`axi_gpio_0 · axi_gpio`; a hierarchy said so), the
design's own ports in round boxes, its interface connections (AXI, GPIO,
DDR) as thick arrows and its single nets to three pins or fewer as thin
ones, labelled with the pin. Under it: the blocks with their IP and
version, the address map (each master's address space, what is in it,
its offset and range, by offset) and the nets to more pins (clocks and
resets), each with its driver and where it goes. An XML block design
(Vivado before 2017) is said to be one, to open in Vivado and save again.
(The test design is written by hand in Vivado 2026.2's layout, not saved
by Vivado.)

## Waves

A simulation's dump (`.vcd`) opens in a tab of its own, as its waves, not
its text: from Go to file, the file tree, a link or the command line. Its
signals are listed down the left with their values at the cursor beside
them; their waves run to the right under a ruler of times. The row at the
bottom says the file, the stretch of time it covers, how many signals it
has and how large it is, how much of it is read while it is being read,
and how much time the view spans.

The dump is read on a thread of its own (as fast as the disk gives it,
about 600 MB a second), and what has arrived shows while the rest comes.
A VCD of 1 GB or more on this machine is read in parts at once: once its
signals are read, the rest is cut at lines that start a time (`#`), every
64 MB or so, the parts read on as many threads as there are cores (less
one), and each put in place after the one before it, so the waves still
grow from the start of the run as it reads (the bottom row says
"Reading 40%, in 18 parts"). It is the same dump as read in one: values
either side of a cut, `$dumpoff` stretches across one, and notes on the
lines they were on. It takes more memory while it reads (about a part a
thread more).

Questa's `.wlf` opens too, made a VCD first by Questa's own `wlf2vcd`
where the file is (on this machine, or on the machine it is on, through
the agent): Questa must be on the `PATH` there, and the bottom row says
so if it is not. Vivado's `.wdb` is a format nothing outside Vivado
reads; opened, its tab says so and what to do instead (have xsim write a
VCD: `open_vcd waves.vcd; log_vcd /*`, as blit's own xsim runs do).
Opened for the first time, the list is each scope's signals (up to 64)
under the scope's name, a signal seen under another name (an alias, as
`tb.clk` and `tb.u_cnt.clk`) once; a dump of one scope has no headings.

| | |
|---|---|
| Pan a tenth / a screen | `h` `l` (or Left / Right) / `H` `L` (or Shift+Left / Shift+Right); the wheel sideways, or Shift+wheel |
| Zoom in / out about the cursor | `=` (or `+`) / `-`; Cmd+wheel and a pinch about the mouse |
| The whole run | `0` |
| The next / previous row | `j` `k` (or Down / Up); the wheel scrolls the rows |
| Move the row down / up | `J` / `K` |
| The next / previous change of the row | `n` / `N` (a bus's next value; a bit of one opened, where that bit changes) |
| The next / previous time the row has the value at the cursor | `*` / `#` (Shift+8 and Shift+3 too) |
| The next / previous time where an expression becomes true | `f` / `F`, then the expression; `;` / `,` look for it again |
| Add a signal | `/`: every signal of the dump by its path, found as Go to file finds; Enter adds it after the row chosen (one listed already is chosen) |
| A marker at the cursor / the cursor to a marker | `m` and a letter / `'` and the letter |
| Choose a stretch of time | `v` from the cursor, then move it (`n`, `N`, `'`, a click); Esc lets go |
| Zoom to it | `z` (with no stretch chosen: from the cursor to the last marker set) |
| The row's next radix | `r` |
| The row as a plot, or as its values | `a` (a real, or a bus of 64 bits or fewer) |
| Colour the row (or the rows chosen) | `c`, then the colour |
| Open a bus into its bits, shut it; shut or open a group | Enter |
| Choose rows / group them | `V`, then `j` `k`; `g` `G` makes a group of their signals (or of the row) |
| Remove the row / undo a change to the rows | `d` `d` / `u` |
| Copy the signal's path / its value at the cursor | `y` `y` / `y` `v` |
| The signal's declaration / its drivers and loads through the design | `g` `d` / `g` `D` (the path map, under Schematics) |
| The cursor | a click on the waves (which chooses its row too); drag to move it |
| Zoom to a stretch | drag along the ruler |

Each of these is a command whose name begins "Waves:", so Command search
(Cmd+Shift+P) finds them, with their keys; three are commands only:
**Waves: name the row's values…** (`IDLE START DATA STOP` from 0 on, or
`0=IDLE 4=DATA`, values in decimal, `0x` hex or `0b` binary), **Waves: the
row in fixed point…** (`Q8.8` signed, `UQ4.12` unsigned, the two numbers
adding up to the signal's width) and **Waves: rename the group…**.

**Values.** One bit is `0`, `1`, `x` or `z`. A bus starts in hex (an
integer signed, one bit binary), and `r` goes round hex, unsigned, signed,
binary, octal, ASCII, the names given to its values, fixed point (once its
Qm.n is given) and IEEE float (for 16, 32 and 64 bits), leaving out those
it has not got. A digit wholly x or z is `x` or `z`, one partly so `X` or
`Z`; in a radix with no digits of its own, a value with any x is `x`
(all z: `z`). A value with no name given is written in hex. Reals and
strings are written as the dump has them.

**Plots.** `a` draws a real, or a bus of 64 bits or fewer, as a plot
four rows tall instead of its values: each change a step, and where a
pixel holds many changes, a band from the lowest of them to the highest
(found in a pyramid of blocks of 16 changes, 16 of those and so on,
built once for the signal and carried on as a followed dump grows, so
a column over millions of changes still shows how far they went).
Its scale is the lowest and highest value the dump has so far (a dump
still being written widens it as more comes), written under its name
(`↑ 3.3`, `↓ 0.11`), with a faint line at 0 where 0 is in it. A bus is
read as its radix reads it (signed, fixed point, a float; unsigned for
the others), and a value with x or z in it is a gap. `j` and `k` step
over the plot's rows; `a` again shows its values. The view keeps it.

**Two runs compared.** "Waves: keep this run to compare" keeps the run
on show; once the dump is read again (the design run again), each row
whose signal differs anywhere from the kept run's is marked `≠` before
its name, in warning ink. `]c` moves the cursor to where the next
stretch of difference starts, on any row on the list (the nearest of
them), and chooses that row; `[c` to where the last one before the
cursor starts. "Waves: compare with another wave tab…" compares the
run on show with another tab's instead (a run of another design, or one
read on another machine). Signals are matched by their paths; a row
whose signal the kept run has not got is not marked. Values are compared
as the row writes them, so a row in hex differs where its hex digits do,
x and z included. Where both runs have marker `a`, the kept run is
lined up with this one at it (two traces that start at different times,
lined up at the same event). "Waves: stop comparing" lets the kept run go.

**A value again.** `*` moves the cursor to the next time the row has
the value it has at the cursor, as Vim's `*` finds the word under the
cursor: to the start of the next run of it, after the run the cursor is
in, never a step inside one; `#` to the start of the last run of it
before the one the cursor is in. The view moves to keep the cursor in
sight, and pressed again each goes on to the next. Values are their bits,
whatever the radix shows: x matches x alone and z z alone, and a value
partly x (`1x0z`) only the same bits x; a bit of a bus opened is that bit
alone; a real is its 64 bits (a NaN matches the same NaN), a string its
text. With none, the cursor stays and blit says so ("No later time with
3f", the value as the row shows it). A group's heading and an event have
no value to look for; nor has a row before its first change. They look
through the row's changes from the cursor: two million in about a
millisecond.

**Looking for a value.** `f` asks for an expression of the dump's
signals and moves the cursor to the next time it becomes true (from
false), `F` to the last time before the cursor that it did; `;` and `,`
look for the same again, later and earlier. It is written as Verilog
writes one: `state == BITS`, `data > 'h10 && valid`, `count[3:0] != 0`,
`(a | b) & !rst`, with numbers in decimal, `'h1f`, `8'b1010_0101` or
`0x1f`, and `== != < <= > >= && || ! & | ^ ~ + - * / % << >>`, `?:` and
bit selects. A name is a signal's path in the dump (`tb.u_rx.state`), or
its path from the scope of the row chosen (or a scope around that), or
else the end of a signal's path (`state`; one on the rows first). A name
that is no signal is one of the names given to a signal's values (`BITS`,
`S_IDLE`). Values are unsigned, a signal's lowest 64 bits; one with x or
z in those bits makes what uses it unknown, which is not true (`a || 1`
is true all the same). Not found, the cursor stays and blit says so; it
looks through four million changes at most.

**Names from the design.** Where the design's sources are known (the
project's file list, else the files beside the file in front, as for the
path map under Schematics), a signal of an enum type (`state_t state;`, a
package's `pkg::state_t` too) has its values written as the enum's names
from the start, its row in that radix: `IDLE`, `START`, with the values
SystemVerilog gives them (`RUN = 2'd2` and those after it). A state
machine written with localparams in place of an enum has its state signal
(a `case (state)` whose items are localparams) named by them, and a signal
given its value whole (`state <= next_state;`) too. Names given by hand
(below) win over these, and these are not kept with the view: they come
from the source each time the dump is opened.

**Colours.** `c` gives the row (or the rows chosen with `V`) a colour,
picked from a list of the theme's own by their names there, each with a
swatch of it before its name: `error`, `warning`, `hint`, `accent` and
`keyword` (the colour of keywords in code), or `none`, which takes it
away. Its name and its waves are drawn
in it (x and z keep theirs), in the theme of the moment, light or dark.
A group's heading gives the group the colour, and its signals with none
of their own are drawn in it; a bit of a bus opened gives the bus its
colour. `u` undoes it, as other changes to the rows.

**The waves.** A bit is a line high or low; z a dashed line through the
middle (in the theme's information colour); x a band filled in the
warning colour. A bus is a run of hexagons, each value written once in
its own, in the middle, when it has room; one wider than 512 points has
it again every 512 points from its start, where it stays as the view
pans. An event is a tick. Where two or more changes fall in
one pixel, the row is a hatched band across its height (a fast clock seen
from far off): the view is asked about once per pixel column, so drawing
costs the same however many changes are under it. The **cursor** is a line
in the accent colour, with its time at the top left; **markers** are
lines in the hints' colour, named on the ruler's second row with how far
each is from the cursor; a stretch being chosen is washed in the
selection colour, and its length shown under the cursor's time.

The waves are drawn in tiles of 1024 pixels across and 16 rows down, on
two to four threads of their own: a tile drawn at another zoom stands in,
stretched, until its sharp one comes, and panning moves tiles (the ones
either side are drawn ahead). Tiles not drawn lately are let go past 128
MB. The cursor and markers are drawn as lines over the tiles, so moving
them draws no tile again. Nothing is drawn while nothing changes.

**The view is kept** in `waves/` of [the folder blit keeps for the project](#where-blit-keeps-things)
worked in (or, for a dump outside it, of the dump's own folder), as
`DUMP.json` (data, not Lua): the rows by their paths, groups, radixes,
fixed points, colours, the names given to values, markers, the cursor
and the stretch on show. It is written once the view has been changed by hand,
and it comes back when the dump is opened again; a row whose signal the
dump no longer has is left out, and the bottom row says how many were.

**ILA captures.** A capture from Vivado's hardware manager, written by
`write_hw_ila_data` as VCD (`-vcd_file`) or as CSV (`-csv_file`), opens
here too: a `.csv` whose first line is the ILA's (`Sample in
Buffer,...`) is a capture, here or on another machine, and any other
opens as text. Its times are the
numbers of its samples in the ILA's buffer, from 0, written with no unit
on the ruler, at the cursor and on the bottom row. The cursor starts at
the trigger. Each trigger is a line in the errors' colour, named `T` on
the ruler's second row with how far it is from the cursor; in a capture
of several windows each window after the first starts at a dim line
(`w2`, `w3`, where there is room for the name), and the bottom row says
how many windows there are. The VCD form's own `_TRIGGER`, `_WINDOW` and
`_GAP` are not listed (`/` adds them). The CSV form's probes start in the
radix its second line gives each (the probe's `DISPLAY_RADIX` in
Vivado: hex, binary, octal, unsigned, signed or ASCII). The CSV written
with `-legacy_csv_file` has no such line, and its values cannot be read
for sure without it: it is not shown, and the tab says so. A line of a
CSV that is wrong stops the reading there, keeping the samples before
it, and the tab says which line and why. Two of Vivado's ways of
writing a probe keep only part of it, and the CSV is read for what they
keep (the VCD form has every value, and no radixes or names). **ASCII**
writes the probe's lowest byte as a character, and nothing for one
that is not printable: the probe is read as that byte (one wider as its
lowest eight bits, `pair[7:0]`), starts in ASCII, and where its byte
was not printable it is `x`. A probe given **names for its values**
(`add_hw_probe_enum`, shown while its `DISPLAY_AS_ENUM` is on) has
those values written as their names and the others in its radix, and
the file does not say which value a name stands for: its row shows
them as written (`IDLE`, `SHIFT`, `7`), as a string's are, with no
other radix (they are not names given to values, which go with a
value). A CSV capture shows once it is read to its end, as a probe is
known to have names only once one comes. Lattice Reveal's captures are VCD and
open as any VCD does (not checked with one: their times are in the unit
their VCD gives).

**Protocol decoders.** "Waves: decode a protocol…" reads signals as the
transactions they carry and adds a row of them at the end of the list,
in a scope `decoded` (`decoded.uart:tx`): a box for each byte, beat or
transfer, labelled, and a line along the middle while the bus is idle.
It asks which protocol (UART, SPI, I2C, AXI4-Stream, AXI4 or
AXI4-Lite), then offers a line to change, its signals guessed from the
dump's names (the row chosen's scope first; the row chosen itself for
UART's line, if it is one bit). The line is the protocol, then
`key=value` words, a signal by its path in the dump or by the end of
one, if only one signal's path ends so (`tb.bus[3]` is one bit of a
bus):

| Protocol | The line, and what each row shows |
|---|---|
| UART | `uart rx=tb.tx baud=115200` (and `bits=8 parity=none\|even\|odd stop=1 invert=1`; a capture that counts samples needs `rate=`, samples a second): each byte in hex, its character if printable, `parity!` and `frame!` where they are wrong |
| SPI | `spi sclk=tb.sck mosi=tb.mosi miso=tb.miso cs=tb.cs_n mode=0` (`bits=8 order=msb\|lsb cs_active=0`; `cs` may be left out): a row for MOSI and one for MISO, each word in hex, a word cut short by the chip select let go dropped |
| I2C | `i2c scl=tb.scl sda=tb.sda`: `S` and `Sr` (a repeated start), the address with `R` or `W`, each data byte, `ACK` or `NACK`, `P` |
| AXI4-Stream | `axis prefix=tb.dut.m_axis_` (its `tvalid`, `tready`, `tdata`, `tlast`; or each given, `clk=`, `tvalid=`, ...): each beat's data, `last` on the last |
| AXI4, AXI4-Lite | `axi prefix=tb.dut.s_axi_` (`awaddr` to `rresp`, each found by the prefix or given): a write row (`W 0x010 0xdeadbeef`, a burst's later beats `..`, a response other than OKAY) and a read row (`R 0x020 0x12345678`, with `SLVERR` or `DECERR`), each address paired with its data in order |

Signals are sampled as a flop clocked at the edge sees them (their
values just before it), so data changed at the same time as the clock
is read as it was. A decoder whose line cannot be read, or names a
signal the dump has not got, says why and adds no row. Two transactions
the same, one after the other, are two boxes. The decoders are kept
with the view (their lines, in its `decoders`), and decode again when
the dump is opened again, read again (a rerun), or grows as it is
followed; `d` `d` on a decoder's row removes it, and the decoder with
its last row. They work on any dump: a simulation's, an ILA capture's,
and a logic analyser's (below).

**Spectrum.** "Waves: spectrum of the row" takes the FFT of the row
chosen (a real, or a bus of 64 bits or fewer, read as its radix reads
it) over the stretch chosen with `v`, else the stretch on show: sampled
evenly at a power of two of points (up to 65,536, as many as twice its
changes), less its mean, under a Hann window. It opens in a table tab of
its own, frequency (Hz; for a capture that counts samples, cycles a
sample) against level in dB, with a plot of the two drawn under it, and
blit says the peak ("Spectrum of tb.adc: peak 2500 Hz at -0.1 dB").
A sine of amplitude 1 is 0 dB. A board's numbers plotted from a serial
port or RTT ("Plots of its numbers" under [The serial
monitor](#the-serial-monitor)), and the live watch plotted as a scope,
are dumps in a wave tab too, so their spectrum is taken the same way.

Where the row's changes are samples, evenly spaced (an ADC's readings
logged by a test bench, a DSP core's output, a capture from the board
over RTT with its own timestamps), blit also gives the figures an ADC is
tested by (IEEE 1241): SNR, THD, SINAD, SFDR and ENOB, said after the
peak ("SNR 74.0 dB, THD -91.2 dB, SINAD 73.9 dB, SFDR 97.1 dB, ENOB
12.00 bits (a tone of 997 Hz, 8192 samples at 48000 Hz)"). These come
from the samples themselves, not from the evenly sampled copy the plot
is drawn from: the last power of two of them (up to 65,536), less their
mean, under a 7-term Blackman-Harris window, so a tone that isn't a
whole number of cycles doesn't leak into the noise. The strongest bin
and 8 bins each side are the tone, the 2nd to 6th harmonics (folded
about half the sample rate) are the distortion, and the rest, but for
the bins next to 0, is noise. A dump has no change where a value came
again, so a gap that is a whole number of the shortest gap holds the
value that many samples. Where the gaps aren't (a serial plot's, timed
by the host as each line came), blit leaves the figures out, since
jitter in the times would read as noise.

**Logic analysers' captures.** sigrok's session files (`.sr`, as
PulseView and `sigrok-cli -o` save them) and Saleae Logic's CSV exports
(Logic 2's `Time [s],Channel 0,...` and Logic 1's `Time[s], Channel 0`)
open as waves, here or on another machine: each channel a row under
`capture`, times from the first sample in picoseconds (a sigrok
capture's sample at its samplerate, rounded to the picosecond; a Saleae
export's times in seconds), an analog channel (sigrok's, or a Saleae
column with values other than 0 and 1) a real, which `a` draws as a
plot. The decoders above read them as they read a simulation's.

**Times in a terminal.** While a wave tab is open, **Cmd+click** on a
time in a terminal tab (a simulation's output, say) sets that tab's
cursor there, and brings the tab to the front of its split if it is
behind another. A time is one as testbenches and simulators print it: a
number with its unit (`93.00 ns`, `0.124us`, `$finish at 132ns`), with
its unit in brackets as Icarus's `$finish` has it (`131500 (1ps)`), or a
bare number after an `@` (`@ 50000`, `$display("@ %0t", $time)`), in
brackets (`[62500]`), after `Time:` or `time=`, or first on its line
(`%t` padded); a bare number is in the dump's own unit (as `%t` prints
it, in the simulation's precision), one with a unit is converted. An ILA
capture counts samples, so there a bare number is a sample and a time
with a unit is not a target. A time outside the dump is said, and the
cursor stays. A `path:line` is a path first, and with no wave tab open
a time is not a target.

A dump on **another machine** is read there, by blit's agent, as blit
reads one here (a large VCD in parts at once, an FST with libfst, under
`blit.opt.timeline.max_mb`), and kept open there while its tab is open.
Its scopes and signals come first, and the tab opens with them; then only
the signals' changes cross, a third to a fifth of a VCD's size, and the
rows on show first: as you scroll, the rows that come on show are
fetched next (a row not here yet says `…` for its value, and its trace is
drawn once it comes). Once it is read there, the rest of its rows are
fetched in order, up to `blit.opt.wave.remote_fetch_mb` (512 MB) in all;
past that a row's changes cross only once it is on show, so a dump of
gigabytes opens in about the time its definitions take to read. One still
being written there is followed as it grows, as one here is: its rows
here are brought up to how far it is written, the rows on show first.
(From an agent before blit's level 12 the dump's lanes are fetched whole
with their progress on the bottom row, where a click stops it, up to
`blit.opt.wave.remote_fetch_mb`, and larger ones are not shown; from one
too old to read dumps, the dump itself is fetched, under the same limit.) A `.csv` there is asked for its first bytes alone
as its tab opens: an ILA capture's then opens as its waves, fetched as
any dump there is, and any other as text.

**Run again.** A dump written again while its tab is open (the
simulation run again) is read again, and the view stays as it was: the
rows, groups, radixes and colours, the names given to values, the
markers, the cursor, and the stretch on show (or the whole run, if that was on show,
to the new run's end). The run on show stays until the new one's
signals are known; a row whose signal the new run has not got is left
out, and the bottom row says how many were. blit hears of it as it
hears of any file changed in the folder worked in (one on another
machine once a task or a debug session there ends, or blit comes back to
the front, its time stamp asked there).

**A simulation still writing its dump.** A VCD is shown as far as it has
been written, and what is added to it is read as it comes (the bottom
row says "Following it as it grows"); with the whole run on show, the
view follows its end. It is read only while its tab is on show and the
window is not hidden or covered, and only when the file has changed
(about three times a second at most, as the folder's changes are
gathered): behind another tab, it is read once it is in front again;
when nothing is written, nothing is read and nothing drawn. An FST
cannot be read until its writer has closed it (libfst finds it only
then): the tab says it is still being written, and shows it once it is
closed; a run of it again leaves the last run on show until then.

**Simulation runs.** As a task's run of Verilator, Icarus, SymbiYosys or
xsim ends (or one of kind `simulation`, see [The folder's own
tasks](#the-folders-own-tasks)), the dump it wrote opens in a wave tab
beside the run's terminal, the keyboard staying where it was, or, open
already, is read again. Which dump, best first: the one its output names
(Icarus's `VCD info: dumpfile X opened for output.`, SymbiYosys's
`counterexample trace: X` for a failed assertion, before its `cover
trace: X`); one its command names (a word ending `.vcd` or `.fst`, as
`+dumpfile=x.vcd` or `'-DDUMP="x.vcd"'`, or `$dumpfile("x.vcd")` in a
Verilog or SystemVerilog source it names); else the newest `.vcd` or
`.fst` under the folder it ran in (six folders deep, not hidden ones).
Each only if it was written during the run: a run that wrote none opens
nothing. On another machine the folder is looked through there.

**Coverage of a simulation run.** A run that wrote line coverage (a file
under its folder with "cov" in its name: Verilator's `coverage.dat`, read
through `verilator_coverage --write-info`, or an lcov `.info` made from
one) has it shown in the sources' gutters, as a test run's with coverage
is (see the Tests tab), and says how many files it covers and where it
was read from.

**Copy as WaveDrom** (Command search, in a wave tab) copies the rows on
show as WaveDrom's WaveJSON, over the view (or the stretch chosen with
`v`): a cell is a period of the first clock among them (from its first
two rises; with none, the view in 32 cells), and each value is as it is
in the middle of its cell. One-bit signals are their levels; a bus's
values are boxes with their text as the row shows it; x and z are said
as such; a value held is a dot.

**Open the last run's waves** (`gW` in Normal mode, and in a wave tab;
Command search) opens the dump the last simulation run wrote again, or,
with no run yet, the newest dump in the project; with none, it says so.

## blit's own state

**Show blit's own state** (`\ xs`) opens a tab of what blit is using and
doing: its memory in use (resident), the open tabs and how much text they
hold, terminals, pictures, PDFs, tables, waves and profiles, the memory of
Lua (init.lua and the plugins), the language servers; what is working in
the background; and the slow operations, newest first: anything on the
main thread (a key, a click, a worker's news, drawing a frame, a script)
that took longer than `diag.slow_ms` (100), with what it was and when.
**Stop a background job…** (`\ xj`) stops one of those that can be
stopped: a task or run, a debug session, a profile recording, or the
programs plugins run.

## The network

blit sends no telemetry, has no account and works offline. Nothing it
does needs the network, and it asks for nothing until something you do
needs it. Every request blit itself makes is in the network log (**Show
the network log**, `\ xN`; kept across runs in blit's cache as
`network.log`, the last megabyte), with when, what asked and where:

- the update check: blit.app's look for a newer release on GitHub
  (`blit.opt.updates.check = false` turns it off);
- grammars fetched for highlighting a language
  (see [Syntax highlighting](#syntax-highlighting));
- documentation pages and docsets, devdocs, the document library's
  downloads (only when asked for);
- chip packs and their pins, CubeMX's data, libraries and Python's
  debugpy, the validation spec (each when a feature needs it, and asked);
- plugins installed or updated with `:PlugInstall` (git clone, pull,
  fetch) and pictures from the web in Markdown;
- GitHub through `gh` (issues, pull requests, CI runs) and git's own pull,
  push and fetch from the Git tab;
- connections to other machines with ssh, and blit's agent copied there.

**Sharing a session is the one thing that listens.** Nothing in blit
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

## SystemVerilog verification

The commands for verifying a design with a simulator are under `\hu` in
the command menu (simulation / uvm) and in the command search; the
run, the regression and the log are in the Hardware menu too. What they
show is a tab of text of its own, read-only and coloured, its keys said
on its second line; Enter on a line that names a place in the sources
opens it.

**Simulation configurations.** A project says how it is simulated in
`.blit/sim.json`: one or more named configurations, each for a
simulator (`verilator`, `icarus`, `questa`, `xcelium`, `vcs`, `xsim`,
or for VHDL `ghdl` or `nvc`;
`modelsim`, `vsim`, `xrun` and `iverilog` are taken for theirs), and
which of them is active. "Edit the simulation configurations" (`\huC`)
opens it, made first with one to fill in from the project's file list;
"Choose the simulation configuration…" (`\huc`) picks the active one.

```json
{ "active": "questa",
  "submit": "bsub -I -q normal {cmd}",
  "configs": [
    { "name": "questa", "simulator": "questa", "filelists": ["rtl.f", "tb/tb.f"],
      "top": "tb_top", "defines": ["SIM"], "incdirs": ["tb/inc"],
      "plusargs": ["+UVM_VERBOSITY=UVM_LOW"], "options": ["-timescale=1ns/1ps"],
      "run_options": ["-voptargs=+acc"], "bin": "/opt/questa/bin", "waves": true },
    { "name": "lint", "simulator": "verilator", "filelists": ["rtl.f"], "top": "dut" } ] }
```

A configuration's `filelists` are read as simulators read them (see
[Verilog file lists](#language-servers): nested `-f` and `-F`,
`+incdir+`, `+define+`, `-y`, `-v`, `$VAR`), from the project's folder,
and put together with its own `files`, `defines` and `incdirs` after
theirs. While the project has a `.blit/sim.json`, the active
configuration's lists so put together are the project's file list: what
the language servers are given, and what the hierarchy, the schematic and
the path map read. Choosing another restarts the servers with its list.
`options` go to the compiler, `run_options` and `plusargs` to every run,
and `bin` is put ahead of the `PATH` (another install of the same
simulator). A configuration with a `command` of its own (`make sim
TEST={test} SEED={seed}`) runs that instead, with `{test}`, `{seed}`,
`{plusargs}`, `{top}`, `{dir}` and `{filelist}` put in.

"Run the simulation…" (`\hur`) asks for a test and a seed (both may be
left out) and compiles and runs the active configuration in the output
terminal: its list is written flat to `.blit/sim/NAME/files.f` and given
to the simulator as its `-f`, the build goes in that folder, the test is
`+UVM_TESTNAME=` and the seed is said as that simulator takes it
(`+verilator+seed+`, `-sv_seed`, `-svseed`, `+ntb_random_seed=`). Its
output is kept as the run's log (`last.log` there): as it ends, its
failed assertions are read from it, and what failed is said.

"Profile the simulation (Verilator)" (`\hu o`) builds the active Verilator
configuration again in a folder of its own (`.blit/sim/NAME-profile`) with
`--prof-cfuncs` and `--prof-exec`, runs it, and shows where its time went
on a page: gprof's samples put by `verilator_profcfunc` to the design's
modules and to the Verilog blocks they came from (each block's line a
link into its file), the functions that took the most, and, from
`verilator_gantt`, how well the threads were used and the time in each
section of the evaluation loop (the first thousand evaluations, so that
the records cost little). It needs gprof and Verilator's own
`verilator_profcfunc` and `verilator_gantt`. A configuration with a
command of its own is not profiled. (Tested with Verilator 5.032.)

**FuseSoC cores and Bender packages.** "Show the HDL cores (FuseSoC,
Bender)" (`\hu F`) lists the project's CAPI2 `.core` files and
`Bender.yml` packages (with those Bender checked out in
`.bender/git/checkouts`): each one's dependencies, whether they are in
the project, its targets with their top levels and tools, and its
filesets. "Make a simulation configuration from a core…" (`\hu j`) takes
a core's target (a Bender package's target, or none): its files, its
dependencies' first (FuseSoC's by VLNV, the version left out; a
dependency's own files are its `default` target's), with FuseSoC's
`tool_verilator ? (tb)` filesets taken as the target's tool says, and
Bender's `target: any(simulation, test)` groups as the target chosen
says. They are written as a `-f` list (`.blit/cores/NAME.f`, include
folders and defines first), and a configuration of `.blit/sim.json` that
runs it with the target's tool (Verilator where it names none) is added
and made the active one. A dependency not in the project is left out and
named; "Fetch the HDL dependencies (bender, fusesoc)" runs `bender update
&& bender checkout`, or `fusesoc library update`. (The file lists match
what FuseSoC 2.4 sets up for the same core; Bender itself was not run.)

**SPICE netlists.** "Run the SPICE netlist (ngspice)" (`\hu g`) runs
the netlist in front (`.cir`, `.sp`, `.spice`, `.net`, `.ckt`) with
`ngspice -b`, its terminal showing ngspice's own output, and its results
written as a text raw file (`SPICE_ASCIIRAWFILE=1`). A transient analysis
opens in a wave tab: its voltages and currents as real signals (shown as
plots), in scopes named `voltages` and `currents`. A page lists each
analysis: the operating point's node voltages and branch currents, an AC
sweep's gain at its first frequency, where each voltage falls 3 dB below
that, and its phase at the end, and a transient or DC sweep's least,
greatest and last value of each signal. Analyses inside a `.control`
block are not written to the raw file in batch mode: put them on dot
lines (`.tran`, `.ac`, `.dc`, `.op`). (Tested with ngspice 45.2.)

Questa and xsim write no waves unless told, so blit's run line tells
them: Questa's runs `vcd file .blit/sim/NAME/waves.vcd; vcd add -r /*`
before `run -all` (with `-voptargs=+acc`, so the optimizer keeps the
signals, unless `run_options` say a `+acc` or `-voptargs` of their own),
and xsim's is elaborated with `-debug typical` (unless `options` say a
`-debug`) and run with a Tcl script of blit's that does `open_vcd
waves.vcd; log_vcd /*`. The VCD opens in a wave tab as the run ends, as
a Verilator or Icarus task's does. A large design's every signal makes a
large VCD: `"waves": false` in the configuration leaves them out (and its
own `$dumpvars` are still found). Verilator, Icarus, Xcelium and VCS dump
what the testbench's `$dumpfile` and `$dumpvars` say. A regression's jobs
write none (they run at once in the configuration's one folder); a job
run again by itself from the regression's tab does.

GHDL and nvc are given the list's VHDL files (`.vhd`, `.vhdl`) in VHDL-2008:
GHDL imports them (`ghdl -i --std=08`) and makes the top (`ghdl -m`), then
runs it with `--fst=waves.fst`; nvc analyses and elaborates them
(`nvc --std=2008 -a ... -e TOP`) and runs it with `--format=fst --wave`.
Their FST opens in a wave tab as the run ends. (GHDL's run is tested with
GHDL 5; nvc's command line is written from its manual and has not been
run.)

**Regressions.** A regression file, JSON or YAML (the plain part of YAML:
maps and lists, by indentation or in brackets, `#` comments), says which
tests run with which seeds in which configurations:

```yaml
name: nightly
workers: 4
configs: [questa, vcs]        # none: the active configuration
seeds: [1, 2]                 # or "count: 5": that many seeds made up
timeout: 600                  # seconds a job may take
submit: "bsub -I -q normal {cmd}"
tests:
  - uart_smoke
  - name: uart_stress
    seeds: [7, 11, 13]
    plusargs: [+BURST=16]
```

"Run a regression…" (`\huR`) runs the file in front, or one picked from
the project's (a `.yaml`, `.yml` or `.json` with "regress", "nightly" or
"tests" in its name). Each test × seed × configuration is a job; each
configuration is compiled once first, then the jobs run on that many
workers at once (without `workers`, half the cores, at most 8). With `submit`
(the file's, else `.blit/sim.json`'s) each job's command is handed to
the farm: `{cmd}` the job's command, `{name}` its name, `{log}` its log;
without `{cmd}` the command goes after it. The submit command must wait
for its job (`bsub -I`, `srun`, `qsub -sync y`), since the job's log is
read as it returns. "Stop the regression" (`\huS`, or `s` in its tab)
stops what runs and leaves the rest.

The regression's tab is its dashboard: how many passed, failed and are
left, each job's state, time and first error as it ends, and the failures
grouped by cause, the largest group first. A job failed if its status was
not 0, UVM reported errors or fatals (its summary's counts, else the
lines), or a simulator's error line, `$fatal`, "TEST FAILED" or
"Assertion failed" is in its log; its cause is that first error with
UVM's place, time and component left off and hex, numbers, paths and
times masked, so the same failure in many seeds is one group. Enter on a
job opens its log at its first error; `r` runs that job again exactly
(its test, seed, plusargs and configuration) in the output terminal; `R`
runs every failed job again as a regression of its own; `f` shows the
failures only; `c` compares the run with a kept one.

Each run is kept in the project's `.blit/regress/`, its jobs' logs in a
folder named for when it started and what came of it in a `.json` beside
it. "Show a kept regression run…" (`\huk`) opens one again; compared
(`c`), two runs are matched job by job: what broke, what was fixed, what
fails in both, and the jobs only one of them has. In init.lua a
regression's end is the `User` event `RegressionDone`, with `name`,
`file` (the kept run), `passed`, `failed`, `stopped` and `seconds`:

```lua
blit.on("User", { pattern = "RegressionDone" }, function(e)
  if e.data.failed > 0 then blit.notify(e.data.name .. ": " .. e.data.failed .. " failed") end
end)
```

**Logs.** "Open a simulation log…" (`\hul`) shows a log (the file in
front, or one picked) with each line's severity in its colour: UVM's
`UVM_INFO`, `UVM_WARNING`, `UVM_ERROR` and `UVM_FATAL`, and the
simulators' own errors and warnings, UVM's id in the accent. `v` steps
through what is shown (all lines; UVM's reports and worse; warnings and
worse; errors), `c` shows one UVM component's lines, `i` one id's, `F`
all again. Enter opens the place a line names (UVM's `file(line)`,
Questa's `tb.sv(12)`, Verilator's `tb.sv:12`, Xcelium's `(./tb.sv,12)`,
VCS's `"tb.sv", 12`), found beside the log, in the project, or by name
in its file list; `t` moves the wave tab's cursor to the line's time.
`d` compares the log with another (see [Comparing files](#comparing-files)) with
their times, seeds, dates and run times masked, so that only what the
runs did differently is left.

**Assertions.** "Show the assertions" (`\hua`, or `a` in a log) lists the
assertions the last run's output (or the log or terminal in front) says
failed or passed: each with how many times it failed and passed, when it
first failed, and its place. Enter opens its source, `t` puts the waves'
cursor at its first failure. Each failure is also drawn over the wave
tabs open, a line in the errors' colour at its time named `!name` on
the ruler's second row. Under the ruler they get a row of their own,
**Assertions (N failed)**, which stays in place as the signals scroll:
a mark at each failure with its name where there is room, and in the
values column the last one to fail at or before the cursor. A click on
the row moves the cursor to the failure nearest the click and says its
name and time; `]a` and `[a` (or "Waves: next failed assertion" and
"Waves: previous failed assertion") go to the next and the previous.

**Functional coverage.** "Load functional coverage…" (`\huv`) reads a
report picked from the project's (a file with "cov" in its name):
Verilator's `coverage.dat` (its user coverage: covergroups' bins and
cover properties, from a build with `--coverage-user`), a text report
(Questa's `coverage report -details`, Xcelium's and others' alike, with
"Covergroup", "Coverpoint", "Cross" and "bin NAME HITS" lines), or an XML
one (covergroup, coverpoint, cross and bin elements with names and
hits). UCDB files themselves are not read: their text reports are. The
tab lists each covergroup's coverpoints and crosses with their share of
bins hit and their bins; ignored and illegal bins are not counted. In
the sources, each coverpoint and cross has its coverage after its line
("50% 1/2 · sub 0", the bins never hit after the dot). `x` on a cross
shows it as a matrix, each cell its hits coloured by how often it was
hit (0 in the errors' colour, a dot for a bin that is not there).

**UVM.** Read from the sources' text (the file list's), with no
elaboration: "Show the UVM class hierarchy" (`\huh`) shows the classes
under what they extend, UVM's own at the left, dimmed; "Show the UVM
factory overrides" (`\huf`) the `set_type_override`s and
`set_inst_override`s in the order the sources make them, then what is
made through the factory (`type_id::create`), with what it is made as
once overridden; "Trace uvm_config_db's sets and gets" (`\hud`) each
`get` with the `set`s of its field whose path could reach it (the set's
path a glob against where the getter is made); "Show the UVM TLM
connections" (`\hut`) each `connect()` of a `connect_phase` as a diagram
and a table in a Markdown preview.

**Constraints.** "Show the constraints of the class at the cursor"
(`\hun`) lists its `rand` and `randc` variables and its constraint
blocks, each with the variables it bounds, and simple bounds that
cannot all hold ("addr: c_lo says <= 15, c_hi says >= 32"). `p` asks
the simulator for samples: a small test that randomizes the class 20
times is built and run with the active configuration (Verilator where it
is Icarus, which has no solver), and the values it printed are shown, a
row each, with how many `randomize()` calls failed. `x` in a log says
why a `randomize()` failed, from the constraints the simulator names as
conflicting.

**Register maps.** "Open a register map…" (`\hum`) reads a SystemRDL
file (`addrmap`, `regfile`, `reg` and `field`, defined or anonymous,
`@` offsets, `+=` strides, arrays, `[msb:lsb]` or `[width]`, resets,
`sw`/`hw` access, `onwrite` and `onread`, `regwidth`, `name` and `desc`)
or an IP-XACT component (1685-2009's `spirit:` and 2014/2022's
`ipxact:`: memory maps, address blocks, register files, registers and
fields) into a table: each register's address, name, access and reset,
its fields under it. Enter opens its place in the file, `s` writes a SV
package of UVM register classes (`NAME_ral_pkg.sv`, a `uvm_reg` for
each register and a `uvm_reg_block` for the map) and `h` a C header of
offsets, shifts, masks and resets (`NAME_regs.h`), beside the map.

**Where an X comes from.** With the signal that is X chosen in a wave
tab, "Trace the X at the waves' cursor back" (`\hux`) follows it back
through the sources: the lines that assign it, an instance's output
wired to it, an input port's connection in the instance above, each
step the signal its driver reads that is X or Z at the cursor too, until
one whose driver reads none, where the X starts (a register never reset,
a signal nothing assigns, an input given X from above). Each step has
its value and its line; Enter opens it.

**Why a signal has its value.** "Why does the signal have this value at
the waves' cursor?" (`\huw`, or `w` in a wave tab) reads the sources for
the assignment that gave the chosen signal the value it has: the line,
each `if`, `else` and `case` item on the way to it with whether it held,
its right side worked out, and the values it read. A register's inputs
are read as they were just before the clock edge that set it (an
asynchronous reset's at its own edge); a combinational signal's as they
are at the cursor. Conditions are worked out with the dump's values,
the module's parameters and its enums' names. A register that kept its
value since says what its clock's last edge did ("no assignment's
conditions held (if (en) did not hold)"). Enter on a value it read asks
the same of that signal at that time, and `b` goes back. An input asks
of the signal the instance above connects to it.

**Virtual signals.** "Waves: add a signal from an expression…" (`e` in
a wave tab) adds a row made from an expression over the dump's signals,
in a scope named `virtual`: `fwd = ex_rd == id_rs1 && ex_we && ex_rd != 0`
is evaluated wherever what it reads changes; `rose = a && !prev(a) @
posedge clk` is sampled at the clock's edges as a register would, with
`prev(x)` the sample before. An X in what it reads makes it X. It is one
bit wide if it is only ever 0 or 1, else as wide as the widest signal it
reads. It is kept with the view (its names written whole) and made again
when the dump is opened again; `dd` on its row removes it. This lets a
fix be tried against the waves without simulating again.

**Valid/ready throughput.** "Show the valid/ready throughput of the
handshakes in the waves" (`\huy`) finds each `*valid` with a `*ready`
beside it (`tvalid`/`tready`, `in_valid`/`in_ready`) and counts, at
each edge of the nearest clock over the stretch chosen with `v` (else
the whole run), the cycles it transferred, stalled (valid without
ready), starved (ready without valid) and idled, with its longest stall
(Enter goes there). A scope with one handshake held back while another
starves is named as the one that limits the flow.

**A pipeline diagram.** "Show the pipeline diagram from the waves"
(`\hui`) draws an instruction a row and a cycle a column, each cell the
stage it was in: a capital where it entered the stage, lower case where
it stayed (a stall), "flushed" if it left from any stage but the last.
`.blit/pipeline.txt` (beside the dump, else in the project) names the
stages in order, `stage NAME VALID ID` a line (ID the PC or tag the
stage holds) and `clock PATH`; the first time, one guessed from the dump
is written and opened to edit. Enter moves the wave cursor to the cycle
under it, and `k` writes the run as Kanata's log (`NAME.kanata.log`
beside the dump) for Konata.

**Why an assertion failed.** "Explain the failed assertion in the waves"
(`\hue`) finds the last attempt of the assertion that failed at or
before the wave cursor and marks each value whose flip alone would make
it pass (as IBM's RuleBase did): "req was 1 at cycle 1, ack was 0 at
cycle 3". The marks are drawn on the wave tab's ruler; Enter moves the
cursor to one and `w` asks why that signal had that value. For a
formal run's counterexample it explains the property the run says
failed; otherwise it asks for one, as `file:line` or written out. It
reads `assert property (@(posedge clk) disable iff (rst) a |-> ##N b)`,
`|=>`, a plain boolean, and an immediate `if (c) assert (x)` in an
`always @(posedge clk)` (its clock the block's) or an `always @*`, with
`$past`, `$rose`, `$fell`, `$stable` and `$changed`. Sequences beyond a
single `##N` delay are not explained yet.

## How it is fast

**Text is never copied.** The file is memory mapped and the document is a
tree of pieces, each a pointer and a length into the mapped file or into an
append-only block of typed text ([src/buffer.hpp](../src/buffer.hpp)). The tree
carries byte and newline counts, so finding a line, inserting and deleting
are O(log n) on any size of file. A 1 GB file opens in 18 ms and its tree
takes 4 MB.

**A frame is one draw call.** The CPU turns the visible text into a grid of
32-bit cells ([src/grid.cpp](../src/grid.cpp)), uploads it, and draws a single
triangle. The fragment shader ([shaders/grid.frag](../shaders/grid.frag)) finds
each pixel's cell, reads the glyph slot, and blends from a glyph atlas. For
ASCII the cell value is the byte itself, so filling the grid is close to a
widening copy: about 1 µs for a full 4K window.

**The looks are paid for only where they show.** Round corners, shadows
and rounded highlights are drawn by the same two shaders, each built more
than once: a view with nothing selected and a box with nothing rounded get
the plain build, which is the shader as it was. Where a selection's
outline turns, and where a lit row starts and ends, is marked in spare bits
of the cells by the CPU, so that no pixel has to look at its neighbours. A
box that casts a shadow is written straight and only the strips of shadow
around it are blended. With the default look a scrolling frame costs 3.8%
more than with square corners and no shadows; with the look switched off
it costs what it did.

**Nothing happens unless something changed.** The loop blocks in the OS
until an event arrives. Idle is zero frames and zero CPU. Scrolling eases
toward its target and stops drawing when it gets there.

**Never more frames than the display shows.** While something is moving,
blit draws one frame per refresh of the monitor the window is on (it asks
again when the window changes monitor) and no more. Normally the window
system does the holding back; where it does not, blit waits out the rest of
the refresh itself. A frame costs well under a millisecond, so the rest of
each refresh the program is asleep.

**A key is on the screen in about 15 ms.** The window has two images to draw
into, not the usual three, so that a frame drawn after a pause (a key typed,
the cursor moved) is shown at the next refresh or the one after, not two
later: 15 against 40 ms from the frame being handed over to it being on
the screen. While the view scrolls it has three again, so that frames drawn
one after another keep the display's pace. And the wait for the display
comes before input is read, not after, so a key typed while something
moves is in the frame drawn next.

**An operation on many lines is a few edits, not one a line.** A `:%s`,
`>`, `<` or `J` over thousands of lines changes them a megabyte at a time
(lines close together in one edit), so that a whole large file is hundreds
of edits and undo records, not millions.

**Undo keeps pieces, not text.** Removed text stays where it was in memory;
undo and redo swap piece lists in and out of the tree.

**Highlighting never runs on the main thread.** A worker thread owns the
tree-sitter parser. After an edit the main thread hands it a snapshot of the
document, which is just a copy of the piece list (the text itself is never
copied, and never changes under the worker). The worker reparses, recolours
the lines on screen first, and sends back a list of style runs. Until that
arrives, a millisecond or so later, the previous colours are kept lined up
with the text. Typing and scrolling cost the same with highlighting on.

**A language server cannot slow the editor down.** Each server is a child
process, and a thread of its own does all the talking to it: starting it,
writing messages, reading and parsing the answers
([src/lsp.cpp](../src/lsp.cpp)). The main thread queues a small message per
edit (under a microsecond) and picks up results that are already parsed,
from every server at once with one lock. A server that takes a second to
answer, or never does, costs nothing; the popup just arrives later or not
at all. The servers are started after the first frame is on screen, so
launch time is the same with or without them. The document in front goes
over as the list of pieces it is made of and is turned into JSON on that
thread, so opening a large file does not copy it on the main thread either
(the other tabs' files are copied once, when they are opened). A column
counted in UTF-16, as most servers want, is counted on from the last one
worked out on the same line, so typing far along a long line does not walk
it from its start at every key. Inlay hints are put between the characters
after the grid is filled, and the servers' colours are laid over
tree-sitter's for the lines on show only, so neither costs the fill
anything.

**Popups are more cell grids.** A completion list is a small grid of cells
drawn by one more triangle, cut to the popup's box, reading its cells from
the same buffer as the text. The text view's shader is untouched by them:
squiggles ride on the "this cell needs more than a glyph" bit the cursor
already used, so a pixel of ordinary text does the same work as before.

**The tab bar and the line numbers are grids too.** Each is one more
triangle over its own strip of the window, and the text view is cut to what
is left, so again no pixel is shaded twice. The tab bar's cells are rebuilt
when a tab changes; the numbers when the top line does. The numbers' grid is
shifted by the same part of a row as the text is scrolled by, which keeps
the two level while scrolling smoothly. A file in a tab that is not in front
costs nothing per frame: its text is a memory-mapped file and a small tree,
and its highlighter is asleep.

**Git costs the editor nothing.** Every `git` runs on one background
thread, which also does the comparing: a document's text is handed over as
its list of pieces (not copied), turned into a number per line and compared
with the committed text's numbers (18 µs for a 1 MB file with twenty
changes). The editor asks one question at a time per document and draws a
frame only when an answer changes something on screen. Idle in a repository
is still zero frames.

**A split is one more text view.** Each split's text is its own grid of
cells in the same buffer, drawn by the same triangle and the same shader as
an unsplit window's, cut to the split's rectangle. Nothing is composited and
no pixel is shaded twice, so four splits draw within a few percent of the
speed of one. What a
frame makes for each split is kept apart (which lines are long, how they are
indented), and each file's colours come from its own worker, so the splits
do not get in each other's way.

**A zoomed split is a page of the same atlas.** A split with a text size
of its own ([Splits](#splits)) has a font of that size, whose glyphs are
drawn into a page of the one atlas texture below the window's: its first
row starts on a row of its own cells, so its slots, moved by that many
rows, land on it, and the shader, which takes each view's cell size and
slots per row from its uniforms, needs nothing new. The split's grid is
filled in its font; what the rest of blit lays over its text (notes after
lines, its line numbers) is made in the window's font as everywhere and
put in the split's as it is copied in, a character at a time, ASCII as it
is. While no split is zoomed there are no pages: the atlas is the window
font's alone and a frame does no more than it did before.

**Indent lines cost a third of a microsecond.** A line's indentation is read
off the cells the frame has just made (leading spaces are cells holding a
space), not from the text, and a cell that carries a line is flagged with the
"more than a glyph" bit that the cursor and squiggles already use. The
shader's path for ordinary text is unchanged.

**The widest line is found when it is wanted.** Limiting sideways scrolling
needs the width of the widest line in the file. Nothing measures it until
the view is first scrolled sideways; then a small file is measured on the
spot (30 µs for 100 KB) and a big one on a thread of its own (a 1 GB log in
90 ms) while scrolling carries on.

**The side panel is one more grid.** It is drawn like a popup, by one extra
triangle, and the text view is cut to the area beside it, so no pixel is
shaded twice. Its cells are rebuilt only when something it shows changes.
Folders are read on a thread of their own: opening one with ten thousand
entries does not hold up a frame. Closed, the panel costs one comparison a
frame.

**Ligatures stay on the grid.** A ligature font draws `->` as a blank glyph
followed by one wide glyph reaching back over it. blit cuts such a glyph into
cell-wide slices in the atlas, so a cell still shows exactly one slot and the
shader does not change. Only runs of characters the font says can join are
shaped, and each distinct run is shaped once and then served from a cache.

**Long lines stay cheap to edit.** Finding display column N of a line
means walking it from its start; on a minified file, millions of columns
long, that walk would be every frame's and every key's. The grid remembers
a place every 65,536 columns of the long lines it has drawn, and the editor
where it last counted the cursor's column (and a place at least 4 KB
before that). An edit keeps everything before it, so typing at the far end
of a 64 MB line costs what it does on a short one (4.4 ms a key before, now
under 0.3 ms).

**A screen always fits the glyph atlas.** The atlas has 8,191 slots, as
many as a cell can name: a screen of distinct wide characters (CJK) at a
usual size on a 2560-pixel display fits. A frame that runs out starts the
atlas over and is made again; that second time the atlas is held, and a
glyph that still does not fit is drawn as a box, never in a slot another
glyph had earlier in the frame.

**Italic and bold are free in the frame.** Each style has its own block of
128 atlas slots after the regular one, so an ASCII character in style `s` is
slot `byte | s << 7`. The grid already ors a colour into each run of cells;
the style rides in the same value, and the shader does not know styles exist.
The extra faces are loaded on the font thread during startup, which finishes
long before the window is up. A line under or through text is a style too:
its glyphs are the face's with the line drawn over them, in slots of their
own (a space has the line alone, so it runs on between words), looked up as
the run is filled; a cell still shows one slot, and the cell's bits and the
shader are as they were.

## Layout

```
src/buffer.*    piece tree, loading, saving
src/editor.*    cursor, selection, movement, edits, undo
src/scan.hpp    newline and ASCII scanning (portable vector code)
src/config.*    settings: their defaults, checking what init.lua sets, built-in themes
src/font.*      finding fonts, FreeType glyph atlas, italic/bold faces, ligature slices
src/shape.*     HarfBuzz shaping, for ligatures
src/json.*      JSON reader and writer
src/lsp.*       language server client: processes, messages, every open document's sync
src/applsp.cpp  squiggles, completion list, popups, references and the other places a name leads, the outline, project symbols, uses, header/source, rename, formatting, code actions, hints, colours
src/tree.*      the file tree: reading folders in the background, new, rename, trash, icons
src/apppanel.cpp  the side panel: tabs, the tree, the problems list
src/apptabs.cpp   the open files: the tab bar, switching, closing, reordering; line numbers
src/appsplit.cpp  splits: placing them, dividers, dragging tabs, groups and files between them
src/tabbar.hpp    a split's tab bar and line numbers as cells
src/vim.*         modal editing: modes, counts, operators, motions, text objects, registers, marks and jumps, the command line
src/appvim.cpp    keys on their way to Vim, what it asks of the application, the bottom line, search matches, the block selection
src/git.*         git: running it on a thread of its own, reading what it prints, comparing lines
src/appgit.cpp    the Git tab, marks beside changed lines, blame, diff tabs, files read again
src/textbox.hpp text as cells, for popups and the panel
src/grammars.*  fetching and building tree-sitter grammars
src/syntax.*    tree-sitter worker: loading grammars and queries, parsing, highlighting
src/highlight.hpp  style runs, shared between the worker and the renderer
src/match.*     Lua-pattern and regex matchers for query predicates
src/grid.*      visible text -> cell grid
src/render.*    a frame: the cells of each view and box, the uniforms and the draws
src/gpu.h       the GPU interface (C): window or offscreen image, atlas, cells, draws
src/gpu_metal.m the Metal side (Objective-C, built by Apple's clang)
src/gpu_vulkan.cpp  the Vulkan side (Linux): the window's swapchain or an offscreen image, the pipelines and their cache
src/app.*       window, input, scrolling, the frame loop
src/appfx.cpp   looks and motion: radii and shadows, what the mouse is over, fades, the cursor's glide
src/fuzzy.*     the fuzzy matcher: scores a name against the letters typed, and the closer match by words' starts; finding a word with its rarest byte
src/threads.*   work spread over several threads, for code that would rather not include <thread>
src/qos.hpp     how soon a worker thread's work is wanted, told to the scheduler
src/finder.*    the list of files under a folder (.gitignore heeded), names ranked, text searched; on its own threads
src/appfind.cpp the box that finds files and text (and everything, Search everywhere), and the path typed where file dialogs used to be
src/appstatus.cpp  the status bar: the repository, the file, the cursor, problems, the language
src/appstart.cpp   the start screen, and the files and folders opened lately
src/appsession.cpp sessions: each project folder's tabs, splits, cursors and side panel, kept and brought back
src/remote.*       another machine's files over ssh: the connection, starting blit's agent there, its calls
src/remotetable.*  a CSV too large to fetch, read as a table by the agent there (kTable), its rows fetched as they are shown
src/sample.*       one look at a machine: CPUs, memory, swap, load, the busiest processes (built into the agent too: kSample)
src/slurm.*        a batch scheduler's calls (submit, list, cancel, signal, show), Slurm's: sbatch, squeue --json, scancel, scontrol
src/appslurm.cpp   batch jobs submitted from blit, watched while they are in the queue, the Build tab's Jobs section and the status bar's word
src/appremote.cpp  files from another machine in the editor: read on a thread, the tab there at once
src/profile.*      profiles: recording with perf or xctrace (here or on another machine), reading what they record
src/appprofile.cpp the Profile tab, a profile's tab (flame graph, functions), inline performance labels
src/term.*         a terminal's screen: an xterm-compatible parser, colours, the history
src/pty.*          programs under a pseudo-terminal (built into the agent too)
src/appterm.cpp    terminal tabs: the shell (here or remote), drawing, keys, selection, scrollback; the split along the bottom
src/appcommands.cpp every command and its keys: the command search, the keys for what had none
src/dap.*          the Debug Adapter Protocol: the debugger's process (here or remote) and its messages
src/appdebug.cpp   debugging: breakpoints, the session, the Debug tab, the stopped line
src/isa.*, src/appisa.cpp  the ISA tab: a HIP file's or a program's GPU code, its kernels' resources, PC samples beside it
src/gpukit.*, src/appgpukit.cpp  the GPU's smaller tools: instructions in words, ISA comparing, occupancy, the project's ROCm and GPUs, hipify shown first, the porting lint, sweeps
src/omniprobe.*, src/appomniprobe.cpp  Omniprobe's memory analysis: accesses not coalesced, LDS bank conflicts, as problems and a report
src/coz.*, src/appcoz.cpp  causal profiles (Coz): run, read as its viewer reads them, the lines by impact
src/build.*        what a folder builds with: CMake, Meson, make, autotools, Ninja, uv and pip, and their tasks
src/appbuild.cpp   the Build tab, the Run button, the output terminal; the folder looked at on a thread
src/project.*      new projects: the kinds (C++, HIP, C, Python, Verilog, FPGA, STM32, ESP-IDF, MATLAB), their fields, the files and commands they make
src/libraries.*    where libraries are looked up: vcpkg's ports and usage notes, ROCm's packages, pkg-config, PyPI
src/fsio.*         files and small commands, here or on another machine
src/markdown.*     Markdown parsed and laid out as rows of styled cells (blocks, inline styles, tables, lists)
src/diagram.*      Mermaid diagrams as pictures: the drawing (shapes, text), the text measured and drawn from the font's outlines, shapes, arrowheads, curves
src/flowchart.cpp  flowcharts and state diagrams laid out in layers (ranks, crossings, balance, subgraphs as blocks with ports), as drawings; the same layout for other kinds (diagram_layered)
src/classdiagram.cpp  class diagrams and entity relationship diagrams: boxes of members, tables, relations' ends (triangles, diamonds, crow's feet)
src/sequence.cpp   sequence diagrams laid out: participants, lifelines, messages, activations, notes, frames, as drawings
src/pie.cpp        pie charts laid out: wedges, their shares, a legend, as drawings
src/gantt.cpp      Gantt charts (dates read and written, after/until, days left out, the axis's ticks) and timelines, as drawings
src/mindmap.cpp    mindmaps laid out as a balanced tree from the root, as drawings
src/wavedrom.cpp   WaveDrom timing diagrams: WaveJSON read (as its examples write it), its signals' waves as drawings
src/raster.*       the diagrams' rasterizer: exact-area anti-aliased fills, strokes with joins, caps and dashes
src/appmarkdown.cpp the Markdown preview's tab: drawn again as the file changes, following its cursor, links, pictures
src/appimage.cpp   pictures: read on threads of their own and put on the GPU; an image file's tab (zoom, move)
src/picture.h      image files and PDF pages read into pixels (C); src/picture_mac.m does it with macOS's ImageIO and CoreGraphics,
                   src/picture_linux.cpp with libpng, libjpeg-turbo, giflib, libwebp, librsvg loaded when first wanted, and poppler's programs run apart
src/apppdf.cpp     a PDF's tab: pages drawn on a thread of their own as they come into view, zoomed, scrolled
src/agent/         the agent: what it and blit say to one another, the program, its build for Linux (Docker), the builds
src/keymap.*    key mappings: Vim's key notation, the table of mappings, what keys typed so far add up to
src/job.*       programs run in the background for scripts, on threads of their own
src/engine.*    engines run with no terminal tab, here or on another machine: pipes or a pseudo-terminal, lines and JSON lines on the run's thread, a time limit, a cancel, `which` kept per machine
src/buildprogress.cpp  a flash's or an FPGA load's progress read from its engine's output (each engine's shapes as a table), for the Run button and the task's row
src/applua.cpp  scripts: the Lua state, mappings, commands, events, timers, plugins, boxes and messages
src/luaapi.cpp  the functions scripts call (the table `blit`, all of it C++: blit ships no Lua of its own)
src/applua.hpp  what those two share: helpers, the events, the state kept for scripts
src/appbench.cpp  in-app benchmarks, scripted input, screenshots (Debug builds)
src/instance.*     one blit takes the files: a later `blit file` hands them over through a socket (and waits, with -w)
src/appinstance.cpp the files handed over, and folders dropped on the window, opened; the blit command put on the PATH
src/loginpath.*    started from the Dock or a desktop's launcher: the environment a login shell has, kept from the last time
src/cmakeproj.*    CMake's file API: the query blit leaves in a build folder, and its answer read (targets, commands, compilers)
src/appcmake.cpp   the active CMake configuration: chosen, kept, and given to clangd, the tests, the assembly view, Run and the Target row
src/editorconfig.* .editorconfig read: its files up to the root, its sections' globs, a file's properties
src/appeditorconfig.cpp a file's .editorconfig in its tab: indentation and tabs when shown, trimming and a last newline when saved
src/vscode.*       VS Code's tasks.json and launch.json read (JSON with comments), as tasks and run configurations of another tool's
src/trust.*        folders trusted to run another tool's files, remembered
src/appdevdocs.cpp DevDocs' sets: listed and downloaded on request, then read offline (K, the search, their pages)
src/htmldoc.*      the HTML reader: a page parsed with lexbor (third_party/lexbor) and written as the Docs tab's Markdown
src/projenv.*      a project's environment: what its folder adds to a login shell there (.blit/env, direnv, mise), for its servers, debugger and kernel; .env files read
src/pathmap.*      paths printed by a build elsewhere (/build/src/...) mapped to the project's: paths.map, and a guess by their last folders
src/macapp.*       the application around blit on macOS: coming to the front (Objective-C)
res/               blit.app: Info.plist, the icon and the script that draws it (icon.py)
third_party/libfst/ libfst, which reads FST files (compiled in as C, for blit and the Linux agents), at the commit its config.h names
Formula/           the Homebrew formula (this repository is its own tap)
.github/workflows/ tests on every push (macOS), the formula built and installed when it changes, blit.app on the Releases page for a tag
shaders/        GLSL sources (grid: the text; popup: boxes over it; image: pictures), build script, compiled blobs (gen/)
bench/          benchmark tools; see BENCH.md (Debug builds)
tests/          fuzz and unit tests, and a language server that answers predictably (Debug builds)
```

## Shaders and GPU backends

blit draws through a GPU interface of its own (`src/gpu.h`): a window or
an offscreen image, the glyph atlas, the frame's cells, and a list of
draws, each the one triangle that covers the window cut to a rectangle,
through one of eight pipelines, and pictures, each a texture of its own. SDL has the window, the keyboard, the mouse
and input methods.

- **Metal** (macOS, `src/gpu_metal.m`): Objective-C, compiled by Apple's
  clang next to GCC's C++ and reached through a C interface, so the two
  compilers' C++ libraries never meet. The cells are written straight into
  memory the GPU reads (a buffer for each frame under way: two for a
  window, three offscreen), uniforms go into the commands, the atlas is
  copied to only when glyphs are added, and compiled pipelines are kept in
  `~/Library/Caches/blit` (a Metal binary archive), so only the first run
  after the shaders change compiles them. The window's layer is set up as
  SDL_GPU set it (8-bit BGRA in sRGB, three images), and frames are the
  same pixel for pixel.
- **Vulkan** (Linux, `src/gpu_vulkan.cpp`): C++ like the rest, linked to
  the Vulkan loader, the window's surface made through SDL. The same shapes
  as Metal's: a frame's cells are written where the GPU reads them (memory
  both see, cached for the CPU, which reads them back while making them),
  its uniforms go into a buffer of their own (one block per draw, picked by
  an offset), the atlas is copied to only when glyphs are added, pictures
  are images with their mipmaps, and compiled pipelines are kept in
  `~/.cache/blit` (a pipeline cache's data, under `$XDG_CACHE_HOME` if it
  is set), so only the first run after the shaders or the driver change
  compiles them. The window's images are 8-bit BGRA written as the shaders
  give them; FIFO is vsync and the other modes are the driver's IMMEDIATE
  and MAILBOX. Fewer images under way (`blit_gpu_set_images`) does not make
  the swapchain again: a frame is begun once the one before it (or the one
  before that) has reached the screen (`VK_KHR_present_wait`; without it,
  three images always). A frame not drawn after all keeps its image for the
  next, since Vulkan has no giving one back. Offscreen (the tests) is
  RGBA.

The shaders are written once in Vulkan GLSL. `shaders/build.sh` compiles
them to SPIR-V (for Vulkan) and cross-compiles that to MSL (for Metal),
and, with Xcode's Metal compiler (found in `/Applications/Xcode.app` even
when the Command Line Tools are the active developer folder), compiles the
MSL into Metal libraries (`.metallib`). A build embeds those when they are
there, as they are in `shaders/gen`, and the MSL otherwise, which blit then
compiles when it starts. The two fragment shaders are each
built more than once from the one source: the text's as it stands, with
`BLIT_FX` (round corners on what is selected) and with `BLIT_DIM` as well
(dimming); the boxes' as it stands and with `BLIT_FX` (round corners,
shadows, rounded highlights). A view or a box is drawn by the build that
does no more than it asks for, because on a shader this small every
operation a pixel does not need can be measured in the frame rate. The
picture shader is one pipeline blended over what is there and one written
straight, for a picture with nothing see-through: the GPU then leaves out
the pixels under it, which blending would have it draw. The
results are checked in and baked into the binary with `#embed`, so a
normal build needs no shader tools.

Built and tried on macOS (Apple silicon, Metal) and on Arch Linux (an AMD
GPU on Mesa's RADV, under Wayland).

## Testing

Tests and benchmarks are development tools and exist only in a Debug build.
A Release build has neither them nor the `--bench`, `--shot` and `--script`
options.

```bash
cmake -S . -B build-debug -G Ninja -DCMAKE_CXX_COMPILER=g++-16 -DCMAKE_BUILD_TYPE=Debug
cmake --build build-debug
ctest --test-dir build-debug  # random edits and undo against a model, settings,
                              # token styles, pattern matchers, highlighting kept
                              # up to date across edits against highlighting
                              # from scratch, JSON, and the language server
                              # client against a test server (its copy of the
                              # document must match after random edits, in both
                              # column encodings and both ways of sending changes)
./build-debug/blit --offscreen 1400x440 --shot out.bmp \
    --script 'key:End;text:hello;key:shift+Home' file.txt
python3 tests/drive/run.py splits build-debug/blit  # tabs and splits, by scripted mouse and keys (also run by ctest)
python3 tests/drive/run.py git build-debug/blit  # git end to end, in scratch repositories with a "server" beside them
python3 tests/drive/run.py modal build-debug/blit  # modal editing through the real key and text events
python3 tests/drive/run.py look build-debug/blit  # the looks and the motion: frames compared pixel for pixel
python3 tests/drive/run.py status build-debug/blit  # the status bar's parts and clicks, a language with no colours and getting its grammar (a curl that fails), the window's title
python3 tests/drive/run.py langs build-debug/blit  # which language a file is, a grammar's parser alias, filenames, comment and name, a server's language_id; the built-in languages' names, comments, servers and colours (where installed)
python3 tests/drive/run.py find build-debug/blit  # finding files and text, opening, saving and choosing a folder by a typed path; finding and replacing in the file and in files (one open, others not, and through tests/fake-ssh.sh)
python3 tests/drive/run.py lua build-debug/blit  # scripts: settings, mappings, commands, events, programs, pickers, plugins
python3 tests/drive/run.py start build-debug/blit  # the start screen and the list of what was opened lately (a scratch one)
python3 tests/drive/run.py session build-debug/blit  # sessions: kept on quit and when the folder changes, brought back by each way of opening a folder, with each file's chosen language
python3 tests/drive/run.py remote build-debug/blit  # another machine's files, git and language server, through tests/fake-ssh.sh (BLIT_FAKE_SLOW=SECONDS makes it a slow host; BLIT_AGENT_LEVEL=1 acts as an old agent)
python3 tests/drive/run.py slurm build-debug/blit  # batch jobs against stand-ins for sbatch, squeue, scontrol and scancel: submitted, watched while queued, done, followed, cancelled, an array, #SBATCH too late, a refusal
python3 tests/drive/run.py agent build-debug/blit  # the agent outlives the connection: what it keeps running taken back, connecting again by itself (and its limits), when the agent ends
python3 tests/drive/run.py profile build-debug/blit  # profiling tests/profile/spin.c here and through tests/fake-ssh.sh (skipped with no profiler)
python3 tests/drive/run.py term build-debug/blit  # terminals: a shell's output, size, keys, copy and paste, here and through tests/fake-ssh.sh;
                                                  # the split Ctrl+` shows and hides, and the questions about programs still running
python3 tests/drive/run.py keys build-debug/blit  # the command search, the new keys, Back and Forward through the jumps, and every command run from the search
python3 tests/drive/run.py debug build-debug/blit  # debugging tests/debug/count.c here and through tests/fake-ssh.sh (skipped with no debugger); a .py program and a pytest test under debugpy (blit's copy fetched from a wheel of the tests' own; live with uv's, where it has them)
python3 tests/drive/run.py python build-debug/blit  # the project's Python: each project and subproject's, found again when a venv comes or goes, pinned, chosen and kept, in the status bar, the console's and the language server's (stand-in Pythons)
python3 tests/drive/run.py validation build-debug/blit  # Vulkan's and Metal's validation messages as problems, the spec's statements of VUIDs
python3 tests/drive/run.py lsp build-debug/blit  # language servers against the test server: several at once, Problems across files, references, rename, formatting, code actions, hints, colours
python3 tests/drive/run.py build build-debug/blit  # the Build tab (each kind of folder, init.lua's systems, running), a fake build's problems (F8, Cmd+click) and new projects (a stand-in vcpkg)
python3 tests/drive/run.py problems build-debug/blit  # problems from init.lua's own patterns (the manual's for Questa, Xcelium and UVM) and the tasks that name them, a failed run's, and from SARIF, GCC's JSON and logs
python3 tests/drive/run.py markdown build-debug/blit  # the Markdown preview: tests/markdown/*.md against what they should draw, Mermaid, typing, Cmd+Shift+V, coloured code
python3 tests/drive/run.py notebook build-debug/blit  # a notebook's view: each kind of output, from the command line, following the cursor, clicks, Cmd+Shift+V, broken notebooks; cells run in its kernel: outputs shown and saved, errors, an interrupt, a restart, run all, on another machine (a slow one too), IPython where python3 has it, a long output taken in as it comes, NaN, the terminal's width, the status bar, the picture cache pruned, no process left
python3 tests/drive/run.py unicode build-debug/blit  # characters made of several code points: the cursor over them, their widths, accents drawn over their letter
python3 tests/drive/run.py images build-debug/blit  # pictures and PDFs (tests/images): the tabs, their pixels, zoom, pages, too large, broken, changed, over ssh, in the preview
```

On Linux the suites run the same way. They pin the cell to the 16 x 31
pixels macOS's own font has at 13 pt (`BLIT_CELL`, which CMakeLists.txt
sets for them there), so that a machine's fonts do not move their mouse
positions and rows; where blit reads no pictures (`blit --info` says
"none") the picture and PDF cases say they are skipped; profiling uses `perf` and
debugging `gdb` (14 or later) or `lldb-dap`. A case that names a command's
keys asks blit for them (`keyof:Close the tab` in a script presses the
command's key that works there and then), or says which a Mac has and
which the rest.

The tests never connect to a real host: `$BLIT_SSH` names the program used
in place of `ssh`, and `tests/fake-ssh.sh` runs what blit asks of "the
host" on this machine, in a scratch home, so the agent is copied and
started as it would be there. The 32-bit ARM and RISC-V agents are run
where they would be, in containers of those kinds Docker emulates, when
Docker has the images `src/agent/build.sh` builds them in.

A run with no window of its own (scripted, offscreen, or a benchmark)
neither reads nor writes the list of files and folders opened lately;
`$BLIT_RECENT_FILE` gives it one to use (the tests' scratch file).

`--script` replays input through the real event handlers and `--shot` saves
what the renderer drew, with no window involved.

A Debug build can check itself as it runs. Configured with
`-DBLIT_SANITIZE=ON` it is built with AddressSanitizer (memory read or
written out of bounds, or after it was freed), UndefinedBehaviorSanitizer
(overflows and the like, each of which stops it) and libstdc++'s checks
(an index past a vector's end); `blit_fuzz` and the suites run on it as on
any other build, a few times more slowly:

```bash
cmake -S . -B build-san -G Ninja -DCMAKE_CXX_COMPILER=g++-16 -DCMAKE_BUILD_TYPE=Debug -DBLIT_LTO=OFF -DBLIT_SANITIZE=ON
cmake --build build-san
(cd build-san && ctest -j3)
```

A plain Debug build is unoptimized, so its benchmark numbers mean nothing.
The benchmarks are run from a Debug build that is compiled exactly like a
release, in `build-bench/`:

```bash
cmake -S . -B build-bench -G Ninja -DCMAKE_CXX_COMPILER=g++-16 -DCMAKE_BUILD_TYPE=Debug -DBLIT_OPTIMIZE_DEBUG=ON
cmake --build build-bench
bench/run.sh my-label
```

`bench/profile.sh SCENARIO FILE` runs one of the in-app benchmarks under
macOS's `sample` and prints where the main thread's time went, function by
function.

Do not add `-g` to that build. With GCC on macOS, `-g` together with
link-time optimization makes the link run `dsymutil`, which on these programs
does not finish and takes all the memory the machine has.

## Limits

- Monospace fonts only.
- A character the italic or bold face lacks is drawn upright in the regular
  face (or a fallback font).
- Highlighting covers a language inside another only where blit looks for
  one (below): scripts inside HTML and the like are not coloured. Files over
  32 MB (`syntax.max_file_mb`) stay plain, and say so as they open:
  "Highlight this large file anyway" (`\uh`) colours one regardless. A
  large file opened far from its start is plain until its first
  parse finishes (about 13 MB of C++ a second).
- Ligatures form between ASCII characters only, and are not split apart
  where the cursor sits.
- Characters missing from the font fall back to a few system fonts. Emoji
  draw in colour, from the system's colour font (Apple Color Emoji on a
  Mac, the one fontconfig names for emoji elsewhere, such as Noto Color
  Emoji), over their two cells, in the text and in boxes alike; past
  U+1F000 the colour font is asked first, and an older pictograph (a
  heart, an aeroplane) stays text where a font has it. The text shader
  draws them, from a colour atlas of their own (the glyph atlas's last
  rows), so an emoji costs nothing more than a letter. A character is what Unicode says one is to the eye:
  a letter with its accents, an emoji with its skin tone or variation
  selector, a sequence joined by zero-width joiners, a flag, a Hangul
  syllable written in jamo, an Indic conjunct (consonants joined by a
  virama), a prepended sign with what follows it (Unicode 18.0's rules).
  The arrows, Backspace and Delete take it whole, and so do Vim's
  commands; it takes the cells Unicode's widths say (an accent none, drawn
  over its letter and lifted clear of a capital; an emoji two). An emoji
  sequence (a family joined by zero-width joiners, an emoji with a skin
  tone, a flag) draws as the one picture the colour font has of it, in its
  first emoji's two cells: shaped by CoreText on a Mac, by HarfBuzz with
  the colour font elsewhere. One the font has no single picture of (or
  one that starts with a character one cell wide, as the rainbow flag
  does) draws as its first emoji. A syllable in jamo and a
  conjunct draw part by part, each in its own cells (blit does not shape
  text beyond ligatures).
- Language servers: underlines and completions show in the split that
  has the keyboard; the other splits get hints and colours. A snippet in a
  rename's or a fix's edits is put in as plain text (a completion's has its
  tab stops). Inlay hints are not drawn on the cursor's line,
  and a click on a line with hints lands as if they were not there. A
  rename or fix that creates, renames or deletes a file does its edits and
  says what it left undone. Not available on Windows yet. Tried most with
  clangd, basedpyright, Ruff and the test server; less with
  lua-language-server, taplo, bash-language-server,
  vscode-json-language-server and verible.
- Another machine: over ssh, or `docker exec` into a running container, to
  Linux on x86-64 or ARM64 or a Mac like this one. Files up to 1 GB. The
  finder lists the whole folder again when it opens (as above), across the
  connection. A language server's own output there is not kept
  (`BLIT_LSP_LOG` is for local ones). Programs a script starts run on this
  machine unless it asks for that one (`blit.system(cmd, { host = ... })`).
  The project folder for a file opened there on its
  own is its own folder (opening the project's folder sets it).
- Debugging: with gdb the program's output reaches the Debug tab a line at
  a time where `stdbuf` (coreutils) is there, and when it flushes it where
  not.
- Pictures: on Linux PNG, JPEG, GIF and WebP only (no BMP, TIFF, HEIC or
  AVIF), with no colour profiles applied. An SVG's picture shows the file
  as saved, not as it is being typed.
- PDFs: for reading. On Linux a link's place is right on pages that are
  not turned (a turned page's links may be off). Find ignores case for A to Z only;
  choosing text does not scroll the view past its edge; the outline box
  is for the mouse and the wheel.
- Waves: a VCD dump is read whole, in one pass (about 600 MB a second on
  an M5 Pro; one of 1 GB or more in parts at once, 2.3 times as fast on 4
  cores; a `#` line inside a `$comment` can be taken for a cut, and a time
  that goes back at a cut is taken as it is, not said), and an FST file whole through libfst (about 40 million
  changes a second: Verilator's 180 MB of a million cycles in 3.3
  seconds), every variable's changes kept in memory (one or two
  bytes a change of a one-bit signal, five or six of a 32-bit bus), up to
  `blit.opt.timeline.max_mb` (2048 MB): past that, reading stops, keeps
  what it read, and says how far into the run it got. An FST file is
  read only once its simulation has closed it (until then it has no list
  of its signals); one cut short is said to be, and one damaged is said
  to be with what libfst could read of it kept.
- The wave tab: VCD, FST and ILA captures' CSV (an FST told by its name,
  `.fst`; a capture's CSV by its first line, another machine's by its
  first bytes, asked for alone; of its probes, one in ASCII is its lowest
  byte, `x` where Vivado wrote no character, and one with names for its
  values is them as written, with no radix: the CSV keeps no more); a
  dump written again is read again
  (and one still being written followed) only while it is in the project
  folder, on a Mac, or a task's run ends; one on another machine is read
  there and its rows fetched as they come on show (the rest in order up to
  `blit.opt.wave.remote_fetch_mb`, 512 MB), followed there as it grows,
  and read again whole when its time stamp changes; finding a value with
  `*` and `#`, comparing runs and copying values see only the rows that
  have come; a bus wider than 64 bits has no fixed point,
  float or names of values (hex). `*` and `#` take no count.
- Terminal: no ligatures. A screen with more than 32 text colours or 6
  background colours at once draws the rest in the nearest of those (5
  while a search's matches are lit). Its search (Cmd+F) looks at the lines
  as they were at the last key typed in the box, and gives no key to go on
  with once the box is shut; its lines as text are a copy taken once, and
  have no key of their own (keys pressed in a terminal are the program's).
- Profiling: one run at a time. Memory first touched is pages, not
  allocations (blocks reused from the heap do not show); Every allocation
  samples them, on this machine only and not for a program the system
  protects. Waiting on Linux needs `kernel.perf_event_paranoid` at 1 or
  lower. A function's label goes on the nearest line at or above the first
  of its lines with time on it that names it with a bracket after it, or
  on that first line if none does.
- Git: what is listed above and no more. No editing of a hunk before it
  is staged, and no way to answer a question git asks on a terminal (a
  password, a passphrase): set up a credential helper or an ssh agent, as
  for any program that runs git for you. The changed-line marks compare
  with the last commit, not with what is staged (a staged change keeps its
  mark, a thinner one; its offer is to unstage it). Not on Windows yet.
- Regular expressions: Vim's, without `\z(` and the `\%` items about the
  cursor, the Visual area, marks and display columns (see [Modal
  editing](#modal-editing)); a pattern that would take more steps than its
  budget (64 a byte, as `\(.*\)\1` on long lines can) stops with E363, and
  search in files says so when it found nothing. On another machine a
  look-behind that reaches into the line before is not checked. Search in files reads a line at a
  time for words, and the whole file for a phrase or a pattern; a pattern
  on another machine is asked of it by the plain text every match must
  have (two letters or more; a pattern without such text is not looked for
  there), and its lines are looked through here, so a match that runs
  across lines is not found there. Replacing in files stops at the 100,000
  lines a search keeps, and passes over a file over 8 MB. The count in the
  in-file box ("3 of 12") says "Not counted: over 64 MB" in a file over
  64 MB (8 MB with regular expressions on).
- There are at most sixteen splits. Tabs and splits are remembered for a
  folder opened to work in (its session), not for files opened on their
  own.
- Linux: the Vulkan renderer and the keys above; no momentum after a
  flick (as below). Windows has no renderer.
- Scripts: mappings are for every buffer (none of one buffer's own), and
  their right-hand side is keys or a function (no `<expr>` mappings).
  Marks stay on their line and column when the text around them changes:
  a script that marks things marks them again (on `TextChanged`). Floating
  boxes show text and never take the keyboard. There is no API for the
  language server or git yet (a script can run git with `blit.system`);
  the side panel has one (`blit.panel`, see [Panels, buttons and the
  menu](#panels-buttons-and-the-menu)). `blit.system` is not on Windows yet.
- Momentum after a touchpad flick comes from the system and is macOS only;
  elsewhere a touchpad stops when the fingers do, unless the system adds a
  glide of its own.
- The side panel: names too long for it are cut short (ending in "…");
  a folder on another machine is watched by blit's agent there (inotify on
  Linux; where the agent cannot watch, it is looked at every
  `blit.opt.remote.poll` seconds, and read again when the window gets
  focus, on Cmd+R, and when a task, debug session or notebook cell run
  there ends); hidden files other than `.git` and `.DS_Store` are always
  shown.
- MATLAB: a live script (`.mlx`) opens read only, as the script it holds
  ("Import the live script as a .m" makes one to edit); Simulink models
  (`.slx`, `.mdl`) are not understood (there is no Simulink support at
  all).
- A line longer than 4 billion columns will not display correctly.
- If another program truncates the open file, the missing part reads as
  blanks instead of crashing the editor.

## Tried against the real thing

The tests run blit against stand-ins: small programs shaped as each tool
answers (OpenOCD, gdb servers, Vivado, Questa, sbatch, MATLAB and the rest)
and simulated boards (QEMU). What is below was also tried with the real
tool or board; anything not in this table has met only its stand-in, and
may differ from it in a way the stand-in does not show.

| What | Tried with | When | What was checked |
|---|---|---|---|
| MATLAB console and runs | MATLAB R2026b on macOS | Dec 2026 | The console's session (`blit_session.m`), errors with their file and line, figures in tabs |
| MATLAB new project | MATLAB R2026b | Dec 2026 | `buildtool test` finds the template's package |
| MAT-files | Files MATLAB R2026b wrote | Dec 2026 | string, datetime, duration, categorical and table values (v7 and v7.3) |
| Measuring cycles | STM32H743 (FK743M5) over ST-LINK | Dec 2026 | blit's count against the chip's own DWT count (26005 against 25997, measured from a `for` line) |
| Flashing over OpenOCD | OpenOCD 0.12.0, STM32H743 over an ST-LINK V2 clone, macOS | Dec 2026 | A flash's progress and result, and the failure when the probe asked for is not there (the replay samples in `tests/progress` are these runs) |
| Flashing over pyOCD | pyOCD 0.46.1, the same board | Dec 2026 | Erase and program progress, and the failure for an unknown probe; an ST-LINK V2's serial number is now given to pyOCD, OpenOCD and STM32CubeProgrammer as its raw bytes, the form they match on |
| MATLAB runs, tests and profiles | MATLAB R2026b Update 1 on macOS | Dec 2026 | Syntax errors and warnings with their place, a test that fails and one that errors (the JUnit report MATLAB writes), the profiler's report (the fixtures in `tests/matlab/real`) |
| FPGA flash progress | Digilent Basys 3, openFPGALoader | Dec 2026 | A flash's progress and time |
| ESP-IDF flash progress | ESP32-S3, ESP-IDF 6.1 (`idf.py flash`) | Dec 2026 | Progress, and esptool's fast reflash of only the changed sectors |
| QEMU boards, gdb, Icarus, Verilator, Yosys | The real programs, in CI on Linux and macOS | Each change | The suites that drive them (they skip where a program is missing) |

Not yet tried with the real tool: Vivado and xsim, Questa and its WLF
files, Quartus, Slurm, J-Link, STM32CubeProgrammer, probe-rs, Black Magic
Probe, ITM and RTT on a board, Zephyr's `west`, Lauterbach, Keil and IAR,
and Windows.

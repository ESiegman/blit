# Installing blit

How to install blit on a Mac or on Linux, how it keeps itself up to date with signed releases, how to remove it, and where it keeps its files.

**The installer.** On an Apple silicon Mac or x86-64 Linux:

```bash
curl -fsSL https://github.com/ESiegman/blit/releases/latest/download/install.sh | sh
```

The installer is signed with the same key. To check it before it runs:

```bash
curl -fsSLO https://github.com/ESiegman/blit/releases/latest/download/install.sh
curl -fsSLO https://github.com/ESiegman/blit/releases/latest/download/install.sh.minisig2
minisign -V -m install.sh -P "$(tail -1 packaging/release-key.pub)"   # (the key from blit's sources)
sh install.sh
```

It fetches the latest release, checks its SHA-256 against the `.sha256`
published beside it and, where minisign 2.0 or later is installed, its
signature against the release key (key ID `0ACB72C84297816A`; without
minisign it says the signature was not checked, and `--verify` refuses
to go on), and puts it where you alone can write, so that blit can
update itself there (see Updates below):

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
installer again for a new release). On Linux `--dir` names a folder of
blit's own (`--dir ~/opt/blit`, not `--dir ~/opt`): each update replaces
it whole, so the installer refuses a folder that has other things in it,
and marks the one it fills (`share/blit/installed-by-blit`) so that
updates and `--uninstall` only ever replace or remove that folder.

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
`./build/blit --install-grammar all` (see [Syntax highlighting](code.md#syntax-highlighting)).

That build is the editor and nothing else. The tests, the benchmark tools and
the editor's own benchmark and screenshot modes are compiled only in a Debug
build; see [Testing](development.md#testing).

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

- `blit-VERSION-macos-arm64.zip`: blit.app for macOS 14 and later, with
  SDL3 and FreeType (built from their sources for macOS 14) copied inside
  it, so it runs on a Mac without them. It is signed ad hoc (not
  notarized), so macOS stops the first start of a downloaded copy:
  right-click it and choose Open, or
  `xattr -dr com.apple.quarantine /Applications/blit.app`. install.sh
  does this for you.
- `blit-VERSION-x86_64.AppImage` and `blit-VERSION-linux-x86_64.tar.gz`:
  the same files for any Linux with glibc 2.35 or later (Ubuntu 22.04,
  Debian 12, Fedora 36 and newer) and for RHEL 9 and its rebuilds (Rocky,
  Alma). They carry SDL3 and the picture readers beside the program, and
  take glibc, the Vulkan loader, fontconfig and FreeType from the system;
  the workflow starts both on Ubuntu 22.04 and 24.04, Debian 12, Fedora,
  Rocky Linux 9 and Arch before it releases them. Unpack the tarball
  anywhere and run `bin/blit` (`bin/`, `lib/` and `share/` stay together).

Both carry the grammars for syntax colours, built at the revisions blit
pins (`share/blit/parsers`, `blit.app/Contents/Resources/parsers`), so a
fresh install has colours without a C compiler; `blit --grammars` lists
them. A grammar installed with `blit --install-grammar` is used before
the one the release carries.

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
check by hand. `packaging/release-key.pub` may hold backup keys after
the first, kept offline: a release signed by any key built in is taken,
so losing one key does not strand an installed blit. Updates are fetched
over https only (`file:` too only where `BLIT_UPDATES_URL` names where to
look, as the tests do). A build without the key (`packaging/release-key.pub`
taken out) goes by the SHA-256 alone. How a release is signed: `packaging/sign.sh` (the release
workflow leaves the release a draft until it is). The release builds take their version from the tag
(`-DBLIT_VERSION`); other builds say they are `project()`'s version in
CMakeLists.txt.

**From Homebrew.** This repository is a tap of its own:

```bash
brew tap ESiegman/blit https://github.com/ESiegman/blit
brew install --HEAD ESiegman/blit/blit
```

That builds blit.app from `main` and puts `blit` on the PATH.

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
folder on macOS, and on Linux in `$XDG_RUNTIME_DIR` or else a `blit-UID`
folder of the user's own in `/tmp`: `blit-UID-HASH.sock`, readable by that
user alone, and each end checks that the other is the same user.)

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
network` gives the network log (below) as JSON; `problems`, `debug`,
`fault`, `peripherals`, `live`, `waves` and `timing` give what an agent may
read ([code.md](code.md#claude-code-and-other-agents), as `blit --mcp`
does).

## Where blit keeps things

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

## When blit crashes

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
system keeps them).

## On a Linux desktop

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
virtual machine's shared folders) and the like are looked at the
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

**Laptops with two GPUs.** blit draws with the integrated GPU, which
uses less power, unless `blit.opt.window.gpu = "discrete"` says the other
(read when blit starts); `DRI_PRIME=1` or `MESA_VK_DEVICE_SELECT` in the
environment choose it instead, as for other programs. When the GPU stops
working (a suspend, a driver's reset or update, an external GPU taken
away), blit starts it again, falling back to lavapipe if it must, and
says so on the bottom line; nothing is lost.

**Window decorations on Wayland.** GNOME's compositor draws no title bar
for other programs: SDL draws one with libdecor (`libdecor-0-0` on Debian
and Ubuntu, `libdecor` on Fedora and Arch). Without it blit opens its
window through XWayland instead, which has a title bar, and says so
(`SDL_VIDEO_DRIVER=wayland` keeps Wayland, with no title bar or borders).
`blit --doctor` says who draws the frame and whether libdecor is installed.

**`blit --doctor`** prints what blit sees of this machine and stops: the
video driver (Wayland or X11) and each display's size, scale and refresh
rate, the input method, whether it draws with the GPU or the CPU (and
which GPU, the window's pixel format and how many images are under way),
who draws the window's decorations, the
monospace font fontconfig gives, the inotify limits, the folders above,
what the login shell's PATH has that blit's lacks, whether motion is
reduced, how Save with sudo would ask, and whether the desktop portal is
running. Paste it into a bug report.

**`blit --clean`** starts blit with no init.lua, no plugins and no
project scripts (`.blit/init.lua`), as a blit of its own: the way out
when a script breaks blit as it starts. blit offers it by itself after a
start that stopped while they loaded.

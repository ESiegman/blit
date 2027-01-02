# Installing blit

How to install blit on a Mac or on Linux, how it keeps itself up to date with signed releases, how to remove it, and where it keeps its files. Running `blit` from a terminal is in [Commands and keys](commands.md#the-command-line).

## The installer

On an Apple silicon Mac, or Linux on x86-64 or ARM64:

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

The installer fetches the latest release and checks it:

- its SHA-256, against the `.sha256` published beside it;
- its signature, against the release key (key ID `0ACB72C84297816A`),
  where minisign 2.0 or later is installed. Without minisign it says the
  signature was not checked; with `--verify` it then refuses to go on.

It puts blit where you alone can write, so that blit can update itself
there (see [Updates](#updates)):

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
release over what is there. Its options (`sh -s -- OPTION`):

- `--version v1.0.0` installs that release (a preview too: `--version v1.2.0-rc.1`).
- `--dir` and `--bin` choose other folders. On Linux `--dir` names a
  folder of blit's own (`--dir ~/opt/blit`, not `--dir ~/opt`): each
  update replaces it whole, so the installer refuses a folder that holds
  other things. It marks the folder it fills
  (`share/blit/installed-by-blit`), and updates and `--uninstall` only
  ever replace or remove that folder.
- `--no-menu` leaves out the Linux menu entry.
- `--system` (as root, on Linux) installs for everyone, in `/opt/blit` and
  `/usr/local`. blit cannot update itself there: run the installer again
  for a new release.

## From the Releases page

Each version tag (`v1.0.0`) builds blit on
GitHub (`.github/workflows/release.yml`) and attaches, with their SHA-256:

- the [Linux packages](#linux-packages), made of the same files;
- `blit-VERSION-macos-arm64.zip`: blit.app for macOS 14 and later, with
  SDL3 and FreeType (built from their sources for macOS 14) copied inside
  it, so it runs on a Mac without them. It is signed ad hoc (not
  notarized), so macOS stops the first start of a downloaded copy:
  right-click it and choose Open, or
  `xattr -dr com.apple.quarantine /Applications/blit.app`. install.sh
  does this for you.
- `blit-VERSION-CPU.AppImage` and `blit-VERSION-linux-CPU.tar.gz`
  (CPU is `x86_64` or `aarch64`, which is ARM64): the same files for any Linux with glibc 2.35 or later (Ubuntu 22.04,
  Debian 12, Fedora 36 and newer) and for RHEL 9 and its rebuilds (Rocky,
  Alma). They carry SDL3 and the picture readers beside the program, and
  take glibc, the Vulkan loader, fontconfig and FreeType from the system;
  the workflow starts both on Ubuntu 22.04 and 24.04, Debian 12, Fedora,
  Rocky Linux 9 and Arch before it releases them, on both processors. Unpack the tarball
  anywhere and run `bin/blit` (`bin/`, `lib/` and `share/` stay together).

All of them carry the grammars for syntax colours, built at the revisions blit
pins (`share/blit/parsers`, `blit.app/Contents/Resources/parsers`), so a
fresh install has colours without a C compiler; `blit --grammars` lists
them. A grammar installed with `blit --install-grammar` is used before
the one the release carries.

A release can also be made by hand, `gh workflow run release.yml -f
tag=v1.0.0`, and with `-f publish=false` everything is built and kept with
the run, and nothing is released (run from a branch, it builds that
branch; `-f mac=false` as well leaves the Mac out). Each release carries `install.sh` too, which is what the
installer's address (`releases/latest/download/install.sh`) fetches.

## Linux packages

Each release has blit as a package too, for x86-64 and ARM64 (`aarch64` in
the names in place of `x86_64`). Download the one for your system, then:

| System | Install | Remove |
|---|---|---|
| Debian 12, Ubuntu 22.04 and newer | `sudo apt install ./blit-VERSION-linux-x86_64.deb` | `sudo apt remove blit` |
| Fedora 36, RHEL 9 and newer, and RHEL's rebuilds | `sudo dnf install ./blit-VERSION-linux-x86_64.rpm` | `sudo dnf remove blit` |
| Arch, Arch Linux ARM | `tar xf blit-VERSION-aur.tar.gz && cd blit-bin && makepkg -si` | `sudo pacman -R blit-bin` |
| Any, with Flatpak | `flatpak install ./blit-VERSION-linux-x86_64.flatpak` | `flatpak uninstall io.github.esiegman.blit` |

The packages bring what blit needs of the system (the Vulkan loader,
fontconfig, FreeType). blit is in `/usr/lib/blit`, with the libraries it
carries, and the `blit` command in `/usr/bin`. The packages are not in any
distribution's repositories, the AUR or Flathub
([what that takes](development.md#publishing-the-linux-packages)), so a new
version is the next release's file, installed the same way.

**Updates are the package manager's.** A blit from a package never looks for
a new release by itself and never replaces its own files. "Check for
updates" says whether there is a newer one (on either [channel](#stable-and-preview)),
"Skip this update" and "Go back to the blit before" (`blit --go-back`) leave
it to the package manager (`apt-mark hold blit`, or an older package
installed over this one), `blit --uninstall` says which
command removes it, and `blit --version` and `blit --info` name the package
(`deb package`). `blit --uninstall --purge` takes out your settings and
data, which removing the package leaves.

**The Flatpak runs in a sandbox.** It is started with
`flatpak run io.github.esiegman.blit` (or from the menu), and:

- it sees your files, the network, the GPU and USB devices, but the
  programs it runs are those of Flatpak's Sdk runtime (GCC, gdb, git,
  Python and CMake among them), not the ones installed on your system;
- in its terminal, `flatpak-spawn --host COMMAND` runs one of your
  system's (`flatpak-spawn --host bash` for a shell there);
- its settings and data are in `~/.var/app/io.github.esiegman.blit`
  (`config/blit`, `data/blit`), not in the folders
  [below](#where-blit-keeps-things).

If your compilers, debuggers or vendor tools are installed on the system,
one of the other packages, or the installer, suits better.

## From its sources


```bash
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=g++-16
cmake --build build
./build/blit path/to/file
```

Needs SDL3 and FreeType. On macOS: `brew install sdl3 freetype gcc`, and
Apple's Command Line Tools (`xcode-select --install`), whose clang builds
the Metal side. Lua 5.5, tree-sitter, HarfBuzz (ligatures), Hunspell
(spelling on Linux, with an en_US dictionary), Vulkan's headers, SQLite,
lexbor, libfst, OpenEXR and MicroTeX (math, with its font) are in
`third_party`, at pinned versions (each folder's `VERSION` says which,
where from and its checksum), and are compiled in.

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

## blit.app

The same build makes `build/app.noindex/blit.app`: its icon in the Dock,
and "Open With" in the Finder for text, source code, pictures, PDFs and
folders (blit is offered there, never made the default). `cmake --install
build --prefix /Applications` puts it in Applications (or drag it there),
where Spotlight finds it. Spotlight looks in no folder whose name ends in
`.noindex`, so a build's blit is not offered beside the one in
Applications. It is signed for this Mac only
(ad hoc). Started from the Dock, blit has launchd's bare PATH, which has
none of Homebrew's programs; it takes the environment your login shell has
instead: its PATH, and the variables it sets that blit was not given (kept
in `~/Library/Caches/blit/login-env` and asked for again in the background
each time, so only the first start waits for the shell). On Linux, a blit
started from the desktop's launcher (with no terminal) does the same, from
`~/.cache/blit/login-env`. `BLIT_LOGIN_ENV=1` asks for it however blit was
started, `=0` never.

## Updates

A blit from the Releases page looks for a newer release on GitHub when
it starts, and again each day it is left open
(`blit.opt.updates.check = false` stops that). "Check for updates" (`\ f U u`) looks
at any time. None of it holds up the start or the typing: curl, the
checksum and the swap are programs run apart.

When there is a newer release, blit fetches the file for this blit and
checks its SHA-256 and its minisign signature (the `.minisig2` beside
it), against the release key built into this blit. Then it puts it in
place. blit.app is unpacked beside the one there, and the two are
swapped; the installer's `~/.local/opt/blit` is done the same way from
the tarball; an AppImage is written beside the old one and renamed over
it. The new version starts next time, and
the one it replaced is kept ([Going back](#going-back)).

- A blit the installer put in place, an AppImage, or blit.app in an
  Applications folder is updated without asking.
  `blit.opt.updates.auto = false` asks first, at the start, with an
  Install button.
- Any other blit.app (one built here) is asked about first.
- A blit from a [package](#linux-packages) is left to its package manager,
  and does not look by itself.
- A blit installed some other way (the tarball unpacked by hand, a
  build of your own) is only told that a new release is out. A build of
  your own never looks by itself.

### Stable and preview

`blit.opt.updates.channel` says which releases a blit updates to:

- `"stable"` (as it is unless changed): full releases alone.
- `"preview"`: pre-releases (`v1.2.0-rc.1`) too, and a full release as soon
  as it is newer than the last of them.

```lua
blit.opt.updates.channel = "preview"
```

Both are signed with the same key and checked the same way
([below](#signatures)). A channel just chosen is looked at when blit next
starts, or within the hour. Back on `"stable"`, a preview stays until a stable release is newer
than it; to leave it sooner, go back.

### Skipping a version

"Skip this update" (`\ f U s`) looks for the newest release and has blit
pass over it: it is not installed, and nothing is said of it at the start.
The release after it is offered as usual. "Check for updates" says that a
version is skipped, with a button that stops skipping it. Where blit is
installed already and only waits to start, go back instead.

### Going back

Each update keeps the blit it replaced, one at a time, in
`~/.local/share/blit/previous`. "Go back to the blit before" (`\ f U b`)
swaps the two, and the older one starts next time. It needs no network.
The version you leave is skipped, so it does not come back by itself; run
the command again to return to it.

When the new blit does not open its window, do the same from a shell:

```bash
blit --go-back
```

(For an AppImage, `./blit.AppImage --go-back`.)

Your settings are not touched. What blit keeps for itself (bookmarks,
undo history, commands used) is a database that a newer blit may have
changed the shape of. blit makes a copy before it does, and the older one
goes on with that copy, so what was added in between is seen again only in
the newer blit. The kept blit is the program that ran here before, checked
when it was installed; it is not checked again.

### Signatures

The signature is what makes an update safe. The `.sha256` comes from the
same release as the file, so anyone who could publish a release could
match it; the release key's secret half is kept off GitHub. The key is
minisign 2.0's default kind, SLH-DSA (post-quantum, with a `.minisig2`
signature). blit takes minisign's older Ed25519 keys and `.minisig`
signatures too.

A blit built with the key (`packaging/release-key.pub`, built in when it
is in the sources) installs only a file signed by it, and signed as that
very file. The file's name, with its version, is in the signature's
trusted comment, so an older release's file cannot pass for a newer one.
On either channel a release without a signature is not even fetched, and one whose
signature is not good is deleted; blit says which. `blit --verify-release FILE NAME` makes the same
check by hand. `packaging/release-key.pub` may hold backup keys after
the first, kept offline: a release signed by any key built in is taken,
so losing one key does not strand an installed blit. Updates are fetched
over https only (`file:` too only where `BLIT_UPDATES_URL` names where to
look, as the tests do). A build without the key (`packaging/release-key.pub`
taken out) goes by the SHA-256 alone. A tag with a pre-release in it (`v1.2.0-rc.1`) is released as one, which
only the preview channel sees. How a release is signed: `packaging/sign.sh` (the release
workflow leaves the release a draft until it is). The release builds take their version from the tag
(`-DBLIT_VERSION`); other builds say they are `project()`'s version in
CMakeLists.txt.

## Uninstalling

`blit --uninstall` takes out what the installer put in:
blit.app or `~/.local/opt/blit`, the `blit` command (only if it is a link
to that blit), the menu entry and its icons, and the earlier blit kept to
go back to. Your settings
(`~/.config/blit`) and blit's data (`~/.local/share/blit`: grammars, local
history, plugins) stay unless `--purge` is given too, which takes them and
blit's cache out as well. Without a blit to run it, the installer does the
same: `curl -fsSL https://github.com/ESiegman/blit/releases/latest/download/install.sh | sh -s -- --uninstall`.
An AppImage is deleted as it is, and a [package](#linux-packages) is removed
by its package manager.

## Where blit keeps things

Settings are in `~/.config/blit` (`$XDG_CONFIG_HOME/blit`), data blit
installs (grammars, local history, plugins) in `~/.local/share/blit`
(`$XDG_DATA_HOME`), what can be made again in `~/.cache/blit`
(`$XDG_CACHE_HOME`; `~/Library/Caches/blit` on a Mac), and what blit makes
for a project in its state folder, `~/.local/state/blit`
(`$XDG_STATE_HOME`; `~/Library/Application Support/blit` on a Mac):
`projects/NAME-HASH/`, named for the project's folder and a hash of its
whole path, holds its kept profiles, benchmark results, kept builds, ILA
captures, GPU dumps and captures, and the files [a build on
another machine sent back](remote.md#files-a-build-sends-back). Nothing of that is written
into the project, so there is nothing to keep out of git. `state.db` beside
`projects/` has what blit keeps of files wherever they are: undo histories,
and how you left a [wave](hdl.md#waves), table or trace tab.

Older blits kept these in the project's own `.blit/` folder. Where that
folder is there already (`.blit/profiles`, `.blit/bench`, ...), blit goes on
reading and writing it, so nothing kept is lost; `blit.opt.project.state_in_repo
= true` keeps all of it there for every project, as before. A project on
another machine keeps it in its `.blit/` there. `.blit/run.json`,
`.blit/tasks.json`, `.blit/sync.toml`, `.blit/init.lua` and `.blit/env` are the project's own
settings, written by you, and stay where they are. `blit --doctor` prints
the folders and, for the folder it is started in, its state folder.

### The project's settings files

"Open a project settings file…" (`\f*`) lists every file blit reads from
the project's `.blit` folder, with what it is for, and says whether each is
present, absent or broken:

- Enter on one that is present opens it.
- One that is broken is at the top. What is wrong is said under it, and
  Enter opens it at that line, where the line is known.
- One that is absent is made first, from a template to fill in, and then
  opened. A file that is there already is never written over.

Files in the folders `.blit/translators`, `rules`, `instruments`, `triggers`
and `refactors` are listed too, where there are any. Nothing in a file is
run to list it: a Lua script is only parsed.

### Environment variables

These change where blit looks or what it uses, for one run or in a
shell's profile:

| Variable | What it does |
|---|---|
| `BLIT_STATE_DIR`, `BLIT_CACHE_DIR` | another folder for blit's state (the projects' kept files) or its cache |
| `BLIT_GRAMMAR_INSTALL_DIR` | where `--install-grammar` puts the grammars it builds (the release workflow's: beside the program) |
| `BLIT_COMMAND_DIR` | the folder "Put the blit command on the PATH" makes it in, in place of `/usr/local/bin` or `~/.local/bin` |
| `BLIT_PLUGIN_DIR` | another folder of plugins, in place of `plugins/` in blit's data folder |
| `BLIT_LOGIN_ENV=1` | the login shell's environment asked for however blit was started (see [blit.app](#blitapp)) |
| `BLIT_SUDO` | another program than sudo for saving files that are not yours (see [Saving files that are not yours](#saving-files-that-are-not-yours)) |
| `BLIT_SOFTWARE=1` | draw with the CPU, as `--software` |
| `BLIT_GPU_PREFER=discrete` | on a machine with two GPUs, the faster one (`integrated`: the one built in), as `blit.opt.window.gpu`, which it wins over |
| `BLIT_VIVADO_HOMES` | the folders AMD's tools are installed under (Vivado, `xsdb`, `hw_server`, Vitis's compilers), `:` between them, in place of the usual ones (`/tools/Xilinx`, `/opt/Xilinx` and `~/Xilinx`) |
| `BLIT_DOCSETS` | the folders of docsets, `:` between them, in place of Dash's and Zeal's |
| `BLIT_HUNSPELL_DIRS` | the folders of Hunspell's dictionaries, `:` between them, in place of the usual ones |
| `BLIT_SHARE_NAME` | the name others see you by in a shared session (`blit.opt.share.name` comes first) |
| `BLIT_LSP_LOG=FILE` | what blit and the language servers say to each other, written to FILE |
| `BLIT_PY_SPY_NATIVE=0` | py-spy's profiles without the C extensions' frames |

The other `BLIT_*` variables in the sources are the tests' (a shell, a
folder or a program that is the same on every machine); see
[Development](development.md).

## When blit crashes

`blit.opt.crash.reports = true` keeps a report of each crash of blit's
own (a bad address, an abort, an exception nobody caught, a thread out of
stack): what ended it
and what was running, written into `crashes/` in blit's cache
(`~/.cache/blit/crashes`, `~/Library/Caches/blit/crashes` on a Mac) as
it ends. The next start says so once ("blit crashed the last time it
ran (SIGSEGV)") with **Open**, which shows the report with its frames
named by atos or addr2line (and their files and lines where blit was
built with debug information), written beside it as a `.txt`, with the
last 64 commands run and chords pressed before it (oldest first, each with
how long before the crash), the last frame's time and the memory in use. It is off
unless turned on. Nothing is sent anywhere: the report stays on this
machine until you attach it to a bug report yourself. The system's own
report is made as before (macOS's `.ips` in Console, a core where the
system keeps them).

## On a Linux desktop

### Typing with an input method

Chinese, Japanese and Korean input
methods (fcitx5, IBus) work in the text and in the terminal: what is being
composed is drawn at the cursor, underlined, its chosen part as a
selection, and the input method's list of candidates is told where the
cursor is, so it opens beside it, and follows the cursor as it moves. Dead
keys and the Compose key come to blit as the letters they make. SDL picks
the input method up from the usual variables (`XMODIFIERS`,
`GTK_IM_MODULE`; on Wayland the text-input protocol); `blit --doctor` says
which are set and whether fcitx5 or IBus is running.

### Shortcuts on other keyboard layouts

A shortcut is the key in its
place: on AZERTY, QWERTZ, Dvorak or Colemak, Ctrl+Z is the key that says Z
on that keyboard, and with a Cyrillic, Greek, Hebrew or Arabic layout it
is the key where a US keyboard has Z, so Ctrl+С (the key of C) copies.
Typing is not changed: the text gets the layout's letters. blit never
takes the Super (Windows) key on Linux, so a tiling window manager
(i3, Sway, Hyprland, GNOME's) can have all of it; no keymap of its own is
needed for that.

### Many folders, and folders on the network

On Linux the tree and the
open files are watched with inotify, which has a limit on the folders one
user may watch (`fs.inotify.max_user_watches`, as low as 8192 on some
systems). When it is reached blit says so once, with the `sysctl` line
that raises it, and looks at the folders it could not watch every two
seconds instead. Folders on NFS, SMB, sshfs and other FUSE mounts, 9p (a
virtual machine's shared folders) and the like, and on a Mac those on SMB,
NFS, WebDAV and FUSE mounts, are looked at the same way, since neither
inotify nor FSEvents hears what other machines change there:

```lua
blit.opt.panel.watch_poll = "network"  -- "always": every folder looked at, never heard; "never": what the system tells alone
```

### Saving files that are not yours

Saving keeps the file's owner and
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
sudo). On a Mac it is macOS's administrator dialog. The text goes into a
copy beside the file (with its owner, mode and the rest), which then takes
the file's place, so a disk that fills up leaves the file as it was; a file
with more than one hard link is written in place. It is a save like any
other: written in the file's own encoding, and asked about first when
another program has changed the file since.

A file on another machine is saved with that machine's `sudo`: a save it
refuses for want of permission asks the same question, and "Save with sudo"
does it at once. The text goes to a file there only you can read, sudo's
password (where it asks for one) is asked in blit's box, which names the
machine, and the file is replaced as one here is. A Windows machine has no
such way.

### The system's file dialogs

With `blit.opt.files.native_dialogs =
true`, Open a file, Open a folder and Save as use the desktop's dialogs
(through the XDG desktop portal, or zenity) instead of blit's box. blit's
box completes paths as they are typed (Tab completes the folder or name,
`~/` starts at home) and is what is used when the portal is not there or
the file is on another machine. When neither the portal nor zenity can
show one, blit says why on the bottom line and asks in its own box.
SDL chooses the way (the portal, else zenity); `SDL_FILE_DIALOG_DRIVER=zenity`
(or `portal`) in the environment makes it use that one. A run with no
window (the tests' runs of a Debug build) shows none unless that variable is set.

### When the GPU cannot be used

blit draws with Vulkan. Where there is no
Vulkan driver for the GPU (a virtual machine, a remote desktop, an old
card), blit tries again with Mesa's lavapipe, which draws with the CPU,
and says so; `blit --software` (or `BLIT_SOFTWARE=1`) uses it from the
start. When lavapipe is not installed either, blit says which package has
it (`mesa-vulkan-drivers` on Debian, Ubuntu and Fedora, `vulkan-swrast` on
Arch). Drawing with the CPU is slower but everything works. RHEL 9
and its rebuilds have no such package for ARM64: there blit needs a GPU
with a Vulkan driver, or the Flatpak, which brings its own.

### Machines with two GPUs

blit draws with the GPU of its own (discrete), which is faster and on a
desktop is usually the one the monitors are plugged into, but on a machine
with a battery with the integrated GPU, which uses less power.
`blit.opt.window.gpu = "integrated"` or `"discrete"` says which (read when
blit starts), and `BLIT_GPU_PREFER` in the environment wins over it for one
run. When neither says, `DRI_PRIME=1` or `MESA_VK_DEVICE_SELECT` in the
environment choose instead, as for other programs. When the GPU stops
working (a suspend, a driver's reset or update, an external GPU taken
away), blit starts it again, falling back to lavapipe if it must, and
says so on the bottom line; nothing is lost.

### Window decorations on Wayland

GNOME's compositor draws no title bar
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
running; then the toolchains (below). Paste it into a bug report.

**Toolchains and PATH.** The end of `blit --doctor`, and the command
**Show the toolchains and PATH** (`\ xT`) in a tab, list the compilers, debuggers
and build tools that programs blit starts would run (cc, gcc, clang and
clangd, CMake, Ninja, gdb and lldb, Python and pip, Rust, Go, Node, the
Arm GNU toolchain, OpenOCD, probe-rs, Verilator, Yosys and git), each
with its version and the copies further down PATH that it hides. Under
them, the versions that should agree and do not: gcc that is really
Apple's clang, cc and c++ from different compilers, gcc and g++ (or
clang and clang++) of two versions, clangd, clang-tidy or clang-format
from another LLVM than clang, pip3 installing for another Python than
python3, cargo and rustc of two toolchains, and a build folder of the
project (one with a CMakeCache.txt) whose C and C++ compilers differ or
whose compiler is gone. Then the ones of that list this machine does not
have, each with an **Install** button where blit knows how to install it
(Enter on its line, or a click; it asks first, as
[everywhere](editing.md#programs-it-runs)); `blit --doctor` prints the
same list, and says which of them blit can install. Then PATH's own faults (an empty entry, which
searches the current folder; a relative folder; one not there; one given
twice) and every program in more than one of its folders, the first the
one that runs; and the same of `LD_LIBRARY_PATH` on Linux
(`DYLD_LIBRARY_PATH` and `DYLD_FALLBACK_LIBRARY_PATH` on macOS) against
the loader's own folders, and `LD_PRELOAD` (`DYLD_INSERT_LIBRARIES`) if
it is set.

**`blit --clean`** starts blit with no init.lua, no plugins and no
project scripts (`.blit/init.lua`), as a blit of its own: the way out
when a script breaks blit as it starts. blit offers it by itself after a
start that stopped while they loaded.

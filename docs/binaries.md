# Binaries

Programs, libraries, object files, archives, firmware images and linker maps opened as what they are: their sections, bytes, symbols, sizes, instructions and debug information, two of them compared, a library checked against an older build of it for what breaks the programs that use it, the files packed inside one, its checksums, and a list of the parts it is made of.

**Out of the box**: nothing to install to read a file, whatever it was
built for. The Instructions tab uses the objdump of the file's processor
(LLVM's reads most of them) and names it when it is missing. The ABI tab
uses [libabigail or abi-compliance-checker](#abi).

On this page: [Opening one](#opening-one) · [Overview](#overview) · [Sections](#sections) · [Hex](#hex) · [Symbols](#symbols) · [Size](#size) · [Instructions](#instructions) · [Compare](#compare) · [ABI](#abi) · [An earlier build](#an-earlier-build) · [Debug info](#debug-info) · [Contents](#contents) · [Its files in the file tree](#its-files-in-the-file-tree) · [Checksums](#checksums) · [Parts](#parts) · [What it reads](#what-it-reads)

## Opening one

**Inspect a binary…** (`\Ci`) opens the file in front, or one chosen, in
the binary inspector: one tab of the window with tabs of its own, on its
first line. Opening such a file from the tree or the file finder does the
same. A file read back from a board opens in it too.

![the binary inspector: a firmware's sections as a strip coloured by how random their bytes are](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/fwimage.png)

A click on a tab's name goes to it, as do **1** to **9**, **0** (the tenth) and **Tab**
(Shift+Tab back). A tab that has nothing to say of the file is not there: a
stripped program has no Symbols. The line under the names gives the keys
of the tab in front, and `/` filters by name wherever there is a list.
**Show a tab of the binary inspector…** (`\C,`) lists the tabs there are, to
pick one by typing part of its name.
**r** reads the file again, after a build, and stays where it was. The
page is text as any other: the cursor moves over it, Cmd+F finds in it and
a selection copies; for Vim's keys, `V` selects lines (`v` and `y` are the
inspector's).

The commands there were before for each of these views lead to its tab:

| Command | Where it goes |
|---|---|
| **Inspect a binary…** (`\Ci`) | Overview |
| **Open the file as hex** (`\fX`) | Hex, the whole file (a raw `.bin` opens in the [hex view](files.md#the-hex-view)) |
| **Show where the bytes are** | Size, of the board's firmware |
| **Compare the sizes with an earlier build…** | Size, against [an earlier build](#an-earlier-build) |
| **Compare two builds' sizes…** (`\CI`) | Compare, against one |
| **Compare the firmware image with another build…** | Compare, against one |
| **Read the flash back and compare** | Compare, with what the board holds |
| **Check the ABI against another build…** (`\CY`) | ABI, against one |
| **Check the ABI against an earlier commit…** (`\CE`) | The same, the project built first |
| **Look inside the file…** (`\CN`) | Contents |
| **Work out checksums…** (`\CK`) | Checksums |
| **List the parts (SBOM)…** (`\CW`) | Parts |

The last three take any file, not only a binary: the one in front, or, with
none open, one chosen.

## Overview

What the file is (its format, processor, size and entry), and what its
headers say: an ELF's instruction set and floats, its interpreter and
build id, a Mach-O's platform and versions, a UF2's family, an ESP32
image's chip and flash. Then, as far as the file has them:

- the **libraries it needs**, each with where it is on this machine and
  what the file says of it (weak, re-exported). A library is looked for
  where the system's loader would look: the file's own run paths, then the
  system's folders. Enter opens it.
- the **files in it**: an archive's members, a universal Mach-O's
  processors. Enter opens one in an inspector of its own.
- the **ranges** a flasher writes, sections and gaps as one, and the
  loadable **segments**, with where each is stored when that is not where
  it runs. Enter shows their bytes.

**T** opens all of it as a [table](files.md), to sort and filter.

## Sections

The strip across the page is the file's sections in a row, each as wide as
its size and coloured, a kilobyte or more a band, by how random its bytes
are: dark where they are all the same, bright where they are packed or
encrypted (on a light background, the other way round). Code lies between
the two. A section that is only room, zeroed at startup, is an outline of
grey. With the mouse on one, the line under the strip says its name,
address and size, and how random the bytes at that point are. A click on
one shows its bytes.

Under it each section has a line: its address, size, use (code, data, read
only, zeroed), flags, type, and its entropy in bits a byte, with the same
colours as a row of blocks. **s** sorts them as they are in the file, by
size, by how random they are, or by address.

| Key | What it does |
|---|---|
| Enter | the section's bytes |
| **d** | its instructions |
| **y** | its symbols |
| **c** | its [checksums](#checksums) |
| **T** | the list as a table |

## Hex

A section's bytes, 16 to a row, by the addresses they have in memory, with
the names of the symbols that start on each row. Where no section has the
bytes asked for (a header, a range a flasher writes), the segment they are
in is shown. 64 KB are shown at once.

| Key | What it does |
|---|---|
| **n**, **p** | the next 64 KB, then the next section; the ones before |
| **a** | go to an address, a symbol, or `+0x40` from the start; an address can be a sum (`0x8000 + 64`) |
| **f** | find bytes in the section (or the whole file) on show: `7f 45 ?? 46`, or text in quotes |
| **.**, **,** | the next place they are; the one before |
| **w** | the whole file, by its offsets, or the section again |
| **o**, **u** | lay a C struct over the bytes from the cursor on; take it off |
| **~** | read the bytes in the other byte order: the struct's fields, and the numbers **K** shows |
| **K** | the numbers and the time that begin at the byte, as in [the hex view](files.md#the-hex-view) |
| `\c%` | the floating-point number that begins there, [bit by bit](files.md#values-decoded) |
| **d** | the instructions at the byte |
| **e** | the byte in the [hex view](files.md#the-hex-view), to type over |

A struct is laid as in [the hex view](files.md#the-hex-view): by its name,
looked for in the open files and the project's sources, or typed out, with
the sizes of the machine that the file is for. Its fields are listed over the bytes with their offsets, types and values, and
coloured in them. **Go to an offset in the hex view…**, **Find bytes in
the hex view…**, **Lay a C struct over the bytes…**, **Take the struct off
the bytes** and **Swap the byte order the bytes are read in** do the same
here.

## Symbols

Every function and object, with its address, size, kind, binding and
section, and what it is **from**:

- a symbol that is needed, not defined: the library that gives it. A
  Mach-O says which; for an ELF, the libraries it needs are asked in turn.
- one in an archive: the member that has it, or that defines what another
  member needs.
- one in a finished program: the object or archive member the linker took
  it from, read from the linker's map beside the program (`fw.map` or
  `fw.elf.map`), and the source file its debug information names.

**v** goes from all of them to those defined, exported and needed; **s**
sorts them by size, address or name; the filter finds a name or what it
is from (`/libc`).

| Key | What it does |
|---|---|
| Enter | its source; on one that is needed, the library or member that gives it |
| **x** | its bytes |
| **d** | its instructions |
| Backspace | all of them, when only one section's are shown |
| **T** | the list as a table |

C++ and Rust names are shown demangled.

## Size

Where the bytes are, as a tree of memory region, section, object and
symbol, with a treemap beside it. A linker map beside the program, when it
is the program's own, gives the regions, the objects and what pulled each
one in; without it, the sections and symbols do. (For a Mach-O, link with
`-Wl,-map,PROGRAM.map`: its map gives the segments, the object or archive
member each symbol is from, what the linker made itself, and what
`-dead_strip` left out.) A linker map opened by
itself shows its tree here too.

| Key | What it does |
|---|---|
| Enter | opens or shuts a node, the treemap showing what is in it; on a symbol, its source |
| Backspace | the treemap one level out |
| **t** | the treemap over the whole page, away, or beside the tree |
| **s** | by name, or the biggest first |

| **b** | the bytes by region, section, source file, symbol or template, in turn |
| **c** | against [an earlier build](#an-earlier-build); again: by itself |
| **T** | the tree as a table |

**b** adds up the same bytes in other ways. Each counts every byte of the
file once, so its total is the file's size, and beside it has what the same
things take in memory:

- **by section**, with what is no section's (the headers, the symbol
  table, the room between) by its name in parentheses. A section opens to
  its source files, then their symbols.
- **by source file**: its code and variables, and the debug information it
  added. The file is told by the debug information, else by the linker's
  map beside the program, else by the symbol table.
- **by symbol**, each with how it is unwound (`.eh_frame`).
- **by template**: all that was made from one, whatever its arguments
  (`std::vector<…>`), opened to its members and each copy of them. A C++
  template, or a Rust function or type with generic arguments.

**c** chooses [an earlier build](#an-earlier-build) of it to set all of these against. Each line
then has its change, the biggest first, and says what is new and what is
gone. By section, source file, symbol or template, a symbol edited that
kept its size says `other bytes`, ahead of those that are the same (see
[Compare](#compare)).

A click on a box of the treemap opens it, and its line in the tree. For a
board's firmware, and against an earlier build, see
[Where the bytes are](embedded.md#where-the-bytes-are).

## Instructions

A function's code, or a section's, as the processor's objdump prints it,
with the source lines it is from when the file has debug information
(**l** leaves them out). An objdump that cannot read the file (an Intel
HEX, a flash read back) is given its bytes as an ELF of the same
processor. Where the file does not say whose instructions it holds, **m**
chooses the processor. [Custom instructions](hdl.md#custom-instructions)
that the open folder describes have their names, coloured.

| Key | What it does |
|---|---|
| Enter | the source line of the instruction |
| **n**, **p** | the code after what is shown, or before it |
| **a** | go to an address or a function |
| **x** | the instruction's bytes |

## Compare

**c** chooses what to compare with: [an earlier build](#an-earlier-build),
or any file blit reads, such as the Intel HEX made from an ELF. The page lists the sections, the symbols and
the libraries needed that differ, the biggest change first, with the size
before and now, then the ranges of memory whose bytes differ and those
only one of the two has. Two files with the same bytes in memory are said
to be the same, whatever they are written as.

A function or variable that kept its size but was edited is listed too,
with `other bytes` as its change. One that only moved is not, though the
addresses in it differ: what each leads to is looked up in both files, and
is the same when it is the same symbol, import, text or number. In object
files and archives, whose addresses the linker is still to write, the
references are compared instead, and the sections whose bytes differ are
listed as well. This works for programs for x86, x86-64, Arm, AArch64,
RISC-V, Xtensa and AVR; in a linked program for another processor, a
function that moved is listed when an address in it changed. So is one
whose source is as it was but that the compiler wrote with other
instructions: GCC and Clang may reach all the variables of a file from
one of them, so a variable put before them changes the functions that
use them (`-fno-section-anchors`, `-mno-global-merge`).

**Enter** on a range opens both sides' bytes there, one under the other,
the ones that differ in colour; on a section or a symbol it goes to it.
**x** shows a difference's bytes, **d** its instructions, **o** opens the
other file, and **T** gives the list as a table.

## ABI

Whether a program built against an older build of a library still runs
with this one: the functions, variables and types that came, went or
changed, and what each does to such a program. The tab is there for an ELF
shared library, object file or program (one that loads plugins, a firmware
whose functions another image calls); build both sides with `-g`, or only
names can be compared.

| Key | What it does |
|---|---|
| **c** | compare with [an earlier build](#an-earlier-build) |
| **m** | the checker |
| Enter | the source line of the change; of something removed, where the older build had it |
| **o** | its source line as it was |
| **v** | only what breaks, or all |
| **/** | filter by name |
| **T** | the list as a table, with every detail |

The changes are in three groups. **Breaks**: a function removed or given
other parameters, a field that moved, a variable or an argument of another
size, a virtual function's place, an enumerator's value. **May break**: a
struct that only grew at its end (a program that makes one itself makes it
too small), a type of the same size read otherwise. **Harmless**: what is
only new. Under a type are the functions that use it. What breaks (an
error) and what may (a warning) are put in the Problems list too, each at
its line, in place of the library's last check.

The line under the summary says whether the library's own name (its soname)
changed with it: a break under the same name is one that programs already
installed will meet.

Two checkers can do the comparing; the first that is installed does,
until **m** chooses the other:

| Checker | Programs | Installed by |
|---|---|---|
| [libabigail](https://sourceware.org/libabigail/) | `abidw`, `abidiff` | `apt install abigail-tools`, `dnf install libabigail` |
| [abi-compliance-checker](https://lvc.github.io/abi-compliance-checker/) | `abi-dumper`, `abi-compliance-checker` | `apt install abi-dumper abi-compliance-checker` |

abi-compliance-checker judges each change itself. libabigail says what
changed and blit judges it, so the two can differ on a borderline one.
Neither reads a macOS dylib, and neither takes a static library: open one
of its objects as a file of its own.

## An earlier build

Size, Compare and ABI choose the build to compare with in the same way, from
one list:

- **the builds kept** of this program, the newest first, each with its
  commit, when it was built, its branch and its size;
- **Another file…**, for any other (a path typed in the list is one too);
- **the project's commits**, branches and tags, or anything Git knows by what
  is typed (`v1.0`, `HEAD~20`), with the message and files of each beside it.

blit keeps the program each of its builds makes, with its symbols and debug
information, the linker's map beside it, and the shared libraries made with
it. It keeps one for each commit, the last one built, and the last ten built
with changes that no commit has. Most builds come before their commit: when
you commit just those changes, the build is listed as that commit's. A build
outside Git is listed by its time. What a build in a terminal made is kept
when **Show where the bytes are** shows it.

The builds of a project take 1 GB at most (`blit.opt.build.kept_mb`; 0 keeps
none). When more come, those of no commit go first, then the oldest commits'.
They are in [the folder blit keeps for the project](install.md#where-blit-keeps-things),
on this machine only; on a disk that can share a file's blocks (APFS, Btrfs,
XFS), a copy takes room only once the program is built again.

A commit that was kept is compared at once. Any other is built first, with
the command under the list:

- for a file in a CMake build folder, a build folder set up the same way
  (its `CMakeCache.txt`, with the paths changed);
- in a Meson one, `meson setup` with the same options;
- else the project's own build command.

The commit is checked out in a clone kept in blit's cache folder, which
borrows the repository's objects: your files, branches and index are not
touched, and the next commit builds only what differs. The build runs in a
terminal tab, where it can be watched or stopped. What it makes is kept, so
the same commit is not built again. If it does not build, **Change the
command** in the message asks for another command, which is remembered for the
repository.

## Debug info

What the program's debug information (DWARF) holds. **v** goes between its
five views, **/** filters each by name, **s** sorts it and **T** gives it
as a table.

- **files**: how many bytes of it each source file added, by what they are
  for (entries, lines, names, places), beside the size of its code. What
  several files use (a string kept once) is a line of its own, so the lines
  add up to all of it. Enter on a file shows what it was compiled with and
  its part of each section, **o** goes to its types, variables and
  functions alone, **l** to its lines.
- **types**: the structs, classes, unions and enums with their sizes, and
  how many files describe each again. Enter shows the members with their
  offsets and sizes, bit fields and bases, and the bytes nothing uses;
  Enter on a member goes to its type. A filter finds typedefs and basic
  types too.
- **variables**: those with a place of their own, with their address, size
  and type. Enter goes to the source, **x** to the bytes.
- **functions**: Enter shows the parameters, the variables and what was
  inlined, each with where it is: a register, a place on the stack, a
  value, or that it was optimized out, and for which addresses. **g** goes
  to the source, **d** to the instructions.
- **lines**: a file's line table as the compiler wrote it. The marks say
  where the debugger may stop (`no place to stop` where not), where a
  function's own code starts and ends, and which `path` of several on one
  line it is. Enter goes to the source line.

A stripped program's is looked for beside it: a Mac's `.dSYM`, a `.debug`
file (beside it, in `.debug/`, or the system's), one of the same build id.
The types and functions a program built with `-gsplit-dwarf` keeps in
`.dwo` files are read from those, where the compiler wrote them or beside
the program; a `.dwo` can be opened by itself too.

## Contents

The filesystems, archives, packed files, boot images and programs found
among the file's bytes, wherever they start, with a strip of where each is.
Enter opens one in place, down to its files, and those that are one
themselves in their turn: a card's image, its partition, the filesystem in
it, a `.tar.gz` in that. A file that holds no others is opened in a tab, read
only: in the inspector if it is a binary, else as any file. Nothing is
mounted or run, and no program is needed.

| Kind | What is read |
|---|---|
| Filesystems | SquashFS (gzip, xz, LZMA, zstd, LZ4 and LZO), ext2 to ext4, FAT12 to FAT32, LittleFS, SPIFFS (as ESP-IDF makes it) |
| Archives | zip, tar, cpio, `ar` |
| Packed | gzip, zlib, xz, LZMA, zstd, LZ4, bzip2 |
| Boot images | U-Boot's (a uImage, a FIT `.itb`), MCUboot's, an ESP32's; a device tree (`.dtb`) is shown as its source |
| Partition tables | GPT, MBR, ESP-IDF's; each piece has the table's name for it |
| Programs | ELF |

| Key | What it does |
|---|---|
| Enter | opens and shuts; on a file, opens it; on a link, goes to what it leads to |
| **e** | takes its files out to a folder that is asked for (one file, a folder or all of it) |
| **w** | writes it as a file: a filesystem as it is packed, one file |
| **c** | its [checksums](#checksums) |
| **x** | its bytes |
| **i** | in an inspector of its own |
| **/** | filters by name what is open |
| **T** | the list as a table |

When files of the same names are in that folder, it asks whether they stay or
are replaced. Links are listed, and not written when files are taken out, so
nothing lands outside the folder. Encrypted images, UBI, JFFS2 and YAFFS are
not opened. A file that is itself a filesystem or a disk's image opens on this
tab.

## Its files in the file tree

"Browse the files inside an image…" (`\ C Q`), or **Browse the files inside**
in a file's menu in the file tree, opens what an image holds as a folder
beside the project: of the image in front, or of one that is asked for. A
filesystem or an archive shows its files at once. A flash or a disk shows
its parts, by the partition table's names (or by kind and place,
`SquashFS@0x10000`): each as a folder of what is in it, down to the images
in that, with the part itself, as its bytes are, beside it.

The files are looked through as the project's are: Go to file and Search in
files while one of them is in front, or from the folder's menu, and
"Compare two folders…" with another image, or a folder of files that were to
go into it. Two images are compared by what their files hold, whatever each
is packed as. Everything in it is read only, and nothing is mounted or run.
An image built again while it is open is read again.

Its address, which "Open a file…", "Open a folder…" and the command line
take, is `fw://` and the image's path, then the path in it:

```bash
blit fw://build/firmware.bin/SquashFS@0x10000/etc/os-release
```

It reads the [same kinds](#contents) as the Contents tab. At most 1 GB is
unpacked from one image. A [commit](git.md#a-commits-files-as-a-folder) can be
browsed the same way, and an image that is in a commit too.

## Checksums

Every CRC, sum and hash of the file, and whether the ones stored in it are
right. **a** takes a range instead: a section or a symbol by its name,
addresses (`0x08000000..0x08003fff`, `0x08000000+16384`), or places in the
file (`@0x100+64`). **w** takes the image as a flasher writes it, its gaps
filled with `0xFF`.

- **Stored in the file**: the checks its format says it has, each worked out
  again: an ESP32 image's checksum byte and SHA-256, its partition table's
  MD5, MCUboot's hash, a uImage's two CRCs, each hash in a FIT, a GPT's
  headers and tables, gzip's and zip's CRCs, those inside xz, zstd, LZ4 and
  bzip2, an RP2040's second-stage loader and an LPC's vector table. Images
  found further in are checked too. One that is wrong has a cross, and
  what the bytes give. Signatures are not checked: that needs the key.
- **Found by looking**: values no format says are there. Every 32-bit word is
  compared with each 32-bit CRC of all before it, one near the start with
  that of all after it (U-Boot's settings), the end with every kind, and the
  rest of the file with those of the range.
- **Of these bytes**: CRC-8, CRC-16, CRC-24, CRC-32 and CRC-64 in their usual
  forms, with where each is used, an STM32's CRC unit among them; Adler-32
  and Fletcher; plain sums and XOR; MD5, SHA-1 and SHA-2.

**v** takes a value pasted from elsewhere (hex, or a line of `sha256sum`'s)
and says which of them it is, whichever end comes first. **Enter** on a
stored one shows its bytes, and **T** gives everything as a table.

## Parts

What the build is made of: libraries, systems, packages and compilers, with
their versions, known as an SBOM. It is read from the file alone, and
nothing is asked of the network. What says so:

- the texts libraries leave in every program they are in (OpenSSL, zlib,
  Mbed TLS, lwIP, curl, Linux, U-Boot, Zephyr, BusyBox and others)
- their functions' names, in a program that still has its symbols, and the
  libraries in the linker's map beside it. These give no version, and the
  list says **not said**.
- an ESP32 application's own description, Go's build information, cargo
  auditable's list, the crates a Rust program's messages name, a package's
  note
- the shared libraries it asks for when it starts
- the package databases of every filesystem inside it, down to the last
  nested image: dpkg's, apk's, opkg's, Python's, npm's, a Java archive's, and
  the system's name. An RPM database is not read, and is said.

**Enter** on a part lists where it was found and the names vulnerability
databases know it by. **e** writes the list as **CycloneDX 1.5** or **SPDX
2.3**, both JSON, with the file's SHA-256, each part's licence, package URL
and CPE where they are known, and nothing of the machine it was made on. The
list has what can be recognised: a library that leaves no trace is not in it.

## What it reads

| Format | Files |
|---|---|
| ELF, 32 and 64 bits, either byte order | programs, shared libraries, objects, core files |
| Mach-O, 32 and 64 bits, and universal files | programs, dylibs, bundles, objects |
| `ar` archives (GNU, BSD and thin ones) | `.a` files, of ELF or Mach-O objects |
| Firmware images | Intel HEX, S-records, UF2, ESP32 application images, other `.bin` files (shown at 0: they say nothing of where they go) |
| Filesystems, disks' images, boot images, archives and packed files | those of [Contents](#contents) |
| Linker maps | GNU ld's and LLD's, and Apple's ld's |
| Any other file | its bytes, when it is chosen by a command |

Debug information is DWARF 2 to 5, from any compiler, in ELF and Mach-O
files, objects not yet linked too; packed with zlib, not with zstd. `.dwo`
files are read one by one, not from a `.dwp` package.

A file on [another machine](remote.md) is not read there:
copy it to this one first.

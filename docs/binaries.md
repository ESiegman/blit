# Binaries

Programs, libraries, object files, archives, firmware images and linker maps opened as what they are: their sections, bytes, symbols, sizes, instructions and debug information, two of them compared, and a library checked against an older build of it for what breaks the programs that use it.

**Out of the box**: nothing to install to read a file, whatever it was
built for. The Instructions tab uses the objdump of the file's processor
(LLVM's reads most of them) and names it when it is missing. The ABI tab
uses [libabigail or abi-compliance-checker](#abi).

On this page: [Opening one](#opening-one) · [Overview](#overview) · [Sections](#sections) · [Hex](#hex) · [Symbols](#symbols) · [Size](#size) · [Instructions](#instructions) · [Compare](#compare) · [ABI](#abi) · [Debug info](#debug-info) · [What it reads](#what-it-reads)

## Opening one

**Inspect a binary…** (`\Ci`) opens the file in front, or one chosen, in
the binary inspector: one tab of the window with tabs of its own, on its
first line. Opening such a file from the tree or the file finder does the
same. A file read back from a board opens in it too.

![the binary inspector: a firmware's sections as a strip coloured by how random their bytes are](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/fwimage.png)

A click on a tab's name goes to it, as do **1** to **9** and **Tab**
(Shift+Tab back). A tab that has nothing to say of the file is not there: a
stripped program has no Symbols. The line under the names gives the keys
of the tab in front, and `/` filters by name wherever there is a list.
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
| **Compare the sizes with an earlier build…** | Size, against an earlier build |
| **Compare two builds' sizes…** (`\CI`) | Compare |
| **Compare the firmware image with another build…** | Compare |
| **Read the flash back and compare** | Compare, with what the board holds |
| **Check the ABI against another build…** (`\CY`) | ABI |
| **Check the ABI against an earlier commit…** (`\CE`) | ABI, with that commit built |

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
grey. A click on one shows its bytes.

Under it each section has a line: its address, size, use (code, data, read
only, zeroed), flags, type, and its entropy in bits a byte, with the same
colours as a row of blocks. **s** sorts them as they are in the file, by
size, by how random they are, or by address.

| Key | What it does |
|---|---|
| Enter | the section's bytes |
| **d** | its instructions |
| **y** | its symbols |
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
| **w** | the whole file, by its offsets, or the section again |
| **o**, **u** | lay a C struct over the bytes from the cursor on; take it off |
| **d** | the instructions at the byte |
| **e** | the byte in the [hex view](files.md#the-hex-view), to type over |

A struct is laid as in [the hex view](files.md#the-hex-view): by its name,
looked for in the open files and the project's sources, or typed out. Its
fields are listed over the bytes with their offsets, types and values, and
coloured in them. **Go to an offset in the hex view…**, **Lay a C struct
over the bytes…** and **Take the struct off the bytes** do the same here.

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
one in; without it, the sections and symbols do. A linker map opened by
itself shows its tree here too.

| Key | What it does |
|---|---|
| Enter | opens or shuts a node, the treemap showing what is in it; on a symbol, its source |
| Backspace | the treemap one level out |
| **t** | the treemap over the whole page, away, or beside the tree |
| **s** | by name, or the biggest first |

| **b** | the bytes by region, section, source file, symbol or template, in turn |
| **c** | against another build; again: by itself |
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

**c** chooses another build of it to set all of these against. Each line
then has its change, the biggest first, and says what is new and what is
gone.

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

**c** chooses another file, of any format blit reads: an earlier build, the
Intel HEX made from an ELF. The page lists the sections, the symbols and
the libraries needed that differ, the biggest change first, with the size
before and now, then the ranges of memory whose bytes differ and those
only one of the two has. Two files with the same bytes in memory are said
to be the same, whatever they are written as.

**Enter** on a range opens both sides' bytes there, one under the other,
the ones that differ in colour; on a section or a symbol it goes to it.
**x** shows a difference's bytes, **d** its instructions, **o** opens the
other file, and **T** gives the list as a table.

## ABI

Whether a program built against an older build of a library still runs
with this one: the functions, variables and types that came, went or
changed, and what each does to such a program. The tab is there for an ELF
shared library or object file; build both sides with `-g`, or only names
can be compared.

| Key | What it does |
|---|---|
| **c** | compare with a file: the older build |
| **g** | compare with a commit: it is built, then compared |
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

### Against a commit

**Check the ABI against an earlier commit…** (`\CE`, or **g** in the tab)
builds the project as it is, lists the last 300 commits (a tag, a branch or
any commit can be typed), then asks for the command that builds it. blit
proposes one:

- for a library in a CMake build folder, a build folder set up the same way
  (its `CMakeCache.txt`, with the paths changed);
- in a Meson one, `meson setup` with the same options;
- else the project's own build command.

A command you change is remembered for the repository. The commit is
checked out in a clone kept in blit's cache folder, which borrows the
repository's objects: your files, branches and index are not touched, and
the next commit builds only what differs. The build runs in a terminal tab,
where it can be watched or stopped.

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

## What it reads

| Format | Files |
|---|---|
| ELF, 32 and 64 bits, either byte order | programs, shared libraries, objects, core files |
| Mach-O, 32 and 64 bits, and universal files | programs, dylibs, bundles, objects |
| `ar` archives (GNU, BSD and thin ones) | `.a` files, of ELF or Mach-O objects |
| Firmware images | Intel HEX, S-records, UF2, ESP32 application images, other `.bin` files (shown at 0: they say nothing of where they go) |
| Linker maps | GNU ld's and LLD's |

Debug information is DWARF 2 to 5, from any compiler, in ELF and Mach-O
files, objects not yet linked too; packed with zlib, not with zstd. `.dwo`
files are read one by one, not from a `.dwp` package.

A file on [another machine](remote.md) is not read there:
copy it to this one first.

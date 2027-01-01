# Compilers' definition files

The files a compiler is generated from: LLVM's TableGen (`.td`) and GCC's
machine descriptions (`.md`). An instruction followed from its definition to
the code the build made of it and back, and what one entry expands to.

**Out of the box**, in a checkout of LLVM or GCC with a build beside it:
open `RISCVInstrInfo.td` or `riscv.md`, put the cursor in an entry and press
`\cQg`. Nothing goes in init.lua, and no language server is needed.

On this page: [Colours](#colours) · [Definitions](#definitions) · [Generated code, and back](#generated-code-and-back) · [What an entry expands to](#what-an-entry-expands-to) · [Which build](#which-build) · [What is missing](#what-is-missing)

## Colours

TableGen's grammar is installed when asked for, as any other is
([Syntax highlighting](code.md#syntax-highlighting)). The one for machine
descriptions is part of blit: iterators and attributes (`<mode>`), operands
(`%0`), constraints, and the C in `{ }` in C's own colours where the C++
grammar is installed.

A `.md` file is a machine description if it is in a `gcc/config/` folder or
starts with `;;`, a `(define_...` or an `(include "...")`; any other is
Markdown. One it gets wrong takes its language from the status bar.

## Definitions

F12, `gd` or a Cmd+click (Ctrl+click off a Mac) goes to where the name at
the cursor is defined, across the file, those beside it and all they
include: a class, a multiclass, a record or a field in TableGen; a
predicate, a constraint, an iterator, an attribute or an unspec in GCC's. On
an `include`, it opens the file. A name with several definitions gives a
list. A language server for TableGen set up in init.lua answers instead, as
for any language.

**Go to a compiler definition…** (`\cQf`) lists every entry of these files,
to type a part of its name.

What is typed and not saved yet counts, in every file that is open.

## Generated code, and back

**Go between a compiler definition and its generated code** (`\cQg`) looks
through what the build generated for the entry the cursor is in, or the one
it names:

- TableGen: the `.inc` files. A `defm` is looked for under each name it
  makes (`VADD_V`: `VADD_VV`, `VADD_VX`, `VADD_VI`), a `def` in a multiclass
  under each that every use of the multiclass gives it.
- GCC: `insn-output.cc`, `insn-emit*.cc`, `insn-codes.h` and the others. A
  pattern is looked for under the name each value of its iterators gives it
  (`add<mode>3`: `addsf3`, `adddf3`). A pattern with no name, a
  `define_split` say, is found by the line GCC writes above each piece.

The places the generator itself says are the entry's come first, then those
with its names; the first 500 are listed. One is chosen with Enter, and Go
back returns.

In a generated file the same command goes back to the definition: of the
name at the cursor, else of the place written on that line or, in GCC's,
above that function.

A definition file changed since the build has other line numbers than the
generated code says. blit then goes by the names alone, and says so.

## What an entry expands to

**Show what the compiler definition expands to** (`\cQe`) opens it in a tab:

- TableGen: the records `llvm-tblgen` makes of the entry, each field with
  its final value and the line that set it. blit runs the `llvm-tblgen` of
  the build if there is one, else the one on the `PATH`, on the target's own
  file (`RISCV.td`), and keeps the entry's records only. For LLVM's RISC-V
  that takes about five seconds.
- GCC: a copy of the pattern for each value of its iterators, with every
  attribute filled in, as GCC's generators see it. No tool is needed.

The commands above work in that tab too: `\cQg` on one record or copy finds
the code of that one alone.

## Which build

A build is found by itself where it is beside the source: a folder in the
source tree, or in one of those above it. It counts if it is a build of
that source: CMake's cache names the folder, or GCC's `Makefile` names the
target's `.md` file, so builds for several targets do not get mixed up. For
one kept elsewhere, in init.lua (or a project's `.blit/init.lua`):

```lua
blit.opt.compiler.builds = { "~/build/llvm", "../gcc-riscv" }
```

A relative folder is the open folder's. The Tests tab lists the
[test suites](compiler-tests.md#which-suites) of these builds too.

Their compilers and programs are used elsewhere as well, before those on the
`PATH`: to compile your C and C++ files for
[every view made of them](c-cpp.md#how-a-file-is-compiled), and in
"Compare compilers' assembly…". The folder can be a build or an installed
compiler:

| What it has | What is used |
|---|---|
| `bin/clang`, `bin/clang++` | Clang, for the targets `CMakeCache.txt` says it was built for |
| `bin/llc`, `bin/opt`, `bin/mlir-opt`, `bin/llvm-mca` | each for its own view, also from an LLVM built without Clang |
| `gcc/xgcc`, `gcc/xg++` | GCC as `make` leaves it, with the C++ headers of its own libstdc++ once that is configured |
| `bin/gcc`, `bin/g++` | an installed GCC for this machine, also one with its version in the name (`g++-16`) |

blit does not build them: after a change to the compiler, build it yourself,
then save the file or ask for the view again.

## What is missing

- The files are read on this machine: a tree on another machine over ssh is
  not followed.
- A name a TableGen file pastes together out of a loop (`GPR#i`) is known
  only in part before `llvm-tblgen` runs: it is found by the part that is
  written.
- In a GCC tree, the predicates written in C (`register_operand`, in
  `recog.cc`) are not definitions of a `.md` file; clangd goes to those.

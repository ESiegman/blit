# Compilers' test suites

lit with FileCheck (LLVM, Clang, MLIR) and DejaGnu (GCC): listed, run, and a failed check shown beside the output it did not match.

**Out of the box**, with a compiler's sources open and a build of them in or
beside the folder: the [Tests tab](build-and-test.md#tests) lists the suites'
tests, Enter runs one, and **v** on one that failed opens its file at the
check's line with what was expected and what was there under each other. The
tools are the build's own, or the ones on the machine.

On this page: [Which suites](#which-suites) · [Running them](#running-them) · [A check that failed](#a-check-that-failed) · [What is missing](#what-is-missing)

## Which suites

The builds looked at are the configured folders in the project (CMake's or
`configure`'s), and those in the folders beside it that were configured
from it, as `../build` or GCC's `../objdir` are. One kept elsewhere is named
in init.lua:

```lua
blit.opt.compiler.builds = { "~/build/llvm" }
```

The same setting serves [the definition files](compilers.md#which-build).

- **lit**: every suite a build has a `lit.site.cfg.py` for, listed by
  suite and folder. Without a build, a suite whose `lit.cfg.py` works from the
  sources alone. The lit used is the build's `bin/llvm-lit`, else the one
  the build was configured with, else `lit` on the PATH or a
  distribution's.
- **DejaGnu**: every folder of a build whose Makefile makes a `site.exp`, so
  GCC's front ends and its libraries', and another project's that uses
  DejaGnu. The tests are the source files with directives, by folder,
  each under the script (`.exp`) that runs it; a script with tests of its
  own is one test.

They are listed only once the folder is trusted, because listing them runs
the suite's configuration. With several builds (one for each target, say),
each has its own tests, under its name. A suite of a whole compiler
is tens of thousands of tests, so its headings start shut: Right opens one,
and `/` finds a test by name.

## Running them

Everything the [Tests tab](build-and-test.md#tests) does with other tests, it
does with these: one, a heading's, all, the failed ones again, the one in
the file in front ("Run the test at the cursor"), and the same one until it
fails. The marks change as each result comes. lit runs its tests at once as it
always does, and DejaGnu's go through the build's own `make check-…` with
the scripts and files asked for (`RUNTESTFLAGS`).

One file of a DejaGnu suite is often run with many options, and has many
checks: it has one mark, a cross when any of them failed. An expected
failure (XFAIL) counts as passed, and a test its target or its
configuration leaves out as skipped. A test file written since the suite was
listed is found when it is run.

## A check that failed

Each one is in the Problems tab under "Checks that failed", at its line in the
test's file, and has a cross beside that line. **v** in the Tests tab, or
"Show the test's failure" (`\` r F), opens the file at that line and, in the
split beside it, the output with the two lines together:

```text
RV64 at add.ll:10
expected string not found in input

   10             # %bb.0:
       expected   addi a0, a0, 3
   11  actual     addiw a0, a0, 3
   12             ret
```

**v** again goes to the test's next failed check. The page says which options
a check failed with, when it was run with several. What it shows:

| Check | The page |
|---|---|
| FileCheck's `CHECK`, `CHECK-NEXT`, `CHECK-LABEL`… under any prefix | FileCheck's input, the pattern above the line it came nearest to; its variables' values |
| FileCheck's `CHECK-NOT` | the line that should not be there |
| `clang -verify`, MLIR's `expected-error` and the others | the message wanted, and the one that came |
| `scan-assembler` and its kind, `scan-tree-dump`, `scan-rtl-dump`… | the assembler or the dump, the pattern above the nearest line, or the line that should not be there; how many times it was found |
| `check-function-bodies` | the body wanted and the function's own |
| `dg-error`, `dg-warning`, `dg-message`… | the message wanted at that line, and what the compiler said there |
| excess errors, a compiler that crashed, a program that failed | what the compiler or the program said |

GCC's suites delete what they scanned and FileCheck cuts a long input, so
blit makes the output again, with the command from the log, in its cache.

## What is missing

The Tests tab says so, and lists the rest:

- **lit** or **DejaGnu** not installed, on this machine or the one the
  project is on, with how to get it.
- A suite that cannot be listed says why, with the words of `lit` or `make`: a
  tool it needs that is not built yet (`FileCheck`, the compiler), or a
  build not configured.
- A check whose output cannot be made again, as when the test's files have
  changed, shows what the log has of it.

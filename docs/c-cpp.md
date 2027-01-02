# C and C++

What is particular to C and C++: clangd, CMake's cache, C++20 modules, profile-guided optimization and BOLT, one file on its own, the compiler's assembly and IR beside the file, MISRA C, CERT C and C++, the project's own rules, and what functions ask of their callers.

**Out of the box**, with a compiler, CMake (or Meson, or make) and clangd
installed: colours, clangd's problems, completions and navigation, the
Build tab's tasks from the project's files and presets, tests from CTest,
GoogleTest, Catch2 or doctest, and F5 with lldb-dap or gdb. There is
nothing to set up; a missing tool is named, with an Install button.

## C and C++ with clangd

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
does, then shows every edit as one diff to tick or untick
([Changes looked over first](code.md#changes-looked-over-first)).

A header renamed or moved, in the Files tab or in a folder edited as text,
has the `#include`s that named it fixed
([A file renamed or moved](code.md#a-file-renamed-or-moved)). The include
folders are those of `compile_commands.json`.

### Header and source in step

When a function's declaration and its definition no longer match, both are
marked, whichever file you changed: the name is underlined, and after the
line it says where the other one is and what differs
(`≠ widget.hpp:12: parameters and const`). The marks come a moment after you
stop typing. They are blit's own, read from the text, so they need no
compiler, no language server and no `compile_commands.json`, and work for C
as for C++. They compare:

- the parameters' types (not their names, and not what C++ allows to differ,
  such as `const int` and `int`, or `int a[]` and `int* a`);
- the return type, `const`, `volatile`, `&` and `&&`, `noexcept`, `requires`
  and `constexpr`;
- the template's parameters, whatever each side calls them;
- a default argument on the definition, which belongs on the declaration.

With the cursor on either one:

| | |
|---|---|
| **Match the other side's signature to this one…** | `\cHm` |
| **Match this signature to the other side's…** | `\cHt` |
| **Create the missing declaration or definition…** | `\cHc` |
| **List the signatures that do not match…**, of the file in front | `\cHl` |

Option+Enter offers the first three as well, where they apply.

Each shows its change first, in the
[preview of changes](code.md#changes-looked-over-first): nothing is changed
until you make it there, and one undo takes it back. What a side has of its
own is left as it is: `virtual`, `static`, `override`, attributes, comments,
and the way the parameters are laid out.

- **Default arguments** stay on the declaration. One typed in the definition
  moves there. If a new parameter would need a default, because one before it
  has one, the bottom line says so.
- **A parameter renamed** is renamed on the other side too, in the body of a
  definition as well, unless the body already uses the new name (the
  bottom line says so). A name that differs is not marked, but matching
  carries it. A declaration that leaves a name out still does.
- **Types** are qualified where the other side needs it:
  `Iter Widget::begin()` in a header becomes `Widget::Iter Widget::begin()` in
  the source, and a `string` found through `using namespace std;` goes to the
  header as `std::string`.

A missing definition is written with an empty body after the one of the
function declared before it, with its class and namespace, and braces where
that file puts them. A template's, or a `constexpr` function's, goes in the
header. If a header has no source, one that includes it is made beside it
(in `src` beside an `include` folder). A missing declaration goes into its
class, or its header, after its neighbour's.

The other side is looked for in the file's header or source (as Option+F12
finds it), in the project's files that it includes and, for a header, those
that include it, by way of others too, so a function defined once for each
platform is matched in all of them. In a project with more than 4,000 C and
C++ files, those that include a header are not looked through; on another
machine, only the header or source is read. An overload that could go
with more than one other, and a function made by a macro, are not marked.
`blit.opt.lsp.signature_marks = false` turns the marks off; the commands
still work.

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

Three commands show what else the compiler lays out. Each compiles the
file as it is saved, with its own command and its own compiler, to an
object blit reads and throws away, on the machine the file is on. GCC
and Clang both work, for any processor blit reads objects of (x86, Arm,
AArch64 and RISC-V for the code; the rest have no code sizes), as ELF or
Mach-O. A header is compiled through a source that includes it. Each
opens a table, whose Enter goes to a row's line in the source:

- "Show the coroutine's frame" (`\Cyc`) lists what the coroutine at the
  cursor keeps in its frame, byte by byte: its parameters, variables and
  temporaries, what it waits on, its promise, the runtime's own fields
  and the padding, each with why it is there. For a variable that is
  where it is used after a `co_await` or `co_yield` it lives across; one
  never named after a suspension is said to be so, as are parameters
  kept by reference. Outside a coroutine it lists the file's, with their
  frames' sizes, and Enter shows one. The size is the one the compiled
  program asks for, optimized or not. Where the optimizer keeps a value
  without its name, the row says so.
- "Show the class's virtual tables" (`\Cyv`) lists every word of the
  virtual tables of the class at the cursor: which function fills each
  slot, whether it overrides, is inherited or is new, the class that
  first declared it, and what is added to `this` on the way. The class
  needs no table of its own in the file. Outside a class it lists the
  file's classes that have one.
- "Show what exceptions add to each function" (`\Cye`) lists the file's
  functions, the most first: the bytes of code run only once something
  is thrown (`Handling`), of code that throws, of the tables that say
  what to do, and of the unwinder's entries. `Added` leaves the last out
  where the compiler makes them without exceptions too, and the notice
  says so. `Why` names what is caught, what is destroyed on the way and
  what is thrown. It needs an `objdump` that reads the object, the
  compiler's own or LLVM's, to tell the code apart; without one the
  tables are still counted.

"Show who includes this file" (`\Cw`) reads the project's `#include`
lines (from the files of the compile database, with each one's include
folders, on a background thread) and lists in a results tab the files that
include this one, directly and through others; the notice says how many
translation units a change to it rebuilds. "Show the file's include tree"
(`\Ct`) shows, in a read-only tab, the project headers the file includes,
indented by depth, a header met again marked `(above)` and the system's
headers quieter.

"Show what the new #includes cost" (`\C#`) estimates what the `#include`
lines you added to the file in front will cost, before you save it. It
compares the files each translation unit reads now with those it would
read then, and opens a page that says:

- how many translation units get more to read, each counted once however
  many ways it reaches the file, and how long compiling them again takes,
  one at a time and with as many at once as the machine has processors;
- how many compile again by saving the file, which any edit to it costs;
- for each new header, how many it is new to, how many more files it
  brings, and how many a change to it compiles from then on. A header they
  all read already adds no work.

The times are those of earlier builds by Ninja: the median of the last
five blit kept for each file, else the last in Ninja's log. A file with no
time is counted and has none shown. Reading the new headers comes on top
of these times, and linking is not in them. The page also says whether the
compile commands use `ccache` or its like. The `#include` lines are read as
text, so one inside an `#if` counts either way, and the compiler's own
headers are known by name only. Without a `compile_commands.json`, every
source in the folder counts as one translation unit.

### Getters and setters

**Generate getters and setters…** (`\cHg`) lists the fields of the C++ class at
the cursor that lack one: the field at the cursor first, then every field at
once, then each of the others. Tab marks several; Enter writes them after the
class's last public function (in a class with nothing public, in a `public:`
of their own), and one undo takes them back. Like [keeping signatures in step](#header-and-source-in-step), this
reads the text and needs no compiler or language server.

- **Names** follow the functions the class has (`item_count`, `itemCount`,
  `GetItemCount`), without the field's `m_` or `_`. A getter begins with
  `get` where the class's others do, or where the name is taken.
- **Types**: numbers, pointers, enums the file declares and the like are passed
  by value, others by `const` reference; what can only be moved
  (`std::unique_ptr`) is moved in.
- A `const` field or a reference has no setter. An array, a pointer to a
  function, a mutex and an atomic are left out.

## One C or C++ file

"Compile this file" (`\Cc`) compiles the file in front alone, with its own
command from the compile database (the active CMake configuration's
first), in the output terminal as a build is: its problems are read into
the Problems tab, its notes under them. Nothing is written: the object goes
to `/dev/null` and no dependency file is made. A header is compiled
through a source that includes it (its chosen context, see "C and C++ with
clangd", else one the include index finds, else the source with its name),
and the run's title says which. A file of no project, in no database, is
compiled as [Run the file](build-and-test.md#building) would. The file is saved first. In Lua,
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

"Inspect a binary…" (`\Ci`) opens the program, library or object file in
front, or one chosen, in the [binary inspector](binaries.md): its sections,
bytes, symbols with the library or object each is from, sizes and
instructions. "Compare two builds' sizes…" (`\CI`) compares the project's
program with [an earlier build](binaries.md#an-earlier-build) of it (one
kept, a commit, or any file) and lists each section and symbol that changed
there, the largest change first and those edited that kept their size last,
with the change in all. "Check the ABI against
an earlier commit…" (`\CE`) and "Check the ABI against another build…"
(`\CY`) choose it in the same way, and say what in a library breaks the programs built against the older
one, each change at its line of source, by libabigail or
abi-compliance-checker ([ABI](binaries.md#abi)).

"Compare compilers' assembly…" (`\Cx`) asks for two compilers from
those in [your own builds](compilers.md#which-build), then those on the
PATH (`g++`, `clang++`, `gcc-14`, ...) and shows the
assembly each makes of the text in front (saved or not, a scratch buffer
too), side by side in splits to its right, with the file's own `-I`, `-D`,
`-std`, `-O`, `-m` and `-f` flags (`-O2` without one). "Add a compiler to
the comparison…" (`\CX`) adds a column: a compiler, then options of its
own after the file's (`-O3 -march=native`); the same compiler again with
other options compares those (`g++ -O0` beside `g++ -O3`). "Change the
compiler's options for the assembly…" in a column changes that column's options,
and "Remove the compiler from the comparison" (`\CR`) takes the column in
front out (with the file in front, one chosen). Each column is an
assembly tab of the file, as "Show the assembly" makes: made again when
the file is saved, and linked to it line by line; the cursor on a line of
one column marks the file's line and that line's code in every other
column.

## CMake's cache, variables and targets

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
where the sources are one to a line, named from that file's folder. A
`CMakeLists.txt` open in a tab is changed there (one undo takes it back)
and saved, unless it has changes of its own not saved yet: then saving it
is left to you.

A project with `conanfile.txt` or `conanfile.py` has a "Conan install"
task (`conan install . --output-folder=build --build=missing`, given `-s
build_type=` as the Build menu's type is), also "Install the Conan
dependencies" (`\Cn`); with Conan's CMake toolchain, the presets it writes
are offered as the other presets are. A project with `vcpkg.json` has each
configure given vcpkg's toolchain file when `VCPKG_ROOT` is set.
[Bazel workspaces](build-and-test.md#bazel) and
[Spack environments](build-and-test.md#spack-environments) need nothing set up.

### Debugging the configure

"Debug the CMake configure" (`\` C D) runs the
active build folder's configure (else `build`) under CMake's own
debugger (`cmake --debugger`, CMake 3.27 and later) as a debug session:
breakpoints in `CMakeLists.txt` and `.cmake` files stop it, its call
stack is the files and functions it is in, its variables (the cache's,
the directory's, a target's properties) are read as a program's are, and
it is stepped and continued as one is. cmake's own output goes to the
Debug console as it configures.

## How a file is compiled

Every view that compiles a file does it the same way: its assembly, IR,
passes, syntax tree, C++ written out, loops, shared cache lines and
layouts, and llvm-mca on its assembly. That is the command in the project's
`compile_commands.json`, else the plain `cc` or `c++`, with two things of
your own:

- **The compiler.** With a build of LLVM or GCC named in
  `blit.opt.compiler.builds` ([Which build](compilers.md#which-build)), its
  compiler takes the place of the file's own. The first folder named that
  compiles for the file's target is used. One of the other family is given
  the options both take (`-I`, `-D`, `-std`, `-O`, `-m`). LLVM's other programs
  (`llc`, `opt`, `mlir-opt`, `llvm-mca`) come from the first of those builds
  that has them, then from the `PATH`.
- **The options.** "Change the compiler's options for the assembly…", in the
  file or in any tab made of it, gives the file more options, after its own.
  Every view of it uses them: those open are made again, except the layouts
  and the failed concept, which are made with them the next time you ask.
  blit keeps the options until it is closed. None typed takes them away.

A view says both in its heading, where there is something to say:
`Assembly: sum.cpp (build, llvm's clang++, -O3)`.

A file on another machine keeps its own compiler, and so does a GPU's code.
A cross GCC's file is given to a GCC you built for the same target, not to
a Clang, which does not have that compiler's headers. The views that only
Clang makes (LLVM IR) still use yours for it. A cross GCC of your own is
used only for files whose command names that target.

## The assembly beside the file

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

An LLVM IR file (`.ll`) has its assembly made by LLVM's `llc`. A test's `RUN:`
line gives the target and the options: those of the first that runs `llc` on
the file, or of the one the cursor is on when you ask (so a test of two targets
shows either). Left out are its output and what makes something else of the
file (`-filetype`, `-stop-after`). With only `opt` there, its `-mtriple`,
`-mcpu` and `-mattr` are used. The heading says all of it: `Assembly: add.ll
(llc -O2 -mtriple=riscv64 -mattr=+v, RUN line 2)`. An `opt` that a `RUN:` line
runs before `llc` is not run, and the heading says so. With no `RUN:` line, the
target is the one the file names. Options set for the file take the place of
the same ones in the line.

The two are linked: with the cursor in the file, the instructions of its
line are marked in the assembly, and the first of them is brought into
view; with the cursor in the assembly, its line of the file is marked and
brought into view. The command again, from the assembly, goes back to the
file.

A line can be in the assembly many times over: each copy of a function
that was inlined, and each turn of a loop that was unrolled, is marked.
With a header's tab in front, the code its functions became in the assembly
beside it is marked in the same way. Where the compiler says which call a
piece of code was inlined at, as Clang does, that call's line has it too,
and the cursor on that code marks both lines. GCC does not say it, so
there the code is only of the function's own line. An instruction made of
two lines' code, such as a multiply-add, is of the one line the compiler
gives it.

C++'s names are demangled as the source writes them ("Show the
assembly's names mangled or demangled" switches). "Change the compiler's
options for the assembly…" adds options of your own after the file's
(`-O3 -march=native`), here and in
[every other view of the file](#how-a-file-is-compiled). "Show the file
preprocessed beside it" opens what the preprocessor makes of it (`-E`, the
same command), linked to the file line by line as the assembly is, by its
line markers, which are taken out.

### The compiler's IR

"Show the compiler's IR beside the file…" (`\` c I) lists the
intermediate representations blit reads, and opens the one chosen in the
same kind of tab, linked to the file line by line and made again each time
it is saved:

- **LLVM IR**, as Clang's passes leave it, or before them ("LLVM IR,
  before its passes");
- **MLIR**, as Clang writes its own dialect of it (ClangIR). Only a Clang
  built with it does (`-DCLANG_ENABLE_CIR=ON`), and any other's message
  saying so is what the tab shows;
- **GIMPLE**, as GCC first writes it, or after its passes ("GIMPLE,
  optimized");
- **GCC's RTL**, as its instructions are first written, or after the last
  pass, with the machine's registers in them ("GCC RTL, final").

It is made with the file's own command, by the file's own compiler where
that one writes it. Where it does not (LLVM IR of a file GCC builds), it is
made by one on the file's machine that does, found by what each says of
itself (`clang++`, `g++`, or one with a version, `g++-16`), for the same
target, given the options that say what the code is (`-I`, `-D`, `-std`,
`-O`, `-m`) and not the first one's own. The tab's heading says whose
command it was and which compiler. With none there, the tab names what is
missing. The [options set for the file](#how-a-file-is-compiled) apply here too.
The command again, from the tab, puts another form in it.

The places the compiler wrote for the debugger are read for the link and
left out of the text, with the rest of the debug information; "Show the
IR's debug information (on or off)" (`\` C Z) shows all of it.

What GCC's passes say of their work, and the debugger's instructions
among RTL's, are left out in the same way.

In the tab, and in an IR's own file (`.ll`, `.mlir`, `.gimple`, `.rtl`, or
a dump by GCC's name for it, `sum.cpp.007t.gimple`, `sum.cpp.274r.expand`),
F12, `gd` or a click with Cmd (Ctrl
off a Mac) on a name goes to where it is defined: a value, a block, a
parameter, a function, a type, an attribute group or a metadata node, each
in its own function where two have one name. Shift+F12 or `grr` lists its
uses, and F4 goes through them. While the cursor is on a name, its
definition and uses are lit. Functions and blocks fold, and the outline,
the breadcrumbs and sticky scroll have the functions.

An MLIR file can be of any dialect, blit's list of them being none: every
region folds, a value is found in the region it is defined in or those
around it (a loop's counter and what it carries, a block's arguments, a
kernel's), and a symbol in the module it is in (`@kernels::@fill`). Its
modules and globals are in the outline too.

In RTL, F12 on a number of an instruction's chain goes to the instruction
before or after it, on a jump's to its label, and on a block's to where it
starts. A register goes to the first place that sets it, or, set by none
before it is read (an argument's, the stack pointer), to the function's
heading; its other settings are listed with its uses. After register
allocation a register is followed by the number it had before
(`[orig:106 <retval> ] [106]`), so that `ax` holding one value is not mixed
with `ax` holding another. Every instruction folds to its first line, and
every block.

### Source, IR and assembly side by side

"Show the source, its IR and its assembly side by side" (`\` c 3) opens
both beside the file, in three splits of the same width. A line chosen in
any of the three lights its lines in the other two, every copy of it, and
brings the first of them into view.

The IR is the one the file's own compiler makes, in the form nearest the
assembly: LLVM IR for Clang, optimized GIMPLE for GCC. "Show the compiler's
IR beside the file…" in the IR's tab puts another there. The assembly is
always made by the compiler that made the IR, for the same target, so it is
what that IR became. An IR or an assembly already open for the file is
kept, and given a split of its own if it shared one.

### Control flow, dominators and calls

Three commands draw the IR in a [diagram tab](files.md#diagram-tabs):

| Command | Keys | What it draws |
|---|---|---|
| Show the function's control-flow graph | `\` c Z f | the blocks of the function the cursor is in, and the ways between them |
| Show the function's dominator tree | `\` c Z d | the same blocks as a tree: every path to a block goes through each of those above it |
| Show the file's call graph | `\` c Z c | which of the file's functions call which, and what they call from elsewhere |

They work from the source, from an IR's tab and from an IR's own file, and
for every IR blit reads. From the source, the IR already open beside it is
the one drawn; with none open, the one the file's own compiler makes is
opened first (LLVM IR for Clang, optimized GIMPLE for GCC). Outside any
function, a list asks which, and so does a source line that is in several
(a template's instances, a function's clones).

A block's box has its name and the first of the source's lines it is of.
A way out of a branch or a switch says when it is taken, and a thick line
goes back to where a loop starts. The block the cursor is in is chosen when
the graph opens. The block chosen has its lines lit in the IR and in the
source, in whichever splits show them, and scrolled to. `Enter` goes to
its lines in the IR, `s` to its lines in the source. In the call graph the
boxes are functions, a dashed one a function whose code is not in the file.
The graph is drawn again when the IR is.

A function of more than 30 blocks is drawn in groups, so that its boxes stay
large enough to read: each group is a part of the dominator tree with a
diagram of its own, and the first diagram has a box for each. `Enter` goes
into a group and `Backspace` back out. A dashed box in a group stands
for a neighbouring group, and `Enter` goes to that one. A graph asked for
from a block opens on that block's own group. A call graph of many functions
is split up in the same way.

### Stepping through the compiler's passes

"Step through the compiler's passes…" (`\` c > s) compiles the file with
its own command, keeps the IR after every pass, and opens two tabs beside
it. The list has each pass that ran, with the lines it added and removed;
those that changed nothing are dimmed. The other tab has the IR after the
pass the list's cursor is on, with the lines that pass added and removed
marked. It is an IR tab like any other: its lines go with the source's, and
F12 goes to a name's definition. It asks whose passes:

- **LLVM's passes**, by Clang (`-print-changed`). A pass a plugin adds
  (`-fpass-plugin=`) is listed by its own name.
- **MLIR's passes (ClangIR)**, by a Clang built with ClangIR.
- **GCC's passes**, by GCC (`-fdump-tree-all`, `-fdump-ipa-all`,
  `-fdump-rtl-all`), from GIMPLE on to RTL.

A file that another family's compiler builds is given to one of the right
family with the same options. Saving the file records its passes again, and
stays on the same pass.

An IR's own file has its passes too: in a `.ll` or `.mlir` file the same
command asks for the command to run, and offers the file's `RUN:` line, or
`opt` or `mlir-opt` (any program whose name ends in `-opt` prints passes the
same way). One given by its name alone is looked for in
[your own builds](compilers.md#which-build) first. A log of `-print-changed`, `-print-after-all` or
`--mlir-print-ir-after-all`, and one of GCC's dump files (with the others
beside it), open as they are, with no compiler.

The passes shown are those of the function the cursor was in; "Choose the
function whose passes are shown…" (`\` c > f) shows another's, or the whole
file's. Then:

| Command | Keys | In the tabs |
| --- | --- | --- |
| Go to the next pass that changed something | `\` c > n | `]p` |
| Go to the previous pass that changed something | `\` c > p | `[p` |
| Compare the IR with another pass's… (any two steps) | `\` c > c | `m` in the list, on the one to compare with; again, to stop |
| Find the pass that added or removed a line… (by a text in it) | `\` c > / | |
| Show the lines a pass removed (on or off) | `\` c > r | |

`]c` and `[c` go through the changes in the IR, and Enter in the list goes
to it. Values the compiler only numbers anew (`%5`, `^bb2`) are not counted
as changes. A pass the compiler stopped in is where the list ends, with what
the compiler said.

### The compiler's syntax tree

"Show the compiler's syntax tree beside the file…" (`\` c Y) opens the tree
a compiler builds of the file, in the same kind of tab, a node a line with
its parts folding under it:

- **Clang syntax tree**: Clang's AST, as `-ast-dump` writes it. What the
  headers declare is left out.
- **GCC syntax tree**: the tree GCC's front end makes of each function it
  compiles, before GIMPLE. GCC writes it as C-like text
  (`-fdump-tree-original`), which blit reads back into its nodes. A
  function that is never used, such as an inline one, is not in it.

The two are linked by the piece of the source each node is of. With the
cursor on a node, that piece is lit in the file: `p.x * p.x` for a
multiplication, all its lines for a loop. With the cursor in the file, the
smallest node at the cursor is lit in the tree and brought into view (when
it is folded away, the line it is folded under), and with it any other node
of the same piece, such as the conversions the compiler added. A node with
no place of its own, such as a part of a macro's text, lights its parent's.

A node that others name has a number (`VarDecl #4`), and each use of it
says so. F12, `gd` or a click with Cmd (Ctrl off a Mac) on the number goes
to that node, and Shift+F12 lists its uses. The outline has the functions.
"Show the IR's debug information (on or off)" (`\` C Z) writes each node's
place after it. The tree is made as an IR is: with the file's own command,
by its own compiler or one on its machine for the same target, and again
each time the file is saved. GCC 16 writes where its nodes are. An older one
that does not, such as GCC 13, gives the tree without the link, and its
first line says so.

### C++ written out plainly

"Show the C++ written out plainly beside the file" (`\` C H w) shows a C++
file beside it with what it leaves unsaid written out, as the compiler
reads it:

- **A lambda** is a class, named by its place (`__lambda_40_20`: line 40,
  column 20), with a member for each capture and an `operator()`.
- **A range loop** is a `for` over the range's own iterators, in a block
  with `__range1`, `__begin1` and `__end1`.
- **An implicit conversion** is a `static_cast`, and an `if (x)` that calls
  a class's `operator bool` calls it by name.
- **A temporary object** has a name of its own where naming it changes
  nothing (`Text __temp1 = ...`), and a comment with its type where it
  would change what happens first.

The rest is as it was, comments and all. The line the cursor is on is lit in
both, and saving the file writes it out again.

The text is C++ that compiles. blit compiles it with the file's own command
(only for its errors, nothing is built), leaves a place that is refused as it
was in the source, and tries again until all of it compiles. The first lines
say what was written out, whether it compiled and how many places were
left. A range loop in a template is left too: what it becomes depends on the
type the template is used with.

It is made from a compiler's syntax tree: Clang's, or GCC's from version 16
on, which says where its nodes are. The file's own compiler is asked if it is
one of those, else one on the file's machine. "Write the C++ out as
another compiler reads it" (`\` C H o) goes to the next. GCC's tree says less
than Clang's: some types are `auto`, and only what it kept of the
conversions is there.

### Why a concept failed

"Show why a concept or requires failed" (`\` C H c) compiles the file with its
own command and shows the failed constraint at the cursor's line as a tree of
its parts, in a tab beside the file:

```
✗ template <class T> requires Shape<T> void draw(const T&)   with T = Text
  ✗ Shape<T>   'Text' does not satisfy 'Shape'
    ✓ Small<T>
    ✗ HasArea<T>   'Text' does not satisfy 'HasArea'
      ✗ requires(const T& t)
        ✗ { t.area() } -> Number   'const char *' does not satisfy 'Number'
        · typename T::unit
```

Each concept has under it what it is made of: the sides of a `&&`, those of a
`||` under "one of:", and a requires-expression's requirements. ✗ failed, with
what the compiler said of it, ✓ was met, and · was not checked, because
something before it had failed. Every template that could not be used for its
constraints has a tree of its own. `Enter` goes to a part's place in the
source, in a header too. With no failure on the cursor's line, the file's only
one is shown, or a list asks which.

It reads the errors of Clang and of GCC, new and old (GCC 16 nests them, GCC 13
writes a line for each). Clang stops at the first requirement that failed,
GCC checks all of them.

### Throughput

"Analyze the throughput of the selected instructions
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
bottlenecks, and a timeline of the first iterations. The report begins with
the llvm-mca used, and the compiler and options the assembly was made with.
llvm-mca is looked for in [your own builds](compilers.md#which-build), then
on the PATH, with its version after its name too (`llvm-mca-21`).
An ESP32's Xtensa is not one llvm-mca models, and is said so.

In an assembly file (`.s`, `.S`, `.asm`) the same command gives llvm-mca the
file's own lines, with no tab beside it: those selected, else the block the
cursor is in (numbered labels, `1:`, start one too), else the first after it
with instructions. The macros, symbols and `.option` lines above them go with
them. What it models is, in this order:

- **A `RUN:` line's** target and options, of `llvm-mca`, `llvm-mc` or Clang: the
  one the cursor is on, else the first.
- **The file's compile command's.**
- **What the file itself tells**: its directives, registers and instructions say
  whether it is x86 (AT&T's syntax, Intel's or NASM's), RISC-V, AArch64 or Arm.
  The message then says what it was read as, and for which CPU.

With no CPU named, x86 and AArch64 code for this machine's kind of CPU is
modelled for this one (not that of a file on another machine), and any other for
LLVM's plain model of its target, or a
common CPU where LLVM has no such model (a SiFive U74 for 64-bit RISC-V, a
Cortex-M4 for an Armv7E-M microcontroller).
"Change the compiler's options for the assembly…" names another, as
`-mcpu=sifive-u74`, and the target where the file does not tell
(`-mtriple=powerpc64le-linux-gnu`). An error is given with the file's own line.
A `.S` file's `#define` and `#include` are not expanded.

### Loops left slow

"Explain the file's loops (on or off)" (`\` C j) compiles the file in front
[as every view does](#how-a-file-is-compiled), asks its compiler, GCC or
Clang, what became of each loop, and says so after the loop's line:

- `8 at a time, then 4, the last one alone`: vectorized, with a tail. Of
  what the vectors leave over, some goes in a second, narrower loop, and
  the rest a step at a time. Where the compiler knows how many steps the
  loop has, it is how many are left; else the most there can be (`up to 3
  left one by one`).
- `2 unaligned accesses`: vector loads and stores of memory not known to
  begin where a vector does.
- `not vectorized: control flow in loop`: one step at a time, and the
  compiler's reason. Of loops one inside another, only the innermost is
  said to be so, unless the compiler vectorized another.
- `one by one if its arrays overlap`: it has a second copy that is not
  vectorized, for when they do.

A loop with a tail or an unaligned access has a half circle (`◐`) in the
gutter and one that is not vectorized an empty one (`○`); a loop that is
vectorized whole is only said, in grey. A loop compiled in several places
(a template's, one inlined) is marked by the worst of them. Where the
vectors' length is the machine's own (Arm's SVE, RISC-V's V), it is `4 or
more at a time`.

Each loop marked in the gutter is also in the Problems tab, under "Slow
loops", so F8 and Shift+F8 go from one to the next. Turning the marks off,
or closing the file's tab, takes them out of the list.

A build that does not optimise (`-O0`, `-Og`, `-O1`) vectorizes nothing, so
its file is compiled with `-O3`, and the message says so. The file is read
as it is saved, and again each time it is; what is past an edit has no
marks until then. "Read the optimisation remarks…" (`\` C p) marks the loops
of a whole build at once, from the files `-fsave-optimization-record`
writes: Clang's `.opt.yaml` (without what is left over, which they do not
say) and GCC's `.opt-record.json.gz`. A source changed since that build is
not marked. A new compiler's reports are a row of
[loopreport.cpp](../src/editor/loopreport.cpp)'s table.

### Fields threads share a cache line on

Two threads that write two fields on one cache line take the line from
each other at every write, though neither uses the other's field (false
sharing). "Mark the fields threads share a cache line on (on or off)"
(`\` C J) marks them in the struct with `⇄`: `shares a 64-byte line with
tail, which push() writes`. It marks, too, an array each thread has an
element of (`its elements share 64-byte lines`), and a struct kept in one
(`the next Slot in its array is on the same 64-byte line`).

Where the fields lie is the file's own compiler's word, any that writes
DWARF debug information. Two fields count as sharing a line if they can,
wherever a struct with that alignment may begin. Who uses them is read from
the project's C and C++ files (up to 4,000 of them, else those of the
file's folder), with no compiler:

- threads are those started by `std::thread`, `std::jthread`,
  `std::async`, `pthread_create`, C11's `thrd_create`, Windows', SDL's and
  GLib's calls, Linux's `kthread_run`, FreeRTOS', Zephyr's, ThreadX's and
  CMSIS-RTOS' tasks, OpenMP's `parallel` and TBB's `parallel_for`; each
  runs the function it is given and what that calls;
- what starts threads counts while they run (until they are joined), and so
  does each function nothing seen here calls;
- only what is done over and over counts: in a loop, or by what a loop
  calls. A function that nothing seen here calls is taken to be called often
  where it uses an atomic or a `volatile`;
- in code that starts no thread itself, only atomics and `volatile`s count,
  by the functions that write them (`if they run in different threads`);
- left alone are constructors and set-up (`init`, `create`, `close`), fields
  used under one lock, a flag that is only ever set to one value, two fields
  that the same threads write, and a plain field (not an array) that one
  thread writes and another uses, as something else then keeps them apart.

To measure it on a running program instead, see
[Cache lines that threads take from each other](debug-and-profile.md#cache-lines-that-threads-take-from-each-other).

It is a reading of the code, not a measurement: a function called through a
pointer is not followed, nor a field of something whose type is not written
out (`auto x = get();`). `blit.opt.perf.cache_line` is the line's size, 64
or 128 for most; left at 0 it is this machine's for a file compiled for it,
and 64 for another's. The struct's hover divides its bytes at the same
size.

### A struct laid out for its loops

"Plan the struct's data layout" (`\Cyd`) sets the ways the struct at the
cursor could be laid out side by side, by how many cache lines each loop
that goes through an array of it brings in:

- as it is written;
- the largest fields first, where that makes it smaller;
- the fields that loops use first;
- those fields apart from the rest, in two arrays;
- an array for each field.

The page has a row for each loop (which array, which fields it reads and
writes), the total for this machine's line size and for lines of 64 and 128
bytes, and a drawing of where each field lies in the lines. Where they lie
now is the file's own compiler's word, any that writes DWARF debug
information; the loops are read from the project's C and C++ files (up to
4,000 of them, else those of the file's folder), through the functions an
element is given to. Loops over a `std::vector`, `std::array`, span, C array
or pointer count, by index, by iterator or `for (auto& p : ps)`. One that
looks its index up (`ps[order[i]]`) or follows an array of pointers takes its
elements in no order, and brings in all of an element's lines for each.

"Convert the struct to another layout…" (`\Cya`) lists them, and shows the
one chosen as a change to look over: untick what is not wanted, and
Cmd+Enter (Ctrl+Enter on Linux) makes it; one undo takes it back.

| Layout | What changes |
|---|---|
| Another order | the fields, each with its comments; values given by their places (`{1, 2}`) follow them, in C by name (`.id = 1`) |
| In several arrays, a `std::vector` | a type is written after the struct (`ParticleArrays`), with `size`, `push_back`, `resize`, `get`, `set` and the like; `ps[i].x` becomes `ps.x[i]`, a `for (auto& p : ps)` goes by index |
| In several arrays, a C array | `struct S ps[N]` becomes a struct of arrays in place; one that is used in a way blit can't follow stays as it is |

Where blit can't make a change that means the same, it says why and changes
nothing (a structured binding, for another order; a template, bit fields, a
base or private fields, for several arrays). A use of a `std::vector` it
can't follow (an iterator, `std::sort`, an element given on by reference) is
left as it is, does not compile until it is changed by hand, and is listed
once the rest is made. Code that takes the struct as bytes (`fwrite`,
`memcpy`, a cast) compiles as before and means something else in another
order: the page and the preview name it.

The numbers are a count, not a measurement: they hold for arrays larger than
the caches, take every loop to run as often as the others, and leave out what
the processor fetches ahead by itself. Held against a benchmark
([bench.py](../tests/datalayout/bench.py): four loops over the layouts as
blit converts them, GCC 16 at `-O2`), they came within 0.07 lines an element
of the misses Valgrind's cachegrind counted, and in the same order, for lines
of 64 and of 128 bytes. On a Xeon with lines of 64 bytes the loop that goes
through all the elements and uses six fields took, in one run, 8.5 ns an element as
written, 7.2 in two arrays and 2.0 in an array for each field, the order
predicted (1, 0.63 and 0.38 lines). No processor with lines of 128 bytes was
timed. blit's layouts come from
[layoutplan.cpp](../src/editor/layoutplan.cpp), any other compiler's or
processor's structs through the same debug information.

## C++20 modules

Module units (`.cppm`, `.ixx`, `.mpp`, `.cxxm`, `.ccm`) are C++ to the
editor. "Show the C++ module graph" (`\CU`) reads every source's module
declaration and imports (`export module math;`, `module math:ops;`,
`module math;` for an implementation unit, `import :ops;` as the module's
own partition) and lists each module with its interface, partitions and
implementation units, linked, and the files that import it; then any
cycle between modules (which the build cannot order) and any import no
unit in the project declares. `import std;` is said to need C++23 and a
standard library that ships it. "Go to the imported module" (`\CO`) opens
the interface the import at the cursor names, on another machine too
(looked for there, with `find` and `grep`). The project's dependency
model counts imports as it counts includes, so "Run the tests the change
touches" and the architecture views follow a module's importers. Where the
compile database builds modules (CMake's `.modmap` files, `-fmodule-file`,
a module unit's entry) and clangd is 19 or newer, clangd is started with
`--experimental-modules-support`, so that it understands the imports;
an older clangd is started as before. (Tested against a project clang 21
and CMake 4.2 build; clangd itself was not run with it here.)

## Profile-guided optimization and BOLT

"Build with profile-guided optimization (PGO, BOLT)" (`\CP`) takes the
run configuration's program, if a CMake build makes it, and in
`build-pgo` beside the source: builds it as it is in Release (the
baseline); builds it instrumented (`-fprofile-generate`) and runs it once
with the configuration's arguments as the training workload; builds it
again with the profile (`-fprofile-use`: clang's `.profraw` merged by
`llvm-profdata`, the compiler's own, else the `PATH`'s, else Xcode's;
GCC's `.gcda` read in the same build folder, built
again); and on Linux, where `llvm-bolt` is installed, has BOLT instrument
that binary, runs it, and lays it out by what it saw. Each is timed on the
same workload (three runs, the median), and a page compares them against
the baseline. The compilers and generator are the build's own, from its
CMakeCache.txt. (Tested with GCC 16 and clang 21; BOLT was not available
to test.)

## MISRA C

**Check the packages for known vulnerabilities** (`\ x v`) runs
`osv-scanner` over the project, which reads every lockfile it knows
(requirements.txt, poetry.lock, uv.lock, package-lock.json, Cargo.lock,
go.sum and others) and asks OSV's database; without it, `pip-audit` over
the project's requirements files (else its pyproject.toml), which asks
PyPI's. A pinned requirements file is checked as it is; one with ranges is
resolved by pip-audit first. Each advisory is a row of the Problems tab
at the line that names its package, with its CVE, its severity and the
versions that fix it, and a page lists them by package, each linked to its
page on osv.dev. One of high or critical severity (a CVSS score of 7 or more)
is an error, the others are warnings; pip-audit gives no severity, so its
are all warnings. Both need the network. (pip-audit's report is a real one's;
osv-scanner's is the shape its documentation gives, not yet checked
against a run.)

An advisory with no fix yet, or one that does not concern the project, is
accepted from its row: **Accept the secret or the advisory…** (`\ x a`, or
*Accept it…* in the row's menu) asks why, and until which day (90 days on,
unless you say another). It is then one of the project's [accepted
findings](#accepted-findings), for both tools, whichever of its names each
gives it. It leaves the Problems tab, and the page lists it apart, under
*Accepted*, with the reason. After that day it is listed again.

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
says. If cppcheck itself fails (a database it can't read, say), the page
says that first, with its reason.

**Check this file against MISRA C (cppcheck)** (`\ x X`) does the same for
the file in front, and lists only what is found in it: all that the
project's check finds there, the rules that hold the project's files
against each other too (an unused type or macro, a name two files give to
different things, a function only one file uses). So the project is read,
but cppcheck keeps what it has read in a folder of the project's own in
blit's cache. The first check takes as long as the project's, and a later
one, of any file, reads only the files that changed, or whose headers did.
All are read again after a check that did not finish, and when
compile_commands.json, the rule texts, the suppressions, cppcheck itself or
the list of headers has changed. The project's check always reads them all,
which also makes the kept ones new. Two checks of one project take turns.

A file that the project's check does not read is read alone: one with no
command in compile_commands.json, one of a project that has none, or a
source in a vendor folder. Its page says so, and that the rules across
files could not be judged for it.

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

## CERT C and C++

**Check the code against CERT C and C++** (`\ x E`) runs clang-tidy and
cppcheck, whichever are installed, over the project's own sources as a
build compiles them (its compile_commands.json, found as for
[MISRA C](#misra-c); without one, every C and C++ file with the usual
include folders). **Check this file against CERT C and C++** (`\ x e`)
does the same for the file in front. Vendor folders and builds are left
out.

Each finding is in the Problems tab under its rule in
[SEI's CERT standard](https://wiki.sei.cmu.edu/confluence/display/seccode)
(`ARR30-C`, `ERR61-CPP`), whichever tool found it; what both find is one
problem. A page then lists every rule of the standard: those broken, with
what each asks, how many times and where first; those a tool looked for
and found nothing; and those no tool here looks for, which are for whoever
reviews the code. Neither tool is a certified checker, and a rule that was
looked for can still be broken in a way the tool does not see.

What each tool's checks mean in CERT's terms is a table in
src/editor/certrules.cpp, so another checker is another table.

## Rules of the project's own

**Check the code against its rules (semgrep, ast-grep)** (`\ x R`) runs the
rule files the project keeps, for any language
[semgrep](https://semgrep.dev/docs/writing-rules/overview) or
[ast-grep](https://ast-grep.github.io/guide/rule-config.html) reads.
[Opengrep](https://github.com/opengrep/opengrep) runs semgrep's rules where
semgrep isn't installed. Rules are read from:

- `.semgrep.yml`, `semgrep.yml` and every `.yml` or `.yaml` in `.semgrep/`;
- every one in `.blit/rules/`, semgrep's and ast-grep's side by side;
- the folders ast-grep's own `sgconfig.yml` names;
- the folder `rules/` beside your init.lua, for every project;
- the files and folders in `blit.opt.check.rules`, for rules several
  projects share:

```lua
blit.opt.check.rules = { "~/src/semgrep-rules/c", "tools/rules" }  -- (from the project's folder, unless / or ~ begins it)
```

A rule is a few lines:

```yaml
rules:
  - id: no-atoi
    pattern: atoi(...)
    message: atoi cannot say that it failed; use parse_int()
    languages: [c, cpp]
    severity: ERROR
```

**Check this file against the project's rules (semgrep, ast-grep)**
(`\ x P`) runs the same rules over the file in front alone.

Each finding is a problem under the rule's id, and a page lists them by
rule with the file each rule is from, and names a rule file that could not
be read or a tool that is missing. An `sgconfig.yml` with
`customLanguages` has ast-grep load libraries from the project, so blit
asks whether you trust the folder first.

Nothing is sent over the network by either check, nor fetched: a shared
rule set is a folder you have downloaded, never a name in a registry.
semgrep runs with its metrics and version check off and without its token,
and every tool runs with proxy settings that lead nowhere.

## Waiving a finding

**Waive the rule's finding…** (`\ x W`) waives the finding picked in the
Problems tab, or the one on the cursor's line, and asks why it is
accepted. There are two ways:

- *On this line*: a comment with the reason, then the words that each tool
  that found it reads, on the lines before it:

  ```c
      // Waived: the buffer has a spare byte
      // cppcheck-suppress arrayIndexOutOfBounds ; NOLINTNEXTLINE(clang-analyzer-security.ArrayBound)
      line[64] = 0;
  ```

  This works for MISRA findings too.
- *In the whole file*: an entry of the project's [accepted
  findings](#accepted-findings). Before it is written, blit shows the line
  and how many findings it is for now, and asks whether it is for the
  project or for you alone.

What is waived leaves the Problems tab at once, and the page counts it with
its reason.

## Accepted findings

What a project accepts of its checkers' findings is kept in
`.blit/accepted.txt`, with the code: a line each, with the reason.

```text
# blit accepted findings, version 1
rule no-atoi src/tools/*.c: these read only our own files
rule ERR33-C tests/** until 2027-06-30: the new logger says it
crossing cfg.mode_a -> filter.mode_b: written once, before clk_b runs
reset top.rst_n in clk_b: the board's supervisor lets it go in step
message Synth 8-3331 "u_debug": the debug port is left open on purpose
secret aws-access-key-id tests/keys.py 0123456789abcdef0123456789abcdef: made up for the tests
advisory GHSA-462w-v97r-4m45 jinja2 until 2027-06-30: no template here is a user's
```

- `rule RULE PATH`: a [rule check's](#rules-of-the-projects-own)
  finding. In a path, `*` is any run of characters in a name and `**` any
  number of folders.
- `crossing FROM -> TO` and `reset NAME in CLOCK`: a [clock-domain
  problem](hdl.md#clock-domains).
- `message ID` or `message ID "WORDS"`: a [Vivado
  message](fpga.md#vivados-messages).
- `secret RULE PATH HASH`: what looks like a [secret](git.md#secrets-before-a-commit)
  and is none. The hash is of its text, which is never written; blit writes
  the entry for you.
- `advisory ID PACKAGE until DAY`: a package's known vulnerability, by any of
  its names (GHSA, PYSEC, CVE). It needs its end date: without one it accepts
  nothing.

`until 2027-06-30` before the colon ends an entry after that day; typed at
the end of a reason, it does the same. A line with no reason accepts
nothing. An entry you keep for yourself is in the same form, in blit's own
folder on your machine and not in the project.

**Show the accepted findings** lists them all in a table, to sort and
filter as any other: the checker, the rule, where, the reason, the end
date, whether it still matches and where it is kept; Enter goes there. It
also has the marks that other tools read for themselves, which stay where
those tools read them: Verilator's `.vlt` files and `lint_off` comments,
cppcheck's `cppcheck-suppressions.txt` and `cppcheck-suppress` comments,
clang-tidy's `NOLINT`, semgrep's `nosemgrep` and ast-grep's
`ast-grep-ignore`. Their reason is what the comment says after the mark, or
the comment right before it.

An entry that matches nothing any more is a problem itself, in the Problems
tab under *Accepted findings*, and so is one that has ended or has no
reason. blit says so only after a check that looked for it: a rule check of
the whole project, the design's clock domains, a run of Vivado that ended
well and wrote messages of that kind, a lint by Verilator (run a second
time without the `.vlt` files), cppcheck's own word on its suppressions, a
scan for secrets (which looks in the file an entry names, by blit's own
rules), or a check of the packages (by pip-audit, of those it looked at).
clang-tidy, semgrep and ast-grep do not say which of their comments are
still needed, nor does Verilator of its comments: the page has
"Unknown" for those.

Three older files are read as they were: `.blit/rule-waivers.txt`
(`RULE PATH: reason`), `.blit/cdc-waivers.txt` and `.blit/messages.txt`.
**Move the older waiver files into one** takes their entries over, with
their comments, asking first. A line with no reason stays where it is. A
blit before this one does not read `.blit/accepted.txt`.

## Contracts and thread rules

**Show the contracts and thread rules** (`\ x K`) gathers what the project's
C and C++ functions ask of their callers into one table: preconditions,
postconditions, errors, and which locks and threads they need. The calls that
break a rule are listed above the table and in the Problems tab. **Show this
file's contracts and thread rules** (`\ x i`) shows only the rules and the
broken calls of the file in front; its calls into other files are checked too.

The rules come from:

- C++26 contracts: `pre(...)`, `post(...)`, and `contract_assert` at the top
  of a body.
- Annotations: clang's (`GUARDED_BY`, `REQUIRES`, `ACQUIRE`, `EXCLUDES`, with
  or without a project's prefix, and as `__attribute__`) and the Linux
  kernel's (`__must_hold`, `__acquires`).
- Attributes: `noexcept`, `[[nodiscard]]`, `nonnull` and the like.
- Assertions at the top of a body, `assert`, `CHECK`, `configASSERT` and
  others.
- Comments: "Caller must hold mu_", "Call only from the main thread", "Not
  from an interrupt", "count must be at least 1", "guards head_ and tail_",
  and Doxygen's `@pre`, `@param`, `@throws`, `@retval`.

What is reported:

| Code | A call that |
|---|---|
| contract-precondition | passes a value that a precondition rules out, a number, a named constant or `nullptr` |
| contract-lock | needs a lock that is not held there, or must not have one that is; also guarded data used without its lock, and two locks taken in the wrong order |
| contract-thread | is only for one thread, and runs on another or in an interrupt |
| contract-error | can throw out of a `noexcept` function, or drops a result that must be used |

A missing lock is looked for in the callers first: a function that is only
ever called with the lock held is fine. A finding marked "worth a look" on
the page, a note in the Problems tab, may be fine for a reason that can't be
seen: another object's lock is held, or not all callers are known.

The code is read by its words, not compiled, so it needs no build and works
on code that doesn't compile yet. In return, a call whose object has a type
that isn't seen is left alone, and the page counts those. It proves nothing:
no finding doesn't mean that there is no race. Folders of other people's
code (`third_party`, `Drivers`, and so on) and build folders are left out.

`// NOLINT(contracts)` on a line, or `// NOLINTNEXTLINE(contracts)` before
it, waives what is found there. Which globals interrupts and tasks share, with
no rule written down, is
[another report](embedded.md#which-interrupts-and-tasks-share-which-globals).

# Code: language servers, highlighting and search

What blit knows about the code: language servers, syntax highlighting, the side panel, finding files and text, and the project's shape (coupling, structure and stale docs).

On this page:

- [Language servers](#language-servers): [The project's environment](#the-projects-environment) · [Problems](#problems) · [Completions, hover and documentation](#completions-hover-and-documentation) · [Going to definitions and references](#going-to-definitions-and-references) · [Renaming, formatting and fixes](#renaming-formatting-and-fixes) · [Hints, lenses and colours](#hints-lenses-and-colours) · [Which server for which language](#which-server-for-which-language) · [TOML and YAML against their schemas](#toml-and-yaml-against-their-schemas) · [Servers beside the file's own](#servers-beside-the-files-own) · [What the servers do not do](#what-the-servers-do-not-do)
- [Syntax highlighting](#syntax-highlighting): [Brackets and quotes close themselves](#brackets-and-quotes-close-themselves) · [More carets than one](#more-carets-than-one) · [A name's case, and text transformed](#a-names-case-and-text-transformed) · [Columns: aligning, sequences, sums](#columns-aligning-sequences-sums) · [Tables and matrices](#tables-and-matrices) · [Generated tables and test data](#generated-tables-and-test-data) · [Snippets](#snippets) · [Postfix templates](#postfix-templates) · [Documentation comments](#documentation-comments) · [Folding and the scroll bar's marks](#folding-and-the-scroll-bars-marks)
- [Finding files and text](#finding-files-and-text): [Pinned files](#pinned-files) · [Which files](#which-files) · [Vendored and generated code](#vendored-and-generated-code) · [The quickfix list](#the-quickfix-list) · [Structural search](#structural-search) · [Results as a tab](#results-as-a-tab) · [No system file dialogs](#no-system-file-dialogs) · [TODOs](#todos) · [Patterns and their limits](#patterns-and-their-limits)
- [Side panel](#side-panel)
- [The project's shape](#the-projects-shape): [What a file changes with](#what-a-file-changes-with) · [The dependency structure matrix](#the-dependency-structure-matrix) · [The architecture against its sketch](#the-architecture-against-its-sketch) · [Rules checked as you type](#rules-checked-as-you-type) · [What to cut to break a cycle](#what-to-cut-to-break-a-cycle) · [What each module shows to the others](#what-each-module-shows-to-the-others) · [Long refactors, step by step](#long-refactors-step-by-step) · [The hotspot map](#the-hotspot-map) · [Docs that stay true](#docs-that-stay-true)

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

### Several folders, their own servers

In a session of several folders ("Add a folder beside the project…", see
[Several folders in one session](editing.md#several-folders-in-one-session)),
each folder's files have its own servers. The first folder's are the
settings', as always. One added beside it has init.lua's, with what its
own `.blit/init.lua` and `.blit/local.lua` set under `blit.opt.lsp` over
them: a firmware folder can turn a server off or set one up of its own
(`blit.opt.lsp.servers.clangd = { enabled = false }`). Those files are
not run for this: only their `blit.opt.lsp` settings are read, in a Lua
with nothing else of blit's, and only once the folder is trusted (see
[Trusting a folder](plugins.md#trusting-a-folder)). Saving a change to
them starts that folder's servers again, with it, when a file is next
opened or closed. clangd for a folder reads that folder's compile
database (its CMake configuration's, else its own
`compile_commands.json`), and verible and slang-server are given that
folder's own file list (found in it as in the first folder).

### The project's environment

A project's servers, its debugger, its
notebook kernel, its terminals (and the tasks, runs and tests run in
them), the finding of its tests and the profiler's runs are started with
what the project's folder adds to a login shell there, asked once a folder (by your shell, `$SHELL -lc`, on
the machine the folder is on) and kept; a PATH it puts folders before or
after is those around blit's own. What it adds comes from
`.blit/env`, a shell snippet blit
sources there (`module load rocm`, `export CUDA_HOME=...`) once you trust
the folder, and as it was then (see Trusting a folder in plugins.md), direnv's
`.envrc` as direnv allows it (`direnv allow` is its own trust), and mise's
tools and variables as mise trusts its file, and its
[Spack environment](build-and-test.md#spack-environments). The project's folder is the
nearest one up with `.blit`, `.envrc`, `mise.toml`, `.tool-versions`,
`spack.yaml` or `.git`. A server is looked for on that PATH first, so a clangd or a ruff
that direnv or mise puts there is the one used. A file waits for its
project's environment before its server starts, three seconds at most (thirty
for Spack's, which is slower to answer); one started without it starts
again once it has come.
It is asked again by itself when it could not be had (after half a minute,
then twice as long each time, half an hour at most), and
again when one of those files changes (an `.envrc` edited,
then allowed, a `mise.toml`, a `.env`, a `spack.yaml`): what starts next has the new one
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

A server that stops by itself (a crash, or out of memory) is said to
have stopped, with how ("clangd stopped (Segmentation fault)"), and is
started again after a moment, its files opened on it again: half a
second, then one, two and four. If it stops five times in three minutes
it is not started again for that project (other projects keep theirs),
the bottom line marks it ("· clangd (stopped)"; a click starts it again
or shows its log), and the message has a Restart button. A server that
would not start is marked "(would not start)" in the same way, and
another server for the language is tried for that project.
**Restart this file's language server** starts the front file's server
again alone, the others left as they are.
**Stop or start a language server…** (`\ xS`) lists the servers running,
the front file's first, to stop one that uses too much of the machine: no file
of that project has it, marked "(stopped)" as above, until you start it again
from the same list, the message's Start button or the mark on the bottom line,
or blit starts its servers anew (a change to their settings, another run).

What a server says to you, an error or a warning (a configuration it
cannot use, a workspace it cannot load), is shown as a message, each
once; its other messages go to its log. A question it asks comes with
its answers as a button (or a list to choose from).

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
this machine, with `blit.opt.panel.watch` on in Settings. On Linux that is the
folders the tree has read (a folder made in one is looked into as it is
made); on a Mac, every folder under it.

![clangd: a completion list, a problem underlined, inlay hints and colours from the server](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/lsp.png)

### Problems

![the Problems tab: clangd's errors and warnings in each file, one with the places it relates to](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/problems.png)

- **Problems** get a wavy underline in the colour of their kind (error,
  warning, information, hint). The line the cursor is on shows its first
  error in words at its end. That note is left out while you type (in
  Insert mode, and for a moment and a half after a key typed), since it
  would change with every key. When the note doesn't say everything (the
  line has several problems, only warnings, or a message longer than the
  room there), the line's problems are shown in full under it, except
  while typing or when another box is open. Resting the mouse on an
  underline, or Cmd+I with the cursor there, shows all of it. Code a
  server says is not needed (an unused import or variable, from pyright,
  Ruff or clangd) is drawn faded rather than underlined when it is a
  hint, and deprecated code (a problem saying so, or the server's colours
  marking it) is struck through, in the completion list too. Where a
  problem names a page explaining its rule (Ruff's, clang-tidy's), Option+Enter
  offers to open it.
- **clangd without a compile command.** When a C or C++ source clangd has
  isn't in the `compile_commands.json` clangd would find (beside it, in a
  folder above, in a build folder, or the one `.clangd` names), or there
  is none, blit says so once, since clangd then guesses the file's flags.
- **Every file's problems.** The Problems tab of the
  [side panel](#side-panel) lists every file's, and F8 / Shift+F8 go
  through them, less what its [filter](#side-panel) hides. What the server relates to a problem (its
  `relatedInformation`: clangd's notes, such as the candidate a call did
  not match or where a template was instantiated) shows under it there,
  as a build problem's notes do, and under its message in the hover. A
  light bulb in the line numbers marks a problem the server has a fix for.

### Completions, hover and documentation

- **Completions** appear while typing and narrow as more is typed; the
  letters that matched are picked out, and the selected item's type and
  documentation show beside the list (asked of the server as it is
  selected, from one that sends its list without them). An item that needs something added
  elsewhere, such as an import, adds it; where the server says where it
  is from (the module an auto-import takes it from), each row says so.
  Where no server completes the file (none for its language, none
  installed, `blit.opt.lsp.enabled = false`), the list is made of the words of
  the file, the nearest to the cursor first, then those of the other open
  files of its language with each file's name, and one's own snippets for
  the language (`blit.snippet`, see Snippets), which go in with their
  stops. In code it comes from the third letter of a word typed; in plain
  text and Markdown only on Ctrl+Space, since Return there ends a line.
  `blit.opt.editor.word_completion = false` leaves it out.
- **Postfix templates**: `expr.if`, `expr.for`, `expr.ret` and the like,
  offered in the same list after a dot and put round the expression before
  it ([Postfix templates](#postfix-templates)).
- **Hover**: rest the mouse on a name (or press Cmd+I) for its type and
  documentation, above the line or below it. Its kind is quiet and its
  name bold in the colour the editor gives that kind of name; the
  declaration, types and parameters are in the code's colours, and the
  labels of the rest ("Type:", "provided by") quiet. One taller than the room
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
  after the Sphinx documentation `blit.opt.docs.sphinx` names (below);
  a shell script's or a Makefile's in 1 then 8, Python's (its dotted name)
  with `pydoc` and the project's Python. ([Search the documentation…](#documentation-searched-all-at-once)
  finds a page among them all.)
- **Web pages in the Docs tab**: a documentation page's HTML is read into
  it (blit's HTML reader, on lexbor): the page's main part (its sidebar,
  navigation, header, footer and scripts left out), its headings, code
  blocks (in the page's language), lists, definitions and tables, its
  links made whole. **Open documentation at an address…** opens one (a
  `file://` page too), and a link followed elsewhere (in the Markdown
  preview, a PDF, a server's link, `gx` on an address) to a documentation
  host's page opens there: cppreference, docs.python.org, NumPy's,
  PyTorch's, ROCm's, Espressif's, Khronos's registry, man7.org, Read the
  Docs and others, and those `blit.opt.docs.hosts` names in Settings. Such a page
  is fetched with curl and kept in blit's cache, so it opens again with no
  network. Enter on a link in the Docs tab follows it there; Shift+Enter,
  and a link to any other site, opens the browser. A link that is neither
  the web's nor mail's asks first, showing the whole address.
- **Python's library documentation**: `K` on a name of a package whose
  Sphinx documentation has an inventory (`objects.inv`: NumPy, SciPy,
  pandas, Matplotlib, PyTorch, and those `blit.opt.docs.sphinx` names as
  `"package=address"`) opens the name's page there (the inventory fetched
  once, then kept); in a notebook whose kernel is running, `K` documents
  the value the name has there (pydoc's, from the kernel); else pydoc's.
- **C and C++ libraries' documentation**: `K` on a C or C++ name looks in
  each inventory `blit.opt.docs.sphinx` names, in their order, as
  `"libuv=https://docs.libuv.org/en/v1.x/"` (the name before the `=` is
  yours to choose), and opens the name's page. The DevDocs sets and docsets
  come before it, the man pages after.
- **DevDocs**: **Download a DevDocs set…** lists DevDocs' sets (its
  `docs.json`) and downloads the one chosen into blit's cache (only then:
  nothing is fetched otherwise). From then on, with no network, its
  entries are among
  [Search the documentation](#documentation-searched-all-at-once)'s, `K` in C and C++ finds a
  name (`std::vector`, `printf`) in its C and C++ sets before the man
  pages, and its pages, links and all, are read from it. `blit.opt.docs.devdocs`
  names another place to fetch from (a mirror).
- **Signature help** appears after `(` and follows the argument being
  typed, through an inner call's `)` and onto the next line of an argument
  list; it closes when the server says the cursor has left the call.
  Option+Up and Option+Down (Alt on Linux) go through the overloads.

### Documentation searched all at once

**Search the documentation…** (`\sh`) looks in every kind of documentation
there is here, as you type, and lists what it finds as one list, the best
first. The right of each row says where it is from:

| | Source | What is searched |
|---|---|---|
| 1 | docsets | the names in the DevDocs sets downloaded ("Download a DevDocs set…") and in Dash's and Zeal's [docsets](files.md#docsets) |
| 2 | man pages | the names of those on the machine the file in front is on |
| 3 | PDFs | every page of [the document library](files.md#the-document-library), and its documents' names |
| 4 | project | the open folder's own documents (and those of the folders added beside it), by section: Markdown, reStructuredText, AsciiDoc, Org, Textile and wiki files, text files, a README or INSTALL with no ending |
| 5 | notes | every line of [your notes](notes.md), with their `tag:` and `path:` |

- **Every word typed must be there**, in any order and in either case. A
  name may be found anywhere in it (`print` finds `fprintf(3)`), and a
  word of its set or its kind counts too (`vector c++`). In a text, each word is the start of a
  word (in the PDFs and the notes, the last one is, and those before it are whole).
- **The best first**: a name that is what was typed (`printf(3)`), then one
  whose last part is (`std::vector` for `vector`), a heading that is, a
  document's or a heading's name with the words in it, then the texts with
  all of them. Later answers of one source count for less, so that a
  hundred names that start with the word do not hide the page about it.
  Of equals, the front file's language decides: C and C++ have man
  sections 3, 2 and 1 first, anything else 1 and 8, and a docset of the
  file's own language comes before the others. Documents in vendored
  folders (`blit.opt.search.vendor`) come after the project's own.
- **A source left out**: Option and its number (Alt on Linux) leaves one
  out, and brings it back; the bottom of the box says which are in and how
  many answers each has. It stays so until blit quits.
  `blit.opt.docs.search_without` in Settings names those to start without:

  ```lua
  blit.opt.docs.search_without = { "notes", "man pages" }
  ```
- **One chosen opens** in the Docs tab (a docset's page, a man page), at
  the PDF's page with the longest word found there, or at the line of the
  document or the note.

Each source is read in the background and kept, and answers by itself: the
first answers do not wait for the rest ("…" beside a source means it is
still being read). What has changed is read again each time the box is
opened. On another machine, the man pages and the project's documents are
that machine's; the docsets, PDFs and notes are this one's. Of a project,
at most 5,000 documents and 64 MB of them are searched, none larger than
1 MB; blit says when there are more. With nothing typed, the list has the
first few things of each source.

### Going to definitions and references

![the definition of step() peeked under the line that calls it](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/peek.png)

![the calls to step(), as a tree](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/calls.png)

- **Go to definition** with F12 or Cmd+click, and Ctrl+- to come back. A
  definition in another file opens that file. Several (an overloaded name,
  a virtual call) are listed to choose from; with none, a definition the
  syntax tree has in the file, else "No definition found", with the
  project searched for the name a click away.
- **Document links**: where the server marks a stretch of text as a link
  (an `#include`'s file, an address in a comment), Cmd+click on it (Ctrl+click
  on Linux) or Vim's `gx` follows it, rather than going to a definition. A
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
  project whose path is most like this one's. (That last search, and any
  for a file on another machine, is made on a thread: it opens when it is
  found, if this file is still in front.)
- **The file's outline** with Cmd+Option+O (Vim's `gO`): its classes,
  functions and the rest, nested, each with its kind, starting at the one
  the cursor is in. Typing narrows them, moving through them shows each,
  Enter goes there and Esc goes back. Without a server (or one that gives
  no outline) it is the definitions the syntax tree has.
- **Filter the outline by kind and visibility…** (`\cg`) lists the kinds
  (types; functions and methods; variables, fields and constants; other
  kinds, such as namespaces) and public, protected and private, each with a
  tick or an empty box. Enter turns one off or on and the list stays for the
  next; Esc is done, and "Show everything" ends the filter. The
  docked [Outline](editing.md#the-window) has the same as buttons. The filter
  is for every file until you end it or close blit, and holds for the
  outline's box, the docked Outline and the [minimap](editing.md#the-minimap),
  where the lines of what is left out are faint. What a symbol kept is
  inside stays, muted, so that you see where it is.
  Visibility is read from the text, by each language's own rules: C++'s
  and Ruby's sections (`private:`), the words before a name in Java, C#,
  Swift, Kotlin, TypeScript, Rust and SystemVerilog, Python's underscores,
  Go's capitals. In C and C++ a `static` function, or one in an unnamed
  namespace, counts as private. A package's own (Java's with no word, C#'s
  `internal`) counts as protected. Where the file does not say (a member
  defined in a `.cpp` whose class is in a header), the symbol is always
  shown.
- **The type hierarchy** (`\cy`, "Show the type hierarchy"): the type at the
  cursor with its parents (↑) and its children (↓) under it in one tree.
  Right on a parent opens its own parents, on a child its own children;
  Left closes a row and Enter goes to its type. clangd and gopls have one;
  for a server without (pyright, say), blit says that it has none.
- **The next read or write of a name**: "Go to the next read of this name"
  (`\cjr`), "Go to the previous read of this name" (`\cjR`), "Go to the next
  write of this name" (`\cjw`) and "Go to the previous write of this name"
  (`\cjW`) go through the uses of the name at the cursor in its file, round
  its ends, and say which one you are on ("Write 2 of 3"). The language
  server says which uses write the name; for one it says nothing of (every
  use, from some servers), the line's text does, as in Find references. A
  declaration with no value is neither. A server that does not find uses is
  named in a message.
- **The function's exits** (`\ce`, "Light the function's exits (on or off)"):
  every `return`, `throw`, `raise` and `co_return` that leaves the function
  at the cursor is lit, and Rust's `?`, with a count of each ("4 exits: 3
  return, 1 throw"). They follow the cursor from function to function until
  you turn them off. A lambda's exits are its own: put the cursor in it to
  see them. A `throw` inside a `try` whose handler takes anything
  (`catch (...)`, a bare `except:`) does not leave the function, so it is
  not lit. They come from the syntax tree, so they need the language's
  grammar and no server.
- **Calls and types**: "Show the calls to this function", "Show the calls
  from this function", "Show the supertypes of this type" and "Show the
  subtypes of this type" (the server's call and type hierarchies) list
  them as a tree in the find box, the first level opened. **Right** on a
  row asks for its level (▸ not asked yet, ▾ open), **Left** closes an
  open one or goes to the row it is under, Enter goes to the row's place:
  for a call coming in, the line where it calls; otherwise where the
  function or type is. clangd gives both hierarchies (its calls going out
  from version 20).
- **A symbol in the project** with Cmd+Option+P: every server for the
  project is asked (clangd and pyright in a pybind11 project, from either
  kind of file, or with no file open), again as the name is typed, their
  answers put together as they come. A kind and a colon first narrow it to that kind:
  `fn:` (or `function:`, `method:`) functions and methods, `type:`
  (`class:`, `struct:`) types, `var:` (`field:`, `constant:`) variables,
  `macro:` macros, `ns:` (`module:`) namespaces and modules (`type: Widget`).
  **Option+D** (Alt+D on Linux) leaves out symbols from outside the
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

### Renaming, formatting and fixes

![rename with clangd: step() becomes advance(), file by file](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/rename.webp)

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
  changes were found, none is made. Enter on one of the files shows the
  changes first, from that file on, to tick or untick
  ([below](#changes-looked-over-first)).
  While clangd knows only the open files, the count of changes ends
  `(open files only)`, and a name declared or defined in a file that is
  not open, or in a header, is not renamed (the bottom line says where):
  open that file, or wait for the index.
- **Formatting** with Option+Shift+F: the whole file, or the lines of the
  selection (Vim's `gq` with a motion, `gqq` for a line, or `gq` on a
  Visual selection), those lines alone even when the server can only
  format whole files. One undo takes it back. With `blit.opt.lsp.format_on_save`
  the file is formatted before it is written. The server is told the
  file's own indentation (as the bottom line shows it: 2 spaces, a tab),
  not how wide a tab is drawn.
- **Organize imports** and **Fix all in file** (in the command palette)
  make the server's action of that kind for the whole file (Ruff's,
  clangd's unused includes). `blit.opt.lsp.code_actions_on_save` names kinds made
  before each save, in order, ahead of formatting. A language can have a
  program of its own that formats it instead, reading the file on its
  input and writing it formatted, `{file}` in its words standing for the
  file's path. It formats the whole file, on the file's machine, and
  `blit.opt.format.on_save` runs it before the file is written (as
  `blit.opt.lsp.format_on_save` also does):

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
  formatted whole. With `blit.opt.format.changed_lines`, formatting on save
  (`blit.opt.format.on_save`, `blit.opt.lsp.format_on_save`) does the same, so that a file
  never formatted is not reformatted all over by a one-line fix:

  ```lua
  blit.opt.format.changed_lines = true
  ```
- **Fixes and refactorings** (code actions) with Option+Enter: a menu of
  what the server offers at the cursor or for the selection, fixes for the
  problems there first ([the order](commands.md#the-likeliest-first)). Choosing one makes its change or runs its command.
  A change to more than one file is shown first
  ([below](#changes-looked-over-first)). Option+Enter on an action shows its
  edit first whatever it changes, in the lists of "Refactor…" and "Add the
  missing #include" too; in the list of "Code actions, showing each edit
  first…" (`\cV`) Enter does.

### Changes looked over first

A rename, a code action, Replace in files and a file moved can change many
files. The preview shows all of it before any of it is made: one diff in a
tab, with a checkbox for each file and for each change, and two lines around
each. All of it starts ticked. With more than one file, a list of them comes
first, with how many changes each has; the preview opens on it.

It opens with:

- "Rename the symbol, showing each edit…" (`\cv`), or Enter on a file of
  F2's list;
- a code action, or a server's command, that changes more than one file;
- a C or C++ signature matched to its other side, or the missing one written
  ([Header and source in step](c-cpp.md#header-and-source-in-step));
- Option+Enter (Alt+Enter on Linux) in Search in files with Replace with
  open, or "Replace in files, showing each change first" (`\sY`);
- Enter on a file of the list offered after a move
  ([A file renamed or moved](#a-file-renamed-or-moved));
- `l` in the Notes window's Links tab, with mentions of a note marked
  ([Links between notes](notes.md#links-between-notes)).

| In the preview | |
|---|---|
| Tick or untick the change, or on a file's line the whole file | `x`, Space, or a click on the checkbox (`\cNt`) |
| Tick everything, or nothing | `a` (`\cNa`) |
| The next change, the one before | `]`, `[` (`]c`, `[c`) |
| The next file, the one before | `}`, `{` |
| Go to the place in its file; from the list of files, to that file's changes | Enter |
| Make the changes ticked | Cmd+Enter, Ctrl+Enter on Linux (`\cNm`) |

Changes that touch the same lines share a checkbox, and a file made,
renamed or deleted has one. What is unticked is left as it is. The rest is
made all or none and saved (a code action to one file alone is left for you
to save), as one change to files: "Undo the last change
to files" takes it back whole ([Changes to
many files at once](editing.md#changes-to-many-files-at-once)). If a ticked file has
changed since the preview was made, nothing is, and the bottom line names
it. A file that cannot be changed is listed as left out, with why. Closing
the tab changes nothing, and a server waiting for its edit is told so.

### A file renamed or moved

A file or folder renamed or moved in the Files tab (F2, a path typed, a row
dragged) or in a folder edited as text leaves the files that name it
behind. blit looks for them once the move is done, and offers to fix them:
the list says how many edits in which files. Enter makes them and saves the
files (an open file with changes of its own is changed in its tab, not
saved), Enter on a file shows the changes first
(as above), and Esc leaves them. "Undo the last
change to files" then takes back the move and the edits together.

- **`#include`s**, in C, C++, Objective-C, CUDA, HIP, OpenCL, shaders and
  device trees (`#import`, `#embed`, `__has_include` and header units too),
  Verilog's `` `include ``, and assembly's `.include` and `.incbin`. Those
  of other files that name what moved, and those the moved file makes
  itself. Each keeps its quotes or angle brackets and is named from the
  same include folder where it can be, else from the file's own folder.
  The include folders come from `compile_commands.json`; without one,
  blit goes by the paths. An include that still finds its file is left as
  it is, and so are those in comments.
- **Python's imports**, for a module (a `.py` file) or a package's folder,
  in the project's other `.py` files (the project: the nearest folder up
  with `pyproject.toml`, `setup.py`, `setup.cfg` or `.git`; virtual
  environments, caches and `build` passed over). What follows:
  `import pkg.old` and its uses (`pkg.old.f()`), `from pkg.old import f`,
  `from pkg import old` and the uses of `old`, and `from .old import f` in
  the same package; comments and strings are left as they are, and
  `import pkg.old as o` keeps `o`.
- **Links in Markdown and HTML** (`.md`, `.markdown`, `.mdx`, `.html`,
  `.htm`, `.xhtml`): to a document, a picture or a folder that moved, and
  those a moved document has itself. In Markdown, links, pictures, the
  `[name]: path` lines and HTML's tags; in HTML, `href`, `src`, `srcset`,
  `poster` and an object's `data`. A link keeps its `#heading`, its `./` and
  the way it was written (spaces as `%20`, or the path in `<>`); one that
  begins with `/` is from the project's folder. Web addresses, and what is
  in code or a comment, are left as they are. (In the notes folder a note's
  links have followed it already: [Notes](notes.md).)
- **What a language server says names it**: a server that wants to hear of
  files being renamed (TypeScript's, rust-analyzer and others) is asked
  before the move, and its changes, to imports mostly, are in the same list.
  It has five seconds; after that the file is moved without them.

This works on another machine too, for `#include`s and links. A build file that
lists the moved file by name is not changed.

### Hints, lenses and colours

- **Inlay hints**, with `blit.opt.lsp.inlay_hints`: parameter names before
  arguments and deduced types after names, in the quiet ink, between the
  characters on every line on show but the cursor's.
- **Reference counts**, with `blit.opt.lsp.reference_counts`: after each function,
  method, class and struct on show (as the syntax tree finds them), how
  many references the server finds to it, muted ("3 references", the
  definition itself not counted). They are asked for once typing has
  paused for a moment, a few at a time as their definitions come into
  view. Each keeps its count while you type (only a new or renamed
  definition is asked for), and all are asked again when the file is
  saved. A click on one lists those references, as Find references does.
  None are shown while clangd knows only the open files (they would count
  those alone), and all come once its index is built; none are asked
  while a server says it is busy (indexing). pyright, basedpyright, ty and
  pylsp search the whole project for each, so they are asked only when
  the settings set `blit.opt.lsp.reference_counts = true` themselves.
- **Code lenses**, with `blit.opt.lsp.code_lenses`: what a server says about a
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
blit.opt.sql.check = false           -- a .sql file's statements not checked by its database (on)
blit.opt.lsp.signature_marks = false -- no marks where a C or C++ declaration and definition differ (on)
blit.opt.lsp.code_actions_on_save = { "source.organizeImports", "source.fixAll" }  -- made before a save (none)
```

The server's colours use the theme's colour for what tree-sitter calls the
same thing (`type`, `blit.opt.variable.parameter`, `function.macro`, `module`,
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

### Which server for which language

blit knows how to start the servers for the languages it has built in, and
uses the first one for the file's language that it finds on `PATH` or in
`/opt/homebrew/bin`, `/usr/local/bin`, `~/.local/bin`, `~/.cargo/bin` or
`~/go/bin`. `blit --info FILE` says which. Nothing is downloaded or
installed unless you press Install on the message that names a missing one.

![a language server that is not installed, with Install on the message](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/install.png)

| Language | Servers, the first one found is used |
|---|---|
| C, C++, HIP, CUDA (told it as `cuda-cpp`) | `clangd` |
| Python | `pyright`, `basedpyright`, `ty`, `pylsp` (first the one the project is set up for: a `ty.toml`, `[tool.ty]`, `pyrightconfig.json`...); `ruff` beside |
| Rust | `rust-analyzer` (one for a whole Cargo workspace: [Rust](rust.md)) |
| TypeScript, JavaScript (with JSX) | `tsc` of TypeScript 7 or later, `vtsls`, `typescript-language-server`; the project's own in `node_modules/.bin` first ([TypeScript](typescript.md#errors-and-completion)) |
| CMake | `neocmakelsp`, `cmake-language-server` |
| JSON | `vscode-json-language-server` |
| TOML | `taplo` |
| YAML | `yaml-language-server` |
| Markdown | `marksman` |
| Shell | `bash-language-server` |
| Lua | `lua-language-server` |
| SystemVerilog, Verilog | `slang-server`; `verible-verilog-ls` (verible) beside |
| VHDL | `vhdl_ls` (rust_hdl) |
| Veryl | `veryl-ls` |
| Scala (SpinalHDL) | `metals` |
| LaTeX, BibTeX | `texlab` |
| Typst | `tinymist` |
| GLSL | `glsl_analyzer`, `shader-language-server` |
| WGSL | `wgsl-analyzer`, `shader-language-server` |
| HLSL | `shader-language-server` |
| Slang | `slangd` |
| Devicetree | `dts-lsp` |
| MATLAB | `matlab-language-server` (MathWorks'), with the MATLAB blit finds |

Tcl, Metal, assembly, linker scripts and Kconfig have none.

### TOML and YAML against their schemas

taplo is told to check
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
[installed](matlab.md#which-matlab). A MATLAB is heavy (about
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

### Servers beside the file's own

A server can have `roles`: what it is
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
- Option+Enter lists the actions of the file's own server and of each
  server beside it that is for `"actions"`, once all have answered; of two
  as [likely](commands.md#the-likeliest-first), its own server's first. Each is filled in and run by the server that offered it, and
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
blit.opt.syntax.grammars.go = { extensions = { "go" } }   -- (add repo and rev for colours too)
blit.opt.lsp.servers.gopls = {
  command = { "gopls" },
  languages = { "go" },
  roots = { "go.work", "go.mod", ".git" },
}
```

The server is told the language by that name, unless its `language_id`
says another (`cuda-cpp`, `csharp`, ...): one name for every
language it takes, or a table of them by language, the rest keeping
theirs. Without one, blit's one translation is `bash` to `shellscript`.

```lua
blit.opt.lsp.servers.svelte = {
  command = { "svelteserver", "--stdio" },
  languages = { "svelte", "sveltejs" },
  language_id = { sveltejs = "javascript" },   -- or language_id = "svelte" for both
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

### What the servers do not do

- Underlines and completions show in the split that has the keyboard; the
  other splits get hints and colours.
- A snippet in a rename's or a fix's edits goes in as plain text (a
  completion's keeps its tab stops).
- Inlay hints are not drawn on the cursor's line, and a click on a line
  with hints lands as if they were not there.
- A rename or fix that creates, renames or deletes a file does its edits
  and says what it left undone.

## Syntax highlighting

Files are coloured with [tree-sitter](https://tree-sitter.github.io) when a
grammar for their type is installed. The releases carry the grammars of
every language in the table below, built at the commits blit pins, so an
installed blit colours files from the start
([From the Releases page](install.md#from-the-releases-page)). A blit built
from its sources has none of its own; it fetches and builds them itself. A
grammar comes from its own repository on GitHub at a fixed commit, is
compiled with the system's C compiler, and is kept with its highlight query
under `~/.local/share/blit`. One installed there is used before the one a
release carries.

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
first time a language shows without colours, a message says so, with an
**Install colours** button. The bottom line says when a grammar is in (the
file is coloured then), or why it could not be. It needs `curl`, `tar` and a C compiler (`cc`), which
macOS has once the command line tools are installed.

blit knows where to get the grammars for C, C++, HIP, Python, JavaScript
and TypeScript, for what
the files around them are written in (CMake, Make, JSON, TOML, YAML,
Markdown, shell scripts and Lua), and for hardware, shader, GPU, firmware
and document languages. These are all of them, and the only file types
blit recognises by itself:

| Language | Grammar | Files |
|---|---|---|
| C, C++ (HIP, Objective-C and C++ too) | `c`, `cpp` | `.c`, an Objective-C `.m` (below); `.cpp`, `.cc`, `.cxx`, `.h`, `.hpp`, `.hh`, `.hxx`, `.c++`, `.h++`, `.ipp`, `.tpp`, `.tcc`, `.inl`, `.hip`, `.mm` |
| Python | `python` | `.py`, `.pyi`, notebooks |
| Rust | `rust` | `.rs` |
| JavaScript | `javascript` | `.js`, `.mjs`, `.cjs`, `.jsx`, a `#!` line for `node` |
| TypeScript | `typescript`, `tsx` | `.ts`, `.mts`, `.cts`, a `#!` line for `tsx`, `ts-node`, `deno` or `bun`; `.tsx` |
| CMake, Make, JSON, TOML, YAML, Markdown, Shell, Lua | `cmake`, `make`, `json`, `toml`, `yaml`, `markdown`, `bash`, `lua` | their usual endings and names |
| SystemVerilog | `systemverilog` | `.sv`, `.svh` |
| Verilog | SystemVerilog's | `.v`, `.vh` |
| VHDL | `vhdl` | `.vhd`, `.vhdl`, `.vho` |
| Veryl | `veryl` | `.veryl` |
| Scala | `scala` | `.scala`, `.sbt`, `.sc`, `.mill` |
| Tcl (with XDC and SDC constraints) | `tcl` | `.tcl`, `.tk`, `.tm`, `.xdc`, `.sdc`, a `#!` line for `tclsh` |
| GLSL | `glsl` | `.glsl`, `.vert`, `.frag`, `.comp`, `.geom`, `.tesc`, `.tese`, `.mesh`, `.task`, `.rgen`, `.rint`, `.rahit`, `.rchit`, `.rmiss`, `.rcall`, `.vsh`, `.fsh` |
| HLSL | `hlsl` | `.hlsl`, `.hlsli`, `.fx`, `.fxh` |
| WGSL | `wgsl` | `.wgsl` |
| Slang | `slang` | `.slang` |
| Metal | C++'s | `.metal` |
| CUDA | `cuda` | `.cu`, `.cuh` |
| Assembly | `asm` | `.s`, `.S`, `.asm` |
| PIO (an RP2040's state machines) | assembly's | `.pio` |
| Linker script | `linkerscript` | `.ld`, `.lds` |
| Devicetree | `devicetree` | `.dts`, `.dtsi`, `.dtso`, `.overlay` |
| Kconfig | `kconfig` | `Kconfig`, `Kconfig.*`, and the configurations made with it: `sdkconfig`, `sdkconfig.*`, `defconfig`, `*_defconfig` |
| MATLAB | `matlab` | `.m` (a MATLAB one), `.mlx` (shown as its code, read only) and `.mlapp` (its code, [to edit](matlab.md)) |
| LaTeX | `latex` | `.tex`, `.sty`, `.cls`, `.ltx`, `.dtx` |
| BibTeX | `bibtex` | `.bib` |
| Typst | `typst` | `.typ` |
| TableGen | `tablegen` | `.td` |
| SQL | `sql` (part of blit) | `.sql` ([run on SQLite and PostgreSQL](files.md#sql-files)) |
| HTTP requests | `http` (part of blit) | `.http`, `.rest` ([sent from the file](files.md#network-requests)) |
| Quint | `quint` (part of blit) | `.qnt` ([checked](specifications.md)) |
| TLA+ | `tlaplus` (part of blit) | `.tla`, and a `.cfg` that starts as TLC's do ([checked](specifications.md#tla)) |
| Alloy | `alloy` (part of blit) | `.als` ([checked](specifications.md#alloy)) |
| GCC machine description | `gccmd` (part of blit) | a `.md` in GCC's source (see [Compilers' definition files](compilers.md#colours)) |

A `.m` file is MATLAB's or Objective-C's, told apart by its first line:
Objective-C's starts with `//`, `/*`, a `#` directive or an `@` keyword,
or ends in a brace (`int main() {`); anything else (`% comment`,
`function y = f(x)`, `x = 1;`, an empty file) is MATLAB's. A file it gets
wrong takes its language from the status bar, as any file can.

Verilog, Metal and PIO use another language's grammar under their own
names (see `parser` below): installing one installs that grammar, and
none of them gets a server of that language. Each is installed when asked for,
as any grammar is; until then the status bar says `(no colours)` beside
the language. A file of any other type, a `.go` or a `.kt` say, opens as
plain text.

Any other language is added in init.lua: where its grammar comes from, and
which file endings are that language.

```lua
blit.opt.syntax.grammars.go = {
  repo = "tree-sitter/tree-sitter-go",     -- "owner/name" on GitHub
  rev = "v0.25.0",                         -- a commit or a tag
  extensions = { "go" },                   -- files ending in .go are Go
}
-- Two more fields when a grammar needs them: path, the folder in the
-- repository that holds src/parser.c when it is not the top, and inherits,
-- the languages whose highlight queries come before its own.
blit.opt.syntax.grammars.c = { extensions = { "h" } }   -- .h files as C rather than C++
```

The name (`go`) is the language's name everywhere in blit: a language
server's `languages` use it, and `blit --install-grammar go` gets the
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
the fence (`` ```python ``), which fold and match brackets as that
language does too ([a note's cells](notes.md#code-in-cells) have its other tools); SQL in a string that starts as a statement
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

**Expand the selection** (Ctrl+Shift+Cmd+Right; on Linux Alt+Shift+=) selects the smallest thing
the tree has around the selection or the cursor (a name, then the
expression it is in, the statement, the block, the function...), larger at
each press; in brackets, what is between them comes before the brackets
with it. **Shrink the selection** (Ctrl+Shift+Cmd+Left; on Linux Alt+Shift+-) goes back the way it
came. With Vim's modes on it is Visual mode. Without a grammar it is the
word, then its line, then the whole text.

**Breadcrumbs** under each split's tabs say where the cursor is: the
file's folders (from the project's) and its name, then the definitions it
is in, outermost first (`src › render.cpp › blit › Renderer › draw()`).
Too long for the split, the first folders give way to `…`. A click on a
folder or the name opens Go to file in that folder (Open, for a folder
outside the project); one on a definition opens the file's outline with it
chosen. **Sticky scroll** pins, over the
top of the view, the lines that open the scopes the top of the view is in
(a namespace, a class, a function, a loop: any block the tree has), five
at most, with their line numbers; a click on one goes to it. The
definitions are the tree's (any node whose type says it is a function, a
method, a class, a struct, a namespace and so on, and that has a body),
so both work for any language with a grammar, without a language server.

**Enter indents** without modes as Insert mode's does (see [Modal
editing](editing.md#modal-editing)): the new line starts as far in as the one it
leaves (at the text after the cursor, the blanks before that left out), in
a language whose blocks are known a level further after a line that opens
one, and a level out after Python's `return` and its kin. A closer typed at
the start of a line (`}`, `end`, `else`...) takes it a level out, when the
sign or blank after it, or Enter, is typed. A line left holding only blanks
is left empty. Enter is one step to undo, and so is a closer with its move;
with more carets than one, each indents its own line.

### Brackets and quotes close themselves

`(`, `[`, `{`, `"`, `'` and a
backtick typed put their closer after the cursor, when what follows is
nothing, a space or another closer (a quote not just after a letter, and
none in a string or a comment). Typing the closer steps over the one put
in, Backspace right after the opener takes both, and Enter between two
brackets opens an indented line between them. With text selected, the
two go round it. `blit.opt.editor.close_pairs = false` turns it off.

### More carets than one

Cmd+D selects the word at the cursor; again, it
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
puts a line at each, and anything else all of it at each. A completion
goes in at every caret with the same text typed by it, a snippet's stops
filled in at all of them together. Esc (or a plain
click) leaves only the caret you were at. The others are thin bars in the
cursor's colour, and the status bar says how many there are. Brackets
are not closed for you while there are several. With Vim's modes on, each
caret takes the command: `dw`, `A;`, `ciw`, a count, `.`, typing in Insert
mode; the matches Cmd+D adds are Visual mode's, so `c` changes them all.
What is not about a place runs once, at the caret you were at: the `:`
line, a search, `u` and Ctrl+R (after which one caret is left), macros.
Neovim's own keys for carets work too (see [Multiple cursors](editing.md#multiple-cursors)).

![the next matches added to the carets, all changed at once](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/carets.webp)

### A name's case, and text transformed

**Change the name's case (snake, camel, Pascal, kebab, upper)** (`\ E ~`)
writes the name at the cursor in the next case, each time it is run:
`foo_bar`, `fooBar`, `FooBar`, `foo-bar`, `FOO_BAR`, and round again to the
name as it was first written (`HTTPServer` comes back as that, not
`HttpServer`). A name of one word goes `count`, `Count`, `COUNT`. With
several carets, or a selection, every name there goes to the same case.

**Transform the text…** (`\ E T`) lists what can be done to text, each row
with what it would make, and a tab beside the file shows the change as a
diff as you move through the list. Enter makes it, as one undo step; Esc
leaves the text as it was. The list opens at the transform you used last.

- **Lines:** sorted (A to Z, Z to A, case ignored, by
  the numbers in them, shortest first), only the first of each kept, turned
  round, trimmed at their ends or on both sides, blank ones removed or made one.
- **Names and letters:** a name in any of the five cases; capitals, small
  letters, a capital on each word, or the two swapped.
- **Text:** its characters reversed; escaped and unescaped for a JSON or C
  string, or HTML and XML; escaped for a regular expression, quoted for the
  shell; to and from Base64, a URL's `%20` and hex. What is not in that
  encoding, or is not text once decoded, says so and is left alone.

They work on what is selected, at each caret by itself. With nothing
selected, names and letters take the word at each caret, text takes the
line at each, and lines take the whole file. With several carets on a line
each (or with part of a line selected at each), the ones on lines work on
those lines or parts among themselves: three selected arguments sort in
place. Files over 4 MB have no diff.

### Colours in code

A colour in the text has a bar under it in that colour: `#ff8800` and
`#f80`, `rgb()`, `hsl()`, `hwb()`, `oklab()` and `oklch()`, a style sheet's
`tomato`, `vec3(1.0, 0.53, 0.0)`, `{255, 136, 0}` and `0xFF8800`. A number
that could be something else (a mask, an issue's `#123`) has one only where
its line says that it is a colour. The hover over one (Vim's `K`, or the
mouse) gives it as hex, `rgb()`, `hsl()` and `oklch()`, and its contrast
with white, black and the colour it is paired with.

**Pick a colour…** (`\ E s c`) opens the picker on the colour at the cursor, or
the only one of its line. With none, Enter puts in a new one. The first row
is the colour in the way it is written now, and Enter writes that: hex keeps
its digits and capitals, `rgb()` its commas or spaces, floats their decimals
and suffix, and numbers that stay the same are left as they are. The other
rows are the same colour in other forms.

| Key | In the picker |
|---|---|
| arrows, `h` `j` `k` `l` | move in the part marked (with Shift, ten times as far) |
| Tab, Shift+Tab | the next part: the square, the hue, the opacity, the forms |
| `f`, `F` | the next form, the one before |
| `t` | type a colour, in any form |
| `c` | the contrast against a colour you type |
| `o` | eight hex digits read in another order (RGBA, ARGB, ABGR, BGRA) |
| Enter, Esc | write it, leave the text as it was |

The mouse drags in the square and the strips, and a double click on a form
writes it. Contrast is WCAG 2's ratio, with what it passes (AA, AAA, or AA
for large text): with the `background` in the same braces of a style sheet,
else with the colour beside it on the line, and always with white and black.

```lua
blit.opt.editor.colour_swatches = false  -- no bars under the colours (on)
```

### Symbols by name

**Insert a symbol by name…** (`\ E s s`) lists the characters of Unicode 18
and the icons of Nerd Fonts 3.4 as you type their names. A number (`U+2192`)
and TeX's name (`\rightarrow`) find one too. Enter puts it in at each caret;
in a tab that is not text to edit it is copied. With nothing typed, the ones
you put in last come first.

A symbol the font lacks is marked: "not in the font" where blit draws it from
another font on the machine, "no font has it" where it can only draw a box.

**Insert a math symbol by name…** (`\ E s m`) and **Insert a Nerd Font icon by
name…** (`\ E s i`) list only those, and Option+S (Alt+S) in the list goes on
to the next set. Chinese characters, Hangul syllables and others whose name
is only their number are not listed.

### Columns: aligning, sequences, sums

"Align the lines on…" (`\E:`) puts blanks before a sign until it is in one
column on every line that has it: on the lines selected or with a caret, or
with nothing selected those around the cursor up to a blank line. One
character is taken as it is, with the operator it is part of (`=` lines up
`=`, `+=` and `==` by their ends); anything longer is a pattern, as `/`
takes it. A comma or a colon with no blank before it stays against its
word, and what follows is lined up. Lines without the sign are left alone.
"Align the lines on every match of…" (`\E;`) does each one in the line, not
only the first.

"Fill the carets with a sequence…" (`\E#f`) puts a number at each caret,
in place of what it has selected: at every line of a Visual Block, or
before the first word of each line when lines are selected. It asks for a
start, then if you like a step, a base and a width:

| Typed | Put in |
|---|---|
| `1` | 1, 2, 3 |
| `0x10 4` | 0x10, 0x14, 0x18 |
| `0 5 hex 4` | 0000, 0005, 000a (`HEX`: in capitals) |
| `0 1 0b 3` | 0b000, 0b001, 0b010 |
| `001` | 001, 002, 003 |
| `8'h00 8` | 8'h00, 8'h08, 8'h10 |
| `1.5 -0.25` | 1.50, 1.25, 1.00 |

The base is 2 to 36, or `hex`, `dec`, `oct`, `bin`; written `0x`, `0b` or
`0o` it is put before each number.

"Add to the numbers selected…" (`\E#+`) and "Multiply the numbers
selected…" (`\E#*`) change every number in what is selected (a Visual Block
or a column of carets, for one column of several). With nothing selected
they take the column of the table or matrix the cursor is in, or the number
at each caret. The amount is worked out as the calculator does (`-1`,
`0x10`, `1 << 4`, `0.5`). Each number stays as it was written: hexadecimal,
binary and Verilog literals in their base, with their zeros in front,
capitals, digit separators and suffixes. If one result cannot be written so
(past 64 bits, or past the size of `8'hFF`), nothing is changed and blit
says why. "Sum the numbers selected" (`\E#s`) says their sum and lists it in
decimal, hexadecimal and binary; Enter copies the one chosen.

### Tables and matrices

With the cursor in a Markdown table, or in a matrix written in code, these
work on its row or column:

| | |
|---|---|
| Move the column left / right | `\E\|h` / `\E\|l` |
| Move the row up / down | `\E\|k` / `\E\|j` |
| Insert a column on the left / right | `\E\|H` / `\E\|L` |
| Insert a row above / below | `\E\|K` / `\E\|J` |
| Delete the column / the row | `\E\|c` / `\E\|r` |

A Markdown table (in a comment too) stays lined up if it was, by its
columns' alignment, and its header stays the first row. A matrix is
MATLAB's `[1 2; 3 4]` or a cell array, a list of lists in Python (NumPy's
`np.array([[1, 2], [3, 4]])`), JavaScript, TypeScript and JSON, braces in C,
C++, Java and Lua, or Rust's arrays. New cells are `0`, or an empty string
among strings. The way it is laid out is kept, and a comment after a row
goes with the row. Sizes in the declaration follow: `int m[2][3]`,
`std::array<std::array<int, 3>, 2>`, `Eigen::Matrix<double, 2, 3>`,
`[[i32; 3]; 2]`; for one that is a name, blit says to change it. Rows of
different lengths have no columns to edit, and one plane of a deeper array
in Python or Rust keeps its size (its rows and columns only move); blit
says so.

### Generated tables and test data

**Generate a table or test data…** (`\E#g`, or `:Generate RECIPE`) makes a
lookup table, a bit sequence, random numbers or UUIDs from one line, its
recipe, with no script to write. It lists recipes to start from; choose one
to change it, or type your own. A mistake is said under the line, with what
was typed still in it.

| Recipe | Makes |
|---|---|
| `table sin(2*pi*i/n) n=256 format=Q1.15 name=sine` | a sine, one turn of it |
| `table exp(-x*x/2) x=-4..=4 n=65 format=UQ1.15` | a formula over a range of `x` |
| `prbs7 n=16 format=u8 seed=0x7f` | pseudo-random bits, in words of 8 |
| `random n=64 format=i16 from=-1000 to=1000 seed=7` | random numbers, both ends among them |
| `uuid n=4 seed=7` | UUIDs (version 4) |

In a C or C++ file it goes in as an array at the cursor: on its line if
that is blank, else above it.

```c
// blit: generate table sin(2*pi*i/n) n=8 format=Q1.15 name=sine as=c
static const int16_t sine[8] = {
         0,  23170,  32767,  23170,      0, -23170, -32768, -23170
};
// blit: end
```

The comments keep the recipe with the data. With the cursor in it,
**Generate a table or test data…** asks with that recipe to change, and
puts the new data in place of the old. **Generate the file's data again**
(`\E#r`) makes everything in the file again from its recipes, and says how
much changed. The same recipe and seed give the same data. A recipe comment
typed by hand, with no data under it yet, is filled in too. Each is one
undo step.

What a recipe may say, each as `KEY=VALUE` with no blanks in it:

| | |
|---|---|
| `n` | how many values, up to 262144 (`n=1<<10` works) |
| `format` | `u1` to `u64`, `i1` to `i64`; fixed point as `Q1.15` (signed) or `UQ0.16`, the two numbers adding up to its bits; `f16`, `bf16`, `f32`, `f64`, and in 8 bits `e4m3`, `e5m2`, `e4m3fnuz`, `e5m2fnuz`. `i32` for a table unless said, `u32` for random numbers |
| `as` | `c`, `mem` (Verilog's `$readmemh`) or `plain` (a number a line) |
| `name` | the C array's name |
| `base` | `dec`, `hex` or `bin`; `as=mem base=bin` is for `$readmemb` |
| `at` | `as=mem`: the address the words start at (`@100`) |
| `note` | `no` leaves the comments out, `yes` puts them in plain numbers too, as `#` lines |
| `x` | a table: the range of `x`, `0..1` with its end left out or `0..=1` with it (`0..1` unless said) |
| `round` | a table: `nearest` (a half away from zero), `floor` or `zero` |
| `overflow` | a table, where a value does not fit: `saturate` holds it at the limit, `wrap` keeps its low bits, `error` stops |
| `seed` | the others: where they start. One left out is chosen and written into the recipe |
| `from`, `to` | random numbers: the least and the most |
| `order`, `invert` | a bit sequence: `msb` or `lsb`, the first bit's place in its word; `yes` turns every bit over |

**The formula** is worked out for each `i` from 0 to `n - 1`, as the
[calculator](files.md#numbers-and-the-calculator) does, with its functions,
except that `/` always divides exactly (`i/n` is a fraction). `1<<(i%8)`
walks a one, `i^(i>>1)` is a Gray code. Integers stay integers up to 64
bits; `u64` takes them as their bits. blit says the least and the most
value, and how many did not fit.

**Bit sequences** are `prbs7`, `prbs9`, `11`, `13`, `15`, `20`, `23`, `29`
and `31`, with the standards' polynomials, or one of your own up to `x^64`:
`prbs x^16+x^14+x^13+x^11+1`. The seed is the shift register's start (all
ones unless said). Some standards send PRBS15, 23, 29 and 31 inverted:
`invert=yes`.

**In a Verilog or VHDL file** the data is made as a memory file, in a new
tab to save beside the source. In a `.mem` file it goes in at the cursor.
Anywhere else it is plain numbers, without the comments. `as=` chooses
another form; one that does not belong in the file in front opens in a new
tab. In C, floats of 16 and 8 bits are written as their bits (`uint16_t`,
`uint8_t`), and the
array's types are those of `<stdint.h>`.

The random numbers are blit's own and the same on every machine. They are
for tests: anyone with the seed can make them (and the UUIDs) again, so
they are no keys. A formula's functions are the machine's, which can differ
in a double's last digit.

### Snippets

A language server's completion that is a snippet goes in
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

What goes in at a stop can be worked out by a function, such as the ports
of the module named at the stop before it: see
[Snippets that Lua fills in](plugins.md#snippets-that-lua-fills-in).

The body is in the servers' form: `$1`, `${1:default}` (with stops inside
it), `${1|one,two|}`, `$0`; variables (`$TM_FILENAME`, `$TM_SELECTED_TEXT`,
`$TM_CURRENT_LINE`, `$CLIPBOARD`, `$CURRENT_YEAR` and the rest of the
date, `$LINE_COMMENT`, `$BLOCK_COMMENT_START` and `$BLOCK_COMMENT_END` in
the file's language, `$WORKSPACE_NAME` and `$WORKSPACE_FOLDER`, `$UUID`,
`$RANDOM` (six digits) and `$RANDOM_HEX`, `${NAME:default}` where one has
no value); `\$` and `\}` for the
characters themselves. A tab in it is one level of the file's indentation,
and its lines after the first start as far in as the line it goes into.
"Insert a snippet…" lists those for the file in front; one chosen over a
selection has it as `TM_SELECTED_TEXT`. A trigger inside a longer word
does nothing.

### Postfix templates

Type the expression first, then what to do with it: `items.first().if`
becomes `if (items.first()) { }` with the cursor in its block. The templates
are in the completion list after a dot, with what each makes shown beside
the list. With a language server they come after its members, and one the
server has itself (rust-analyzer's) is listed once; with none they are
offered from the first letter typed. Tab takes one, and so does Return once
its name is typed whole or it is gone to in the list. One undo takes it back.

| Languages | Templates |
|---|---|
| C and C++ | `if`, `ifn` (if not), `fori` (by index), `while`, `switch`, `ret`, `assert`, `not`, `deref`, `ref`, `par` (in brackets) |
| C++ besides | `for` (over a range), `var`, `throw`, `print`, `move`, `cast` |
| Rust | `if`, `ifn`, `match`, `for`, `while`, `ret`, `let`, `letm`, `not`, `deref`, `ref`, `refm`, `some`, `ok`, `err`, `box`, `dbg`, `par` |
| TypeScript and JavaScript | `if`, `ifn`, `for`, `fori`, `while`, `switch`, `ret`, `const`, `let`, `throw`, `log`, `not`, `await`, `par`, and TypeScript's `cast` |
| Python | `if`, `ifn`, `for`, `fori` (with `enumerate`), `while`, `with`, `match`, `ret`, `var`, `raise`, `assert`, `print`, `not`, `len`, `await`, `par` |

One that makes a statement takes the whole expression (`a.size() == n.if`
is `if (a.size() == n)`) and is offered only where the expression is the
statement so far, not after `x =` or inside a call; Rust's `if` and `match`
go anywhere, as values do. The others take what the dot is on: `ok && a.b().not`
is `ok && !a.b()`. Brackets round the whole expression are left out where it
stands without them. No grammar is needed, and the line need not compile.

Your own, for these languages or any other, are made in `init.lua`, each a
snippet with the expression in it; one with the name of one of blit's takes
its place:

```lua
blit.postfix("ret", "co_return $EXPR;", {lang = "cpp", takes = "statement"})
blit.postfix("twice", "2 * $OPERAND", {lang = {"c", "lua"}, desc = "doubled"})
```

`$EXPR` is the expression, `$OPERAND` the same as part of a larger one: in
brackets where it has an operator (`2 * (a + b)`). `takes` is `"value"` (what
the dot is on; the default), `"statement"` or `"whole"` (the whole
expression, anywhere). `blit.opt.editor.postfix_completion = false` turns
them all off.

### Documentation comments

`/**` and Enter on the line above a C or C++
function writes its Doxygen block (`@brief`, a `@param` for each
parameter, `@return` unless it returns `void`); `"""` and Enter on the
first line of a Python def writes its docstring (its parameters, but not
`self` or `cls`; Returns where it is annotated or returns a value;
Raises where it raises), in Google style, or NumPy or Sphinx style with
`blit.opt.docstring.style = "numpy"` or `"sphinx"`; `%` and Enter on the
line after a MATLAB `function` line writes its help block (its inputs
and outputs). Each is a snippet: Tab goes from one place to type to the
next. "Document the function (Doxygen, docstring or help block)" (`\ c M`)
writes the one for the function at the cursor.

JavaScript, TypeScript, Java and Rust have theirs too, above the function,
its decorators, annotations or attributes with it. In the first three `/**`
and Enter writes it, in Rust `///` and Enter (where no `///` line is above):

- **JavaScript**: a JSDoc block, with a type to fill in for each `@param`
  (`[name]` for one with a default) and for `@returns`, there if the
  function returns a value. Functions, methods, accessors, and names given a
  function or an arrow.
- **TypeScript**: the same without types, since the code has them. With no
  return type written, what the body does decides.
- **Java**: a Javadoc block, with type parameters (`@param <T>`) and a
  `@throws` for each exception after `throws`. Methods, constructors and
  records.
- **Rust**: a summary, `# Arguments`, `# Returns`, and `# Errors` in its
  place for a `Result`; `# Safety` for an `unsafe fn`.

In JavaScript and TypeScript a function that throws has a `@throws`, and a
parameter taken apart (`{ a, b }`) is `param0`, by its place, as TypeScript
itself names it.

### Folding and the scroll bar's marks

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
search (`zM`, `zR`) do the whole file. "Fold or unfold every #ifdef
branch", "Fold or unfold every comment" and "Fold or unfold every function
body" (`\ E I`, `\ E C`, `\ E B`) do those of one kind: the first time they
fold, again they unfold, and other folds stay as they are. The branches
are any language's own (`#if` in C, `` `ifdef `` in SystemVerilog; a header's
include guard is left open), a comment has two lines or more (a Python
docstring is one), and function bodies need the language's grammar. Folding
changes no text, so Undo and `.` pass over it.

The blocks are the tree's: anything in brackets over three lines or more (the closing line stays), an
indented block, a comment of several lines, a `#if`; a file with no
grammar folds by indentation ("Fold every block" too). A folded line has `›` beside its number and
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

## Finding files and text

![Go to file narrowing the files as letters are typed](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/find.webp)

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
`blit.opt.search.preview = false` leaves the preview out. Where the box starts
with a line put there for you (a value to change, the history's last
search, the branch to rebase onto), it is selected: typing replaces it, an
arrow key keeps it to type onto, and Cmd+A (Ctrl+A on Linux) selects all
that is typed in any of the box's fields. (A script's `blit.ui.input`
default is typed onto, as Neovim's is.) The command search
lists the last five commands you picked first, then those you use most, with
nothing typed; with something typed, that order decides among matches as good
as each other ([how it is counted](commands.md#again-and-why)). Those with
each word typed as a word of their name come first, then as the start of
one, then with its letters at the starts of words; those that only have
the letters scattered, last.

### Filters and symbols

Some words filter what is listed instead of being looked for, in every list
blit has, together with other words (and `:120`):

| Typed | Lists |
| --- | --- |
| `ext:cpp`, `ext:cpp,hpp` | only files with that extension, or one of them |
| `!word` | what does not have `word` in it (`!test/` a folder, `!*.md` a glob) |
| `!ext:md` | what is not such a file |
| `@name` | the symbols of the file in front (Go to file, Search everywhere) |
| `#name` | the project's symbols, from the language server (the same two) |

The box's footer says what is filtered. In other lists `@` and `#` are
letters like any other; a folder or a glob goes by the files a line names
(a symbol's, in the list of symbols). With `@` or `#` first, the list becomes that of the
symbols and what follows narrows it; the sign taken away, it is files again.
With nothing to list, it says why (no language server, no headings).

In Search in files `!ready` and `a != b` are code, so only `ext:`, `!ext:`
and a `!` before a folder or a glob (`!test/`, `!*.md`) filter there: they
say which files, as In files does (Which files, below). With a pattern, or
with Replace open, everything typed is text. A backslash makes a filter an ordinary word
anywhere: `\ext:cpp`, `\!word`, `\@name`.

### Taking several

**Tab** marks the row chosen and goes on to the next, in Go to file, in
Search in files (where Tab goes to another field, as with Replace open,
Option+M does it) and in blit's lists that take several (the background
jobs to stop, the workspaces to delete, the messages to unmute).
**Option+M** (Alt+M on Linux) marks in all of them, and so does a click with
Cmd (Ctrl) held. Marking a marked row unmarks it. The marks stay as you
type something else, the footer counts them, and they go when the box is
shut. Enter then opens every file marked and Cmd+Enter opens them in the
split to the right; hits opened as a tab, and F4, take only those marked.
What deletes or stops something asks once, naming all it would take.

### Pinned files

**Option+0** (Alt+0 on Linux) pins the file in front,
or unpins it, and **Option+1** to **Option+4** go to the files pinned, in
the order they were pinned (with Vim's modes on, `g1` to `g4` too). Up to
four are pinned in each project folder (`blit.opt.pins.max` more: those
past the fourth have no key, and Go to file lists them), kept with its
session, and Go to file lists them first with nothing typed, each with its
key. "Edit the pinned files" (`\ f b`) opens them as a list, a path a
line: moved, taken away or added, then saved, the lines are the pins, as
harpoon's list is.

**Reopen the last finder** (`\ s u` with Vim's modes on, as Telescope's
resume) opens the last finder shut again as it was: Go to file, Search in
files, Search everywhere, the command search or a list of blit's own (a
symbol picker, a choice of instances), with what was typed and the row it
was on, so going back and forth between its results costs no retyping.

![Search everywhere: a file, a function and commands that have the word typed, each kind under its heading](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/everywhere.png)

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
`blit.opt.editor.line_numbers`). Tab goes to the next kind. Enter opens the file,
goes to the symbol, runs the command, or opens init.lua at the line that
sets the setting, with its value selected; a setting the file does not set
yet is added (the template's commented line made a setting, else a new
line at the end), and saving it applies it.

![Search in files: the lines that have both words](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/search.png)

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
letters in small letters, any other with a capital first or a small letter
first, as it has (`foo` to `bar` replaces `Foo` with `Bar` and `FOO` with
`BAR`). Words joined by `_` or `-` take theirs each, when what is typed has
as many (`foo_bar` to `baz_qux` replaces `Foo_Bar` with `Baz_Qux`). Each is in the command search too (**Find: whole
words on or off**, **Replace: keep each match's case (on or off)**).

**Option+L** (or `Sel` in the field) keeps finding in a file to what was
selected when the box opened: only the matches that lie in it whole are lit,
counted and gone to, and Enter and Cmd+Enter with Replace with replace no
other. The footer says which lines it is. It is off again the next time the
box opens. **Find: only in the selection (on or off)** (`\sB`) opens the box
that way, with Replace with, when it is shut.

**Option+Up** in any of these boxes, and in Go to file and Search everywhere,
brings back what you looked for there before, one search further back each
time; **Option+Down** comes forward again, to what you were typing. Each box
has its own, the last 50, and so have Replace with and In files. They are
kept on this machine from one run to the next, but for what looks like a
password or a token, unless `blit.opt.history.answers` is false. **Shift+Delete**
(Shift+Fn+Delete on a Mac's keyboard) on one just brought back forgets that
one, as it does an answer that Up brought back to a question of blit's; **Forget the
command counts and answers** empties them all.

**Cmd+Shift+F**, Search in files, finds text in files: the lines that have
every word typed on them, in any order, with the file and line number of
each. It opens with what was searched for last (or what is selected),
selected, so that typing replaces it; F4 and Shift+F4 then go to the next
and the previous hit without the box, and the bottom line says which ("Hit
4 of 37"). The words
are looked for as they stand, not as patterns; small letters match either
case, past ASCII too (`école` finds `ÉCOLE`), and one letter alone is not searched for. Enter opens the file at
that line with the cursor on the first of the words, and Ctrl-O (or
Option+Left) comes back. The search runs on several threads and shows what
it has found so far while it goes on; it stops at 100,000 lines (the list
is filled less often once it is long, so the box keeps up).

### Which files

**Option+G** shows a third field, In files, under what is
typed (Tab goes round the fields): globs, separated by spaces, that a file
must match, each with `!` (or `-`) in front for those it must not
(`*.cpp *.hpp !test/`). A name with no slash matches the file's name or any
folder's anywhere (`*.py`, `docs`); one with a slash is from the project
folder (`src/net/*.cpp`); a trailing slash means a folder and all in it
(`third_party/`). `**` as a whole part of the path is any folders
(`src/**/*.cpp`), and beside other characters the same as `*`, as git has
it. Option+G again goes back to what is typed, and the field
stays while it has something in it. **Option+S** goes round where to look:
every file, **the changed files** (those git says are changed, staged or
new), **the open files** (their text as it is in the tabs, changes not yet
saved included) and, after the file tree's **Search in this folder** (its
menu on a folder or a file), that folder. **Option+V** leaves vendored
code out (`blit.opt.search.vendor`, below) and files that say they were generated
(`@generated`, `DO NOT EDIT`, `Code generated ... DO NOT EDIT` in their
first lines). The footer says where it looks ("Changed files in ~/proj,
vendored code left out"), and the command search has each: **Search in
files: only some files (globs)**, **in the changed files**, **in the open
files**, **in every file**, **in a folder…**, **leave vendored code out,
or not**.

### Vendored and generated code

A file under one of `blit.opt.search.vendor`'s
folders (`third_party/`, `vendor/`, `external/`, `_deps/` and the like), or
one whose first lines say it was generated, opens read only: the status bar
says "vendored, read only" (or "generated, read only"), and typing in it
says why and changes nothing. The language server, git and saving work as
in any file. **Allow editing this vendored file** lets you change it until
it is closed (again: read only again).
`blit.opt.search.vendor_read_only = false` opens them as any other file.

### The quickfix list

Search in files' hits, once the box shuts or a hit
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
there, says where, and takes back what it did in every file. Done, it is
one change to files: "Undo the last change to files" takes it back whole
(editing.md). `:cfilter /pat/` keeps the entries whose text (or
file) matches the pattern, `:cfilter! /pat/` those that do not. Without
modes, the command search has **Quickfix: next entry**, **previous**,
**first**, **last**, **open the list**, **close the list** and **the
build's problems**.

### Structural search

**Structural search…** (`\ s a`) asks for an
[ast-grep](https://ast-grep.github.io) pattern (`foo($A, $B)`,
`if ($C) { return $R; }`) and runs `ast-grep` (or `sg`, its other name)
over the project: its matches are a results tab and the quickfix list.
**Structural replace…** (`\ s A`) asks for the pattern and a rewrite
(`bar($B, $A)`), shows the matches, asks "Rewrite 12 matches in 4 files?"
and then lets ast-grep rewrite them; open files are read again, and "Undo
the last change to files" puts them all back. Without
ast-grep on the PATH it says so, and how to get it.

Both look under the working directory (the folder the [side
panel](#side-panel) shows). Files a `.gitignore` leaves out are left out, as
are those a repository's own `.git/info/exclude` does (a linked working tree's
is its repository's), and so, whatever these say, are `.git`, `node_modules`, `target`,
`build`, `build-*` and compiled files; `blit.opt.search.ignore` adds more, in
`.gitignore`'s syntax. A search for text also passes over files that are
not text and files over 8 MB: how many text files were too large is said in the
box's footer ("1 file over 8 MB not searched"). UTF-16 with a byte order mark is text: it is
searched, and replaced in, as any other, and written back as UTF-16. The folder is read again in the background
when the box opens, if the last reading is more than 2 seconds old, the
window has come back to the front since, or the file tree has seen a
change; the list as it was is searched meanwhile, and again when the new
one is in (switching between names and text reads nothing).

#### Replacing in files

**Cmd+Shift+H** opens Search in files with a
second field, Replace with, or in Search in files adds it (again: takes it
away); Tab goes from one field to the other. What is typed is then looked
for as it stands, spaces and all (or as a pattern, Option+R), the count is
of matches, and each line
found shows what it is and, after an arrow, what it would become, the parts
that change lit. Cmd+Enter asks first, in the box: "Replace 37 hits in 5
files?" (Enter yes; anything else no). Option+Enter, there or before it,
shows each change first, to tick or untick
([above](#changes-looked-over-first)). A file open in a tab is changed
there, in one undo step, and saved; the others are read, changed and
written where they are, on another machine through its connection, so
that a build straight after sees the whole change. That goes on beside
your editing: with many files, or on a slow connection, the bottom line
counts them, and quitting waits until it is done. An open file that had
changes of its own is changed but not saved (they are yours to save),
and the bottom line names it. It says how it went: "Replaced 37 hits in
5 files", or "...; main.cpp changed, not saved (it has changes of its
own)". It is all or none: if one of the files cannot be changed (read
only, still loading, too large, not readable or writable), none is, and
the bottom line says which ("Nothing replaced, as 1 file cannot be
changed: ..."). Done, it is one change to files that "Undo the last change
to files" takes back whole, after a restart too (editing.md). (When a search has stopped at 100,000 lines, it asks for
a narrower one first.)

### Results as a tab

**Open Search in files' hits as a tab** (in the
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
changed in one undo step and saved, as above, all or none; the tab then
shows what the lines have become. If a line is no longer what the tab
lists (its file was changed since), nothing is replaced, and the bottom
line says which file: search again.

**Edit the results in place** makes the tab one to type in: change the
lines (leave their numbers, the headings and the rest as they are), and
save (Cmd+S, `:w`): each changed line is written to its file, a file open
in a tab changed there in one undo step and saved (unless it had changes
of its own), any other read, changed and written where it is. All or
none: if a file's line is no longer what the tab showed, or a file cannot
be written, none is, and the bottom line says which; a line added or taken
out in the tab is refused until it is put back. Either is one change to
files that "Undo the last change to files" takes back (editing.md). The command again makes the tab one for reading again, its keys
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

### No system file dialogs

Opening a file (Cmd+O), naming a new file when
it is first saved, and choosing a folder to work in (the side panel's
menu) all happen in the same box: a path is typed, starting from the
working directory, and what is in the folder typed so far is listed under
it, narrowed by the rest of what is typed. Enter on a folder goes into it
and Tab completes the row chosen; `..` is the first row, and `~` is the
home folder. Enter on a file opens it; a name that is not there opens a
new file of that name (or, when saving, is the name saved under: saving
over a file that is there [asks first](editing.md#a-name-that-is-taken)). To choose a folder, go into it and
take its first row, "Use this folder".

### TODOs

**Show the TODOs** (`\ f z`) finds the project's `TODO`,
`FIXME`, `XXX`, `HACK` and `BUG` comments (with `git grep` in a
repository, else `grep -r`, on another machine too) and puts them in the
quickfix list, titled with how many of each: a word counts only on its
own, in capitals, inside a comment (after `//`, `#`, `--`, `;`, `%`, `/*`
or `<!--`), so a variable named `todo_list` or the word in a string is left
out. A name in brackets after it (`TODO(eren):`) is shown beside the
text; FIXME and BUG are marked as errors, the rest as notes. Enter goes to
one, `]q` and `[q` step through them. Those moved to Done on the
[project board](notes.md#the-project-board), which shows them as cards, are
left out, and so are files `blit.opt.search.ignore` names (on the board too).

```lua
blit.opt.search.ignore = { "*.log", "/dist/" }  -- more to leave out, as in a .gitignore
blit.opt.search.gitignore = true                -- false: .gitignore files and .git/info/exclude are not heeded
blit.opt.search.hidden = true                   -- false: names that start with a dot are left out
blit.opt.search.preview = true                  -- false: no preview of the file chosen
blit.opt.search.vendor = { "third_party/", "vendor/", "external/", "_deps/" }  -- vendored code: read only, and Option+V leaves it out
blit.opt.search.vendor_read_only = true         -- false: vendored and generated files open as any other
```

### Patterns and their limits

- Patterns are Vim's, without `\z(` and the `\%` items about the cursor,
  the Visual area, marks and display columns (see
  [Modal editing](editing.md#modal-editing)).
- A pattern that would take more steps than its budget (64 a byte, as
  `\(.*\)\1` on long lines can) stops with E363. Search in files says so
  when it found nothing.
- Search in files reads a line at a time for words, and the whole file
  for a phrase or a pattern.
- On another machine, a pattern is asked of that machine by the plain
  text every match must have (two letters or more; a pattern without any
  is not looked for there), and its lines are looked through here. A match
  that runs across lines is not found there, and a look-behind that
  reaches into the line before is not checked.
- Replacing in files stops at the 100,000 lines a search keeps, and
  passes over a file over 8 MB.
- The in-file count ("3 of 12") says "Not counted: over 64 MB" in a file
  over 64 MB (8 MB with regular expressions on).

## Side panel

Cmd+B opens a panel down the left side of the window (pictured under
[Looks](editing.md#looks), with its menu open). Its tools are the buttons of the
left strip (see [The window](editing.md#the-window)); in the plain frame a row of
tabs runs along its top instead, and when their names do not all fit, the
others shrink to their icons and the active one keeps its name, always in
view; the mouse over an icon shows its name under it. Ctrl+Tab and
Ctrl+Shift+Tab go to the next and the previous tab. Every list in it moves
with Up and Down, `j` and `k`, Home and End (`gg` and `G`), and the row
picked stays lit, more quietly, while the panel does not have the keyboard.
Drag the panel's edge to change its width.

![files made and removed by another program appearing in the tree, then one dragged into a folder](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/tree.webp)

**Files** is a tree of the working directory. Folders come first, each kind
of file has its icon, and the file in front is picked out. Click a file to
open it in a tab (or go to the tab it already has); click a folder to open
or close it. A right click offers New file, New folder, Rename, Duplicate,
Move to Trash, Copy the path, Copy the path in the project (of every row chosen,
a line each), Make it the project folder, Go to the parent folder, Choose a
folder…, Refresh, Extract to… and Reveal in the file manager (the Finder on
macOS; on Linux the file manager's own way of showing a file in its
folder, else the folder opened), each with its key. "Reveal in the file
manager" (`\ fr`) in the command search does it for the file in front.
**Open with the system's app** (also `\ f>`, for the file in front) opens a
file on this machine with the program the system has for its kind: a Word
document, a spreadsheet, a video. blit offers it too when you type in a
binary file. A file that is a program, or that starts or installs one, is
asked about first.
A new name is typed right in the tree: Enter keeps it, Esc gives up. One
with a path (`../lib/shape.hpp`) moves the file there.

**Duplicate** (Cmd+D, Ctrl+D on Linux, with the tree in front; `\ f:d` for
the file in front, whose copy opens) copies a file, or a folder and all in
it, beside itself under a free name: `a (2).txt`. A row dragged onto a
folder with Option held (Alt or Ctrl on Linux) is copied into it, under its
own name where that is free there. Links are copied as links, and each file
keeps its rights and its time. A file with unsaved changes is copied as it
was last saved, and the message says so. "Undo the last change to files"
puts the copy in the Trash.

A move or a rename to a folder on another disk copies everything there and
then deletes the original, without holding up blit. If a part cannot be
copied, or changes meanwhile, everything stays where it was.

The working directory starts as the project the open file belongs to: the
nearest folder above it under version control, else the nearest one with a
build file (`CMakeLists.txt`, `meson.build`, `Makefile`, `configure.ac`,
`pyproject.toml` or `setup.py`), else the
file's own folder. The home folder is never picked this way. Click its
name at the top of the tree, or use the right-click menu, to choose another.
Deleting moves to the system's Trash (macOS and Linux), so it can be undone
from there, or with "Undo the last change to files"; the next row is
selected. `.git` and `.DS_Store` are not shown.

An archive opens in the tree like a folder: zip and what is a zip by
another name (`.whl`, `.jar`, a CMSIS `.pack`), `.tar`, `.tar.gz` (`.tgz`)
and `.tar.zst`, here or on another machine, up to 512 MB. Enter on a file
in one takes it out to blit's cache and opens it there, read only (it is a
copy: what is typed in it would not reach the archive). Extract to… on the
right-click menu, or "Extract the archive chosen in Files to…", writes all
of it, or the folder or file of it chosen, to a folder you pick, a new one
by the archive's name beside it to begin with (`NAME 2` and on when that is
there); a folder on another machine
is written by blit's agent there. When files of the archive are in that
folder already, it asks first: keep yours and extract the rest, or replace
them. Nothing in it that would land outside
that folder (`../`) is written. New, Rename, Duplicate, Trash and dragging leave what
is inside an archive alone.

The tree marks what changed: Git's letter at the right of each file it
has news of (`U` untracked, `A` added, `M` changed, `R` renamed, `D`
removed, `!` a conflict), how many errors (`2e`) or else warnings (`3w`)
the language servers and the last build report in it, and a dot on each
folder with any of those under it, in the colour of the worst. What
`.gitignore` leaves out is dimmed. The folders down to the file in front
open as it changes, and the tree scrolls to show it, without moving the
row picked (`blit.opt.panel.reveal = false` leaves the tree as it is). With the
tree in front, typing a name's first letters picks the next row that
starts so (either case); letters typed within a second of each other make
one name, and the same letter again goes on to the next row it starts.
While a name is being typed, `j`, `k` and `g` are letters of it.

Cmd+click (Ctrl+click on Linux) chooses one row more, or one fewer;
Shift+click chooses the rows from the selected one to it. Esc lets them
go. Duplicate, Move to Trash and dragging act on all of them.

The tree keeps up with the disk by itself: what another program, a build or
git makes, removes or renames in the working folder shows at once (FSEvents
on a Mac, inotify on Linux; a folder on a network mount is
[looked at every two seconds](install.md) on both, since another machine's
changes are not told), and an open file written elsewhere is read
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
done, blit asks, with all of it listed; then it is done all or none (the
renames and what is made first, what goes to the Trash last): if one
fails, what was done is put back, nothing goes to the Trash, and the
bottom line says which and why; the tab is read again from the disk,
saved. Done, it is one change to files: "Undo the last change to files"
takes it all back, what went to the Trash too (editing.md). What cannot be done is said and nothing is done: a name
on two lines, a name that is not one in the folder (`..`, from `/`), two
lines made one, a file renamed to a folder or the other way round, a
name already there, or names that change places (rename one to a free
name first). Enter on a line in Vim's Normal mode (Cmd+Enter, Ctrl+Enter
on Linux, either way) opens it: a file in its tab, a folder in this tab,
or a tab of its own while this one has changes not saved. A folder on
another machine (`ssh://`) is read and changed there by blit's agent.

Renaming or moving a source file, here or in the tree, offers to fix the
`#include`s and imports that name it
([A file renamed or moved](#a-file-renamed-or-moved)).

**Problems** lists what the language servers report, for every file they
report on (each open file, and with a server that offers it the whole
project's): each file with its icon and folder (one that is not open in
quieter ink), and under it its problems by line; click one to go to it.
While a build runs (see [Building](build-and-test.md#building)) the problems its output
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

Cmd+C (Ctrl+C on Linux) copies the problem picked, or the note, as
`path:line:col: message`, the path from the project folder. `\xy` does so
from the text, for the problem on the cursor's line.

A right click on a problem (or Shift+F10) also has what to leave out:

- by severity: errors only, or errors and warnings (`\xV` goes through the
  three);
- every file's but the one in front (`\xF`);
- a rule: "Hide unused-includes" hides every problem with that code (a
  linter's rule, a language server's error number, a compiler's
  `-Wunused-variable`). `\xH` hides the rule of the one picked, or of the one
  on the cursor's line.

While something is left out, the tab's first row says how many are hidden
and by what; a click on it opens the menu, where each rule hidden can be
shown again. `\xU` shows everything again. F8, Shift+F8 and "Open the
problems as a tab" pass over what is hidden. The underlines in the text and
the counts in the status bar stay whole. The filter is kept with the
folder's session.

Icons come from the font when it is a [Nerd Font](https://www.nerdfonts.com);
with any other font blit draws a small set of its own.

```lua
blit.opt.panel.open = true   -- show it when blit starts
blit.opt.panel.width = 32    -- in characters
blit.opt.panel.reveal = true -- open the tree's folders down to the file in front
```

## The project's shape

Questions about how the project hangs together, answered from its files
and its git history (`\cq`). Each answer is a Markdown report in the
project's state folder, shown in the preview: a link to a line opens it
there.

### What a file changes with

The status bar says what the file in front
usually changes with, by the history: "usually changes with regs.sv (14
of 17 commits)" (a file changed with it in at least three commits and a
third of its own; commits of more than 40 files, sweeping renames, left
out). `blit.opt.git.change_coupling = false` leaves it out. "Show the
files that change together" (`\cqc`) lists every such pair, those with
no `#include`, import, call or instance between them first: the coupling
only the history shows (a firmware header and the RTL behind its
registers, a MATLAB model and its C port).

### The dependency structure matrix

"Show the dependency structure
matrix" (`\cqm`) counts the dependencies between the layers of
[layers.toml](#rules-checked-as-you-type), or between folders where there
are none: C and C++ `#include`s of the project's own files, Python imports of its modules,
MATLAB calls of its functions, and Verilog instances of its modules. They
are ordered so that what is depended on comes before what depends
on it, so dependencies fall below the diagonal; one above it is part of
a cycle, marked `↻`. A number links to the lines behind it, and the `↻` by
a name to [what to cut](#what-to-cut-to-break-a-cycle). `✓` marks what an
`[[allow]]` lets be. The cycles are listed under it, the same ones that the
sketch and the cut report have.

### The architecture against its sketch

"Check the architecture
against its sketch" (`\cqa`) reads `docs/architecture.md` (or
`ARCHITECTURE.md`): a Mermaid flowchart of the parts and the arrows
allowed between them, and a ` ```map ` block that says which files are
in which part, `glob -> Part` a line (`src/hal/** -> HAL`; the first
that matches wins). It draws the sketch again from the code (a reflexion
model): an arrow as it was where the code has it, a red arrow where the
code has a dependency the sketch does not allow (its lines listed, and
in Problems), a dotted one where the sketch allows one the code never
uses. It opens in a [diagram tab](files.md#diagram-tabs): a part chosen
says what it may depend on and what it does that it may not, and its
tables (`t`) list the lines of each dependency not in the sketch.

A `layers.toml` that has layers is the sketch itself: its layers are the
parts, and what each one `uses` is its arrows. A sketch in
`docs/architecture.md` is not read then. Red is what breaks the rules, and the
tables list the layers' cycles too (`Enter` on one: what to cut). With neither
file it writes a sketch to start from, a part for each top folder.

### Rules checked as you type

A `layers.toml` in the project's folder (or in its `.blit` folder) says
which part of the project may use which, and blit holds the code to it as
you type: an `#include`, an import, a MATLAB call or a Verilog instance
that breaks a rule is underlined a moment later, saved or not, says why at
the end of its line while the cursor is there, and is in Problems with a link
to the rule, under "Architecture rules". What another program writes is
checked too.

```toml
no_cycles = "layers"             # or "files", or both: ["layers", "files"]
exclude = ["third_party/**"]     # not looked at

[[layer]]
name = "app"
files = ["src/app/**"]           # no `uses`: any layer after it in the file

[[layer]]
name = "drivers"
files = ["src/drivers/**"]
uses = ["hal"]                   # only these
public = ["src/drivers/*_api.h"] # the only files of it the others may use

[[layer]]
name = "hal"
files = ["src/hal/**"]
uses = []

[[forbid]]
from = "**/*.h"
to = "src/hal/vendor/**"
except = "src/hal/*.h"
why = "vendor headers stay out of ours"

[[allow]]
from = "src/drivers/log.c"
to = "app"
why = "until the log has a callback"
```

- **Layers** are written highest first, and the first whose `files` match a
  file has it (`**` is any folders, `*` any name). With no `uses` a layer may
  use every layer after it; with one, only those it names (`"*"`: any).
  A file in no layer is held only to `[[forbid]]`.
- **`[[forbid]]`** and **`[[allow]]`** take layers' names or globs in `from`
  and `to`, one or a list. An `[[allow]]` is a break that is meant, and it
  closes no cycle either; the report lists those nothing needs any more.
- **`no_cycles`** makes a cycle a break as well, at the lines to cut
  ([below](#what-to-cut-to-break-a-cycle)).
- **`severity = "warning"`** at the top makes every break a warning, not an
  error.

A mistake in the file is a problem at its line, while you type it too.
"Show the architecture's rules" (`\cqr`) is the report: what breaks them,
each layer with what it may use and what it does use, and the files in no
layer. With no `layers.toml` it writes one from what the code does now, a
layer for each folder, but for the dependencies that make a cycle. blit's
own [layers.toml](../layers.toml) is an example.

An older project breaks its new rules in many places. "Save the
architecture's baseline" (`\cqb`) writes those there are to
`layers-baseline.txt` beside the rules, to commit with them, and from then
on only new ones are said. It knows a break by its two files, so lines may
move; the report lists what is in the baseline, and what of it is mended.

What a file depends on is read from its text, without the build's include
paths: an `#include` is the file beside it, else the project's file whose
path ends so, and of several the nearest. `#if` is not worked out.

### What to cut to break a cycle

"Show what to cut to break the cycles" (`\cqx`) finds each ring of layers
(of folders, with no `layers.toml`) and of files that depend on each other,
and lists the fewest lines without which no cycle is left in it, each with
the names it is there for, so you see what would have to move. A line that
the rules forbid anyway is cut before one they allow. In a ring of more
than 16 the lines are few, though perhaps not the fewest, and it says so.

### What each module shows to the others

"Show what each module shows to the others" (`\cqp`) lists, for each layer
or folder, the files of it that others use and by how many, the names in
them the others use, and those that only the module itself does, which could
move to a header of its own. It reads the names of C, C++ and Python files
and Verilog's modules. A name counts as used where a file that reaches it
has the word.

### Long refactors, step by step

A refactor that takes weeks has a plan in the project's `refactors` folder (or
`.blit/refactors`), a TOML file that is committed with the code. Each step
says which files it covers and what to search them for, and blit counts what
is left as the code changes, saved or not.

```toml
name = "Panels, not widgets"
why = "two words for one thing"      # shown under the name
exclude = ["third_party/**"]         # in none of its steps

[[step]]
name = "The core"
files = ["src/core/**"]              # no `files`: the whole project
word = "Widget"                      # each use counts
to = "Panel"                         # the new name, if the plan knows it
was = 120                            # how many there were at the start

[[step]]
name = "No call of the old functions"
text = ["widget_new(", "widget_free("]
done = "2026-12-20"                  # the day it was finished

[[step]]
name = "The old folder is gone"
files = ["src/widget/**"]
gone = true

[[step]]
name = "Tell the plugin authors"     # nothing to search for: ticked by hand
```

- **`word`** is a whole word and **`text`** any text, both in the case they
  are written in. **`pattern`** is a
  [pattern](#patterns-and-their-limits) as the search box takes one.
- **`to`** is the new text in place of the step's words and texts, as it is
  written, and of its patterns, where `\1` is the first group as in `:s`.
  `to = ""` takes them away. `r` in the tab replaces them.
- **`lacks`** counts the files that have none of the texts given, for
  something every file should get.
- **`gone = true`** counts the files that are still there.
- `files` and `exclude` are globs as in [Which files](#which-files). Each
  search takes one string or a list, and a step's searches are added up.
  What `.gitignore` leaves out, files over 8 MB and the plans themselves are
  not counted.

"Plan a refactor…" (`\cqn`) asks for the old name (the one at the cursor, to
begin with), then for the new one (none: the plan only counts), and writes a
plan from where it is used: a step for each part of
the project, and a last one for the whole of it, which finds new files too.
Vendored folders are left out. Change the steps to the ones you want.

"Show the refactors" (`\cqf`) opens a tab with every plan: how many steps are
finished, and for each what is left, with a bar where the plan says how many
there were. The step at hand is open, with its files, where each first has
something left and how much. It follows the code while you work. In it:

| Key | Does |
|---|---|
| Enter | opens a file at that place, or a plan; folds or unfolds a step |
| `r` | replaces what is left of the step with its `to`, each change [shown first](#changes-looked-over-first) and ticked; a step with no `to` asks for it, and it is written in the plan |
| `l` | lists every place of the step in the [quickfix list](#the-quickfix-list) |
| `x` | writes in the plan that the step is finished, or takes that out |
| `e` | opens the plan at the step |
| `w` | writes the count there is now as the step's start (on the plan's name: for every step that has none) |
| `n` | starts a new plan |

When you save the change that takes a step's last use away, blit writes the
day in the plan as `done`. It does so only for changes made while the project
stays at one commit: a branch you check out or a pull brings its own plan,
and there the tab says "not noted as finished" until you press `x`.

**A finished step that comes back** is marked in red in the tab, and each
place is a warning in Problems, under "Refactors", with a link to the step.
As `done` is in the repository, that holds for everyone who opens the project
in blit, long after the refactor is over. Finish it again, or press `x` to
open the step again.

### The hotspot map

"Show the hotspot map" (`\cqh`) lists the files by
their lines and their commits in the last 12 months, the big ones that
change often first, and draws a treemap of the project in a tab beside
it: area is lines, red is commits.

### Docs that stay true

"Check the docs' code references" (`\cqd`)
reads the project's Markdown for references in backticks that no longer
resolve: a path that is not a file beside the document or under the
project, and a `function()` or `Type::name` that no source file has.
Each is a warning in Problems. "Go to the decision record named here"
(`\cqg`) opens the decision record that `ADR-7` at the cursor names
(`docs/adr/0007-….md`), and "Show the code that cites this decision"
(`\cqC`), in a decision record, lists the lines that name it.

### Requirements and their tests

"Show the requirements and their tests" (`\cqs`) lists the requirements
written in the project's notes and Markdown files, those that no test
cites first, with the code and tests that name each in a comment:
[Requirements, and the code that meets them](notes.md#requirements-and-the-code-that-meets-them).

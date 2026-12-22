# Rust

Cargo's builds and tests, rust-analyzer, and a debugger that shows Rust's own types.

**Out of the box**, with Rust installed ([rustup](https://rustup.rs), or
your system's packages): open a folder with a `Cargo.toml` and its files
have colours, completion, and errors in the text; the Build tab has Cargo's
tasks and each program to run; the Tests tab has every test; and F5 stops at
a breakpoint with a `Vec` shown as its items. Nothing goes in init.lua.

On this page: [Errors and completion](#errors-and-completion) · [Building and running](#building-and-running) · [Tests](#tests) · [Debugging](#debugging) · [What is missing](#what-is-missing)

## Errors and completion

`rust-analyzer` is started for the crate, or for the whole workspace: the
nearest folder above the file whose `Cargo.toml` has a `[workspace]`, so
that all of its crates share one server. It checks a file as it is typed,
and runs `cargo check` when one is saved: the borrow checker's errors come
from that. [Code](code.md#language-servers) has what every server does
here. To check with Clippy instead, in init.lua:

```lua
blit.opt.lsp.servers["rust-analyzer"] = { settings = '{"rust-analyzer": {"check": {"command": "clippy"}}}' }
```

The colours are tree-sitter's grammar, installed when asked for as any
other is ([Syntax highlighting](code.md#syntax-highlighting)).

## Building and running

The Build tab lists, for a folder with a `Cargo.toml`: **Build** (the Run
button's, unless the folder is CMake's too), **Build (release)**,
**Check**, **Test**, **Clippy**, **Format**, **Documentation** and
**Clean**. In a workspace each is given `--workspace`. Each program of the
crates (`src/main.rs`, `src/bin/`, `[[bin]]`) has a **Run** entry, which
builds it first; a package's `default-run` comes first. Programs are looked
for where Cargo puts them: `CARGO_TARGET_DIR`, a `target-dir` in
`.cargo/config.toml`, else `target/`.

rustc's errors and warnings go to the Problems tab at their places, with
their codes (`E0502`), and under each what it goes on to name: for a borrow
error, where the first borrow is and where it is used later. A panic is a
problem too, at the line it came from. F8 goes to the next.

`blit.build.remove("Cargo")` takes these away, and a system of your own
named Cargo (`blit.build.add`) takes their place.

## Tests

The [Tests tab](build-and-test.md#tests) lists the tests of every crate by
the program they are in: `app (lib)`, `app (src/main.rs)`,
`app (tests/it.rs)` and `app (documentation)`. Finding them builds the test
programs, so the first time takes as long as that build. They are run with
`cargo test`, or with [cargo-nextest](https://nexte.st) in a folder that
has a `.config/nextest.toml`.

Each test is marked as it ends, in the tab and beside its line in the text
(`#[test]`, and the likes of `#[tokio::test]` and `#[rstest]`, whose cases
share one mark). A failed one shows its panic, `v` shows an `assert_eq!`'s
two values under each other, and its place is in the Problems tab. One
marked `#[ignore]` is skipped, unless it is run by itself. "Run the tests
the change touches" runs those of each crate a changed file is in.

"Debug the test at the cursor" (**d** in the tab) builds the test's
program as it is now and runs that test alone in the debugger. A
documentation test has no program of its own to debug; it can be run.

## Debugging

A program is debugged with lldb-dap or gdb, whichever
[the debugger](debug-and-profile.md#debugging) finds. blit loads the
scripts that come with the Rust toolchain into it, so that a `Vec`, a
`String`, a `HashMap` or an `Rc` is shown as what it holds and not as its
pointers, and for gdb adds one for enums (`Some(5)`, `Rect {w: 1, h: 2}`).
The scripts are those of the toolchain the project uses (a
`rust-toolchain.toml` is followed). A Go program under gdb gets Go's own
script the same way.

## What is missing

What is not installed is named where it is needed, and the rest carries on:

- **cargo**: the Tests tab says it is not installed, with a button to
  install it where the machine's package manager has it.
- **rust-analyzer**: rustup puts a stand-in for it on the `PATH` before it
  is there. blit says so, and what adds it:
  `rustup component add rust-analyzer rust-src`.
- **The debugger's scripts**: some systems package them apart (Debian's and
  Ubuntu's `rust-gdb` and `rust-lldb`). Without them the program is
  debugged all the same, its values shown as plain structures, and the
  Debug tab says which language's scripts were not found.

Boards that run Rust are not covered here.

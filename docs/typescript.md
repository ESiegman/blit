# TypeScript and JavaScript

Colours, a language server, tests by Vitest and Jest, and Node's debugger, with nothing to add to init.lua.

**Out of the box**, with Node installed: `.ts`, `.tsx`, `.js` and `.jsx`
files open with colours, errors and completions; the Tests tab lists,
runs and debugs the project's Vitest and Jest tests; and F5 debugs the
file in front. Programs the project has in `node_modules/.bin` are found
there first. A missing one is named, with an Install button.

On this page:

- [Errors and completion](#errors-and-completion)
- [Vitest and Jest](#vitest-and-jest)
- [Debugging Node programs](#debugging-node-programs)
- [What is not here](#what-is-not-here)

## Errors and completion

The language server is the first of these the file's project or the
`PATH` has:

1. `tsc`, where it is TypeScript 7 or later, whose compiler is a language
   server too (`tsc --lsp --stdio`). An older `tsc` is passed over.
2. `vtsls`, VS Code's TypeScript as a server, for TypeScript 6 and earlier.
3. `typescript-language-server`, for TypeScript 6 and earlier.

A project's own come before the ones installed for everything, once the
folder is trusted ("Trust this folder": until then nothing in its
`node_modules` runs by itself). In a workspace the nearest `node_modules`
is looked in first, then those above it. `blit --info FILE` says which
server a file gets. Settings for one go in init.lua under its name
(`typescript`, `vtsls` or `typescript-language-server`), as for
[any server](code.md#which-server-for-which-language).

A build task that runs `tsc` has its errors in the Problems tab, with the
places it goes on to name under each: both as it writes them to a
terminal and as it writes them with `--pretty false`.

## Vitest and Jest

The Tests tab lists the test files of each package that has Vitest or
Jest in its `package.json` (or a settings file of theirs), as the runner
itself lists them, and the tests in each as they are written:
`describe`, `it` and `test`, with `.each`, `.only`, `.skip` and the rest.
A test whose name is made as it runs (a template, a table's `%i`) is one
row that stands for all its cases.

Everything the [Tests tab](build-and-test.md#tests) does, it does for
these: one test, a file or all of them, the failed ones again, until one
fails, on each save, only those a change touches, and the mark beside
each test's line. A failure is put at the line of the test's own file
where it failed, in the file and in the Problems tab, and "Show the
test's failure" puts the two values side by side. A test file that does
not load is a problem of its own, with why.

"Run the tests with coverage" marks the lines run. Jest measures them
itself; Vitest needs its package for it, of Vitest's own version
(`npm install -D @vitest/coverage-v8`), and the tab says so when it is
not there.

"Debug the test at the cursor" runs the runner itself under Node's
debugger with that one test, with no time limit on it, and stops at
breakpoints in the test and in the code it calls. Vitest runs tests in
processes of its own: each is a session in the Debug tab.

Where the runner is not installed (a fresh clone), the tab says what
installs it, by the package manager whose lock file the project has:
`npm install`, `pnpm install`, `yarn install` or `bun install`. In a
folder that is not trusted the tests are listed without running anything.

## Debugging Node programs

F5 in a `.js`, `.mjs`, `.cjs`, `.ts`, `.mts` or `.cts` file offers that
file, asks for its arguments, and runs it by Node from its package's
folder. Breakpoints (with a condition, a hit count or a message),
stepping, the variables of the function, the block and the file, watches,
the debug console and the program's output are the
[Debug tab](debug-and-profile.md#debugging)'s, as for any language. It
stops where an exception nobody catches is thrown; the Debug tab turns
that off, or stops at every one thrown. A worker or a process the program
starts is a session beside the first, with the same breakpoints.

TypeScript runs as Node runs it (Node 22.18 and later leave the types
out), or by `tsx` where the project has it, which `.tsx` files and
`enum`s need. Compiled JavaScript with source maps stops in its
TypeScript.

The debugger is Microsoft's js-debug, the one VS Code has. blit says when
it is not there, and its Install button fetches the one release blit
knows (1.3 MB from GitHub, checked against its SHA-256) into
`~/.local/share/blit/js-debug`. In `.blit/tasks.json` or init.lua, a run
configuration's `debug.adapter` calls it `js-debug`.

## What is not here

Debugging in a browser, and anything a web framework adds of its own.

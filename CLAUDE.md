# blit: notes for coding agents

Read [docs/architecture.md](docs/architecture.md) first. It maps the
source, lists where to find things, and gives the rules CI enforces.
[docs/layout.md](docs/layout.md) lists every module with its first
comment: grep it before searching src/.

The rules that most often break a PR:

- No AI features of any kind (blit is zero-AI) without the owner's approval.
- Respect the library layers and the editor's domains (`.github/ci/layers.py`,
  `.github/ci/domains.py`). Feature headers never include app.hpp or appcore.hpp.
  A new src/app or src/editor file goes into a domain in domains.py.
- Start programs only through src/base/process.hpp, quote for sh only through
  src/base/shell.hpp (`.github/ci/greps.py`).
- Parse tool output in src/editor as a pure function, with its own tests/NAME_test.cpp.
- No compiler warnings (GCC with -Werror, and clang via `.github/ci/clang.py`).
- docs/layout.md is generated (`.github/ci/layout.py build-debug`). Regenerate it,
  don't edit it.
- Docs must match the code (`tests/docs_check.py`).
- A new command, setting or Lua function needs a description (commands:
  src/app/commanddocs.txt; settings: src/core/settingdocs.cpp; Lua: the `LuaDocs`
  beside it). Then write docs/lua.md, init.example.lua and docs/commands.md's list
  again, never by hand: `tests/isolated.py run build-debug/blit --clean --reference | docs/generate.py -`
  (the ctest `manualpages` fails otherwise).
- Never run a test or the blit binary in the owner's account, on any machine:
  `tests/isolated.py` runs them as the runner's account (below). Tests write
  only in their own `$HOME` and `$TMPDIR`.
- A Lua name, command, key, setting, option or test that goes or changes needs an
  `On-purpose: NAME: WHY` line in a commit (`.github/ci/change.py`, which also finds leaks).
- Tests never use a real host, the real clipboard, or open GUI windows (Finder).
- Never link a Claude thread or session (any claude.ai/code/... link, `Claude-Session:`
  lines included) in a PR, issue, comment, review, commit or squash message.
- A PR that changes anything visible has screenshots of it in its description
  ([how](#screenshots-in-a-pr)). Look at them first: they show it renders properly.

Build and test (Debug build only has tests):

```bash
cmake -S . -B build-debug -G Ninja -DCMAKE_CXX_COMPILER=g++-16 -DCMAKE_BUILD_TYPE=Debug -DBLIT_OPTIMIZE_DEBUG=ON -DBLIT_LTO=OFF
cmake --build build-debug 2>&1 | grep -E 'error|warning' | head -40   # building here is fine
tests/isolated.py                    # builds and runs the tests the change reaches, as the runner's account
tests/isolated.py ctest -R find      # one suite; "all": every test; "run build-debug/blit ...": the program itself
tests/isolated.py --on eren@archlinux all   # the same on the Arch box, from here
```

Pipe it through tail. The Mac leaves out the debugger suites (build, debug, cosimdebug, rust, spackbazel, boards, faults, rtoslive): CI and Arch run them.
More: docs/development.md, "Tests run as an account of their own".

## Screenshots in a PR

Take them from the Debug build with no window, and convert them to PNG
(`ffmpeg -i out.bmp NAME.png`, or Python's Pillow):

```bash
tests/isolated.py run build-debug/blit --offscreen 1400x900 --shot out.bmp --script 'key:End;text:hello' README.md
tests/isolated.py get out.bmp        # (in a cloud container, both in one: ./build-debug/blit ...)
```

Show no private paths, names or hosts: the repo is public. The images never
reach main: commit them on the PR's own branch, remove them in the next commit,
push both at once (one CI run), and link them by the first commit's hash:

```bash
mkdir -p pr-shots && cp NAME.png pr-shots/ && git add pr-shots && git commit -m "Screenshots for the PR"
sha=$(git rev-parse HEAD)
git rm -rq pr-shots && git commit -m "Remove the PR's screenshots" && git push
echo "![What it shows](https://raw.githubusercontent.com/ESiegman/blit/$sha/pr-shots/NAME.png)"
```

GitHub keeps the PR's commits (`refs/pull/N/head`), so the links outlive the
branch. Don't rebase those two commits away, and always squash-merge.

Don't read large files whole (src/app/app.hpp, appcore.cpp, appbench.cpp,
luaapi.cpp, appleader.cpp, config.cpp). Grep, then read a line range.

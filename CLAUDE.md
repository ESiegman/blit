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
- Never run a test or the blit binary in the owner's account, on any machine:
  `tests/isolated.py` runs them as the runner's account (below). Tests write
  only in their own `$HOME` and `$TMPDIR`.
- Tests never use a real host, the real clipboard, or open GUI windows (Finder).

Build and test (Debug build only has tests):

```bash
cmake -S . -B build-debug -G Ninja -DCMAKE_CXX_COMPILER=g++-16 -DCMAKE_BUILD_TYPE=Debug -DBLIT_OPTIMIZE_DEBUG=ON -DBLIT_LTO=OFF
cmake --build build-debug 2>&1 | grep -E 'error|warning' | head -40   # building here is fine
tests/isolated.py                    # builds and runs the tests the change reaches, as the runner's account
tests/isolated.py ctest -R find      # one suite; "all": every test; "run build-debug/blit ...": the program itself
tests/isolated.py --on eren@archlinux all   # the same on the Arch box, from here
```

Pipe it through tail. The Mac leaves out the debugger suites (build, debug): CI and Arch run them.
More: docs/development.md, "Tests run as an account of their own".

Don't read large files whole (src/app/app.hpp, appcore.cpp, appbench.cpp,
luaapi.cpp, appleader.cpp, config.cpp). Grep, then read a line range.

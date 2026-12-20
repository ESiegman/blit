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
- Tests never use a real host, the real clipboard, or open GUI windows (Finder).

Build and test (Debug build only has tests):

```bash
cmake -S . -B build-debug -G Ninja -DCMAKE_CXX_COMPILER=g++-16 -DCMAKE_BUILD_TYPE=Debug -DBLIT_OPTIMIZE_DEBUG=ON -DBLIT_LTO=OFF
cmake --build build-debug 2>&1 | grep -E 'error|warning' | head -40
tests/affected.py build-debug        # only the tests the change reaches
```

Don't read large files whole (src/app/app.hpp, appcore.cpp, appbench.cpp,
luaapi.cpp, appleader.cpp, config.cpp). Grep, then read a line range.

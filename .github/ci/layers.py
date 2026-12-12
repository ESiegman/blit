#!/usr/bin/env python3
"""blit's libraries kept in layers: .github/ci/layers.py BUILD_DIR

Each of blit's own sources is compiled into one library (or the editor),
which BUILD_DIR/build.ninja says. A source may use what its own library
and the libraries below it define, never what one above it does, and
never what only the editor has: otherwise a test or a tool that links
that library gets undefined references and takes to listing the other
library's .cpp files itself. Here each source's own includes ("x.hpp" whose
x.cpp is compiled into a library) are checked against LAYERS. Prints each
include that goes up or sideways, and fails if there is one.
"""

import os
import re
import sys

# Each library and the ones below it that it may use (its links, as
# CMakeLists.txt makes them). The editor (blit) may use them all.
LAYERS = {
    "blit_base": [],
    "blit_core": ["blit_base"],
    "blit_view": ["blit_core", "blit_base"],
    "blit_syntax": ["blit_core", "blit_base"],
    "blit_lsp": ["blit_core", "blit_base"],
    "blit_sign": [],
    "blit_archive": ["blit_core", "blit_base"],
}
OBJ = re.compile(r"^build CMakeFiles/([A-Za-z0-9_-]+)\.dir/src/([A-Za-z0-9_/]+)\.(?:cpp|c|m)\.o\b", re.M)
INC = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.M)


def main(argv):
    build = argv[1] if len(argv) > 1 else "build-debug"
    top = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    src = os.path.join(top, "src")
    owner = {}
    for lib, stem in OBJ.findall(open(os.path.join(build, "build.ninja")).read()):
        if lib in LAYERS or lib == "blit":
            # (The editor's objects compiled for the tests too, blit_shared, are the editor's.)
            owner.setdefault(stem, lib)
    for lib, stem in OBJ.findall(open(os.path.join(build, "build.ninja")).read()):
        if lib == "blit_shared":
            owner.setdefault(stem, "blit")
    bad = []
    for stem, lib in sorted(owner.items()):
        if lib not in LAYERS:
            continue
        for ext in (".cpp", ".c", ".m", ".hpp", ".h"):
            path = os.path.join(src, stem + ext)
            if not os.path.exists(path):
                continue
            for name in INC.findall(open(path, errors="ignore").read()):
                dep = os.path.splitext(os.path.normpath(os.path.join(os.path.dirname(stem), name)))[0]
                other = owner.get(dep)
                if other and other != lib and other not in LAYERS[lib]:
                    bad.append(f"src/{stem}{ext} ({lib}) includes {name}, whose .cpp is in {other}")
    for b in bad:
        print(b)
    print(f"{len(bad)} include(s) across the layers")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

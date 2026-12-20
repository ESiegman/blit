#!/usr/bin/env python3
"""blit's libraries kept in layers: .github/ci/layers.py BUILD_DIR

Each of blit's own sources is compiled into one library (or the editor),
which BUILD_DIR/build.ninja says, and lives in that library's folder
(src/base for blit_base, src/core for blit_core...; the editor's in src/app
and src/editor). A source may use what its own library and the libraries
below it define, never what one above it does, and never what only the
editor has: otherwise a test or a tool that links that library gets
undefined references and takes to listing the other library's .cpp files
itself. A library's include directories are its own folder and those of
the libraries below it, so the compiler already refuses a header from
above; here each source's own includes ("x.hpp", in whichever folder has
it) are checked against LAYERS all the same, and each source against its
folder. Prints each include that goes up or sideways and each source in
another library's folder, and fails if there is one.
"""

import os
import re
import sys

# Each library and the ones below it that it may use (its links, as the
# CMakeLists.txt of its folder makes them). The editor (blit) may use them
# all. (blit_agentcore: what blit and its agent are both built with, which
# the agent links alone, src/agent.)
LAYERS = {
    "blit_base": [],
    "blit_agentcore": ["blit_base"],
    "blit_core": ["blit_agentcore", "blit_base"],
    "blit_view": ["blit_core", "blit_agentcore", "blit_base"],
    "blit_syntax": ["blit_core", "blit_agentcore", "blit_base"],
    "blit_lsp": ["blit_core", "blit_agentcore", "blit_base"],
    "blit_sign": [],
    "blit_archive": ["blit_core", "blit_agentcore", "blit_base"],
    "blit_gpu": ["blit_base"],
}
# Each library's folders under src/.
FOLDERS = {
    "blit_base": ["base"],
    "blit_agentcore": ["agentcore"],
    "blit_core": ["core"],
    "blit_view": ["view"],
    "blit_syntax": ["syntax"],
    "blit_lsp": ["lsp"],
    "blit_sign": ["sign"],
    "blit_archive": ["archive"],
    "blit_gpu": ["gpu"],
    "blit": ["app", "editor"],
}
# An object: the folder of the CMakeLists.txt that made its target, the
# target, and its source from there (CMake writes ".." as "__").
OBJ = re.compile(r"^build (\S*?)CMakeFiles/([A-Za-z0-9_-]+)\.dir/(\S+?)\.(?:cpp|c|m)\.o:", re.M)
INC = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.M)


def objects(ninja):
    """Each object in the text of a build.ninja: its target, and its source
    as src/'s FOLDER/NAME without the extension."""
    for at, target, source in OBJ.findall(ninja):
        path = os.path.normpath(os.path.join(at, "/".join(".." if p == "__" else p for p in source.split("/"))))
        if path.startswith("src/"):
            yield target, path[4:]


def owners(build):
    """Each source's library (src/'s FOLDER/NAME, without the extension):
    the editor's objects compiled for the tests too, blit_shared, are the
    editor's; the agent's own objects are not a library's."""
    ninja = open(os.path.join(build, "build.ninja")).read()
    owner = {}
    for lib, stem in objects(ninja):
        if lib in LAYERS or lib == "blit":
            owner.setdefault(stem, lib)
    for lib, stem in objects(ninja):
        if lib == "blit_shared":
            owner.setdefault(stem, "blit")
    return owner


def main(argv):
    build = argv[1] if len(argv) > 1 else "build-debug"
    top = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    src = os.path.join(top, "src")
    owner = owners(build)
    # (Where each header and source is: their names are blit's alone.)
    where = {}
    for folder in sorted(os.listdir(src)):
        if os.path.isdir(os.path.join(src, folder)):
            for name in os.listdir(os.path.join(src, folder)):
                where.setdefault(name, folder + "/" + name)
    lib_of_folder = {f: lib for lib, fs in FOLDERS.items() for f in fs}
    bad = []
    for stem, lib in sorted(owner.items()):
        folder = stem.split("/")[0]
        if folder not in FOLDERS[lib]:
            bad.append(f"src/{stem}: compiled into {lib}, whose folder is src/{FOLDERS[lib][0]}")
        if lib not in LAYERS:
            continue
        for ext in (".cpp", ".c", ".m", ".hpp", ".h"):
            path = os.path.join(src, stem + ext)
            if not os.path.exists(path):
                continue
            for name in INC.findall(open(path, errors="ignore").read()):
                here = os.path.normpath(os.path.join(os.path.dirname(stem), name))
                dep = here if os.path.exists(os.path.join(src, here)) else where.get(os.path.basename(name))
                if not dep:
                    continue
                other = owner.get(os.path.splitext(dep)[0]) or lib_of_folder.get(dep.split("/")[0])
                if other and other != lib and other not in LAYERS[lib]:
                    bad.append(f"src/{stem}{ext} ({lib}) includes {name}, which is {other}'s (src/{dep})")
    for b in bad:
        print(b)
    print(f"{len(bad)} include(s) across the layers or source(s) in another library's folder")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

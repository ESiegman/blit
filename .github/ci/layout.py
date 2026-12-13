#!/usr/bin/env python3
"""docs/layout.md, the map of src/: .github/ci/layout.py BUILD_DIR [--check]

Every module in src/ (a .cpp and its .hpp, or one alone), under the
library it is compiled into (BUILD_DIR/build.ninja says which), with what
its first comment says it is: the header's if it has one, else the
source's. Written from the files, so it never falls behind them; with
--check, fails if docs/layout.md is not what it would write (CI), or if a
module says nothing of what it is.
"""

import difflib
import os
import re
import sys

from layers import LAYERS, OBJ

ORDER = ["blit_base", "blit_core", "blit_view", "blit_syntax", "blit_lsp", "blit_archive", "blit_sign", "blit", "other"]
ABOUT = {
    "blit_base": "below everything: JSON, regular expressions, shell words, strings, CSV, starting programs, the main thread's queue",
    "blit_core": "text storage, editing, settings, files here and on other machines: no SDL, no GPU",
    "blit_view": "what is drawn, as cells and pictures, without a window",
    "blit_syntax": "tree-sitter, colours, folds and the languages' own knowledge",
    "blit_lsp": "language servers and what is read from them",
    "blit_archive": "archives opened as folders",
    "blit_sign": "release signatures",
    "blit": "the editor: App's features (app*.cpp), the window, the GPU, and the engines only it uses",
    "other": "not compiled on this system (another platform's), the agent's own, or headers alone",
}


def about(path):
    """The first comment's first sentence (or its first lines), one line."""
    try:
        text = open(path, errors="ignore").read()
    except OSError:
        return ""
    lines = []
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith(("#pragma", "#include", "namespace ")) or line == "}  // namespace blit":
            if lines:
                break
            continue
        if line.startswith("//"):
            lines.append(line.lstrip("/").strip())
            continue
        if line.startswith("/*") and not lines:
            lines.append(line.strip("/* ").strip())
            continue
        break
    said = " ".join(l for l in lines if l)
    said = re.sub(r"\s+", " ", said)
    # (Its first sentence, or the part before a colon: ended outside brackets.)
    depth = 0
    for i, c in enumerate(said):
        depth += c in "([" and 1 or c in ")]" and -1 or 0
        if depth == 0 and c in ".:;" and (i + 1 == len(said) or said[i + 1] == " ") and i >= 20:
            said = said[: i + 1]
            break
    if len(said) > 160:
        said = said[:157].rstrip() + "..."
    return said.rstrip(":;")


def main(argv):
    check = "--check" in argv
    args = [a for a in argv[1:] if a != "--check"]
    build = args[0] if args else "build-debug"
    top = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    src = os.path.join(top, "src")
    owner = {}
    ninja = open(os.path.join(build, "build.ninja")).read()
    for lib, stem in OBJ.findall(ninja):
        # (blit_shared is the editor's own files that a test also lists, and
        # which those are depends on the tests this system builds: still blit's.)
        lib = "blit" if lib == "blit_shared" else lib
        if lib in LAYERS or lib == "blit":
            owner.setdefault(stem, lib)
    stems = {}
    for name in sorted(os.listdir(src)):
        stem, ext = os.path.splitext(name)
        if ext in (".cpp", ".hpp", ".h", ".c", ".m", ".mm"):
            stems.setdefault(stem, []).append(name)
    groups = {g: [] for g in ORDER}
    silent = []
    for stem, files in sorted(stems.items()):
        head = next((f for f in files if f.endswith((".hpp", ".h"))), None)
        said = about(os.path.join(src, head)) if head else ""
        if not said:
            body = next((f for f in files if not f.endswith((".hpp", ".h"))), None)
            said = about(os.path.join(src, body)) if body else ""
        if not said:
            silent.append(stem)
        names = ", ".join(files)
        groups[owner.get(stem, "other")].append(f"- `{names}`: {said or '(says nothing of itself)'}")
    out = ["# The source's layout", "",
           "Every module in src/, under the library it is compiled into, with what its",
           "first comment says it is. Written by `.github/ci/layout.py build-debug`",
           "(CI checks it is current): do not edit it by hand; change the file's first",
           "comment instead. docs/development.md says how the parts fit together.", ""]
    for g in ORDER:
        if not groups[g]:
            continue
        out += [f"## {g}", "", ABOUT[g] + ".", ""] + groups[g] + [""]
    text = "\n".join(out)
    path = os.path.join(top, "docs", "layout.md")
    if check:
        have = open(path).read() if os.path.exists(path) else ""
        bad = 0
        if have != text:
            print("docs/layout.md is not current: run .github/ci/layout.py " + build)
            sys.stdout.writelines(difflib.unified_diff(have.splitlines(True), text.splitlines(True), "docs/layout.md", "as written now"))
            bad = 1
        for s in silent:
            print(f"src/{s}: its first comment says nothing of what it is")
        return 1 if bad or silent else 0
    open(path, "w").write(text)
    print(f"docs/layout.md: {sum(len(v) for v in groups.values())} modules, {len(silent)} saying nothing of themselves")
    for s in silent:
        print("  src/" + s)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

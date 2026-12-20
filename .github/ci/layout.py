#!/usr/bin/env python3
"""docs/layout.md, the map of src/: .github/ci/layout.py BUILD_DIR [--check]

Every module in src/ (a .cpp and its .hpp, or one alone), under the folder
it is in, which is the library it is compiled into, with what its first
comment says it is: the header's if it has one, else the source's. Written
from the files, so it never falls behind them; with --check, fails if
docs/layout.md is not what it would write (CI), if a module says nothing of
what it is, or if one is compiled into another library than its folder's
(BUILD_DIR/build.ninja says which).
"""

import difflib
import os
import re
import sys

from layers import FOLDERS, owners

# The folders of src/, from the bottom up, and what each is.
ORDER = ["base", "agentcore", "core", "view", "syntax", "lsp", "archive", "sign", "gpu", "editor", "app", "agent", "alloc"]
ABOUT = {
    "base": "blit_base, below everything: JSON, regular expressions, shell words, strings, CSV, starting programs, the main thread's queue",
    "agentcore": "blit_agentcore: what blit and its agent are both built with, the same objects for both: text storage and its regular expressions, the finder and the job queue it runs on, files read and trashed, programs under a pseudo-terminal, serial ports and their pumps, tables, the wave readers (sources.txt)",
    "core": "blit_core: editing, settings, files here and on other machines, and the engines that know no window: no SDL, no GPU",
    "view": "blit_view: what is drawn, as cells and pictures, without a window",
    "syntax": "blit_syntax: tree-sitter, colours, folds and the languages' own knowledge",
    "lsp": "blit_lsp: language servers and what is read from them",
    "archive": "blit_archive: archives opened as folders",
    "sign": "blit_sign: release signatures",
    "gpu": "blit_gpu: the GPU (Vulkan, or Metal on a Mac) and pictures read into pixels; on a Mac, the editor's other Objective-C too",
    "editor": "the editor (blit), but App: the engines, models and views its features use, the renderer and its painters, the tabs' views",
    "app": "the editor (blit): App and its features (app*.cpp, one file per feature), and main.cpp",
    "agent": "blit-agent, the program blit runs on another machine: its own source, and what blit and it say to one another",
    "alloc": "blit_alloc, the allocation sampler a profile of allocations puts into the program",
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
    owner = owners(build)
    folders = sorted(d for d in os.listdir(src) if os.path.isdir(os.path.join(src, d)))
    unknown = [d for d in folders if d not in ORDER]
    groups = {g: [] for g in ORDER}
    silent = []
    astray = []
    for folder in folders:
        stems = {}
        for name in sorted(os.listdir(os.path.join(src, folder))):
            stem, ext = os.path.splitext(name)
            if ext in (".cpp", ".hpp", ".h", ".c", ".m", ".mm"):
                stems.setdefault(stem, []).append(name)
        for stem, files in sorted(stems.items()):
            here = os.path.join(src, folder)
            head = next((f for f in files if f.endswith((".hpp", ".h"))), None)
            said = about(os.path.join(here, head)) if head else ""
            if not said:
                body = next((f for f in files if not f.endswith((".hpp", ".h"))), None)
                said = about(os.path.join(here, body)) if body else ""
            if not said:
                silent.append(folder + "/" + stem)
            lib = owner.get(folder + "/" + stem)
            if lib and folder not in FOLDERS[lib]:
                astray.append(f"src/{folder}/{stem}: compiled into {lib}, whose folder is src/{FOLDERS[lib][0]}")
            names = ", ".join(files)
            groups.setdefault(folder, []).append(f"- `{names}`: {said or '(says nothing of itself)'}")
    out = ["# The source's layout", "",
           "Every module in src/, under its folder, which is the library it is",
           "compiled into, with what its first comment says it is. Written by",
           "`.github/ci/layout.py build-debug` (CI checks it is current): do not edit",
           "it by hand; change the file's first comment instead. docs/development.md",
           "says how the parts fit together.", ""]
    for g in ORDER + unknown:
        if not groups.get(g):
            continue
        out += [f"## src/{g}", "", ABOUT.get(g, "(a folder layout.py does not know: add it to ORDER and ABOUT)") + ".", ""] + groups[g] + [""]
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
        for d in unknown:
            print(f"src/{d}: a folder layout.py does not know (ORDER, ABOUT)")
        for a in astray:
            print(a)
        return 1 if bad or silent or unknown or astray else 0
    open(path, "w").write(text)
    print(f"docs/layout.md: {sum(len(v) for v in groups.values())} modules, {len(silent)} saying nothing of themselves")
    for s in silent:
        print("  src/" + s)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

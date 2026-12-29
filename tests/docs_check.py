#!/usr/bin/env python3
# The manual against the source, without running blit: what README.md and
# docs/*.md say that the code can contradict.
#   - every relative link, and its #anchor, goes somewhere;
#   - a command named beside its command-menu keys ("**Name** (`\xy`)") is
#     the command those keys run (src/app/appleader.cpp);
#   - every blit.opt.NAME the docs give is a setting (src/core/config.cpp), and a
#     setting is written that way;
#   - every `blit --flag` the docs give is one main.cpp takes;
#   - every picture a page shows is on the gh-pages branch, and every
#     picture there (or made into docs/media) is shown by a page.
# Prints what is wrong and exits 1; nothing wrong, exits 0.
import os
import re
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
problems = []


def read(rel):
    with open(os.path.join(ROOT, rel), encoding="utf-8") as f:
        return f.read()


pages = ["README.md"] + ["docs/" + n for n in sorted(os.listdir(os.path.join(ROOT, "docs"))) if n.endswith(".md")]
text = {p: read(p) for p in pages}


def prose(t):
    # Fenced code blocks left out: what they show is code, not the manual's claims.
    return re.sub(r"^```.*?^```", "", t, flags=re.S | re.M)


# Links and anchors ---------------------------------------------------------
def anchors(t):
    out = set()
    seen = {}
    for m in re.finditer(r"^#{1,6}\s+(.*?)\s*#*$", prose(t), re.M):
        a = m.group(1).strip().lower()
        a = re.sub(r"[`*_]", "", a)
        a = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", a)
        a = re.sub(r"[^\w\- ]", "", a).replace(" ", "-")
        n = seen.get(a, 0)
        seen[a] = n + 1
        out.add(a if n == 0 else "%s-%d" % (a, n))
    for m in re.finditer(r'<a (?:name|id)="([^"]+)"', t):
        out.add(m.group(1))
    return out


anchor_of = {p: anchors(t) for p, t in text.items()}
for p, t in text.items():
    body = re.sub(r"`[^`\n]*`", "", prose(t))
    for m in re.finditer(r"\]\(([^)\s]+)\)", body):
        target = m.group(1)
        if re.match(r"[a-z]+:", target):
            continue
        path, _, frag = target.partition("#")
        where = os.path.normpath(os.path.join(os.path.dirname(p), path)) if path else p
        if path and not os.path.exists(os.path.join(ROOT, where)):
            problems.append("%s: a link to %s, which is not there" % (p, target))
            continue
        if frag and where.endswith(".md") and where in anchor_of and frag not in anchor_of[where]:
            problems.append("%s: a link to %s, whose page has no heading #%s" % (p, target, frag))

# The command menu's keys ---------------------------------------------------
leader = read("src/app/appleader.cpp")
title_of = {}
for m in re.finditer(r'\bcmd\("((?:[^"\\]|\\.)*)",\s*"(?:[^"\\]|\\.)*",\s*"((?:[^"\\]|\\.)*)"', leader):
    keys = m.group(1).encode().decode("unicode_escape").encode("latin-1").decode("utf-8")
    title = m.group(2).encode().decode("unicode_escape").encode("latin-1").decode("utf-8")
    title_of.setdefault(keys, title)


def norm(s):
    s = s.replace("…", "").replace("...", "").strip().rstrip(".:").lower()
    s = re.sub(r"^git: ", "", s)
    s = re.sub(r"\s*\(on or off\)$", "", s)  # (a toggle named without its "(on or off)")
    return re.sub(r"\s+", " ", s)


pair = re.compile(r'(?:\*\*([^*\n]+?)\*\*|"([^"\n]+?)"|\*([^*\n]+?)\*)\s*\(\s*`\\(?:`\s*([^)`]+?)|\s*([^`]+?)`)\s*\)')
for p, t in text.items():
    flat = re.sub(r"\s*\n\s*", " ", prose(t))
    for m in pair.finditer(flat):
        name = next(g for g in m.groups()[:3] if g)
        keys = (m.group(4) or m.group(5) or "").replace(" ", "")
        if not keys or not re.fullmatch(r"[\w\[\]\-=;,.'/<>?!@#$%^&*+]+", keys):
            continue
        got = title_of.get(keys)
        if got is None:
            problems.append("%s: \\%s, given for \"%s\", is not a command of the command menu" % (p, keys, name))
        elif not (norm(got).startswith(norm(name)) or norm(got).endswith(norm(name))):  # (or a shortened one: "or as PDF")
            problems.append("%s: \\%s runs \"%s\", not \"%s\"" % (p, keys, got, name))

# Settings -----------------------------------------------------------------
config = read("src/core/config.cpp")
settings = set(re.findall(r'^\s*(?:BLIT_GET\()?\{?"([a-z_0-9]+\.[a-z_.0-9]+)"', config, re.M))
tables = ("lsp.servers", "syntax.grammars", "themes", "remote.hosts", "git.forges", "git.forge_urls", "syntax.styles", "paths.map", "theme", "format.programs", "remote.ports")
for p, t in list(text.items()) + [("init.example.lua", read("init.example.lua"))]:
    for m in re.finditer(r"blit\.opt\.([a-z_][a-z_0-9]*(?:\.[a-z_][a-z_0-9]*)*)", t):
        k = m.group(1)
        if k in settings or any(k == x or k.startswith(x + ".") for x in tables):
            continue
        if any(s.startswith(k + ".") for s in settings):  # (a section: blit.opt.editor)
            continue
        problems.append("%s: blit.opt.%s is not a setting" % (p, k))

# One way to write a setting in the manual's prose: blit.opt.NAME, as
# init.lua writes it (a bare `editor.tab_width` reads as something else).
for p, t in text.items():
    for m in re.finditer(r"(?<![.\w])`([a-z_]+\.[a-z_.0-9]+)(?: = [^`]*)?`", prose(t)):
        if m.group(1) in settings:
            problems.append("%s: `%s` is a setting: write it as `blit.opt.%s`" % (p, m.group(1), m.group(1)))

# The command line -----------------------------------------------------------
main = read("src/app/main.cpp")
flags = set(re.findall(r'"(--[a-z][a-z0-9-]*)', main))
for p, t in text.items():
    for m in re.finditer(r"`blit (--[a-z][a-z0-9-]*)", t):
        if m.group(1) not in flags:
            problems.append("%s: `blit %s` is not an option of blit's" % (p, m.group(1)))

# Pictures -------------------------------------------------------------------
# The pictures live on the gh-pages branch (docs/media/publish.sh), and the
# pages show them from there. Where this checkout has that branch, every
# picture a page shows is on it and every picture on it is shown; pictures
# make.sh left in docs/media (not committed) are shown by a page too.
import subprocess

PAGES = "https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/"
PICTURE = (".png", ".jpg", ".gif", ".svg", ".webp")
alltext = "\n".join(text.values())
shown = {}
for p, t in text.items():
    for m in re.finditer(r"""(?<=[("])((?:https://raw\.githubusercontent\.com/[^"()\s]*?/)?(?:docs/)?(?:media|shots)/)([\w.-]+)(?=[)"])""", t):
        if os.path.splitext(m.group(2))[1].lower() not in PICTURE:
            continue
        if m.group(1) != PAGES:
            problems.append("%s: %s%s: show pictures from %s" % (p, m.group(1), m.group(2), PAGES))
        shown.setdefault(m.group(2), p)
on_pages = None
for ref in ("origin/gh-pages", "gh-pages"):
    r = subprocess.run(["git", "-C", ROOT, "ls-tree", "--name-only", ref, "shots/"], capture_output=True, text=True)
    if r.returncode == 0 and r.stdout.strip():
        on_pages = {os.path.basename(x) for x in r.stdout.split()}
        break
if on_pages is not None:
    for n, p in sorted(shown.items()):
        if n not in on_pages:
            problems.append("%s: shows %s, which is not on gh-pages (docs/media/publish.sh)" % (p, n))
    for n in sorted(on_pages):
        if os.path.splitext(n)[1].lower() in PICTURE and n not in shown:
            problems.append("gh-pages shots/%s: no page shows it" % n)
media = os.path.join(ROOT, "docs", "media")
if os.path.isdir(media):
    for n in sorted(os.listdir(media)):
        if os.path.splitext(n)[1].lower() in PICTURE and n not in shown:
            problems.append("docs/media/%s: no page shows it" % n)

for x in problems:
    print(x)
print("%d pages checked, %d problems" % (len(pages), len(problems)))
sys.exit(1 if problems else 0)

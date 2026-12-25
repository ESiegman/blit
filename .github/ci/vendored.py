#!/usr/bin/env python3
"""What blit has copied in (third_party/) checked against what is known of it:

- each library's advisories, asked of OSV (osv.dev) by its git repository
  and the release tag kept (OSV's GIT queries), and
- whether its project has released a newer version since.

Prints a Markdown report; exits 1 when an advisory is found, so that the
weekly workflow (vendored.yml) opens an issue. A newer release alone is
listed, not a failure. Run it by hand too: python3 .github/ci/vendored.py
"""
import json
import re
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

# (folder, the GitHub repository, how its release tags are spelled, how the
# kept version is read: a regex over its VERSION file's first line, or over
# a header for those whose version is said there)
LIBS = [
    ("harfbuzz", "harfbuzz/harfbuzz", "{v}", r"HarfBuzz ([^,\s]+)"),
    ("lexbor", "lexbor/lexbor", "v{v}", r"lexbor ([^,\s]+)"),
    ("openexr", "AcademySoftwareFoundation/openexr", "v{v}", r"OpenEXR ([^,\s]+)"),
    ("imath", "AcademySoftwareFoundation/Imath", "v{v}", r"Imath ([^,\s]+)"),
    ("tree-sitter", "tree-sitter/tree-sitter", "v{v}", r"tree-sitter ([^,\s]+)"),
    ("hunspell", "hunspell/hunspell", "v{v}", r"Hunspell ([^,\s]+)"),
    ("lua", "lua/lua", "v{v}", r"Lua ([^,\s]+)"),
    ("sqlite", "sqlite/sqlite", "version-{v}", r"SQLite ([^,\s]+)"),
    ("monocypher", "LoupVaillant/Monocypher", "{v}", r"Monocypher ([^,\s]+)"),
    ("vulkan-headers", "KhronosGroup/Vulkan-Headers", "v{v}", r"Vulkan-Headers ([^,\s]+)"),
]
# (Those kept by commit, not a release: their advisories asked by commit.)
COMMITS = [("libfst", "gtkwave/libfst", r"commit ([0-9a-f]{40})"), ("microtex", "NanoMichael/MicroTeX", r"commit ([0-9a-f]{40})"), ("bcdec", "iOrange/bcdec", r"commit ([0-9a-f]{40})")]


def post(url, body):
    req = urllib.request.Request(url, data=json.dumps(body).encode(), headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=60) as r:
        return json.load(r)


def get(url):
    req = urllib.request.Request(url, headers={"Accept": "application/vnd.github+json", "User-Agent": "blit-vendored-check"})
    with urllib.request.urlopen(req, timeout=60) as r:
        return json.load(r)


def main():
    queries, names, lines = [], [], []
    newer = []
    for folder, repo, tag, pattern in LIBS:
        text = (ROOT / "third_party" / folder / "VERSION").read_text()
        m = re.search(pattern, text.splitlines()[0])
        if not m:
            lines.append(f"- {folder}: its VERSION file does not say a version")
            continue
        version = m.group(1)
        names.append(f"{folder} {version}")
        queries.append({"package": {"name": f"https://github.com/{repo}.git", "ecosystem": "GIT"}, "version": tag.format(v=version)})
        try:
            latest = get(f"https://api.github.com/repos/{repo}/releases/latest").get("tag_name", "")
        except Exception:  # (a project with no GitHub releases: its tags)
            try:
                tags = get(f"https://api.github.com/repos/{repo}/tags?per_page=1")
                latest = tags[0]["name"] if tags else ""
            except Exception:
                latest = ""
        if latest and latest != tag.format(v=version):
            newer.append(f"- {folder}: {version} kept, {latest} released")
    for folder, repo, pattern in COMMITS:
        text = (ROOT / "third_party" / folder / "VERSION").read_text()
        m = re.search(pattern, text)
        if m:
            names.append(f"{folder} {m.group(1)[:10]}")
            queries.append({"commit": m.group(1)})
    found = post("https://api.osv.dev/v1/querybatch", {"queries": queries})["results"]
    hits = []
    for name, result in zip(names, found):
        for v in result.get("vulns", []):
            hits.append(f"- {name}: [{v['id']}](https://osv.dev/vulnerability/{v['id']})")
    print("## Advisories for what third_party/ keeps\n")
    print("\n".join(hits) if hits else "None known (OSV).")
    print("\n## Newer releases\n")
    print("\n".join(newer) if newer else "None.")
    if lines:
        print("\n## Not checked\n")
        print("\n".join(lines))
    print("\n(slh-dsa has no release or recorded commit to ask by: third_party/slh-dsa/VERSION.)")
    return 1 if hits else 0


if __name__ == "__main__":
    sys.exit(main())

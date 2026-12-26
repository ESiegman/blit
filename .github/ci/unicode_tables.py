#!/usr/bin/env python3
"""The Unicode tables of src/base/utf8.hpp (how wide each character is, and
what joins the character before it), made from the Unicode data files:

    .github/ci/unicode_tables.py            write them again
    .github/ci/unicode_tables.py --check    fail if they are not what the files give

The files are fetched from the Unicode Consortium's own repository, at the
commit and with the checksums below, and kept in a cache folder
($BLIT_UNICODE_DATA, else ~/.cache/blit/unicode-VERSION).

A newer Unicode: change VERSION and COMMIT, run it with --sums and put what it
prints in SUMS, run it again without, then the tests `unicodetables` (the rules
utf8.hpp has in code, against the tables) and `unicode`.
"""
import difflib
import hashlib
import os
import re
import sys
import urllib.request
from pathlib import Path

VERSION = "18.0"
COMMIT = "243a758f24ad7d9a900235c580d3ac97de8668e8"  # github.com/unicode-org/unicodetools
SUMS = {
    "EastAsianWidth.txt": "a0cf29eacd00cfcaec4381c6b7c281685f18dbb4e7ff82b4076ccb342ca839aa",
    "auxiliary/GraphemeBreakProperty.txt": "0839dcb79e4ac639ecd538b1abf7c9d22e3f9dd265b7e182d33627aa4d75b45a",
    "emoji/emoji-data.txt": "80d00f8e616a0ef27fd6b8de3b758c06383b5d917e2977709578e68baf733bf1",
    "extracted/DerivedGeneralCategory.txt": "d6b151d2d40ee9b1876d26f417980f45ffae47b6055ccf7203cb31f07a030f94",
    "DerivedCoreProperties.txt": "09c928886a178fcafd93c29e4bd59073a058e5a100b716d425cb563ab50f68c9",
}

HEADER = Path(__file__).resolve().parents[2] / "src/base/utf8.hpp"
BEGIN = "// (Made by .github/ci/unicode_tables.py, down to its end: not changed by hand.)\n"
END = "// (The end of what .github/ci/unicode_tables.py makes.)\n"


def data(name):
    """A data file's text: the kept copy, or fetched."""
    folder = Path(os.environ.get("BLIT_UNICODE_DATA") or Path(os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache") / "blit" / f"unicode-{VERSION}")
    kept = folder / name.replace("/", "-")
    if kept.exists():
        raw = kept.read_bytes()
        if "--sums" in sys.argv or hashlib.sha256(raw).hexdigest() == SUMS[name]:
            return raw.decode()
    url = f"https://raw.githubusercontent.com/unicode-org/unicodetools/{COMMIT}/unicodetools/data/ucd/{VERSION}.0/{name}"
    with urllib.request.urlopen(url, timeout=60) as r:
        raw = r.read()
    got = hashlib.sha256(raw).hexdigest()
    if "--sums" not in sys.argv and got != SUMS[name]:
        sys.exit(f"{url} has checksum {got}, not {SUMS[name]}")
    folder.mkdir(parents=True, exist_ok=True)
    kept.write_bytes(raw)
    return raw.decode()


def values(name):
    """A property file: each value (several fields joined by ';'), and the code points that have it."""
    out = {}
    for line in data(name).splitlines():
        fields = [f.strip() for f in line.split("#")[0].split(";")]
        if len(fields) < 2:
            continue
        first, _, last = fields[0].partition("..")
        out.setdefault(";".join(fields[1:]), set()).update(range(int(first, 16), int(last or first, 16) + 1))
    return out


def runs(points):
    out = []
    for c in sorted(points):
        if out and out[-1][1] + 1 == c:
            out[-1][1] = c
        else:
            out.append([c, c])
    return out


def rows(items, each):
    return "".join("    " + ", ".join(items[i:i + each]) + ",\n" for i in range(0, len(items), each))


def ranges(name, points):
    items = [f"{{0x{a:04X}, 0x{b:04X}}}" for a, b in runs(points)]
    return f"inline constexpr u32 {name}[][2] = {{\n{rows(items, 5)}}};\n"


def tables():
    wide = values("EastAsianWidth.txt")
    breaks = values("auxiliary/GraphemeBreakProperty.txt")
    emoji = values("emoji/emoji-data.txt")
    category = values("extracted/DerivedGeneralCategory.txt")
    derived = values("DerivedCoreProperties.txt")

    # (Format characters that are drawn: the prepended signs, and the soft hyphen.)
    none = (category["Mn"] | category["Me"] | category["Cf"] | emoji["Emoji_Modifier"]) - breaks["Prepend"] - {0xAD}
    pictographic = emoji["Extended_Pictographic"]
    two = wide["W"] | wide["F"] | emoji["Emoji_Presentation"] | (pictographic & category["Cn"])
    marks = breaks["Extend"] | breaks["SpacingMark"]

    def width(c):
        return 0 if c in none else 2 if c in two else 3 if c in marks else 1

    index, blocks, at = [], [], {}
    for start in [*range(0, 0x40000, 128), *range(0xE0000, 0xE1000, 128)]:
        words = tuple(sum(width(start + w * 16 + k) << (2 * k) for k in range(16)) for w in range(8))
        if words not in at:
            at[words] = len(at)
            blocks += words
        index.append(at[words])
    if len(at) > 256:
        sys.exit(f"{len(at)} distinct blocks: kWidthIndex's u8 holds 256")
    for c in none | two | marks:
        if not (c < 0x40000 or 0xE0000 <= c < 0xE1000):
            sys.exit(f"U+{c:04X} is past what the tables hold")

    jamo = [f"{{0x{a:04X}, 0x{b:04X}, {kind}}}" for kind, name in enumerate(("L", "V", "T"), 1) for a, b in runs(breaks[name])]
    return (
        BEGIN
        + f"""inline constexpr u8 kWidthIndex[{len(index)}] = {{
{rows([str(i) for i in index], 24)}}};
inline constexpr u32 kWidthBlocks[{len(blocks)}] = {{
{rows([f"0x{w:08X}" for w in blocks], 8)}}};
// Characters of no width that are clusters of their own all the same
// (Grapheme_Cluster_Break Control): a cursor stops on either side of them.
{ranges("kZeroControls", {c for c in breaks["Control"] & none if c >= 0x300})}// Extended_Pictographic: what an emoji sequence joins after a zero width joiner.
{ranges("kPictographic", pictographic)}// Grapheme_Cluster_Break Prepend: a sign that goes with the character after
// it, as an Arabic number sign goes with its digits.
{ranges("kPrepend", breaks["Prepend"])}// Indic_Conjunct_Break Consonant and Linker (DerivedCoreProperties): a
// consonant, a linker (a virama) and a consonant are one character, a
// conjunct, as in Devanagari's "\u0915\u094d\u0937".
{ranges("kConsonant", derived["InCB;Consonant"])}{ranges("kLinker", derived["InCB;Linker"])}// Grapheme_Cluster_Break L (1), V (2) and T (3): Hangul's jamo. (hangul_kind()
// has them in code; the test `unicodetables` holds it against these.)
inline constexpr u32 kJamo[][3] = {{
{rows(jamo, 4)}}};
"""
        + END
    )


def main():
    if "--sums" in sys.argv:
        for name in SUMS:
            print(f'    "{name}": "{hashlib.sha256(data(name).encode()).hexdigest()}",')
        return 0
    text = HEADER.read_text()
    begin, end = text.index(BEGIN), text.index(END) + len(END)
    new = re.sub(r"Unicode \d+\.\d+", f"Unicode {VERSION}", text[:begin]) + tables() + text[end:]
    if new == text:
        print(f"src/base/utf8.hpp has Unicode {VERSION}'s tables.")
        return 0
    if "--check" in sys.argv:
        sys.stdout.writelines(list(difflib.unified_diff(text.splitlines(True), new.splitlines(True), "src/base/utf8.hpp", "as the data files give it"))[:60])
        print("src/base/utf8.hpp's tables are not what the Unicode data files give: run .github/ci/unicode_tables.py", file=sys.stderr)
        return 1
    HEADER.write_text(new)
    print("src/base/utf8.hpp written")
    return 0


if __name__ == "__main__":
    sys.exit(main())

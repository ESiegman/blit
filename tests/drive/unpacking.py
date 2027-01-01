"""What is inside a file (src/editor/bincontents.cpp), its checksums
(binchecks.cpp) and its parts list (binparts.cpp), in the window: a
router's flash opened down to a file in its filesystem, files taken out and
written, a checksum matched, a list exported. The images are tests/nest's,
which the real tools made; what is read from each is tests/nest_test.cpp's,
tests/checksum_test.cpp's and tests/partslist_test.cpp's.
"""

import hashlib
import json
import os
import shutil
import sys
import zlib

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
# The page's first line, by the machine's key for it.
TOP = "key:cmd+Up;" if sys.platform == "darwin" else "key:ctrl+Home;"


def setup(t, *names):
    t.init(INIT)
    p = t.path("u")
    os.makedirs(p, exist_ok=True)
    for f in names:
        shutil.copy(os.path.join(t.here, "nest", f), p)
    t.write("u/notes.txt", "123456789")
    return p


def page(b):
    """The page in front: its lines under the tabs and the keys."""
    return b.one("bindump").split("|")[3:]


def on(b, start):
    """The keys that put the cursor on the page's line that starts so, its
    tree's marks and indent aside."""
    n = [i for i, l in enumerate(page(b)) if l.strip(" \u25b8\u25be").startswith(start)][0]
    return TOP + "key:Down;" * (n + 3)


def test_down_to_a_file(t):
    p = setup(t, "router.bin", "root.sha256")
    b = t.blit(p + "/notes.txt", size="1600x900", cwd=p)
    try:
        b("open:" + p + "/router.bin;settle;command:Look inside the file\u2026;settle;frame")
        names = [l.strip(" \u25b8\u25be").split("  ")[0] for l in page(b) if "0x0" in l]
        t.check("what is in the flash", ("U-Boot image" in str(page(b)), [n for n in names if "SquashFS" in n or "rootfs" in n] != []), (True, True))
        t.check("the strip of it", "SquashFS" in b.one("bindump:strip"), True)
        b(on(b, "SquashFS") + "key:Return;settle;frame")
        b(on(b, "etc") + "key:Return;settle;frame")
        t.check("its files", [l.strip(" \u25b8\u25be").split("  ")[0] for l in page(b) if l.startswith("    ") and "0x0" not in l], ["a folder", "bin", "etc", "empty", "motd", "os-release", "usr"])
        # One opened, read only; the inspector is still there.
        b(on(b, "motd") + "key:Return;settle;frame")
        t.check("a file in it opened", (b.one("tabsdump").split(" | ")[-1], "hello from the inside" in str(b("docdump"))), ("motd", True))
        # All of it taken out, as it was packed.
        b("open:" + p + "/router.bin;settle;frame")
        b(on(b, "SquashFS") + "key:e;settle;key:ctrl+U;text:" + p + "/out;settle;key:Return;settle;frame")
        want = {}
        with open(p + "/root.sha256") as f:
            for l in f:
                want[l[66:].rstrip("\n")] = l[:64]
        have = {}
        for d, _, files in os.walk(p + "/out"):
            for f in files:
                with open(os.path.join(d, f), "rb") as g:
                    have[os.path.relpath(os.path.join(d, f), p + "/out")] = hashlib.sha256(g.read()).hexdigest()
        t.check("every file taken out, as it was", have, want)
        # Again, one of them changed since: asked whether it stays.
        with open(p + "/out/etc/motd", "w") as f:
            f.write("mine")
        os.remove(p + "/out/etc/os-release")
        for keys, stays in (("key:Return", True), ("key:Down;key:Return", False)):
            asked = b(on(b, "SquashFS") + "key:e;settle;key:ctrl+U;text:" + p + "/out;settle;key:Return;settle;frame;finddump;" + keys + ";settle;frame")
            with open(p + "/out/etc/motd") as f:
                t.check("taken out over it: " + ("kept" if stays else "replaced"), ("Replace them" in str(asked), f.read() == "mine", os.path.exists(p + "/out/etc/os-release")), (True, stays, True))
        # The filesystem itself as a file, and not over one that is there.
        b(on(b, "SquashFS") + "key:w;settle;key:ctrl+U;text:" + p + "/root.squashfs;key:Return;settle;frame")
        with open(p + "/root.squashfs", "rb") as f, open(p + "/router.bin", "rb") as g:
            fs, flash = f.read(), g.read()
        t.check("the filesystem written", (fs[:4], fs in flash), (b"hsqs", True))
    finally:
        b.close()
    # (Opened as any file, a filesystem is on its contents.)
    out = t.once("settle;bindump", p + "/root.squashfs", size="1600x900")
    t.check("a filesystem opened", "\u25b8 usr" in out[0], True)


def test_checksums(t):
    p = setup(t, "esp-app.bin")
    b = t.blit(p + "/notes.txt", size="1600x1400", cwd=p)
    try:
        b("command:Work out checksums\u2026;settle;frame")
        rows = {l.strip().split("  ")[0]: l.split() for l in page(b)}
        t.check("of the file in front, whatever it is", ("0xCBF43926" in rows["CRC-32"], "0x31C3" in rows["CRC-16/XMODEM"], "25f9e794323b453885f5181f1b624d0b" in rows["MD5"]), (True, True, True))
        b("key:v;frame;text:f7c3bc1d808e04732adf679965ccc34ca7ae3441;key:Return;frame")
        t.check("a value pasted", [l.split("  ")[-1] for l in page(b) if "is its" in l], ["is its SHA-1"])
        b("open:" + p + "/esp-app.bin;settle;command:Work out checksums\u2026;settle;frame")
        t.check("those stored in an image", [l for l in page(b) if l.startswith("Stored")], ["Stored in the file  2, all right"])
        with open(p + "/esp-app.bin", "r+b") as f:
            data = f.read()
            f.seek(40)
            f.write(bytes([data[40] ^ 1]))
            crc = zlib.crc32(data[:40] + bytes([data[40] ^ 1]) + data[41:])
        b("key:r;settle;frame")
        t.check("read again, changed: wrong", ([l for l in page(b) if l.startswith("Stored")], any(l.split()[:2] == ["CRC-32", "0x%08X" % crc] for l in page(b))), (["Stored in the file  2, 2 wrong"], True))
    finally:
        b.close()


def test_the_parts(t):
    p = setup(t, "router.bin")
    b = t.blit(p + "/notes.txt", size="1600x900", cwd=p)
    try:
        b("open:" + p + "/router.bin;settle;command:List the parts (SBOM)\u2026;settle;frame")
        parts = {l.split()[0]: l for l in page(b) if l.startswith("  ")}
        t.check("the packages in the filesystem in the flash", ("1.2.4-r2" in parts.get("musl", ""), "1.36.1-r5" in parts.get("busybox", "")), (True, True))
        # Both documents, by the list's first and second line.
        b("key:e;frame;key:Return;frame;key:ctrl+U;text:" + p + "/a.cdx.json;key:Return;settle;frame")
        b("key:e;frame;key:Down;key:Return;frame;key:ctrl+U;text:" + p + "/a.spdx.json;key:Return;settle;frame")
        with open(p + "/a.cdx.json") as f:
            cdx = json.load(f)
        with open(p + "/a.spdx.json") as f:
            spdx = json.load(f)
        purl = "pkg:apk/testlinux/musl@1.2.4-r2?arch=armv7"
        t.check("CycloneDX", (cdx["bomFormat"], cdx["metadata"]["component"]["name"], purl in [c.get("purl") for c in cdx["components"]]), ("CycloneDX", "router.bin", True))
        t.check("SPDX", (spdx["spdxVersion"], spdx["packages"][0]["name"], purl in [r["referenceLocator"] for q in spdx["packages"] for r in q.get("externalRefs", [])]), ("SPDX-2.3", "router.bin", True))
        with open(p + "/a.spdx.json") as f, open(p + "/a.cdx.json") as g:
            t.check("nothing of the machine it was made on", p in f.read() + g.read(), False)
        # One that is there is asked about, Return being no.
        b("key:e;frame;key:Return;frame;key:ctrl+U;text:" + p + "/a.cdx.json;key:Return;settle;frame")
        t.check("a file that is there is asked about", (b.one("askeddefault"), b.one("asked")), ("Cancel", "a.cdx.json is there already, as blit wrote it. Write over it?"))
    finally:
        b.close()

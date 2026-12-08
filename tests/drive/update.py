"""Updates, against a release made here: its JSON, as GitHub's API answers,
and its files beside it, all file:// URLs. A newer release is fetched, its
SHA-256 checked and put in place of a stand-in blit (an AppImage, the
installer's folder from the tarball, and on a Mac a blit.app), without
asking (updates.auto) or asked about first; one with the wrong sum is not.
With the release key, only a release signed by it, as the very file it is.
"""

import hashlib
import io
import os
import re
import shutil
import subprocess
import tarfile

INIT = "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\nblit.opt.git.enabled = false\n"

# A release key for the tests (minisign's form: Ed25519, its secret the
# bytes 00 01 .. 1f, never a real release's), and the signatures it made of
# two releases' AppImages ("new 99.0.7\n", "new 99.0.6\n"), as minisign -S
# makes them (BLAKE2b-512 signed; the trusted comment naming the file).
# Made with Python's cryptography; fixed here so the tests need no more.
KEY = 'RWTvzauJZ0UjAQOhB7/zzhC+HXDdGOdLwJln5NYwm6UNXx3chmQSVTG4'
SIGNED = {
    '99.0.7': 'untrusted comment: signature from minisign secret key\nRUTvzauJZ0UjAaWHY5M53zLShtx2itEj2bBYNqjbN2u1BmIkLBHsrkv+CQtx4YQjiG0uHPEJhuLC+lRvctYbhne/TS5heUzYIQM=\ntrusted comment: timestamp:1765000000\tfile:blit-99.0.7-x86_64.AppImage\thashed\nC3KEDi9Zozw59mQ+Fln0KV2SIl8KI0ce45a+mSzURMAPQgSPd+XDtfIfrZBEg3CAYDjcUcRoyWcK0E8nj3kkCQ==\n',
    '99.0.6': 'untrusted comment: signature from minisign secret key\nRUTvzauJZ0UjAbQIKGZxmQeUOkR35yYW0/qWyKfTdfy3Xa3yGIad1cDHOJ/lHXKu44r3DH8Msj/nmuzIv59l9a4JcuSJPBYD7wU=\ntrusted comment: timestamp:1765000000\tfile:blit-99.0.6-x86_64.AppImage\thashed\nbm+QwIponeJ0bZSPikwMgU8SltHcgM9lL7RMozNT/uSHaqo15WwRxOCuxueIm+t0zFXRRivD2aro4gXozuN9Bg==\n',
}


def setup(t):
    """(Skipped with no curl.) Blit's data folder the test's own, the release's URL, a.txt."""
    t.tool("curl")
    t.init(INIT)
    t.env["XDG_DATA_HOME"] = t.path("data")
    t.env["BLIT_UPDATES_URL"] = "file://%s/rel/latest.json" % t.dir
    t.env["BLIT_RELEASE_KEY"] = ""  # (none: SHA-256 alone, whatever key this build has; test_signed's own)
    t.write("a.txt", "hello\n")
    os.makedirs(t.path("apps"), exist_ok=True)


def sum_file(t, f):
    """What sha256sum says of a file of the release."""
    with open(t.path("rel", f), "rb") as h:
        t.write("rel/%s.sha256" % f, "%s  %s\n" % (hashlib.sha256(h.read()).hexdigest(), f))


def release(t, v):
    """The release's JSON and files, the AppImage's "new"."""
    shutil.rmtree(t.path("rel"), ignore_errors=True)
    t.write("rel/blit-%s-x86_64.AppImage" % v, "new %s\n" % v)
    t.write("rel/stage/blit.app/Contents/MacOS/blit", "new %s\n" % v)
    if shutil.which("ditto"):
        subprocess.run(["ditto", "-c", "-k", "--keepParent", "blit.app", t.path("rel/blit-%s-macos-arm64.zip" % v)], cwd=t.path("rel/stage"), check=True)
    else:
        t.write("rel/blit-%s-macos-arm64.zip" % v, "no zip here\n")
    with tarfile.open(t.path("rel/blit-%s-linux-x86_64.tar.gz" % v), "w:gz") as tar:
        for name, text, mode in (("bin/blit", "new %s\n" % v, 0o755), ("share/blit/install.sh", "#!/bin/sh\n", 0o755)):
            data = text.encode()
            info = tarfile.TarInfo("blit-%s-linux-x86_64/%s" % (v, name))
            info.size, info.mode = len(data), mode
            tar.addfile(info, io.BytesIO(data))
    for f in ("blit-%s-x86_64.AppImage" % v, "blit-%s-macos-arm64.zip" % v, "blit-%s-linux-x86_64.tar.gz" % v):
        sum_file(t, f)
    u = "file://%s/rel" % t.dir
    t.write(
        "rel/latest.json",
        """{"tag_name": "v%(v)s", "name": "blit %(v)s", "assets": [
 {"name": "blit-%(v)s-macos-arm64.zip", "browser_download_url": "%(u)s/blit-%(v)s-macos-arm64.zip"},
 {"name": "blit-%(v)s-macos-arm64.zip.sha256", "browser_download_url": "%(u)s/blit-%(v)s-macos-arm64.zip.sha256"},
 {"name": "blit-%(v)s-x86_64.AppImage", "browser_download_url": "%(u)s/blit-%(v)s-x86_64.AppImage"},
 {"name": "blit-%(v)s-x86_64.AppImage.sha256", "browser_download_url": "%(u)s/blit-%(v)s-x86_64.AppImage.sha256"},
 {"name": "blit-%(v)s-linux-x86_64.tar.gz", "browser_download_url": "%(u)s/blit-%(v)s-linux-x86_64.tar.gz"},
 {"name": "blit-%(v)s-linux-x86_64.tar.gz.sha256", "browser_download_url": "%(u)s/blit-%(v)s-linux-x86_64.tar.gz.sha256"}]}
"""
        % {"v": v, "u": u},
    )


def run(t, script, env=None):
    """Every line the run printed, joined by newlines (a shell's $(...))."""
    return "\n".join(t.once(script + ";luawait;asked;frame", t.path("a.txt"), size="800x600", env=env))


def cat(t, rel):
    try:
        with open(t.path(rel)) as f:
            return f.read().rstrip("\n")
    except OSError:
        return ""


def beside(t, *keep):
    """What is in apps/ but these."""
    return [n for n in sorted(os.listdir(t.path("apps"))) if n not in keep]


def test_an_appimage(t):
    # A newer AppImage: fetched without asking, checked, in place, a program.
    setup(t)
    release(t, "99.0.0")
    t.write("apps/blit.AppImage", "old\n")
    t.env["BLIT_UPDATE_TARGET"] = t.path("apps/blit.AppImage")
    got = run(t, "command:Check for updates")
    t.check("a newer AppImage: put in place", cat(t, "apps/blit.AppImage"), "new 99.0.0")
    t.check("the new AppImage: a program", os.access(t.path("apps/blit.AppImage"), os.X_OK), True)
    t.check("updates.auto: not asked", "Install it?" in got, False)
    t.check("installed: said", "blit: blit 99.0.0 is installed: it starts next time" in got, True)
    t.check("nothing left beside it", beside(t, "blit.AppImage"), [])
    # updates.auto off: asked first.
    t.init(INIT + "blit.opt.updates.auto = false\n")
    release(t, "99.0.5")
    t.write("apps/blit.AppImage", "old\n")
    got = run(t, "command:Check for updates")
    t.check("updates.auto off: asked first", bool(re.search(r"blit 99\.0\.5 is out \(this one is [0-9.]*\)\. Install it\?", got)), True)
    t.check("updates.auto off: put in place once said so", cat(t, "apps/blit.AppImage"), "new 99.0.5")
    t.init(INIT)
    # The wrong sum: nothing put in place.
    release(t, "99.0.1")
    t.write("rel/blit-99.0.1-x86_64.AppImage.sha256", "0" * 64 + "  blit-99.0.1-x86_64.AppImage\n")
    t.write("apps/blit.AppImage", "old\n")
    got = run(t, "command:Check for updates")
    t.check("the wrong SHA-256: not put in place", cat(t, "apps/blit.AppImage"), "old")
    t.check("the wrong SHA-256: said", "came with the wrong SHA-256" in got, True)
    # A sum written in upper case: the same sum, put in place.
    release(t, "99.0.2")
    h, name = cat(t, "rel/blit-99.0.2-x86_64.AppImage.sha256").split()
    t.write("rel/blit-99.0.2-x86_64.AppImage.sha256", "%s %s\n" % (h.upper(), name))
    t.write("apps/blit.AppImage", "old\n")
    run(t, "command:Check for updates")
    t.check("a SHA-256 in upper case: put in place", cat(t, "apps/blit.AppImage"), "new 99.0.2")
    # The same version (or an older one): the latest, nothing fetched.
    release(t, "0.0.1")
    got = run(t, "command:Check for updates")
    t.check("an older release: this is the latest", bool(re.search(r"blit: blit [0-9.]* is the latest", got)), True)
    t.check("an older release: not offered", "Install it" in got, False)


def signed(t, v, sig):
    """The AppImage's signature beside it, in the release's JSON too."""
    name = "blit-%s-x86_64.AppImage" % v
    t.write("rel/%s.minisig" % name, sig)
    j = cat(t, "rel/latest.json")
    t.write("rel/latest.json", j.replace("]}", ',\n {"name": "%s.minisig", "browser_download_url": "file://%s/rel/%s.minisig"}]}' % (name, t.dir, name)))


def test_signed(t):
    # A blit with the release key: a release put in place only if its
    # signature is that key's, of that very file, signed as that file.
    setup(t)
    t.env["BLIT_RELEASE_KEY"] = KEY
    t.env["BLIT_UPDATE_TARGET"] = t.path("apps/blit.AppImage")
    release(t, "99.0.7")
    signed(t, "99.0.7", SIGNED["99.0.7"])
    t.write("apps/blit.AppImage", "old\n")
    got = run(t, "command:Check for updates")
    t.check("signed by the release key: put in place", cat(t, "apps/blit.AppImage"), "new 99.0.7")
    t.check("signed: said installed", "blit: blit 99.0.7 is installed: it starts next time" in got, True)
    # No signature: not even fetched.
    release(t, "99.0.7")
    t.write("apps/blit.AppImage", "old\n")
    got = run(t, "command:Check for updates")
    t.check("no signature: not put in place", cat(t, "apps/blit.AppImage"), "old")
    t.check("no signature: said", "blit: blit 99.0.7 is out, but blit-99.0.7-x86_64.AppImage is not signed: not installed" in got, True)
    # Another file's signature (the file changed, its SHA-256 made again to match).
    release(t, "99.0.7")
    t.write("rel/blit-99.0.7-x86_64.AppImage", "evil 99.0.7\n")
    sum_file(t, "blit-99.0.7-x86_64.AppImage")
    signed(t, "99.0.7", SIGNED["99.0.7"])
    got = run(t, "command:Check for updates")
    t.check("a changed file: not put in place", cat(t, "apps/blit.AppImage"), "old")
    t.check("a changed file: said", "blit: blit 99.0.7's signature is not good (the signature does not match the file): not installed" in got, True)
    t.check("a changed file: not kept", os.path.exists(t.path("data/blit/update/blit-99.0.7-x86_64.AppImage")), False)
    # An older release's signed file passed off as this one: its signature
    # good, but for another file.
    release(t, "99.0.7")
    t.write("rel/blit-99.0.7-x86_64.AppImage", "new 99.0.6\n")
    sum_file(t, "blit-99.0.7-x86_64.AppImage")
    signed(t, "99.0.7", SIGNED["99.0.6"])
    got = run(t, "command:Check for updates")
    t.check("an older release's file: not put in place", cat(t, "apps/blit.AppImage"), "old")
    t.check("an older release's file: said",
            "blit: blit 99.0.7's signature is not good (its signature is for blit-99.0.6-x86_64.AppImage, not blit-99.0.7-x86_64.AppImage): not installed" in got, True)


def test_the_installers_folder(t):
    # The folder the installer unpacked the tarball as (packaging/install.sh):
    # the new one unpacked beside it and the two swapped, nothing left beside.
    setup(t)
    release(t, "99.0.0")
    t.write("apps/blit/bin/blit", "old\n")
    t.write("apps/blit/share/blit/install.sh", "#!/bin/sh\n")
    t.env["BLIT_UPDATE_TARGET"] = t.path("apps/blit")
    got = run(t, "command:Check for updates")
    t.check("the installer's folder: put in place", cat(t, "apps/blit/bin/blit"), "new 99.0.0")
    t.check("the installer's folder: a program", os.access(t.path("apps/blit/bin/blit"), os.X_OK), True)
    t.check("the installer's folder: said", "blit: blit 99.0.0 is installed: it starts next time" in got, True)
    t.check("the installer's folder: nothing left beside it", beside(t, "blit"), [])
    # The wrong sum: what was there kept.
    release(t, "99.0.1")
    t.write("rel/blit-99.0.1-linux-x86_64.tar.gz.sha256", "0" * 64 + "  blit-99.0.1-linux-x86_64.tar.gz\n")
    got = run(t, "command:Check for updates")
    t.check("the installer's folder, the wrong SHA-256: kept", cat(t, "apps/blit/bin/blit"), "new 99.0.0")
    t.check("the installer's folder, the wrong SHA-256: nothing beside it", beside(t, "blit"), [])


def test_at_the_start(t):
    # At the start: once a day (the second start asks nothing).
    setup(t)
    t.env["BLIT_UPDATE_TARGET"] = t.path("apps/blit.AppImage")
    release(t, "99.0.0")
    t.write("apps/blit.AppImage", "old\n")
    run(t, "frame")
    t.check("at the start: looked for and installed", cat(t, "apps/blit.AppImage"), "new 99.0.0")
    t.write("apps/blit.AppImage", "old\n")
    run(t, "frame")
    t.check("at the start: not again the same day", cat(t, "apps/blit.AppImage"), "old")
    # updates.check off: not at the start.
    shutil.rmtree(t.path("data"), ignore_errors=True)
    t.init(INIT + "blit.opt.updates.check = false\n")
    run(t, "frame")
    t.check("updates.check off: not looked for", cat(t, "apps/blit.AppImage"), "old")
    # updates.auto off: at the start, a toast with Install on it, nothing in the way and nothing installed.
    shutil.rmtree(t.path("data"), ignore_errors=True)
    t.init(INIT + "blit.opt.updates.auto = false\n")
    got = run(t, "frame")
    t.check("updates.auto off, at the start: told", "blit: blit 99.0.0 is out (this one is" in got, True)
    t.check("updates.auto off, at the start: no box in the way", "Install it?" in got, False)
    t.check("updates.auto off, at the start: not installed", cat(t, "apps/blit.AppImage"), "old")
    # Not answered (curl failed): asked again at the next start, not a day later.
    shutil.rmtree(t.path("data"), ignore_errors=True)
    t.init(INIT)
    os.rename(t.path("rel/latest.json"), t.path("rel/gone.json"))
    run(t, "frame")
    os.rename(t.path("rel/gone.json"), t.path("rel/latest.json"))
    run(t, "frame")
    t.check("not answered: asked again at the next start", cat(t, "apps/blit.AppImage"), "new 99.0.0")


def test_installed_some_other_way(t):
    # Installed some other way: only told.
    setup(t)
    release(t, "99.0.0")
    t.write("apps/blit.AppImage", "old\n")
    got = run(t, "command:Check for updates", env={"BLIT_UPDATE_TARGET": "", "APPIMAGE": None})
    t.check("installed otherwise: told", "blit: blit 99.0.0 is out (this one is" in got, True)
    # A blit.app (a Mac's): unpacked beside it and swapped.
    if shutil.which("ditto"):
        t.write("apps/blit.app/Contents/MacOS/blit", "old\n")
        got = run(t, "command:Check for updates", env={"BLIT_UPDATE_TARGET": t.path("apps/blit.app"), "APPIMAGE": None})
        t.check("a newer blit.app: put in place", cat(t, "apps/blit.app/Contents/MacOS/blit"), "new 99.0.0")
        t.check("blit.app: nothing left beside it", beside(t, "blit.AppImage", "blit.app"), [])
    # curl not installed: said, naming it and this machine.
    without = t.path("without-curl")
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" curl', "sh", t.here, without], check=True)
    got = run(t, "command:Check for updates", env={"PATH": without, "BLIT_UPDATE_TARGET": "", "APPIMAGE": None})
    t.check("curl not installed: said", "blit: Could not ask for the latest release: curl is not installed on %s" % t.machine in got, True)


def test_pre_releases(t):
    # Pre-releases, in semver's order: a release after its pre-releases, and
    # these by their words in turn (numbers as numbers, and before any other
    # word; fewer words first); a "+build" counts for nothing.
    setup(t)

    def order(running, rel, newer):
        """What this blit (as RUNNING) says of RELEASE."""
        release(t, rel)
        got = run(t, "command:Check for updates", env={"BLIT_UPDATE_VERSION": running, "BLIT_UPDATE_TARGET": "", "APPIMAGE": None})
        if newer:
            t.check("%s, then %s: newer" % (running, rel), "blit: blit %s is out (this one is %s)" % (rel, running) in got, True)
        else:
            t.check("%s, then %s: the latest" % (running, rel), "blit: blit %s is the latest" % running in got, True)

    order("1.0.0-rc1", "1.0.0", True)
    order("1.0.0", "1.0.0-rc1", False)
    order("1.0.0-rc.2", "1.0.0-rc.10", True)
    order("1.0.0-rc.10", "1.0.0-rc.2", False)
    order("1.0.0-alpha", "1.0.0-alpha.1", True)
    order("1.0.0-alpha.1", "1.0.0-alpha.beta", True)
    order("1.0.0-beta", "1.0.0-alpha.9", False)
    order("1.0.0-rc.1", "1.0.0-rc.1+build.5", False)
    order("0.9.9", "1.0.0-alpha", True)
    order("1.0.0-rc1", "1.0.1-rc1", True)

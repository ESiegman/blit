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

PREVIEW = 'blit.opt.updates.channel = "preview"\n'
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
# And of minisign 2.0's default kind, SLH-DSA-SHA2-128s (a .minisig2: one
# signature, over the file's SHA-256 and the trusted comment): a key OpenSSL
# made (tests/sign_test_slhdsa.inc's) and its signature of 99.0.7's AppImage.
KEY_SL = 'U0wBI0VniavN76yKZSPjNGW72Iw8lhwpf7geo4Dz+lD4Ij5+vEvHTgrD'
SIGNED_SL = (
    'untrusted comment: signature from minisign secret key\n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\ntrusted comment: timestamp:1765000000\tfile:blit-99.0.7-x8'
    '6_64.AppImage\thashed\n')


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


def release(t, v, preview=False):
    """The release's JSON and files, the AppImage's "new"; a preview only in
    the list of every release (releases.json), the latest an old one."""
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
    one = cat(t, "rel/latest.json")
    if preview:
        one = one.replace("{", '{"prerelease": true, ', 1)
        t.write("rel/latest.json", '{"tag_name": "v0.0.1", "assets": []}')
    # (With what else GitHub lists: the agents' releases, a draft.)
    t.write("rel/releases.json", '[{"tag_name": "agents-99", "prerelease": true}, {"tag_name": "v999.0.0", "draft": true},\n%s]' % one)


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


def signed(t, v, sig, suffix=".minisig"):
    """The AppImage's signature beside it, in the release's JSON too."""
    name = "blit-%s-x86_64.AppImage" % v + suffix
    t.write("rel/%s" % name, sig)
    for f in ("rel/latest.json", "rel/releases.json"):
        j = cat(t, f)
        t.write(f, j.replace('"}]}', '"},\n {"name": "%s", "browser_download_url": "file://%s/rel/%s"}]}' % (name, t.dir, name)))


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


def test_signed_post_quantum(t):
    # The release key minisign 2.0 makes by default (SLH-DSA): a release
    # signed so (its .minisig2) put in place; one with an Ed25519 signature
    # alone (another key's kind) is not.
    setup(t)
    t.env["BLIT_RELEASE_KEY"] = KEY_SL
    t.env["BLIT_UPDATE_TARGET"] = t.path("apps/blit.AppImage")
    release(t, "99.0.7")
    signed(t, "99.0.7", SIGNED_SL, ".minisig2")
    t.write("apps/blit.AppImage", "old\n")
    got = run(t, "command:Check for updates")
    t.check("signed with SLH-DSA: put in place", cat(t, "apps/blit.AppImage"), "new 99.0.7")
    t.check("SLH-DSA: said installed", "blit: blit 99.0.7 is installed: it starts next time" in got, True)
    release(t, "99.0.7")
    signed(t, "99.0.7", SIGNED["99.0.7"])
    t.write("apps/blit.AppImage", "old\n")
    got = run(t, "command:Check for updates")
    t.check("an Ed25519 signature for an SLH-DSA key: not put in place", cat(t, "apps/blit.AppImage"), "old")
    t.check("an Ed25519 signature: said",
            "blit: blit 99.0.7's signature is not good (an Ed25519 signature, but this blit's key is an SLH-DSA one): not installed" in got, True)
    # A backup key built in after the release key: a release signed with it is taken.
    t.env["BLIT_RELEASE_KEY"] = KEY_SL + "," + KEY
    release(t, "99.0.7")
    signed(t, "99.0.7", SIGNED["99.0.7"])
    t.write("apps/blit.AppImage", "old\n")
    run(t, "command:Check for updates")
    t.check("signed with the backup key: put in place", cat(t, "apps/blit.AppImage"), "new 99.0.7")


def test_the_installers_folder(t):
    # The folder the installer unpacked the tarball as (packaging/install.sh):
    # the new one unpacked beside it and the two swapped, nothing left beside.
    setup(t)
    release(t, "99.0.0")
    t.write("apps/blit/bin/blit", "old\n", 0o755)  # (a program, as the installer leaves it)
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
    # The new one marked as blit's own (what lets the installer and the next update replace it).
    t.check("the installer's folder: marked as blit's own", os.path.isfile(t.path("apps/blit/share/blit/installed-by-blit")), True)


def test_a_folder_not_blits_own(t):
    # A folder that blit is in with others' files (an older installer's
    # --dir ~/.local): never replaced, the others' files kept.
    setup(t)
    release(t, "99.0.0")
    t.write("apps/local/bin/blit", "old\n")
    t.write("apps/local/share/blit/install.sh", "#!/bin/sh\n")
    t.write("apps/local/share/othertool/data", "keep me\n")
    t.env["BLIT_UPDATE_TARGET"] = t.path("apps/local")
    got = run(t, "command:Check for updates")
    t.check("not blit's own: others' files kept", cat(t, "apps/local/share/othertool/data"), "keep me")
    t.check("not blit's own: not replaced", cat(t, "apps/local/bin/blit"), "old")
    t.check("not blit's own: said", "is not a folder of blit's own" in got, True)
    t.check("not blit's own: nothing left beside it", beside(t, "local"), [])
    # With the marker (installed into a folder of its own, then renamed): replaced.
    t.write("apps/local/share/blit/installed-by-blit", "blit's own\n")
    os.remove(t.path("apps/local/share/othertool/data"))
    os.rmdir(t.path("apps/local/share/othertool"))
    got = run(t, "command:Check for updates")
    t.check("marked as blit's own: replaced", cat(t, "apps/local/bin/blit"), "new 99.0.0")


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


def test_scripts_started_again_meanwhile(t):
    # The scripts run again from the start while the update is fetched: it
    # goes on, and another check can be asked for after it.
    setup(t)
    release(t, "99.0.0")
    t.env["BLIT_UPDATE_TARGET"] = t.path("apps/blit.AppImage")
    t.write("apps/blit.AppImage", "old\n")
    t.write("bin/curl", "#!/bin/sh\nsleep 1\nexec %s \"$@\"\n" % shutil.which("curl"), 0o755)
    slow = {"PATH": t.path("bin") + ":" + os.environ["PATH"]}
    got = run(t, "command:Check for updates;wait:200;lua:blit.cmd('Reload');frame", env=slow)
    t.check("put in place all the same", cat(t, "apps/blit.AppImage"), "new 99.0.0")
    t.check("and said", "99.0.0" in got, True)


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


def test_in_a_package(t):
    # A blit from a package (share/blit/package beside it): its package
    # manager's to update. It never looks by itself, says so when asked, and
    # replaces nothing, another program's AppImage (APPIMAGE left in the
    # environment by the terminal it was started from) least of all.
    setup(t)
    release(t, "99.0.0")
    t.write("apps/other.AppImage", "another program\n")
    t.write("package", "kind=deb\ncommand=blit\nremove=sudo apt remove blit\n")
    env = {"BLIT_UPDATE_TARGET": "", "APPIMAGE": t.path("apps/other.AppImage"), "BLIT_PACKAGE_FILE": t.path("package")}
    got = run(t, "frame", env=env)
    t.check("a package's, at the start: nothing said", "99.0.0" in got, False)
    t.check("a package's, at the start: not even looked", os.path.exists(t.path("data/blit/update-checked")), False)
    got = run(t, "command:Check for updates", env=env)
    t.check("a package's, asked: told whose it is", "): it came in a package (deb), so your package manager updates it" in got, True)
    t.check("a package's: nothing fetched", os.path.exists(t.path("data/blit/update")), False)
    t.check("a package's: another program's AppImage kept", cat(t, "apps/other.AppImage"), "another program")
    # Skipping a version and going back: the package manager's too, though a
    # blit the installer once put here left one to go back to.
    got = run(t, "command:Skip this update", env=env)
    t.check("a package's, a version skipped: told whose it is", "so your package manager updates it, or holds it back" in got, True)
    t.write("data/blit/previous/version", "0.0.1\n")
    got = run(t, "command:Go back to the blit before", env=env)
    said = "This blit came in a package (deb): an older one is your package manager's to put back"
    t.check("a package's, gone back from: told whose it is", said in got, True)
    r = subprocess.run([t.binary, "--go-back"], env={**os.environ, **{k: v for k, v in t.env.items() if v is not None}, **env}, capture_output=True, text=True)
    t.check("a package's, --go-back: refused, told whose it is", (r.returncode, said in r.stderr), (1, True))
    # Its command came with it: no link made to it.
    got = run(t, "command:Put the blit command on the PATH", env=env)
    t.check("a package's command: already there", "This blit came in a package (deb), with its command: blit" in got, True)
    t.check("a package's command: no link made", os.path.lexists(os.path.join(t.commands, "blit")), False)


def test_pre_releases(t):
    # Pre-releases, in semver's order: a release after its pre-releases, and
    # these by their words in turn (numbers as numbers, and before any other
    # word; fewer words first); a "+build" counts for nothing.
    setup(t)
    t.init(INIT + PREVIEW)

    def order(running, rel, newer):
        """What this blit (as RUNNING) says of RELEASE."""
        release(t, rel, preview="-" in rel)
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


def test_channels(t):
    # A pre-release: the preview channel's alone; its signature checked as a
    # stable one's is.
    setup(t)
    t.env["BLIT_RELEASE_KEY"] = KEY
    t.env["BLIT_UPDATE_TARGET"] = t.path("apps/blit.AppImage")
    release(t, "99.0.7", preview=True)
    signed(t, "99.0.7", SIGNED["99.0.7"])
    t.write("apps/blit.AppImage", "old\n")
    got = run(t, "frame")
    t.check("stable: a preview is not installed", cat(t, "apps/blit.AppImage"), "old")
    t.check("stable: nor told of", "99.0.7" in got, False)
    got = run(t, "command:Check for updates", env={"BLIT_UPDATE_VERSION": "1.0.0-rc.1"})
    t.check("a preview on the stable channel: said to stay", "blit: blit 1.0.0-rc.1 is a preview, newer than the latest stable release (0.0.1)" in got, True)
    # The channel just chosen: looked at, though the other was today.
    t.init(INIT + PREVIEW)
    run(t, "frame")
    t.check("preview: installed at the next start", cat(t, "apps/blit.AppImage"), "new 99.0.7")
    for what, sig, says in (("not signed", None, "is not signed: not installed"), ("signed for another file", SIGNED["99.0.6"], "signature is not good")):
        release(t, "99.0.7", preview=True)
        if sig:
            signed(t, "99.0.7", sig)
        t.write("apps/blit.AppImage", "old\n")
        got = run(t, "command:Check for updates")
        t.check("preview, %s: not put in place" % what, cat(t, "apps/blit.AppImage"), "old")
        t.check("preview, %s: said" % what, says in got, True)
    # A stable release newer than every preview: the preview channel's too.
    release(t, "99.0.7")
    signed(t, "99.0.7", SIGNED["99.0.7"])
    t.write("rel/releases.json", "[]")
    run(t, "command:Check for updates")
    t.check("preview: a stable release not in the list is found", cat(t, "apps/blit.AppImage"), "new 99.0.7")


def test_skip(t):
    # A version skipped: not offered again, at the start or when asked; the
    # one after it is.
    setup(t)
    t.env["BLIT_UPDATE_TARGET"] = t.path("apps/blit.AppImage")
    release(t, "99.0.0")
    t.write("apps/blit.AppImage", "old\n")
    t.init(INIT + "blit.opt.updates.check = false\n")
    got = run(t, "command:Skip this update")
    t.check("skipped: said", "blit: blit 99.0.0 is skipped: the release after it is offered" in got, True)
    got = run(t, "command:Check for updates")
    t.check("skipped, asked for: not installed", cat(t, "apps/blit.AppImage"), "old")
    t.check("skipped, asked for: said to be", "blit: blit 99.0.0 is the latest, and skipped (this one is" in got, True)
    t.init(INIT)
    os.remove(t.path("data/blit/update-checked"))
    got = run(t, "frame")
    t.check("skipped, at the start: not installed", cat(t, "apps/blit.AppImage"), "old")
    t.check("skipped, at the start: not a word", "99.0.0" in got, False)
    release(t, "99.0.1")
    run(t, "command:Check for updates")
    t.check("the one after it: installed", cat(t, "apps/blit.AppImage"), "new 99.0.1")
    got = run(t, "command:Skip this update", env={"BLIT_UPDATE_VERSION": "99.0.1"})
    t.check("nothing to skip: said", "blit: blit 99.0.1 is the latest" in got, True)


def there_and_back(t, name, target, prog):
    """Updated from 98 to 99, back with no network, and forward again."""
    release(t, "99.0.0")
    t.env["BLIT_UPDATE_TARGET"] = t.path(target)
    init = INIT + "-- mine\n"
    t.write("data/blit/keep-me", "mine\n")
    old = {"BLIT_UPDATE_VERSION": "98.0.0"}
    new = {"BLIT_UPDATE_VERSION": "99.0.0"}
    t.init(INIT + "blit.opt.updates.check = false\n")
    got = run(t, "command:Go back to the blit before", env=old)
    t.check(name + ", nothing kept: said", "No earlier blit is kept" in got, True)
    t.init(init)
    run(t, "command:Check for updates", env=old)
    t.check(name + ": updated", cat(t, prog), "new 99.0.0")
    # (No network from here: nowhere to ask.)
    os.rename(t.path("rel"), t.path("gone"))
    got = run(t, "command:Go back to the blit before", env=new)
    t.check(name + ": asked first", "Go back to blit 98.0.0 (from 99.0.0)?" in got, True)
    t.check(name + ": back", cat(t, prog), "old")
    t.check(name + ": a program still", os.access(t.path(prog), os.X_OK), True)
    t.check(name + ": said", "blit: blit 98.0.0 is back: it starts next time, and 99.0.0 is not offered again" in got, True)
    t.check(name + ": nothing left beside it", beside(t, os.path.basename(target)), [])
    t.check(name + ": the settings as they were", cat(t, "init.lua") + "\n", init)
    t.check(name + ": the data as it was", cat(t, "data/blit/keep-me"), "mine")
    os.rename(t.path("gone"), t.path("rel"))
    os.path.exists(t.path("data/blit/update-checked")) and os.remove(t.path("data/blit/update-checked"))
    run(t, "frame", env=old)
    t.check(name + ": the one left not installed again", cat(t, prog), "old")
    got = run(t, "command:Go back to the blit before", env=old)
    t.check(name + ": and forward again", cat(t, prog), "new 99.0.0")
    t.check(name + ": the older one not called skipped", "is not offered again" in got, False)
    t.check(name + ": no longer skipped", cat(t, "data/blit/updates-skipped"), "")
    # From a shell, for a blit that opens no window.
    out = subprocess.run([t.binary, "--go-back"], env={**t.env, **new}, capture_output=True, text=True)
    t.check(name + ", --go-back: back", (out.returncode, cat(t, prog)), (0, "old"))
    t.check(name + ", --go-back: said", out.stdout.startswith("blit 98.0.0 is back"), True)


def test_go_back_appimage(t):
    setup(t)
    t.write("apps/blit.AppImage", "old\n", 0o755)
    there_and_back(t, "an AppImage", "apps/blit.AppImage", "apps/blit.AppImage")
    # Another blit's kept copy is never put here.
    t.write("apps/other.AppImage", "other\n", 0o755)
    got = run(t, "command:Go back to the blit before", env={"BLIT_UPDATE_TARGET": t.path("apps/other.AppImage")})
    t.check("another blit's copy: refused", "The earlier blit kept is" in got, True)
    t.check("another blit's copy: left as it was", cat(t, "apps/other.AppImage"), "other")


def test_go_back_folder(t):
    setup(t)
    t.write("apps/blit/bin/blit", "old\n", 0o755)
    t.write("apps/blit/share/blit/install.sh", "#!/bin/sh\n")
    there_and_back(t, "the installer's folder", "apps/blit", "apps/blit/bin/blit")


def test_go_back_app(t):
    t.tool("ditto")
    setup(t)
    t.write("apps/blit.app/Contents/MacOS/blit", "old\n", 0o755)
    there_and_back(t, "blit.app", "apps/blit.app", "apps/blit.app/Contents/MacOS/blit")
    # One kept by blit 1.0.0, whose copy the Mac may still list as an app:
    # blit.app is listed again, once, and the note says so.
    about = "version=98.0.0\nof=%s\nnow=99.0.0\n" % t.path("apps/blit.app")
    t.write("data/blit/previous/about", about)
    t.write("lsregister", '#!/bin/sh\necho "$@" >>"%s"\n' % t.path("listed"), 0o755)
    t.init(INIT + "blit.opt.updates.check = false\n")
    for _ in range(2):
        run(t, "wait:500;frame", env={"BLIT_UPDATE_TARGET": t.path("apps/blit.app"), "APPIMAGE": None, "BLIT_LSREGISTER": t.path("lsregister")})
    t.check("kept by 1.0.0: listed again, once", cat(t, "listed"), "-f " + t.path("apps/blit.app"))
    t.check("kept by 1.0.0: noted", cat(t, "data/blit/previous/about"), about + "apart=1")


def test_kept_while_open(t):
    # Two updates while one blit stays open: the one kept is the one that
    # ran, not the one between that never started.
    setup(t)
    old = {"BLIT_UPDATE_VERSION": "98.0.0"}
    t.env["BLIT_UPDATE_TARGET"] = t.path("apps/blit.AppImage")
    t.write("apps/blit.AppImage", "old\n", 0o755)
    for v in ("99.0.0", "99.0.1"):
        release(t, v)
        run(t, "command:Check for updates", env=old)
    t.check("updated twice", cat(t, "apps/blit.AppImage"), "new 99.0.1")
    got = run(t, "command:Go back to the blit before", env=old)
    t.check("back to the one that ran", cat(t, "apps/blit.AppImage"), "old")
    t.check("the last one is the one skipped", "and 99.0.1 is not offered again" in got, True)

"""More windows, as real windows of a display: blit started on an X server
of its own (Xvfb), not --offscreen, so that each window it opens is an SDL
window and closing one destroys it (SDL_DestroyWindow), which the drive
suites, all off a display, never do. Driven from outside through the
running blit's socket (--remote-command): a tab moved to a window of its
own and back, each way of closing a window, blit alive after each.

Then the same on Wayland, SDL's Wayland driver against a Weston of its own
(headless, drawing with pixman), at a scale of 1 and of 2 (a HiDPI
display's): the surfaces, their scale and their closing, which an X server
never exercises, and which is how blit runs on most Linux desktops.

Each skipped where its server is not installed; 77 where neither is.

    python3 tests/xwindows.py build/blit
"""

import os
import shutil
import subprocess
import sys
import tempfile
import time

import testhome


def setup_env(top):
    env = dict(os.environ)
    for k in ("WAYLAND_DISPLAY", "DISPLAY", "BLIT_APPEARANCE"):
        env.pop(k, None)
    env.update({
        "HOME": top,
        "XDG_RUNTIME_DIR": os.path.join(top, "run"),
        "XDG_CONFIG_HOME": os.path.join(top, "config"),
        "XDG_DATA_HOME": os.path.join(top, "data"),
        "XDG_STATE_HOME": os.path.join(top, "state"),
        "XDG_CACHE_HOME": os.path.join(top, "cache"),
    })
    for d in ("run", "config", "data", "state", "cache"):
        os.makedirs(os.path.join(top, d), mode=0o700)
    for name in ("a.txt", "b.txt", "c.txt"):
        with open(os.path.join(top, name), "w") as f:
            f.write(name + "\n")
    return env


def start_xvfb(env, more=()):
    """An X server on a display it picks (-displayfd: it writes the number), or None."""
    xvfb = shutil.which("Xvfb")
    if not xvfb:
        return None, "no Xvfb"
    r, w = os.pipe()
    x = subprocess.Popen([xvfb, "-displayfd", str(w), "-screen", "0", "1600x1000x24", "-nolisten", "tcp", *more],
                         pass_fds=(w,), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    os.close(w)
    display = b""
    deadline = time.time() + 15
    while not display.endswith(b"\n") and time.time() < deadline:
        chunk = os.read(r, 16)
        if not chunk:
            break
        display += chunk
    os.close(r)
    if not display.strip():
        x.kill()
        x.wait()
        return None, "Xvfb did not start"
    env["DISPLAY"] = ":" + display.decode().strip()
    env["SDL_VIDEO_DRIVER"] = "x11"
    return x, None


def start_weston(env, scale, more=()):
    """A headless Weston (pixman: no GPU), its socket in XDG_RUNTIME_DIR, or None."""
    weston = shutil.which("weston")
    if not weston:
        return None, "no weston"
    sock = "blit-wayland-%d" % scale
    log = open(os.path.join(env["HOME"], "weston-%d.log" % scale), "w")
    w = subprocess.Popen([weston, "--backend=headless", "--renderer=pixman", "--socket=" + sock, "--width=1600", "--height=1000",
                          "--scale=%d" % scale, "--idle-time=0", "--no-config", *more], env=env, stdout=log, stderr=subprocess.STDOUT)
    path = os.path.join(env["XDG_RUNTIME_DIR"], sock)
    deadline = time.time() + 15
    while not os.path.exists(path) and time.time() < deadline and w.poll() is None:
        time.sleep(0.1)
    if not os.path.exists(path):
        w.kill()
        w.wait()
        return None, "weston did not start"
    env["WAYLAND_DISPLAY"] = sock
    env["SDL_VIDEO_DRIVER"] = "wayland"
    return w, None


def windows(blit, top, env, what):
    """The windows' steps, on the display env names: what failed (None: blit cannot draw there)."""
    failed = []
    log = open(os.path.join(top, "blit.log"), "a")
    log.write("== %s\n" % what)
    log.flush()
    b = subprocess.Popen([blit, "a.txt", "b.txt", "c.txt"], cwd=top, env=env, stdout=log, stderr=subprocess.STDOUT)
    try:
        # Up once its socket answers.
        deadline = time.time() + 30
        up = False
        while time.time() < deadline:
            if b.poll() is not None:
                break
            q = subprocess.run([blit, "--remote-query", "state"], cwd=top, env=env, capture_output=True, text=True, timeout=10)
            if q.returncode == 0:
                up = True
                break
            time.sleep(0.3)
        # (A display blit cannot draw on, as an Xvfb with no DRI3 where Mesa's
        # lavapipe is not installed: it says why in a dialog, which waits.)
        log.flush()
        with open(os.path.join(top, "blit.log"), errors="replace") as f:
            said = f.read()
        if not up and "no Vulkan device that can draw" in said:
            return None

        def step(name, command):
            if b.poll() is not None:
                return
            subprocess.run([blit, "--remote-command", command], cwd=top, env=env, capture_output=True, timeout=15)
            time.sleep(1.0)  # (deliberate: the move, and a second of frames after it in which blit must not end)
            if b.poll() is not None:
                failed.append("%s: %s: blit ended (%d)" % (what, name, b.returncode))

        if b.poll() is not None:
            failed.append("%s: blit did not start (%d)" % (what, b.returncode))
        # A window whose only tab goes back: closed, from the frame after.
        step("a tab moved to a new window", "Move the tab to a new window")
        step("its window closed, the tab moved back", "Move the tab to the first window")
        # A second window's only tab moved to a third: the second closed.
        step("a tab to a new window again", "Move the tab to a new window")
        step("its only tab to yet another window", "Move the tab to a new window")
        step("that one's back too", "Move the tab to the first window")
        # Two windows open at once, each closed in turn.
        step("a second window", "Move the tab to a new window")
        step("back to the first", "Move the tab to the first window")
        step("a tab out once more", "Move the tab to a new window")
        step("the last one back", "Move the tab to the first window")
        if b.poll() is None:
            subprocess.run([blit, "--remote-command", "Quit"], cwd=top, env=env, capture_output=True, timeout=15)
            try:
                b.wait(timeout=10)
            except subprocess.TimeoutExpired:
                failed.append("%s: Quit: blit did not end" % what)
    finally:
        if b.poll() is None:
            b.kill()
            b.wait()
        log.close()
    return failed


def main():
    testhome.ensure(sys.argv)
    blit = os.path.abspath(sys.argv[1])
    top = tempfile.mkdtemp(prefix="blit-xwindows-")
    failed = []
    ran = 0
    displays = (("x11", "X11 (Xvfb)", start_xvfb), ("wayland1", "Wayland (Weston, scale 1)", lambda e: start_weston(e, 1)),
                ("wayland2", "Wayland (Weston, scale 2)", lambda e: start_weston(e, 2)))
    for name, what, start in displays:
        home = os.path.join(top, name)  # (a home of its own for each: blit's socket and state apart)
        os.makedirs(home)
        env = setup_env(home)
        server, why = start(env)
        if server is None:
            print("xwindows: %s skipped (%s)" % (what, why))
            continue
        ran += 1
        try:
            got = windows(blit, home, env, what)
        finally:
            server.kill()
            server.wait()
        if got is None:
            ran -= 1
            print("xwindows: %s skipped (blit cannot draw there: no Vulkan device that can, and no lavapipe)" % what)
            continue
        if got:
            failed += got
            with open(os.path.join(home, "blit.log")) as f:
                print("blit's output (%s):\n%s" % (what, f.read()[-3000:]))
    if failed:
        for f in failed:
            print("FAIL: " + f)
        return 1
    shutil.rmtree(top, ignore_errors=True)
    if not ran:
        print("xwindows: skipped (no display it could run on: above, why)")
        return 77
    print("xwindows: all passed (%d displays)" % ran)
    return 0


if __name__ == "__main__":
    sys.exit(main())

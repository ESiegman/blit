"""More windows, as real windows of a display: blit started on an X server
of its own (Xvfb), not --offscreen, so that each window it opens is an SDL
window and closing one destroys it (SDL_DestroyWindow), which the drive
suites, all off a display, never do. Driven from outside through the
running blit's socket (--remote-command): a tab moved to a window of its
own and back, each way of closing a window, blit alive after each.

Skipped (77) where there is no Xvfb.

    python3 tests/xwindows.py build/blit
"""

import os
import shutil
import subprocess
import sys
import tempfile
import time


def main():
    blit = os.path.abspath(sys.argv[1])
    xvfb = shutil.which("Xvfb")
    if not xvfb:
        print("xwindows: skipped (no Xvfb)")
        return 77
    top = tempfile.mkdtemp(prefix="blit-xwindows-")
    env = dict(os.environ)
    for k in ("WAYLAND_DISPLAY", "BLIT_APPEARANCE"):
        env.pop(k, None)
    env.update({
        "HOME": top,
        "XDG_RUNTIME_DIR": os.path.join(top, "run"),
        "XDG_CONFIG_HOME": os.path.join(top, "config"),
        "XDG_DATA_HOME": os.path.join(top, "data"),
        "XDG_STATE_HOME": os.path.join(top, "state"),
        "XDG_CACHE_HOME": os.path.join(top, "cache"),
        "SDL_VIDEO_DRIVER": "x11",
    })
    for d in ("run", "config", "data", "state", "cache"):
        os.makedirs(os.path.join(top, d), mode=0o700)
    for name in ("a.txt", "b.txt", "c.txt"):
        with open(os.path.join(top, name), "w") as f:
            f.write(name + "\n")

    # The X server on a display it picks (-displayfd: it writes the number).
    r, w = os.pipe()
    x = subprocess.Popen([xvfb, "-displayfd", str(w), "-screen", "0", "1600x1000x24", "-nolisten", "tcp"],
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
        print("xwindows: skipped (Xvfb did not start)")
        return 77
    env["DISPLAY"] = ":" + display.decode().strip()

    failed = []
    log = open(os.path.join(top, "blit.log"), "w")
    b = subprocess.Popen([blit, "a.txt", "b.txt", "c.txt"], cwd=top, env=env, stdout=log, stderr=subprocess.STDOUT)
    try:
        # Up once its socket answers.
        deadline = time.time() + 30
        while time.time() < deadline:
            if b.poll() is not None:
                break
            q = subprocess.run([blit, "--remote-query", "state"], cwd=top, env=env, capture_output=True, text=True, timeout=10)
            if q.returncode == 0:
                break
            time.sleep(0.3)

        def step(what, command):
            if b.poll() is not None:
                return
            subprocess.run([blit, "--remote-command", command], cwd=top, env=env, capture_output=True, timeout=15)
            time.sleep(1.0)  # (the move, and the frames after it)
            if b.poll() is not None:
                failed.append("%s: blit ended (%d)" % (what, b.returncode))

        if b.poll() is not None:
            failed.append("blit did not start (%d)" % b.returncode)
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
                pass
    finally:
        if b.poll() is None:
            b.kill()
            b.wait()
        x.kill()
        x.wait()
        log.close()
    if failed:
        for f in failed:
            print("FAIL: " + f)
        with open(os.path.join(top, "blit.log")) as f:
            print("blit's output:\n" + f.read()[-3000:])
        return 1
    shutil.rmtree(top, ignore_errors=True)
    print("xwindows: all passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

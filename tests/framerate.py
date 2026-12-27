"""Frames on displays of 60 and 120 Hz, as real windows of display servers of
the test's own: a Weston (headless, which refreshes at the rate given, each
frame waiting for its refresh) and an X server (Xvfb: 60 Hz, and no refresh
is waited for there, so blit alone keeps the rate). On each, blit's own
benchmarks: a scroll ("pace"), whose frames come at the display's rate, and
an idle window ("idle"), which draws none.

A machine busy with other tests delays frames through no fault of blit's, so
what is asked of the scroll here is the rate, and that few frames are
dropped (the best of three runs); on a machine with nothing else to do it is
none: --strict asks for that, and prints the figures (docs/development.md).

Weston 14 has no wp_fifo_v1, and Mesa's Vulkan then draws a frame
only once the one before it is shown: vkcube has 37 frames a second of 60
there, as blit has. So the idle window alone is looked at on one of those.

Skipped where a server is not installed or has no such option; 77 where
none ran.

    python3 tests/framerate.py build/blit [--strict] [--seconds N]
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile

import testhome
import waylandproxy
import xwindows


def bench(blit, home, env, name, seconds):
    """A benchmark's line of JSON, or None where blit cannot draw there."""
    r = subprocess.run([blit, "--bench", name, "--frames", str(seconds), "long.txt"], cwd=home, env=env, capture_output=True, text=True, timeout=90)
    for line in r.stdout.splitlines():
        if line.startswith("{"):
            return json.loads(line)
    if "no Vulkan device that can draw" in r.stderr:
        return None
    raise RuntimeError("--bench %s: exit %d\n%s\n%s" % (name, r.returncode, r.stdout[-1000:], r.stderr[-2000:]))


def undrawable(blit, home, env):
    """What failed, on a display where no Vulkan device can draw: a benchmark
    says so and ends, and does not wait for somebody to close a dialog."""
    try:
        if bench(blit, home, dict(env, BLIT_GPU_NONE="1"), "pace", 1) is None:
            return []
    except subprocess.TimeoutExpired:
        return ["no Vulkan device: the benchmark never ended"]
    except RuntimeError as e:
        return ["no Vulkan device: not said: %s" % e]
    return ["no Vulkan device: it drew all the same"]


def on_display(blit, home, env, what, hz, waits, paced, strict, seconds):
    """What failed (None: blit cannot draw there). waits: frames wait for the
    refresh there; paced: a program can have every refresh."""
    best = None
    for _ in range(1 if strict or not paced else 3):
        got = bench(blit, home, env, "pace", seconds)
        if got is None:
            return None
        rate = got["frames"] / got["seconds"]
        off = got["dropped"] / max(1, got["shown"]) + abs(rate - hz) / hz
        if best is None or off < best[0]:
            best = (off, rate, got)
        if off < 0.03:
            break
    _, rate, got = best
    idle = bench(blit, home, env, "idle", 2)
    print("framerate: %s: %.1f frames a second, the display %s (measured %.2f), %d of %d dropped; idle: %d frames, %.2f%% of a CPU" %
          (what, rate, got["display"], got["display_hz"], got["dropped"], got["shown"], idle["frames_drawn"], idle["cpu_percent"]))
    failed = []
    if idle["frames_drawn"]:
        failed.append("%s: an idle window drew %d frames" % (what, idle["frames_drawn"]))
    if not paced:
        print("framerate: %s: the rate not judged (no wp_fifo_v1 there: no Vulkan program has every refresh)" % what)
        return failed
    few = 0 if strict else 0.2
    if abs(rate - hz) > (hz * 0.005 + 4 / seconds if strict else hz * 0.2):  # (4: those begun ahead of their turn)
        failed.append("%s: %.1f frames a second, not about %d" % (what, rate, hz))
    if waits and not got["shown"]:
        failed.append("%s: no frame was heard of reaching the screen" % what)
    if got["dropped"] > got["shown"] * few:
        failed.append("%s: %d of %d frames dropped" % (what, got["dropped"], got["shown"]))
    return failed


def main():
    testhome.ensure(sys.argv)
    args = sys.argv[1:]
    strict = "--strict" in args
    seconds = int(args[args.index("--seconds") + 1]) if "--seconds" in args else 2
    blit = os.path.abspath(args[0])
    top = tempfile.mkdtemp(prefix="blit-framerate-")
    failed, ran = [], 0
    for hz, wayland in ((60, True), (120, True), (60, False)):
        what = "%s at %d Hz" % ("Wayland (Weston)" if wayland else "X11 (Xvfb)", hz)
        home = os.path.join(top, "%s%d" % ("w" if wayland else "x", hz))
        os.makedirs(home)
        env = xwindows.setup_env(home)
        with open(os.path.join(home, "long.txt"), "w") as f:
            f.writelines("%d: a line of a long file, scrolled past\n" % i for i in range(200000))
        server, why = xwindows.start_weston(env, 1, ["--refresh-rate=%d" % (hz * 1000)]) if wayland else xwindows.start_xvfb(env)
        if server is None:
            print("framerate: %s skipped (%s)" % (what, why))
            continue
        between, paced = None, True
        if wayland:
            run = env["XDG_RUNTIME_DIR"]
            weston = os.path.join(run, env["WAYLAND_DISPLAY"])
            paced = "wp_fifo_manager_v1" in waylandproxy.offered(weston)
            between = waylandproxy.Proxy(weston, os.path.join(run, "between"), ["wp_commit_timing_manager_v1"])
            env["WAYLAND_DISPLAY"] = "between"
        try:
            failed += [] if wayland else undrawable(blit, home, env)
            got = on_display(blit, home, env, what, hz, wayland, paced, strict, seconds)
        finally:
            if between:
                between.close()
            server.kill()
            server.wait()
        if got is None:
            print("framerate: %s skipped (no Vulkan device that can draw there)" % what)
            continue
        ran += 1
        failed += got
    for f in failed:
        print("FAIL: " + f)
    shutil.rmtree(top, ignore_errors=True)
    if failed:
        return 1
    if not ran:
        print("framerate: skipped (no display it could run on: above, why)")
        return 77
    print("framerate: all passed (%d displays)" % ran)
    return 0


if __name__ == "__main__":
    sys.exit(main())

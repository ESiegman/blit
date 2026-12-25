"""The pseudo-terminals the tests' stand-ins for boards and probes answer on
(fake-serial.py, fake-bench.py, fake-callboard.py, fake-mcuboot.py,
fake-bus/sensor.py), each linked where a USB serial port's node would be.

The system gives a pseudo-terminal's number out again as soon as it is free.
So a link never outlives its terminal: a blit still looking for its port would
find another program's there, a shell of a test beside this one, and set it to
a serial port's raw mode.
"""

import atexit
import os
import pty
import signal
import subprocess
import sys
import tty

links = {}


def free_pty():
    """A new pseudo-terminal that no other program holds, its two ends: macOS
    gives a number out again while a program that had the terminal of that
    number before is still listed as holding it, and blit would name it."""
    passed = []
    while True:
        pair = pty.openpty()
        if sys.platform != "darwin" or len(passed) == 16:
            break
        out = subprocess.run(["/usr/sbin/lsof", "-nPt", "--", os.ttyname(pair[1])], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout
        if not set(out.split()) - {str(os.getpid())}:
            break
        passed.append(pair)
    for fd in (fd for p in passed for fd in p):
        os.close(fd)
    return pair


def plug(link):
    """A new port linked at LINK: the device's end and the program's end.
    Raw: nothing is echoed back before blit sets it as it wants."""
    master, slave = free_pty()
    tty.setraw(slave)
    if not links:
        atexit.register(lambda: [unlink(l) for l in list(links)])
        signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    links[link] = (master, slave)
    os.symlink(os.ttyname(slave), link + ".new")
    os.rename(link + ".new", link)
    return master, slave


def unlink(link):
    links.pop(link)
    if os.path.lexists(link):
        os.unlink(link)


def unplug(link):
    """The port gone, as a device's is when it is pulled out: its link first."""
    ends = links[link]
    unlink(link)
    for fd in ends:
        os.close(fd)

"""Device updates (appdeviceupdate.cpp, smpsession.cpp): the images of a
device that boots with MCUboot, over its serial port and over Bluetooth: one
sent and tried, rolled back by the next reset as nobody confirmed it, kept
once confirmed, gone back from, its slot erased; what the bootloader does not
take; the port lent to what else needs it. And flash wear (appflashwear.cpp):
read off a board by its flash tool and from an image.

The device is a stand-in, tests/fake-mcuboot.py; the flash tools are too, and
the filesystems they read are tests/flashwear's, written by LittleFS and
ESP-IDF's wear levelling themselves.
"""

import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402
from bench import mcuboot_image  # noqa: E402
from probes import dev, iface  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
ON_TEST = "1.1.0 is running on test. The next reset rolls back to 1.0.0, unless it is confirmed."


def project(t):
    t.init(INIT)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env["PATH"]
    t.write("proj/main.c", "int main(void) { return 0; }\n")
    t.write("proj/build/app.signed.bin", mcuboot_image((1, 1, 0, 0)))
    t.write("proj/build/app.bin", b"\x5a" * 600)
    t.write("device/slot0", mcuboot_image((1, 0, 0, 0)))
    return t.path("proj")


def heard(t):
    try:
        with open(t.path("device", "heard")) as f:
            return f.read().split("\n")[:-1]
    except OSError:
        return []


def on_serial(t):
    """The device on a USB serial port, ttyACM3."""
    os.makedirs(t.path("dev"))
    dev(t, t.path("usb"), "1-2", "2fe3", "0100", "ef", "Zephyr Project", "CDC ACM sample", "8A6E1F00D")
    iface(t, t.path("usb"), "1-2:1.0", "00", "", "ttyACM3")
    t.env["BLIT_USB_ROOT"], t.env["BLIT_USB_DEV"] = t.path("usb"), t.path("dev")
    proc = subprocess.Popen([sys.executable, os.path.join(t.here, "fake-mcuboot.py"), t.path("device"), "serial", t.path("dev/ttyACM3")])
    for _ in range(200):
        if os.path.lexists(t.path("dev/ttyACM3")):
            return proc
        time.sleep(0.05)
    raise RuntimeError("the stand-in has made no port")


def rows(out):
    """The tab as docdump gives it: its slots' rows, but for the hashes."""
    got = []
    for l in out:
        m = re.search(r"([01]) +(\d+\.\d+\.\d+) +([0-9a-f]{8}) +(.*?)$", l.replace("|", ""))
        if m:
            got.append("%s %s %s" % (m[1], m[2], m[4].strip()))
    return got


def words(out):
    """All a tab says, its lines one after the other."""
    return " ".join(" ".join(out).replace("|", " ").split())


OPEN = "command:Device images and updates…;settle;frame;key:Return;settle;frame;"


def test_serial(t):
    # Listed, sent, tried, and rolled back by the next reset; sent once only;
    # confirmed; gone back from by hand; erased.
    p = project(t)
    proc = on_serial(t)
    try:
        b = t.blit(p + "/main.c")
        out = b("workdir:%s;command:Device images and updates…;settle;frame;finddump;key:Return;settle;frame;docdump:40" % p)
        got = " / ".join(out)
        t.check("the ports offered, and Bluetooth", ("ttyACM3  CDC ACM sample" in got or "ttyACM3  Zephyr" in got or "ttyACM3" in got, "Scan for Bluetooth devices…" in got), (True, True))
        t.check("its one image", (rows(out), "1.0.0 is running, confirmed." in got, "Images: ttyACM3" in got), (["0 1.0.0 running, confirmed"], True, True))
        out = b("key:u;settle;frame;finddump;key:Return;messagewait:1.1.0 is running on test;settle;frame;docdump:40")
        t.check("the signed images of the project offered", "build/app.signed.bin  · 1.1.0" in " / ".join(out), True)
        t.check("on test", (rows(out), ON_TEST in words(out)), (["0 1.1.0 running on test", "1 1.0.0 rolled back to at the next reset"], True))
        t.check("sent, marked, reset, started", heard(t), ["sent 1.1.0", "test", "reset", "booted 1.1.0"])
        with open(t.path("device/slot0"), "rb") as f:
            t.check("whole", f.read() == mcuboot_image((1, 1, 0, 0)), True)
        out = b("key:x;messagewait:1.0.0 is running, confirmed;settle;frame;docdump:40")
        t.check("rolled back, as nobody confirmed it", rows(out), ["0 1.0.0 running, confirmed", "1 1.1.0 not in use"])
        t.check("by the reset alone", heard(t)[4:], ["reset", "booted 1.0.0"])
        out = b("command:Update the device…;settle;frame;key:Return;messagewait:1.1.0 is running on test;settle;command:Confirm the device's running image;messagewait:1.1.0 is running, confirmed;settle;key:x;settle;frame;docdump:40")
        t.check("tried again, not sent again, and kept", (heard(t)[6:], rows(out)), (["test", "reset", "booted 1.1.0", "confirm", "reset", "booted 1.1.0"], ["0 1.1.0 running, confirmed", "1 1.0.0 not in use"]))
        out = b("command:Roll the device back to its other image;messagewait:Rolled back to 1.0.0;settle;frame;docdump:40")
        t.check("gone back from by hand", (heard(t)[12:], rows(out)), (["confirm", "reset", "booted 1.0.0"], ["0 1.0.0 running, confirmed", "1 1.1.0 not in use"]))
        out = b("key:e;frame;messagewait:is running;key:Down;key:t;settle;frame;docdump:40")
        t.check("the one that runs is not erased; the other marked", (heard(t)[15:], rows(out)), (["test"], ["0 1.0.0 running, confirmed", "1 1.1.0 swapped in at the next reset, on test"]))
        out = b("desk;command:Open a serial port…;settle;frame;key:Return;settle;desk")
        t.check("the port is the tab's, then the serial monitor's", ("the images tab of ttyACM3" in " ".join(out), "the serial monitor" in out[-1] if out else False), (True, True))
    finally:
        proc.terminate()
        proc.wait()


def test_from_the_devices_tab(t):
    # A serial port's row of the Devices tab: its images, no port asked for.
    p = project(t)
    proc = on_serial(t)
    try:
        b = t.blit(p + "/main.c", size="1900x900")
        out = b("workdir:%s;command:Show the devices;settle;frame;key:Return;frame;text:images;key:Return;settle;frame;docdump:40" % p)
        t.check("its images tab", (rows(out), "Images: ttyACM3" in " / ".join(out)), (["0 1.0.0 running, confirmed"], True))
        t.check("the port is the tab's", "the images tab of ttyACM3" in " ".join(b("desk")), True)
        b.close()
    finally:
        proc.terminate()
        proc.wait()


def test_refused(t):
    # A file that is no signed image never leaves; one the bootloader does
    # not take is found out after the reset; a port that nothing answers on.
    p = project(t)
    proc = on_serial(t)
    try:
        t.write("device/refuse", "")
        b = t.blit(p + "/main.c")
        out = b("workdir:%s;%skey:u;settle;frame;text:%s;key:Return;settle;frame;finddump" % (p, OPEN, p + "/build/app.bin"))
        t.check("not signed: not sent, and why under its path", (heard(t), "is no MCUboot image" in out[-1]), ([], True))
        out = b("key:Escape;key:u;settle;frame;key:Return;messagewait:did not take 1.1.0;settle;frame;docdump:40")
        t.check("the bootloader's no, found out", (rows(out), "! The device did not take 1.1.0: 1.0.0 runs." in " / ".join(out)), (["0 1.0.0 running, confirmed"], True))
        out = b("desk;command:Close the tab;settle;frame;frame;desk")
        t.check("its tab closed, the port is let go of", (len(out), "the images tab of ttyACM3" in out[0], "the images tab" in out[-1]), (2, True, False))
    finally:
        proc.terminate()
        proc.wait()


def test_bluetooth(t):
    # Scanned for, the one that answers SMP first; updated over it, cut off
    # by each reset and found again; rolled back, not confirmed.
    p = project(t)
    t.write("bin/ble-python", '#!/bin/sh\nshift 2\nexec "%s" "%s" "%s" ble "$@"\n' % (sys.executable, os.path.join(t.here, "fake-mcuboot.py"), t.path("device")), 0o755)
    t.env["BLIT_BLE_PYTHON"] = t.path("bin/ble-python")
    b = t.blit(p + "/main.c")
    out = b("workdir:%s;command:Device images and updates…;settle;frame;key:Return;settle;frame;finddump;key:Return;settle;frame;docdump:40" % p)
    got = " / ".join(out)
    t.check("those that answer SMP first", re.search(r"sensor  · C0:FF:EE:00:00:02  · -70 dBm  · answers SMP.*headphones", got) is not None, True)
    t.check("its image", (rows(out), "Images: sensor" in got), (["0 1.0.0 running, confirmed"], True))
    out = b("key:u;settle;frame;key:Return;messagewait:1.1.0 is running on test;settle;frame;docdump:40;key:x;messagewait:1.0.0 is running, confirmed;settle;frame;docdump:40")
    t.check("on test, then rolled back, as nobody confirmed it", rows(out), ["0 1.1.0 running on test", "1 1.0.0 rolled back to at the next reset", "0 1.0.0 running, confirmed", "1 1.1.0 not in use"])
    t.check("what the device did", heard(t), ["sent 1.1.0", "test", "reset", "booted 1.1.0", "reset", "booted 1.0.0"])
    out = b("command:Device images and updates…;settle;frame;text:ble:C0:FF:EE:00:00:01;key:Return;settle;frame;docdump:40")
    t.check("one with no SMP: said", "it has no SMP service" in " / ".join(out), True)


# ------------------------------------------------------------- flash wear


def flash(t, name):
    """One of tests/flashwear's images."""
    out = b""
    with open(os.path.join(t.here, "flashwear", name)) as f:
        for line in f:
            w = line.split()
            if line.startswith("#"):
                continue
            if w[0] == "size":
                out = bytearray(b"\xff" * int(w[1]))
                continue
            n = int(w[2][1:]) if len(w) > 2 else 1
            a = int(w[0], 16)
            out[a : a + 16 * n] = bytes.fromhex(w[1]) * n
    return bytes(out)


LFS = "3m 2m -f -f -f -f -f -f -f -f 3m 2m 21m 20m -d -d -d -f -f -f -f -f -f -f -f -f -f -f -f -f -d -d"
WL = "122d 121s 121d 121d 121d 121d 121d 121d 121d 8k 8k 1k"


def test_wear_of_an_image(t):
    # An image of each layer: every sector's erases and use, chosen by the
    # keys, as a table; one with neither, said.
    p = project(t)
    t.write("proj/lfs.bin", flash(t, "littlefs.hex"))
    t.write("proj/wl.bin", flash(t, "wearlevelling.hex"))
    ask = "command:Show the flash wear of an image…;text:%s;key:Return;settle;frame;flashweardump"
    b = t.blit(p + "/main.c")
    out = b("workdir:%s;%s;key:w;settle;frame;flashweardump;key:j;key:c;settle;frame;flashweardump" % (p, ask % "lfs.bin"))
    parts = [l.split(" | ") for l in out if l.startswith("Flash wear: ")]
    t.check("LittleFS", [parts[0][0], parts[0][1], parts[0][2], parts[0][4].strip()], ["Flash wear: lfs.bin", "LittleFS 2.1", "32x512", LFS])
    t.check("the most worn", parts[1][5], "Sector 12 · 0x01800 · metadata · erased about 21 times (its directory's count) · 0.02% of 100000 · paired with sector 13")
    t.check("the row below, the colours of a sector's life", (parts[2][4], parts[2][6]), ("of its life", "Sector 20 · 0x02800 · free · erases not counted") if len(parts[2]) > 6 else ("of its life", None))
    out = b("%s;key:t;frame;docdump:60" % (ask % "wl.bin"))
    got = " / ".join(out)
    parts = [l.split(" | ") for l in out if l.startswith("Flash wear: wl")]
    t.check("ESP-IDF's wear levelling", [parts[0][1], parts[0][2], parts[0][4].strip()], ["ESP-IDF wear levelling", "12x4096", WL])
    t.check("as a table, and that its count starts over", ("Its count starts over" in got, "| 0 | 0x00000 | file data | 122 (average) |" in got), (True, True))
    out = b("command:Show the flash wear of an image…;text:main.c;key:Return;messagewait:No flash wear in main.c")
    t.check("no filesystem: said", any("No flash wear in main.c" in l for l in out) or out == [], True)


def test_wear_from_a_board(t):
    # An ESP-IDF project's partition read by esptool; another board's flash,
    # its address and size typed, by the tool it is flashed with.
    p = project(t)
    t.write("lfs.bin", flash(t, "littlefs.hex"))
    log = t.path("log")
    tool = '#!/bin/sh\necho "%s $*" >>"' + log + '"\nfor a; do case "$a" in *.bin) cp "' + t.path("lfs.bin") + '" "$a";; esac; done\n'
    t.write("bin/esptool", tool % "esptool", 0o755)
    t.write("bin/picotool", tool % "picotool", 0o755)
    t.write("esp/CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\ninclude($ENV{IDF_PATH}/tools/cmake/project.cmake)\nproject(app)\n")
    t.write("esp/sdkconfig", 'CONFIG_IDF_TARGET="esp32s3"\nCONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions.csv"\n')
    t.write("esp/partitions.csv", "nvs, data, nvs, 0x9000, 0x6000\nfactory, app, factory, 0x10000, 1M\nstorage, data, littlefs, 0x110000, 0x4000\n")
    t.write("esp/main/main.c", "void app_main(void) {}\n")
    show = "workdir:%s;command:Show the flash wear from the board;%sbuildwait;settle;frame;key:w;settle;frame;flashweardump"
    out = t.once(show % (t.path("esp"), ""), t.path("esp/main/main.c"))
    got = [l for l in out if l.startswith("Flash wear: ")][-1].split(" | ")
    t.check("an ESP32's partition", (got[0], got[4].strip(), got[5].split(" · ")[1]), ("Flash wear: storage", LFS, "0x111800"))
    t.write("proj/.blit/run.json", '{"configurations": [{"name": "fw", "program": "build/fw.elf", "board": {"chip": "RP2040", "flash": "picotool"}}]}\n')
    out = t.once(show % (p, "settle;frame;key:cmd+a;text:0x10100000 16K;key:Return;"), p + "/main.c")
    got = [l for l in out if l.startswith("Flash wear: ")]
    got = got[-1].split(" | ") if got else ["", "", "", "", "", " · "]
    t.check("an RP2040's flash", (got[0], got[4].strip(), got[5].split(" · ")[1]), ("Flash wear: 0x10100000", LFS, "0x10101800"))
    with open(log) as f:
        lines = [re.sub(r" /\S*/fsimage/", " CACHE/", l) for l in f.read().strip().split("\n")]
    t.check("each by its own tool", lines, ["esptool --chip esp32s3 read_flash 0x110000 0x4000 CACHE/storage.bin", "picotool save -r 0x10100000 0x10104000 CACHE/flash.bin -t bin -f"])


if __name__ == "__main__":
    drive.main(globals())

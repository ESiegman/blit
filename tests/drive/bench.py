"""Board and bench tools beside the firmware (ESP32, STM32 and RP): an
ESP32's partition table and NVS (src/app/appesp.cpp), through a stand-in for
esptool that writes an NVS image built here in nvs_flash's layout; a CAN
bus through a DBC (src/app/appcan.cpp), stand-ins for candump and cansend.
"""

import json
import lzma
import os
import re
import struct
import sys
import time
import urllib.parse

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"


def setup(t):
    t.init(INIT)
    t.env["HOME"] = t.path("home")
    os.makedirs(t.path("home"), exist_ok=True)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env["PATH"]


def nvs_image():
    """Two pages: an active one with namespace "wifi", its "ssid" a string and
    "retries" a u8; the second empty."""
    page = bytearray(b"\xff" * 4096)
    struct.pack_into("<I", page, 0, 0xFFFFFFFE)
    bitmap = bytearray(b"\xff" * 32)

    def entry(i, ns, typ, span, key, data, payload=b""):
        e = 64 + i * 32
        page[e : e + 4] = bytes([ns, typ, span, 0xFF])
        page[e + 8 : e + 24] = key.encode().ljust(16, b"\0")
        page[e + 24 : e + 32] = data
        page[e + 32 : e + 32 + len(payload)] = payload
        for s in range(i, i + span):
            bitmap[s // 4] = (bitmap[s // 4] & ~(3 << ((s % 4) * 2))) | (2 << ((s % 4) * 2))

    entry(0, 0, 0x01, 1, "wifi", b"\x01" + b"\xff" * 7)
    entry(1, 1, 0x21, 2, "ssid", struct.pack("<HHI", 8, 0xFFFF, 0), b"lab-net\0")
    entry(3, 1, 0x01, 1, "retries", b"\x05" + b"\xff" * 7)
    page[32:64] = bitmap
    return bytes(page) + b"\xff" * 4096


def test_partitions_and_nvs(t):
    # The project's partitions.csv (sdkconfig names it) as a table, an
    # offset left out worked out, a partition past the 4 MB flash said;
    # then the nvs partition read off the board by esptool (a stand-in,
    # writing the image above) and shown key by key.
    setup(t)
    p = t.path("proj")
    t.write("proj/CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\ninclude($ENV{IDF_PATH}/tools/cmake/project.cmake)\nproject(app)\n")
    t.write("proj/sdkconfig", 'CONFIG_IDF_TARGET="esp32s3"\nCONFIG_ESPTOOLPY_FLASHSIZE="4MB"\nCONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME="parts.csv"\n')
    t.write("proj/parts.csv", "# Name, Type, SubType, Offset, Size\nnvs, data, nvs, 0x9000, 0x6000\nphy_init, data, phy, , 0x1000\nfactory, app, factory, , 1M\nstorage, data, spiffs, , 3M\n")
    t.write("proj/main/main.c", "void app_main(void) {}\n")
    with open(t.path("nvs.bin"), "wb") as f:
        f.write(nvs_image())
    t.write("bin/esptool", '#!/bin/sh\necho "esptool $*" >>"%s"\nfor last; do :; done\ncp "%s" "$last"\n' % (t.path("log"), t.path("nvs.bin")), 0o755)
    out = t.once("workdir:%s;frame;command:Show the partition table (ESP-IDF);frame;docdump:40" % p, p + "/main/main.c")
    got = " / ".join(l for l in out if "|" in l or "partitions" in l)
    t.check("the table, offsets worked out", "| phy_init | data | phy | 0xf000 | 0x10000 | 4 KB |" in got and "| factory | app | factory | 0x10000 | 0x110000 | 1 MB |" in got, True)
    t.check("a partition past the flash's end, said", "| storage | data | spiffs | 0x110000 | 0x410000 | 3 MB |  | runs past the end of the 4 MB flash |" in got, True)
    t.check("the count", "4 partitions, 4.03 MB of a 4 MB flash, 1 with a problem." in got, True)
    out = t.once("workdir:%s;frame;command:Read the NVS from the board (ESP-IDF);buildwait;settle;frame;docdump:40" % p, p + "/main/main.c")
    got = " / ".join(l for l in out if "|" in l or "keys" in l)
    t.check("the NVS's keys", "| wifi | ssid | str | lab-net |" in got and "| wifi | retries | u8 | 5 |" in got, True)
    with open(t.path("log")) as f:
        log = f.read()
    t.check("esptool told to read the nvs partition", re.sub(r" /\S*/nvs/nvs.bin", " CACHE/nvs.bin", log.strip()), "esptool --chip esp32s3 read_flash 0x9000 0x6000 CACHE/nvs.bin")


def esp_image(data):
    """An ESP32-S3's program: a segment of flash data, one of code."""
    out = struct.pack("<BBBBI", 0xE9, 2, 2, 0x4F, 0x40374000) + struct.pack("<B3sHBHH4sB", 0xEE, b"\0" * 3, 9, 0, 0, 0xFFFF, b"\0" * 4, 0)
    check = 0xEF
    for at, b in ((0x3C000020, data), (0x40374000, b"\x36\x41\x00\x1d" * 8)):
        out += struct.pack("<II", at, len(b)) + b
        for x in b:
            check ^= x
    return out.ljust((len(out) // 16) * 16 + 15, b"\0") + bytes([check])


def test_esp32_read_back(t):
    # The program an ESP32's flash holds, read back with esptool (a
    # stand-in) from where the build flashes it and compared with its .bin:
    # OpenOCD, which reads other boards', has no such address to read while
    # the program runs. The same; a byte changed; none there; and esptool's
    # error, not the last of its lines.
    setup(t)
    p = t.path("proj")
    data = bytes(range(64))
    for name, b in (("app.elf", b"not read"), ("app.bin", esp_image(data)), ("bootloader/bootloader.bin", esp_image(b"boot")), ("partition_table/partition-table.bin", b"\xaaP")):
        os.makedirs(os.path.dirname(p + "/build/" + name), exist_ok=True)
        with open(p + "/build/" + name, "wb") as f:
            f.write(b)
    t.write("proj/build/flasher_args.json", json.dumps({"write_flash_args": [], "flash_files": {"0x0": "bootloader/bootloader.bin", "0x10000": "app.bin", "0x8000": "partition_table/partition-table.bin"},
                                                        "extra_esptool_args": {"chip": "esp32s3"}}))
    t.write("proj/.blit/run.json", json.dumps({"configurations": [{"name": "app", "program": "build/app.elf", "board": {
        "probe": {"kind": "esp-usb-jtag", "serial": "F4:12:FA:00:00:01", "usb": "303a:1001"}, "serial": {"port": "/dev/ttyACM3"}}}]}))
    t.write("bin/esptool", '#!/bin/sh\necho "esptool $*" >>"%s"\n[ -s "%s" ] || { echo "A fatal error occurred: Could not open /dev/ttyACM3"; exit 2; }\nfor last; do :; done\ncp "%s" "$last"\n'
            % (t.path("log"), t.path("flash"), t.path("flash")), 0o755)

    def read(flash):
        with open(t.path("flash"), "wb") as f:
            f.write(flash)
        return " / ".join(t.once("workdir:%s;frame;buildsettle;command:Read the flash back and compare;settle;toastdump;bindump" % p))

    got = read(esp_image(data))
    t.check("the same", "app.bin \u21c4 the flash: the same" in got, True)
    with open(t.path("log")) as f:
        t.check("esptool's line", re.sub(r" /\S*/readback/\d+-", " CACHE/N-", f.read().strip()), "esptool --chip esp32s3 -p /dev/ttyACM3 read_flash 0x10000 %d CACHE/N-app.bin" % len(esp_image(data)))
    got = read(esp_image(data[:9] + b"!" + data[10:]))
    t.check("a byte changed: where", "1 difference" in got and "0x3c000029" in got, True)
    got = read(b"\xff" * len(esp_image(data)))
    t.check("an erased flash", "The flash has no program at 0x10000" in got, True)
    got = read(b"")
    t.check("esptool's error", "esptool could not read the flash back: A fatal error occurred: Could not open /dev/ttyACM3" in got, True)


def test_nvs_elsewhere(t):
    # A partition whose name is a path: read into blit's own folder all the
    # same. A project on another machine: esptool writes there, the file is
    # fetched, and none is left there.
    setup(t)
    os.makedirs(t.path("cache"))
    t.env["BLIT_CACHE_DIR"] = t.path("cache/a")
    p = t.path("there/proj")
    for f in (".profile", ".zprofile", ".bash_profile"):
        t.write("there/" + f, 'PATH="%s:$PATH"\n' % t.path("bin"))
        t.write("home/" + f, 'PATH="%s:$PATH"\n' % t.path("bin"))
    t.write("there/proj/sdkconfig", 'CONFIG_IDF_TARGET="esp32s3"\nCONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME="parts.csv"\n')
    t.write("there/proj/parts.csv", "../../mine, data, nvs, 0x9000, 0x6000\nfactory, app, factory, 0x10000, 1M\n")
    t.write("cache/mine.bin", "mine")
    with open(t.path("nvs.bin"), "wb") as f:
        f.write(nvs_image())
    t.write("bin/esptool", '#!/bin/sh\necho "esptool $*" >>"%s"\nfor last; do :; done\ncp "%s" "$last"\n' % (t.path("log"), t.path("nvs.bin")), 0o755)
    read = "command:Read the NVS from the board (ESP-IDF);buildwait;settle;frame;docdump:40"
    got = " / ".join(t.once("workdir:%s;frame;%s" % (p, read)))
    t.check("its keys", "| wifi | ssid | str | lab-net |" in got, True)
    with open(t.path("cache/mine.bin")) as f:
        t.check("another file as it was", f.read(), "mine")
    os.remove(t.path("log"))
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")})
    got = " / ".join(t.once("remotewait;frame;%s" % read, "ssh://box" + p, env={"BLIT_CACHE_DIR": t.path("cache/b")}))
    t.check("another machine's: its keys", "| wifi | ssid | str | lab-net |" in got, True)
    with open(t.path("log")) as f:
        t.check("esptool given a path there", re.sub(r"/\d+-", "/N-", f.read().strip().split()[-1]), p + "/.blit/nvs/N-_._.._mine.bin")
    t.check("none left there", os.listdir(p + "/.blit/nvs"), [])


DBC = """VERSION ""

BU_: ECU DASH

BO_ 291 Engine: 8 ECU
 SG_ Speed : 0|16@1+ (0.25,0) [0|16383.75] "rpm" DASH
 SG_ Coolant : 16|8@1- (1,-40) [-168|87] "degC" DASH
 SG_ Gear : 48|4@1+ (1,0) [0|15] "" DASH

VAL_ 291 Gear 0 "Park" 3 "Drive" ;
"""



def test_can_bus(t):
    # A log candump -L wrote, read through the project's DBC: a row for each
    # id, its signals decoded, a wave of them; then the bus watched (a
    # stand-in for candump writing those frames), and a frame sent with
    # cansend (a stand-in) from the tab.
    setup(t)
    p = t.path("proj")
    t.write("proj/car.dbc", DBC)
    t.write("proj/drive.log", "(100.000000) can0 123#7017F60000000300\n(100.010000) can0 123#A00FF60000000000\n(100.015000) can0 7FF#01\nnot a frame\n")
    t.write("proj/main.c", "int main(void) { return 0; }\n")
    log = t.path("log")
    t.write("bin/candump", '#!/bin/sh\necho "candump $*" >>"%s"\ncat "%s"\n' % (log, t.path("proj/drive.log")), 0o755)
    t.write("bin/cansend", '#!/bin/sh\necho "cansend $*" >>"%s"\n' % log, 0o755)
    out = t.once("workdir:%s;command:Open a CAN log…;text:drive.log;key:Return;settle;frame;docdump:20;tabsdump" % p, p + "/main.c")
    got = " / ".join(out)
    t.check("the header", "CAN: drive.log  · car.dbc  · 3 frames, 2 ids, 1 lines not frames" in got, True)
    t.check("Engine's row: its count, period, last data", "123  Engine  ×     2  10 ms  [8] A0 0F F6 00 00 00 00 00" in got, True)
    t.check("its signals, the last frame's", re.search(r"Speed = 1000 rpm / +Coolant = -50 degC / +Gear = Park", got) is not None, True)
    t.check("an id the DBC has not", "7FF  ?  ×     1    [1] 01" in got, True)
    t.check("a wave tab beside it", re.search(r"can-\d+-\d+\.vcd", got) is not None, True)
    # The same frames as a sequence diagram, in a diagram tab drawn by blit.
    out = t.once("workdir:%s;command:Show the CAN bus as a sequence diagram;settle;frame;tabsdump;command:Open a CAN log…;text:drive.log;key:Return;settle;command:Show the CAN bus as a sequence diagram;settle;frame;diagramwait;diagramtab" % p, p + "/main.c")
    got = " / ".join(out)
    t.check("no frames yet: said", "No CAN frames yet" in got, True)
    t.check("the diagram tab's diagram", "tab CAN bus: sequence" in got and "| sequenceDiagram" in got and "participant p0 as ECU" in got and "Engine Speed=1500 rpm" in got, True)
    t.check("painted", "diagram painted" in got and "why " not in got, True)
    out = t.once("workdir:%s;command:Watch the CAN bus…;key:Return;settle;frame;docdump:20;key:s;text:123#7F;key:Return;settle" % p, p + "/main.c")
    got = " / ".join(out)
    t.check("watched: the frames candump wrote", "CAN: can0  · car.dbc  · 3 frames, 2 ids" in got and "    Speed = 1000 rpm" in got, True)
    with open(log) as f:
        t.check("candump and cansend told", f.read().strip().split("\n"), ["candump -L can0", "cansend can0 123#7F"])


def test_can_watch_and_logs(t):
    # A log is read and counted beside the main thread, and what is on show
    # stays until it is; none is asked for while the bus is watched. The
    # watch's tab closed: more frames do not bring it back, asking to watch
    # again does.
    setup(t)
    p = t.path("proj")
    t.write("proj/car.dbc", DBC)
    t.write("proj/main.c", "int main(void) { return 0; }\n")
    t.write("proj/drive.log", "".join("(%.3f) can0 123#%04XF60000000300\n" % (i / 1000, i) for i in range(20000)))
    t.write("bin/candump", """#!/bin/sh
echo "(1.0) can0 123#7017F60000000300"
while [ ! -e "%s" ]; do sleep 0.05; done
echo "(2.0) can0 7FF#01"
exec sleep 600
""" % t.path("more"), 0o755)
    b = t.blit(p + "/main.c", cwd=p)
    try:
        out = " / ".join(b("workdir:%s;command:Open a CAN log…;text:drive.log;key:Return;settle;frame;docdump:3" % p))
        t.check("the log said to be read, then its frames", ("Reading the frames of drive.log" in out, "CAN: drive.log  · car.dbc  · 20000 frames, 1 id" in out), (True, True))
        out = " / ".join(b("command:Watch the CAN bus…;key:Return;settle;frame;docdump:4;command:Open a CAN log…;finddump;frame"))
        t.check("the bus watched, in its place", "CAN: can0 (watching)  · car.dbc  · 1 frame, 1 id" in out, True)
        t.check("a log then: refused before it is asked for", ("Stop watching the bus first" in out, "CAN log" in out), (True, False))
        b("command:Close the tab;frame")
        t.write("more", "")
        time.sleep(0.4)  # (deliberate: long enough for the second frame to come)
        out = b("settle;frame;tabsdump")
        t.check("closed: another frame does not open it again", [l for l in out if "CAN bus" in l], [])
        out = " / ".join(b("command:Watch the CAN bus…;settle;frame;docdump:4"))
        t.check("asked to watch again: on show, both frames counted", ("Already watching can0" in out, "CAN: can0 (watching)  · car.dbc  · 2 frames, 2 ids" in out), (True, True))
    finally:
        b.close()


def test_can_on_another_machine(t):
    # A project on another machine: its DBC looked for, and read, on a worker.
    setup(t)
    t.write("proj/net/car.dbc", DBC)
    log = t.write("proj/drive.log", "(100.000000) can0 123#7017F60000000300\n")
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("home")})
    r = "ssh://box" + t.path("proj")
    out = t.once("workdir:%s;frame;remotewait;frame;command:Open a CAN log…;text:drive.log;findwait;key:Return;frame;cppwait;settle;frame;docdump:20" % r, t.write("x.txt", "x\n"))
    got = " / ".join(out)
    t.check("its frames through the database found there", "car.dbc  · 1 frame, 1 id" in got and "    Speed = " in got, True)


KCD = """<NetworkDefinition xmlns="http://kayak.2codeornot2code.org/1.0">
<Node id="1" name="ECU"/>
<Bus name="Motor"><Message id="0x123" name="Engine"><Producer><NodeRef id="1"/></Producer>
 <Signal name="Speed" offset="0" length="16"><Value slope="0.25" unit="rpm"/></Signal></Message></Bus>
<Bus name="Truck"><Message id="0x18FECAFE" name="DM1" format="extended">
 <Signal name="StopLamp" offset="4" length="2"/><Signal name="SPN1" offset="16" length="16"/><Signal name="SPN3" offset="80" length="16"/></Message></Bus>
</NetworkDefinition>
"""


def test_can_kcd_and_j1939(t):
    # A log read through one bus of a KCD file: a J1939 message of three
    # trouble codes, 14 bytes in two frames, joined and decoded, each id's
    # group said; then as plain extended ids.
    setup(t)
    p = t.path("proj")
    t.write("proj/net.kcd", KCD)
    t.write("proj/main.c", "int main(void) { return 0; }\n")
    t.write("proj/truck.log", "(1.00) can0 18ECFF00#200E0002FFCAFE00\n(1.05) can0 18EBFF00#0110FF6E00030164\n(1.10) can0 0CF00400#F1FFFF0019FFFFFF\n(1.10) can0 18EBFF00#020004019D000F01\n")
    out = t.once("workdir:%s;command:Open a CAN log…;text:truck.log;key:Return;settle;finddump;text:Truck;key:Return;settle;frame;docdump:40;key:j;settle;frame;docdump:40" % p, p + "/main.c")
    got = " / ".join(out)
    t.check("the file's buses to choose from", "Motor: 1 message" in got and "Truck: 1 message" in got, True)
    t.check("the header", "CAN: truck.log  · net.kcd: Truck  · J1939  · 4 frames, 4 ids" in got, True)
    t.check("the message joined", re.search(r"18FECA00  DM1  ×     1    \[14\] 10 FF 6E 00 03 01 64 00 04 01 9D 00 0F 01 / +PGN 65226, from 00 to all, priority 6, in 2 frames / +StopLamp = 1 / +SPN1 = 110 / +SPN3 = 157", got) is not None, True)
    t.check("the protocol's own frames named", "18ECFF00  Transport control" in got and "18EBFF00  Transport data" in got, True)
    t.check("a group no database has", re.search(r"0CF00400  \?  .*? / +PGN 61444, from 00 to all, priority 3", got) is not None, True)
    t.check("j: ids as they are", "4 ids" in got.rsplit("CAN: truck.log", 1)[1] and "PGN" not in got.rsplit("CAN: truck.log", 1)[1], True)


def test_can_bits(t):
    # The bits that change, beside the signals: a counter in byte 6 no signal
    # has is found; forgotten, nothing is said to change.
    setup(t)
    p = t.path("proj")
    t.write("proj/car.dbc", DBC)
    t.write("proj/main.c", "int main(void) { return 0; }\n")
    t.write("proj/drive.log", "".join("(%.2f) can0 123#%04XF60000000%X%02X\n" % (i / 100, i, 3, i % 16 << 4) for i in range(33)))
    out = t.once("workdir:%s;command:Open a CAN log…;text:drive.log;key:Return;settle;frame;docdump:40;key:b;frame;docdump:40;key:c;frame;docdump:40" % p, p + "/main.c")
    shown = "\n".join(out).split("CAN: drive.log")
    t.check("not shown until asked", " 11110110 " in shown[1], False)
    t.check("a row of bits, the highest of each byte first", "    0   00000000 00100000 11110110 00000000 00000000 00000000 00000011 00000000" in shown[2], True)
    t.check("those in no signal", "changes, in no signal: 60|4 (32 changes)" in shown[2], True)
    t.check("forgotten", (" 11110110 " in shown[3], "changes, in no signal" in shown[3]), (True, False))


def test_can_replay(t):
    # A log sent through python-can (a stand-in that notes what it is sent):
    # a frame at a time, then on at its speed; onto a bus that cannot be
    # opened; from a script while hardware is not armed.
    setup(t)
    p, heard = t.path("proj"), t.path("heard")
    t.write("proj/car.dbc", DBC)
    t.write("proj/main.c", "int main(void) { return 0; }\n")
    t.write("proj/drive.log", "(100.00) can0 123#7017F60000000300\n(100.02) can1 7FF#01\n(100.04) can0 123#A00FF60000000000\n(100.06) can0 123#A00FF60000000300\n")
    t.write("heard", "")
    t.env["PYTHONPATH"] = os.path.join(t.here, "fake-can")
    t.env["PYTHONDONTWRITEBYTECODE"] = "1"
    t.env["FAKE_CAN_LOG"] = heard

    def sent():
        with open(heard) as f:
            return [l.split(" ", 1)[1] for l in f.read().split("\n") if l]

    def ask(bus, speed, log_bus="can0:"):
        return "command:Replay a CAN log…;text:drive.log;key:Return;settle;finddump;text:%s;key:Return;key:cmd+a;text:%s;key:Return;finddump;text:%s;key:Return;" % (log_bus, bus, speed)

    out = t.once("workdir:%s;" % p + ask("pcan:PCAN_USBBUS1", "One frame") + "settle;frame;docdump:40;key:n;filewait:%s|7017;settle;frame;docdump:40;key:p;filewait:%s|A00FF60000000300;settle;frame;docdump:40" % (heard, heard), p + "/main.c")
    got = " / ".join(out)
    t.check("which of the log's buses", "All of them: 4 frames" in got and "can0: 3 frames" in got and "can1: 1 frame" in got, True)
    t.check("the speeds, with the bus they go onto", "At its own speed onto pcan:PCAN_USBBUS1" in got and "One frame at a time onto pcan:PCAN_USBBUS1" in got, True)
    t.check("paused before the first", "CAN replay: drive.log onto pcan:PCAN_USBBUS1  · paused" in got and "0 of 3 frames, 0.000 of 0.060 s" in got, True)
    t.check("a step", "1 of 3 frames" in got, True)
    t.check("the next one, decoded", re.search(r">     0.040000  123       \[8\] A0 0F F6 00 00 00 00 00  Engine Speed=1000 rpm, Coolant=-50 degC, Gear=Park", got) is not None, True)
    t.check("to its end", " · done" in got and "3 of 3 frames, 0.060 of 0.060 s  · late by " in got, True)
    t.check("what the adapter was given, in order", sent(), ["pcan PCAN_USBBUS1 123#" + d for d in ("7017F60000000300", "A00FF60000000000", "A00FF60000000300")])
    # Its tab closed an hour before the next frame: stopped, not left going.
    t.write("heard", "")
    t.write("proj/drive.log", "(0) can0 123#01\n(3600) can0 123#02\n")
    got = " / ".join(t.once("workdir:%s;command:Replay a CAN log…;text:drive.log;key:Return;settle:500;key:cmd+a;text:pcan:x;key:Return;text:At its own;key:Return;filewait:%s|123;command:Close the tab;messagewait:Stopped the replay after 1 frame" % (p, heard), p + "/main.c"))
    t.check("closed: stopped", "Stopped the replay after 1 frame onto pcan:x" in got, True)
    t.write("proj/drive.log", "(0) can0 123#01\n(1) can1 123#02\n")
    t.write("heard", "")
    got = " / ".join(t.once("workdir:%s;" % p + ask("slcan:broken", "At its own", "All") + "settle;frame;docdump:40", p + "/main.c"))
    t.check("a bus that does not open: said", "CAN replay: drive.log onto slcan:broken  · failed: no such adapter" in got, True)
    got = " / ".join(t.once('workdir:%s;lua:blit.run("Replay a CAN log…");settle;messagewait:hardware is not armed for scripts' % p, p + "/main.c"))
    t.check("a script's, not armed: refused", "A script tried to replay a CAN log onto a bus: hardware is not armed for scripts" in got, True)
    t.check("and nothing sent", sent(), [])


def mcuboot_image(version=(1, 2, 3, 0)):
    """An image as imgtool lays one out: a 0x200-byte header, a body, its
    SHA-256 and an ECDSA signature (not a real one) in its TLVs."""
    import hashlib
    body = b"\x5a" * 1000
    head = struct.pack("<IIHHII4BI I".replace(" ", ""), 0x96F3B83D, 0, 0x200, 0, len(body), 0, version[0], version[1], version[2] & 0xFF, version[2] >> 8, version[3], 0)
    b = head.ljust(0x200, b"\0") + body
    tlvs = struct.pack("<HH", 0x10, 32) + hashlib.sha256(b).digest() + struct.pack("<HH", 0x22, 70) + b"\x22" * 70
    return b + struct.pack("<HH", 0x6907, 4 + len(tlvs)) + tlvs


def test_mcuboot(t):
    # Signing: imgtool's command line guessed (the project's key, the .bin
    # beside the ELF), run (a stand-in writing an image), the image shown;
    # then the slots read off an ESP32 by esptool (a stand-in): a test
    # upgrade waiting in the secondary slot.
    setup(t)
    p = t.path("proj")
    t.write("proj/CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\ninclude($ENV{IDF_PATH}/tools/cmake/project.cmake)\nproject(app)\n")
    t.write("proj/sdkconfig", 'CONFIG_IDF_TARGET="esp32s3"\n')
    t.write("proj/main/main.c", "void app_main(void) {}\n")
    t.write("proj/build/.keep", "")
    # (The slot's size and the header's, from the build: a Zephyr one's devicetree and .config.)
    t.write("proj/build/zephyr/zephyr.dts", "/ {\n\tslot0_partition: partition@10000 {\n\t\tlabel = \"image-0\";\n\t\treg = < 0x10000 0x60000 >;\n\t};\n};\n")
    t.write("proj/build/zephyr/.config", "CONFIG_ROM_START_OFFSET=0x200\n")
    t.write("proj/keys/root-ec-p256.pem", "-----BEGIN EC PRIVATE KEY-----\n-----END EC PRIVATE KEY-----\n")
    with open(t.path("signed.bin"), "wb") as f:
        f.write(mcuboot_image())
    log = t.path("log")
    t.write("bin/imgtool", '#!/bin/sh\necho "imgtool $*" >>"%s"\n[ "$1" = sign ] || exit 0\nfor last; do :; done\ncp "%s" "$last"\n' % (log, t.path("signed.bin")), 0o755)
    out = t.once("workdir:%s;command:Sign the image (MCUboot)…;key:Return;buildwait;settle;frame;docdump:20" % p, p + "/main/main.c")
    got = " / ".join(out)
    t.check("the signed image shown", "Version 1.2.3, 1000 bytes after a 512-byte header. Flags: none." in got and "Its SHA-256 matches its bytes. It is signed" in got, True)
    t.check("its TLVs", "| SHA-256 | 32 |" in got and "| ECDSA signature | 70 |" in got, True)
    with open(log) as f:
        lines = f.read().strip().split("\n")
    t.check("imgtool sign, guessed", re.sub(r" \S+/proj/", " PROJ/", lines[0]),
            "imgtool sign --key keys/root-ec-p256.pem --header-size 0x200 --pad-header --align 4 --version 1.0.0 --slot-size 0x60000 build/app.bin build/app.signed.bin")
    t.check("then verified with the key", re.sub(r"\S+/proj/", "PROJ/", lines[1]) if len(lines) > 1 else "", "imgtool verify -k PROJ/keys/root-ec-p256.pem PROJ/build/app.signed.bin")
    # Names sh would split or run: quoted in the line, so that it signs that image, and the signed one is shown.
    q = t.path("odd")
    t.write("odd/main.c", "int main(void) { return 0; }\n")
    t.write("odd/keys/my key.pem", "-----BEGIN EC PRIVATE KEY-----\n-----END EC PRIVATE KEY-----\n")
    t.write("odd/build/a $(touch ran) b.bin", "x")
    t.write("odd/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "build/a $(touch ran) b.elf", "board": { "chip": "stm32f411ceux" } } ] }\n')
    t.write("odd/build/zephyr/zephyr.dts", "/ {\n\tslot0_partition: partition@10000 {\n\t\tlabel = \"image-0\";\n\t\treg = < 0x10000 0x60000 >;\n\t};\n};\n")
    os.remove(log)
    out = t.once("workdir:%s;frame;buildsettle;command:Sign the image (MCUboot)…;key:Return;buildwait;settle;frame;docdump:20" % q, q + "/main.c")
    with open(log) as f:
        lines = f.read().strip().split("\n")
    t.check("names with spaces and $( ): signed as they are", re.sub(r"--header-size.*0x60000", "...", lines[0]), "imgtool sign --key keys/my key.pem ... build/a $(touch ran) b.bin build/a $(touch ran) b.signed.bin")
    t.check("nothing in a name run", os.path.exists(q + "/ran"), False)
    t.check("and the signed image shown", "Version 1.2.3, 1000 bytes after a 512-byte header." in " / ".join(out), True)
    # The slots: a header in each, the secondary's trailer with the magic and image_ok unset.
    magic = bytes([0x77, 0xC2, 0x95, 0xF3, 0x60, 0xD2, 0xEF, 0x7F, 0x35, 0x52, 0x50, 0x0F, 0x2C, 0xB6, 0x79, 0x80])
    pieces = {"0x10000": mcuboot_image()[:32], "0x6ff60": b"\xff" * 160, "0x70000": mcuboot_image((1, 3, 0, 0))[:32], "0xcff60": b"\xff" * 144 + magic}
    for addr, data in pieces.items():
        with open(t.path("flash-" + addr), "wb") as f:
            f.write(data)
    t.write("bin/esptool", '#!/bin/sh\necho "esptool $*" >>"%s"\nfor a; do case "$prev" in read_flash) addr=$a;; esac; prev=$a; done\nfor last; do :; done\ncp "%s/flash-$addr" "$last"\n' % (log, t.path("")), 0o755)
    out = t.once("workdir:%s;command:Read the MCUboot slots from the board…;key:cmd+a;text:0x10000 0x70000 0x60000;key:Return;buildwait;settle;frame;docdump:20" % p, p + "/main/main.c")
    got = " / ".join(out)
    t.check("what MCUboot does next", "At the next reset MCUboot swaps the secondary slot's image in, to test it" in got, True)
    t.check("the slots", "| primary | 0x10000 | 1.2.3 | 1000 | none | erased | unset | unset |" in got and "| secondary | 0x70000 | 1.3.0 | 1000 | none | good magic | unset | unset |" in got, True)


def fake_instrument():
    """A bench supply on a socket here: *IDN?, VOLT and VOLT?, MEAS:VOLT?
    (the set voltage plus a step each time), what it heard kept."""
    import socket
    import threading
    srv = socket.socket()
    srv.bind(("127.0.0.1", 0))
    srv.listen(4)
    state = {"volt": 0.0, "n": 0, "heard": [], "silent": False, "asked": 0, "ended": 0}

    def serve(c):
        buf = b""
        while True:
            try:
                d = c.recv(256)
            except OSError:
                d = b""
            if not d:
                state["ended"] = time.monotonic()
                return
            buf += d
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                l = line.decode().strip()
                state["heard"].append(l)
                state["asked"] = time.monotonic()
                a = None
                if state["silent"]:
                    pass
                elif l == "*IDN?":
                    a = "BLIT,FAKE-PSU,0001,1.0"
                elif l.startswith("VOLT "):
                    state["volt"] = float(l.split()[1])
                elif l == "VOLT?":
                    a = "%.3f" % state["volt"]
                elif l == "BYE":  # (it is switched off)
                    c.close()
                    return
                elif l == "MEAS:VOLT?":
                    state["n"] += 1
                    if state["n"] >= state.get("dies_at", 1 << 30):
                        c.close()
                        return
                    a = "%+.4E" % (state["volt"] + state["n"] * 0.001)
                if a is not None:
                    c.sendall((a + "\r\n").encode())

    def accept():
        while True:
            try:
                c, _ = srv.accept()
            except OSError:
                return
            threading.Thread(target=serve, args=(c,), daemon=True).start()

    threading.Thread(target=accept, daemon=True).start()
    return srv.getsockname()[1], state


def test_scpi_instrument(t):
    # A bench supply on a socket here: its *IDN? asked on connecting, a
    # command and a query typed in its tab, a reading logged into a wave,
    # and a script's lines sent from the editor.
    setup(t)
    port, state = fake_instrument()
    p = t.path("proj")
    t.write("proj/setup.scpi", "# the supply's setup\nVOLT 5.0   # five volts\nVOLT?\n")
    connect = "workdir:%s;command:Connect to an instrument (SCPI)…;text:127.0.0.1:%d;key:Return;settle;" % (p, port)
    out = t.once(connect + "key:i;text:VOLT 3.3;key:Return;key:i;text:VOLT?;key:Return;settle;frame;docdump:20", p + "/setup.scpi")
    got = " / ".join(out)
    t.check("the transcript: *IDN? answered, a command, a query answered", re.search(r"Connected / +> \*IDN\? / +BLIT,FAKE-PSU,0001,1.0 / +> VOLT 3.3 / +> VOLT\? / [> |]*3.300", got) is not None, True)
    out = t.once(connect + "key:l;key:cmd+a;text:MEAS:VOLT? every 0.05;key:Return;scpiwait:5;key:x;settle;frame;docdump:20;tabsdump", p + "/setup.scpi")
    got = " / ".join(out)
    m = re.search(r"Stopped logging MEAS:VOLT\? \((\d+) readings\)", got)
    t.check("readings logged, then stopped", m is not None and int(m.group(1)) >= 5, True)
    t.check("a wave of them", re.search(r"scpi-\d+-\d+\.vcd", got) is not None, True)
    csv = t.path("readings.csv")
    out = t.once(connect + "key:l;key:cmd+a;text:MEAS:VOLT? every 0.05;key:Return;scpiwait:3;key:x;key:s;frame;key:cmd+a;text:%s;key:Return;settle;frame;docdump:20" % csv, p + "/setup.scpi")
    rows = [l.split(",") for l in open(csv).read().splitlines()] if os.path.exists(csv) else []
    t.check("saved as CSV: the seconds from the log's start, and each reading", (rows[:1], len(rows) >= 4, all(0 <= float(a) < 60 and float(b) > 0 for a, b in rows[1:])), ([["seconds", "MEAS_VOLT"]], True, True))
    t.check("its key said", any("s saves the log as CSV" in l for l in out), True)
    out = t.once(connect + "desk;command:Close the tab;desk;wait:300;settle;desk", p + "/setup.scpi")
    t.check("its tab closed, nobody has the instrument", [out[0], out[-1]], ["whole: the instrument's tab", "nothing held"])
    # Closed while the instrument owes an answer: blit goes on at once, and the
    # connection ends then, not when the answer is given up (3 s).
    state["silent"] = True
    t.once("workdir:%s;command:Connect to an instrument (SCPI)…;text:127.0.0.1:%d;key:Return;wait:300;command:Close the tab;wait:2500;frame" % (p, port), p + "/setup.scpi")
    asked, ended = state["asked"], state["ended"]
    t.check("closed while an answer is due: the connection ended soon after", 0 < ended - asked < 2.5, True)
    state["silent"] = False
    # Switched off while it is logged: said once, the log stopped, and the tab
    # says to connect again rather than taking commands.
    state["n"], state["dies_at"] = 0, 4
    out = t.once(connect + "key:l;key:cmd+a;text:MEAS:VOLT? every 0.05;key:Return;scpiwait:3;wait:600;settle;frame;docdump:30;key:i;text:VOLT?;key:Return;settle;frame;docdump:30", p + "/setup.scpi")
    got = " / ".join(out)
    t.check("gone while it is logged: said once a run", got.split("VOLT?;")[0].count("MEAS:VOLT?: the instrument closed the connection"), 4)  # (it was opened again once; in both dumps)
    t.check("the log stopped, the link over", re.search(r"The link has ended: connect to the instrument again / [> |]*Stopped logging MEAS:VOLT\? \(3 readings\)", got) is not None, True)
    t.check("nothing more is sent on it", any("The instrument's link has ended: connect to it again" in l for l in out), True)
    del state["dies_at"]
    state["heard"].clear()
    out = t.once(connect + "open:%s/setup.scpi;frame;command:Send the lines to the instrument;command:Send the lines to the instrument;command:Send the lines to the instrument;settle" % p, p + "/setup.scpi")
    t.check("a script's lines sent, its comments left out", state["heard"], ["*IDN?", "VOLT 5.0", "VOLT?"])


def test_usb_descriptors(t):
    # A board plugged in (a folder laid out as sysfs, BLIT_USB_ROOT): a
    # TinyUSB CDC and mass storage composite whose descriptors leave out
    # the interface association, picked and shown with that said.
    setup(t)
    root = t.path("usb")
    dev = bytes([18, 1, 0, 2, 0, 0, 0, 64, 0xFE, 0xCA, 0x01, 0x40, 0, 1, 1, 2, 3, 1])
    body = bytes([9, 4, 0, 0, 1, 2, 2, 0, 0, 5, 0x24, 0, 0x20, 1, 5, 0x24, 6, 0, 1, 7, 5, 0x81, 3, 8, 0, 16,
                  9, 4, 1, 0, 2, 0x0A, 0, 0, 0, 7, 5, 0x02, 2, 64, 0, 0, 7, 5, 0x82, 2, 64, 0, 0,
                  9, 4, 2, 0, 2, 8, 6, 0x50, 0, 7, 5, 0x03, 2, 64, 0, 0, 7, 5, 0x83, 2, 64, 0, 0])
    conf = bytes([9, 2, (9 + len(body)) & 0xFF, (9 + len(body)) >> 8, 3, 1, 0, 0x80, 50]) + body
    files = {"idVendor": "cafe", "idProduct": "4001", "bDeviceClass": "00", "manufacturer": "TinyUSB", "product": "TinyUSB Device", "serial": "123456", "speed": "12"}
    for k, v in files.items():
        t.write("usb/1-2/" + k, v + "\n")
    with open(t.path("usb/1-2/descriptors"), "wb") as f:
        f.write(dev + conf)
    t.env["BLIT_USB_ROOT"] = root
    p = t.path("proj")
    t.write("proj/main.c", "int main(void) { return 0; }\n")
    out = t.once("workdir:%s;command:Show a USB device's descriptors…;settle;frame;key:Return;settle;frame;docdump:30" % p, p + "/main.c")
    got = " / ".join(out)
    t.check("the summary and its error", "USB 2.0 full speed, 1 configuration (CDC ACM (serial) control, mass storage (SCSI, bulk-only)). 1 error, 0 warnings." in got, True)
    t.check("the error", "CDC interfaces 0 and 1 are not in an interface association" in got, True)
    t.check("the tree", "Interface 2: mass storage (SCSI, bulk-only), 2 endpoints" in got and "Endpoint 0x83 IN 3: bulk, 64 bytes" in got, True)
    # On another machine: its devices, listed by its agent, and their
    # descriptors from its sysfs; one with none there said.
    os.makedirs(t.path("there/fw"))
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")})
    far = "ssh://box" + t.path("there/fw")
    ask = "workdir:%s;frame;remotewait;frame;command:Show a USB device's descriptors…;settle;frame;finddump;key:Return;settle;frame;docdump:30" % far
    got = " / ".join(t.once(ask, p + "/main.c"))
    t.check("another machine's: said where", "TinyUSB Device  \u00b7 TinyUSB  \u00b7 on box" in got, True)
    t.check("and read there", "CDC interfaces 0 and 1 are not in an interface association" in got, True)
    os.remove(t.path("usb/1-2/descriptors"))
    got = " / ".join(t.once(ask, p + "/main.c"))
    t.check("not to be read there: said", "Cannot read the descriptors of TinyUSB Device: it is plugged in on box, and another machine's are read from Linux's /sys/bus/usb alone" in got, True)


FAKE_BLE = r'''import json, os, signal, sys, time
def say(**kw):
    sys.stdout.write(json.dumps(kw) + "\n"); sys.stdout.flush()
open(LOG, "a").write(" ".join(sys.argv[1:]) + "\n")
if sys.argv[1] == "scan":
    say(device="AA:BB:CC:DD:EE:01", name="far-thing", rssi=-90, services=[], manufacturer={})
    say(device="AA:BB:CC:DD:EE:02", name="esp32-sensor", rssi=-48, services=["0000181a-0000-1000-8000-00805f9b34fb"], manufacturer={})
    say(done=True)
    sys.exit(0)
say(connected=sys.argv[2], mtu=247, services=[{"uuid": "0000181a-0000-1000-8000-00805f9b34fb", "handle": 10, "description": "Environmental Sensing", "chars": [
    {"uuid": "00002a6e-0000-1000-8000-00805f9b34fb", "handle": 11, "description": "Temperature", "properties": ["read", "notify"]},
    {"uuid": "0000ff01-0000-1000-8000-00805f9b34fb", "handle": 14, "description": "Unknown", "properties": ["read", "write"]}]}])
for line in sys.stdin:
    open(LOG, "a").write(line)
    w = line.split()
    if w[0] == "quit" and os.environ.get("FAKE_BLE_STUCK") == sys.argv[2]:
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
        time.sleep(600)
    if w[0] == "quit": break
    h = int(w[1])
    if w[0] == "read": say(read=h, hex="3412" if h == 11 else "6f6e")
    elif w[0] == "write": say(wrote=h)
    elif w[0] == "notify":
        say(notifying=h)
        for v in ("3512", "3612"): say(value=h, hex=v, t=time.time())
'''


def test_ble_explorer(t):
    # A scan (a stand-in for blit's helper: what it prints, as bleak's
    # results would be), the nearest device connected to, its GATT in a
    # tab, a characteristic read, written and notified.
    setup(t)
    log = t.path("ble.log")
    t.write("fake_ble.py", "LOG = %r\n" % log + FAKE_BLE)
    t.write("bin/fake-ble-python", '#!/bin/sh\nshift 2\nexec python3 "%s" "$@"\n' % t.path("fake_ble.py"), 0o755)
    t.env["BLIT_BLE_PYTHON"] = t.path("bin/fake-ble-python")
    p = t.path("proj")
    t.write("proj/main.c", "int main(void) { return 0; }\n")
    script = ("workdir:%s;command:Scan for BLE devices…;settle;frame;finddump;key:Return;settle;frame;docdump:20;"
              "key:Down;key:Down;key:Down;key:Return;settle;key:n;settle;"
              "key:Down;key:Down;key:Down;key:Down;key:w;text:\"hi\";key:Return;settle;frame;docdump:20") % p
    got = " / ".join(t.once(script, p + "/main.c"))
    t.check("the scan, the nearest first", re.search(r"esp32-sensor  · AA:BB:CC:DD:EE:02  · -48 dBm  · 0000181a.*far-thing", got) is not None, True)
    t.check("its GATT", "Service 0000181a-0000-1000-8000-00805f9b34fb  Environmental Sensing" in got and "00002a6e-0000-1000-8000-00805f9b34fb  Temperature  [read, notify]" in got, True)
    t.check("read, then notified: the last value, how many", re.search(r"Temperature  \[read, notify\]  \(notifying\) / += 3612  = 4662  \(3 values\)", got) is not None, True)
    with open(log) as f:
        t.check("what the helper was told", f.read().strip().split("\n"), ["scan 5", "connect AA:BB:CC:DD:EE:02", "read 11", "notify 11", "write 14 6869", "quit"])


def test_ble_device_that_does_not_let_go(t):
    # Another device chosen while the helper of the one before does not end
    # (told to quit, then to stop, it stays): blit goes on meanwhile, and
    # connects once that one is gone.
    setup(t)
    log = t.path("ble.log")
    t.write("fake_ble.py", "LOG = %r\n" % log + FAKE_BLE)
    t.write("bin/fake-ble-python", '#!/bin/sh\nshift 2\nexec python3 "%s" "$@"\n' % t.path("fake_ble.py"), 0o755)
    t.env.update({"BLIT_BLE_PYTHON": t.path("bin/fake-ble-python"), "FAKE_BLE_STUCK": "AA:BB:CC:DD:EE:02"})
    p = t.path("proj")
    t.write("proj/main.c", "int main(void) { return 0; }\n")
    b = t.blit(p + "/main.c", cwd=p)

    def said():
        with open(log) as f:
            return f.read().strip().split("\n")

    try:
        b("workdir:%s;command:Scan for BLE devices…;settle;text:esp32;key:Return;settle;frame" % p)
        out = " / ".join(b("command:Scan for BLE devices…;settle;text:far;key:Return;frame;docdump:3"))
        t.check("the other's tab at once, not yet connected", ("far-thing" in out and "Connecting" in out, "connect AA:BB:CC:DD:EE:01" in said()), (True, False))
        out = " / ".join(b("settle;frame;docdump:3"))
        t.check("then connected, the one before gone", ("connected, MTU 247" in out, said()), (True, ["scan 5", "connect AA:BB:CC:DD:EE:02", "scan 5", "quit", "connect AA:BB:CC:DD:EE:01"]))
    finally:
        b.close()


def test_filesystem_image(t):
    # An ESP-IDF project with a storage partition and esp_littlefs: its
    # image built from data/ (a stand-in for mklittlefs, its command line
    # kept, which gives an image mklittlefs made), flashed (a stand-in for
    # esptool), and the image shown.
    setup(t)
    p = t.path("proj")
    t.write("proj/CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\ninclude($ENV{IDF_PATH}/tools/cmake/project.cmake)\nproject(app)\n")
    t.write("proj/sdkconfig", 'CONFIG_IDF_TARGET="esp32s3"\nCONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions.csv"\n')
    t.write("proj/partitions.csv", "nvs, data, nvs, 0x9000, 0x6000\nfactory, app, factory, 0x10000, 1M\nstorage, data, spiffs, 0x110000, 0x100000\n")
    t.write("proj/main/idf_component.yml", "dependencies:\n  joltwallet/littlefs: \"==1.14.8\"\n")
    t.write("proj/main/main.c", "void app_main(void) {}\n")
    t.write("proj/data/index.html", "<h1>hi</h1>\n")
    log = t.path("log")
    t.write("bin/mklittlefs", '#!/bin/sh\necho "mklittlefs $*" >>"%s"\n'
            'for last; do :; done\ncp "%s" "$last"\n' % (log, t.path("made.littlefs")), 0o755)
    with lzma.open(os.path.join(t.here, "nest", "root.littlefs.xz")) as f, open(t.path("made.littlefs"), "wb") as to:
        to.write(f.read())
    t.write("bin/esptool", '#!/bin/sh\necho "esptool $*" >>"%s"\n' % log, 0o755)
    out = t.once("workdir:%s;command:Build the filesystem image…;key:Return;buildwait;settle;command:Flash the filesystem image;buildwait;settle;"
                 "command:Show a filesystem image…;text:build/storage.bin;key:Return;buildwait;settle;frame;docdump:20" % p, p + "/main/main.c")
    got = " / ".join(out)
    with open(log) as f:
        lines = [re.sub(r"\S*/proj/", "PROJ/", re.sub(r"\S*/fsimage/", "CACHE/", l)) for l in f.read().strip().split("\n")]
    t.check("built for the storage partition, as LittleFS (esp_littlefs is in the project)", lines[0], "mklittlefs -c PROJ/data -s 1048576 -b 4096 -p 256 PROJ/build/storage.bin")
    t.check("flashed at its offset", lines[1], "esptool --chip esp32s3 write_flash 0x110000 PROJ/build/storage.bin")
    t.check("its files listed, told LittleFS by its superblock, nothing more run", ("A LittleFS image, unpacked into" in got, len(lines)), (True, 2))


def test_fat_image_of_the_board(t):
    # The FAT partition of an ESP32-S3 (tests/fsfiles), its sectors moved by
    # ESP-IDF's wear levelling: unpacked by blit itself, and what the page
    # links to is the file.
    setup(t)
    p = t.path("proj")
    t.write("proj/main/main.c", "void app_main(void) {}\n")
    with lzma.open(os.path.join(t.here, "fsfiles", "esp32s3-fat.bin.xz")) as f, open(p + "/fat.bin", "wb") as to:
        to.write(f.read())
    got = " / ".join(t.once("workdir:%s;command:Show a filesystem image…;text:fat.bin;key:Return;key:Down;key:Down;key:Return;settle;frame;docdump:20" % p, p + "/main/main.c"))
    m = re.search(r"\[Readings of today\.txt\]\(file://([^)]+)\) \| 430 B \|", got)
    t.check("a file of a long name", m is not None and open(urllib.parse.unquote(m.group(1))).read().endswith("reading 39\n"), True)


def test_filesystem_image_not_built(t):
    # A build that fails: the image from before is not flashed at the new
    # address; and a table whose line cannot be read says why it has no
    # filesystem partition.
    setup(t)
    p = t.path("proj")
    t.write("proj/sdkconfig", 'CONFIG_IDF_TARGET="esp32s3"\nCONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions.csv"\n')
    table = "factory, app, factory, 0x10000, 1M\nstorage, data, littlefs, %s, 0x100000\n"
    t.write("proj/partitions.csv", table % "0x110000")
    t.write("proj/data/index.html", "<h1>hi</h1>\n")
    log = t.path("log")
    t.write("bin/mklittlefs", '#!/bin/sh\n[ -e "%s" ] && exit 1\nfor last; do :; done\necho image >"$last"\n' % t.path("fail"), 0o755)
    t.write("bin/esptool", '#!/bin/sh\necho "esptool $*" >>"%s"\n' % log, 0o755)
    b = t.blit(cwd=p)
    build, flash = "command:Build the filesystem image…;key:Return;buildwait;settle", "command:Flash the filesystem image;buildwait;settle"
    b("workdir:%s;%s;%s" % (p, build, flash))
    with open(log) as f:
        t.check("built and flashed", " write_flash 0x110000 " in f.read(), True)
    os.remove(log)
    t.write("fail", "")
    t.write("proj/partitions.csv", table % "0x210000")
    got = " / ".join(b("%s;%s" % (build, flash)))
    t.check("not built: not flashed", ("Build the filesystem image first" in got, os.path.exists(log)), (True, False))
    t.write("proj/partitions.csv", table % "0x21000O")
    got = " / ".join(b("command:Build the filesystem image…;frame"))
    t.check("why the table has none", "no filesystem partition (data, spiffs, littlefs or fat). partitions.csv, line 2: offset 0x21000O is not a number" in got, True)
    b.close()


def test_heap_trace(t):
    # A serial log with heap_trace_dump()'s output in it, in front: its
    # records by call site on a page (no board's ELF here: addresses only,
    # and said so).
    setup(t)
    p = t.path("proj")
    t.write("proj/monitor.log", "I (900) main: tracing\n"
            "====== Heap Trace: 3 records (100 capacity) ======\n"
            "    6 bytes (@ 0x3ffaf214, Internal) allocated CPU 0 ccount 0x2e9b7384 caller 0x400d276d:0x400d27c1\n"
            "    9 bytes (@ 0x3ffaf224, Internal) allocated CPU 0 ccount 0x2e9b79c0 caller 0x400d276d:0x400d27c1\n"
            "    32 bytes (@ 0x3ffb0000, PSRAM) allocated CPU 1 ccount 0x2e9c0000 caller 0x400d3000:0x400d27c1\n"
            "====== Heap Trace Summary ======\n"
            "Mode: Heap Trace Leaks\n"
            "47 bytes 'leaked' in trace (3 allocations)\n"
            "records: 3 (100 capacity, 3 high water mark)\n"
            "total allocations: 5\n"
            "total frees: 2\n"
            "================================\n")
    got = " / ".join(t.once("workdir:%s;command:Show the heap trace (ESP-IDF);frame;docdump:20" % p, p + "/monitor.log"))
    t.check("the summary", "3 records of 100 (Heap Trace Leaks). 47 bytes in 3 allocations not freed. 5 allocations and 2 frees in all." in got, True)
    t.check("no ELF: said", "Callers not found in the ELF" in got, True)
    t.check("by call site, the most leaked first", re.search(r"\| `0x400d3000`  \| 1 \| 32 \| 1 \| 32 \| / +\| `0x400d276d`  \| 2 \| 15 \| 2 \| 15 \|", got) is not None, True)


TZ_SECURE_LD = """MEMORY { FLASH (rx) : ORIGIN = 0x0C000000, LENGTH = 0x3E000
         NSC (rx) : ORIGIN = 0x0C03E000, LENGTH = 0x2000
         RAM (rwx) : ORIGIN = 0x30000000, LENGTH = 0x10000 }
ENTRY(Reset_Handler)
SECTIONS {
  .text : { . = ALIGN(4); *(.text*) . = ALIGN(4); } > FLASH
  .gnu.sgstubs : { . = ALIGN(4); *(.gnu.sgstubs*) . = ALIGN(4); } > NSC
  .data : { *(.data*) } > RAM AT > FLASH
  .bss : { *(.bss*) } > RAM
}
"""
TZ_NS_LD = """MEMORY { FLASH (rx) : ORIGIN = 0x08040000, LENGTH = 0x40000
         RAM (rwx) : ORIGIN = 0x20010000, LENGTH = 0x10000 }
ENTRY(Reset_Handler)
SECTIONS { .text : { *(.text*) } > FLASH
  .data : { *(.data*) } > RAM AT > FLASH
  .bss : { *(.bss*) } > RAM }
"""
TZ_PARTITION = """#define SAU_INIT_CTRL_ENABLE 1
#define SAU_INIT_CTRL_ALLNS 0
#define SAU_INIT_REGION0 1
#define SAU_INIT_START0 0x0C03E000
#define SAU_INIT_END0 0x0C03FFFF
#define SAU_INIT_NSC0 1
#define SAU_INIT_REGION1 1
#define SAU_INIT_START1 0x08040000
#define SAU_INIT_END1 0x0807FFFF
#define SAU_INIT_NSC1 0
#define SAU_INIT_REGION2 1
#define SAU_INIT_START2 0x20010000
#define SAU_INIT_END2 0x2001FFFF
#define SAU_INIT_NSC2 0
"""


def test_trustzone(t):
    # A TrustZone project built by Arm's GCC (-mcmse, --cmse-implib): its
    # secure image's veneers and the non-secure image's calls to them, where
    # each loads, the SAU from its partition header; all well. Then the
    # secure image built again with another entry function, its veneers
    # moved, and the non-secure image not linked again: its calls stale.
    import shutil
    import subprocess
    cc = shutil.which("arm-none-eabi-gcc")
    if not cc:
        t.skip("no arm-none-eabi-gcc (Arm's GNU toolchain)")
    setup(t)
    p = t.path("tz")
    t.write("tz/Secure/s.ld", TZ_SECURE_LD)
    t.write("tz/NonSecure/ns.ld", TZ_NS_LD)
    t.write("tz/Secure/Core/Inc/partition_stm32u585xx.h", TZ_PARTITION)
    entries = "int __attribute__((cmse_nonsecure_entry)) secure_add(int a, int b) { return a + b; }\nint __attribute__((cmse_nonsecure_entry)) secure_led(int on) { return !on; }\n"
    t.write("tz/Secure/s.c", entries + "void Reset_Handler(void) { for (;;) {} }\n")
    t.write("tz/NonSecure/ns.c", "int secure_add(int, int);\nint secure_led(int);\nint main(void) { return secure_add(1, 2) + secure_led(1); }\nvoid Reset_Handler(void) { main(); for (;;) {} }\n")
    flags = ["-mcpu=cortex-m33", "-mthumb", "-O1", "-nostdlib"]
    def secure():
        subprocess.run([cc] + flags + ["-mcmse", "-T", "s.ld", "-Wl,--cmse-implib,--out-implib=s_implib.o", "s.c", "-o", "s.elf"], cwd=p + "/Secure", check=True)
    secure()
    subprocess.run([cc] + flags + ["-T", "ns.ld", "ns.c", "../Secure/s_implib.o", "-o", "ns.elf"], cwd=p + "/NonSecure", check=True)
    script = "workdir:%s;frame;buildsettle;command:Check the TrustZone images (secure and non-secure)…;key:cmd+a;text:%s;key:Return;key:cmd+a;text:%s;key:Return;settle;frame;docdump:40" % (
        p, p + "/NonSecure/ns.elf", p + "/Secure/s.elf")  # (the other way round: the secure one is the one with entry functions)
    got = " / ".join(t.once(script, p + "/Secure/s.c"))
    t.check("well: nothing wrong", "Nothing wrong found" in got and "SAU from Secure/Core/Inc/partition_stm32u585xx.h" in got, True)
    t.check("the veneers, each called", re.findall(r"\| secure_\w+ \| 0x[0-9A-F]+ \| yes \| 0x[0-9A-F]+ \| 0x[0-9A-F]+ \|", got).__len__(), 2)
    t.check("where they load", "| non-secure | code | 0x08040000 |" in got and "| secure | code | 0x0C000000 |" in got, True)
    # Another entry function, the secure image built again; the non-secure one not.
    t.write("tz/Secure/s.c", "int __attribute__((cmse_nonsecure_entry)) secure_aaa(void) { return 7; }\n" + entries + "void Reset_Handler(void) { for (;;) {} }\n")
    secure()
    got = " / ".join(t.once(script, p + "/Secure/s.c"))
    t.check("stale: the non-secure image's calls where the veneers were", "the import library it was linked against is older than the secure image" in got and "(stale)" in got, True)
    # The non-secure image linked where the secure one's flash is, by its
    # other address (0x08000000 is 0x0C000000 to the secure side).
    t.write("tz/NonSecure/ns.ld", TZ_NS_LD.replace("0x08040000", "0x08000000"))
    subprocess.run([cc] + flags + ["-T", "ns.ld", "ns.c", "../Secure/s_implib.o", "-o", "ns.elf"], cwd=p + "/NonSecure", check=True)
    got = " / ".join(t.once(script, p + "/Secure/s.c"))
    t.check("the same flash by its two addresses: they overlap", "| non-secure | code | 0x08000000 |" in got and "overlap" in got.lower(), True)


def test_ulp_programs(t):
    # An ESP32 project with an FSM ULP program, as its build leaves it
    # (build/esp-idf/main/ulp_main: the exports' linker script, the ELF, a
    # host compiler's object standing in for esp32ulp-elf's): what it takes
    # of the reserved RTC memory, its variables and where the main core
    # uses them, a read of one that isn't masked to 16 bits warned of.
    # Then its variables put in the live watch.
    import shutil
    import subprocess
    cc = shutil.which("cc") or shutil.which("gcc")
    if not cc:
        t.skip("no C compiler")
    setup(t)
    p = t.path("esp")
    t.write("esp/CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\ninclude($ENV{IDF_PATH}/tools/cmake/project.cmake)\nproject(app)\n")
    t.write("esp/sdkconfig", 'CONFIG_IDF_TARGET="esp32"\nCONFIG_ULP_COPROC_ENABLED=y\nCONFIG_ULP_COPROC_TYPE_FSM=y\nCONFIG_ULP_COPROC_RESERVE_MEM=512\n')
    t.write("esp/main/main.c", '#include "ulp_main.h"\nvoid app_main(void) {\n    ulp_edge_count = 0;\n    printf("%u\\n", ulp_edge_count);\n    printf("%u\\n", ulp_threshold & UINT16_MAX);\n}\n')
    t.write("esp/main/ulp/pulse.S", "entry: halt\n")
    d = p + "/build/esp-idf/main/ulp_main"
    t.write("esp/build/esp-idf/main/ulp_main/ulp_main.ld", "PROVIDE ( ulp_edge_count = 0x50000060 );\nPROVIDE ( ulp_threshold = 0x50000064 );\n")
    t.write("esp/build/esp-idf/main/ulp_main/ulp.c", "unsigned edge_count[2];\nunsigned threshold = 3;\n")
    # (An ELF, as esp32ulp-elf makes: on macOS, clang asked for one, its own objects being Mach-O.)
    elf = ["-target", "x86_64-unknown-linux-gnu"] if sys.platform == "darwin" else []
    subprocess.run([cc, "-c"] + elf + ["ulp.c", "-o", "ulp_main.elf"], cwd=d, check=True)
    got = " / ".join(t.once("workdir:%s;frame;buildsettle;command:Show the ULP programs (ESP-IDF);settle;frame;docdump:30" % p, p + "/main/main.c"))
    t.check("the page: the ULP and what is reserved", "The FSM ULP coprocessor, 512 bytes of RTC memory reserved for it." in got, True)
    t.check("its variables, each's size and where it is used", "| ulp_edge_count | 0x50000060 | 8 | main/main.c:3, main/main.c:4 |" in got and "| ulp_threshold | 0x50000064 | 4 | main/main.c:5 |" in got, True)
    t.check("the read not masked", "main/main.c:4 reads ulp_edge_count whole" in got and "main/main.c:5 reads" not in got, True)
    out = t.once("workdir:%s;command:Watch the ULP's variables live (ESP-IDF);frame;messagewait:Watching" % p, p + "/main/main.c")
    t.check("in the live watch", any("Watching 2 ULP variables live" in l for l in out), True)


def test_wokwi(t):
    # Wokwi through wokwi-cli (a stand-in): no token, said; with one, a
    # scenario chosen and run, its logic analyser's capture opened as waves.
    setup(t)
    p = t.path("wk")
    t.write("wk/wokwi.toml", "[wokwi]\nversion = 1\nfirmware = 'build/app.bin'\nelf = 'build/app.elf'\n")
    t.write("wk/diagram.json", "{}\n")
    t.write("wk/main/main.c", "void app_main(void) {}\n")
    t.write("wk/test/blink.yaml", "name: Blink\nversion: 1\nsteps:\n  - wait-serial: 'on'\n")
    t.write("wk/.github/workflows/ci.yml", "name: CI\non: push\njobs:\n  b:\n    steps:\n      - run: true\n")
    log = t.path("log")
    vcd = "$timescale 1ns $end\n$scope module logic $end\n$var wire 1 ! D0 $end\n$upscope $end\n$enddefinitions $end\n#0\n0!\n#100\n1!\n"
    t.write("capture.vcd", vcd)
    t.write("bin/wokwi-cli", '#!/bin/sh\necho "wokwi-cli $*" >>"%s"\nwhile [ $# -gt 0 ]; do [ "$1" = --vcd-file ] && cp "%s" "$2"; shift; done\necho "LED on"\n' % (log, t.path("capture.vcd")), 0o755)
    out = t.once("workdir:%s;command:Simulate the board in Wokwi;frame;messagewait:WOKWI_CLI_TOKEN" % p, p + "/main/main.c", env={"WOKWI_CLI_TOKEN": ""})
    t.check("no token: said", any("WOKWI_CLI_TOKEN is not set" in l for l in out), True)
    out = t.once("workdir:%s;command:Run a Wokwi scenario…;frame;findwait;finddump;key:Return;buildwait;settle;frame;wavedump" % p, p + "/main/main.c",
                 env={"WOKWI_CLI_TOKEN": "wok_test"})
    j = " / ".join(out)
    t.check("only the scenario offered", "test/blink.yaml" in j and "ci.yml" not in j, True)
    t.check("passed, said", "Wokwi: test/blink.yaml passed" in j, True)
    t.check("its capture as waves", "wokwi.vcd: read" in j and "logic.D0" in j, True)
    with open(log) as f:
        t.check("wokwi-cli as asked", f.read().strip(), "wokwi-cli --scenario test/blink.yaml --timeout 120000 --vcd-file build/wokwi.vcd .")
    # The token kept in the keychain (a stand-in's: tests/fake-secret-tool.sh),
    # none in the environment: given to wokwi-cli in its environment, not
    # its arguments; a token it prints drawn masked in its terminal.
    os.remove(log)
    gh = "ghp_" + "abcdefghijklmnopqrstuvwxyz0123456789AB"
    t.write("bin/wokwi-cli", '#!/bin/sh\necho "wokwi-cli $*" >>"%s"\necho "env ${WOKWI_CLI_TOKEN:-none}" >>"%s"\necho "key %s"\nsleep 30\n' % (log, log, gh), 0o755)
    t.write("secrets/token_wokwi", "wok_kept_42")
    out = t.once("workdir:%s;command:Simulate the board in Wokwi;frame;command:Go to the split below;termwait:key ;termrowsdump" % p, p + "/main/main.c", env={"WOKWI_CLI_TOKEN": ""})
    with open(log) as f:
        t.check("from the keychain, in its environment alone", f.read().strip(), "wokwi-cli --interactive --timeout 0 .\nenv wok_kept_42")
    drawn = [l for l in out if "key " in l]
    t.check("a token it prints drawn masked", bool(drawn) and ("key " + "#" * len(gh)) in drawn[-1] and gh not in drawn[-1], True)


def test_misra_check(t):
    # "Check the code against MISRA C (cppcheck)": cppcheck (a stand-in that
    # prints what the misra addon would) run over the project's
    # compile_commands.json, ST's Drivers and the build left out; each
    # finding in Problems, then a page of them by rule.
    setup(t)
    p = t.path("fw")
    t.write("fw/Core/Src/main.c", "int main(void) { unsigned x = 1; return x + 1; }\n")
    t.write("fw/Drivers/hal.c", "void hal(void) {}\n")
    t.write("fw/build/compile_commands.json", '[{"directory": "%s/build", "file": "%s/Core/Src/main.c", "command": "cc -c ../Core/Src/main.c"}]\n' % (p, p))
    t.write("fw/misra.txt", "Appendix A Summary of guidelines\nRule 10.4 Required\nBoth operands of an operator shall have the same essential type category.\n")
    log = t.path("log")
    t.write("bin/cppcheck", '#!/bin/sh\necho "cppcheck $*" >>"%s"\n'
            'echo "%s/Core/Src/main.c:1:44: warning: Both operands of an operator shall have the same essential type category. [misra-c2012-10.4]" >&2\n'
            'echo "%s/Core/Src/main.c:1:5: warning: A function shall have a prototype [misra-c2012-8.4]" >&2\n'
            'echo "%s/Core/Src/main.c:1:5: style: A name hides another [shadowVariable]" >&2\n' % (log, p, p, p), 0o755)
    got = t.once("workdir:%s;command:Check the code against MISRA C (cppcheck);buildwait;settle;frame;docdump:20;problemsdump" % p, p + "/Core/Src/main.c")
    j = " / ".join(got)
    t.check("the page: by rule", "2 findings of 2 rules in 1 files" in j and "| 10.4 | 1 | Core/Src/main.c:1 | 1 | Both operands" in j, True)
    t.check("in Problems", "misra-c2012-10.4" in j or "Both operands of an operator" in j, True)
    with open(log) as f:
        run = f.read().strip()
    t.check("cppcheck as asked", re.sub(r"=\S*/misra/[0-9a-f]{16}/", "=C/", re.sub(r"-j \d+", "-j N", run.replace(p, "P"))),
            "cppcheck --version\ncppcheck --addon=C/misra.json --enable=style,information --inline-suppr --quiet -j N --template={file}:{line}:{column}: {severity}: {message} [{id}] --cppcheck-build-dir=C/build -i P/Drivers --suppress=*:P/Drivers/* "
            "-i P/build --suppress=*:P/build/* --suppress=missingIncludeSystem --project=P/build/compile_commands.json")
    # cppcheck itself failing is no clean result: said, with why.
    t.write("bin/cppcheck", '#!/bin/sh\necho "cppcheck: error: Failed to load project \'compile_commands.json\'. An error occurred." >&2\nexit 1\n', 0o755)
    got = t.once("workdir:%s;command:Check the code against MISRA C (cppcheck);buildwait;settle;frame;docdump:20" % p, p + "/Core/Src/main.c")
    j = " / ".join(got)
    t.check("a cppcheck that fails: the page says so, and why", "cppcheck failed (exit status 1): Failed to load project 'compile_commands.json'. An error occurred." in j and "found nothing" not in j, True)


# cppcheck with its misra addon, as far as this needs: each file read gives its
# own findings and a summary; what it kept of one that is the same is used
# again; then the rules over every file's summary. It logs what it was asked,
# and what it read.
CPPCHECK = r"""
import hashlib, json, os, re, sys
args = sys.argv[1:]
def log(*said):
    with open(LOG, "a") as f:
        f.write(json.dumps(said) + "\n")
if args == ["--version"]:
    print("Cppcheck 2.99")
    sys.exit()
def given(name):
    return [a[len(name):] for a in args if a.startswith(name)]
kept = (given("--cppcheck-build-dir=") + [""])[0]
log("run", kept, given("--file-filter="))
if kept and not os.path.isdir(kept):
    print("cppcheck: error: Directory '%s' specified by --cppcheck-build-dir argument has to be existent." % kept)
    sys.exit(1)
skip = [args[i + 1] + "/" for i, a in enumerate(args) if a == "-i"]
if given("--project="):
    files = [c["file"] for c in json.load(open(given("--project=")[0]))]
elif args[-1].endswith(".c"):
    files = [args[-1]]
else:
    files = [os.path.join(d, n) for d, _, ns in sorted(os.walk(args[-1])) for n in sorted(ns) if n.endswith(".c")]
files = [f for f in files if not f.startswith(tuple(skip)) and f in (given("--file-filter=") or [f])]
def say(at, rule):
    hides = [s[2:-1] for s in given("--suppress=") if s.startswith("*:")]
    # (A rule is "style", said only where that is enabled; so is cppcheck's own.)
    if "style" in (given("--enable=") + [""])[0].split(",") and not at[0].startswith(tuple(h for h in hides if h)):
        print("%s:%d:%d: style: The scope can be reduced. [variableScope]" % at)
        print("%s:%d:%d: style: Rule %s's words [misra-c2012-%s]" % (*at, rule, rule))
all = []
for f in files:
    text = open(f).read()
    parts = [(f, text)] + [(h, open(h).read()) for h in (os.path.join(os.path.dirname(f), n) for n in re.findall('#include "(.*)"', text)) if os.path.exists(h)]
    same = hashlib.sha1(repr(parts).encode()).hexdigest()
    at = os.path.join(kept, hashlib.sha1(f.encode()).hexdigest()) if kept else ""
    was = json.load(open(at)) if at and os.path.exists(at) else {}
    if was.get("same") != same:
        log("read", os.path.basename(f))
        was = {"same": same, "own": [], "macros": [], "statics": [], "uses": []}
        for name, body in parts:
            for n, line in enumerate(body.split("\n"), 1):
                for m in re.finditer(r"x \+ 1", line):
                    was["own"].append([[name, n, m.start() + 1], "10.4"])
                for m in re.finditer(r"#define (\w+)", line):
                    was["macros"].append([m[1], [name, n, 1]])
                for m in re.finditer(r"static int (\w+)", line):
                    was["statics"].append([m[1], [name, n, 12]])
                was["uses"] += re.findall(r"\b[A-Z]+\b", re.sub("#.*", "", line))
        if at:
            json.dump(was, open(at, "w"))
    all.append(was)
said = []
for w in all:
    said += w["own"]
uses = {u for w in all for u in w["uses"]}
said += [[at, "2.5"] for w in all for name, at in w["macros"] if name not in uses]
statics = [s for w in all for s in w["statics"]]
said += [[at, "5.9"] for name, at in statics if sum(name == n for n, _ in statics) > 1]
for at, rule in sorted({(tuple(at), rule) for at, rule in said}):
    say(at, rule)
"""


def test_misra_check_of_one_file(t):
    # What the project's check finds in a file, the check of that file finds,
    # a rule over every file too, and with only what has changed read again.
    import shutil
    setup(t)
    p, log = t.path("fw"), t.path("log")
    main, uart, hdr = "Core/Src/main.c", "Core/Src/uart.c", "Core/Src/main.h"
    t.write("fw/" + hdr, "#define SPARE 1\n#define RATE 9600\n")
    t.write("fw/" + main, '#include "main.h"\n#define UNUSED 1\n#define SHARED 2\nstatic int count;\nint main(void) { unsigned x = 1; return x + 1; }\n')
    t.write("fw/" + uart, '#include "main.h"\nstatic int count;\nint rate(int x) { return RATE + x + 1; }\n')
    t.write("fw/Drivers/hal.c", "#define HAL 1\nint hal(int x) { return x + 1; }\n")
    t.write("fw/tool.c", "#define TOOL 1\nint tool(int x) { return x + 1; }\n")

    def database(*files):
        t.write("fw/build/compile_commands.json", json.dumps([{"directory": p + "/build", "file": p + "/" + f, "command": "cc -c " + p + "/" + f} for f in files]))

    database(main, uart, "Drivers/hal.c")
    t.write("bin/cppcheck", "#!%s\nLOG = %r\n%s" % (sys.executable, log, CPPCHECK), 0o755)

    def check(file, whole=False):
        """The page, the problems of each file, and what cppcheck was asked and read."""
        if os.path.exists(log):
            os.remove(log)
        name = "the code" if whole else "this file"
        out = t.once("workdir:%s;command:Check %s against MISRA C (cppcheck);settle;buildwait;settle;frame;docdump:30;problemsdump" % (p, name), p + "/" + file)
        found, at = {}, None
        for l in next(l for l in out if " | file " in l).split(" | "):
            l = l.strip(" >")
            if l.startswith("file "):
                at = found.setdefault(l[5:], [])
            elif at is not None and l.startswith("W "):
                at.append(l)
        with open(log) as f:
            told = [json.loads(l) for l in f]
        return " / ".join(out), found, [x[1:] for x in told if x[0] == "run"], sorted(x[1] for x in told if x[0] == "read")

    _, project, asked, read = check(main, whole=True)
    kept = asked[0][0]
    t.check("the project's: read, the vendor's left out", read, ["main.c", "uart.c"])
    t.check("a folder of the project's for what it read", kept.endswith("/build") and os.path.isdir(kept), True)
    t.check("rules of one file and of all in main.c", [re.search(r"Rule (\S+)'s", l)[1] for l in project[main]], ["2.5", "2.5", "5.9", "10.4"])
    page, here, asked, read = check(main)
    t.check("the file's: all of the project's that is in it, and nothing else", here, {main: project[main]})
    t.check("the same folder, no file filter", asked, [[kept, []]])
    t.check("nothing has changed: nothing read again", read, [])
    t.check("its page", "4 findings of 3 rules in Core/Src/main.c, the whole project read, from" in page and "Every rule is judged" in page, True)
    t.check("another file", check(uart)[1:], ({uart: project[uart]}, [[kept, []]], []))
    t.check("a header", check(hdr)[1:], ({hdr: project[hdr]}, [[kept, []]], []))
    # One file changes: it is read, and what the others say of it is as the project's check says.
    t.write("fw/" + uart, '#include "main.h"\nint rate(int x) { return RATE + SHARED + x; }\n')
    _, here, _, read = check(main)
    t.check("another changed: it alone is read", read, ["uart.c"])
    t.check("the rules over all of them judged anew", [re.search(r"Rule (\S+)'s", l)[1] for l in here[main]], ["2.5", "10.4"])
    t.check("as the project's check has it", check(main, whole=True)[1][main], here[main])
    # What cppcheck's own hash does not know of: everything is read again.
    both = ["main.c", "uart.c"]
    t.write("fw/Core/Inc/new.h", "\n")
    t.check("a header that was not there", check(main)[3], both)
    t.check("and then kept", check(main)[3], [])
    t.write("fw/build/compile_commands.json", open(p + "/build/compile_commands.json").read().replace("cc -c", "cc -Iother -c"))
    t.check("another include folder", check(main)[3], both)
    os.remove(os.path.dirname(kept) + "/key")  # (as a run that was stopped leaves it)
    t.check("after a check that did not finish", check(main)[3], both)
    t.check("the project's: read again each time", check(main, whole=True)[3], both)
    # One the project's check does not read: alone, and the page says what that leaves open.
    for file, why in (("tool.c", "it has no command in"), ("Drivers/hal.c", "Drivers is left out of the project's check")):
        page, here, asked, read = check(file)
        t.check(file + ": read alone", ([re.search(r"Rule (\S+)'s", l)[1] for l in here[file]], asked[0][0], read), (["10.4"], "", [os.path.basename(file)]))
        t.check(file + ": its page", "read alone: " + why in page and "could not be judged for it" in page, True)
    os.remove(p + "/build/compile_commands.json")
    t.check("no database", "read alone: the project has no compile_commands.json" in check(main)[0], True)
    t.write("fw/notes.txt", "x\n")
    t.check("a file of another kind", "MISRA C: a C or C++ file of this machine in front" in " / ".join(t.once("workdir:%s;command:Check this file against MISRA C (cppcheck);frame" % p, p + "/notes.txt")), True)
    # Another check of the project has the folder: this one waits until it has ended.
    import fcntl
    database(main, uart)
    os.remove(log)
    with open(os.path.dirname(kept) + "/lock") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        b = t.blit(p + "/" + main)
        b("workdir:%s;frame;command:Check this file against MISRA C (cppcheck);settle;wait:1000;frame" % p)
        t.check("waits while another has it", os.path.exists(log), False)
    b("buildwait;settle;frame")
    t.check("and then runs", os.path.exists(log), True)
    shutil.rmtree(os.path.dirname(kept))


def test_secure_boot_check(t):
    # An ESP-IDF project asking for secure boot v2 and release-mode flash
    # encryption, its key in git; the chip's eFuses read by espefuse (a
    # stand-in printing a summary with nothing burnt): what the next boot
    # burns, said; nothing burnt by blit. Then a key made (espsecure, a
    # stand-in), refused over one that is there.
    setup(t)
    p = t.path("proj")
    t.write("proj/CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\ninclude($ENV{IDF_PATH}/tools/cmake/project.cmake)\nproject(app)\n")
    t.write("proj/sdkconfig", 'CONFIG_IDF_TARGET="esp32s3"\nCONFIG_SECURE_BOOT=y\nCONFIG_SECURE_BOOT_V2_ENABLED=y\nCONFIG_SECURE_BOOT_SIGNING_KEY="keys/sb.pem"\n'
            'CONFIG_SECURE_FLASH_ENC_ENABLED=y\nCONFIG_SECURE_FLASH_ENCRYPTION_MODE_RELEASE=y\nCONFIG_PARTITION_TABLE_OFFSET=0xD000\nCONFIG_NVS_ENCRYPTION=y\n')
    t.write("proj/main/main.c", "void app_main(void) {}\n")
    t.write("proj/keys/sb.pem", "-----BEGIN RSA PRIVATE KEY-----\n-----END RSA PRIVATE KEY-----\n")
    import subprocess
    for args in (["init", "-q"], ["add", "keys/sb.pem"], ["-c", "user.name=t", "-c", "user.email=t@t", "commit", "-qm", "keys"]):
        subprocess.run(["git"] + args, cwd=p, check=True)
    log = t.path("log")
    t.write("bin/espefuse", '#!/bin/sh\necho "espefuse $*" >>"%s"\ncat <<EOF\nEFUSE_NAME (Block) Description  = [Meaningful Value] [Readable/Writeable] (Hex Value)\n'
            '----------------------------------------------------------------------------------------\nSecurity fuses:\n'
            'SECURE_BOOT_EN (BLOCK0)                            Represents whether secure boot is enabled or disabled = False R/W (0b0)\n'
            'SPI_BOOT_CRYPT_CNT (BLOCK0)                        Enables flash encryption when 1 or 3 bits are set and disables otherwise = Disable R/W (0b000)\nEOF\n' % log, 0o755)
    t.write("bin/esptool", '#!/bin/sh\necho "esptool $*" >>"%s"\n' % log, 0o755)
    t.write("bin/espsecure", '#!/bin/sh\necho "espsecure $*" >>"%s"\n' % log, 0o755)
    # (buildsettle: the folder looked through, and its run configurations
    # read, which the check takes its chip from, before it runs; settle:
    # git's answers and espefuse's, one after the other, and the page.)
    got = " / ".join(t.once("workdir:%s;frame;buildsettle;command:Check secure boot and flash encryption (ESP-IDF);settle;frame;docdump:30" % p, p + "/main/main.c"))
    t.check("the table: asked for, and the chip", "| Secure boot | v2 | off |" in got and "| Flash encryption | release mode | off (3 turns left) |" in got, True)
    t.check("what the next boot burns", "At the next boot of a bootloader from this build, the chip burns secure boot on for good" in got, True)
    t.check("the key in git", "The signing key is in git" in got, True)
    out = t.once("workdir:%s;command:Make a secure boot signing key (espsecure);frame;messagewait:there already" % p, p + "/main/main.c")
    t.check("no key made over one", any("is there already: blit does not make a key over one" in l for l in out), True)
    with open(log) as f:
        t.check("espefuse asked for its summary, the chip then started again, nothing else run", f.read().strip().split("\n"),
                ["espefuse --chip esp32s3 summary", "esptool --chip esp32s3 --after hard_reset chip_id"])

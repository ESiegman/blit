"""Packets built from named fields and sequences that check the replies
(apppackets.cpp), and a bus's timing worked out (appbustiming.cpp).

What the packets reach is one simulated device, tests/fake-bus/sensor.py: on
a serial port (a pseudo-terminal), on a CAN bus (stand-ins for candump and
cansend, and for the package python-can), and on SPI (stand-ins for the
packages spidev and pyftdi, and a program of one's own).
"""

import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"

SERIAL = """{
  "links": { "mcu": { "serial": "%s", "baud": 115200 } },
  "packets": {
    "read": { "link": "mcu", "start": "AA 55", "crc": "crc16-modbus", "fields": [
      { "name": "len", "type": "u8", "length": true },
      { "name": "cmd", "type": "u8", "is": 1 },
      { "name": "sensor", "type": "u8", "value": "TEMP", "values": { "TEMP": 0, "VOLTS": 1 } }] },
    "reading": { "link": "mcu", "start": "AA 55", "crc": "crc16-modbus", "fields": [
      { "name": "len", "type": "u8", "length": true },
      { "name": "cmd", "type": "u8", "is": "0x81" },
      { "name": "status", "type": "u8", "values": { "OK": 0, "BUSY": 1 } },
      { "name": "value", "type": "i16le", "scale": 0.1 }] }
  },
  "sequences": {
    "both sensors": [
      { "send": "read", "expect": "reading", "where": { "status": "OK", "value": "20..30" }, "keep": { "temp": "value" }, "retries": 2, "timeout": 3000 },
      { "send": "read", "with": { "sensor": "VOLTS" }, "expect": "reading", "where": { "status": "OK", "value": ">= 3.0" }, "timeout": 3000 }],
    "too cold": [{ "send": "read", "expect": "reading", "where": { "value": "< 0" } }],
    "no answer": [{ "send": "read", "expect": "reading", "timeout": 60, "retries": 1 }],
    "a long wait": [{ "wait": 600000 }, { "send": "read" }]
  }
}
"""

BUSES = """{
  "links": { "bus": { "can": "can0" }, "adapter": { "can": "slcan:/dev/ttyACM9", "bitrate": 500000 },
             "flash": { "spi": "/dev/spidev0.1", "hz": 2000000, "mode": 3 }, "cable": { "spi": "ftdi://ftdi:232h/1", "hz": 6000000, "cs": 1 },
             "own": { "spi": { "command": ["my-spi", "spi"] } } },
  "packets": {
%s
  },
  "sequences": {
%s
  }
}
"""
CAN = """    "ask %(l)s": { "link": "%(l)s", "id": "0x7E0", "fields": [
      { "name": "len", "type": "u8", "is": 3 }, { "name": "service", "type": "u8", "is": "0x22" }, { "name": "did", "type": "u16be", "value": "0xF190" }] },
    "vin %(l)s": { "link": "%(l)s", "id": "0x7E8", "fields": [
      { "name": "len", "type": "u8" }, { "name": "service", "type": "u8", "is": "0x62" }, { "name": "did", "type": "u16be" }, { "name": "text", "type": "text", "size": "rest" }] }"""
SPI = """    "ask %(l)s": { "link": "%(l)s", "fields": [{ "name": "cmd", "type": "u8", "is": "0x9F" }] },
    "id %(l)s": { "link": "%(l)s", "fields": [{ "name": "maker", "type": "u8", "values": { "Winbond": "0xEF" } }, { "name": "part", "type": "u16be" }] },
    "status %(l)s": { "link": "%(l)s", "fields": [{ "name": "cmd", "type": "u8", "is": 5 }, { "name": "pad", "type": "u8" }] },
    "ready %(l)s": { "link": "%(l)s", "fields": [{ "name": "first", "type": "skip", "size": 1 }, { "name": "busy", "type": "u8" }] }"""
CAN_RUN = """    "%(l)s": [{ "send": "ask %(l)s", "expect": "vin %(l)s", "where": { "did": "0xF190", "text": "WVW" }, "timeout": 5000 }]"""
SPI_RUN = """    "%(l)s": [
      { "send": "ask %(l)s", "expect": "id %(l)s", "where": { "maker": "Winbond", "part": "0x4018" }, "timeout": 5000 },
      { "send": "status %(l)s", "expect": "ready %(l)s", "where": { "busy": 0 }, "overlap": true, "retries": 5, "timeout": 5000 }]"""


def project(t, packets):
    t.init(INIT)
    t.write("proj/main.c", "int main(void) { return 0; }\n")
    t.write("log", "")
    t.env["FAKE_BUS_LOG"] = t.path("log")
    fakes = os.path.join(t.here, "fake-bus")
    for name, what in (("candump", "candump"), ("cansend", "cansend"), ("my-spi", "")):
        t.write("bin/" + name, '#!/bin/sh\nexec "%s" "%s" %s "$@"\n' % (sys.executable, os.path.join(fakes, "sensor.py"), what), 0o755)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env["PATH"]
    t.env["PYTHONPATH"], t.env["PYTHONDONTWRITEBYTECODE"] = fakes, "1"
    if packets:
        t.write("proj/.blit/packets.json", packets)
    return t.path("proj")


def heard(t):
    with open(t.path("log")) as f:
        got = f.read().split("\n")[:-1]
    t.write("log", "")
    return got


class Device:
    def __init__(self, t):
        self.port = t.path("port")
        env = dict(os.environ, FAKE_BUS_LOG=t.path("log"))
        self.proc = subprocess.Popen([sys.executable, os.path.join(t.here, "fake-bus", "sensor.py"), "serial", self.port], env=env)
        drive.wait_for(lambda: os.path.lexists(self.port))

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.proc.terminate()
        self.proc.wait()


def words(out):
    return " ".join(" ".join(out).replace("|", " ").split())


def crc(hexes):
    """A request's bytes with CRC-16/MODBUS, worked out here."""
    c = 0xFFFF
    for b in bytes.fromhex(hexes):
        c ^= b
        for _ in range(8):
            c = c >> 1 ^ 0xA001 if c & 1 else c >> 1
    return "aa55" + hexes + c.to_bytes(2, "little").hex()


TEMP, VOLTS = "serial " + crc("020100"), "serial " + crc("020101")


def pick(command, text):
    return "command:%s;settle;frame;text:%s;settle;frame;key:Return" % (command, text)


def test_by_its_fields(t):
    # A packet shown by its fields, one of them changed, sent, and what came back.
    p = project(t, SERIAL % t.path("port"))
    with Device(t):
        b = t.blit(p + "/main.c", size="1200x1100")
        got = words(b("workdir:%s;command:Build and send packets;settle;frame;docdump:60" % p))
        t.check("the fields, their values and the bytes", [x in got for x in ("len u8 2 counted", "cmd u8 1 fixed", "sensor u8 TEMP (0)", "AA 55 02 01 00 %s (crc16-modbus)" % bytes.fromhex(TEMP[-4:]).hex(" ").upper())], [True] * 4)
        t.check("nothing opened or sent yet", (heard(t), b.last("desk").count("packets")), ([], 0))
        got = words(b("key:Down;key:Return;messagewait:len counts the bytes after it;key:Down;key:Return;messagewait:cmd is always 1 in a read;key:Down;key:Return;settle;frame;key:cmd+a;text:300;key:Return;messagewait:sensor: 300 does not fit u8 (0 to 255);settle;frame;docdump:60"))
        t.check("what does not fit is not taken", "sensor u8 TEMP (0)" in got, True)
        got = words(b("key:Return;settle;frame;key:cmd+a;text:VOLTS;key:Return;settle;frame;docdump:60;key:s;messagewait:read sent;settle;frame"))
        t.check("changed, by its name", "sensor u8 VOLTS (1)" in got, True)
        t.check("sent, its CRC the device's own", heard(t), [VOLTS])
        got = words(b("viewwait:len=4;docdump:60"))
        t.check("what went and what came", [bool(re.search(x, got)) for x in (r"→ mcu AA 55 02 01 01 \w\w \w\w read", r"← mcu 6F 6B 0D 0A AA 55 04 81", r"← mcu reading len=4 cmd=129 status=OK value=3.3")], [True] * 3)
        t.check("the port is the packets'", "the packets tab's port" in " ".join(b("desk")), True)
        b("key:d;settle")
        t.check("let go of", "the packets tab's port" in " ".join(b("desk")), False)
        # The file changed on disk is read again; a mistake in it is said.
        t.write("proj/.blit/packets.json", (SERIAL % t.path("port")).replace('"value": "TEMP"', '"value": 700'))
        got = words(b("viewwait:700 does not fit;docdump:60"))
        t.check("a mistake in the file", "! read: sensor: 700 does not fit u8 (0 to 255)" in got, True)


def test_a_sequence(t):
    # Each reply checked: passed, tried again while the device is busy, a
    # value that is not what is wanted, no answer at all, and one stopped.
    p = project(t, SERIAL % t.path("port"))
    with Device(t):
        b = t.blit(p + "/main.c", size="1200x1100")
        got = " ".join(b("workdir:%s;%s;messagewait:both sensors passed: 2 steps;settle;frame;docdump:70" % (p, pick("Run a packet sequence…", "both"))))
        t.check("both asked, in order", heard(t), [TEMP, VOLTS])
        t.check("the replies, read", [x in words([got]) for x in ("status=OK value=21.5", "status=OK value=3.3")], [True, True])
        t.write("log.busy", "2")
        got = words(b("%s;messagewait:both sensors passed: 2 steps;settle;frame;docdump:70" % pick("Run a packet sequence…", "both")))
        t.check("busy twice: asked again", (heard(t), "step 1: reading: status is BUSY, not OK; again" in got), ([TEMP] * 3 + [VOLTS], True))
        b("%s;messagewait:too cold failed at step 1: reading: value is 21.5, not < 0" % pick("Run a packet sequence…", "too cold"))
        heard(t)
        t.write("log.deaf", "2")
        b("%s;messagewait:no answer failed at step 1: no reading within 60 ms (tried 2 times)" % pick("Run a packet sequence…", "no answer"))
        t.check("asked twice", heard(t), [TEMP, TEMP])
        b("%s;viewwait:running;command:Stop the packet sequence;messagewait:a long wait failed at step 1: stopped" % pick("Run a packet sequence…", "long"))
        t.check("stopped before it sent", heard(t), [])
        b("command:Close the tab;settle;frame;frame")
        t.check("its tab closed, the port is let go of", "the packets tab's" in " ".join(b("desk")), False)


def test_on_can_and_spi(t):
    # The same on a CAN bus, by can-utils and by python-can, and on SPI, by
    # spidev, by an FTDI cable's package and by a program of one's own.
    kinds = [("bus", CAN, CAN_RUN), ("adapter", CAN, CAN_RUN), ("flash", SPI, SPI_RUN), ("cable", SPI, SPI_RUN), ("own", SPI, SPI_RUN)]
    p = project(t, BUSES % (",\n".join(k % {"l": l} for l, k, _ in kinds), ",\n".join(r % {"l": l} for l, _, r in kinds)))
    b = t.blit(p + "/main.c", size="1200x1100")
    b("workdir:%s" % p)
    asked = "can 7E0 0322f190"
    spi = ["spi 9f000000", "spi 0500", "spi 0500"]
    for link, steps, want in (
        ("bus", "1 step", [asked]),
        ("adapter", "1 step", ["can slcan /dev/ttyACM9 500000", asked]),
        ("flash", "2 steps", ["spidev 0.1 2000000 Hz mode 3", spi[0], "spidev 0.1 2000000 Hz mode 3", spi[1], "spidev 0.1 2000000 Hz mode 3", spi[2]]),
        ("cable", "2 steps", ["ftdi://ftdi:232h/1 cs 1 6000000 Hz mode 0", spi[0], "ftdi://ftdi:232h/1 cs 1 6000000 Hz mode 0", spi[1], "ftdi://ftdi:232h/1 cs 1 6000000 Hz mode 0", spi[2]]),
        ("own", "2 steps", spi),
    ):
        t.write("log.busy", "1")
        out = b("%s;messagewait:%s passed: %s;settle;frame;docdump:120" % (pick("Run a packet sequence…", link), link, steps))
        t.check(link + ": what reached the device", heard(t), want)
        if link in ("bus", "adapter"):
            got = words(out)
            t.check(link + ": the reply, among the bus's other frames", ("← %s 7E8 06 62 F1 90 57 56 57 vin %s" % (link, link) in got, "← %s 123 01 02" % link in got), (True, True))
            t.check(link + ": what was sent is not taken for a reply", "← %s 7E0" % link in got, False)


def test_a_missing_tool_is_named(t):
    # No Python package, no can-utils, no program of that name; no file yet.
    p = project(t, BUSES % (",\n".join([SPI % {"l": "flash"}, SPI % {"l": "own"}, CAN % {"l": "bus"}]), ",\n".join([SPI_RUN % {"l": "flash"}, SPI_RUN % {"l": "own"}, CAN_RUN % {"l": "bus"}])))
    t.write("none/spidev.py", "raise ImportError('none here')\n")
    t.env["PYTHONPATH"] = t.path("none")
    os.remove(t.path("bin/my-spi"))
    os.remove(t.path("bin/candump"))
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" candump cansend my-spi', "sh", t.here, t.path("rest")], check=True)
    t.env["PATH"] = t.path("rest")
    b = t.blit(p + "/main.c")
    b("workdir:%s;%s;messagewait:python3 has no spidev (pip install spidev)" % (p, pick("Run a packet sequence…", "flash")))
    b("%s;messagewait:my-spi is not installed" % pick("Run a packet sequence…", "own"))
    b("%s;messagewait:candump is not installed" % pick("Run a packet sequence…", "bus"))
    t.check("nothing reached a device", heard(t), [])
    os.remove(p + "/.blit/packets.json")
    b("command:Close the tab;settle;command:Build and send packets;settle;frame;key:Return;messagewait:Say your packets here;settle;frame")
    with open(p + "/.blit/packets.json") as f:
        t.check("one to begin with written", '"both sensors"' in f.read(), True)


def test_a_folder_not_trusted(t):
    # What its file has run waits until the user trusts the folder.
    p = project(t, BUSES % (SPI % {"l": "own"}, SPI_RUN % {"l": "own"}))
    b = t.blit(p + "/main.c", env={"BLIT_TRUST_PROJECTS": "1"})
    b("workdir:%s;%s;messagewait:own: its command is run only in a folder you trust" % (p, pick("Run a packet sequence…", "own")))
    t.check("not run", heard(t), [])


def test_bus_timing(t):
    # A clock and a rate asked, the dividers with their error; a row chosen;
    # the clock from CubeMX's file; a peripheral of the project's own.
    p = project(t, None)
    t.write("proj/board.ioc", "Mcu.Family=STM32F4\nRCC.APB2Freq_Value=84000000\nRCC.APB1Freq_Value=42000000\n")
    b = t.blit(p + "/main.c", size="1300x900")
    got = words(b("workdir:%s;%s;settle;frame;key:cmd+a;text:16MHz 115200;key:Return;settle;frame;docdump:40" % (p, pick("Work out a bus's timing…", "ATmega USART"))))
    t.check("the data sheet's: 2.1 %, and -3.5 %", [x in got for x in ("▸ 117.647 kbit/s +2.12 % 17 U2X = 1", "111.111 kbit/s -3.55 % 9 U2X = 0", "UBRRn 16 (0x10)")], [True] * 3)
    t.check("said, that it is far off", "over 2 % off" in got, True)
    got = words(b("key:Down;key:Return;settle;frame;docdump:40"))
    t.check("the other row's registers", "▸ 111.111 kbit/s -3.55 %" in got and "UBRRn 8" in got, True)
    got = words(b("key:r;settle;frame;key:cmd+a;text:16MHz 9600;key:Return;settle;frame;docdump:40"))
    t.check("another rate", "9.61538 kbit/s +0.16 %" in got, True)
    # SPI's rate is a ceiling: a slower divider rather than a nearer one that is too fast, and none where none is slow enough.
    got = words(b("key:o;settle;frame;text:ATmega SPI;settle;frame;key:Return;settle;frame;key:cmd+a;text:16MHz 450k;key:Return;settle;frame;docdump:40"))
    t.check("SPI: under its ceiling", ("at most 450 kbit/s from 16 MHz" in got, "▸ 250 kbit/s -44.44 %" in got, "500 kbit/s" in got), (True, True, False))
    got = words(b("key:r;settle;frame;key:cmd+a;text:16MHz 1k;key:Return;settle;frame;docdump:40"))
    t.check("SPI: none slow enough, and the closest said", ("▸" in got, "closest: 125 kbit/s (n = 128), too fast: not chosen" in got), (False, True))
    # A divider said to be 0 is checked, not worked out as if it were left out.
    got = words(b("key:o;settle;frame;text:ATmega TWI;settle;frame;key:Return;settle;frame;key:cmd+a;text:16MHz 400k pre=1 n=0;key:Return;settle;frame;docdump:40"))
    t.check("I2C: a count of 0 kept", ("▸ 1 Mbit/s +150.00 % 1 0 500 ns 500 ns !" in got, "TWBR 0 TWPS 0" in got), (True, True))
    got = words(b("key:r;settle;frame;key:cmd+a;text:16MHz 400k pre=0 n=72;key:Return;settle;frame;docdump:40"))
    t.check("and a prescaler of 0 refused", ("▸" in got, "! pre = 0 is none it can be (1 to 64, not all)" in got), (False, True))
    got = words(b("key:o;settle;frame;text:bxCAN;settle;frame;key:Return;settle;frame;key:Return;settle;frame;docdump:40"))
    t.check("CAN, its clock from CubeMX's file", ("500 kbit/s from 42 MHz (PCLK1)" in got, "▸ 500 kbit/s 0 %" in got), (True, True))
    t.write("proj/.blit/bus-timing.json", '{"units": [{"name": "my SoC", "bus": "uart", "clock": "sys_clk", "hz": 50000000, "modes": [{"n": {"from": 1, "to": 65536}, "set": {"DIV": "n - 1"}}]}]}')
    got = words(b("%s;settle;frame;key:Return;settle;frame;docdump:40" % pick("Work out a bus's timing…", "my SoC")))
    t.check("one of the project's own", ("115.2 kbit/s from 50 MHz (sys_clk)" in got, "DIV 433 (0x1B1)" in got), (True, True))

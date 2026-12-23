"""A simulated device for tests/drive/packets.py, reached by a serial port, a
CAN bus and SPI: never a real one. What reaches it is written to the file
$FAKE_BUS_LOG names, a line each; what it holds is beside that file.

    sensor.py serial PATH        a pseudo-terminal it answers on, linked at PATH
    sensor.py candump -L BUS     what candump prints of a bus
    sensor.py cansend BUS FRAME  a frame sent on it, which the device may answer
    sensor.py spi HEX            one SPI transfer, for a program of one's own

spidev.py, can.py and pyftdi/ here are the Python packages of those names, as
far as blit uses them, with this device at their far end.
"""

import os
import sys
import time

LOG = os.environ["FAKE_BUS_LOG"]


def log(line):
    with open(LOG, "a") as f:
        f.write(line + "\n")


def modbus(data):
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = crc >> 1 ^ 0xA001 if crc & 1 else crc >> 1
    return crc.to_bytes(2, "little")


def times(name):
    """How often this is still to be so ($FAKE_BUS_LOG.NAME: a number), one less after."""
    try:
        with open(LOG + "." + name) as f:
            n = int(f.read())
    except OSError:
        return 0
    if n:
        with open(LOG + "." + name, "w") as f:
            f.write(str(n - 1))
    return n


def serial_answer(got):
    """The answer to one whole request: AA 55, length, 1, the sensor, CRC-16/MODBUS."""
    log("serial " + got.hex())
    if got[:2] != b"\xaa\x55" or modbus(got[2:-2]) != got[-2:] or times("deaf"):
        return b""
    value = {0: 215, 1: 33}[got[4]]
    body = bytes([4, 0x81, 1 if times("busy") else 0]) + value.to_bytes(2, "little")
    return b"\xaa\x55" + body + modbus(body)


def can_answer(id, data):
    """An ECU's: the first bytes of its VIN, by a UDS read."""
    log("can %X %s" % (id, data.hex()))
    if id == 0x7E0 and data == bytes([3, 0x22, 0xF1, 0x90]):
        return [(0x123, b"\x01\x02"), (0x7E8, b"\x06\x62\xf1\x90WVW")]
    return []


def spi(data):
    """A flash's: its JEDEC id, and a status that is busy for a while."""
    log("spi " + data.hex())
    if data[0] == 0x9F:
        return (b"\xff\xef\x40\x18" + b"\xff" * len(data))[: len(data)]
    if data[0] == 5:
        return b"\xff" + bytes([1 if times("busy") else 0]) * (len(data) - 1)
    return b"\xff" * len(data)


def serial(path):
    import pty
    import tty

    far, near = pty.openpty()
    tty.setraw(near)
    os.symlink(os.ttyname(near), path + ".new")
    os.rename(path + ".new", path)
    got = b""
    while True:
        got += os.read(far, 4096)
        while len(got) >= 3 and len(got) >= got[2] + 5:
            one, got = got[: got[2] + 5], got[got[2] + 5 :]
            answer = serial_answer(one)
            if answer:  # (in two pieces, with a word of its own before it)
                os.write(far, b"ok\r\n" + answer[:4])
                time.sleep(0.005)
                os.write(far, answer[4:])


def main(argv):
    bus = LOG + ".bus"
    if argv[0] == "serial":
        return serial(argv[1])
    if argv[0] == "spi":
        return print(spi(bytes.fromhex(argv[1])).hex(" "))
    if argv[0] == "cansend":
        id, data = argv[2].split("#", 1)
        data = bytes.fromhex(data)
        frames = [(int(id, 16), data)] + can_answer(int(id, 16), data)
        with open(bus, "a") as f:
            f.write("".join("(%.6f) %s %03X#%s\n" % (time.time(), argv[1], i, d.hex().upper()) for i, d in frames))
        return None
    with open(bus, "a+") as f:  # (candump)
        f.seek(0, 2)
        while True:
            line = f.readline()
            if line:
                print(line, end="", flush=True)
            else:
                time.sleep(0.005)


if __name__ == "__main__":
    main(sys.argv[1:])

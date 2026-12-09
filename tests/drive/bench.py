"""Board and bench tools beside the firmware (ESP32, STM32 and RP): an
ESP32's partition table and NVS (src/appesp.cpp), through a stand-in for
esptool that writes an NVS image built here in nvs_flash's layout.
"""

import os
import re
import struct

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
    t.check("the count", "4 partitions, 4124 KB of a 4 MB flash, 1 with a problem." in got, True)
    out = t.once("workdir:%s;frame;command:Read the NVS from the board (ESP-IDF);buildwait;wait:300;frame;docdump:40" % p, p + "/main/main.c")
    got = " / ".join(l for l in out if "|" in l or "keys" in l)
    t.check("the NVS's keys", "| wifi | ssid | str | lab-net |" in got and "| wifi | retries | u8 | 5 |" in got, True)
    with open(t.path("log")) as f:
        log = f.read()
    t.check("esptool told to read the nvs partition", re.sub(r" /\S*/nvs/nvs.bin", " CACHE/nvs.bin", log.strip()), "esptool --chip esp32s3 read_flash 0x9000 0x6000 CACHE/nvs.bin")

"""A board's flash for the tools that read one, from a file (tests/drive/flashdump.py):

    fakeflash.py TOOL IMAGE BASE ARGS...

IMAGE's bytes are what a chip has from BASE on; TOOL (probe-rs, openocd or
esptool) is asked with ARGS as blit gives them, and prints the words, or
writes the file, as the real one does. A read is a line in $LOG."""

import os
import re
import struct
import sys


def words(at, data, a_line, start):
    ws = struct.unpack("<%dI" % (len(data) // 4), data)
    for i in range(0, len(ws), a_line):
        print(start(at + 4 * i) + " ".join("%08x" % w for w in ws[i:i + a_line]))


def main():
    tool, image, base, args = sys.argv[1], sys.argv[2], int(sys.argv[3], 0), sys.argv[4:]
    if tool == "esptool":
        i = args.index("read_flash")
        at, size = int(args[i + 1], 0), int(args[i + 2], 0)
    elif tool == "openocd":
        m = re.search(r"\bmdw (0x[0-9a-f]+) (\d+)", " ".join(args))
        at, size = int(m[1], 16), 4 * int(m[2])
    else:
        i = args.index("b32")
        at, size = int(args[i + 1], 16), 4 * int(args[i + 2])
    with open(os.environ["LOG"], "a") as f:
        f.write("%s 0x%x %d\n" % (tool, at, size))
    try:
        with open(image, "rb") as f:
            f.seek(at - base)
            data = f.read(size)
    except OSError:
        print("Error: the chip does not answer")
        return 1
    data += b"\xff" * (size - len(data))
    if tool == "esptool":
        with open(args[-1], "wb") as f:
            f.write(data)
    elif tool == "openocd":
        words(at, data, 8, lambda a: "0x%08x: " % a)
    else:
        words(at, data, len(data), lambda a: "")
    return 0


if __name__ == "__main__":
    sys.exit(main())

"""A stand-in for picotool 2.3.1's save and load, over a file that is the
flash (its first byte 0x10000000's): its options taken in the order the real
one takes them, and refused in its words out of it, as it answered with a
Pico on the bench. Usage: fakepicotool.py FLASH LOG ARGS..."""
import sys


def main(flash, log, args):
    with open(log, "a") as f:
        f.write(" ".join(["picotool"] + args) + "\n")
    verb, rest = args[0], args[1:]
    if verb not in ("save", "load"):
        return 0

    def refuse(what):
        sys.stderr.write("ERROR: unexpected option: %s\n" % what)
        return 255

    span = file = None
    at, order = 0, 0  # (order: what may still come: 0 all, 1 after the file, 2 after the board's options)
    i = 0
    while i < len(rest):
        a = rest[i]
        if a in ("--ser", "-f"):
            order = 2
            i += 2 if a == "--ser" else 1
        elif order == 2:
            return refuse(a)
        elif a == "-r" and verb == "save" and order == 0:
            span = int(rest[i + 1], 16), int(rest[i + 2], 16)
            i += 3
        elif a == "-v" and order == 0:
            i += 1
        elif a == "-t" and order == 1:
            i += 2
        elif a == "-o" and verb == "load" and order == 1:
            at = int(rest[i + 1], 16)
            i += 2
        elif a.startswith("-"):
            return refuse(a)
        else:
            file, order = a, 1
            i += 1
    with open(flash, "rb") as f:
        held = bytearray(f.read())
    if verb == "save":
        with open(file, "wb") as f:
            f.write(held[span[0] - 0x10000000 : span[1] - 0x10000000])
    else:
        with open(file, "rb") as f:
            new = f.read()
        held[at - 0x10000000 : at - 0x10000000 + len(new)] = new
        with open(flash, "wb") as f:
            f.write(held)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], sys.argv[2], sys.argv[3:]))

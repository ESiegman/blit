#!/usr/bin/env python3
"""A board in a comparison's tests: QEMU's gdb server behind this one, which
has what it reads of the memory changed on the way: a register that differs,
planted, whatever the program does.

  proxy.py [--plant ADDRESS=XOR]... -- QEMU...

Prints the port it listens on; ends as its client goes.
"""
import signal
import socket
import subprocess
import sys
import threading
import time


def packets(sock):
    """What comes over a connection: whole packets, and what is not one."""
    data = b""
    while True:
        try:
            more = sock.recv(65536)
        except OSError:
            return
        if not more:
            return
        data += more
        while data:
            if data[:1] != b"$":
                yield data[:1]
                data = data[1:]
                continue
            end = data.find(b"#")
            if end < 0 or len(data) < end + 3:
                break
            yield data[: end + 3]
            data = data[end + 3 :]


def main():
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))  # (QEMU is ended on the way out)
    args = sys.argv[1:]
    cut = args.index("--")
    plants = dict((int(a, 0), int(x, 0)) for a, x in (p.split("=") for p in args[:cut] if p != "--plant"))
    free = socket.create_server(("127.0.0.1", 0))
    port = free.getsockname()[1]
    free.close()
    qemu = subprocess.Popen([*args[cut + 1 :], "-S", "-gdb", "tcp:127.0.0.1:%d" % port], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL)
    server = socket.create_server(("127.0.0.1", 0))
    print(server.getsockname()[1], flush=True)
    try:
        client, _ = server.accept()
        for _ in range(200):
            try:
                board = socket.create_connection(("127.0.0.1", port))
                break
            except OSError:
                time.sleep(0.05)
        for s in (client, board):
            s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        asked = [None]  # the memory being read: its address

        def back():
            for p in packets(board):
                if p[:1] == b"$" and asked[0] is not None and not p.startswith(b"$E"):
                    try:
                        b = bytearray.fromhex(p[1:-3].decode())
                    except ValueError:
                        b = None
                    if b:
                        for at, bits in plants.items():
                            for i in range(4):
                                if 0 <= at + i - asked[0] < len(b):
                                    b[at + i - asked[0]] ^= bits >> (8 * i) & 0xFF
                        text = bytes(b).hex().encode()
                        p = b"$%s#%02x" % (text, sum(text) & 0xFF)
                try:
                    client.sendall(p)
                except OSError:
                    return
            client.close()

        threading.Thread(target=back, daemon=True).start()
        for p in packets(client):
            if p[:1] == b"$":
                asked[0] = int(p[2:].split(b",")[0], 16) if p[1:2] == b"m" else None
            board.sendall(p)
        board.close()
    finally:
        qemu.kill()
        qemu.wait()


if __name__ == "__main__":
    main()

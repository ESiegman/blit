#!/usr/bin/env python3
# Two boards and an instrument on a bench, for the tests (tests/drive/hwtests.py).
# Each board is a pseudo-terminal linked where a USB serial port's node would
# be, whose firmware prints "NAME booted" when it starts and answers "ping" with
# "pong NAME" and "sleep" with nothing at all; the instrument is a SCPI supply
# on a socket of 127.0.0.1, 3.3 V and 1.2 mA. All that comes to any of them is
# added to LOG ("NAME heard ping", "supply heard OUTP ON"). Told what to do
# through the fifo CTL, a line at a time: "boot NAME" (its flash tool's
# stand-in, once it has reset it), "say NAME TEXT", "quit".
#
#   tests/fake-bench.py LOG CTL SCPI_PORT_FILE NAME=LINK...
import os
import pty
import select
import socket
import sys
import tty

log, ctl, port_file = sys.argv[1:4]


def heard(line):
    with open(log, "a") as f:
        f.write(line + "\n")


boards = {}
for word in sys.argv[4:]:
    name, link = word.split("=", 1)
    master, slave = pty.openpty()
    tty.setraw(slave)
    os.symlink(os.ttyname(slave), link)
    boards[name] = [master, slave, b""]
door = socket.create_server(("127.0.0.1", 0))
with open(port_file + ".new", "w") as f:
    f.write(str(door.getsockname()[1]))
orders = os.open(ctl, os.O_RDWR | os.O_NONBLOCK)
os.rename(port_file + ".new", port_file)
clients = {}
told = b""


def scpi(command):
    heard("supply heard " + command)
    return {"*IDN?": "blit,fake supply,1,1", "MEAS:VOLT?": "3.301", "MEAS:CURR?": "0.0012"}.get(command)


while True:
    ready = select.select([b[0] for b in boards.values()] + [door, orders] + list(clients), [], [])[0]
    for name, b in boards.items():
        if b[0] not in ready:
            continue
        b[2] += os.read(b[0], 4096)
        while b"\n" in b[2]:
            line, b[2] = b[2].split(b"\n", 1)
            line = line.decode("utf-8", "replace").rstrip("\r")
            heard(name + " heard " + line)
            if line == "ping":
                os.write(b[0], b"pong %s\r\n" % name.encode())
    if door in ready:
        clients[door.accept()[0]] = b""
    for c in list(clients):
        if c not in ready:
            continue
        got = c.recv(4096)
        if not got:
            clients.pop(c)
            c.close()
            continue
        clients[c] += got
        while b"\n" in clients[c]:
            line, clients[c] = clients[c].split(b"\n", 1)
            answer = scpi(line.decode().strip())
            if answer:
                c.sendall(answer.encode() + b"\n")
    if orders in ready:
        told += os.read(orders, 4096)
        while b"\n" in told:
            line, told = told.split(b"\n", 1)
            words = line.decode().split(" ", 2)
            if words[0] == "quit":
                sys.exit(0)
            if words[0] == "boot":
                os.write(boards[words[1]][0], b"%s booted\r\n" % words[1].encode())
            if words[0] == "say":
                os.write(boards[words[1]][0], words[2].encode() + b"\r\n")

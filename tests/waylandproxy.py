"""Between a Wayland client and its compositor, on a socket of its own: all
that either says passed on, but for the globals named, which the client does
not hear of.

tests/framerate.py runs blit through it. Hidden there is
wp_commit_timing_manager_v1, which Mesa 26 and a headless Weston or Mutter
do not agree on: any Vulkan program (vkcube too) then has a third of its
frames shown some 50 ms late, or stops.
"""

import array
import os
import selectors
import socket
import struct
import threading


class Proxy:
    def __init__(self, server, path, hide=()):
        self.server, self.path = server, path
        self.hide = [h.encode() + b"\0" for h in hide]
        self.listener = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.listener.bind(path)
        self.listener.listen(4)
        threading.Thread(target=self._accept, daemon=True).start()

    def close(self):
        self.listener.close()
        os.unlink(self.path)

    def _accept(self):
        while True:
            try:
                client, _ = self.listener.accept()
            except OSError:
                return
            threading.Thread(target=self._pass, args=(client,), daemon=True).start()

    def _pass(self, client):
        up = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        up.connect(self.server)
        left = b""  # (of the compositor's words, the start of a message not whole yet)
        with selectors.DefaultSelector() as sel, client, up:
            sel.register(client, selectors.EVENT_READ, up)
            sel.register(up, selectors.EVENT_READ, client)
            while True:
                for key, _ in sel.select():
                    try:
                        data, fds = receive(key.fileobj)
                        if not data:
                            return
                        if key.fileobj is up:
                            data, left = self._read(left + data)
                        send(key.data, data, fds)
                    except OSError:
                        return

    def _read(self, data):
        """The compositor's whole messages in data, those hidden left out, and what is left."""
        out, at = [], 0
        while at + 8 <= len(data):
            _, word = struct.unpack_from("=II", data, at)
            size, opcode = word >> 16, word & 0xFFFF
            if size < 8 or at + size > len(data):
                break
            message = data[at:at + size]
            at += size
            if opcode == 0 and any(h in message for h in self.hide):
                continue
            out.append(message)
        return b"".join(out), data[at:]


def receive(s):
    data, extra, _, _ = s.recvmsg(65536, socket.CMSG_SPACE(28 * 4))
    fds = array.array("i")
    for level, kind, d in extra:
        if level == socket.SOL_SOCKET and kind == socket.SCM_RIGHTS:
            fds.frombytes(d[:len(d) - len(d) % fds.itemsize])
    return data, list(fds)


def send(s, data, fds):
    try:
        if fds and data:
            s = s.dup()
            sent = s.sendmsg([data], [(socket.SOL_SOCKET, socket.SCM_RIGHTS, array.array("i", fds))])
            s.sendall(data[sent:])
            s.close()
        elif data:
            s.sendall(data)
    finally:
        for f in fds:
            os.close(f)

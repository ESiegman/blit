#!/usr/bin/env python3
# Stand-ins for the tools that serve a board's RTT channels and semihosting
# output over TCP (tests/drive/rtt.py), shaped as each tool's own:
#
#   fake-rtt.py openocd ARGS...    OpenOCD 0.12 with its Tcl server (-c 'tcl_port N'):
#       commands end at 0x1a, each answer is the result then 0x1a
#       (src/server/tcl_server.c); `rtt setup ADDR SIZE ID`, `rtt start`
#       (the block is "found" on the START-th try, $FAKE_RTT_FOUND_AT, 3 by
#       default: the program has made it by then), `rtt channels` in
#       src/rtt/tcl.c's shape, `rtt server start PORT CH`: a TCP server for
#       the channel, whose input goes back out as "down CH: TEXT"
#       (OpenOCD writes it to the down-channel; the firmware here echoes).
#   fake-rtt.py jlink ARGS...      SEGGER's GDB server's RTT telnet port
#       (-RTTTelnetPort P): channel 0, or the one a
#       "$$SEGGER_TELNET_ConfigStr=RTTCh;N$$" sent in the first 100 ms asks for.
#   fake-rtt.py pyocd ARGS...      pyOCD's gdb server with an `rtt` config
#       (--config FILE): a TCP server per channel listed; -S: semihosting
#       output on the telnet port (-T).
#   fake-rtt.py tcp PORT           a channel's server alone.
#
# Each channel sends "CH NAME: line K" every 100 ms ($FAKE_RTT_LINES lines,
# 3 by default), then on channel 0 $FAKE_RTT_THEN if set (a crash dump's
# text, with \n), once to each client; what a client sends comes back as "down CH: ...".
# $FAKE_RTT_TAG, if set, goes before each line (which board's it is).
# A channel named "defmt" sends the bytes of $FAKE_RTT_FRAMES instead, if set
# (defmt's frames, as tests/rtt/defmt-qemu.elf wrote them on QEMU).
# $FAKE_RTT_NO_SETUP, if set: an OpenOCD whose rtt has only its server
# (Espressif's, v0.12.0-esp32-20260831), answering setup, start and
# channels with that usage, as it did on the owner's ESP32-S3.
# $FAKE_RTT_HOLD, if set: the lines sent only once that file is there (a
# test that must be ready for the first, as a log started before it).
# $FAKE_RTT_SERVE_HOLD, if set: OpenOCD's `rtt server start` answered (its
# server started) only once that file is there, 10 s at most (a test that
# looks at what blit does while it waits for the servers).
# OpenOCD's SWO (`[lindex [tpiu names] 0] configure -protocol uart -output
# :PORT ...` among its -c words, after init): a TCP server on PORT that
# sends each client the ITM's packets: sync, "SWO hello" on stimulus port 0
# and "temp 21" on port 2, SysTick entered and exited three times 50 ticks
# apart, three PC samples at $FAKE_SWO_PC (0x08000100 by default), one at
# 0x08000200 and one asleep.
# $FAKE_RTT_SYSVIEW, if set (a file): channel 1 is "SysView", as SEGGER's
# SystemView names its channel, and sends that file's bytes once its host
# has sent the start command (1) down it, as SEGGER_SYSVIEW.c does; the
# commands it got logged ("sysview commands ...").
# $FAKE_RTT_RING, if set ("RATE FOR SIZE"): the firmware's side of channel 0
# too, and OpenOCD's `read_memory ADDR 32 N` (src/target/target.c) of its
# control block: a ring of SIZE bytes, written to in numbered lines, two a
# second, but RATE bytes a second for FOR seconds, 2 s after its client
# came; read, up to 1024 bytes ten times a second (src/rtt/rtt.c), into the
# channel's server. A line with no room is skipped, as SEGGER_RTT.c does in
# its default mode, and at the end "ring skipped N bytes" logged. The block
# is 16 bytes into the memory `rtt setup` names.
# $FAKE_SWO_OVERFLOWS, if set (N): N of the ITM's overflow packets after the
# rest of the SWO's bytes, 20 ms apart.
# $FAKE_RTT_LOG, if set, gets a line for each command, connection and
# config string, for the tests to read.
import os
import re
import select
import signal
import socket
import sys
import threading
import time

LOG = os.environ.get("FAKE_RTT_LOG")
SYSVIEW = os.environ.get("FAKE_RTT_SYSVIEW")
NAMES = {0: "Terminal", 1: "SysView" if SYSVIEW else "defmt", 2: "Trace"}
LINES = int(os.environ.get("FAKE_RTT_LINES", "3"))
HOLD = os.environ.get("FAKE_RTT_HOLD")  # (a file: the lines sent once it is there, 10 s at most)
SERVE_HOLD = os.environ.get("FAKE_RTT_SERVE_HOLD")  # (a file: OpenOCD's servers started once it is there, 10 s at most)
THEN = os.environ.get("FAKE_RTT_THEN", "").replace("\\n", "\n")
FOUND_AT = int(os.environ.get("FAKE_RTT_FOUND_AT", "3"))
UP = int(os.environ.get("FAKE_RTT_UP", "2"))
FRAMES = os.environ.get("FAKE_RTT_FRAMES")
NO_SETUP = os.environ.get("FAKE_RTT_NO_SETUP")  # (an OpenOCD whose rtt has only its server, as Espressif's: each of setup, start, channels answered with its usage)
TAG = os.environ.get("FAKE_RTT_TAG", "").encode()  # (before each line: which board's it is)


RING = os.environ.get("FAKE_RTT_RING")
SWO_OVERFLOWS = int(os.environ.get("FAKE_SWO_OVERFLOWS", "0"))


class Ring:
    """Channel 0's up-buffer: its firmware and its reader played by the clock."""

    def __init__(self, rate, for_s, size):
        self.rate, self.for_s, self.size = rate, for_s, size
        self.wr = self.rd = self.n = self.skipped = 0
        self.data = bytearray(size)
        self.mu = threading.Lock()

    def block(self, up):
        with self.mu:
            b = b"SEGGER RTT".ljust(16, b"\0") + up.to_bytes(4, "little") + (1).to_bytes(4, "little")
            for v in (0x08001000, 0x20001000, self.size, self.wr, self.rd, 0):
                b += v.to_bytes(4, "little")
            for _ in range(up - 1):
                for v in (0x08001010, 0x20002000, 1024, 0, 0, 0):
                    b += v.to_bytes(4, "little")
            return b

    def write(self):
        self.n += 1
        line = b"sample %06d: 21.5 C, 1013 hPa, 40 %%\r\n" % self.n
        with self.mu:
            if (self.rd - self.wr - 1) % self.size < len(line):
                self.skipped += len(line)
            else:
                for c in line:
                    self.data[self.wr] = c
                    self.wr = (self.wr + 1) % self.size
        return len(line)

    def read(self):
        with self.mu:
            n = min((self.wr - self.rd) % self.size, 1024)
            out = bytes(self.data[(self.rd + i) % self.size] for i in range(n))
            self.rd = (self.rd + n) % self.size
        return out

    def run(self, client):
        start = time.time()
        due, read, told = start, start, False
        while True:
            now = time.time()
            fast = 2 <= now - start < 2 + self.for_s
            if now - start >= 2 + self.for_s and not told:
                told = True
                log("ring skipped %d bytes" % self.skipped)
            while due <= now:
                due += self.write() / self.rate if fast else 0.5
            if read <= now:
                read += 0.1
                client.sendall(self.read())
            time.sleep(0.001)


ring = Ring(*[int(x) for x in RING.split()]) if RING else None


def log(text):
    if LOG:
        with open(LOG, "a") as f:
            f.write(text + "\n")


LISTENING = []


def listen(port):
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("127.0.0.1", port))
    s.listen(4)
    LISTENING.append(s)
    return s


def stopped(*_):
    # Told to stop (SIGTERM, the suites' stop): the ports closed first, then
    # the connections, as a server that has gone. (Ended by the signal alone,
    # the kernel could close a connection while its port still took the next:
    # a client trying again at once got in, and was dropped a moment later,
    # a second gap the suites did not expect: rtt's server_gone_and_back.)
    for s in LISTENING:
        try:
            s.shutdown(socket.SHUT_RDWR)  # (stops it listening, though a thread waits in accept on it)
        except OSError:
            pass
        s.close()
    os._exit(0)


signal.signal(signal.SIGTERM, stopped)


def channel_client(c, ch, choose=False):
    # (J-Link: 100 ms for a config string choosing another channel.)
    if choose:
        c.setblocking(False)
        got = b""
        end = time.time() + 0.1
        while time.time() < end:
            r, _, _ = select.select([c], [], [], 0.02)
            if r:
                d = c.recv(256)
                if not d:
                    break
                got += d
        m = re.search(rb"\$\$SEGGER_TELNET_ConfigStr=RTTCh;(\d+)\$\$", got)
        if m:
            ch = int(m.group(1))
            log("config RTTCh;%d" % ch)
        c.setblocking(True)
    name = NAMES.get(ch, "ch%d" % ch)

    started = threading.Event()

    def reader():  # (a line at a time: what was typed, up to its Return)
        got = b""
        while True:
            try:
                d = c.recv(4096)
            except OSError:
                return
            if not d:
                return
            if name == "SysView":  # (SystemView's host commands, bytes)
                log("sysview commands %s" % " ".join(str(b) for b in d))
                if 1 in d:
                    started.set()
                continue
            got += d
            while b"\n" in got or b"\r" in got:
                cut = min(i for i in (got.find(b"\n"), got.find(b"\r")) if i >= 0)
                line, got = got[:cut + 1], got[cut + 1:]
                log("down %d: %r" % (ch, line))
                try:
                    c.sendall(b"down %d: %s\r\n" % (ch, line.strip()))
                except OSError:
                    return

    threading.Thread(target=reader, daemon=True).start()
    try:
        if ring and ch == 0:
            ring.run(c)
        if name == "SysView":
            started.wait(10)
            c.sendall(open(SYSVIEW, "rb").read())
            while True:
                time.sleep(1)
        if FRAMES and name == "defmt":  # (a defmt channel's frames, as a firmware sent them)
            c.sendall(open(FRAMES, "rb").read())
            while True:
                time.sleep(1)
        end = time.time() + 10
        while HOLD and not os.path.exists(HOLD) and time.time() < end:
            time.sleep(0.02)
        for k in range(1, LINES + 1):
            c.sendall(b"%s%d %s: line %d\r\n" % (TAG + b" " if TAG else b"", ch, name.encode(), k))
            time.sleep(0.1)
        if THEN and ch == 0:
            c.sendall(THEN.encode())
        while True:
            time.sleep(1)
    except OSError:
        pass


def channel_server(port, ch, choose=False):
    s = listen(port)
    log("rtt server %d channel %d" % (port, ch))

    def loop():
        while True:
            c, _ = s.accept()
            log("connected %d" % port)
            threading.Thread(target=channel_client, args=(c, ch, choose), daemon=True).start()

    threading.Thread(target=loop, daemon=True).start()


def arg_after(argv, flag):
    for i, a in enumerate(argv[:-1]):
        if a == flag:
            return argv[i + 1]
    return None


def swo_bytes():
    out = bytes([0, 0, 0, 0, 0, 0x80])
    for c in b"SWO hello\n":
        out += bytes([0x01, c])
    for c in b"temp 21\n":
        out += bytes([0x11, c])
    for _ in range(3):
        out += bytes([0x0E, 0x0F, 0x10, 0xC0, 50, 0x0E, 0x0F, 0x20])
    pc = int(os.environ.get("FAKE_SWO_PC", "0x08000100"), 0)
    for v in (pc, pc, pc, 0x08000200):
        out += bytes([0x17]) + v.to_bytes(4, "little")
    return out + bytes([0x15, 0x00])


def swo_server(port):
    s = listen(port)
    log("swo server %d" % port)

    def loop():
        while True:
            c, _ = s.accept()
            log("swo connected %d" % port)
            c.sendall(swo_bytes())
            for _ in range(SWO_OVERFLOWS):
                time.sleep(0.02)
                c.sendall(bytes([0x70]))

    threading.Thread(target=loop, daemon=True).start()


def openocd(argv):
    port = None
    for i, a in enumerate(argv):
        m = re.match(r"tcl_port (\d+)", a)
        if m:
            port = int(m.group(1))
        m = re.search(r"configure -protocol uart -output :(\d+)", a)
        if m:
            swo_server(int(m.group(1)))
            if os.environ.get("FAKE_SWO_REFUSED"):
                sys.stderr.write("Error: Error!\nblit-swo: not enabled\n")
                sys.stderr.flush()
    if port is None:
        sys.exit("fake openocd: no tcl_port")
    log("openocd " + " ".join(argv))
    s = listen(port)
    state = {"tries": 0, "setup": None}

    # What a command answers is logged too, and gdb is sent the log: too much of
    # it, and the real one drops gdb (live_tcl_ask, src/editor/livewatch.cpp).
    # So blit's reads come with the log quiet, and its level is put back after.
    hush = "set blit_l [lindex [debug_level] end]; if {$blit_l > -2} {set blit_d $blit_l}; debug_level -2; "

    def answer(cmd, quiet=False):
        if cmd == "debug_level $blit_d; list":
            return ""
        if cmd.startswith(hush):
            m = re.fullmatch(r"catch \{(.*)\}; debug_level \$blit_d; list", cmd[len(hush):])
            return answer(m.group(1), True) and "" if m else answer(cmd[len(hush):], True)
        if cmd.startswith(("read_memory", "rtt start")) and not quiet:
            log("tcl not quiet: " + cmd)
        m = re.fullmatch(r'catch \{(.*)\} blit_r; set blit_r "blit: \$blit_r"', cmd)  # (live_tcl_ask, src/editor/livewatch.cpp)
        if m:
            return "blit: " + answer(m.group(1), quiet)
        if not cmd.startswith("read_memory"):  # (some hundred a second)
            log("tcl " + cmd)
        w = cmd.split()
        if NO_SETUP and w[:2] in (["rtt", "setup"], ["rtt", "start"], ["rtt", "channels"]):
            return "rtt\n  rtt server\n    rtt server start <port> <channel> [message]\n    rtt server stop <port>"
        if w[:2] == ["rtt", "setup"]:
            state["setup"] = w[2]
            return ""
        if w[:2] == ["rtt", "start"]:
            state["tries"] += 1
            return "" if state["tries"] >= FOUND_AT else ""
        if w[:2] == ["rtt", "channels"]:
            if state["tries"] < FOUND_AT or not state["setup"]:
                return "rtt: Control block not available\n"
            out = "Channels: up=%d, down=1\nUp-channels:\n" % UP
            for k in range(UP):
                out += "%d: %s 1024 2\n" % (k, NAMES.get(k, "ch%d" % k))
            return out + "Down-channels:\n0: Terminal 16 0\n"
        if w[:3] == ["rtt", "server", "start"]:
            end = time.time() + 10
            while SERVE_HOLD and not os.path.exists(SERVE_HOLD) and time.time() < end:
                time.sleep(0.02)
            try:
                channel_server(int(w[3]), int(w[4]))
            except OSError:  # (another program has the port: OpenOCD's add_service fails, src/server/server.c)
                log("rtt server %s busy" % w[3])
                return "couldn't bind rtt to socket on port %s: Address already in use" % w[3]
            return ""
        if ring and w[:1] == ["read_memory"]:
            at, n = int(w[1], 0) - int(state["setup"] or "0", 0), int(w[3])
            b = (bytes(16) + ring.block(UP)).ljust(4096, b"\0")[at:at + 4 * n]
            return " ".join("0x%08x" % int.from_bytes(b[i:i + 4], "little") for i in range(0, len(b), 4))
        return "invalid command name \"%s\"" % w[0]

    while True:
        c, _ = s.accept()
        log("tcl connected")
        buf = b""
        while True:
            d = c.recv(4096)
            if not d:
                break
            buf += d
            while b"\x1a" in buf:
                cmd, buf = buf.split(b"\x1a", 1)
                c.sendall(answer(cmd.decode()).encode() + b"\x1a")


def jlink(argv):
    port = int(arg_after(argv, "-RTTTelnetPort") or 19021)
    log("jlink " + " ".join(argv))
    channel_server(port, 0, choose=True)
    while True:
        time.sleep(1)


def pyocd(argv):
    log("pyocd " + " ".join(argv))
    cfg = arg_after(argv, "--config")
    if cfg:
        text = open(cfg).read()
        log("config " + " ".join(text.split()))
        for num, port in re.findall(r"number: (\d+)\s+mode: server\s+port: (\d+)", text):
            channel_server(int(port), int(num))
    if "-S" in argv:
        semi = int(arg_after(argv, "-T") or 4444)
        s = listen(semi)

        def loop():
            while True:
                c, _ = s.accept()
                log("semihosting connected")
                c.sendall(b"hello from semihosting\r\n")

        threading.Thread(target=loop, daemon=True).start()
    while True:
        time.sleep(1)


def probe_rs(argv):
    # probe-rs 0.32's DAP server on stdio (cmd/dap_server): Content-Length
    # framed JSON; on attach with rttEnabled, a probe-rs-rtt-channel-config
    # event per up-channel (channelNumber, channelName, dataFormat) and its
    # data as probe-rs-rtt-data events only once rttWindowOpened says the
    # client's window is open (server/debugger.rs, core_data.rs); a
    # semihosting stream as a channel numbered from 1024 named "stdout".
    log("probe-rs " + " ".join(argv))
    import json
    out = sys.stdout.buffer
    seq = [1]

    def send(obj):
        obj["seq"] = seq[0]
        seq[0] += 1
        body = json.dumps(obj).encode()
        out.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
        out.flush()

    def event(name, body):
        send({"type": "event", "event": name, "body": body})

    inp = sys.stdin.buffer
    opened = set()
    while True:
        line = inp.readline()
        if not line:
            return
        if not line.lower().startswith(b"content-length:"):
            continue
        n = int(line.split(b":")[1])
        while inp.readline() not in (b"\r\n", b"\n", b""):
            pass
        msg = json.loads(inp.read(n))
        cmd = msg.get("command")
        log("dap " + cmd + " " + json.dumps(msg.get("arguments", {}), sort_keys=True))
        send({"type": "response", "request_seq": msg["seq"], "command": cmd, "success": True, "body": {}})
        if cmd == "initialize":
            event("initialized", {})
        elif cmd == "configurationDone":
            event("probe-rs-rtt-channel-config", {"channelNumber": 0, "channelName": "Terminal", "dataFormat": "String"})
            event("probe-rs-rtt-channel-config", {"channelNumber": 1024, "channelName": "stdout", "dataFormat": "String"})
        elif cmd == "rttWindowOpened":
            ch = msg["arguments"]["channelNumber"]
            if ch not in opened:
                opened.add(ch)
                if ch == 0:
                    for k in range(1, LINES + 1):
                        event("probe-rs-rtt-data", {"channelNumber": 0, "data": "0 Terminal: line %d\n" % k})
                else:
                    event("probe-rs-rtt-data", {"channelNumber": ch, "data": "semihosting through probe-rs\n"})


def main():
    kind, argv = sys.argv[1], sys.argv[2:]
    if kind == "probe-rs":
        probe_rs(argv)
        return
    if kind == "openocd":
        openocd(argv)
    elif kind == "jlink":
        jlink(argv)
    elif kind == "pyocd":
        pyocd(argv)
    elif kind == "tcp":
        channel_server(int(argv[0]), int(argv[1]) if len(argv) > 1 else 0)
        while True:
            time.sleep(1)


main()

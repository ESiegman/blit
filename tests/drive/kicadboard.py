"""A KiCad board beside its sources (src/app/appkicadprobe.cpp): a port of the
Verilog and a pin of the firmware followed over the board to the LED or the
connector, for two kinds of constraint file; its layout and its schematic drawn
with a net or a part lit, chosen by a click, by name, from the sources; and
linked with KiCad, both ways KiCad has. The board is tests/kicad/led, a KiCad 9
project (boardsketch.cpp, kicadpcb.cpp, signalchain.cpp, fwpins.cpp and
kicadlink.cpp have a test of their own, tests/kicadprobe_test.cpp). KiCad
itself is stood in for here: its schematic editor by a port that hears
its packets, its layout editor's API by a socket that keeps a selection.
"""

import os
import re
import shutil
import socket
import struct
import threading
import time

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
FOLLOW = "command:Follow the signal to the board (KiCad);kicadwait;diagramwait;frame;diagramtab"
SHOW = "command:Show the board (KiCad);kicadwait;frame;"
LINK = "command:Link with KiCad;kicadwait:"


def project(t, *leave_out):
    t.init(INIT)
    # (No KiCad of this machine's is found by a test.)
    t.env["KICAD_API_SOCKET"] = t.path("none.sock")
    t.env["BLIT_KICAD_PORTS"] = "%d,%d" % (free_port(), free_port())
    p = t.path("led")
    os.makedirs(p)
    for name in sorted(os.listdir(os.path.join(t.here, "kicad", "led"))):
        if name not in leave_out and not name.endswith(".net"):
            shutil.copy(os.path.join(t.here, "kicad", "led", name), p)
    return p


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def go(t, p, script, front, env=None):
    return t.once("workdir:%s;%s" % (p, script), p + "/" + front, size="1400x900", env=env)


def at(row, col):
    return "lua:blit.set_cursor(%d, %d);frame;" % (row, col)


def boxes(out):
    """The diagram's boxes by what they say, those outlined in amber after a ?."""
    found = re.findall(r'^\| +(?:n\w+)[(\[]+"([^"]*)"[)\]]+(?::::(\w+))?$', "\n".join(out), re.M)
    return [("?" if mark == "warn" else "") + words.replace("<br>", ": ") for words, mark in found]


def boards(out):
    """Each kicaddump's fields, after the project's name."""
    return [line.split(" | ")[1:] for line in out if line.startswith("led | ")]


RTL_LED = ["led: blinky, output", "U1 pin A11: IOT_168, ICE40HX8K-BG121", "/LED_FPGA: 2 pads, 14.2 mm on F.Cu", "R1: 330", "Net-(D1-A): 2 pads, 3.9 mm on F.Cu", "D1: green", "GND: 14 pins"]
FW_LED = ["LED: firmware, GPIO_Output", "U2 pin 11: PA4, STM32G030F6Px", "/LED_MCU: 2 pads, 7.4 mm on F.Cu", "R2: 330", "Net-(D2-A): 2 pads, 2.9 mm on F.Cu", "D2: red", "GND: 14 pins"]


def test_led_from_the_verilog(t):
    """A port followed to its LED: from its declaration, from its constraint, from a module below; and to the connector."""
    p = project(t)
    out = go(t, p, at(5, 18) + FOLLOW + ";key:t;settle;frame;docdump:40", "blinky.v")
    t.check("the port at the cursor", boxes(out), RTL_LED)
    text = "\n".join(out)
    t.check("its table", re.search(r"Through +R1 +330", text) is not None and "blinky.v:5" in text and "blinky.v:5:5" not in text, True)
    t.check("from the constraint's line", boxes(go(t, p, at(2, 1) + FOLLOW, "blinky.pcf")), RTL_LED)
    t.check("to the connector", boxes(go(t, p, at(6, 18) + FOLLOW, "blinky.v"))[-1], "J1 pin 1: HOST")
    out = boxes(go(t, p, at(19, 18) + FOLLOW, "blinky.v"))
    t.check("a port of a module below, out at the top's irq, to the firmware's pin", out,
            ["irq: blinky, output", "U1 pin C9: IOT_172, ICE40HX8K-BG121", "/IRQ: 2 pads, 17.7 mm on F.Cu and B.Cu, 2 vias", "U2 pin 12: PA5, STM32G030F6Px", "FPGA_IRQ: firmware, GPIO_Input"])


def test_led_from_the_firmware(t):
    """A firmware's pin followed to its LED: from its define, from its use, from the .ioc's line, and one with no name of its own."""
    p = project(t)
    t.check("from its define", boxes(go(t, p, at(3, 10) + FOLLOW, "main.h")), FW_LED)
    t.check("from its use", boxes(go(t, p, at(4, 40) + FOLLOW, "main.c")), FW_LED)
    t.check("from the .ioc's label, without the sources", boxes(go(t, project_again(t, "main.h", "main.c"), at(14, 1) + FOLLOW, "led.ioc:14")), FW_LED)
    p = project_again(t)
    t.check("the pin a line uses", boxes(go(t, p, at(5, 34) + FOLLOW, "main.c"))[1], "U2 pin 12: PA5, STM32G030F6Px")


def project_again(t, *leave_out):
    shutil.rmtree(t.path("led"))
    return project(t, *leave_out)


def test_another_vendors_constraints(t):
    """The same with Lattice's .lpf in the .pcf's place; a pin that goes nowhere, one the chip has not."""
    p = project(t, "blinky.pcf")
    with open(p + "/blinky.lpf", "w") as f:
        f.write('LOCATE COMP "led" SITE "A11";\nIOBUF PORT "led" IO_TYPE=LVCMOS33;\nLOCATE COMP "irq" SITE "A10";\n')
    out = boxes(go(t, p, at(5, 18) + FOLLOW, "blinky.v"))
    t.check("the LED", out[:3], ["led: blinky, output, LVCMOS33", *RTL_LED[1:3]])
    out = go(t, p, at(7, 18) + FOLLOW + ";statusdump", "blinky.v")
    t.check("a pin connected to nothing", "U1 pin A10, irq's, is connected to nothing on the board" in "\n".join(out), True)
    out = go(t, p, at(6, 18) + FOLLOW + ";statusdump", "blinky.v")
    t.check("a port no constraint names", "uart_tx has no pin set" in "\n".join(out), True)


def test_board_tab(t):
    """The layout and the sheet, a net lit from the cursor, by a click, by name; gone to its source and followed."""
    p = project(t)
    out = go(t, p, at(5, 18) + SHOW + "kicaddump;key:Tab;kicadwait;kicaddump;key:Escape;kicadwait;kicaddump", "blinky.v")
    t.check("the net of the port at the cursor", boards(out)[0],
            ["layout", "2 drawings", "blinky U1 3/3", "firmware U2 2/2", "chosen /LED_FPGA", "led (blinky)"])
    t.check("the sheet, the same lit", boards(out)[1][0::4], ["sheet /", "chosen /LED_FPGA"])
    t.check("let go of", len(boards(out)[2]), 4)
    out = go(t, p, SHOW + "kicadclick:R2.1;kicadwait;kicaddump;key:Tab;kicadwait;kicadclick:R3.1;kicadwait;kicaddump;key:z;kicadwait;kicaddump", "main.c")
    t.check("a pad clicked", boards(out)[0][4:], ["chosen R2 pin 1 \u00b7 330 \u00b7 /LED_MCU", "LED (firmware)"])
    t.check("a symbol's pin clicked: the port through its resistor", boards(out)[1][4:], ["chosen R3 pin 1 \u00b7 100 \u00b7 /HOST_RX", "uart_tx (blinky)"])
    t.check("only what is round it", boards(out)[2][-1], "round it")
    out = go(t, p, SHOW + "key:/;text:IRQ;key:Return;kicadwait;kicaddump;key:t;kicadwait;diagramwait;frame;diagramtab", "main.c")
    t.check("a net by name", boards(out)[0][4:], ["chosen /IRQ", "irq (blinky)", "FPGA_IRQ (firmware)"])
    t.check("and followed", boxes(out)[-1], "FPGA_IRQ: firmware, GPIO_Input")
    out = go(t, p, SHOW + "kicadclick:R1.2;kicadwait;key:Return;settle;frame;lua:print(blit.info(0).name, blit.cursor())", "main.c")
    t.check("Enter: where the port is declared", out[-1].split()[-3:-1], ["blinky.v", "5"])


def test_changed_files(t):
    """The constraints saved with another pin: the tab follows. A layout behind its schematic: said."""
    p = project(t)
    out = go(t, p, SHOW + "kicadclick:R1.2;kicadwait;kicaddump;command:Go to the previous tab;frame;" + at(2, 1) + "text:A;key:Backspace;key:Backspace;key:Backspace;text:B9;key:Escape;frame;key:cmd+S;settle;frame;kicadwait;kicaddump", "blinky.pcf")
    t.check("before", boards(out)[0][-1], "led (blinky)")
    t.check("the port moved off the net", boards(out)[-1][-1].startswith("chosen "), True)
    p = project_again(t)
    with open(p + "/led.kicad_pcb") as f:
        text = f.read()
    r1 = text.index('"R1"')
    pad = text.index('(pad "2"', r1)
    net = text.index("(net ", pad)
    with open(p + "/led.kicad_pcb", "w") as f:
        f.write(text[:net] + '(net 0 "")' + text[text.index(")", net) + 1:])
    out = go(t, p, at(5, 18) + FOLLOW + ";statusdump", "blinky.v")
    t.check("the layout does not agree", "R1 pad 2 is on no net on the layout, on /LED_FPGA in the schematic" in "\n".join(out), True)


def test_a_layout_alone(t):
    """No schematic beside the layout: its own nets serve. No KiCad project: said."""
    p = project(t, "led.kicad_sch")
    out = go(t, p, at(5, 18) + FOLLOW, "blinky.v")
    t.check("followed by the layout", [b.split(":")[0] for b in boxes(out)], ["led", "U1 pin A11", "/LED_FPGA", "R1", "Net-(D1-A)", "D1", "GND"])
    p = project_again(t, "led.kicad_sch", "led.kicad_pcb", "led.kicad_pro")
    out = go(t, p, "command:Show the board (KiCad);settle;frame;statusdump", "blinky.v")
    t.check("none", "No KiCad project" in "\n".join(out), True)


class Schematic(threading.Thread):
    """KiCad's schematic editor started on its own: hears packets on its port, sends its own to the layout editor's."""

    def __init__(self):
        super().__init__(daemon=True)
        self.port, self.other = free_port(), free_port()
        self.heard = []
        self.server = socket.create_server(("127.0.0.1", self.port))
        self.server.settimeout(0.2)
        self.over = False
        self.sent = False

    def run(self):
        while not self.over:
            try:
                c, _ = self.server.accept()
            except TimeoutError:
                continue
            c.settimeout(5)
            with c:
                self.heard.append(c.recv(4096).decode())
            # Told of a pin, someone there chooses another (well after what KiCad itself says back).
            if "$PAD" in self.heard[-1] and not self.sent:
                self.sent = True
                self.say('$PART: "R1" $PAD: "2"')
                time.sleep(1.5)
                self.say('$PART: "R3"')

    def say(self, packet):
        with socket.create_connection(("127.0.0.1", self.other), 5) as s:
            s.sendall(packet.encode())

    def stop(self):
        self.over = True
        self.join(10)
        self.server.close()


def test_link_by_the_ports(t):
    """The schematic editor on its own: a net and a pin chosen here told to it, its echo let be, what is chosen there lit here."""
    p = project(t)
    k = Schematic()
    k.start()
    out = go(t, p, at(5, 18) + SHOW + LINK + "schematic editor;kicaddump;kicadclick:R2.1;kicadwait:chosen R3;kicaddump;command:Link with KiCad;frame;kicaddump", "blinky.v",
             env={"BLIT_KICAD_PORTS": "%d,%d" % (k.other, k.port)})
    k.stop()
    t.check("linked", boards(out)[0][-1], "link: KiCad's schematic editor")
    t.check("told of the net, then of the pin", k.heard[:3], ['$NET: "/LED_FPGA"', '$NET: "/LED_MCU"', '$PART: "R2" $PAD: "1"'])
    t.check("its own choice lit here, not its echo", [f for f in boards(out)[1] if f.startswith("chosen")], ["chosen R3 \u00b7 100"])
    t.check("and nothing told back", k.heard[3:], [])
    t.check("let go of", [f for f in boards(out)[2] if f.startswith("link")], [])


def varint(n):
    out = b""
    while n >= 128:
        out += bytes([n & 127 | 128])
        n >>= 7
    return out + bytes([n])


def field(n, b):
    return varint(n << 3 | 2) + varint(len(b)) + b


def fields(b):
    out, i = [], 0

    def number():
        nonlocal i
        v = s = 0
        while True:
            c = b[i]
            i += 1
            v |= (c & 127) << s
            s += 7
            if c < 128:
                return v

    while i < len(b):
        tag = number()
        if tag & 7 == 0:
            out.append((tag >> 3, number()))
        else:
            n = number()
            out.append((tag >> 3, b[i:i + n]))
            i += n
    return out


class Api(threading.Thread):
    """KiCad 9's API as its layout editor has it (nng's request and reply on a Unix socket): a selection, set and asked for."""

    TYPES = b"type.googleapis.com/kiapi.common.commands."

    def __init__(self, path, folder, then):
        super().__init__(daemon=True)
        self.server = socket.socket(socket.AF_UNIX)
        self.server.bind(path)
        self.server.listen(4)
        self.server.settimeout(0.2)
        self.folder = folder
        self.selected, self.added, self.asked = [], [], 0
        self.then = then  # what someone there selects once something was twice from here (the test's click taken in)
        self.over = False

    def read(self, c, n):
        b = b""
        while len(b) < n:
            got = c.recv(n - len(b))
            if not got:
                raise EOFError
            b += got
        return b

    def answer(self, command, message):
        if command == b"GetOpenDocuments":
            doc = b"\x08\x03" + field(4, b"led.kicad_pcb") + field(5, field(1, b"led") + field(2, self.folder.encode()))
            return b"GetOpenDocumentsResponse", field(1, doc)
        if command == b"ClearSelection":
            self.selected = []
            return b"Empty", b""
        if command == b"AddToSelection":
            self.selected = [dict(fields(v))[1].decode() for n, v in fields(message) if n == 2]
            self.added.append(self.selected)
            self.asked = 0
        elif len(self.added) > 1 and self.then:
            self.asked += 1
            if self.asked == 3:
                self.selected, self.then = self.then, None
        return b"SelectionResponse", b"".join(field(1, field(1, b"type.googleapis.com/kiapi.board.types.Track") + field(2, field(1, field(1, i.encode())))) for i in self.selected)

    def run(self):
        while not self.over:
            try:
                c, _ = self.server.accept()
            except TimeoutError:
                continue
            c.settimeout(20)
            try:
                with c:
                    c.sendall(b"\0SP\0\0\x31\0\0")
                    assert self.read(c, 8) == b"\0SP\0\0\x30\0\0"
                    while True:
                        size = struct.unpack(">Q", self.read(c, 9)[1:])[0]
                        b = self.read(c, size)
                        any_ = dict(fields(dict(fields(b[4:]))[2]))
                        kind, value = self.answer(any_[1][len(self.TYPES):], any_.get(2, b""))
                        r = b[:4] + field(1, field(1, b"token")) + field(2, b"\x08\x01") + field(3, field(1, self.TYPES + kind) + field(2, value))
                        c.sendall(b"\1" + struct.pack(">Q", len(r)) + r)
            except (EOFError, ConnectionError):
                continue

    def stop(self):
        self.over = True
        self.join(25)
        self.server.close()


def footprint(p, ref):
    """The id of a part in the layout's file."""
    with open(p + "/led.kicad_pcb") as f:
        text = f.read()
    return re.search(r'\(uuid "([^"]+)"', text[text.rindex("(footprint", 0, text.index('"Reference" "%s"' % ref)):]).group(1)


def test_link_by_the_api(t):
    """The layout editor's API: a net's copper selected there, a part selected there lit here; another board's KiCad not linked with."""
    p = project(t)
    k = Api(t.path("api"), p, [footprint(p, "U2")])
    k.start()
    out = go(t, p, at(5, 18) + SHOW + LINK + "its API;kicaddump;kicadclick:R2.1;kicadwait:chosen U2;kicaddump", "blinky.v", env={"KICAD_API_SOCKET": "ipc://" + t.path("api")})
    k.stop()
    t.check("linked", boards(out)[0][-1], "link: KiCad's layout editor (its API)")
    t.check("the net's tracks and pads selected there", len(k.added[0]) >= 4, True)
    t.check("then the one pad", len(k.added[1]), 1)
    t.check("a part selected there", [f.split(" \u00b7 ")[0] for f in boards(out)[1] if f.startswith("chosen")], ["chosen U2"])
    k = Api(t.path("api2"), t.path("other"), None)
    k.start()
    out = go(t, p, SHOW + LINK + "another board;kicaddump", "blinky.v", env={"KICAD_API_SOCKET": t.path("api2")})
    k.stop()
    t.check("another board's KiCad", boards(out)[-1][-1], "link: a KiCad with another board open (led.kicad_pcb)")

"""Packet captures (apppcap.cpp, pcaptabs.cpp): a .pcap or .pcapng file as a
table of its packets, one's fields as a tree and its bytes; the filter, a
conversation followed, the shared time cursor; packets the project itself
describes.

tests/captures/ has the samples, and make.py there how they were made;
tests/pcap_test.cpp compares what is read in them with what tshark reads.
"""

import os
import shutil
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
START = 1750000000


def sample(t, name, to="work/"):
    t.write(to + "x", "")
    shutil.copy(os.path.join(t.here, "captures", name), t.path(to + name))
    return t.path(to + name)


def pcap(link, packets):
    """A pcap file: (seconds, bytes) each."""
    out = struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, link)
    for at, data in packets:
        out += struct.pack("<IIII", int(at), round((at - int(at)) * 1e6), len(data), len(data)) + data
    return out


def udp(sport, dport, data, src="192.0.2.10", dst="198.51.100.20"):
    ip = bytearray(struct.pack(">BBHHHBBH4s4s", 0x45, 0, 28 + len(data), 1, 0, 64, 17, 0, bytes(map(int, src.split("."))), bytes(map(int, dst.split(".")))))
    s = sum(struct.unpack(">10H", ip))
    while s >> 16:
        s = (s & 0xFFFF) + (s >> 16)
    ip[10:12] = struct.pack(">H", 0xFFFF - s)
    return bytes.fromhex("02000000000b02000000000a0800") + bytes(ip) + struct.pack(">HHHH", sport, dport, 8 + len(data), 0) + data


def binary(t, rel, data):
    t.write(rel, "")
    with open(t.path(rel), "wb") as f:
        f.write(data)
    return t.path(rel)


def press(typed):
    """Typed as keys, not as text: "12G"."""
    return ";".join("key:" + ("shift+" + c.lower() if c.isupper() else c) for c in typed)


def rows(b, script=""):
    return [r.strip() for r in b.last((script + ";" if script else "") + "pcapwait;frame;pcapdump:rows").split(" / ")]


def at(b, script=""):
    return b.last((script + ";" if script else "") + "pcapwait;frame;pcapdump")


def tree(b, script=""):
    return b.last((script + ";" if script else "") + "pcapwait;frame;pcapdump:tree").split(" / ")


def test_table(t):
    t.init(INIT)
    b = t.blit(sample(t, "mixed.pcap"), size="1500x1000")
    got = rows(b)
    t.check("the first packets", [got[0], got[3], got[7]],
            [">1 0.000000 192.0.2.10 192.0.2.1 ARP 42 who has 192.0.2.1? 192.0.2.10 asks", "4 0.003000 192.0.2.10 192.0.2.53 UDP 71 40000 → 53 (dns) 29 bytes",
             "8 0.016000 192.0.2.10 198.51.100.20 TCP 74 51514 → 80 (http) [SYN]"])
    t.check("said of the file", at(b), "mixed.pcap pcap, 34 packets | at 1, row 1 of 34 | packets")
    t.check("moved as a list is", [at(b, k).split(" | ")[1].split(",")[0] for k in ("key:j;key:j", "key:k", press("12G"), "key:shift+g", "key:g;key:g", press("5j"), "key:End", "key:Home")],
            ["at 3", "at 2", "at 12", "at 34", "at 1", "at 6", "at 34", "at 1"])
    # The fields of one: a header opened, a field chosen, its bytes lit.
    got = tree(b, press("11G") + ";key:Tab")
    t.check("its headers, the innermost chosen", [x.split(" <-- ")[0] for x in got if x.startswith(("+", "-"))],
            ["+Packet 11, 101 bytes", "+Ethernet, 02:00:00:00:00:0a → 02:00:00:00:00:0b", "+Internet Protocol v4, 192.0.2.10 → 198.51.100.20", "-Transmission Control Protocol, 51514 → 80"])
    got = [x for x in tree(b, "key:j;key:j") if "<--" in x]
    t.check("a field and its bytes", got, [">Destination port: 80 (http) <-- 36+2"])
    t.check("those bytes lit", b.last("pcapdump:bytes"), "101 bytes, at 36, lit 36+2")
    got = tree(b, "key:h;key:h")
    t.check("shut from inside", [x for x in got if "Transmission" in x], ["+Transmission Control Protocol, 51514 → 80 <-- 34+20"])
    got = tree(b, "key:k;key:Return")
    t.check("another opened", [x for x in got if "Time to live" in x or "checksum" in x], [">Time to live: 64", ">Header checksum: 0x8e4e, right"])
    # From a byte to its field.
    got = b.last("key:Tab;key:g;key:g;key:j;key:j;" + press("7l") + ";frame;pcapdump;pcapdump:bytes")
    t.check("a byte's field", got, "101 bytes, at 23, lit 23+1")
    t.check("in the tree", [x for x in tree(b) if "<--" in x], [">Protocol: 6 (TCP) <-- 23+1"])
    t.check("copied: the field's bytes", b.last("key:y;frame;pcapdump:clip"), "06")
    t.check("Esc goes back to the packets", at(b, "key:Escape").split(" | ")[2], "packets")
    t.check("a row copied", b.last("key:y;frame;pcapdump:clip").split("\t")[:3], ["11", "0.018999", "192.0.2.10"])
    t.check("times: since the last, and the clock's", [rows(b, "key:g;key:g;key:t")[11].split()[1], len(rows(b, "key:t")[11].split()[1]), rows(b, "key:t")[11].split()[1]], ["0.001000", len("00:00:00.000000"), "0.019999"])
    # A comment, and a cut packet, of a pcapng's.
    got = b.last("open:%s;pcapwait;frame;%s;frame;key:Tab;key:g;key:g;key:Return;frame;pcapdump:tree" % (sample(t, "cut.pcapng"), press("11G")))
    t.check("a comment, and what was captured of it", ["the request" in got, "Packet 11, 101 bytes, 60 of them captured" in got], [True, True])


def test_filter(t):
    t.init(INIT)
    b = t.blit(sample(t, "mixed.pcap"), size="1500x1000")
    b("pcapwait;frame")  # (read, however busy the machine is: f asks nothing of a capture that is not)

    def ask(typed):
        return "key:f;frame;key:cmd+a;text:%s;key:Return" % typed

    t.check("two of a kind", [r.split()[0] for r in rows(b, ask("arp || vlan.id == 42"))], [">1", "2", "23"])
    t.check("said below", at(b), "mixed.pcap pcap, 34 packets | at 1, row 1 of 3 | filter arp || vlan.id == 42 | packets")
    t.check("the packet it was on is kept", at(b, "key:shift+g;" + ask("udp")).split(" | ")[1], "at 23, row 4 of 10")
    t.check("a name that is none: the one that is near, said under the line", b(ask("tcp.prot == 80") + ";frame;findfoot")[-1], "No field is called tcp.prot (tcp.port?)")
    b("key:Escape")
    t.check("and the filter before stays", "| filter udp |" in at(b), True)
    t.check("nothing passes", at(b, ask("udp && tcp")).split(" | ")[1], "at 0, row 1 of 0")
    t.check("every packet again", at(b, "key:shift+f").split(" | ")[1].split(" of ")[1], "34")
    # The field chosen in the tree is offered as the filter.
    t.check("a field's own", at(b, press("4G") + ";key:Tab;key:j;key:j;key:f;frame;key:Return").split(" | ")[2], "filter udp.dstport == 53")
    t.check("a packet it hides, by its number: shown", at(b, "key:Escape;command:Go to a packet…;frame;text:30;key:Return").split(" | ")[1], "at 30, row 30 of 34")
    # A checksum asked for; the packets of one conversation.
    t.check("wrong checksums", [r.split()[0].strip(">") for r in rows(b, ask("checksum.wrong"))], ["17", "31"])
    t.check("and said in the tree", [x.split(" <-- ")[0] for x in tree(b, "key:g;key:g;key:Tab") if "ecksum:" in x], [">-Checksum: 0x1234, wrong"])
    b("key:Escape")
    t.check("a conversation's", [r.split()[0].strip(">") for r in rows(b, ask("stream == 11"))], [str(n) for n in range(8, 21)])


def test_conversation(t):
    t.init(INIT)
    b = t.blit(sample(t, "mixed.pcap"), size="1500x1000")
    got = "\n".join(b("pcapwait;frame;" + press("13G") + ";key:s;pcapwait;settle;frame;docdump:60"))
    t.check("its ends, what each said, what is missing and what came again",
            [x in got for x in ("192.0.2.10:51514 ⇄ 198.51.100.20:80", "GET /index.html HTTP/1.1", "Host: example.org", "HTTP/1.1 200 OK", "10 bytes")], [True] * 5)
    t.check("in order, though it came out of order", got.find("0123456789") > 0, True)
    got = "\n".join(b("key:x;settle;frame;docdump:60"))
    t.check("as bytes", "47 45 54 20" in got, True)
    t.check("as text again, Enter goes to the packet", at(b, "key:x;settle;frame;key:Return;settle;frame").split(" | ")[1], "at 11, row 11 of 34")
    got = at(b, press("1G") + ";key:s")
    t.check("ARP has none", "no TCP or UDP conversation" in got, True)
    # Binary: opened as bytes by itself.
    got = "\n".join(b(press("32G") + ";key:shift+s;pcapwait;settle;frame;docdump:20"))
    t.check("as bytes from the start", "61 66 74 65 72" in got, True)


def test_times(t):
    # Two captures of the same minute and a dump that says when it began: one
    # cursor. A capture without a wall clock's times stands alone.
    t.init(INIT)
    one = sample(t, "mixed.pcap")
    two = binary(t, "work/other.pcap", pcap(1, [(START + s, udp(1, 2, b"x")) for s in (0.0105, 0.0205, 30, 61)]))
    own = binary(t, "work/device.pcap", pcap(1, [(s, udp(1, 2, b"x")) for s in (0.5, 1.5)]))
    vcd = t.path("work/a.vcd")
    t.write("work/a.vcd", "$comment unix_ns=%d $end\n$timescale 1us $end\n$scope module top $end\n$var wire 1 ! clk $end\n$upscope $end\n$enddefinitions $end\n#0\n0!\n#10000\n1!\n#30000\n0!\n#40000\n1!\n" % (START * 10**9))
    b = t.blit(one, two, own, vcd, size="1500x1000")
    b("pcapwait;wavewait;frame")
    for f in (one, two, own, vcd):
        b("open:%s;pcapwait;wavewait;frame" % f)
    t.check("those whose times are the wall clock's are on it", sorted(x.split(",")[0] for x in b.last("timebusdump").split(" ;; ")[1:]),
            ["a.vcd: linked", "device.pcap: unlinked", "mixed.pcap: linked", "other.pcap: linked"])
    b("open:%s;frame;%s;frame;frame" % (one, press("12G")))
    t.check("the other capture follows, to the last packet by then", b.last("open:%s;frame;pcapdump" % two).split(" | ")[1], "at 1, row 1 of 4")
    b("open:%s;frame;%s;frame;frame" % (one, press("21G")))
    t.check("and again", b.last("open:%s;frame;pcapdump" % two).split(" | ")[1], "at 3, row 3 of 4")
    b("open:%s;frame;%s;frame;frame" % (one, press("9G")))
    t.check("the wave's cursor too", "cursor 16.999 ms" in " ".join(b("open:%s;frame;wavewait;wavedump" % vcd)), True)
    b("open:%s;frame;key:j;key:n;key:n;frame;frame" % vcd)
    t.check("and a capture the wave's", b.last("open:%s;frame;pcapdump" % one).split(" | ")[1].split(",")[0] != "at 9", True)
    t.check("the one alone stays", b.last("open:%s;frame;pcapdump" % own).split(" | ")[1], "at 1, row 1 of 2")


DBC = """VERSION ""
BU_: ECU
BO_ 291 Engine: 8 ECU
 SG_ Speed : 0|16@1+ (0.25,0) [0|16000] "rpm" ECU
 SG_ Gear : 16|4@1+ (1,0) [0|8] "" ECU
"""
PACKETS = """{
  "links": { "bus": { "can": "can0" } },
  "packets": {
    "reading": { "port": 5005, "start": "AA 55", "fields": [
      { "name": "kind", "type": "u8", "values": { "TEMP": 0, "VOLTS": 1 } }, { "name": "value", "type": "i16le", "scale": 0.1 }] },
    "hello": { "start": "48 49", "port": 6000, "fields": [{ "name": "name", "type": "text", "size": "rest" }] },
    "door": { "link": "bus", "id": "0x200", "fields": [{ "name": "open", "type": "u8" }] }
  }
}
"""


def test_own_packets(t):
    # What the project's packets.json and its CAN database say of a packet's data.
    t.init(INIT)
    t.write("proj/.blit/packets.json", PACKETS)
    t.write("proj/car.dbc", DBC)
    data = binary(t, "proj/own.pcap", pcap(1, [(START, udp(40000, 5005, bytes.fromhex("aa5500e100"))), (START + 1, udp(5005, 40000, bytes.fromhex("aa5501d6ff"))),
                                               (START + 2, udp(40000, 5006, bytes.fromhex("aa5500e100"))), (START + 3, udp(1, 6000, b"HIblit"))]))
    bus = binary(t, "proj/bus.pcap", pcap(227, [(START, struct.pack(">IBxxx", 0x123, 8) + bytes.fromhex("a00f030000000000")), (START + 1, struct.pack(">IBxxx", 0x200, 1) + b"\1"),
                                                (START + 2, struct.pack(">IBxxx", 0x300, 1) + b"\1")]))
    b = t.blit(t.path("proj"), data, size="1500x1000")
    got = rows(b, "open:%s" % data)
    t.check("by their port, their fields named", [" ".join(r.split()[4:10]) for r in got], ["reading 47 kind: TEMP value: 22.5", "reading 47 kind: VOLTS value: -4.2", "UDP 47 40000 → 5006 5", "hello 48 name: blit 1 →"])
    got = tree(b, "key:g;key:g;key:Tab")
    t.check("in the tree, over their bytes", [x.split(" <-- ")[0] for x in got if "packets.json" in x or "value" in x], ["-reading, as .blit/packets.json describes it", ">value: 22.5"])
    got = rows(b, "open:%s" % bus)
    t.check("a CAN frame through the database", ["Engine" in got[0], "Speed: 1000 rpm" in got[0], "Gear: 3" in got[0]], [True] * 3)
    t.check("one of the packets' file", "door" in got[1] and "open: 1" in got[1], True)
    t.check("one nobody knows", "CAN" in got[2], True)
    t.check("a signal over its bytes", [x.split(" <-- ")[0] for x in tree(b) if "car.dbc" in x], ["-Engine, as car.dbc describes it"])
    t.write("proj/.blit/packets.json", PACKETS.replace('"reading"', '"sample"'))
    b("open:%s;pcapwait" % data)
    drive.wait_for(lambda: "sample" in rows(b, "sleep:200;key:j")[1], 5)
    t.check("the file read again when it has changed", "sample" in rows(b)[0], True)


def test_odd_files(t):
    # One that is not a capture is opened as what it is; one cut short keeps
    # the packets before the cut, and says so; one that grows is read again.
    t.init(INIT)
    t.write("work/notes.cap", "only words\n")
    whole = pcap(1, [(START + i, udp(1, 2, b"x" * 10)) for i in range(5)])
    short = binary(t, "work/short.pcap", whole[:-7])
    b = t.blit(t.path("work/notes.cap"), size="1200x700")
    t.check("words", b.last("frame;pcapdump"), "no capture in front")
    got = at(b, "open:%s" % short)
    t.check("cut short", got.startswith("short.pcap pcap, 4 packets |") and "ends inside packet 5" in got, True)
    binary(t, "work/short.pcap", whole)
    t.check("read again", at(b, "key:r").split(" | ")[0], "short.pcap pcap, 5 packets")
    # By its bytes, whatever its name; a file that is none is said to be none.
    named = binary(t, "work/dump.bin", whole)
    t.check("opened by the command", at(b, "command:Open a packet capture…;frame;key:cmd+a;text:%s;key:Return;settle;frame" % named).split(" | ")[0], "dump.bin pcap, 5 packets")


def test_on_another_machine(t):
    t.init(INIT)
    there = t.path("fake")
    sample(t, "mixed.pcap", "fake/work/")
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": there})
    b = t.blit("ssh://box%s/work/mixed.pcap" % there, size="1500x1000")
    t.check("fetched and read", at(b, "remotewait"), "mixed.pcap pcap, 34 packets | at 1, row 1 of 34 | packets")


def test_a_large_one(t):
    # Many packets: shown while they are read, filtered on a worker; the last
    # reached at once.
    t.init(INIT)
    n = 300000
    one, two = udp(1, 2, b"x" * 30), udp(3, 4, b"y" * 30)
    head = struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 1)
    pair = b"".join(struct.pack("<IIII", START, k, len(p), len(p)) + p for k, p in enumerate((one, two)))
    big = binary(t, "work/big.pcap", head + pair * (n // 2))
    b = t.blit(big, size="1200x700")
    t.check("all of them", at(b, "pcapwait;key:shift+g"), "big.pcap pcap, 300,000 packets | at 300000, row 300000 of 300000 | packets")
    t.check("half pass", at(b, "key:f;frame;key:cmd+a;text:udp.port == 3;key:Return").split(" | ")[1], "at 300000, row 150000 of 150000")
    t.check("to the first", at(b, "key:g;key:g").split(" | ")[1], "at 2, row 1 of 150000")


def test_mouse(t):
    t.init(INIT)
    b = t.blit(sample(t, "mixed.pcap"), size="1500x1000")
    b("pcapwait;frame")
    before = at(b)
    got = at(b, "mouse:@5,20;wheel:-3;frame;frame")
    t.check("the wheel turns the packets, the chosen one stays on show", before != got, True)
    got = at(b, "click:@5,20;frame")
    t.check("a click chooses", got.split(" | ")[2], "packets")
    got = at(b, "click:@22,10;frame")
    t.check("a click among the fields", got.split(" | ")[2], "fields")
    got = at(b, "click:@22,60;frame")
    t.check("among the bytes", got.split(" | ")[2], "bytes")

#!/usr/bin/env python3
"""Makes the captures beside it, and what tshark reads in them, which
tests/pcap_test.cpp compares blit's own reading with. Not run by the tests:
again by hand, where scapy, tshark and editcap are (Debian's python3-scapy,
tshark, wireshark-common), when a sample is added.

    cd tests/captures && python3 make.py

The addresses are those kept for documentation (RFC 5737, RFC 3849).
"""

import subprocess

from scapy.all import (ARP, BOOTP, DHCP, DNS, DNSQR, Dot1Q, Ether, ICMP, ICMPv6EchoRequest, ICMPv6ND_NS, IP, IPv6, IPv6ExtHdrDestOpt,
                       IPv6ExtHdrFragment, IPv6ExtHdrHopByHop, PadN, Raw, TCP, UDP, fragment, wrpcap)

A, B, G = "02:00:00:00:00:0a", "02:00:00:00:00:0b", "02:00:00:00:00:01"
HERE, THERE, NAMES = "192.0.2.10", "198.51.100.20", "192.0.2.53"
HERE6, THERE6 = "2001:db8::10", "2001:db8:1::20"
START = 1750000000.0

there, back = Ether(src=A, dst=B), Ether(src=B, dst=A)
packets = []


def put(p, after=0.001):
    p.time = (float(packets[-1].time) if packets else START) + (after if packets else 0)
    packets.append(p)


put(Ether(src=A, dst="ff:ff:ff:ff:ff:ff") / ARP(op=1, hwsrc=A, psrc=HERE, pdst="192.0.2.1"))
put(Ether(src=G, dst=A) / ARP(op=2, hwsrc=G, psrc="192.0.2.1", hwdst=A, pdst=HERE))
put(Ether(src=A, dst="ff:ff:ff:ff:ff:ff") / IP(src="0.0.0.0", dst="255.255.255.255") / UDP(sport=68, dport=67) / BOOTP(chaddr=b"\2\0\0\0\0\n") / DHCP(options=[("message-type", "discover"), "end"]))
put(there / IP(src=HERE, dst=NAMES) / UDP(sport=40000, dport=53) / DNS(id=7, rd=1, qd=DNSQR(qname="example.org")))
put(there / IP(src=HERE, dst=THERE, id=9) / ICMP(id=1, seq=1) / Raw(b"abcdefgh"))
put(back / IP(src=THERE, dst=HERE, id=9, ttl=57) / ICMP(type=0, id=1, seq=1) / Raw(b"abcdefgh"))
put(back / IP(src=THERE, dst=HERE) / ICMP(type=3, code=3) / IP(src=HERE, dst=THERE) / UDP(sport=5000, dport=33434))

# A TCP connection: a segment that comes late, one sent again, one the
# capture has lost, and one with a wrong checksum.
web = dict(sport=51514, dport=80)
served = dict(sport=80, dport=51514)
ip, pi = IP(src=HERE, dst=THERE), IP(src=THERE, dst=HERE)
put(there / ip / TCP(**web, flags="S", seq=0xFFFFFFF0, window=64240, options=[("MSS", 1460), ("SAckOK", b""), ("Timestamp", (100, 0)), ("NOP", None), ("WScale", 7)]), 0.01)
put(back / pi / TCP(**served, flags="SA", seq=5000, ack=0xFFFFFFF1, window=65160, options=[("MSS", 1460), ("SAckOK", b""), ("Timestamp", (900, 100)), ("NOP", None), ("WScale", 7)]))
put(there / ip / TCP(**web, flags="A", seq=0xFFFFFFF1, ack=5001))
ask = b"GET /index.html HTTP/1.1\r\nHost: example.org\r\n\r\n"  # (its numbers go past 2^32)
put(there / ip / TCP(**web, flags="PA", seq=0xFFFFFFF1, ack=5001) / Raw(ask))
asked = (0xFFFFFFF1 + len(ask)) & 0xFFFFFFFF
page = b"HTTP/1.1 200 OK\r\nContent-Length: 60\r\n\r\n" + bytes(range(48, 108))
put(back / pi / TCP(**served, flags="A", seq=5001, ack=asked) / Raw(page[:30]))
put(back / pi / TCP(**served, flags="A", seq=5061, ack=asked) / Raw(page[60:80]))
put(there / ip / TCP(**web, flags="A", seq=asked, ack=5031, options=[("NOP", None), ("NOP", None), ("SAck", (5061, 5081))]))
put(back / pi / TCP(**served, flags="A", seq=5031, ack=asked) / Raw(page[30:60]))
put(back / pi / TCP(**served, flags="A", seq=5001, ack=asked) / Raw(page[:30]))
put(back / pi / TCP(**served, flags="PA", seq=5091, ack=asked, chksum=0x1234) / Raw(page[90:]))
put(there / ip / TCP(**web, flags="FA", seq=asked, ack=5001 + len(page)))
put(back / pi / TCP(**served, flags="FA", seq=5001 + len(page), ack=asked + 1))
put(there / ip / TCP(**web, flags="A", seq=asked + 1, ack=5002 + len(page)))
# The same ports again, later: another connection.
put(there / ip / TCP(**web, flags="S", seq=77), 60)
put(back / pi / TCP(**served, flags="RA", seq=0, ack=78))

put(Ether(src=A, dst=B) / Dot1Q(vlan=42, prio=3) / IP(src=HERE, dst=THERE, tos=0xB8) / UDP(sport=5004, dport=5004) / Raw(b"tagged"))
for piece in fragment(IP(src=HERE, dst=THERE, id=77) / UDP(sport=6000, dport=6001) / Raw(b"0123456789abcdef" * 6), fragsize=64):
    put(there / piece)
put(Ether(src=A, dst="33:33:ff:00:00:20") / IPv6(src=HERE6, dst="ff02::1:ff00:20", hlim=255) / ICMPv6ND_NS(tgt="2001:db8::20"))
put(there / IPv6(src=HERE6, dst=THERE6) / ICMPv6EchoRequest(id=2, seq=3, data=b"six"))
put(there / IPv6(src=HERE6, dst=THERE6) / IPv6ExtHdrHopByHop(options=[PadN(optdata=b"\0\0\0\0")]) / IPv6ExtHdrDestOpt(options=[PadN(optdata=b"\0\0\0\0")]) / UDP(sport=7000, dport=7001) / Raw(b"past two headers"))
put(there / IPv6(src=HERE6, dst=THERE6) / IPv6ExtHdrFragment(offset=0, m=1, id=5) / UDP(sport=7000, dport=7002, len=100, chksum=1) / Raw(b"a first piece...."[:16]))
put(there / IPv6(src=HERE6, dst=THERE6) / TCP(sport=50000, dport=443, flags="PA", seq=1, ack=1) / Raw(b"\x16\x03\x01\x00\x05hello"))
put(there / IP(src=HERE, dst=THERE, chksum=0xBEEF) / UDP(sport=8000, dport=8001, chksum=0) / Raw(b"no sum of its own"))
put(there / IP(src=HERE, dst=THERE, options=[b"\x94\x04\x00\x00"]) / UDP(sport=8002, dport=8003) / Raw(b"after an option"))
put(there / IP(src=HERE, dst=THERE, proto=4) / IP(src="203.0.113.1", dst="203.0.113.2") / UDP(sport=9000, dport=9001) / Raw(b"inside another"))
put(Ether(src=A, dst="01:80:c2:00:00:0e", type=0x88CC) / Raw(b"\x02\x07\x04" + b"\2\0\0\0\0\n" + b"\0\0"))

wrpcap("mixed.pcap", packets)
# The same, some cut, in the other format: nanoseconds, a comment.
subprocess.run(["editcap", "-F", "pcapng", "-s", "60", "-a", "11:the request", "mixed.pcap", "cut.pcapng"], check=True)

FIELDS = """frame.number frame.time_epoch frame.len frame.cap_len eth.src eth.dst vlan.id arp.opcode ip.src ip.dst ip.ttl ip.id ip.checksum ipv6.src ipv6.dst
 icmp.type icmpv6.type udp.srcport udp.dstport udp.length tcp.srcport tcp.dstport tcp.seq_raw tcp.ack_raw tcp.window_size_value tcp.options.mss_val tcp.len
 ip.checksum.status tcp.checksum.status udp.checksum.status""".split()
FILTERS = ["tcp", "udp", "arp", "ip", "ipv6", "icmp || icmpv6", "tcp.port == 80", "udp.port == 53 or udp.port == 67", "ip.addr == 192.0.2.53", "ip.src == 198.51.100.0/24", "ipv6.dst == 2001:db8:1::20",
           "eth.dst == ff:ff:ff:ff:ff:ff", "tcp.flags.syn == 1 && tcp.flags.ack == 0", "tcp.flags.reset == 1", "frame.len > 90", "frame.number >= 5 && frame.number < 9", "vlan.id == 42", "!(tcp || udp)",
           "not ip", "ip.ttl < 60", "frame contains \"example\"", "tcp.dstport == 80 and not tcp.flags.ack == 1", "udp.dstport >= 7000", "ip.addr == 203.0.113.1"]
AS_IS = ["-o", "ip.check_checksum:TRUE", "-o", "tcp.check_checksum:TRUE", "-o", "udp.check_checksum:TRUE", "-o", "ip.defragment:FALSE", "-o", "ipv6.defragment:FALSE", "-n"]


def tshark(name, *more):
    return subprocess.run(["tshark", "-r", name, *AS_IS, *more], check=True, capture_output=True, text=True).stdout


for name in ("mixed.pcap", "cut.pcapng"):
    with open(name + ".txt", "w") as f:
        f.write("# What tshark reads in " + name + " (make.py).\n")
        f.write("fields\t" + "\t".join(FIELDS) + "\n")
        for line in tshark(name, "-T", "fields", "-E", "occurrence=l", *[x for n in FIELDS for x in ("-e", n)]).splitlines():
            f.write("packet\t" + line + "\n")
        for w in FILTERS:
            f.write("filter\t" + w + "\t" + " ".join(tshark(name, "-Y", w, "-T", "fields", "-e", "frame.number").split()) + "\n")
        for line in tshark(name, "-q", "-z", "follow,tcp,raw,0").splitlines():
            if line.strip() and all(c in "0123456789abcdef" for c in line.strip()):
                f.write("stream\t" + ("b" if line.startswith("\t") else "a") + "\t" + line.strip() + "\n")

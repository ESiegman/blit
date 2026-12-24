"""Binary messages as a tree beside their bytes (appmessages.cpp): what a
file can be read as, listed; the tree and the hex view side by side, the
value chosen in one lit in the other; Protocol Buffers with and without a
.proto; a Kaitai Struct description; damaged bytes; bytes edited, and a
description saved, read again. The formats themselves are msgtree_test.cpp's.
"""

import os
import shutil

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
VIM = INIT.replace("modal = false", "modal = true")
HERE = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "messages")
OPEN = "command:Read the bytes as messages…;settle;"

# {"a": 1, "b": [2, 3, {"c": "hi"}]}
CBOR = bytes.fromhex("a261610161628302 03a1616362 6869".replace(" ", ""))
# 1: "probe", 2: 150, 3: {1: 7}
PROTO = bytes.fromhex("0a0570726f6265 109601 1a020807".replace(" ", ""))


def run(t, script, *paths, said=False, **kw):
    return [l for l in t.once(script, *paths, size="1800x900", **kw) if not l.startswith("[") and (said or not l.startswith("blit: "))]


def write(t, name, data):
    p = t.write(name, "")
    with open(p, "wb") as f:
        f.write(data)
    return p


def lines(dump):
    return dump.split(": ", 2)[-1].split("|")


def test_the_choice(t):
    t.init(INIT)
    p = write(t, "p/data.bin", PROTO)
    for f in ("sample.proto", "part.proto", "record.ksy", "unit.ksy"):
        shutil.copy(os.path.join(HERE, f), t.path("p"))
    got = run(t, OPEN + "finddump;text:elsewhere;finddump", p, cwd=t.path("p"))
    t.check("what the bytes look like first, then the project's descriptions", got[0], "pick [] 9 : >Protocol Buffers A message of part.proto… Recorder's log A message of sample.proto… unit.ksy CBOR")
    t.check("then the other formats, and a file from elsewhere", got[1], "pick [elsewhere] 1 : >By a .proto or .ksy file elsewhere…")
    r = shutil.copy(os.path.join(HERE, "record.rec"), t.path("p"))
    got = run(t, OPEN + "finddump", r, cwd=t.path("p"))
    t.check("a description whose files end so is first of all", got[0].split(" : ")[1][:16], ">Recorder's log ")
    got = run(t, OPEN, t.write("p/empty.bin", ""), said=True, cwd=t.path("p"))
    t.check("a file with nothing in it", any("empty.bin is empty" in l for l in got), True)


def test_a_value_lights_its_bytes(t):
    t.init(INIT)
    p = write(t, "x.cbor", CBOR)
    got = run(t, OPEN + "key:Return;messagesdump;dump;resultsdump;key:Down;messagesdump;key:Down;key:Return;messagesdump;resultsdump;key:Down;key:Down;key:Down;messagesdump;command:Go to the split on the left;hexoverlay", p)
    t.check("the hex view and, beside it, the tree with the keyboard", got[1], "H([x.cbor Hex: x.cbor*] | >[Messages: x.cbor*])0.50")
    t.check("the whole message lit at first", got[0], "x.cbor: item  0x0, 15 bytes | lit item | copied: ")
    t.check("its values", got[2], "Messages: x.cbor: x.cbor as CBOR|All 15 bytes read|>00000000  ▾ item  2 fields|00000001      a: 1  unsigned|00000004    ▸ b  [2, 3, {…}]  3 items")
    t.check("the one below", got[3], "x.cbor: a  0x1, 3 bytes | lit a | copied: ")
    t.check("Enter opens the list", got[4], "x.cbor: b  0x4, 11 bytes | lit b | copied: ")
    t.check("a map in it", got[6], "x.cbor: b[2]  0x9, 6 bytes | lit b[2] | copied: ")
    t.check("its bytes in the hex view: its head, its value, and what it is", got[7], "lit (1:38-40/70-71) 1:41-55/71-76 :: [2]")


def test_a_byte_chooses_its_value(t):
    t.init(INIT)
    p = write(t, "x.cbor", CBOR)
    left = "command:Go to the split on the left;frame;"
    got = run(t, OPEN + "key:Return;settle;messagesdump;" + left + "messagesdump;" + "key:Right;" * 39 + "messagesdump;hexoverlay;command:Go to the split on the right;resultsdump", p)
    t.check("the hex view come to: the same value still", got[1].split(" | ")[0], "x.cbor: item  0x0, 15 bytes")
    t.check("a byte deep inside: its value, what it is in opened", got[2], "x.cbor: b[2].c  0xa, 5 bytes | lit b[2].c | copied: ")
    t.check("lit there", got[3].split(" :: ")[1], 'c: "hi"')
    t.check("and the tree's cursor on it", lines(got[4])[-1], '>0000000a          c: "hi"  text')


def test_protobuf_and_its_proto(t):
    t.init(VIM)
    p = write(t, "p/data.bin", PROTO)
    t.write("p/m.proto", 'syntax = "proto3";\nmessage Reading {\n  string name = 1;\n  int32 id = 2;\n  Inner in = 3;\n}\nmessage Inner { sint32 x = 1; }\n')
    got = run(t, OPEN + "key:Return;messagesdump;resultsdump;key:Down;key:t;messagesdump;resultsdump", p, cwd=t.path("p"))
    t.check("with no .proto: by its numbers", lines(got[1])[2:], [">00000000  ▾ message  3 fields", '00000000      1: "probe"  text', "00000007      2: 150  varint", "0000000a    ▸ 3  {1: 7}  1 field"])
    t.check("t: its bytes read another way", lines(got[3])[3], ">00000000      1: 70 72 6f 62 65  bytes, 5")
    by = OPEN + "text:m.proto;key:Return;settle;key:Return;messagesdump;"
    got = run(t, by + "resultsdump;key:Down;key:Down;key:d;settle;dump;docdump:0", p, cwd=t.path("p"))
    t.check("by a .proto of the project's: its names", lines(got[1])[2:], [">00000000  ▾ Reading  3 fields", '00000000      name: "probe"  string', "00000007      id: 150  int32", "0000000a    ▸ in  {x: -4}  Inner, 1 field"])
    t.check("d: the line that describes it", got[-1], "> |  int32 id = 2;")
    t.check("in the hex view's split, the tree still beside it", got[-3], "H(>[data.bin Hex: data.bin m.proto*] | [Messages: data.bin*])0.50")
    got = run(t, by + "key:Down;key:Down;key:d;settle;vim::%s/int32 id/uint32 number/<CR>;save;settle;messagesdump;command:Go to the split on the right;resultsdump", p, cwd=t.path("p"))
    t.check("the .proto changed and saved: read again", lines(got[-1])[4].lstrip(">"), "00000007      number: 150  uint32")


def test_kaitai(t):
    t.init(VIM)
    for f in ("record.ksy", "unit.ksy", "record.rec"):
        shutil.copy(os.path.join(HERE, f), t.path("."))
    got = run(t, OPEN + "key:Return;messagesdump;resultsdump;vim:G;messagesdump;key:y;key:y;messagesdump;key:z;key:shift+R;messagesdump;resultsdump", t.path("record.rec"), cwd=t.path("."))
    first = lines(got[1])
    t.check("a file by a .ksy", first[:4], ["record.rec by record.ksy", "All 89 bytes read", ">00000000  ▾ record  15 fields", "00000000      magic: 52 45 43 1a  always the same, 4 bytes"])
    t.check("one worked out from others has no bytes", got[2].split(" | ")[0], "record.rec: is_new")
    t.check("copied", got[3].split("copied: ")[1], '"2 (new)"')
    t.check("all of it opened, what waited read", '        label: "entry 2"  worked out' in got[5], True)


def test_damaged(t):
    t.init(INIT)
    p = write(t, "x.cbor", CBOR[:-1])
    got = run(t, OPEN + "key:Return;messagesdump;resultsdump;key:e;messagesdump", p, said=True)
    shown = lines(next(l for l in got if l.startswith("Messages: ")))
    t.check("how far it was read, and where it stopped", shown[1:3], ["All 14 bytes read, and it ends too soon", "Stopped at 0xa, in b[2].c: cut short: 1 of its 2 bytes are there"])
    t.check("what was read stays, open where it stopped", shown[-1], '0000000a          c: "h"  text  cut short: 1 of its 2 bytes are there')
    t.check("e goes there", got[-1].split(" | ")[0], "x.cbor: b[2].c  0xa, 4 bytes")


def test_read_again(t):
    t.init(INIT)
    p = write(t, "x.cbor", CBOR)
    # (the 01 at 0x3 made 07: the fourth byte's digits)
    got = run(t, OPEN + "key:Return;settle;command:Go to the split on the left;" + "key:Right;" * 10 + "key:Delete;text:7;frame;messagesdump;command:Go to the split on the right;resultsdump", p)
    t.check("a byte typed over: read again", lines(got[-1])[3].lstrip(">"), "00000001      a: 7  unsigned")
    ksy = "meta:\n  id: two\n  endian: le\n  file-extension: two\nseq:\n  - id: %s\n    type: u2\n"
    t.write("two.ksy", ksy % "before")
    b = write(t, "b.two", b"\x01\x02")
    t.init(VIM)
    got = run(t, OPEN + "key:Return;settle;resultsdump;key:Down;key:d;settle;vim::%s/before/after/<CR>;save;settle;messagesdump;command:Go to the split on the right;resultsdump", b, cwd=t.path("."))
    t.check("by a .ksy", lines(got[0])[-1], "00000000      before: 513  u2, 0x201")
    t.check("which was saved: read again", lines(got[-1])[-1].lstrip(">"), "00000000      after: 513  u2, 0x201")
    t.write("bad.ksy", "meta:\n  id: bad\n  file-extension: bad\nseq:\n  - id: a\n    type: nothing_such\n")
    got = run(t, OPEN + "key:Return;settle;messagesdump;resultsdump", write(t, "b.bad", b"\x01"), said=True, cwd=t.path("."))
    t.check("a description with a mistake in it says so", any("nothing_such" in l for l in got), True)

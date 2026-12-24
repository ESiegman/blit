// Binary messages read as trees (msgtree.hpp): CBOR, MessagePack, Protocol
// Buffers alone and by a .proto, any file by a Kaitai Struct description;
// each cut short at every byte and with every byte damaged, the other
// readings of a value, the page a tree is shown as, and the byte each value
// is at. (tests/messages: record.rec's values were compared with those the
// reader made by Kaitai's own compiler gives.)
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <utility>

#include "ksyfile.hpp"
#include "msgtree.hpp"
#include "protofile.hpp"

using namespace blit;

static int failed = 0;
static std::string dir;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool got) { check(what, got ? "true" : "false", "true"); }
static void has(const char* what, const std::string& got, const std::string& part) { check(what, got.find(part) != std::string::npos ? part : got, part); }

static std::string unhex(std::string_view h) {
    std::string s;
    int half = -1;
    for (const char c : h) {
        if (c == ' ') continue;
        const int v = c <= '9' ? c - '0' : c - 'a' + 10;
        if (half < 0) half = v;
        else s += static_cast<char>(half << 4 | v), half = -1;
    }
    return s;
}

static bool slurp(const std::string& path, std::string* text) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    text->assign(std::istreambuf_iterator<char>(f), {});
    return true;
}

static MsgAsk ask(const char* format, std::string bytes, std::string description = {}) {
    MsgAsk a;
    a.format = msg_format(format);
    a.bytes = std::make_shared<const std::string>(std::move(bytes));
    a.description = std::move(description);
    a.file = slurp;
    return a;
}

static std::shared_ptr<MsgTree> tree(const MsgAsk& a) {
    auto t = std::make_shared<MsgTree>();
    std::string why;
    if (!msg_read(a, t.get(), &why)) t->add(MsgNode::kNone, why, 0);
    // (what a description reads by its place: all of it)
    if (t->more)
        for (u32 i = 0; i < t->nodes.size(); ++i)
            if ((*t)[i].ref) t->more->open(*t, i, {});
    return t;
}
static std::string json(const MsgAsk& a) { return tree(a)->json(0); }
static std::string page(const std::shared_ptr<MsgTree>& t) {
    MsgPage p(t, "t");
    p.open_all(0);
    return p.fill().text;
}
static std::string page(const MsgAsk& a) { return page(tree(a)); }

// Cut at each byte, and with each byte changed: whatever comes, it is read
// as far as it goes, inside its bytes, and shown.
static void damaged(const char* what, const MsgAsk& whole) {
    const std::string all = *whole.bytes;
    int bad = 0;
    auto one = [&](std::string b, bool cut) {
        MsgAsk a = whole;
        const u64 size = b.size();
        a.bytes = std::make_shared<const std::string>(std::move(b));
        const std::shared_ptr<MsgTree> t = tree(a);
        const std::string text = page(t);
        if (t->nodes.empty() || t->to > size || text.empty()) ++bad;
        if (cut && size && t->problems.empty() && t->to != size) ++bad;
        for (const MsgNode& n : t->nodes)
            if (n.at > size || n.len > size - n.at) return void(++bad);
        for (const MsgTree::Problem& p : t->problems)
            if (p.at > size || p.node >= t->nodes.size() || p.text.empty()) return void(++bad);
        for (u64 i = 0; i < size; i += 7) (void)t->at_byte(i);
        (void)t->json(0);
    };
    for (size_t n = 0; n < all.size(); ++n) one(all.substr(0, n), true);
    for (size_t n = 0; n < all.size(); ++n)
        for (const int x : {0x01, 0x80, 0xFF}) {
            std::string b = all;
            b[n] = static_cast<char>(b[n] ^ x);
            one(std::move(b), false);
        }
    check(what, std::to_string(bad), "0");
}

static void cbor() {
    // (RFC 8949, appendix A)
    auto is = [](const char* bytes, const char* want) { check(bytes, json(ask("cbor", unhex(bytes))), want); };
    is("00", "0");
    is("1903e8", "1000");
    is("1bffffffffffffffff", "18446744073709551615");
    is("3bffffffffffffffff", "-18446744073709551616");
    is("c249010000000000000000", "18446744073709551616");
    is("f93c00", "1.0");
    is("f90400", "6.103515625e-05");
    is("fb3ff199999999999a", "1.1");
    is("fa47c35000", "100000.0");
    is("f4", "false");
    is("f6", "null");
    is("6449455446", "\"IETF\"");
    is("62c3bc", "\"\xC3\xBC\"");
    is("83010203", "[1,2,3]");
    is("8301820203820405", "[1,[2,3],[4,5]]");
    is("a26161016162820203", "{\"a\":1,\"b\":[2,3]}");
    is("a201020304", "{\"1\":2,\"3\":4}");
    is("9f018202039f0405ffff", "[1,[2,3],[4,5]]");
    is("7f657374726561646d696e67ff", "\"streaming\"");
    is("bf61610161629f0203ffff", "{\"a\":1,\"b\":[2,3]}");
    has("a date", page(ask("cbor", unhex("c11a514b67b0"))), "1363896240  2013-03-21T20:04:00Z, tag 1 (seconds since 1970), unsigned");
    has("CBOR inside", page(ask("cbor", unhex("d818456449455446"))), "\"IETF\"");
    has("cut short", page(ask("cbor", unhex("a26161016162820203").substr(0, 8))), "Stopped at 0x8, in b: cut short: 1 of its 2 items are there");
    has("nothing after it", page(ask("cbor", unhex("830102"))), "All 3 bytes read, and it ends too soon");
    has("no such value", page(ask("cbor", unhex("821c00"))), "Stopped at 0x1, in [0]: no item: there is no head 1c");
    has("a sequence", page(ask("cbor", unhex("010203"))), "3 items");
    damaged("CBOR, damaged", ask("cbor", unhex("a56161016162831a00000002 03f97e006363636363c11a67600000 6164d81846618201820203 6165bf61785f42010243030405ffff")));
}

static void msgpack() {
    auto is = [](const char* bytes, const char* want) { check(bytes, json(ask("msgpack", unhex(bytes))), want); };
    is("82a7636f6d70616374c3a6736368656d6100", "{\"compact\":true,\"schema\":0}");  // (msgpack.org's own)
    is("cfffffffffffffffff", "18446744073709551615");
    is("d38000000000000000", "-9223372036854775808");
    is("e0", "-32");
    is("d1ff00", "-256");
    is("ca3f8ccccd", "1.1");
    is("dc0003010203", "[1,2,3]");
    is("c0", "null");
    is("d903616263", "\"abc\"");
    has("a time", page(ask("msgpack", unhex("d6ff67600000"))), "2024-12-16T10:25:04Z");
    has("a type of its own", page(ask("msgpack", unhex("d40510"))), "extension 5, 1");
    has("bytes", page(ask("msgpack", unhex("c4030102ff"))), "01 02 ff");
    has("cut short", page(ask("msgpack", unhex("93a3616263"))), "1 of its 3 items are there");
    has("cut in a text", page(ask("msgpack", unhex("9201a5616263"))), "Stopped at 0x2, in [1]: cut short: 3 of its 5 bytes are there");
    has("c1", page(ask("msgpack", unhex("9201c1"))), "c1 is never used");
    damaged("MessagePack, damaged", ask("msgpack", unhex("84a161c3a1629301cbbff8000000000000cd1234a163d6ff67600000a164c40301a27aa165")));
}

static void protobuf() {
    // Without a .proto: numbers, and what their bytes say.
    const std::string small = unhex("0a03666f6f 1096011a0408011002 2201ff 2d0000803f");
    check("guessed", std::string(msg_guess("x.bin", small) ? msg_guess("x.bin", small)->id : "none"), "protobuf");
    const std::string p = page(ask("protobuf", small));
    has("a text", p, "00000000      1: \"foo\"  text");
    has("a number", p, "2: 150  varint");
    has("a message inside", p, "\xE2\x96\xBE 3  2 fields\n0000000a        1: 1  varint");
    has("bytes", p, "4: ff  bytes, 1");
    has("all read", p, "All 22 bytes read");
    // Another reading of the same bytes.
    MsgAsk a = ask("protobuf", small);
    a.chosen[0] = 2;
    has("as bytes", page(a), "1: 66 6f 6f  bytes, 3");
    a = ask("protobuf", unhex("089601"));
    a.chosen[0] = 1;
    has("as a zigzag", page(a), "1: 75  varint");
    has("cut short", page(ask("protobuf", small.substr(0, 11))), "Stopped at 0xa, in 3.1");
    damaged("Protocol Buffers, damaged", ask("protobuf", small));
}

static void by_proto() {
    const std::string proto = dir + "/sample.proto";
    ProtoFile f;
    std::string why;
    check("the .proto", proto_file(proto, {}, slurp, &f, &why));
    check("what is wrong with it", why, "");
    check("its messages", f.own.empty() ? "" : f.own.front() + " " + std::to_string(f.own.size()), "demo.v1.Sample 2");
    const ProtoMessage* tag = f.message("part.Tag");
    check("an import's", tag && tag->find(1) && tag->find(2) && tag->find(2)->of == "part.Tag.Inner");
    check("an extension", tag && tag->find(10) ? tag->find(10)->name : "none", "[part.more]");
    check("an alias", f.enums["demo.v1.Kind"].values[1], "TEMP");

    std::string bytes = unhex("0a0570726f6265 10fbffffffffffffffff01 1801 220b 0805 11000000000000f83f 2203 088c01 2a0d 01ffffffffffffffffff01ac02 3205 0a016b 1004");
    bytes += unhex("3a0b 08a3e2acd906 1080e59a77");
    const std::string url = "type.googleapis.com/demo.v1.Sample.Point", point = unhex("0801 11000000000000f03f");
    std::string any = unhex("0a") + static_cast<char>(url.size()) + url + unhex("12") + static_cast<char>(point.size()) + point;
    bytes += unhex("42") + static_cast<char>(any.size()) + any;
    bytes += unhex("5a12 0d78563412 131801 14 51feffffffffffffff");
    bytes += unhex("fa0601 41");
    const MsgAsk a = ask("proto", bytes, proto);
    const std::string p = page(a);
    has("a field's name", p, "name: \"probe\"  string");
    has("negative", p, "id: -5  int32");
    has("an enum", p, "kind: TEMP  demo.v1.Kind, 1");
    has("a message", p, "points  demo.v1.Sample.Point, 2 fields\n0000001");
    has("a zigzag", p, "x: -3  sint32");
    has("a double", p, "y: 1.5  double");
    has("packed", p, "[1]: -1  int64");
    has("a map", p, "counts: \"k\" \xE2\x86\x92 4  map entry");
    has("a time", p, "google.protobuf.Timestamp");
    has("what an Any holds", p, "value  demo.v1.Sample.Point, 2 fields");
    has("a fixed32", p, "code: 305419896  fixed32");
    has("a group", p, "on: true  bool");
    has("an extension's value", p, "[part.more]: -2  sfixed64");
    has("one it has no field for", p, "111: \"A\"");
    has("all of it", p, "All " + std::to_string(bytes.size()) + " bytes read");
    damaged("by a .proto, damaged", a);

    MsgAsk other = ask("proto", point, proto);
    other.message = "demo.v1.Sample.Point";
    check("another of its messages", json(other), "{\"x\":-1,\"y\":1.0}");
    other.message = "Nope";
    has("one that it has not", page(other), "Nope");
    has("no .proto", page(ask("proto", point, dir + "/none.proto")), "none.proto");

    // One after another, each with its length first.
    std::string stream;
    for (int i = 0; i < 3; ++i) stream += static_cast<char>(point.size()) + point;
    MsgAsk s = ask("proto-stream", stream, proto);
    s.message = "demo.v1.Sample.Point";
    check("a stream", json(s), "[{\"x\":-1,\"y\":1.0},{\"x\":-1,\"y\":1.0},{\"x\":-1,\"y\":1.0}]");
    has("a stream without one", page(ask("protobuf-stream", stream)), "3 items");
    damaged("a stream, damaged", s);

    auto wrong = [](const char* text) {
        ProtoFile g;
        std::string w;
        const bool good = proto_file("x.proto", {}, [&](const std::string& path, std::string* t) { return path == "x.proto" && (*t = text, true); }, &g, &w);
        return good ? "read" : w;
    };
    check("a wrong line", wrong("syntax = \"proto3\";\n\nmessage A {\n  int32 = 1;\n}\n"), "x.proto:4: a name expected, not =");
    has("cut short", wrong("message A { int32 a = 1;"), "} expected, not the file's end");
    has("an enum with no name", wrong("enum"), "x.proto:1: a name expected");
    has("an open comment", wrong("/* a\n"), "a comment that is not closed");
    has("a number too big", wrong("message A { int32 a = 999999999; }"), "no field's number");
}

static void kaitai() {
    std::string bytes;
    check("its file", slurp(dir + "/record.rec", &bytes));
    const MsgAsk a = ask("kaitai", bytes, dir + "/record.ksy");
    check("a record", json(a),
          "{\"magic\":\"52 45 43 1a\",\"header\":{\"version\":2,\"flags\":{\"urgent\":true,\"level\":\"high\",\"reserved\":0},\"count\":3,\"name\":\"probe\"},"
          "\"entries\":[{\"kind\":\"text\",\"len\":5,\"body\":{\"text\":\"hello\"},\"label\":\"entry 0\"},"
          "{\"kind\":\"point\",\"len\":7,\"body\":{\"x\":-300,\"y\":1.25,\"unit\":{\"code\":\"metre\"}},\"label\":\"entry 1\"},"
          "{\"kind\":9,\"len\":2,\"body\":{\"raw\":\"01 02\"},\"label\":\"entry 2\"}],\"readings\":[10,20,30,65535],"
          "\"big\":{\"words\":[5,3],\"extra\":7,\"small\":564,\"small2\":1},\"hidden\":\"de ad be ef\",\"turned\":\"6f 6b\",\"packed_size\":18,"
          "\"packed\":{\"text\":\"inside: \xC3\xA9\"},\"rest\":\"74 61 69 6c ca fe f0 0d\",\"header_size\":12,\"total\":12,\"first_name\":\"eborp\","
          "\"trailer\":3405705229,\"is_new\":\"2 (new)\"}");
    const std::string p = page(a);
    has("bits", p, "00000005          level: high  b3, 5");
    has("what is unpacked is marked", p, "0000003f~       text: ");
    has("a place of its own", p, "00000055      trailer: 3405705229  u4be, 0xcafef00d");
    // Not read until it is opened.
    MsgTree lazy;
    std::string why;
    check("read", msg_read(a, &lazy, &why));
    const u32 body = lazy.at_byte(0x12);  // (entries[0].body.text)
    const u32 entry = body == MsgNode::kNone ? 0 : lazy[lazy[body].parent].parent;
    const u32 label = lazy[entry].last;
    check("an instance waits", lazy.path(label) == "entries[0].label" && lazy[label].later && lazy[label].value.empty());
    lazy.more->open(lazy, entry, {});
    check("and is read", lazy[label].value, "\"entry 0\"");

    std::string bad = bytes;
    bad[4] = 12;
    has("not valid", page(ask("kaitai", bad, dir + "/record.ksy")), "First wrong at 0x4, in header.version: it is more than 9");
    bad = bytes;
    bad[1] = 'X';
    has("not its magic", page(ask("kaitai", bad, dir + "/record.ksy")), "Stopped at 0x0, in magic: it is not 52 45 43 1a");
    has("cut short", page(ask("kaitai", bytes.substr(0, 27), dir + "/record.ksy")), "in entries[1]");
    damaged("by a .ksy, damaged", a);

    auto with = [](const std::string& ksy, const char* data) {
        MsgAsk b = ask("kaitai", unhex(data), "x.ksy");
        b.file = [ksy](const std::string& path, std::string* t) { return path == "x.ksy" && (*t = ksy, true); };
        return b;
    };
    // Expressions, by the values they come to.
    auto value = [&](const std::string& e) {
        const std::string j = json(with("meta: {id: x, endian: le, encoding: ASCII}\nseq:\n  - {id: a, type: u1}\n  - {id: b, type: u1, repeat: expr, repeat-expr: 3}\n  - {id: s, type: strz}\ninstances:\n  v:\n    value: '" + e + "'\n", "0a010203 6869 00"));
        const size_t at = j.find("\"v\":");
        return at == std::string::npos ? j : j.substr(at + 4, j.size() - at - 5);
    };
    check("7 / -2", value("7 / -2"), "-4");
    check("-7 % 3", value("-7 % 3"), "2");
    check("what binds first", value("a + 2 * 3 == 16 and not false"), "true");
    check("bits", value("(a << 2 | 1) ^ 0xf & ~1"), "39");
    check("a choice", value("a > 5 ? \"big\" : \"small\""), "\"big\"");
    check("a list", value("b[1] + b.size + b.max + b.first"), "9");
    check("a text", value("s + s.length.to_s + s.substring(0, 1)"), "\"hi2h\"");
    check("a number in a text", value("\"0x1f\".length + \"1f\".to_i(16)"), "35");
    check("bytes", value("[0x41, 0x42].as<bytes>.to_s(\"ASCII\")"), "\"AB\"");
    check("the stream", value("_io.pos + _io.size"), "14");
    has("no such field", page(with("meta: {id: x}\nseq:\n  - {id: a, type: u1, if: nope}\n", "00")), "nope");
    has("divided by nothing", page(with("meta: {id: x}\ninstances:\n  v: {value: 1 / 0}\n", "00")), "0");
    has("no endian", page(with("meta: {id: x}\nseq:\n  - {id: a, type: u2}\n", "0000")), "needs an endian");
    has("no such type", page(with("meta: {id: x}\nseq:\n  - {id: a, type: nope}\n", "0000")), "there is no type nope");
    has("without end", page(with("meta: {id: x}\ntypes:\n  e: {seq: []}\nseq:\n  - {id: a, type: e, repeat: eos}\n", "00")), "read again without end");
    has("in itself", page(with("meta: {id: x}\nseq:\n  - {id: a, type: x}\n", "00")), "nested deeper than");
    has("by itself", page(with("meta: {id: x}\ninstances:\n  p: {value: q}\n  q: {value: p}\n", "00")), "needs itself");
    // An order that the file says.
    const std::string order = "meta:\n  id: x\nseq:\n  - {id: mark, type: u1}\n  - {id: v, type: in}\ntypes:\n  in:\n    meta:\n      endian:\n        switch-on: _root.mark\n        cases: {1: le, 2: be}\n    seq:\n      - {id: n, type: u2}\n";
    check("little", json(with(order, "010100")), "{\"mark\":1,\"v\":{\"n\":1}}");
    check("big", json(with(order, "020100")), "{\"mark\":2,\"v\":{\"n\":256}}");
    has("neither", page(with(order, "030100")), "no endian for 3");

    std::string title;
    std::vector<std::string> endings;
    std::string text;
    check("about it", slurp(dir + "/record.ksy", &text) && ks_about(text, &title, &endings));
    check("its title", title + (endings.empty() ? "" : " ." + endings[0]), "Recorder's log .rec");
    check("not a .ksy", !ks_about("a: 1\n", &title, &endings));
    has("not YAML", page(with("meta: [", "00")), "x.ksy");
}

static void shown() {
    // Each byte's own value, and a value's bytes.
    const std::shared_ptr<MsgTree> t = tree(ask("cbor", unhex("a26161016162820203")));
    auto at = [&](u64 b) { const u32 n = t->at_byte(b); return n == MsgNode::kNone ? "none" : t->path(n) + " " + std::to_string((*t)[n].at) + "+" + std::to_string((*t)[n].len) + " " + std::to_string((*t)[n].head); };
    check("byte 3", at(3), "a 1+3 3");
    check("byte 7", at(7), "b[0] 7+1 1");
    check("byte 5", at(5), "b 4+5 3");
    check("the first", at(0), " 0+9 1");
    check("past it", at(9), "none");

    MsgPage p(t, "x.cbor");
    const std::string shut = p.fill().text;
    has("a closed list says what it has", shut, "\xE2\x96\xB8 b  [2, 3]  2 items");
    const u32 deep = t->at_byte(8);
    check("not shown yet", std::to_string(p.line_of(deep)), "-1");
    p.reveal(deep);
    (void)p.fill();
    check("shown", p.line_of(deep) > 0 && p.node_at(static_cast<u64>(p.line_of(deep))) == deep);
    MsgPage again(tree(ask("cbor", unhex("a26161056162820203"))), "x.cbor");
    again.carry(p);
    has("what was open stays open", again.fill().text, "[1]: 3");
    again.close_all();
    check("all closed", again.fill().text.find("[1]") == std::string::npos);

    // A long list: some of it, then more.
    std::string longer = unhex("991388");
    longer.append(5000, '\x01');
    MsgPage many(tree(ask("cbor", longer)), "x");
    many.set_open(0, true);
    const MsgPage::Text first = many.fill();
    has("the rest", first.text, "3,000 more (Enter shows them)");
    const u64 last = static_cast<u64>(std::count(first.text.begin(), first.text.end(), '\n')) - 1;
    check("its line", many.more_at(last) || many.more_at(last + 1));
    many.show_more(0, MsgPage::kAfter);
    many.show_more(0, MsgPage::kAfter);
    check("all", many.fill().text.find("(Enter shows them)") == std::string::npos);
    MsgPage far(many.tree().nodes.empty() ? nullptr : tree(ask("cbor", longer)), "x");
    far.reveal(far.tree().at_byte(4003));  // (the 4,001st)
    const std::string around = far.fill().text;
    has("one far down: those before it", around, "3,000 before (Enter shows them)\n00000bbb      [3000]: 1");
    has("itself, and all after", around, "[4000]: 1  unsigned\n");
    check("none more", around.find(" more (") == std::string::npos);
    far.show_more(0, MsgPage::kBefore);
    has("and more before", far.fill().text, "1,000 before (Enter shows them)");
    check("the runs", first.off.size() == first.style.size() || first.off.size() == first.style.size() + 1);

    // From a byte on, and by an ending.
    MsgAsk from = ask("cbor", unhex("ffff83010203"));
    from.from = 2;
    check("from a byte on", json(from), "[1,2,3]");
    has("said", page(from), "All 4 bytes from 0x2 on read");
    check("by its ending", std::string(msg_guess("a/b.cbor", "zz") ? msg_guess("a/b.cbor", "zz")->id : "none"), "cbor");
    check("text is none of them", msg_guess("a.txt", "Hello, this is only text.\n") == nullptr);
    // Deeper than any stack.
    std::string nested(100'000, '\x81');
    has("deep", page(ask("cbor", nested)), "deep");
    nested.assign(100'000, '\x91');
    has("deep MessagePack", page(ask("msgpack", nested)), "deep");
}

int main(int argc, char** argv) {
    dir = argc > 1 ? argv[1] : "tests/messages";
    cbor();
    msgpack();
    protobuf();
    by_proto();
    kaitai();
    shown();
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::puts("ok");
    return 0;
}

// Packets from named fields (packet.hpp), sequences of them run against
// devices simulated here on a serial port, a CAN bus and SPI
// (packetrun.hpp), and how they reach a link (packetlink.hpp). The CRCs'
// expected values are the published ones of "123456789"; what the simulated
// devices speak is written out by hand, not by the code under test.
#include <cstdio>
#include <functional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "packet.hpp"
#include "packetlink.hpp"
#include "packetrun.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void yes(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }
static void has(const std::string& what, const std::string& got, const std::string& part) { check(what, got.find(part) != std::string::npos ? part : got, part); }

static std::string bytes(std::initializer_list<int> v) {
    std::string s;
    for (const int x : v) s += static_cast<char>(x);
    return s;
}
constexpr u64 kMs = 1'000'000;

static PacketBook book(std::string_view json) {
    std::vector<std::string> errors;
    PacketBook b = packet_book_read(json, &errors);
    for (const std::string& e : errors) check("the file has no mistake", e, "");
    return b;
}
static std::string errors_of(std::string_view json) {
    std::vector<std::string> errors;
    (void)packet_book_read(json, &errors);
    std::string s;
    for (const std::string& e : errors) s += (s.empty() ? "" : "\n") + e;
    return s;
}
static std::string built(const PacketBook& b, std::string_view name, const PacketValues& with = {}, const PacketValues& kept = {}) {
    std::string out, why;
    return packet_build(*b.packet(name), with, kept, &out, &why) ? packet_hex(out) : why;
}
static std::string read(const PacketBook& b, std::string_view name, std::string_view raw) {
    PacketRead r;
    std::string why;
    return packet_read(*b.packet(name), raw, &r, &why) ? r.words() : why;
}

// ---------------------------------------------------------------- CRCs

static void test_crcs() {
    const std::pair<const char*, const char*> want[] = {
        {"crc8", "F4"}, {"crc8-j1850", "4B"}, {"crc8-maxim", "A1"}, {"crc8-sensirion", "F7"}, {"crc16-ccitt", "29B1"}, {"crc16-xmodem", "31C3"},
        {"crc16-x25", "906E"}, {"crc16-modbus", "4B37"}, {"crc32", "CBF43926"}, {"crc32c", "E3069283"}, {"sum8", "DD"}, {"lrc", "23"}, {"xor8", "31"}};
    for (const auto& [name, value] : want) {
        const std::string json = std::string(R"({"links": {"u": {"serial": "board"}}, "packets": {"p": {"fields": [{"name": "t", "type": "text", "size": 9, "value": "123456789"}], "crc": {"type": ")") + name + R"(", "endian": "big"}}}})";
        const PacketBook b = book(json);
        std::string hex;
        for (const char* p = value; *p; p += 2) hex += (hex.empty() ? "" : " ") + std::string(p, 2);
        check(name, built(b, "p"), "31 32 33 34 35 36 37 38 39 " + hex);
    }
    // One of its own: CRC-16/KERMIT, and Sensirion's CRC-8 as its data sheets describe it (0xBEEF: 0x92).
    const PacketBook own = book(R"({"links": {"u": {"serial": "board"}}, "packets": {
      "kermit": {"fields": [{"name": "t", "type": "text", "size": 9, "value": "123456789"}], "crc": {"width": 16, "poly": "0x1021", "init": 0, "xorout": 0, "reflect": true, "endian": "big"}},
      "sht": {"fields": [{"name": "t", "type": "u16be", "value": "0xBEEF"}], "crc": {"width": 8, "poly": "0x31", "init": "0xFF"}}}})");
    check("CRC-16/KERMIT", built(own, "kermit"), "31 32 33 34 35 36 37 38 39 21 89");
    check("Sensirion's", built(own, "sht"), "BE EF 92");
}

// ---------------------------------------------------------------- bytes

static const char* const kFields = R"({"links": {"u": {"serial": "/dev/ttyACM0", "baud": 115200}}, "packets": {
  "all": {"start": "AA 55", "fields": [
    {"name": "len", "type": "u8", "length": true},
    {"name": "cmd", "type": "u8", "value": "READ | FAST", "values": {"READ": 1, "WRITE": 2, "FAST": "0x80"}},
    {"name": "count", "type": "u16be", "value": 258},
    {"name": "delta", "type": "i16le", "value": -2},
    {"name": "temp", "type": "i16le", "scale": 0.1, "value": 21.5},
    {"name": "gain", "type": "f32le", "value": 1.5},
    {"name": "tag", "type": "text", "size": 4, "value": "ab"},
    {"name": "raw", "type": "bytes", "value": "DE AD"}], "crc": "xor8"},
  "big": {"fields": [{"name": "n", "type": "u64le"}]}
}})";

static void test_build() {
    const PacketBook b = book(kFields);
    // len: 1 + 2 + 2 + 2 + 4 + 4 + 2, and no CRC.
    const std::string all = "AA 55 11 81 01 02 FE FF D7 00 00 00 C0 3F 61 62 00 00 DE AD ";
    u8 x = 0;
    for (const int v : {0x11, 0x81, 1, 2, 0xFE, 0xFF, 0xD7, 0, 0, 0, 0xC0, 0x3F, 0x61, 0x62, 0, 0, 0xDE, 0xAD}) x = static_cast<u8>(x ^ v);
    char crc[4];
    std::snprintf(crc, sizeof crc, "%02X", x);
    check("every kind of field", built(b, "all"), all + crc);
    has("other values", built(b, "all", {{"cmd", "WRITE"}, {"count", "0x10 * 2"}, {"temp", "-0.1"}, {"raw", ""}}), "AA 55 0F 02 00 20 FE FF FF FF 00 00 C0 3F 61 62 00 00 ");
    check("64 bits, all of them", built(b, "big", {{"n", "0xFFFFFFFFFFFFFFFE"}}), "FE FF FF FF FF FF FF FF");
    check("a kept value", built(b, "big", {{"n", "$seq + 1"}}, {{"seq", "41"}}), "2A 00 00 00 00 00 00 00");
    has("too large", built(b, "all", {{"cmd", "256"}}), "cmd: 256 does not fit u8 (0 to 255)");
    has("too large once scaled", built(b, "all", {{"temp", "5000"}}), "temp: 5000 does not fit i16le (-3276.8 to 3276.7)");
    has("no field of it", built(b, "all", {{"nope", "1"}}), "all has no field nope");
    has("the length is blit's", built(b, "all", {{"len", "1"}}), "len: it counts");
    has("a name not known", built(b, "all", {{"cmd", "ERASE"}}), "cmd: \"ERASE\": ");
    has("not hex", built(b, "all", {{"raw", "XY"}}), "raw: \"XY\" is not hex bytes");
    has("text too long", built(b, "all", {{"tag", "abcde"}}), "tag: 5 bytes, and there is room for 4");

    std::string raw, why;
    yes("built", packet_build(*b.packet("all"), {{"cmd", "WRITE"}}, {}, &raw, &why));
    PacketRead r;
    yes("read back", packet_read(*b.packet("all"), raw, &r, &why));
    check("its value's name", r.field("cmd")->text, "WRITE");
    check("a scaled one", r.field("temp")->text, "21.5");
    check("a float", r.field("gain")->raw, "1.5");
    raw.back() = static_cast<char>(raw.back() ^ 1);
    yes("a wrong CRC", !packet_read(*b.packet("all"), raw, &r, &why) && r.crc_wrong);
    check("said", why, "its CRC is wrong");
    check("cut short", read(b, "all", std::string_view(raw).substr(0, 3)), "only 3 bytes");
    check("another packet", read(b, "all", bytes({1, 2, 3, 4, 5})), "other start bytes");

    const auto is = [&](std::string_view field, std::string_view want, const PacketValues& kept = {}) {
        why.clear();
        const PacketField& f = *b.packet("all")->field(field);
        const bool ok = packet_check(f, *r.field(field), want, kept, &why);
        return !why.empty() ? why : ok ? "yes" : "no";
    };
    raw.back() = static_cast<char>(raw.back() ^ 1);
    yes("read again", packet_read(*b.packet("all"), raw, &r, &why));
    for (const auto& [field, want, says] : std::initializer_list<std::tuple<const char*, const char*, const char*>>{
             {"cmd", "WRITE", "yes"}, {"cmd", "2", "yes"}, {"cmd", "READ", "no"}, {"cmd", "!= READ", "yes"}, {"count", "200..300", "yes"}, {"count", "> 258", "no"}, {"count", ">= 258", "yes"},
             {"delta", "-2", "yes"}, {"delta", "< 0", "yes"}, {"temp", "21.5", "yes"}, {"temp", "20..21", "no"}, {"temp", "-40..85", "yes"}, {"gain", "1.5", "yes"}, {"tag", "ab", "yes"}, {"tag", "!= ab", "no"}, {"raw", "de ad", "yes"}})
        check(std::string(field) + " " + want, is(field, want), says);
    check("against a kept one", is("count", "$last + 1", {{"last", "257"}}), "yes");
    has("nothing kept", is("count", "$last + 1"), "count: ");
}

static void test_book() {
    check("the example has no mistake", errors_of(packet_book_example()), "");
    check("not JSON", errors_of("{").substr(0, 14), "it is not JSON");
    const auto one = [](const std::string& packets, const std::string& sequences = "") {
        return errors_of(R"({"links": {"u": {"serial": "board"}, "c": {"can": "can0"}, "s": {"spi": "/dev/spidev0.0"}}, "packets": {)" + packets + R"(}, "sequences": {)" + sequences + "}}");
    };
    has("a link nowhere", errors_of(R"({"links": {"x": {"baud": 9600}}})"), "x: a link says where it is");
    has("an SPI mode", errors_of(R"({"links": {"x": {"spi": "/dev/spidev0.0", "mode": 4}}})"), "an SPI mode is 0 to 3");
    has("no link said", one(R"("p": {"fields": []})"), "p: which \"link\"");
    has("a link not there", one(R"("p": {"link": "z", "fields": []})"), "p: no link called z");
    has("no id on CAN", one(R"("p": {"link": "c", "fields": [{"name": "a", "type": "u8"}]})"), "p: on CAN a packet has an \"id\"");
    has("no CRC called that", one(R"("p": {"link": "u", "fields": [{"name": "a", "type": "u8"}], "crc": "crc99"})"), "crc99");
    has("the rest is last", one(R"("p": {"link": "u", "fields": [{"name": "a", "type": "bytes"}, {"name": "b", "type": "u8"}]})"), "p: ");
    has("a default that does not fit", one(R"("p": {"link": "u", "fields": [{"name": "a", "type": "u8", "value": 300}]})"), "p: a: 300 does not fit u8");
    const std::string p = R"("p": {"link": "u", "fields": [{"name": "a", "type": "u8"}]}, "s": {"link": "s", "fields": [{"name": "a", "type": "bytes"}]}, "r": {"link": "u", "fields": [{"name": "a", "type": "bytes"}]})";
    has("a packet not there", one(p, R"("q": [{"send": "x"}])"), "q, step 1: no packet called x");
    has("a field not there", one(p, R"("q": [{"send": "p", "with": {"b": 1}}])"), "q, step 1: p has no field b");
    has("nothing in it", one(p, R"("q": [{}])"), "q, step 1: it says none of");
    has("no end to it", one(p, R"("q": [{"expect": "r"}])"), "where a r ends cannot be told");
    has("SPI has to know how much", one(p, R"("q": [{"expect": "s"}])"), "how much to read for a s is not known");
}

// ---------------------------------------------------------------- sequences

// A sequence run with a device: it is given what was sent and gives back
// what comes, each piece as long after as it says.
struct Piece {
    u64 after_ms;
    std::string bytes;
    u32 id = 0;
};
using Device = std::function<std::vector<Piece>(const PacketRun::Send&)>;

static std::string run(const PacketBook& b, std::string_view name, const Device& device, std::vector<PacketRun::Said>* said = nullptr, u64* took = nullptr, PacketValues* kept = nullptr) {
    PacketRun r(b, *b.sequence(name));
    u64 now = kMs;
    std::vector<std::tuple<u64, std::string, Piece>> coming;
    r.start(now);
    for (int i = 0; i < 100'000 && !r.over(); ++i, now += kMs) {
        PacketRun::Send s;
        while (r.next(now, &s)) {
            for (Piece& p : device(s)) coming.emplace_back(now + p.after_ms * kMs, s.link, std::move(p));
            r.sent(s.number, "", now);
        }
        for (size_t k = 0; k < coming.size();) {
            const auto [at, link, piece] = coming[k];
            if (at > now) {
                ++k;
                continue;
            }
            coming.erase(coming.begin() + static_cast<std::ptrdiff_t>(k));
            r.came(link, piece.bytes, piece.id, piece.id > 0x7FF, now);
        }
        r.look(now);
        if (said)
            for (PacketRun::Said& x : r.said()) said->push_back(std::move(x));
    }
    if (took) *took = r.took();
    if (kept) *kept = r.kept();
    return !r.over() ? "never over" : r.passed() ? "passed" : r.failure();
}

static u32 modbus(std::string_view s) {
    u32 c = 0xFFFF;
    for (const char x : s) {
        c ^= static_cast<u8>(x);
        for (int i = 0; i < 8; ++i) c = c & 1 ? c >> 1 ^ 0xA001 : c >> 1;
    }
    return c;
}
static std::string sealed(std::string body) {  // (AA 55, the body, its CRC low byte first)
    const u32 c = modbus(body);
    return bytes({0xAA, 0x55}) + body + bytes({static_cast<int>(c & 0xFF), static_cast<int>(c >> 8)});
}

// The example file's sensor: 21.5 degrees, 3.3 V.
static void test_serial() {
    const PacketBook b = book(packet_book_example());
    int asked = 0;
    bool busy = false, silent = false, torn = false;
    const Device sensor = [&](const PacketRun::Send& s) -> std::vector<Piece> {
        ++asked;
        check("a request's length and command", packet_hex(std::string_view(s.bytes).substr(0, 4)), "AA 55 02 01");
        check("its CRC", s.bytes, sealed(s.bytes.substr(2, 3)));
        if (silent) return {};
        const int value = s.bytes[4] ? 33 : 215;
        std::string r = sealed(bytes({4, 0x81, busy, value & 0xFF, value >> 8}));
        busy = false;
        if (!torn) return {{3, r}};
        torn = false;
        std::string bad = r;
        bad[6] = static_cast<char>(bad[6] ^ 0x40);
        // (Noise, one with a wrong CRC, then the good one in two halves.)
        return {{1, "\r\nboot ok\xAA"}, {2, bad}, {4, r.substr(0, 5)}, {9, r.substr(5)}};
    };
    std::vector<PacketRun::Said> said;
    u64 took = 0;
    check("both sensors", run(b, "both sensors", sensor, &said, &took), "passed");
    check("two requests", std::to_string(asked), "2");
    yes("it waited between them", took >= 106 * kMs && took < 120 * kMs);
    has("what came is said", said.empty() ? "" : said.front().text, "reading  len=4 cmd=129 status=OK value=21.5  (3.0 ms)");

    torn = true;
    check("a reply among noise, in pieces", run(b, "both sensors", sensor), "passed");

    asked = 0, busy = true, said.clear();
    check("busy at first", run(b, "both sensors", sensor, &said), "passed");
    check("asked again", std::to_string(asked), "3");
    has("and said so", said.empty() ? "" : said.front().text, "step 1: reading: status is BUSY, not OK; again");

    silent = true, asked = 0;
    check("nothing answers", run(b, "both sensors", sensor, nullptr, &took), "step 1: no reading within 500 ms (tried 3 times)");
    check("as often as it may be", std::to_string(asked), "3");
    yes("each waited for", took >= 1500 * kMs && took < 1510 * kMs);
}

// A sequence that goes by what came before: a login with a challenge, and numbers that count.
static void test_kept() {
    const PacketBook b = book(R"({"links": {"u": {"serial": "board"}}, "packets": {
      "hello": {"start": "10", "fields": [{"name": "ver", "type": "u8", "value": 2}]},
      "challenge": {"start": "11", "fields": [{"name": "nonce", "type": "bytes", "size": 3}, {"name": "seq", "type": "u16le"}]},
      "login": {"start": "12", "fields": [{"name": "nonce", "type": "bytes", "size": 3}, {"name": "seq", "type": "u16le"}]},
      "welcome": {"start": "13", "fields": [{"name": "seq", "type": "u16le"}]}},
      "sequences": {"login": {"times": 2, "steps": [
        {"send": "hello", "expect": "challenge", "keep": ["nonce", "seq"]},
        {"send": "login", "with": {"nonce": "$nonce", "seq": "$seq + 1"}, "expect": "welcome", "where": {"seq": "$seq + 2"}, "timeout": 50}]}}})");
    int seq = 0x1FF, rounds = 0, step = 2;
    const Device d = [&](const PacketRun::Send& s) -> std::vector<Piece> {
        if (s.bytes[0] == 0x10) return ++rounds, std::vector<Piece>{{1, bytes({0x11, 7, 8, 9, seq & 0xFF, seq >> 8})}};
        check("the login", packet_hex(s.bytes), "12 07 08 09 00 02");
        return {{1, bytes({0x13, (seq + step) & 0xFF, (seq + step) >> 8})}};
    };
    PacketValues kept;
    check("a login", run(b, "login", d, nullptr, nullptr, &kept), "passed");
    check("twice", std::to_string(rounds), "2");
    check("kept", kept["nonce"] + ", " + kept["seq"], "07 08 09, 511");
    step = 5;
    check("one out of step", run(b, "login", d), "step 2 of round 1: welcome: seq is 516, not $seq + 2");
}

static void test_can() {
    const PacketBook b = book(R"({"links": {"bus": {"can": "can0"}}, "packets": {
      "read id": {"id": "0x7E0", "fields": [{"name": "len", "type": "u8", "is": 3}, {"name": "service", "type": "u8", "is": "0x22"}, {"name": "did", "type": "u16be"}]},
      "id": {"id": "0x7E8", "fields": [{"name": "len", "type": "u8"}, {"name": "service", "type": "u8", "is": "0x62"}, {"name": "did", "type": "u16be"}, {"name": "data", "type": "bytes"}]},
      "wide": {"id": "0x18DA00F1", "fields": [{"name": "a", "type": "u8"}]}},
      "sequences": {"vin": [{"send": "read id", "with": {"did": "0xF190"}, "expect": "id", "where": {"did": "0xF190", "data": "57 56 57"}, "timeout": 100}], "wide": [{"send": "wide"}]}})");
    yes("29 bits are an extended id", b.packet("wide")->extended && !b.packet("id")->extended);
    const Device ecu = [&](const PacketRun::Send& s) -> std::vector<Piece> {
        check("the request", std::to_string(s.id) + " " + packet_hex(s.bytes), "2016 03 22 F1 90");
        // (Another node's, one still "pending", and the answer.)
        return {{1, bytes({1, 2, 3}), 0x123}, {2, bytes({3, 0x7F, 0x22, 0x78}), 0x7E8}, {5, bytes({6, 0x62, 0xF1, 0x90, 'W', 'V', 'W'}), 0x7E8}};
    };
    check("a CAN node", run(b, "vin", ecu), "passed");
    const Device wrong = [](const PacketRun::Send&) -> std::vector<Piece> { return {{2, bytes({3, 0x7F, 0x22, 0x31}), 0x7E8}}; };
    has("what came instead is said", run(b, "vin", wrong), "step 1: no id within 100 ms (03 7F 22 31 came, but service is 127, not 0x62)");
}

static void test_spi() {
    const PacketBook b = book(R"({"links": {"flash": {"spi": "/dev/spidev0.0", "hz": 1000000, "fill": "0xFF"}}, "packets": {
      "read id": {"fields": [{"name": "cmd", "type": "u8", "is": "0x9F"}]},
      "jedec": {"fields": [{"name": "maker", "type": "u8", "values": {"Winbond": "0xEF"}}, {"name": "type", "type": "u16be"}]},
      "status": {"fields": [{"name": "cmd", "type": "u8", "is": 5}, {"name": "pad", "type": "u8"}]},
      "ready": {"fields": [{"name": "x", "type": "skip", "size": 1}, {"name": "wip", "type": "u8"}]}},
      "sequences": {
        "id": [{"send": "read id", "expect": "jedec", "where": {"maker": "Winbond", "type": "0x4018"}}],
        "poll": [{"send": "status", "expect": "ready", "overlap": true, "where": {"wip": 0}, "retries": 5}],
        "poll once": [{"send": "status", "expect": "ready", "overlap": true, "where": {"wip": 0}}]}})");
    int left = 3;
    const Device flash = [&](const PacketRun::Send& s) -> std::vector<Piece> {
        if (s.bytes[0] == static_cast<char>(0x9F)) {
            check("a read is clocked out", packet_hex(s.bytes), "9F FF FF FF");
            return {{0, bytes({0xFF, 0xEF, 0x40, 0x18})}};
        }
        check("in the same clocks", packet_hex(s.bytes), "05 00");
        return {{0, bytes({0xFF, left > 0 ? left-- : 0})}};
    };
    check("an SPI flash", run(b, "id", flash), "passed");
    check("polled until it is done", run(b, "poll", flash), "passed");
    left = 3;
    check("not done", run(b, "poll once", flash), "step 1: ready: wip is 3, not 0");
    const Device shorter = [](const PacketRun::Send&) -> std::vector<Piece> { return {{0, bytes({0, 0})}}; };
    has("too little back", run(b, "id", shorter), "the transfer gave back only 2 bytes");
}

static void test_run_edges() {
    const PacketBook b = book(packet_book_example());
    PacketRun r(b, *b.sequence("both sensors"));
    PacketRun::Send s, none;
    r.start(kMs);
    yes("a send", r.next(kMs, &s));
    yes("once", !r.next(kMs, &none));
    r.sent(s.number, "the port is gone", 2 * kMs);
    check("a send that failed", r.failure(), "step 1: read was not sent: the port is gone");

    // The reply before the news that the request went out, and that news after it.
    PacketRun q(b, *b.sequence("both sensors"));
    q.start(kMs);
    yes("a send", q.next(kMs, &s));
    q.came("mcu", sealed(bytes({4, 0x81, 0, 215, 0})), 0, false, 2 * kMs);
    check("a step on", std::to_string(q.step()), "1");
    q.sent(s.number, "", 2 * kMs);
    q.look(103 * kMs);
    check("another step on", std::to_string(q.step()), "2");
    yes("the next one", q.next(103 * kMs, &none));
    q.sent(s.number, "late news", 104 * kMs);
    yes("not taken for its own", !q.over());
    q.stop("stopped", 105 * kMs);
    check("stopped", q.failure(), "step 3: stopped");
}

// ---------------------------------------------------------------- links

static void test_links() {
    const PacketBook b = book(R"({"links": {
      "u": {"serial": "/dev/ttyACM0", "baud": 9600}, "c": {"can": "can0"}, "a": {"can": "slcan:/dev/ttyACM1", "bitrate": 500000},
      "s": {"spi": "/dev/spidev0.1", "hz": 2000000, "mode": 3}, "f": {"spi": "ftdi://ftdi:232h/1", "cs": 1}, "own": {"spi": {"command": ["my-spi", "--bus", "2"]}}, "odd": {"spi": "COM3"}}})");
    PacketWay w;
    std::string why;
    const auto way = [&](const char* name) { return why.clear(), w = {}, packet_way(*b.link(name), {}, {}, &w, &why); };
    const PacketFrame f{bytes({1, 0xAB}), 0x12, false};
    yes("a serial port", way("u") && w.holds && !w.runs);
    check("its bytes as they are", packet_wire(*b.link("u"), f), f.bytes);
    yes("SocketCAN", way("c") && w.runs && w.echoes && !w.link.input);
    const std::vector<std::string> send = packet_run_argv(*b.link("c"), f);
    check("sent by cansend", send.back(), "012#01AB");
    check("CAN FD", packet_run_argv(*b.link("c"), {std::string(12, 'x'), 0x18DA00F1, true}).back().substr(0, 11), "18DA00F1##1");
    yes("python-can", way("a") && w.says_ready && w.link.input);
    check("a line to it", packet_wire(*b.link("a"), {bytes({9}), 0x18DA00F1, true}), "send 18DA00F1 1 09\n");
    yes("spidev", way("s") && w.says_ready);
    has("said", w.what, "/dev/spidev0.1, 2 MHz, mode 3");
    check("a transfer", packet_wire(*b.link("s"), f), "xfer 01AB\n");
    yes("an FTDI cable", way("f"));
    check("its chip select", w.link.argv.back(), "1");
    check("one the desk knows as USB's", w.claim.device.kind, "ftdi");
    yes("a program of one's own", way("own") && !w.holds && w.runs);
    check("given the bytes", packet_run_argv(*b.link("own"), f).back(), "01AB");
    yes("none that is known", !way("odd"));
    has("said", why, "odd: an SPI device is");
    has("9 bytes on CAN", packet_refused(*b.link("c"), {std::string(9, 'x')}), "9 bytes do not make a CAN frame");
    check("9 bytes on serial", packet_refused(*b.link("u"), {std::string(9, 'x')}), "");

    std::string t = "ready\n(1.000000) can 123#0102\nsent\n(1.0";
    PacketCame c = packet_came(*b.link("a"), &t);
    yes("lines read", c.ready && c.sent == 1 && c.frames.size() == 1 && c.frames[0].id == 0x123 && c.frames[0].bytes == bytes({1, 2}));
    check("half a line waits", t, "(1.0");
    t = "(1.500000) can0 123#0102\n(1.600000) can0 18DA00F1#09\n(1.700000) can0 123#R\n";
    c = packet_came(*b.link("c"), &t);
    yes("candump's too", c.frames.size() == 2 && c.frames[1].extended);
    t = "rx FFEF40\nerror no such device\n";
    c = packet_came(*b.link("s"), &t);
    check("a transfer's", c.frames.empty() ? "" : packet_hex(c.frames[0].bytes), "FF EF 40");
    check("an error's", c.why, "no such device");
}

// A packet that is only read, in captures: known by its port, with no link;
// and where in a packet each field's bytes are.
static void test_read_only() {
    const PacketBook b = book(R"({"packets": {"reading": {"port": 5005, "start": "AA 55", "fields": [
        {"name": "kind", "type": "u8"}, {"name": "x", "type": "skip", "size": 2}, {"name": "value", "type": "i16le", "scale": 0.1}]}}})");
    const PacketSpec* const p = b.packet("reading");
    yes("read without a link", p && p->link.empty() && p->port == 5005);
    if (!p) return;
    PacketRead r;
    std::string why, places;
    yes("its bytes read", packet_read(*p, bytes({0xAA, 0x55, 1, 0, 0, 0xE1, 0}), &r, &why));
    for (const PacketRead::Field& f : r.fields) places += f.name + "=" + f.text + " " + std::to_string(f.at) + "+" + std::to_string(f.size) + " ";
    check("each field's place", places, "kind=1 2+1 value=22.5 5+2 ");
    std::vector<std::string> errors;
    (void)packet_book_read(R"({"packets": {"a": {"port": 1, "fields": [{"name": "n", "type": "u8"}]}}, "sequences": {"s": [{"send": "a"}]}})", &errors);
    has("it cannot be sent", errors.empty() ? "" : errors.front(), "only read in packet captures");
    errors.clear();
    (void)packet_book_read(R"({"packets": {"a": {"port": 70000, "fields": [{"name": "n", "type": "u8"}]}}})", &errors);
    has("no such port", errors.empty() ? "" : errors.front(), "70000");
}

int main() {
    test_read_only();
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    test_crcs();
    test_build();
    test_book();
    test_serial();
    test_kept();
    test_can();
    test_spi();
    test_run_edges();
    test_links();
    if (!failed) std::printf("ok\n");
    return failed != 0;
}

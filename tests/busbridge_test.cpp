// The bridges to a design's bus (busbridge.hpp): what Vivado's session is
// asked and answers, the packets of LiteX's server byte by byte (as its
// own etherbone.py packs them), a project's own commands, and a register
// of any width made into the bus's words and back, its neighbours in the
// same word left as they are.
#include <cstdio>
#include <string>

#include "busbridge.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string bytes(std::string_view s) {
    std::string out;
    char b[4];
    for (size_t i = 0; i < s.size(); ++i) std::snprintf(b, sizeof b, "%02x", static_cast<unsigned char>(s[i])), out += b, out += i % 4 == 3 ? " " : "";
    return out;
}

static std::string words(const std::vector<BusWord>& all) {
    std::string out;
    char b[48];
    for (const BusWord& w : all) std::snprintf(b, sizeof b, "%c %llx=%x ", w.write ? 'w' : 'r', static_cast<unsigned long long>(w.address), w.value), out += b + (w.why.empty() ? std::string() : "(" + w.why + ") ");
    return out;
}

static void test_vivado() {
    const std::vector<BusWord> asked = {{0x40000004, 6, true}, {0x40000008, 0, false}};
    const std::string tcl = axi_master_tcl("", asked);
    const auto has = [&](const std::string& t, const char* s) { return t.find(s) != std::string::npos ? std::string("yes") : t; };
    check("the words it is given", has(tcl, "foreach {::blit_k ::blit_x ::blit_d} {write 40000004 00000006 read 40000008 -}"), "yes");
    check("the first bridge", has(tcl, "[lindex [get_hw_axis -quiet -of_objects [current_hw_device]] 0]"), "yes");
    check("one by its name, nothing else in it", has(axi_master_tcl("hw_axi_2; exit", asked), "[current_hw_device] hw_axi_2exit] 0]"), "yes");
    int depth = 0;
    for (const char c : tcl) depth += c == '{' ? 1 : c == '}' ? -1 : 0;
    check("its braces", std::to_string(depth), "0");
    const auto answer = [&](const char* text, std::vector<BusWord> w) {
        std::string why;
        return axi_master_read(text, &w, &why) ? words(w) : "why: " + why;
    };
    check("answered", answer("40000004 00000006 OKAY\n40000008 0000002a OKAY\n", asked), "w 40000004=6 r 40000008=2a ");
    check("both words of 64 bits", answer("40000000 0000000900000013 OKAY\n40000004 0000000900000013 OKAY\n", {{0x40000000, 0, false}, {0x40000004, 0, false}}), "r 40000000=13 r 40000004=9 ");
    check("refused by the bus", answer("40000004 00000006 DECERR\n40000008 0000002a OKAY\n", asked), "w 40000004=6 (the bus answered DECERR) r 40000008=2a ");
    check("refused by Vivado", answer("40000004 00000006 OKAY\r\n40000008 ! ERROR: [Labtoolstcl 44-513] timed out\n", asked), "why: 0x40000008: ERROR: [Labtoolstcl 44-513] timed out");
    check("not all of it", answer("40000004 00000006 OKAY\n", asked), "why: 0x40000008: no answer");
}

static void test_litex() {
    const std::vector<BusWord> asked = {{0xf0000800, 5, true}, {0xf0000804, 1, true}, {0xf0000808, 0, false}, {0xf0000004, 0, false}, {0xf0000000, 1, true}};
    check("its packets", bytes(etherbone_ask(asked)),
          "4e6f1044 00000000 000f0200 f0000800 00000005 00000001 "
          "4e6f1044 00000000 000f0002 00000000 f0000808 f0000004 "
          "4e6f1044 00000000 000f0100 f0000000 00000001 ");
    const std::string answer = std::string("CommUART:localhost:1234") + std::string("\x4e\x6f\x10\x44\0\0\0\0\0\x0f\2\0\0\0\0\0\x12\x34\x56\x78\0\0\0\x2a", 24);
    EtherboneAnswer a(asked);
    std::string done;
    for (const char c : answer) a.feed({&c, 1}), done += a.done() ? '1' : '0';
    check("answered, a byte at a time", words(a.words()), "w f0000800=5 w f0000804=1 r f0000808=12345678 r f0000004=2a w f0000000=1 ");
    check("done at its last byte", done.substr(done.size() - 2), "01");
    check("nothing to wait for after writes", EtherboneAnswer({{0, 1, true}}).done() ? "yes" : "no", "yes");
    std::vector<BusWord> many;
    for (u64 i = 0; i < 300; ++i) many.push_back({i * 4, 0, false});
    check("no more than a record holds", std::to_string(etherbone_ask(many).size()), std::to_string(2 * 16 + 300 * 4));
}

static void test_command() {
    BusBridge b;
    b.read = "peek {addr}";
    std::string why;
    check("a read", bridge_command(b, {0x40000008, 0, false}, &why), "peek 0x40000008");
    check("no write", bridge_command(b, {0x40000008, 1, true}, &why) + why, "the bridge has no \"write\" command (.blit/registers.json)");
    b.write = "poke {addr} {value} # {addr}";
    check("a write", bridge_command(b, {0x40000008, 0x13, true}, &why), "poke 0x40000008 0x00000013 # 0x40000008");
    const auto read = [](const char* out) {
        u32 v = 0;
        return bridge_command_read(out, &v) ? std::to_string(v) : std::string("none");
    };
    check("what it printed", read("Info: connected\n0x40000008: 0x0000002a\n") + " " + read("40000008 deadbeef\n") + " " + read("0x2A (ok, not bad)\n") + " " + read("no device\n"), "42 3735928559 42 none");
    std::string kinds;
    for (const BridgeKind& k : bridge_kinds()) kinds += std::string(k.name) + (bridge_kind(k.name) == &k ? " " : "? ");
    check("the kinds", kinds, "vivado litex command ");
}

static SvdRegister reg(const char* name, u64 address, u32 size, const char* access = "read-write") {
    SvdRegister r;
    r.name = name, r.address = address, r.size = size, r.access = access;
    return r;
}

static void test_registers() {
    SvdPeripheral p;
    p.registers = {reg("low", 0x10, 16), reg("high", 0x12, 16), reg("both", 0x18, 64), reg("tx", 0x20, 8), reg("clear", 0x21, 8), reg("version", 0x22, 16, "read-only"), reg("lone", 0x30, 8)};
    p.registers[4].modified = "oneToClear";
    const auto write = [&](size_t i, u64 v, const std::map<u64, u32>& held = {}) {
        std::vector<BusWord> out;
        std::string why;
        return reg_bus_writes(p, p.registers[i], v, held, &out, &why) ? words(out) : "why: " + why;
    };
    check("half a word, the other half as it is", write(1, 0xbeef, {{0x10, 0x11112222}}), "w 10=beef2222 ");
    check("not without knowing it", write(1, 0xbeef), "why: what else is in its word was not read");
    check("two words", write(2, 0x1122334455667788), "w 18=55667788 w 1c=11223344 ");
    check("not beside one that a write clears", write(3, 1, {{0x20, 0}}), "why: the bridge writes 32 bits at a time, and clear in the same word would be changed");
    check("a byte with nothing beside it", write(6, 0x1ff), "w 30=ff ");
    check("which share", std::string(reg_bus_shares(p, p.registers[0]) ? "yes" : "no") + (reg_bus_shares(p, p.registers[6]) ? "yes" : "no"), "yesno");
    check("the words read", words(reg_bus_reads(p.registers[2])) + words(reg_bus_reads(p.registers[1])), "r 18=0 r 1c=0 r 10=0 ");
    u64 v = 0;
    const std::map<u64, u32> held = {{0x10, 0xbeef2222}, {0x18, 1}, {0x1c, 2}};
    check("half a word read", reg_from_bus(p.registers[1], held, &v) ? std::to_string(v) : "no", std::to_string(0xbeef));
    check("two words read", reg_from_bus(p.registers[2], held, &v) ? std::to_string(v) : "no", std::to_string((u64{2} << 32) + 1));
    check("one not read", reg_from_bus(p.registers[6], held, &v) ? "yes" : "no", "no");
}

int main() {
    test_vivado();
    test_litex();
    test_command();
    test_registers();
    if (!failed) std::printf("bus bridges: ok\n");
    return failed ? 1 : 0;
}

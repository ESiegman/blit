// CAN frames and DBC files (can.hpp): a DBC's messages, signals (Intel and
// Motorola, signed, factor and offset, multiplexed, value tables, an
// extended id), frames read from candump's two layouts, python-can's
// logger's and an ASC log's lines, decoded; the VCD written; a KCD file's
// buses; J1939's groups and its messages of several frames; and the bits
// that change.
#include <algorithm>
#include <cstdio>
#include <string>

#include "can.hpp"
#include "canbits.hpp"
#include "j1939.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string values(const std::vector<CanValue>& vs) {
    std::string out;
    for (const CanValue& v : vs) out += (out.empty() ? "" : " | ") + v.name + "=" + v.text;
    return out;
}

static std::string frame_text(std::string_view line) {
    CanFrame f;
    if (!can_frame_read(line, &f)) return "not a frame";
    char b[64];
    std::snprintf(b, sizeof b, "%.6f %s %s%s%s [", f.time, f.iface.c_str(), can_id_text(f.id, f.extended).c_str(), f.remote ? " R" : "", f.fd ? " FD" : "");
    std::string out = b;
    for (const char c : f.data) {
        std::snprintf(b, sizeof b, "%02x", static_cast<unsigned char>(c));
        out += b;
    }
    return out + "]";
}

static const char* kDbc =
    "VERSION \"\"\n\n"
    "BU_: ECU DASH\n"
    "SG_ Stray : 0|8@1+ (1,0) [0|1] \"\" X\n\n"
    "BO_ 291 Engine: 8 ECU\n"
    " SG_ Speed : 0|16@1+ (0.25,0) [0|16383.75] \"rpm\" DASH\n"
    " SG_ Coolant : 16|8@1- (1,-40) [-168|87] \"degC\" DASH\n"
    " SG_ Pressure : 31|12@0+ (0.1,0) [0|409.5] \"kPa\" DASH\n"
    " SG_ Gear : 48|4@1+ (1,0) [0|15] \"\" DASH\n\n"
    "BO_ 512 Mux: 2 ECU\n"
    " SG_ Page M : 0|8@1+ (1,0) [0|255] \"\" DASH\n"
    " SG_ Volts m0 : 8|8@1+ (0.1,0) [0|25.5] \"V\" DASH\n"
    " SG_ Amps m1 : 8|8@1- (1,0) [-128|127] \"A\" DASH\n\n"
    "BO_ 2566844672 J1939: 8 ECU\n"
    " SG_ Load : 8|8@1+ (1,0) [0|250] \"%\" DASH\n\n"
    "VAL_ 291 Gear 0 \"Park\" 1 \"Reverse\" 2 \"Neutral\" 3 \"Drive\" ;\n";

// A bus as a KCD file has it: offsets of big-endian signals counted from each
// byte's top bit, labels, a multiplexer with two groups, a float.
static const char* kKcd = R"(<?xml version="1.0"?>
<!-- a car -->
<NetworkDefinition xmlns="http://kayak.2codeornot2code.org/1.0">
  <Document name="Car"/>
  <Node id="1" name="ECU"/><Node id="2" name="DASH"/>
  <Bus name="Motor">
    <Message id="0x123" name="Engine" length="8" interval="10">
      <Producer><NodeRef id="1"/></Producer>
      <Signal name="Speed" offset="0" length="16"><Value slope="0.25" unit="rpm"/><Consumer><NodeRef id="2"/><NodeRef id="9"/></Consumer></Signal>
      <Signal name="Coolant" offset="16" length="8"><Value type="signed" intercept="-40" unit="degC"/></Signal>
      <Signal name="Pressure" offset="24" length="12" endianess="big"><Value slope="0.1" unit="kPa"/></Signal>
      <Signal name="Gear" offset="48" length="4"><LabelSet><Label name="Park" value="0"/><LabelGroup name="Forward" from="3" to="8"/></LabelSet></Signal>
      <Signal name="Hot" offset="63"/>
    </Message>
    <Message id="0x200" name="Mux" length="auto">
      <Multiplex name="Page" offset="0" length="4">
        <MuxGroup count="0"><Signal name="Volts" offset="8" length="8"><Value slope="0.1" unit="V"/></Signal></MuxGroup>
        <MuxGroup count="1"><Signal name="Amps" offset="8" length="8"><Value type="signed" unit="A"/></Signal></MuxGroup>
      </Multiplex>
      <Multiplex name="Side" offset="4" length="4">
        <MuxGroup count="2"><Signal name="Left" offset="16" length="32"><Value type="single"/></Signal></MuxGroup>
      </Multiplex>
    </Message>
    <Message id="0x900" name="Far"/>
    <Message id="0x201" name="Odd"><Signal name="Huge" offset="0" length="65"/></Message>
  </Bus>
  <Bus name="Comfort"><Message id="0x18FEF100" name="Cruise" format="extended"><Signal name="On" offset="0"/></Message></Bus>
</NetworkDefinition>)";

static void kcd() {
    std::vector<std::string> errors;
    const std::vector<CanNetwork> nets = can_networks(kKcd, &errors);
    check("a KCD's buses", std::to_string(nets.size()) + " " + nets[0].name + " " + nets[1].name, "2 Motor Comfort");
    std::string all;
    for (const std::string& e : errors) all += e + "; ";
    check("what is not read of it", all, "message Far: not an id: \"0x900\"; Odd.Huge: no offset, or a length that is not 1 to 64 bits; ");
    const Dbc& motor = nets[0].dbc;
    const DbcMessage* engine = motor.find(0x123, false);
    if (!engine) return check("its message", "none", "Engine");
    // (The very frame the DBC's test decodes.)
    check("decoded as the DBC's", values(can_decode(*engine, std::string("\x70\x17\xF6\x12\x30\x00\x03\x01", 8))), "Speed=1500 rpm | Coolant=-50 degC | Pressure=29.1 kPa | Gear=Forward | Hot=0");
    check("a length of 1 where none is said", values(can_decode(*engine, std::string("\0\0\0\0\0\0\0\x80", 8))), "Speed=0 rpm | Coolant=-40 degC | Pressure=0 kPa | Gear=Park | Hot=1");
    check("who sends and reads it", engine->sender + " " + (engine->signals[0].receivers.size() == 1 ? engine->signals[0].receivers[0] : "?"), "ECU DASH");
    const DbcMessage* mux = motor.find(0x200, false);
    check("two multiplexers, a float: 1.5", values(can_decode(*mux, std::string("\x21\xFE\x00\x00\xC0\x3F", 6))), "Page=1 | Amps=-2 A | Side=2 | Left=1.5");
    check("the one's group, not the other's", values(can_decode(*mux, std::string("\x10\x21", 2))), "Page=0 | Volts=3.3 V | Side=1");
    check("a length worked out", std::to_string(mux->length), "6");
    check("the other bus's, extended", nets[1].dbc.find(0x18FEF100, true) ? "found" : "none", "found");
    errors.clear();
    const size_t none = can_networks("<html></html>", &errors).size();
    check("not a KCD", std::to_string(none) + " " + (errors.empty() ? "" : errors.front()), "0 not a KCD file: it has no NetworkDefinition");
    errors.clear();
    check("a DBC is told apart", std::to_string(can_networks(kDbc, &errors).front().dbc.messages.size()), "3");
}

// J1939's messages as a DBC has them, sent from 0xFE (nobody's address):
// EEC1 is 0CF004FE, DM1 18FECAFE; Plain, 18FEC100, is said to be none.
static const char* kJ1939Dbc =
    "BO_ 2364540158 EEC1: 8 Vector__XXX\n"
    " SG_ EngSpeed : 24|16@1+ (0.125,0) [0|8031.875] \"rpm\" Vector__XXX\n"
    " SG_ TorqueMode : 0|4@1+ (1,0) [0|15] \"\" Vector__XXX\n\n"
    "BO_ 2566834942 DM1: 14 Vector__XXX\n"
    " SG_ StopLamp : 4|2@1+ (1,0) [0|3] \"\" Vector__XXX\n"
    " SG_ SPN1 : 16|16@1+ (1,0) [0|65535] \"\" Vector__XXX\n"
    " SG_ SPN3 : 80|16@1+ (1,0) [0|65535] \"\" Vector__XXX\n\n"
    "BO_ 2566832384 Plain: 8 Vector__XXX\n"
    " SG_ X : 0|8@1+ (1,0) [0|255] \"\" Vector__XXX\n\n"
    "BA_DEF_ BO_  \"VFrameFormat\" ENUM  \"StandardCAN\",\"ExtendedCAN\",\"reserved\",\"J1939PG\";\n"
    "BA_DEF_DEF_  \"VFrameFormat\" \"J1939PG\";\n"
    "BA_ \"VFrameFormat\" BO_ 2566832384 1;\n";

static void j1939() {
    const J1939Id id = j1939_id(0x0CF00400);
    check("an id's parts, to all", j1939_text(id), "PGN 61444, from 00 to all, priority 3");
    check("to one: the address is not the group's", j1939_text(j1939_id(0x18EA2100)), "PGN 59904, from 00 to 21, priority 6");
    check("the data page", j1939_text(j1939_id(0x19FEF117)), "PGN 130801, from 17 to all, priority 6");
    for (const u32 i : {0x0CF00400u, 0x18EA2100u, 0x19FEF117u, 0x1CECFF00u})
        if (j1939_frame_id(j1939_id(i)) != i) check("back into the id", can_id_text(j1939_frame_id(j1939_id(i)), true), can_id_text(i, true));
    check("the protocol's own groups", std::string(j1939_name(0xEA00)) + ", " + std::string(j1939_name(0xFF12)) + ", " + std::string(j1939_name(61444)) + ".", "Request, Proprietary B, .");

    std::vector<std::string> errors;
    Dbc dbc = dbc_read(kJ1939Dbc, &errors);
    auto name = [&](u32 i) { return dbc.find(i, true) ? dbc.find(i, true)->name : std::string("none"); };
    check("found by its group, whoever sends it and at any priority", name(0x0CF00400) + " " + name(0x18F00421) + " " + name(0x18FECA03), "EEC1 EEC1 DM1");
    check("one that is no group only by its id", name(0x18FEC100) + " " + name(0x18FEC101), "Plain none");
    dbc.j1939 = true;
    check("unless the bus is said to be J1939's", name(0x18FEC101), "Plain");
    dbc.j1939 = false;
    const DbcMessage& eec1 = *dbc.find(0x0CF00400, true);
    check("a value", values(can_decode(eec1, std::string("\xF1\xFF\xFF\x00\x19\xFF\xFF\xFF", 8))), "EngSpeed=800 rpm | TorqueMode=1");
    check("not available, and an error", values(can_decode(eec1, std::string("\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF", 8))) + "; " + values(can_decode(eec1, std::string("\xF0\xFF\xFF\x12\xFE", 5))),
          "EngSpeed=not available | TorqueMode=not available; EngSpeed=error | TorqueMode=0");
    check("ProtocolType says it of all", dbc_read("BO_ 2566834688 P: 8 X\nBA_ \"ProtocolType\" \"J1939\";\n", &errors).messages[0].j1939 ? "yes" : "no", "yes");

    // Messages of several frames: what comes out of these lines, and how many were cut short.
    auto joined = [&](std::initializer_list<const char*> lines) {
        J1939Join join;
        std::string out;
        for (const char* l : lines) {
            CanFrame f, whole;
            if (!can_frame_read(l, &f)) return std::string("not a frame: ") + l;
            if (!join.feed(f, &whole)) continue;
            char b[80];
            std::snprintf(b, sizeof b, "%.2f %s [%zu] of %u", whole.time, can_id_text(whole.id, true).c_str(), whole.data.size(), whole.packets);
            out += b;
            if (const DbcMessage* m = dbc.find(whole.id, true)) out += " " + m->name + ": " + values(can_decode(*m, whole.data));
            out += "; ";
        }
        return out + std::to_string(join.cut()) + " cut, " + std::to_string(join.open()) + " open";
    };
    // DM1 with three trouble codes: 2 lamp bytes and 4 for each, 14 bytes in 2 frames, announced to all.
    check("announced to all (BAM)", joined({"(1.00) can0 18ECFF00#200E0002FFCAFE00", "(1.05) can0 18EBFF00#0110FF6E00030164", "(1.10) can0 0CF00400#F1FFFF0019FFFFFF", "(1.10) can0 18EBFF00#020004019D000F01"}),
          "1.10 18FECA00 [14] of 2 DM1: StopLamp=1 | SPN1=110 | SPN3=157; 0 cut, 0 open");
    // Asked for and granted, to one: the second packet comes again as the receiver asks, and the last is filled up.
    check("sent to one (RTS and CTS), one packet twice", joined({"(1.0) can0 18EC2100#100F0003FFCAFE00", "(1.0) can0 18EC0021#110201FFFFCAFE00", "(1.1) can0 18EB2100#0110FF6E00030164", "(1.1) can0 18EB2100#02FFFFFFFFFFFFFF",
                                                             "(1.2) can0 18EC0021#110202FFFFCAFE00", "(1.2) can0 18EB2100#020004019D000F01", "(1.2) can0 18EB2100#03AAFFFFFFFFFFFF", "(1.3) can0 18EC0021#130F0003FFCAFE00"}),
          "1.20 18FECA00 [15] of 3 DM1: StopLamp=1 | SPN1=110 | SPN3=157; 0 cut, 0 open");
    check("two senders at once", joined({"(1.0) can0 1CECFF00#20090002FFCAFE00", "(1.0) can0 1CECFF03#20090002FF01FF00", "(1.1) can0 1CEBFF03#0101020304050607", "(1.1) can0 1CEBFF00#0100000000000000", "(1.2) can0 1CEBFF00#020000FFFFFFFFFF",
                                         "(1.2) can0 1CEBFF03#020809FFFFFFFFFF"}),
          "1.20 18FECA00 [9] of 2 DM1: StopLamp=0 | SPN1=0 | SPN3=0; 1.20 18FF0103 [9] of 2; 0 cut, 0 open");
    check("begun again before it was whole", joined({"(1.0) can0 18ECFF00#200E0002FFCAFE00", "(1.1) can0 18EBFF00#0110FF6E00030164", "(2.0) can0 18ECFF00#200E0002FFCAFE00"}), "1 cut, 1 open");
    check("the next packet too late", joined({"(1.0) can0 18ECFF00#200E0002FFCAFE00", "(1.1) can0 18EBFF00#0110FF6E00030164", "(3.0) can0 18EBFF00#020004019D000F01"}), "1 cut, 0 open");
    check("given up by its receiver", joined({"(1.0) can0 18EC2100#100E0002FFCAFE00", "(1.1) can0 18EC0021#FF01FFFFFFCAFE00"}), "1 cut, 0 open");
    check("ids that only look like it", joined({"(1.0) can0 18ECFF00#2001020304050607", "(1.0) can0 18EBFF00#0110FF6E00030164", "(1.0) can0 18ECFF00#20", "(1.0) can0 18EBFF00#"}), "0 cut, 0 open");
    // Its wave: the values, no frame of the bus.
    CanVcd vcd(dbc);
    J1939Join join;
    CanFrame f, whole;
    std::string wave;
    for (const char* l : {"(1.0) can0 18ECFF00#200E0002FFCAFE00", "(1.1) can0 18EBFF00#0110FF6E00030164", "(1.1) can0 18EBFF00#020004019D000F01"})
        if (can_frame_read(l, &f), join.feed(f, &whole)) wave = vcd.frame(whole);
    check("its wave has its signals alone", std::to_string(std::ranges::count(wave, 'r')) + " " + std::to_string(std::ranges::count(wave, 'b')), "3 0");
}

static void bits() {
    CanBits bits;
    auto fields = [&](const std::vector<bool>& known) {
        std::string out;
        for (const CanBits::Field& f : bits.unknown(known)) out += std::to_string(f.start) + "|" + std::to_string(f.length) + "x" + std::to_string(f.changes) + " ";
        return out;
    };
    // Byte 0 still, byte 1 a counter of 4 bits with another beside it at half its pace, byte 3's top bit once.
    for (int i = 0; i < 32; ++i) {
        const char data[4] = {0x55, static_cast<char>((i & 15) | (i / 2 & 7) << 4), 0, static_cast<char>(i > 20 ? 0x80 : 0)};
        bits.frame(i * 0.1, std::string_view(data, 4));
    }
    check("the fields that change", fields({}), "8|4x31 12|3x15 31|1x1 ");
    std::vector<bool> known(16);
    for (size_t b = 8; b < 12; ++b) known[b] = true;
    check("those a signal has left out", fields(known), "12|3x15 31|1x1 ");
    check("a still bit, a lately changed one, one of before", std::to_string(bits.changes(0)) + " " + (bits.changed_since(8, 3.0) ? "now " : "before ") + (bits.changed_since(31, 3.0) ? "now" : "before"), "0 now before");
    bits.forget();
    check("forgotten", fields({}), "");
    bits.frame(9, std::string_view("\x54\x7F\0\x80", 4));
    check("counted from there", fields({}), "0|1x1 ");
    bits.frame(9, std::string_view("\x54", 1));
    bits.frame(9, std::string_view("\x54\xFF", 2));
    check("bytes that come and go are no change", fields({}), "0|1x1 ");
}

int main() {
    kcd();
    j1939();
    bits();
    std::vector<std::string> errors;
    const Dbc dbc = dbc_read(kDbc, &errors);
    check("the messages", std::to_string(dbc.messages.size()) + " " + dbc.messages[0].name + " " + dbc.messages[1].name + " " + dbc.messages[2].name, "3 Engine Mux J1939");
    check("the stray signal said", errors.empty() ? "" : errors.front(), "line 4: a signal outside a message");
    check("the extended one", dbc.find(0x18FEF100, true) ? dbc.find(0x18FEF100, true)->name : "none", "J1939");
    check("not as a standard id", dbc.find(0x18FEF100, false) ? "found" : "none", "none");
    const DbcMessage& engine = dbc.messages[0];
    check("the signals' layouts", std::to_string(engine.signals[2].start) + " " + std::to_string(engine.signals[2].length) + " " + (engine.signals[2].intel ? "intel" : "motorola") + " " +
                                      (engine.signals[1].is_signed ? "signed" : "unsigned") + " " + engine.signals[0].unit + " " + engine.signals[3].values.at(3),
          "31 12 motorola signed rpm Drive");

    // Speed 0x1770 = 6000 * 0.25 = 1500 rpm; Coolant 0xF6 = -10 - 40;
    // Pressure, Motorola from bit 31 (byte 3's top) 12 bits: 0x12, 0x3_ ->
    // 0x123 = 291 * 0.1; Gear 3.
    const std::string data("\x70\x17\xF6\x12\x30\x00\x03\x00", 8);
    check("decoded", values(can_decode(engine, data)), "Speed=1500 rpm | Coolant=-50 degC | Pressure=29.1 kPa | Gear=Drive");
    check("Motorola's raw bits", std::to_string(can_raw(engine.signals[2], data)), "291");
    const DbcMessage& mux = dbc.messages[1];
    check("multiplexed: page 0", values(can_decode(mux, std::string("\x00\x21", 2))), "Page=0 | Volts=3.3 V");
    check("multiplexed: page 1", values(can_decode(mux, std::string("\x01\xFE", 2))), "Page=1 | Amps=-2 A");
    check("a short frame: the bits past it are 0", values(can_decode(engine, std::string("\x04\x00", 2))), "Speed=1 rpm | Coolant=-40 degC | Pressure=0 kPa | Gear=Park");

    check("candump -L", frame_text("(1700000000.123456) can0 123#701700"), "1700000000.123456 can0 123 [701700]");
    check("candump -L, extended", frame_text("(1.5) vcan0 18FEF100#0064"), "1.500000 vcan0 18FEF100 [0064]");
    check("candump -L, remote", frame_text("(2.0) can0 123#R"), "2.000000 can0 123 R []");
    check("candump -L, CAN FD", frame_text("(3.0) can0 123##1DEADBEEF"), "3.000000 can0 123 FD [deadbeef]");
    check("candump's own", frame_text("  can0  123   [3]  70 17 00"), "0.000000 can0 123 [701700]");
    check("candump's own, with a time", frame_text(" (12.5)  can0  123   [3]  70 17 00"), "12.500000 can0 123 [701700]");
    check("candump's own, remote", frame_text("  can0  123   [0]  remote request"), "0.000000 can0 123 R []");
    check("python-can", frame_text("Timestamp: 1700000000.250000    ID: 18fef100    X Rx                DL:  2    00 64                       Channel: can0"),
          "1700000000.250000 can0 18FEF100 [0064]");
    check("python-can, standard", frame_text("Timestamp: 4.000000        ID:      123    S Rx                DL:  1    7f"), "4.000000  123 [7f]");
    check("ASC", frame_text("   1.234567 1  123             Rx   d 3 70 17 00"), "1.234567 ch1 123 [701700]");
    check("ASC, extended", frame_text("   2.000000 2  18FEF100x       Tx   d 2 00 64  Length = 0 BitCount = 0"), "2.000000 ch2 18FEF100 [0064]");
    check("not a frame", frame_text("date Mon Dec 8 10:00:00 am 2026"), "not a frame");
    check("not a frame either", frame_text("(1.0) can0 XYZ#00"), "not a frame");

    CanVcd vcd(dbc);
    const std::string head = vcd.header();
    check("the VCD's header", head.find("$var real 64 $ Speed $end") != std::string::npos && head.find("$scope module J1939 $end") != std::string::npos &&
                                    head.find("$var wire 29 ! id $end") != std::string::npos ? "yes" : head,
          "yes");
    CanFrame f;
    can_frame_read("(10.0) can0 123#701700", &f);
    std::string got = vcd.frame(f);
    check("a frame: its time from the first, id, length, data, signals", got.substr(0, got.find("r")), "#0\nb100100011 !\nb11 \"\nb11100000001011100000000 #\n");
    check("its signals", got.find("r1500 $") != std::string::npos && got.find("r-40 %") != std::string::npos ? "yes" : got, "yes");
    can_frame_read("(10.5) can0 7FF#", &f);
    check("an id no message has: no signals", vcd.frame(f), "#500000\nb11111111111 !\nb0 \"\nb0 #\n");
    // The nodes that read each signal (Vector__XXX: none).
    const Dbc rx = dbc_read("BO_ 100 Brake: 2 ABS\n SG_ Pressed : 0|1@1+ (1,0) [0|1] \"\" ECU,DASH\n SG_ Force : 8|8@1+ (1,0) [0|255] \"N\"  Vector__XXX\n"
                            " SG_ Temp : 1|7@1+ (1,0) [0|127] \"degC\" GW DASH\n",
                            &errors);
    auto joined = [](const std::vector<std::string>& v) {
        std::string out;
        for (const std::string& x : v) out += (out.empty() ? "" : ",") + x;
        return out;
    };
    check("receivers, commas", joined(rx.messages[0].signals[0].receivers), "ECU,DASH");
    check("receivers, none", joined(rx.messages[0].signals[1].receivers), "");
    check("receivers, spaces", joined(rx.messages[0].signals[2].receivers), "GW,DASH");
    check("the old DBC's receivers", joined(engine.signals[0].receivers), "DASH");
    // The commands that listen to a bus and put a frame on it: can-utils' for SocketCAN, python-can's for its adapters.
    auto words = [](const std::vector<std::string>& v) {
        std::string out;
        for (const std::string& x : v) out += (out.empty() ? "" : " ") + (x.starts_with("import can") ? "SEND" : x);
        return out;
    };
    check("SocketCAN: candump", words(can_watch_argv("can0")), "candump -L can0");
    check("an adapter: python-can", words(can_watch_argv("slcan:/dev/ttyACM0")), "python3 -m can.logger -i slcan -c /dev/ttyACM0");
    check("SocketCAN: cansend", words(can_send_argv("can0", "123#DEADBEEF")), "cansend can0 123#DEADBEEF");
    check("an adapter's: the id, extended or not, its bytes", words(can_send_argv("slcan:/dev/ttyACM0", "18DAF110#0102")), "python3 -c SEND slcan /dev/ttyACM0 417001744 1 0 0102");
    check("no frame", words(can_send_argv("can0", "hello")), "");
    check("no bus, an option in its place", words(can_send_argv("-x", "123#00")), "");
    if (!failed) std::printf("can: all passed\n");
    return failed ? 1 : 0;
}

// CAN frames and DBC files (can.hpp): a DBC's messages, signals (Intel and
// Motorola, signed, factor and offset, multiplexed, value tables, an
// extended id), frames read from candump's two layouts, python-can's
// logger's and an ASC log's lines, decoded; and the VCD written.
#include <cstdio>
#include <string>

#include "can.hpp"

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

int main() {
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

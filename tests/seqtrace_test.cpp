// Traces as sequence diagrams (seqtrace.hpp): the diagram written (its
// participants, arrows, notes, escapes, runs made one, the last few kept,
// times after the first), a serial port's bytes made lines both ways, the
// agent's frames paired by number, a CAN bus through a DBC and without
// one, and a BLE device's exchange.
#include <cstdio>
#include <string>

#include "ble.hpp"
#include "can.hpp"
#include "protocol.hpp"
#include "remote.hpp"
#include "seqtrace.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static void has(const char* what, const std::string& got, const std::string& part) {
    if (got.find(part) != std::string::npos) return;
    std::printf("FAIL: %s\n    expected to find %s\n    in %s\n", what, part.c_str(), got.c_str());
    ++failed;
}

static const char* arrow(u8 a) { return a == kSeqCall ? "->>" : a == kSeqReply ? "-->>" : a == kSeqAsync ? "-)" : "note"; }

// Messages a line each: "from ARROW to: text".
static std::string lines(const std::vector<SeqMessage>& ms) {
    std::string out;
    for (const SeqMessage& m : ms) out += m.from + " " + arrow(m.arrow) + " " + m.to + ": " + m.text + "\n";
    return out;
}

int main() {
    // ---- seq_mermaid
    {
        const std::vector<SeqMessage> ms = {
            {0, "blit", "dev", "hello", kSeqCall},
            {0, "dev", "blit", "hi", kSeqReply},
            {0, "dev", "blit", "tick", kSeqAsync},
            {0, "blit", "dev", "both", kSeqNote},
            {0, "gw", "gw", "alone", kSeqNote},
        };
        check("the diagram", seq_mermaid({"blit", "dev"}, ms),
              "sequenceDiagram\n"
              "    participant p0 as blit\n"
              "    participant p1 as dev\n"
              "    participant p2 as gw\n"
              "    p0->>p1: hello\n"
              "    p1-->>p0: hi\n"
              "    p1-)p0: tick\n"
              "    Note over p0,p1: both\n"
              "    Note over p2: alone\n");
        check("names in order of first use", seq_mermaid({}, {{0, "b", "a", "x", kSeqCall}}), "sequenceDiagram\n    participant p0 as b\n    participant p1 as a\n    p0->>p1: x\n");
        check("nothing", seq_mermaid({}, {}), "sequenceDiagram\n    participant p0 as ?\n");
    }
    check("escapes", seq_escape("a#b;c&d<e>f\"g\\h%i"), "a#35;b#59;c#amp;d#lt;e#gt;f#quot;g#92;h#37;i");
    check("control bytes", seq_escape(std::string("x\r\n\x01y", 5)), "x#92;x0D#92;x0A#92;x01y");
    check("printable keeps UTF-8, not broken bytes", seq_printable("\xC2\xB0" "C \xFF"), "\xC2\xB0" "C \\xFF");
    {
        const std::string d = seq_mermaid({"a", "b"}, {{0, "a", "b", "x;y", kSeqCall}});
        has("a message's text escaped", d, "p0->>p1: x#59;y");
        const std::string longer(100, 'z');
        const std::string cut = seq_mermaid({"a", "b"}, {{0, "a", "b", longer, kSeqCall}});
        has("a long text cut", cut, ": " + std::string(80, 'z') + "\xE2\x80\xA6\n");
    }
    {
        std::vector<SeqMessage> ms;
        for (int i = 0; i < 5; ++i) ms.push_back({0, "a", "b", "same", kSeqAsync});
        ms.push_back({0, "a", "b", "other", kSeqAsync});
        ms.push_back({0, "a", "b", "same", kSeqAsync});
        const std::string d = seq_mermaid({}, ms);
        has("a run made one", d, "p0-)p1: same \xC3\x97" "5\n    p0-)p1: other\n    p0-)p1: same\n");
    }
    {
        std::vector<SeqMessage> ms;
        for (int i = 0; i < 10; ++i) ms.push_back({0, "a", "b", "m" + std::to_string(i), kSeqCall});
        const std::string d = seq_mermaid({}, ms, 3);
        has("the earlier ones said", d, "    Note over p0,p1: 7 earlier messages not shown\n    p0->>p1: m7\n    p0->>p1: m8\n    p0->>p1: m9\n");
        check("and not drawn", d.find("m6") == std::string::npos ? "yes" : d, "yes");
    }
    {
        const std::vector<SeqMessage> ms = {
            {5'000'000'000, "a", "b", "first", kSeqCall},
            {5'012'300'000, "b", "a", "then", kSeqReply},
            {6'204'000'000, "a", "b", "late", kSeqCall},
            {5'000'000'500, "a", "b", "early", kSeqCall},
        };
        const std::string d = seq_mermaid({}, ms);
        has("times after the first", d, "p0->>p1: +0 s  first\n    p1-->>p0: +12.3 ms  then\n    p0->>p1: +1.20 s  late\n");
    }

    // ---- seq_from_bytes
    {
        const std::vector<SeqBytes> chunks = {
            {1'000'000, true, "AT\r"},
            {2'000'000, false, "OK\r\n+CS"},
            {3'000'000, false, "Q: 20\r"},
            {3'500'000, false, "\n"},       // (the LF of a CR LF in a chunk of its own)
            {4'000'000, true, "AT+X"},      // (cut short by the direction turning)
            {5'000'000, false, "ERR\x07\n"},
            {6'000'000, false, "par"},
            {200'000'000, false, "tial\n"},  // (after a pause: a line of its own)
            {201'000'000, true, "\r\n"},
        };
        check("lines both ways", lines(seq_from_bytes(chunks, "blit", "ttyACM0")),
              "blit ->> ttyACM0: AT\n"
              "ttyACM0 -) blit: OK\n"
              "ttyACM0 -) blit: +CSQ: 20\n"
              "blit ->> ttyACM0: AT+X\n"
              "ttyACM0 -) blit: ERR\\x07\n"
              "ttyACM0 -) blit: par\n"
              "ttyACM0 -) blit: tial\n"
              "blit ->> ttyACM0: \xE2\x86\xB5\n");
        const std::vector<SeqMessage> ms = seq_from_bytes(chunks, "blit", "ttyACM0");
        check("at each line's first byte", std::to_string(ms[2].ns), "2000000");
        check("a partial line at the end", lines(seq_from_bytes({{0, false, "abc"}}, "h", "d")), "d -) h: abc\n");
    }

    // ---- agent_sequence
    {
        using namespace blit_wire;
        check("op names", agent_op_name(kStat) + "," + agent_op_name(kReply) + "," + agent_op_name(kOutput) + "," + agent_op_name(kSpawnPty) + "," + agent_op_name(kHello) + "," +
                              agent_op_name(kPart) + "," + agent_op_name(kAskGone) + "," + agent_op_name(200),
              "stat,reply,output,spawn pty,hello,part,ask gone,op 200");
        const std::vector<RemoteFrame> frames = {
            {1'000'000'000, true, kStat, 12, 40},
            {1'000'500'000, true, kRead, 13, 30},
            {1'001'200'000, false, kReply, 12, 1200},
            {1'002'000'000, false, kOutput, 0, 10},
            {1'003'000'000, false, kOutput, 0, 99},
            {1'004'000'000, false, kPart, 13, 1 << 20},
            {1'005'000'000, false, kPart, 13, 1 << 20},
            {1'010'500'000, false, kReply, 13, 2},
            {1'011'000'000, false, kReply, 77, 2},
            {1'012'000'000, true, kStdin, 0, 5},
        };
        const std::vector<SeqMessage> ms = agent_sequence(frames, "box");
        check("requests and replies paired", lines(ms),
              "blit ->> agent on box: stat #12 (40 B)\n"
              "blit ->> agent on box: read #13 (30 B)\n"
              "agent on box -->> blit: stat #12 reply (1.2 KB, 1.2 ms)\n"
              "agent on box -) blit: output\n"
              "agent on box -) blit: output\n"
              "agent on box -->> blit: read #13 part\n"
              "agent on box -->> blit: read #13 part\n"
              "agent on box -->> blit: read #13 reply (2 B, 10 ms)\n"
              "agent on box -->> blit: #77 reply (2 B)\n"
              "blit -) agent on box: stdin\n");
        const std::string d = seq_mermaid({"blit", "agent on box"}, ms);
        has("a stream made one", d, "p1-)p0: +2 ms  output \xC3\x97" "2\n");
    }

    // ---- can_sequence
    {
        std::vector<std::string> errors;
        const Dbc dbc = dbc_read(
            "BO_ 291 Engine: 2 ECU\n SG_ Speed : 0|8@1+ (10,0) [0|2550] \"rpm\" DASH,GW\n SG_ Gear : 8|8@1+ (1,0) [0|3] \"\" DASH\n"
            "BO_ 300 Lonely: 1 Vector__XXX\n SG_ X : 0|8@1+ (1,0) [0|255] \"\" Vector__XXX\n"
            "VAL_ 291 Gear 1 \"Reverse\" ;\n",
            &errors);
        CanFrame a, b, c;
        can_frame_read("(1.000000) can0 123#9601", &a);
        can_frame_read("(1.010000) can0 12C#07", &b);
        can_frame_read("(1.020000) can0 7FF#DEAD", &c);
        std::vector<std::string> nodes;
        const std::vector<SeqMessage> ms = can_sequence({a, b, c}, dbc, &nodes);
        check("from the sender to each receiver", lines(ms),
              "ECU -) DASH: Engine Speed=1500 rpm, Gear=Reverse\n"
              "ECU -) GW: Engine Speed=1500 rpm, Gear=Reverse\n"
              "? -) can0: Lonely X=7\n"
              "? -) can0: 7FF [2] DE AD\n");
        std::string ns;
        for (const std::string& n : nodes) ns += n + " ";
        check("the nodes", ns, "ECU DASH GW ? can0 ");
        check("times in ns", std::to_string(ms[2].ns), "1010000000");
        const std::vector<SeqMessage> raw = can_sequence({a}, Dbc{}, nullptr);
        check("without a DBC", lines(raw), "? -) can0: 123 [2] 96 01\n");
        CanFrame noif = a;
        noif.iface.clear();
        check("no interface: the bus", lines(can_sequence({noif}, Dbc{}, nullptr)), "? -) bus: 123 [2] 96 01\n");
    }

    // ---- ble_sequence
    {
        const std::vector<BleLogLine> log = {
            {1, false, R"({"connected":"AA:BB","mtu":247,"services":[{"uuid":"180f","description":"Battery","chars":[{"uuid":"00002a19-0000","description":"Battery Level","handle":12,"properties":["read","notify"]},{"uuid":"6e400002-b5a3","description":"Unknown","handle":15,"properties":["write"]}]}]})"},
            {2, true, "read 12"},
            {3, false, R"({"read":12,"hex":"5a"})"},
            {4, true, "write 15 6869"},
            {5, false, R"({"wrote":15})"},
            {6, true, "notify 12"},
            {7, false, R"({"notifying":12})"},
            {8, false, R"({"value":12,"hex":"59"})"},
            {9, true, "writenr 15 00"},
            {10, false, R"({"error":"not permitted","handle":15})"},
            {11, true, "stop 12"},
            {12, false, R"({"stopped":12})"},
            {13, false, R"({"disconnected":true})"},
        };
        check("the BLE exchange", lines(ble_sequence(log, "Sensor", {})),
              "blit note Sensor: connected, MTU 247\n"
              "blit ->> Sensor: read Battery Level\n"
              "Sensor -->> blit: Battery Level = 5a  \"Z\"  = 90\n"
              "blit ->> Sensor: write 6e400002 = 6869  \"hi\"  = 26984\n"
              "Sensor -->> blit: 6e400002 written\n"
              "blit ->> Sensor: notify Battery Level on\n"
              "Sensor -->> blit: Battery Level notifying\n"
              "Sensor -) blit: Battery Level = 59  \"Y\"  = 89\n"
              "blit ->> Sensor: write 6e400002 (no response) = 00  = 0\n"
              "blit note Sensor: 6e400002: error: not permitted\n"
              "blit ->> Sensor: notify Battery Level off\n"
              "Sensor -->> blit: Battery Level stopped\n"
              "blit note Sensor: disconnected\n");
        // A long exchange: its first lines, with the characteristics' names, are gone from the log.
        BleLink link;
        (void)ble_take(&link, log[0].line);
        check("the last of a long BLE exchange", lines(ble_sequence({log[1], log[2]}, "Sensor", link)),
              "blit ->> Sensor: read Battery Level\n"
              "Sensor -->> blit: Battery Level = 5a  \"Z\"  = 90\n");
    }

    // ---- what a device says of itself, a line each
    {
        const BleScan scan = ble_scan_read(R"({"device":"AA:BB","name":"two\nlines\u0007","rssi":-40,"services":["18\n0f"]})" "\n" R"({"error":"no\tradio\nhere"})");
        check("a scan's texts", scan.devices.size() == 1 ? scan.devices[0].name + "|" + scan.devices[0].services + "|" + scan.error : "none", "two lines |18 0f|no radio here");
        BleLink link;
        (void)ble_take(&link, R"({"connected":"AA:BB","services":[{"uuid":"180f","description":"Bat\ntery","chars":[{"uuid":"2a\n19","description":"Le\nvel","handle":12,"properties":["re\nad"]}]}]})");
        (void)ble_take(&link, R"({"error":"not\npermitted","handle":12})");
        check("a device's texts", link.chars.size() == 1 ? link.services[0].second + "|" + link.chars[0].uuid + "|" + link.chars[0].desc + "|" + link.chars[0].props.at(0) + "|" + link.chars[0].error : "none",
              "Bat tery|2a 19|Le vel|re ad|not permitted");
        (void)ble_take(&link, R"({"error":"lost\nit"})");
        check("an error's", link.state, "failed: lost it");
    }

    if (!failed) std::printf("seqtrace: all passed\n");
    return failed ? 1 : 0;
}

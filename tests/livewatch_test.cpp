// livewatch.hpp's decoding and parsing (ctest: livewatch): a type from
// gdb's ptype, the bytes in words, the spans batched, and the two servers'
// answers read.
#include <cstdio>
#include <string>

#include "livewatch.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string bytes(std::initializer_list<int> b) {
    std::string s;
    for (const int c : b) s += static_cast<char>(c);
    return s;
}

int main() {
    check("unsigned", live_format(live_type("type = volatile unsigned int", 4), bytes({0x10, 0x27, 0, 0}), false), "10000");
    check("unsigned, hex", live_format(live_type("type = unsigned int", 4), bytes({0x10, 0x27, 0, 0}), true), "0x00002710");
    check("signed", live_format(live_type("type = int", 4), bytes({0xff, 0xff, 0xff, 0xff}), false), "-1");
    check("short", live_format(live_type("type = short", 2), bytes({0xfe, 0xff}), false), "-2");
    check("char", live_format(live_type("type = char", 1), bytes({'A'}), false), "65 'A'");
    check("unsigned char", live_format(live_type("type = unsigned char", 1), bytes({200}), false), "200");
    check("float", live_format(live_type("type = float", 4), bytes({0, 0, 0x50, 0x40}), false), "3.25");
    check("double", live_format(live_type("type = const double", 8), bytes({0, 0, 0, 0, 0, 0, 0xf8, 0x3f}), false), "1.5");
    check("bool", live_format(live_type("type = _Bool", 1), bytes({1}), false), "true");
    check("pointer", live_format(live_type("type = struct motor *", 4), bytes({0x10, 0, 0, 0x20}), false), "0x20000010");
    // A pointer that is const itself (a peripheral's: `uint32_t * const`).
    check("const pointer", live_format(live_type("type = unsigned int * const", 4), bytes({0x10, 0, 0, 0x20}), false), "0x20000010");
    check("volatile const pointers", live_format(live_type("type = const volatile unsigned int * const volatile [2]", 8), bytes({0x10, 0, 0, 0x20, 0x14, 0, 0, 0x20}), false), "{0x20000010, 0x20000014}");
    check("pointer to a function, const", live_format(live_type("type = void (* const)(int)", 4), bytes({0x11, 0, 0, 8}), false), "0x08000011");
    check("a const pointer is not drawn", std::to_string(live_numbers(live_type("type = int * const", 4), bytes({1, 0, 0, 0})).size()), "0");
    // Plain char: signed or not as the target has it.
    LiveType c = live_type("type = const char [2][2]", 4);
    check("char: the debugger to ask", c.plain_char ? live_char_ask("a.b", c) : "", "((__typeof__((a.b)[0][0]))255) < 0");
    check("signed char is said", live_type("type = signed char", 1).plain_char ? "asked" : "", "");
    check("char, signed", live_format(c, bytes({200, 'A', 0, 1}), false), "{-56, 65 'A', 0, 1}");
    c.char_unsigned = true;
    check("char, unsigned", live_format(c, bytes({200, 'A', 0, 1}), false), "{200, 65 'A', 0, 1}");
    check("char, unsigned, as a number", std::to_string(static_cast<int>(live_numbers(c, bytes({200, 0, 0, 0}))[0])), "200");
    const LiveType e = live_type("type = enum mode {IDLE, RUN = 4, STOP}", 4);
    check("enum's name", live_format(e, bytes({5, 0, 0, 0}), false), "STOP (5)");
    check("enum, not named", live_format(e, bytes({9, 0, 0, 0}), false), "9");
    check("enum shown", e.shown, "enum mode");
    const LiveType a = live_type("type = float [3]", 12);
    check("array", live_format(a, bytes({0, 0, 0x80, 0x3f, 0, 0, 0, 0x40, 0, 0, 0x40, 0x40}), false), "{1, 2, 3}");
    check("array shown", a.shown, "float [3]");
    check("2-D array", live_format(live_type("type = unsigned char [2][2]", 4), bytes({1, 2, 3, 4}), false), "{1, 2, 3, 4}");
    check("struct: its words", live_format(live_type("type = struct motor {\n    int speed;\n    float duty;\n}", 8), bytes({1, 0, 0, 0, 0, 0, 0x80, 0x3f}), false),
          "0x00000001 0x3f800000");
    check("typedef'd unsigned", live_format(live_type("type = uint16_t", 2), bytes({0xff, 0xff}), false), "65535");

    std::string spans;
    for (const LiveSpan& s : live_spans({{0x20000010, 4}, {0x20000000, 4}, {0x20000100, 2}, {0x20000014, 8}, {0x30000000, 0}}))
        spans += std::to_string(s.addr - 0x20000000) + "+" + std::to_string(s.len) + " ";
    check("spans: near ones together, far ones apart, empty ones none", spans, "0+28 256+2 ");

    std::string out, why;
    check("OpenOCD's answer", live_tcl_bytes("0x3 0x0 0xff 0x10", 4, &out, &why) ? out : "false: " + why, bytes({3, 0, 0xff, 0x10}));
    check("OpenOCD's error", live_tcl_bytes("Error: Failed to read memory at 0x00000000", 4, &out, &why) ? out : why, "Error: Failed to read memory at 0x00000000");
    check("QEMU's xp", live_xp_bytes("0000000020000000: 0x01 0x02 0x03 0x04 0x05 0x06 0x07 0x08\r\n0000000020000008: 0x09 0x0a\r\n", 0x20000000, 10, &out, &why) ? out : "false: " + why,
          bytes({1, 2, 3, 4, 5, 6, 7, 8, 9, 10}));
    check("OpenOCD's words of 32 bits", live_tcl_bytes("0x10203 0xffffffff", 8, &out, &why, 32) ? out : "false: " + why, bytes({3, 2, 1, 0, 0xff, 0xff, 0xff, 0xff}));
    check("a read asked so that its answer is known", live_tcl_ask(0x3fc96400, 32, 2), "catch {read_memory 0x3fc96400 32 2} blit_r; set blit_r \"blit: $blit_r\"");
    check("its answer", live_tcl_bytes("blit: 0x3 0xff", 2, &out, &why) ? out : "false: " + why, bytes({3, 0xff}));
    check("and its error", live_tcl_bytes("blit: failed to read memory", 4, &out, &why) ? out : why, "failed to read memory");
    // (What a real ESP32-S3's session printed as the Kernel tab read its
    // tasks' stacks: the answers, from OpenOCD's log.)
    bool within = false;
    std::string said = "ready\nblit: 0xa5a5a5a5 0xa5a5a5a5\ntick 1\nblit: 0xa5a5";
    live_tcl_unsaid(&said, &within);
    check("the answers are not the program's words", said + (within ? "| within" : "|"), "ready\ntick 1\n| within");
    said = "a5a5 0x1\ntick 2\n";
    live_tcl_unsaid(&said, &within);
    check("nor the rest of one", said + (within ? "| within" : "|"), "tick 2\n|");
    // (An STM32H743's session, stopped at main, its RTT asked for every so often.)
    said = "Info : accepting 'tcl' connection on tcp/49815\nInfo : rtt: Searching for control block 'SEGGER RTT'\nInfo : rtt: No control block found\nrtt: Control block not available\nInfo : rtt: Control block found at 0x20000008\n";
    live_tcl_unsaid(&said, &within);
    check("nor OpenOCD's word of an RTT that is not there yet", said, "Info : accepting 'tcl' connection on tcp/49815\nInfo : rtt: Control block found at 0x20000008\n");
    check("(one too wide)", live_tcl_bytes("0x10203", 2, &out, &why, 16) ? out : why, "0x10203");
    check("QEMU's words of 16 and 32 bits", (live_xp_bytes("0000000040000000: 0x0102 0x0304\r\n", 0x40000000, 4, &out, &why, 16) ? out : "false: " + why) +
          (live_xp_bytes("0000000040000000: 0x00000001 0x00000002 0x00000003 0x00000004\r\n0000000040000010: 0x00000005\r\n", 0x40000000, 20, &out, &why, 32) ? out.substr(16) : "false: " + why),
          bytes({2, 1, 4, 3, 5, 0, 0, 0}));
    check("QEMU's short answer", live_xp_bytes("0000000020000000: 0x01\r\n", 0x20000000, 2, &out, &why) ? out : why, "QEMU answered 1 bytes of 2");
    // ---- a board read at a stop only: nothing is asked of its server while
    // the program runs. (A real ESP32-S3's OpenOCD answered each read then
    // "failed to read memory", with "Error: [esp32s3.cpu0] not halted" in the
    // session's output.)
    check("an ESP32-S3: at a stop only", live_halted_only("ESP32-S3"), "an ESP32-S3's memory can be read only while its program is stopped: pause it to see the values as they are then");
    check("an ESP32", live_halted_only("esp32").empty() ? "live" : "halted", "halted");
    check("an ESP32-C3 (RISC-V)", live_halted_only("esp32c3"), "");
    check("an STM32", live_halted_only("STM32H743ZI"), "");
    int dialed = 0;
    std::atomic<bool> halted{false};
    LiveLink link("openocd", LoopbackEnd{"127.0.0.1", 1}, [&](const LoopbackEnd&, std::string* w, auto&&...) { return ++dialed, *w = "dialed", LoopbackConn{}; });
    link.only_halted(&halted, "at a stop only");
    check("not read while it runs", link.read(0x3fc96400, 4, &out, &why) ? "read" : why + " " + std::to_string(dialed), "at a stop only 0");
    halted = true;
    check("read once it is stopped", link.read(0x3fc96400, 4, &out, &why) ? "read" : why + " " + std::to_string(dialed), "dialed 1");
    // ---- the scope: numbers, the trigger's words, a capture around an edge.
    std::string nums;
    for (const double d : live_numbers(live_type("type = short [3]", 6), bytes({1, 0, 0xff, 0xff, 3, 0}))) nums += std::to_string(static_cast<int>(d)) + " ";
    check("an array's numbers", nums, "1 -1 3 ");
    check("a float's", live_numbers(live_type("type = float", 4), bytes({0, 0, 0x50, 0x40}))[0] == 3.25 ? "3.25" : "not 3.25", "3.25");
    check("a struct has none", std::to_string(live_numbers(live_type("type = struct m {\n int a;\n}", 4), bytes({1, 0, 0, 0})).size()), "0");
    LiveTrigger tr;
    check("a trigger", live_trigger_parse("motor.speed rises 100 pre 3 post 4 single", &tr, &why) ? live_trigger_words(tr) : why, "motor.speed rises 100, 3 before, 4 after, single");
    check("none: rolling", live_trigger_parse("  ", &tr, &why) ? live_trigger_words(tr) : why, "rolling");
    check("a level not a number", live_trigger_parse("x falls ten", &tr, &why) ? live_trigger_words(tr) : why, "the level is not a number: ten");
    check("no edge", live_trigger_parse("x 10", &tr, &why) ? live_trigger_words(tr) : why, "say it as EXPR rises|falls|crosses LEVEL [pre N] [post N] [single]");
    live_trigger_parse("x rises 5 pre 2 post 3", &tr, &why);
    LiveScope sc(tr);
    std::string caps;
    const double wave[] = {0, 1, 2, 3, 6, 7, 8, 9, 1, 2, 3, 9, 9, 9, 9, 0};
    for (u64 i = 0; i < std::size(wave); ++i)
        if (sc.take({i, {wave[i]}})) {
            caps += "[";
            for (size_t k = 0; k < sc.capture().size(); ++k) caps += (k == sc.trigger_at() ? "*" : "") + std::to_string(static_cast<int>(sc.capture()[k].v[0])) + " ";
            caps += "] ";
        }
    check("normal: a capture each rise, 2 before and 3 from it", caps, "[2 3 *6 7 8 ] [2 3 *9 9 9 ] ");
    live_trigger_parse("x falls 5 pre 1 post 2 single", &tr, &why);
    LiveScope one(tr);
    int made = 0;
    for (u64 i = 0; i < std::size(wave); ++i) made += one.take({i, {wave[i]}});
    check("single: one capture, then held", std::to_string(made) + " " + std::to_string(one.state() == LiveScope::kDone), "1 1");
    one.arm();
    for (u64 i = 0; i < std::size(wave); ++i) made += one.take({i, {wave[i]}});
    check("armed again: another", std::to_string(made), "2");

    if (!failed) std::printf("livewatch: all passed\n");
    return failed ? 1 : 0;
}

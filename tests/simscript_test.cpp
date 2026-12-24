// Board scripts read (simscript.hpp): every line there is, what is wrong
// with one and where, times, text shown as it is written, and a file's
// column of values.
#include <cstdio>
#include <string>

#include "simscript.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void check(const std::string& what, double got, double want) { check(what, std::to_string(got), std::to_string(want)); }

static BoardStep step(const std::string& line) {
    const SimScript s = sim_script_read(line);
    check(line + ": problems", s.problems.empty() ? "" : s.problems[0].message, "");
    check(line + ": steps", static_cast<double>(s.steps.size()), 1);
    return s.steps.empty() ? BoardStep() : s.steps[0];
}
static void wrong(const std::string& text, u32 line, const std::string& part) {
    const SimScript s = sim_script_read(text);
    if (s.problems.empty()) return check(text, "no problem", part);
    check(text + ": line", s.problems[0].line, line);
    if (!s.problems[0].message.contains(part)) check(text, s.problems[0].message, part);
}

static void headers() {
    const SimScript s = sim_script_read(R"(# a comment
board boards/a.dts overlays/b.overlay
program build/app.elf   # and here
machine b-l475e-iot01a
console usart1
run on renode qemu

device modem on uart4
    "AT\r" -> "OK\r\n" after 20ms
    "AT+CSQ\r" -> "+CSQ: 21,0\r\nOK\r\n"
    "\x1a" -> ""

wait 1s
)");
    check("problems", s.problems.empty() ? "" : s.problems[0].message, "");
    check("board", s.board.size() == 2 ? s.board[0] + "|" + s.board[1] : "?", "boards/a.dts|overlays/b.overlay");
    check("program", s.program + "|" + s.machine + "|" + s.console, "build/app.elf|b-l475e-iot01a|usart1");
    check("run on", s.run_on.size() == 2 ? s.run_on[0] + s.run_on[1] : "?", "renodeqemu");
    check("devices", static_cast<double>(s.devices.size()), 1);
    const SimDevice& d = s.devices.at(0);
    check("device", d.name + " " + d.uart + " " + std::to_string(d.rules.size()), "modem uart4 3");
    check("rule", d.rules.at(0).when + d.rules.at(0).reply, "AT\rOK\r\n");
    check("after", static_cast<double>(d.rules.at(0).after), 20e6);
    check("a byte", d.rules.at(2).when, "\x1a");
    check("steps", static_cast<double>(s.steps.size()), 1);
    check("its line", s.steps.at(0).line, 13);
}

static void steps() {
    BoardStep s = step("press sw0 for 80ms");
    check("press", s.what + std::to_string(s.kind == BoardStep::kPress), "sw01");
    check("for", static_cast<double>(s.time), 80e6);
    s = step("set gpioc.13 high");
    check("a level", s.what + (s.high && s.kind == BoardStep::kSet ? " high" : ""), "gpioc.13 high");
    s = step("set thermometer temperature -4.5");
    check("a channel", s.channel, "temperature");
    check("its value", s.value, -4.5);
    s = step("set hts221 0x0f = bc 01 ff");
    check("registers", s.kind == BoardStep::kRegister ? s.bytes : "", "\xbc\x01\xff");
    check("from", static_cast<double>(s.at), 15);
    s = step("set usart2+0x1c = 0xc0");
    check("a word", s.kind == BoardStep::kWrite ? s.what : "", "usart2+0x1c");
    check("written", s.value, 0xc0);
    s = step("feed thermometer temperature from \"a b.csv\" column 2 every 100ms");
    check("feed", s.what + "," + s.channel + "," + s.text + "," + s.column, "thermometer,temperature,a b.csv,2");
    s = step("feed uart4 from nmea.txt every 1s");
    check("feed a port", s.what + "," + s.channel + "," + s.text, "uart4,,nmea.txt");
    s = step("send uart4 \"RING\\r\\n\"");
    check("send", s.text, "RING\r\n");
    s = step("drop 1 reply from modem");
    check("drop", s.count, 1);
    s = step("unplug modem for 2s");
    check("unplug", static_cast<double>(s.time), 2e9);
    s = step("stick gpioc.4 low for 1s");
    check("stick", s.kind == BoardStep::kStickPin && !s.high ? s.what : "", "gpioc.4");
    s = step("stick bit 14 of rcc+0x04 high");
    check("a bit", s.kind == BoardStep::kStickBit && s.high ? s.what : "", "rcc+0x04");
    check("which", s.bit, 14);
    check("free a bit", step("free bit 14 of rcc+0x04").kind, BoardStep::kFreeBit);
    check("free a pin", step("free gpioc.4").kind, BoardStep::kFreePin);
    check("free all", step("free all").kind, BoardStep::kFreeAll);
    check("brown-out", static_cast<double>(step("brownout").time), 50e6);
    check("brown-out for", static_cast<double>(step("brownout 5ms").time), 5e6);
    s = step("expect \"ready\" on uart4 within 200ms");
    check("expect", s.text + "," + s.what, "ready,uart4");
    check("within", static_cast<double>(s.time), 200e6);
    check("expect's own", static_cast<double>(step("expect \"x\"").time), 5e9);
    check("never", step("never \"HardFault\"").text, "HardFault");
    check("at", static_cast<double>(step("at 2.5s").time), 2.5e9);
    s = step("renode: monitor \"sysbus WhatPeripheralIsAt 0\"");
    check("for one alone", s.only + "," + s.text, "renode,sysbus WhatPeripheralIsAt 0");
}

static void problems() {
    wrong("wait 1s\nprod sw0\n", 2, "\"prod\" is not known here");
    wrong("press", 1, "the button");
    wrong("wait 3 parsecs", 1, "is no time");
    wrong("expect ready", 1, "in quotes");
    wrong("expect \"ready", 1, "is missing");
    wrong("stick gpioc.4", 1, "high or low");
    wrong("stick bit 40 of x high", 1, "0 to 31");
    wrong("drop 0 replies from modem", 1, "drop 3 replies");
    wrong("feed a b from c.csv", 1, "every TIME");
    wrong("set hts221 0x0f = zz", 1, "is no byte");
    wrong("press sw0 now", 1, "one word too many");
    wrong("send uart4 \"\\q\"", 1, "\\q");
    // The rest of a script is read past a line that is wrong.
    const SimScript s = sim_script_read("prod\nwait 1s\nprod\n");
    check("problems", static_cast<double>(s.problems.size()), 2);
    check("steps past them", static_cast<double>(s.steps.size()), 1);
}

static void words() {
    u64 ns = 0;
    check("20us", sim_time("20us", &ns) ? static_cast<double>(ns) : -1, 20e3);
    check("1.5s", sim_time("1.5s", &ns) ? static_cast<double>(ns) : -1, 1.5e9);
    check("2min", sim_time("2min", &ns) ? static_cast<double>(ns) : -1, 120e9);
    check("no unit", sim_time("20", &ns), false);
    check("below none", sim_time("-1s", &ns), false);
    check("shown", sim_shown("OK\r\n\"\x01\\"), "OK\\r\\n\\\"\\x01\\\\");
    check("time shown", sim_time_text(1'500'000'000) + " " + sim_time_text(80'000'000) + " " + sim_time_text(20'000), "1.5s 80ms 20us");
}

static void columns() {
    std::vector<double> v;
    std::string why;
    const auto all = [&] {
        std::string s;
        for (const double x : v) s += std::to_string(static_cast<int>(x * 100)) + " ";
        return s;
    };
    const char* csv = "time,celsius,percent\n0,25.5,40\n1,-3,41\n";
    check("by name", sim_column(csv, "celsius", &v, &why) ? all() : why, "2550 -300 ");
    check("by number", sim_column(csv, "1", &v, &why) ? all() : why, "0 100 ");
    check("the last", sim_column(csv, "", &v, &why) ? all() : why, "4000 4100 ");
    check("a list", sim_column("1\n2.5\n\n3\n", "", &v, &why) ? all() : why, "100 250 300 ");
    check("no such column", sim_column(csv, "kelvin", &v, &why) || !why.contains("kelvin"), false);
    check("no number", sim_column("a,b\n1,x\n", "b", &v, &why) || why.empty(), false);
}

int main() {
    headers();
    steps();
    problems();
    words();
    columns();
    if (!failed) std::printf("ok\n");
    return failed ? 1 : 0;
}

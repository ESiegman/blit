// A file's lines sent to a serial port one at a time (linepace.hpp): what is
// due when, after a wait or the device's prompt.
#include <cstdio>
#include <string>

#include "linepace.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string wait_of(std::string_view typed) {
    LineWait w;
    if (!line_wait_parse(typed, &w)) return "no";
    return w.prompt.empty() ? std::to_string(w.ms) + " ms" : "[" + w.prompt + "]";
}

static constexpr u64 kMs = 1'000'000;

static std::string seen(std::string s) {
    for (char& c : s) c = c == '\r' ? '<' : c == '\n' ? '/' : c;
    return s;
}

int main() {
    std::string waits;
    for (const char* t : {"20", " 20 ms ", "0.5 s", "0", "61 s", "", "  ", "> ", "uart:~$", "ok", "\"1\"", "\">> \"", "3 dots", "-5"}) waits += wait_of(t) + " ";
    check("what is typed for the wait", waits, "20 ms 20 ms 500 ms 0 ms no no no [>] [uart:~$] [ok] [1] [>> ] [3 dots] [-5] ");

    // The line ends of any kind, each sent as Return is; a blank line too; the last with no end of its own.
    {
        LinePace p("a\nb\r\n\rc", "\r\n", {}, 0, 10);
        std::string got;
        for (u64 now = 0; !p.over(); ++now) got += p.next(now) + "|", p.gone(now);
        check("each line ended as Return is", seen(got) + std::to_string(p.lines()), "a</|b</|</|c</|4");
    }
    // A wait: from when the line has crossed the wire (9600 baud: 10 bytes in 10.4 ms), not from when it was given.
    {
        LinePace p("123456789\nx\n", "\r", {20, {}}, 9600, 10);
        std::string got = seen(p.next(0));
        got += "," + p.next(5 * kMs);  // (not gone yet)
        p.gone(5 * kMs);
        got += "," + p.next(35 * kMs);
        got += "," + std::to_string(p.wait_ms(5 * kMs)) + "," + std::to_string(p.left());
        got += "," + seen(p.next(36 * kMs));
        got += p.over() ? ",over" : ",on";
        p.gone(36 * kMs);
        got += std::string(p.over() ? ",over" : ",on") + "," + std::to_string(p.wait_ms(36 * kMs));
        check("a wait after a line", got, "123456789<,,,31,2,x<,on,over,0");
    }
    // A prompt: at the end of what came, its colours and spaces left out, cut
    // anywhere; not its echo in the middle of a line, nor the one before.
    {
        LinePace p("set a > b\nnext\n", "\r", {0, "$"}, 115200, 10);
        p.heard("uart:~$ ");
        std::string got = seen(p.next(0));
        p.gone(0);
        for (const char* s : {"set a $ > b\r\n", "\x1b[1;32mua", "rt:~", "$\x1b[", "m "}) p.heard(s), got += p.next(kMs).empty() ? "." : "!", got += p.wait_ms(kMs) == 0 ? "0" : "w";
        check("until the prompt is back", got, "set a > b<.w.w.w!w.w");
    }
    {
        LinePace p("G1 X1\nG1 X2\n", "\n", {0, "ok"}, 115200, 10);
        (void)p.next(0);
        p.gone(0);
        p.heard("look out\n");
        std::string got = p.next(1).empty() ? "waits," : "sent,";
        p.heard("ok\r\nT:20 B:20\r\n");
        got += seen(p.next(1));
        check("a line of its own, more after it", got, "waits,G1 X2/");
    }
    {
        LinePace p("a\nb\n", "\r", {0, ">"}, 0, 10);
        (void)p.next(0);
        const bool early = p.late(~0ull);
        p.gone(0);
        const std::string got = std::string(early ? "late" : "no") + (p.late(9999 * kMs) ? ",late" : ",no") + (p.late(10'000 * kMs) ? ",late," : ",no,") + p.next(10'000 * kMs);
        check("a prompt that does not come", got + std::to_string(p.left()), "no,no,late,2");
    }
    if (!failed) std::printf("linepace: all passed\n");
    return failed ? 1 : 0;
}

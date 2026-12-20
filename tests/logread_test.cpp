// A log read (logread.hpp): a line's level and time, macOS's log stream
// and journalctl's JSON entries.
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>

#include "logread.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// The time read off a line, then what is left of it (read after: the two
// in one expression would be in either order).
static std::string timed(std::string_view* l) {
    const std::string time = log_line_time(l);
    return time + "|" + std::string(*l);
}

int main() {
    check("ERROR", std::to_string(log_line_level("2026-12-03 12:00:00 ERROR something broke")), std::to_string(kLogError));
    check("UVM_WARNING", std::to_string(log_line_level("UVM_WARNING @ 10ns: x")), std::to_string(kLogWarning));
    check("a compiler's", std::to_string(log_line_level("a.c:3:1: error: no")), std::to_string(kLogError));
    check("[W]", std::to_string(log_line_level("[W] careful")), std::to_string(kLogWarning));
    check("not in a word", std::to_string(log_line_level("TERRORS of INFORMATION")), "-1");
    std::string_view l = "[2026-12-03 12:34:56,123] started";
    check("a bracketed time", timed(&l), "2026-12-03 12:34:56,123|started");
    l = "2026-12-03T12:34:56Z boot";
    check("ISO", timed(&l), "2026-12-03T12:34:56Z|boot");
    l = "no time here";
    check("none", timed(&l), "|no time here");
    json::Doc mac;
    mac.parse(R"({"timestamp":"2026-12-03 12:34:56.789012-0800","messageType":"Error","processImagePath":"/usr/libexec/x","processID":42,"subsystem":"com.a","category":"net","eventMessage":"down"})");
    LogEntry e;
    check("macOS's", log_entry_read(mac.root(), &e) ? e.time + " " + std::to_string(e.level) + " " + e.process + " " + std::to_string(e.pid) + " " + e.where + " " + e.message : "no",
          "12:34:56.789 " + std::to_string(kLogError) + " x 42 com.a:net down");
    setenv("TZ", "UTC", 1);
    tzset();
    json::Doc jd;
    jd.parse(R"({"__REALTIME_TIMESTAMP":"1700000000123000","PRIORITY":"4","SYSLOG_IDENTIFIER":"sshd","_PID":"7","_SYSTEMD_UNIT":"ssh.service","MESSAGE":[104,105]})");
    LogEntry j;
    check("journalctl's", log_entry_read(jd.root(), &j) ? j.time + " " + std::to_string(j.level) + " " + j.process + " " + std::to_string(j.pid) + " " + j.where + " " + j.message : "no",
          "22:13:20.123 " + std::to_string(kLogWarning) + " sshd 7 ssh.service hi");
    json::Doc other;
    other.parse(R"({"x":1})");
    LogEntry o;
    check("neither", log_entry_read(other.root(), &o) ? "yes" : "no", "no");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("logread: all passed\n");
    return failed ? 1 : 0;
}

// Structured logs (logtable.hpp): what several loggers write read as
// entries, times and the gaps between them, the filter, and the table.
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>

#include "logtable.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static LogEntry entry(std::string_view line, u64 n = 1) {
    LogEntry e;
    e.line = n;
    if (!log_json_line(line, &e)) {
        e.message = std::string(line);
        e.time = log_line_time(&line);
        e.clock = log_time_read(e.time, &e.at);
    }
    return e;
}

// An entry as "level time | message | the other fields".
static std::string said(std::string_view line) {
    LogEntry e;
    if (!log_json_line(line, &e)) return "not JSON";
    std::string s = std::string(log_level_name(e.level)) + " " + e.time + " | " + e.message + " |";
    for (const LogField& f : e.fields)
        if (!f.taken) s += " " + f.key + "=" + f.value;
    return s;
}

static std::string takes(const char* filter, const LogEntry& e) {
    LogFilter f;
    std::string why;
    if (!log_filter_read(filter, &f, &why)) return why;
    return log_filter_takes(f, e) ? "yes" : "no";
}

static std::string gap(const char* a, const char* b) { return log_gap(entry("{\"time\":" + std::string(a) + "}"), entry("{\"time\":" + std::string(b) + "}")); }

int main() {
    setenv("TZ", "UTC", 1);
    tzset();

    // Loggers, each with its own names, numbers and times.
    check("pino", said(R"({"level":50,"time":1700000000123,"pid":7,"req":{"method":"GET","url":"/a"},"msg":"failed"})"), "error 2023-11-14 22:13:20.123 | failed | pid=7 req.method=GET req.url=/a");
    check("zap", said(R"({"level":"warn","ts":1700000000.1234567,"caller":"a/b.go:12","msg":"slow"})"), "warning 2023-11-14 22:13:20.123 | slow | caller=a/b.go:12");
    check("slog", said(R"({"time":"2026-12-03T12:34:56.789-05:00","level":"DEBUG-4","msg":"x"})"), "debug 2026-12-03T12:34:56.789-05:00 | x |");
    check("tracing", said(R"({"timestamp":"2026-12-03T12:34:56Z","level":"INFO","fields":{"message":"up","port":80},"target":"app"})"), "info 2026-12-03T12:34:56Z | up | fields.port=80 target=app");
    check("python-json-logger", said(R"({"asctime":"2026-12-03 12:34:56,789","levelname":"CRITICAL","message":"m","levelno":50})"), "fault 2026-12-03 12:34:56,789 | m | levelno=50");
    check("Python's level by number", said(R"({"levelno":40,"message":"m"})"), "error  | m |");
    check("Serilog", said(R"({"@t":"2026-12-03T12:34:56.7Z","@l":"Error","@mt":"User {Id}","Id":3})"), "error 2026-12-03T12:34:56.7Z | User {Id} | Id=3");
    check("Elastic's, its keys with dots", said(R"({"@timestamp":"2026-12-03T12:34:56Z","log.level":"warn","message":"m"})"), "warning 2026-12-03T12:34:56Z | m |");
    check("Google Cloud", said(R"({"severity":"NOTICE","timestamp":"2026-12-03T12:34:56Z","textPayload":"m"})"), "notice 2026-12-03T12:34:56Z | m |");
    check("OpenTelemetry", said(R"({"timeUnixNano":"1700000000123456789","severityNumber":17,"body":{"stringValue":"m"}})"), "error 2023-11-14 22:13:20.123 | m |");
    check("MongoDB", said(R"({"t":{"$date":"2026-12-03T12:34:56.789+00:00"},"s":"W","c":"NETWORK","msg":"m"})"), "warning 2026-12-03T12:34:56.789+00:00 | m | c=NETWORK");
    check("journalctl's", said(R"({"__REALTIME_TIMESTAMP":"1700000000123000","PRIORITY":"3","MESSAGE":"m"})"), "error 2023-11-14 22:13:20.123 | m |");
    check("no level, no time: a count is not one", said(R"({"t":1234,"n":12345678901234567890,"ok":true,"none":null,"tags":["a",1]})"), "info  |  | t=1234 n=12345678901234567890 ok=true none=null tags=[\"a\",1]");
    check("cut short", said(R"({"level":"info","msg":"ha)"), "not JSON");
    check("an array", said("[1,2]"), "not JSON");
    check("a nested one with nothing in it", said(R"({"msg":"m","a":{},"":1})"), "info  | m | a={}");

    // The time between two.
    check("microseconds, of numbers a double can not hold", gap("1700000000123456789", "1700000000123458039"), "+1.2 \xC2\xB5s");
    check("milliseconds", gap("1700000000123", "1700000000373"), "+250 ms");
    check("seconds, across time zones", gap("\"2026-12-03T12:00:00Z\"", "\"2026-12-03T07:00:01.5-05:00\""), "+1.50 s");
    check("back", gap("\"2026-12-03 12:00:00,020\"", "\"2026-12-03 12:00:00,000\""), "-20 ms");
    check("minutes", gap("1700000000", "1700000125"), "+2 m 05 s");
    check("hours", gap("1700000000", "1700007500"), "+2 h 05 m");
    check("days", gap("1700000000", "1700270000"), "+3 d 03 h");
    check("just under a unit", gap("1700000000000000000", "1700000000999999999"), "+1.00 s");
    check("past midnight", gap("\"23:59:59.5\"", "\"00:00:00\""), "+500 ms");
    check("since it started", gap("1.25", "2.5"), "+1.25 s");
    check("clocks that differ", gap("\"12:00:00\"", "1700000000"), "");
    check("the same", gap("1700000000", "1700000000"), "0");
    i64 at = 0;
    check("a leap day", log_time_read("2024-02-29T00:00:00Z", &at) == kLogEpoch ? std::to_string(at / 1'000'000'000) : "none", "1709164800");
    check("not a time", std::to_string(log_time_read("2024-13-01T00:00:00Z", &at)) + std::to_string(log_time_read("soon", &at)), "00");

    // The filter.
    const LogEntry e = entry(R"({"level":"error","msg":"Request timed out","res":{"status":503},"path":"/api/v2","took":12.5})");
    check(">=", takes("status>=500", e), "yes");
    check("<", takes("took<12", e), "no");
    check("= any case", takes("path=/API/v2", e), "yes");
    check("~", takes("path~^/api/v[0-9]+$", e), "yes");
    check("!~", takes("path!~^/api", e), "no");
    check("level, by how serious", takes("level>=warning", e) + takes("level<error", e) + takes("level=err", e), "yesnoyes");
    check("all of them", takes("status>=500 \"timed out\" !retry", e), "yes");
    check("!text", takes("!TIMED", e), "no");
    check("a field's text", takes("v2", e), "yes");
    check("a field it has not", takes("user=ada", e) + takes("user!=ada", e), "noyes");
    check("message", takes("message~out$", entry("ran out")), "yes");
    check("a value in quotes", takes("msg=\"request timed out\"", e), "yes");
    check("not a pattern", takes("path~(", e), "not a regular expression: (");

    // The table: columns, what is the same in all said apart, a line that
    // is not JSON among them.
    std::deque<LogEntry> kept;
    kept.push_back(entry(R"({"time":"12:00:00.000","level":"info","app":"web","msg":"start","id":1})", 1));
    kept.push_back(entry("Traceback (most recent call last):", 2));
    kept.push_back(entry(R"({"time":"12:00:00.250","level":"error","app":"web","msg":"two\nlines","id":20,"why":"disk"})", 3));
    kept.push_back(entry(R"({"time":"12:00:02.250","level":"debug","app":"web","msg":"caf)" "\xC3\xA9" R"(","id":3})", 4));
    const LogColumns c = log_columns(kept);
    std::string cols;
    for (const std::string& n : c.names) cols += n + " ";
    check("columns", cols + "| " + (c.same.size() == 1 ? c.same[0].key + "=" + c.same[0].value : "?"), "id why | app=web");
    std::vector<const LogEntry*> rows;
    for (const LogEntry& x : kept) rows.push_back(&x);
    check("the table", log_table(rows, {{"id"}, c.same}, nullptr).text,
          "   time            since  level    id  message\n"
          "1  12:00:00.000           info      1  start\n"
          "2                         info         Traceback (most recent call last):\n"
          "3  12:00:00.250  +250 ms  error    20  two \xE2\x80\xA6  why=disk\n"
          "4  12:00:02.250  +2.00 s  debug     3  caf\xC3\xA9\n");
    check("times from a row", log_table({&kept[0], &kept[3]}, {}, &kept[2]).text,
          "   time            since  level    message\n"
          "1  12:00:00.000  -250 ms  info     start  app=web  id=1\n"
          "4  12:00:02.250  +2.00 s  debug    caf\xC3\xA9  app=web  id=3\n");
    const LogEntry a = entry(R"({"time":"2026-12-03T12:00:00Z","msg":"a"})"), b = entry(R"({"time":"2026-12-03T12:00:01Z","msg":"b"})", 2), next = entry(R"({"time":"2026-12-04T12:00:01Z","msg":"c"})", 3);
    check("all of one day", log_table({&a, &b}, {}, nullptr).text, "   2026-12-03    since  level    message\n1  12:00:00Z            info     a\n2  12:00:01Z   +1.00 s  info     b\n");
    check("of two", log_table({&b, &next}, {}, nullptr).text.substr(0, 64), "   time                       since  level    message\n2  2026-12");
    const LogTableText t = log_table(rows, c, nullptr);
    check("a run of ink starts at each place", std::to_string(t.off.size() == t.style.size() && std::is_sorted(t.off.begin(), t.off.end())), "1");
    check("an entry whole", log_entry_text(entry(R"({"level":"error","msg":"m","n":1,"stack":"a\nb"})", 9)), "Line 9  error\n\nm\n\nn      1\nstack\n  a\n  b\n");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("logtable: all passed\n");
    return failed ? 1 : 0;
}

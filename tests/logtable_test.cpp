// Structured logs (logtable.hpp): what several loggers write read as
// entries, times and the gaps between them, the filter, and the table.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "logread.hpp"
#include "logrows.hpp"
#include "logtable.hpp"
#include "table.hpp"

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

static std::string gap(const char* a, const char* b) {
    const LogEntry x = entry("{\"time\":" + std::string(a) + "}"), y = entry("{\"time\":" + std::string(b) + "}");
    i64 ns = 0;
    return log_between(x.at, x.clock, y.at, y.clock, &ns) ? log_gap_text(ns) : "";
}

// A table's rows (those in `order`, else all) as they are drawn, the columns not hidden.
static std::string drawn(const TableSource& t, const std::vector<bool>& hidden, const std::vector<u32>* order = nullptr) {
    std::string s;
    for (u32 c = 0; c < t.columns().size(); ++c)
        if (!hidden[c]) s += t.columns()[c].name + " ";
    for (u64 i = 0; i < (order ? order->size() : t.rows()); ++i) {
        const u64 r = order ? (*order)[i] : i;
        s += "| " + std::to_string(t.number(r) + 1);
        for (u32 c = 0; c < t.columns().size(); ++c)
            if (!hidden[c]) s += "," + t.shown(r, c);
        s += " ";
    }
    return s;
}

static std::string list(const std::vector<u32>& rows) {
    std::string s;
    for (const u32 r : rows) s += std::to_string(r) + " ";
    return s;
}

static u32 column(const TableSource& t, std::string_view name) {
    return static_cast<u32>(std::ranges::find(t.columns(), name, &TableColumn::name) - t.columns().begin());
}

static TableFilter filter(const TableSource& t, const char* typed) {
    TableFilter f;
    std::string why;
    if (!t.filter_read(typed, &f, &why)) std::printf("FAIL: %s: %s\n", typed, why.c_str()), ++failed;
    return f;
}

// The rows of a log as the table tab has them.
static void as_rows() {
    const std::vector<std::string> lines = {
        R"({"time":"2026-12-03T12:00:00.000Z","level":"info","app":"web","msg":"start","id":1,"took":2})",
        "Traceback (most recent call last): status=503",
        R"({"time":"2026-12-03T12:00:00.250Z","level":"error","app":"web","msg":"two\nlines","id":20,"why":"disk","res":{"status":503}})",
        R"({"time":"2026-12-03T12:00:02.250Z","level":"debug","app":"web","msg":"caf)" "\xC3\xA9" R"(","id":3,"took":0.5})",
        R"({"time":"2026-12-03T12:00:01.250Z","level":"warn","app":"web","msg":"back","id":null,"res":{"status":404},"user":"ada l"})",
    };
    LogRows put(1000, 1 << 20);
    std::vector<LogEntry> entries;
    for (const std::string& l : lines) entries.push_back(entry(l, entries.size() + 1)), put.add(entries.back());
    const std::shared_ptr<LogTable> t = put.table();
    check("the columns on show: not what every row says, which is said apart", t->column_names(t->hidden({})) + "| " + (t->same().size() == 1 ? t->same()[0].key + "=" + t->same()[0].value : "?"),
          "id took why res.status user| app=web");
    check("time, since, level and message first; a line that is not JSON among them", drawn(*t, t->hidden({"id"})),
          "time since level message id | 1,12:00:00.000Z,,info,start,1 | 2,,,info,Traceback (most recent call last): status=503, "
          "| 3,12:00:00.250Z,+250 ms,error,two\nlines,20 | 4,12:00:02.250Z,+2 s,debug,caf\xC3\xA9,3 | 5,12:00:01.250Z,-1 s,warning,back,null ");
    check("columns by the end of their names", t->column_names(t->hidden({"status", "none"})), "res.status");
    std::string kinds;
    for (const TableColumn& c : t->columns()) kinds += c.type == ColType::kInt ? '#' : c.type == ColType::kFloat ? '.' : 'T';
    check("numbers are numbers", kinds, "T.TTT#.T#T");
    check("since, as it is saved and plotted: seconds", t->cell(2, LogTable::kSince) + " " + t->cell(4, LogTable::kSince), "0.25 -1");
    check("times from a row", drawn(*t->from(entries[2]), {true, false, true, true, true, true, true, true, true, true}), "since | 1,-250 ms | 2, | 3,0 | 4,+2 s | 5,+1 s ");

    // Every filter: the rows log_filter_takes has always given, from the rows as they are kept.
    const auto passing = [&](const char* typed) {
        LogFilter f;
        std::string why, want;
        if (!log_filter_read(typed, &f, &why)) return std::string("not a filter: ") + why;
        for (size_t i = 0; i < entries.size(); ++i)
            if (log_filter_takes(f, entries[i])) want += std::to_string(i) + " ";
        const std::string got = list(table_filter(*t, {filter(*t, typed)}, {}));
        return got == want ? got : "table " + got + "but log " + want;
    };
    check("status>=500", passing("status>=500"), "1 2 ");
    check("res.status<500", passing("res.status<500"), "4 ");
    check("level>=warning", passing("level>=warning"), "2 4 ");
    check("a word in any field", passing("disk") + passing("WEB") + passing("traceback"), "2 0 2 3 4 1 ");
    check("a word and not another", passing("web !two"), "0 3 4 ");
    check("brackets, or", passing("(id=1 or id=3) and took<1"), "3 ");
    check("null", passing("id=null") + "| " + passing("id!=null"), passing("id = null") + "| " + passing("not id = null"));
    check("a pattern", passing("msg~^(start|back)$"), "0 4 ");
    check("a time", passing("time~T12:00:02"), "3 ");
    check("in quotes", passing("user=\"ada l\""), "4 ");
    check("nothing", passing("user=bob"), "");
    check("no filter", filter(*t, "x").text, "x");
    TableFilter bad;
    std::string why;
    check("not a pattern", t->filter_read("path~(", &bad, &why) ? "read" : why, "not a regular expression: (");
    check("the levels shown", list(table_filter(*t, {LogTable::levels(kLogInfo)}, {})) + "| " + list(table_filter(*t, {LogTable::levels(kLogError), filter(*t, "disk")}, {})), "0 1 2 4 | 2 ");

    // Since goes by the rows that pass; sorted, each keeps its own.
    auto pass = std::make_shared<std::vector<u32>>(table_filter(*t, {filter(*t, "level!=error")}, {}));
    check("since, of the rows that pass", drawn(*t->among(pass), {true, false, true, true, true, true, true, true, true, true}, pass.get()), "since | 1, | 2, | 4,+2.25 s | 5,-1 s ");
    std::vector<u32> order = {0, 1, 2, 3, 4};
    table_sort(*t, order, {{LogTable::kLevel, false}}, {});
    check("by level: the most serious first", list(order), "2 4 0 1 3 ");
    table_sort(*t, order, {{LogTable::kTime, true}}, {});
    check("by time: as the clock has it, a line with none last", list(order), "0 2 4 3 1 ");
    table_sort(*t, order, {{LogTable::kSince, false}}, {});
    check("by the time since", list(order), "3 2 4 0 1 ");

    check("one day: said apart, and not in the times shown; whole as they are saved", t->day() + " " + t->shown(0, LogTable::kTime) + " " + t->cell(0, LogTable::kTime), "2026-12-03 12:00:00.000Z 2026-12-03T12:00:00.000Z");
    put.add(entry(R"({"time":"2026-12-04T00:00:01Z","msg":"next"})", 6));
    check("two days", put.table()->day() + put.table()->shown(0, LogTable::kTime), "2026-12-03T12:00:00.000Z");

    // Zones and clocks apart: by the time itself, not its text.
    LogRows said(1000, 1 << 20);
    said.add(entry("    7 |  x"));
    check("a log's messages: as wide as they are", std::to_string(said.table()->keeps_width(LogTable::kMessage)) + std::to_string(said.table()->keeps_indent(LogTable::kMessage)), "10");
    said.lines();
    check("a program's lines: indented, and cut for the fields after them", std::to_string(said.table()->keeps_width(LogTable::kMessage)) + std::to_string(said.table()->keeps_indent(LogTable::kMessage)) + std::to_string(said.table()->keeps_width(LogTable::kTime)), "011");
    LogRows zones(1000, 1 << 20);
    zones.add(entry(R"({"time":"2026-12-03T12:00:00Z","msg":"b"})", 1));
    zones.add(entry(R"({"time":"2026-12-03T06:30:00-05:00","msg":"a"})", 2));
    order = {0, 1};
    table_sort(*zones.table(), order, {{LogTable::kTime, true}}, {});
    check("by time, across zones", list(order), "1 0 ");
}

// Rows that go on coming: a table stays as it was, the next one shares its
// rows; put in order as they come, they are as if sorted together; the
// oldest go where there are too many.
static std::string made_line(u64 i) {
    static const char* const levels[] = {"debug", "info", "info", "info", "warn", "info", "error", "info"};
    const u64 x = i * 2654435761u % 1000;
    char b[256];
    std::snprintf(b, sizeof b, R"({"time":%llu,"level":"%s","msg":"request %llu done","status":%d,"took":%llu.%llu,"path":"/api/v%llu","app":"web"})", static_cast<unsigned long long>(1796299200000 + i), levels[i * 7 % 8],
                  static_cast<unsigned long long>(i), x < 50 ? 503 : 200, static_cast<unsigned long long>(x), static_cast<unsigned long long>(x % 10), static_cast<unsigned long long>(x % 4));
    return b;
}

static void as_it_grows() {
    LogRows put(1'000'000, 1ull << 30);
    std::shared_ptr<LogTable> t = put.table();
    check("none yet", std::to_string(t->rows()) + " " + std::to_string(t->columns().size()), "0 4");
    std::vector<std::vector<u32>> order(3), pass(3);
    std::vector<TableFilter> filters;
    TableSort sorts[3];
    std::shared_ptr<LogTable> early;
    u64 n = 0;
    for (const u64 more : {1, 1, 5, 2000, 3, 700, 40000, 1, 90, 5000}) {
        const u64 had = n;
        for (u64 i = 0; i < more; ++i) put.add(entry(made_line(n), n + 1)), ++n;
        t = put.table();
        if (had == 7) early = t;
        if (filters.empty()) {
            filters = {filter(*t, "status>=500 or took<20")};
            sorts[0] = {{column(*t, "took"), false}}, sorts[1] = {{column(*t, "path"), true}, {column(*t, "took"), true}}, sorts[2] = {};
        }
        for (size_t k = 0; k < 3; ++k) table_extend(*t, order[k], had, k ? filters : std::vector<TableFilter>(), sorts[k], {});
    }
    for (size_t k = 0; k < 3; ++k) {
        std::vector<u32> whole = table_filter(*t, k ? filters : std::vector<TableFilter>(), {});
        table_sort(*t, whole, sorts[k], {});
        check("put in as they came, and sorted together", order[k] == whole ? "the same" : "not", "the same");
    }
    check("all of them", std::to_string(t->rows()) + " " + t->cell(t->rows() - 1, LogTable::kMessage) + " " + std::to_string(t->number(20000)), "47801 request 47800 done 20000");
    check("one from before, as it was", std::to_string(early->rows()) + " " + early->cell(2006, LogTable::kMessage), "2007 request 2006 done");

    // A field that comes later is a column after the others; a kind that changes.
    put.add(entry(R"({"msg":"m","status":"gone","new":1})", 9));
    const std::shared_ptr<LogTable> wider = put.table();
    check("a column more", wider->columns().back().name + (wider->columns()[column(*wider, "status")].type == ColType::kText ? " text" : " numbers"), "new text");
    check("and as many as there were before it", std::to_string(t->columns().size() + 1 == wider->columns().size()), "1");

    // Too many: the oldest go, and a row's ID stays its own.
    LogRows few(20000, 1ull << 30);
    for (u64 i = 0; i < 70000; ++i) few.add(entry(made_line(i), i + 1));
    t = few.table();
    check("the oldest let go of", std::to_string(t->rows() <= 20000 + 16384 && t->rows() >= 20000) + std::to_string(t->gone() + t->rows() == 70000), "11");
    check("an ID", std::to_string(t->id(0) == t->gone()) + " " + std::to_string(t->number(0) == t->gone()), "1 1");
    LogRows small(1'000'000, 3 << 20);
    for (u64 i = 0; i < 70000; ++i) small.add(entry(made_line(i), i + 1));
    check("by their size, too", std::to_string(small.table()->gone() > 0), "1");

    // 200 columns at most; what is past them is still found.
    LogRows wide(1000, 1 << 24);
    for (u64 i = 0; i < 300; ++i) wide.add(entry("{\"msg\":\"m\",\"k" + std::to_string(i) + "\":" + std::to_string(i) + "}", i + 1));
    t = wide.table();
    check("no more columns than there is a use for", std::to_string(t->columns().size()) + " " + list(table_filter(*t, {filter(*t, "k250=250")}, {})), "204 250 ");
}

// What following a long log costs the window, for each tenth of a second of
// it: the rows put in order, and the table made. (The bound is for a slow
// machine with other work.)
static void how_long() {
    constexpr u64 kRows = 300'000;
    using clock = std::chrono::steady_clock;
    const auto ms = [](clock::time_point from) { return std::chrono::duration<double, std::milli>(clock::now() - from).count(); };
    LogRows put(1'000'000, 1ull << 30);
    auto from = clock::now();
    for (u64 i = 0; i < kRows; ++i) put.add(entry(made_line(i), i + 1));
    std::shared_ptr<LogTable> t = put.table();
    std::printf("%llu lines read and kept: %.0f ms\n", static_cast<unsigned long long>(kRows), ms(from));
    from = clock::now();
    const std::vector<TableFilter> filters = {filter(*t, "status>=500 or took<500")};
    std::vector<u32> order = table_filter(*t, filters, {});
    std::printf("filtered: %.0f ms\n", ms(from));
    from = clock::now();
    const TableSort sort = {{column(*t, "took"), false}};
    table_sort(*t, order, sort, {});
    std::printf("sorted: %.0f ms\n", ms(from));
    double most = 0;
    for (u64 round = 0; round < 20; ++round) {
        const u64 had = t->rows();
        for (u64 i = 0; i < 100; ++i) put.add(entry(made_line(had + i), had + i + 1));
        from = clock::now();
        t = put.table();
        table_extend(*t, order, had, filters, sort, {});
        most = std::max(most, ms(from));
    }
    std::printf("100 more, put in their places: %.2f ms at most\n", most);
    check("100 rows more are put in place in no time", most < 100 ? "yes" : std::to_string(most) + " ms", "yes");
}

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
    check("microseconds, of numbers a double can not hold", gap("1700000000123456789", "1700000000123458039"), "+1.25 \xC2\xB5s");
    check("milliseconds", gap("1700000000123", "1700000000373"), "+250 ms");
    check("seconds, across time zones", gap("\"2026-12-03T12:00:00Z\"", "\"2026-12-03T07:00:01.5-05:00\""), "+1.5 s");
    check("back", gap("\"2026-12-03 12:00:00,020\"", "\"2026-12-03 12:00:00,000\""), "-20 ms");
    check("minutes", gap("1700000000", "1700000125"), "+2 min 5 s");
    check("hours", gap("1700000000", "1700007500"), "+2 h 5 min");
    check("days", gap("1700000000", "1700270000"), "+3 days 3 h");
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

    as_rows();
    as_it_grows();
    how_long();
    check("an entry whole", log_entry_text(entry(R"({"level":"error","msg":"m","n":1,"stack":"a\nb"})", 9)), "Line 9  error\n\nm\n\nn      1\nstack\n  a\n  b\n");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("logtable: all passed\n");
    return failed ? 1 : 0;
}

#include "logtable.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <utility>

#include "amount.hpp"
#include "json.hpp"
#include "strutil.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr i64 kSecond = 1'000'000'000;
constexpr i64 kDay = 86400 * kSecond;

// How a level is written where it is a number.
enum Scale : u8 { kPino, kPython, kSyslog, kOtel };

// What loggers call an entry's level, time and message, the first a line
// has that reads as one. Another logger's names are another row.
struct LevelKey {
    std::string_view key;
    Scale scale;
};
constexpr LevelKey kLevelKeys[] = {
    {"level", kPino},              // pino, bunyan, zap, zerolog, logrus, slog, tracing, structlog
    {"levelname", kPython},        // python-json-logger
    {"severity", kSyslog},         // Google Cloud, Stackdriver's loggers
    {"log.level", kSyslog},        // Elastic Common Schema
    {"lvl", kPino},                // log15
    {"@l", kSyslog},               // Serilog's compact format
    {"severityText", kSyslog},     // OpenTelemetry
    {"severity_text", kSyslog},    // the same, by the collector's file exporter
    {"severityNumber", kOtel},     //
    {"loglevel", kSyslog},         //
    {"levelno", kPython},          //
    {"PRIORITY", kSyslog},         // journalctl -o json
    {"messageType", kSyslog},      // macOS's log --style ndjson
    {"s", kSyslog},                // MongoDB
};
constexpr std::string_view kTimeKeys[] = {
    "time", "timestamp", "@timestamp", "ts", "@t", "asctime", "datetime", "date", "t.$date", "timeUnixNano", "observedTimeUnixNano", "__REALTIME_TIMESTAMP", "t", "created",
};
constexpr std::string_view kMessageKeys[] = {
    "msg", "message", "fields.message", "@m", "@mt", "short_message", "textPayload", "jsonPayload.message", "body.stringValue", "body", "eventMessage", "MESSAGE", "event", "log", "text",
};

bool digit(char c) { return c >= '0' && c <= '9'; }

bool number_read(std::string_view s, double* v) {
    if (s.empty() || s.size() > 40 || !(digit(s[0]) || s[0] == '-' || s[0] == '+' || s[0] == '.')) return false;
    const std::string t(s);
    char* end = nullptr;
    *v = std::strtod(t.c_str(), &end);
    return end == t.c_str() + t.size() && std::isfinite(*v);
}

int level_number(double n, Scale scale) {
    switch (scale) {
        case kPino:
            if (n < 8) return level_number(n, kSyslog);
            return n >= 60 ? kLogFault : n >= 50 ? kLogError : n >= 40 ? kLogWarning : n >= 30 ? kLogInfo : kLogDebug;
        case kPython: return n >= 50 ? kLogFault : n >= 40 ? kLogError : n >= 30 ? kLogWarning : n >= 20 ? kLogInfo : kLogDebug;
        case kSyslog: return n < 0 || n > 7 ? -1 : n <= 2 ? kLogFault : n <= 3 ? kLogError : n <= 4 ? kLogWarning : n <= 5 ? kLogNotice : n <= 6 ? kLogInfo : kLogDebug;
        case kOtel: return n < 1 || n > 24 ? -1 : n >= 21 ? kLogFault : n >= 17 ? kLogError : n >= 13 ? kLogWarning : n >= 9 ? kLogInfo : kLogDebug;
    }
    return -1;
}

// Days from 1970-01-01 to a date (Howard Hinnant's days_from_civil).
i64 days_from(i64 y, i64 m, i64 d) {
    y -= m <= 2;
    const i64 era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    const i64 doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

// A number that is a time: since the epoch in the unit its size says, or
// (a small one with a fraction) seconds since the program started. A small
// whole number could be in any unit, and is not taken for a time.
LogClock number_time(std::string_view s, i64* at) {
    double v = 0;
    if (!number_read(s, &v) || v < 0) return kLogNoClock;
    const int down = v >= 1e17 ? 0 : v >= 1e14 ? 3 : v >= 1e11 ? 6 : 9;  // (its unit is 10^down ns)
    if (v < 1e8 && s.find('.') == std::string_view::npos) return kLogNoClock;
    if (v >= 9e18) return kLogNoClock;
    if (s.find_first_of("eE") != std::string_view::npos) {
        *at = std::llround(v * std::pow(10.0, std::max(0, down - 3))) * (down >= 3 ? 1000 : 1);  // (a double keeps microseconds, no more)
    } else {  // (by its digits: a double has not enough of them)
        i64 n = 0;
        size_t k = s[0] == '+';
        for (; k < s.size() && digit(s[k]); ++k) n = n * 10 + (s[k] - '0');
        if (k < s.size() && s[k] == '.') ++k;
        for (int i = 0; i < down; ++i) n = n * 10 + (k < s.size() && digit(s[k]) ? s[k++] - '0' : 0);
        *at = n;
    }
    return v < 1e8 ? kLogSince : kLogEpoch;
}

// A time since the epoch, as this machine's clock shows it.
std::string time_text(i64 at) {
    const std::time_t s = static_cast<std::time_t>(at / kSecond);
    std::tm tm{};
    localtime_r(&s, &tm);
    char b[96];
    std::snprintf(b, sizeof b, "%04d-%02d-%02d %02d:%02d:%02d.%03d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, static_cast<int>(at / 1'000'000 % 1000));
    return b;
}

void flatten(const json::Value& v, const std::string& path, int depth, std::vector<LogField>* out) {
    if (out->size() >= 200) return;  // (more than a row could show)
    if (v.is_object() && v.size() && depth < 6) {
        for (const json::Value m : v) flatten(m, path.empty() ? std::string(m.key()) : path + "." + std::string(m.key()), depth + 1, out);
        return;
    }
    LogField f;
    f.key = path;
    if (v.is_string()) f.value = std::string(v.str());
    else if (v.is_number()) f.value = std::string(v.number_text()), f.number = true;
    else json::dump(f.value, v);
    out->push_back(std::move(f));
}

LogField* field_named(LogEntry& e, std::string_view key) {
    const auto it = std::ranges::find(e.fields, key, &LogField::key);
    return it == e.fields.end() ? nullptr : &*it;
}

size_t cells(std::string_view s) {
    size_t n = 0;
    for (size_t at = 0; at < s.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + at, s.size() - at);
        n += cp_width(d.cp), at += d.len;
    }
    return n;
}

}  // namespace

const char* log_level_name(u8 l) {
    static const char* const n[] = {"fault", "error", "warning", "notice", "info", "debug"};
    return n[std::min<u8>(l, kLogDebug)];
}

static_assert(kLogFault == 0 && kLogError == 1 && kLogWarning == 2 && kLogNotice == 3 && kLogInfo == 4 && kLogDebug == 5);  // (filter_level's)
int log_level_word(std::string_view w) { return filter_level(w); }

LogClock log_time_read(std::string_view s, i64* at) {
    size_t p = 0;
    auto number = [&](size_t n, i64* v) {
        *v = 0;
        for (size_t k = 0; k < n; ++k, ++p) {
            if (p >= s.size() || !digit(s[p])) return false;
            *v = *v * 10 + (s[p] - '0');
        }
        return true;
    };
    auto sep = [&](std::string_view any) { return p < s.size() && any.find(s[p]) != std::string_view::npos ? (++p, true) : false; };
    i64 y = 0, mo = 0, d = 0, h = 0, mi = 0, sec = 0, ns = 0;
    const bool dated = number(4, &y) && sep("-/") && number(2, &mo) && sep("-/") && number(2, &d) && sep("T t");
    if (!dated) p = 0;
    if (dated && (mo < 1 || mo > 12 || d < 1 || d > 31)) return kLogNoClock;
    if (!number(2, &h) || !sep(":") || !number(2, &mi) || !sep(":") || !number(2, &sec) || h > 24 || mi > 59 || sec > 60) return kLogNoClock;
    if (sep(".,")) {
        i64 unit = kSecond / 10;
        for (; p < s.size() && digit(s[p]); ++p, unit /= 10) ns += (s[p] - '0') * unit;
    }
    while (sep(" ")) {}
    i64 off = 0;
    if (p < s.size() && (s[p] == '+' || s[p] == '-')) {
        const i64 sign = s[p] == '-' ? -1 : 1;
        i64 oh = 0, om = 0;
        ++p;
        if (!number(2, &oh)) return kLogNoClock;
        sep(":");
        if (p < s.size() && !number(2, &om)) return kLogNoClock;
        off = sign * (oh * 3600 + om * 60);
    } else {
        sep("Zz");
    }
    *at = ((dated ? days_from(y, mo, d) * 86400 : 0) + h * 3600 + mi * 60 + sec - (dated ? off : 0)) * kSecond + ns;
    return dated ? kLogEpoch : kLogDay;
}

bool log_json_line(std::string_view line, LogEntry* e) {
    const size_t from = line.find_first_not_of(" \t");
    if (from == std::string_view::npos || line[from] != '{') return false;
    json::Doc doc;
    if (!doc.parse(std::string(line.substr(from))) || !doc.root().is_object()) return false;
    e->json = true;
    e->level = kLogInfo;
    e->fields.clear();
    flatten(doc.root(), {}, 0, &e->fields);
    std::erase_if(e->fields, [](const LogField& f) { return f.key.empty(); });  // ({}: no field)
    for (const LevelKey& k : kLevelKeys)
        if (LogField* f = field_named(*e, k.key)) {
            double n = 0;
            const int l = number_read(f->value, &n) ? level_number(n, k.scale) : log_level_word(f->value);
            if (l < 0) continue;
            e->level = static_cast<u8>(l), f->taken = true;
            break;
        }
    for (const std::string_view k : kTimeKeys)
        if (LogField* f = field_named(*e, k)) {
            i64 at = 0;
            LogClock c = number_time(f->value, &at);
            const bool number = c != kLogNoClock;
            // (journalctl's, and OpenTelemetry's, are numbers in a string)
            if (!number) c = log_time_read(f->value, &at);
            if (c == kLogNoClock) continue;
            e->at = at, e->clock = c, f->taken = true;
            e->time = number && c == kLogEpoch ? time_text(at) : f->value;
            break;
        }
    for (const std::string_view k : kMessageKeys)
        if (LogField* f = field_named(*e, k); f && !f->number && !f->taken) {
            e->message = f->value, f->taken = true;
            break;
        }
    return true;
}

bool log_between(i64 a, LogClock clock, i64 b, LogClock to, i64* ns) {
    if (clock == kLogNoClock || clock != to) return false;
    *ns = b - a;
    if (clock == kLogDay && *ns < -kDay / 2) *ns += kDay;  // (past midnight)
    return true;
}

std::string log_gap_text(i64 ns) { return ns == 0 ? "0" : (ns > 0 ? "+" : "") + time_text(static_cast<double>(ns)); }

const LogField* log_field(const LogEntry& e, std::string_view name) {
    const LogField* ends = nullptr;
    for (const LogField& f : e.fields) {
        if (f.key == name) return &f;
        if (!ends && f.key.size() > name.size() && f.key.ends_with(name) && f.key[f.key.size() - name.size() - 1] == '.') ends = &f;
    }
    return ends;
}

// ---------------------------------------------------------------- the filter

bool log_filter_read(std::string_view s, LogFilter* f, std::string* why) {
    FilterNames any;
    return FieldFilter::read(s, any, f, why);
}

namespace {

bool holds(const FilterTest& t, const LogEntry& e) {
    if (t.op == FilterTest::kText) return t.in(e.message) || t.in(e.process) || std::ranges::any_of(e.fields, [&](const LogField& f) { return t.in(f.value); });
    // (level by how serious it is, whatever the logger's word or number for it)
    if (t.name == "level" && t.level >= 0) return t.holds_order(t.level - static_cast<int>(e.level));
    if (const LogField* f = log_field(e, t.name)) return t.holds(f->value);
    if (t.name == "message" || t.name == "msg" || t.name == "text") return t.holds(e.message);
    if (t.name == "level") return t.holds(log_level_name(e.level));
    if (t.name == "time" && !e.time.empty()) return t.holds(e.time);
    if (t.name == "process" && !e.process.empty()) return t.holds(e.process);
    if (t.name == "pid" && e.pid) return t.holds(std::to_string(e.pid));
    return e.json ? t.holds_without() : filter_line_holds(t, e.message);
}

}  // namespace

bool log_filter_takes(const LogFilter& f, const LogEntry& e) {
    return f.pass([&](const FilterTest& t) { return holds(t, e); });
}

std::string log_entry_text(const LogEntry& e) {
    std::string s = "Line " + std::to_string(e.line) + (e.time.empty() ? "" : "  " + e.time) + "  " + log_level_name(e.level) + "\n\n" + e.message + "\n";
    size_t wide = 0;
    for (const LogField& f : e.fields)
        if (!f.taken) wide = std::max(wide, cells(f.key));
    wide = std::min<size_t>(wide, 40);
    if (wide) s += "\n";
    for (const LogField& f : e.fields) {
        if (f.taken) continue;
        // (a stack, or another text of several lines: under its name)
        const bool block = f.value.find('\n') != std::string::npos;
        s += block ? f.key : cells(f.key) > wide ? f.key + "  " : f.key + std::string(wide - cells(f.key) + 2, ' ');
        if (!block) {
            s += f.value + "\n";
            continue;
        }
        s += "\n  ";
        for (const char c : f.value) {
            s += c;
            if (c == '\n') s += "  ";
        }
        s += "\n";
    }
    return s;
}

}  // namespace blit

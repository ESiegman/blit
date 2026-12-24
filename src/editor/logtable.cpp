#include "logtable.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <unordered_map>
#include <utility>

#include "json.hpp"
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

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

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

// One line of a value, as a cell has it: no breaks nor control characters.
std::string one_line(std::string_view s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.remove_suffix(1);
    const size_t nl = s.find('\n');
    std::string out(s.substr(0, std::min<size_t>(nl, 2000)));
    for (char& c : out)
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) c = ' ';
    if (nl != std::string_view::npos || s.size() > 2000) out += " \xE2\x80\xA6";
    return out;
}

size_t cells(std::string_view s) {
    size_t n = 0;
    for (size_t at = 0; at < s.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + at, s.size() - at);
        n += cp_width(d.cp), at += d.len;
    }
    return n;
}

// s in a cell `width` wide: cut with an ellipsis, or filled with spaces (in
// front for a number).
std::string fit(std::string s, size_t width, bool right) {
    const size_t have = cells(s);
    if (have <= width) return right ? std::string(width - have, ' ') + s : s + std::string(width - have, ' ');
    size_t n = 0, at = 0;
    while (at < s.size()) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + at, s.size() - at);
        if (n + cp_width(d.cp) + 1 > width) break;
        n += cp_width(d.cp), at += d.len;
    }
    s.resize(at);
    s += "\xE2\x80\xA6";
    return s + std::string(width - n - 1, ' ');
}

}  // namespace

const char* log_level_name(u8 l) {
    static const char* const n[] = {"fault", "error", "warning", "notice", "info", "debug"};
    return n[std::min<u8>(l, kLogDebug)];
}

int log_level_word(std::string_view w) {
    static constexpr std::pair<std::string_view, u8> kWords[] = {
        {"fatal", kLogFault}, {"critical", kLogFault}, {"crit", kLogFault}, {"alert", kLogFault}, {"emergency", kLogFault}, {"emerg", kLogFault}, {"panic", kLogFault},
        {"dpanic", kLogFault}, {"fault", kLogFault}, {"f", kLogFault}, {"c", kLogFault}, {"error", kLogError}, {"err", kLogError}, {"eror", kLogError}, {"severe", kLogError}, {"e", kLogError},
        {"warning", kLogWarning}, {"warn", kLogWarning}, {"wrn", kLogWarning}, {"w", kLogWarning}, {"notice", kLogNotice}, {"default", kLogNotice}, {"information", kLogInfo},
        {"informational", kLogInfo}, {"info", kLogInfo}, {"inf", kLogInfo}, {"i", kLogInfo}, {"debug", kLogDebug}, {"dbg", kLogDebug}, {"dbug", kLogDebug}, {"d", kLogDebug},
        {"trace", kLogDebug}, {"trc", kLogDebug}, {"trce", kLogDebug}, {"verbose", kLogDebug}, {"vrb", kLogDebug}, {"silly", kLogDebug}, {"config", kLogDebug}, {"fine", kLogDebug},
        {"finer", kLogDebug}, {"finest", kLogDebug}, {"d1", kLogDebug}, {"d2", kLogDebug}, {"d3", kLogDebug}, {"d4", kLogDebug}, {"d5", kLogDebug}};
    if (const size_t more = w.find_first_of("+-"); more != std::string_view::npos && more > 0) w = w.substr(0, more);  // (Go's slog: "INFO+2")
    const std::string l = lower(w);
    for (const auto& [word, level] : kWords)
        if (l == word) return level;
    return -1;
}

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

std::string log_gap(const LogEntry& a, const LogEntry& b) {
    if (a.clock == kLogNoClock || a.clock != b.clock) return {};
    i64 d = b.at - a.at;
    if (a.clock == kLogDay && d < -kDay / 2) d += kDay;  // (past midnight)
    const char* const sign = d < 0 ? "-" : "+";
    if (d < 0) d = -d;
    char s[64];
    const double v = static_cast<double>(d);
    auto tenths = [&](double unit, const char* name) {
        const double n = v / unit;
        std::snprintf(s, sizeof s, n < 10 && d % static_cast<i64>(unit) ? "%s%.1f %s" : "%s%.0f %s", sign, n, name);
    };
    if (d == 0) return "0";
    if (d < 1000) std::snprintf(s, sizeof s, "%s%lld ns", sign, static_cast<long long>(d));
    else if (d < 999'500) tenths(1e3, "\xC2\xB5s");
    else if (d < 999'500'000) tenths(1e6, "ms");
    else if (d < 60 * kSecond) std::snprintf(s, sizeof s, "%s%.2f s", sign, v / 1e9);
    else if (d < 3600 * kSecond) std::snprintf(s, sizeof s, "%s%lld m %02lld s", sign, static_cast<long long>(d / (60 * kSecond)), static_cast<long long>(d / kSecond % 60));
    else if (d < 2 * kDay) std::snprintf(s, sizeof s, "%s%lld h %02lld m", sign, static_cast<long long>(d / (3600 * kSecond)), static_cast<long long>(d / (60 * kSecond) % 60));
    else std::snprintf(s, sizeof s, "%s%lld d %02lld h", sign, static_cast<long long>(d / kDay), static_cast<long long>(d / (3600 * kSecond) % 24));
    return s;
}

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
    f->terms.clear();
    size_t at = 0;
    auto value = [&] {  // (in quotes, or up to a space)
        std::string v;
        if (at < s.size() && s[at] == '"') {
            for (++at; at < s.size() && s[at] != '"'; ++at) {
                if (s[at] == '\\' && at + 1 < s.size() && (s[at + 1] == '"' || s[at + 1] == '\\')) ++at;
                v += s[at];
            }
            at += at < s.size();
        } else {
            while (at < s.size() && s[at] != ' ') v += s[at++];
        }
        return v;
    };
    static constexpr std::pair<std::string_view, LogTerm::Op> kOps[] = {{"!~", LogTerm::kNoMatch}, {"!=", LogTerm::kNe}, {">=", LogTerm::kGe}, {"<=", LogTerm::kLe}, {"==", LogTerm::kEq},
                                                                       {"=", LogTerm::kEq},      {">", LogTerm::kGt},  {"<", LogTerm::kLt},   {"~", LogTerm::kMatch}};
    while (at < s.size()) {
        if (s[at] == ' ') {
            ++at;
            continue;
        }
        LogTerm t;
        size_t k = at;
        while (k < s.size() && (std::isalnum(static_cast<unsigned char>(s[k])) || std::string_view("_.@$-/").find(s[k]) != std::string_view::npos || static_cast<unsigned char>(s[k]) >= 0x80)) ++k;
        const auto* op = k > at ? std::ranges::find_if(kOps, [&](const auto& o) { return s.substr(k).starts_with(o.first); }) : std::end(kOps);
        if (op != std::end(kOps)) {
            t.op = op->second, t.key = std::string(s.substr(at, k - at));
            at = k + op->first.size();
            t.value = value();
            if (t.op == LogTerm::kMatch || t.op == LogTerm::kNoMatch) {
                auto rx = std::make_shared<Regex>(t.value);
                if (!rx->ok()) return *why = "not a regular expression: " + t.value, false;
                t.rx = std::move(rx);
            } else {
                t.is_number = number_read(t.value, &t.number);
                t.level = log_level_word(t.value);
                t.value = lower(t.value);
            }
        } else {
            if (s[at] == '!' && at + 1 < s.size() && s[at + 1] != ' ') t.op = LogTerm::kNoText, ++at;
            t.value = lower(value());
            if (t.value.empty()) continue;
        }
        f->terms.push_back(std::move(t));
    }
    return true;
}

namespace {

bool has_text(const LogEntry& e, const std::string& want) {
    auto in = [&](const std::string& s) {
        return !std::ranges::search(s, want, [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == static_cast<unsigned char>(b); }).empty();
    };
    return in(e.message) || std::ranges::any_of(e.fields, [&](const LogField& f) { return in(f.value); });
}

bool compared(LogTerm::Op op, int c) {
    switch (op) {
        case LogTerm::kEq: return c == 0;
        case LogTerm::kNe: return c != 0;
        case LogTerm::kLt: return c < 0;
        case LogTerm::kLe: return c <= 0;
        case LogTerm::kGt: return c > 0;
        case LogTerm::kGe: return c >= 0;
        default: return false;
    }
}

bool holds(const LogTerm& t, const LogEntry& e) {
    if (t.op == LogTerm::kText) return has_text(e, t.value);
    if (t.op == LogTerm::kNoText) return !has_text(e, t.value);
    // (level by how serious it is, whatever the logger's word or number for it)
    if (t.key == "level" && t.level >= 0 && !t.rx) return compared(t.op, t.level - static_cast<int>(e.level));
    const LogField* f = log_field(e, t.key);
    const std::string* v = f ? &f->value : t.key == "message" || t.key == "msg" ? &e.message : nullptr;
    if (!v) return t.op == LogTerm::kNe || t.op == LogTerm::kNoMatch;  // (what an entry has not is not that)
    if (t.rx) return t.rx->search(*v) == (t.op == LogTerm::kMatch);
    double n = 0;
    if (t.is_number && number_read(*v, &n)) return compared(t.op, n < t.number ? -1 : n > t.number ? 1 : 0);
    return compared(t.op, lower(*v).compare(t.value));
}

}  // namespace

bool log_filter_takes(const LogFilter& f, const LogEntry& e) {
    return std::ranges::all_of(f.terms, [&](const LogTerm& t) { return holds(t, e); });
}

// ---------------------------------------------------------------- the table

LogColumns log_columns(const std::deque<LogEntry>& entries) {
    constexpr size_t kMost = 4, kWide = 32;
    struct Seen {
        const LogField* first;
        size_t times = 0, bytes = 0;
        bool same = true;
    };
    std::unordered_map<std::string_view, size_t> by_name;
    std::vector<Seen> seen;  // (in the order they were first seen)
    size_t rows = 0;
    for (const LogEntry& e : entries) {
        rows += e.json;
        for (const LogField& f : e.fields) {
            if (f.taken) continue;
            const auto [it, fresh] = by_name.try_emplace(f.key, seen.size());
            if (fresh) seen.push_back({&f});
            Seen& s = seen[it->second];
            ++s.times, s.bytes += f.value.size(), s.same = s.same && f.value == s.first->value;
        }
    }
    LogColumns c;
    std::vector<size_t> fit;
    for (size_t i = 0; i < seen.size(); ++i) {
        const Seen& s = seen[i];
        if (rows > 2 && s.same && s.times == rows) c.same.push_back(*s.first);
        else if (s.times * 10 >= rows && s.bytes <= s.times * kWide) fit.push_back(i);
    }
    if (fit.size() > kMost) {
        std::ranges::stable_sort(fit, std::greater<>(), [&](size_t i) { return seen[i].times; });
        fit.resize(kMost);
        std::ranges::sort(fit);
    }
    for (const size_t i : fit) c.names.push_back(seen[i].first->key);
    return c;
}

LogTableText log_table(const std::vector<const LogEntry*>& shown, const LogColumns& columns, const LogEntry* zero) {
    constexpr size_t kCell = 24;
    struct Column {
        size_t wide = 0;
        bool right = true;
    };
    std::vector<Column> cols(columns.names.size());
    size_t lines = 1, times = 0, gaps = 0;
    for (size_t c = 0; c < cols.size(); ++c) cols[c].wide = std::min(kCell, cells(columns.names[c]));
    // (each entry's fields in the columns, found once)
    std::vector<const LogField*> at(shown.size() * cols.size());
    std::vector<std::string> since(shown.size());
    const LogEntry* before = nullptr;
    for (size_t i = 0; i < shown.size(); ++i) {
        const LogEntry& e = *shown[i];
        lines = std::max(lines, std::to_string(e.line).size());
        times = std::max(times, cells(e.time));
        if (zero ? zero != &e : before != nullptr) since[i] = log_gap(zero ? *zero : *before, e);
        else if (zero) since[i] = "0";
        gaps = std::max(gaps, cells(since[i]));
        if (e.clock != kLogNoClock) before = &e;  // (a line with no time is passed over)
        for (size_t c = 0; c < cols.size(); ++c)
            if (const LogField* f = log_field(e, columns.names[c])) {
                at[i * cols.size() + c] = f;
                cols[c].wide = std::min(kCell, std::max(cols[c].wide, cells(one_line(f->value))));
                cols[c].right = cols[c].right && f->number;
            }
    }
    if (times) times = std::max<size_t>(times, 4);
    if (gaps) gaps = std::max<size_t>(gaps, 5);
    // (all of one day: the date once, over the column, and the times alone)
    std::string_view day;
    bool one_day = true;
    for (const LogEntry* e : shown) {
        if (e->time.empty()) continue;
        const std::string_view date = std::string_view(e->time).substr(0, 10);
        one_day = one_day && e->clock == kLogEpoch && e->time.size() > 11 && (day.empty() || date == day);
        day = date;
    }
    one_day = one_day && !day.empty();
    auto time = [&](const LogEntry& e) { return one_day && !e.time.empty() ? e.time.substr(11) : e.time; };
    if (one_day) {
        times = 10;
        for (const LogEntry* e : shown) times = std::max(times, cells(time(*e)));
    }
    LogTableText t;
    auto run = [&](std::string_view s, u8 style) {
        if (s.empty()) return;
        if (t.style.empty() || t.style.back() != style) t.off.push_back(static_cast<u32>(t.text.size())), t.style.push_back(style);
        t.text += s;
    };
    run(std::string(lines + 2, ' ') + (times ? fit(one_day ? std::string(day) : "time", times, false) + "  " : "") + (gaps ? fit("since", gaps, true) + "  " : "") + "level    ", 4);
    for (size_t c = 0; c < cols.size(); ++c) run(fit(columns.names[c], cols[c].wide, cols[c].right) + "  ", 4);
    run("message\n", 4);
    for (size_t i = 0; i < shown.size(); ++i) {
        const LogEntry& e = *shown[i];
        const u8 ink = e.level <= kLogError ? 5 : e.level == kLogWarning ? 3 : e.level == kLogDebug ? 4 : 0;
        run(fit(std::to_string(e.line), lines, true) + "  ", 4);
        if (times) run(fit(time(e), times, false) + "  ", 4);
        if (gaps) run(fit(since[i], gaps, true) + "  ", 0);
        run(fit(log_level_name(e.level), 7, false) + "  ", ink ? ink : 4);
        for (size_t c = 0; c < cols.size(); ++c) {
            const LogField* f = at[i * cols.size() + c];
            run(fit(f ? one_line(f->value) : std::string(), cols[c].wide, cols[c].right) + "  ", ink == 4 ? 4 : 0);
        }
        run(one_line(e.message), ink);
        for (const LogField& f : e.fields) {
            if (f.taken || std::ranges::contains(columns.same, f.key, &LogField::key)) continue;
            bool column = false;
            for (size_t c = 0; c < cols.size() && !column; ++c) column = at[i * cols.size() + c] == &f;
            if (!column) run("  " + f.key + "=" + one_line(std::string_view(f.value).substr(0, 200)), 4);
        }
        run("\n", ink);
    }
    return t;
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
        s += block ? f.key : cells(f.key) > wide ? f.key + "  " : fit(f.key, wide, false) + "  ";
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

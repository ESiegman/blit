#include "logread.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <utility>

namespace blit {

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

}  // namespace

int log_line_level(std::string_view l) {
    auto word_at = [&](size_t at, size_t n) {
        auto edge = [](char c) { return !std::isalnum(static_cast<unsigned char>(c)); };  // ('_' too: UVM_ERROR)
        return (at == 0 || edge(l[at - 1]) || l[at - 1] == '_') && (at + n >= l.size() || edge(l[at + n]));
    };
    static constexpr std::pair<std::string_view, u8> kWords[] = {
        {"FATAL", kLogFault}, {"CRITICAL", kLogFault}, {"CRIT", kLogFault}, {"EMERG", kLogFault}, {"PANIC", kLogFault}, {"ERROR", kLogError}, {"ERR", kLogError},
        {"WARNING", kLogWarning}, {"WARN", kLogWarning}, {"NOTICE", kLogNotice}, {"INFO", kLogInfo}, {"DEBUG", kLogDebug}, {"TRACE", kLogDebug}, {"VERBOSE", kLogDebug},
        {"Fatal", kLogFault}, {"Error", kLogError}, {"Warning", kLogWarning}, {"fatal:", kLogFault}, {"error:", kLogError}, {"warning:", kLogWarning},
        {"[E]", kLogError}, {"[W]", kLogWarning}, {"[I]", kLogInfo}, {"[D]", kLogDebug}};
    size_t best = std::string_view::npos;
    int level = -1;
    const std::string_view head = l.substr(0, 200);  // (the level is near the start)
    for (const auto& [w, lv] : kWords)
        for (size_t at = head.find(w); at != std::string_view::npos; at = head.find(w, at + 1))
            if ((w.front() == '[' || w.back() == ':' || word_at(at, w.size())) && at < best) {
                best = at, level = lv;
                break;
            }
    return level;
}

std::string log_line_time(std::string_view* l) {
    std::string_view s = *l;
    const bool bracket = s.starts_with('[');
    if (bracket) s.remove_prefix(1);
    size_t at = 0;
    auto digits = [&](size_t n) {
        for (size_t k = 0; k < n; ++k)
            if (at + k >= s.size() || !std::isdigit(static_cast<unsigned char>(s[at + k]))) return false;
        at += n;
        return true;
    };
    auto sep = [&](char c) { return at < s.size() && s[at] == c ? (++at, true) : false; };
    const size_t start = at;
    if (digits(4) && sep('-') && digits(2) && sep('-') && digits(2) && (sep('T') || sep(' '))) {
    } else {
        at = start;
    }
    if (!(digits(2) && sep(':') && digits(2) && sep(':') && digits(2))) return {};
    if (at < s.size() && (s[at] == '.' || s[at] == ',')) {
        ++at;
        while (at < s.size() && std::isdigit(static_cast<unsigned char>(s[at]))) ++at;
    }
    if (sep('Z')) {
    } else if (at < s.size() && (s[at] == '+' || s[at] == '-') && at + 3 <= s.size() && std::isdigit(static_cast<unsigned char>(s[at + 1]))) {
        ++at;
        while (at < s.size() && (std::isdigit(static_cast<unsigned char>(s[at])) || s[at] == ':')) ++at;
    }
    std::string time(s.substr(0, at));
    if (bracket) {
        if (!sep(']')) return {};
    }
    while (at < s.size() && (s[at] == ' ' || s[at] == '\t')) ++at;
    *l = s.substr(at);
    return time;
}

bool log_entry_read(const json::Value& v, LogEntry* e) {
    if (!v.is_object()) return false;
    if (v["eventMessage"].exists() || v["messageType"].exists()) {  // (macOS's log stream --style ndjson)
        const std::string_view ts = v["timestamp"].str();  // "2026-12-03 12:34:56.789012-0800"
        e->time = ts.size() >= 23 ? std::string(ts.substr(11, 12)) : std::string(ts);
        const std::string type = lower(v["messageType"].str());
        e->level = type == "fault" ? kLogFault : type == "error" ? kLogError : type == "debug" ? kLogDebug : type == "info" ? kLogInfo : kLogNotice;
        std::string_view img = v["processImagePath"].str();
        if (const size_t s = img.rfind('/'); s != std::string_view::npos) img.remove_prefix(s + 1);
        e->process = std::string(img);
        e->pid = v["processID"].integer();
        const std::string_view sub = v["subsystem"].str(), cat = v["category"].str();
        e->where = sub.empty() ? std::string() : std::string(sub) + (cat.empty() ? "" : ":" + std::string(cat));
        e->message = std::string(v["eventMessage"].str());
        return true;
    }
    if (v["MESSAGE"].exists() || v["__REALTIME_TIMESTAMP"].exists()) {  // (journalctl -o json)
        const i64 us = std::atoll(std::string(v["__REALTIME_TIMESTAMP"].str()).c_str());
        if (us > 0) {
            const std::time_t s = static_cast<std::time_t>(us / 1000000);
            std::tm tm{};
            localtime_r(&s, &tm);
            char b[32];
            std::snprintf(b, sizeof b, "%02d:%02d:%02d.%03d", tm.tm_hour, tm.tm_min, tm.tm_sec, static_cast<int>((us / 1000) % 1000));
            e->time = b;
        }
        const int p = std::atoi(std::string(v["PRIORITY"].str()).c_str());
        e->level = !v["PRIORITY"].exists() ? kLogInfo : p <= 2 ? kLogFault : p == 3 ? kLogError : p == 4 ? kLogWarning : p == 5 ? kLogNotice : p == 6 ? kLogInfo : kLogDebug;
        std::string_view id = v["SYSLOG_IDENTIFIER"].str();
        if (id.empty()) id = v["_COMM"].str();
        e->process = std::string(id);
        e->pid = std::atoll(std::string(v["_PID"].str()).c_str());
        e->where = std::string(v["_SYSTEMD_UNIT"].str());
        const json::Value m = v["MESSAGE"];
        if (m.is_array()) {  // (a message that is not UTF-8: its bytes)
            for (const json::Value b : m) e->message += static_cast<char>(b.integer());
        } else {
            e->message = std::string(m.str());
        }
        return true;
    }
    return false;
}

}  // namespace blit

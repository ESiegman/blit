// The system log, followed (docs/research/blit/native-general.md 1, row 21's
// neighbour; TODO.md milestone 24): "Show the system log" opens a tab of the
// log of the machine the file in front is on (this one, or another through
// blit's agent) as it is written: `log stream --style ndjson` on macOS,
// `journalctl -f -o json` on Linux, each entry a line in columns (time,
// level, process and its id, message), coloured by its level. Keys in it:
//
//   v        which levels are shown: all, info and above, warnings and
//            errors, errors only (the lines kept are shown again)
//   f        only entries with this text (in the process's name or the
//            message, any case); F, all again
//   Space    stop following (the lines keep coming, and are kept), and go on
//   Enter    the entry under the cursor, whole, in a tab to read
//
// The last 20,000 entries are kept. While the tab is not on show nothing is
// drawn: what comes is kept, and drawn when it is (the rule for live views).
#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <memory>
#include <mutex>

#include "applog.hpp"
#include "doc.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "instance.hpp"
#include "json.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr size_t kKept = 20000;

// Levels, from the most to the least serious; what each machine calls them.
enum Level : u8 { kFault, kError, kWarning, kNotice, kInfo, kDebug };
const char* level_name(u8 l) {
    static const char* const n[] = {"fault", "error", "warning", "notice", "info", "debug"};
    return n[std::min<u8>(l, kDebug)];
}
// v cycles through these: the least serious level shown.
constexpr u8 kShown[] = {kDebug, kInfo, kWarning, kError};
const char* shown_name(u8 l) { return l == kDebug ? "all" : l == kInfo ? "info and above" : l == kWarning ? "warnings and errors" : "errors"; }

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

}  // namespace

struct LogEntry {
    std::string time;  // "12:34:56.789"
    u8 level = kInfo;
    std::string process;
    i64 pid = 0;
    std::string where;  // (macOS: subsystem and category; Linux: the unit)
    std::string message;
    u64 line = 0;       // (a log file's: the line it is, from 1)
};

namespace {

// A word of a log file's line that says its level: ERROR, WARN, [W],
// UVM_ERROR, error: (a compiler's, a simulator's). Not found: none (-1).
int log_line_level(std::string_view l) {
    auto word_at = [&](size_t at, size_t n) {
        auto edge = [](char c) { return !std::isalnum(static_cast<unsigned char>(c)); };  // ('_' too: UVM_ERROR)
        return (at == 0 || edge(l[at - 1]) || l[at - 1] == '_') && (at + n >= l.size() || edge(l[at + n]));
    };
    static constexpr std::pair<std::string_view, u8> kWords[] = {
        {"FATAL", kFault}, {"CRITICAL", kFault}, {"CRIT", kFault}, {"EMERG", kFault}, {"PANIC", kFault}, {"ERROR", kError}, {"ERR", kError},
        {"WARNING", kWarning}, {"WARN", kWarning}, {"NOTICE", kNotice}, {"INFO", kInfo}, {"DEBUG", kDebug}, {"TRACE", kDebug}, {"VERBOSE", kDebug},
        {"Fatal", kFault}, {"Error", kError}, {"Warning", kWarning}, {"fatal:", kFault}, {"error:", kError}, {"warning:", kWarning},
        {"[E]", kError}, {"[W]", kWarning}, {"[I]", kInfo}, {"[D]", kDebug}};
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

// A time at the start of a log file's line, taken off it: "12:34:56.789",
// "2026-12-03T12:34:56Z", "[2026-12-03 12:34:56,123]". Empty: none.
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

}  // namespace

// One entry of either machine's JSON, read (false: not one).
bool log_entry_read(const json::Value& v, LogEntry* e) {
    if (!v.is_object()) return false;
    if (v["eventMessage"].exists() || v["messageType"].exists()) {  // (macOS's log stream --style ndjson)
        const std::string_view ts = v["timestamp"].str();  // "2026-12-03 12:34:56.789012-0800"
        e->time = ts.size() >= 23 ? std::string(ts.substr(11, 12)) : std::string(ts);
        const std::string type = lower(v["messageType"].str());
        e->level = type == "fault" ? kFault : type == "error" ? kError : type == "debug" ? kDebug : type == "info" ? kInfo : kNotice;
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
        e->level = !v["PRIORITY"].exists() ? kInfo : p <= 2 ? kFault : p == 3 ? kError : p == 4 ? kWarning : p == 5 ? kNotice : p == 6 ? kInfo : kDebug;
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

struct LogTab {
    std::string host;  // "" this machine
    std::string title;
    std::deque<LogEntry> kept;
    u64 seen = 0;      // entries that ever came
    u8 least = kDebug;  // the least serious level shown
    std::string filter;
    bool paused = false;
    bool ended = false;
    std::string why;  // (why it ended)
    std::vector<size_t> shown;  // (each line's entry, as last drawn: its index in kept, from the first line after the heading)
    u64 drawn_seen = ~0ull;  // (what was drawn)
    std::shared_ptr<Engine> engine;
    std::string source;  // a log file's tab: the file (ssh://host/... for another machine's), followed
};

struct LogFeature::LogUi {
    std::mutex mu;
    struct Came {
        u64 doc = 0;
        std::vector<LogEntry> entries;
        bool ended = false;
        std::string why;
    };
    std::vector<Came> came;
    bool posted = false;
    std::unordered_map<std::string, u64> tabs;  // (each machine's tab; "file:PATH", a log file's)
    // What came for a tab, put with what came before it and is not yet
    // taken (a log file's lines come one by one). Under mu.
    void put(u64 doc, std::vector<LogEntry> entries, bool ended, std::string why) {
        if (!came.empty() && came.back().doc == doc && !came.back().ended) {
            Came& last = came.back();
            for (LogEntry& e : entries) last.entries.push_back(std::move(e));
            last.ended = ended, last.why = std::move(why);
            return;
        }
        came.push_back({doc, std::move(entries), ended, std::move(why)});
    }
};

// "Read the file as a log": the file in front (here, or on another machine),
// a line an entry, in a tab of its own as the system log's: its level read
// from the line (ERROR, WARN, UVM_ERROR, error:), shown in its colour; a
// time it starts with in its own column, dimmed; its line number kept. It is
// followed as it grows (tail -F). v, f and F as in the system log's tab;
// Enter goes to the line in the file.
void LogFeature::file_open() {
    if (!docs_.front_doc() || docs_.front_doc()->ed.path.empty() || !docs_.front_doc()->title.empty()) return status_.notify("No file to read as a log: a file's tab in front", 1);
    const std::string path = is_remote(docs_.front_doc()->ed.path) ? docs_.front_doc()->ed.path : full_path(docs_.front_doc()->ed.path);
    std::string host, there = path;
    if (is_remote(path)) split_remote(path, &host, &there);
    if (!ui_) ui_ = std::make_shared<LogUi>();
    std::shared_ptr<LogUi> ui = ui_;
    u64& id = ui->tabs["file:" + path];
    const bool had = id && docs_.find_doc(id);
    const std::string title = "Log: " + path.substr(path.rfind('/') + 1);
    Doc* d = panels_.view_open(&id, title.c_str());
    if (had && d->log && !d->log->ended) return;
    auto t = std::make_shared<LogTab>();
    t->host = host, t->title = title, t->source = path;
    d->log = t;
    const u64 doc = d->id;
    EngineSpec es;
    es.host = host;
    // (Its last 20,000 lines, numbered from where they start, then what is
    // added to it; a file that is written again from its start, read again.)
    es.argv = {"/bin/sh", "-c",
               "f=\"$1\"; [ -r \"$f\" ] || { echo \"blit-no-log cannot read $f\" >&2; exit 1; }; n=$(wc -l < \"$f\"); s=1; [ \"$n\" -gt " + std::to_string(kKept) +
                   " ] && s=$((n - " + std::to_string(kKept - 1) + ")); echo \"blit-log-from $s\"; exec tail -n +\"$s\" -F \"$f\" 2>/dev/null",
               "sh", there};
    auto take = [ui, doc](std::vector<LogEntry> entries, bool ended, std::string why) {
        std::lock_guard lock(ui->mu);
        ui->put(doc, std::move(entries), ended, std::move(why));
        if (!ui->posted || ended) {
            ui->posted = true;
            post_wake(Wake::kWorkbench);
        }
    };
    struct Read {
        std::mutex mu;
        u64 next = 0;  // (the next line's number; 0 until said)
        int level = kInfo;
        std::string err;
    };
    auto r = std::make_shared<Read>();
    t->engine = Engine::run(
        std::move(es),
        [take, r](std::string_view line, Engine::Stream s) {
            std::lock_guard lock(r->mu);
            if (s == Engine::kErr) {
                if (r->err.size() < 2000) r->err.append(line).push_back('\n');
                return;
            }
            if (r->next == 0 && line.starts_with("blit-log-from ")) {
                r->next = std::max<u64>(1, std::strtoull(std::string(line.substr(14)).c_str(), nullptr, 10));
                return;
            }
            LogEntry e;
            e.line = r->next ? r->next++ : 0;
            std::string_view rest = line;
            e.time = log_line_time(&rest);
            // (A line with no level of its own that is led by spaces, a stack's or a
            // message's next: the one before's; else info.)
            const int lv = log_line_level(line);
            r->level = lv >= 0 ? lv : !line.empty() && (line[0] == ' ' || line[0] == '\t') ? r->level : kInfo;
            e.level = static_cast<u8>(r->level);
            e.message = std::string(rest);
            take({std::move(e)}, false, {});
        },
        [take, r](const EngineExit& x) {
            std::string e;
            {
                std::lock_guard lock(r->mu);
                e = r->err.substr(0, r->err.find('\n'));
            }
            std::string why;
            if (x.cancelled) {
            } else if (!x.started) {
                why = x.error;
            } else if (e.starts_with("blit-no-log ")) {
                why = e.substr(12);
            } else {
                why = "it ended (" + std::to_string(x.code) + ")" + (e.empty() ? std::string() : ": " + e);
            }
            take({}, true, why);
        });
    fill(*d);
}

// "Show the system log": of the machine the file in front is on.
void LogFeature::open() {
    std::string host;
    if (docs_.front_doc() && is_remote(docs_.front_doc()->ed.path)) {
        std::string there;
        split_remote(docs_.front_doc()->ed.path, &host, &there);
    }
    if (!ui_) ui_ = std::make_shared<LogUi>();
    std::shared_ptr<LogUi> ui = ui_;
    u64& id = ui->tabs[host];
    const bool had = id && docs_.find_doc(id);
    Doc* d = panels_.view_open(&id, ("System log: " + machine_name(host)).c_str());
    if (had && d->log && !d->log->ended) return;  // (already followed: brought to the front)
    auto t = std::make_shared<LogTab>();
    t->host = host, t->title = "System log: " + machine_name(host);
    d->log = t;
    const u64 doc = d->id;
    // (which program: journalctl where there is one, else macOS's log; asked by a shell there)
    EngineSpec es;
    es.host = host;
    es.json = true;
    es.argv = {"/bin/sh", "-c",
               "if command -v journalctl >/dev/null 2>&1; then exec journalctl -f -o json -n 200; "
               "elif command -v log >/dev/null 2>&1 && [ \"$(uname)\" = Darwin ]; then exec log stream --style ndjson --level info; "
               "else echo 'blit-no-log neither journalctl nor log is there' >&2; exit 127; fi"};
    auto take = [ui, doc](std::vector<LogEntry> entries, bool ended, std::string why) {
        std::lock_guard lock(ui->mu);
        ui->put(doc, std::move(entries), ended, std::move(why));
        if (!ui->posted || ended) {
            ui->posted = true;
            post_wake(Wake::kWorkbench);
        }
    };
    auto err = std::make_shared<std::string>();
    auto mu = std::make_shared<std::mutex>();
    t->engine = Engine::run(
        std::move(es),
        [err, mu](std::string_view line, Engine::Stream s) {
            std::lock_guard lock(*mu);
            if (s == Engine::kErr && err->size() < 2000) err->append(line).push_back('\n');
        },
        [take, err, mu, host](const EngineExit& x) {
            std::string e;
            {
                std::lock_guard lock(*mu);
                e = err->substr(0, err->find('\n'));
            }
            std::string why;
            if (x.cancelled) {
            } else if (!x.started) {
                why = x.error;
            } else if (e.starts_with("blit-no-log")) {
                why = "neither journalctl nor log is on " + machine_name(host);
            } else {
                why = "it ended (" + std::to_string(x.code) + ")" + (e.empty() ? std::string() : ": " + e);
            }
            take({}, true, why);
        },
        [take](const json::Value& v, Engine::Stream) {
            LogEntry entry;
            if (log_entry_read(v, &entry)) take({std::move(entry)}, false, {});
        });
    fill(*d);
}

void LogFeature::done() {
    if (!ui_) return;
    LogUi& ui = *ui_;
    std::vector<LogUi::Came> came;
    {
        std::lock_guard lock(ui.mu);
        came.swap(ui.came);
        ui.posted = false;
    }
    std::vector<u64> touched;
    for (LogUi::Came& c : came) {
        Doc* d = docs_.find_doc(c.doc);
        if (!d || !d->log) continue;
        LogTab& t = *d->log;
        for (LogEntry& e : c.entries) {
            t.kept.push_back(std::move(e));
            ++t.seen;
            if (t.kept.size() > kKept) t.kept.pop_front();
        }
        if (c.ended) t.ended = true, t.why = c.why;
        if (!std::ranges::contains(touched, c.doc)) touched.push_back(c.doc);
    }
    // (drawn again only where it is on show)
    for (const u64 id : touched)
        if (panels_.on_show(id))
            if (Doc* d = docs_.find_doc(id); d && d->log) fill(*d);
}

// The tab's lines made again from what is kept and shown.
void LogFeature::fill(Doc& d) {
    LogTab& t = *d.log;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::string head = t.title + "  \xC2\xB7 " + shown_name(t.least) + (t.filter.empty() ? "" : "  \xC2\xB7 with \"" + t.filter + "\"") + "  \xC2\xB7 " +
                       std::to_string(t.kept.size()) + (t.kept.size() == 1 ? " entry" : " entries") + (t.paused ? "  \xC2\xB7 paused (Space)" : "") +
                       (t.ended ? "  \xC2\xB7 ended" + (t.why.empty() ? std::string() : ": " + t.why) : std::string());
    off.push_back(0);
    style.push_back(t.ended && !t.why.empty() ? 3 : 4);
    text += head + "\n";
    t.shown.clear();
    const std::string f = lower(t.filter);
    size_t pw = 8;
    for (const LogEntry& e : t.kept) pw = std::max(pw, std::min<size_t>(28, e.process.size() + (e.pid ? std::to_string(e.pid).size() + 2 : 0)));
    // (A log file's: its line numbers, the times its lines start with, the
    // levels they say, the line's text; columns only for those it has.)
    const bool file = !t.source.empty();
    size_t nw = 0, tw = 0;
    bool levels = false;
    if (file)
        for (const LogEntry& e : t.kept) nw = std::max(nw, std::to_string(e.line).size()), tw = std::max(tw, e.time.size()), levels = levels || e.level != kInfo;
    for (size_t i = 0; i < t.kept.size(); ++i) {
        const LogEntry& e = t.kept[i];
        if (e.level > t.least) continue;
        if (!f.empty() && lower(e.process).find(f) == std::string::npos && lower(e.message).find(f) == std::string::npos) continue;
        if (file) {
            std::string n = std::to_string(e.line);
            n.insert(0, nw - n.size(), ' ');
            off.push_back(static_cast<u32>(text.size()));
            style.push_back(4);
            text += n + "  ";
            if (tw) {
                std::string time = e.time;
                time.resize(tw, ' ');
                text += time + "  ";
            }
            if (levels) {
                std::string lvl = e.level == kInfo ? std::string() : level_name(e.level);
                lvl.resize(8, ' ');
                off.push_back(static_cast<u32>(text.size()));
                style.push_back(e.level <= kWarning ? 3 : 4);
                text += lvl;
            }
            std::string msg = e.message;
            if (msg.size() > 2000) msg.resize(2000);
            off.push_back(static_cast<u32>(text.size()));
            style.push_back(e.level <= kWarning ? 3 : e.level == kDebug ? 4 : 0);
            text += msg + "\n";
            t.shown.push_back(i);
            continue;
        }
        std::string proc = e.process + (e.pid ? "[" + std::to_string(e.pid) + "]" : std::string());
        if (proc.size() < pw) proc.resize(pw, ' ');
        std::string lvl = level_name(e.level);
        lvl.resize(8, ' ');
        std::string msg = e.message.substr(0, e.message.find('\n'));
        if (msg.size() > 400) msg.resize(400);
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(4);
        text += e.time + "  ";
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(e.level <= kError ? 3 : e.level == kWarning ? 3 : e.level >= kInfo ? 4 : 0);
        text += lvl;
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(4);
        text += proc + "  ";
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(e.level <= kError ? 3 : e.level == kDebug ? 4 : 0);
        text += msg + "\n";
        t.shown.push_back(i);
    }
    // (following: the cursor on the last line; paused, where it was)
    const i64 to = t.paused ? -1 : static_cast<i64>(t.shown.size());
    t.drawn_seen = t.seen;
    panels_.view_fill(d.id, std::move(text), std::move(off), std::move(style), to, 0);
}

bool LogFeature::key(const SDL_KeyboardEvent& k) {
    Doc* d = docs_.front_doc();
    if (!d || !d->log || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    LogTab& t = *d->log;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    auto took = [&] {
        panels_.key_taken();
        status_.redraw();
        return true;
    };
    if (!shift && k.key == SDLK_V) {
        const auto it = std::ranges::find(kShown, t.least);
        t.least = it == std::end(kShown) || it + 1 == std::end(kShown) ? kShown[0] : *(it + 1);
        fill(*d);
        return took();
    }
    if (k.key == SDLK_SPACE && !shift) {
        t.paused = !t.paused;
        fill(*d);
        return took();
    }
    if (k.key == SDLK_F) {
        if (shift) {
            t.filter.clear();
            fill(*d);
            return took();
        }
        const u64 id = d->id;
        status_.ask("Only entries with (a process's name, or text in the message)", t.filter, [this, id](const std::string& s) {
            Doc* dd = docs_.find_doc(id);
            if (!dd || !dd->log) return;
            dd->log->filter = s;
            fill(*dd);
        });
        return took();
    }
    if ((k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !shift) {
        const u64 line = d->ed.buf.line_of(d->ed.cursor());
        if (line >= 1 && line - 1 < t.shown.size() && t.shown[line - 1] < t.kept.size() && !t.source.empty()) {  // (a log file's: the line, in the file)
            if (const u64 at = t.kept[t.shown[line - 1]].line) docs_.open_place(t.source, at, 0);
        } else if (line >= 1 && line - 1 < t.shown.size() && t.shown[line - 1] < t.kept.size()) {
            const LogEntry& e = t.kept[t.shown[line - 1]];
            Doc* r = docs_.new_doc();
            r->title = e.process + " " + e.time;
            r->read_only = true;
            const std::string body = e.time + "  " + level_name(e.level) + "  " + e.process + (e.pid ? "[" + std::to_string(e.pid) + "]" : std::string()) +
                                     (e.where.empty() ? "" : "  " + e.where) + "\n\n" + e.message + "\n";
            r->ed.open_bytes({}, body);
            r->ed.mark_saved();
            docs_.show_doc(r->id);
        }
        return took();
    }
    return false;
}

// (The tests: the tab in front's entries counted, and its lines.)
std::string LogFeature::dump() {
    Doc* d = docs_.front_doc();
    if (!d || !d->log) return "no system log tab";
    const LogTab& t = *d->log;
    std::string out = std::to_string(t.kept.size()) + " kept";
    for (const size_t i : t.shown) {
        const LogEntry& e = t.kept[i];
        if (!t.source.empty()) {  // (a log file's: line, level, time, text)
            out += " | " + std::to_string(e.line) + " " + level_name(e.level) + (e.time.empty() ? "" : " " + e.time) + " " + e.message;
            continue;
        }
        out += " | " + std::string(level_name(e.level)) + " " + e.process + (e.pid ? "[" + std::to_string(e.pid) + "]" : std::string()) + " " + e.message;
    }
    if (t.ended) out += " | ended" + (t.why.empty() ? std::string() : ": " + t.why);
    return out;
}

// (The tests: until the tab in front has kept `n` entries, or ended; 10 s at most.)
void LogFeature::wait(u64 n) {
    tasks_.settle_until([&] {
        Doc* d = docs_.front_doc();
        return !d || !d->log || d->log->kept.size() >= n || d->log->ended;
    }, 10'000);
}

}  // namespace blit

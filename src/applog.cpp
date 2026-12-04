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
#include <ctime>
#include <deque>
#include <mutex>

#include "app.hpp"
#include "engine.hpp"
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
};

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
};

struct App::LogUi {
    std::mutex mu;
    struct Came {
        u64 doc = 0;
        std::vector<LogEntry> entries;
        bool ended = false;
        std::string why;
    };
    std::vector<Came> came;
    bool posted = false;
    std::unordered_map<std::string, u64> tabs;  // (each machine's tab)
};

// "Show the system log": of the machine the file in front is on.
void App::log_open() {
    std::string host;
    if (pane_->doc && is_remote(pane_->doc->ed.path)) {
        std::string there;
        split_remote(pane_->doc->ed.path, &host, &there);
    }
    if (!log_ui_) log_ui_ = std::make_shared<LogUi>();
    std::shared_ptr<LogUi> ui = log_ui_;
    u64& id = ui->tabs[host];
    const bool had = id && find_doc(id);
    Doc* d = debug_tab(id, ("System log: " + machine_name(host)).c_str());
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
        ui->came.push_back({doc, std::move(entries), ended, std::move(why)});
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
    log_fill(*d);
}

void App::log_done() {
    if (!log_ui_) return;
    LogUi& ui = *log_ui_;
    std::vector<LogUi::Came> came;
    {
        std::lock_guard lock(ui.mu);
        came.swap(ui.came);
        ui.posted = false;
    }
    std::vector<u64> touched;
    for (LogUi::Came& c : came) {
        Doc* d = find_doc(c.doc);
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
        for (const std::unique_ptr<Pane>& p : panes_)
            if (p->doc && p->doc->id == id && p->doc->log) log_fill(*p->doc);
}

// The tab's lines made again from what is kept and shown.
void App::log_fill(Doc& d) {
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
    for (size_t i = 0; i < t.kept.size(); ++i) {
        const LogEntry& e = t.kept[i];
        if (e.level > t.least) continue;
        if (!f.empty() && lower(e.process).find(f) == std::string::npos && lower(e.message).find(f) == std::string::npos) continue;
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
    debug_tab_fill(d, std::move(text), std::move(off), std::move(style), to, 0);
}

bool App::log_key(const SDL_KeyboardEvent& k) {
    Doc* d = pane_->doc;
    if (!d || !d->log || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    LogTab& t = *d->log;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    auto took = [&] {
        term_drop_text_ = true;
        dirty_ = true;
        return true;
    };
    if (!shift && k.key == SDLK_V) {
        const auto it = std::ranges::find(kShown, t.least);
        t.least = it == std::end(kShown) || it + 1 == std::end(kShown) ? kShown[0] : *(it + 1);
        log_fill(*d);
        return took();
    }
    if (k.key == SDLK_SPACE && !shift) {
        t.paused = !t.paused;
        log_fill(*d);
        return took();
    }
    if (k.key == SDLK_F) {
        if (shift) {
            t.filter.clear();
            log_fill(*d);
            return took();
        }
        const u64 id = d->id;
        find_choose(kFindInput, "Only entries with (a process's name, or text in the message)", t.filter, [this, id](const std::string& s) {
            Doc* dd = find_doc(id);
            if (!dd || !dd->log) return;
            dd->log->filter = s;
            log_fill(*dd);
        });
        return took();
    }
    if ((k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !shift) {
        const u64 line = d->ed.buf.line_of(d->ed.cursor());
        if (line >= 1 && line - 1 < t.shown.size() && t.shown[line - 1] < t.kept.size()) {
            const LogEntry& e = t.kept[t.shown[line - 1]];
            Doc* r = add_doc(pane_->tab + 1);
            r->title = e.process + " " + e.time;
            r->read_only = true;
            const std::string body = e.time + "  " + level_name(e.level) + "  " + e.process + (e.pid ? "[" + std::to_string(e.pid) + "]" : std::string()) +
                                     (e.where.empty() ? "" : "  " + e.where) + "\n\n" + e.message + "\n";
            r->ed.open_bytes({}, body);
            r->ed.mark_saved();
            tab_show(pane_->tab + 1);
        }
        return took();
    }
    return false;
}

// (The tests: the tab in front's entries counted, and its lines.)
std::string App::log_dump() {
    Doc* d = pane_->doc;
    if (!d || !d->log) return "no system log tab";
    const LogTab& t = *d->log;
    std::string out = std::to_string(t.kept.size()) + " kept";
    for (const size_t i : t.shown) {
        const LogEntry& e = t.kept[i];
        out += " | " + std::string(level_name(e.level)) + " " + e.process + (e.pid ? "[" + std::to_string(e.pid) + "]" : std::string()) + " " + e.message;
    }
    if (t.ended) out += " | ended" + (t.why.empty() ? std::string() : ": " + t.why);
    return out;
}

// (The tests: until the tab in front has kept `n` entries, or ended; 10 s at most.)
void App::log_wait(u64 n) {
    settle_until([&] {
        Doc* d = pane_->doc;
        return !d || !d->log || d->log->kept.size() >= n || d->log->ended;
    }, 10'000);
}

}  // namespace blit

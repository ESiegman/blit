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
// A log file whose lines are JSON objects is a table (logrows.hpp) in the
// table tab, which goes on with it as it is written: the time, the time since
// the row before, the level and the message, then its fields, and all that
// any table has (tabletabs.hpp: sorted, grouped, plotted, saved), f's text a
// filter on the fields. In it v and Space as above, and:
//
//   t        the times counted from the row under the cursor; on it again,
//            from each row's before it
//   c        which fields are columns (none named: blit chooses again)
//   o        the entry whole, each field on a line
//
// A log a feature has whole (show(): a CI job's) is such a table too, with
// nothing to follow: Space does nothing, and Enter goes where the feature says.
//
// The last 20,000 entries are kept, of a structured log 2,000,000. While the tab is not on show nothing is
// drawn: what comes is kept, and drawn when it is (the rule for live views).
#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "applog.hpp"
#include "doc.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "instance.hpp"
#include "json.hpp"
#include "logread.hpp"
#include "logrows.hpp"
#include "logtable.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "rowtable.hpp"
#include "strutil.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr size_t kKept = 20000;
constexpr u64 kRowsKept = 2'000'000, kBytesKept = 1ull << 30;  // (a structured log's)
constexpr u64 kBytesSent = 64ull << 20;  // (and as much of one on another machine: its end, as it is opened)
constexpr u64 kFillNs = 100'000'000;  // (a tab's lines are not made again sooner than this for what comes)

// Levels, from the most to the least serious (logread.hpp's).
enum Level : u8 { kFault = kLogFault, kError = kLogError, kWarning = kLogWarning, kNotice = kLogNotice, kInfo = kLogInfo, kDebug = kLogDebug };
const char* level_name(u8 l) { return log_level_name(l); }
// v cycles through these: the least serious level shown.
constexpr u8 kShown[] = {kDebug, kInfo, kWarning, kError};
const char* shown_name(u8 l) { return l == kDebug ? "all" : l == kInfo ? "info and above" : l == kWarning ? "warnings and errors" : "errors"; }

// A log file followed by plain sh, here or on any machine: its last lines,
// said first where they start, then what is added to it. (Not by tail -F,
// which on a Mac goes to the end of a file that was cut short, past what is
// new in it, and nowhere says that the lines start over.) A file put in its
// place, or cut short and written again (logrotate's create and
// copytruncate): what was added to the one before is read to its end, then
// its second argument said (words of that run's own, which no log has), and
// it is read from its start. Ends with who started it. One with JSON lines
// among its last (sh's own look at it) is read from further back: as many
// rows as are kept, and no more bytes than its third argument.
std::string follow_script() {
    const std::string kept = std::to_string(kKept);
    return "f=$1; [ -r \"$f\" ] || { echo \"blit-no-log cannot read $f\" >&2; exit 1; }\n"
           "exec 3<\"$f\"\n"
           "n=$(($(wc -l <\"$f\"))); s=1; most=" + kept + "; json=$(tail -n 200 \"$f\" | grep -c '^[[:space:]]*{')\n"
           "[ \"$json\" -gt 0 ] && most=" + std::to_string(kRowsKept) + "\n"
           "[ \"$n\" -gt $most ] && s=$((n - most + 1))\n"
           "size=$(wc -c <\"$f\")\n"
           "if [ \"$json\" -gt 0 ] && [ \"$size\" -gt \"$3\" ]; then\n"
           "  from=$(($(head -c $((size - $3)) \"$f\" | wc -l) + 2)); [ $from -gt \"$n\" ] && from=$n\n"
           "  [ $from -gt $s ] && s=$from\n"
           "fi\n"
           "echo \"blit-log-from $s\"\n"
           "id=$(ls -diL \"$f\" 2>/dev/null); was=$(wc -c <\"$f\")\n"
           "cat <&3 | tail -n +\"$s\"\n"  // (cat, for it surely reads on where the last ended: some tails open the file again)
           "while kill -0 $PPID 2>/dev/null; do\n"
           "  sleep 0.5 2>/dev/null || sleep 1\n"
           "  if now=$(ls -diL \"$f\" 2>/dev/null) && [ -r \"$f\" ]; then\n"
           "    size=$(wc -c <\"$f\")\n"
           "    if [ \"$now\" != \"$id\" ] || [ \"$size\" -lt \"$was\" ] 2>/dev/null; then\n"
           "      cat <&3; exec 3<\"$f\"; id=$now\n"
           "      echo \"$2\"\n"
           "    fi\n"
           "    was=$size\n"
           "  fi\n"
           "  cat <&3 || exit\n"
           "done\n";
}

}  // namespace

// A log file's rows, put in on its engine's thread.
struct LogFollow {
    std::mutex mu;
    LogRows rows{kKept, kBytesKept};
    bool json = false;  // (a line that is a JSON object has come: a table from then on)
    bool told = false;  // (the tab has been told of rows it has not yet taken)
};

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
    std::vector<u64> shown;  // (each line's entry, as last drawn, from the first line after the heading: the how-manieth that came, for the first kept go while it stays drawn)
    u64 drawn_seen = ~0ull;  // (what was drawn: the entries, and whether it had ended)
    bool drawn_ended = false;
    u64 drawn_ns = 0;
    u64 fills = 0;  // (the tests': how many times its lines were made)
    bool stale() const { return drawn_seen != seen || drawn_ended != ended || due; }
    u64 gone() const { return seen - kept.size(); }  // how many came before the first kept
    const LogEntry* entry(u64 nth) const { return nth >= gone() && nth < seen ? &kept[nth - gone()] : nullptr; }
    std::shared_ptr<Engine> engine;
    LogFilter fields;  // the filter, read
    // A log file: its rows; and with lines that are JSON objects, as the
    // table tab last had them.
    std::shared_ptr<LogFollow> follow;
    std::shared_ptr<LogTable> table;
    bool due = false;         // there are rows it has not taken
    size_t chosen = 0;        // how many there were as blit chose the columns
    std::vector<bool> hidden;  // those it left out
    size_t same = 0;           // how many fields said the same in every row then
    std::vector<std::string> named;  // the columns asked for (empty: blit's)
    std::optional<LogEntry> zero;    // the entry the times are counted from (none: each row from the one before)
    u64 zero_id = 0;
    std::string day;  // (LogTable's, as it was shown)
    bool again = false, hide = false, to_end = false;  // (TableFeed's, for the next)
    bool whole = false;  // a feature's (LogGiven): all there is of it, in `follow`
    size_t at = 0;       // (its cursor, as it opens)
    std::function<bool(u64)> enter;
    std::string source;  // a log file's tab: the file (ssh://host/... for another machine's), followed
};

namespace {

// A table's row by its ID, if it is still kept.
bool log_row(const LogTab& t, i64 id, LogEntry* e) {
    if (!t.table || id < static_cast<i64>(t.table->gone()) || static_cast<u64>(id) >= t.table->gone() + t.table->rows()) return false;
    t.table->entry(static_cast<u64>(id) - t.table->gone(), e);
    return true;
}

u8 next_shown(u8 least) {
    const auto it = std::ranges::find(kShown, least);
    return it == std::end(kShown) || it + 1 == std::end(kShown) ? kShown[0] : *(it + 1);
}

std::string entry_said(const LogEntry& e) {  // (the tests': a log file's: line, level, time, text)
    std::string out = " | " + std::to_string(e.line) + " " + level_name(e.level) + (e.time.empty() ? "" : " " + e.time) + " " + e.message;
    for (const LogField& f : e.fields)
        if (!f.taken) out += " " + f.key + "=" + f.value;
    return out;
}

}  // namespace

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
// followed as it grows. v, f and F as in the system log's tab;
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
    t->follow = std::make_shared<LogFollow>();
    d->log = t;
    d->table.reset();  // (one that ended, read anew)
    const u64 doc = d->id;
    EngineSpec es;
    es.host = host;
    const std::string from_start = "blit-log-from-start " + hex_u64(now_ns());
    es.argv = {"/bin/sh", "-c", follow_script(), "sh", there, from_start, std::to_string(host.empty() ? kBytesKept : kBytesSent)};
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
        bool json = false;  // (a line that is a JSON object has come)
        u64 next = 0;  // (the next line's number; 0 until said)
        int level = kInfo;
        std::string err;
    };
    auto r = std::make_shared<Read>();
    t->engine = Engine::run(
        std::move(es),
        [take, r, from_start, rows = t->follow](std::string_view line, Engine::Stream s) {
            std::lock_guard lock(r->mu);
            if (s == Engine::kErr) {
                if (r->err.size() < 2000) r->err.append(line).push_back('\n');
                return;
            }
            if (r->next == 0 && line.starts_with("blit-log-from ")) {
                r->next = std::max<u64>(1, std::strtoull(std::string(line.substr(14)).c_str(), nullptr, 10));
                return;
            }
            const bool over = line.ends_with(from_start);
            if (over) line.remove_suffix(from_start.size());
            const auto start_over = [&] { r->next = 1, r->level = kInfo; };
            if (over && line.empty()) return start_over();
            LogEntry e;  // (over, and not empty: the last line of the file before, which had no end)
            e.line = r->next ? r->next++ : 0;
            std::string_view rest = line;
            e.time = log_line_time(&rest);
            // (A line with no level of its own that is led by spaces, a stack's or a
            // message's next: the one before's; else info. In a structured log
            // any line that is not JSON goes with the entry before it: a
            // traceback is seen, or left out, with its error.)
            const bool json = log_json_line(line, &e);
            if (!json) e.clock = log_time_read(e.time, &e.at);
            const int lv = json ? e.level : log_line_level(line);
            r->json = r->json || json;
            r->level = lv >= 0 ? lv : r->json || (!line.empty() && (line[0] == ' ' || line[0] == '\t')) ? r->level : kInfo;
            e.level = static_cast<u8>(r->level);
            if (!json) e.message = std::string(rest);
            bool table = false, told = false;
            {
                std::lock_guard put(rows->mu);
                if (r->json && !std::exchange(rows->json, true)) rows->rows.most(kRowsKept, kBytesKept);
                rows->rows.add(e);
                table = rows->json;
                told = table && std::exchange(rows->told, true);
            }
            if (!table) take({std::move(e)}, false, {});
            else if (!told) take({}, false, {});
            if (over) start_over();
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

Doc* LogFeature::show(u64* id, LogGiven log) {
    Doc* d = panels_.view_open(id, log.title.c_str());
    auto t = std::make_shared<LogTab>();
    t->title = std::move(log.title), t->whole = true, t->at = log.at;
    t->named = std::move(log.columns), t->enter = std::move(log.enter);
    t->follow = std::make_shared<LogFollow>();
    t->follow->json = true;
    t->follow->rows.most(kRowsKept, kBytesKept);
    t->follow->rows.lines();
    for (const LogEntry& e : log.entries) t->follow->rows.add(e);
    d->log = t;
    d->table.reset();  // (one shown before, in its place)
    fill(*d);
    return d;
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
        if (c.entries.empty() && !c.ended) t.due = true;
        for (LogEntry& e : c.entries) {
            t.kept.push_back(std::move(e));
            ++t.seen;
            if (t.kept.size() > kKept) t.kept.pop_front();
        }
        if (c.ended) t.ended = true, t.why = c.why;
        if (!std::ranges::contains(touched, c.doc)) touched.push_back(c.doc);
    }
    // (drawn by shown(), with the next frame, only where it is on show: when
    // that is due, which wait_ms() says too)
    if (std::ranges::any_of(touched, [&](u64 id) { return panels_.on_show(id) && now_ns() - docs_.find_doc(id)->log->drawn_ns >= kFillNs; })) status_.redraw();
}

// What came for a tab on show, and what came while it was not, is drawn: at
// once, but for a log that is written fast not sooner than kFillNs after the
// last time (each time makes the text of all that is kept again).
void LogFeature::shown() {
    if (!ui_) return;
    for (Doc* d : docs_.open_docs())
        if (d->log && d->log->stale() && now_ns() - d->log->drawn_ns >= kFillNs && panels_.on_show(d->id)) fill(*d);
}

int LogFeature::wait_ms() const {
    if (!ui_) return -1;
    int wait = -1;
    for (const Doc* d : docs_.open_docs()) {
        if (!d->log || !d->log->stale() || !panels_.on_show(d->id)) continue;
        const u64 now = now_ns(), due = d->log->drawn_ns + kFillNs;
        const int ms = due <= now ? 0 : static_cast<int>((due - now) / 1'000'000 + 1);
        if (wait < 0 || ms < wait) wait = ms;
    }
    return wait;
}

// The tab's lines made again from what is kept and shown.
void LogFeature::fill(Doc& d) {
    LogTab& t = *d.log;
    t.drawn_seen = t.seen, t.drawn_ended = t.ended, t.drawn_ns = now_ns();
    ++t.fills;
    if (t.follow) {
        std::unique_lock lock(t.follow->mu);
        if (t.follow->json) {
            t.follow->told = t.due = false;
            if (!t.table || t.follow->rows.seen() != t.table->gone() + t.table->rows()) t.table = t.follow->rows.table();
            lock.unlock();
            return fill_table(d);
        }
    }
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
        if (!log_filter_takes(t.fields, e)) continue;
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
            t.shown.push_back(t.gone() + i);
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
        t.shown.push_back(t.gone() + i);
    }
    // (following: the cursor on the last line; paused, where it was)
    const i64 to = t.paused ? -1 : static_cast<i64>(t.shown.size());
    panels_.view_fill(d.id, std::move(text), std::move(off), std::move(style), to, 0);
}

// A structured log's: its rows as they are now, given to the table tab.
void LogFeature::fill_table(Doc& d) {
    LogTab& t = *d.log;
    if (!d.table) {
        t.kept.clear(), t.shown.clear(), t.seen = t.drawn_seen = 0;  // (its rows have them)
        panels_.view_fill(d.id, {}, {}, {}, 0, 0);
        t.to_end = !t.paused && !t.whole;
    }
    const LogTable& now = *t.table;
    // (chosen again only once there are twice as many, so that the columns
    // of a log that grows stay where they are; or one that said the same in
    // every row no longer does)
    if (now.json() >= 2 * t.chosen || now.same().size() < t.same) t.hidden = now.hidden({}), t.chosen = static_cast<size_t>(now.json()), t.same = now.same().size();
    TableFeed feed;
    feed.title = t.title, feed.path = t.source;
    feed.rows = t.zero ? now.from(*t.zero) : t.table;
    feed.hidden = t.named.empty() ? t.hidden : now.hidden(t.named);
    feed.hidden.resize(now.columns().size(), true);
    if (t.least != kDebug) feed.filters.push_back(LogTable::levels(t.least));
    TableFilter typed;  // (one from before there was JSON in it)
    if (std::string why; !d.table && !t.filter.empty() && now.filter_read(t.filter, &typed, &why)) feed.filters.push_back(std::move(typed));
    const auto say = [&](const std::string& s) { feed.note += (feed.note.empty() ? "" : " \xC2\xB7 ") + s; };
    if (t.paused) say("paused (Space)");
    if (t.ended) say("ended" + (t.why.empty() ? std::string() : ": " + t.why));
    if (now.rows() && now.number(0)) say("from line " + std::to_string(now.number(0) + 1) + " on");  // (those before it not read, or let go of)
    if (t.zero) say("times from line " + std::to_string(t.zero->line));
    if (!now.day().empty()) say(now.day());
    if (now.day() != t.day) t.day = now.day(), t.again = true;  // (the times are shown with their days, from now on)
    std::string same;
    for (const LogField& f : now.same()) same += (same.empty() ? "in every row: " : ", ") + f.key + "=" + f.value.substr(0, 60);
    std::ranges::replace(same, '\n', ' ');
    if (!same.empty()) say(same);
    feed.follow = !t.paused && !t.whole;
    feed.at = t.at - std::min<u64>(t.at, now.gone());
    feed.again = std::exchange(t.again, false), feed.hide = std::exchange(t.hide, false), feed.to_end = std::exchange(t.to_end, false);
    feed.enter = [this, doc = d.id](u64 id, u32, const std::vector<std::string>&) {  // (the line, in the file)
        const Doc* dd = docs_.find_doc(doc);
        LogEntry e;
        if (!dd || !dd->log || !log_row(*dd->log, static_cast<i64>(id), &e)) return;
        if (!dd->log->whole) {
            if (e.line) docs_.open_place(dd->log->source, e.line, 0);
        } else if (const auto go = dd->log->enter; !go || !go(e.line)) {
            entry_open(e, dd->log->title);
        }
    };
    panels_.table_feed(d.id, std::move(feed));
}

// An entry whole, each field on a line, in a tab to read.
void LogFeature::entry_open(const LogEntry& e, const std::string& title) {
    Doc* r = docs_.new_doc();
    r->title = title + ":" + std::to_string(e.line);
    r->read_only = true;
    r->ed.open_bytes({}, log_entry_text(e));
    r->ed.mark_saved();
    docs_.show_doc(r->id);
}

// The entry the cursor is on (null: it is on the heading, or the entry is no longer kept).
const LogEntry* LogFeature::entry_here(const Doc& d) const {
    const LogTab& t = *d.log;
    const u64 line = d.ed.buf.line_of(d.ed.cursor());
    if (line < 1 || line - 1 >= t.shown.size()) return nullptr;
    return t.entry(t.shown[line - 1]);
}

// The keys a structured log has beside the table's own.
bool LogFeature::table_key(Doc& d, SDL_Keycode key) {
    LogTab& t = *d.log;
    const TableCursor at = panels_.table_cursor(d.id);
    if (at.key_waits) return false;  // (the second of gf, gb, ...)
    LogEntry e;
    switch (key) {
        case SDLK_V: t.least = next_shown(t.least); break;
        case SDLK_SPACE:
            if (t.whole) return true;  // (nothing more comes)
            t.paused = !t.paused;
            t.to_end = !t.paused;
            break;
        case SDLK_T:
            if (!log_row(t, at.id, &e)) return true;
            if (e.clock == kLogNoClock) return status_.notify("This line has no time to count from", 1), true;
            if (t.zero && t.zero_id == static_cast<u64>(at.id)) t.zero.reset();
            else t.zero = std::move(e), t.zero_id = static_cast<u64>(at.id);
            t.again = true;
            t.paused = !t.whole;  // (the cursor stays on it)
            break;
        case SDLK_O:
            if (log_row(t, at.id, &e)) entry_open(e, t.whole ? t.title : t.source.substr(t.source.rfind('/') + 1));
            return true;
        case SDLK_C: return columns_ask(d), true;
        default: return false;
    }
    fill(d);
    return true;
}

void LogFeature::columns_ask(Doc& d) {
    const LogTab& t = *d.log;
    std::string now;
    for (const std::string& n : t.named) now += (now.empty() ? "" : " ") + n;
    if (t.named.empty()) now = t.table->column_names(t.hidden);
    status_.ask("Fields to show as columns (none: blit chooses)", now, [this, id = d.id](const std::string& s) {
        Doc* dd = docs_.find_doc(id);
        if (!dd || !dd->log || !dd->log->table) return;
        LogTab& tab = *dd->log;
        tab.named.clear();
        std::string none;
        for (size_t at = 0; at < s.size();) {
            const size_t end = std::min(s.find_first_of(" ,", at), s.size());
            if (end > at) tab.named.push_back(s.substr(at, end - at));
            if (end > at && !tab.table->has(tab.named.back())) none += (none.empty() ? "" : ", ") + tab.named.back();
            at = end + 1;
        }
        if (!none.empty()) status_.notify("No line so far has a field " + none, 1);
        tab.hide = true;
        fill(*dd);
    });
}

// What the entries shown are to have, asked; `wrong`: why the one typed is no filter.
void LogFeature::filter_ask(u64 id, const std::string& typed, const std::string& wrong) {
    const Doc* d = docs_.find_doc(id);
    if (!d || !d->log) return;
    status_.ask("Only entries with (text, or level>=warning, process=sshd; and, or, not)", typed, [this, id](const std::string& s) {
        Doc* dd = docs_.find_doc(id);
        if (!dd || !dd->log) return;
        LogFilter fields;
        if (std::string why; !log_filter_read(s, &fields, &why)) return filter_ask(id, s, why);
        dd->log->filter = s, dd->log->fields = std::move(fields);
        fill(*dd);
    });
    if (!wrong.empty()) status_.find_ask_footer(wrong, true);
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
    if (t.table && d->table) return !shift && table_key(*d, k.key) ? took() : false;  // (the rest are the table's: apptable.cpp)
    if (!shift && k.key == SDLK_V) {
        t.least = next_shown(t.least);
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
            t.filter.clear(), t.fields = {};
            fill(*d);
            return took();
        }
        filter_ask(d->id, t.filter, {});
        return took();
    }
    if ((k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !shift) {
        const LogEntry* const here = entry_here(*d);
        if (here && !t.source.empty()) {  // (a log file's: the line, in the file)
            if (here->line) docs_.open_place(t.source, here->line, 0);
        } else if (here) {
            const LogEntry& e = *here;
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
    if (d->log->stale()) fill(*d);  // (as it is a moment later)
    const LogTab& t = *d->log;
    std::string out = std::to_string(t.table ? t.table->rows() : t.kept.size()) + " kept";
    LogEntry row;
    for (const u64 id : t.table ? panels_.table_shown(d->id) : std::vector<u64>())
        if (log_row(t, static_cast<i64>(id), &row)) out += entry_said(row);
    for (const u64 nth : t.shown) {
        const LogEntry& e = *t.entry(nth);
        if (!t.source.empty()) {
            out += entry_said(e);
            continue;
        }
        out += " | " + std::string(level_name(e.level)) + " " + e.process + (e.pid ? "[" + std::to_string(e.pid) + "]" : std::string()) + " " + e.message;
    }
    if (t.ended) out += " | ended" + (t.why.empty() ? std::string() : ": " + t.why);
    return out;
}

u64 LogFeature::fills() const {
    const Doc* d = docs_.front_doc();
    return d && d->log ? d->log->fills : 0;
}

// (The tests: until the tab in front has kept `n` entries, or ended, and shows
// all it has: they are drawn kFillNs after the last time; 10 s at most.)
void LogFeature::wait(u64 n) {
    tasks_.settle_until([&] {
        Doc* d = docs_.front_doc();
        return !d || !d->log || (((d->log->table ? d->log->table->rows() : d->log->kept.size()) >= n || d->log->ended) && !d->log->stale() && !panels_.table_cursor(d->id).busy);
    }, 10'000);
}

}  // namespace blit

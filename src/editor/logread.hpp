#pragma once
// A log read (applog.cpp shows it): a log file's lines, each its time and
// level as the line says them, and macOS's log stream and journalctl's
// JSON entries.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "json.hpp"

namespace blit {

// Levels, from the most to the least serious; what each machine calls them.
enum LogLevel : u8 { kLogFault, kLogError, kLogWarning, kLogNotice, kLogInfo, kLogDebug };

// A field of a line that is a JSON object ("res.status": one inside another
// by its path).
struct LogField {
    std::string key, value;  // (text without its quotes, a number as it was written, an array as JSON)
    bool number = false;
    bool taken = false;  // it is the entry's time, level or message
};

// What an entry's time counts from: nothing known (no time between two),
// the epoch, midnight, or whenever the program started.
enum LogClock : u8 { kLogNoClock, kLogEpoch, kLogDay, kLogSince };

// An entry of a log, as the Log tab lists it.
struct LogEntry {
    std::string time;  // "12:34:56.789"
    u8 level = kLogInfo;
    std::string process;
    i64 pid = 0;
    std::string where;  // (macOS: subsystem and category; Linux: the unit)
    std::string message;
    u64 line = 0;       // (a log file's: the line it is, from 1)
    i64 at = 0;         // (a log file's: its time in nanoseconds, by its clock)
    LogClock clock = kLogNoClock;
    bool json = false;  // the line is a JSON object (logtable.hpp), these its fields
    std::vector<LogField> fields;
};

// A log a feature has whole (a CI job's), for the log view to show
// (PanelHost::log_show): every entry, in order, nothing coming after them.
struct LogGiven {
    std::string title;
    std::vector<LogEntry> entries;
    std::vector<std::string> columns;  // the fields on show as columns (none: blit chooses)
    size_t at = 0;                     // the entry the cursor starts on
    // Enter on an entry, given its line: false where there is nowhere to go (it is then shown whole).
    std::function<bool(u64 line)> enter;
};

// A word of a log file's line that says its level: ERROR, WARN, [W],
// UVM_ERROR, error: (a compiler's, a simulator's). Not found: none (-1).
int log_line_level(std::string_view l);

// A time at the start of a log file's line, taken off it: "12:34:56.789",
// "2026-12-03T12:34:56Z", "[2026-12-03 12:34:56,123]". Empty: none.
std::string log_line_time(std::string_view* l);

// One entry of either machine's JSON, read (false: not one).
bool log_entry_read(const json::Value& v, LogEntry* e);

}  // namespace blit

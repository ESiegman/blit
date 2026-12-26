#pragma once
// Structured logs: a line that is a JSON object read as an entry (its time,
// level and message whatever the logger calls them, and its other fields),
// the filter that chooses rows by their fields, and the entries laid out as
// a table with the time between its rows (applog.cpp shows it). A line that
// is not JSON is an entry too, with its text as its message. No window here.
#include <deque>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "logread.hpp"
#include "commonregex.hpp"

namespace blit {

// One line of a log that is a JSON object, read: true, with e's time (`at`
// and its clock too), level, message and fields. False: it is not one, and
// e is as it was.
bool log_json_line(std::string_view line, LogEntry* e);

// A level's word as loggers write it ("WARN", "warning", "W", "INFO+2"), or -1.
int log_level_word(std::string_view w);
const char* log_level_name(u8 level);  // "fault" to "debug"

// A time as a log writes it, in nanoseconds by its clock: "2026-12-03
// 12:34:56,789", "2026-12-03T12:34:56.789Z", "12:34:56.7". kLogNoClock:
// it is none.
LogClock log_time_read(std::string_view s, i64* at);
// The time between two entries, "+1.5 s", "-20 ms", "+2 h 05 m" ("": one
// has no time, or theirs count from different things).
std::string log_gap(const LogEntry& from, const LogEntry& to);

// The field a name means: by its whole path, else the one whose path ends
// with it ("status" is "res.status"). Null: the entry has none.
const LogField* log_field(const LogEntry& e, std::string_view name);

// Which rows are shown, as it is typed:
//   status>=500          a field compared, as numbers where both are (= != < <= > >=)
//   path~^/api  path!~x  a field that matches a regular expression, or does not
//   level>=warning       warnings and what is more serious
//   timeout "two words"  the text anywhere in the entry, any case; !text: nowhere in it
// Every term must hold.
struct LogTerm {
    enum Op : u8 { kText, kNoText, kEq, kNe, kLt, kLe, kGt, kGe, kMatch, kNoMatch } op = kText;
    std::string key, value;  // (value: in lower case, but for a regular expression)
    std::shared_ptr<const Regex> rx;
    double number = 0;
    bool is_number = false;
    int level = -1;  // the level that value names, or -1
};
struct LogFilter {
    std::vector<LogTerm> terms;
};
// False with why (a regular expression that is not one).
bool log_filter_read(std::string_view s, LogFilter* f, std::string* why);
bool log_filter_takes(const LogFilter& f, const LogEntry& e);

// Which fields are columns: the most common first seen first, none whose
// value is the same in every entry (those are `same`, said once above the
// table) or too long for a column.
struct LogColumns {
    std::vector<std::string> names;
    std::vector<LogField> same;
};
LogColumns log_columns(const std::deque<LogEntry>& entries);

// The table: a row of names, then a row for each entry shown. Text and its
// coloured runs as a view tab takes them (0 plain, 3 the accent, 4 quieter,
// 5 an error).
struct LogTableText {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
};
// `shown`: the entries, in order; `zero`: the entry whose time the others'
// are counted from (null: each from the row before it).
LogTableText log_table(const std::vector<const LogEntry*>& shown, const LogColumns& columns, const LogEntry* zero);

// One entry whole, to read: its line, time, level and message, then each field.
std::string log_entry_text(const LogEntry& e);

}  // namespace blit

#pragma once
// Structured logs: a line that is a JSON object read as an entry (its time,
// level and message whatever the logger calls them, and its other fields),
// the time between two, and the filter that chooses rows by their fields
// (logrows.hpp has them as a table, applog.cpp shows it). A line that is not
// JSON is an entry too, with its text as its message. No window here.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "fieldfilter.hpp"
#include "logread.hpp"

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
// The time between two of them, by their clocks. False: they count from
// different things, or one is no time.
bool log_between(i64 from, LogClock clock, i64 to, LogClock to_clock, i64* ns);
std::string log_gap_text(i64 ns);  // "+1.5 s", "-20 ms", "+2 h 5 min"

// The field a name means: by its whole path, else the one whose path ends
// with it ("status" is "res.status"). Null: the entry has none.
const LogField* log_field(const LogEntry& e, std::string_view name);

// Which rows are shown, in the language of every filter (fieldfilter.hpp):
//   status>=500 and not path~^/api   level>=warning   timeout "two words" !retry
// A field is named as log_field has it. Every entry has its "level", "time",
// "message" ("msg", "text"), and in a system's log its "process" and "pid";
// a line that is not JSON has what it prints as fields, too: "status=503".
using LogFilter = FieldFilter;
// False with why.
bool log_filter_read(std::string_view s, LogFilter* f, std::string* why);
bool log_filter_takes(const LogFilter& f, const LogEntry& e);

// One entry whole, to read: its line, time, level and message, then each field.
std::string log_entry_text(const LogEntry& e);

}  // namespace blit

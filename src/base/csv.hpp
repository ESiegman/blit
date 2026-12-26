#pragma once
// CSV as RFC 4180 has it (the tools blit reads write it: rocprofv3,
// rocprof-compute, a trace's tables): a record's fields, read and written.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// A field written between tabs, as a spreadsheet takes it pasted: in quotes for
// a tab, a quote or a line's end in it.
inline std::string tsv_field(std::string_view s) {
    if (s.find_first_of("\t\"\r\n") == std::string_view::npos) return std::string(s);
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"') out += '"';
        out += c;
    }
    return out + '"';
}

// One record's fields: a field in double quotes may hold commas, and "" in
// it is one quote. A \r outside quotes is left out (a CRLF file's line end).
// (A field with a line end in it is not expected: give it one line at a time.)
std::vector<std::string> csv_fields(std::string_view line);
// A field as it is written: in quotes where it needs them (a comma, a quote, a
// line's end or a carriage return in it). Written here whole: the agent is built
// with this folder's headers alone (src/agent/build.sh).
inline std::string csv_field(std::string_view s) {
    if (s.find_first_of(",\"\r\n") == std::string_view::npos) return std::string(s);
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"') out += '"';
        out += c;
    }
    return out + '"';
}

}  // namespace blit

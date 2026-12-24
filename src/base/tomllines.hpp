#pragma once
// A TOML file read into plain values (1.0: tables, arrays of tables,
// dotted keys, the four kinds of string, inline tables, arrays over
// several lines), each with the line it is on, so that what is wrong with
// what it says can be shown there. A date or a time is kept as its text.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct TomlValue {
    enum Kind : u8 { kNone, kString, kNumber, kBool, kDate, kArray, kTable };
    Kind kind = kNone;
    std::string text;      // a string's; a number's, a date's as written
    double number = 0;     // a number's; 1 for true
    std::vector<TomlValue> items;   // an array's, or a table's values
    std::vector<std::string> keys;  // a table's, each its value's in items, in the file's order
    u32 line = 0;          // (from 1) where it is said
    bool closed = false;   // (an inline table or array: nothing is added to it later)

    const TomlValue* find(std::string_view key) const;  // a table's value (null: none)
    // A string alone or an array of them, as a list ({} for anything else).
    std::vector<std::string> strings() const;
};
// False: `why` says what is wrong, and `line` where; what was read before it is in `out`.
bool toml_read(std::string_view text, TomlValue* out, std::string* why, u32* line);

}  // namespace blit

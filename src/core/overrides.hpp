#pragma once
// overrides.conf, beside init.lua: the settings the settings screen
// writes, read as data and never run as Lua. A line is `key = value`, the
// value as Lua writes it (true, 13, "Menlo", { "a", "b" }); # starts a
// comment. A `[profile NAME]` line starts a profile: its conditions
// (monitor, from, to, days) and the theme and font settings it makes. What
// is set here wins over init.lua (the layers: App::all_settings).
// Pure functions, tested by tests/overrides_test.cpp; the matcher that
// says which profiles apply is profilematch.hpp.
#include <string>
#include <string_view>
#include <vector>

#include "config.hpp"

namespace blit {

// A Lua literal as config_lua() writes it, read back: true, false, a
// number, a string in double or single quotes (with Lua's escapes), a
// list of strings in braces. False, with why, when it is none of these.
bool lua_literal_parse(std::string_view s, ConfigValue* out, std::string* why);
// A value as this file writes it: as config_lua() does, but numbers whole
// (15 digits, not 6).
std::string lua_literal(const ConfigValue& v);
// A value as config_set() takes it (true, 13, "Menlo", ["a", "b"]).
std::string config_literal(const ConfigValue& v);

// A named set of theme and font settings, made when its conditions hold:
// the focused window on a display whose name matches `monitor`, the local
// time between `from` and `to` (crossing midnight when from > to), on one
// of `days`. A condition left out always holds.
struct SettingsProfile {
    std::string name;
    std::string monitor;     // the display's name, exact or a glob (* and ?, case ignored); "" any
    int from = -1, to = -1;  // minutes after midnight; -1: not given
    u8 days = 0;             // bit 0 Sunday .. bit 6 Saturday; 0: every day
    std::vector<ConfigSetting> set;  // what it makes (key, config_literal, where)
    std::string where;               // where it was declared ("init.lua:12", "overrides.conf:30")
    u32 line = 0;                    // its heading's line in overrides.conf, from 1 (0: declared elsewhere)
};

// Whether a profile may set `key` (the theme, font.*, look.ui_scale,
// look.colour_blind): "" if so, else what is wrong.
std::string profile_key_check(std::string_view key);
// "20:00", "7:30" -> minutes after midnight; -1 if it is not a time.
int clock_parse(std::string_view s);
// "HH:MM".
std::string clock_format(int minutes);
// Day names ("mon", "Tuesday"), "weekdays", "weekends" -> a SettingsProfile::days
// mask; false, with why, on a word that is none of these.
bool days_parse(const std::vector<std::string>& words, u8* days, std::string* why);

// The same name and conditions.
bool profile_same(const SettingsProfile& a, const SettingsProfile& b);
// Whether it sets `key`: by a line of its own, or theme.dark and
// theme.light by a `theme` line, which is both.
bool profile_sets(const SettingsProfile& p, std::string_view key);
// Its conditions in words: "on a display matching "DELL*", from 20:00 to
// 07:00, on Mon, Fri"; "always" with none.
std::string profile_when(const SettingsProfile& p);
// Whether a [profile NAME] line can have that name: "" if so, else why not.
std::string profile_name_check(std::string_view name);
// Two times of day with anything between them that is not a digit ("20:00
// to 07:00", "8:00-18:00"); false when it is not two.
bool times_parse(std::string_view s, int* from, int* to);

struct OverridesFile {
    struct Line {
        std::string key;
        ConfigValue value;
        u32 line = 0;  // counted from 1
    };
    std::vector<Line> settings;      // those outside a profile, in the file's order
    std::vector<SettingsProfile> profiles;   // in the file's order
    std::vector<std::string> errors; // "overrides.conf:3: ..." for each line that could not be read
};
OverridesFile overrides_parse(std::string_view text, std::string_view name = "overrides.conf");

// The file's text with `key` (outside any profile) set to v, or its line
// taken out (v null). Its line is changed in place; a new one goes among
// the others in order of their keys. Comments, profiles and other lines
// are kept. An empty file starts with kOverridesHeader.
std::string overrides_set(std::string_view text, std::string_view key, const ConfigValue* v);
// The line (from 1) that sets `key` outside any profile; 0 for none.
u32 overrides_line_of(std::string_view text, std::string_view key);

// The same in a profile's own section: that of p's name and conditions (of
// several, the last that sets the key). With none, one is added at the
// file's end, its conditions p's. A new line goes after the section's last.
std::string overrides_set_profile(std::string_view text, const SettingsProfile& p, std::string_view key, const ConfigValue* v);
// The line that sets `key` in that section (theme.dark's may be a `theme`
// line), else its heading's; 0 with no such section.
u32 overrides_line_of_profile(std::string_view text, const SettingsProfile& p, std::string_view key);

extern const char* const kOverridesHeader;

}  // namespace blit

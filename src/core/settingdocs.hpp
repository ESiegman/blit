#pragma once
// What each setting is, in words (settingdocs.cpp), under the headings the
// settings screen has: init.example.lua, what a new init.lua starts as, the
// settings screen and lua-language-server's hints are all made from it. A
// setting that is not here fails a test.
#include <span>
#include <string>
#include <string_view>

namespace blit {

// A part of the template, in order.
struct SettingPart {
    enum Kind : unsigned char {
        kHead,  // a heading: its name
        kText,  // words, or an example, for a person to read: its lines, as the template has them after "-- "
        kSet,   // a setting: what it does (its value is the default's, from Config)
    };
    Kind kind;
    const char* text;
    const char* key = "";  // kSet: "font.size"
};
std::span<const SettingPart> setting_parts();

// What a setting does ("": it is not said, or there is no such setting).
std::string_view setting_about(std::string_view key);

// The template: every setting commented out at its default, with what it does.
const std::string& settings_template();

}  // namespace blit

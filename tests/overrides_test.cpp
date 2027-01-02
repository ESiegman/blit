// overrides.conf (overrides.hpp): Lua literals read and written back, the
// file read (settings, comments, profiles, lines that are wrong said with
// their numbers) and a setting put in, changed and taken out with the rest
// of the file kept.
#include <cstdio>
#include <string>

#include "overrides.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string round(const std::string& lit) {
    ConfigValue v;
    std::string why;
    if (!lua_literal_parse(lit, &v, &why)) return "error: " + why;
    return lua_literal(v);
}

static ConfigValue text(const std::string& s) {
    ConfigValue v;
    v.kind = ConfigValue::kText;
    v.text = s;
    return v;
}

static ConfigValue number(double n) {
    ConfigValue v;
    v.kind = ConfigValue::kNumber;
    v.number = n;
    return v;
}

static void literals() {
    check("true", round("true"), "true");
    check("false", round(" false "), "false");
    check("a number", round("13"), "13");
    check("a negative fraction", round("-0.25"), "-0.25");
    check("a large number whole", round("1234567"), "1234567");
    check("a string", round("\"Menlo\""), "\"Menlo\"");
    check("single quotes", round("'it''s'"), "error: more after the string");
    check("single quotes read", round("'a \"b\"'"), "\"a \\\"b\\\"\"");
    check("escapes", round("\"a\\tb\\\\c\\n\\\"d\\\"\""), "\"a\\tb\\\\c\\n\\\"d\\\"\"");
    check("a decimal escape", round("\"\\065\\0661\""), "\"AB1\"");
    check("a list", round("{ \"ss01\", 'zero' }"), "{ \"ss01\", \"zero\" }");
    check("an empty list", round("{}"), "{}");
    check("a list with a trailing comma", round("{ \"a\", }"), "{ \"a\" }");
    check("no closing quote", round("\"abc"), "error: a string with no closing quote");
    check("a word", round("menlo"), "error: not a value (true, a number, a quoted string or { \"a\", \"b\" })");
    check("a list of numbers", round("{ 1, 2 }"), "error: a list's items are strings");
    check("an unknown escape", round("\"\\q\""), "error: an unknown escape \\q");
    // As config_set takes them.
    ConfigValue l;
    l.kind = ConfigValue::kList;
    l.list = {"a", "b\"c"};
    check("config literal of a list", config_literal(l), "[\"a\", \"b\\\"c\"]");
    check("config literal of a number", config_literal(number(14)), "14");
    // Every string survives the trip (control characters too).
    std::string all;
    for (int c = 1; c < 128; ++c) all += static_cast<char>(c);
    ConfigValue back;
    std::string why;
    check("every character, there and back", lua_literal_parse(lua_literal(text(all)), &back, &why) ? back.text : why, all);
}

static void reading() {
    const std::string file =
        "# a comment\n"
        "font.size = 15   # bigger\n"
        "\n"
        "theme.dark = \"rose-pine\"\n"
        "font.features = { \"ss01\" }\n"
        "this is wrong\n"
        "editor.tab_width = four\n"
        "[profile night]\n"
        "from = \"20:00\"\n"
        "to = \"07:00\"\n"
        "monitor = \"DELL*\"\n"
        "days = { \"mon\", \"fri\" }\n"
        "theme.dark = \"blit-dark\"\n"
        "editor.tab_width = 2\n"
        "from = \"25:00\"\n"
        "[weird]\n"
        "font.size = 30\n"
        "[profile laptop]\n"
        "monitor = \"Built-in Retina Display\"\n"
        "font.size = 12\n";
    const OverridesFile f = overrides_parse(file);
    std::string got;
    for (const OverridesFile::Line& l : f.settings) got += l.key + "@" + std::to_string(l.line) + "=" + lua_literal(l.value) + " ";
    check("the settings, with their lines", got, "font.size@2=15 theme.dark@4=\"rose-pine\" font.features@5={ \"ss01\" } ");
    std::string errs;
    for (const std::string& e : f.errors) errs += e + "\n";
    check("the lines that are wrong, by number",
          errs,
          "overrides.conf:6: a line that is not key = value\n"
          "overrides.conf:7: editor.tab_width: not a value (true, a number, a quoted string or { \"a\", \"b\" })\n"
          "overrides.conf:14: editor.tab_width: a profile sets only the theme (theme, theme.dark, theme.light), font.* settings, look.ui_scale and look.colour_blind\n"
          "overrides.conf:15: from: a time of day in quotes, \"20:00\"\n"
          "overrides.conf:16: [weird]: the only sections are [profile NAME]\n");
    check("two profiles", std::to_string(f.profiles.size()), "2");
    if (f.profiles.size() == 2) {
        const SettingsProfile& n = f.profiles[0];
        check("its name", n.name, "night");
        check("where", n.where, "overrides.conf:8");
        check("from, to", std::to_string(n.from) + "-" + std::to_string(n.to), "1200-420");
        check("monitor", n.monitor, "DELL*");
        check("days", std::to_string(n.days), std::to_string((1 << 1) | (1 << 5)));
        check("what it sets", n.set.size() == 1 ? n.set[0].key + "=" + n.set[0].value + " " + n.set[0].from : "?", "theme.dark=\"blit-dark\" overrides.conf:13");
        check("the second", f.profiles[1].name + " " + f.profiles[1].monitor + " " + (f.profiles[1].set.empty() ? "" : f.profiles[1].set[0].value), "laptop Built-in Retina Display 12");
    }
    // A header with no ]: said, and what is under it no one's (not the
    // profile's above, nor everyone's).
    const std::string broken = "font.size = 15\n[profile night]\ntheme.dark = \"blit-dark\"\n[profile day\ntheme.dark = \"rose-pine\"\nfont.size = 30\n[profile big]\nfont.size = 20\n";
    const OverridesFile b = overrides_parse(broken);
    got.clear();
    for (const OverridesFile::Line& l : b.settings) got += l.key + "=" + lua_literal(l.value) + " ";
    for (const SettingsProfile& p : b.profiles) {
        got += "[" + p.name + "] ";
        for (const auto& s : p.set) got += s.key + "=" + s.value + " ";
    }
    check("a header with no ]: its lines left out", got, "font.size=15 [night] theme.dark=\"blit-dark\" [big] font.size=20 ");
    check("and said once", b.errors.size() == 1 ? b.errors[0] : std::to_string(b.errors.size()), "overrides.conf:4: a section with no closing ]");
    const ConfigValue twelve = number(12);
    check("a setting added before it, not under it", overrides_set("[profile day\nfont.size = 30\n", "font.size", &twelve), "font.size = 12\n\n[profile day\nfont.size = 30\n");
    check("line of a key", std::to_string(overrides_line_of(file, "theme.dark")), "4");
    check("line of a key only in a profile", std::to_string(overrides_line_of(file, "font.zzz")), "0");
}

static void writing() {
    const ConfigValue fifteen = number(15);
    std::string t = overrides_set("", "font.size", &fifteen);
    check("an empty file: the header, then the line", t, std::string(kOverridesHeader) + "\nfont.size = 15\n");
    const ConfigValue dark = text("rose \"pine\"");
    t = overrides_set(t, "theme.dark", &dark);
    t = overrides_set(t, "editor.tab_width", &fifteen);
    const OverridesFile f = overrides_parse(t);
    std::string keys;
    for (const OverridesFile::Line& l : f.settings) keys += l.key + " ";
    check("kept in order of their keys", keys, "editor.tab_width font.size theme.dark ");
    check("a string with quotes, there and back", f.settings.size() == 3 ? f.settings[2].value.text : "", "rose \"pine\"");
    check("no errors", std::to_string(f.errors.size()), "0");
    const ConfigValue sixteen = number(16);
    std::string mine = "# mine\nfont.size = 15  # big\nzzz.last = true\n\n[profile p]\nfont.size = 9\n";
    check("changed in place, its comment kept", overrides_set(mine, "font.size", &sixteen), "# mine\nfont.size = 16  # big\nzzz.last = true\n\n[profile p]\nfont.size = 9\n");
    check("added in order, before a profile", overrides_set(mine, "look.x", &sixteen), "# mine\nfont.size = 15  # big\nlook.x = 16\nzzz.last = true\n\n[profile p]\nfont.size = 9\n");
    check("taken out; the profile's own line kept", overrides_set(mine, "font.size", nullptr), "# mine\nzzz.last = true\n\n[profile p]\nfont.size = 9\n");
    check("taking out one that is not there changes nothing", overrides_set(mine, "nope", nullptr), mine);
    check("taking out of an empty file leaves it empty", overrides_set("", "nope", nullptr), "");
    check("two lines for a key: one left", overrides_set("a.b = 1\na.b = 2\n", "a.b", &sixteen), "a.b = 16\n");
    check("only a profile: the line before it", overrides_set("# c\n[profile p]\nfont.size = 9\n", "a.b", &sixteen), "# c\n\na.b = 16\n\n[profile p]\nfont.size = 9\n");
    check("the last key: after the others", overrides_set("a.a = 1\n", "z.z", &sixteen), "a.a = 1\nz.z = 16\n");
}

// A profile's own lines: changed, added and taken out in its section alone.
static void profiles_written() {
    const ConfigValue sixteen = number(16), rose = text("rose-pine");
    SettingsProfile day, night, unsaid;
    day.name = "p", day.monitor = "DELL*";
    night.name = "p", night.from = 20 * 60, night.to = 7 * 60;
    unsaid.name = "new", unsaid.monitor = "LG \"Ultra\"", unsaid.from = 8 * 60 + 30, unsaid.to = 24 * 60, unsaid.days = 0x3e;
    const std::string file = "font.size = 13\n\n[profile p]\nmonitor = \"DELL*\"\nfont.size = 9  # small\n\n[profile p]\nfrom = \"20:00\"\nto = \"07:00\"\ntheme.dark = \"graphite\"\n";
    check("the line in its section, its comment kept", overrides_set_profile(file, day, "font.size", &sixteen),
          "font.size = 13\n\n[profile p]\nmonitor = \"DELL*\"\nfont.size = 16  # small\n\n[profile p]\nfrom = \"20:00\"\nto = \"07:00\"\ntheme.dark = \"graphite\"\n");
    check("one of the same name told by its conditions; added after its last line", overrides_set_profile(file, night, "font.size", &sixteen), file + "font.size = 16\n");
    check("added before the blank line that ends it", overrides_set_profile(file, day, "theme.dark", &rose),
          "font.size = 13\n\n[profile p]\nmonitor = \"DELL*\"\nfont.size = 9  # small\ntheme.dark = \"rose-pine\"\n\n[profile p]\nfrom = \"20:00\"\nto = \"07:00\"\ntheme.dark = \"graphite\"\n");
    check("taken out of it alone", overrides_set_profile(file, day, "font.size", nullptr),
          "font.size = 13\n\n[profile p]\nmonitor = \"DELL*\"\n\n[profile p]\nfrom = \"20:00\"\nto = \"07:00\"\ntheme.dark = \"graphite\"\n");
    check("taken out where it is not: nothing changed", overrides_set_profile(file, night, "font.size", nullptr), file);
    check("taken out of one that is not there", overrides_set_profile(file, unsaid, "font.size", nullptr), file);
    const std::string made = overrides_set_profile("font.size = 13\n", unsaid, "font.size", &sixteen);
    check("one with no section: made, its conditions with it", made, "font.size = 13\n\n[profile new]\nmonitor = \"LG \\\"Ultra\\\"\"\nfrom = \"08:30\"\nto = \"24:00\"\ndays = { \"mon\", \"tue\", \"wed\", \"thu\", \"fri\" }\nfont.size = 16\n");
    const OverridesFile back = overrides_parse(made);
    check("read back as it was", back.errors.empty() && back.profiles.size() == 1 && profile_same(back.profiles[0], unsaid) ? "same" : "not", "same");
    check("its heading's line", back.profiles.size() == 1 ? std::to_string(back.profiles[0].line) : "", "3");
    check("in an empty file: the header first", overrides_set_profile("", day, "font.size", &sixteen), std::string(kOverridesHeader) + "\n[profile p]\nmonitor = \"DELL*\"\nfont.size = 16\n");
    // theme sets both modes' themes: one mode's line has to come after it to count.
    SettingsProfile both;
    both.name = "both";
    check("after a theme line, which would win", overrides_set_profile("[profile both]\ntheme.dark = \"paper\"\ntheme = \"graphite\"\n", both, "theme.dark", &rose), "[profile both]\ntheme = \"graphite\"\ntheme.dark = \"rose-pine\"\n");
    check("line of a profile's setting", std::to_string(overrides_line_of_profile(file, day, "font.size")), "5");
    check("of one a theme line makes", std::to_string(overrides_line_of_profile("[profile both]\n\ntheme = \"graphite\"\n", both, "theme.light")), "3");
    check("of one it does not set: its heading", std::to_string(overrides_line_of_profile(file, night, "font.size")), "7");
    check("of a profile that is not there", std::to_string(overrides_line_of_profile(file, unsaid, "font.size")), "0");
    check("when, in words", profile_when(unsaid) + " / " + profile_when(both), "on a display matching \"LG \"Ultra\"\", from 08:30 to 24:00, on Mon, Tue, Wed, Thu, Fri / always");
    check("a name", profile_name_check("big screen"), "");
    check("no name", profile_name_check("  "), "a profile needs a name");
    check("a name its heading could not hold", profile_name_check("a]b").empty() || profile_name_check("a#b").empty() || profile_name_check("it's").empty() ? "taken" : "refused", "refused");
    int from = -1, to = -1;
    check("two times", times_parse("20:00 to 7:30", &from, &to) ? std::to_string(from) + " " + std::to_string(to) : "no", "1200 450");
    check("with a dash", times_parse("08:00-18:00", &from, &to) ? std::to_string(from) + " " + std::to_string(to) : "no", "480 1080");
    check("one time is not two", times_parse("20:00", &from, &to) || times_parse("20:00 to 25:00", &from, &to) || times_parse("1:00 2:00 3:00", &from, &to) ? "yes" : "no", "no");
}

static void times() {
    check("a time", std::to_string(clock_parse("20:00")), "1200");
    check("an hour of one digit", std::to_string(clock_parse("7:30")), "450");
    check("midnight as 24:00", std::to_string(clock_parse("24:00")), "1440");
    check("not a time", std::to_string(clock_parse("25:00")), "-1");
    check("minutes past 59", std::to_string(clock_parse("10:60")), "-1");
    check("no colon", std::to_string(clock_parse("2000")), "-1");
    check("formatted", clock_format(450), "07:30");
    u8 d = 0;
    std::string why;
    check("weekdays", days_parse({"weekdays"}, &d, &why) ? std::to_string(d) : why, "62");
    check("names and prefixes", days_parse({"Sun", "saturday", "wed"}, &d, &why) ? std::to_string(d) : why, std::to_string(1 | 64 | 8));
    check("not a day", days_parse({"funday"}, &d, &why) ? "ok" : why, "days: \"funday\" is not a day (mon, tuesday, weekdays, weekends)");
    check("too short", days_parse({"t"}, &d, &why) ? "ok" : why, "days: \"t\" is not a day (mon, tuesday, weekdays, weekends)");
    check("a profile's keys", profile_key_check("font.family") + "|" + profile_key_check("theme") + "|" + profile_key_check("look.ui_scale"), "||");
    check("not a profile's key", profile_key_check("editor.modal").empty() ? "allowed" : "refused", "refused");
}

int main() {
    literals();
    reading();
    writing();
    profiles_written();
    times();
    if (failed) std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}

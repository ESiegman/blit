// overrides.conf read and written as data (overrides.hpp).
#include "overrides.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "strutil.hpp"

namespace blit {

const char* const kOverridesHeader =
    "# Written by blit's settings screen. Each line is a setting, key = value,\n"
    "# the value as Lua writes it (true, 13, \"Menlo\", { \"a\", \"b\" }). What is set\n"
    "# here wins over init.lua; a project's .blit/init.lua wins over it. It is\n"
    "# read as data, never run. Lines starting with # are comments.\n"
    "#\n"
    "# [profile NAME] starts a profile: monitor = \"DELL*\", from = \"20:00\",\n"
    "# to = \"07:00\", days = { \"mon\", \"fri\" }, then the theme.* and font.*\n"
    "# settings it makes while those hold.\n";

namespace {

bool space(char c) { return c == ' ' || c == '\t' || c == '\r'; }

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

// A quoted string at s[*i] (its quote there), Lua's escapes read; *i past it.
bool read_string(std::string_view s, size_t* i, std::string* out, std::string* why) {
    const char q = s[*i];
    out->clear();
    for (size_t k = *i + 1; k < s.size(); ++k) {
        const char c = s[k];
        if (c == q) {
            *i = k + 1;
            return true;
        }
        if (c == '\n') break;
        if (c != '\\') {
            *out += c;
            continue;
        }
        if (++k >= s.size()) break;
        const char e = s[k];
        switch (e) {
            case 'n': *out += '\n'; break;
            case 't': *out += '\t'; break;
            case 'r': *out += '\r'; break;
            case 'a': *out += '\a'; break;
            case 'b': *out += '\b'; break;
            case 'f': *out += '\f'; break;
            case 'v': *out += '\v'; break;
            case '\\': *out += '\\'; break;
            case '"': *out += '"'; break;
            case '\'': *out += '\''; break;
            default:
                if (std::isdigit(static_cast<unsigned char>(e))) {  // \ddd, up to three digits
                    int n = 0, d = 0;
                    while (d < 3 && k < s.size() && std::isdigit(static_cast<unsigned char>(s[k]))) n = n * 10 + (s[k++] - '0'), ++d;
                    --k;
                    if (n > 255) return *why = "an escape past \\255", false;
                    *out += static_cast<char>(n);
                } else {
                    return *why = std::string("an unknown escape \\") + e, false;
                }
        }
    }
    return *why = "a string with no closing quote", false;
}

void skip_space(std::string_view s, size_t* i) {
    while (*i < s.size() && space(s[*i])) ++(*i);
}

std::string number_text(double n) {
    char b[48];
    std::snprintf(b, sizeof b, "%.15g", n);
    return b;
}

std::string quote_lua(std::string_view s) {
    std::string q = "\"";
    for (const char ch : s) {
        if (ch == '"' || ch == '\\') q += '\\', q += ch;
        else if (ch == '\n') q += "\\n";
        else if (ch == '\t') q += "\\t";
        else if (static_cast<unsigned char>(ch) < 0x20) {
            char e[8];
            std::snprintf(e, sizeof e, "\\%03u", static_cast<unsigned>(static_cast<unsigned char>(ch)));
            q += e;
        } else q += ch;
    }
    return q + "\"";
}

// Where a line's # comment starts (outside quotes), else its end.
size_t comment_start(std::string_view s) {
    char q = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (q) {
            if (s[i] == '\\') ++i;
            else if (s[i] == q) q = 0;
        } else if (s[i] == '"' || s[i] == '\'') {
            q = s[i];
        } else if (s[i] == '#') {
            return i;
        }
    }
    return s.size();
}

bool key_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '-'; }

// What one line is.
struct Parsed {
    enum Kind { kBlank, kSetting, kSection, kBad } kind = kBlank;
    std::string key;    // a setting's; a section's name ("profile night")
    std::string value;  // a setting's value as written
    std::string why;    // kBad's, and a section's whose header is not one
};

Parsed parse_line(std::string_view raw) {
    Parsed p;
    const std::string_view t = trim(raw.substr(0, comment_start(raw)));
    if (t.empty()) return p;
    if (t.front() == '[') {
        p.kind = Parsed::kSection;  // (one with no closing ] too: the lines under it are not the section's above)
        if (t.back() != ']') return p.why = "a section with no closing ]", p;
        p.key = std::string(trim(t.substr(1, t.size() - 2)));
        return p;
    }
    size_t n = 0;
    while (n < t.size() && key_char(t[n])) ++n;
    if (!n) return p.kind = Parsed::kBad, p.why = "a line that is not key = value", p;
    size_t i = n;
    skip_space(t, &i);
    if (i >= t.size() || t[i] != '=') return p.kind = Parsed::kBad, p.why = "a line that is not key = value", p;
    p.kind = Parsed::kSetting;
    p.key = std::string(t.substr(0, n));
    p.value = std::string(trim(t.substr(i + 1)));
    return p;
}

}  // namespace

bool lua_literal_parse(std::string_view s, ConfigValue* out, std::string* why) {
    std::string dummy;
    if (!why) why = &dummy;
    s = trim(s);
    *out = ConfigValue{};
    if (s.empty()) return *why = "no value", false;
    if (s == "true" || s == "false") {
        out->kind = ConfigValue::kBool;
        out->flag = s == "true";
        return true;
    }
    if (s.front() == '"' || s.front() == '\'') {
        size_t i = 0;
        if (!read_string(s, &i, &out->text, why)) return false;
        if (i != s.size()) return *why = "more after the string", false;
        out->kind = ConfigValue::kText;
        return true;
    }
    if (s.front() == '{') {
        out->kind = ConfigValue::kList;
        size_t i = 1;
        for (;;) {
            skip_space(s, &i);
            if (i >= s.size()) return *why = "a list with no closing }", false;
            if (s[i] == '}') {
                ++i;
                break;
            }
            if (s[i] != '"' && s[i] != '\'') return *why = "a list's items are strings", false;
            std::string item;
            if (!read_string(s, &i, &item, why)) return false;
            out->list.push_back(std::move(item));
            skip_space(s, &i);
            if (i < s.size() && (s[i] == ',' || s[i] == ';')) ++i;
            else if (i < s.size() && s[i] != '}') return *why = "a list's items are separated by commas", false;
        }
        skip_space(s, &i);
        if (i != s.size()) return *why = "more after the list", false;
        return true;
    }
    const std::string text(s);
    char* end = nullptr;
    const double n = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || *end || !(std::isdigit(static_cast<unsigned char>(text[0])) || text[0] == '-' || text[0] == '.' || text[0] == '+'))
        return *why = "not a value (true, a number, a quoted string or { \"a\", \"b\" })", false;
    out->kind = ConfigValue::kNumber;
    out->number = n;
    return true;
}

std::string lua_literal(const ConfigValue& v) {
    switch (v.kind) {
        case ConfigValue::kBool: return v.flag ? "true" : "false";
        case ConfigValue::kNumber: return number_text(v.number);
        case ConfigValue::kText: return quote_lua(v.text);
        case ConfigValue::kList: {
            std::string out = "{";
            for (size_t i = 0; i < v.list.size(); ++i) out += (i ? ", " : " ") + quote_lua(v.list[i]);
            return out + (v.list.empty() ? "}" : " }");
        }
        default: return {};
    }
}

std::string config_literal(const ConfigValue& v) {
    switch (v.kind) {
        case ConfigValue::kBool: return v.flag ? "true" : "false";
        case ConfigValue::kNumber: {
            char buf[48];
            std::snprintf(buf, sizeof buf, "%.17g", v.number);
            return buf;
        }
        case ConfigValue::kText: return toml_quote(v.text);
        case ConfigValue::kList: {
            std::string out = "[";
            for (size_t i = 0; i < v.list.size(); ++i) out += (i ? ", " : "") + toml_quote(v.list[i]);
            return out + "]";
        }
        default: return {};
    }
}

std::string profile_key_check(std::string_view key) {
    if (key == "theme" || key.starts_with("theme.") || key.starts_with("font.") || key == "look.ui_scale" || key == "look.colour_blind") return {};
    return std::string(key) + ": a profile sets only the theme (theme, theme.dark, theme.light), font.* settings, look.ui_scale and look.colour_blind";
}

int clock_parse(std::string_view s) {
    s = trim(s);
    const size_t colon = s.find(':');
    if (colon == std::string_view::npos || colon == 0 || colon > 2 || s.size() - colon != 3) return -1;
    int h = 0, m = 0;
    for (size_t i = 0; i < colon; ++i) {
        if (!std::isdigit(static_cast<unsigned char>(s[i]))) return -1;
        h = h * 10 + (s[i] - '0');
    }
    for (size_t i = colon + 1; i < s.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(s[i]))) return -1;
        m = m * 10 + (s[i] - '0');
    }
    if (h > 24 || m > 59 || (h == 24 && m)) return -1;
    return h * 60 + m;
}

std::string clock_format(int minutes) {
    char b[16];
    std::snprintf(b, sizeof b, "%02d:%02d", minutes / 60, minutes % 60);
    return b;
}

bool days_parse(const std::vector<std::string>& words, u8* days, std::string* why) {
    static const char* const kNames[] = {"sunday", "monday", "tuesday", "wednesday", "thursday", "friday", "saturday"};
    u8 mask = 0;
    for (const std::string& w : words) {
        const std::string l = str_lower(trim(w));
        if (l == "weekdays") {
            mask |= 0x3e;
            continue;
        }
        if (l == "weekends") {
            mask |= 0x41;
            continue;
        }
        int found = -1;
        for (int d = 0; d < 7 && l.size() >= 3; ++d)
            if (std::string_view(kNames[d]).starts_with(l)) found = d;
        if (found < 0) {
            if (why) *why = "days: \"" + w + "\" is not a day (mon, tuesday, weekdays, weekends)";
            return false;
        }
        mask |= static_cast<u8>(1u << found);
    }
    *days = mask;
    return true;
}

bool profile_same(const SettingsProfile& a, const SettingsProfile& b) {
    return a.name == b.name && a.monitor == b.monitor && a.from == b.from && a.to == b.to && a.days == b.days;
}

namespace {

// theme is theme.dark and theme.light in one.
bool made_by_theme(std::string_view key) { return key == "theme.dark" || key == "theme.light"; }

const char* const kDayWords[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};

}  // namespace

bool profile_sets(const SettingsProfile& p, std::string_view key) {
    return std::ranges::any_of(p.set, [&](const ConfigSetting& s) { return s.key == key || (s.key == "theme" && made_by_theme(key)); });
}

std::string profile_when(const SettingsProfile& p) {
    std::string when;
    const auto add = [&](const std::string& what) { when += (when.empty() ? "" : ", ") + what; };
    if (!p.monitor.empty()) add("on a display matching \"" + p.monitor + "\"");
    if (p.from >= 0 || p.to >= 0) add("from " + (p.from >= 0 ? clock_format(p.from) : "00:00") + " to " + (p.to >= 0 ? clock_format(p.to) : "24:00"));
    if (p.days) {
        std::string days;
        for (int i = 0; i < 7; ++i)
            if (p.days >> i & 1u) days += (days.empty() ? "" : ", ") + std::string(kDayWords[i]);
        add("on " + days);
    }
    return when.empty() ? "always" : when;
}

std::string profile_name_check(std::string_view name) {
    if (trim(name).empty()) return "a profile needs a name";
    for (const char ch : name)
        if (std::string_view("[]#\"'\\").find(ch) != std::string_view::npos || static_cast<unsigned char>(ch) < 0x20) return "a profile's name has none of [ ] # \" ' \\ in it";
    return {};
}

bool times_parse(std::string_view s, int* from, int* to) {
    std::vector<int> got;
    const auto part = [](char c) { return std::isdigit(static_cast<unsigned char>(c)) || c == ':'; };
    for (size_t i = 0; i < s.size();) {
        if (!part(s[i])) {
            ++i;
            continue;
        }
        size_t end = i;
        while (end < s.size() && part(s[end])) ++end;
        got.push_back(clock_parse(s.substr(i, end - i)));
        i = end;
    }
    if (got.size() != 2 || got[0] < 0 || got[1] < 0) return false;
    *from = got[0], *to = got[1];
    return true;
}

OverridesFile overrides_parse(std::string_view text, std::string_view name) {
    OverridesFile f;
    const std::vector<std::string_view> lines = str_lines(text, true);
    SettingsProfile* prof = nullptr;
    bool skipping = false;  // (inside a section that is not a profile's: its lines said once, at its head)
    for (size_t li = 0; li < lines.size(); ++li) {
        const u32 line = static_cast<u32>(li + 1);
        const std::string where = std::string(name) + ":" + std::to_string(line);
        const Parsed p = parse_line(lines[li]);
        auto bad = [&](const std::string& why) { f.errors.push_back(where + ": " + why); };
        switch (p.kind) {
            case Parsed::kBlank: break;
            case Parsed::kBad: bad(p.why); break;
            case Parsed::kSection: {
                prof = nullptr;
                skipping = !p.why.empty();
                if (skipping) {
                    bad(p.why);
                    break;
                }
                std::string_view s = p.key;
                if (!s.starts_with("profile ") || trim(s.substr(8)).empty()) {
                    bad("[" + p.key + "]: the only sections are [profile NAME]");
                    skipping = true;
                    break;
                }
                SettingsProfile np;
                np.name = std::string(trim(s.substr(8)));
                np.where = where;
                np.line = line;
                f.profiles.push_back(std::move(np));
                prof = &f.profiles.back();
                break;
            }
            case Parsed::kSetting: {
                if (skipping) break;
                ConfigValue v;
                std::string why;
                if (!lua_literal_parse(p.value, &v, &why)) {
                    bad(p.key + ": " + why);
                    break;
                }
                if (!prof) {
                    f.settings.push_back({p.key, std::move(v), line});
                    break;
                }
                if (p.key == "monitor") {
                    if (v.kind != ConfigValue::kText) bad("monitor: a display's name in quotes (a glob: \"DELL*\")");
                    else prof->monitor = v.text;
                } else if (p.key == "from" || p.key == "to") {
                    const int m = v.kind == ConfigValue::kText ? clock_parse(v.text) : -1;
                    if (m < 0) bad(p.key + ": a time of day in quotes, \"20:00\"");
                    else (p.key == "from" ? prof->from : prof->to) = m;
                } else if (p.key == "days") {
                    std::vector<std::string> words;
                    if (v.kind == ConfigValue::kList) words = v.list;
                    else if (v.kind == ConfigValue::kText) words = {v.text};
                    if (words.empty() || !days_parse(words, &prof->days, &why)) bad(why.empty() ? "days: { \"mon\", \"fri\" }, \"weekdays\" or \"weekends\"" : why);
                } else if (const std::string no = profile_key_check(p.key); !no.empty()) {
                    bad(no);
                } else {
                    prof->set.push_back({p.key, config_literal(v), where});
                }
                break;
            }
        }
    }
    return f;
}

std::string overrides_set(std::string_view text, std::string_view key, const ConfigValue* v) {
    std::string base(text);
    if (trim(base).empty()) {
        if (!v) return base;
        base = kOverridesHeader;
        base += "\n";
    }
    std::vector<std::string> lines;
    for (std::string_view l : str_lines(base, true)) lines.emplace_back(l);
    const std::string line = v ? std::string(key) + " = " + lua_literal(*v) : std::string();
    size_t section = lines.size();  // the first section's line: settings outside profiles come before it
    for (size_t i = 0; i < lines.size(); ++i)
        if (parse_line(lines[i]).kind == Parsed::kSection) {
            section = i;
            break;
        }
    bool done = false;
    size_t insert = std::string::npos, last_setting = std::string::npos;
    for (size_t i = 0; i < section;) {
        const Parsed p = parse_line(lines[i]);
        if (p.kind != Parsed::kSetting) {
            ++i;
            continue;
        }
        if (p.key == key) {
            if (v && !done) {
                // (A comment after it kept.)
                const size_t c = comment_start(lines[i]);
                lines[i] = line + (c < lines[i].size() ? "  " + lines[i].substr(c) : std::string());
                done = true;
                last_setting = i++;
            } else {  // (taken out, or a later line for it: the one line counts)
                lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(i));
                --section;
            }
            continue;
        }
        if (insert == std::string::npos && p.key > key) insert = i;
        last_setting = i++;
    }
    if (v && !done) {
        size_t at = insert;
        if (at == std::string::npos) {
            if (last_setting != std::string::npos) {
                at = last_setting + 1;
            } else {
                at = section;  // (after the header's comments, one blank line between)
                while (at > 0 && trim(lines[at - 1]).empty()) lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(--at));
                if (at > 0) lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at++), "");
            }
        }
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at), line);
        if (at + 1 < lines.size() && parse_line(lines[at + 1]).kind == Parsed::kSection) lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at + 1), "");
    }
    std::string out;
    for (const std::string& l : lines) out += l + "\n";
    return out;
}

namespace {

// The heading's line (from 1) of the section a profile's `key` is in: of
// several of its name and conditions, the last that sets it; 0 for none.
u32 profile_section(std::string_view text, const SettingsProfile& p, std::string_view key) {
    u32 head = 0;
    bool sets = false;
    for (const SettingsProfile& q : overrides_parse(text).profiles) {
        if (!profile_same(p, q)) continue;
        const bool has = profile_sets(q, key);
        if (has || !sets) head = q.line;
        sets = sets || has;
    }
    return head;
}

}  // namespace

std::string overrides_set_profile(std::string_view text, const SettingsProfile& p, std::string_view key, const ConfigValue* v) {
    std::string base(text);
    const u32 head = profile_section(text, p, key);
    const std::string line = v ? std::string(key) + " = " + lua_literal(*v) : std::string();
    if (!head) {
        if (!v) return base;
        if (trim(base).empty()) base = kOverridesHeader;
        if (!base.ends_with('\n')) base += '\n';
        if (!base.ends_with("\n\n")) base += '\n';
        base += "[profile " + p.name + "]\n";
        if (!p.monitor.empty()) base += "monitor = " + quote_lua(p.monitor) + "\n";
        if (p.from >= 0) base += "from = \"" + clock_format(p.from) + "\"\n";
        if (p.to >= 0) base += "to = \"" + clock_format(p.to) + "\"\n";
        if (p.days) {
            ConfigValue days;
            days.kind = ConfigValue::kList;
            for (int i = 0; i < 7; ++i)
                if (p.days >> i & 1u) days.list.push_back(str_lower(kDayWords[i]));
            base += "days = " + lua_literal(days) + "\n";
        }
        return base + line + "\n";
    }
    std::vector<std::string> lines;
    for (std::string_view l : str_lines(base, true)) lines.emplace_back(l);
    size_t at = lines.size(), last = head - 1, both = 0;  // (the key's line that counts, the section's last setting, its last `theme` line)
    size_t end = head;
    for (; end < lines.size(); ++end) {
        const Parsed l = parse_line(lines[end]);
        if (l.kind == Parsed::kSection) break;
        if (l.kind != Parsed::kSetting) continue;
        last = end;
        if (l.key == key) at = end;
        if (l.key == "theme" && made_by_theme(key)) both = end;
    }
    if (!v && at == lines.size()) return base;
    const bool in_place = v && at < lines.size() && at > both;
    if (in_place) {
        const size_t c = comment_start(lines[at]);
        lines[at] = line + (c < lines[at].size() ? "  " + lines[at].substr(c) : std::string());
    } else if (v) {
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(last + 1), line);
        at = last + 1, ++end;
    }
    for (size_t i = end; i-- > head;)  // (the other lines for it go: one counts)
        if (!(v && i == at) && parse_line(lines[i]).kind == Parsed::kSetting && parse_line(lines[i]).key == key) lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(i));
    std::string out;
    for (const std::string& l : lines) out += l + "\n";
    return out;
}

u32 overrides_line_of_profile(std::string_view text, const SettingsProfile& p, std::string_view key) {
    const u32 head = profile_section(text, p, key);
    if (!head) return 0;
    const std::vector<std::string_view> lines = str_lines(text, true);
    u32 found = head;
    for (size_t i = head; i < lines.size(); ++i) {
        const Parsed l = parse_line(lines[i]);
        if (l.kind == Parsed::kSection) break;
        if (l.kind == Parsed::kSetting && (l.key == key || (l.key == "theme" && made_by_theme(key)))) found = static_cast<u32>(i + 1);
    }
    return found;
}

u32 overrides_line_of(std::string_view text, std::string_view key) {
    const std::vector<std::string_view> lines = str_lines(text, true);
    for (size_t i = 0; i < lines.size(); ++i) {
        const Parsed p = parse_line(lines[i]);
        if (p.kind == Parsed::kSection) break;
        if (p.kind == Parsed::kSetting && p.key == key) return static_cast<u32>(i + 1);
    }
    return 0;
}

}  // namespace blit

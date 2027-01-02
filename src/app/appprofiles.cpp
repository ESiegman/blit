// Theme and font profiles: named sets of theme.* and font.* settings
// (overrides.hpp's SettingsProfile), declared with blit.profile in init.lua or a
// plugin and as [profile NAME] in overrides.conf, each made while its
// conditions hold: the focused window on a display whose name matches, the
// local time inside a window (crossing midnight works), on its days. All
// that apply are made in the order declared (init.lua's, then
// overrides.conf's; a later one wins), over the workspace's settings and
// under the project's (App::all_settings). Which apply is asked again when
// the focused window moves to another display, a display comes or goes,
// another window is focused, and at the next time one might start or stop
// (a timer to that minute, not a look each frame). The matcher itself is
// pure: profilematch.hpp.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "appcommands.hpp"
#include "applsp.hpp"
#include "fsio.hpp"
#include "paths.hpp"
#include "profilematch.hpp"
#include "scripthooks.hpp"
#include "settingdocs.hpp"

namespace blit {

std::vector<SettingsProfile> App::profiles_all() const {
    std::vector<SettingsProfile> all = script_profiles_;
    const auto setups = [&](bool low) {  // (this machine's own under overrides.conf's, a project's over them: as the settings are)
        if (script_)
            for (const ScriptUi::Setup& x : script_->setups)
                if ((x.kind == ScriptUi::Setup::kMachine) == low) all.insert(all.end(), x.profiles.begin(), x.profiles.end());
    };
    setups(true);
    all.insert(all.end(), override_profiles_.begin(), override_profiles_.end());
    setups(false);
    return all;
}

// The display the focused window is on (the split with the keyboard's
// window), by the name the system gives it; "" with no window.
std::string App::profile_display() {
    if (profile_display_faked_) return profile_display_fake_;
    SDL_Window* w = win_;
    if (pane_ && pane_->win != 0)
        if (AppWindow* aw = window_of(pane_->win); aw && aw->sdl) w = aw->sdl;
    if (!w) return {};
    const SDL_DisplayID id = SDL_GetDisplayForWindow(w);
    const char* name = id ? SDL_GetDisplayName(id) : nullptr;
    return name ? name : "";
}

LocalClock App::profile_clock() const {
    if (profile_clock_fake_ >= 0) return {profile_clock_fake_ / 1440 % 7, profile_clock_fake_ % 1440};
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
    ::localtime_r(&t, &tm);
    return {tm.tm_wday, tm.tm_hour * 60 + tm.tm_min};
}

bool App::profiles_check(bool apply) {
    const std::vector<SettingsProfile> all = profiles_all();
    const LocalClock now = profile_clock();
    std::vector<std::string> names;
    std::vector<ConfigSetting> sets;
    if (!all.empty()) {
        const std::string display = profile_display();
        for (const size_t i : profiles_matching(all, display, now)) {
            if (std::ranges::find(names, all[i].name) == names.end()) names.push_back(all[i].name);  // (init.lua's and its section in overrides.conf: one)
            for (const ConfigSetting& s : all[i].set) sets.push_back({s.key, s.value, "profile " + all[i].name});
        }
    }
    // The next minute one might start or stop, to the start of that minute.
    const int minutes = profiles_next_change(all, now);
    if (minutes < 0) {
        profiles_due_ns_ = 0;
    } else {
        int seconds = 0;
        if (profile_clock_fake_ < 0) {
            const std::time_t t = std::time(nullptr);
            std::tm tm{};
            ::localtime_r(&t, &tm);
            seconds = tm.tm_sec;
        }
        profiles_due_ns_ = now_ns() + static_cast<u64>(static_cast<i64>(minutes) * 60 - seconds) * 1'000'000'000ull + 50'000'000ull;
    }
    auto same = [](const std::vector<ConfigSetting>& a, const std::vector<ConfigSetting>& b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i)
            if (a[i].key != b[i].key || a[i].value != b[i].value || a[i].from != b[i].from) return false;
        return true;
    };
    if (names == profiles_active_ && same(sets, profile_settings_)) return false;
    profiles_active_ = std::move(names);
    profile_settings_ = std::move(sets);
    if (apply) {
        apply_config(make_config(all_settings()));
        settings_relay();
        dirty_ = true;
    }
    return true;
}

void App::profiles_tick() {
    if (profiles_due_ns_ && now_ns() >= profiles_due_ns_) profiles_check();
}

int App::profiles_wait_ms() const {
    if (!profiles_due_ns_) return -1;
    const u64 now = now_ns();
    if (profiles_due_ns_ <= now) return 0;
    const u64 ms = (profiles_due_ns_ - now) / 1'000'000 + 1;
    return static_cast<int>(std::min<u64>(ms, 24ull * 3600 * 1000));
}

// blit.profile: checked (a name, what it sets only the theme's and the
// font's, its times), and one of the same name put in its place.
std::string App::profile_add(SettingsProfile p) {
    if (p.name.empty()) return "a profile needs a name";
    if (p.set.empty()) return "profile " + p.name + ": it sets nothing (set = { [\"theme.dark\"] = \"...\" })";
    for (const ConfigSetting& s : p.set) {
        if (std::string no = profile_key_check(s.key); !no.empty()) return "profile " + p.name + ": " + no;
        Config probe = cfg_;
        if (std::string wrong = config_set(probe, {s.key, s.value, "profile " + p.name}); !wrong.empty()) {
            while (wrong.ends_with('\n')) wrong.pop_back();
            return wrong;
        }
    }
    bool replaced = false;
    ScriptUi::Setup* setup = script_ ? script_->setup(std::exchange(script_->setting_by, {})) : nullptr;  // (a setup's: gone with it)
    std::vector<SettingsProfile>& list = setup ? setup->profiles : script_profiles_;
    for (SettingsProfile& q : list)
        if (q.name == p.name) q = p, replaced = true;
    if (!replaced) list.push_back(std::move(p));
    if (!script_ || !script_->starting) profiles_check();  // (while init.lua runs: once it is done, script_start)
    return {};
}

// "Show active profiles": every profile, whether it applies now and why
// not, the display and the time it was asked for.
void App::profiles_show() {
    profiles_check();
    const std::vector<SettingsProfile> all = profiles_all();
    const std::string display = profile_display();
    const LocalClock now = profile_clock();
    static const char* const kDays[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    std::string out = "Theme and font profiles\n\nThe focused window is on " + (display.empty() ? std::string("no display blit can name") : "\"" + display + "\"") + "; it is " +
                      kDays[now.wday] + " " + clock_format(now.minute) + ".\n\n";
    if (all.empty())
        out += "No profiles. Declare one in init.lua, blit.profile{ name = \"night\", from = \"20:00\", to = \"07:00\", set = { [\"theme.dark\"] = \"blit-dark\" } },\nor in overrides.conf under [profile night].\n";
    for (const SettingsProfile& p : all) {
        const bool on = profile_applies(p, display, now);
        out += std::string(on ? "* " : "  ") + p.name + (on ? "  (applies now)" : "") + "  " + p.where + "\n";
        out += "    " + profile_when(p) + "\n";
        for (const ConfigSetting& s : p.set) out += "    " + s.key + " = " + s.value + "\n";
    }
    if (!all.empty()) out += "\nIn Settings each is a row under the theme: Enter there opens the line that declares it.\n";
    text_tab("Profiles", out);
}

// The last that applies and sets it, which is the one that counts; none
// where that is a project's or a session's, whose own files are over
// overrides.conf's profiles.
std::optional<SettingsProfile> App::profile_making(const std::string& key) {
    if (std::ranges::none_of(profile_settings_, [&](const ConfigSetting& s) { return s.key == key || (s.key == "theme" && (key == "theme.dark" || key == "theme.light")); })) return {};
    const std::vector<SettingsProfile> all = profiles_all();
    size_t above = 0;
    if (script_)
        for (const ScriptUi::Setup& x : script_->setups)
            if (x.kind != ScriptUi::Setup::kMachine) above += x.profiles.size();
    std::optional<size_t> last;
    for (const size_t i : profiles_matching(all, profile_display(), profile_clock()))
        if (profile_sets(all[i], key)) last = i;
    return last && *last < all.size() - above ? std::optional(all[*last]) : std::nullopt;
}

void App::profile_open(const SettingsProfile& p) {
    if (p.line) return open_overrides_line(p.line);
    // ("init.lua:12", a file beside it or in the project, or a path.)
    const size_t colon = p.where.rfind(':');
    const std::string file = p.where.substr(0, colon);
    const int line = colon == std::string::npos ? 0 : std::atoi(p.where.c_str() + colon + 1);
    for (const std::string& path : {file == "init.lua" ? init_path_ : from_tilde(file), parent_of(init_path_) + "/" + file, default_workdir() + "/" + file})
        if (path.starts_with('/') && fs_kind(path) == 1) {
            lsp().remember_place();
            OpenAsk ask;
            ask.path = path, ask.line = std::max(line, 1);
            open_place(ask);
            return;
        }
    notify("Profile " + p.name + " is declared in " + p.where + ", which is no file to open here", kWarn);
}

void App::profile_save_ask() {
    const auto named = [this](const std::string& typed) -> std::string {
        SettingsProfile p;
        const size_t a = typed.find_first_not_of(' '), b = typed.find_last_not_of(' ');
        if (a != std::string::npos) p.name = typed.substr(a, b + 1 - a);
        if (const std::string no = profile_name_check(p.name); !no.empty()) return no;
        for (const SettingsProfile& q : profiles_all())
            if (q.name == p.name) return "there is a profile " + p.name + " already (" + q.where + ")";
        const std::string display = profile_display();
        std::vector<std::string> rows;
        if (!display.empty()) rows.push_back("While the window is on this display (" + display + ")");
        rows.push_back("Between two times of day\xE2\x80\xA6");
        rows.push_back("Always");
        find_choose_item("When does " + p.name + " apply", rows, [this, p, display, n = rows.size()](int i) mutable {
            if (i < 0) return;
            const size_t from_end = n - static_cast<size_t>(i);
            if (from_end == 1) return profile_save(p);
            if (from_end == 3) {
                p.monitor = display;
                return profile_save(p);
            }
            find_choose(kFindInput, "From and to, by the clock", "20:00 to 07:00", [this, p](const std::string& times) mutable -> std::string {
                if (!times_parse(times, &p.from, &p.to)) return "two times of day, 20:00 to 07:00";
                profile_save(p);
                return {};
            });
        });
        return {};
    };
    find_choose(kFindInput, "Save this look as a profile, called", "", named, false, AskKeep::kNever);
}

// The themes, the font and its size whatever they are, and the rest a
// profile can set where it is not the default.
void App::profile_save(const SettingsProfile& p) {
    const Config plain = make_config();
    std::vector<std::pair<std::string, ConfigValue>> look;
    for (const SettingPart& part : setting_parts()) {  // (in the settings screen's order)
        const char* const key = part.key;
        if (part.kind != SettingPart::kSet || !profile_key_check(key).empty()) continue;
        ConfigValue v = config_get(cfg_, key);
        const std::string_view k = key;
        if (k == "font.size") v.number = static_cast<double>(pt_);  // (as it is zoomed now)
        if (v.kind == ConfigValue::kNumber) {  // (1.2, not the float nearest to it)
            char digits[48];
            std::snprintf(digits, sizeof digits, "%g", v.number);
            v.number = std::strtod(digits, nullptr);
        }
        if (k == "theme.dark" || k == "theme.light" || k == "font.family" || k == "font.size" || config_literal(v) != config_literal(config_get(plain, key))) look.emplace_back(key, std::move(v));
    }
    if (!overrides_edit("the profile", [&](std::string text) {
            for (const auto& [key, v] : look) text = overrides_set_profile(text, p, key, &v);
            return text;
        }))
        return;
    for (const SettingsProfile& q : override_profiles_)
        if (profile_same(p, q)) notify("This look is saved as the profile " + p.name + " (" + q.where + "): it applies " + profile_when(p));
}

BLIT_COMMANDS(Profiles, 1710) {
    cmds.own("Show active profiles", {}, [this] { profiles_show(); });
    cmds.own("Save this look as a profile\xE2\x80\xA6", {}, [this] { profile_save_ask(); });
}

}  // namespace blit

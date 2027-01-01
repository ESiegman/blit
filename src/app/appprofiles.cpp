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
#include <ctime>
#include <utility>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "appcommands.hpp"
#include "profilematch.hpp"
#include "scripthooks.hpp"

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
            names.push_back(all[i].name);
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
        std::string when;
        if (!p.monitor.empty()) when += "on a display matching \"" + p.monitor + "\"";
        if (p.from >= 0 || p.to >= 0) when += std::string(when.empty() ? "" : ", ") + "from " + (p.from >= 0 ? clock_format(p.from) : "00:00") + " to " + (p.to >= 0 ? clock_format(p.to) : "24:00");
        if (p.days) {
            std::string d;
            for (int i = 0; i < 7; ++i)
                if (p.days >> i & 1u) d += (d.empty() ? "" : ", ") + std::string(kDays[i]).substr(0, 3);
            when += std::string(when.empty() ? "" : ", ") + "on " + d;
        }
        out += "    " + (when.empty() ? std::string("always") : when) + "\n";
        for (const ConfigSetting& s : p.set) out += "    " + s.key + " = " + s.value + "\n";
    }
    text_tab("Profiles", out);
}

BLIT_COMMANDS(Profiles, 1710) {
    cmds.own("Show active profiles", {}, [this] { profiles_show(); });
}

}  // namespace blit

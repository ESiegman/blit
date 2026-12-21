// Which theme and font profiles apply, and when that next changes
// (profilematch.hpp).
#include "profilematch.hpp"

#include <cctype>

namespace blit {

namespace {

char low(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }

bool glob(std::string_view p, std::string_view s) {
    size_t pi = 0, si = 0, star = std::string_view::npos, back = 0;
    while (si < s.size()) {
        if (pi < p.size() && (p[pi] == '?' || (p[pi] != '*' && low(p[pi]) == low(s[si])))) {
            ++pi, ++si;
        } else if (pi < p.size() && p[pi] == '*') {
            star = pi++;
            back = si;
        } else if (star != std::string_view::npos) {
            pi = star + 1;
            si = ++back;
        } else {
            return false;
        }
    }
    while (pi < p.size() && p[pi] == '*') ++pi;
    return pi == p.size();
}

bool timed(const SettingsProfile& p) { return p.from >= 0 || p.to >= 0 || p.days; }

}  // namespace

bool display_match(std::string_view pattern, std::string_view name) { return pattern.empty() || glob(pattern, name); }

bool profile_applies(const SettingsProfile& p, std::string_view display, LocalClock now) {
    if (!display_match(p.monitor, display)) return false;
    const int m = now.minute;
    int day = now.wday;  // the day the window it is in began
    bool in = true;
    if (p.from >= 0 && p.to >= 0) {
        if (p.from < p.to) {
            in = m >= p.from && m < p.to;
        } else if (p.from > p.to) {
            if (m >= p.from) in = true;
            else if (m < p.to) in = true, day = (now.wday + 6) % 7;
            else in = false;
        }
    } else if (p.from >= 0) {
        in = m >= p.from;
    } else if (p.to >= 0) {
        in = m < p.to;
    }
    if (!in) return false;
    return !p.days || (p.days >> day) & 1u;
}

std::vector<size_t> profiles_matching(std::span<const SettingsProfile> profiles, std::string_view display, LocalClock now) {
    std::vector<size_t> out;
    for (size_t i = 0; i < profiles.size(); ++i)
        if (profile_applies(profiles[i], display, now)) out.push_back(i);
    return out;
}

int profiles_next_change(std::span<const SettingsProfile> profiles, LocalClock now) {
    int best = -1;
    auto consider = [&](int at) {
        if (at < 0) return;
        int d = (at % 1440 - now.minute + 1440) % 1440;
        if (d == 0) d = 1440;
        if (best < 0 || d < best) best = d;
    };
    for (const SettingsProfile& p : profiles) {
        if (!timed(p)) continue;
        consider(p.from);
        consider(p.to);
        consider(0);  // (midnight: from alone ends there, to alone starts there, and the day changes)
    }
    return best;
}

}  // namespace blit

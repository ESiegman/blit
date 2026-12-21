#pragma once
// Which theme and font profiles apply (overrides.hpp's SettingsProfile): given the
// name of the display the focused window is on and the local time, every
// profile whose conditions hold, in the order they were declared (a later
// one wins where two set the same thing); and when that can next change.
// Pure: the display's name and the clock are passed in (App reads them:
// appprofiles.cpp). Tested by tests/profilematch_test.cpp.
#include <span>
#include <string_view>
#include <vector>

#include "overrides.hpp"

namespace blit {

struct LocalClock {
    int wday = 0;    // 0 Sunday .. 6 Saturday
    int minute = 0;  // minutes after midnight, 0..1439
};

// A display's name against a profile's monitor: exact, or a glob (* any
// run, ? one character), case ignored; an empty pattern matches any.
bool display_match(std::string_view pattern, std::string_view name);
// Whether its conditions hold. A window that crosses midnight (from 20:00
// to 07:00) counts its morning as the day it began, for `days`; from equal
// to to is the whole day; from alone runs to midnight, to alone from it.
bool profile_applies(const SettingsProfile& p, std::string_view display, LocalClock now);
// The indexes of those that apply, in order.
std::vector<size_t> profiles_matching(std::span<const SettingsProfile> profiles, std::string_view display, LocalClock now);
// Minutes from now until one of them might start or stop applying for the
// time (its from, its to, or midnight for its days), at least 1; -1 when
// none depends on the time.
int profiles_next_change(std::span<const SettingsProfile> profiles, LocalClock now);

}  // namespace blit

#pragma once
// The likeliest action first: where each command of the command search, each
// fix of the fixes menu and each item of a right-click menu goes, and why.
// Plain sums, worked out from what is open and what was picked before (the
// counts of commanduse.hpp, kept on this machine), so the same state always
// gives the same order: how long ago is measured from the last thing picked,
// never from the clock. What is open is said by who has the actions
// (src/app/appactionrank.cpp the commands, applsp.cpp the fixes,
// appplugin.cpp the menus).
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "commanduse.hpp"

namespace blit {

// What an action gains by what is open. A main action (what a board's or a
// design's project is opened for: flashing it) outweighs a command that has
// nothing to do with it picked twice just now, and not one used day after day.
inline constexpr double kFitMain = 4;     // a main action of the kind of project or tab open
inline constexpr double kFitHere = 3;     // for the very thing at the cursor (its problem, the text selected)
inline constexpr double kFitFront = 2;    // for the kind of tab in front
inline constexpr double kFitProject = 1;  // for the kind of project open; again, for the kind of file in front
inline constexpr double kFitNever = -100;  // cannot be done now: last

struct ActionSeen {
    std::string key;      // what it is counted by: a command's title, a menu item's own name
    double fit = 0;       // the sum of the above
    std::string because = {};  // and what they are for, in words ("the project has a microcontroller")
    bool careful = false;  // it can lose something: never put above where it is written
};

struct ActionPlace {
    double points = 0;
    std::string why;  // in words, for the row
};

// Whether an item can lose something (ActionSeen::careful), by its words:
// "Move to Trash", and not one that turns a thing on and off ("Add or remove
// a breakpoint").
bool action_loses(std::string_view label);

// How what was picked before counts.
struct ActionCounts {
    bool lately = true;  // the last few picked gain more, the latest most
    u64 from = 1;        // picked fewer times than this: not yet
};
// The command search's; a menu's, which only moves for what is picked again
// and again, so that a hand that knows it is not misled by one pick.
inline constexpr ActionCounts kCountsSearch{true, 1}, kCountsMenu{false, 3};

std::vector<ActionPlace> action_places(std::span<const ActionSeen> actions, const CommandUses& uses, const ActionCounts& counts);

// The places in order, the most points first, of equals the first given.
std::vector<size_t> action_order(std::span<const ActionPlace> places);
// The same for a menu in groups (group[i]: which of them, from 0): each
// group stays together, in order within, the group with the best first.
std::vector<size_t> action_order(std::span<const ActionPlace> places, std::span<const size_t> group);

// A fix's title without what is particular to one place (names quoted or
// written as code, numbers), so that the same fix elsewhere counts as it:
// "Change 'cuont' to 'count'" is "Change … to …".
std::string fix_shape(std::string_view title);

}  // namespace blit

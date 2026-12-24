#pragma once
// How far a build has got, read from its output: Ninja's "[412/1290]" at
// the start of a line (its NINJA_STATUS as it ships, "[%f/%t] ", which
// cmake --build and meson compile print through), Bazel's "[1,204 / 5,310]", or CMake's Makefiles'
// "[ 42%]". A pure reader (tests/ninjaprogress_test.cpp): the terminal's
// reader thread hands it what came (termtabs.cpp), the Run's state keeps
// the last (builds.cpp), and the status bar's progress says it
// (appstatus.cpp: "build 412/1290").
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

struct BuildSteps {
    u32 done = 0, total = 0;  // Ninja's: the steps finished, and in all (total 0: not said)
    i32 percent = -1;         // CMake's Makefiles': the percent (-1: not said)
    bool any() const { return total > 0 || percent >= 0; }
    bool operator==(const BuildSteps&) const = default;
};

// The progress a line starts with (after the escape sequences a smart
// terminal's redraw puts first), or false.
bool build_steps_line(std::string_view line, BuildSteps* out);

// The last progress in a piece of output, its lines ended by '\n' or '\r'
// (Ninja on a terminal redraws one line with '\r'); a line not ended yet
// counts only once its "[...]" is whole. False if there is none.
bool build_steps_scan(std::string_view text, BuildSteps* out);

// What of `text` to keep for the next piece (the line not ended yet, at
// most 128 bytes): its "[41" may be finished there.
std::string_view build_steps_tail(std::string_view text);

// In words: "412/1290", or "42%"; "" with neither.
std::string build_steps_words(const BuildSteps& s);

}  // namespace blit

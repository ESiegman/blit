#pragma once
// A profile (profile.hpp) written for other viewers ("Export the
// profile…"): speedscope's JSON (its file format's schema:
// https://www.speedscope.app/file-format-schema.json), and collapsed
// stacks, Brendan Gregg's folded format, which flamegraph.pl, inferno and
// speedscope read. profread.hpp reads both back.
#include <string>

namespace blit {

struct Profile;

// Each thread a sampled profile, the heaviest first: its samples in the order
// they came where the profile has them all, else its call tree's.
std::string profile_speedscope(const Profile& p);
// "outer;inner;leaf 12" a line, a line for each place of the call tree (every
// thread's together) that has weight of its own.
std::string profile_collapsed(const Profile& p);
// Which of the two a file's name asks for: speedscope's for .json, else collapsed stacks.
std::string profile_exported(const Profile& p, const std::string& name);

}  // namespace blit

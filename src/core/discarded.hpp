#pragma once
// Text brought back after a crash that was then discarded (apprecovery.hpp's
// review), kept for a while in case that was wrong: a file each in a folder
// of blit's own, its first line saying when it was and what file it is of,
// the whole text as it was brought back after it. What is older than
// kDiscardedDays goes, and the oldest where all of it is more than
// kDiscardedMost bytes.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

constexpr i64 kDiscardedDays = 30;
constexpr u64 kDiscardedMost = 512u << 20;

struct DiscardedText {
    std::string name;  // its file, in the folder
    std::string path;  // the file it is of
    i64 when = 0;      // (seconds since 1970)
    u64 size = 0;      // the text's bytes
};

// One kept, and what has been there too long taken away (never this one);
// *name: its file. False: it could not be, and why.
bool discarded_keep(const std::string& folder, const std::string& path, std::string_view text, i64 now, std::string* name, std::string* why, u64 most = kDiscardedMost);
// Those kept, the newest first; those too old at `now` are not among them.
std::vector<DiscardedText> discarded_list(const std::string& folder, i64 now);
bool discarded_read(const std::string& folder, const std::string& name, std::string* text, std::string* why);
void discarded_drop(const std::string& folder, const std::string& name);

}  // namespace blit

#pragma once
// Whether blit's own configuration is committed and pushed, where it is
// kept in a git repository (dotfiles): what git's status of its folder
// says, in the status bar's few words and in a sentence. Made from a
// status already read (tests/configsync_test.cpp); appconfigsync.cpp runs
// git, and never fetches: ahead and behind are from the upstream as it was
// last fetched here.
#include <string>

#include "common.hpp"

namespace blit {

struct GitStatus;

struct ConfigSync {
    bool repo = false;     // the configuration is in a repository
    std::string root;      // that repository's top
    std::string branch;    // "": none is checked out
    std::string upstream;  // the branch it follows ("": none)
    bool compared = false; // that branch is known here: ahead and behind say something
    int ahead = 0, behind = 0;
    size_t changed = 0;    // the configuration's files that are not as committed, or are new
    bool operator==(const ConfigSync&) const = default;
};

// Of `st`, a status limited to the configuration's folder, in the
// repository at `root`.
ConfigSync config_sync_of(const GitStatus& st, const std::string& root);

// "config: 2 changed ↑1 ↓3", "config: in sync", "config: committed" (there
// is nothing to compare with); "" outside a repository. `arrows`: the font
// has them (else "1 to push, 3 to pull").
std::string config_sync_word(const ConfigSync& s, bool arrows);
// The whole of it, in sentences (`root`: as it is to be shown).
std::string config_sync_said(const ConfigSync& s, const std::string& root);

}  // namespace blit

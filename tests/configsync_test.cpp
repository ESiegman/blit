// blit's configuration in a git repository, in words (configsync.hpp):
// changes, ahead and behind, and nothing claimed about an upstream that is
// not there.
#include <cstdio>
#include <string>

#include "configsync.hpp"
#include "git.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static ConfigSync made(size_t changed, const char* branch, const char* upstream, bool compared, int ahead, int behind) {
    GitStatus st;
    st.repo = true;
    st.branch = branch;
    st.upstream = upstream;
    st.compared = compared;
    st.ahead = ahead, st.behind = behind;
    st.entries.resize(changed);
    return config_sync_of(st, "/home/me/dotfiles");
}

int main() {
    const std::string at = "blit's configuration is in ~/dotfiles (main): ";
    auto said = [](const ConfigSync& s) { return config_sync_said(s, "~/dotfiles"); };

    check("no repository", config_sync_word(config_sync_of({}, "/x"), true), "");
    check("no repository, said", said({}), "blit's configuration is not in a git repository");

    const ConfigSync level = made(0, "main", "origin/main", true, 0, 0);
    check("level", config_sync_word(level, true), "config: in sync");
    check("level, said", said(level), at + "everything is committed, level with origin/main (as last fetched)");

    const ConfigSync all = made(2, "main", "origin/main", true, 1, 3);
    check("all of it", config_sync_word(all, true), "config: 2 changed \xE2\x86\x91" "1 \xE2\x86\x93" "3");
    check("without arrows", config_sync_word(all, false), "config: 2 changed, 1 to push, 3 to pull");
    check("all of it, said", said(all), at + "2 files are not committed, 1 commit to push to origin/main, 3 commits to pull (as last fetched)");

    const ConfigSync behind = made(0, "main", "origin/main", true, 0, 1);
    check("behind", config_sync_word(behind, false), "config: 1 to pull");
    check("behind, said", said(behind), at + "everything is committed, 1 commit to pull from origin/main (as last fetched)");

    const ConfigSync alone = made(0, "main", "", false, 0, 0);
    check("no upstream: not called in sync", config_sync_word(alone, true), "config: committed");
    check("no upstream, said", said(alone), at + "everything is committed. main follows no branch on a server, so there is nothing to compare it with");
    check("no upstream, changed", config_sync_word(made(1, "main", "", false, 0, 0), true), "config: 1 changed");

    const ConfigSync gone = made(1, "main", "origin/main", false, 0, 0);
    check("an upstream not here", config_sync_word(gone, true), "config: 1 changed");
    check("an upstream not here, said", said(gone), at + "1 file is not committed. origin/main, which it follows, is not known here: fetch it to compare");

    check("no branch", said(made(0, "", "", false, 0, 0)), "blit's configuration is in ~/dotfiles (no branch checked out): everything is committed");
    if (!failed) std::printf("configsync: ok\n");
    return failed ? 1 : 0;
}

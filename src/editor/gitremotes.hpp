#pragma once
// A repository's remotes, as `git remote -v` and `jj git remote list` print
// them, and the words that add one, rename it, change its address or take
// it out, in Git and in Jujutsu ("Git: Remotes…", src/app/appgitremotes.cpp).
#include <string>
#include <string_view>
#include <vector>

#include "vcs.hpp"

namespace blit {

struct GitRemote {
    std::string name, address;
    std::string pushes;  // where a push goes, when it is another address ("": the same)
};
std::vector<GitRemote> git_remotes_read(std::string_view said);

// Whether git takes it for a remote's name.
bool git_remote_name_ok(std::string_view name);

// The name a new one is offered: the first of origin and upstream that is
// not taken ("": both are).
std::string git_remote_name_new(const std::vector<GitRemote>& have);

enum class RemoteChange : u8 { kAdd, kRename, kAddress, kRemove };
VcsWords git_remotes_words(VcsKind kind);
// (to: the address, or for kRename the new name; none for kRemove)
VcsWords git_remote_words(VcsKind kind, RemoteChange change, const std::string& name, const std::string& to = {});
VcsWords git_remote_fetch_words(VcsKind kind, const std::string& name);

}  // namespace blit

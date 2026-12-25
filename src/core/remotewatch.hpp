#pragma once
// A folder on another machine watched for what changes in it, as watch.hpp
// watches one here: by blit's agent there (inotify: kWatch, from an agent of
// level 8), else, where it cannot (an older agent, one on a Mac, a machine
// out of inotify's watches), by looking at the folders and files asked for
// every few seconds (what a folder holds, through kSnapshot; a file's time,
// and from an older agent a folder's, through kStat), on a thread of its own.
// Either way it tells only of what has changed. Paths as blit has them
// ("ssh://host/path"). The watch is asked for again each time the
// connection is made again (the agent forgets it with the connection).
#include <functional>
#include <memory>
#include <set>
#include <string>

#include "common.hpp"
#include "dirchanges.hpp"

namespace blit {

class RemoteWatch {
public:
    RemoteWatch();
    ~RemoteWatch();
    RemoteWatch(const RemoteWatch&) = delete;
    RemoteWatch& operator=(const RemoteWatch&) = delete;

    void set_notify(std::function<void()> fn);
    // How often what is watched is looked at where the agent cannot watch.
    void set_poll_ms(u32 ms);
    // The top folder (another stops the last); empty: none.
    void watch(const std::string& root);
    const std::string& root() const;
    // A folder under it, as the tree reads it; a file, heard as it is written
    // (an open file's), told as its folder.
    void add(const std::string& dir);
    void file(const std::string& path);
    // These files, and no other that file() asked for before (an agent
    // that watches one goes on until the connection ends: it has no word
    // for it, and what it then says of the folder is the caller's to weigh).
    void only_files(const std::set<std::string>& paths);
    // What changed since last time (as DirWatch's).
    DirChanges take();
    // Whether it is looked at, not watched: what changed before the first look is not told.
    bool looks() const;
    // How it is watched, for the tests: "by the agent", "looked at every N
    // ms", or "" (nothing watched, or no connection yet).
    std::string how() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace blit

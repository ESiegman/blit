#pragma once
// Folders watched for what changes in them on disk (another program, git,
// a build): FSEvents on a Mac, everything under the top folder; inotify on
// Linux, each folder added as it is read (and let go of once it has gone or
// moved). What changed is told as the folders it changed in, gathered on
// the watcher's thread (set_notify says there is something) and taken with
// take().
//
// On Linux some folders are looked at every few seconds instead (polled):
// those on a network or FUSE file system (NFS, SMB, sshfs, 9p), where
// inotify hears only what this machine does there; and, once the system's
// limit on inotify's watches is reached (fs.inotify.max_user_watches), each
// folder added after (warning() says so, once). A Mac's on a network's file
// system are looked at too, beside what FSEvents tells of them.
#include <cstddef>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "dirchanges.hpp"

namespace blit {

class DirWatch {
public:
    DirWatch();
    ~DirWatch();
    DirWatch(const DirWatch&) = delete;
    DirWatch& operator=(const DirWatch&) = delete;

    void set_notify(std::function<void()> fn);
    // The top folder (another stops the last); empty: none.
    void watch(const std::string& root);
    const std::string& root() const;
    // A folder under it, as it is read (Linux: each is watched by itself; a
    // Mac's watch covers it already, but for one polled).
    void add(const std::string& dir);
    // A file under it heard as it is written, not only once it is closed
    // (a dump a simulation is still writing): told as its folder. (Linux:
    // inotify's IN_MODIFY on the file itself, which the folders' watches
    // leave out; a Mac's watch hears it already.) Until it goes or is put
    // in the place of, when it is to be asked for again. (With no top
    // folder too: an open file outside any project.)
    void file(const std::string& path);
    // These files, and no other that file() asked for before.
    void only_files(const std::set<std::string>& paths);
    // What changed since last time (each folder once): the folders
    // something changed in, and those that it and every folder under it are
    // to be looked at again (the system lost track of what changed there:
    // FSEvents dropped some, inotify's queue overflowed).
    using Changed = DirChanges;  // (dirchanges.hpp)
    Changed take();
    // For the tests: fn run while what is heard is held back (inotify's
    // queue may overflow meanwhile).
    void held(const std::function<void()>& fn);
    // Which folders are polled: kPollNever (inotify's, or none), kPollNetwork
    // (those on a network or FUSE file system), kPollAlways; and how often.
    // (Before watch(): it decides as each folder is added.)
    enum Poll : int { kPollNever = 0, kPollNetwork = 1, kPollAlways = 2 };
    void set_poll(int mode, int ms);
    // Why some folders are polled, once (the limit on inotify's watches
    // reached, inotify not to be had); empty: nothing new to say.
    std::string warning();
    size_t polled() const;  // how many folders and files are (tests, --doctor)

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace blit

#pragma once
// A file or a folder watched for a script (blit.fs.watch and
// blit.async.file, luaapi_async.cpp): what was made, changed or taken away
// there, on this machine or another (ssh://host/...). It need not be there
// yet. The system's watcher says that something happened (watch.hpp,
// remotewatch.hpp), what it was is seen by looking (filewatch.hpp, or the
// file itself), all on a thread of the watch's own. Changes are gathered
// until a moment has passed with no more of them, so a file being written
// is told of once.
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "common.hpp"
#include "filewatch.hpp"

namespace blit {

struct PathWatchSpec {
    std::string path;        // whole
    bool recursive = false;  // a folder's folders too (100,000 files and folders at most; not .git)
    bool ready = false;      // told once: that it is there, and has not changed for quiet_ms
    u32 quiet_ms = 50;
    std::vector<std::string> skip;  // (recursive) folders left out by their names, wherever they are (node_modules)
    std::function<void()> notify;  // something is new (on the watch's thread; again once take or news was asked)
};

class PathWatch {
public:
    explicit PathWatch(PathWatchSpec spec);
    ~PathWatch();  // (never waits: the thread ends by itself)
    PathWatch(const PathWatch&) = delete;
    PathWatch& operator=(const PathWatch&) = delete;

    // What has changed since the last take.
    std::vector<FileChange> take();
    // Something new since this last said so.
    bool news();
    // It has seen what is there: what changes from now on is told of.
    bool watching() const;

private:
    struct Shared;
    std::shared_ptr<Shared> s_;
};

}  // namespace blit

#pragma once
// What changed in a folder watched (DirWatch::take, watch.hpp; and
// RemoteWatch's, remotewatch.hpp, which is in a library below the
// editor's watcher and needs only this).
#include <string>
#include <vector>

namespace blit {

// The folders something changed in, and those that they and every folder
// under them are to be looked at again (the system lost track of what
// changed there).
struct DirChanges {
    std::vector<std::string> dirs, trees;
};

}  // namespace blit

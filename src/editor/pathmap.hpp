#pragma once
// Paths printed somewhere else mapped to the project's files: a build run
// in a container (/workspace/src/a.cpp), CI's log (/home/runner/work/x/x/
// src/a.cpp), a program built on another machine (/build/src/a.cpp) name
// files that are not here. A file:line link that names one (a terminal's,
// the build's output, the Problems tab, gF in the text) and the debugger's
// stopped frames are looked for as the map says, then by leaving off the
// path's leading folders one by one until what is left names a file in
// the project (paths.map, paths.auto).
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace blit {

using PathMap = std::vector<std::pair<std::string, std::string>>;  // a prefix printed, and the folder it is (from the project's when not whole)

// The file `path` is in the project at `root`, by the map (the longest
// prefix first, at a folder's edge) and then, if `guess`, by its leading
// folders left off (keeping two parts at least: a folder and the name);
// `there` says whether a path names a file. "" if none does. The prefix
// that did it, and the folder it stands for, in *from and *to (a guess:
// what was left off, and the root), for remembering.
std::string path_remap(std::string_view path, const std::string& root, const PathMap& map, bool guess, const std::function<bool(const std::string&)>& there,
                       std::string* from = nullptr, std::string* to = nullptr);

// The prefixes a path printed and the file chosen for it share no more of:
// for /build/src/net/a.cpp chosen as /home/me/proj/src/net/a.cpp, /build to
// /home/me/proj. False when their last parts differ (not the same file's name).
bool path_pair(std::string_view printed, std::string_view chosen, std::string* from, std::string* to);

}  // namespace blit

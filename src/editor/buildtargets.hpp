#pragma once
// A build folder's targets, whichever system made it: CMake's as its file
// API says them (cmakeproj.hpp), Meson's as its introspection files do; which
// of them a file is built into; and Meson's commands with the build type and
// the target chosen in the Build tab. Only reading here: builds.cpp runs.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct CmakeModel;

struct BuildTarget {
    std::string name;                   // as the build is asked for it (Meson's "./app", "sub/app" where two have its name)
    std::string kind;                   // "executable", "static library", in words
    std::vector<std::string> compiled;  // whole paths of the sources it compiles
    std::vector<std::string> listed;    // and of the others it names (headers)
};

// CMake's, those a build can be asked for.
std::vector<BuildTarget> cmake_build_targets(const CmakeModel& m);
// Meson's, from meson-info/intro-targets.json's text; `build` is the build
// folder's whole path as Meson has it.
std::vector<BuildTarget> meson_build_targets(std::string_view json, std::string_view build);

// The targets a file is built into: those that compile it or name it. One
// that none does (a header, most often) is taken with the source of its name:
// the one beside it, else any (*by, that source; "" where the file itself
// is named). None: empty.
std::vector<BuildTarget> targets_of_file(const std::vector<BuildTarget>& targets, std::string_view file, std::string* by);

// The build types Meson has (--buildtype), "" first: the project's own.
const std::vector<std::string>& meson_types();
// A Meson task's command with these ("": not said): a set up given
// --buildtype, a build folder that is there told it before it is built or
// tested, a compile given the target. A clean is of the whole folder.
std::string with_meson(std::string cmd, const std::string& type, const std::string& target);
// The build folder a task's command builds ("cmake --build DIR",
// "meson compile -C DIR"), as written, its quotes taken off; "" for none.
std::string build_dir_named(std::string_view cmd);

}  // namespace blit

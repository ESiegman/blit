#pragma once
// A CMake build folder as CMake's file API describes it: what blit asks
// for (a query of its own in the folder, answered at each configure), and
// what the answer says: its build type and generator, its targets (each
// one's kind, its files on disk, its sources and how each is compiled) and
// the compilers. From those, the project's active configuration drives
// clangd, the tests, the assembly view, Run and the Target row
// (appcmake.cpp).
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct CmakeTarget {
    std::string name, type;               // type: EXECUTABLE, STATIC_LIBRARY, SHARED_LIBRARY, MODULE_LIBRARY, OBJECT_LIBRARY, INTERFACE_LIBRARY, UTILITY
    std::vector<std::string> artifacts;   // whole paths of what it makes (an executable's program)
    std::vector<std::string> sources;     // whole paths of its sources compiled
    std::vector<std::string> others;      // and of what it names and does not compile: headers (not what the build itself makes)
    std::vector<std::string> commands;    // each source's command (a shell line), as compile_commands.json has it
    std::string folder{};                 // the whole path of the folder whose CMakeLists.txt makes it
    std::vector<std::string> needs{};     // the names of the targets built before it
};

struct CmakeModel {
    std::string source, build;            // the project's top folder and the build folder (whole paths)
    std::string build_type, generator;    // from its cache: CMAKE_BUILD_TYPE (as configured), CMAKE_GENERATOR
    std::vector<CmakeTarget> targets;
    std::map<std::string, std::string> compilers;  // language (C, CXX, CUDA, HIP, ...) -> the compiler's whole path
};

// The query blit leaves in a build folder (.cmake/api/v1/query/client-blit/
// query.json), so that the next configure answers it. False, with why, if
// it cannot be written.
bool cmake_query(const std::string& build, std::string* why);

// The latest answer in a build folder; false (with why) if there is none
// yet (configured before the query was there: configure again).
bool cmake_read(const std::string& build, CmakeModel* out, std::string* why);

// The project's programs among them, by name: its executables, those that
// others are built with (a generator) last. One made by a project outside it
// (the Pico SDK's boot stage 2, bs2_default; what FetchContent fetched) is
// none of them, unless there is nothing else.
std::vector<const CmakeTarget*> cmake_programs(const CmakeModel& m);

// A compile_commands.json from the model (a command for each source of each
// target), for a folder configured without CMAKE_EXPORT_COMPILE_COMMANDS.
std::string cmake_compile_db(const CmakeModel& m);

// A project's active build folder (as chosen, relative to its folder, or a
// whole path), kept in blit's cache; "" for none. From any thread
// (appcmake.cpp).
std::string cmake_active(const std::string& root);
void cmake_active_set(const std::string& root, const std::string& dir);
// The Build tab's choices for a project, kept as its active folder is:
// "type" (the build type), "target", "options" (-D... given to a configure).
std::string cmake_choice(const std::string& root, const std::string& what);
void cmake_choice_set(const std::string& root, const std::string& what, const std::string& value);
std::string cmake_active_build(const std::string& root);  // (its whole path)
// The build folder whose executables Run offers (its whole path): the
// active one, else "build" when no configuration is chosen and the project
// has no presets; "" for none.
std::string cmake_run_build(const std::string& root);
// The folder of the compile_commands.json clangd is given for the project:
// the active folder's own, else one written from CMake's answer into blit's
// cache; "" for none. And the compilers it was made with (appcmake.cpp).
std::string cmake_compile_db_dir(const std::string& root, std::vector<std::string>* compilers);

// The configure presets `cmake --list-presets` prints (its conditions
// applied, its includes read): each name.
std::vector<std::string> cmake_listed_presets(std::string_view printed);

// A build folder's targets, "all" first, from what build_option's command
// printed: CMake's help, then a form feed and (with Ninja) Ninja's own list
// of what it makes. `said`: the help printed anything.
std::vector<std::string> cmake_targets(std::string_view out, bool* said);

}  // namespace blit

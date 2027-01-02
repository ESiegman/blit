#pragma once
// A project's Spack environment: the folder's own spack.yaml, or one of
// Spack's by name, activated for all that blit starts for the project (its
// builds, runs, tests and terminals, its language servers, its debugger),
// as projenv.hpp's asking shell runs it; and the Build tab's tasks for a
// folder with a spack.yaml. Shell text and what Spack prints, read; nothing
// is run here.
#include <string>
#include <string_view>
#include <vector>

#include "build.hpp"
#include "fsio.hpp"

namespace blit {

// What a project's choice is (the rest: an environment's name).
inline constexpr const char* kSpackOwn = "";       // the folder's own spack.yaml, where it has one
inline constexpr const char* kSpackNone = "none";  // no environment, though it has one

// What the setup says first where there is no Spack (the app says it as of
// any program not installed, with Install: missing.hpp).
inline constexpr std::string_view kSpackMissing = "Spack was not found: ";

// Shell words that put `spack` on the PATH where it is not: from SPACK_ROOT,
// else where a clone of it usually is. (Its shell support need not be set up,
// and where it is, the function it makes is no program.)
std::string spack_find_sh();
// The lines that activate one in the shell that reads them, in the project's
// folder: "" for the folder's own (nothing done where it has no spack.yaml),
// else the name of one of Spack's. The packages of one with no view are
// loaded one by one. What went wrong is printed as "blit-env-said:WORDS".
std::string spack_activate_sh(std::string_view name);

// `spack env list`'s names.
std::vector<std::string> spack_env_names(std::string_view printed);

// The Build tab's tasks, added to `out` if root has a spack.yaml (true).
bool find_spack(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out);

}  // namespace blit

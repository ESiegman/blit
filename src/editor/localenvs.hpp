#pragma once
// The Linux environments on a machine beside its containers, for the
// containers tab (appcontainers.cpp): Distrobox's boxes, Lima's virtual
// machines, OrbStack's machines, and the Nix shells the folder open brings.
// Each kind is a row of a table (localenvs.cpp): how its own tool lists
// them, how what it says is read, and the tool's words that start one, stop
// it, remove it. A command is run in one through hops.hpp's kind of the same
// scheme, whose paths ("lima://NAME/path") open it as a folder.
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "containers.hpp"

namespace blit {

struct LocalEnvKind {
    std::string_view scheme;  // hops.hpp's
    const char* title;        // "Lima virtual machines"
    const char* tool;         // as a person knows it, where it is not installed: "Lima"
    // Run by sh with "$p" the tool and $1 the folder open ("": none): what it
    // prints is `read`.
    const char* list;
    std::vector<ContainerRow> (*read)(std::string_view out) = nullptr;
    bool enters_stopped = false;  // being let into one that is stopped starts it
    // The tool's arguments for the one named (none: it has no such thing).
    using Words = std::vector<std::string>;
    Words (*shell)(const std::string& name) = nullptr;
    Words (*start)(const std::string& name) = nullptr;
    Words (*stop)(const std::string& name) = nullptr;
    Words (*remove)(const std::string& name) = nullptr;
    Words (*inspect)(const std::string& name) = nullptr;  // (what it prints is JSON)
};

std::span<const LocalEnvKind> local_env_kinds();
const LocalEnvKind* local_env_kind(std::string_view scheme);

// What sh runs on the machine to list a kind's, and what it said, read.
std::vector<std::string> local_env_list(const LocalEnvKind& kind, const std::string& folder);
struct LocalEnvs {
    bool missing = false;            // its tool is not installed there
    std::string why;                 // why it could not be listed
    std::vector<ContainerRow> rows;  // kEnv's
};
LocalEnvs local_envs_read(const LocalEnvKind& kind, int code, std::string_view out, std::string_view err);

// The folder to open in one: asked in it, the folder open here where it is
// there at the same path, else its home.
std::vector<std::string> local_env_place(const std::string& folder);
std::string local_env_place_read(std::string_view out);  // ("": it did not say)

}  // namespace blit

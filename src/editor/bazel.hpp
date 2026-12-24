#pragma once
// A Bazel workspace: the targets its BUILD files write out, read as text
// (no Bazel run), the Build tab's tasks for them, each native program a run
// that F5 debugs, and a compile_commands.json made from what Bazel says it
// would run (bazel aquery), which Bazel writes none of itself. Its tests are
// bazeltests.hpp's.
#include <string>
#include <string_view>
#include <vector>

#include "build.hpp"
#include "fsio.hpp"

namespace blit {

// A target as a BUILD file writes it: `kind(name = "...", ...)`. One a macro
// or a comprehension makes is not there (its name is not written).
struct BazelTarget {
    std::string kind, name;
    std::vector<std::string> args;  // its args, where they are plain strings
    std::vector<std::string> tags;
    u32 line = 0;                   // where the call begins, from 0
    bool shared = false;            // linkshared: a library, though a cc_binary
};
std::vector<BazelTarget> bazel_targets(std::string_view build_file);

// "//src:app"; "//:app" for the workspace's own folder. `package`: from the workspace.
std::string bazel_label(std::string_view package, std::string_view name);
// A label as Bazel may write it ("@@//src:app", "@//src:app"), as blit does: "//src:app".
std::string bazel_label_of(std::string_view label);

// Whether a folder with these files is a workspace's (MODULE.bazel,
// WORKSPACE.bazel, WORKSPACE); the files that say so, and whether one so named
// (a file's own name) is Bazel's, which its targets are read from.
bool bazel_workspace(const std::vector<FsEntry>& files);
bool bazel_workspace(const std::string& root);
bool bazel_file(std::string_view name);
// Whether Bazel made this program and it is named where it is made, in a
// folder of its build's own (bazel-out/k8-dbg), not through bazel-bin, which
// is whichever build was last.
bool bazel_built_apart(const std::string& root, const std::string& program);

// The Build tab's tasks, added to `out` if root is a workspace (true).
bool find_bazel(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out);

// The shell command that says what compiles each source (`bazel info`, then
// `bazel aquery`; nothing is built), and what it printed as a
// compile_commands.json for the workspace at `root`: each source file of the
// workspace's own (and what it generates) once, as it is built for the
// program rather than for a tool of the build's; paths into Bazel's own
// folders whole, its wrapper of the compiler and what only its sandbox knows
// left out. "", and why, if there is none in it.
std::string bazel_compile_db_command();
std::string bazel_compile_db(std::string_view printed, const std::string& root, std::string* why);
// Where blit keeps the one it made of a workspace (a folder in its cache).
std::string bazel_db_dir(const std::string& root);
// The same, "" where there is none: not a workspace, not made yet, or the
// workspace has a compile_commands.json of its own.
std::string bazel_db_made(const std::string& root);

}  // namespace blit

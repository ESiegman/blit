#pragma once
// A project's environment: what its folder adds to a login shell there, on
// the machine the folder is on, so that a language server, the debugger and
// the kernel started for it find what a terminal there would (the account's
// startup files are blit's already, loginpath.hpp). The folder's own:
//   - .blit/env, sourced (a shell snippet the user writes: `module load`
//     lines, exports);
//   - direnv's .envrc, as direnv allows it (`direnv allow` is its trust);
//   - mise's tools and variables, as mise trusts its file.
// Asked once a folder, by `$SHELL -lc` on a worker (on another machine,
// through blit's agent there), and kept; asked again after forget().
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace blit {

struct ProjectEnv {
    bool ready = false;              // asked and answered (or given up on: see error)
    std::vector<std::string> vars;   // "NAME=value": what the folder adds to a login shell there (a PATH it puts folders around: those around blit's own)
    std::vector<std::string> all;    // what starts there has, with those over it (for $VAR in run.json)
    std::vector<std::string> path;   // the folders it puts on the PATH, its own choices for the project (project_env_overlay) with them
    std::string error;               // why it could not be asked ("" if it was)
};

// The folder a folder's environment is asked for: the nearest one up with
// .blit, .envrc, mise's file or .git (each project's folder one answer),
// else the folder itself. On another machine, the folder as given.
std::string project_env_root(const std::string& dir);

// The environment of the project `dir` is in (a folder here, or
// remote_prefix(host) + a path there); asked now if it has not been. Until
// it has come, ready is false; past `wait_ms` since it was asked it is
// given as ready, empty, so that what waits for it does not wait for ever.
ProjectEnv project_env(const std::string& dir, unsigned wait_ms = 3000);
void project_env_forget(const std::string& dir);
// Variables blit itself sets for a project (its ROCm, its GPUs: appgpukit.cpp),
// laid over what its folder sets, by the project's folder (project_env_root's):
// "NAME=value", or "NAME^=value" for folders put before the variable's own.
void project_env_overlay(std::function<std::vector<std::string>(const std::string& root)> fn);   // (asked again next time: its files have changed)
void project_env_notify(std::function<void()> fn);  // called (on a worker) when one has come

// A variable's value in vars (or all), else "", and whether it is there.
bool project_env_get(const std::vector<std::string>& vars, std::string_view name, std::string* value);

// $NAME and ${NAME} in text, from `vars`, then (if `own`) blit's own
// environment; one in neither is left as it is written. $$ is a $.
std::string project_env_expand(std::string_view text, const std::vector<std::string>& vars, bool own);

// "export NAME='value'; " for each, for a shell line that starts something.
std::string project_env_exports(const std::vector<std::string>& vars);

// A .env file's variables ("NAME=value"), as dotenv reads one: a line
// each, `export ` before it allowed, # comments, values bare (a comment
// after a blank left off), in '...' (as they are) or "..." (\n, \t, \" and
// \\, and over several lines); $NAME and ${NAME} in a bare or "..." value
// from those before it, then `outer`. Lines it cannot read are skipped.
std::vector<std::string> dotenv_parse(std::string_view text, const std::vector<std::string>& outer = {});

// The tests': the project's variables, sorted, " | " between them.
std::string project_env_dump(const std::string& dir);

}  // namespace blit

#pragma once
// A project's environment: what its folder adds to a login shell there, on
// the machine the folder is on, so that a language server, the debugger and
// the kernel started for it find what a terminal there would (the account's
// startup files are blit's already, loginpath.hpp). The folder's own:
//   - .blit/env, sourced (a shell snippet the user writes: `module load`
//     lines, exports);
//   - what a feature has the shell run there (project_env_setup): its Spack
//     environment's activation (spack.hpp);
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
    std::vector<std::string> said;   // what its setup had to say ("Spack was not found ..."), a line each
    std::string error;               // why there is none, or none yet ("" if it was asked and answered)
};

// The folder a folder's environment is asked for: the nearest one up with
// .blit, .envrc, mise's file, spack.yaml or .git (each project's folder one answer),
// else the folder itself. On another machine, the folder as given.
std::string project_env_root(const std::string& dir);

// The environment of the project `dir` is in (a folder here, or
// remote_prefix(host) + a path there); asked now if it has not been. Until
// it has come, ready is false; past `wait_ms` since it was asked it is
// given as ready, empty, so that what waits for it does not wait for ever
// (`error` says so: what was started without it may be started again once
// it has come). One that could not be asked is asked again, a while later
// each time, as it is wanted.
ProjectEnv project_env(const std::string& dir, unsigned wait_ms = 3000);
void project_env_forget(const std::string& dir);
// Variables blit itself sets for a project (its ROCm, its GPUs: appgpukit.cpp),
// laid over what its folder sets, by the project's folder (project_env_root's):
// "NAME=value", or "NAME^=value" for folders put before the variable's own.
void project_env_overlay(std::function<std::vector<std::string>(const std::string& root)> fn);   // (asked again next time: its files have changed)
// Shell lines run in the folder after its .blit/env, by the project's folder
// ("" for none), where they are slow to answer (`slow`: whether they are to
// be waited for longer, by what waits at all). A line they print as
// "blit-env-said:WORDS" is one of `said`. Asked each time the environment is.
void project_env_setup(std::function<std::string(const std::string& root, bool* slow)> fn);
void project_env_notify(std::function<void()> fn);  // called (on a worker) when one has come, or may be asked for again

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

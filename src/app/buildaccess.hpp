#pragma once
// BuildAccess: the build as a feature sees it. Its targets and run
// configurations once they are known (the one chosen, the board's, the
// one F5 debugs), what it would run and made, a run configuration's
// command run, its problems, and its being looked at again.
// One of the narrow interfaces AppCore is made of (appcore.hpp): a
// feature that needs no more than these takes them, not the whole of
// AppCore. App lends it (App::Lent, appcore.cpp); calls are from the
// main thread.
#include <functional>
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

struct BuildTask;
struct BuildProblem;
struct RunEnvironment;

class BuildAccess {
public:
    virtual ~BuildAccess() = default;

    // `then` once the build's targets and configurations are known; the run
    // configuration chosen (null: none).
    virtual void when_built(std::function<void()> then) = 0;
    // Whether the build's targets and configurations of a folder are known.
    virtual bool built_for(const std::string& root) = 0;
    virtual const BuildTask* run_config() = 0;
    // The Run button's run configuration if it has a board, else the first
    // that has one (null: none).
    virtual const BuildTask* board_config() = 0;
    // The folder's build tasks and run configurations, as the Run button
    // lists them.
    virtual std::vector<BuildTask> build_tasks() = 0;
    // The run configuration F5 debugs as a board (through its preset; null:
    // none).
    virtual const BuildTask* debug_board_config() = 0;
    // What Debug and Profile would run (the run configuration's program,
    // its arguments and folder); the program the folder's build made.
    virtual void debug_target(std::string* program, std::string* args, std::string* cwd) = 0;
    virtual std::string build_program() = 0;

    // A run configuration's command run there as the build runs it (its
    // problems read as its tool's).
    virtual void run_task(const std::string& dir, const std::string& cmd, const BuildTask& task) = 0;

    // The build's problems, as the Problems list has them.
    virtual const std::vector<BuildProblem>& build_problems() = 0;

    // The folder's build looked at again (what it builds has changed);
    // whether a run configuration of another tool's may run in a folder (only
    // a trusted one); the build environment chosen (null: none); the process
    // the Run button's configuration runs in (0: none here).
    virtual void build_changed() = 0;
    virtual bool trusted_for(const std::string& root, const BuildTask& t) = 0;
    virtual const RunEnvironment* run_environment() = 0;
    virtual i64 run_config_pid() = 0;
};

}  // namespace blit

#pragma once
// Task runners' files read for the Build tab: a justfile's recipes (just)
// and a pixi project's tasks (pixi.toml, or pyproject.toml's [tool.pixi]).
// Each runner is a reader of its own that gives the same rows; the tool
// itself is only asked to run one (build.hpp's find_just and find_pixi make
// the tasks of them), so they are listed where it is not installed too.
// Pure: files in, rows out.
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace blit {

struct RunnerTask {
    std::string name;  // as the runner is told it: "build", "docs::serve"
    std::string asks;  // its parameters, where one has to be given ("TARGET MODE=debug")
    bool typed = false;  // it asks a question itself as it starts (just's [confirm])
    // pixi's: the environments that have it, where the default one does not.
    std::vector<std::string> envs;
};

// The machine the tasks are for, as a recipe's attributes ([linux], [macos])
// and pixi's platforms (linux-64, osx-arm64) name it. Neither: not known
// (another machine), and what is for any Unix is taken.
struct RunnerOs {
    bool is_linux = false, is_mac = false;
    std::string pixi;  // pixi's name for it: "linux-64"
    static RunnerOs here();
};

// A justfile's recipes, in its order: not the private ones, nor those of
// another system; those of the files it imports, and of its modules
// ("docs::serve"). `read` gives a file by its path from the justfile's
// folder (false: it is not there).
using RunnerRead = std::function<bool(const std::string& path, std::string* text)>;
std::vector<RunnerTask> just_recipes(std::string_view text, const RunnerOs& os, const RunnerRead& read);

// pixi's tasks in a manifest's text (`pyproject`: under [tool.pixi]), those
// of its features too, each with the environments that have it. False: it
// is not TOML (*line: where).
bool pixi_tasks(std::string_view text, bool pyproject, const RunnerOs& os, std::vector<RunnerTask>* out, size_t* line);

}  // namespace blit

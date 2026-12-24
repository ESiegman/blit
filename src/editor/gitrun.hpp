#pragma once
// Git run for a feature that needs several commands one after another (each
// asked with what the last one said): a function that is given a way to run
// git, on git's own thread (Git::steps), and a test's own way instead.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace blit {

struct GitRan {
    int code = -1;
    std::string out, err;
};

// Runs `git ARGS` in the repository with `input` on its standard input, and
// `env` ("NAME=value") in its environment besides what git always gets.
using GitCaller = std::function<GitRan(const std::vector<std::string>& args, std::string_view input, const std::vector<std::string>& env)>;

// What is done with it: true and what to say, or false and why not.
using GitSteps = std::function<bool(const GitCaller& git, std::string* said)>;

}  // namespace blit

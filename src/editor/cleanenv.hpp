#pragma once
// A build in a clean environment: what a build finds only because of the
// shell it was started from (a program in ~/bin, a CPATH exported in a
// .zshrc, a file git ignores that an earlier build left) is missing there,
// so the build fails as it would on another machine. The project is copied
// without what it ignores, and its task is run in the copy with the
// system's own PATH, the few variables every program expects, and what the
// project itself sets (.blit/env, .envrc, mise, tasks.json's "clean").
// Pure: a command for sh, and its output read.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace blit {

struct CleanRun {
    std::string root;   // the project's folder, on its machine
    std::string copy;   // the folder made for the run, and taken away after it (its parent is there)
    std::string task;   // what runs in the copy: a line for sh
    std::vector<std::string> vars;  // "NAME=value": what the project sets
    std::vector<std::string> path;  // folders before the system's on the PATH
    std::vector<std::string> keep;  // variables taken from the shell as they are, by name
    std::vector<std::string> left;  // those left out that a failure is explained by, by name (clean_left_out)
};
// Where the copy of the project is under `copy`.
std::string clean_folder(const std::string& copy);
std::string clean_command(const CleanRun& r);

// Of the shell's variables ("NAME=value"), the names a clean run has not
// and a build may have used: not those kept, nor the shell's and the
// terminal's own.
std::vector<std::string> clean_left_out(const std::vector<std::string>& shell, const CleanRun& r);

// Why a clean run failed, from what it printed, a sentence each: a program
// it did not find that is in a folder on the shell's PATH (`where` gives
// it, "" for none), a file it did not find that the project has (`has`),
// so that git ignores it. With neither, what may be why: the variables left
// out that a file of the project's names, and those of `left` that
// compilers and build tools read by themselves.
struct CleanLook {
    std::function<std::string(const std::string& program)> where;
    std::function<bool(const std::string& file)> has;
};
std::vector<std::string> clean_findings(std::string_view output, const std::vector<std::string>& left, const CleanLook& look);

}  // namespace blit

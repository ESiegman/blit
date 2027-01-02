#pragma once
// Where what the Run button runs takes place, in words: what it does and to
// what ("Build app", "Flash fw"), on which machine ("My Mac", "box"), and
// whether that machine can be run on now. Only words and choices here: the
// toolbar draws them (appstudio.cpp), App gathers them (apptargets.cpp).
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct BuildTask;

struct RunWords {
    std::string verb;  // "Build", "Run", "Flash", "Program"
    std::string what;  // "app", "make install"
    std::string both() const { return what.empty() ? verb : verb + " " + what; }
};
// What a task does, and to what. `project`: the folder's name, for a task
// that says no more than what it does ("Build", "Test (release)").
RunWords run_words(const BuildTask& t, std::string_view project);

// How the connection to the machine is.
enum class HostNow : u8 { kHere, kUp, kConnecting, kDown };
// The machine as the toolbar names it: "box", "box (connecting)", "box (offline)".
std::string host_words(std::string_view host, HostNow now);
// Why nothing may be started on that machine now ("" when it may): `what`
// did not start, and is not started later either ("": the reason alone).
// `why`: what the connection said.
std::string host_refuses(std::string_view what, std::string_view host, HostNow now, std::string_view why);

// Which kind of target a task is for.
enum class TaskFor : u8 { kMachine, kChip, kFpga };
TaskFor task_for(const BuildTask& t);
// The task to choose as the user switches to a target of that kind, whose
// folder is `dir` (from the project's; "" the project's own): -1 to leave
// the chosen one (`current`, its index, or -1), which suits it, or none does.
int task_suiting(const std::vector<BuildTask>& tasks, int current, TaskFor kind, std::string_view dir);

}  // namespace blit

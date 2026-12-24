#pragma once
// What a task needs before it runs (BuildTask's `before` and `needs`), put
// in order: the services to start and wait for, one after another, and the
// tasks to run first in the shell of what needs them. Pure.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "build.hpp"

namespace blit {

struct TaskPlan {
    struct Service {
        int task = -1;            // which, in the list
        std::vector<int> first;   // the tasks run before it, in its own shell
        bool running = false;     // it runs already, and is only waited for
    };
    std::vector<Service> services;  // in the order they are started
    std::vector<int> first;         // the tasks run before the task itself, in its shell
    std::string error;              // why it cannot be planned ("" if it can)
};

// How a service is now: not running, running but not answering yet, or up
// (its needs are not looked at then).
enum class ServiceNow : u8 { kDown, kStarting, kUp };

// The task a name among a task's needs is ("Build", "CMake: Build"): -1,
// none. (A run configuration is not one: it is what needs them.)
int task_named(const std::vector<BuildTask>& tasks, std::string_view name);
// What it needs, in order: `before` first.
std::vector<std::string> task_needs(const BuildTask& t);
// `of`'s plan. A task that several need runs once, but for one that a
// service with nothing to wait for ran: that one may be at it still; and
// but for `apart`, where the task runs in a copy of the project, which has
// nothing of what the services' own shells made.
TaskPlan task_plan(const std::vector<BuildTask>& tasks, const BuildTask& of, const std::function<ServiceNow(const BuildTask&)>& now, bool apart = false);

}  // namespace blit

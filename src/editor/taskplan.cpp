// A task's needs in order (taskplan.hpp).
#include "taskplan.hpp"

#include <algorithm>
#include <set>

namespace blit {

int task_named(const std::vector<BuildTask>& tasks, std::string_view name) {
    for (size_t i = 0; i < tasks.size(); ++i)
        if (const BuildTask& t = tasks[i]; !t.config && (t.name == name || t.system + ": " + t.name == name)) return static_cast<int>(i);
    return -1;
}

std::vector<std::string> task_needs(const BuildTask& t) {
    std::vector<std::string> out;
    if (!t.before.empty()) out.push_back(t.before);
    for (const std::string& n : t.needs)
        if (!n.empty() && std::ranges::find(out, n) == out.end()) out.push_back(n);
    return out;
}

namespace {

struct Planner {
    const std::vector<BuildTask>& tasks;
    const std::function<ServiceNow(const BuildTask&)>& now;
    bool apart = false;
    TaskPlan plan{};
    std::set<int> done, placed;      // the tasks run by now, the services started by now
    std::vector<int> path;           // what is being planned, from the outside in
    std::vector<std::string> names;  // (and their names)

    bool fail(std::string why) {
        plan.error = std::move(why);
        return false;
    }

    // What `t` needs, its tasks into `first` in the order they run, its services into the plan.
    bool needs(const BuildTask& t, std::vector<int>* first) {
        for (const std::string& name : task_needs(t)) {
            const int i = task_named(tasks, name);
            if (i < 0) return fail("No task called " + name + " to run before " + t.name);
            const BuildTask& n = tasks[static_cast<size_t>(i)];
            if (std::ranges::find(path, i) != path.end() || (path.empty() && !t.config && n.name == t.name && n.system == t.system)) {
                std::string round;
                for (const std::string& p : names) round += p + " needs ";
                return fail(n.name + " needs itself: " + round + n.name);
            }
            if (n.service ? placed.contains(i) : done.contains(i) || std::ranges::find(*first, i) != first->end()) continue;
            if (!n.action.empty() || !n.choices.empty() || !n.asks.empty())
                return fail(n.name + (n.action.empty() ? " asks something as it starts" : " is done by blit itself") + ": it cannot run before " + t.name);
            if (!n.missing.empty()) return fail(n.missing + ": " + n.name + " cannot run before " + t.name);
            TaskPlan::Service s;
            s.task = i;
            const ServiceNow how = n.service ? now(n) : ServiceNow::kDown;
            if (how == ServiceNow::kUp) continue;
            path.push_back(i);
            names.push_back(n.name);
            const bool ok = how == ServiceNow::kStarting || needs(n, n.service ? &s.first : first);
            path.pop_back();
            names.pop_back();
            if (!ok) return false;
            if (!n.service) {
                first->push_back(i);
                continue;
            }
            s.running = how == ServiceNow::kStarting;
            if (n.ready.any() && !apart) done.insert(s.first.begin(), s.first.end());
            placed.insert(i);
            plan.services.push_back(std::move(s));
        }
        return true;
    }
};

}  // namespace

TaskPlan task_plan(const std::vector<BuildTask>& tasks, const BuildTask& of, const std::function<ServiceNow(const BuildTask&)>& now, bool apart) {
    Planner p{tasks, now, apart, {}, {}, {}, {}, {of.name}};
    if (!of.config)
        for (size_t i = 0; i < tasks.size(); ++i)
            if (tasks[i].name == of.name && tasks[i].system == of.system) p.path.push_back(static_cast<int>(i));
    std::vector<int> first;
    if (p.needs(of, &first)) {
        // (One that a service named after it needs too has run by then.)
        std::erase_if(first, [&](int i) { return p.done.contains(i); });
        p.plan.first = std::move(first);
    }
    return std::move(p.plan);
}

}  // namespace blit

#include "destination.hpp"

#include <algorithm>
#include <cstddef>

#include "build.hpp"
#include "flash.hpp"
#include "fpgaresults.hpp"

namespace blit {

namespace {

// The verbs a task's name may start with: taken as they are.
constexpr std::string_view kVerbs[] = {"Build", "Rebuild", "Run", "Test", "Check", "Clean", "Configure", "Install", "Flash", "Program", "Upload", "Monitor",
                                       "Simulate", "Synthesize", "Implement", "Lint", "Format", "Package", "Deploy", "Debug", "Profile", "Bench", "Generate"};

// A task that runs the program it is named for, or a board's flash.
bool on_board(const BuildTask& t) { return t.action == "flash" || (t.config && t.board.set && t.board.debug != "qemu" && t.board.debug != "renode" && t.launcher.empty()); }

}  // namespace

RunWords run_words(const BuildTask& t, std::string_view project) {
    if (on_board(t)) return {task_for(t) == TaskFor::kFpga ? "Program" : "Flash", t.config || t.firmware.empty() ? t.name.starts_with("Flash ") ? t.name.substr(6) : t.name == "Flash" ? std::string(project) : t.name : t.firmware};
    for (const std::string_view v : kVerbs) {
        if (!t.name.starts_with(v)) continue;
        const std::string_view rest = std::string_view(t.name).substr(v.size());
        if (rest.empty()) return {std::string(v), std::string(project)};
        if (rest.starts_with(" (")) return {std::string(v), std::string(project) + std::string(rest)};
        if (rest.starts_with(' ') && rest.size() > 1) return {std::string(v), std::string(rest.substr(1))};
    }
    return {"Run", t.name};
}

std::string host_words(std::string_view host, HostNow now) {
    std::string out(host);
    if (now == HostNow::kConnecting) out += " (connecting)";
    if (now == HostNow::kDown) out += " (offline)";
    return out;
}

std::string host_refuses(std::string_view what, std::string_view host, HostNow now, std::string_view why) {
    if (now == HostNow::kHere || now == HostNow::kUp) return {};
    std::string out = now == HostNow::kConnecting ? "Still connecting to " + std::string(host) : std::string(host) + " is not connected";
    if (now == HostNow::kDown && !why.empty()) out += " (" + std::string(why) + ")";
    return what.empty() ? out : out + ": " + std::string(what) + " did not start, here or there";
}

TaskFor task_for(const BuildTask& t) {
    if (t.board.set) {
        const std::string tool = flash_tool_for(t.board);
        const FlashTool* const f = flash_tool(tool);
        return !t.board.bitstream.empty() || (f && f->kind == "program") ? TaskFor::kFpga : TaskFor::kChip;
    }
    if (!fpga_tool(t.cmd).empty()) return TaskFor::kFpga;
    return t.action == "flash" ? TaskFor::kChip : TaskFor::kMachine;
}

int task_suiting(const std::vector<BuildTask>& tasks, int current, TaskFor kind, std::string_view dir) {
    const auto suits = [&](const BuildTask& t) {
        // (A task run in the target's own folder is its; the machine's own are those of no board's.)
        return task_for(t) == kind || (kind != TaskFor::kMachine && !dir.empty() && t.cwd == dir);
    };
    if (current >= 0 && static_cast<size_t>(current) < tasks.size() && suits(tasks[static_cast<size_t>(current)])) return -1;
    int best = -1;
    for (size_t i = 0; i < tasks.size(); ++i) {
        const BuildTask& t = tasks[i];
        if (!suits(t) || !t.missing.empty() || t.service) continue;
        // (A run configuration before a finder's task; the default of either first.)
        const auto rank = [](const BuildTask& b) { return (b.config ? 2 : 0) + (b.def ? 1 : 0); };
        if (best < 0 || rank(t) > rank(tasks[static_cast<size_t>(best)])) best = static_cast<int>(i);
    }
    return best;
}

}  // namespace blit

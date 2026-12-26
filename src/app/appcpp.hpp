#pragma once
// C and C++ depth (appcpp.cpp): optimisation remarks, coverage from a file,
// build times, Tracy captures, crashes and their core dumps, vcpkg: a feature
// of its own, through the parts of AppCore it takes.
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "coredumps.hpp"
#include "debugaccess.hpp"
#include "perfaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "testaccess.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class SpeedFeature;

class CppDepthFeature {
public:
    CppDepthFeature(BufferAccess& docs, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug,
                    TestAccess& tests, PerfAccess& perf, ViewAccess& views, SpeedFeature& speed)
        : docs_(docs), tasks_(tasks), status_(status), workspace_(workspace), build_(build), debug_(debug), tests_(tests), perf_(perf),
          views_(views), speed_(speed) {}
    void build_times_pick();  // "Read the build's times…"
    void build_times_open(const std::string& dir);
    void tracy_capture_ask();  // "Capture with Tracy…"
    void crash_pick();  // "Open a crash…"
    void vcpkg_state_open(const std::string& root);  // "Show vcpkg's state"
    void vcpkg_chain_pick();  // "Chain-load a preset's toolchain through vcpkg…"
    void vcpkg_chain(const std::string& root, const std::string& preset);
    void run_crashed(const std::string& cmd, const std::string& dir, const std::string& how, i64 started_at);  // its core, or crash report, offered
    void remarks_open(const std::string& path);  // "Read the optimisation remarks…": a file or a folder of them
    void remarks_pick();
    void coverage_pick();  // "Load coverage from a file…"
    void coverage_open(const std::string& path);

private:
    void tracy_capture(int seconds);
    void crash_cores(CoresKept kept, std::vector<CoreDump> cores);  // (Linux: coredumpctl's list, read on a worker, to choose from)
    BufferAccess& docs_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    TestAccess& tests_;
    PerfAccess& perf_;
    ViewAccess& views_;
    SpeedFeature& speed_;  // (the remarks' loops, to mark)
};

}  // namespace blit

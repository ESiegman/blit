#pragma once
// C and C++ depth (appcpp.cpp): optimisation remarks, coverage from a file,
// build times, Tracy captures, crashes and their core dumps, vcpkg: a
// feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class CppDepthFeature {
public:
    explicit CppDepthFeature(AppCore& core) : core_(core) {}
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
    void crash_cores(bool listed, const std::string& out);  // (Linux: coredumpctl's list, read on a worker, to choose from)
    AppCore& core_;
};

}  // namespace blit

#pragma once
// "Analyze the throughput of the selected instructions (llvm-mca)"
// (appmca.cpp): a feature of its own, through the parts of AppCore it takes.
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "common.hpp"
#include "perfaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

struct Doc;

class McaFeature {
public:
    McaFeature(BufferAccess& docs, TaskRunner& tasks, Status& status, PerfAccess& perf) : docs_(docs), tasks_(tasks), status_(status), perf_(perf) {}
    // How a file is compiled (AsmFeature::compile_command), given on the main thread.
    using Compile = std::function<void(const std::string& path, std::function<void(struct FileCompile)> then)>;
    // "Analyze the throughput of the selected instructions (llvm-mca)". `visual`: what Vim's Visual mode has selected, from and to.
    void analyze(const Compile& compile, std::optional<std::pair<u64, u64>> visual);

private:
    struct Ask;
    void analyze_file(const Doc& d, u64 lo, u64 hi, bool chosen, const Compile& compile);
    void run(Ask ask);

    BufferAccess& docs_;
    TaskRunner& tasks_;
    Status& status_;
    PerfAccess& perf_;
    std::string said_;  // (what its last report came to)
};

}  // namespace blit

#include "gpucheck.hpp"

#include "gpudebug.hpp"

namespace blit {

const std::vector<GpuChecker>& gpu_checkers() {
    static const std::vector<GpuChecker> kAll = {
        {
            .name = "compute-sanitizer",
            .api = "CUDA",
            .ready = "command -v compute-sanitizer >/dev/null 2>&1",
            .needs = "compute-sanitizer (the CUDA toolkit's) is not installed on ",
            .setup = "PATH=\"$PATH:${CUDA_HOME:+$CUDA_HOME/bin:}${CUDA_PATH:+$CUDA_PATH/bin:}/usr/local/cuda/bin:/opt/cuda/bin\"; ",
            .checks =
                {
                    {"memcheck", "accesses out of bounds, misaligned or freed; leaks; failed API calls", "compute-sanitizer --tool memcheck --leak-check full --strip-paths no --error-exitcode 1 "},
                    {"racecheck", "threads racing for shared and global memory", "compute-sanitizer --tool racecheck --strip-paths no --error-exitcode 1 "},
                    {"initcheck", "memory read before it is written", "compute-sanitizer --tool initcheck --strip-paths no --error-exitcode 1 "},
                    {"synccheck", "barriers that some threads never reach", "compute-sanitizer --tool synccheck --strip-paths no --error-exitcode 1 "},
                },
        },
        {
            // (Built into the program; its run needs retried page faults, and
            // ROCm's own libraries built so too where they are installed.)
            .name = "AddressSanitizer",
            .api = "HIP",
            .ready = "grep -q -a -m1 '__asan_ini[t]' \"$1\" 2>/dev/null",
            .needs = "the program is not built with AddressSanitizer (-g -fsanitize=address -shared-libsan, for a target that retries page faults: --offload-arch=gfx90a:xnack+ and the other Instinct GPUs' to gfx950, or gfx1250 as it is; Radeon RX 6000 and later have none)",
            .setup = "r=${ROCM_PATH:-/opt/rocm}; LD_LIBRARY_PATH=\"$r/lib/asan:$r/lib/llvm/lib/asan${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}\"; "
                     "ASAN_OPTIONS=\"detect_leaks=0${ASAN_OPTIONS:+:$ASAN_OPTIONS}\"; HSA_XNACK=1; export LD_LIBRARY_PATH ASAN_OPTIONS HSA_XNACK; ",
            .checks = {{"AddressSanitizer", "accesses out of bounds or freed", ""}},
        },
    };
    return kAll;
}

std::string gpu_check_probe() {
    std::string out;
    for (const GpuChecker& c : gpu_checkers()) {
        std::string_view code;
        for (const GpuDebugger& g : gpu_debuggers())
            if (g.api == c.api) code = g.code;
        out += "(" + std::string(c.setup) + "a=no; b=no; grep -q -a -m1 '" + std::string(code) + "' \"$1\" 2>/dev/null && a=yes; " + std::string(c.ready) + " && b=yes; echo \"blit-check " +
               std::string(c.name) + " $a $b\"); ";
    }
    return out;
}

std::vector<GpuCheckRow> gpu_check_rows(std::string_view probe, const std::string& machine, std::string* why) {
    why->clear();
    std::vector<GpuCheckRow> own, any;
    std::string missing;
    bool code = false;
    for (const GpuChecker& c : gpu_checkers()) {
        const std::string row = "blit-check " + std::string(c.name) + " ";
        const bool has = probe.find(row + "yes ") != std::string_view::npos;
        const bool ready = probe.find(row + (has ? "yes yes" : "no yes")) != std::string_view::npos;
        code |= has;
        if (!ready) {
            if (has) missing += (missing.empty() ? "" : "; ") + std::string(c.needs) + (c.needs.ends_with(' ') ? machine : std::string());
            continue;
        }
        for (const GpuChecker::Check& k : c.checks) {
            GpuCheckRow r;
            r.name = std::string(k.name);
            r.title = r.name + ": " + std::string(k.says) + (k.name == c.name ? "" : " (" + std::string(c.name) + ")");
            r.command = std::string(c.setup) + std::string(k.run);
            any.push_back(r);
            if (has) own.push_back(std::move(r));
        }
    }
    if (code) {
        if (own.empty()) *why = "Nothing to check the kernels with: " + missing;
        return own;
    }
    if (any.empty()) {
        *why = "Nothing to check a GPU program with on " + machine + ":";
        for (const GpuChecker& c : gpu_checkers()) *why += (why->ends_with(':') ? " " : " or ") + std::string(c.name) + " for " + std::string(c.api);
    }
    return any;
}

}  // namespace blit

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
            .find = "PATH=\"$PATH:${CUDA_HOME:+$CUDA_HOME/bin:}${CUDA_PATH:+$CUDA_PATH/bin:}/usr/local/cuda/bin:/opt/cuda/bin\"; ",
            .setup = "",
            .parts = "",
            .lacks = "",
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
            // ROCm's own libraries built so too, whose HIP is what prints a
            // kernel's report: without it the program is only aborted. They
            // are in a ROCm of their own beside the other from ROCm 10 on,
            // core-asan-10.1 for core-10.1, and in lib/asan before it. Loaded
            // first, as hipcc's programs name their ROCm's folder in an RPATH,
            // which comes before LD_LIBRARY_PATH; the runtime too, which is in
            // none of the folders named there.)
            .name = "AddressSanitizer",
            .api = "HIP",
            .ready = "grep -q -a -m1 '__asan_ini[t]' \"$1\" 2>/dev/null",
            .needs = "the program is not built with AddressSanitizer (-g -fsanitize=address -shared-libsan, for a target that retries page faults: --offload-arch=gfx90a:xnack+ and the other Instinct GPUs' to gfx950, or gfx1250 as it is; Radeon RX 6000 and later have none)",
            .find = "r=${ROCM_PATH:-/opt/rocm}; c=$(cd \"$r/lib\" 2>/dev/null && pwd -P); c=${c%/lib}; a=; "
                    "for d in \"${c%/core-*}/core-asan-${c##*/core-}/lib\" \"$r/lib/asan\" \"${c%/core-*}\"/core-asan-*/lib \"$r\"/core-asan-*/lib; do [ -e \"$d/libamdhip64.so\" ] && { a=$d; break; }; done; "
                    "l=; for f in \"$a\"/llvm/lib/clang/*/lib/linux/libclang_rt.asan-x86_64.so \"$r\"/lib/llvm/lib/clang/*/lib/linux/libclang_rt.asan-x86_64.so; do [ -e \"$f\" ] && { l=$f; break; }; done; ",
            .setup = "LD_LIBRARY_PATH=\"${a:+$a:}$r/lib/llvm/lib/asan${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}\"; ASAN_OPTIONS=\"detect_leaks=0${ASAN_OPTIONS:+:$ASAN_OPTIONS}\"; HSA_XNACK=1; "
                     "[ -n \"$ASAN_SYMBOLIZER_PATH\" ] || for f in \"$r/llvm/bin/llvm-symbolizer\" \"$r/lib/llvm/bin/llvm-symbolizer\"; do [ -x \"$f\" ] && { ASAN_SYMBOLIZER_PATH=$f; export ASAN_SYMBOLIZER_PATH; break; }; done; "
                     "export LD_LIBRARY_PATH ASAN_OPTIONS HSA_XNACK; [ -n \"$a\" ] && [ -n \"$l\" ] && { LD_PRELOAD=\"$l:$a/libamdhip64.so${LD_PRELOAD:+:$LD_PRELOAD}\"; export LD_PRELOAD; }; ",
            // (Or the program finds a HIP built so by itself.)
            .parts = "{ [ -n \"$a\" ] || grep -q -a -m1 '__asan_ini[t]' \"$(ldd \"$1\" 2>/dev/null | sed -n 's/.*libamdhip64[^ ]* => \\(.*\\) (.*/\\1/p')\" 2>/dev/null; }",
            .lacks = "ROCm's own libraries built with AddressSanitizer, whose HIP reports what a kernel did, are not there (from ROCm 10 on the packages amdrocm-asan10.1-gfx942 and the like, for gfx942 and gfx950; lib/asan in a ROCm before it) on ",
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
        out += "(" + std::string(c.find) + "x=no; y=no; grep -q -a -m1 '" + std::string(code) + "' \"$1\" 2>/dev/null && x=yes; " + std::string(c.ready) + " && y=yes; " +
               (c.parts.empty() ? std::string() : "[ $y = yes ] && { " + std::string(c.parts) + " || y=part; }; ") + "echo \"blit-check " + std::string(c.name) + " $x $y\"); ";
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
            const std::string_view needs = probe.find(row + "yes part") != std::string_view::npos ? c.lacks : c.needs;
            if (has) missing += (missing.empty() ? "" : "; ") + std::string(needs) + (needs.ends_with(' ') ? machine : std::string());
            continue;
        }
        for (const GpuChecker::Check& k : c.checks) {
            GpuCheckRow r;
            r.name = std::string(k.name);
            r.title = r.name + ": " + std::string(k.says) + (k.name == c.name ? "" : " (" + std::string(c.name) + ")");
            r.command = std::string(c.find) + std::string(c.setup) + std::string(k.run);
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

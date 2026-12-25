// "Fuzz a target…" (libfuzz.hpp): the project's fuzz targets found among
// its build's programs (libFuzzer's or AFL++'s), the one picked fuzzed in
// a terminal for as long as asked, its corpus kept under fuzz/corpus/NAME
// and what crashed it under fuzz/crashes/NAME, a sanitizer's report in
// Problems as any run's; then a page of how far it got and each crash.
// "Debug a fuzzing crash…": the target run on a crash's input in the
// debugger.

#include <memory>

#include "applibfuzz.hpp"
#include "build.hpp"
#include "fsio.hpp"
#include "libfuzz.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// (The build folders' programs that hold a fuzz target's entry point.)
const char* kFindTargets =
    "for d in build* cmake-build-* out _build target; do [ -d \"$d\" ] || continue; "
    "find \"$d\" -type f \\( -perm -u+x -o -name '*.exe' \\) -size -400M ! -name '*.so' ! -name '*.dylib' ! -name '*.a' ! -name '*.o' 2>/dev/null; done | head -4000 | "
    "while read -r f; do grep -l -a -m1 LLVMFuzzerTestOneInput \"$f\" 2>/dev/null; done";

std::string base(const std::string& p) { return std::string(path_base(p)); }

}  // namespace

void LibFuzzFeature::pick() {
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return status_.notify("Fuzzing: a project folder on this machine", 1);
    status_.notify("Looking for fuzz targets in the build\xE2\x80\xA6");
    tasks_.host_run({}, {"sh", "-c", kFindTargets}, root, [this, root](int, const std::string& out, const std::string&) {
        status_.unnotify("Looking for fuzz targets in the build\xE2\x80\xA6");
        auto bins = std::make_shared<std::vector<std::string>>();
        std::vector<std::string> shown;
        size_t at = 0;
        while (at < out.size()) {
            size_t nl = out.find('\n', at);
            if (nl == std::string::npos) nl = out.size();
            std::string f = out.substr(at, nl - at);
            at = nl + 1;
            if (f.empty()) continue;
            if (f.starts_with("./")) f = f.substr(2);
            std::string bytes;
            if (!fs_read(root + "/" + f, &bytes, 512u << 20) || fuzz_kind(bytes) == FuzzKind::kNone) continue;
            bins->push_back(root + "/" + f);
            shown.push_back(f + (fuzz_kind(bytes) == FuzzKind::kAfl ? "  (AFL++)" : "  (libFuzzer)"));
        }
        if (bins->empty())
            return status_.notify("No fuzz target in the build: a program with LLVMFuzzerTestOneInput, built with -fsanitize=fuzzer (libFuzzer) or afl-clang-fast (AFL++)", 1);
        status_.choose("Fuzz", std::move(shown), [this, bins, root](int i) {
            if (i < 0 || static_cast<size_t>(i) >= bins->size()) return;
            const std::string bin = (*bins)[static_cast<size_t>(i)];
            status_.ask("Fuzz " + base(bin) + " for how many seconds (0: until stopped)", fuzz_seconds_, [this, bin, root](const std::string& typed) {
                fuzz_seconds_ = typed.empty() ? "600" : typed;
                run(bin, root, std::atoi(fuzz_seconds_.c_str()));
            });
        });
    });
}

void LibFuzzFeature::run(const std::string& bin, const std::string& root, int seconds) {
    std::string bytes;
    fs_read(bin, &bytes, 512u << 20);
    FuzzRun r;
    r.kind = fuzz_kind(bytes);
    if (r.kind == FuzzKind::kNone) return status_.notify(base(bin) + " is not a fuzz target", 1);
    const std::string name = base(bin);
    r.binary = bin, r.seconds = seconds;
    // (A corpus the project keeps already, by the usual names; else fuzz/corpus/NAME.)
    r.corpus = root + "/fuzz/corpus/" + name;
    for (const std::string& c : {root + "/fuzz/" + name + "/corpus", root + "/corpus/" + name, root + "/" + name + "_corpus", root + "/fuzz/corpus/" + name})
        if (fs_kind(c) == 2) r.corpus = c;
    for (const std::string& s : {root + "/fuzz/seeds/" + name, root + "/fuzz/" + name + "/seeds"})
        if (fs_kind(s) == 2) r.seeds = s;
    r.artifacts = root + (r.kind == FuzzKind::kAfl ? "/fuzz/afl/" : "/fuzz/crashes/") + name;
    r.log = cache_dir() + "/fuzz-" + name + ".log";
    std::string err;
    (void)fs_mkdirs(r.artifacts, &err);  // (what is made in it says if this failed)
    (void)fs_write(r.artifacts + "/.target", bin + "\n", &err);  // (for "Debug a fuzzing crash…")
    tasks_.run_command(root, fuzz_command(r), "Fuzz " + name, [this, r, name, root](int status) {
        std::string log;
        fs_read(r.log, &log, 64u << 20);
        std::vector<FuzzSample> samples = fuzz_samples(log);
        std::vector<FuzzCrash> crashes;
        if (r.kind == FuzzKind::kAfl) {
            std::string stats;
            if (fs_read(r.artifacts + "/default/fuzzer_stats", &stats)) samples.push_back(fuzz_afl_stats(stats));
            for (const char* sub : {"/default/crashes", "/default/hangs"})
                for (const FsEntry& e : fs_list(r.artifacts + sub))
                    if (!e.dir && e.name.starts_with("id:")) {
                        std::string b;
                        fs_read(r.artifacts + sub + "/" + e.name, &b, 16u << 20);
                        crashes.push_back(fuzz_crash_of(r.artifacts + sub + "/" + e.name, b.size()));
                    }
        } else {
            for (const FsEntry& e : fs_list(r.artifacts)) {
                if (e.dir || e.name.starts_with(".")) continue;
                std::string b;
                fs_read(r.artifacts + "/" + e.name, &b, 16u << 20);
                FuzzCrash c = fuzz_crash_of(r.artifacts + "/" + e.name, b.size());
                if (!c.kind.empty()) crashes.push_back(std::move(c));
            }
        }
        if (status == 127 && samples.empty()) return status_.notify(r.kind == FuzzKind::kAfl ? "AFL++ is missing: " + not_installed("afl-fuzz", "") : std::string("The fuzz target did not run"), 1);
        panels_.open_page("Fuzzing " + name, fuzz_markdown(name, r, samples, crashes, root));
        const u64 cov = samples.empty() ? 0 : samples.back().cov;
        status_.notify(name + ": " + (crashes.empty() ? std::string("no crash") : std::to_string(crashes.size()) + (crashes.size() == 1 ? " crash" : " crashes")) + ", coverage " + std::to_string(cov),
               crashes.empty() ? 0 : 1);
    });
}

void LibFuzzFeature::debug() {
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return status_.notify("Fuzzing: a project folder on this machine", 1);
    auto found = std::make_shared<std::vector<std::pair<std::string, std::string>>>();  // (the input, its target)
    std::vector<std::string> shown;
    for (const char* top : {"/fuzz/crashes", "/fuzz/afl"})
        for (const FsEntry& t : fs_list(root + top)) {
            if (!t.dir) continue;
            const std::string dir = root + top + "/" + t.name;
            std::string bin;
            if (!fs_read(dir + "/.target", &bin)) continue;
            while (!bin.empty() && bin.back() == '\n') bin.pop_back();
            std::vector<std::string> inputs;
            for (const FsEntry& e : fs_list(dir))
                if (!e.dir && !e.name.starts_with(".")) inputs.push_back(dir + "/" + e.name);
            for (const char* sub : {"/default/crashes", "/default/hangs"})
                for (const FsEntry& e : fs_list(dir + sub))
                    if (!e.dir && e.name.starts_with("id:")) inputs.push_back(dir + sub + "/" + e.name);
            for (const std::string& in : inputs) {
                const FuzzCrash c = fuzz_crash_of(in, 0);
                if (c.kind.empty()) continue;
                found->emplace_back(in, bin);
                shown.push_back(t.name + ": " + c.kind + " " + base(in));
            }
        }
    if (found->empty()) return status_.notify("No fuzzing crash kept in the project (fuzz/crashes, fuzz/afl)", 1);
    status_.choose("Debug the fuzz target on", std::move(shown), [this, found, root](int i) {
        if (i < 0 || static_cast<size_t>(i) >= found->size()) return;
        const auto& [input, bin] = (*found)[static_cast<size_t>(i)];
        debug_.debug_once(bin, sh_word(input), root);
    });
}

}  // namespace blit

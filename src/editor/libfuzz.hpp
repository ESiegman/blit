#pragma once
// A project's own fuzz targets (libFuzzer's LLVMFuzzerTestOneInput, run by
// libFuzzer or by AFL++'s afl-fuzz): which kind a binary is, the command
// that fuzzes it with its corpus kept in the project and its crashes kept
// apart, the progress read from what it printed (libFuzzer's status lines,
// AFL++'s fuzzer_stats), and the page of how far it got and what crashed.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

enum class FuzzKind { kNone, kLibFuzzer, kAfl };
// From the binary's bytes: AFL++'s instrumentation (its shared memory's
// name) makes it AFL's, else libFuzzer's entry point and runtime.
FuzzKind fuzz_kind(std::string_view bytes);

// How long to fuzz, as typed: seconds ("90", "1.5"), or with a unit ("90 s",
// "10 min", "2 h"). False for anything else.
bool fuzz_seconds(std::string_view typed, double* seconds);

struct FuzzRun {
    FuzzKind kind = FuzzKind::kLibFuzzer;
    std::string binary;     // absolute
    std::string corpus;     // grown in place (libFuzzer); AFL's -i when it has files
    std::string seeds;      // read only, "" for none
    std::string artifacts;  // crashes (libFuzzer's artifact prefix; AFL's -o)
    std::string log;        // what it prints, kept
    int seconds = 0;        // 0: until stopped
    int jobs = 1;           // libFuzzer's -fork
};
std::string fuzz_command(const FuzzRun& r);

struct FuzzSample {
    u64 execs = 0, cov = 0, features = 0, corpus = 0;
    u64 exec_s = 0, rss_mb = 0;
    std::string event;  // "INITED", "NEW", "REDUCE", "pulse", "DONE"
};
// libFuzzer's status lines ("#4096\tNEW    cov: 120 ft: 300 corp: 12/1024b
// lim: 4 exec/s: 2048 rss: 40Mb"), each a sample; the rest left.
std::vector<FuzzSample> fuzz_samples(std::string_view log);
// AFL++'s fuzzer_stats ("execs_done : 1234"): as one sample.
FuzzSample fuzz_afl_stats(std::string_view stats);

struct FuzzCrash {
    std::string path;  // the input that crashed it
    std::string kind;  // "crash", "leak", "timeout", "oom", "slow-unit"
    u64 bytes = 0;
};
// The inputs found in an artifacts folder's names (libFuzzer's crash-SHA1,
// AFL's id:000000,sig:11,...).
FuzzCrash fuzz_crash_of(const std::string& path, u64 bytes);

std::string fuzz_markdown(const std::string& name, const FuzzRun& r, const std::vector<FuzzSample>& samples, const std::vector<FuzzCrash>& crashes, const std::string& root);

}  // namespace blit

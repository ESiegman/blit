// A project's fuzz targets (libfuzz.hpp): the kind from a binary's bytes,
// the commands, libFuzzer's status lines and AFL++'s stats, the crashes'
// names, the page.
#include <cstdio>
#include <string>

#include "libfuzz.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    check("libFuzzer", std::to_string(static_cast<int>(fuzz_kind(std::string("\x7f" "ELF...LLVMFuzzerTestOneInput...INFO: Seed: %u...")))), "1");
    check("AFL++", std::to_string(static_cast<int>(fuzz_kind("LLVMFuzzerTestOneInput __AFL_SHM_ID __afl_area_ptr"))), "2");
    check("neither", std::to_string(static_cast<int>(fuzz_kind("int main"))), "0");

    auto secs = [](const char* typed) {
        double s = -1;
        return fuzz_seconds(typed, &s) ? std::to_string(static_cast<long long>(s * 10)) : std::string("no");
    };
    check("seconds", secs("90") + " " + secs(" 1.5 ") + " " + secs("0") + " " + secs("30s") + " " + secs("30 seconds"), "900 15 0 300 300");
    check("with a unit", secs("10 min") + " " + secs("10m") + " " + secs("2 H") + " " + secs("1.5 hours"), "6000 6000 72000 54000");
    check("not a time", secs("abc") + " " + secs("") + " " + secs("-5") + " " + secs("10 minuets") + " " + secs("1e9") + " " + secs(".") + " " + secs("1.2.3") + " " + secs("99999999999"), "no no no no no no no no");

    FuzzRun r;
    r.binary = "/p/build/parse_fuzz", r.corpus = "/p/fuzz/corpus/parse_fuzz", r.seeds = "/p/fuzz/seeds/parse_fuzz", r.artifacts = "/p/fuzz/crashes/parse_fuzz", r.log = "/c/f.log", r.seconds = 60;
    check("libFuzzer's command", fuzz_command(r),
          "mkdir -p '/p/fuzz/crashes/parse_fuzz' '/p/fuzz/corpus/parse_fuzz' && { '/p/build/parse_fuzz' -artifact_prefix='/p/fuzz/crashes/parse_fuzz/' -print_final_stats=1 -max_total_time=60 "
          "'/p/fuzz/corpus/parse_fuzz' '/p/fuzz/seeds/parse_fuzz'; echo $? > '/c/f.log.status'; } 2>&1 | tee '/c/f.log'; exit \"$(cat '/c/f.log.status')\"");
    r.kind = FuzzKind::kAfl, r.artifacts = "/p/fuzz/afl/parse_fuzz";
    const std::string afl = fuzz_command(r);
    check("AFL's", afl.substr(afl.find("AFL_SKIP"), afl.find("; fi") - afl.find("AFL_SKIP")),
          "AFL_SKIP_CPUFREQ=1 AFL_I_DONT_CARE_ABOUT_MISSING_CRASHES=1 AFL_NO_UI=1 afl-fuzz -i '/p/fuzz/corpus/parse_fuzz' -o '/p/fuzz/afl/parse_fuzz' -V 60 -- '/p/build/parse_fuzz'");

    const auto s = fuzz_samples("INFO: Seed: 1\n#2\tINITED cov: 10 ft: 11 corp: 1/1b exec/s: 0 rss: 30Mb\n#13\tNEW    cov: 14 ft: 17 corp: 2/5b lim: 4 exec/s: 0 rss: 30Mb L: 4/4 MS: 1 InsertByte-\n"
                                "#1048576\tpulse  cov: 20 ft: 40 corp: 7/90b lim: 1000 exec/s: 349525 rss: 41Mb\n#1500000\tDONE   cov: 21 ft: 41 corp: 8/99b lim: 1000 exec/s: 500000 rss: 42Mb\n");
    std::string got;
    for (const FuzzSample& x : s) got += x.event + ":" + std::to_string(x.execs) + "/" + std::to_string(x.cov) + "/" + std::to_string(x.features) + "/" + std::to_string(x.corpus) + "/" + std::to_string(x.exec_s) + " ";
    check("status lines", got, "INITED:2/10/11/1/0 NEW:13/14/17/2/0 pulse:1048576/20/40/7/349525 DONE:1500000/21/41/8/500000 ");
    const FuzzSample a = fuzz_afl_stats("start_time        : 1\nexecs_done        : 99999\nexecs_per_sec     : 4000.12\ncorpus_count      : 31\nsaved_crashes     : 2\nedges_found       : 377\n");
    check("AFL's stats", std::to_string(a.execs) + "/" + std::to_string(a.cov) + "/" + std::to_string(a.corpus) + "/" + std::to_string(a.exec_s) + "/" + std::to_string(a.features), "99999/377/31/4000/2");

    check("crash", fuzz_crash_of("/p/fuzz/crashes/x/crash-da39a3ee", 4).kind, "crash");
    check("leak", fuzz_crash_of("/p/fuzz/crashes/x/leak-1234", 4).kind, "leak");
    check("AFL's crash", fuzz_crash_of("/p/fuzz/afl/x/default/crashes/id:000000,sig:11,src:000000", 4).kind, "crash");
    check("AFL's hang", fuzz_crash_of("/p/fuzz/afl/x/default/hangs/id:000001,src:000002", 4).kind, "timeout");
    check("not one", fuzz_crash_of("/p/fuzz/crashes/x/README", 4).kind, "");

    r.kind = FuzzKind::kLibFuzzer, r.artifacts = "/p/fuzz/crashes/parse_fuzz";
    const std::string md = fuzz_markdown("parse_fuzz", r, s, {fuzz_crash_of("/p/fuzz/crashes/parse_fuzz/crash-abc", 7)}, "/p");
    check("summary", std::to_string(md.find("**1500000 runs**, coverage 21 (41 features), 8 inputs in the corpus, 500000 runs a second.") != std::string::npos), "1");
    check("growth", std::to_string(md.find("| 13 | 14 | 2 | NEW |") != std::string::npos), "1");
    check("crashes", std::to_string(md.find("- **crash** [fuzz/crashes/parse\\_fuzz/crash-abc](/p/fuzz/crashes/parse_fuzz/crash-abc) (7 bytes)") != std::string::npos), "1");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("libfuzz: all passed\n");
    return failed ? 1 : 0;
}

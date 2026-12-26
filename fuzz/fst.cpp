// libFuzzer: FST dumps (wave.hpp's read_fst, through libfst, whose own
// checks come back to it rather than ending the process), from a file of
// this process's own (libfst reads by path), with a memory budget its size
// sets (so that a file seeds it as it is); then the times and values a wave tab shows.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>

#include "wave.hpp"

// (What libfst held of a damaged file is kept, not freed, as its state is
// not to be trusted then: third_party/libfst/config.h. Not a leak to stop at.)
extern "C" const char* __lsan_default_suppressions();
extern "C" const char* __lsan_default_suppressions() { return "leak:blit_fst_\n"; }

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    static const std::string path = [] {
        const char* tmp = std::getenv("TMPDIR");
        return std::string(tmp && *tmp ? tmp : "/tmp") + "/blit-fuzz-fst-" + std::to_string(::getpid()) + ".fst";
    }();
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return 0;
    std::fwrite(data, 1, size, f);
    std::fclose(f);
    blit::Wave w;
    (void)blit::read_fst(&w, path, static_cast<blit::u64>(1 + size % 256) << 18);  // (256 KB to 64 MB)
    (void)w.time_text(w.end);
    ::unlink(path.c_str());
    return 0;
}

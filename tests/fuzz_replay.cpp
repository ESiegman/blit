// A fuzz target's LLVMFuzzerTestOneInput (fuzz/NAME.cpp) run once on each
// input that crashed it once (fuzz/corpus/NAME/crash-*), in the main build,
// without libFuzzer: fuzz/replay.cmake builds one for each target that has
// any, and ctest runs it (fuzzreplay-NAME). An input that crashes it again
// stops it, as it stopped the fuzzer; in a BLIT_SANITIZE build so do the
// reads and writes out of bounds the fuzzer's AddressSanitizer saw.
//
//   blit_fuzzreplay_NAME_test DIR_OR_FILE...
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size);

namespace fs = std::filesystem;

static bool read_file(const fs::path& p, std::string* out) {
    FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) return false;
    char buf[1 << 16];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out->append(buf, n);
    const bool ok = !std::ferror(f);
    std::fclose(f);
    return ok;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s DIR_OR_FILE...\n", argv[0]);
        return 2;
    }
    std::vector<fs::path> inputs;
    for (int i = 1; i < argc; ++i) {
        std::error_code ec;
        const fs::path arg = argv[i];
        if (fs::is_directory(arg, ec)) {
            for (const auto& e : fs::directory_iterator(arg, ec))
                if (e.is_regular_file(ec) && e.path().filename().string().starts_with("crash-")) inputs.push_back(e.path());
            if (ec) {
                std::fprintf(stderr, "%s: %s\n", argv[i], ec.message().c_str());
                return 1;
            }
        } else {
            inputs.push_back(arg);
        }
    }
    std::sort(inputs.begin(), inputs.end());
    if (inputs.empty()) {
        std::fprintf(stderr, "no crash-* inputs in the arguments\n");
        return 1;
    }
    for (const auto& p : inputs) {
        std::string data;
        if (!read_file(p, &data)) {
            std::fprintf(stderr, "cannot read %s\n", p.c_str());
            return 1;
        }
        std::printf("%s (%zu bytes)\n", p.filename().c_str(), data.size());
        std::fflush(stdout);
        // (a copy of its own, as libFuzzer gives it: a read past its end is past the end of the block)
        std::vector<uint8_t> copy(data.begin(), data.end());
        LLVMFuzzerTestOneInput(copy.data(), copy.size());
    }
    std::printf("%zu inputs, none crashed\n", inputs.size());
    return 0;
}

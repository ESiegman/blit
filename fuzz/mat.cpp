// libFuzzer: MATLAB's MAT-files (matfile.hpp), level 5 and 7.3's front,
// read whole and each variable said as the table tab says it.
#include <cstdint>
#include <string>
#include <string_view>

#include "matfile.hpp"
#include "table.hpp"

// (A MAT-file's tables, which the fuzzer never makes, have TableSource for
// their base: its two defaults here, rather than table.cpp and all it takes.)
std::string blit::TableSource::cell(u64, u32) const { return {}; }
blit::TableStats blit::TableSource::stats_there(u32, const std::stop_token&) const { return {}; }

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    blit::MatFile m;
    std::string why;
    if (!blit::mat_read(std::string_view(reinterpret_cast<const char*>(data), size), &m, &why, 64u << 20)) return 0;
    for (const auto& v : m.vars) {
        (void)blit::mat_class_name(v);
        (void)blit::mat_size(v);
        (void)blit::mat_glance(v);
    }
    return 0;
}

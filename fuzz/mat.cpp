// libFuzzer: MATLAB's MAT-files (matfile.hpp), level 5 and 7.3's front,
// read whole and each variable said as the table tab says it.
#include <cstdint>
#include <string>
#include <string_view>

#include "matfile.hpp"
#include "table.hpp"

// (A MAT-file's tables, which the fuzzer never makes, have TableSource for
// their base: its defaults here, rather than table.cpp and all it takes.)
std::string blit::TableSource::cell(u64, u32) const { return {}; }
blit::TableStats blit::TableSource::stats_there(u32, const std::stop_token&) const { return {}; }
bool blit::TableSource::number_of(u64, u32, CellNumber*) const { return false; }
std::string blit::TableSource::filter_hint() const { return {}; }
bool blit::TableSource::filter_read(std::string_view, TableFilter*, std::string*) const { return false; }
void blit::TableSource::passing(const std::vector<TableFilter>&, u64, u64, std::vector<u32>*, const std::stop_token&) const {}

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

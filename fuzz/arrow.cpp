// libFuzzer: Arrow files (arrowtable.hpp), every cell of their first rows
// written as text.
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "arrowtable.hpp"

// (TableSource's defaults, here rather than table.cpp and all it takes.)
std::string blit::TableSource::cell(u64, u32) const { return {}; }
blit::TableStats blit::TableSource::stats_there(u32, const std::stop_token&) const { return {}; }
bool blit::TableSource::number_of(u64, u32, CellNumber*) const { return false; }
std::string blit::TableSource::filter_hint() const { return {}; }
bool blit::TableSource::filter_read(std::string_view, TableFilter*, std::string*) const { return false; }
void blit::TableSource::passing(const std::vector<TableFilter>&, u64, u64, std::vector<u32>*, const std::stop_token&) const {}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::string why;
    const auto t = blit::ArrowTable::from_bytes(std::string(reinterpret_cast<const char*>(data), size), &why);
    if (!t) return 0;
    std::vector<std::string> cells;
    for (blit::u64 r = 0; r < std::min<blit::u64>(t->rows(), 64); ++r) t->row(r, cells);
    t->row(t->rows() ? t->rows() - 1 : 0, cells);
    return 0;
}

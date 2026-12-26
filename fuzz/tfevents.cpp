// libFuzzer: TensorBoard's events (tfevents.hpp): a file's records as they
// are, the same bytes as one record's Event (a mutation seldom keeps a
// record's length right), and the table made of what was read.
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "tfevents.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size > (64u << 10)) return 0;
    const std::string_view bytes(reinterpret_cast<const char*>(data), size);
    std::vector<blit::TfRun> runs{{"a", {}}, {"b,\"c", {}}};
    std::string why;
    (void)blit::tf_scalars(bytes, &runs[0].scalars, &why);
    const uint64_t n = size;
    std::string record(12, '\0');
    std::memcpy(record.data(), &n, sizeof n);
    record += bytes;
    record += std::string(4, '\0');
    if (!blit::tf_scalars(record, &runs[1].scalars, &why)) __builtin_trap();
    (void)blit::tf_table_csv(runs);
    runs.pop_back();
    (void)blit::tf_table_csv(runs);
    return 0;
}

// libFuzzer: the VCD reader (wave.hpp), fed the input in pieces split where
// its first byte says, then finished: what a dump from anywhere does to it.
#include <cstdint>
#include <string_view>

#include "wave.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size == 0) return 0;
    const size_t piece = 1 + data[0] % 97;
    const std::string_view all(reinterpret_cast<const char*>(data) + 1, size - 1);
    blit::Wave w;
    blit::VcdReader r(&w, 64u << 20);
    for (size_t at = 0; at < all.size(); at += piece)
        if (!r.feed(all.substr(at, piece))) break;
    r.settle();
    r.finish();
    (void)w.time_text(w.end);
    return 0;
}

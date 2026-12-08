// libFuzzer: the lanes blit's agent sends of a dump it read (wavewire.hpp),
// decoded here: what another machine (or a broken one) sends.
#include <cstdint>
#include <string>
#include <string_view>

#include "wave.hpp"
#include "wavewire.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    blit::Wave w;
    std::string why;
    blit::wave_decode(std::string_view(reinterpret_cast<const char*>(data), size), &w, &why);
    return 0;
}

// libFuzzer: the picture tab's data readers (texdata.hpp) but OpenEXR's
// (fuzz/exr.cpp): PFM, Radiance HDR, NumPy's .npy and 16-bit PNG, the first
// byte saying which; then what the tab does with one read: its extent and
// each value shown under the pointer.
#include <cstdint>
#include <string>
#include <string_view>

#include "texdata.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    const std::string_view bytes(reinterpret_cast<const char*>(data), size);
    const char* name = bytes.starts_with("P") ? "a.pfm" : bytes.starts_with("#?") ? "a.hdr" : bytes.starts_with("\x93NUMPY") ? "a.npy" : "a.png";
    blit::TextureData t;
    std::string why;
    if (!blit::texture_read(name, bytes, &t, &why)) return 0;
    blit::texture_stats(&t);
    if (t.w > 0 && t.h > 0) {
        (void)blit::texture_value(t, 0, 0);
        (void)blit::texture_value(t, t.w - 1, t.h - 1);
    }
    return 0;
}

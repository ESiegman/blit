// libFuzzer: OpenEXR pictures (texdata.hpp, through OpenEXRCore), read to
// a texture as the picture tab reads them.
#include <cstdint>
#include <string>
#include <string_view>

#include "texdata.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    blit::TextureData t;
    std::string why;
    (void)blit::texture_read_exr(std::string_view(reinterpret_cast<const char*>(data), size), &t, &why);
    return 0;
}

// libFuzzer: filesystem images (fsimage.hpp): the kind the bytes are
// (littlefs, SPIFFS, FAT), and the words for kinds and sizes.
#include <cstdint>

#include "fsimage.hpp"
#include "split.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    const std::string_view in = fuzz::bytes(data, size);
    (void)blit::fs_image_kind(in);
    const std::string_view word = in.substr(0, 64);
    (void)blit::fs_kind_of(word);
    (void)blit::fs_size_of(word);
    blit::FsBuild b;
    blit::fs_fat_config(in, &b);
    return 0;
}

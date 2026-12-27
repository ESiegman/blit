// libFuzzer: flash wear (flashwear.hpp): a partition's bytes read as each
// layer's that counts erases, and what is said of them.
#include <cstdint>
#include <string>

#include "flashwear.hpp"
#include "split.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    const std::string_view in = fuzz::bytes(data, size);
    std::string why;
    for (const blit::WearFormat& f : blit::wear_formats()) {
        blit::FlashWear w;
        if (f.here(in)) (void)f.read(in, &w, &why);
    }
    if (blit::FlashWear w; blit::flash_wear_read(in, &w, &why)) (void)blit::wear_markdown(w, "x", 0, 100000);
    if (std::string plain; blit::wear_esp_plain(in, &plain, &why) && plain.size() > in.size()) __builtin_trap();
    return 0;
}

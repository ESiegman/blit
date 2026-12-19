// libFuzzer: firmware images (fwimage.hpp): the kind the first bytes say,
// then read as each kind (ELF, Intel HEX, S-record, UF2, an ESP image, a
// bare binary), each image's sum and facts.
#include <cstdint>
#include <string>

#include "fwimage.hpp"
#include "split.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    const std::string_view in = fuzz::bytes(data, size);
    (void)blit::fw_kind("image", in.substr(0, 512));
    for (const char* kind : {"elf", "ihex", "srec", "uf2", "esp", "bin"}) {
        blit::FwImage img;
        std::string why;
        if (!blit::fw_read(std::string(in), kind, &img, &why)) continue;
        (void)img.total();
        if (img.elf) (void)blit::arm_attributes(*img.elf);
    }
    return 0;
}

// libFuzzer: MCUboot (mcuboot.hpp): an image's header and TLVs (whole and
// not), a slot's trailer, said in words; and the slots' layout from a
// devicetree, a Kconfig and a pm_static.yml, and a key's PEM (the bytes'
// parts after the first NUL).
#include <cstdint>
#include <string>

#include "mcuboot.hpp"
#include "split.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    const std::string_view in = fuzz::bytes(data, size);
    for (const bool whole : {true, false}) {
        const blit::McubootImage img = blit::mcuboot_image(in, whole);
        (void)img.version();
        (void)blit::mcuboot_flags(img.flags);
        for (const blit::McubootTlv& t : img.tlvs) (void)blit::mcuboot_tlv_name(t.type);
        (void)blit::mcuboot_markdown(img, "fuzz.signed.bin");
    }
    const blit::McubootTrailer a = blit::mcuboot_trailer(in.size() >= blit::kMcubootTrailerTail ? in.substr(in.size() - blit::kMcubootTrailerTail) : in);
    const blit::McubootTrailer b = blit::mcuboot_trailer(in.substr(0, blit::kMcubootTrailerTail));
    (void)blit::mcuboot_swap_text(blit::mcuboot_swap_type(a, b));
    std::string_view rest = in;
    (void)fuzz::take(&rest);
    const std::string_view dts = fuzz::take(&rest), config = fuzz::take(&rest), pm = fuzz::take(&rest);
    (void)blit::mcuboot_layout(dts, config, pm);
    (void)blit::mcuboot_sample_key(rest);
    return 0;
}

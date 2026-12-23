// libFuzzer: SMP (smp.hpp): what comes from a device over each kind of
// link, put together to packets, and the answers read from them.
#include <cstdint>
#include <memory>

#include "cbor.hpp"
#include "smp.hpp"
#include "split.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    const std::string_view in = fuzz::bytes(data, size);
    for (const blit::SmpCarrierKind& kind : blit::smp_carriers()) {
        const std::unique_ptr<blit::SmpCarrier> c = kind.make(20);
        for (const std::string_view part : {in.substr(0, size / 2), in.substr(size / 2)})  // (in two pieces)
            for (const blit::SmpPacket& p : c->take(part)) {
                std::string_view rest = p.body;
                blit::Cbor body;
                if (!blit::cbor_read(&rest, &body)) continue;
                (void)blit::smp_error(body);
                const std::vector<blit::SmpImage> all = blit::smp_images(body);
                (void)blit::smp_state_text(all);
                for (const blit::SmpImage& i : all) (void)blit::smp_image_words(all, i);
            }
    }
    return 0;
}

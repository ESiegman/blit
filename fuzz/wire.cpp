// libFuzzer: what an agent on another machine sends back (agent/protocol.hpp's
// frames), as blit decodes it: frames split from the stream, and a
// machine's sample (sample.hpp) decoded from each payload. (The waves'
// lanes have their own target: wavewire.)
#include <cstdint>
#include <string_view>

#include "agent/protocol.hpp"
#include "sample.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::string_view rest(reinterpret_cast<const char*>(data), size);
    while (rest.size() >= 4) {
        blit_wire::Reader head(rest.data(), rest.size());
        const uint32_t len = head.u32();
        if (len < 5 || len > rest.size() - 4) break;
        blit_wire::Reader f(rest.data() + 4, len);
        (void)f.u8();
        (void)f.u32();
        const std::string_view payload(rest.data() + 9, len - 5);
        blit::MachineSample s;
        (void)blit::machine_sample_decode(payload, &s);
        rest.remove_prefix(4 + len);
    }
    return 0;
}

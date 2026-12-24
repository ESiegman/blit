// libFuzzer: AMD's RGP profiles (rgpfile.hpp): the file's chunks, its code
// objects' names, and each generation's trace tokens (sqtt.hpp).
#include <string>

#include "rgpfile.hpp"
#include "split.hpp"
#include "sqtt.hpp"
#include "traceindex.hpp"
#include "tracereaders.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    const std::string in(fuzz::bytes(data, size));
    blit::TraceIndex t;
    blit::TraceAbout about;
    std::string why;
    (void)blit::read_rgp_trace(in, {}, &t, &about, &why);
    for (const blit::u32 version : {6u, 11u, 12u}) (void)blit::sqtt_read(in, *blit::sqtt_layout(version), [](const blit::SqttToken&) {});
    return 0;
}

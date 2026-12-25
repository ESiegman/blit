// libFuzzer: XML (xmltree.hpp), as SVD files, Simulink models and the
// other XML blit reads are parsed.
#include <cstdint>
#include <string_view>

#include "entities.hpp"
#include "xmltree.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    (void)blit::xml_parse(text);
    (void)blit::entities_read(text.substr(0, 4096));
    return 0;
}

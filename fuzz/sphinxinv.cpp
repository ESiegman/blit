// libFuzzer: a Sphinx inventory (sphinxinv.hpp), as an objects.inv the
// Docs tab has fetched is read: the bytes as they are, and as the entries
// of one (packed here: a mutation of what is packed would seldom unpack).
#include <cstdint>
#include <string>
#include <string_view>

#include <zlib.h>

#include "sphinxinv.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size > (256u << 10)) return 0;
    const std::string bytes(reinterpret_cast<const char*>(data), size);
    (void)blit::sphinx_inventory(bytes);
    (void)blit::sphinx_read(bytes);
    uLongf n = compressBound(static_cast<uLong>(size));
    std::string packed(n, '\0');
    if (compress(reinterpret_cast<Bytef*>(packed.data()), &n, data, static_cast<uLong>(size)) != Z_OK) return 0;
    packed.resize(n);
    (void)blit::sphinx_read("# Sphinx inventory version 2\n# Project: P\n# Version: 1\n# The remainder of this file is compressed using zlib.\n" + packed);
    return 0;
}

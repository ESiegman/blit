// libFuzzer: JSON (json.hpp), as every language server's and debug
// adapter's message, a notebook and a SARIF file are read: parsed, and what
// was parsed written out again.
#include <cstdint>
#include <string>

#include "json.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    blit::json::Doc d;
    if (!d.parse(std::string(reinterpret_cast<const char*>(data), size))) {
        (void)d.error_where();
        return 0;
    }
    std::string out;
    blit::json::dump(out, d.root());
    return 0;
}

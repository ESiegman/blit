// libFuzzer: what a language server sends (lsp.hpp): JSON-RPC messages,
// framed by their Content-Length, split into the worker's reads where the
// first byte says, read and turned into what the editor is given (answers
// of every kind, diagnostics, progress, the server's own requests), about a
// document whose text is the input's first part (up to a NUL: semantic
// tokens are decoded against it).
#include <cstdint>
#include <string>
#include <string_view>

#include "lsp.hpp"
#include "split.hpp"

// (A path tidied, which fsio.cpp asks of buildscan.cpp: no message reaches it.)
namespace blit {
std::string tidy_path(std::string_view path) { return std::string(path); }
}  // namespace blit

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size == 0) return 0;
    const size_t piece = 1 + (data[0] & 0x7F) * 37;
    const bool utf16 = (data[0] & 0x80) != 0;
    std::string_view rest = fuzz::bytes(data + 1, size - 1);
    const std::string_view text = fuzz::take(&rest);
    blit::Lsp::fuzz_messages(text, rest, piece, utf16);
    return 0;
}

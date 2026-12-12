// libFuzzer: Markdown (markdown.hpp), as the preview reads any README: laid
// out into rows at two widths (no GPU: the rows are what is drawn), and
// its math as text.
#include <cstdint>
#include <string_view>

#include "markdown.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size > (256u << 10)) return 0;  // (a README's size: past it, only slower)
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    (void)blit::md_render(text, 80);
    (void)blit::md_render(text, 7);
    (void)blit::md_math_text(text.substr(0, 4096));
    return 0;
}

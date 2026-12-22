// libFuzzer: TeX's math (mathdraw.hpp), as the preview reads it in any
// README: tidied, laid out by MicroTeX as in a line and on its own, and
// painted small. And no formula changes how a later one is laid out: one
// that uses much of it is the same after each as it was at first.
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>

#include "mathdraw.hpp"

namespace {
blit::MathShape known() {
    blit::MathShape s;
    std::string why;
    if (!blit::math_shape(R"(\left(\sin^2 x + \sum_{i=0}^n \frac{\text{a b}}{\sqrt{\hat y}}\right) \begin{pmatrix} a & \\ b & c \end{pmatrix} \lim_x \mathbf{A} \le \color{red} z)", true, &s, &why)) std::abort();
    return s;
}
}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size > (4u << 10)) return 0;  // (longer ones are only slower)
    static const blit::MathShape first = known();
    const std::string_view tex(reinterpret_cast<const char*>(data), size);
    for (const bool display : {false, true}) {
        blit::MathShape shape;
        std::string why;
        if (!blit::math_shape(tex, display, &shape, &why)) continue;
        const float tall = shape.ascent + shape.descent, em = std::min(12.0f, 200 / std::max({shape.width, tall, 1.0f}));
        blit::RasterImage img(208, 208);
        const float ink[3] = {0.5f, 0.5f, 0.5f};
        blit::math_paint(shape, em, 4, 4 + shape.ascent * em, ink, &img);
    }
    const blit::MathShape now = known();
    if (now.width != first.width || now.ascent != first.ascent || now.descent != first.descent || now.pieces.size() != first.pieces.size()) std::abort();
    return 0;
}

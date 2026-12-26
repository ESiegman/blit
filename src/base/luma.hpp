#pragma once
// How light a colour is to the eye, whether a ground is a dark one, and how
// far apart two colours are: the one place for each.
#include <algorithm>
#include <cmath>

namespace blit {

// 0 black, 1 white (red, green and blue as they are written, 0 to 1).
constexpr float luma(float r, float g, float b) { return 0.299f * r + 0.587f * g + 0.114f * b; }
constexpr float luma(const float* c) { return luma(c[0], c[1], c[2]); }
// A ground light things are to be drawn on: a dark theme's background.
constexpr bool is_dark(float r, float g, float b) { return luma(r, g, b) < 0.5f; }
constexpr bool is_dark(const float* c) { return is_dark(c[0], c[1], c[2]); }

// WCAG's contrast ratio of two colours, 1 to 21.
inline float contrast_ratio(const float* a, const float* b) {
    const auto light = [](const float* c) {
        const auto linear = [](float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); };
        return 0.2126f * linear(c[0]) + 0.7152f * linear(c[1]) + 0.0722f * linear(c[2]);
    };
    const float x = light(a), y = light(b);
    return (std::max(x, y) + 0.05f) / (std::min(x, y) + 0.05f);
}

}  // namespace blit

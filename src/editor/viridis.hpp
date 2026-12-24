#pragma once
// Viridis (matplotlib's), in 9 stops: a value from 0 to 1 as a colour that
// is told apart in grey too (the picture inspector's one channel, a
// spectrogram's levels).
#include <algorithm>

namespace blit {

inline void viridis(float t, float rgb[3]) {
    static constexpr float k[9][3] = {{0.267f, 0.005f, 0.329f}, {0.283f, 0.141f, 0.458f}, {0.254f, 0.265f, 0.530f}, {0.207f, 0.372f, 0.553f}, {0.164f, 0.471f, 0.558f},
                                      {0.128f, 0.567f, 0.551f}, {0.135f, 0.659f, 0.518f}, {0.267f, 0.749f, 0.441f}, {0.993f, 0.906f, 0.144f}};
    t = (t > 0 ? std::min(t, 1.0f) : 0.0f) * 8;  // (NaN as 0: clamp passes it through, and a NaN made an int is undefined)
    const int i = std::min(7, static_cast<int>(t));
    const float f = t - static_cast<float>(i);
    for (int c = 0; c < 3; ++c) rgb[c] = k[i][c] + (k[i + 1][c] - k[i][c]) * f;
}

}  // namespace blit

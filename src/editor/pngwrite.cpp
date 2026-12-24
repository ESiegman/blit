// PNGs written (pngwrite.hpp).
#include "pngwrite.hpp"

#include <zlib.h>

#include <algorithm>
#include <cstdlib>
#include <limits>

namespace blit {

std::string zlib_pack(std::string_view bytes) {
    uLongf n = compressBound(static_cast<uLong>(bytes.size()));
    std::string out(n, '\0');
    if (compress2(reinterpret_cast<Bytef*>(out.data()), &n, reinterpret_cast<const Bytef*>(bytes.data()), static_cast<uLong>(bytes.size()), 6) != Z_OK) return {};
    out.resize(n);
    return out;
}

std::string png_rows(const u8* px, int w, int h, int channels) {
    const size_t row = static_cast<size_t>(w) * static_cast<size_t>(channels), bpp = static_cast<size_t>(channels);
    std::string out;
    out.reserve((row + 1) * static_cast<size_t>(h));
    std::vector<u8> tries[3];  // none, from the left, from above
    for (std::vector<u8>& t : tries) t.resize(row);
    for (int y = 0; y < h; ++y) {
        const u8* const at = px + static_cast<size_t>(y) * row;
        u64 best = std::numeric_limits<u64>::max();
        size_t pick = 0;
        for (size_t f = 0; f < 3; ++f) {
            if (f == 2 && y == 0) break;
            u64 sum = 0;
            for (size_t i = 0; i < row; ++i) {
                const u8 near = f == 1 ? (i >= bpp ? at[i - bpp] : u8{0}) : f == 2 ? *(at + i - row) : u8{0};
                const u8 v = static_cast<u8>(at[i] - near);
                tries[f][i] = v;
                sum += v < 128 ? v : 256u - v;
            }
            if (sum < best) best = sum, pick = f;
        }
        out += static_cast<char>(pick);
        out.append(reinterpret_cast<const char*>(tries[pick].data()), row);
    }
    return out;
}

bool picture_clear(const u8* rgba, int w, int h) {
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    for (size_t i = 0; i < n; ++i)
        if (rgba[i * 4 + 3] != 255) return true;
    return false;
}

std::vector<u8> picture_plain(const u8* rgba, int w, int h, int channels) {
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h), c = static_cast<size_t>(channels);
    std::vector<u8> out(n * c);
    for (size_t i = 0; i < n; ++i) {
        const u8* const p = rgba + i * 4;
        const u32 a = p[3];
        for (size_t k = 0; k < 3; ++k)
            out[i * c + k] = a == 255 ? p[k] : c == 3 ? static_cast<u8>(std::min<u32>(255, p[k] + 255 - a)) : a ? static_cast<u8>(std::min<u32>(255, (p[k] * 255u + a / 2) / a)) : u8{0};
        if (c == 4) out[i * c + 3] = p[3];
    }
    return out;
}

std::string png_write(const u8* rgba, int w, int h) {
    if (w <= 0 || h <= 0) return {};
    const int channels = picture_clear(rgba, w, h) ? 4 : 3;
    return png_write_plain(picture_plain(rgba, w, h, channels).data(), w, h, channels);
}

std::string png_write_plain(const u8* px, int w, int h, int channels) {
    if (w <= 0 || h <= 0) return {};
    const auto number = [](u32 v) {
        std::string s;
        for (int k = 24; k >= 0; k -= 8) s += static_cast<char>((v >> k) & 255);
        return s;
    };
    std::string out = "\x89PNG\r\n\x1a\n";
    const auto chunk = [&](std::string_view kind, std::string_view body) {
        std::string all(kind);
        all += body;
        out += number(static_cast<u32>(body.size())) + all + number(static_cast<u32>(crc32(0, reinterpret_cast<const Bytef*>(all.data()), static_cast<uInt>(all.size()))));
    };
    std::string head = number(static_cast<u32>(w)) + number(static_cast<u32>(h));
    head += '\x08';
    head += static_cast<char>(channels == 4 ? 6 : 2);
    head.append(3, '\0');
    chunk("IHDR", head);
    const std::string packed = zlib_pack(png_rows(px, w, h, channels));
    if (packed.empty()) return {};
    chunk("IDAT", packed);
    chunk("IEND", {});
    return out;
}

}  // namespace blit

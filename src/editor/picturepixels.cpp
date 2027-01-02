// A picture's own pixels, and one of them in words (picturepixels.hpp).
#include "picturepixels.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "picture.h"
#include "texdata.hpp"

namespace blit {

namespace {

constexpr double kMostPixels = 64.0 * 1024 * 1024;  // (256 MB: a larger picture is read smaller)
constexpr double kOwnReader = 16.0 * 1024 * 1024;   // (blit's own PNG reader makes floats of them first, 16 bytes a pixel)
constexpr int kFrameSide = 4096;                    // (an animation's frames: as the picture store reads them)
constexpr size_t kFrameBytes = size_t{128} << 20;

// A PNG as its file has it, grey and a palette's as colours.
bool png_pixels(std::string_view bytes, PicturePixels* out) {
    TextureData t;
    std::string why;
    if (!texture_read_png(bytes, &t, &why) || t.w != out->full_w || t.h != out->full_h) return false;  // (another size: turned the right way up by the system)
    out->w = t.w, out->h = t.h;
    out->rgba.resize(static_cast<size_t>(t.w) * static_cast<size_t>(t.h) * 4);
    const size_t n = static_cast<size_t>(t.channels);
    auto byte = [](float v) { return static_cast<u8>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); };
    for (size_t i = 0, at = 0; i < out->rgba.size(); i += 4, at += n) {
        for (size_t c = 0; c < 3; ++c) out->rgba[i + c] = byte(t.px[at + (n < 3 ? 0 : c)]);
        out->rgba[i + 3] = n == 4 || n == 2 ? byte(t.px[at + n - 1]) : 255;
    }
    return true;
}

std::string said(const u8* px, bool multiplied, int x, int y) {
    int c[3] = {px[0], px[1], px[2]};
    const int a = px[3];
    if (multiplied && a > 0 && a < 255)
        for (int& v : c) v = std::min(255, (v * 255 + a / 2) / a);
    char b[96];
    std::snprintf(b, sizeof b, "%d,%d  R %d  G %d  B %d  A %d", x, y, c[0], c[1], c[2], a);
    return b;
}

}  // namespace

bool picture_pixels(std::string_view bytes, int full_w, int full_h, bool frames, PicturePixels* out, std::string* why) {
    *out = PicturePixels{};
    out->full_w = full_w, out->full_h = full_h;
    if (full_w <= 0 || full_h <= 0) return *why = "its size is not known", false;
    if (frames) {
        BlitFrames f{};
        if (blit_frames_read(bytes.data(), bytes.size(), kFrameSide, kFrameBytes, &f)) {
            out->w = f.w, out->h = f.h, out->frames = f.frames, out->multiplied = true;
            out->rgba.assign(f.rgba, f.rgba + static_cast<size_t>(f.w) * static_cast<size_t>(f.h) * static_cast<size_t>(f.frames) * 4);
            blit_frames_free(&f);
            return true;
        }
    }
    const double pixels = static_cast<double>(full_w) * full_h;
    if (pixels <= kOwnReader && bytes.starts_with("\x89PNG") && png_pixels(bytes, out)) return true;
    const int longer = std::max(full_w, full_h);
    const int side = pixels <= kMostPixels ? longer : std::max(1, static_cast<int>(longer * std::sqrt(kMostPixels / pixels)));
    BlitPicture p{};
    char err[200] = "";
    if (!blit_picture_read(bytes.data(), bytes.size(), side, &p, err, sizeof err)) return *why = err[0] ? err : "not a picture this system can read", false;
    out->w = p.w, out->h = p.h, out->multiplied = true;
    out->rgba.assign(p.rgba, p.rgba + static_cast<size_t>(p.w) * static_cast<size_t>(p.h) * 4);
    blit_picture_free(&p);
    return true;
}

std::string picture_pixel(const PicturePixels& p, int x, int y, int frame) {
    if (x < 0 || y < 0 || x >= p.full_w || y >= p.full_h || p.w <= 0 || p.h <= 0 || p.frames <= 0) return {};
    const auto sx = static_cast<size_t>(static_cast<i64>(x) * p.w / p.full_w), sy = static_cast<size_t>(static_cast<i64>(y) * p.h / p.full_h);
    const size_t w = static_cast<size_t>(p.w), h = static_cast<size_t>(p.h), f = static_cast<size_t>(std::clamp(frame, 0, p.frames - 1));
    const size_t at = ((f * h + sy) * w + sx) * 4;
    return at + 4 <= p.rgba.size() ? said(&p.rgba[at], p.multiplied, x, y) : std::string();
}

std::string picture_pixel_of(const u8* rgba, int w, int h, int x, int y) {
    if (!rgba || x < 0 || y < 0 || x >= w || y >= h) return {};
    return said(rgba + (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4, true, x, y);
}

}  // namespace blit

#pragma once
// Pictures as data (milestone 9): a picture's values as the file has them,
// not as 8-bit colour — OpenEXR, 16-bit PNG, float HDR (Radiance .hdr), PFM, NumPy arrays (.npy,
// from a file or from the notebook's kernel and debugpy) — and the display
// transform that makes the visible part of one into RGBA8 for the
// inspector's tiles: a channel or all, exposure, a range (its own min and
// max, or one chosen), sRGB, a colour map for one channel, NaN and Inf
// marked. Nothing here draws; the inspector (appinspect.cpp, to come) asks
// for tiles and puts them in textures with Renderer::image_update.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct TextureData {
    int w = 0, h = 0, channels = 0;  // channels 1 to 4
    std::vector<float> px;           // w * h * channels, rows from the top
    std::string format;              // what the file said: "PFM RGB float32", "Radiance RGBE", "npy <f4 (480, 640, 3)"
    // Its values' extent, NaN and Inf not counted, and how many of those.
    float lo = 0, hi = 0;
    u64 nans = 0, infs = 0;
    bool grey_alpha = false;  // two channels: a grey and how opaque it is (a PNG's), not two of an array's
    bool encoded = false;  // the values are already for display (a PNG's, gamma encoded): shown without sRGB's curve at first
    float at(int x, int y, int c) const { return px[(static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * static_cast<size_t>(channels) + static_cast<size_t>(c)]; }
};

// Readers: false, with why, where the bytes are not one.
bool texture_read_pfm(std::string_view bytes, TextureData* out, std::string* why);
bool texture_read_hdr(std::string_view bytes, TextureData* out, std::string* why);
bool texture_read_npy(std::string_view bytes, TextureData* out, std::string* why);
bool texture_read_exr(std::string_view bytes, TextureData* out, std::string* why);  // (OpenEXR, third_party/openexr)
bool texture_read_png(std::string_view bytes, TextureData* out, std::string* why);  // any PNG, 16-bit kept
std::string texture_write_npy(const TextureData& t);  // its values as a NumPy array (h, w, channels), float32
// By the file's name (.pfm, .hdr, .npy, .exr, .png).
bool texture_read(const std::string& name, std::string_view bytes, TextureData* out, std::string* why);
bool texture_path(std::string_view path);    // a file these read, and only these (not .png: the picture tab's, unless deep)
bool texture_png_deep(std::string_view bytes);  // a 16-bit PNG: opened as data rather than in the picture tab

void texture_stats(TextureData* t);  // lo, hi, nans and infs worked out

struct TextureView {
    int channel = -1;        // -1: all (RGB, or one channel grey), else that one alone
    float exposure = 0;      // stops: values times 2^exposure
    bool auto_range = true;  // the data's own lo and hi; else lo and hi below
    float lo = 0, hi = 1;
    bool srgb = true;        // values are linear: shown through sRGB's curve
    bool colour_map = true;  // one channel shown in a colour map (viridis) rather than grey
    bool mark_nan = true;    // NaN magenta, Inf yellow (as tev has them)
    bool absolute = false;   // each value's size (|v|): a signed difference shown as one
};

// The rectangle (x0, y0, w, h) of the picture, every `step`th pixel each
// way (a zoomed-out view's), as RGBA8 into out (w/step by h/step pixels).
void texture_transform(const TextureData& t, const TextureView& v, int x0, int y0, int w, int h, int step, std::vector<u8>* out);

// "R 0.25 G 1.5 B nan" for the pixel (x, y).
std::string texture_value(const TextureData& t, int x, int y);

}  // namespace blit

#include "texdata.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

#include <zlib.h>

#include "openexr.h"
#include "viridis.hpp"

namespace blit {

namespace {

// A line of a header (to its newline), and where the next starts.
std::string_view line_at(std::string_view b, size_t* at) {
    const size_t nl = b.find('\n', *at);
    const std::string_view l = b.substr(*at, (nl == std::string_view::npos ? b.size() : nl) - *at);
    *at = nl == std::string_view::npos ? b.size() : nl + 1;
    return l;
}

bool little_endian_host() {
    const u16 one = 1;
    u8 first = 0;
    std::memcpy(&first, &one, 1);
    return first == 1;
}

template <typename T>
T read_as(const char* p, bool swap) {
    char b[sizeof(T)];
    std::memcpy(b, p, sizeof(T));
    if (swap) std::reverse(b, b + sizeof(T));
    T v;
    std::memcpy(&v, b, sizeof(T));
    return v;
}

// sRGB's curve for a linear value in [0, 1].
float srgb_of(float v) { return v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(v, 1 / 2.4f) - 0.055f; }

// The same through a table (4097 stops, between them a line: within 1e-4
// of it), for the transform: pow for each value is most of its time.
float srgb_fast(float v) {
    static const std::array<float, 4097> kTable = [] {
        std::array<float, 4097> t{};
        for (size_t i = 0; i < t.size(); ++i) t[i] = srgb_of(static_cast<float>(i) / 4096.0f);
        return t;
    }();
    // (NaN as 0: clamp passes it through, and a NaN made an int is undefined,
    // INT_MIN on x86, a read far before the table)
    if (!(v > 0)) return 0;
    if (v >= 1) return 1;
    const float f = v * 4096.0f;
    const int i = std::min(4095, static_cast<int>(f));
    return kTable[static_cast<size_t>(i)] + (kTable[static_cast<size_t>(i) + 1] - kTable[static_cast<size_t>(i)]) * (f - static_cast<float>(i));
}

}  // namespace

// The most deflate packs: 258 bytes in two bits.
constexpr size_t kDeflateMost = 1032;
constexpr size_t kExrTrusted = size_t{256} << 20;  // (room made for an OpenEXR picture up to this large as it says)

bool texture_read_pfm(std::string_view b, TextureData* out, std::string* why) {
    size_t at = 0;
    const std::string_view kind = line_at(b, &at);
    if (kind != "PF" && kind != "Pf") return *why = "not a PFM (its first line is PF or Pf)", false;
    const std::string dims(line_at(b, &at)), scale_line(line_at(b, &at));
    int w = 0, h = 0;
    if (std::sscanf(dims.c_str(), "%d %d", &w, &h) != 2 || w <= 0 || h <= 0 || w > 65536 || h > 65536) return *why = "a PFM's size is not two numbers", false;
    const double scale = std::atof(scale_line.c_str());
    const int ch = kind == "PF" ? 3 : 1;
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h) * static_cast<size_t>(ch);
    if (b.size() - at < n * 4) return *why = "the PFM is cut short", false;
    const bool swap = (scale < 0) != little_endian_host();
    out->w = w, out->h = h, out->channels = ch;
    out->px.resize(n);
    for (int y = 0; y < h; ++y)  // (its rows from the bottom)
        for (size_t i = 0; i < static_cast<size_t>(w) * static_cast<size_t>(ch); ++i)
            out->px[static_cast<size_t>(h - 1 - y) * static_cast<size_t>(w) * static_cast<size_t>(ch) + i] =
                read_as<float>(b.data() + at + (static_cast<size_t>(y) * static_cast<size_t>(w) * static_cast<size_t>(ch) + i) * 4, swap);
    out->format = std::string("PFM ") + (ch == 3 ? "RGB" : "grey") + " float32";
    texture_stats(out);
    return true;
}

bool texture_read_hdr(std::string_view b, TextureData* out, std::string* why) {
    size_t at = 0;
    const std::string_view magic = line_at(b, &at);
    if (!magic.starts_with("#?RADIANCE") && !magic.starts_with("#?RGBE")) return *why = "not a Radiance HDR", false;
    bool rgbe = true;
    for (;;) {  // (header lines, to a blank one)
        if (at >= b.size()) return *why = "a Radiance HDR's header has no end", false;
        const std::string_view l = line_at(b, &at);
        if (l.empty()) break;
        if (l.starts_with("FORMAT=") && l != "FORMAT=32-bit_rle_rgbe") rgbe = false;
    }
    if (!rgbe) return *why = "a Radiance HDR in XYZ, which is not read", false;
    const std::string res(line_at(b, &at));
    int w = 0, h = 0;
    char ys = 0, xs = 0, ya = 0, xa = 0;
    if (std::sscanf(res.c_str(), "%c%c %d %c%c %d", &ys, &ya, &h, &xs, &xa, &w) != 6 || ya != 'Y' || xa != 'X' || w <= 0 || h <= 0 || w > 65536 || h > 65536)
        return *why = "a Radiance HDR's size line is not read", false;
    // (What its lines take at the least, each byte of a run-length one in a
    // run of 127: a file with less has no such picture, and no room is made for it.)
    const u64 flat = static_cast<u64>(w) * 4, packed = w >= 8 && w < 32768 ? 4 + 4 * 2 * ((static_cast<u64>(w) + 126) / 127) : flat;
    if (static_cast<u64>(b.size() - std::min(at, b.size())) / std::min(flat, packed) < static_cast<u64>(h)) return *why = "the Radiance HDR is cut short", false;
    std::vector<u8> scan(static_cast<size_t>(w) * 4);
    out->w = w, out->h = h, out->channels = 3;
    out->px.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 3, 0);
    const u8* p = reinterpret_cast<const u8*>(b.data());
    for (int row = 0; row < h; ++row) {
        // A run-length line (2 2 and its width, then each of its four parts), else flat RGBE.
        if (at + 4 <= b.size() && p[at] == 2 && p[at + 1] == 2 && ((p[at + 2] << 8) | p[at + 3]) == w && w >= 8 && w < 32768) {
            at += 4;
            for (int c = 0; c < 4; ++c)
                for (int x = 0; x < w;) {
                    if (at >= b.size()) return *why = "the Radiance HDR is cut short", false;
                    int count = p[at++];
                    if (count > 128) {
                        count -= 128;
                        if (at >= b.size() || x + count > w) return *why = "a run past its line", false;
                        const u8 v = p[at++];
                        for (int k = 0; k < count; ++k) scan[static_cast<size_t>(x++) * 4 + static_cast<size_t>(c)] = v;
                    } else {
                        if (count == 0 || at + static_cast<size_t>(count) > b.size() || x + count > w) return *why = "a run past its line", false;
                        for (int k = 0; k < count; ++k) scan[static_cast<size_t>(x++) * 4 + static_cast<size_t>(c)] = p[at++];
                    }
                }
        } else {
            if (at + scan.size() > b.size()) return *why = "the Radiance HDR is cut short", false;
            std::memcpy(scan.data(), p + at, scan.size());
            at += scan.size();
        }
        const int y = ys == '-' ? row : h - 1 - row;  // (-Y: rows from the top)
        for (int x = 0; x < w; ++x) {
            const u8* e = &scan[static_cast<size_t>(x) * 4];
            const float f = e[3] ? std::ldexp(1.0f, static_cast<int>(e[3]) - 136) : 0.0f;
            const int xx = xs == '+' ? x : w - 1 - x;
            float* o = &out->px[(static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(xx)) * 3];
            o[0] = e[0] * f, o[1] = e[1] * f, o[2] = e[2] * f;
        }
    }
    out->format = "Radiance RGBE";
    texture_stats(out);
    return true;
}

bool texture_read_npy(std::string_view b, TextureData* out, std::string* why) {
    if (b.size() < 10 || std::memcmp(b.data(), "\x93NUMPY", 6) != 0) return *why = "not a NumPy array (.npy)", false;
    const int major = static_cast<u8>(b[6]);
    size_t hlen = 0, at = 0;
    if (major == 1) hlen = static_cast<u8>(b[8]) | static_cast<size_t>(static_cast<u8>(b[9])) << 8, at = 10;
    else if (b.size() >= 12) hlen = static_cast<u8>(b[8]) | static_cast<size_t>(static_cast<u8>(b[9])) << 8 | static_cast<size_t>(static_cast<u8>(b[10])) << 16 | static_cast<size_t>(static_cast<u8>(b[11])) << 24, at = 12;
    if (at + hlen > b.size()) return *why = "the .npy's header is cut short", false;
    const std::string header(b.substr(at, hlen));
    at += hlen;
    // {'descr': '<f4', 'fortran_order': False, 'shape': (480, 640, 3), }
    auto value_of = [&](const char* key) -> std::string {
        const size_t k = header.find(key);
        if (k == std::string::npos) return {};
        const size_t colon = header.find(':', k);
        size_t s = colon + 1;
        while (s < header.size() && header[s] == ' ') ++s;
        if (header[s] == '\'') return header.substr(s + 1, header.find('\'', s + 1) - s - 1);
        if (header[s] == '(') return header.substr(s + 1, header.find(')', s) - s - 1);
        return header.substr(s, header.find_first_of(",}", s) - s);
    };
    const std::string descr = value_of("'descr'"), shape = value_of("'shape'");
    const bool fortran = value_of("'fortran_order'").starts_with("True");
    std::vector<long> dims;
    for (size_t s = 0; s < shape.size();) {
        while (s < shape.size() && (shape[s] == ' ' || shape[s] == ',')) ++s;
        if (s >= shape.size()) break;
        dims.push_back(std::strtol(shape.c_str() + s, nullptr, 10));
        while (s < shape.size() && shape[s] != ',') ++s;
    }
    if (dims.empty() || dims.size() > 3 || descr.size() < 3) return *why = "an array of shape (" + shape + "): not a picture's", false;
    int h = dims.size() == 1 ? 1 : static_cast<int>(dims[0]), w = static_cast<int>(dims.size() == 1 ? dims[0] : dims[1]);
    const int ch = dims.size() == 3 ? static_cast<int>(dims[2]) : 1;
    if (w <= 0 || h <= 0 || ch < 1 || ch > 4 || w > 65536 || h > 65536) return *why = "an array of shape (" + shape + "): not a picture's (rows, columns, and 1 to 4 channels)", false;
    const char order = descr[0], kind = descr[1];
    const int size = std::atoi(descr.c_str() + 2);
    const bool swap = (order == '>' && little_endian_host()) || (order == '<' && !little_endian_host());
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h) * static_cast<size_t>(ch);
    if (size <= 0 || (b.size() - at) / static_cast<size_t>(size) < n) return *why = "the .npy is cut short", false;
    out->w = w, out->h = h, out->channels = ch;
    out->px.resize(n);
    for (size_t i = 0; i < n; ++i) {
        const char* p = b.data() + at + i * static_cast<size_t>(size);
        float v = 0;
        if (kind == 'f' && size == 4) v = read_as<float>(p, swap);
        else if (kind == 'f' && size == 8) v = static_cast<float>(read_as<double>(p, swap));
        else if (kind == 'u' && size == 1) v = static_cast<u8>(*p);
        else if (kind == 'u' && size == 2) v = read_as<u16>(p, swap);
        else if (kind == 'u' && size == 4) v = static_cast<float>(read_as<u32>(p, swap));
        else if (kind == 'i' && size == 1) v = static_cast<signed char>(*p);
        else if (kind == 'i' && size == 2) v = read_as<std::int16_t>(p, swap);
        else if (kind == 'i' && size == 4) v = static_cast<float>(read_as<i32>(p, swap));
        else if (kind == 'i' && size == 8) v = static_cast<float>(read_as<i64>(p, swap));
        else if (kind == 'b' && size == 1) v = *p ? 1.0f : 0.0f;
        else return *why = "an array of " + descr + ", which is not read", false;
        // (Fortran's order: its columns first)
        const size_t idx = fortran ? ((i % static_cast<size_t>(h)) * static_cast<size_t>(w) + (i / static_cast<size_t>(h)) % static_cast<size_t>(w)) * static_cast<size_t>(ch) + i / (static_cast<size_t>(w) * static_cast<size_t>(h)) : i;
        out->px[idx] = v;
    }
    out->format = "npy " + descr + " (" + shape + ")";
    texture_stats(out);
    return true;
}

namespace {

// OpenEXR's reads from the bytes in memory (texdata.hpp has them whole).
struct ExrBytes {
    std::string_view b;
};
int64_t exr_read_mem(exr_const_context_t, void* user, void* buffer, uint64_t sz, uint64_t offset, exr_stream_error_func_ptr_t) {
    const ExrBytes& m = *static_cast<const ExrBytes*>(user);
    if (offset >= m.b.size()) return 0;
    const uint64_t n = std::min<uint64_t>(sz, m.b.size() - offset);
    std::memcpy(buffer, m.b.data() + offset, n);
    return static_cast<int64_t>(n);
}
int64_t exr_size_mem(exr_const_context_t, void* user) { return static_cast<int64_t>(static_cast<const ExrBytes*>(user)->b.size()); }

}  // namespace

// OpenEXR (third_party/openexr: OpenEXRCore, every compression it has): the
// first part's full-resolution level, its channels R, G, B, A (else Y, else
// its first one alone) as float, rows from the data window's top.
bool texture_read_exr(std::string_view bytes, TextureData* out, std::string* why) {
    ExrBytes mem{bytes};
    exr_context_initializer_t init = EXR_DEFAULT_CONTEXT_INITIALIZER;
    init.user_data = &mem;
    init.read_fn = exr_read_mem;
    init.size_fn = exr_size_mem;
    exr_context_t ctx = nullptr;
    if (exr_start_read(&ctx, "picture.exr", &init) != EXR_ERR_SUCCESS) return *why = "not an OpenEXR file, or one it cannot read", false;
    struct Done {
        exr_context_t* c;
        ~Done() { exr_finish(c); }
    } done{&ctx};
    exr_attr_box2i_t dw{};
    const exr_attr_chlist_t* chl = nullptr;
    exr_storage_t storage = EXR_STORAGE_SCANLINE;
    if (exr_get_data_window(ctx, 0, &dw) != EXR_ERR_SUCCESS || exr_get_channels(ctx, 0, &chl) != EXR_ERR_SUCCESS || !chl || exr_get_storage(ctx, 0, &storage) != EXR_ERR_SUCCESS)
        return *why = "an OpenEXR file whose first part cannot be read", false;
    if (storage != EXR_STORAGE_SCANLINE && storage != EXR_STORAGE_TILED) return *why = "a deep OpenEXR file, which is not read", false;
    const i64 wide = i64{dw.max.x} - dw.min.x + 1, high = i64{dw.max.y} - dw.min.y + 1;
    if (wide <= 0 || high <= 0 || wide > 65536 || high > 65536) return *why = "an OpenEXR file of no size, or too large", false;
    const int w = static_cast<int>(wide), h = static_cast<int>(high);
    // Which channels, in which place: R G B A; else Y; else the first.
    std::vector<std::string> names;
    for (int i = 0; i < chl->num_channels; ++i) names.emplace_back(chl->entries[i].name.str, static_cast<size_t>(chl->entries[i].name.length));
    std::vector<std::string> want;
    for (const char* n : {"R", "G", "B", "A"})
        if (std::ranges::find(names, std::string(n)) != names.end()) want.emplace_back(n);
    if (want.empty() && std::ranges::find(names, std::string("Y")) != names.end()) want.emplace_back("Y");
    if (want.empty() && !names.empty()) want.push_back(names.front());
    if (want.empty()) return *why = "an OpenEXR file with no channels", false;
    // Its chunks: every so many lines, or the first level's tiles.
    int32_t per = 1, tx = 0, ty = 0;
    uint32_t xs = 0, ys = 0;
    if (storage == EXR_STORAGE_SCANLINE) {
        exr_get_scanlines_per_chunk(ctx, 0, &per);
        per = std::max(1, per);
    } else if (exr_get_tile_counts(ctx, 0, 0, 0, &tx, &ty) != EXR_ERR_SUCCESS || exr_get_tile_descriptor(ctx, 0, &xs, &ys, nullptr, nullptr) != EXR_ERR_SUCCESS) {
        return *why = "an OpenEXR file whose tiles cannot be counted", false;
    }
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h) * want.size();
    // (For a large one, whether the file holds that much, before room is
    // made for it: its chunks are all there, and pack no better than
    // deflate can, 1032 to 1, half floats made whole ones.)
    if (n * sizeof(float) > kExrTrusted) {
        u64 packed = 0;
        bool all = true;
        exr_chunk_info_t ci{};
        for (int y = dw.min.y; storage == EXR_STORAGE_SCANLINE && all && y <= dw.max.y; y += per) all = exr_read_scanline_chunk_info(ctx, 0, y, &ci) == EXR_ERR_SUCCESS, packed += ci.packed_size;
        for (int k = 0; all && k < tx * ty; ++k) all = exr_read_tile_chunk_info(ctx, 0, k % tx, k / tx, 0, 0, &ci) == EXR_ERR_SUCCESS, packed += ci.packed_size;
        if (!all || n * sizeof(float) / (2 * kDeflateMost) > packed) return *why = "the OpenEXR file is cut short", false;
    }
    out->w = w, out->h = h, out->channels = static_cast<int>(want.size());
    out->px.assign(n, std::numeric_limits<float>::quiet_NaN());
    // Each chunk (lines, or tiles of the first level) decoded straight into its place, as float.
    // (x0, y0: the chunk's place in the picture; a tile's chunk info has its index, not its pixels)
    auto decode = [&](exr_chunk_info_t& ci, int x0, int y0) -> bool {
        exr_decode_pipeline_t dec{};
        if (exr_decoding_initialize(ctx, 0, &ci, &dec) != EXR_ERR_SUCCESS) return false;
        for (int c = 0; c < dec.channel_count; ++c) {
            exr_coding_channel_info_t& ch = dec.channels[c];
            const auto at = std::ranges::find(want, std::string(ch.channel_name));
            if (at == want.end() || ch.x_samples != 1 || ch.y_samples != 1) {
                ch.decode_to_ptr = nullptr;  // (not wanted, or subsampled: skipped)
                continue;
            }
            const int k = static_cast<int>(at - want.begin());
            ch.decode_to_ptr = reinterpret_cast<uint8_t*>(&out->px[(static_cast<size_t>(y0) * static_cast<size_t>(w) + static_cast<size_t>(x0)) * want.size() + static_cast<size_t>(k)]);
            ch.user_pixel_stride = static_cast<int32_t>(sizeof(float) * want.size());
            ch.user_line_stride = static_cast<int32_t>(sizeof(float) * want.size() * static_cast<size_t>(w));
            ch.user_data_type = EXR_PIXEL_FLOAT;
            ch.user_bytes_per_element = sizeof(float);
        }
        const bool ok = exr_decoding_choose_default_routines(ctx, 0, &dec) == EXR_ERR_SUCCESS && exr_decoding_run(ctx, 0, &dec) == EXR_ERR_SUCCESS;
        exr_decoding_destroy(ctx, &dec);
        return ok;
    };
    if (storage == EXR_STORAGE_SCANLINE) {
        for (int y = dw.min.y; y <= dw.max.y; y += per) {
            exr_chunk_info_t ci{};
            if (exr_read_scanline_chunk_info(ctx, 0, y, &ci) != EXR_ERR_SUCCESS || !decode(ci, ci.start_x - dw.min.x, ci.start_y - dw.min.y)) return *why = "an OpenEXR file whose lines cannot be read", false;
        }
    } else {
        for (int j = 0; j < ty; ++j)
            for (int i = 0; i < tx; ++i) {
                exr_chunk_info_t ci{};
                if (exr_read_tile_chunk_info(ctx, 0, i, j, 0, 0, &ci) != EXR_ERR_SUCCESS) return *why = "an OpenEXR file whose tiles cannot be read", false;
                if (!decode(ci, i * static_cast<int>(xs), j * static_cast<int>(ys))) return *why = "an OpenEXR file whose tiles cannot be read", false;
            }
    }
    std::string list;
    for (const std::string& channel : want) list += channel;
    out->format = "OpenEXR " + list + (storage == EXR_STORAGE_TILED ? " tiled" : "");
    texture_stats(out);
    return true;
}

// PNG, read here rather than by the picture store (which makes RGBA8 of
// everything): every bit depth and colour type, 16-bit kept, the values as
// stored over the largest (65535, 255, or 2^depth - 1; a palette's entries
// over 255), with no gamma applied, so a depth map or a mask reads as its
// numbers. Interlaced (Adam7) too. Its colour types: grey, grey and alpha,
// RGB, RGBA, palette (made RGB or RGBA, with tRNS's alphas); tRNS's one
// transparent grey or RGB makes an alpha channel too.
bool texture_read_png(std::string_view b, TextureData* out, std::string* why) {
    static constexpr char kSig[] = "\x89PNG\r\n\x1a\n";
    if (b.size() < 8 || std::memcmp(b.data(), kSig, 8) != 0) return *why = "not a PNG", false;
    auto be32 = [&](size_t at) { return static_cast<u32>(static_cast<u8>(b[at])) << 24 | static_cast<u32>(static_cast<u8>(b[at + 1])) << 16 | static_cast<u32>(static_cast<u8>(b[at + 2])) << 8 | static_cast<u8>(b[at + 3]); };
    u32 w = 0, h = 0;
    int depth = 0, type = -1, interlace = 0;
    std::string idat, plte, trns;
    for (size_t at = 8; at + 12 <= b.size();) {
        const u32 len = be32(at);
        if (len > b.size() - at - 12) return *why = "the PNG is cut short", false;
        const std::string_view kind = b.substr(at + 4, 4), data = b.substr(at + 8, len);
        if (kind == "IHDR" && len >= 13) {
            w = be32(at + 8), h = be32(at + 12);
            depth = static_cast<u8>(data[8]), type = static_cast<u8>(data[9]), interlace = static_cast<u8>(data[12]);
        } else if (kind == "PLTE") plte = data;
        else if (kind == "tRNS") trns = data;
        else if (kind == "IDAT") idat += data;
        else if (kind == "IEND") break;
        at += 12 + len;
    }
    static constexpr int kSamples[7] = {1, 0, 3, 1, 2, 0, 4};
    const bool ok_depth = (type == 0 && (depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16)) || (type == 3 && depth <= 8 && depth > 0 && (depth & (depth - 1)) == 0) ||
                          ((type == 2 || type == 4 || type == 6) && (depth == 8 || depth == 16));
    if (w == 0 || h == 0 || !ok_depth) return *why = "the PNG's header is not one blit reads", false;
    if (w > 65536 || h > 65536 || static_cast<u64>(w) * h > (u64{1} << 28)) return *why = "the PNG is too large to read as data", false;
    if (type == 3 && (plte.empty() || plte.size() % 3)) return *why = "the PNG's palette is missing", false;
    const int samples = kSamples[type], bpp = std::max(1, samples * depth / 8);  // bytes a pixel, for the filters

    // The seven passes of Adam7, or one pass of the whole.
    struct Pass {
        int x0, y0, dx, dy;
    };
    static constexpr Pass kAdam7[7] = {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4}, {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}};
    static constexpr Pass kWhole[1] = {{0, 0, 1, 1}};
    const Pass* passes = interlace ? kAdam7 : kWhole;
    const int npasses = interlace ? 7 : 1;
    size_t need = 0;
    for (int p = 0; p < npasses; ++p) {
        const u64 pw = (w + static_cast<u32>(passes[p].dx - passes[p].x0 - 1)) / static_cast<u32>(passes[p].dx), ph = (h + static_cast<u32>(passes[p].dy - passes[p].y0 - 1)) / static_cast<u32>(passes[p].dy);
        if (pw && ph) need += ph * (1 + (pw * static_cast<u64>(samples * depth) + 7) / 8);
    }
    if (need / kDeflateMost > idat.size()) return *why = "the PNG's pixels are cut short or damaged", false;  // (before room is made for them)
    std::string raw(need, '\0');
    z_stream z{};
    if (inflateInit(&z) != Z_OK) return *why = "zlib could not start", false;
    z.next_in = reinterpret_cast<Bytef*>(idat.data()), z.avail_in = static_cast<uInt>(idat.size());
    z.next_out = reinterpret_cast<Bytef*>(raw.data()), z.avail_out = static_cast<uInt>(raw.size());
    const int zr = inflate(&z, Z_FINISH);
    const size_t got = raw.size() - z.avail_out;
    inflateEnd(&z);
    if ((zr != Z_STREAM_END && zr != Z_BUF_ERROR && zr != Z_OK) || got < need) return *why = "the PNG's pixels are cut short or damaged", false;

    // Channels: a palette's RGB (and A where tRNS has alphas); grey or RGB gain an alpha where tRNS names a colour.
    const bool key = !trns.empty() && (type == 0 || type == 2);
    out->channels = type == 3 ? (trns.empty() ? 3 : 4) : samples + (key ? 1 : 0);
    out->w = static_cast<int>(w), out->h = static_cast<int>(h);
    out->px.assign(static_cast<size_t>(w) * h * static_cast<size_t>(out->channels), 0.0f);
    const float top = depth == 16 ? 65535.0f : static_cast<float>((1 << depth) - 1);
    u32 keyv[3] = {0, 0, 0};
    if (key)
        for (int c = 0; c < (type == 0 ? 1 : 3) && static_cast<size_t>(c * 2 + 1) < trns.size(); ++c) keyv[c] = static_cast<u32>(static_cast<u8>(trns[static_cast<size_t>(c) * 2])) << 8 | static_cast<u8>(trns[static_cast<size_t>(c) * 2 + 1]);

    size_t at = 0;
    for (int p = 0; p < npasses; ++p) {
        const Pass& ps = passes[p];
        const u32 pw = (w + static_cast<u32>(ps.dx - ps.x0 - 1)) / static_cast<u32>(ps.dx), ph = (h + static_cast<u32>(ps.dy - ps.y0 - 1)) / static_cast<u32>(ps.dy);
        if (!pw || !ph) continue;
        const size_t stride = (static_cast<size_t>(pw) * static_cast<size_t>(samples * depth) + 7) / 8;
        std::vector<u8> prev(stride, 0), cur(stride);
        for (u32 y = 0; y < ph; ++y) {
            const u8 filter = static_cast<u8>(raw[at]);
            std::memcpy(cur.data(), raw.data() + at + 1, stride);
            at += 1 + stride;
            for (size_t i = 0; i < stride; ++i) {
                const int a = i >= static_cast<size_t>(bpp) ? cur[i - static_cast<size_t>(bpp)] : 0, up = prev[i], c = i >= static_cast<size_t>(bpp) ? prev[i - static_cast<size_t>(bpp)] : 0;
                int add = 0;
                if (filter == 1) add = a;
                else if (filter == 2) add = up;
                else if (filter == 3) add = (a + up) / 2;
                else if (filter == 4) {
                    const int q = a + up - c, pa = std::abs(q - a), pb = std::abs(q - up), pc = std::abs(q - c);
                    add = pa <= pb && pa <= pc ? a : pb <= pc ? up : c;
                } else if (filter != 0) return *why = "the PNG has a row filter that does not exist", false;
                cur[i] = static_cast<u8>(cur[i] + add);
            }
            auto sample = [&](u32 x, int s) -> u32 {
                if (depth == 16) {
                    const size_t o = (static_cast<size_t>(x) * static_cast<size_t>(samples) + static_cast<size_t>(s)) * 2;
                    return static_cast<u32>(cur[o]) << 8 | cur[o + 1];
                }
                if (depth == 8) return cur[static_cast<size_t>(x) * static_cast<size_t>(samples) + static_cast<size_t>(s)];
                const size_t bit = static_cast<size_t>(x) * static_cast<size_t>(depth);
                return (cur[bit / 8] >> (8 - depth - static_cast<int>(bit % 8))) & ((1u << depth) - 1);
            };
            const u32 oy = static_cast<u32>(ps.y0) + y * static_cast<u32>(ps.dy);
            for (u32 x = 0; x < pw; ++x) {
                const u32 ox = static_cast<u32>(ps.x0) + x * static_cast<u32>(ps.dx);
                float* o = &out->px[(static_cast<size_t>(oy) * w + ox) * static_cast<size_t>(out->channels)];
                if (type == 3) {
                    const u32 i = sample(x, 0);
                    if (i * 3 + 2 >= plte.size()) return *why = "the PNG names a colour its palette lacks", false;
                    for (int c = 0; c < 3; ++c) o[c] = static_cast<float>(static_cast<u8>(plte[i * 3 + static_cast<u32>(c)])) / 255.0f;
                    if (out->channels == 4) o[3] = i < trns.size() ? static_cast<float>(static_cast<u8>(trns[i])) / 255.0f : 1.0f;
                    continue;
                }
                bool keyed = key;
                for (int s = 0; s < samples; ++s) {
                    const u32 v = sample(x, s);
                    o[s] = static_cast<float>(v) / top;
                    if (key && v != keyv[s]) keyed = false;
                }
                if (key) o[samples] = keyed ? 0.0f : 1.0f;
            }
            std::swap(prev, cur);
        }
    }
    static constexpr const char* kTypes[7] = {"grey", "", "RGB", "palette", "grey+alpha", "", "RGBA"};
    out->format = std::string("PNG ") + kTypes[type] + " " + std::to_string(depth) + "-bit" + (interlace ? " interlaced" : "");
    out->encoded = true;
    texture_stats(out);
    return true;
}

bool texture_png_deep(std::string_view b) { return b.size() >= 26 && std::memcmp(b.data(), "\x89PNG\r\n\x1a\n", 8) == 0 && b.substr(12, 4) == "IHDR" && static_cast<u8>(b[24]) == 16; }

std::string texture_write_npy(const TextureData& t) {
    static_assert(std::endian::native == std::endian::little);
    std::string head = "{'descr': '<f4', 'fortran_order': False, 'shape': (" + std::to_string(t.h) + ", " + std::to_string(t.w) + (t.channels > 1 ? ", " + std::to_string(t.channels) : "") + "), }";
    head.append(63 - (10 + head.size()) % 64, ' ');
    head += '\n';
    std::string out("\x93NUMPY\x01\x00", 8);
    out += static_cast<char>(head.size() & 255);
    out += static_cast<char>(head.size() >> 8);
    out += head;
    out.append(reinterpret_cast<const char*>(t.px.data()), t.px.size() * sizeof(float));
    return out;
}

bool texture_path(std::string_view path) {
    std::string ext(path.substr(std::min(path.size(), path.find_last_of('.') + 1)));
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return path.find('.') != std::string_view::npos && (ext == "pfm" || ext == "hdr" || ext == "npy" || ext == "exr");
}

bool texture_read(const std::string& name, std::string_view bytes, TextureData* out, std::string* why) {
    std::string ext = name.substr(std::min(name.size(), name.find_last_of('.') + 1));
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext == "pfm") return texture_read_pfm(bytes, out, why);
    if (ext == "hdr") return texture_read_hdr(bytes, out, why);
    if (ext == "npy") return texture_read_npy(bytes, out, why);
    if (ext == "exr") return texture_read_exr(bytes, out, why);
    if (ext == "png") return texture_read_png(bytes, out, why);
    return *why = "not a picture read as data (.pfm, .hdr, .npy, .exr, .png)", false;
}

void texture_stats(TextureData* t) {
    t->lo = std::numeric_limits<float>::max(), t->hi = std::numeric_limits<float>::lowest();
    t->nans = t->infs = 0;
    for (const float v : t->px) {
        if (std::isnan(v)) ++t->nans;
        else if (std::isinf(v)) ++t->infs;
        else t->lo = std::min(t->lo, v), t->hi = std::max(t->hi, v);
    }
    if (t->lo > t->hi) t->lo = t->hi = 0;
}

void texture_transform(const TextureData& t, const TextureView& v, int x0, int y0, int w, int h, int step, std::vector<u8>* out) {
    step = std::max(1, step);
    const int ow = (w + step - 1) / step, oh = (h + step - 1) / step;
    out->assign(static_cast<size_t>(ow) * static_cast<size_t>(oh) * 4, 0);
    const float gain = std::exp2(v.exposure);
    const float lo = v.auto_range ? t.lo : v.lo, hi = v.auto_range ? t.hi : v.hi;
    const float span = hi > lo ? hi - lo : 1.0f;
    const bool one = v.channel >= 0 || t.channels == 1;
    for (int oy = 0; oy < oh; ++oy)
        for (int ox = 0; ox < ow; ++ox) {
            const int x = x0 + ox * step, y = y0 + oy * step;
            u8* o = &(*out)[(static_cast<size_t>(oy) * static_cast<size_t>(ow) + static_cast<size_t>(ox)) * 4];
            o[3] = 255;
            if (x < 0 || y < 0 || x >= t.w || y >= t.h) {
                o[3] = 0;
                continue;
            }
            float rgb[3];
            bool nan = false, inf = false;
            if (one) {
                float raw = t.at(x, y, v.channel >= 0 ? std::min(v.channel, t.channels - 1) : 0);
                if (v.absolute) raw = std::fabs(raw);
                nan = std::isnan(raw), inf = std::isinf(raw);
                const float n = ((raw - lo) / span) * gain;
                if (v.colour_map) viridis(n, rgb);
                else rgb[0] = rgb[1] = rgb[2] = std::clamp(v.srgb ? srgb_fast(n) : n, 0.0f, 1.0f);
            } else {
                for (int c = 0; c < 3; ++c) {
                    float raw = t.at(x, y, std::min(c, t.channels - 1));
                    if (v.absolute) raw = std::fabs(raw);
                    nan = nan || std::isnan(raw), inf = inf || std::isinf(raw);
                    // (as it is, scaled by the exposure: colour data is in [0, 1], HDR's above; a range chosen: that range)
                    float n = v.auto_range ? raw * gain : ((raw - lo) / span) * gain;
                    n = std::clamp(n, 0.0f, 1.0f);
                    rgb[c] = v.srgb ? srgb_fast(n) : n;
                }
                if (t.channels == 4) o[3] = static_cast<u8>(std::lround(std::clamp(t.at(x, y, 3), 0.0f, 1.0f) * 255));
            }
            if (v.mark_nan && nan) rgb[0] = 1, rgb[1] = 0, rgb[2] = 1;
            else if (v.mark_nan && inf) rgb[0] = 1, rgb[1] = 1, rgb[2] = 0;
            for (int c = 0; c < 3; ++c) o[c] = static_cast<u8>(std::lround(std::clamp(rgb[c], 0.0f, 1.0f) * 255));
        }
}

std::string texture_value(const TextureData& t, int x, int y) {
    if (x < 0 || y < 0 || x >= t.w || y >= t.h) return {};
    static constexpr const char* kNames[4] = {"R", "G", "B", "A"};
    std::string out = std::to_string(x) + "," + std::to_string(y);
    for (int c = 0; c < t.channels; ++c) {
        char b[48];
        const float v = t.at(x, y, c);
        std::snprintf(b, sizeof b, "  %s %.6g", t.channels == 1 ? "" : kNames[c], static_cast<double>(v));
        out += b;
    }
    return out;
}

}  // namespace blit

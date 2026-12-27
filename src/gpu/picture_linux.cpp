// Image files, SVG and PDF pages on Linux (see picture.h), as picture_mac.m
// has them from the system's ImageIO, AppKit and PDFKit.
//
// PNG (animated PNG too), JPEG, GIF (and its animations) and WebP (and its
// animations) are read by their own libraries, linked in: they are small,
// and cost nothing at startup. SVG is drawn by librsvg through cairo,
// loaded the first time one is wanted (as HarfBuzz is, shape.cpp): they
// bring GLib and much more with them, which a run that shows none should
// not pay for. PDFs are read by poppler's programs, run apart (below).
// What comes out is 8-bit RGBA
// with its colours multiplied by alpha, as the GPU blends them, made
// smaller as it is read when it is larger than wanted. A web address is
// fetched by curl.
#include "entities.hpp"
#include "picture.h"
#include "process.hpp"
#include "utf8.hpp"

#include <dlfcn.h>
#include <fcntl.h>
#include <gif_lib.h>
#include <png.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <turbojpeg.h>
#include <unistd.h>
#include <webp/decode.h>
#include <webp/demux.h>
#include <zlib.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <iterator>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if BLIT_HAVE_RSVG
#include <cairo.h>
#include <librsvg/rsvg.h>
#endif

extern char** environ;

namespace {

void say(char* err, size_t size, const char* what) {
    if (err && size) std::snprintf(err, size, "%s", what);
}

// What is read whole at most: a picture of more pixels (a small file can
// say it is enormous) is not read, rather than take gigabytes.
// (A fuzzer's build, 20 times slower, tries more pictures with a lower limit.)
#ifdef FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION
constexpr size_t kMostPixels = size_t{1} << 24;
constexpr unsigned long long kMostPlayed = 1ull << 26;
#else
constexpr size_t kMostPixels = size_t{1} << 28;
constexpr unsigned long long kMostPlayed = BLIT_FRAMES_MOST_PIXELS;
#endif

bool too_many(long long w, long long h) { return w <= 0 || h <= 0 || static_cast<unsigned long long>(w) * static_cast<unsigned long long>(h) > kMostPixels; }

// (An animation's: a file of a few hundred bytes can say hours of work.)
bool too_many_frames(int w, int h, int frames) {
    return too_many(w, h) || static_cast<unsigned long long>(w) * static_cast<unsigned long long>(h) > kMostPlayed / static_cast<unsigned long long>(std::max(frames, 1));
}

uint32_t be32(const uint8_t* p) { return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[2]) << 8 | p[3]; }
uint16_t be16(const uint8_t* p) { return static_cast<uint16_t>(p[0] << 8 | p[1]); }

// A picture being made: w by h pixels of RGBA (multiplied by alpha once
// premultiply() has been run over it), of a picture full_w by full_h (0:
// the same; a JPEG may be read smaller than it is).
struct Pixels {
    std::vector<uint8_t> px;
    int w = 0, h = 0;
    int full_w = 0, full_h = 0;
};

void premultiply(uint8_t* p, size_t pixels) {
    for (size_t i = 0; i < pixels; ++i, p += 4) {
        const unsigned a = p[3];
        if (a == 255) continue;
        p[0] = static_cast<uint8_t>((p[0] * a + 127) / 255);
        p[1] = static_cast<uint8_t>((p[1] * a + 127) / 255);
        p[2] = static_cast<uint8_t>((p[2] * a + 127) / 255);
    }
}

// The pixels made smaller (or copied, at the same size), each the mean of
// the pixels it stands for.
void shrink(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw, int dh) {
    if (sw == dw && sh == dh) {
        std::memcpy(dst, src, static_cast<size_t>(sw) * static_cast<size_t>(sh) * 4);
        return;
    }
    for (int y = 0; y < dh; ++y) {
        const int y0 = static_cast<int>(static_cast<long long>(y) * sh / dh);
        const int y1 = std::max(y0 + 1, static_cast<int>(static_cast<long long>(y + 1) * sh / dh));
        for (int x = 0; x < dw; ++x) {
            const int x0 = static_cast<int>(static_cast<long long>(x) * sw / dw);
            const int x1 = std::max(x0 + 1, static_cast<int>(static_cast<long long>(x + 1) * sw / dw));
            unsigned long long sum[4] = {};
            for (int yy = y0; yy < y1 && yy < sh; ++yy) {
                const uint8_t* row = src + (static_cast<size_t>(yy) * static_cast<size_t>(sw) + static_cast<size_t>(x0)) * 4;
                for (int xx = x0; xx < x1 && xx < sw; ++xx, row += 4)
                    for (int c = 0; c < 4; ++c) sum[c] += row[c];
            }
            const unsigned long long n = static_cast<unsigned long long>(std::min(y1, sh) - y0) * static_cast<unsigned long long>(std::min(x1, sw) - x0);
            uint8_t* o = dst + (static_cast<size_t>(y) * static_cast<size_t>(dw) + static_cast<size_t>(x)) * 4;
            for (int c = 0; c < 4; ++c) o[c] = static_cast<uint8_t>((sum[c] + n / 2) / n);
        }
    }
}

// The size a picture is read at: its own, or smaller so that its longer
// side is at most max_side.
void fit(int w, int h, int max_side, int* ow, int* oh) {
    const double k = std::min(1.0, static_cast<double>(max_side) / std::max(w, h));
    *ow = std::max(1, static_cast<int>(std::lround(w * k)));
    *oh = std::max(1, static_cast<int>(std::lround(h * k)));
}

// A finished picture handed out: premultiplied pixels made smaller if need be.
int hand_out(Pixels& p, int max_side, const char* kind, int frames, BlitPicture* out, char* err, size_t err_size) {
    premultiply(p.px.data(), static_cast<size_t>(p.w) * static_cast<size_t>(p.h));
    int w, h;
    fit(p.w, p.h, max_side, &w, &h);
    out->rgba = static_cast<uint8_t*>(std::malloc(static_cast<size_t>(w) * static_cast<size_t>(h) * 4));
    if (!out->rgba) {
        say(err, err_size, "no memory for the picture");
        return 0;
    }
    shrink(p.px.data(), p.w, p.h, out->rgba, w, h);
    out->w = w;
    out->h = h;
    out->full_w = p.full_w ? p.full_w : p.w;
    out->full_h = p.full_h ? p.full_h : p.h;
    out->frames = frames;
    std::snprintf(out->kind, sizeof out->kind, "%s", kind);
    return 1;
}

// ---------------------------------------------------------------- PNG

bool decode_png(const void* data, size_t size, Pixels* p) {
    png_image img{};
    img.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&img, data, size)) return false;
    if (too_many(img.width, img.height)) {
        png_image_free(&img);
        return false;
    }
    img.format = PNG_FORMAT_RGBA;
    p->px.resize(PNG_IMAGE_SIZE(img));
    if (!png_image_finish_read(&img, nullptr, p->px.data(), 0, nullptr)) {
        png_image_free(&img);
        return false;
    }
    p->w = static_cast<int>(img.width);
    p->h = static_cast<int>(img.height);
    return true;
}

// An animated PNG's frames: libpng reads none of its own, so each is made
// into a PNG of its own (the file's header with the frame's size, the
// chunks every frame shares, the frame's data as IDAT) and read as one,
// then laid on a canvas as the frame says (APNG's dispose and blend).
struct Apng {
    std::vector<uint8_t> ihdr;               // its data
    std::vector<std::vector<uint8_t>> keep;  // whole chunks every frame needs (PLTE, tRNS, gAMA ...)
    struct Frame {
        uint32_t w = 0, h = 0, x = 0, y = 0;
        int ms = 100;
        uint8_t dispose = 0, blend = 0;
        std::vector<uint8_t> data;  // its compressed image
    };
    std::vector<Frame> frames;
    uint32_t loops = 0;
};

bool parse_apng(const uint8_t* b, size_t size, Apng* a) {
    if (size < 8 || std::memcmp(b, "\x89PNG\r\n\x1a\n", 8)) return false;
    bool animated = false, seen_idat = false;
    Apng::Frame* cur = nullptr;
    bool cur_from_idat = false;
    for (size_t at = 8; at + 12 <= size;) {
        const uint32_t len = be32(b + at);
        if (len > size - at - 12) return false;
        const uint8_t* type = b + at + 4;
        const uint8_t* d = b + at + 8;
        if (!std::memcmp(type, "IHDR", 4) && len == 13) {
            a->ihdr.assign(d, d + len);
        } else if (!std::memcmp(type, "acTL", 4) && len == 8) {
            animated = true;
            a->loops = be32(d + 4);
        } else if (!std::memcmp(type, "fcTL", 4) && len == 26) {
            Apng::Frame f;
            f.w = be32(d + 4), f.h = be32(d + 8), f.x = be32(d + 12), f.y = be32(d + 16);
            const unsigned num = be16(d + 20), den = be16(d + 22) ? be16(d + 22) : 100;
            f.ms = static_cast<int>(std::lround(1000.0 * num / den));
            f.dispose = d[24], f.blend = d[25];
            a->frames.push_back(std::move(f));
            cur = &a->frames.back();
            cur_from_idat = !seen_idat;
        } else if (!std::memcmp(type, "IDAT", 4)) {
            seen_idat = true;
            if (cur && cur_from_idat) cur->data.insert(cur->data.end(), d, d + len);  // (no fcTL before it: the default image, no frame)
        } else if (!std::memcmp(type, "fdAT", 4) && len >= 4) {
            if (cur) cur->data.insert(cur->data.end(), d + 4, d + len);
        } else if (!seen_idat && (!std::memcmp(type, "PLTE", 4) || !std::memcmp(type, "tRNS", 4) || !std::memcmp(type, "gAMA", 4) ||
                                  !std::memcmp(type, "cHRM", 4) || !std::memcmp(type, "sRGB", 4) || !std::memcmp(type, "iCCP", 4))) {
            a->keep.emplace_back(b + at, b + at + 12 + len);
        } else if (!std::memcmp(type, "IEND", 4)) {
            break;
        }
        at += 12 + len;
    }
    return animated && a->ihdr.size() == 13 && !a->frames.empty();
}

void put_chunk(std::vector<uint8_t>& out, const char* type, const uint8_t* d, size_t len) {
    const uint8_t l[4] = {static_cast<uint8_t>(len >> 24), static_cast<uint8_t>(len >> 16), static_cast<uint8_t>(len >> 8), static_cast<uint8_t>(len)};
    out.insert(out.end(), l, l + 4);
    const size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    if (len) out.insert(out.end(), d, d + len);
    const uLong crc = crc32(0, out.data() + start, static_cast<uInt>(4 + len));
    const uint8_t c[4] = {static_cast<uint8_t>(crc >> 24), static_cast<uint8_t>(crc >> 16), static_cast<uint8_t>(crc >> 8), static_cast<uint8_t>(crc)};
    out.insert(out.end(), c, c + 4);
}

bool decode_apng_frame(const Apng& a, const Apng::Frame& f, Pixels* p) {
    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    uint8_t ihdr[13];
    std::memcpy(ihdr, a.ihdr.data(), 13);
    for (int i = 0; i < 4; ++i) ihdr[i] = static_cast<uint8_t>(f.w >> (24 - 8 * i)), ihdr[4 + i] = static_cast<uint8_t>(f.h >> (24 - 8 * i));
    put_chunk(png, "IHDR", ihdr, 13);
    for (const std::vector<uint8_t>& k : a.keep) png.insert(png.end(), k.begin(), k.end());
    put_chunk(png, "IDAT", f.data.data(), f.data.size());
    put_chunk(png, "IEND", nullptr, 0);
    return decode_png(png.data(), png.size(), p);
}

// The frames laid on the canvas one after another; each, whole as it is
// shown, handed to `show` (straight colours, not yet multiplied by alpha),
// which says false when it needs no more of them.
template <class Show>
bool play_apng(const Apng& a, int w, int h, Show&& show) {
    std::vector<uint8_t> canvas(static_cast<size_t>(w) * static_cast<size_t>(h) * 4, 0), before;
    for (size_t i = 0; i < a.frames.size(); ++i) {
        const Apng::Frame& f = a.frames[i];
        // (One that does not lie whole on the canvas is no frame APNG allows:
        // nothing of it is drawn, nor cleared after it.)
        const bool inside = static_cast<uint64_t>(f.x) + f.w <= static_cast<uint64_t>(w) && static_cast<uint64_t>(f.y) + f.h <= static_cast<uint64_t>(h);
        if (!inside) {
            if (!show(i, canvas.data(), f.ms)) return true;
            continue;
        }
        Pixels p;
        const bool ok = !f.data.empty() && decode_apng_frame(a, f, &p);
        if (f.dispose == 2) before = canvas;
        if (ok) {
            for (uint32_t y = 0; y < f.h; ++y) {
                const uint8_t* s = p.px.data() + static_cast<size_t>(y) * f.w * 4;
                uint8_t* d = canvas.data() + ((static_cast<size_t>(f.y) + y) * static_cast<size_t>(w) + f.x) * 4;
                for (uint32_t x = 0; x < f.w; ++x, s += 4, d += 4) {
                    if (f.blend == 0 || s[3] == 255) {
                        std::memcpy(d, s, 4);
                    } else if (s[3]) {  // (over what is there, in straight colours)
                        const float sa = s[3] / 255.0f, da = d[3] / 255.0f, oa = sa + da * (1 - sa);
                        for (int c = 0; c < 3; ++c) d[c] = static_cast<uint8_t>(std::lround((s[c] * sa + d[c] * da * (1 - sa)) / oa));
                        d[3] = static_cast<uint8_t>(std::lround(oa * 255));
                    }
                }
            }
        }
        if (!show(i, canvas.data(), f.ms)) return true;
        if (f.dispose == 1) {
            for (uint32_t y = 0; y < f.h; ++y)
                std::memset(canvas.data() + ((static_cast<size_t>(f.y) + y) * static_cast<size_t>(w) + f.x) * 4, 0, static_cast<size_t>(f.w) * 4);
        } else if (f.dispose == 2 && !before.empty()) {
            canvas.swap(before);
        }
    }
    return true;
}

// ---------------------------------------------------------------- JPEG

// The orientation a camera wrote in a JPEG's Exif (1: upright).
int jpeg_orientation(const uint8_t* b, size_t size) {
    for (size_t at = 2; at + 4 <= size && b[at] == 0xFF;) {
        const uint8_t marker = b[at + 1];
        const size_t len = be16(b + at + 2);
        if (marker == 0xDA || len < 2 || at + 2 + len > size) break;  // (the image data: no Exif after it)
        const uint8_t* d = b + at + 4;
        if (marker == 0xE1 && len >= 16 && !std::memcmp(d, "Exif\0\0", 6)) {
            const uint8_t* t = d + 6;
            const size_t tn = len - 8;
            const bool le = t[0] == 'I';
            auto u16 = [&](size_t o) { return o + 2 <= tn ? (le ? static_cast<unsigned>(t[o] | t[o + 1] << 8) : static_cast<unsigned>(t[o] << 8 | t[o + 1])) : 0u; };
            auto u32 = [&](size_t o) { return o + 4 <= tn ? (le ? static_cast<size_t>(u16(o) | static_cast<size_t>(u16(o + 2)) << 16) : static_cast<size_t>(u16(o)) << 16 | u16(o + 2)) : 0; };
            const size_t ifd = u32(4);
            const unsigned n = u16(ifd);
            for (unsigned i = 0; i < n; ++i) {
                const size_t e = ifd + 2 + 12 * static_cast<size_t>(i);
                if (u16(e) == 0x0112) return static_cast<int>(u16(e + 8));
            }
            return 1;
        }
        at += 2 + len;
    }
    return 1;
}

// The picture turned the right way up, as the camera said it was held.
void orient(Pixels* p, int o) {
    if (o < 2 || o > 8) return;
    const bool swap = o >= 5;
    const int w = p->w, h = p->h, nw = swap ? h : w, nh = swap ? w : h;
    std::vector<uint8_t> out(p->px.size());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            int nx = x, ny = y;
            switch (o) {
                case 2: nx = w - 1 - x; break;
                case 3: nx = w - 1 - x, ny = h - 1 - y; break;
                case 4: ny = h - 1 - y; break;
                case 5: nx = y, ny = x; break;
                case 6: nx = h - 1 - y, ny = x; break;
                case 7: nx = h - 1 - y, ny = w - 1 - x; break;
                case 8: nx = y, ny = w - 1 - x; break;
                default: break;
            }
            std::memcpy(out.data() + (static_cast<size_t>(ny) * static_cast<size_t>(nw) + static_cast<size_t>(nx)) * 4,
                        p->px.data() + (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4, 4);
        }
    p->px.swap(out);
    p->w = nw;
    p->h = nh;
}

// A JPEG, decoded at the smallest of the sizes its decoder can make
// cheaply (an eighth, a quarter, ...) that is still at least max_side on
// its longer side, where it is larger than that.
bool decode_jpeg(const void* data, size_t size, int max_side, Pixels* p) {
    // (TurboJPEG's first interface: the one libjpeg-turbo 2, which most
    // systems in use still have, knows, and which 3 keeps.)
    const auto* jpeg = static_cast<const unsigned char*>(data);
    const auto jpeg_size = static_cast<unsigned long>(size);
    tjhandle tj = tjInitDecompress();
    if (!tj) return false;
    int fw = 0, fh = 0, subsampling = 0, colours = 0;
    bool ok = tjDecompressHeader3(tj, jpeg, jpeg_size, &fw, &fh, &subsampling, &colours) == 0 && fw > 0 && fh > 0;
    if (ok) {
        int n = 0;
        tjscalingfactor* factors = tjGetScalingFactors(&n);
        tjscalingfactor best{1, 1};
        for (int i = 0; factors && i < n; ++i) {
            const tjscalingfactor& f = factors[i];
            if (f.num >= f.denom) continue;  // (never larger than it is)
            const int longer = std::max(TJSCALED(fw, f), TJSCALED(fh, f));
            if (longer >= max_side && static_cast<long long>(f.num) * best.denom < static_cast<long long>(best.num) * f.denom) best = f;
        }
        p->w = TJSCALED(fw, best);
        p->h = TJSCALED(fh, best);
        ok = !too_many(p->w, p->h);
    }
    if (ok) {
        // (Asked for exactly the scaled size, the decoder takes that factor.)
        p->px.resize(static_cast<size_t>(p->w) * static_cast<size_t>(p->h) * 4);
        ok = tjDecompress2(tj, jpeg, jpeg_size, p->px.data(), p->w, 0, p->h, TJPF_RGBA, 0) == 0;
    }
    tjDestroy(tj);
    if (!ok) return false;
    const int o = jpeg_orientation(static_cast<const uint8_t*>(data), size);
    orient(p, o);
    p->full_w = o >= 5 && o <= 8 ? fh : fw;
    p->full_h = o >= 5 && o <= 8 ? fw : fh;
    return true;
}

// ---------------------------------------------------------------- GIF

struct GifSource {
    const uint8_t* data;
    size_t size, at;
};

int gif_read(GifFileType* g, GifByteType* buf, int n) {
    GifSource* s = static_cast<GifSource*>(g->UserData);
    const size_t k = std::min(static_cast<size_t>(n), s->size - s->at);
    std::memcpy(buf, s->data + s->at, k);
    s->at += k;
    return static_cast<int>(k);
}

// The images in it, counted by its blocks with none of them decoded, and
// where the first one ends (0: there is no whole one).
int gif_images(const uint8_t* b, size_t size, size_t* first_end) {
    *first_end = 0;
    if (size < 13) return 0;
    const auto colours = [](uint8_t flags) { return flags & 0x80 ? size_t{3} << ((flags & 7) + 1) : size_t{0}; };
    size_t at = 13 + colours(b[10]);
    // (Data in blocks of up to 255 bytes, each after its length, up to an empty one.)
    const auto blocks = [&] {
        while (at < size && b[at]) at += size_t{b[at]} + 1;
        return at < size ? (++at, true) : false;
    };
    int n = 0;
    while (at < size) {
        if (b[at] == 0x21) {  // an extension: what it is, then its data
            at += 2;
            if (!blocks()) break;
        } else if (b[at] == 0x2C && at + 10 < size) {  // an image: its place and size, its colours, how it is coded, its data
            at += 10 + colours(b[at + 9]) + 1;
            if (!blocks()) break;
            if (n++ == 0) *first_end = at;
        } else {
            break;
        }
    }
    return n;
}

// The rows of an image, from its data (interlaced: every eighth, then those between).
bool gif_rows(GifFileType* g, SavedImage* s) {
    const int w = s->ImageDesc.Width, h = s->ImageDesc.Height;
    if (too_many(w, h)) return false;
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    s->RasterBits = static_cast<GifByteType*>(std::malloc(n));  // (giflib frees it)
    if (!s->RasterBits) return false;
    if (!s->ImageDesc.Interlace) return DGifGetLine(g, s->RasterBits, static_cast<int>(n)) == GIF_OK;
    static constexpr int kFrom[] = {0, 4, 2, 1}, kStep[] = {8, 8, 4, 2};
    for (int pass = 0; pass < 4; ++pass)
        for (int y = kFrom[pass]; y < h; y += kStep[pass])
            if (DGifGetLine(g, s->RasterBits + static_cast<size_t>(y) * static_cast<size_t>(w), w) != GIF_OK) return false;
    return true;
}

// An extension's blocks, kept for the image after them.
bool gif_extension(GifFileType* g) {
    int what = 0;
    GifByteType* d = nullptr;
    if (DGifGetExtension(g, &what, &d) != GIF_OK) return false;
    for (; d; what = CONTINUE_EXT_FUNC_CODE) {
        if (GifAddExtensionBlock(&g->ExtensionBlockCount, &g->ExtensionBlocks, what, d[0], d + 1) != GIF_OK) return false;
        if (DGifGetExtensionNext(g, &d) != GIF_OK) return false;
    }
    return true;
}

// Every whole image of it, as giflib's DGifSlurp reads them. (Not by that:
// giflib 5.2's never frees the colours of an image cut short.)
void read_gif(GifFileType* g) {
    for (GifRecordType what = UNDEFINED_RECORD_TYPE; what != TERMINATE_RECORD_TYPE;) {
        if (DGifGetRecordType(g, &what) != GIF_OK) return;
        if (what == EXTENSION_RECORD_TYPE && !gif_extension(g)) return;
        if (what != IMAGE_DESC_RECORD_TYPE) continue;
        if (DGifGetImageDesc(g) != GIF_OK) return;
        SavedImage* s = &g->SavedImages[g->ImageCount - 1];
        if (!gif_rows(g, s)) {
            std::free(s->RasterBits);
            GifFreeMapObject(s->ImageDesc.ColorMap);
            --g->ImageCount;
            return;
        }
        s->ExtensionBlocks = std::exchange(g->ExtensionBlocks, nullptr);
        s->ExtensionBlockCount = std::exchange(g->ExtensionBlockCount, 0);
    }
}

GifFileType* open_gif(GifSource* src) {
    int e = 0;
    GifFileType* g = DGifOpen(src, gif_read, &e);
    if (!g) return nullptr;
    read_gif(g);
    if (g->ImageCount == 0) {
        DGifCloseFile(g, &e);
        return nullptr;
    }
    return g;
}

// How many times it plays: NETSCAPE2.0's count (0: for ever), else once.
int gif_loops(const GifFileType* g) {
    if (g->ImageCount < 1) return 1;
    const SavedImage& s = g->SavedImages[0];
    for (int i = 0; i + 1 < s.ExtensionBlockCount; ++i) {
        const ExtensionBlock& e = s.ExtensionBlocks[i];
        if (e.Function == APPLICATION_EXT_FUNC_CODE && e.ByteCount >= 11 && !std::memcmp(e.Bytes, "NETSCAPE2.0", 11)) {
            const ExtensionBlock& d = s.ExtensionBlocks[i + 1];
            if (d.ByteCount >= 3 && d.Bytes[0] == 1) return d.Bytes[1] | d.Bytes[2] << 8;
        }
    }
    return 1;
}

// The frames laid on the canvas one after another, as GIF's disposal says,
// each handed whole to `show` (straight colours), which says false when it
// needs no more of them.
template <class Show>
void play_gif(GifFileType* g, Show&& show) {
    const int w = g->SWidth, h = g->SHeight;
    std::vector<uint8_t> canvas(static_cast<size_t>(w) * static_cast<size_t>(h) * 4, 0), before;
    for (int i = 0; i < g->ImageCount; ++i) {
        const SavedImage& s = g->SavedImages[i];
        GraphicsControlBlock gcb{};
        gcb.TransparentColor = NO_TRANSPARENT_COLOR;
        DGifSavedExtensionToGCB(g, i, &gcb);
        const ColorMapObject* map = s.ImageDesc.ColorMap ? s.ImageDesc.ColorMap : g->SColorMap;
        const int fx = s.ImageDesc.Left, fy = s.ImageDesc.Top, fw = s.ImageDesc.Width, fh = s.ImageDesc.Height;
        if (gcb.DisposalMode == DISPOSE_PREVIOUS) before = canvas;
        if (map && s.RasterBits) {
            for (int y = 0; y < fh; ++y) {
                if (fy + y < 0 || fy + y >= h) continue;
                for (int x = 0; x < fw; ++x) {
                    if (fx + x < 0 || fx + x >= w) continue;
                    const int c = s.RasterBits[static_cast<size_t>(y) * static_cast<size_t>(fw) + static_cast<size_t>(x)];
                    if (c == gcb.TransparentColor || c >= map->ColorCount) continue;
                    uint8_t* d = canvas.data() + (static_cast<size_t>(fy + y) * static_cast<size_t>(w) + static_cast<size_t>(fx + x)) * 4;
                    d[0] = map->Colors[c].Red, d[1] = map->Colors[c].Green, d[2] = map->Colors[c].Blue, d[3] = 255;
                }
            }
        }
        // (As browsers do: a frame said to show for 10 ms or less shows for 100.)
        const int ms = gcb.DelayTime * 10;
        if (!show(i, canvas.data(), ms <= 10 ? 100 : ms)) return;
        if (gcb.DisposalMode == DISPOSE_BACKGROUND) {
            for (int y = std::max(0, fy); y < std::min(h, fy + fh); ++y)
                for (int x = std::max(0, fx); x < std::min(w, fx + fw); ++x) std::memset(canvas.data() + (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4, 0, 4);
        } else if (gcb.DisposalMode == DISPOSE_PREVIOUS && !before.empty()) {
            canvas.swap(before);
        }
    }
}

// ---------------------------------------------------------------- WebP

// How many frames it has, and the canvas they are laid on, from its headers:
// nothing is decoded, nor room made for it. (0 by 0: not a WebP picture.)
int webp_frames(const WebPData& d, int* w, int* h) {
    *w = *h = 0;
    int frames = 0;
    if (WebPDemuxer* dmx = WebPDemux(&d)) {
        frames = static_cast<int>(WebPDemuxGetI(dmx, WEBP_FF_FRAME_COUNT));
        *w = static_cast<int>(WebPDemuxGetI(dmx, WEBP_FF_CANVAS_WIDTH)), *h = static_cast<int>(WebPDemuxGetI(dmx, WEBP_FF_CANVAS_HEIGHT));
        WebPDemuxDelete(dmx);
    }
    // (One picture: what its own header says, which is what is decoded.)
    if (frames < 2 && !WebPGetInfo(d.bytes, d.size, w, h)) *w = *h = 0;
    return frames;
}

// ---------------------------------------------------------------- what kind

enum Kind { kNone, kPng, kJpeg, kGif, kWebp, kSvg };

// Whether these bytes are an SVG (an <svg> element near the start).
bool is_svg(const void* data, size_t size) {
    const size_t head = std::min<size_t>(size, 4096);
    return head >= 4 && memmem(data, head, "<svg", 4) != nullptr;
}

Kind kind_of(const void* data, size_t size) {
    const uint8_t* b = static_cast<const uint8_t*>(data);
    if (size >= 8 && !std::memcmp(b, "\x89PNG\r\n\x1a\n", 8)) return kPng;
    if (size >= 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF) return kJpeg;
    if (size >= 6 && (!std::memcmp(b, "GIF87a", 6) || !std::memcmp(b, "GIF89a", 6))) return kGif;
    if (size >= 12 && !std::memcmp(b, "RIFF", 4) && !std::memcmp(b + 8, "WEBP", 4)) return kWebp;
    if (is_svg(data, size)) return kSvg;
    return kNone;
}

// ---------------------------------------------------------------- GLib, cairo, librsvg: loaded when first wanted

#if BLIT_HAVE_RSVG
void* open_first(std::initializer_list<const char*> names) {
    for (const char* n : names)
        if (void* lib = dlopen(n, RTLD_NOW | RTLD_LOCAL)) return lib;
    return nullptr;
}

#define BLIT_GLIB_FUNCS(X) \
    X(g_bytes_new)         \
    X(g_bytes_unref)       \
    X(g_object_unref)      \
    X(g_error_free)
#define BLIT_CAIRO_FUNCS(X)              \
    X(cairo_image_surface_create_for_data) \
    X(cairo_create)                      \
    X(cairo_destroy)                     \
    X(cairo_surface_destroy)             \
    X(cairo_surface_flush)               \
    X(cairo_set_source_rgb)              \
    X(cairo_paint)                       \
    X(cairo_translate)                   \
    X(cairo_scale)

struct Base {
#define X(name) decltype(&::name) name = nullptr;
    BLIT_GLIB_FUNCS(X)
    BLIT_CAIRO_FUNCS(X)
#undef X
    void (*gfree)(void*) = nullptr;  // g_free (a macro of GLib's own, so not by its name)
    bool ok = false;
};

const Base& base() {
    static Base b;
    static std::once_flag once;
    std::call_once(once, [] {
        void* glib = open_first({"libglib-2.0.so.0"});
        void* gobject = open_first({"libgobject-2.0.so.0"});
        void* cairo = open_first({"libcairo.so.2"});
        if (!glib || !gobject || !cairo) return;
        bool ok = true;
#define X(name) ok = ok && (b.name = reinterpret_cast<decltype(&::name)>(dlsym(glib, #name)));
        X(g_bytes_new)
        X(g_bytes_unref)
        X(g_error_free)
#undef X
        ok = ok && (b.gfree = reinterpret_cast<void (*)(void*)>(dlsym(glib, "g_free")));
#define X(name) ok = ok && (b.name = reinterpret_cast<decltype(&::name)>(dlsym(gobject, #name)));
        X(g_object_unref)
#undef X
#define X(name) ok = ok && (b.name = reinterpret_cast<decltype(&::name)>(dlsym(cairo, #name)));
        BLIT_CAIRO_FUNCS(X)
#undef X
        b.ok = ok;
    });
    return b;
}

// What cairo drew (ARGB32: native 32-bit words, colours multiplied by
// alpha) as RGBA bytes.
void cairo_to_rgba(uint8_t* px, size_t pixels) {
    for (size_t i = 0; i < pixels; ++i, px += 4) {
        uint32_t v;
        std::memcpy(&v, px, 4);
        px[0] = static_cast<uint8_t>(v >> 16), px[1] = static_cast<uint8_t>(v >> 8), px[2] = static_cast<uint8_t>(v), px[3] = static_cast<uint8_t>(v >> 24);
    }
}
#endif

// ---------------------------------------------------------------- SVG

#if BLIT_HAVE_RSVG
#define BLIT_RSVG_FUNCS(X)                  \
    X(rsvg_handle_new_from_data)            \
    X(rsvg_handle_get_intrinsic_dimensions) \
    X(rsvg_handle_render_document)

struct Rsvg {
#define X(name) decltype(&::name) name = nullptr;
    BLIT_RSVG_FUNCS(X)
#undef X
    // librsvg 2.52 and later (RHEL 9 has 2.50): the size in pixels, units
    // and all worked out. (Declared here: older headers do not have it.)
    gboolean (*size_in_pixels)(RsvgHandle*, gdouble*, gdouble*) = nullptr;
    bool ok = false;
};

// An SVG length in pixels, at the 96 a CSS inch has (0: a length that is
// not absolute, as a percentage or an em).
double svg_pixels(const RsvgLength& l) {
    switch (l.unit) {
        case RSVG_UNIT_PX: return l.length;
        case RSVG_UNIT_IN: return l.length * 96;
        case RSVG_UNIT_CM: return l.length * 96 / 2.54;
        case RSVG_UNIT_MM: return l.length * 96 / 25.4;
        case RSVG_UNIT_PT: return l.length * 96 / 72;
        case RSVG_UNIT_PC: return l.length * 96 / 6;
        default: return 0;
    }
}

const Rsvg& rsvg() {
    static Rsvg r;
    static std::once_flag once;
    std::call_once(once, [] {
        void* lib = base().ok ? open_first({"librsvg-2.so.2"}) : nullptr;
        if (!lib) return;
        bool ok = true;
#define X(name) ok = ok && (r.name = reinterpret_cast<decltype(&::name)>(dlsym(lib, #name)));
        BLIT_RSVG_FUNCS(X)
#undef X
        r.size_in_pixels = reinterpret_cast<decltype(r.size_in_pixels)>(dlsym(lib, "rsvg_handle_get_intrinsic_size_in_pixels"));
        r.ok = ok;
    });
    return r;
}
#endif

// An SVG drawn w by h pixels (0, 0: its own size, the longer side at most
// max_side).
int draw_svg(const void* data, size_t size, int w, int h, int max_side, BlitPicture* out, char* err, size_t err_size) {
    *out = BlitPicture{};
#if BLIT_HAVE_RSVG
    const Rsvg& r = rsvg();
    if (!r.ok) {
        say(err, err_size, "SVG is drawn by librsvg, which is not installed");
        return 0;
    }
    const Base& b = base();
    GError* e = nullptr;
    RsvgHandle* svg = r.rsvg_handle_new_from_data(static_cast<const guint8*>(data), size, &e);
    if (!svg) {
        if (e) b.g_error_free(e);
        say(err, err_size, "an SVG this system cannot draw");
        return 0;
    }
    // Its own size; one that says none, its viewBox's, or a browser's 300 by 150.
    double ow = 0, oh = 0;
    if (!r.size_in_pixels || !r.size_in_pixels(svg, &ow, &oh) || ow < 1 || oh < 1) {
        gboolean has_w = false, has_h = false, has_box = false;
        RsvgLength lw{}, lh{};
        RsvgRectangle box{};
        r.rsvg_handle_get_intrinsic_dimensions(svg, &has_w, &lw, &has_h, &lh, &has_box, &box);
        const bool sized = has_w && has_h && svg_pixels(lw) >= 1 && svg_pixels(lh) >= 1;
        const bool boxed = has_box && box.width >= 1 && box.height >= 1;
        ow = sized ? svg_pixels(lw) : boxed ? box.width : 300;
        oh = sized ? svg_pixels(lh) : boxed ? box.height : 150;
    }
    out->full_w = std::max(1, static_cast<int>(std::lround(ow)));
    out->full_h = std::max(1, static_cast<int>(std::lround(oh)));
    if (w <= 0 || h <= 0) {
        const double k = std::min(1.0, max_side / std::max(ow, oh));
        w = std::max(1, static_cast<int>(std::lround(ow * k)));
        h = std::max(1, static_cast<int>(std::lround(oh * k)));
    }
    out->rgba = static_cast<uint8_t*>(std::calloc(static_cast<size_t>(w) * static_cast<size_t>(h), 4));
    cairo_surface_t* s = out->rgba ? b.cairo_image_surface_create_for_data(out->rgba, CAIRO_FORMAT_ARGB32, w, h, w * 4) : nullptr;
    cairo_t* cr = s ? b.cairo_create(s) : nullptr;
    bool ok = cr != nullptr;
    if (ok) {
        const RsvgRectangle view{0, 0, static_cast<double>(w), static_cast<double>(h)};
        ok = r.rsvg_handle_render_document(svg, cr, &view, &e);
        if (e) b.g_error_free(e);
        b.cairo_surface_flush(s);
    }
    if (cr) b.cairo_destroy(cr);
    if (s) b.cairo_surface_destroy(s);
    b.g_object_unref(svg);
    if (!ok) {
        blit_picture_free(out);
        say(err, err_size, "an SVG this system cannot draw");
        return 0;
    }
    cairo_to_rgba(out->rgba, static_cast<size_t>(w) * static_cast<size_t>(h));
    out->w = w;
    out->h = h;
    out->frames = 1;
    out->vector = 1;
    std::snprintf(out->kind, sizeof out->kind, "SVG");
    return 1;
#else
    (void)data, (void)size, (void)w, (void)h, (void)max_side;
    say(err, err_size, "this blit was built without librsvg: no SVG");
    return 0;
#endif
}

// ---------------------------------------------------------------- programs run apart

// A program (by its name, on the PATH) run with nothing for its input, its
// output given to `out` as it comes (which says false to have it stopped)
// and the first 4 KB of its errors kept in `said`: its exit status, or -1
// if it could not be run, -2 if it took longer than timeout_ms, -3 if out
// stopped it, or `stopped`, asked a few times a second, did (killed, all).
int run_tool(std::vector<std::string> words, int timeout_ms, const std::function<bool(std::string_view)>& out, std::string* said, const std::function<bool()>& stopped = {}) {
    blit::ProcessSpec spec;
    spec.argv = std::move(words);
    spec.err = blit::Stdio::kPipe;
    blit::Process p;
    if (!blit::process_start(spec, &p)) return -1;
    int ended = 0;  // (-2 late, -3 stopped)
    timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    std::vector<char> buf(1 << 16);
    for (bool o_open = true, e_open = true; (o_open || e_open) && !ended;) {
        pollfd fds[2] = {{o_open ? p.out : -1, POLLIN, 0}, {e_open ? p.err : -1, POLLIN, 0}};
        const int n = poll(fds, 2, 200);
        if (n < 0 && errno != EINTR) break;
        timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        if ((t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000 > timeout_ms) ended = -2;
        if (stopped && stopped()) ended = -3;
        if (o_open && (fds[0].revents & (POLLIN | POLLHUP))) {
            const ssize_t k = read(p.out, buf.data(), buf.size());
            if (k > 0) {
                if (!out(std::string_view(buf.data(), static_cast<size_t>(k)))) ended = -3;
            } else if (k == 0 || errno != EINTR) {
                o_open = false;
            }
        }
        if (e_open && (fds[1].revents & (POLLIN | POLLHUP))) {
            const ssize_t k = read(p.err, buf.data(), buf.size());
            if (k > 0 && said && said->size() < 4096) said->append(buf.data(), static_cast<size_t>(k));
            else if (k == 0 || (k < 0 && errno != EINTR)) e_open = false;
        }
    }
    close(p.out), close(p.err);
    if (ended) blit::process_kill(p, SIGKILL);
    const int code = blit::process_wait(p.pid);
    return ended ? ended : code;
}

}  // namespace

extern "C" {

int blit_picture_read(const void* data, size_t size, int max_side, BlitPicture* out, char* err, size_t err_size) {
    *out = BlitPicture{};
    const uint8_t* b = static_cast<const uint8_t*>(data);
    Pixels p;
    switch (kind_of(data, size)) {
        case kPng: {
            Apng a;
            if (parse_apng(b, size, &a)) {  // (its first frame, as it is first shown)
                const int w = static_cast<int>(be32(a.ihdr.data())), h = static_cast<int>(be32(a.ihdr.data() + 4));
                if (too_many(w, h)) break;
                p.w = w, p.h = h;
                bool got = false;
                play_apng(a, w, h, [&](size_t i, const uint8_t* canvas, int) {
                    if (i == 0) p.px.assign(canvas, canvas + static_cast<size_t>(w) * static_cast<size_t>(h) * 4), got = true;
                    return false;
                });
                if (got) return hand_out(p, max_side, "PNG", static_cast<int>(a.frames.size()), out, err, err_size);
                break;
            }
            if (decode_png(data, size, &p)) return hand_out(p, max_side, "PNG", 1, out, err, err_size);
            say(err, err_size, "the picture could not be read");
            return 0;
        }
        case kJpeg:
            if (decode_jpeg(data, size, max_side, &p)) return hand_out(p, max_side, "JPEG", 1, out, err, err_size);
            say(err, err_size, "the picture could not be read");
            return 0;
        case kGif: {
            // (giflib decodes every image it is given: it is given up to the first's end.)
            size_t first_end = 0;
            const int images = gif_images(b, size, &first_end);
            GifSource src{b, images ? first_end : size, 0};
            GifFileType* g = open_gif(&src);
            if (!g) break;
            p.w = g->SWidth, p.h = g->SHeight;
            const int frames = images ? images : g->ImageCount;
            if (!too_many(p.w, p.h) && frames > 0) {
                play_gif(g, [&](int i, const uint8_t* canvas, int) {
                    if (i == 0) p.px.assign(canvas, canvas + static_cast<size_t>(p.w) * static_cast<size_t>(p.h) * 4);
                    return false;
                });
            }
            int e = 0;
            DGifCloseFile(g, &e);
            if (p.px.empty()) break;
            return hand_out(p, max_side, "GIF", frames, out, err, err_size);
        }
        case kWebp: {
            WebPData wd{b, size};
            int w = 0, h = 0;
            const int frames = webp_frames(wd, &w, &h);
            uint8_t* rgba = nullptr;
            if (too_many(w, h)) break;  // (before a decoder makes room for them)
            if (frames > 1) {  // (its first frame, as it is first shown)
                WebPAnimDecoderOptions o;
                WebPAnimDecoderOptionsInit(&o);
                o.color_mode = MODE_RGBA;
                WebPAnimDecoder* dec = WebPAnimDecoderNew(&wd, &o);
                WebPAnimInfo info;
                int ts = 0;
                uint8_t* buf = nullptr;
                if (dec && WebPAnimDecoderGetInfo(dec, &info) && WebPAnimDecoderGetNext(dec, &buf, &ts)) {
                    p.w = static_cast<int>(info.canvas_width), p.h = static_cast<int>(info.canvas_height);
                    p.px.assign(buf, buf + static_cast<size_t>(p.w) * static_cast<size_t>(p.h) * 4);
                }
                if (dec) WebPAnimDecoderDelete(dec);
                if (p.px.empty()) break;
                return hand_out(p, max_side, "WEBP", frames, out, err, err_size);
            }
            if (!(rgba = WebPDecodeRGBA(b, size, &w, &h))) break;
            p.w = w, p.h = h;
            p.px.assign(rgba, rgba + static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
            WebPFree(rgba);
            return hand_out(p, max_side, "WEBP", 1, out, err, err_size);
        }
        case kSvg: return draw_svg(data, size, 0, 0, max_side, out, err, err_size);
        case kNone: break;
    }
    say(err, err_size, "not a picture this system can read");
    return 0;
}

int blit_picture_draw(const void* data, size_t size, int w, int h, BlitPicture* out, char* err, size_t err_size) {
    if (!is_svg(data, size)) {
        *out = BlitPicture{};
        say(err, err_size, "not a picture drawn from shapes");
        return 0;
    }
    return draw_svg(data, size, w > 0 ? w : 1, h > 0 ? h : 1, 0, out, err, err_size);
}

void blit_picture_free(BlitPicture* p) {
    if (!p) return;
    std::free(p->rgba);
    p->rgba = nullptr;
}

const char* blit_picture_readers(void) {
    return "libpng, libjpeg-turbo, giflib and libwebp; librsvg (SVG), loaded when first wanted; poppler's programs (PDF), run apart";
}

// ---------------------------------------------------------------- animations

int blit_frames_read(const void* data, size_t size, int max_side, size_t max_bytes, BlitFrames* out) {
    *out = BlitFrames{};
    const uint8_t* b = static_cast<const uint8_t*>(data);
    // Each frame as it is shown, made smaller to fit: max_bytes for all of
    // them, max_side for each side (as ImageIO's are read on a Mac).
    int fw = 0, fh = 0, count = 0;
    auto make = [&](int loops) {
        double k = std::min(1.0, static_cast<double>(max_side) / std::max(fw, fh));
        const double all = static_cast<double>(fw) * fh * 4.0 * count;
        if (all * k * k > static_cast<double>(max_bytes)) k = std::sqrt(static_cast<double>(max_bytes) / all);
        out->w = std::max(1, static_cast<int>(std::floor(fw * k)));
        out->h = std::max(1, static_cast<int>(std::floor(fh * k)));
        out->frames = count;
        out->loops = loops;
        out->rgba = static_cast<uint8_t*>(std::calloc(static_cast<size_t>(count), static_cast<size_t>(out->w) * static_cast<size_t>(out->h) * 4));
        out->ms = static_cast<int*>(std::calloc(static_cast<size_t>(count), sizeof(int)));
        if (out->rgba && out->ms) return true;
        blit_frames_free(out);
        *out = BlitFrames{};
        return false;
    };
    std::vector<uint8_t> scratch;
    auto put = [&](int i, const uint8_t* canvas, int ms) {
        if (i < 0 || i >= count) return;
        scratch.assign(canvas, canvas + static_cast<size_t>(fw) * static_cast<size_t>(fh) * 4);
        premultiply(scratch.data(), static_cast<size_t>(fw) * static_cast<size_t>(fh));
        shrink(scratch.data(), fw, fh, out->rgba + static_cast<size_t>(i) * static_cast<size_t>(out->w) * static_cast<size_t>(out->h) * 4, out->w, out->h);
        out->ms[i] = ms <= 10 ? 100 : ms;
    };
    switch (kind_of(data, size)) {
        case kPng: {
            Apng a;
            if (!parse_apng(b, size, &a) || a.frames.size() < 2) return 0;
            fw = static_cast<int>(be32(a.ihdr.data())), fh = static_cast<int>(be32(a.ihdr.data() + 4));
            count = static_cast<int>(a.frames.size());
            if (too_many_frames(fw, fh, count) || !make(static_cast<int>(a.loops))) return 0;
            play_apng(a, fw, fh, [&](size_t i, const uint8_t* canvas, int ms) { return put(static_cast<int>(i), canvas, ms), true; });
            return 1;
        }
        case kGif: {
            size_t first_end = 0;
            if (size < 13 || too_many_frames(b[6] | b[7] << 8, b[8] | b[9] << 8, gif_images(b, size, &first_end))) return 0;  // (before all of them are decoded)
            GifSource src{b, size, 0};
            GifFileType* g = open_gif(&src);
            if (!g) return 0;
            fw = g->SWidth, fh = g->SHeight, count = g->ImageCount;
            const bool ok = count >= 2 && !too_many_frames(fw, fh, count) && make(gif_loops(g));
            if (ok) play_gif(g, [&](int i, const uint8_t* canvas, int ms) { return put(i, canvas, ms), true; });
            int e = 0;
            DGifCloseFile(g, &e);
            return ok;
        }
        case kWebp: {
            WebPData wd{b, size};
            if (const int n = webp_frames(wd, &fw, &fh); n < 2 || too_many_frames(fw, fh, n)) return 0;
            WebPAnimDecoderOptions o;
            WebPAnimDecoderOptionsInit(&o);
            o.color_mode = MODE_RGBA;
            WebPAnimDecoder* dec = WebPAnimDecoderNew(&wd, &o);
            WebPAnimInfo info;
            if (!dec || !WebPAnimDecoderGetInfo(dec, &info) || info.frame_count < 2) {
                if (dec) WebPAnimDecoderDelete(dec);
                return 0;
            }
            fw = static_cast<int>(info.canvas_width), fh = static_cast<int>(info.canvas_height), count = static_cast<int>(info.frame_count);
            const bool ok = make(static_cast<int>(info.loop_count));
            int prev = 0, i = 0, ts = 0;
            uint8_t* buf = nullptr;
            while (ok && i < count && WebPAnimDecoderGetNext(dec, &buf, &ts)) {  // (each frame's time is when it ends)
                put(i++, buf, ts - prev);
                prev = ts;
            }
            WebPAnimDecoderDelete(dec);
            return ok;
        }
        default: return 0;
    }
}

void blit_frames_free(BlitFrames* f) {
    if (!f) return;
    std::free(f->rgba);
    std::free(f->ms);
    f->rgba = nullptr;
    f->ms = nullptr;
}

// ---------------------------------------------------------------- the web

// curl, in a process of its own: what it writes is the answer, what it says
// on its error stream why there is none. (blit keeps what it fetches; curl
// keeps nothing.)
int blit_fetch(const char* url, int timeout_ms, size_t max_bytes, int (*stopped)(void*), void* with, char** data, size_t* size, char* err, size_t err_size) {
    *data = nullptr;
    *size = 0;
    const std::string_view u = url ? url : "";
    if (!u.starts_with("http://") && !u.starts_with("https://")) {
        say(err, err_size, "not a web address");
        return 0;
    }
    const std::string secs = std::to_string(std::max(1, (timeout_ms + 999) / 1000)), most = std::to_string(max_bytes);
    std::string got, said;
    const int rc = run_tool(
        {"curl", "-fsSL", "--proto", "=http,https", "--max-time", secs, "--max-filesize", most, "--", std::string(u)}, timeout_ms + 2000,
        [&](std::string_view part) {
            got.append(part);
            return got.size() <= max_bytes;
        },
        &said, [&] { return stopped && stopped(with); });
    if (stopped && stopped(with)) return say(err, err_size, "stopped"), 0;
    if (rc == -1) return say(err, err_size, "cannot run curl to fetch it"), 0;
    if (rc == -2) return say(err, err_size, "the server took too long"), 0;
    if (rc == -3 || rc == 63) return say(err, err_size, "it is too large"), 0;
    if (rc != 0) {
        // "curl: (22) The requested URL returned error: 404": the part after the number.
        while (!said.empty() && (said.back() == '\n' || said.back() == '\r')) said.pop_back();
        const size_t close_paren = said.find(") ");
        if (said.starts_with("curl: (") && close_paren != std::string::npos) said.erase(0, close_paren + 2);
        say(err, err_size, said.empty() ? "it could not be fetched" : said.c_str());
        return 0;
    }
    *data = static_cast<char*>(std::malloc(got.size() ? got.size() : 1));
    if (!*data) return 0;
    std::memcpy(*data, got.data(), got.size());
    *size = got.size();
    return 1;
}

}  // extern "C"

// ---------------------------------------------------------------- PDF
//
// PDFs are read by poppler's own programs, run apart from blit (poppler is
// GPL, and is not loaded into it: the owner's answer 40): pdfinfo for the
// pages and their sizes, pdftoppm to draw (part of) a page, pdftotext's
// word boxes for the text and where it is, and pdftohtml's XML for the
// links and the outline. The document's bytes are written to a file of
// blit's own for them (0600, in $XDG_RUNTIME_DIR, else $TMPDIR or /tmp),
// taken away when it is closed. A page's text wanted without where it is (to
// find in it, or for the document library) is read with that of the pages
// beside it, some at a time, and kept while it is open. What
// they do not say: where on its page a link or an outline entry goes (its
// page's top), and where each character of a word is (its share of the
// word's box, as wide as Helvetica has it). A locked document's password is given them on their command line.

struct BlitPdf {
    std::string file;      // its bytes, for poppler's programs
    std::string password;  // (the one that opened it)
    int locked = 0, pages = 0;
    std::vector<std::pair<double, double>> sizes;  // (as shown: turned, if the page says so)
    std::vector<std::string> text;                 // each page's, once read
    std::vector<char> text_read;                   // (which are)
    int text_run = 16;                             // how many pages the next run reads
    double text_page_ms = 0;                       // (how long the last one took for each)
    int (*stopped)(void*) = nullptr;  // (blit_pdf_stop_when)
    void* stopped_with = nullptr;
};

namespace {

constexpr int kQuick = 60'000, kLong = 1'800'000;  // (ms: a page; some pages' text)

std::string temp_dir() {
    for (const char* v : {"XDG_RUNTIME_DIR", "TMPDIR"})
        if (const char* d = std::getenv(v); d && *d) return d;
    return "/tmp";
}

// The bytes in a file of their own, readable by this user only.
bool write_temp(const void* data, size_t size, std::string* path) {
    std::string name = temp_dir() + "/blit-pdf-XXXXXX";
    const int fd = mkstemp(name.data());
    if (fd < 0) return false;
    const char* p = static_cast<const char*>(data);
    for (size_t left = size; left > 0;) {
        const ssize_t k = write(fd, p, left);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) {
            close(fd);
            unlink(name.c_str());
            return false;
        }
        p += k, left -= static_cast<size_t>(k);
    }
    close(fd);
    *path = std::move(name);
    return true;
}

// One of poppler's programs on the document: its name, then the password
// (if one opened it), then `words`, "FILE" in them standing for the file.
int pdf_tool(const BlitPdf* pdf, const std::string& password, std::initializer_list<std::string> words, int timeout_ms, const std::function<bool(std::string_view)>& out, std::string* said = nullptr) {
    if (pdf->stopped && pdf->stopped(pdf->stopped_with)) return -3;
    std::vector<std::string> argv;
    for (const std::string& w : words) {
        argv.push_back(w == "FILE" ? pdf->file : w);
        if (argv.size() == 1 && !password.empty()) argv.insert(argv.end(), {"-upw", password});
    }
    return run_tool(std::move(argv), timeout_ms, out, said, [pdf] { return pdf->stopped && pdf->stopped(pdf->stopped_with); });
}

// How wide a character is, as a guess at where in its word it is:
// Helvetica's widths (in thousandths of its size) for ASCII, and the
// width of a digit for the rest.
float width_of(uint32_t c) {
    static constexpr short kWidths[95] = {
        278, 278, 355, 556, 556, 889, 667, 191, 333, 333, 389, 584, 278, 333, 278, 278,  //   ! " # $ % & ' ( ) * + , - . /
        556, 556, 556, 556, 556, 556, 556, 556, 556, 556, 278, 278, 584, 584, 584, 556,  // 0-9 : ; < = > ?
        1015, 667, 667, 722, 722, 667, 611, 778, 722, 278, 500, 667, 556, 833, 722, 778, // @ A-O
        667, 778, 722, 667, 611, 722, 667, 944, 667, 667, 611, 278, 278, 278, 469, 556,  // P-Z [ \ ] ^ _
        333, 556, 556, 500, 556, 556, 278, 556, 556, 222, 222, 500, 222, 833, 556, 556,  // ` a-o
        556, 556, 333, 500, 278, 556, 500, 722, 500, 500, 500, 334, 260, 334, 584,       // p-z { | } ~
    };
    return c >= 32 && c < 127 ? kWidths[c - 32] : 556;
}

// How many characters (code points) UTF-8 text has.
size_t chars_of(std::string_view s) {
    size_t n = 0;
    for (const char c : s) n += (static_cast<uint8_t>(c) & 0xC0) != 0x80;
    return n;
}

// Its output whole (at most `most` bytes), or false.
bool pdf_output(const BlitPdf* pdf, std::initializer_list<std::string> words, std::string* got, size_t most = size_t{1} << 30) {
    const int rc = pdf_tool(pdf, pdf->password, words, kQuick, [&](std::string_view part) {
        got->append(part);
        return got->size() <= most;
    });
    return rc == 0;
}

// pdfinfo's word on it with this password: 0 read (its pages and their
// sizes), 1 locked (the password is not the one), 2 not a PDF it can
// read, 3 pdfinfo is not there.
int pdf_info(BlitPdf* pdf, const std::string& password) {
    std::string out, said;
    const int rc = pdf_tool(pdf, password, {"pdfinfo", "-f", "1", "-l", "1000000", "FILE"}, kQuick, [&](std::string_view part) {
        out.append(part);
        return out.size() < (size_t{256} << 20);
    }, &said);
    if (rc == -1 || rc == 127) return 3;
    if (rc != 0) return said.find("Incorrect password") != std::string::npos ? 1 : 2;
    int pages = 0;
    std::vector<std::pair<double, double>> sizes;
    std::vector<int> turns;
    for (size_t at = 0; at < out.size();) {
        size_t end = out.find('\n', at);
        if (end == std::string::npos) end = out.size();
        const std::string line = out.substr(at, end - at);
        at = end + 1;
        if (line.starts_with("Pages:")) {
            pages = std::atoi(line.c_str() + 6);
            sizes.assign(static_cast<size_t>(std::max(pages, 0)), {612, 792});
            turns.assign(sizes.size(), 0);
        } else if (line.starts_with("Page ")) {
            char* p = nullptr;
            const long k = std::strtol(line.c_str() + 5, &p, 10) - 1;
            if (k < 0 || static_cast<size_t>(k) >= sizes.size()) continue;
            while (*p == ' ') ++p;
            if (std::strncmp(p, "size:", 5) == 0) {
                char* q = nullptr;
                const double w = std::strtod(p + 5, &q);
                while (*q == ' ' || *q == 'x') ++q;
                const double h = std::strtod(q, nullptr);
                if (w > 0 && h > 0) sizes[static_cast<size_t>(k)] = {w, h};
            } else if (std::strncmp(p, "rot:", 4) == 0) {
                turns[static_cast<size_t>(k)] = std::atoi(p + 4);
            }
        }
    }
    if (pages <= 0) return 2;
    for (size_t k = 0; k < sizes.size(); ++k)
        if (((turns[k] % 360) + 360) % 180 == 90) std::swap(sizes[k].first, sizes[k].second);
    pdf->pages = pages;
    pdf->sizes = std::move(sizes);
    return 0;
}

// An attribute of a tag (its text from "<" to ">"), as written.
std::string_view attr(std::string_view tag, std::string_view name) {
    for (size_t at = 0; (at = tag.find(name, at)) != std::string_view::npos; at += name.size()) {
        const size_t q = at + name.size();
        if (at > 0 && tag[at - 1] == ' ' && tag.substr(q, 2) == "=\"") {
            const size_t end = tag.find('"', q + 2);
            return end == std::string_view::npos ? std::string_view{} : tag.substr(q + 2, end - q - 2);
        }
    }
    return {};
}

float num(std::string_view tag, std::string_view name) { return std::strtof(std::string(attr(tag, name)).c_str(), nullptr); }

// A page's words as pdftotext's -bbox-layout has them, line by line.
struct Laid {
    struct Word {
        std::string text;
        float box[4];
    };
    struct Line {
        float box[4];
        std::vector<Word> words;
    };
    std::vector<Line> lines;
};

Laid lay(std::string_view page) {
    Laid l;
    for (size_t at = 0; (at = page.find('<', at)) != std::string_view::npos;) {
        const size_t end = page.find('>', at);
        if (end == std::string_view::npos) break;
        const std::string_view tag = page.substr(at, end + 1 - at);
        at = end + 1;
        const auto box = [&](float* b) {
            b[0] = num(tag, "xMin"), b[1] = num(tag, "yMin"), b[2] = num(tag, "xMax"), b[3] = num(tag, "yMax");
        };
        if (tag.starts_with("<line ")) {
            box(l.lines.emplace_back().box);
        } else if (tag.starts_with("<word ") && !l.lines.empty()) {
            const size_t close = page.find("</word>", at);
            if (close == std::string_view::npos) break;
            Laid::Word& w = l.lines.back().words.emplace_back();
            box(w.box);
            w.text = blit::entities_read(page.substr(at, close - at));
            at = close + 7;
        }
    }
    std::erase_if(l.lines, [](const Laid::Line& x) { return x.words.empty(); });
    return l;
}

// Its text: its lines' words, a space between them, a line break between lines.
std::string text_of(const Laid& l) {
    std::string t;
    for (size_t i = 0; i < l.lines.size(); ++i) {
        if (i) t += '\n';
        for (size_t k = 0; k < l.lines[i].words.size(); ++k) t += (k ? " " : "") + l.lines[i].words[k].text;
    }
    return t;
}

// A page's text, read with the pages after it (or, those read already, the
// ones before it): as many in one run of pdftotext as take it about a third
// of a second, or more where most of a run is opening the document.
void read_some(BlitPdf* pdf, int wanted) {
    const size_t pages = static_cast<size_t>(pdf->pages), at = static_cast<size_t>(wanted);
    if (pdf->text_read.empty()) pdf->text_read.assign(pages, 0), pdf->text.assign(pages, {});
    if (pdf->text_read[at]) return;
    size_t first = at, past = at + 1;
    const size_t run = static_cast<size_t>(pdf->text_run);
    while (past < pages && past - first < run && !pdf->text_read[past]) ++past;
    if (past == at + 1)
        while (first > 0 && past - first < run && !pdf->text_read[first - 1]) --first;
    std::string buf;
    size_t page = first;
    timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    const int rc = pdf_tool(pdf, pdf->password, {"pdftotext", "-bbox-layout", "-enc", "UTF-8", "-f", std::to_string(first + 1), "-l", std::to_string(past), "FILE", "-"}, kLong, [&](std::string_view part) {
        buf.append(part);
        for (size_t end; (end = buf.find("</page>")) != std::string::npos;) {
            const size_t start = buf.find("<page ");
            if (page < pages && start < end) pdf->text[page] = text_of(lay(std::string_view(buf).substr(start, end - start)));
            ++page;
            buf.erase(0, end + 7);
        }
        return true;
    });
    if (rc == -3) return;  // (stopped: read again when next wanted)
    std::fill(pdf->text_read.begin() + static_cast<ptrdiff_t>(first), pdf->text_read.begin() + static_cast<ptrdiff_t>(past), 1);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    const double ms = static_cast<double>(t1.tv_sec - t0.tv_sec) * 1e3 + static_cast<double>(t1.tv_nsec - t0.tv_nsec) / 1e6;
    const double each = ms / static_cast<double>(past - first), before = std::exchange(pdf->text_page_ms, each);
    if (ms < 250 || before == 0 || each < before * 0.75) pdf->text_run = std::min(pdf->text_run * 2, 1 << 20);
    else if (ms > 500 && each < before * 1.25) pdf->text_run = std::max(pdf->text_run / 2, 1);
}

}  // namespace

extern "C" {

BlitPdf* blit_pdf_open(const void* data, size_t size, char* err, size_t err_size) {
    const size_t head = std::min<size_t>(size, 1024);
    if (head < 5 || !memmem(data, head, "%PDF-", 5)) {
        say(err, err_size, "not a PDF this system can read");
        return nullptr;
    }
    BlitPdf* pdf = new BlitPdf;
    if (!write_temp(data, size, &pdf->file)) {
        delete pdf;
        say(err, err_size, "cannot write it where poppler's programs can read it");
        return nullptr;
    }
    const int r = pdf_info(pdf, {});
    if (r >= 2) {
        blit_pdf_close(pdf);
        say(err, err_size, r == 3 ? "PDFs are read by poppler's programs (pdfinfo, pdftoppm, pdftotext and pdftohtml), which are not installed" : "not a PDF this system can read");
        return nullptr;
    }
    pdf->locked = r == 1;
    return pdf;
}

void blit_pdf_close(BlitPdf* pdf) {
    if (!pdf) return;
    if (!pdf->file.empty()) unlink(pdf->file.c_str());
    std::fill(pdf->password.begin(), pdf->password.end(), '\0');
    delete pdf;
}

void blit_pdf_stop_when(BlitPdf* pdf, int (*stopped)(void*), void* with) { pdf->stopped = stopped, pdf->stopped_with = with; }

int blit_pdf_locked(const BlitPdf* pdf) { return pdf && pdf->locked; }

int blit_pdf_unlock(BlitPdf* pdf, const char* password) {
    if (!pdf || !pdf->locked) return pdf != nullptr;
    const std::string pw = password ? password : "";
    if (pw.empty() || pdf_info(pdf, pw) != 0) return 0;
    pdf->password = pw;
    pdf->locked = 0;
    return 1;
}

int blit_pdf_pages(const BlitPdf* pdf) { return pdf && !pdf->locked ? pdf->pages : 0; }

void blit_pdf_page_size(const BlitPdf* pdf, int page, double* w, double* h) {
    *w = 612, *h = 792;
    if (pdf && !pdf->locked && page >= 0 && static_cast<size_t>(page) < pdf->sizes.size()) *w = pdf->sizes[static_cast<size_t>(page)].first, *h = pdf->sizes[static_cast<size_t>(page)].second;
}

// (pdftoppm's PPM: "P6", its width, height and 255, then RGB.)
int blit_pdf_render(const BlitPdf* pdf, int page, double scale, int x, int y, int w, int h, BlitPicture* out) {
    *out = BlitPicture{};
    if (!pdf || pdf->locked || page < 0 || page >= pdf->pages || w <= 0 || h <= 0 || scale <= 0) return 0;
    char dpi[32];
    std::snprintf(dpi, sizeof dpi, "%.6f", scale * 72);
    const std::string p = std::to_string(page + 1);
    std::string ppm;
    if (!pdf_output(pdf, {"pdftoppm", "-f", p, "-l", p, "-r", dpi, "-x", std::to_string(x), "-y", std::to_string(y), "-W", std::to_string(w), "-H", std::to_string(h), "FILE"}, &ppm, static_cast<size_t>(w) * static_cast<size_t>(h) * 3 + 64)) return 0;
    // Its header's four words.
    long words[3] = {};
    size_t at = 2;
    if (!ppm.starts_with("P6")) return 0;
    for (long& v : words) {
        while (at < ppm.size() && std::isspace(static_cast<unsigned char>(ppm[at]))) ++at;
        char* e = nullptr;
        v = std::strtol(ppm.c_str() + at, &e, 10);
        at = static_cast<size_t>(e - ppm.c_str());
    }
    ++at;  // (the one space after 255)
    const long pw = words[0], ph = words[1];
    if (pw <= 0 || ph <= 0 || words[2] != 255 || at + static_cast<size_t>(pw) * static_cast<size_t>(ph) * 3 > ppm.size()) return 0;
    out->rgba = static_cast<uint8_t*>(std::malloc(static_cast<size_t>(w) * static_cast<size_t>(h) * 4));
    if (!out->rgba) return 0;
    std::memset(out->rgba, 255, static_cast<size_t>(w) * static_cast<size_t>(h) * 4);  // (on white: past the page's edge too)
    const auto* src = reinterpret_cast<const uint8_t*>(ppm.data() + at);
    for (long r = 0; r < std::min<long>(ph, h); ++r)
        for (long c = 0; c < std::min<long>(pw, w); ++c) {
            const uint8_t* s = src + (r * pw + c) * 3;
            uint8_t* d = out->rgba + (r * w + c) * 4;
            d[0] = s[0], d[1] = s[1], d[2] = s[2];
        }
    double fw = 0, fh = 0;
    blit_pdf_page_size(pdf, page, &fw, &fh);
    out->w = w;
    out->h = h;
    out->full_w = static_cast<int>(std::lround(fw * scale));
    out->full_h = static_cast<int>(std::lround(fh * scale));
    out->frames = 1;
    std::snprintf(out->kind, sizeof out->kind, "PDF");
    return 1;
}

int blit_pdf_text(BlitPdf* pdf, int page, int boxes, BlitPdfText* out) {
    *out = BlitPdfText{};
    if (!pdf || pdf->locked || page < 0 || page >= pdf->pages) return 0;
    Laid laid;
    std::string text;
    if (!boxes) {
        read_some(pdf, page);
        text = pdf->text[static_cast<size_t>(page)];
    } else {
        const std::string p = std::to_string(page + 1);
        std::string xml;
        if (!pdf_output(pdf, {"pdftotext", "-bbox-layout", "-enc", "UTF-8", "-f", p, "-l", p, "FILE", "-"}, &xml)) return 0;
        const size_t start = xml.find("<page "), end = xml.find("</page>");
        if (start != std::string::npos && end != std::string::npos && start < end) laid = lay(std::string_view(xml).substr(start, end - start));
        text = text_of(laid);
    }
    // Its characters as UTF-16 units (PDFKit's count), each where it starts
    // in the text, and with boxes where each is: a word's share of its box
    // for each of its characters (the two units of a pair the same), a
    // space from the word before to the one after, a line break at the end
    // of its line, no wider than nothing (as on a Mac).
    std::vector<uint32_t> at;
    std::vector<float> box;
    std::vector<int> line;
    at.reserve(text.size() + 1);
    size_t li = 0, wi = 0, in_word = 0, word_chars = 0;  // (where the text is in laid)
    std::vector<float> widths;
    float whole = 0, done = 0;
    for (size_t i = 0; i < text.size();) {
        const uint8_t c = static_cast<uint8_t>(text[i]);
        const size_t len = std::min(c < 0x80 ? size_t{1} : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4, text.size() - i);
        float b[4] = {0, 0, 0, 0};
        int ln = static_cast<int>(li);
        if (boxes && li < laid.lines.size()) {
            const Laid::Line& L = laid.lines[li];
            if (c == '\n') {
                const Laid::Word& last = L.words.back();
                b[0] = b[2] = last.box[2], b[1] = L.box[1], b[3] = L.box[3];
                ++li, wi = 0, in_word = 0;
            } else if (in_word == 0 && wi > 0 && c == ' ') {
                b[0] = L.words[wi - 1].box[2], b[2] = wi < L.words.size() ? L.words[wi].box[0] : b[0], b[1] = L.box[1], b[3] = L.box[3];
            } else if (wi < L.words.size()) {
                const Laid::Word& W = L.words[wi];
                if (in_word == 0) {  // (the word's characters' widths, and all of them)
                    widths.clear();
                    for (size_t k = 0; k < W.text.size();) {
                        const uint8_t h = static_cast<uint8_t>(W.text[k]);
                        const size_t n = std::min(h < 0x80 ? size_t{1} : h < 0xE0 ? 2 : h < 0xF0 ? 3 : 4, W.text.size() - k);
                        widths.push_back(width_of(n == 1 ? h : 0x100));
                        k += n;
                    }
                    word_chars = std::max<size_t>(widths.size(), 1);
                    whole = 0, done = 0;
                    for (const float x : widths) whole += x;
                }
                const float share = (W.box[2] - W.box[0]) / std::max(whole, 1.0f), mine = in_word < widths.size() ? widths[in_word] : 0;
                b[0] = W.box[0] + share * done, b[2] = b[0] + share * mine, b[1] = W.box[1], b[3] = W.box[3];
                done += mine;
                if (++in_word >= word_chars) in_word = 0, ++wi;
            }
        }
        for (size_t u = 0; u < (len == 4 ? 2u : 1u); ++u) {
            at.push_back(static_cast<uint32_t>(u ? std::min(i + len, text.size()) : i));
            box.insert(box.end(), b, b + 4);
            line.push_back(ln);
        }
        i += len;
    }
    const size_t n = at.size();
    at.push_back(static_cast<uint32_t>(text.size()));
    out->text = static_cast<char*>(std::malloc(text.size() + 1));
    out->at = static_cast<uint32_t*>(std::malloc((n + 1) * sizeof(uint32_t)));
    if (!out->text || !out->at) {
        blit_pdf_text_free(out);
        return 0;
    }
    std::memcpy(out->text, text.data(), text.size());
    out->text[text.size()] = 0;
    std::memcpy(out->at, at.data(), (n + 1) * sizeof(uint32_t));
    out->count = static_cast<int>(n);
    if (!boxes || n == 0) return 1;
    const size_t lines = std::max<size_t>(laid.lines.size(), 1);
    out->box = static_cast<float*>(std::malloc(n * 4 * sizeof(float)));
    out->line = static_cast<int*>(std::malloc(n * sizeof(int)));
    out->line_box = static_cast<float*>(std::malloc(lines * 4 * sizeof(float)));
    if (!out->box || !out->line || !out->line_box) {
        blit_pdf_text_free(out);
        return 0;
    }
    std::memcpy(out->box, box.data(), n * 4 * sizeof(float));
    for (size_t i = 0; i < n; ++i) out->line[i] = std::min(line[i], static_cast<int>(lines) - 1);
    std::fill(out->line_box, out->line_box + lines * 4, 0.0f);
    for (size_t k = 0; k < laid.lines.size(); ++k) std::copy(laid.lines[k].box, laid.lines[k].box + 4, out->line_box + k * 4);
    out->lines = static_cast<int>(lines);
    return 1;
}

void blit_pdf_text_free(BlitPdfText* t) {
    if (!t) return;
    std::free(t->text);
    std::free(t->at);
    std::free(t->box);
    std::free(t->line);
    std::free(t->line_box);
    *t = BlitPdfText{};
}

// (pdftohtml's XML, in points: each run of text with its box, a link in it
// as <a href="…">; one to a page of the document as "NAME.html#N". A link's
// box is its share of its run's.)
int blit_pdf_links(BlitPdf* pdf, int page, BlitPdfLink** out) {
    *out = nullptr;
    if (!pdf || pdf->locked || page < 0 || page >= pdf->pages) return 0;
    const std::string p = std::to_string(page + 1);
    std::string xml;
    if (!pdf_output(pdf, {"pdftohtml", "-xml", "-i", "-q", "-stdout", "-zoom", "1", "-f", p, "-l", p, "FILE"}, &xml)) return 0;
    std::vector<BlitPdfLink> links;
    for (size_t at = 0; (at = xml.find("<text ", at)) != std::string::npos;) {
        const size_t tag_end = xml.find('>', at), end = xml.find("</text>", at);
        if (tag_end == std::string::npos || end == std::string::npos || end < tag_end) break;
        const std::string_view tag = std::string_view(xml).substr(at, tag_end + 1 - at), body = std::string_view(xml).substr(tag_end + 1, end - tag_end - 1);
        at = end;
        if (body.find("<a ") == std::string_view::npos) continue;
        const float left = num(tag, "left"), top = num(tag, "top"), width = num(tag, "width"), height = num(tag, "height");
        // Its text, the tags taken out, and where each link's is in it.
        struct Span {
            std::string href;
            size_t from, to;
        };
        std::vector<Span> spans;
        size_t chars = 0;
        for (size_t i = 0; i < body.size();) {
            if (body[i] == '<') {
                const size_t e = body.find('>', i);
                if (e == std::string_view::npos) break;
                const std::string_view t = body.substr(i, e + 1 - i);
                if (t.starts_with("<a ")) spans.push_back({blit::entities_read(attr(t, "href")), chars, chars});
                else if (t == "</a>" && !spans.empty()) spans.back().to = chars;
                i = e + 1;
            } else {
                const size_t e = std::min(body.find('<', i), body.size());
                chars += chars_of(blit::entities_read(body.substr(i, e - i)));
                i = e;
            }
        }
        for (const Span& s : spans) {
            if (s.href.empty() || s.to <= s.from || chars == 0) continue;
            BlitPdfLink k{};
            k.page = -1;
            const size_t hash = s.href.rfind(".html#");
            if (hash != std::string::npos && s.href.find("://") == std::string::npos) {
                k.page = std::atoi(s.href.c_str() + hash + 6) - 1;
                if (k.page < 0 || k.page >= pdf->pages) continue;
            } else if (s.href.find(':') != std::string::npos) {
                k.url = strdup(s.href.c_str());
            } else {
                continue;
            }
            k.box[0] = left + width * static_cast<float>(s.from) / static_cast<float>(chars);
            k.box[2] = left + width * static_cast<float>(s.to) / static_cast<float>(chars);
            k.box[1] = top, k.box[3] = top + height;
            links.push_back(k);
        }
    }
    if (links.empty()) return 0;
    *out = static_cast<BlitPdfLink*>(std::malloc(links.size() * sizeof(BlitPdfLink)));
    if (!*out) {
        for (BlitPdfLink& k : links) std::free(k.url);
        return 0;
    }
    std::memcpy(*out, links.data(), links.size() * sizeof(BlitPdfLink));
    return static_cast<int>(links.size());
}

void blit_pdf_links_free(BlitPdfLink* links, int count) {
    if (!links) return;
    for (int i = 0; i < count; ++i) std::free(links[i].url);
    std::free(links);
}

// (pdftohtml's XML ends with the outline: <outline>, an <item page="N"> for
// each entry, an <outline> inside for those under the one before.)
int blit_pdf_outline(BlitPdf* pdf, BlitPdfHeading** out) {
    *out = nullptr;
    if (!pdf || pdf->locked) return 0;
    std::string xml;
    if (!pdf_output(pdf, {"pdftohtml", "-xml", "-i", "-q", "-stdout", "-zoom", "1", "-f", "1", "-l", "1", "FILE"}, &xml)) return 0;
    const size_t start = xml.find("<outline>");
    if (start == std::string::npos) return 0;
    std::vector<BlitPdfHeading> all;
    int depth = -1;
    for (size_t at = start; (at = xml.find('<', at)) != std::string::npos && all.size() < 4096;) {
        const size_t e = xml.find('>', at);
        if (e == std::string::npos) break;
        const std::string_view t = std::string_view(xml).substr(at, e + 1 - at);
        at = e + 1;
        if (t == "<outline>") {
            ++depth;
        } else if (t == "</outline>") {
            if (--depth < 0) break;
        } else if (t.starts_with("<item")) {
            const size_t close = xml.find("</item>", at);
            if (close == std::string::npos) break;
            BlitPdfHeading h{};
            h.title = strdup(blit::entities_read(std::string_view(xml).substr(at, close - at)).c_str());
            h.depth = std::max(depth, 0);
            const std::string_view pg = attr(t, "page");
            h.page = pg.empty() ? -1 : std::atoi(std::string(pg).c_str()) - 1;
            if (h.page >= pdf->pages) h.page = -1;
            all.push_back(h);
            at = close + 7;
        }
    }
    if (all.empty()) return 0;
    *out = static_cast<BlitPdfHeading*>(std::malloc(all.size() * sizeof(BlitPdfHeading)));
    if (!*out) {
        for (BlitPdfHeading& h : all) std::free(h.title);
        return 0;
    }
    std::memcpy(*out, all.data(), all.size() * sizeof(BlitPdfHeading));
    return static_cast<int>(all.size());
}

void blit_pdf_outline_free(BlitPdfHeading* headings, int count) {
    if (!headings) return;
    for (int i = 0; i < count; ++i) std::free(headings[i].title);
    std::free(headings);
}

}  // extern "C"

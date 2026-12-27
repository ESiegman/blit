// An animated PNG's frames put together (picture.h, on Linux: picture_linux.cpp):
// each drawn where it says, and one that says a place not wholly on the
// picture left out, the frames about it as they are. The first frame alone
// of an animated GIF, and WebP pictures too large to make room for. An
// animation whose frames would take minutes to draw.
#include <zlib.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "picture.h"

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string be32(uint32_t v) { return {static_cast<char>(v >> 24), static_cast<char>(v >> 16), static_cast<char>(v >> 8), static_cast<char>(v)}; }

static std::string chunk(const std::string& type, const std::string& data) {
    const std::string body = type + data;
    return be32(static_cast<uint32_t>(data.size())) + body + be32(static_cast<uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(body.data()), static_cast<uInt>(body.size()))));
}

// w by h pixels of one grey, compressed as a PNG's.
static std::string grey(uint32_t w, uint32_t h, uint8_t level) {
    std::string rows;
    for (uint32_t y = 0; y < h; ++y) rows += '\0' + std::string(w, static_cast<char>(level));
    uLongf size = compressBound(rows.size());
    std::string out(size, '\0');
    compress(reinterpret_cast<Bytef*>(out.data()), &size, reinterpret_cast<const Bytef*>(rows.data()), rows.size());
    out.resize(size);
    return out;
}

struct Frame {
    uint32_t w, h, x, y;
    uint8_t dispose, level;
};

// A 4 by 2 picture of these frames, the first the whole of it; each frame's
// pixels as a digit (its grey over 16), rows one after the other.
static std::string shown(const std::vector<Frame>& frames) {
    uint32_t seq = 0;
    std::string png = "\x89PNG\r\n\x1a\n" + chunk("IHDR", be32(4) + be32(2) + std::string("\x08\x00\x00\x00\x00", 5)) + chunk("acTL", be32(static_cast<uint32_t>(frames.size())) + be32(0));
    for (const Frame& f : frames) {
        const bool first = seq == 0;
        png += chunk("fcTL", be32(seq++) + be32(f.w) + be32(f.h) + be32(f.x) + be32(f.y) + std::string("\x00\x01\x00\x0a", 4) + static_cast<char>(f.dispose) + '\0');
        // (one said to be larger than the picture has the picture's pixels)
        const std::string data = grey(f.w > 4 ? 4 : f.w, f.h > 2 ? 2 : f.h, f.level);
        png += first ? chunk("IDAT", data) : chunk("fdAT", be32(seq++) + data);
    }
    png += chunk("IEND", "");
    BlitFrames out{};
    if (!blit_frames_read(png.data(), png.size(), 64, 1 << 20, &out)) return "not read";
    std::string s;
    for (int i = 0; i < out.frames; ++i) {
        if (i) s += ' ';
        for (int p = 0; p < out.w * out.h; ++p) {
            const uint8_t* const px = out.rgba + (static_cast<size_t>(i) * static_cast<size_t>(out.w * out.h) + static_cast<size_t>(p)) * 4;
            s += px[3] ? static_cast<char>('0' + px[0] / 16) : '.';
        }
    }
    blit_frames_free(&out);
    return s;
}

// A picture read, or why not.
static std::string read(const std::string& bytes) {
    BlitPicture p{};
    char why[160] = "";
    if (!blit_picture_read(bytes.data(), bytes.size(), 64, &p, why, sizeof why)) return why;
    std::string s = std::string(p.kind) + " " + std::to_string(p.w) + "x" + std::to_string(p.h) + " " + std::to_string(p.frames) + " " + std::to_string(p.rgba[0]) + "," + std::to_string(p.rgba[1]) + "," + std::to_string(p.rgba[2]);
    blit_picture_free(&p);
    return s;
}

// A GIF of 1 by 1 frames, each of one of two colours (0 red, 1 green), with a comment before each.
static std::string gif(const std::string& colours, const std::string& after = ";") {
    std::string s("GIF89a\1\0\1\0\x80\0\0\xff\0\0\0\xff\0", 19);
    for (const char c : colours) {
        s += std::string("!\xfe\3a,;\0,\0\0\0\0\1\0\1\0\0\2\2", 19);
        s += c == '0' ? '\x44' : '\x4c';  // (3 bits each: clear, the colour, end)
        s += std::string("\1\0", 2);
    }
    return s + after;
}

// A WebP of this size, from its headers alone: `frames` frames said, none with a picture in it.
static std::string webp(uint32_t w, uint32_t h, int frames) {
    const auto le = [](uint64_t v, int n) {
        std::string s;
        for (int i = 0; i < n; ++i) s += static_cast<char>(v >> (8 * i));
        return s;
    };
    const auto riff = [&](const char* type, const std::string& d) { return type + le(d.size(), 4) + d + (d.size() & 1 ? std::string(1, '\0') : ""); };
    // (A VP8L picture's header, 1 by 1, and too little after it.)
    const std::string pixel = riff("VP8L", std::string("\x2f\0\0\0\0\0\0\0", 8));
    std::string body = "WEBP" + riff("VP8X", le(2, 4) + le(w - 1, 3) + le(h - 1, 3)) + riff("ANIM", le(0, 4) + le(0, 2));
    for (int i = 0; i < frames; ++i) body += riff("ANMF", le(0, 6) + le(0, 6) + le(100, 3) + le(0, 1) + pixel);
    return riff("RIFF", body);
}

int main() {
    const Frame whole{4, 2, 0, 0, 0, 0x10};
    check("a frame where it says", shown({whole, {2, 1, 1, 1, 0, 0x20}}), "11111111 11111221");
    check("cleared after it", shown({whole, {2, 1, 1, 1, 1, 0x20}, {1, 1, 0, 0, 0, 0x30}}), "11111111 11111221 31111..1");
    check("taken off after it", shown({whole, {2, 1, 1, 1, 2, 0x20}, {1, 1, 0, 0, 0, 0x30}}), "11111111 11111221 31111111");
    // Not wholly on the picture: nothing drawn or cleared, the next as it says.
    const Frame next{1, 1, 0, 0, 0, 0x30};
    for (const Frame& off : {Frame{2, 1, 3, 0, 1, 0x20}, Frame{2, 1, 4, 0, 1, 0x20}, Frame{1, 2, 0, 1, 1, 0x20}, Frame{2, 1, 0xFFFFFFFF, 0, 1, 0x20}, Frame{1, 2, 0, 0xFFFFFFFF, 1, 0x20},
                             Frame{0xFFFFFFFF, 1, 2, 0, 1, 0x20}, Frame{1, 0xFFFFFFFF, 0, 2, 1, 0x20}, Frame{2, 1, 0x7FFFFFFF, 0, 2, 0x20}})
        check(("a frame at " + std::to_string(off.x) + ", " + std::to_string(off.y) + " of " + std::to_string(off.w) + " by " + std::to_string(off.h)).c_str(), shown({whole, off, next}), "11111111 11111111 31111111");
    check("a GIF: its first frame, and how many", read(gif("011")), "GIF 1x1 3 255,0,0");
    check("one frame", read(gif("1")), "GIF 1x1 1 0,255,0");
    check("cut off after its second", read(gif("01", "")), "GIF 1x1 2 255,0,0");
    check("cut off in its second", read(gif("01").substr(0, 45)), "GIF 1x1 1 255,0,0");
    // (Were it given to the decoder, that would ask for 1 TB.)
    BlitFrames none{};
    const std::string wide = webp(1u << 19, 1u << 12, 2);
    check("a WebP too large: not read", read(wide), "not a picture this system can read");
    check("nor its frames", blit_frames_read(wide.data(), wide.size(), 64, 1 << 20, &none) ? "read" : "no", "no");
    // (Drawn, the frames of these few kilobytes would be a hundred thousand million pixels.)
    const auto frames = [&](const std::string& bytes) {
        const int n = blit_frames_read(bytes.data(), bytes.size(), 64, 1 << 20, &none) ? none.frames : 0;
        blit_frames_free(&none);
        return std::to_string(n);
    };
    std::string gif_of_many = gif(std::string(400, '0'));
    check("a GIF's frames", frames(gif_of_many), "400");
    for (const size_t at : {6u, 8u}) gif_of_many.replace(at, 2, "\x80\x3e", 2);  // (16000 by 16000)
    check("too large in all: none", frames(gif_of_many), "0");
    check("a WebP's too", frames(webp(16000, 16000, 400)), "0");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("apng: all passed\n");
    return failed ? 1 : 0;
}

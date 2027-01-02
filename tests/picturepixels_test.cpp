// A picture's own pixels (src/editor/picturepixels.hpp): a PNG's exact where
// it is see-through, grey as three colours, a place in one read smaller, a
// frame of an animation, and what is not a picture.
#include <zlib.h>

#include <cstdio>
#include <string>
#include <vector>

#include "picturepixels.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string be32(u32 v) { return {static_cast<char>(v >> 24), static_cast<char>(v >> 16), static_cast<char>(v >> 8), static_cast<char>(v)}; }

static std::string chunk(const std::string& type, const std::string& data) {
    const std::string body = type + data;
    return be32(static_cast<u32>(data.size())) + body + be32(static_cast<u32>(crc32(0, reinterpret_cast<const Bytef*>(body.data()), static_cast<uInt>(body.size()))));
}

// An 8-bit PNG of that colour type, `rows` its samples with each row's filter byte (0).
static std::string png(u32 w, u32 h, char type, const std::string& rows) {
    uLongf size = compressBound(rows.size());
    std::string z(size, '\0');
    compress(reinterpret_cast<Bytef*>(z.data()), &size, reinterpret_cast<const Bytef*>(rows.data()), rows.size());
    z.resize(size);
    return "\x89PNG\r\n\x1a\n" + chunk("IHDR", be32(w) + be32(h) + '\x08' + type + std::string(3, '\0')) + chunk("IDAT", z) + chunk("IEND", "");
}

int main() {
    PicturePixels p;
    std::string why;
    // (an alpha of 2: multiplied by it, 200 and 90 would both be told as something else)
    const std::string soft = png(2, 1, 6, std::string("\0\xC8\x5A\x07\x02\x01\x02\x03\xFF", 9));
    check("a see-through PNG read", picture_pixels(soft, 2, 1, false, &p, &why) ? "yes" : why, "yes");
    check("its colours, as the file has them", picture_pixel(p, 0, 0, 0), "0,0  R 200  G 90  B 7  A 2");
    check("the next one", picture_pixel(p, 1, 0, 0), "1,0  R 1  G 2  B 3  A 255");
    check("outside it", picture_pixel(p, 2, 0, 0) + picture_pixel(p, 0, -1, 0), "");
    check("a grey one read", picture_pixels(png(1, 2, 0, std::string("\0\x11\0\x99", 4)), 1, 2, false, &p, &why) ? "yes" : why, "yes");
    check("grey: the three colours the same", picture_pixel(p, 0, 1, 0), "0,1  R 153  G 153  B 153  A 255");
    check("not a picture", picture_pixels("nothing", 4, 4, false, &p, &why) ? "read" : "no", "no");
    check("and why is said", why.empty() ? "no" : "yes", "yes");
    check("no size", picture_pixels(soft, 0, 1, false, &p, &why) ? "read" : why, "its size is not known");

    // Two frames of two pixels, of a picture four times as wide as they were kept.
    PicturePixels f;
    f.w = 2, f.h = 1, f.full_w = 8, f.full_h = 4, f.frames = 2, f.multiplied = true;
    f.rgba = {10, 0, 0, 255, 20, 0, 0, 255, 30, 0, 0, 255, 50, 25, 0, 128};
    check("read smaller: the one it is in", picture_pixel(f, 3, 3, 0) + " | " + picture_pixel(f, 4, 0, 0), "3,3  R 10  G 0  B 0  A 255 | 4,0  R 20  G 0  B 0  A 255");
    check("the second frame, divided by its alpha again", picture_pixel(f, 7, 0, 1), "7,0  R 100  G 50  B 0  A 128");
    check("a frame past the last: the last", picture_pixel(f, 0, 0, 9), "0,0  R 30  G 0  B 0  A 255");
    check("pixels kept elsewhere", picture_pixel_of(f.rgba.data(), 2, 2, 1, 1), "1,1  R 100  G 50  B 0  A 128");
    check("and outside them", picture_pixel_of(f.rgba.data(), 2, 2, 2, 1), "");

    if (!failed) std::printf("picturepixels: ok\n");
    return failed ? 1 : 0;
}

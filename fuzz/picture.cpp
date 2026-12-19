// libFuzzer: image files read into pixels (picture.h): PNG, JPEG, GIF, WebP
// and the rest, by ImageIO on a Mac and by libpng, libjpeg-turbo, giflib and
// libwebp elsewhere, with blit's own work around them (APNG's frames, JPEG's
// orientation, the picture made smaller): a picture, then its frames.
#include <cstdint>

#include "picture.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    const int max_side = 16 + static_cast<int>(size % 1009);  // (the shrinking too, from the size: a file seeds it as it is)
    char err[256];
    BlitPicture p{};
    if (blit_picture_read(data, size, max_side, &p, err, sizeof err)) blit_picture_free(&p);
    BlitFrames f{};
    if (blit_frames_read(data, size, max_side, 16u << 20, &f)) blit_frames_free(&f);
    return 0;
}

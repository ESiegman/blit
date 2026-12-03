// OpenEXR files for the reader's tests (tests/drive/images.py), written by
// the vendored OpenEXRCore itself, so no file or download is needed:
//
//   blit_exr_fixture OUT.exr COMPRESSION scan|tile half|float
//   blit_exr_fixture --simd
//
// A 37 x 23 RGBA picture (odd sizes, so the last lines and tiles are short;
// tiles are 16 x 16) whose values are exact in half and float:
//   R = x/8 + y, G = -(x*y)/16, B = ((x + 2y) mod 7) / 4, A = 1,
// but R at (3, 4) is NaN and G at (5, 6) is +Inf. images.py works out the
// same values. COMPRESSION is none, rle, zips, zip, piz, zstd, htj2k32 or
// htj2k256 (the lossless ones). --simd prints the instruction set OpenJPH
// (HTJ2K's codec) chose for this CPU, so a test can say which of its code
// paths decoded the HTJ2K files.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "openexr.h"
#include "ojph_arch.h"

namespace {

constexpr int kW = 37, kH = 23, kTile = 16;

float value(int x, int y, int c) {
    if (c == 0) return x == 3 && y == 4 ? std::numeric_limits<float>::quiet_NaN() : static_cast<float>(x) / 8 + static_cast<float>(y);
    if (c == 1) return x == 5 && y == 6 ? std::numeric_limits<float>::infinity() : -static_cast<float>(x * y) / 16;
    if (c == 2) return static_cast<float>((x + 2 * y) % 7) / 4;
    return 1;
}

int fail(const char* what, exr_result_t r) {
    std::fprintf(stderr, "blit_exr_fixture: %s: %s\n", what, exr_get_default_error_message(r));
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "--simd") == 0) {
        const int level = ojph::get_cpu_ext_level();
#if defined(__x86_64__)
        static const char* const kNames[] = {"generic", "mmx", "sse", "sse2", "sse3", "ssse3", "sse4.1", "sse4.2", "avx", "avx2", "avx2fma", "avx512"};
        std::printf("x86_64 %s\n", level >= 0 && level <= 11 ? kNames[level] : "?");
#elif defined(__aarch64__)
        std::printf("arm64 plain (OpenJPH has no ARM SIMD code; level %d)\n", level);
#else
        std::printf("other %d\n", level);
#endif
        return 0;
    }
    if (argc != 5) {
        std::fprintf(stderr, "usage: blit_exr_fixture OUT.exr none|rle|zips|zip|piz|zstd|htj2k32|htj2k256 scan|tile half|float\n");
        return 2;
    }
    const std::string comp_name = argv[2];
    const bool tiled = std::strcmp(argv[3], "tile") == 0, half = std::strcmp(argv[4], "half") == 0;
    struct Named {
        const char* name;
        exr_compression_t c;
    };
    static const Named kComps[] = {{"none", EXR_COMPRESSION_NONE}, {"rle", EXR_COMPRESSION_RLE},         {"zips", EXR_COMPRESSION_ZIPS},
                                   {"zip", EXR_COMPRESSION_ZIP},   {"piz", EXR_COMPRESSION_PIZ},         {"zstd", EXR_COMPRESSION_ZSTD},
                                   {"htj2k32", EXR_COMPRESSION_HTJ2K32}, {"htj2k256", EXR_COMPRESSION_HTJ2K256}};
    exr_compression_t comp = EXR_COMPRESSION_LAST_TYPE;
    for (const Named& n : kComps)
        if (comp_name == n.name) comp = n.c;
    if (comp == EXR_COMPRESSION_LAST_TYPE) return std::fprintf(stderr, "blit_exr_fixture: no compression %s\n", comp_name.c_str()), 2;

    // The picture, interleaved RGBA float: OpenEXRCore converts to half where the file has it.
    std::vector<float> px(static_cast<size_t>(kW) * kH * 4);
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x)
            for (int c = 0; c < 4; ++c) px[(static_cast<size_t>(y) * kW + static_cast<size_t>(x)) * 4 + static_cast<size_t>(c)] = value(x, y, c);

    exr_context_t ctx = nullptr;
    exr_context_initializer_t init = EXR_DEFAULT_CONTEXT_INITIALIZER;
    exr_result_t r = exr_start_write(&ctx, argv[1], EXR_WRITE_FILE_DIRECTLY, &init);
    if (r != EXR_ERR_SUCCESS) return fail("start", r);
    int part = 0;
    if ((r = exr_add_part(ctx, "picture", tiled ? EXR_STORAGE_TILED : EXR_STORAGE_SCANLINE, &part)) != EXR_ERR_SUCCESS) return fail("part", r);
    if ((r = exr_initialize_required_attr_simple(ctx, part, kW, kH, comp)) != EXR_ERR_SUCCESS) return fail("attributes", r);
    for (const char* ch : {"A", "B", "G", "R"})
        if ((r = exr_add_channel(ctx, part, ch, half ? EXR_PIXEL_HALF : EXR_PIXEL_FLOAT, EXR_PERCEPTUALLY_LOGARITHMIC, 1, 1)) != EXR_ERR_SUCCESS) return fail("channel", r);
    if (tiled && (r = exr_set_tile_descriptor(ctx, part, kTile, kTile, EXR_TILE_ONE_LEVEL, EXR_TILE_ROUND_DOWN)) != EXR_ERR_SUCCESS) return fail("tiles", r);
    if ((r = exr_write_header(ctx)) != EXR_ERR_SUCCESS) return fail("header", r);

    // One chunk: its channels pointed at their place in px, encoded and written.
    auto chunk = [&](exr_chunk_info_t& ci, int x0, int y0) -> exr_result_t {
        exr_encode_pipeline_t enc{};
        exr_result_t e = exr_encoding_initialize(ctx, part, &ci, &enc);
        if (e != EXR_ERR_SUCCESS) return e;
        for (int c = 0; c < enc.channel_count; ++c) {
            exr_coding_channel_info_t& ch = enc.channels[c];
            const int k = std::strchr("RGBA", ch.channel_name[0]) - "RGBA";
            ch.encode_from_ptr = reinterpret_cast<const uint8_t*>(&px[(static_cast<size_t>(y0) * kW + static_cast<size_t>(x0)) * 4 + static_cast<size_t>(k)]);
            ch.user_pixel_stride = static_cast<int32_t>(sizeof(float) * 4);
            ch.user_line_stride = static_cast<int32_t>(sizeof(float) * 4 * kW);
            ch.user_data_type = EXR_PIXEL_FLOAT;
            ch.user_bytes_per_element = sizeof(float);
        }
        if ((e = exr_encoding_choose_default_routines(ctx, part, &enc)) == EXR_ERR_SUCCESS) e = exr_encoding_run(ctx, part, &enc);
        exr_encoding_destroy(ctx, &enc);
        return e;
    };
    if (tiled) {
        for (int ty = 0; ty * kTile < kH; ++ty)
            for (int tx = 0; tx * kTile < kW; ++tx) {
                exr_chunk_info_t ci{};
                if ((r = exr_write_tile_chunk_info(ctx, part, tx, ty, 0, 0, &ci)) != EXR_ERR_SUCCESS || (r = chunk(ci, tx * kTile, ty * kTile)) != EXR_ERR_SUCCESS)
                    return fail("tile", r);
            }
    } else {
        int32_t per = 1;
        exr_get_scanlines_per_chunk(ctx, part, &per);
        for (int y = 0; y < kH; y += per) {
            exr_chunk_info_t ci{};
            if ((r = exr_write_scanline_chunk_info(ctx, part, y, &ci)) != EXR_ERR_SUCCESS || (r = chunk(ci, 0, y)) != EXR_ERR_SUCCESS) return fail("lines", r);
        }
    }
    if ((r = exr_finish(&ctx)) != EXR_ERR_SUCCESS) return fail("finish", r);
    return 0;
}

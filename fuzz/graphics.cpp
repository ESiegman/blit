// libFuzzer: graphics captures (gfxcapture.hpp): RenderDoc's own files and
// its XML of them, every call's parameters, then what the frame did, the
// state at its events, its pictures and its page (gfxframe.hpp,
// gfxpicture.hpp, gfxpage.hpp).
#include <memory>
#include <string>

#include "fsio.hpp"
#include "gfxframe.hpp"
#include "gfxpage.hpp"
#include "gfxpicture.hpp"
#include "split.hpp"

// (Nothing here reads or writes a file.)
bool blit::fs_mkdirs(const std::string&, std::string*) { return false; }
bool blit::fs_write(const std::string&, std::string_view, std::string*, unsigned) { return false; }
bool blit::fs_read_whole(const std::string&, std::string*, std::string*, u64, std::stop_token, i64*) { return false; }

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    const std::string in(fuzz::bytes(data, size));
    const auto c = std::make_shared<blit::GfxCapture>();
    std::string why;
    std::string section;
    (void)blit::gfx_rdc_section(in, 6, &section, &why);
    if (!(blit::gfx_is_rdc(in) ? blit::gfx_read_rdc(in, c.get(), &why) : blit::gfx_read_xml(in, {}, c.get(), &why))) return 0;
    blit::GfxValue v;
    for (size_t i = 0; i < c->calls.size() && i < 2000; ++i)
        if (c->read(i, &v, &why)) (void)v.line(40);
    blit::GfxFrame f;
    if (!blit::gfx_frame(c, &f, &why)) return 0;
    blit::GfxPage page;
    const auto about = [](blit::u64, std::string*) { return 3u; };
    for (blit::u32 i = 0; i < f.events.size() && i < 40; ++i) {
        page.set(blit::gfx_state(f, i));
        (void)page.fill(about);
    }
    page.set(blit::gfx_tree(f, "a capture"));
    (void)page.fill(about);
    for (size_t i = 0; i < f.listed.size() && i < 60; ++i) {
        (void)blit::gfx_resource(f, f.listed[i]);
        blit::GfxPictureAt at;
        blit::TextureData t;
        std::string text, bytes;
        (void)blit::gfx_shader(f, f.listed[i], &text, &bytes);
        (void)blit::gfx_picture(f, f.listed[i], &at, &t, &why, 64);
    }
    return 0;
}

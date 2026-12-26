// What a captured frame did (gfxframe.hpp), the pictures in it
// (gfxpicture.hpp) and the page of it (gfxpage.hpp): the two real captures of
// tests/graphics, each read from RenderDoc's file and from its XML, and two
// Direct3D ones written by d3d.py.
#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>

#include "gfxframe.hpp"
#include "gfxpage.hpp"
#include "gfxpicture.hpp"
#include "texdata.hpp"

using namespace blit;

static int failed = 0;
static std::string dir;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    if (++failed < 60) std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.substr(0, 2000).c_str(), got.substr(0, 2000).c_str());
}
static void check(const std::string& what, bool got) { check(what, got ? "true" : "false", "true"); }
static void has(const std::string& what, const std::string& text, const std::string& part) {
    if (text.contains(part)) return;
    if (++failed < 60) std::printf("FAIL: %s: no \"%s\" in\n%s\n", what.c_str(), part.c_str(), text.substr(0, 4000).c_str());
}

static GfxFrame open(const std::string& name) {
    const auto c = std::make_shared<GfxCapture>();
    std::string why;
    check(name + " read", gfx_read_file(dir + "/" + name, c.get(), &why));
    GfxFrame f;
    check(name + ": its frame", gfx_frame(c, &f, &why));
    check(name + ": no reason", why, "");
    return f;
}

static void put(const GfxNode& n, int deep, std::string* out) {
    *out += std::string(static_cast<size_t>(deep) * 2, ' ') + n.name + (n.value.empty() ? "" : ": " + n.value) + (n.picture ? "[picture]" : "") + "\n";
    for (const GfxNode& k : n.kids) put(k, deep + 1, out);
}
static std::string text(const GfxNode& n) {
    std::string s;
    put(n, 0, &s);
    // (An enum's own spelling in blit, "4fv" in RenderDoc.)
    for (size_t i; (i = s.find("VEC4fv")) != std::string::npos;) s.erase(i, 3);
    return s;
}
static std::string events(const GfxFrame& f) {
    std::string s;
    for (const GfxEvent& e : f.events) {
        int deep = 0;
        for (i32 p = e.parent; p >= 0; p = f.events[static_cast<size_t>(p)].parent) ++deep;
        s += std::string(static_cast<size_t>(deep) * 2, ' ') + (e.number ? std::to_string(e.number) + " " : "") + e.name + (e.about.empty() ? "" : " | " + e.about) + "\n";
    }
    return s;
}
static u32 event(const GfxFrame& f, u32 number) {
    for (u32 i = 0; i < f.events.size(); ++i)
        if (f.events[i].number == number) return i;
    return ~0u;
}
static u64 named(const GfxFrame& f, const std::string& name) {
    for (const u64 id : f.listed)
        if (f.name_of(id) == name) return id;
    check("a resource named " + name, false);
    return 0;
}
static std::string pixel(const TextureData& t, int x, int y) {
    std::string s;
    for (int c = 0; c < t.channels; ++c) {
        char v[24];
        std::snprintf(v, sizeof v, "%s%.4g", c ? " " : "", static_cast<double>(t.px[(static_cast<size_t>(y) * static_cast<size_t>(t.w) + static_cast<size_t>(x)) * static_cast<size_t>(t.channels) + static_cast<size_t>(c)]));
        s += v;
    }
    return s;
}
static TextureData picture(const GfxFrame& f, const std::string& name, GfxPictureAt at = {}, int most = 0) {
    TextureData t;
    std::string why;
    check(name + "'s picture: " + why, gfx_picture(f, named(f, name), &at, &t, &why, most));
    check(name + "'s picture: no reason", why, "");
    if (t.px.empty()) t.w = t.h = 1, t.channels = 1, t.px = {0};
    return t;
}

// Two texts line by line: the first line that isn't the same.
static void lines(const std::string& what, const std::string& a, const std::string& b) {
    size_t i = 0;
    while (i < a.size() && i < b.size() && a[i] == b[i]) ++i;
    if (i == a.size() && i == b.size()) return;
    const size_t from = a.rfind('\n', i ? i - 1 : 0) + 1;
    const auto line = [&](const std::string& s) { return s.substr(std::min(from, s.size()), s.find('\n', i) - std::min(from, s.size())); };
    check(what, line(a), line(b));
}

// The same frame of both files, to the last line.
static void both(const std::string& name) {
    const GfxFrame a = open(name + ".rdc"), b = open(name + ".zip.xml");
    check(name + ": the events", events(a), events(b));
    check(name + ": the resources", std::to_string(a.listed.size()), std::to_string(b.listed.size()));
    for (u32 i = 0; i < a.events.size() && i < b.events.size(); ++i) lines(name + ": the state at " + std::to_string(i), text(gfx_state(a, i)), text(gfx_state(b, i)));
    for (const u64 id : a.listed) {
        lines(name + ": resource " + std::to_string(id), text(gfx_resource(a, id)), text(gfx_resource(b, id)));
        TextureData x, y;
        GfxPictureAt at, bt;
        std::string why, whyb;
        check("alike", gfx_picture(a, id, &at, &x, &why) == gfx_picture(b, id, &bt, &y, &whyb));
        check("alike, why", why, whyb);
        check("alike, values", x.px == y.px && at.from == bt.from);
    }
}

static void vulkan() {
    const GfxFrame f = open("frame.rdc");
    check("Vulkan's events", events(f), "Command buffer 165 | 5 draws\n  Shadows | 1 draw\n    Render pass 148 | 1 draw\n      1 vkCmdDrawIndexed | 3 indices \xC3\x97 1\n  Scene | 3 draws\n    Render pass 149 | 3 draws\n      Ground | 1 draw\n        2 vkCmdDrawIndexed | 6 indices \xC3\x97 1\n      Triangles | 2 draws\n        3 vkCmdDrawIndexed | 3 indices \xC3\x97 1\n        4 vkCmdDraw | 3 vertices \xC3\x97 2\n  Shade | 1 draw\n    5 vkCmdDispatch | 24 \xC3\x97 16 \xC3\x97 1 groups\n  6 vkCmdBlitImage | Picture \xE2\x86\x92 Image 96\nvkQueuePresentKHR | Image 96\n");
    check("counted", std::to_string(f.draws) + " " + std::to_string(f.dispatches) + " " + std::to_string(f.copies) + " " + std::to_string(f.passes) + " " + std::to_string(f.unread), "4 1 1 2 0");
    const std::string ground = text(gfx_state(f, event(f, 2)));
    has("the pipeline's shaders", ground, "Vertex shader: scene.vert  (1.3 KB), main\n");
    has("the target", ground, "Attachment 0: Picture  (192 \xC3\x97 128 R8G8B8A8_UNORM), load: CLEAR, store: STORE\n");
    has("the texture", ground, "Binding 0: COMBINED_IMAGE_SAMPLER  Checker");
    has("the push constants", ground, "Push constants from 0: 1, 1, 0, 0, 1, 1, 1, 1");
    has("the index buffer", ground, "Index buffer: buffer Shapes' indices  (18 B), offset 0");
    const std::string shade = text(gfx_state(f, event(f, 5)));
    has("a dispatch's shader", shade, "Compute shader: shade.comp");
    check("a dispatch has no targets", !shade.contains("Targets"));
    const std::string shadows = text(gfx_state(f, event(f, 1)));
    check("another pass's state isn't in it", !shadows.contains("scene.frag"));
    has("the resource's own", text(gfx_resource(f, named(f, "Checker"))), "Made by vkCreateImage");
    std::string source, bytes;
    check("a shader's bytes", gfx_shader(f, named(f, "scene.vert"), &source, &bytes) && bytes.starts_with("\x03\x02\x23\x07") && source.empty());
    const TextureData checker = picture(f, "Checker");
    check("the checker's size", checker.w == 64 && checker.h == 64 && checker.channels == 4);
    check("the checker's squares", pixel(checker, 0, 0) != pixel(checker, 16, 0) && pixel(checker, 0, 0) == pixel(checker, 16, 16));
    const TextureData depth = picture(f, "Shadow map");
    check("the depth's", depth.channels == 1 && depth.w == 64);
    const TextureData small = picture(f, "Picture", {}, 64);
    check("made smaller", small.w <= 64 && small.w >= 32 && small.h < small.w);
    TextureData none;
    GfxPictureAt at;
    std::string why;
    check("the window's has none", !gfx_picture(f, named(f, "Image 96"), &at, &none, &why));
    has("and says so", why, "keeps no contents");
    at.level = 5, why.clear();
    check("no such level", !gfx_picture(f, named(f, "Checker"), &at, &none, &why) && why.contains("no such level"));
    // SPIR-V that carries its source.
    const auto cap = std::make_shared<GfxCapture>();
    cap->api = "Vulkan", cap->xml = true;
    std::string spirv("\x03\x02\x23\x07\0\0\1\0\0\0\0\0\1\0\0\0\0\0\0\0", 20);
    spirv += std::string("\3\0\7\0\2\0\0\0\xc2\1\0\0\1\0\0\0void main", 25) + "()" + std::string("\0", 1);
    spirv += std::string("\2\0\2\0 {}\0", 8);
    GfxValue v, info, code, id;
    code.kind = GfxValue::Kind::kBytes, code.name = "pCode", code.bytes = spirv;
    info.kind = GfxValue::Kind::kStruct, info.name = "CreateInfo", info.kids = {code};
    id.kind = GfxValue::Kind::kResource, id.name = "ShaderModule", id.type = "VkShaderModule", id.u = 7;
    v.kind = GfxValue::Kind::kStruct, v.kids = {info, id};
    cap->values = {v};
    GfxCall made;
    made.id = 1001, made.name = "vkCreateShaderModule";
    cap->calls = {made};
    GfxFrame g;
    check("a shader alone", gfx_frame(cap, &g, &why));
    check("its source", gfx_shader(g, 7, &source, &bytes) && source == "void main() {}");
}

static void opengl() {
    const GfxFrame f = open("glframe.rdc");
    check("OpenGL's draws", f.draws > 0 && f.unread == 0);
    u32 last = 0;
    for (u32 i = 0; i < f.events.size(); ++i)
        if (f.events[i].what == GfxWhat::kDraw) last = i;
    const std::string s = text(gfx_state(f, last));
    has("its program", s, "Program");
    has("its vertex array", s, "Vertex array");
    bool shader = false;
    for (const u64 id : f.listed) {
        std::string source, bytes;
        if (f.resources.at(id).kind == "Shader" && gfx_shader(f, id, &source, &bytes)) shader = shader || source.contains("void main");
    }
    check("GLSL", shader);
}

static void direct3d() {
    const GfxFrame f = open("d3d11.zip.xml");
    check("Direct3D 11's events", events(f), "Walls | 1 draw\n  1 DrawIndexed | 36 indices\n2 Dispatch | 4 \xC3\x97 2 \xC3\x97 1 groups\nPresent\n");
    has("its texture, through its view", text(gfx_state(f, event(f, 1))), "Bricks  (8 \xC3\x97 8 R8G8B8A8_UNORM)");
    TextureData t = picture(f, "Bricks");
    check("its corners", pixel(t, 0, 0) + ", " + pixel(t, 7, 0) + ", " + pixel(t, 0, 7), "0 0 0 1, 1 0 0 1, 0 1 0 1");
    t = picture(f, "Bricks", {.level = 1, .layer = 0, .levels = 1, .layers = 1, .from = {}});
    check("its second level", t.w == 4 && pixel(t, 3, 3) == "1 1 0 1");
    const GfxFrame g = open("d3d12.zip.xml");
    check("Direct3D 12's lists, as they were given to the queue", events(g), "Graphics command list 41 | 1 draw\n  1 DrawInstanced | 6 vertices \xC3\x97 2\nGraphics command list 40 | 1 draw\n  2 DrawInstanced | 3 vertices \xC3\x97 2\nPresent\n");
    t = picture(g, "Tiles", {.level = 0, .layer = 1, .levels = 1, .layers = 1, .from = {}});
    check("its second layer", pixel(t, 0, 0) + ", " + pixel(t, 0, 7), "0 1 0 1, 0 0 0 1");
}

// A format's one pixel.
static std::string decoded(const std::string& format, const std::string& bytes, int x = 0, int y = 0) {
    GfxFormat f;
    std::string why;
    TextureData t;
    if (!gfx_format(format, &f, &why)) return why;
    const int side = f.block ? 4 : 1;
    if (!gfx_decode(f, bytes, side, side, &t, &why)) return why;
    return pixel(t, x, y);
}
static std::string b(std::initializer_list<int> v) {
    std::string s;
    for (const int i : v) s += static_cast<char>(i);
    return s;
}

static void formats() {
    check("RGBA8", decoded("VK_FORMAT_R8G8B8A8_UNORM", b({255, 0, 51, 255})), "1 0 0.2 1");
    check("BGRA8", decoded("DXGI_FORMAT_B8G8R8A8_UNORM", b({51, 0, 255, 255})), "1 0 0.2 1");
    check("SNORM", decoded("VK_FORMAT_R8G8_SNORM", b({127, 129})), "1 -1");
    check("UINT", decoded("DXGI_FORMAT_R16_UINT", b({0x34, 0x12})), "4660");
    check("SINT", decoded("VK_FORMAT_R32_SINT", b({0xfe, 0xff, 0xff, 0xff})), "-2");
    check("half", decoded("DXGI_FORMAT_R16G16_FLOAT", b({0, 0x3c, 0, 0xc0})), "1 -2");
    check("float", decoded("VK_FORMAT_R32_SFLOAT", b({0, 0, 0x40, 0x40})), "3");
    check("565", decoded("VK_FORMAT_R5G6B5_UNORM_PACK16", b({0, 0xf8})), "1 0 0");
    check("DXGI's 565, from its low bits", decoded("DXGI_FORMAT_B5G6R5_UNORM", b({0, 0xf8})), "1 0 0");
    check("10 and 2 bits", decoded("VK_FORMAT_A2B10G10R10_UNORM_PACK32", b({0xff, 3, 0, 0xc0})), "1 0 0 1");
    check("DXGI's 10 and 2", decoded("DXGI_FORMAT_R10G10B10A2_UNORM", b({0xff, 3, 0, 0xc0})), "1 0 0 1");
    check("11, 11 and 10", decoded("DXGI_FORMAT_R11G11B10_FLOAT", b({0xc0, 3, 0, 0})), "1 0 0");
    check("one exponent", decoded("DXGI_FORMAT_R9G9B9E5_SHAREDEXP", b({0, 1, 0, 0x80})), "1 0 0");
    check("depth", decoded("VK_FORMAT_D16_UNORM", b({0xff, 0xff})), "1");
    check("depth, floats", decoded("DXGI_FORMAT_D32_FLOAT", b({0, 0, 0, 0x3f})), "0.5");
    // One colour in each kind of block: red, but for the last pixel of BC1.
    check("BC1", decoded("DXGI_FORMAT_BC1_UNORM", b({0, 0xf8, 0x1f, 0, 0, 0, 0, 0x40})), "1 0 0 1");
    check("BC1, the last", decoded("DXGI_FORMAT_BC1_UNORM", b({0, 0xf8, 0x1f, 0, 0, 0, 0, 0x40}), 3, 3), "0 0 1 1");
    check("BC1 with a hole", decoded("VK_FORMAT_BC1_RGBA_UNORM_BLOCK", b({0, 0, 0, 0xf8, 3, 0, 0, 0})), "0 0 0 0");
    check("BC2", decoded("DXGI_FORMAT_BC2_UNORM", b({15, 0, 0, 0, 0, 0, 0, 0, 0, 0xf8, 0, 0, 0, 0, 0, 0})), "1 0 0 1");
    check("BC3", decoded("VK_FORMAT_BC3_UNORM_BLOCK", b({51, 0, 0, 0, 0, 0, 0, 0, 0, 0xf8, 0, 0, 0, 0, 0, 0})), "1 0 0 0.2");
    check("BC4", decoded("DXGI_FORMAT_BC4_UNORM", b({255, 0, 0, 0, 0, 0, 0, 0})), "1");
    check("BC4, signed", decoded("DXGI_FORMAT_BC4_SNORM", b({129, 127, 0, 0, 0, 0, 0, 0})), "-1");
    check("BC5", decoded("DXGI_FORMAT_BC5_UNORM", b({255, 0, 0, 0, 0, 0, 0, 0, 51, 0, 0, 0, 0, 0, 0, 0})), "1 0.2");
    check("a format not read", decoded("VK_FORMAT_ASTC_4x4_SRGB_BLOCK", std::string(16, '\0')).contains("ASTC_4x4_SRGB_BLOCK"));
    check("too few bytes", decoded("VK_FORMAT_R8G8B8A8_UNORM", "ab") != "0 0 0 0");
    const auto gl = [](const char* format, const char* type, const std::string& bytes) {
        GfxFormat f;
        std::string why;
        TextureData t;
        return gfx_format_gl(format, type, &f, &why) && gfx_decode(f, bytes, 1, 1, &t, &why) ? pixel(t, 0, 0) : why;
    };
    check("GL_BGRA", gl("GL_BGRA", "GL_UNSIGNED_BYTE", b({51, 0, 255, 255})), "1 0 0.2 1");
    check("GL's 565", gl("GL_RGB", "GL_UNSIGNED_SHORT_5_6_5", b({0, 0xf8})), "1 0 0");
    check("GL's 565, the other way", gl("GL_RGB", "GL_UNSIGNED_SHORT_5_6_5_REV", b({0, 0xf8})), "0 0 1");
    check("GL's 1010102", gl("GL_RGBA", "GL_UNSIGNED_INT_2_10_10_10_REV", b({0xff, 3, 0, 0xc0})), "1 0 0 1");
    check("GL's integers", gl("GL_RED_INTEGER", "GL_UNSIGNED_INT", b({7, 0, 0, 0})), "7");
    check("GL's depth", gl("GL_DEPTH_COMPONENT", "GL_FLOAT", b({0, 0, 0, 0x3f})), "0.5");
}

static void page() {
    const GfxFrame f = open("frame.rdc");
    GfxPage p;
    p.set(gfx_tree(f, "frame.rdc"));
    const auto about = [](u64, std::string* line) { return *line = "64 \xC3\x97 64", 6u; };
    GfxPage::Text t = p.fill(about);
    has("the frame's draws", t.text, "vkCmdDrawIndexed");
    check("a line each", std::to_string(p.lines()), std::to_string(std::ranges::count(t.text, '\n') + (t.text.ends_with('\n') ? 0 : 1)));
    const u32 second = event(f, 2);
    const i64 at = p.line_of_event(second);
    check("a draw's line", at >= 0 && p.at(static_cast<u64>(at))->event == second);
    // Shut the pass it is in: gone; revealed: back, on a line of its own.
    p.set_open(static_cast<u64>(at), false);
    t = p.fill(about);
    check("shut", p.line_of_event(second) < 0);
    check("revealed", p.reveal(second));
    t = p.fill(about);
    check("back", std::to_string(p.line_of_event(second)), std::to_string(at));
    p.all(false);
    const u64 few = (p.fill(about), p.lines());
    p.all(true);
    p.fill(about);
    check("all shut, all open", few > 5 && p.lines() > 2 * few);
    const std::string path = p.path_at(static_cast<u64>(p.line_of_event(second)));
    check("found by its path", p.line_of_path(path) == p.line_of_event(second));
    // Another draw's state stays as this one's was left.
    GfxPage s;
    s.set(gfx_state(f, second));
    s.fill(about);
    check("no such path", s.line_of_path("nothing") < 0);
    check("pictures", !s.pictures().empty() && s.pictures()[0].rows == 6 && s.picture_at(s.pictures()[0].line) == s.pictures()[0].of);
}

// Two channels: the first is the grey; the second how opaque it is in a picture (a PNG's grey and alpha), nothing in an array.
void two_channels() {
    TextureData t;
    t.w = t.h = 1, t.channels = 2, t.px = {0.2f, 0.6f};
    TextureView v;
    v.srgb = false;
    for (const bool alpha : {false, true}) {
        t.grey_alpha = alpha;
        std::vector<u8> out;
        texture_transform(t, v, 0, 0, 1, 1, 1, &out);
        std::string got;
        for (const u8 b : out) got += std::to_string(b) + " ";
        check(alpha ? "grey and alpha" : "an array of two", got, alpha ? "51 51 51 153 " : "51 51 51 255 ");
    }
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    dir = argv[1];
    both("frame");
    both("glframe");
    vulkan();
    opengl();
    direct3d();
    formats();
    page();
    two_channels();
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("graphics frames: ok\n");
}

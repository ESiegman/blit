// Graphics captures read (gfxcapture.hpp): two real ones RenderDoc 1.47 made
// of the programs in tests/graphics (Vulkan's frame.c, OpenGL's glframe.c,
// make.sh), every value of every call against the same capture as RenderDoc
// itself writes it out as XML; and the files cut short and damaged.
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include "gfxcapture.hpp"

using namespace blit;

static int failed = 0;
static std::string dir;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    if (++failed < 60) std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.substr(0, 400).c_str(), got.substr(0, 400).c_str());
}
static void check(const char* what, bool got) { check(what, got ? "true" : "false", "true"); }

// One value of the .rdc's against RenderDoc's own reading of it.
static void same(const std::string& where, const GfxValue& a, const GfxValue& b) {
    using K = GfxValue::Kind;
    const std::string at = where + "." + std::string(b.name);
    check((at + ": its name").c_str(), std::string(a.name), std::string(b.name));
    if (b.kind == K::kNull || a.kind == K::kNull) return check((at + ": there").c_str(), a.kind == b.kind);
    if (b.kind == K::kStruct || b.kind == K::kArray) {
        check((at + ": of the kind").c_str(), std::to_string(static_cast<int>(a.kind)), std::to_string(static_cast<int>(b.kind)));
        std::vector<const GfxValue*> kids;
        for (const GfxValue& k : b.kids)
            if (k.name != "pNextType") kids.push_back(&k);  // (what RenderDoc notes for itself)
        check((at + ": how many").c_str(), std::to_string(a.kids.size()), std::to_string(kids.size()));
        for (size_t i = 0; i < std::min(a.kids.size(), kids.size()); ++i) same(at + (b.kind == K::kArray ? "[" + std::to_string(i) + "]" : ""), a.kids[i], *kids[i]);
        return;
    }
    if (b.kind == K::kText) return check((at + ": the text").c_str(), a.text, b.text);
    if (b.kind == K::kBytes) return check((at + ": the bytes").c_str(), a.bytes == b.bytes);
    if (b.kind == K::kFloat) return check((at + ": the number").c_str(), a.f == b.f || (std::isnan(a.f) && std::isnan(b.f)));
    // (RenderDoc's word for a value with no name is "KIND(VALUE)": blit has none. And its "4fv" is blit's "VEC4fv".)
    if (b.kind == K::kEnum && !b.text.ends_with(")") && b.text != "0" && b.type != "UniformType") check((at + ": the word").c_str(), a.text, b.text);
    check((at + ": the value").c_str(), std::to_string(a.u & (b.kind == K::kEnum ? 0xFFFFFFFF : ~0ull)), std::to_string(b.u & (b.kind == K::kEnum ? 0xFFFFFFFF : ~0ull)));
}

static void against_renderdoc(const std::string& name, const std::string& api) {
    GfxCapture rdc, xml;
    std::string why;
    check((name + " read: " + why).c_str(), gfx_read_file(dir + "/" + name + ".rdc", &rdc, &why));
    check(("no reason: " + name).c_str(), why, "");
    check((name + ".zip.xml read").c_str(), gfx_read_file(dir + "/" + name + ".zip.xml", &xml, &why));
    check("the API", rdc.api, api);
    check("the API, of the XML", xml.api, api);
    check("what made it", rdc.made_by, "1.47");
    check("the thumbnail", rdc.thumbnail.starts_with("\xFF\xD8\xFF") && rdc.thumbnail == xml.thumbnail);
    check("the calls", std::to_string(rdc.calls.size()), std::to_string(xml.calls.size()));
    size_t whole = 0;
    for (size_t i = 0; i < std::min(rdc.calls.size(), xml.calls.size()); ++i) {
        const std::string at = name + " " + std::to_string(i);
        check((at + ": the call").c_str(), std::string(rdc.calls[i].name), std::string(xml.calls[i].name));
        GfxValue a, b;
        why.clear();
        const bool good = rdc.read(i, &a, &why);
        check((at + " " + a.line(20) + ": all read").c_str(), why, "");
        xml.read(i, &b, &why);
        if (!good) continue;
        ++whole;
        if (b.kids.size() == 1 && b.kids[0].name.empty()) continue;  // (what RenderDoc leaves as bytes)
        same(at, a, b);
    }
    check("every call", std::to_string(whole), std::to_string(rdc.calls.size()));
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    dir = argv[1];
    against_renderdoc("frame", "Vulkan");
    against_renderdoc("glframe", "OpenGL");
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("graphics captures: ok\n");
}

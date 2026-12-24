#pragma once
// A graphics capture's calls (gfxcapture.cpp): RenderDoc's .rdc files, and
// the same exported by RenderDoc as XML (`renderdoccmd convert -c zip.xml`
// or `-c xml`: gfxxml.cpp), read into one model without RenderDoc and
// without the GPU. Each call has a name and its parameters as a tree of
// named values. How each API's calls lie in an .rdc is data
// (gfx/calls.z, made from RenderDoc's own source by gfx/generate.py); what
// that does not describe is said, never guessed: a call's parameters must
// take up exactly the bytes the capture says they do.
#include <deque>
#include <stop_token>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common.hpp"

namespace blit {

struct GfxValue {
    enum class Kind : u8 { kNull, kStruct, kArray, kUint, kInt, kFloat, kBool, kText, kBytes, kResource, kEnum };
    std::string_view name, type;  // (kept by the capture, or for good)
    Kind kind = Kind::kNull;
    u64 u = 0;               // a number's, a bool's, a resource's or an enum's (an int's as i64)
    double f = 0;            // a float's
    std::string text;        // a text; an enum's word, or its flags' with " | "
    std::string_view bytes;  // (in the capture)
    std::vector<GfxValue> kids;

    const GfxValue* kid(std::string_view n) const;
    // By its path, "CreateInfo.extent.width", "pBuffers.0" (null: none).
    const GfxValue* at(std::string_view path) const;
    u64 num(std::string_view path, u64 otherwise = 0) const;
    std::string word(std::string_view path) const;  // a text's or an enum's ("": none)
    // On one line, as it is shown: a number, "0x00000003", "VK_FORMAT_R8_UNORM", "{ 256, 256, 1 }".
    std::string line(size_t most = 160) const;
};

struct GfxCall {
    u32 id = 0;             // the chunk's number
    std::string_view name;  // "vkCmdDrawIndexed"
    u64 at = 0, len = 0;    // its bytes, in GfxCapture::data
    u64 thread = 0;
    double start_us = 0, took_us = -1;  // (on the CPU, as the program called it; -1: not kept)
};

struct GfxSection {
    std::string name;
    u32 type = 0;
    u64 bytes = 0;
};

struct GfxApi;  // (how an API's calls lie in an .rdc: gfxcapture.cpp)

struct GfxCapture {
    GfxCapture() = default;
    GfxCapture(const GfxCapture&) = delete;
    GfxCapture& operator=(const GfxCapture&) = delete;

    std::string api;            // "Vulkan", "OpenGL", "D3D11", "D3D12", or "API 11" (one not known here)
    std::string made_by;        // RenderDoc's version ("1.47"), where it is kept
    std::string kind;           // "RenderDoc capture", "RenderDoc capture as XML"
    u64 version = 0;            // of the calls' layout
    std::string thumbnail;      // a picture of the frame, a JPEG's or PNG's bytes ("": none)
    std::string profile;        // AMD's RGP profile taken with it (its bytes, "": none)
    std::vector<GfxSection> sections;
    std::vector<GfxCall> calls;
    // Whether calls' parameters are described for this API (else only their names are known).
    bool described() const { return xml || api_; }
    // A call's parameters, a struct of the call's name. False where they
    // could not all be read (*why); what was read before that is in *out.
    bool read(size_t call, GfxValue* out, std::string* why) const;

    // (Its insides: the readers'.)
    std::string data;              // an .rdc's calls, unpacked
    bool xml = false;
    std::vector<GfxValue> values;  // an XML's calls, each its parameters
    std::deque<std::string> kept;  // (texts and buffers that views above are into)
    std::unordered_map<std::string_view, std::string_view> words;
    std::string_view word(std::string_view w);  // one of `kept`, each once
    const GfxApi* api_ = nullptr;
};

// The most of a capture's calls read into memory.
constexpr u64 kGfxMost = 4ull << 30;

bool gfx_is_rdc(std::string_view head);  // by its first bytes
bool gfx_opens(std::string_view path);   // by its name: .rdc, .zip.xml, and .rdc.xml
bool gfx_read_rdc(std::string_view file, GfxCapture* out, std::string* why, std::stop_token stop = {});
// `buffers`: the .zip beside a .zip.xml (its bytes, "": none: calls' buffers then have no bytes).
bool gfx_read_xml(std::string_view text, std::string buffers, GfxCapture* out, std::string* why, std::stop_token stop = {});
// The file at a path, whichever it is.
bool gfx_read_file(const std::string& path, GfxCapture* out, std::string* why, std::stop_token stop = {});
// An .rdc's section of a type alone (6: AMD's RGP profile), unpacked. False: it has none, or why.
bool gfx_rdc_section(std::string_view file, u32 type, std::string* out, std::string* why);

}  // namespace blit

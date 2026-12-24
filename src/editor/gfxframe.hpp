#pragma once
// What a captured frame did (gfxframe.cpp), from its calls (gfxcapture.hpp):
// the draws, dispatches, clears and copies in the order the GPU was given
// them, in their passes and the groups the program named; the resources and
// their names; and the state at any of them. What a call is to that (a draw,
// a pass's start, the binding of a buffer) is a row of a table by API, and
// so another API is more rows.
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "gfxcapture.hpp"

namespace blit {

enum class GfxWhat : u8 { kGroup, kPass, kCommands, kDraw, kDispatch, kClear, kCopy, kMarker, kPresent };

struct GfxEvent {
    GfxWhat what = GfxWhat::kDraw;
    std::string name;     // "vkCmdDrawIndexed", a group's or a pass's own name
    std::string about;    // "36 indices × 2 instances"
    u32 number = 0;       // of the draws, dispatches, clears and copies, from 1 (0: none of those)
    u32 at = 0;           // where in GfxFrame::order
    i32 parent = -1;      // the event it is in
    u32 end = 0;          // the event after it and all in it
    u32 draws = 0;        // (a group's: the draws and dispatches in it)
};

struct GfxResource {
    u64 id = 0;
    std::string kind;     // "Image", "Vertex array"
    std::string name;     // the program's own, or ""
    u32 made = ~0u;       // the call it came from
    u32 held = ~0u;       // the one that has what it held as the frame started
    std::vector<u32> calls;  // those that name it, in the capture's order
};

// Lines in each other, as they are shown.
struct GfxNode {
    std::string name, value;
    u64 resource = 0;   // what the value is, if it is one
    u32 event = ~0u;    // an event it leads to
    bool open = true;
    bool heading = false;
    bool bad = false;   // (something that could not be read)
    u32 number = 0;     // shown before its name
    u64 picture = 0;    // the resource whose picture goes here
    std::vector<GfxNode> kids;
    GfxNode& add(std::string n, std::string v = {}) {
        GfxNode& k = kids.emplace_back();
        k.name = std::move(n);
        k.value = std::move(v);
        return k;
    }
};

struct GfxFrame {
    std::shared_ptr<const GfxCapture> of;
    std::vector<u32> order;       // the frame's calls as they were done (a command buffer's where it was submitted)
    std::vector<u32> scope;       // for each, where in `order` the state it adds to starts (its command buffer's start)
    std::vector<GfxEvent> events;
    std::unordered_map<u64, GfxResource> resources;
    std::vector<u64> listed;      // the resources, by kind and then as they were made
    u32 draws = 0, dispatches = 0, clears = 0, copies = 0, passes = 0;
    u32 started = ~0u;            // the call with the state the frame started in, where there is one (OpenGL)
    u32 unread = 0;               // calls whose parameters could not be read, and why the first could not
    std::string unread_why;
    bool cut = false;             // (more calls than are listed)

    std::string name_of(u64 id) const;    // its name, or "Image 126"
    std::string about(u64 id) const;      // "256 × 256 D32_SFLOAT"
};

bool gfx_frame(std::shared_ptr<const GfxCapture> of, GfxFrame* out, std::string* why, std::stop_token stop = {});
// Everything set as an event was reached: its own parameters, what it draws
// into, its shaders, what they read, its settings.
GfxNode gfx_state(const GfxFrame& f, u32 event);
// A resource: how it was made, and the events that use it.
GfxNode gfx_resource(const GfxFrame& f, u64 id);
// A shader's own text, where the capture has it (OpenGL's GLSL), or its bytes (SPIR-V, DXBC).
bool gfx_shader(const GfxFrame& f, u64 id, std::string* text, std::string* bytes);
// The image an image view is of, or `id`.
u64 gfx_image_of(const GfxFrame& f, u64 id);

}  // namespace blit

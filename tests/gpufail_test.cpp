// The Vulkan side of the GPU interface (src/gpu/gpu_vulkan.cpp) when things
// go wrong that no driver can be asked for: a GPU that stops answering is
// waited for once, and nothing it may still be using is let go of; a window's
// images that cannot be made are tried again at the next frame. Vulkan's own
// functions are called through the ones here, which say what the test wants.
//
// gpufail_test SHADERS (shaders/gen). Without a Vulkan driver (or one that
// shows in no window, for the window's part) it says so and passes.
#include <dlfcn.h>
#include <vulkan/vulkan.h>

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

#include "gpu.h"

static int failed = 0;

static void check(const std::string& what, long got, long want) {
    if (got == want) return;
    std::printf("FAIL: %s: expected %ld, got %ld\n", what.c_str(), want, got);
    ++failed;
}

namespace {

bool stalled = false;          // the GPU finishes nothing, as far as anyone is told
int waits = 0;                 // waits with a limit made while it does not
int endless = 0;               // and those with none
int let_go = 0;                // things let go of meanwhile that it may be using
int devices = 0;               // devices let go of
int no_swapchain = 0, no_view = 0, no_framebuffer = 0, no_memory = 0;  // how many of each are to fail
VkQueue queue = VK_NULL_HANDLE;          // the last that was given work
std::set<VkFence> given;                 // the fences handed to the queue
std::set<VkCommandBuffer> given_cmds;

template <class F>
F real(F, const char* name) {
    return reinterpret_cast<F>(dlsym(RTLD_NEXT, name));
}

bool fails(int& n) { return n > 0 && n-- > 0; }

}  // namespace

#define REAL(name) (real(&name, #name))

extern "C" {

VKAPI_ATTR VkResult VKAPI_CALL vkQueueSubmit(VkQueue q, uint32_t n, const VkSubmitInfo* s, VkFence f) {
    queue = q;
    if (f) given.insert(f);
    for (uint32_t i = 0; i < n; ++i)
        for (uint32_t k = 0; k < s[i].commandBufferCount; ++k) given_cmds.insert(s[i].pCommandBuffers[k]);
    return REAL(vkQueueSubmit)(q, n, s, f);
}
VKAPI_ATTR VkResult VKAPI_CALL vkWaitForFences(VkDevice d, uint32_t n, const VkFence* f, VkBool32 all, uint64_t ns) {
    if (!stalled) return REAL(vkWaitForFences)(d, n, f, all, ns);
    if (ns == UINT64_MAX) ++endless;
    else if (ns) ++waits;
    return VK_TIMEOUT;
}
VKAPI_ATTR VkResult VKAPI_CALL vkGetFenceStatus(VkDevice d, VkFence f) { return stalled ? VK_NOT_READY : REAL(vkGetFenceStatus)(d, f); }
VKAPI_ATTR VkResult VKAPI_CALL vkQueueWaitIdle(VkQueue q) {
    if (stalled) ++endless;
    return REAL(vkQueueWaitIdle)(q);
}
VKAPI_ATTR VkResult VKAPI_CALL vkDeviceWaitIdle(VkDevice d) {
    if (stalled) ++endless;
    return REAL(vkDeviceWaitIdle)(d);
}
VKAPI_ATTR void VKAPI_CALL vkDestroyFence(VkDevice d, VkFence f, const VkAllocationCallbacks* a) {
    if (stalled && given.contains(f)) ++let_go;
    given.erase(f);
    REAL(vkDestroyFence)(d, f, a);
}
VKAPI_ATTR void VKAPI_CALL vkFreeCommandBuffers(VkDevice d, VkCommandPool p, uint32_t n, const VkCommandBuffer* c) {
    for (uint32_t i = 0; i < n; ++i) let_go += stalled && given_cmds.contains(c[i]), given_cmds.erase(c[i]);
    REAL(vkFreeCommandBuffers)(d, p, n, c);
}
VKAPI_ATTR void VKAPI_CALL vkFreeMemory(VkDevice d, VkDeviceMemory m, const VkAllocationCallbacks* a) {
    let_go += stalled;
    REAL(vkFreeMemory)(d, m, a);
}
VKAPI_ATTR void VKAPI_CALL vkDestroySwapchainKHR(VkDevice d, VkSwapchainKHR s, const VkAllocationCallbacks* a) {
    let_go += stalled;
    REAL(vkDestroySwapchainKHR)(d, s, a);
}
VKAPI_ATTR void VKAPI_CALL vkDestroyDevice(VkDevice d, const VkAllocationCallbacks* a) {
    let_go += stalled;
    ++devices;
    REAL(vkDestroyDevice)(d, a);
}
VKAPI_ATTR VkResult VKAPI_CALL vkCreateSwapchainKHR(VkDevice d, const VkSwapchainCreateInfoKHR* i, const VkAllocationCallbacks* a, VkSwapchainKHR* s) {
    return fails(no_swapchain) ? VK_ERROR_OUT_OF_DEVICE_MEMORY : REAL(vkCreateSwapchainKHR)(d, i, a, s);
}
VKAPI_ATTR VkResult VKAPI_CALL vkCreateImageView(VkDevice d, const VkImageViewCreateInfo* i, const VkAllocationCallbacks* a, VkImageView* v) {
    return fails(no_view) ? VK_ERROR_OUT_OF_DEVICE_MEMORY : REAL(vkCreateImageView)(d, i, a, v);
}
VKAPI_ATTR VkResult VKAPI_CALL vkCreateFramebuffer(VkDevice d, const VkFramebufferCreateInfo* i, const VkAllocationCallbacks* a, VkFramebuffer* f) {
    return fails(no_framebuffer) ? VK_ERROR_OUT_OF_DEVICE_MEMORY : REAL(vkCreateFramebuffer)(d, i, a, f);
}
VKAPI_ATTR VkResult VKAPI_CALL vkAllocateMemory(VkDevice d, const VkMemoryAllocateInfo* i, const VkAllocationCallbacks* a, VkDeviceMemory* m) {
    return fails(no_memory) ? VK_ERROR_OUT_OF_DEVICE_MEMORY : REAL(vkAllocateMemory)(d, i, a, m);
}

}  // extern "C"

static std::string shader_files[BLIT_PIPE_POPUP_FX + 3];

static BlitGpu* make(SDL_Window* window, std::string* why) {
    BlitGpuShaders sh{};
    const auto of = [](const std::string& s) { return BlitGpuShader{s.data(), s.size(), 0}; };
    sh.vertex = of(shader_files[0]);
    for (int p = 0; p <= BLIT_PIPE_POPUP_FX; ++p) sh.fragment[p] = of(shader_files[p + 1]);
    sh.image = of(shader_files[BLIT_PIPE_POPUP_FX + 2]);
    char err[512] = "";
    BlitGpu* g = blit_gpu_create(window, &sh, 2, 0, nullptr, err, sizeof err);
    *why = err;
    return g;
}

// A frame with nothing drawn in it.
static int frame(BlitGpu* g, int w, int h) {
    int tw = 0, th = 0;
    const int r = blit_gpu_begin(g, w, h, &tw, &th, nullptr);
    if (r != BLIT_FRAME_DRAWN) return r;
    if (!blit_gpu_cells(g, 16)) return BLIT_FRAME_FAILED;
    const uint8_t uniforms[256] = {};
    return blit_gpu_end(g, uniforms, sizeof uniforms, 1, nullptr, 0, nullptr);
}

static void stall() { stalled = true, waits = endless = let_go = devices = 0; }

int main(int argc, char** argv) {
    if (argc < 2) return std::printf("usage: gpufail_test SHADERS\n"), 2;
    const char* names[] = {"grid.vert", "grid.frag", "grid_fx.frag", "grid_dim.frag", "popup.frag", "popup_fx.frag", "image.frag"};
    static_assert(std::size(names) == std::size(shader_files));
    for (size_t i = 0; i < std::size(names); ++i) {
        std::ifstream in(std::string(argv[1]) + "/" + names[i] + ".spv", std::ios::binary);
        shader_files[i].assign(std::istreambuf_iterator<char>(in), {});
        if (shader_files[i].empty()) return std::printf("FAIL: no shader %s\n", names[i]), 1;
    }
    const std::vector<uint8_t> atlas(256 * 256, 0x55);
    std::vector<uint8_t> pixels(64 * 64 * 4);
    std::string why;

    BlitGpu* g = make(nullptr, &why);
    if (!g) return std::printf("gpufail: skipped, no Vulkan device: %s\n", why.c_str()), 0;
    // Glyph rows staged in a frame, then more than there is memory for: the
    // frame is drawn with the ones it has.
    check("an image to draw into", blit_gpu_set_offscreen(g, 64, 64), 1);
    check("an atlas", blit_gpu_set_atlas(g, 256, 256), 1);
    int w = 0, h = 0;
    check("a frame begun", blit_gpu_begin(g, 0, 0, &w, &h, nullptr), BLIT_FRAME_DRAWN);
    blit_gpu_cells(g, 16);
    blit_gpu_atlas_rows(g, atlas.data(), 0, 4);
    no_memory = 2;  // (in the GPU's own memory, and in any)
    blit_gpu_atlas_rows(g, atlas.data(), 0, 256);
    no_memory = 0;
    const uint8_t uniforms[256] = {};
    check("the frame drawn without the rows there was no memory for", blit_gpu_end(g, uniforms, sizeof uniforms, 1, nullptr, 0, nullptr), BLIT_FRAME_DRAWN);
    check("and the next", frame(g, 0, 0), BLIT_FRAME_DRAWN);

    // Stopped during a copy made outside a frame.
    blit_gpu_wait_idle(g);
    stall();
    blit_gpu_atlas_rows(g, atlas.data(), 0, 8);
    check("lost, once a copy is not finished in time", blit_gpu_lost(g), 1);
    check("nothing read back", blit_gpu_read_pixels(g, pixels.data(), 64, 64), 0);
    check("no other image", blit_gpu_set_offscreen(g, 32, 32), 0);
    check("no other atlas", blit_gpu_set_atlas(g, 128, 128), 0);
    check("no frame", frame(g, 0, 0), BLIT_FRAME_LOST);
    check("one wait in all", waits, 1);
    check("none without a limit", endless, 0);
    check("nothing let go of", let_go, 0);
    stalled = false;  // (it was only slow, and is done now: all is let go of)
    REAL(vkQueueWaitIdle)(queue);
    blit_gpu_destroy(g);
    check("the device let go of, the GPU done after all", devices, 1);

    // Stopped during a frame, and never done.
    g = make(nullptr, &why);
    if (!g) return std::printf("FAIL: no second device: %s\n", why.c_str()), 1;
    blit_gpu_set_offscreen(g, 64, 64);
    blit_gpu_set_atlas(g, 256, 256);
    stall();
    check("a frame given", frame(g, 0, 0), BLIT_FRAME_DRAWN);
    blit_gpu_wait_idle(g);
    check("lost, once a frame is not finished in time", blit_gpu_lost(g), 1);
    blit_gpu_destroy(g);
    check("quitting: one wait in all", waits, 1);
    check("quitting: none without a limit", endless, 0);
    check("quitting: nothing let go of", let_go, 0);
    stalled = false;

    // A window's.
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    SDL_Window* win = SDL_Init(SDL_INIT_VIDEO) ? SDL_CreateWindow("gpufail", 320, 200, SDL_WINDOW_VULKAN) : nullptr;
    SDL_Window* other = win ? SDL_CreateWindow("other", 320, 200, SDL_WINDOW_VULKAN) : nullptr;
    g = other ? make(win, &why) : nullptr;
    if (!g) {
        std::printf("gpufail: the window's part skipped: %s\n", other ? why.c_str() : SDL_GetError());
        return failed ? 1 : 0;
    }
    blit_gpu_set_atlas(g, 256, 256);
    check("a window's frame", frame(g, 320, 200), BLIT_FRAME_DRAWN);
    int size = 320;
    for (int* const no : {&no_swapchain, &no_view, &no_framebuffer}) {
        const std::string what = no == &no_swapchain ? "swapchain" : no == &no_view ? "image view" : "framebuffer";
        size += 10;
        *no = 1;
        check("no memory for the " + what + " at a new size", frame(g, size, 200), BLIT_FRAME_FAILED);
        check("the " + what + " tried again", frame(g, size, 200), BLIT_FRAME_DRAWN);
        check("and the frame after it", frame(g, size, 200), BLIT_FRAME_DRAWN);
    }
    const int id = blit_gpu_window_add(g, other);
    check("another window", id > 0, 1);
    blit_gpu_window_use(g, id);
    check("its frame", frame(g, 320, 200), BLIT_FRAME_DRAWN);
    // (A frame begun and given up: its image is held for the next.)
    check("a frame of it begun", blit_gpu_begin(g, 320, 200, &w, &h, nullptr), BLIT_FRAME_DRAWN);
    blit_gpu_cancel(g);
    stall();
    check("no frame at a new size", frame(g, 400, 200), BLIT_FRAME_LOST);
    blit_gpu_window_drop(g, id);
    blit_gpu_destroy(g);
    check("a window: one wait in all", waits, 1);
    check("a window: none without a limit", endless, 0);
    check("a window: nothing let go of", let_go, 0);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("gpufail: all passed\n");
    std::fflush(stdout);
    std::_Exit(failed ? 1 : 0);  // (not through the driver's own ends: the devices left as they were)
}

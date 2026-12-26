// A window of the desktop's, made (windowmake.hpp).
//
// On Wayland SDL waits, as it makes a window, for the compositor's word on
// its size, and where the window's frame is libdecor's (GNOME) it waits in
// libdecor_dispatch. That takes in what has come already and then waits for
// more, without looking whether what SDL waits for was in it. It can be: the
// GPU driver's threads read the same connection for the windows there are.
// blit then stood still until the compositor had something else to say, which
// on a screen where nothing moves is never. So while a window is made, a
// thread asks the compositor for an answer every 20 ms, which ends that wait.
#include "windowmake.hpp"
#include "threadstart.hpp"

#include <SDL3/SDL.h>

#if defined(__linux__)
#include <dlfcn.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string_view>
#include <thread>
#endif

namespace blit {

#if defined(__linux__)
namespace {

// The compositor asked for an answer again and again until this ends.
class Nudge {
public:
    Nudge() {
        const char* driver = SDL_GetCurrentVideoDriver();
        if (!driver || std::string_view(driver) != "wayland") return;
        display_ = SDL_GetPointerProperty(SDL_GetGlobalProperties(), SDL_PROP_GLOBAL_VIDEO_WAYLAND_WL_DISPLAY_POINTER, nullptr);
        lib_ = dlopen("libwayland-client.so.0", RTLD_NOW | RTLD_LOCAL);  // (SDL's own: it is loaded already)
        if (!display_ || !lib_) return;
        make_queue_ = reinterpret_cast<void* (*)(void*)>(dlsym(lib_, "wl_display_create_queue"));
        roundtrip_ = reinterpret_cast<int (*)(void*, void*)>(dlsym(lib_, "wl_display_roundtrip_queue"));
        end_queue_ = reinterpret_cast<void (*)(void*)>(dlsym(lib_, "wl_event_queue_destroy"));
        if (!make_queue_ || !roundtrip_ || !end_queue_) return;
        thread_ = jthread_start([this](const std::stop_token& stop) { run(stop); });
    }
    ~Nudge() {
        thread_.reset();  // (told to stop, and waited for)
        if (lib_) dlclose(lib_);
    }
    Nudge(const Nudge&) = delete;
    Nudge& operator=(const Nudge&) = delete;

private:
    void run(const std::stop_token& stop) {
        std::mutex mu;
        std::condition_variable_any ended;
        std::unique_lock lock(mu);
        void* queue = nullptr;  // (the answers' own: what is SDL's stays for SDL to take)
        while (!ended.wait_for(lock, stop, std::chrono::milliseconds(20), [&] { return stop.stop_requested(); })) {
            if (!queue) queue = make_queue_(display_);
            if (!queue || roundtrip_(display_, queue) < 0) break;
        }
        if (queue) end_queue_(queue);
    }

    void* display_ = nullptr;
    void* lib_ = nullptr;
    void* (*make_queue_)(void*) = nullptr;
    int (*roundtrip_)(void*, void*) = nullptr;
    void (*end_queue_)(void*) = nullptr;
    std::optional<std::jthread> thread_;
};

}  // namespace
#endif

SDL_Window* window_make(const char* title, int w, int h) {
#if defined(__APPLE__)
    const SDL_WindowFlags gpu = SDL_WINDOW_METAL;
#else
    const SDL_WindowFlags gpu = SDL_WINDOW_VULKAN;
#endif
#if defined(__linux__)
    const Nudge nudge;
#endif
    return SDL_CreateWindow(title, w, h, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | gpu);
}

}  // namespace blit

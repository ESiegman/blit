// The status bar's GPU word (blit.opt.gpu.status, off by default): "GPU 80%
// 1/20 GB" for the GPUs of the folder's machine, looked at every two
// seconds through the driver's own files (sysfs: no amd-smi started), and
// only while a run of a task or a debugging session is live; at no other
// time is anything asked, and the word goes. It is redrawn only when its
// rounded figures change (gpusample.cpp).
#include <SDL3/SDL.h>

#include <mutex>

#include "app.hpp"
#include "gpusample.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

struct GpuUi {
    std::string word;
    bool asking = false, ticking = false;
};

namespace {

constexpr Uint32 kGpuEveryMs = 2000;

}  // namespace

bool App::gpu_live() { return build_live() || debug_running(); }

std::string App::gpu_word() {
    if (!cfg_.gpu_status) return {};
    if (!gpustat_) gpustat_ = std::make_shared<GpuUi>();
    if (!gpustat_->ticking && gpu_live()) gpu_tick();
    return gpustat_->word;
}

void App::gpu_tick() {
    GpuUi& g = *gpustat_;
    if (!cfg_.gpu_status || !gpu_live()) {
        g.ticking = false;
        if (!g.word.empty()) g.word.clear(), dirty_ = true;
        return;
    }
    g.ticking = true;
    if (!g.asking) {
        g.asking = true;
        std::string host, there;
        if (const std::string* root = panel_root()) split_remote(*root, &host, &there);
        std::string script = gpu_sysfs_script();
        if (const char* drm = SDL_getenv("BLIT_GPU_SYSFS"); drm && *drm)  // (the tests': a folder in /sys/class/drm's place)
            for (size_t at; (at = script.find("/sys/class/drm")) != std::string::npos;) script.replace(at, 14, drm);
        host_run(host, {"sh", "-c", script}, "/", [this](int, const std::string& out, const std::string&) {
            gpustat_->asking = false;
            std::string word = gpu_status_word(read_gpu_sysfs(out));
            if (!cfg_.gpu_status || !gpu_live()) word.clear();
            if (word != gpustat_->word) gpustat_->word = std::move(word), dirty_ = true;
        });
    }
    SDL_AddTimer(
        kGpuEveryMs,
        [](void* app, SDL_TimerID, Uint32) -> Uint32 {
            App* a = static_cast<App*>(app);
            {
                std::lock_guard lock(a->later_mu_);
                a->later_.push_back([a] { a->gpu_tick(); });
            }
            post_wake(Wake::kRemote);
            return 0;
        },
        this);
}

}  // namespace blit

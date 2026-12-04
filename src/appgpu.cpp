// Also rocr-debug-agent's dumps ("Open a GPU dump…"): the waves it wrote
// out, grouped by kernel, why they stopped and where, each group a problem
// at its place (F8 goes there); Enter on a group goes to its place, on a
// wave to its block (its registers and code) further down.
//
// The status bar's GPU word (blit.opt.gpu.status, off by default): "GPU 80%
// 1/20 GB" for the GPUs of the folder's machine, looked at every two
// seconds through the driver's own files (sysfs: no amd-smi started), and
// only while a run of a task or a debugging session is live; at no other
// time is anything asked, and the word goes. It is redrawn only when its
// rounded figures change (gpusample.cpp).
#include <SDL3/SDL.h>

#include <mutex>

#include "app.hpp"
#include "buildscan.hpp"
#include "fsio.hpp"
#include "gpusample.hpp"
#include "gpuwaves.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

struct GpuUi {
    std::string word;
    bool asking = false, ticking = false;
    // A dump's tab: each line's place to go to (a file and line), or the line of its own to go to.
    struct Dump {
        u64 doc = 0;
        std::vector<std::pair<std::string, u32>> place;
        std::vector<u64> to_line;
    };
    std::vector<Dump> dumps;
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

static std::string dump_leaf(std::string_view path) { return std::string(path.substr(path.find_last_of('/') + 1)); }

void App::gpu_dump_pick() {
    const std::string start = build_root();
    find_choose(kFindOpen, "Open a GPU dump (rocr-debug-agent's)", start.empty() ? std::string() : start + "/", [this](const std::string& path) {
        if (!path.empty()) gpu_dump_open(full_path(path));
    });
}

void App::gpu_dump_open(const std::string& path, bool quiet) {
    std::string text;
    if (!fs_read(path, &text, 64u << 20)) {
        if (!quiet) notify("Could not read " + path, 1);
        return;
    }
    const std::vector<GpuDumpWave> waves = read_debug_agent_dump(text);
    if (waves.empty()) {
        if (!quiet) notify(dump_leaf(path) + " has no waves in it (not a rocr-debug-agent dump?)", 1);
        return;
    }
    if (!gpustat_) gpustat_ = std::make_shared<GpuUi>();
    GpuUi& g = *gpustat_;
    std::erase_if(g.dumps, [&](const GpuUi::Dump& d) { return !find_doc(d.doc); });
    Doc* d = add_doc(pane_->tab + 1);
    d->title = "GPU dump: " + dump_leaf(path);
    d->read_only = true;
    for (size_t i = 0; i < pane_->docs.size(); ++i)
        if (pane_->docs[i].get() == d) tab_show(i);
    GpuUi::Dump dump;
    dump.doc = d->id;
    // Groups: kernel, reason, place.
    struct Group {
        std::string kernel, reason, file;
        u32 line = 0;
        std::vector<size_t> waves;
    };
    std::vector<Group> groups;
    for (size_t i = 0; i < waves.size(); ++i) {
        const GpuDumpWave& w = waves[i];
        auto it = std::ranges::find_if(groups, [&](const Group& x) { return x.kernel == w.kernel && x.reason == w.reason && x.file == w.file && x.line == w.line; });
        if (it == groups.end()) groups.push_back({w.kernel, w.reason, w.file, w.line, {}}), it = groups.end() - 1;
        it->waves.push_back(i);
    }
    // (The dump's source paths are the GPU machine's: on another machine, there.)
    std::string host, there;
    const bool far = split_remote(path, &host, &there);
    auto local = [&](const std::string& f) { return f.empty() || !far ? f : remote_prefix(host) + f; };
    std::string out;
    std::vector<u32> off;
    std::vector<u8> style;
    auto line = [&](const std::string& l, u8 st, std::pair<std::string, u32> place = {}, u64 to = ~0ull) {
        off.push_back(static_cast<u32>(out.size()));
        style.push_back(st);
        out += l + "\n";
        dump.place.push_back(std::move(place));
        dump.to_line.push_back(to);
    };
    line(std::to_string(waves.size()) + (waves.size() == 1 ? " wave" : " waves") + " in " + dump_leaf(path) + " (rocr-debug-agent) \xC2\xB7 Enter: a group's place, a wave's registers", 3);
    std::vector<size_t> wave_line(waves.size()), at_line;
    for (const Group& x : groups) {
        line("", 0);
        const std::string where = x.file.empty() ? std::string("(no source)") : dump_leaf(x.file) + ":" + std::to_string(x.line);
        line(x.kernel + " \xC2\xB7 " + (x.reason.empty() ? std::string("stopped") : x.reason) + " \xC2\xB7 " + where + " \xC2\xB7 " + std::to_string(x.waves.size()) + (x.waves.size() == 1 ? " wave" : " waves"), 3,
             {local(x.file), x.line});
        for (const size_t i : x.waves) {
            wave_line[i] = dump.to_line.size();
            line("  " + waves[i].name + "  pc " + waves[i].pc + "  exec " + waves[i].exec, 0);
        }
    }
    line("", 0);
    for (size_t i = 0; i < waves.size(); ++i) {
        dump.to_line[wave_line[i]] = dump.to_line.size();  // (its line above goes here)
        size_t at = 0;
        const std::string& b = waves[i].text;
        bool first = true;
        while (at < b.size()) {
            size_t nl = b.find('\n', at);
            if (nl == std::string::npos) nl = b.size();
            line(b.substr(at, nl - at), first ? 3 : 0);
            first = false;
            at = nl + 1;
        }
    }
    debug_tab_fill(*d, std::move(out), std::move(off), std::move(style), 0, 0);
    g.dumps.push_back(std::move(dump));
    // Each group a problem at its place.
    std::vector<BuildProblem> problems;
    for (const Group& x : groups) {
        if (x.file.empty()) continue;
        BuildProblem p;
        p.path = local(x.file);
        p.line = std::max<u32>(1, x.line);
        p.message = (x.reason.empty() ? std::string("stopped") : x.reason) + " in " + x.kernel + ": " + std::to_string(x.waves.size()) + (x.waves.size() == 1 ? " wave" : " waves");
        p.code = "rocr-debug-agent";
        problems.push_back(std::move(p));
    }
    build_crashes(d->id, d->title, std::move(problems));
}

// A run with rocr-debug-agent has failed: its dump, if it wrote one (a GPU
// fault's), opened, its places problems. `file` as the run's command
// names it: a whole path on the run's machine, or from its folder `dir`.
void App::gpu_dump_after(const std::string& dir, const std::string& file) {
    std::string host, there;
    const bool far = split_remote(dir, &host, &there);
    std::string path = file.starts_with('/') ? file : (far ? there : dir) + "/" + file;
    if (far) path = remote_prefix(host) + path;
    gpu_dump_open(path, true);
}

bool App::gpu_dump_key(const SDL_KeyboardEvent& k) {
    if (!gpustat_ || !pane_->doc) return false;
    if ((k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    Doc& d = *pane_->doc;
    for (const GpuUi::Dump& dump : gpustat_->dumps) {
        if (dump.doc != d.id) continue;
        const u64 line = d.ed.buf.line_of(d.ed.cursor());
        if (line < dump.place.size() && !dump.place[line].first.empty()) {
            go_to_place(dump.place[line].first, dump.place[line].second, 1);
        } else if (line < dump.to_line.size() && dump.to_line[line] != ~0ull && dump.to_line[line] < d.ed.buf.line_count()) {
            d.ed.move_to(d.ed.buf.line_start(dump.to_line[line]), false);
            scroll_to_cursor();
            dirty_ = true;
        }
        return true;
    }
    return false;
}

}  // namespace blit

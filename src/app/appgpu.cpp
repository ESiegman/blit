// Also rocr-debug-agent's dumps ("Open a GPU dump…"): the waves it wrote
// out, grouped by kernel, why they stopped and where, each group a problem
// at its place (F8 goes there); Enter on a group goes to its place, on a
// wave to its block (its registers and code) further down.
//
// The status bar's GPU word (blit.opt.gpu.status, off by default): "GPU 80%
// 1/20 GB" for the GPUs of the folder's machine, looked at every two
// seconds through AMD's driver's own files (sysfs: no amd-smi started) and
// nvidia-smi where there is one, and only while a run of a task or a debugging session is live; at no other
// time is anything asked, and the word goes. It is redrawn only when its
// rounded figures change (gpusample.cpp).
#include <SDL3/SDL.h>

#include <memory>
#include <mutex>

#include "appgpu.hpp"
#include "build.hpp"
#include "buildscan.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "gitpanel.hpp"
#include "gpukit.hpp"
#include "gpusample.hpp"
#include "gpuwaves.hpp"
#include "hipify.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "termtabs.hpp"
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
    u64 hipify_doc = 0;  // (the HIPIFY statistics tab, filled again by each run that prints them)
};

namespace {

constexpr Uint32 kGpuEveryMs = 2000;
constexpr u64 kDumpMost = 64u << 20;  // of a GPU dump: more of it is not read
constexpr const char* kDumpEnd = "its last 64 MB";

}  // namespace

GpuDumpFeature::~GpuDumpFeature() {
    if (timer_) SDL_RemoveTimer(timer_);
}

bool GpuDumpFeature::asking() const { return stat_ && stat_->asking; }

bool GpuDumpFeature::live() { return build_.build_live() || debug_.debug_running(); }

std::string GpuDumpFeature::word() {
    if (!workspace_.config().gpu_status) return {};
    if (!stat_) stat_ = std::make_shared<GpuUi>();
    if (!live()) {  // (nothing live: the word goes now, not at the next look's time)
        stat_->word.clear();
        return {};
    }
    if (!stat_->ticking) tick();
    return stat_->word;
}

void GpuDumpFeature::tick() {
    if (!stat_) return;
    timer_ = 0;
    GpuUi& g = *stat_;
    if (!workspace_.config().gpu_status || !live()) {
        g.ticking = false;
        if (!g.word.empty()) g.word.clear(), status_.redraw();
        return;
    }
    g.ticking = true;
    if (!g.asking) {
        g.asking = true;
        std::string host, there;
        if (const std::string* root = workspace_.open_folder()) split_remote(*root, &host, &there);
        const std::string script = gpu_look_script(true, SDL_getenv("BLIT_GPU_SYSFS"));  // (the tests': a folder in /sys/class/drm's place)
        tasks_.host_run(host, {"sh", "-c", script}, "/", [this](int, const std::string& out, const std::string&) {
            stat_->asking = false;
            std::string word = gpu_status_word(read_gpu_look(out).gpus);
            if (!workspace_.config().gpu_status || !live()) word.clear();
            if (word != stat_->word) stat_->word = std::move(word), status_.redraw();
        });
    }
    // (On SDL's own thread: it wakes the main loop and touches nothing of the feature's, which may be gone.)
    timer_ = SDL_AddTimer(
        kGpuEveryMs,
        [](void*, SDL_TimerID, Uint32) -> Uint32 {
            post_wake(Wake::kGpuLook);
            return 0;
        },
        nullptr);
}

static std::string dump_leaf(std::string_view path) { return std::string(path_base(path)); }

void GpuDumpFeature::dump_pick() {
    const std::string start = workspace_.build_root();
    status_.ask_file("Open a GPU dump (rocr-debug-agent's)", start.empty() ? std::string() : start + "/", [this](const std::string& path) {
        if (!path.empty()) dump_open(full_path(path));
    });
}

// (Read and taken apart on a worker: a big kernel's dump is tens of
// megabytes, and may be on another machine. Of a larger file its end: a
// job's log has them there, after all the job said.)
void GpuDumpFeature::dump_open(const std::string& path, DumpOf of) {
    const bool quiet = of == DumpOf::kFailed || of == DumpOf::kPassed;
    const std::string reading = "Reading " + dump_leaf(path) + "\xE2\x80\xA6";
    if (!quiet) status_.notify(reading);
    tasks_.job([this, path, quiet, of, reading](std::stop_token stop) -> std::function<void()> {
        std::string text, why;
        u64 before = 0;
        const bool read = fs_read_tail(path, kDumpMost, &text, &why, stop, &before);
        if (stop.stop_requested()) return {};
        std::vector<GpuDumpWave> waves;
        if (read) waves = read_debug_agent_dump(text);
        if (of == DumpOf::kPassed && std::ranges::none_of(waves, [](const GpuDumpWave& w) { return !w.reason.empty(); })) waves.clear();
        return [this, path, quiet, of, reading, read, why, cut = before > 0, waves = std::move(waves)] {
            if (!quiet) status_.unnotify(reading);
            if (!waves.empty()) return dump_show(path, waves, cut);
            if (read && of == DumpOf::kRunning) return status_.notify("No waves to dump: no kernel was on the GPU just then (between two short ones, or the program is working on the CPU)", 1);
            if (!quiet) status_.notify(!read ? "Could not read " + path + ": " + why : dump_leaf(path) + " has no waves in " + (cut ? kDumpEnd : "it") + " (not a rocr-debug-agent dump?)", 1);
        };
    });
}

// A dump's tab: its waves by group, then each one's registers.
void GpuDumpFeature::dump_show(const std::string& path, const std::vector<GpuDumpWave>& waves, bool cut) {
    if (!stat_) stat_ = std::make_shared<GpuUi>();
    GpuUi& g = *stat_;
    std::erase_if(g.dumps, [&](const GpuUi::Dump& d) { return !docs_.find_doc(d.doc); });
    Doc* d = docs_.new_doc();
    d->title = "GPU dump: " + dump_leaf(path);
    d->read_only = true;
    docs_.show_doc(d->id);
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
    line(std::to_string(waves.size()) + (waves.size() == 1 ? " wave" : " waves") + " in " + dump_leaf(path) + " (rocr-debug-agent" + (cut ? std::string("; ") + kDumpEnd + " only" : std::string()) + ") \xC2\xB7 Enter: a group's place, a wave's registers", 3);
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
    panels_.view_fill(d->id, std::move(out), std::move(off), std::move(style), 0, 0);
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
    build_.build_crashes(d->id, d->title, std::move(problems));
}

// A run with rocr-debug-agent has ended: its dump, if it wrote one (a GPU
// fault's), opened, its places problems. `file` as the run's command
// names it: a whole path on the run's machine, or from its folder `dir`.
void GpuDumpFeature::dump_after(const std::string& dir, const std::string& file, DumpOf of) {
    std::string host, there;
    const bool far = split_remote(dir, &host, &there);
    std::string path = file.starts_with('/') ? file : (far ? there : dir) + "/" + file;
    if (far) path = remote_prefix(host) + path;
    dump_open(path, of);
}

// "Dump the GPU's waves", for a kernel that hangs: the program the Run
// button runs under ROCm's preset is sent SIGQUIT, on which
// rocr-debug-agent writes every wave to its dump, opened once it has. (Its
// pid from the file beside the dump, sent only to a process that has the
// agent loaded: a pid since taken by another is left alone.)
void GpuDumpFeature::dump_waves() {
    const BuildTask* c = build_.run_config();
    bool preset = false;
    const std::string file = c ? gpu_dump_of(c->cmd, &preset) : std::string();
    if (file.empty()) return status_.notify("Run the program with ROCm's debug agent first: the Build tab's environment \"capture\": \"rocm\"");
    // (With ROCM_DEBUG_AGENT_OPTIONS of one's own nothing says which process it is.)
    if (!preset) return status_.notify("A running program's waves are dumped only under the Build tab's environment \"capture\": \"rocm\": this run has a ROCM_DEBUG_AGENT_OPTIONS of its own", 1);
    const std::string root = workspace_.build_root();
    std::string host, there;
    split_remote(root, &host, &there);
    const std::string pid = file.substr(0, file.rfind('.')) + ".pid";
    const std::string sh = "p=$(cat " + sh_word(pid) + " 2>/dev/null); "
                           "if [ -z \"$p\" ] || ! kill -0 \"$p\" 2>/dev/null; then echo blit-not-running; exit 1; fi; "
                           "grep -q librocm-debug-agent /proc/\"$p\"/maps 2>/dev/null || { echo blit-no-agent; exit 1; }; "
                           "kill -QUIT \"$p\" && sleep 1";
    status_.notify("Asking the debug agent for the waves\xE2\x80\xA6");
    tasks_.host_run(host, {"sh", "-c", sh}, there.empty() ? std::string("/") : there, [this, root, file](int status, const std::string& out, const std::string&) {
        if (out.find("blit-not-running") != std::string::npos) return status_.notify("The program is not running: Run it first, in ROCm's environment", 1);
        if (out.find("blit-no-agent") != std::string::npos) return status_.notify("The program running does not have rocr-debug-agent loaded (no librocm-debug-agent.so.2 under ROCm's folders?)", 1);
        if (status != 0) return status_.notify("Could not send the program SIGQUIT" + (out.empty() ? std::string() : ": " + out.substr(0, out.find('\n'))), 1);
        dump_after(root, file, DumpOf::kRunning);
    });
}

// A run that printed hipify-clang's statistics (--print-stats): them in a
// tab, converted against unconverted references by API, kind and name
// (the one tab, filled again by the next such run).
void GpuDumpFeature::hipify_output(u64 term) {
    const Doc* d = docs_.find_doc(term);
    if (!d || !d->term) return;
    TermLines lines;
    if (!panels_.term_lines(*d, &lines) || lines.text.find("[HIPIFY] info: ") == std::string::npos) return;
    const HipifyStats s = read_hipify_stats(lines.text);
    if (s.files.empty()) return;
    std::string text = hipify_stats_text(s);
    if (!stat_) stat_ = std::make_shared<GpuUi>();
    GpuUi& g = *stat_;
    Doc* t = docs_.find_doc(g.hipify_doc);
    if (!t) {
        t = docs_.new_doc();
        t->title = "HIPIFY statistics";
        t->read_only = true;
        g.hipify_doc = t->id;
    }
    docs_.show_doc(t->id);
    std::vector<u32> off;
    std::vector<u8> style;
    for (size_t at = 0; at < text.size();) {
        off.push_back(static_cast<u32>(at));
        style.push_back(at == 0 || (text[at] != ' ' && text[at] != '\n') ? 3 : 0);  // (the summary and each table's heading)
        const size_t nl = text.find('\n', at);
        at = nl == std::string::npos ? text.size() : nl + 1;
    }
    panels_.view_fill(t->id, std::move(text), std::move(off), std::move(style), 0, 0);
}

// "Show the GPU machine's report": the project's machine (this one or a
// host) looked at once, for telling a changed machine from a regression:
// ROCm's version, the GPU agents rocminfo names, amd-smi's version, its
// static report (devices, partitions, driver and firmware), bad pages and
// RAS errors, and the driver's last lines in the kernel's log, in a tab.
void GpuDumpFeature::report() {
    const std::string root = workspace_.build_root();
    std::string host, there;
    split_remote(root, &host, &there);
    const char* opt = SDL_getenv("BLIT_ROCM_OPT");  // (the tests' /opt)
    const std::string script = "echo '== rocm-path'; echo \"$ROCM_PATH\"; echo '== rocm'; " + rocm_installs_script(opt ? opt : "") +
        "; echo '== agents'; if command -v rocminfo >/dev/null 2>&1; then rocminfo 2>/dev/null | sed -n 's/^ *Name: *\\(gfx[0-9a-z-]*\\).*/\\1/p'; fi; "
        "for c in version static bad-pages; do echo \"== $c\"; if command -v amd-smi >/dev/null 2>&1; then amd-smi $c 2>&1 | head -n 400; else echo '(amd-smi is not there)'; fi; done; "
        "echo '== ras'; if command -v amd-smi >/dev/null 2>&1; then amd-smi metric --ecc 2>&1 | head -n 200; fi; "
        "echo '== kernel'; { dmesg 2>/dev/null || journalctl -k -n 400 --no-pager 2>/dev/null; } | grep -i -E 'amdgpu|drm|kfd' | tail -n 20; true";
    status_.notify("Looking at the GPU machine\xE2\x80\xA6");
    tasks_.host_run(host, project_gpu_sh(root, script), "/", [this, host](int, const std::string& out, const std::string&) {
        // Its parts, by their "== name" lines.
        std::vector<std::pair<std::string, std::string>> parts;
        for (size_t at = 0; at < out.size();) {
            size_t nl = out.find('\n', at);
            if (nl == std::string::npos) nl = out.size();
            const std::string line = out.substr(at, nl - at);
            at = nl + 1;
            if (line.starts_with("== ")) parts.emplace_back(line.substr(3), std::string());
            else if (!parts.empty()) parts.back().second += line + "\n";
        }
        auto part = [&](std::string_view name) -> std::string {
            for (const auto& [n, text] : parts)
                if (n == name) return text;
            return {};
        };
        auto first_line = [](std::string s) {
            s = s.substr(0, s.find('\n'));
            while (!s.empty() && (s.back() == ' ' || s.back() == '\r')) s.pop_back();
            return s;
        };
        // The agents, counted by name ("gfx942 \xC3\x97 8").
        std::vector<std::pair<std::string, int>> agents;
        {
            const std::string a = part("agents");
            for (size_t at = 0; at < a.size();) {
                size_t nl = a.find('\n', at);
                if (nl == std::string::npos) nl = a.size();
                const std::string name = a.substr(at, nl - at);
                at = nl + 1;
                if (name.empty()) continue;
                auto it = std::ranges::find_if(agents, [&](const auto& x) { return x.first == name; });
                if (it == agents.end()) agents.emplace_back(name, 1);
                else ++it->second;
            }
        }
        const std::string rocm_path = first_line(part("rocm-path"));
        const std::vector<RocmInstall> installs = read_rocm_installs(part("rocm"));
        const RocmInstall* const used = rocm_in_use(installs, rocm_path);
        std::string text, rocm;
        if (used) rocm = (used->version.empty() ? std::string("of a version it does not say") : used->version) + "  \xC2\xB7 " + used->path;
        else rocm = rocm_path.empty() ? std::string("not found (no $ROCM_PATH, no /opt/rocm, no /opt/rocm-* or /opt/rocm/core-*)") : "not found in $ROCM_PATH, " + rocm_path;
        std::vector<u32> off;
        std::vector<u8> style;
        auto put = [&](const std::string& l, u8 st) {
            off.push_back(static_cast<u32>(text.size()));
            style.push_back(st);
            text += l + "\n";
        };
        put("GPU machine: " + machine_name(host), 3);
        put("ROCm      " + rocm, 0);
        std::string ag;
        for (const auto& [n, k] : agents) ag += (ag.empty() ? "" : ", ") + n + (k > 1 ? " \xC3\x97 " + std::to_string(k) : std::string());
        put("Agents    " + (ag.empty() ? std::string("none (rocminfo is not there, or names no GPU)") : ag), 0);
        put("amd-smi   " + first_line(part("version")), 0);
        static constexpr std::pair<const char*, const char*> kParts[] = {
            {"static", "Devices (amd-smi static)"}, {"bad-pages", "Bad pages (amd-smi bad-pages)"}, {"ras", "Errors corrected and not (amd-smi metric --ecc)"}, {"kernel", "The driver in the kernel's log (last 20 lines)"}};
        for (const auto& [key, title] : kParts) {
            std::string body = part(key);
            while (!body.empty() && body.back() == '\n') body.pop_back();
            put("", 0);
            put(title, 3);
            if (body.empty()) {
                put("  (nothing)", 4);
                continue;
            }
            for (size_t at = 0; at <= body.size();) {
                size_t nl = body.find('\n', at);
                if (nl == std::string::npos) nl = body.size();
                put("  " + body.substr(at, nl - at), 0);
                at = nl + 1;
            }
        }
        Doc* d = docs_.new_doc();
        d->title = "GPU report: " + machine_name(host);
        d->read_only = true;
        docs_.show_doc(d->id);
        panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), 0, 0);
    });
}

bool GpuDumpFeature::dump_key(const SDL_KeyboardEvent& k) {
    if (!stat_ || !docs_.front_doc()) return false;
    if ((k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    Doc& d = *docs_.front_doc();
    for (const GpuUi::Dump& dump : stat_->dumps) {
        if (dump.doc != d.id) continue;
        const u64 line = d.ed.buf.line_of(d.ed.cursor());
        if (line < dump.place.size() && !dump.place[line].first.empty()) {
            docs_.go_to(dump.place[line].first, dump.place[line].second, 1);
        } else if (line < dump.to_line.size() && dump.to_line[line] != ~0ull && dump.to_line[line] < d.ed.buf.line_count()) {
            d.ed.move_to(d.ed.buf.line_start(dump.to_line[line]), false);
            docs_.cursor_shown();
            status_.redraw();
        }
        return true;
    }
    return false;
}

}  // namespace blit

// The GPU's smaller tools (gpukit.hpp works them out):
//
// - The project's ROCm, GPU architectures and GPUs, chosen and kept per
//   project (blit's cache, cmake_choice), laid over the project's
//   environment (projenv.hpp's overlay) so that its builds, runs, debugger,
//   profiler, tests, terminals and language servers all have them:
//   "Choose the project's ROCm…" (the installs under /opt), "Choose the GPU
//   architectures to build for…" (rocminfo's, and every one blit knows;
//   CMake's configures given them too, builds.cpp), "Choose the GPUs the
//   runs see…" (AMD's and NVIDIA's; and Enter on a GPU in the Machine tab).
// - clangd reading HIP files as the host's compile sees them or as a GPU's
//   does ("Switch clangd between the host's and the GPU's view of HIP
//   files"): the database it is given (appcmake.cpp) made so.
// - The occupancy calculator, from an ISA tab's kernel or typed, and the
//   architectures' spec sheet with rocminfo's view of the machine's GPUs.
// - The ISA compared with its build before, and two of its kernels
//   compared, each with its registers numbered afresh.
// - hipify's port of a file shown as a diff before it is applied, and the
//   CUDA-isms it leaves (a warp of 32) as problems.
// - A parameter sweep: a command run over a grid of variables, each run's
//   time and a number read from its output in a table.
#include <SDL3/SDL.h>

#include <algorithm>
#include <filesystem>
#include <chrono>
#include <ctime>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>

#include "appasm.hpp"
#include "appgpu.hpp"
#include "appcmake.hpp"
#include "builds.hpp"
#include "appmachine.hpp"
#include "doc.hpp"
#include "strutil.hpp"
#include "tabletabs.hpp"
#include "fpgapareto.hpp"
#include "asmtab.hpp"
#include "build.hpp"
#include "buildscan.hpp"
#include "cmakeproj.hpp"
#include "datafile.hpp"
#include "finishedruns.hpp"
#include "fsio.hpp"
#include "gpukit.hpp"
#include "gpusample.hpp"
#include "bankpattern.hpp"
#include "isa.hpp"
#include "json.hpp"
#include "config.hpp"
#include "match.hpp"
#include "missing.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "sweepagain.hpp"
#include "utf8.hpp"
#include "wake.hpp"

namespace blit {

// (apphistory.cpp)
void diff_text(std::string_view was, std::string_view now, std::string* text, std::vector<u32>* off, std::vector<u8>* style, i64* first);

struct GpuKitUi {
    u64 occ_doc = 0, specs_doc = 0, sweep_doc = 0, port_doc = 0;
    // The spec sheet's machine: rocminfo's answer there ("" not asked yet).
    std::string specs_host, specs_agents;
    bool specs_asked = false;
    // hipify's preview: the file it ported and what it made of it.
    u64 port_source = 0;
    std::string port_path, port_from, port_text;  // (port_from: the file's text that was ported)
    std::string occ_line;  // (the calculator's last line)
    u64 access_doc = 0;    // a memory access worked out: its tab, the last line typed and its GPU
    std::string access_line, access_gpu;
    std::map<std::string, std::string> machine_archs;  // (machine_arch's: by host and the GPUs chosen; "": it has none)
    std::string sweep_line, sweep_pattern;  // (the last sweep's, offered again)
    // A sweep running (or the last one).
    struct SweepRun {
        blit::Sweep sw;
        std::string pattern, dir, title;
        std::vector<std::vector<std::string>> points;
        std::vector<SweepRow> rows;
        std::stop_source stop;
        bool done = false;
        std::string csv;  // (where it was written)
        std::vector<ParetoPoint> fpga;  // (each row's FPGA results, where its run said any: fpgapareto.hpp)
        bool kernels = false;            // (a kernel tuning sweep: each run's kernels traced)
        const GpuArch* arch = nullptr;   // (for their occupancy)
        std::string maker;               // (whose tool is to trace them, where the project says)
    };
    std::shared_ptr<SweepRun> sweep;
    RunHandle sweep_kept;  // (the one running, for Recent runs)
    // ISA tabs' text as it was made before, by tab: for "Compare the ISA with its build before".
    std::map<u64, std::pair<std::string, std::string>> made;  // (now, before)
};

namespace {

GpuKitUi& kit(std::shared_ptr<GpuKitUi>& p) {
    if (!p) p = std::make_shared<GpuKitUi>();
    return *p;
}

// The variables of blit's own choices for a project (projenv.hpp's overlay).
std::vector<std::string> overlay(const std::string& root) {
    return gpu_project_vars(cmake_choice(root, "rocm"), cmake_choice(root, "gpu archs"), cmake_choice(root, "gpus"));
}

[[maybe_unused]] const bool g_overlaid = (project_env_overlay(overlay), true);

std::string file_name(std::string_view path) { return std::string(path_base(path)); }

// A line of an ISA tab past its columns of samples (to "│ ").
std::string_view past_columns(std::string_view l) {
    const size_t bar = l.find("\xE2\x94\x82 ");
    return bar == std::string_view::npos ? l : l.substr(bar + 4);
}

// A doc's first sentence, for the note beside the line.
std::string first_sentence(const std::string& doc) {
    size_t at = doc.find(". ");
    std::string s = at == std::string::npos ? doc : doc.substr(0, at + 1);
    if (width_of(s) > 110) {
        size_t cut = 0;
        for (u32 k = 0; k < 108 && cut < s.size(); ++k) cut += decode_utf8(reinterpret_cast<const u8*>(s.data()) + cut, s.size() - cut).len;
        s = s.substr(0, cut) + "\xE2\x80\xA6";
    }
    return s;
}

std::string arch_list_text(const std::string& archs) {
    std::string s = archs;
    std::replace(s.begin(), s.end(), ';', ' ');
    return s;
}

}  // namespace

// The folder blit's GPU choices are kept for: the project's (its environment's).
std::string AsmFeature::gpu_choice_root() const {
    const std::string root = workspace_.build_root();
    return root.empty() ? std::string() : project_env_root(root);
}

// The architecture clangd and the ISA tab compile a GPU's code for, where
// nothing names one: the first of those chosen for the project.
std::string AsmFeature::gpu_project_archs() const {
    const std::string root = gpu_choice_root();
    return root.empty() ? std::string() : cmake_choice(root, "gpu archs");
}
std::string AsmFeature::gpu_project_arch() const {
    const std::string archs = gpu_project_archs();
    return archs.substr(0, archs.find(';'));
}

// (A shell line on the project's machine, with the project's environment
// and ROCm's programs found: rocminfo, hipify.)
std::vector<std::string> AsmFeature::gpu_sh(const std::string& script, std::vector<std::string> args) { return project_gpu_sh(workspace_.build_root(), script, std::move(args)); }

std::vector<std::string> project_gpu_sh(const std::string& root, const std::string& script, std::vector<std::string> args) {
    std::string exports = root.empty() ? std::string() : project_env_exports(project_env(root, 0).vars);
    std::vector<std::string> argv = {"sh", "-c", exports + script, "sh"};
    for (std::string& a : args) argv.push_back(std::move(a));
    return with_rocm_path(std::move(argv));
}

// ---------------------------------------------------------------- ROCm, architectures, GPUs

// "Choose the project's ROCm…": the installs on the project's machine
// (ROCM_PATH's, /opt/rocm, each /opt/rocm-*, ROCm 10's /opt/rocm/core-*),
// each with its version; the one chosen pinned for the project.
void AsmFeature::gpu_rocm_choose() {
    const std::string root = gpu_choice_root();
    if (root.empty()) return status_.notify("No folder open", 1);
    std::string host, there;
    split_remote(root, &host, &there);
    const char* opt = SDL_getenv("BLIT_ROCM_OPT");  // (the tests' /opt)
    tasks_.host_run(host, {"sh", "-c", rocm_installs_script(opt ? opt : "")}, "/", [this, root, host](int, const std::string& out, const std::string&) {
        const std::vector<RocmInstall> list = read_rocm_installs(out);
        const std::string now = cmake_choice(root, "rocm");
        if (list.empty() && now.empty()) return status_.notify("No ROCm installed on " + machine_name(host) + " (none in /opt/rocm or /opt/rocm-*)", 1);
        std::vector<std::string> items = {std::string("None pinned: whatever the PATH and ROCM_PATH find") + (now.empty() ? "  (chosen)" : "")};
        for (const RocmInstall& r : list)
            items.push_back("ROCm " + (r.version.empty() ? std::string("?") : r.version) + "  \xC2\xB7 " + r.path + (!r.real.empty() && r.real != r.path ? " \xE2\x86\x92 " + r.real : std::string()) +
                            (r.path == now ? "  (chosen)" : ""));
        status_.choose("The project's ROCm", items, [this, root, list](int i) {
            if (i < 0 || static_cast<size_t>(i) > list.size()) return;
            const std::string path = i == 0 ? std::string() : list[static_cast<size_t>(i) - 1].path;
            gpu_choice_set(root, "rocm", path);
            status_.notify(path.empty() ? std::string("ROCm: none pinned (the PATH's)")
                                : "ROCm: " + path + " for the project's builds, runs, debugger and clangd (ROCM_PATH, HIP_PATH, HIPCXX, CMAKE_PREFIX_PATH, PATH)");
        });
    });
}

// A choice kept for the project, and what has it (clangd, its tasks) told.
void AsmFeature::gpu_choice_set(const std::string& root, const std::string& what, const std::string& value) {
    cmake_choice_set(root, what, value);
    if (what != "gpus" && workspace_.config().lsp) code_.restart_servers();  // (clangd's environment and database: read as it starts)
    status_.redraw();
}

// The project machine's own GPU (main_arch: as the runs see it), asked of
// ROCm once: null while it is being asked, `again` run once it has said.
const std::string* AsmFeature::machine_arch(std::function<void()> again) {
    GpuKitUi& u = kit(gpukit_);
    std::string host, there;
    split_remote(workspace_.build_root(), &host, &there);
    const std::string of = host + "\n" + gpu_devices_chosen();
    if (const auto it = u.machine_archs.find(of); it != u.machine_archs.end()) return &it->second;
    input_.find_wait("Asking rocminfo\xE2\x80\xA6");
    tasks_.host_run(host, gpu_sh(kArchsScript), "/", [this, of, again = std::move(again)](int, const std::string& out, const std::string&) {
        kit(gpukit_).machine_archs[of] = main_arch(read_machine_archs(out));
        again();
    });
    return nullptr;
}

// "Choose the GPU architectures to build for…": those of the project
// machine's GPUs (rocminfo's, else amdgpu-arch's), then every one blit
// knows; or several typed. Given each CMake configure as
// -DCMAKE_HIP_ARCHITECTURES and -DGPU_TARGETS, and other builds HIPARCHS,
// HIPCC_COMPILE_FLAGS_APPEND and PYTORCH_ROCM_ARCH.
void AsmFeature::gpu_archs_choose() {
    const std::string root = gpu_choice_root();
    if (root.empty()) return status_.notify("No folder open", 1);
    std::string host, there;
    split_remote(root, &host, &there);
    input_.find_wait("Asking rocminfo\xE2\x80\xA6");
    tasks_.host_run(host, gpu_sh(kArchsScript), "/", [this, root](int, const std::string& out, const std::string&) {
        const std::vector<std::string> here = read_machine_archs(out);
        const std::string now = cmake_choice(root, "gpu archs");
        auto chosen = [&](const std::string& a) { return a == now ? std::string("  (chosen)") : std::string(); };
        std::vector<std::string> items, values;
        items.push_back("The project's own (none given)" + std::string(now.empty() ? "  (chosen)" : "")), values.push_back("");
        if (!here.empty()) {
            std::string all;
            for (const std::string& a : here) all += (all.empty() ? "" : ";") + a;
            items.push_back("This machine's GPUs: " + arch_list_text(all) + chosen(all)), values.push_back(all);
        }
        for (const GpuArch& a : gpu_archs()) items.push_back(std::string(a.name) + "  \xC2\xB7 " + a.family + "  \xC2\xB7 " + gpu_products(a) + chosen(a.name)), values.push_back(a.name);
        items.push_back("Several, typed\xE2\x80\xA6"), values.push_back("\x01");
        status_.choose("Build for", items, [this, root, values, now](int i) {
            if (i < 0 || static_cast<size_t>(i) >= values.size()) return;
            auto take = [this, root](std::string archs) {
                std::replace(archs.begin(), archs.end(), ',', ';');
                std::replace(archs.begin(), archs.end(), ' ', ';');
                std::string clean;
                for (size_t at = 0; at <= archs.size();) {
                    size_t s = archs.find(';', at);
                    if (s == std::string::npos) s = archs.size();
                    const std::string a = archs.substr(at, s - at);
                    if (!a.empty()) clean += (clean.empty() ? "" : ";") + a;
                    at = s + 1;
                }
                gpu_choice_set(root, "gpu archs", clean);
                status_.notify(clean.empty() ? std::string("GPU architectures: the project's own")
                                     : "GPU architectures: " + arch_list_text(clean) + " (the next configure has -DCMAKE_HIP_ARCHITECTURES and -DGPU_TARGETS; other builds HIPARCHS and HIPCC_COMPILE_FLAGS_APPEND)");
            };
            if (values[static_cast<size_t>(i)] == "\x01")
                return status_.ask("GPU architectures (gfx90a;gfx942)", now, [take](const std::string& typed) { take(typed); });
            take(values[static_cast<size_t>(i)]);
        });
    });
}

// "Switch clangd between the host's and the GPU's view of HIP files": a HIP
// file's code under `#ifdef __HIP_DEVICE_COMPILE__` (and a kernel's
// builtins) is what clang reads for the GPU; clangd reads the host's.
// The database clangd is given (appcmake.cpp) has HIP's commands made so.
void AsmFeature::gpu_hip_pass_toggle() {
    const std::string root = gpu_choice_root();
    if (root.empty()) return status_.notify("No folder open", 1);
    const std::string now = cmake_choice(root, "hip pass");
    const std::string next = now == "device" ? std::string() : std::string("device");
    gpu_choice_set(root, "hip pass", next);
    const std::string arch = gpu_project_arch().empty() ? workspace_.config().gpu_arch : gpu_project_arch();
    status_.notify(next.empty() ? std::string("clangd reads HIP files as the host's compile does")
                        : "clangd reads HIP files as the GPU's compile does (--cuda-device-only --offload-arch=" + (arch.empty() ? std::string("the command's first") : arch) + ")");
}

// The pass clangd's database has HIP's commands made for ("" as they are), and its GPU.
std::string AsmFeature::gpu_hip_pass(std::string* arch) {
    const std::string root = gpu_choice_root();
    if (root.empty()) return {};
    if (arch) *arch = gpu_project_arch().empty() ? workspace_.config().gpu_arch : gpu_project_arch();
    return cmake_choice(root, "hip pass");
}

// "Choose the GPUs the runs see…": the project machine's GPUs (rocminfo's,
// and nvidia-smi's), all of them, or several typed; the runs'
// ROCR_VISIBLE_DEVICES (and HIP's and CUDA's numbers after it), or their
// CUDA_VISIBLE_DEVICES, from then on.
void AsmFeature::gpu_devices_choose() {
    const std::string root = gpu_choice_root();
    if (root.empty()) return status_.notify("No folder open", 1);
    std::string host, there;
    split_remote(root, &host, &there);
    input_.find_wait("Asking for the GPUs\xE2\x80\xA6");
    tasks_.host_run(host, gpu_sh("rocminfo 2>/dev/null\n" + gpu_look_script(true, "/nowhere")), "/", [this, root](int, const std::string& out, const std::string&) {
        const std::vector<RocmAgent> agents = read_rocminfo(out);
        std::vector<GpuStat> others = read_gpu_look(out).gpus;  // (AMD's are rocminfo's: its numbers are the ones chosen by)
        std::erase_if(others, [](const GpuStat& g) { return g.maker == "amd"; });
        const std::string now = cmake_choice(root, "gpus");
        std::vector<std::string> items = {std::string("All of them") + (now.empty() ? "  (chosen)" : "")}, values = {""};
        for (size_t i = 0; i < agents.size(); ++i) {
            const RocmAgent& a = agents[i];
            items.push_back("GPU " + std::to_string(i) + "  \xC2\xB7 " + a.name + (a.marketing.empty() ? std::string() : "  \xC2\xB7 " + a.marketing) + (now == std::to_string(i) ? "  (chosen)" : ""));
            values.push_back(std::to_string(i));
        }
        for (const GpuStat& g : others) {
            const std::string value = gpu_choice_text(g.maker, std::to_string(g.gpu));
            items.push_back("GPU " + std::to_string(g.gpu) + (g.name.empty() ? std::string() : "  \xC2\xB7 " + g.name) + (now == value ? "  (chosen)" : ""));
            values.push_back(value);
        }
        // (Numbers alone are the one maker's GPUs that are there; with both, NVIDIA's are typed with its name.)
        const std::string only = agents.empty() && !others.empty() ? others.front().maker : std::string();
        const std::string like = !agents.empty() && !others.empty() ? "0,2 or " + gpu_choice_text(others.front().maker, "0,2") : std::string("0,2");
        items.push_back("Several, typed (" + like + ")\xE2\x80\xA6"), values.push_back("\x01");
        status_.choose("The GPUs the runs see", items, [this, root, values, now, only, like](int i) {
            if (i < 0 || static_cast<size_t>(i) >= values.size()) return;
            if (values[static_cast<size_t>(i)] == "\x01")
                return status_.ask("GPUs (their numbers: " + like + ")", now, [this, root, only](const std::string& typed) {
                    gpu_devices_set(root, only.empty() || typed.find(':') != std::string::npos ? typed : gpu_choice_text(only, typed));
                });
            gpu_devices_set(root, values[static_cast<size_t>(i)]);
        });
    });
}

void AsmFeature::gpu_devices_set(const std::string& root, std::string ids) {
    GpuChoice c;
    std::string why;
    if (!read_gpu_choice(ids, &c, &why)) return status_.notify(why, 1);
    ids = gpu_choice_text(c.maker, c.ids);
    gpu_choice_set(root, "gpus", ids);
    const bool cuda = c.maker == "nvidia";
    status_.notify(ids.empty() ? std::string("The runs see every GPU")
                               : std::string("The runs see ") + (cuda ? "NVIDIA GPU " : "GPU ") + c.ids + " alone (" + (cuda ? "CUDA" : "ROCR") + "_VISIBLE_DEVICES=" + c.ids + "): Run, Debug, Profile, the tests and terminals");
    perf_.machine_tabs_fill();
}

// The GPUs the project's runs see, in words for the Machine tab ("" all).
std::string AsmFeature::gpu_devices_chosen() const {
    const std::string root = gpu_choice_root();
    return root.empty() ? std::string() : cmake_choice(root, "gpus");
}

// ---------------------------------------------------------------- occupancy, specs

// "Work out a GPU memory access…": the array access at the cursor, for the
// project's GPU, with what the code does not say left to fill in; else the
// last one asked for (bankpattern.hpp).
void AsmFeature::gpu_access() {
    GpuKitUi& u = kit(gpukit_);
    const Doc* front = docs_.front_doc();
    const bool hip = front && front->ed.path.ends_with(".hip"), cuda = front && front->ed.path.ends_with(".cu");
    auto amd = [](std::string_view name) {
        const GpuBanks* g = gpu_banks_of(name);
        return g && std::string_view(g->title).starts_with("AMD ");
    };
    // (The last one asked for, unless the file is for another maker's.)
    std::string gpu = (hip && !amd(u.access_gpu)) || (cuda && amd(u.access_gpu)) ? std::string() : u.access_gpu;
    const std::string arch = gpu_project_arch().empty() ? workspace_.config().gpu_arch : gpu_project_arch();
    if (gpu.empty() && gpu_banks_of(arch)) gpu = arch;
    if (gpu.empty() && !cuda) {
        const std::string* here = machine_arch([this] { gpu_access(); });
        if (!here) return;
        if (gpu_banks_of(*here)) gpu = *here;
    }
    if (gpu.empty() && hip) {
        // (HIP code is for an AMD GPU, and they serve accesses in different ways: which, nothing says.)
        std::vector<std::string> named, names;
        for (const GpuBanks& g : gpu_banks())
            if (std::string_view(g.title).starts_with("AMD ")) names.emplace_back(g.name), named.push_back(names.back() + "  \xC2\xB7 " + std::string(g.title));
        return status_.choose("The access on which GPU?", std::move(named), [this, names](int i) { kit(gpukit_).access_gpu = names[static_cast<size_t>(i)], gpu_access(); });
    }
    if (gpu.empty()) gpu = "nvidia";
    std::string line;
    if (const Doc* d = docs_.front_doc(); d && !d->ed.path.empty()) line = access_at(docs_.front_text(), d->ed.cursor(), gpu);
    if (line.empty()) line = u.access_line.empty() ? gpu + " shared float[x * 32] block=256 read" : u.access_line;
    status_.ask("Memory access of (GPU, shared or global, type[index in x y z] block= read|write|atomic NAME=)", line, [this](const std::string& typed) { gpu_access_show(typed); });
}
void AsmFeature::gpu_access_show(const std::string& line) {
    GpuKitUi& u = kit(gpukit_);
    AccessAsk q;
    std::string why;
    if (!read_access_ask(line, &q, &why)) {
        // (What is missing can be filled in: asked again.)
        if (!line.empty()) status_.ask(why, line, [this](const std::string& typed) { gpu_access_show(typed); });
        return;
    }
    u.access_line = access_ask_text(q), u.access_gpu = q.gpu;
    std::string text = access_text(q);
    text += "\n" + u.access_line + "\n(\"Work out a GPU memory access\xE2\x80\xA6\" again to change it)";
    std::vector<u32> off = {0};
    std::vector<u8> style = {3};
    if (const size_t nl = text.find('\n'); nl != std::string::npos) off.push_back(static_cast<u32>(nl + 1)), style.push_back(0);
    Doc* d = panels_.view_open(&u.access_doc, "Memory access");
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), 0, 0);
}

// "Work out a kernel's occupancy…": the kernel at the cursor of an ISA tab
// (its registers and LDS, its architecture) or of a HIP file with its
// labels, else the last asked, as a line to change; its answer in a tab.
void AsmFeature::isa_occupancy() {
    OccupancyAsk q;
    q.arch = gpu_project_arch().empty() ? workspace_.config().gpu_arch : gpu_project_arch();
    const KernelResources* r = nullptr;
    Doc* d = docs_.front_doc();
    if (d && d->asmv && d->asmv->vendor) q.arch = d->asmv->arch;
    if ((q.arch.empty() || q.arch == "native") && !(d && d->asmv && d->asmv->vendor && !d->asmv->vendor->occupancy)) {
        const std::string* here = machine_arch([this] { isa_occupancy(); });
        if (!here) return;
        if (gpu_arch(*here)) q.arch = *here;
    }
    if (d && d->asmv && d->asmv->vendor) {
        AsmTab& t = *d->asmv;
        if (!t.vendor->occupancy) return status_.notify("The waves a GPU can hold are worked out from limits blit knows for AMD's GPUs only: this is " + t.vendor->name + "'s code", 1);
        // (The kernel whose heading is the nearest above the cursor.)
        for (u64 row = d->ed.buf.line_of(d->ed.cursor()) + 1; row-- > 0 && !r;) {
            const std::string l = d->ed.buf.text(d->ed.buf.line_start(row), d->ed.line_end(row) - d->ed.buf.line_start(row));
            const std::string_view name = gpu_function(past_columns(l));
            for (const KernelResources& k : t.res)
                if (!name.empty() && k.name == name) r = &k;
        }
        if (!r && !t.res.empty()) r = &t.res.front();
    } else if (d && !d->ed.path.empty() && isa_) {
        const std::vector<KernelResources>* list = isa_resources_of(full_path(d->ed.path));
        const u64 row = d->ed.buf.line_of(d->ed.cursor()) + 1;
        if (list)
            for (const KernelResources& k : *list)
                if (k.line && k.line <= row && k.count("vgpr") >= 0 && (!r || k.line > r->line)) r = &k;
    }
    GpuKitUi& u = kit(gpukit_);
    std::string line;
    if (r) {
        auto count = [&](std::string_view what) { return static_cast<int>(std::max<i64>(0, r->count(what))); };
        q.vgprs = count("vgpr"), q.agprs = count("agpr"), q.sgprs = count("sgpr"), q.lds = count("lds");
        if (count("wave") > 0) q.wave = count("wave");
        if (q.arch == "native") q.arch.clear();  // (which GPU that is, nothing said: chosen below)
        line = occupancy_ask_text(q);
    } else {
        line = u.occ_line.empty() ? (q.arch.empty() ? "gfx942 " : q.arch == "native" ? std::string() : q.arch + " ") + "vgpr=64 sgpr=32 lds=0 group=256" : u.occ_line;
    }
    auto ask = [this](const std::string& start) {
        status_.ask("Occupancy of (arch vgpr= agpr= sgpr= lds= group= wave=)", start, [this](const std::string& typed) { isa_occupancy_show(typed); });
    };
    if (!line.starts_with("vgpr=")) return ask(line);
    std::vector<std::string> archs;
    for (const GpuArch& a : gpu_archs()) archs.push_back(std::string(a.name) + "  \xC2\xB7 " + a.family + "  \xC2\xB7 " + gpu_products(a));
    status_.choose("Occupancy on which GPU?", std::move(archs), [ask, line](int i) { ask(std::string(gpu_archs()[static_cast<size_t>(i)].name) + " " + line); });
}

void AsmFeature::isa_occupancy_show(const std::string& line) {
    GpuKitUi& u = kit(gpukit_);
    OccupancyAsk q;
    std::string why;
    if (!read_occupancy_ask(line, &q, &why)) {
        // (What is missing can be filled in: asked again.)
        if (!line.empty()) status_.ask(why, line, [this](const std::string& typed) { isa_occupancy_show(typed); });
        return;
    }
    u.occ_line = occupancy_ask_text(q);
    const GpuArch& a = *gpu_arch(q.arch);
    std::string text = occupancy_text(a, q.vgprs, q.agprs, q.sgprs, q.lds, q.group, q.wave);
    text += "\n  (" + u.occ_line + ": \"Work out a kernel's occupancy\xE2\x80\xA6\" again to change it)";
    std::vector<u32> off = {0};
    std::vector<u8> style = {3};
    if (const size_t nl = text.find('\n'); nl != std::string::npos) off.push_back(static_cast<u32>(nl + 1)), style.push_back(0);
    Doc* d = panels_.view_open(&u.occ_doc, "Occupancy");
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), 0, 0);
}

// "Show the GPU architectures' figures": each architecture blit knows, its
// units, limits and products; and rocminfo's view of the project machine's
// GPUs under them.
void AsmFeature::gpu_specs() {
    GpuKitUi& u = kit(gpukit_);
    const std::string root = workspace_.build_root();
    std::string host, there;
    split_remote(root, &host, &there);
    if (!u.specs_asked || u.specs_host != host) {
        u.specs_asked = true;
        u.specs_host = host;
        u.specs_agents.clear();
        tasks_.host_run(host, gpu_sh("rocminfo 2>&1 || echo 'blit: rocminfo failed'"), "/", [this, host](int code, const std::string& out, const std::string&) {
            GpuKitUi& v = kit(gpukit_);
            if (v.specs_host != host) return;  // (another machine's have been asked for since)
            v.specs_agents = out.empty() && code != 0 ? std::string("\x01") : out;
            if (v.specs_doc && panels_.tab_open(v.specs_doc)) gpu_specs_fill();
        });
    }
    panels_.view_open(&u.specs_doc, "GPU architectures");
    gpu_specs_fill();
}

void AsmFeature::gpu_specs_fill() {
    GpuKitUi& u = kit(gpukit_);
    Doc* d = docs_.find_doc(u.specs_doc);
    if (!d) return;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto put = [&](const std::string& l, u8 st) {
        off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += l + "\n";
    };
    char b[512];
    put("GPU architectures  \xC2\xB7 the limits that decide occupancy, and the products of each", 3);
    // (The machine's own first: the table under it is long.)
    const std::vector<RocmAgent> agents = u.specs_agents.size() > 1 ? read_rocminfo(u.specs_agents) : std::vector<RocmAgent>{};
    put("", 0);
    const std::string where = machine_name(u.specs_host);
    if (u.specs_agents.empty()) {
        put("This machine (" + where + "): asking rocminfo\xE2\x80\xA6", 4);
    } else if (agents.empty()) {
        put("This machine (" + where + "): no GPU agents" + (u.specs_agents.find("not found") != std::string::npos || u.specs_agents == "\x01" ? " (rocminfo is not there)" : " (rocminfo named none)"), 4);
    } else {
        put("This machine (" + where + "), as rocminfo says it", 3);
        for (size_t i = 0; i < agents.size(); ++i) {
            const RocmAgent& g = agents[i];
            std::snprintf(b, sizeof b, "  GPU %zu  %s  %s", i, g.name.c_str(), g.marketing.c_str());
            put(b, 0);
            std::snprintf(b, sizeof b, "         %d CUs, %d SIMDs a CU, %d MHz, wave%d, %d waves a CU, LDS %d KB, work-groups to %d", g.cus, g.simds, g.mhz, g.wave, g.max_waves_cu, g.lds_kb, g.group_max);
            put(b, 4);
            if (!gpu_arch(g.name)) put("         (an architecture blit does not know the limits of)", 4);
        }
    }
    put("", 0);
    std::snprintf(b, sizeof b, "  %-15s %-17s %-6s %-5s %-6s %-6s %-16s %-6s %-11s %s", "arch", "family", "wave", "unit", "SIMDs", "waves", "VGPRs/lane", "SGPRs", "LDS", "products");
    put(b, 4);
    for (const GpuArch& a : gpu_archs()) {
        const std::string vg = std::to_string(a.vgprs) + (a.agprs ? "+" + std::to_string(a.agprs) + "a" : "") + " (\xE2\x89\xA4 " + std::to_string(a.max_vgprs) + ")";
        const std::string wave = std::to_string(a.wave) + (a.wave == 32 && a.wave64 ? ", 64" : "");
        const std::string lds = std::to_string(a.lds_kb) + " KB/" + std::to_string(a.lds_wg_kb);
        const bool here = std::ranges::any_of(agents, [&](const RocmAgent& g) { return gpu_arch(g.name) == &a; });
        std::snprintf(b, sizeof b, "%s %-15s %-17s %-6s %-5s %-6d %-6d %-18s %-6s %-11s %s", here ? "\xE2\x96\xB8" : " ", a.name, a.family, wave.c_str(), a.unit, a.simds, a.max_waves, vg.c_str(),
                      a.sgprs ? std::to_string(a.sgprs).c_str() : "-", lds.c_str(), gpu_products(a).c_str());
        put(b, here ? 3 : 0);
    }
    put("", 0);
    put("  waves: a SIMD's at most \xC2\xB7 VGPRs/lane: a SIMD's register file, a lane's share, and a wave's most (CDNA 2 to 4: VGPRs and AGPRs together; gfx908: +256 AGPRs apart)", 4);
    put("  SGPRs: a SIMD's (on RDNA and CDNA 5 each wave has its own) \xC2\xB7 LDS: the unit's, and a work-group's most \xC2\xB7 wave: what HIP compiles for, and what else it can be", 4);
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), -1, 0);
}

// ---------------------------------------------------------------- the ISA compared

// (Each time an ISA tab's code is made: what it was before, kept.)
void AsmFeature::isa_made(u64 doc, const std::string& text) {
    GpuKitUi& u = kit(gpukit_);
    auto& [now, before] = u.made[doc];
    if (text == now) return;
    before = std::move(now);
    now = text;
}

// A comparison of two ISAs in a tab beside `from`'s, each normalized
// (gpukit.hpp: registers and labels numbered afresh, comments left out).
void AsmFeature::isa_diff_show(u64 from, const std::string& title, const std::string& was, const std::string& now, const GpuRegisters* now_written) {
    std::string diff;
    std::vector<u32> doff;
    std::vector<u8> dstyle;
    i64 first = 0;
    const Doc* const of = docs_.find_doc(from);
    if (!of || !of->asmv || !of->asmv->vendor) return;
    const GpuRegisters& written = of->asmv->vendor->registers;
    diff_text(isa_normalized(was, written), isa_normalized(now, now_written ? *now_written : written), &diff, &doff, &dstyle, &first);
    Pane* where = layout_.tab_split(from);
    if (!where) return;
    Pane* const keep = input_.keys_split();
    layout_.split_lend(where);
    Doc* tab = nullptr;
    layout_.each_tab_split([&](Pane* p, Doc& x, bool) {
        if (!tab && p == where && x.read_only && x.title == title) tab = &x;
    });
    if (!tab) {
        tab = layout_.new_doc_after(from);
        tab->title = title;
        tab->read_only = true;
    }
    if (diff.empty()) diff = "(the same instructions, registers aside)", doff = {0}, dstyle = {0};
    panels_.view_fill(tab->id, std::move(diff), std::move(doff), std::move(dstyle), std::max<i64>(0, first), 0);
    docs_.show_doc(tab->id);
    layout_.split_lend(keep);
    frame_.theme_pick();
}

namespace {
constexpr const char* kNoIsa = "Not an ISA tab: \"Show the assembly beside the file\" on a GPU's file (HIP, CUDA, Metal, a shader) opens one";
}

// "Show another form of the GPU code": an ISA tab's (the one in front, or
// the front file's), its vendor's next kind of code.
void AsmFeature::isa_forget(u64 doc) { kit(gpukit_).made.erase(doc); }

void AsmFeature::isa_next_form() {
    Doc* const d = asm_tab_of(docs_.front_doc());
    if (!d || !d->asmv || !d->asmv->vendor) return status_.notify(kNoIsa, 1);
    AsmTab& t = *d->asmv;
    if (t.kernel) return triton_stage_step(1);
    const std::vector<std::string>& forms = t.vendor->forms;
    if (forms.size() < 2 || !t.listing.empty()) return status_.notify(t.vendor->name + "'s code has " + (t.listing.empty() ? "one form: " : "been kept in one form: ") + forms[t.form]);
    t.form = (t.form + 1) % forms.size();
    kit(gpukit_).made.erase(d->id);  // (not one to compare with what it was)
    t.placed = false;
    asm_ask(*d);
}

// "Compare the ISA with its build before": the ISA tab in front's code
// against what it was before it was last made (the file saved since).
void AsmFeature::isa_compare_before() {
    Doc* d = docs_.front_doc();
    if (!d || !d->asmv || !d->asmv->vendor) return status_.notify(kNoIsa, 1);
    GpuKitUi& u = kit(gpukit_);
    const auto it = u.made.find(d->id);
    if (it == u.made.end() || it->second.second.empty()) return status_.notify("Made once so far: save the file (or choose another architecture) and it is made again", 1);
    const AsmTab& t = *d->asmv;
    isa_diff_show(d->id, "ISA: " + file_name(t.program.empty() ? t.path : t.program) + " before and now", it->second.second, it->second.first);
}

// "Compare two kernels of the ISA…": one of the tab's functions, then another
// of it or one of any other ISA tab open (another file's, another build's).
void AsmFeature::isa_compare_kernels() {
    Doc* d = docs_.front_doc();
    if (!d || !d->asmv || !d->asmv->vendor) return status_.notify(kNoIsa, 1);
    const std::vector<std::string> fns = isa_functions(d->asmv->made.text);
    struct Kernel {
        u64 tab = 0;
        std::string name;
    };
    const auto file = [](const Doc& x) { return x.title.starts_with("ISA: ") ? x.title.substr(5) : x.title; };
    std::vector<Kernel> against;
    std::vector<std::string> rows;
    for (const std::string& f : fns) against.push_back({d->id, f}), rows.push_back(f);
    layout_.each_tab([&](Doc& x, bool) {
        if (x.id == d->id || !x.asmv || !x.asmv->vendor || std::ranges::any_of(against, [&](const Kernel& k) { return k.tab == x.id; })) return;
        for (const std::string& f : isa_functions(x.asmv->made.text)) against.push_back({x.id, f}), rows.push_back(f + "   " + file(x));
    });
    if (fns.empty()) return status_.notify("The ISA has no kernels: nothing to compare", 1);
    if (against.size() < 2) return status_.notify("The ISA has one kernel, and no other ISA tab is open: nothing to compare it with", 1);
    const u64 id = d->id;
    status_.choose("The first kernel", fns, [this, id, fns, against, rows, file](int a) {
        if (a < 0 || static_cast<size_t>(a) >= fns.size()) return;
        status_.choose("Against", rows, [this, id, against, file, was = fns[static_cast<size_t>(a)]](int b) {
            if (b < 0 || static_cast<size_t>(b) >= against.size()) return;
            const Kernel& now = against[static_cast<size_t>(b)];
            const Doc* const t = docs_.find_doc(id);
            const Doc* const o = docs_.find_doc(now.tab);
            if (!t || !t->asmv || !o || !o->asmv || !o->asmv->vendor) return;
            // (Their headings named alike, so that only their code differs.)
            auto body = [](const Doc& of, const std::string& name) {
                const std::string text = isa_function_text(of.asmv->made.text, name);
                return "kernel:" + text.substr(std::min(text.size(), name.size() + 1));
            };
            isa_diff_show(id, "ISA: " + was.substr(0, 40) + " against " + now.name.substr(0, 40) + (now.tab == id ? "" : " of " + file(*o)), body(*t, was), body(*o, now.name), &o->asmv->vendor->registers);
        });
    });
}

// The note beside an ISA tab's cursor line: what its instruction does.
std::string AsmFeature::isa_insn_note(const Doc& d, const std::string& line) {
    const std::string doc = isa_insn_doc(d, line, nullptr);
    return doc.empty() ? std::string() : first_sentence(doc);
}

// What an instruction does: init.lua's words for it (blit.gpu.insns), else blit's.
std::string AsmFeature::isa_insn_doc(const Doc& d, const std::string& line, std::string* mnemonic) {
    if (!d.asmv || !d.asmv->vendor) return {};
    const std::string m(d.asmv->vendor->insn(past_columns(line)));
    if (mnemonic) *mnemonic = m;
    if (m.empty()) return {};
    if (std::string own = perf_.script_gpu_insn(m); !own.empty()) return own;
    return d.asmv->vendor->doc(m);
}

// ---------------------------------------------------------------- hipify and the porting lint

// "Port the file from CUDA (hipify, shown first)": hipify-perl's port of the
// file in front (else hipify-clang's), on its machine, as a diff against
// the file; in that tab, a applies it to the file (one change, undone as
// one), w writes it beside the file as NAME.hip and opens that.
void AsmFeature::hipify_preview() {
    Doc* d = docs_.front_doc();
    if (!d || d->ed.path.empty() || d->asmv || d->term) return status_.notify("No file in front to port", 1);
    if (d->ed.modified()) return status_.notify("Save the file first: hipify ports what is on disk", 1);
    std::string host, there;
    const bool far = split_remote(d->ed.path, &host, &there);
    const std::string path = far ? there : d->ed.path;
    static constexpr const char* kScript =
        "f=$1; if command -v hipify-perl >/dev/null 2>&1; then exec hipify-perl \"$f\"; fi; "
        "if command -v hipify-clang >/dev/null 2>&1; then t=$(mktemp -d) || exit 1; hipify-clang \"$f\" -o \"$t/out\" >&2; c=$?; "
        "[ $c = 0 ] && cat \"$t/out\"; rm -rf \"$t\"; exit $c; fi; echo 'blit: no hipify' >&2; exit 127";
    const u64 source = d->id;
    std::string was = d->ed.buf.text(0, d->ed.buf.size());
    status_.notify("hipify: porting " + file_name(path) + "\xE2\x80\xA6");
    tasks_.host_run(host, gpu_sh(kScript, {path}), parent_of(path), [this, source, host, was = std::move(was)](int code, const std::string& out, const std::string& err) {
        Doc* src = docs_.find_doc(source);
        if (!src) return;
        if (code == 127 || err.find("blit: no hipify") != std::string::npos) return status_.notify(not_installed("hipify-perl", host) + " (nor hipify-clang: ROCm's hipify package)", 1);
        if (code != 0 || out.empty()) return status_.notify("hipify did not port " + file_name(src->ed.path) + (err.empty() ? std::string() : ": " + err.substr(0, err.find('\n'))), 1, err);
        GpuKitUi& u = kit(gpukit_);
        u.port_source = source;
        u.port_path = src->ed.path;
        u.port_text = out;
        u.port_from = was;
        std::string diff;
        std::vector<u32> off;
        std::vector<u8> style;
        i64 first = 0;
        diff_text(was, out, &diff, &off, &style, &first);
        const std::vector<PortHit> left = cuda_port_lint(out);
        std::string head = "hipify's port of " + file_name(src->ed.path) + "  \xC2\xB7 a: apply it to the file \xC2\xB7 w: write it beside it as .hip" +
                           (left.empty() ? std::string() : "  \xC2\xB7 " + std::to_string(left.size()) + " CUDA-isms left (the porting lint)") + "\n\n";
        if (diff.empty()) diff = "(hipify changed nothing)", off = {0}, style = {0};
        for (u32& o : off) o += static_cast<u32>(head.size());
        off.insert(off.begin(), 0), style.insert(style.begin(), 3);
        Doc* tab = panels_.view_open(&u.port_doc, ("HIPIFY: " + file_name(src->ed.path)).c_str());
        tab->title = "HIPIFY: " + file_name(src->ed.path);
        panels_.view_fill(tab->id, head + diff, std::move(off), std::move(style), std::max<i64>(0, first) + 2, 0);
    });
}

// The preview's keys: a, w.
bool AsmFeature::gpukit_key(const SDL_KeyboardEvent& k) {
    if (!gpukit_ || !docs_.front_doc() || !panels_.tab_in_front(gpukit_->port_doc) || !gpukit_->port_source) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT)) return false;
    if (k.key != SDLK_A && k.key != SDLK_W) return false;
    GpuKitUi& u = *gpukit_;
    panels_.key_taken();
    if (k.key == SDLK_W) {
        std::string to = u.port_path;
        const size_t dot = to.find_last_of('.');
        to = (dot != std::string::npos && dot > to.find_last_of('/') ? to.substr(0, dot) : to) + ".hip";
        std::string why;
        if (fs_kind(to) != 0 && !status_.confirm(file_name(to) + " is there: write over it?", "Write over it")) return true;
        if (!fs_write(to, u.port_text, &why)) return status_.notify("Cannot write " + to + ": " + why, 1), true;
        docs_.open_file(to.c_str());
        port_lint_text(to, u.port_text);
        return true;
    }
    Doc* src = docs_.find_doc(u.port_source);
    if (!src) return status_.notify("The file is no longer open"), true;
    if (src->ed.buf.text(0, src->ed.buf.size()) != u.port_from)
        return status_.notify(file_name(u.port_path) + " has changed since hipify ported it: port it again to apply that", 1), true;
    const u64 was = src->ed.cursor();
    src->ed.replace(0, src->ed.buf.size(), u.port_text);
    src->ed.move_to(std::min<u64>(was, src->ed.buf.size()), false);  // (where it was, not at the end)
    if (Pane* p = layout_.tab_split(u.port_source)) {
        input_.keys_back(p);
        docs_.show_doc(u.port_source);
    }
    status_.notify("Applied hipify's port to " + file_name(u.port_path) + " (undo takes it back)");
    port_lint_text(u.port_path, u.port_text);
    u.port_source = 0;
    return true;
}

// "Look for CUDA's assumptions in the file (the porting lint)": the front
// file's warp-of-32 assumptions and kin, as problems.
void AsmFeature::port_lint() {
    Doc* d = docs_.front_doc();
    if (!d || d->ed.path.empty() || d->term) return status_.notify("No file in front", 1);
    port_lint_text(d->ed.path, d->ed.buf.text(0, d->ed.buf.size()), true);
}

void AsmFeature::port_lint_text(const std::string& path, const std::string& text, bool say_none) {
    const std::vector<PortHit> hits = cuda_port_lint(text);
    if (hits.empty()) {
        if (say_none) status_.notify("No CUDA-isms in " + file_name(path) + ": no warp of 32 assumed");
        return;
    }
    std::vector<BuildProblem> found;
    for (const PortHit& h : hits) {
        BuildProblem p;
        p.path = path, p.line = h.line, p.col = h.col, p.severity = 2, p.code = h.code, p.message = h.message;
        found.push_back(std::move(p));
    }
    panels_.own_problems("Porting lint: " + file_name(path), "porting lint", std::move(found));
}

// ---------------------------------------------------------------- sweeps

// "Sweep a command over parameters…": the grid and the command typed
// ("BLOCK=64,128 N=1000,10000 : ./bench -n {N}"), then a pattern for the
// number to read from each run's output (empty: its time alone). Each point
// runs in turn in the project's folder on its machine, its parameters in
// its environment and {NAME} in the command; a tab shows each as it ends,
// and at the end the table is written as CSV and opened (p plots a column).
namespace {
// The sweep to start instead of asking for one (sweep_again's).
struct SweepGiven {
    Sweep sw;
    std::string line, pattern, dir;
};
std::optional<SweepGiven> g_sweep_given;
}  // namespace

// One of Recent runs: its line, the number it read and the folder it ran in.
std::string sweep_again(AsmFeature& to, const FeedRun& r) {
    json::Doc ask;
    SweepGiven g;
    std::string why;
    if (!ask.parse(r.ask) || ask.root()["v"].integer() != 1) return "How " + r.name + " was run was kept by another blit: start it with \"Sweep a command over parameters\"";
    if (!read_sweep(r.cmd, &g.sw, &why)) return why;
    g.line = r.cmd, g.pattern = ask.root()["pattern"].str(), g.dir = r.dir;
    g_sweep_given = std::move(g);
    to.sweep_ask(ask.root()["kernels"].boolean());
    g_sweep_given.reset();
    return {};
}

void AsmFeature::sweep_ask(bool kernels) {
    GpuKitUi& u = kit(gpukit_);
    if (u.sweep && !u.sweep->done) return status_.notify("A sweep is running: \"Stop the sweep\" first", 1);
    sweep_kernels_ = kernels;
    if (const std::optional<SweepGiven> given = std::exchange(g_sweep_given, std::nullopt)) {
        if (given->dir != workspace_.build_root()) return status_.notify("That sweep ran in " + given->dir + ": open that folder to run it again", 1);
        u.sweep_line = given->line;
        return sweep_start(given->sw, given->pattern);
    }
    status_.ask(kernels ? "Sweep a GPU kernel (BLOCK=64..1024*2 : ./bench -b {BLOCK}; each run's kernels traced)" : "Sweep (NAME=a,b NAME=1..8 : command {NAME})", u.sweep_line, [this](const std::string& line) {
        Sweep sw;
        std::string why;
        if (!read_sweep(line, &sw, &why)) return status_.notify(why, 1);
        kit(gpukit_).sweep_line = line;
        status_.ask("The number to read from each run's output (a Lua pattern; empty: the time alone)", kit(gpukit_).sweep_pattern,
                    [this, sw](const std::string& pattern) { sweep_start(sw, pattern); });
    });
}

namespace {
// The reports a run wrote under `dir` (changed since `since`; four levels at most, not .git's or .blit's), read into `r`.
bool sweep_fpga_files(const std::string& dir, std::filesystem::file_time_type since, FpgaResults* r) {
    bool took = false;
    std::error_code ec;
    std::vector<std::pair<std::filesystem::file_time_type, std::string>> found;
    for (auto it = std::filesystem::recursive_directory_iterator(dir, std::filesystem::directory_options::skip_permission_denied, ec); !ec && it != std::filesystem::recursive_directory_iterator();
         it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (it->is_directory(ec)) {
            if (it.depth() >= 3 || name == ".git" || name == ".blit" || name == "node_modules") it.disable_recursion_pending();
            continue;
        }
        std::error_code e2;
        const auto when = it->last_write_time(e2);
        if (!e2 && when >= since && fpga_results_file(name) && found.size() < 200) found.emplace_back(when, it->path().string());
    }
    std::ranges::sort(found);  // (the earlier stage's first: a later one's report taken over it)
    for (const auto& [when, path] : found) {
        std::string text;
        if (fs_read(path, &text, 32u << 20) && fpga_results_take(path.substr(path.rfind('/') + 1), text, r)) took = true;
    }
    return took;
}
}  // namespace

void AsmFeature::sweep_start(const Sweep& sw, const std::string& pattern) {
    GpuKitUi& u = kit(gpukit_);
    if (u.sweep && !u.sweep->done) return status_.notify("A sweep is running: Stop the sweep first", 1);
    std::string why;
    if (!pattern.empty() && lua_pattern_check(pattern, &why) < 0) return status_.notify("Not a pattern: " + why, 1);
    u.sweep_pattern = pattern;
    const std::string root = workspace_.build_root();
    if (root.empty()) return status_.notify("No folder open", 1);
    auto s = std::make_shared<GpuKitUi::SweepRun>();
    s->sw = sw, s->pattern = pattern, s->dir = root, s->points = sweep_points(sw);
    s->title = "Sweep: " + sw.command.substr(0, 40);
    s->kernels = sweep_kernels_;
    if (s->kernels) {
        const std::string a = !gpu_project_arch().empty() ? gpu_project_arch() : workspace_.config().gpu_arch;
        s->arch = gpu_arch(a);
        // (Whose GPU: the one the runs see, else the architecture's.)
        GpuChoice c;
        if (std::string why_not; read_gpu_choice(gpu_devices_chosen(), &c, &why_not) && !c.ids.empty()) s->maker = c.maker;
        else if (a.starts_with("sm_")) s->maker = "nvidia";
        else if (s->arch) s->maker = "amd";
    }
    u.sweep = s;
    FeedRun run;
    run.kind = run.maker = "sweep", run.name = sw.command, run.cmd = u.sweep_line;
    run.ask = std::string("{\"v\":1,\"kernels\":") + (s->kernels ? "true" : "false") + ",\"pattern\":" + json::quoted(pattern) + "}";
    u.sweep_kept = finished_runs().begin(root, std::move(run));
    panels_.view_open(&u.sweep_doc, "Sweep");
    sweep_fill();
    std::string host, there;
    const bool far = split_remote(root, &host, &there);
    const std::string dir = far ? there : root;
    const std::string exports = project_env_exports(project_env(root, 3000).vars);
    JobFacts facts{.name = s->title, .kind = "sweep", .machine = host};
    facts.progress = [s] { return "run " + std::to_string(std::min(s->rows.size() + 1, s->points.size())) + " of " + std::to_string(s->points.size()); };
    facts.stop = [this] { sweep_stop(); };
    s->stop = tasks_.telling_job(std::move(facts), [this, s, host, dir, exports](std::stop_token stop, const TaskRunner::Tell& tell) -> std::function<void()> {
        for (const std::vector<std::string>& pt : s->points) {
            if (stop.stop_requested()) break;
            std::string script = "cd " + sh_word(dir) + " || exit 1; " + exports;
            for (size_t i = 0; i < pt.size() && i < s->sw.params.size(); ++i) script += "export " + s->sw.params[i].first + "=" + sh_word(pt[i]) + "; ";
            script += s->kernels ? sweep_kernels_command(sweep_command(s->sw, pt), s->maker) : sweep_command(s->sw, pt);
            std::string out, err, refused;
            int code = 0;
            const auto t0 = std::chrono::steady_clock::now();
            const auto file_t0 = std::filesystem::file_time_type::clock::now();
            const bool ran = engine_capture(host, {"sh", "-c", script}, {}, 3'600'000, stop, &out, &err, &code, &refused);
            SweepRow r;
            r.point = pt;
            r.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            r.status = ran ? code : -1;
            if (s->kernels) out = sweep_kernels_read(out, s->arch, &r.kernel);
            r.metric = sweep_metric(out + err, s->pattern);
            // (An FPGA build's results: from its output, and the reports it wrote, on this machine.)
            ParetoPoint fp;
            fp.point = pt;
            bool said = fpga_results_take("", out + err, &fp.fpga);
            if (host.empty()) said |= sweep_fpga_files(dir, file_t0, &fp.fpga);
            fp.built = said && ran && code == 0 && !fp.fpga.empty();
            tell([this, s, r = std::move(r), fp = std::move(fp)] {
                s->fpga.push_back(fp);
                s->rows.push_back(r);
                if (gpukit_ && gpukit_->sweep == s) sweep_fill();
            });
        }
        return [this, s] {
            if (gpukit_ && gpukit_->sweep == s) sweep_done();
        };
    });
}

void AsmFeature::sweep_stop() {
    if (!sweep_running()) return status_.notify("No sweep is running");
    gpukit_->sweep->stop.request_stop();
    status_.notify("Stopping the sweep after the run going now");
}

bool AsmFeature::sweep_running() const { return gpukit_ && gpukit_->sweep && !gpukit_->sweep->done; }

namespace {
// Its table as the tab has it: a line for each point run.
void sweep_text(const GpuKitUi::SweepRun& s, std::string* to, std::vector<u32>* offs, std::vector<u8>* styles) {
    std::string& text = *to;
    std::vector<u32>& off = *offs;
    std::vector<u8>& style = *styles;
    auto put = [&](const std::string& l, u8 st) {
        off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += l + "\n";
    };
    put(s.title + "  \xC2\xB7 " + std::to_string(s.rows.size()) + " of " + std::to_string(s.points.size()) + " points" + (s.done ? (s.csv.empty() ? "" : "  \xC2\xB7 " + s.csv) : "  \xC2\xB7 running\xE2\x80\xA6"), 3);
    put("  " + s.sw.command, 4);
    put("", 0);
    std::vector<size_t> w;
    for (const auto& p : s.sw.params) {
        size_t m = p.first.size();
        for (const std::string& v : p.second) m = std::max(m, v.size());
        w.push_back(m + 2);
    }
    auto pad = [](std::string v, size_t n) {
        if (v.size() < n) v.append(n - v.size(), ' ');
        return v;
    };
    std::string head = "  ";
    for (size_t i = 0; i < s.sw.params.size(); ++i) head += pad(s.sw.params[i].first, w[i]);
    head += pad("seconds", 11) + (s.pattern.empty() ? std::string() : pad("metric", 16));
    const std::span<const SweepColumn> cols = sweep_columns(sweep_maker(s.rows));
    if (s.kernels) {
        head += pad("GPU ms", 10);
        for (const SweepColumn& c : cols)
            if (c.shown) head += pad(c.shown, c.wide);
    }
    head += "status";
    put(head, 4);
    double best = -1;
    for (const SweepRow& r : s.rows)
        if (r.status == 0 && (best < 0 || r.seconds < best)) best = r.seconds;
    char b[32];
    for (const SweepRow& r : s.rows) {
        std::string l = "  ";
        for (size_t i = 0; i < r.point.size() && i < w.size(); ++i) l += pad(r.point[i], w[i]);
        std::snprintf(b, sizeof b, "%.3f", r.seconds);
        l += pad(b, 11);
        if (!s.pattern.empty()) l += pad(r.metric.empty() ? std::string("-") : r.metric, 16);
        if (s.kernels) {
            const SweepKernel& k = r.kernel;
            auto n = [](int v) { return v < 0 ? std::string("-") : std::to_string(v); };
            std::snprintf(b, sizeof b, "%.3f", k.gpu_ms);
            l += pad(k.name.empty() ? std::string("-") : std::string(b), 10);
            for (const SweepColumn& c : cols)
                if (c.shown) l += pad(c.count ? n(k.*c.count) : k.occupancy.empty() ? std::string("-") : k.occupancy, c.wide);
        }
        l += r.status == 0 ? std::string("ok") : r.status < 0 ? std::string("not run") : "exit " + std::to_string(r.status);
        put(l, r.status != 0 ? 4 : r.seconds == best ? 3 : 0);
    }
}
}  // namespace

void AsmFeature::sweep_fill() {
    GpuKitUi& u = kit(gpukit_);
    Doc* d = docs_.find_doc(u.sweep_doc);
    if (!d || !u.sweep) return;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    sweep_text(*u.sweep, &text, &off, &style);
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), -1, 0);
}

void AsmFeature::sweep_done() {
    const std::shared_ptr<GpuKitUi::SweepRun> s = gpukit_->sweep;
    s->done = true;
    const std::string csv = sweep_csv(s->sw, s->rows, !s->pattern.empty(), s->kernels);
    std::string host, there, why;
    const bool far = split_remote(s->dir, &host, &there);
    char stamp[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", std::localtime(&now));
    const std::string dir = far ? cache_dir() + "/sweeps" : s->dir + "/.blit/sweeps";
    const std::string file = dir + "/sweep-" + stamp + ".csv";
    const bool kept = fs_mkdirs(dir, &why) && fs_write(file, csv, &why);
    if (kept) s->csv = file;
    sweep_fill();
    // (One entry of Recent runs, its table with it; the trade-offs of FPGA builds are made of these below.)
    const RunHandle run = std::exchange(gpukit_->sweep_kept, nullptr);
    std::vector<RunResult> files = {{"sweep.csv", {}, csv}};
    const auto over = [&] {
        if (!run) return;
        std::vector<u32> off;
        std::vector<u8> style;
        sweep_text(*s, &run->run.log, &off, &style);
        const size_t bad = static_cast<size_t>(std::ranges::count_if(s->rows, [](const SweepRow& r) { return r.status != 0; }));
        const auto first = std::ranges::find_if(s->rows, [](const SweepRow& r) { return r.status != 0; });
        run->run.stopped = s->rows.size() < s->points.size();
        run->run.status = first != s->rows.end() ? (first->status > 0 ? first->status : 1) : run->run.stopped ? -1 : 0;
        run->run.summary = std::to_string(s->rows.size()) + (run->run.stopped ? " of " + std::to_string(s->points.size()) : std::string()) + (s->points.size() == 1 ? " point" : " points") + (bad ? ", " + std::to_string(bad) + " failed" : std::string());
        run->results = std::move(files);
        finished_runs().end(run);
    };
    if (!kept) {
        over();
        status_.notify("The sweep's table could not be written: " + why, 1);
    } else {
        const size_t failed = static_cast<size_t>(std::ranges::count_if(s->rows, [](const SweepRow& r) { return r.status != 0; }));
        // FPGA builds: their trade-offs, a scatter of the first resource against timing, the front marked.
        if (std::ranges::any_of(s->fpga, [](const ParetoPoint& p) { return p.built; }) && !far) {
            std::vector<std::string> params;
            for (const auto& p : s->sw.params) params.push_back(p.first);
            const std::string base = dir + "/sweep-" + stamp;
            (void)fs_mkdirs(base, &why);  // (what is made in it says if this failed)
            for (size_t i = 0; i < s->fpga.size(); ++i) {
                ParetoPoint& p = s->fpga[i];
                if (!p.built) continue;
                std::string title;
                for (size_t k = 0; k < p.point.size() && k < params.size(); ++k) title += (title.empty() ? "" : " ") + params[k] + "=" + p.point[k];
                const std::string report = base + "/point-" + std::to_string(i + 1) + ".md";
                if (fs_write(report, fpga_results_markdown(p.fpga, nullptr, title), &why)) p.report = report;
            }
            const ParetoTable t = fpga_pareto(s->fpga);
            const std::string pcsv = base + "/pareto.csv", pmd = base + "/pareto.md";
            if (fs_write(pcsv, fpga_pareto_csv(params, s->fpga, t), &why) && fs_write(pmd, fpga_pareto_markdown(s->sw.command, params, s->fpga, t), &why)) {
                const size_t front = static_cast<size_t>(std::ranges::count(t.front, true));
                files.push_back({"pareto.csv", pcsv}), files.push_back({"pareto.md", pmd});
                over();
                status_.notify("Sweep: " + std::to_string(s->rows.size()) + " FPGA builds, " + std::to_string(front) + " on the front; the trade-offs in " + file_name(pmd));
                docs_.open_file(pmd.c_str());
                if (docs_.front_doc()) docs_.front_doc()->read_only = true;
                pages_.markdown_view();
                if (docs_.open_file(pcsv.c_str()) && docs_.front_doc() && docs_.front_doc()->table && !t.kinds.empty()) {
                    const i64 x = static_cast<i64>(params.size());
                    const u32 y = static_cast<u32>(params.size() + (t.timing.empty() ? 1 : t.kinds.size()));
                    std::vector<u32> ys = {y};
                    if (!t.timing.empty()) ys.push_back(y + 1);
                    if (!t.timing.empty() || t.kinds.size() > 1) TableTabs::plot_when_read(*docs_.front_doc()->table, x, ys, true);
                }
                return;
            }
        }
        over();
        status_.notify("Sweep: " + std::to_string(s->rows.size()) + " of " + std::to_string(s->points.size()) + " points run" + (failed ? ", " + std::to_string(failed) + " failed" : std::string()) + "; its table in " +
               file_name(file) + " (p plots a column)");
        docs_.open_file(file.c_str());
    }
}

// (The tests: the last sweep's trade-offs, its front's points.)
std::string AsmFeature::sweep_pareto_dump() {
    if (!gpukit_ || !gpukit_->sweep || !gpukit_->sweep->done) return "no sweep";
    const ParetoTable t = fpga_pareto(gpukit_->sweep->fpga);
    std::string out = "kinds:";
    for (const std::string& k : t.kinds) out += " " + k;
    out += " | timing: " + t.timing + " | front:";
    for (size_t i = 0; i < t.front.size(); ++i)
        if (t.front[i]) {
            std::string p;
            for (const std::string& v : gpukit_->sweep->fpga[i].point) p += (p.empty() ? "" : ",") + v;
            out += " " + p;
        }
    return out;
}

// ---------------------------------------------------------------- the tests'

std::string AsmFeature::gpukit_dump(const std::string& what) {
    if (what == "choices") {
        const std::string root = gpu_choice_root();
        return "rocm " + cmake_choice(root, "rocm") + " | archs " + cmake_choice(root, "gpu archs") + " | gpus " + cmake_choice(root, "gpus") + " | pass " + cmake_choice(root, "hip pass");
    }
    if (what == "clangd") {  // (the clangd command cmake_server_args makes, and its database's first HIP command)
        LspServer s;
        s.name = "clangd";
        s.command = {"clangd"};
        code_.cmake_server_args(&s, {});
        std::string out;
        for (const std::string& w : s.command) out += (out.empty() ? "" : " ") + w;
        for (const std::string& w : s.command)
            if (w.starts_with("--compile-commands-dir=")) {
                std::string text;
                fs_read(w.substr(23) + "/compile_commands.json", &text, 64u << 20);
                const size_t a = text.find("\"arguments\"");
                if (a != std::string::npos) out += " | " + text.substr(a, text.find(']', a) - a + 1);
            }
        return out;
    }
    if (what == "sweep") {
        if (!gpukit_ || !gpukit_->sweep) return "no sweep";
        return gpukit_->sweep->done ? "done " + std::to_string(gpukit_->sweep->rows.size()) + " " + gpukit_->sweep->csv : "running";
    }
    return "?";
}

}  // namespace blit

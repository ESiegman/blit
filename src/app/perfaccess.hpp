#pragma once
// PerfAccess: performance work: profiles taken in and shown in the code,
// coz, optimisation remarks, the GPU kit (its devices, hipify, GPU dumps,
// the Machine tabs), assembly's tabs and the architecture reports.
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct Doc;
struct GpuUse;
struct Profile;
struct Remark;
class TraceIndex;

// A trace a tab shows, read: its spans, and the stretch chosen in it (else all), in ns from its start.
struct TraceOpen {
    std::string path;
    std::shared_ptr<const TraceIndex> ix;
    double t0 = 0, t1 = 0;
};

class PerfAccess {
public:
    // A trace open in a tab, and where its time cursor is (tab 0: there is none).
    struct TraceSeen {
        u64 tab = 0;
        std::string name;
        std::shared_ptr<const TraceIndex> ix;
        std::shared_ptr<const GpuUse> use;  // (gpuuse.hpp)
        double cursor = 0;                  // ns from its start
    };
    virtual ~PerfAccess() = default;

    // The assembly tab beside a file's (the file's own if it is one; null:
    // none).
    virtual Doc* asm_tab_of(Doc* d) = 0;

    // A GPU dump rocr-debug-agent wrote opened in a tab of its waves.
    virtual void gpu_dump_open(const std::string& path) = 0;

    // How the project's HIP files are read (the host's compile or a GPU's:
    // appgpukit.cpp), *arch the GPU's.
    virtual std::string gpu_hip_pass(std::string* arch) = 0;

    // A profile shown in the Profile tab; the optimisation remarks read, kept
    // for the Inspector.
    virtual void take_profile(std::shared_ptr<Profile> p) = 0;
    virtual void remarks_kept(std::shared_ptr<const std::vector<std::pair<std::string, Remark>>> kept) = 0;

    // A trace's tab brought to the front with a span of it chosen (false:
    // the tab is closed, or shows no trace). A graphics capture's tab: its
    // event of that number.
    virtual bool trace_span_go(u64 tab, u32 span) = 0;
    // The trace in a tab; tab 0: that of the tab in front, else of the last
    // opened that says something of a GPU's memory. And its cursor moved.
    virtual TraceSeen trace_seen(u64 tab) = 0;
    virtual void trace_cursor_to(u64 tab, double ns) = 0;
    // The same with its cursor at a time (ns of the trace's own); and the
    // file a tab shows as a trace ("": it shows none).
    virtual bool trace_time_go(u64 tab, u64 ns) = 0;
    virtual std::string trace_file(u64 tab) = 0;

    // Each split but the keyboard's that shows a tab in front scrolled (smoothly)
    // to have a line of it a third of the way down.
    virtual void line_shown_beside(u64 id, u64 line) = 0;

    // The profile whose times are shown in the code (null: none).
    virtual const Profile* profile_shown() = 0;

    // A run's terminal that printed hipify-clang's statistics: them in a tab
    // (appgpu.cpp); a failed run's rocr-debug-agent dump (as its command names
    // it, from its folder) opened, its places problems.
    virtual void hipify_output(u64 term) = 0;
    virtual void gpu_dump_after(const std::string& dir, const std::string& dump, bool failed) = 0;

    // The Machine tabs open filled again (the GPUs the runs see changed).
    virtual void machine_tabs_fill() = 0;

    // init.lua's words for a GPU instruction (blit.gpu.insns; "": none).
    virtual std::string script_gpu_insn(const std::string& mnemonic) = 0;

    // The file in front at a line and a byte of it (from 0), the line in the
    // middle of the view.
    virtual void place_shown(u64 line, u64 col) = 0;

    // What the panel's Profile tab shows may have changed (it is drawn again).
    virtual void profile_changed() = 0;

    // Every split's text drawn again from the start (what is drawn in it changed).
    virtual void views_stale() = 0;

    // init.lua's blit.gpu.engines[host] ("here": this machine).
    virtual std::map<std::string, std::vector<std::string>> script_gpu_engines(const std::string& host) = 0;

    // The panel shown (opened if it is closed) at its Profile tab.
    virtual void panel_show_profile() = 0;

    // A causal profile (Coz's) opened in its tab.
    virtual void coz_open(const std::string& path) = 0;

    // The project's GPU choice (appgpukit.cpp): the folder it is kept for, the
    // devices chosen ("": all), and a new choice kept.
    virtual std::string gpu_choice_root() = 0;

    virtual std::string gpu_devices_chosen() = 0;

    virtual void gpu_devices_set(const std::string& root, std::string ids) = 0;

    // The traces open in tabs, those of times (not of instructions counted).
    virtual std::vector<TraceOpen> traces_open() = 0;

    // An architecture report's link.
    virtual void arch_link(const std::string& link) = 0;

    // The last run's output.
    virtual std::string build_dump_text() = 0;
};

}  // namespace blit

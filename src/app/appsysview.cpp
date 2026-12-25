// The RTOS timeline: SEGGER SystemView's packets (a target's "SysView" RTT
// channel, kept by its tab as they come; or a .SVDat file) read as a trace
// (sysview.hpp) and shown in the Trace tab: each task's runs inside the
// times it was ready, the interrupts, idle time, marks and the CPU's load.
#include <ctime>
#include <memory>

#include "appsysview.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "linktab.hpp"

namespace blit {

namespace {

std::shared_ptr<LinkTab> sysview_tab(std::vector<std::pair<Doc*, std::shared_ptr<LinkTab>>> links) {
    for (auto& [d, l] : links)
        if (l->sysview()) return l;
    return nullptr;
}

}  // namespace

// "Show the RTOS timeline (SystemView)": what the SysView channel has sent
// so far, written to blit's cache as a .SVDat (to keep, or open again in
// SystemView) and opened; with no such channel, a recording to open.
void SysviewFeature::show() {
    const std::shared_ptr<LinkTab> tab = sysview_tab(terms_.term_links());
    if (!tab) {
        const std::string start = workspace_.build_root();
        return status_.ask_file("Open a SystemView recording (.SVDat)", start.empty() ? std::string() : start + "/", [this](const std::string& path) {
            if (!path.empty()) panels_.open_trace(full_path(path));
        });
    }
    const std::string bytes = tab->sysview_bytes();
    if (bytes.empty())
        return status_.notify("The SysView channel has sent nothing yet: SystemView must be started on the target (blit asks it to, as SystemView's own host does; "
                      "with probe-rs, call SEGGER_SYSVIEW_Start() in the program)", 1);
    const std::string dir = cache_dir() + "/sysview";
    std::string err;
    (void)fs_mkdirs(dir, &err);  // (what is made in it says if this failed)
    char when[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(when, sizeof when, "%Y%m%d-%H%M%S", std::localtime(&now));
    std::string board = tab->spec().board.empty() ? std::string("target") : tab->spec().board;
    for (char& c : board)
        if (c == '/' || c == ' ') c = '-';
    const std::string path = dir + "/" + board + "-" + when + ".SVDat";
    if (!fs_write(path, bytes, &err)) return status_.notify("Cannot write the recording: " + err, 1);
    panels_.open_trace(path);
    status_.notify(tab->sysview_summary() + ": kept for a day as " + path);
}

// "Restart the SystemView recording": the target told to stop and start
// again, what was kept dropped (a timeline from now).
void SysviewFeature::restart() {
    const std::shared_ptr<LinkTab> tab = sysview_tab(terms_.term_links());
    if (!tab) return status_.notify("No SysView RTT channel is open (Open the board's RTT, with SystemView in the program)", 1);
    tab->sysview_restart();
    status_.notify("SystemView started again on the target");
}

}  // namespace blit

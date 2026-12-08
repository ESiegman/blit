// "Debug the MEX file in MATLAB": a MEX function's C or C++ (the file in
// front, else the project's first) built with its debug information in
// the command window's MATLAB (`clear mex` first, so that the one loaded
// lets go of its file; its folder put on the path), then the native
// debugger (lldb-dap, gdb) attached to that MATLAB, a session beside any
// under way. A breakpoint in the C stops MATLAB when the command window
// calls the function; F5 lets MATLAB go on. The JVM's own SIGSEGV and
// SIGBUS, which MATLAB handles, pass without a stop.
#include <algorithm>

#include "app.hpp"
#include "debugger.hpp"
#include "fsio.hpp"
#include "matlab.hpp"
#include "matlabsession.hpp"
#include "matlabui.hpp"
#include "remote.hpp"

namespace blit {

namespace {

bool c_like(std::string_view p) { return p.ends_with(".c") || p.ends_with(".cpp") || p.ends_with(".cc") || p.ends_with(".cxx"); }

// The project's first MEX source: at its top, or in mex/ or src/.
std::string mex_first(const std::string& root) {
    if (root.empty()) return {};
    for (const std::string& dir : {root, root + "/mex", root + "/src"}) {
        std::vector<FsEntry> files = fs_list(dir);
        std::ranges::sort(files, {}, &FsEntry::name);
        for (const FsEntry& e : files) {
            if (e.dir || !c_like(e.name)) continue;
            std::string text;
            if (fs_read(dir + "/" + e.name, &text, 64 * 1024) && mex_source(text)) return dir + "/" + e.name;
        }
    }
    return {};
}

}  // namespace

void App::mex_debug() {
    std::string src;
    if (pane_->doc && c_like(pane_->doc->ed.path) && mex_source(pane_->doc->ed.buf.text(0, std::min<u64>(pane_->doc->ed.buf.size(), 64 * 1024)))) src = full_path(pane_->doc->ed.path);
    if (src.empty()) src = mex_first(build_root());
    if (src.empty()) return notify("No MEX function's source here (a C or C++ file with a mexFunction, or mex.hpp's MexFunction)", 1);
    if (is_remote(src)) return notify("A MEX file is debugged in a MATLAB on this machine", 1);
    if (matlab_program().empty()) return notify("No MATLAB on this machine", 1);
    if (pane_->doc && pane_->doc->ed.modified() && full_path(pane_->doc->ed.path) == src) save_docs({pane_->doc->id});
    const std::string dir = parent_of(src);
    std::string name = src.substr(dir.size() + 1);
    name = name.substr(0, name.rfind('.'));
    matlab_console();
    notify("Building " + name + " with mex -g in MATLAB\xE2\x80\xA6");
    matlab_command("clear mex; " + mex_statement(src, dir) + "; addpath(" + matlab_quote(dir) + ")", true, [this, name](int status) {
        if (status != 0) return notify("mex did not build " + name + ": its errors are in the MATLAB command window", 1);
        const long pid = matlab_ui().pid;
        if (pid <= 0) return notify("MATLAB has not said which process it is", 1);
        if (dbg().debug_attached_to(pid)) return notify(name + " built again: the native debugger is attached to MATLAB still; call it in the command window");
        dbg().debug_attach(pid, {}, "MATLAB (MEX)");
        dbg().debug_quiet_signals({"SIGSEGV", "SIGBUS"});
        notify("The native debugger is attached to MATLAB (process " + std::to_string(pid) + "): call " + name + " in the command window, and its breakpoints stop there");
    });
}

}  // namespace blit

// "Debug the MEX file in MATLAB": a MEX function's C or C++ (the file in
// front, else the project's first) built with its debug information in
// the command window's MATLAB (`clear mex` first, so that the one loaded
// lets go of its file; its folder put on the path), then the native
// debugger (lldb-dap, gdb) attached to that MATLAB, a session beside any
// under way. A breakpoint in the C stops MATLAB when the command window
// calls the function; F5 lets MATLAB go on. The JVM's own SIGSEGV and
// SIGBUS, which MATLAB handles, pass without a stop.
#include <algorithm>

#include "appmex.hpp"
#include "debugger.hpp"
#include "doc.hpp"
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

void MexFeature::debug() {
    std::string src;
    if (docs_.front_doc() && c_like(docs_.front_doc()->ed.path) && mex_source(docs_.front_doc()->ed.buf.text(0, std::min<u64>(docs_.front_doc()->ed.buf.size(), 64 * 1024)))) src = full_path(docs_.front_doc()->ed.path);
    if (src.empty()) src = mex_first(workspace_.build_root());
    if (src.empty()) return status_.notify("No MEX function's source here (a C or C++ file with a mexFunction, or mex.hpp's MexFunction)", 1);
    if (is_remote(src)) return status_.notify("A MEX file is debugged in a MATLAB on this machine", 1);
    if (matlab_program().empty()) return status_.notify("No MATLAB on this machine", 1);
    if (matlab_runner().octave) return status_.notify("A MEX file is debugged in MATLAB, and this project's is Octave (\\ m r chooses)", 1);
    if (docs_.front_doc() && docs_.front_doc()->ed.modified() && full_path(docs_.front_doc()->ed.path) == src) session_.save_docs({docs_.front_doc()->id});
    const std::string dir = parent_of(src);
    std::string name = src.substr(dir.size() + 1);
    name = name.substr(0, name.rfind('.'));
    matlab_.matlab_console();
    status_.notify("Building " + name + " with mex -g in MATLAB\xE2\x80\xA6");
    matlab_.matlab_command("clear mex; " + mex_statement(src, dir) + "; addpath(" + matlab_quote(dir) + ")", true, [this, name](int status) {
        if (status != 0) return status_.notify("mex did not build " + name + ": its errors are in the MATLAB command window", 1);
        const long pid = matlab_.matlab_pid();
        if (pid <= 0) return status_.notify("MATLAB has not said which process it is", 1);
        if (debug_.debug_attached_to(pid)) return status_.notify(name + " built again: the native debugger is attached to MATLAB still; call it in the command window");
        debug_.debug_attach_quiet(pid, "MATLAB (MEX)", {"SIGSEGV", "SIGBUS"});
        status_.notify("The native debugger is attached to MATLAB (process " + std::to_string(pid) + "): call " + name + " in the command window, and its breakpoints stop there");
    });
}

}  // namespace blit

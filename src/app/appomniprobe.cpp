// "Check the GPU kernels' memory accesses (Omniprobe)…" (omniprobe.hpp):
// the program run under omniprobe's memory analysis as a task, and as it
// ends its findings (accesses not coalesced, LDS bank conflicts) put in the
// Problems tab at their lines and its report opened. "Open an Omniprobe
// report…" reads one written before (its JSON).
#include <string>
#include <vector>

#include "appomniprobe.hpp"
#include "build.hpp"
#include "buildscan.hpp"
#include "fsio.hpp"
#include "lsp.hpp"
#include "omniprobe.hpp"
#include "remote.hpp"

namespace blit {

namespace {

struct OmniLast {
    std::string dir, name, out;
};
OmniLast& omni_last() {
    static OmniLast o;
    return o;
}

}  // namespace

void OmniprobeFeature::check() {
    if (Lsp::find_program("omniprobe").empty())
        return status_.notify("Checking the GPU's memory accesses needs Omniprobe (github.com/AMDResearch/omniprobe, on a data-center AMD GPU: an MI200 or MI300), which is not on the PATH", 1);
    std::string program, args, cwd;
    build_.debug_target(&program, &args, &cwd);
    if (program.empty() || program.starts_with("-m ")) program = build_.build_program(), args.clear(), cwd.clear();
    std::string start = program.empty() ? std::string() : sh_word(program);
    if (!args.empty()) start += " " + args;
    status_.ask("Check its GPU kernels' memory accesses (the program and its arguments; built with Omniprobe's pass plugin)", start, [this, cwd](const std::string& typed) {
        if (typed.find_first_not_of(" \t") == std::string::npos || !build_.run_config_trusted()) return;
        run(typed, cwd);
    });
}

void OmniprobeFeature::run(const std::string& command, const std::string& cwd) {
    const std::string* rootp = workspace_.open_folder();
    const std::string root = rootp ? *rootp : workspace_.default_workdir();
    if (is_remote(root)) return status_.notify("Omniprobe runs on this machine: the project is on another", 1);
    std::string dir = cwd;
    if (dir.empty()) {
        std::string first = command.substr(0, command.find(' '));
        if (first.size() > 1 && (first.front() == '\'' || first.front() == '"')) first = first.substr(1, first.size() - 2);
        dir = first.find('/') != std::string::npos ? parent_of(first.front() == '/' ? first : root + "/" + first) : root;
    }
    std::string err;
    const std::string state = project_state(root, "gpu");
    (void)fs_mkdirs(state, &err);  // (what is made in it says if this failed)
    const std::string out = state + "/omniprobe.json";
    const std::string cmd = "rm -f " + sh_word(out) + " && omniprobe -i -a MemoryAnalysis -t json -o " + sh_word(out) + " -- " + command;
    BuildTask t;
    t.name = "Omniprobe: " + command.substr(0, 60);
    t.cmd = cmd;
    omni_last() = {dir, t.name, out};
    status_.notify("Checking the GPU kernels' memory accesses with Omniprobe");
    build_.run_task(dir, cmd, t);
}

void OmniprobeFeature::ended(const std::string& dir, const std::string& name, int status) {
    const OmniLast& o = omni_last();
    if (o.out.empty() || dir != o.dir || name != o.name) return;
    if (fs_kind(o.out) != 1) return status_.notify("Omniprobe wrote no report" + std::string(status ? " (the run failed: see its output)" : ""), 1);
    open(o.out);
}

void OmniprobeFeature::open_pick() {
    const std::string* rootp = workspace_.open_folder();
    const std::string start = rootp ? project_state(*rootp, "gpu") + "/" : std::string();
    status_.ask_file("Open an Omniprobe report (its JSON)", start, [this](const std::string& path) {
        if (!path.empty()) open(path);
    });
}

void OmniprobeFeature::open(const std::string& path) {
    std::string text, err;
    if (!fs_read(path, &text)) return status_.notify("Could not read " + path, 1);
    const OpReport r = omniprobe_read(text);
    if (!r.error.empty()) return status_.notify("Omniprobe: " + r.error, 1);
    const std::string* rootp = workspace_.open_folder();
    const std::string root = rootp ? *rootp : parent_of(path);
    // The findings, as problems at their lines (warnings: it runs, slower).
    std::vector<BuildProblem> found;
    for (const OpFinding& f : r.findings) {
        BuildProblem p;
        p.path = f.a.file, p.line = f.a.line, p.col = f.a.col, p.severity = 2, p.message = f.message;
        p.code = f.a.space == "lds" ? "bank-conflict" : "uncoalesced";
        found.push_back(std::move(p));
    }
    panels_.own_problems("Omniprobe: memory accesses", "omniprobe", std::move(found));
    const std::string dir = project_state(root, "gpu");
    (void)fs_mkdirs(dir, &err);  // (what is made in it says if this failed)
    const std::string md_path = dir + "/memory-accesses.md";
    const std::string md = omniprobe_report(r, root);
    if (!fs_write(md_path, md, &err)) return status_.notify("Could not write " + md_path + ": " + err, 1);
    if (!panels_.open_report(md_path, &md)) return;
    if (r.dispatches.empty()) return status_.notify("Omniprobe instrumented no kernel: build the program with its pass plugin (libAMDGCNSubmitAddressMessages-rocm.so) and -g", 1);
    size_t lds = 0;
    for (const OpFinding& f : r.findings) lds += f.a.space == "lds";
    const size_t global = r.findings.size() - lds;
    status_.notify("Omniprobe: " + std::to_string(r.dispatches.size()) + (r.dispatches.size() == 1 ? " dispatch" : " dispatches") + " checked; " +
           (r.findings.empty() ? std::string("every access coalesced, no bank conflicts")
                               : std::to_string(global) + (global == 1 ? " access" : " accesses") + " not coalesced, " + std::to_string(lds) + (lds == 1 ? " LDS access" : " LDS accesses") +
                                     " with bank conflicts"));
}

}  // namespace blit

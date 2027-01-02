// "Check the GPU kernels' memory accesses (Omniprobe)…" (omniprobe.hpp):
// the program run under omniprobe's memory analysis as a task, and as it
// ends its findings (accesses not coalesced, LDS bank conflicts) put in the
// Problems tab at their lines and its report opened. "Open an Omniprobe
// report…" reads one written before (its JSON).
#include <string>
#include <vector>

#include "appomniprobe.hpp"
#include "buildscan.hpp"
#include "fsio.hpp"
#include "lsp.hpp"
#include "missing.hpp"
#include "omniprobe.hpp"
#include "toolreport.hpp"

namespace blit {

namespace {

constexpr MeasureTool kOmniprobe = {
    .name = "Omniprobe",
    .ask = "Check its GPU kernels' memory accesses (the program and its arguments; built with Omniprobe's pass plugin)",
    .here_only = "Omniprobe runs on this machine: the project is on another",
    .running = "Checking the GPU kernels' memory accesses with Omniprobe",
    .wrote = "report",
    .open = "Open an Omniprobe report (its JSON)",
    .folder = "gpu",
    .file = "omniprobe.json",
    .page = "memory-accesses.md",
    .command = [](const std::string& out, const std::string& program) { return "omniprobe -i -a MemoryAnalysis -t json -o " + out + " -- " + program; },
};

}  // namespace

OmniprobeFeature::OmniprobeFeature(PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build)
    : panels_(panels), status_(status), tool_(std::make_unique<ToolReport>(kOmniprobe, panels, status, workspace, build, [this](const std::string& path) { open(path); })) {}
OmniprobeFeature::~OmniprobeFeature() = default;

void OmniprobeFeature::check() {
    if (Lsp::find_program("omniprobe").empty())
        return status_.notify("Checking the GPU's memory accesses: " + not_installed("omniprobe", "") + " (github.com/AMDResearch/omniprobe, for AMD GPUs)", 1);
    tool_->start();
}

void OmniprobeFeature::ended(const std::string& dir, const std::string& name, int status) { tool_->ended(dir, name, status); }

void OmniprobeFeature::open_pick() { tool_->open_pick(); }

void OmniprobeFeature::open(const std::string& path) {
    std::string text;
    if (!fs_read(path, &text)) return status_.notify("Could not read " + path, 1);
    const OpReport r = omniprobe_read(text);
    if (!r.error.empty()) return status_.notify("Omniprobe: " + r.error, 1);
    // The findings, as problems at their lines (warnings: it runs, slower).
    std::vector<BuildProblem> found;
    for (const OpFinding& f : r.findings) {
        BuildProblem p;
        p.path = f.a.file, p.line = f.a.line, p.col = f.a.col, p.severity = 2, p.message = f.message;
        p.code = f.a.space == "lds" ? "bank-conflict" : "uncoalesced";
        found.push_back(std::move(p));
    }
    panels_.own_problems("Omniprobe: memory accesses", "omniprobe", std::move(found));
    if (!tool_->show(path, [&r](const std::string& root) { return omniprobe_report(r, root); })) return;
    if (r.dispatches.empty()) return status_.notify("Omniprobe instrumented no kernel: build the program with its pass plugin (libAMDGCNSubmitAddressMessages-rocm.so) and -g, and with ROCm 7 (it does not see the queues of ROCm 10's HIP)", 1);
    size_t lds = 0;
    for (const OpFinding& f : r.findings) lds += f.a.space == "lds";
    const size_t global = r.findings.size() - lds;
    status_.notify("Omniprobe: " + std::to_string(r.dispatches.size()) + (r.dispatches.size() == 1 ? " dispatch" : " dispatches") + " checked; " +
           (r.findings.empty() ? std::string(r.unplaced || r.mixed ? "every access it could place coalesced, no bank conflicts" : "every access coalesced, no bank conflicts")
                               : std::to_string(global) + (global == 1 ? " access" : " accesses") + " not coalesced, " + std::to_string(lds) + (lds == 1 ? " LDS access" : " LDS accesses") +
                                     " with bank conflicts") +
           (r.unplaced ? ". Some of the program's accesses have no line and are left out: build it with -g" : ""));
}

}  // namespace blit

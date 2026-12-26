// "Profile the Profile tab's program with Coz (causal profiling)…" (coz.hpp):
// the program (with its arguments) run under `coz run` as a task, in its
// folder, and as it ends its causal profile read and shown as a report:
// the lines that would speed the program up most if made faster. "Open a
// Coz profile…" shows one made before (profile.coz or profile.jsonl).
#include <cstdio>
#include <string>

#include "appcoz.hpp"
#include "coz.hpp"
#include "fsio.hpp"
#include "lsp.hpp"
#include "missing.hpp"
#include "toolreport.hpp"

namespace blit {

namespace {

constexpr MeasureTool kCoz = {
    .name = "Coz",
    .ask = "Profile with Coz (the program and its arguments; it marks progress with COZ_PROGRESS)",
    .here_only = "Causal profiling runs on this machine: the project is on another",
    .running = "Profiling with Coz: each line is slowed in turn to see what speeding it up would do; the longer it runs, the surer the result",
    .wrote = "profile",
    .open = "Open a Coz profile",
    .folder = "profile",
    .file = "profile.jsonl",
    .page = "causal-profile.md",
    .command = [](const std::string& out, const std::string& program) { return "coz run --legacy-format -o " + out + " --- " + program; },
};

}  // namespace

CozFeature::CozFeature(PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build)
    : status_(status), tool_(std::make_unique<ToolReport>(kCoz, panels, status, workspace, build, [this](const std::string& path) { open(path); })) {}
CozFeature::~CozFeature() = default;

void CozFeature::profile() {
    if (Lsp::find_program("coz").empty()) return status_.notify("Causal profiling needs Coz (github.com/plasma-umass/coz): " + not_installed("coz", ""), 1);
    tool_->start();
}

void CozFeature::ended(const std::string& dir, const std::string& name, int status) { tool_->ended(dir, name, status); }

void CozFeature::open_pick() { tool_->open_pick(); }

void CozFeature::open(const std::string& path) {
    std::string text;
    if (!fs_read(path, &text)) return status_.notify("Could not read " + path, 1);
    const CozProfile p = coz_read(text);
    if (!p.error.empty()) return status_.notify("Coz: " + p.error, 1);
    if (!tool_->show(path, [&p](const std::string& root) { return coz_report(p, "Causal profile", root); })) return;
    const CozLine& top = p.lines.front();
    char imp[32];
    std::snprintf(imp, sizeof imp, "%.0f%%", top.impact * 100);
    if (top.impact <= 0.005) return status_.notify("Causal profile: " + std::to_string(p.lines.size()) + (p.lines.size() == 1 ? " line" : " lines") + " measured; none speeds the program up when made faster");
    status_.notify("Causal profile: " + std::to_string(p.lines.size()) + (p.lines.size() == 1 ? " line" : " lines") + " measured; optimize " + top.where + " first (impact " + imp + ")");
}

}  // namespace blit

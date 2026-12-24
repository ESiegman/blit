// "Check the file's GPU kernels": what gpuflow.hpp finds in the code of an
// ISA tab's kernels (threads that part, barriers some of them never reach,
// the lines that need too many registers) listed as problems, and again each
// time the file is saved. The marks it leaves in the tab and after the
// file's lines are appisa.cpp's, there without being asked for.
#include <algorithm>
#include <string>
#include <vector>

#include "appasm.hpp"
#include "asmtab.hpp"
#include "buildscan.hpp"
#include "doc.hpp"
#include "strutil.hpp"

namespace blit {

void AsmFeature::kernels_check() {
    Doc* d = docs_.front_doc();
    if (!d) return;
    if (!d->asmv || !d->asmv->vendor) {
        if (d->asmv) d = docs_.find_doc(d->asmv->source);
        if (!d || d->ed.path.empty() || d->term) return status_.notify("No file of GPU kernels in front, nor the GPU code of one", 1);
        const u64 tab = docs_.front_doc() == d ? tab_beside(AsmKind::kAssembly, nullptr, 0) : 0;
        d = docs_.find_doc(tab);
        if (!d || !d->asmv) return;
    }
    d->asmv->check = AsmTab::kAsked;
    if (!d->asmv->asking) kernels_said(*d);
}

void AsmFeature::kernels_said(Doc& d) {
    AsmTab& t = *d.asmv;
    const bool asked = t.check == AsmTab::kAsked, listed = t.check == AsmTab::kListed;
    const std::string& whose = t.program.empty() ? t.path : t.program;
    const std::string name(path_base(whose));
    if (!t.vendor->flow) {
        std::string those;
        for (const GpuVendor* const v : gpu_vendors())
            if (v->flow) those += (those.empty() ? "" : ", ") + v->name;
        t.check = AsmTab::kNoCheck;
        return status_.notify(t.vendor->forms[t.form] + " is not code of the GPU itself, so its registers and branches are not known. Kernels are checked in the code of: " + those, 1);
    }
    std::vector<BuildProblem> found;
    size_t nowhere = 0;
    for (const GpuFinding& g : t.checked.findings) {
        if (!g.place.line) {
            ++nowhere;
            continue;
        }
        BuildProblem p;
        p.path = g.place.file.empty() ? t.path : g.place.file, p.line = g.place.line;
        p.severity = g.kind == GpuFinding::kBarrier && g.sure ? 1 : 2;
        p.code = g.kind == GpuFinding::kBarrier ? "barrier" : g.kind == GpuFinding::kSpill ? "spill" : "divergent";
        p.message = g.text;
        if (const std::string in = demangle_names(g.function); g.text.find(in) == std::string::npos) p.message = in + ": " + p.message;
        for (const GpuFinding::Note& n : g.notes)
            if (n.place.line) p.notes.push_back({n.place.file.empty() ? t.path : n.place.file, n.place.line, 0, n.text});
        found.push_back(std::move(p));
    }
    const bool any = !found.empty();
    if (any || listed) panels_.own_problems("GPU kernels: " + name, "GPU kernels", std::move(found));
    t.check = any ? AsmTab::kListed : AsmTab::kClean;
    if (!asked) return;
    std::string said, those;
    if (nowhere) said = std::to_string(nowhere) + " found in code that names no source line (compiled without -g): ]w goes through them in its tab. ";
    if (!t.checked.unfollowed.empty()) {
        said += std::to_string(t.checked.unfollowed.size()) + (t.checked.unfollowed.size() == 1 ? " kernel was" : " kernels were") + " not checked: compiled without optimization, all variables are in memory, where they are not followed. Compile with -O1 or more.";
        for (const std::string& k : t.checked.unfollowed) those += "\n" + k;
    } else if (!any && !nowhere) {
        said = "Nothing found in the kernels of " + name + ": no thread parts from the others, no barrier can be missed, no register is kept in memory";
    }
    if (!said.empty()) status_.notify(said, t.checked.unfollowed.empty() ? 0 : 1, those.empty() ? std::string() : said + those);
}

// The next of what was found (or the one before), in the tab's own order.
bool AsmFeature::kernels_checked_key(int by) {
    Doc& d = *docs_.front_doc();
    std::vector<u64> rows;
    for (const GpuFinding& g : d.asmv->checked.findings)
        if (g.row < d.ed.buf.line_count()) rows.push_back(g.row);
    if (rows.empty()) return status_.notify("Nothing found in these kernels"), true;
    std::ranges::sort(rows);
    const u64 at = d.ed.buf.line_of(d.ed.cursor());
    u64 to = by > 0 ? rows.front() : rows.back();
    if (by > 0) {
        if (const auto next = std::ranges::upper_bound(rows, at); next != rows.end()) to = *next;
    } else if (const auto next = std::ranges::lower_bound(rows, at); next != rows.begin()) {
        to = *std::prev(next);
    }
    input_.remember_place();
    d.ed.move_to(d.ed.buf.line_start(to), false);
    docs_.cursor_shown();
    for (const GpuFinding& g : d.asmv->checked.findings)
        if (g.row == to) {
            status_.notify(g.text, 0, g.text);
            break;
        }
    status_.redraw();
    return true;
}

}  // namespace blit

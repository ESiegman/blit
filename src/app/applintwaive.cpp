// "Waive the Verilator warning…" (lintwaive.hpp): the warning picked in
// Problems (or on the cursor's line) waived, with the reason asked for,
// in the source, around its line, or in the project's waiver file (a .vlt of its own, else
// verilator_waivers.vlt at its root, to give Verilator with the sources).

#include <memory>

#include "appaccepted.hpp"
#include "appfpgamsg.hpp"
#include "buildscan.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "lintwaive.hpp"
#include "remote.hpp"

namespace blit {

void FpgaMsgFeature::lint_waive() {
    const BuildProblem* p = problem_here(false);
    if (!p || p->path.empty()) return status_.notify("No Verilator warning here: pick one in Problems, or put the cursor on its line", 1);
    const std::string path = p->path, code = p->code;
    if (code == "cdc") return status_.notify("\"Waive the clock-domain problem\xE2\x80\xA6\" waives this one", 1);
    const u32 line = p->line;
    if (is_remote(path)) return status_.notify("Waivers are written in this machine's files", 1);
    status_.choose("Waive " + code + " at " + path.substr(path.rfind('/') + 1) + ":" + std::to_string(line),
                   {"In the source: lint_off and lint_on around the line", "In the waiver file (.vlt)"}, [this, path, code, line](int i) {
        if (i != 0 && i != 1) return;
        accepted_ask(status_, "Why is " + code + " accepted here?", [this, path, code, line, i](const std::string& reason, const std::string& until) {
            if (i == 0) lint_waive_source(path, code, line, reason, until);
            else lint_waive_file(path, code, line, reason, until);
        });
    });
}

void FpgaMsgFeature::lint_waive_source(const std::string& path, const std::string& code, u32 line, const std::string& reason, const std::string& until) {
    if (!docs_.open_file(path.c_str()) || !docs_.front_doc() || docs_.vendor_refuse(*docs_.front_doc())) return;
    Editor& ed = docs_.front_doc()->ed;
    if (line == 0 || line > ed.buf.line_count()) return;
    const std::string text = ed.buf.text(0, ed.buf.size());
    const LintAround a = lint_waive_around(text, line, code, reason, until);
    const u64 start = ed.buf.line_start(line - 1);
    const u64 next = line < ed.buf.line_count() ? ed.buf.line_start(line) : ed.buf.size();
    // (After first, so that the line's start stays where it is.)
    ed.replace(next, next, (next == ed.buf.size() && (next == 0 || text.back() != '\n') ? "\n" : "") + a.after);
    ed.replace(start, start, a.before);
    status_.notify(code + " waived around line " + std::to_string(line) + " (save the file)");
}

void FpgaMsgFeature::lint_waive_file(const std::string& path, const std::string& code, u32 line, const std::string& reason, const std::string& until) {
    const std::string root = workspace_.build_root().empty() ? parent_of(path) : workspace_.build_root();
    std::string vlt;
    for (const std::string& f : files_under(root, {".vlt"}, 3, 20))
        if (vlt.empty()) vlt = f;
    if (vlt.empty()) vlt = root + "/verilator_waivers.vlt";
    std::string had, err;
    fs_read(vlt, &had, 4u << 20);
    const std::string rel = path.starts_with(root + "/") ? path.substr(root.size() + 1) : path.substr(path.rfind('/') + 1);
    const std::string now = lint_waive_vlt(had, code, rel, line, reason, until);
    if (now == had) return status_.notify(vlt.substr(vlt.rfind('/') + 1) + " waives it already");
    if (!fs_write(vlt, now, &err)) return status_.notify("Could not write " + vlt + ": " + err, 1);
    session_.reload_changed();
    status_.notify(code + " at " + rel + ":" + std::to_string(line) + " waived in " + vlt.substr(root.size() + 1) + (had.empty() ? " (new: give it to Verilator with the sources)" : ""));
}

}  // namespace blit

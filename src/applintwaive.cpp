// "Waive the Verilator warning…" (lintwaive.hpp): the warning picked in
// Problems (or on the cursor's line) waived in the source, around its
// line, or in the project's waiver file (a .vlt of its own, else
// verilator_waivers.vlt at its root, to give Verilator with the sources).

#include <memory>

#include "app.hpp"
#include "fsio.hpp"
#include "lintwaive.hpp"

namespace blit {

void App::lint_waive() {
    const BuildProblem* p = fpga_problem_here();
    if (!p || p->code.empty() || p->path.empty()) return notify("No Verilator warning here: pick one in Problems, or put the cursor on its line", 1);
    const std::string path = p->path, code = p->code;
    const u32 line = p->line;
    if (is_remote(path)) return notify("Waivers are written in this machine's files", 1);
    find_choose_item("Waive " + code + " at " + path.substr(path.rfind('/') + 1) + ":" + std::to_string(line),
                     {"In the source: lint_off and lint_on around the line", "In the waiver file (.vlt)"}, [this, path, code, line](int i) {
        if (i == 0) {
            if (!open_path(path.c_str()) || !pane_->doc) return;
            Editor& ed = pane_->doc->ed;
            if (line == 0 || line > ed.buf.line_count()) return;
            const std::string text = ed.buf.text(0, ed.buf.size());
            const LintAround a = lint_waive_around(text, line, code);
            const u64 start = ed.buf.line_start(line - 1);
            const u64 next = line < ed.buf.line_count() ? ed.buf.line_start(line) : ed.buf.size();
            // (After first, so that the line's start stays where it is.)
            ed.replace(next, next, (next == ed.buf.size() && (next == 0 || text.back() != '\n') ? "\n" : "") + a.after);
            ed.replace(start, start, a.before);
            return notify(code + " waived around line " + std::to_string(line) + " (save the file)");
        }
        if (i != 1) return;
        const std::string root = build_root().empty() ? parent_of(path) : build_root();
        std::string vlt;
        for (const std::string& f : files_under(root, {".vlt"}, 3, 20))
            if (vlt.empty()) vlt = f;
        if (vlt.empty()) vlt = root + "/verilator_waivers.vlt";
        std::string had, err;
        fs_read(vlt, &had, 4u << 20);
        const std::string rel = path.starts_with(root + "/") ? path.substr(root.size() + 1) : path.substr(path.rfind('/') + 1);
        const std::string now = lint_waive_vlt(had, code, rel, line);
        if (now == had) return notify(vlt.substr(vlt.rfind('/') + 1) + " waives it already");
        if (!fs_write(vlt, now, &err)) return notify("Could not write " + vlt + ": " + err, 1);
        reload_changed();
        notify(code + " at " + rel + ":" + std::to_string(line) + " waived in " + vlt.substr(root.size() + 1) + (had.empty() ? " (new: give it to Verilator with the sources)" : ""));
    });
}

}  // namespace blit

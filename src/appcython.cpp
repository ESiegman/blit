// "Annotate the Cython file (cython -a)" (cython.hpp): the .pyx (or a .py
// in Cython's pure Python mode) in front annotated into blit's cache, each
// line that calls into Python a problem at that line (its score said),
// and a page of them, the worst first.

#include <functional>

#include "app.hpp"
#include "buildscan.hpp"
#include "cython.hpp"
#include "fsio.hpp"

namespace blit {

void App::cython_annotate() {
    if (!pane_ || !pane_->doc || pane_->doc->ed.path.empty()) return notify("Annotate: a Cython file (.pyx) in front", 1);
    const std::string path = full_path(pane_->doc->ed.path);
    if (!path.ends_with(".pyx") && !path.ends_with(".py")) return notify("Annotate: a Cython file (.pyx, or a .py in pure Python mode) in front", 1);
    if (is_remote(path)) return notify("Cython is annotated here, on this machine's files", 1);
    std::string text;
    fs_read(path, &text, 16u << 20);
    const std::string dir = cache_dir() + "/cython/" + std::to_string(std::hash<std::string>{}(path));
    std::string err;
    (void)fs_mkdirs(dir, &err);  // (what is made in it says if this failed)
    const std::string name = path.substr(path.rfind('/') + 1), stem = name.substr(0, name.rfind('.'));
    const std::string out_c = dir + "/" + stem + ".c", html = dir + "/" + stem + ".html";
    if (!fs_write(html, "", &err)) return notify("Cannot write " + html + ": " + err, 1);
    notify("Annotating " + name + " (cython -a)\xE2\x80\xA6");
    host_run({}, {"sh", "-c", cython_command(path, text, out_c)}, parent_of(path), [this, path, name, html](int code, const std::string& out, const std::string& errs) {
        unnotify("Annotating " + name + " (cython -a)\xE2\x80\xA6");
        std::string page;
        fs_read(html, &page, 64u << 20);
        if (page.empty()) {
            std::string why = errs.empty() ? out : errs;
            while (!why.empty() && (why.back() == '\n' || why.back() == '\r')) why.pop_back();
            if (code == 127) return notify("Cython is not installed: pip install cython (in the project's environment)", 1);
            return notify("cython -a failed" + (why.empty() ? std::string() : ": " + why.substr(why.rfind('\n') == std::string::npos ? 0 : why.rfind('\n') + 1)), 1);
        }
        const std::vector<CythonLine> lines = cython_annotation(page);
        std::vector<BuildProblem> problems;
        u32 worst = 0;
        for (const CythonLine& l : lines) {
            if (l.score <= 0) continue;
            BuildProblem b;
            b.path = path, b.line = l.line, b.severity = 2;
            b.message = "calls into Python (score " + std::to_string(l.score) + ")";
            b.code = "cython";
            problems.push_back(std::move(b));
            worst = std::max<u32>(worst, static_cast<u32>(l.score));
        }
        const size_t n = problems.size();
        if (!cython_problems_) cython_problems_ = next_doc_id_++;
        build_crashes(cython_problems_, "Cython", std::move(problems));
        docs_open("Cython: " + name, cython_markdown(lines, name, path));
        notify(n == 0 ? name + ": every line is C" : name + ": " + std::to_string(n) + (n == 1 ? " line calls" : " lines call") + " into Python (the worst scores " + std::to_string(worst) + ")");
    });
}

}  // namespace blit

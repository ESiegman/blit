// "Show the Python import graph" (pyimportgraph.hpp): the project's modules
// and the imports between them, its cycles, and its import-linter
// contracts kept or broken (the imports that break one in Problems); and
// "Try a regular expression (Python's re)…" (regextest.hpp) on the
// selection, else the file in front.

#include <memory>

#include "app.hpp"
#include "archmodel.hpp"
#include "buildscan.hpp"
#include "fsio.hpp"
#include "pyimportgraph.hpp"
#include "pyimports.hpp"
#include "regextest.hpp"

namespace blit {

void App::py_imports_show() {
    const std::string* rootp = panel_root();
    if (!rootp || is_remote(*rootp)) return notify("The Python import graph: a project folder on this machine", 1);
    const std::string root = *rootp;
    std::vector<ArchFile> files = arch_files(root);
    std::erase_if(files, [](const ArchFile& f) { return !f.path.ends_with(".py"); });
    if (files.empty()) return notify("No Python file in the project", 1);
    std::vector<PyImport> imports;
    for (const ArchDep& d : arch_deps(files)) {
        PyImport i;
        i.from = python_module_name(root, root + "/" + d.from);
        i.to = python_module_name(root, root + "/" + d.to);
        if (i.from.empty() || i.to.empty() || i.from == i.to) continue;
        i.path = d.from, i.line = d.line, i.why = d.why;
        imports.push_back(std::move(i));
    }
    std::vector<PyContract> contracts;
    std::string cfg;
    for (const char* name : {".importlinter", "setup.cfg", "pyproject.toml"}) {
        cfg.clear();
        if (!fs_read(root + "/" + name, &cfg, 4u << 20)) continue;
        for (PyContract& c : py_contracts(cfg, std::string_view(name) == "pyproject.toml")) contracts.push_back(std::move(c));
    }
    // (Whole module names, else packages to fewer levels till it can be drawn.)
    int depth = 0;
    PyGraph g = py_graph(imports, depth, contracts);
    for (int d = 3; g.modules.size() > 40 && d >= 1; --d) g = py_graph(imports, depth = d, contracts);
    std::vector<BuildProblem> problems;
    for (const auto& [name, i] : g.broken) {
        BuildProblem b;
        b.path = root + "/" + i.path, b.line = i.line, b.severity = 1;
        b.message = i.from + " imports " + i.to + ", which the contract \"" + name + "\" forbids";
        b.code = "import-linter";
        problems.push_back(std::move(b));
    }
    if (!py_imports_problems_) py_imports_problems_ = next_doc_id_++;
    build_crashes(py_imports_problems_, "Import contracts", std::move(problems));
    arch_report("python-imports", py_graph_markdown(g, contracts, depth, root));
    std::string say = std::to_string(g.modules.size()) + " Python modules, " + std::to_string(g.cycles.size()) + (g.cycles.size() == 1 ? " import cycle" : " import cycles");
    if (!contracts.empty()) say += ", " + std::to_string(g.broken.size()) + (g.broken.size() == 1 ? " import breaks a contract" : " imports break contracts");
    notify(say);
}

void App::regex_test() {
    if (!pane_ || !pane_->doc) return notify("A regular expression: a file in front to try it on", 1);
    find_choose(kFindInput, "Regular expression (Python's re)", regex_last_, [this](const std::string& pattern) {
        if (pattern.empty() || !pane_ || !pane_->doc) return;
        regex_last_ = pattern;
        const Editor& ed = pane_->doc->ed;
        const bool sel = ed.has_selection();
        const u64 from = sel ? ed.sel_min() : 0, n = std::min<u64>(sel ? ed.sel_max() - ed.sel_min() : ed.buf.size(), 8u << 20);
        auto text = std::make_shared<std::string>(ed.buf.text(from, n));
        const u32 first = static_cast<u32>(ed.buf.line_of(from)) + 1;
        const std::string path = ed.path.empty() || is_remote(full_path(ed.path)) ? std::string() : full_path(ed.path);
        const std::string dir = cache_dir() + "/regex";
        std::string err;
        if (!fs_mkdirs(dir, &err) || !fs_write(dir + "/pattern", pattern, &err) || !fs_write(dir + "/text", *text, &err) || !fs_write(dir + "/run.py", regex_script(), &err))
            return notify("Could not write " + dir + ": " + err, 1);
        const std::string here = panel_root() && !is_remote(*panel_root()) ? *panel_root() : dir;
        std::string py = "python3";
        if (const auto f = py_known(here); f && !f->command.empty() && f->missing.empty()) py = f->command;
        host_run({}, {"sh", "-c", py + " run.py pattern text"}, dir, [this, pattern, text, path, first, sel](int code, const std::string& out, const std::string& errs) {
            if (code != 0) {
                if (code == 127) return notify("Python is not installed here (the regular expression is tried with Python's re)", 1);
                std::string why = errs;
                while (!why.empty() && why.back() == '\n') why.pop_back();
                return notify("Python failed: " + why.substr(why.rfind('\n') == std::string::npos ? 0 : why.rfind('\n') + 1), 1);
            }
            const PyReRun r = regex_parse(out);
            docs_open("Regex: " + (pattern.size() > 40 ? pattern.substr(0, 40) + "\xE2\x80\xA6" : pattern), regex_markdown(r, pattern, *text, path, first));
            if (!r.error.empty()) return notify("The regular expression does not compile: " + r.error, 1);
            notify(std::to_string(r.matches.size()) + (r.more ? "+" : "") + (r.matches.size() == 1 ? " match" : " matches") + (sel ? " in the selection" : ""));
        });
    });
}

}  // namespace blit

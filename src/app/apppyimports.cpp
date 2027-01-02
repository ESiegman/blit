// "Show the Python import graph" (pyimportgraph.hpp): the project's modules
// and the imports between them, its cycles, and its import-linter
// contracts kept or broken (the imports that break one in Problems); and
// "Try a regular expression (Python's re)…" (regextest.hpp) on the
// selection, else the file in front.

#include <memory>
#include <utility>

#include "apppyimports.hpp"
#include "archmodel.hpp"
#include "buildscan.hpp"
#include "fsio.hpp"
#include "missing.hpp"
#include "pyimportgraph.hpp"
#include "pyimports.hpp"
#include "regextest.hpp"
#include "remote.hpp"

namespace blit {

static constexpr const char* kReading = "Reading the project's Python files\xE2\x80\xA6";

void PyImportsFeature::show() {
    const std::string* rootp = workspace_.open_folder();
    if (!rootp || is_remote(*rootp)) return status_.notify("The Python import graph: a project folder on this machine", 1);
    const std::string root = *rootp;
    if (std::exchange(drawing_, true)) return;
    status_.notify(kReading);
    tasks_.job([this, root](std::stop_token stop) -> std::function<void()> {
        const std::vector<ArchFile> files = arch_python_files(root, stop);
        if (files.empty())
            return [this] {
                drawing_ = false;
                status_.unnotify(kReading);
                status_.notify("No Python file in the project", 1);
            };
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
        std::string say = std::to_string(g.modules.size()) + " Python modules, " + std::to_string(g.cycles.size()) + (g.cycles.size() == 1 ? " import cycle" : " import cycles");
        if (!contracts.empty()) say += ", " + std::to_string(g.broken.size()) + (g.broken.size() == 1 ? " import breaks a contract" : " imports break contracts") + (g.accepted.empty() ? "" : ", " + std::to_string(g.accepted.size()) + " accepted");
        return [this, page = py_graph_page(g, contracts, depth, root), problems = std::move(problems), say]() mutable {
            drawing_ = false;
            status_.unnotify(kReading);
            panels_.problems(&problems_, "Import contracts", std::move(problems));
            panels_.open_diagram(std::move(page));
            status_.notify(say);
        };
    });
}

void PyImportsFeature::regex_test() {
    if (!docs_.front_id()) return status_.notify("A regular expression: a file in front to try it on", 1);
    status_.ask("Regular expression (Python's re)", regex_last_, [this](const std::string& pattern) -> std::string {
        if (pattern.empty() || !docs_.front_id()) return {};
        regex_last_ = pattern;
        bool sel = false;
        u64 from_line = 0;
        auto text = std::make_shared<std::string>(docs_.front_chosen(kRegexText + 1, &from_line, &sel));
        const bool cut = text->size() > kRegexText;
        while (text->size() > kRegexText || (cut && !text->empty() && (static_cast<unsigned char>(text->back()) & 0xC0) == 0x80)) text->pop_back();  // (whole characters)
        if (cut && !text->empty() && static_cast<unsigned char>(text->back()) >= 0xC0) text->pop_back();
        const u32 first = static_cast<u32>(from_line) + 1;
        const std::string front = docs_.front_path();
        const std::string path = is_remote(front) ? std::string() : front;
        const std::string dir = cache_dir() + "/regex";
        std::string err;
        if (!fs_mkdirs(dir, &err) || !fs_write(dir + "/pattern", pattern, &err) || !fs_write(dir + "/text", *text, &err) || !fs_write(dir + "/run.py", regex_script(), &err))
            return status_.notify("Could not write " + dir + ": " + err, 1), std::string();
        const AskRefuse refuse = status_.ask_again();
        const std::string here = workspace_.open_folder() && !is_remote(*workspace_.open_folder()) ? *workspace_.open_folder() : dir;
        std::string py = "python3";
        if (const std::string known = python_.python_for(here); !known.empty()) py = known;
        tasks_.host_run({}, {"sh", "-c", py + " run.py pattern text"}, dir, [this, refuse, pattern, text, path, first, sel, cut](int code, const std::string& out, const std::string& errs) {
            if (code != 0) {
                if (code == 127) return status_.notify(not_installed("python3", "") + " (the regular expression is tried with Python's re)", 1);
                std::string why = errs;
                while (!why.empty() && why.back() == '\n') why.pop_back();
                return status_.notify("Python failed: " + why.substr(why.rfind('\n') == std::string::npos ? 0 : why.rfind('\n') + 1), 1);
            }
            const PyReRun r = regex_parse(out);
            if (!r.error.empty()) return refuse("The regular expression does not compile: " + r.error);
            panels_.open_page("Regex: " + (pattern.size() > 40 ? pattern.substr(0, 40) + "\xE2\x80\xA6" : pattern), regex_markdown(r, pattern, *text, path, first, cut));
            status_.notify(std::to_string(r.matches.size()) + (r.more ? "+" : "") + (r.matches.size() == 1 ? " match" : " matches") + (sel ? " in the selection" : "") + (cut ? ", in its first 8 MB" : ""));
        });
        return {};
    });
}

}  // namespace blit

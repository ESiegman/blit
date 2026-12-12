// "Run mutation testing (mutmut, mull)" and "Show a mutation report
// (Stryker, mull)" (mutation.hpp): mutmut on a Python project, or mull on
// the run configuration's program (built with mull's compiler plugin);
// then the changes no test noticed as problems where they are, and a page.
#include "app.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "mutation.hpp"

namespace blit {

namespace {

const char* kFindMutmut = "M=$(command -v mutmut 2>/dev/null || ls .venv/bin/mutmut venv/bin/mutmut 2>/dev/null | head -n 1); ";

}  // namespace

void App::mutation_show_report(const MutationReport& r, const std::string& root, const std::string& name) {
    std::vector<BuildProblem> problems;
    size_t alive = 0;
    const double score = mutation_score(r, &alive);
    for (const Mutant& m : r.mutants) {
        if (m.status != "Survived" && m.status != "NoCoverage") continue;
        BuildProblem b;
        b.path = m.file.starts_with("/") ? m.file : root + "/" + m.file;
        b.line = m.line, b.col = m.col;
        b.severity = m.status == "Survived" ? 2 : 3;
        b.message = (m.status == "Survived" ? "no test noticed this change: " : "no test runs this: changed to ") + (m.replacement.empty() ? m.mutator : m.replacement) +
                    (m.mutator.empty() || m.replacement.empty() ? "" : " (" + m.mutator + ")");
        b.code = r.tool.empty() ? "mutation" : r.tool;
        problems.push_back(std::move(b));
    }
    if (!mutation_problems_) mutation_problems_ = next_doc_id_++;
    build_crashes(mutation_problems_, "Mutation testing", std::move(problems));
    docs_open("Mutation testing: " + name, mutation_markdown(r, name));
    if (r.mutants.empty()) return notify("Mutation testing: no mutants (nothing changed, or no results)", 1);
    notify(std::format("{}: the tests caught {:.0f}% of {} changes; {} not noticed", name, score, r.mutants.size(), alive), alive ? 1 : 0);
}

void App::mutation_run() {
    const std::string root = build_root();
    if (root.empty() || is_remote(root)) return notify("Mutation testing runs on a project here, on this machine", 1);
    const std::string name = root.substr(root.rfind('/') + 1);
    const bool python = fs_kind(root + "/pyproject.toml") == 1 || fs_kind(root + "/setup.cfg") == 1 || fs_kind(root + "/setup.py") == 1;
    if (python) {
        // (mutmut writes its mutants and results into mutants/ of the project.)
        const std::string run = std::string(kFindMutmut) + "if [ -z \"$M\" ]; then echo 'mutmut is not installed: pip install mutmut (in the project'\\''s environment)'; exit 127; fi; \"$M\" run";
        const u64 term = build_command(root, run, "Mutation testing: " + name);
        ended_then_[term] = [this, root, name](int status) {
            if (status == 127) return notify("mutmut is not installed: pip install mutmut (in the project's environment)", 1);
            const std::string collect = std::string(kFindMutmut) +
                                        "find mutants -name '*.meta' 2>/dev/null | sort | while read -r f; do s=${f#mutants/}; echo \"== meta ${s%.meta}\"; cat \"$f\"; echo; done; "
                                        "echo '== stats'; cat mutants/mutmut-stats.json 2>/dev/null; echo; "
                                        "\"$M\" results 2>/dev/null | sed -n 's/^ *\\([^ :]*\\): survived$/\\1/p' | head -n 200 | while read -r k; do echo '== show'; \"$M\" show \"$k\" 2>/dev/null; done";
            ++mutation_busy_;
            host_run({}, {"sh", "-c", collect}, root, [this, root, name](int, const std::string& out, const std::string&) {
                --mutation_busy_;
                mutation_show_report(mutmut_collect(out), root, name);
            });
        };
        return;
    }
    build_when_ready([this, root, name] {
        const BuildTask* rc = run_config();
        if (!rc || rc->program.empty()) return notify("Mutation testing: a Python project (mutmut), or a run configuration whose program is a test built with mull's plugin (mull)", 1);
        const std::string program = rc->program, dir = cache_dir() + "/mull";
        std::string why;
        if (!fs_mkdirs(dir, &why) || !fs_write(dir + "/mull.json", "", &why)) return notify("Mutation testing: cannot write " + dir + "/mull.json: " + why, 1);
        const std::string run = "R=$(command -v mull-runner 2>/dev/null || ls /usr/bin/mull-runner-* /usr/local/bin/mull-runner-* /opt/homebrew/bin/mull-runner-* 2>/dev/null | tail -n 1); "
                                "if [ -z \"$R\" ]; then echo 'mull is not installed (its packages: github.com/mull-project/mull)'; exit 127; fi; \"$R\" --reporters Elements --reporters IDE --report-dir " +
                                sh_word(dir) + " --report-name mull --allow-surviving " + sh_word(program) + (rc->args.empty() ? std::string() : " " + rc->args);
        const u64 term = build_command(root, run, "Mutation testing (mull): " + program.substr(program.rfind('/') + 1));
        ended_then_[term] = [this, root, name, dir](int status) {
            if (status == 127) return notify("mull is not installed (its packages: github.com/mull-project/mull)", 1);
            std::string text, err;
            MutationReport r;
            if (!fs_read(dir + "/mull.json", &text, 64u << 20) || text.empty())
                return notify("mull wrote no report: was the program built with its plugin (clang -fpass-plugin=mull-ir-frontend-N)? Its terminal says", 1);
            if (!mutation_elements(text, &r, &err)) return notify("mull's report: " + err, 1);
            if (r.tool.empty()) r.tool = "mull";
            mutation_show_report(r, root, name);
        };
    });
}

void App::mutation_report_open() {
    std::string path;
    if (pane_ && pane_->doc && pane_->doc->ed.path.ends_with(".json")) path = full_path(pane_->doc->ed.path);
    const std::string root = build_root();
    if (path.empty() && !root.empty())
        for (const char* p : {"/reports/mutation/mutation.json", "/reports/mutation.json", "/reports/mutation/mutation-report.json"})
            if (fs_kind(root + p) == 1) {
                path = root + p;
                break;
            }
    if (path.empty()) return notify("No mutation report: a mutation-testing-elements JSON in front (Stryker's reports/mutation/mutation.json, mull's Elements report)", 1);
    std::string text, why;
    MutationReport r;
    if (!fs_read(path, &text, 64u << 20) || !mutation_elements(text, &r, &why)) return notify(path.substr(path.rfind('/') + 1) + ": " + (why.empty() ? "cannot be read" : why), 1);
    // Its files are named from its projectRoot, else from where it is.
    std::string base = root.empty() ? parent_of(path) : root;
    json::Doc d;
    if (d.parse(text) && d.root()["projectRoot"].is_string() && fs_kind(std::string(d.root()["projectRoot"].str())) == 2) base = std::string(d.root()["projectRoot"].str());
    mutation_show_report(r, base, path.substr(path.rfind('/') + 1));
}

}  // namespace blit

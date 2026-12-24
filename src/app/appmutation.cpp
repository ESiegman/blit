// "Run mutation testing (mutmut, mull)" and "Show a mutation report
// (Stryker, mull)" (mutation.hpp): mutmut on a Python project, or mull on
// the run configuration's program (built with mull's compiler plugin);
// then the changes no test noticed as problems where they are, and a page.
#include <format>

#include "appmutation.hpp"
#include "build.hpp"
#include "buildscan.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "json.hpp"
#include "mutation.hpp"

namespace blit {

namespace {

const char* kFindMutmut = "M=$(command -v mutmut 2>/dev/null || ls .venv/bin/mutmut venv/bin/mutmut 2>/dev/null | head -n 1); ";

}  // namespace

void MutationFeature::show_report(const MutationReport& r, const std::string& root, const std::string& name) {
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
    panels_.problems(&problems_, "Mutation testing", std::move(problems));
    panels_.open_page("Mutation testing: " + name, mutation_markdown(r, name));
    if (r.mutants.empty()) return status_.notify("Mutation testing: no mutants (nothing changed, or no results)", 1);
    status_.notify(std::format("{}: the tests caught {:.0f}% of {} changes; {} not noticed", name, score, r.mutants.size(), alive), alive ? 1 : 0);
}

void MutationFeature::run() {
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return status_.notify("Mutation testing runs on a project here, on this machine", 1);
    const std::string name = root.substr(root.rfind('/') + 1);
    const bool python = fs_kind(root + "/pyproject.toml") == 1 || fs_kind(root + "/setup.cfg") == 1 || fs_kind(root + "/setup.py") == 1;
    if (python) {
        // (mutmut writes its mutants and results into mutants/ of the project.)
        const std::string run = std::string(kFindMutmut) + "if [ -z \"$M\" ]; then echo 'mutmut is not installed: pip install mutmut (in the project'\\''s environment)'; exit 127; fi; \"$M\" run";
        tasks_.run_command(root, run, "Mutation testing: " + name, [this, root, name](int status) {
            if (status == TaskRunner::kClosed) return status_.notify("Mutation testing stopped: its terminal was closed", 1);
            if (status == 127) return status_.notify("mutmut is not installed: pip install mutmut (in the project's environment)", 1);
            const std::string collect = std::string(kFindMutmut) +
                                        "find mutants -name '*.meta' 2>/dev/null | sort | while read -r f; do s=${f#mutants/}; echo \"== meta ${s%.meta}\"; cat \"$f\"; echo; done; "
                                        "echo '== stats'; cat mutants/mutmut-stats.json 2>/dev/null; echo; "
                                        "\"$M\" results 2>/dev/null | sed -n 's/^ *\\([^ :]*\\): survived$/\\1/p' | head -n 200 | while read -r k; do echo '== show'; \"$M\" show \"$k\" 2>/dev/null; done";
            ++busy_;
            tasks_.host_run({}, {"sh", "-c", collect}, root, [this, root, name](int, const std::string& out, const std::string&) {
                --busy_;
                show_report(mutmut_collect(out), root, name);
            });
        });
        return;
    }
    build_.when_built([this, root, name] {
        const BuildTask* rc = build_.run_config();
        if (!rc || rc->program.empty()) return status_.notify("Mutation testing: a Python project (mutmut), or a run configuration whose program is a test built with mull's plugin (mull)", 1);
        if (!build_.run_config_trusted()) return;
        rc = build_.run_config();
        const std::string program = rc->program, dir = cache_dir() + "/mull";
        std::string why;
        if (!fs_mkdirs(dir, &why) || !fs_write(dir + "/mull.json", "", &why)) return status_.notify("Mutation testing: cannot write " + dir + "/mull.json: " + why, 1);
        const std::string run = "R=$(command -v mull-runner 2>/dev/null || ls /usr/bin/mull-runner-* /usr/local/bin/mull-runner-* /opt/homebrew/bin/mull-runner-* 2>/dev/null | tail -n 1); "
                                "if [ -z \"$R\" ]; then echo 'mull is not installed (its packages: github.com/mull-project/mull)'; exit 127; fi; \"$R\" --reporters Elements --reporters IDE --report-dir " +
                                sh_word(dir) + " --report-name mull --allow-surviving " + sh_word(program) + (rc->args.empty() ? std::string() : " " + rc->args);
        tasks_.run_command(root, run, "Mutation testing (mull): " + program.substr(program.rfind('/') + 1), [this, root, name, dir](int status) {
            if (status == TaskRunner::kClosed) return status_.notify("Mutation testing stopped: its terminal was closed", 1);
            if (status == 127) return status_.notify("mull is not installed (its packages: github.com/mull-project/mull)", 1);
            std::string text, err;
            MutationReport r;
            if (!fs_read(dir + "/mull.json", &text, 64u << 20) || text.empty())
                return status_.notify("mull wrote no report: was the program built with its plugin (clang -fpass-plugin=mull-ir-frontend-N)? Its terminal says", 1);
            if (!mutation_elements(text, &r, &err)) return status_.notify("mull's report: " + err, 1);
            if (r.tool.empty()) r.tool = "mull";
            show_report(r, root, name);
        });
    });
}

void MutationFeature::report_open() {
    std::string path;
    if (const std::string front = docs_.front_path(); front.ends_with(".json")) path = front;
    const std::string root = workspace_.build_root();
    if (path.empty() && !root.empty())
        for (const char* p : {"/reports/mutation/mutation.json", "/reports/mutation.json", "/reports/mutation/mutation-report.json"})
            if (fs_kind(root + p) == 1) {
                path = root + p;
                break;
            }
    if (path.empty()) return status_.notify("No mutation report: a mutation-testing-elements JSON in front (Stryker's reports/mutation/mutation.json, mull's Elements report)", 1);
    std::string text, why;
    MutationReport r;
    if (!fs_read(path, &text, 64u << 20) || !mutation_elements(text, &r, &why)) return status_.notify(path.substr(path.rfind('/') + 1) + ": " + (why.empty() ? "cannot be read" : why), 1);
    // Its files are named from its projectRoot, else from where it is.
    std::string base = root.empty() ? parent_of(path) : root;
    json::Doc d;
    if (d.parse(text) && d.root()["projectRoot"].is_string() && fs_kind(std::string(d.root()["projectRoot"].str())) == 2) base = std::string(d.root()["projectRoot"].str());
    show_report(r, base, path.substr(path.rfind('/') + 1));
}

}  // namespace blit

// "Profile the Profile tab's program with Coz (causal profiling)…" (coz.hpp):
// the program (with its arguments) run under `coz run` as a task, in its
// folder, and as it ends its causal profile read and shown as a report:
// the lines that would speed the program up most if made faster. "Open a
// Coz profile…" shows one made before (profile.coz or profile.jsonl).
#include <cstdio>
#include <string>

#include "appcoz.hpp"
#include "build.hpp"
#include "coz.hpp"
#include "fsio.hpp"
#include "lsp.hpp"
#include "missing.hpp"
#include "remote.hpp"

namespace blit {

namespace {

// The last Coz run: its folder, its name, and where its profile goes.
struct CozLast {
    std::string dir, name, out;
};
CozLast& coz_last() {
    static CozLast c;
    return c;
}

}  // namespace

void CozFeature::profile() {
    if (Lsp::find_program("coz").empty()) return status_.notify("Causal profiling needs Coz (github.com/plasma-umass/coz): " + not_installed("coz", ""), 1);
    // (The program the Debug tab runs, with its arguments; else the one the folder's build made.)
    std::string program, args, cwd;
    build_.debug_target(&program, &args, &cwd);
    if (program.empty() || program.starts_with("-m ")) program = build_.build_program(), args.clear(), cwd.clear();
    std::string start = program.empty() ? std::string() : sh_word(program);
    if (!args.empty()) start += " " + args;
    status_.ask("Profile with Coz (the program and its arguments; it marks progress with COZ_PROGRESS)", start, [this, cwd](const std::string& typed) {
        if (typed.find_first_not_of(" \t") == std::string::npos || !build_.run_config_trusted()) return;
        run(typed, cwd);
    });
}

void CozFeature::run(const std::string& command, const std::string& cwd) {
    const std::string* rootp = workspace_.open_folder();
    const std::string root = rootp ? *rootp : workspace_.default_workdir();
    if (is_remote(root)) return status_.notify("Causal profiling runs on this machine: the project is on another", 1);
    std::string dir = cwd;
    if (dir.empty()) {
        // (The program's folder, when it is named by its path.)
        std::string first = command.substr(0, command.find(' '));
        if (first.size() > 1 && (first.front() == '\'' || first.front() == '"')) first = first.substr(1, first.size() - 2);
        dir = first.find('/') != std::string::npos ? parent_of(first.front() == '/' ? first : root + "/" + first) : root;
    }
    std::string err;
    const std::string state = project_state(root, "profile");
    (void)fs_mkdirs(state, &err);  // (what is made in it says if this failed)
    const std::string out = state + "/profile.jsonl";
    // (Coz adds to a profile; each run starts its own.)
    const std::string cmd = "rm -f " + sh_word(out) + " && coz run --legacy-format -o " + sh_word(out) + " --- " + command;
    BuildTask t;
    t.name = "Coz: " + command.substr(0, 60);
    t.cmd = cmd;
    coz_last() = {dir, t.name, out};
    status_.notify("Profiling with Coz: each line is slowed in turn to see what speeding it up would do; the longer it runs, the surer the result");
    build_.run_task(dir, cmd, t);
}

// A run ended: a Coz run's profile read and shown.
void CozFeature::ended(const std::string& dir, const std::string& name, int status) {
    const CozLast& c = coz_last();
    if (c.out.empty() || dir != c.dir || name != c.name) return;
    if (fs_kind(c.out) != 1) return status_.notify("Coz wrote no profile" + std::string(status ? " (the run failed: see its output)" : ""), 1);
    open(c.out);
}

void CozFeature::open_pick() {
    const std::string* rootp = workspace_.open_folder();
    const std::string start = rootp ? project_state(*rootp, "profile") + "/" : std::string();
    status_.ask_file("Open a Coz profile", start, [this](const std::string& path) {
        if (!path.empty()) open(path);
    });
}

void CozFeature::open(const std::string& path) {
    std::string text, err;
    if (!fs_read(path, &text)) return status_.notify("Could not read " + path, 1);
    const CozProfile p = coz_read(text);
    if (!p.error.empty()) return status_.notify("Coz: " + p.error, 1);
    const std::string* rootp = workspace_.open_folder();
    const std::string root = rootp ? *rootp : parent_of(path);
    const std::string dir = project_state(root, "profile");
    (void)fs_mkdirs(dir, &err);  // (what is made in it says if this failed)
    const std::string md_path = dir + "/causal-profile.md";
    const std::string md = coz_report(p, "Causal profile", root);
    if (!fs_write(md_path, md, &err)) return status_.notify("Could not write " + md_path + ": " + err, 1);
    if (!panels_.open_report(md_path, &md)) return;
    const CozLine& top = p.lines.front();
    char imp[32];
    std::snprintf(imp, sizeof imp, "%.0f%%", top.impact * 100);
    if (top.impact <= 0.005) return status_.notify("Causal profile: " + std::to_string(p.lines.size()) + (p.lines.size() == 1 ? " line" : " lines") + " measured; none speeds the program up when made faster");
    status_.notify("Causal profile: " + std::to_string(p.lines.size()) + (p.lines.size() == 1 ? " line" : " lines") + " measured; optimize " + top.where + " first (impact " + imp + ")");
}

}  // namespace blit

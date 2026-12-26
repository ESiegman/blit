// A tool that measures a program by running it, and its report (toolreport.hpp).
#include "toolreport.hpp"

#include "build.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "shell.hpp"

namespace blit {

void ToolReport::start() {
    // (The program the Debug tab runs, with its arguments; else the one the folder's build made.)
    std::string program, args, cwd;
    build_.debug_target(&program, &args, &cwd);
    if (program.empty() || program.starts_with("-m ")) program = build_.build_program(), args.clear(), cwd.clear();
    std::string start = program.empty() ? std::string() : sh_word(program);
    if (!args.empty()) start += " " + args;
    status_.ask(tool_.ask, start, [this, cwd](const std::string& typed) {
        if (typed.find_first_not_of(" \t") == std::string::npos || !build_.run_config_trusted()) return;
        run(typed, cwd);
    });
}

void ToolReport::run(const std::string& command, const std::string& cwd) {
    const std::string* rootp = workspace_.open_folder();
    const std::string root = rootp ? *rootp : workspace_.default_workdir();
    if (is_remote(root)) return status_.notify(tool_.here_only, 1);
    const std::string dir = cwd.empty() ? sh_run_folder(command, root) : cwd;
    std::string err;
    const std::string state = project_state(root, tool_.folder);
    (void)fs_mkdirs(state, &err);  // (what is made in it says if this failed)
    const std::string out = state + "/" + tool_.file;
    BuildTask t;
    t.name = std::string(tool_.name) + ": " + command.substr(0, 60);
    t.cmd = "rm -f " + sh_word(out) + " && " + tool_.command(sh_word(out), command);  // (each run's file is its own: Coz adds to one)
    last_ = {dir, t.name, out};
    status_.notify(tool_.running);
    build_.run_task(dir, t.cmd, t);
}

void ToolReport::ended(const std::string& dir, const std::string& name, int status) {
    if (last_.out.empty() || dir != last_.dir || name != last_.name) return;
    if (fs_kind(last_.out) != 1) return status_.notify(std::string(tool_.name) + " wrote no " + tool_.wrote + (status ? " (the run failed: see its output)" : ""), 1);
    open_(last_.out);
}

void ToolReport::open_pick() {
    const std::string* rootp = workspace_.open_folder();
    const std::string start = rootp ? project_state(*rootp, tool_.folder) + "/" : std::string();
    status_.ask_file(tool_.open, start, [this](const std::string& path) {
        if (!path.empty()) open_(path);
    });
}

bool ToolReport::show(const std::string& path, const std::function<std::string(const std::string& root)>& report) {
    const std::string* rootp = workspace_.open_folder();
    const std::string root = rootp ? *rootp : parent_of(path), dir = project_state(root, tool_.folder);
    std::string err;
    (void)fs_mkdirs(dir, &err);  // (what is made in it says if this failed)
    const std::string page = dir + "/" + tool_.page, md = report(root);
    if (!fs_write(page, md, &err)) return status_.notify("Could not write " + page + ": " + err, 1), false;
    return panels_.open_report(page, &md);
}

}  // namespace blit

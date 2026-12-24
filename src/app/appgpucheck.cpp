// "Check a GPU program for memory errors and races…" (gpucheck.hpp): the
// program run, on the project's machine, under the checker of its GPU's
// vendor as a task; what it reports is read into the Problems tab as the
// run goes, as any build's or sanitizer's is (buildscan.hpp).
#include <string>
#include <vector>

#include "appgpucheck.hpp"
#include "build.hpp"
#include "gpucheck.hpp"
#include "gpukit.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "shell.hpp"

namespace blit {

void GpuCheckFeature::check() {
    std::string program, args, cwd;
    build_.debug_target(&program, &args, &cwd);
    if (program.empty() || program.starts_with("-m ")) program = build_.build_program(), args.clear(), cwd.clear();
    std::string host, there;
    if (split_remote(program, &host, &there)) program = there;
    std::string start = program.empty() ? std::string() : sh_word(program);
    if (!args.empty()) start += " " + args;
    status_.ask("Check a GPU program for memory errors and races (the program and its arguments)", start, [this, cwd](const std::string& typed) {
        if (typed.find_first_not_of(" \t") != std::string::npos && build_.run_config_trusted()) choose(typed, cwd);
    });
}

void GpuCheckFeature::choose(const std::string& command, const std::string& cwd) {
    const std::string* rootp = workspace_.open_folder();
    const std::string root = rootp ? *rootp : workspace_.default_workdir();
    std::string host, folder = root, there;
    if (split_remote(root, &host, &there)) folder = there;
    const std::vector<std::string> words = command_words(command);
    if (words.empty()) return;
    // (The program is found from where it is run, as a shell finds it.)
    std::string dir = cwd.empty() ? root : cwd, at = folder;
    if (std::string h; split_remote(dir, &h, &there)) at = there;
    else if (!cwd.empty()) at = cwd;
    const std::string script = "cd \"$0\" 2>/dev/null; p=$(command -v \"$1\" 2>/dev/null) || p=$1; set -- \"$p\"; " + gpu_check_probe();
    tasks_.host_run(host, {"/bin/sh", "-c", script, at, words[0]}, "/", [this, command, dir, host](int, const std::string& out, const std::string&) {
        std::string why;
        const std::vector<GpuCheckRow> rows = gpu_check_rows(out, machine_name(host), &why);
        if (rows.empty()) return status_.notify(why, 1);
        auto run = [this, rows, command, dir](int i) {
            if (i < 0 || static_cast<size_t>(i) >= rows.size()) return;
            const GpuCheckRow& r = rows[static_cast<size_t>(i)];
            BuildTask t;
            t.name = r.name + ": " + command.substr(0, 60);
            t.cmd = r.command + command;
            build_.run_task(dir, t.cmd, t);
        };
        if (rows.size() == 1) return run(0);
        std::vector<std::string> titles;
        for (const GpuCheckRow& r : rows) titles.push_back(r.title);
        status_.choose("Check for", titles, run);
    });
}

}  // namespace blit

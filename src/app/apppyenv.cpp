// "Check the Python environment": what the project's Python has that cannot
// work (pyenvcheck.hpp), on a page, each fault in Problems too; "Time a
// Python import…": -X importtime as a flame graph in the Profile tab
// (importtime.hpp); "Check the project's types": ty, mypy or pyright over the
// whole project (typecheck.hpp), its problems read by the Build tab. Each on
// the machine the project is on.
#include "apppyenv.hpp"

#include <cstdio>
#include <ctime>
#include <memory>

#include "amount.hpp"
#include "apppython.hpp"
#include "buildscan.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "importtime.hpp"
#include "profile.hpp"
#include "pyenvcheck.hpp"
#include "pyimports.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "typecheck.hpp"

namespace blit {

namespace {

// A path as its own machine names it, and that machine ("": this one).
std::string there_of(const std::string& path, std::string* host) {
    std::string there;
    host->clear();
    return split_remote(path, host, &there) ? there : path;
}

std::string last_line(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s.substr(s.rfind('\n') + 1);  // (npos + 1: all of it)
}

std::string whole(const std::string& path) { return path.empty() || is_remote(path) ? path : full_path(path); }

// The module an import's line names ("": it is none, or a relative one).
std::string imported_on(std::string line) {
    line.erase(0, std::min(line.find_first_not_of(" \t"), line.size()));
    const size_t skip = line.starts_with("import ") ? 7 : line.starts_with("from ") ? 5 : 0;
    if (!skip) return {};
    line.erase(0, std::min(line.find_first_not_of(' ', skip), line.size()));
    line.resize(std::min(line.find_first_of(" ,;#\t\r\n"), line.size()));
    return line.starts_with('.') ? std::string() : line;
}

}  // namespace

void PyEnvFeature::with_python(std::function<void(const PyFound&)> go) {
    std::string dir = workspace_.open_folder() ? *workspace_.open_folder() : workspace_.default_workdir();
    const std::string front = whole(docs_.front_path());
    if (front.ends_with(".py") || front.ends_with(".pyi") || front.ends_with(".ipynb") || front.ends_with(".toml"))
        if (const std::string near = parent_of(front); near.starts_with(dir + "/") || !workspace_.open_folder()) dir = near;
    const std::optional<PyFound> py = python_.python_known(dir);
    if (!py) {
        status_.notify("Looking for the project's Python\xE2\x80\xA6");
        return python_.python_when(dir, [this, dir, go = std::move(go)] {
            if (const std::optional<PyFound> found = python_.python_known(dir)) go(*found);
        });
    }
    go(*py);
}

void PyEnvFeature::run_script(const PyFound& py, const std::string& options, const char* script, const std::vector<std::string>& args, std::function<void(int, const std::string&, const std::string&)> done) {
    std::string host;
    const std::string root = there_of(py.root, &host);
    // (The interpreter itself: `uv run python` would first put right what is to be looked at.)
    const std::string python = !py.exe.empty() ? sh_word(py.exe) : !py.command.empty() ? py.command : "python3";
    std::vector<std::string> argv = {"sh", "-c", "exec " + python + " " + options + " -c \"$@\"", "sh", script};
    argv.insert(argv.end(), args.begin(), args.end());
    tasks_.host_run(host, std::move(argv), root, std::move(done), true);
}

void PyEnvFeature::check() {
    with_python([this](const PyFound& py) {
        if (!py.missing.empty()) return status_.notify(py.missing, 1);
        std::string host, other;
        const std::string root = there_of(py.root, &host), front = whole(docs_.front_path());
        const std::string prefix = host.empty() ? std::string() : remote_prefix(host);
        const std::string beside = there_of(parent_of(front), &other);
        const std::string said = "Checking the Python environment\xE2\x80\xA6";
        status_.notify(said);
        run_script(py, "-I", pyenv_script(), {root, front.ends_with(".py") && other == host ? beside : std::string()}, [this, said, root, prefix](int status, const std::string& out, const std::string& err) {
            status_.unnotify(said);
            PyEnvReport r;
            std::string why;
            if (!pyenv_read(out, root, &r, &why)) {
                if (status != 0 && !last_line(err).empty()) why = last_line(err);
                return status_.notify("The Python environment could not be checked: " + why, 1);
            }
            std::vector<BuildProblem> problems;
            for (const PyEnvFault& f : r.faults) {
                if (f.severity > 2 || f.path.empty()) continue;
                BuildProblem b;
                b.path = prefix + f.path, b.line = f.line, b.severity = f.severity;
                b.message = f.message + (f.fix.empty() ? "" : f.advice ? "; to put it right: " + f.fix : "; to put it right: `" + f.fix + "`");
                b.code = "python-environment";
                problems.push_back(std::move(b));
            }
            const size_t n = problems.size();
            panels_.problems(&problems_, "Python environment", std::move(problems));
            panels_.open_page("Python environment", pyenv_markdown(r, root, prefix));
            if (!n) return status_.notify("The Python environment is sound: " + std::to_string(r.packages) + (r.packages == 1 ? " package" : " packages"));
            status_.notify(std::to_string(n) + (n == 1 ? " fault" : " faults") + " in the Python environment: see Problems", 1);
        });
    });
}

void PyEnvFeature::import_time() {
    with_python([this](const PyFound& py) {
        if (!py.missing.empty()) return status_.notify(py.missing, 1);
        // The import on the cursor's line; else the file in front, as the module it is where it has such a name.
        const std::string front = whole(docs_.front_path());
        std::string first;
        if (front.ends_with(".py")) {
            first = imported_on(docs_.front_line());
            if (first.empty()) first = python_module_name(py.root, front);
            if (first.empty() && front.starts_with(py.root + "/")) first = front.substr(py.root.size() + 1);
        }
        status_.ask("Time the import of (a module, or a .py file)", first, [this, py](const std::string& typed) {
            if (!typed.empty()) import_run(py, typed);
        });
    });
}

void PyEnvFeature::import_run(const PyFound& py, const std::string& target) {
    std::string host;
    const std::string root = there_of(py.root, &host);
    std::vector<std::string> args = {target, root, root + "/src"};
    if (target.ends_with(".py")) {  // (its own folder first, as when it is run)
        const std::string file = target.starts_with('/') ? target : root + "/" + target;
        args = {file, parent_of(file), root, root + "/src"};
    }
    const std::string said = "Importing " + target + "\xE2\x80\xA6";
    status_.notify(said);
    run_script(py, "-X importtime", importtime_script(), args, [this, said, target, host](int, const std::string& out, const std::string& err) {
        status_.unnotify(said);
        auto p = std::make_shared<Profile>();
        std::string failed, why;
        if (!parse_importtime(err + "\n" + out, p.get(), &failed, &why)) {
            const std::string last = last_line(err);
            return status_.notify("The import could not be timed: " + (last.empty() ? why : last), 1);
        }
        p->program = target;
        p->host = host;
        char when[16];
        const std::time_t now = std::time(nullptr);
        std::tm tm{};
        localtime_r(&now, &tm);
        std::strftime(when, sizeof when, "%H:%M", &tm);
        p->when = when;
        if (!host.empty())
            for (ProfileFunc& f : p->funcs)
                if (f.file.starts_with('/')) f.file = remote_prefix(host) + f.file;
        const std::string ms = time_text(static_cast<double>(p->weight));
        const u64 modules = p->samples;
        perf_.take_profile(std::move(p));
        if (!failed.empty()) return status_.notify("Importing " + target + " stopped part way: " + failed, 1);
        status_.notify("Importing " + target + " took " + ms + ", Python's own start with it (" + std::to_string(modules) + " modules)");
    });
}

void PyEnvFeature::types() {
    with_python([this](const PyFound& py) {
        if (!py.missing.empty()) return status_.notify(py.missing, 1);
        std::string host;
        const std::string root = there_of(py.root, &host);
        const std::string python = py.exe.empty() ? "python3" : py.exe;
        tasks_.host_run(host, {"sh", "-c", typecheck_find(), "sh", python}, root, [this, host, python, dir = py.root](int, const std::string& out, const std::string&) {
            std::vector<TypecheckFound> found = typecheck_found(out), missing;
            for (const TypecheckFound& f : found)
                if (f.program.empty()) missing.push_back(f);
            std::erase_if(found, [](const TypecheckFound& f) { return f.program.empty(); });
            const auto names = [](const std::vector<TypecheckFound>& of) {
                std::string all;
                for (const TypecheckFound& f : of) all += (all.empty() ? "" : ", ") + f.name;
                return all;
            };
            // (Each that is set up and not there is offered; the others run all the same.)
            for (const TypecheckFound& f : missing)
                status_.notify_act("The project is checked by " + f.name + ", which is not installed", 1, "Install", [this, name = f.name, host] { status_.install_offer(name, host); });
            if (found.empty()) {
                if (missing.empty()) status_.notify_act("No type checker for Python is installed: ty, mypy, basedpyright or pyright", 1, "Install", [this, host] { status_.install_offer("ty", host); });
                return;
            }
            tasks_.run_command(dir, typecheck_commands(found, python), "Check the types (" + names(found) + ")", [this, by = names(found)](int status) {
                if (status == 0) status_.notify("No type errors (" + by + ")");
            });
        });
    });
}

}  // namespace blit

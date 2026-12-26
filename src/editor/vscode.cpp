#include "vscode.hpp"

#include <cstdlib>
#include <map>
#include <optional>

#include "fsio.hpp"
#include "json.hpp"
#include "commonregex.hpp"
#include "paths.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "sdkfind.hpp"
#include "windowshost.hpp"

namespace blit {

namespace {

// The name VS Code has for what the machine the project is on runs: the
// part of a task or a configuration that is that system's own.
const char* os_of(const std::string& root) {
#if defined(__APPLE__)
    constexpr const char* here = "osx";
#else
    constexpr const char* here = "linux";
#endif
    if (!is_remote(root)) return here;
    const std::string s = remote_system(root);
    return windows_system(s) ? "windows" : s.starts_with("Darwin") ? "osx" : "linux";
}

struct Vars {
    std::string root, base;
    std::string away;      // (the folder, on another machine: its home and its variables are that machine's, asked for once, when used)
    std::string* missing = nullptr;  // (a variable blit has no answer for: said on the task's row)
    mutable std::map<std::string, std::optional<std::string>> asked = {};

    void none(std::string_view name, const std::string& why) const {
        if (missing && missing->empty()) *missing = "it uses ${" + std::string(name) + "}, " + why;
    }
    // ${userHome} and ${env:NAME}; none: the machine did not say.
    std::optional<std::string> machine_says(const std::string& name) const {
        if (away.empty()) {
            if (name == "userHome") return home_dir();
            const char* const v = std::getenv(name.c_str() + 4);
            return v ? v : "";
        }
        const auto [it, first] = asked.try_emplace(name);
        if (!first) return it->second;
        if (name == "userHome") {
            if (std::string home = sdk::machine_of(away).home; !home.empty()) it->second = std::move(home);
            return it->second;
        }
        const std::string var = name.substr(4);
        const bool plain = !var.empty() && !(var[0] >= '0' && var[0] <= '9') &&
                           var.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos;
        std::string out;
        if (plain && fs_run(away, "printf %s \"${" + var + "-}\"", &out)) it->second = std::move(out);
        return it->second;
    }
    std::string expand(std::string_view s) const {
        std::string out;
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] != '$' || i + 1 >= s.size() || s[i + 1] != '{') {
                out += s[i];
                continue;
            }
            const size_t end = s.find('}', i + 2);
            if (end == std::string_view::npos) {
                out += s.substr(i);
                break;
            }
            const std::string_view name = s.substr(i + 2, end - i - 2);
            if (name == "workspaceFolder" || name == "workspaceRoot" || name == "cwd") out += root;
            else if (name == "workspaceFolderBasename") out += base;
            else if (name == "pathSeparator" || name == "/") out += "/";
            else if (name == "userHome" || name.starts_with("env:")) {
                if (const std::optional<std::string> said = machine_says(std::string(name))) out += *said;
                else none(name, "which the folder's machine did not say"), out += s.substr(i, end - i + 1);
            } else if (name == "file" || name == "fileDirname" || name == "fileBasename" || name == "fileBasenameNoExtension" || name == "lineNumber" ||
                       name == "selectedText") {
                out += "${" + std::string(name == "lineNumber" ? "line" : name == "selectedText" ? "selection" : name) + "}";  // (the Build tab's own, at run time)
            } else {
                none(name, "which blit has no answer for");
                out += s.substr(i, end - i + 1);
            }
            i = end;
        }
        return out;
    }
};

std::string read_text(const std::string& path) {
    std::string text;
    fs_read(path, &text, 4u << 20);
    return text;
}

// A path written in the file: whole (from the folder when it is not, as
// the file in front's own path is).
std::string whole(const std::string& root, const std::string& p) {
    if (p.empty() || p.starts_with('/') || p.starts_with("${file}") || p.starts_with("${fileDirname}") || is_remote(p)) return p;
    return root + "/" + p;
}

// Arguments: a list (each a word, or {value, quoting}) or one line.
std::string args_of(const json::Value& a, const Vars& v) {
    if (a.is_string()) return v.expand(a.str());
    std::string out;
    for (const json::Value w : a) {
        const std::optional<std::string> word = json::word_of(w.is_object() ? w["value"] : w);
        if (word) out += (out.empty() ? "" : " ") + sh_word(v.expand(*word));
        else if (v.missing && v.missing->empty()) *v.missing = "one of its args is no text, number, true or false";
    }
    return out;
}

// Variables: an object, or cppdbg's list ([{name, value}]). One that is null
// is not set (VS Code takes it away).
void env_of(const json::Value& e, const Vars& v, std::vector<std::string>* out) {
    for (const json::Value x : e) {
        const std::string name(e.is_array() ? x["name"].str() : x.key());
        const json::Value value = e.is_array() ? x["value"] : x;
        if (const std::optional<std::string> word = json::word_of(value)) out->push_back(name + "=" + v.expand(*word));
        else if (value.type() != json::Type::Null && v.missing && v.missing->empty()) *v.missing = "its env " + name + " is no text, number, true or false";
    }
}

// What a background task prints once it is ready: its problem matcher's
// background.endsPattern (a pattern, or { "regexp" }), or a matcher's of an
// extension by its name; "" when none says, or it is no pattern blit takes.
std::string background_ready(const json::Value& m) {
    static constexpr struct {
        const char *name, *ends;
    } kNamed[] = {
        {"$tsc-watch", "Watching for file changes"},
        {"$esbuild-watch", "\\[watch\\] build finished"},
        {"$ts-webpack-watch", "compiled"},
        {"$ts-checker-webpack-watch", "[Nn]o (issues|errors) found|[Ff]ound [0-9]+ error"},
    };
    if (m.is_array()) {
        for (const json::Value x : m)
            if (std::string got = background_ready(x); !got.empty()) return got;
        return {};
    }
    if (m.is_string()) {
        for (const auto& n : kNamed)
            if (m.str() == n.name) return n.ends;
        return {};
    }
    const json::Value ends = m["background"]["endsPattern"];
    std::string got(ends.is_string() ? ends.str() : ends["regexp"].str());
    if (got.empty() && m["base"].is_string()) return background_ready(m["base"]);
    return !got.empty() && Regex(got).ok() ? got : std::string();
}

}  // namespace

std::vector<BuildTask> read_vscode(const std::string& root, std::string* problem) {
    std::vector<BuildTask> out;
    std::string host, there;
    const bool remote = split_remote(root, &host, &there);
    // (A field of the object, the system's own part's over the object's.)
    const auto field = [os = os_of(root)](const json::Value& o, std::string_view key) {
        if (const json::Value mine = o[os][key]; mine.exists()) return mine;
        return o[key];
    };
    Vars v;
    v.root = remote ? there : root;
    v.base = v.root.substr(v.root.rfind('/') + 1);
    if (remote) v.away = root;

    // tasks.json: each a task under "VS Code".
    if (const std::string text = read_text(root + "/.vscode/tasks.json"); !text.empty()) {
        json::Doc doc;
        if (!doc.parse(json::plain(text))) {
            *problem = ".vscode/tasks.json is not JSON";
        } else {
            for (const json::Value j : doc.root()["tasks"]) {
                BuildTask t;
                t.system = "VS Code";
                t.foreign = true;
                t.name = std::string(j["label"].str());
                v.missing = &t.missing;
                const std::string type(field(j, "type").str());
                const json::Value command = field(j, "command");
                const json::Value deps = j["dependsOn"];
                const bool runs = command.is_string() && !command.str().empty();
                // (One of an extension's own, with no command, is not blit's to run;
                // one that is only the tasks it depends on is.)
                if (t.name.empty() || (!runs && !((deps.is_string() || deps.size() > 0) && (type.empty() || type == "shell" || type == "process")))) continue;
                const std::string cmd = runs ? v.expand(command.str()) : std::string("true");
                const std::string args = args_of(field(j, "args"), v);
                const json::Value options = field(j, "options");
                env_of(options["env"], v, &t.env);
                std::string line;
                if (!t.env.empty()) {
                    line = "env";
                    for (const std::string& e : t.env) line += " " + sh_word(e);
                    line += " ";
                }
                line += (type == "shell" ? cmd : sh_word(cmd)) + (args.empty() ? "" : " " + args);
                if (const std::string cwd = v.expand(options["cwd"].str()); !cwd.empty() && cwd != v.root) {
                    if (cwd.starts_with(v.root + "/")) t.cwd = cwd.substr(v.root.size() + 1);
                    else line = "cd " + sh_word(cwd) + " && " + line;
                }
                t.cmd = std::move(line);
                if (deps.is_string()) t.before = std::string(deps.str());
                for (const json::Value d : deps) {
                    const std::string name(d.is_string() ? d.str() : d["task"].str());
                    if (!name.empty()) (t.before.empty() ? t.before : t.needs.emplace_back()) = name;
                    else if (t.missing.empty()) t.missing = "one of the tasks it depends on is an extension's (" + std::string(d["type"].str()) + "), which blit cannot run";
                }
                // (One that goes on running, a server or a watching compiler:
                // what depends on it waits for its matcher's end pattern.)
                if (field(j, "isBackground").boolean()) {
                    t.service = t.lasting = true;
                    t.ready.output = background_ready(field(j, "problemMatcher"));
                }
                v.missing = nullptr;
                out.push_back(std::move(t));
            }
        }
    }

    // launch.json: each a run configuration F5 debugs.
    if (const std::string text = read_text(root + "/.vscode/launch.json"); !text.empty()) {
        json::Doc doc;
        if (!doc.parse(json::plain(text))) {
            if (problem->empty()) *problem = ".vscode/launch.json is not JSON";
            return out;
        }
        for (const json::Value c : doc.root()["configurations"]) {
            BuildTask t;
            t.system = "VS Code";
            t.config = true;
            t.foreign = true;
            t.name = std::string(c["name"].str());
            v.missing = &t.missing;
            const std::string type(field(c, "type").str());
            std::string program = v.expand(field(c, "program").str());
            if (program.empty()) program = v.expand(field(c, "executable").str());  // (cortex-debug's)
            // (A Python module: python -m's, from the folder, as run.json has it.)
            const bool python = type == "python" || type == "debugpy";
            const std::string module = python && program.empty() ? v.expand(field(c, "module").str()) : std::string();
            if (!module.empty()) program = "-m " + module;
            if (t.name.empty()) continue;
            if (program.empty()) {  // (listed all the same, its row saying why it does not run)
                const bool attach = field(c, "request").str() == "attach";
                v.missing = nullptr;
                t.missing = !attach  ? "it names no \"program\"" + std::string(python ? " or \"module\"" : "") + " to run"
                            : python ? "it attaches to a program it does not name: \"Attach to debugpy listening\xE2\x80\xA6\" and \"Attach debugpy to a Python process\xE2\x80\xA6\" do that"
                                     : "it attaches to a program it does not name: give it a \"program\", or use \"Attach the debugger to a process\xE2\x80\xA6\"";
                out.push_back(std::move(t));
                continue;
            }
            t.program = !module.empty() ? program : remote && !program.starts_with("ssh://") ? remote_prefix(host) + whole(v.root, program) : whole(root, program);
            t.args = args_of(field(c, "args"), v);
            if (const std::string cwd = v.expand(field(c, "cwd").str()); !cwd.empty() && cwd != v.root)
                t.cwd = cwd.starts_with(v.root + "/") ? cwd.substr(v.root.size() + 1) : cwd;
            // (envFile: a .env file's variables, under its env's.)
            if (const std::string file = v.expand(field(c, "envFile").str()); !file.empty()) {
                const std::string path = !file.starts_with('/') ? root + "/" + file
                                         : remote && file.starts_with(v.root + "/") ? root + file.substr(v.root.size())
                                         : remote ? remote_prefix(host) + file
                                                  : file;
                if (const std::string lines = read_text(path); !lines.empty()) t.env = dotenv_parse(lines);
            }
            env_of(field(c, "environment"), v, &t.env);
            env_of(field(c, "env"), v, &t.env);
            t.own_env = t.env;
            t.debug.request = std::string(field(c, "request").str());
            if (const std::string pre(field(c, "preLaunchTask").str()); !pre.empty()) t.before = pre;
            std::string arguments;  // (laid over what blit sends)
            if (type == "cppdbg" || type == "cortex-debug") {
                const std::string gdb = v.expand(field(c, type == "cppdbg" ? "miDebuggerPath" : "gdbPath").str());
                if (type == "cppdbg" && field(c, "MIMode").str() == "lldb") t.debug.adapter = "lldb-dap";
                else t.debug.adapter = gdb.empty() ? (type == "cppdbg" ? std::string("gdb") : std::string("arm-none-eabi-gdb -q -i dap")) : sh_word(gdb) + " -q -i dap";
                std::string target = v.expand(field(c, type == "cppdbg" ? "miDebuggerServerAddress" : "gdbTarget").str());
                if (type == "cortex-debug" && field(c, "servertype").str() != "external") {
                    if (t.missing.empty()) t.missing = "cortex-debug's own server (" + std::string(field(c, "servertype").str()) + ") is started by cortex-debug: give its board to .blit/run.json";
                }
                if (!target.empty()) {
                    t.debug.request = "attach";
                    arguments = R"({"target":)";
                    json::quote(arguments, target);
                    arguments += "}";
                }
                for (const json::Value s : field(c, "setupCommands")) {
                    const std::string_view cmd = s["text"].str();
                    if (!cmd.empty() && !cmd.starts_with("-enable-pretty-printing")) t.debug.after.emplace_back(v.expand(cmd));
                }
                if (const json::Value svd = field(c, "svdFile"); svd.is_string()) t.board.svd = path_in(root, v.expand(svd.str()));
            } else if (type == "lldb" || type == "lldb-dap") {
                t.debug.adapter = "lldb-dap";
            } else if (python) {
                t.debug.adapter = "debugpy";
            } else if (t.missing.empty()) {
                t.missing = "its type, " + type + ", is not one blit debugs";
            }
            // (The process to attach to, by its number: "pid" to gdb and lldb-dap,
            // "processId" to debugpy; or where a debugpy listens.)
            if (t.debug.request == "attach" && arguments.empty()) {
                const json::Value process = field(c, type == "lldb" || type == "lldb-dap" ? "pid" : "processId");
                const std::optional<std::string> word = json::word_of(process.exists() ? process : field(c, "pid"));
                const std::string id = word ? v.expand(*word) : std::string();
                const json::Value at = field(c, "connect");
                if (!id.empty() && id.find_first_not_of("0123456789") == std::string::npos && id.size() < 10) {
                    arguments = std::string(python ? "{\"processId\":" : "{\"pid\":") + id + "}";
                } else if (python && at["port"].number() > 0) {
                    arguments = "{\"connect\":{\"host\":" + json::quoted(at["host"].str().empty() ? "localhost" : v.expand(at["host"].str())) + ",\"port\":" + std::to_string(static_cast<int>(at["port"].number())) + "}}";
                } else if (t.missing.empty()) {
                    t.missing = "it attaches, and says no process (\"processId\") nor server to attach to";
                }
            }
            t.debug.arguments = arguments;
            if (t.debug.request != "attach") t.debug.request = "launch";
            t.cmd = (!module.empty() ? "python3 -m " + sh_word(module) : sh_word(remote ? whole(v.root, program) : t.program)) + (t.args.empty() ? "" : " " + t.args);
            if (!t.env.empty()) {
                std::string line = "env";
                for (const std::string& e : t.env) line += " " + sh_word(e);
                t.cmd = line + " " + t.cmd;
            }
            v.missing = nullptr;
            out.push_back(std::move(t));
        }
    }
    return out;
}

}  // namespace blit

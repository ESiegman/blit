#include "vscode.hpp"

#include <cstdlib>
#include <optional>

#include "fsio.hpp"
#include "json.hpp"
#include "match.hpp"
#include "projenv.hpp"
#include "remote.hpp"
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
    std::string root, base, home;
    std::string* missing;  // (a variable blit has no answer for: said on the task's row)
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
            else if (name == "userHome") out += home;
            else if (name == "pathSeparator" || name == "/") out += "/";
            else if (name.starts_with("env:")) {
                const std::string n(name.substr(4));
                if (const char* v = std::getenv(n.c_str())) out += v;
            } else if (name == "file" || name == "fileDirname" || name == "fileBasename" || name == "fileBasenameNoExtension" || name == "lineNumber" ||
                       name == "selectedText") {
                out += "${" + std::string(name == "lineNumber" ? "line" : name == "selectedText" ? "selection" : name) + "}";  // (the Build tab's own, at run time)
            } else {
                if (missing && missing->empty()) *missing = "it uses ${" + std::string(name) + "}, which blit has no answer for";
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

std::string jsonc_plain(std::string_view t) {
    // Comments out (outside strings), then the commas before a } or ].
    std::string s;
    s.reserve(t.size());
    for (size_t i = 0; i < t.size(); ++i) {
        const char c = t[i];
        if (c == '"') {
            const size_t start = i;
            for (++i; i < t.size() && t[i] != '"'; ++i)
                if (t[i] == '\\') ++i;
            s += t.substr(start, std::min(i, t.size() - 1) - start + 1);
            continue;
        }
        if (c == '/' && i + 1 < t.size() && t[i + 1] == '/') {
            while (i < t.size() && t[i] != '\n') ++i;
            s += '\n';
            continue;
        }
        if (c == '/' && i + 1 < t.size() && t[i + 1] == '*') {
            const size_t end = t.find("*/", i + 2);
            i = end == std::string_view::npos ? t.size() : end + 1;
            s += ' ';
            continue;
        }
        s += c;
    }
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '"') {
            const size_t start = i;
            for (++i; i < s.size() && s[i] != '"'; ++i)
                if (s[i] == '\\') ++i;
            out += s.substr(start, std::min(i, s.size() - 1) - start + 1);
            continue;
        }
        if (c == ',') {
            size_t j = i + 1;
            while (j < s.size() && (s[j] == ' ' || s[j] == '\t' || s[j] == '\n' || s[j] == '\r')) ++j;
            if (j < s.size() && (s[j] == '}' || s[j] == ']')) continue;
        }
        out += c;
    }
    return out;
}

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
    if (const char* h = std::getenv("HOME"); h && !remote) v.home = h;

    // tasks.json: each a task under "VS Code".
    if (const std::string text = read_text(root + "/.vscode/tasks.json"); !text.empty()) {
        json::Doc doc;
        if (!doc.parse(jsonc_plain(text))) {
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
        if (!doc.parse(jsonc_plain(text))) {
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
            if (t.name.empty() || program.empty()) continue;
            t.program = remote && !program.starts_with("ssh://") ? remote_prefix(host) + whole(v.root, program) : whole(root, program);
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
                if (const json::Value svd = field(c, "svdFile"); svd.is_string()) t.board.svd = whole(root, v.expand(svd.str()));
            } else if (type == "lldb" || type == "lldb-dap") {
                t.debug.adapter = "lldb-dap";
            } else if (type == "python" || type == "debugpy") {
                t.debug.adapter = "debugpy";
            } else if (t.missing.empty()) {
                t.missing = "its type, " + type + ", is not one blit debugs";
            }
            t.debug.arguments = arguments;
            if (t.debug.request != "attach") t.debug.request = "launch";
            t.cmd = sh_word(remote ? whole(v.root, program) : t.program) + (t.args.empty() ? "" : " " + t.args);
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

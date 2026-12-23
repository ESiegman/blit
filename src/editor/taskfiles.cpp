// just's recipes and pixi's tasks (taskfiles.hpp).
#include "taskfiles.hpp"

#include <algorithm>
#include <cctype>

#include "build.hpp"
#include "json.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "toml.hpp"

namespace blit {

namespace {

bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-'; }

// The end of the string that starts at s[i] (a quote or a backtick, one or
// three of them), after its last quote; npos: it goes on past the text.
size_t just_string_end(std::string_view s, size_t i) {
    const char q = s[i];
    const bool three = s.substr(i).starts_with(std::string(3, q));
    if (three) {
        const size_t e = s.find(std::string(3, q), i + 3);
        return e == std::string_view::npos ? e : e + 3;
    }
    for (size_t k = i + 1; k < s.size(); ++k) {
        if (s[k] == '\\' && q == '"') ++k;
        else if (s[k] == q) return k + 1;
    }
    return std::string_view::npos;
}

// A recipe's line cut up: its name, its parameters.
bool just_header(std::string_view line, RunnerTask* out) {
    size_t i = line.starts_with('@') ? 1 : 0;
    const size_t from = i;
    if (i >= line.size() || !(std::isalpha(static_cast<unsigned char>(line[i])) || line[i] == '_')) return false;
    while (i < line.size() && name_char(line[i])) ++i;
    out->name = std::string(line.substr(from, i - from));
    bool wanted = false;
    std::string asks;
    for (;;) {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
        if (i >= line.size()) return false;
        if (line[i] == ':') break;
        // A parameter: +more, *any, $exported, and its default after an =.
        const size_t at = i;
        bool any = false;
        while (i < line.size() && (line[i] == '+' || line[i] == '*' || line[i] == '$')) any |= line[i++] == '*';
        const size_t word = i;
        while (i < line.size() && name_char(line[i])) ++i;
        if (i == word) return false;
        bool given = any;
        if (i < line.size() && line[i] == '=') {
            given = true;
            for (++i; i < line.size() && line[i] != ' ' && line[i] != '\t' && line[i] != ':';) {
                if (line[i] == '\'' || line[i] == '"' || line[i] == '`') {
                    i = just_string_end(line, i);
                    if (i == std::string_view::npos) return false;
                } else if (line[i] == '(') {
                    int deep = 0;
                    for (; i < line.size(); ++i) {
                        if (line[i] == '(') ++deep;
                        else if (line[i] == ')' && --deep == 0) break;
                    }
                    if (i < line.size()) ++i;
                } else {
                    ++i;
                }
            }
        }
        wanted |= !given;
        asks += (asks.empty() ? "" : " ") + std::string(line.substr(at, i - at));
    }
    if (line.substr(i).starts_with(":=")) return false;  // (a variable)
    if (wanted) out->asks = std::move(asks);
    return true;
}

// A string's text, its quotes off ('foo.just', "foo.just").
std::string just_unquoted(std::string_view s) {
    s = str_trim(s);
    if (s.size() >= 2 && (s[0] == '\'' || s[0] == '"')) {
        const size_t e = s.find(s[0], 1);
        return std::string(s.substr(1, e == std::string_view::npos ? s.size() - 1 : e - 1));
    }
    return std::string(s.substr(0, s.find_first_of(" \t#")));
}

// A file's folder with its slash ("" for one with none).
std::string folder(const std::string& file) { return file.substr(0, file.rfind('/') + 1); }

struct Attributes {
    bool hidden = false, confirm = false, some_os = false, this_os = false;
    void add(std::string_view line, const RunnerOs& os) {  // "[private, linux]", "[group('ci')]"
        size_t i = 1;
        while (i < line.size() && line[i] != ']') {
            const size_t from = i;
            while (i < line.size() && name_char(line[i])) ++i;
            const std::string_view name = line.substr(from, i - from);
            if (name == "private") hidden = true;
            else if (name == "confirm") confirm = true;
            const bool unknown = !os.is_linux && !os.is_mac;
            if (name == "linux") some_os = true, this_os |= os.is_linux || unknown;
            else if (name == "macos") some_os = true, this_os |= os.is_mac || unknown;
            else if (name == "unix") some_os = this_os = true;
            else if (name == "windows" || name == "openbsd" || name == "freebsd" || name == "netbsd" || name == "dragonfly" || name == "android") some_os = true;
            while (i < line.size() && line[i] != ']' && line[i] != ',') {  // (its own words: ('text'), : 'text')
                if (line[i] == '\'' || line[i] == '"') {
                    i = just_string_end(line, i);
                    if (i == std::string_view::npos) return;
                } else {
                    ++i;
                }
            }
            while (i < line.size() && (line[i] == ',' || line[i] == ' ')) ++i;
        }
    }
};

void just_file(std::string_view text, const std::string& dir, const std::string& module, const RunnerOs& os, const RunnerRead& read, int depth, std::vector<RunnerTask>* out) {
    if (depth > 8) return;
    Attributes on;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(at, end - at);
        const size_t start = at;
        at = end + 1;
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (line.empty() || line[0] == ' ' || line[0] == '\t' || line[0] == '#') continue;  // (a recipe's own lines, a comment)
        if (line[0] == '[') {
            on.add(line, os);
            continue;
        }
        const Attributes had = std::exchange(on, {});
        // (A file named beside this one, from this one's folder.)
        const auto beside = [&](const std::string& f) { return f.starts_with('/') || f.starts_with('~') ? f : dir + f; };
        std::string_view rest;
        const auto word = [&](std::string_view w) {
            if (!line.starts_with(w)) return false;
            rest = line.substr(w.size());
            if (rest.starts_with('?')) rest.remove_prefix(1);
            if (!rest.starts_with(' ') && !rest.starts_with('\t')) return false;
            rest = str_trim(rest);
            return true;
        };
        if (word("import") && (rest.starts_with('\'') || rest.starts_with('"'))) {
            const std::string file = beside(just_unquoted(rest));
            std::string in;
            if (read(file, &in)) just_file(in, folder(file), module, os, read, depth + 1, out);
            continue;
        }
        if (word("mod")) {
            size_t n = 0;
            while (n < rest.size() && name_char(rest[n])) ++n;
            const std::string name(rest.substr(0, n));
            const std::string_view after = str_trim(rest.substr(n));
            if (!name.empty() && (after.empty() || after[0] == '\'' || after[0] == '"' || after[0] == '#')) {
                if (had.hidden || name.starts_with('_')) continue;
                std::vector<std::string> files;
                if (!after.empty() && after[0] != '#') {
                    const std::string given = beside(just_unquoted(after));
                    files = {given, given + "/mod.just", given + "/justfile", given + "/.justfile"};
                } else {
                    files = {dir + name + ".just", dir + name + "/mod.just", dir + name + "/justfile", dir + name + "/.justfile"};
                }
                for (const std::string& f : files) {
                    std::string in;
                    if (!read(f, &in)) continue;
                    just_file(in, folder(f), module + name + "::", os, read, depth + 1, out);
                    break;
                }
                continue;
            }
        }
        // (A variable whose value goes on over lines: those are not recipes.)
        if (const size_t set = line.find(":="); set != std::string_view::npos) {
            size_t i = start + set + 2;
            for (; i < text.size() && text[i] != '\n'; ++i) {
                if (text[i] == '#') break;
                if (text[i] != '\'' && text[i] != '"' && text[i] != '`') continue;
                const size_t e = just_string_end(text, i);
                if (e == std::string_view::npos) break;
                i = e - 1;
            }
            const std::string_view name = str_trim(line.substr(0, set));
            if (std::ranges::all_of(name, [](char c) { return name_char(c) || c == ' '; })) {
                const size_t nl = text.find('\n', std::min(i, text.size()));
                at = nl == std::string_view::npos ? text.size() : std::max(at, nl + 1);
                continue;
            }
        }
        RunnerTask t;
        if (!just_header(line, &t)) continue;
        if (had.hidden || t.name.starts_with('_') || (had.some_os && !had.this_os)) continue;
        t.name = module + t.name;
        t.typed = had.confirm;
        if (std::ranges::none_of(*out, [&](const RunnerTask& o) { return o.name == t.name; })) out->push_back(std::move(t));
    }
}

// Whether a platform a [target.NAME] names is this one.
bool pixi_here(std::string_view name, const RunnerOs& os) {
    if (name == "unix") return true;
    if (!os.is_linux && !os.is_mac) return name.starts_with("linux") || name.starts_with("osx");
    return name == os.pixi || (os.is_linux && name == "linux") || (os.is_mac && name == "osx");
}

void pixi_table(const json::Value& tasks, const std::vector<std::string>& envs, std::vector<RunnerTask>* out) {
    for (const json::Value v : tasks) {
        RunnerTask t;
        t.name = std::string(v.key());
        t.envs = envs;
        if (t.name.empty() || t.name.starts_with('_')) continue;  // (a hidden one: pixi's list leaves it out)
        bool wanted = false;
        std::string asks;
        for (const json::Value a : v["args"]) {  // ("x", or { arg = "x", default = "y" })
            const std::string name(a.is_string() ? a.str() : a["arg"].str());
            if (name.empty()) continue;
            wanted |= !a["default"].exists();
            asks += (asks.empty() ? "" : " ") + name + (a["default"].exists() ? "=" + std::string(a["default"].str()) : "");
        }
        if (wanted) t.asks = std::move(asks);
        if (std::ranges::none_of(*out, [&](const RunnerTask& o) { return o.name == t.name; })) out->push_back(std::move(t));
    }
}

}  // namespace

RunnerOs RunnerOs::here() {
    RunnerOs os;
#if defined(__APPLE__)
    os.is_mac = true;
#if defined(__aarch64__)
    os.pixi = "osx-arm64";
#else
    os.pixi = "osx-64";
#endif
#else
    os.is_linux = true;
#if defined(__aarch64__)
    os.pixi = "linux-aarch64";
#else
    os.pixi = "linux-64";
#endif
#endif
    return os;
}

std::vector<RunnerTask> just_recipes(std::string_view text, const RunnerOs& os, const RunnerRead& read) {
    std::vector<RunnerTask> out;
    just_file(text, "", "", os, read, 0, &out);
    return out;
}

bool pixi_tasks(std::string_view text, bool pyproject, const RunnerOs& os, std::vector<RunnerTask>* out, size_t* line) {
    std::string js;
    json::Doc doc;
    if (!toml_to_json(text, &js, line)) return false;
    if (!doc.parse(std::move(js))) return *line = 0, false;
    const json::Value root = pyproject ? doc.root()["tool"]["pixi"] : doc.root();
    // Each feature's environments: a list of features, or { features = [...] }.
    const auto features = [](const json::Value& e) { return e.is_array() ? e : e["features"]; };
    const auto envs_of = [&](std::string_view feature) {
        std::vector<std::string> envs;
        for (const json::Value e : root["environments"])
            for (const json::Value f : features(e))
                if (f.str() == feature) {
                    envs.emplace_back(e.key());
                    break;
                }
        if (std::ranges::find(envs, std::string("default")) != envs.end()) envs = {"default"};
        return envs;
    };
    const auto all = [&](const json::Value& from, const std::vector<std::string>& envs) {
        for (const json::Value t : from["target"])  // (a platform's own in the place of the same for all)
            if (pixi_here(t.key(), os)) pixi_table(t["tasks"], envs, out);
        pixi_table(from["tasks"], envs, out);
    };
    all(root, {});
    for (const json::Value f : root["feature"]) {
        std::vector<std::string> envs = envs_of(f.key());
        if (envs.empty()) continue;  // (in no environment: nothing runs it)
        if (envs.front() == "default") envs.clear();
        all(f, envs);
    }
    return true;
}

// ---------------------------------------------------------------- the Build tab's

bool find_just(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out) {
    const FsEntry* file = nullptr;
    for (const FsEntry& e : files)
        if (const std::string n = str_lower(e.name); !e.dir && (n == "justfile" || n == ".justfile") && (!file || n == "justfile")) file = &e;
    if (!file) return false;
    std::string text;
    if (!fs_read(root + "/" + file->name, &text, 4u << 20)) return false;
    const RunnerRead read = [&](const std::string& path, std::string* in) {
        if (path.starts_with('~')) return false;
        const std::string full = path.starts_with('/') ? path : root + "/" + path;
        return fs_kind(full) == 1 && fs_read(full, in, 4u << 20);
    };
    const bool first = out.empty();  // (nothing else builds the folder: the Run button's is what `just` alone runs)
    for (RunnerTask& r : just_recipes(text, is_remote(root) ? RunnerOs{} : RunnerOs::here(), read)) {
        BuildTask t;
        t.system = "just";
        t.cmd = "just " + sh_word(r.name);
        t.name = std::move(r.name);
        t.asks = std::move(r.asks);
        t.keys = r.typed;
        t.def = t.name == "default" && first;
        out.push_back(std::move(t));
    }
    return true;
}

bool find_pixi(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out) {
    const auto there = [&](std::string_view name) { return std::ranges::any_of(files, [&](const FsEntry& e) { return !e.dir && e.name == name; }); };
    const bool pyproject = !there("pixi.toml");
    if (pyproject && !there("pyproject.toml")) return false;
    std::string text;
    if (!fs_read(root + (pyproject ? "/pyproject.toml" : "/pixi.toml"), &text, 4u << 20)) return false;
    if (pyproject && text.find("tool.pixi") == std::string::npos) return false;
    std::vector<RunnerTask> tasks;
    size_t line = 0;
    if (!pixi_tasks(text, pyproject, is_remote(root) ? RunnerOs{} : RunnerOs::here(), &tasks, &line)) {
        BuildTask t;  // (a file being typed: its tasks are back once it reads)
        t.system = "pixi";
        t.name = "pixi's tasks";
        t.cmd = "pixi task list";
        t.missing = std::string(pyproject ? "pyproject.toml" : "pixi.toml") + " is not TOML (at line " + std::to_string(line) + ")";
        out.push_back(std::move(t));
        return true;
    }
    for (RunnerTask& r : tasks) {
        BuildTask t;
        t.system = "pixi";
        const std::string name = sh_word(r.name);
        t.cmd = "pixi run " + (r.envs.size() == 1 ? "-e " + sh_word(r.envs[0]) + " " : std::string()) + name;
        if (r.envs.size() > 1)
            for (const std::string& e : r.envs) t.choices.emplace_back(e, "pixi run -e " + sh_word(e) + " " + name);
        t.name = std::move(r.name);
        t.asks = std::move(r.asks);
        out.push_back(std::move(t));
    }
    return true;
}

}  // namespace blit

#include "cargo.hpp"

#include <fnmatch.h>

#include <algorithm>
#include <cstdlib>
#include <functional>

#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r\n"); }

// A TOML line without its comment (a # in a string is not one).
std::string_view uncommented(std::string_view l) {
    char quote = 0;
    for (size_t i = 0; i < l.size(); ++i) {
        const char c = l[i];
        if (quote) {
            if (c == '\\' && quote == '"') ++i;
            else if (c == quote) quote = 0;
        } else if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == '#') {
            return l.substr(0, i);
        }
    }
    return l;
}

// The strings in a value: one alone, or an array's.
std::vector<std::string> strings_of(std::string_view v) {
    std::vector<std::string> out;
    for (size_t i = 0; i < v.size(); ++i) {
        const char quote = v[i];
        if (quote != '"' && quote != '\'') continue;
        std::string s;
        for (++i; i < v.size() && v[i] != quote; ++i) {
            if (v[i] == '\\' && quote == '"' && i + 1 < v.size()) ++i;
            s += v[i];
        }
        out.push_back(std::move(s));
    }
    return out;
}

// Each `key = value` with the table it is in ("package", "[bin]" for one of
// [[bin]]'s), an array over several lines as one value; and each table as
// it starts, with no key. A key with dots is its table's ("package.name"
// at the top: table package, key name).
void toml_each(std::string_view text, const std::function<void(std::string_view table, std::string_view key, std::string_view value)>& fn) {
    std::string table;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view l = trim(uncommented(text.substr(at, nl - at)));
        at = nl + 1;
        if (l.empty()) continue;
        if (l.front() == '[' && l.back() == ']') {
            table = std::string(trim(l.substr(1, l.size() - 2)));
            fn(table, {}, {});
            continue;
        }
        const size_t eq = l.find('=');
        if (eq == std::string_view::npos) continue;
        std::string value(trim(l.substr(eq + 1)));
        while (value.starts_with('[') && std::ranges::count(value, '[') > std::ranges::count(value, ']') && at < text.size()) {
            const size_t end = std::min(text.find('\n', at), text.size());
            value += ' ';
            value += trim(uncommented(text.substr(at, end - at)));
            at = end + 1;
        }
        std::string key(trim(l.substr(0, eq)));
        std::string in = table;
        if (const size_t dot = key.rfind('.'); dot != std::string::npos && key.find('"') == std::string::npos) {
            in += (in.empty() ? "" : ".") + std::string(trim(std::string_view(key).substr(0, dot)));
            key = std::string(trim(std::string_view(key).substr(dot + 1)));
        }
        fn(in, key, value);
    }
}

std::string first_string(std::string_view value) {
    const std::vector<std::string> all = strings_of(value);
    return all.empty() ? std::string() : all[0];
}

// The folders a workspace's members name, from its root ("crates/*").
std::vector<std::string> member_dirs(const std::string& root, const CargoManifest& m) {
    std::vector<std::string> out;
    for (const std::string& pattern : m.members) {
        std::vector<std::string> at{""};
        for (size_t from = 0; from <= pattern.size();) {
            const size_t slash = std::min(pattern.find('/', from), pattern.size());
            const std::string part = pattern.substr(from, slash - from);
            from = slash + 1;
            if (part.empty() || part == ".") continue;
            std::vector<std::string> next;
            for (const std::string& dir : at) {
                const std::string in = dir.empty() ? dir : dir + "/";
                if (part.find_first_of("*?[") == std::string::npos) next.push_back(in + part);
                else
                    for (const FsEntry& e : fs_list(root + "/" + dir))
                        if (e.dir && fnmatch(part.c_str(), e.name.c_str(), FNM_PERIOD) == 0) next.push_back(in + e.name);
            }
            at = std::move(next);
        }
        for (std::string& dir : at)
            if (!dir.empty() && std::ranges::find(out, dir) == out.end() && std::ranges::find(m.exclude, dir) == m.exclude.end()) out.push_back(std::move(dir));
    }
    return out;
}

}  // namespace

CargoManifest parse_cargo_manifest(std::string_view text) {
    CargoManifest m;
    toml_each(text, [&](std::string_view table, std::string_view key, std::string_view value) {
        if (table == "workspace" || table.starts_with("workspace.")) m.workspace = true;
        if (table == "[bin]" && key.empty()) m.bins.emplace_back();
        if (key.empty()) return;
        if (table == "package") {
            if (key == "name") m.package = first_string(value);
            else if (key == "default-run") m.default_run = first_string(value);
            else if (key == "autobins") m.autobins = value != "false";
        } else if (table == "workspace") {
            if (key == "members") m.members = strings_of(value);
            else if (key == "exclude") m.exclude = strings_of(value);
        } else if (table == "[bin]" && !m.bins.empty()) {
            if (key == "name") m.bins.back().name = first_string(value);
            else if (key == "path") m.bins.back().path = first_string(value);
        }
    });
    std::erase_if(m.bins, [](const CargoManifest::Bin& b) { return b.name.empty(); });
    return m;
}

std::string toml_string(std::string_view text, std::string_view section, std::string_view key) {
    std::string out;
    toml_each(text, [&](std::string_view table, std::string_view k, std::string_view value) {
        if (out.empty() && table == section && k == key) out = first_string(value);
    });
    return out;
}

std::vector<CargoProgram> cargo_programs(const std::string& dir, const CargoManifest& m) {
    std::vector<CargoProgram> out;
    if (m.package.empty()) return out;
    auto add = [&](const std::string& name) {
        if (std::ranges::none_of(out, [&](const CargoProgram& p) { return p.name == name; })) out.push_back({m.package, name, name == m.default_run});
    };
    auto declared = [&](const std::string& path) { return std::ranges::any_of(m.bins, [&](const CargoManifest::Bin& b) { return b.path == path; }); };
    if (m.autobins && !declared("src/main.rs") && fs_kind(dir + "/src/main.rs") == 1) add(m.package);
    for (const CargoManifest::Bin& b : m.bins) add(b.name);
    if (m.autobins)
        for (const FsEntry& e : fs_list(dir + "/src/bin")) {
            if (e.dir && fs_kind(dir + "/src/bin/" + e.name + "/main.rs") == 1 && !declared("src/bin/" + e.name + "/main.rs")) add(e.name);
            if (!e.dir && e.name.ends_with(".rs") && !declared("src/bin/" + e.name)) add(e.name.substr(0, e.name.size() - 3));
        }
    return out;
}

std::string cargo_target_dir(const std::string& root) {
    const bool remote = is_remote(root);
    if (!remote)
        for (const char* name : {"CARGO_TARGET_DIR", "CARGO_BUILD_TARGET_DIR"})
            if (const char* v = std::getenv(name); v && *v) return *v == '/' ? std::string(v) : root + "/" + v;
    // (Cargo's own order: the folder's configuration, then each above it;
    // and the workspace is the nearest folder above whose Cargo.toml says so.)
    std::string workspace = root;
    std::string dir = root;
    for (int depth = 0; depth < 8 && !dir.empty(); ++depth) {
        std::string text;
        for (const char* config : {"/.cargo/config.toml", "/.cargo/config"})
            if (fs_kind(dir + config) == 1 && fs_read(dir + config, &text, 1u << 20))
                if (const std::string target = toml_string(text, "build", "target-dir"); !target.empty()) return target[0] == '/' && !remote ? target : dir + "/" + target;
        if (workspace == root && fs_read(dir + "/Cargo.toml", &text, 1u << 20) && parse_cargo_manifest(text).workspace) workspace = dir;
        const size_t slash = dir.rfind('/');
        if (remote || slash == std::string::npos || slash == 0) break;  // (there, the folder's own: each look is a round trip)
        dir.resize(slash);
    }
    return workspace + "/target";
}

bool find_cargo(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out) {
    if (std::ranges::none_of(files, [](const FsEntry& e) { return !e.dir && e.name == "Cargo.toml"; })) return false;
    std::string text;
    fs_read(root + "/Cargo.toml", &text, 1u << 20);
    const CargoManifest m = parse_cargo_manifest(text);
    std::vector<CargoProgram> programs = cargo_programs(root, m);
    for (const std::string& member : member_dirs(root, m))
        if (std::string own; fs_read(root + "/" + member + "/Cargo.toml", &own, 1u << 20))
            for (CargoProgram& p : cargo_programs(root + "/" + member, parse_cargo_manifest(own))) programs.push_back(std::move(p));
    const std::string all = m.workspace ? " --workspace" : "";
    auto add = [&](std::string name, std::string cmd) -> BuildTask& {
        BuildTask t;
        t.system = "Cargo";
        t.name = std::move(name);
        t.cmd = std::move(cmd);
        out.push_back(std::move(t));
        return out.back();
    };
    add("Build", "cargo build" + all).def = true;
    add("Build (release)", "cargo build --release" + all);
    add("Check", "cargo check --all-targets" + all);
    add("Test", "cargo test" + all);
    add("Clippy", "cargo clippy --all-targets" + all);
    add("Format", "cargo fmt" + std::string(m.workspace ? " --all" : ""));
    add("Documentation", "cargo doc --no-deps" + all);
    add("Clean", "cargo clean");
    // Its programs: each built first, then run, and what F5 debugs. The
    // default-run first, as `cargo run` has it.
    std::ranges::stable_sort(programs, [](const CargoProgram& a, const CargoProgram& b) { return a.chosen > b.chosen; });
    if (programs.empty()) return true;
    const std::string target = cargo_target_dir(root);
    std::string host, there;
    const std::string here = split_remote(target, &host, &there) ? there : target;  // (as the machine it runs on names it)
    for (size_t i = 0; i < programs.size(); ++i) {
        const CargoProgram& p = programs[i];
        // (Two packages with a program of one name build the same file: the first's.)
        if (std::ranges::any_of(programs.begin(), programs.begin() + static_cast<std::ptrdiff_t>(i), [&](const CargoProgram& o) { return o.name == p.name; })) continue;
        BuildTask& t = add("Run " + p.name, sh_word(here + "/debug/" + p.name));
        t.config = true;
        t.def = i == 0 && std::ranges::none_of(files, [](const FsEntry& e) { return e.name == "CMakeLists.txt"; });  // (beside CMake's, CMake's own programs come first)
        t.program = target + "/debug/" + p.name;
        t.before = "Build";
    }
    return true;
}

}  // namespace blit

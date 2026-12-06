// The project's active CMake configuration: one build folder of the
// project's (a preset's binaryDir, or a folder it was configured in), chosen
// with "Choose the CMake configuration…" and kept per project. CMake's file
// API is asked about it (cmakeproj.hpp: a query left in the folder, answered
// at each configure), and its answer drives:
//   - clangd: the folder's compile_commands.json (else one written from the
//     answer into blit's cache), and --query-driver with its compilers;
//   - the test list: CTest's tests of that folder alone;
//   - the assembly view: that folder's commands first;
//   - Run: a task for each of its executables (F5 debugs them);
//   - the Build tab's Target row: its targets, read from the answer.
#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>

#include "app.hpp"
#include "build.hpp"
#include "cmakeproj.hpp"
#include "fsio.hpp"
#include "isa.hpp"
#include "json.hpp"
#include "libraries.hpp"
#include "remote.hpp"

namespace blit {

namespace {

// (Kept for the session's life and in blit's cache: each project's folder and its active build folder.)
std::mutex g_mu;
std::map<std::string, std::string> g_active;
bool g_loaded = false;

std::string active_file() { return cache_dir() + "/cmake-active"; }

void load_active() {
    if (g_loaded) return;
    g_loaded = true;
    std::string text;
    if (!fs_read(active_file(), &text)) return;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        const std::string line = text.substr(at, nl - at);
        at = nl + 1;
        if (const size_t tab = line.find('\t'); tab != std::string::npos) g_active[line.substr(0, tab)] = line.substr(tab + 1);
    }
}

void save_active() {
    std::string text, err;
    for (const auto& [root, dir] : g_active) text += root + "\t" + dir + "\n";
    fs_write(active_file(), text, &err);
}

}  // namespace

std::string cmake_active(const std::string& root) {
    std::lock_guard l(g_mu);
    load_active();
    const auto it = g_active.find(root);
    return it == g_active.end() ? std::string() : it->second;
}

void cmake_active_set(const std::string& root, const std::string& dir) {
    std::lock_guard l(g_mu);
    load_active();
    if (dir.empty()) g_active.erase(root);
    else g_active[root] = dir;
    save_active();
}

// The active build folder's whole path ("" if none is chosen).
std::string cmake_active_build(const std::string& root) {
    const std::string dir = cmake_active(root);
    return dir.empty() ? std::string() : dir.starts_with('/') ? dir : root + "/" + dir;
}

// The build folder whose executables Run offers: the active one, else,
// with none chosen and no presets, the folder the Build tab's own Build
// configures ("build"), once it is there.
std::string cmake_run_build(const std::string& root) {
    if (std::string active = cmake_active_build(root); !active.empty()) return active;
    if (fs_kind(root + "/CMakePresets.json") == 1 || fs_kind(root + "/CMakeUserPresets.json") == 1) return {};
    return fs_kind(root + "/build") == 2 ? root + "/build" : std::string();
}

// The compile_commands.json clangd is given for the project: the active
// folder's own, else one written from CMake's answer (in blit's cache);
// "" for none. And the compilers it was made with.
std::string cmake_compile_db_dir(const std::string& root, std::vector<std::string>* compilers) {
    const std::string build = cmake_active_build(root);
    if (build.empty()) return {};
    CmakeModel m;
    std::string why;
    const bool known = cmake_read(build, &m, &why);
    if (known && compilers)
        for (const auto& [lang, path] : m.compilers) compilers->push_back(path);
    if (fs_kind(build + "/compile_commands.json") == 1) return build;
    if (!known) return {};
    const std::string dir = cache_dir() + "/cmake/" + std::to_string(std::hash<std::string>{}(build));
    std::string err, had;
    const std::string db = cmake_compile_db(m);
    if (!fs_read(dir + "/compile_commands.json", &had, 256u << 20) || had != db)
        if (!fs_mkdirs(dir, &err) || !fs_write(dir + "/compile_commands.json", db, &err)) return {};
    return dir;
}

namespace {

const char kHipStub[] = {
#embed "hipstub/hip/hip_runtime.h"
    , 0};

// The folder of Blit's stand-in for <hip/hip_runtime.h> (written once to
// the cache), or empty if it could not be.
std::string hip_stub_dir() {
    const std::string dir = cache_dir() + "/hip-stub";
    std::string had, err;
    const std::string_view text(kHipStub);
    if (fs_read(dir + "/hip/hip_runtime.h", &had, 1u << 20) && had == text) return dir;
    if (!fs_mkdirs(dir + "/hip", &err) || !fs_write(dir + "/hip/hip_runtime.h", text, &err) ||
        !fs_write(dir + "/hip/hip_runtime_api.h", "#pragma once\n#include <hip/hip_runtime.h>\n", &err))
        return {};
    return dir;
}

// clangd's flags for a file its database has no command for (or with no
// database): `flags` added to its initializationOptions' fallbackFlags,
// unless its settings name some already.
void clangd_fallback_flags(LspServer* s, const std::vector<std::string>& flags) {
    json::Doc doc;
    if (s->init_options.empty()) s->init_options = "{}";
    if (!doc.parse(s->init_options) || !doc.root().is_object() || doc.root()["fallbackFlags"].exists()) return;
    json::Writer w;
    w.begin_array();
    for (const std::string& f : flags) w.value(f);
    w.end_array();
    const size_t brace = s->init_options.find('{');
    const bool empty = doc.root().size() == 0;
    s->init_options.insert(brace + 1, "\"fallbackFlags\":" + w.out + (empty ? "" : ","));
}

}  // namespace

namespace {

// A compile database's commands without the flags GCC has and clangd does
// not ("Unknown argument" errors on every file): "" when it has none.
std::string db_without_gcc_flags(const std::string& text) {
    static const char* const kGccOnly[] = {"-fcallgraph-info", "-fno-tree-switch-conversion", "-fstrict-volatile-bitfields", "-mlongcalls",
                                           "-fanalyzer", "-fconserve-stack", "-fno-allow-store-data-races", "-fcond-mismatch", "-fno-tree-loop-distribute-patterns",
                                           "-mtext-section-literals", "-fno-shrink-wrap", "-fipa-pta"};
    if (std::ranges::none_of(kGccOnly, [&](const char* f) { return text.find(f) != std::string::npos; })) return {};
    std::string out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        bool cut = false;
        // (A flag starts after a space or a quote: in "command" a word, in "arguments" a string of its own.)
        if ((text[i] == '-') && i > 0 && (text[i - 1] == ' ' || text[i - 1] == '"'))
            for (const char* f : kGccOnly) {
                const size_t n = std::strlen(f);
                if (text.compare(i, n, f) != 0) continue;
                size_t e = i + n;
                if (e < text.size() && text[e] != ' ' && text[e] != '"' && text[e] != '=') continue;  // (another flag that starts so)
                while (e < text.size() && text[e] != ' ' && text[e] != '"') ++e;
                if (text[i - 1] == '"' && e < text.size() && text[e] == '"') {  // an argument of its own: it, its comma and what is after it go
                    size_t after = e + 1;
                    while (after < text.size() && (text[after] == ' ' || text[after] == '\n')) ++after;
                    if (after < text.size() && text[after] == ',') {
                        ++after;
                        while (after < text.size() && (text[after] == ' ' || text[after] == '\n')) ++after;
                        if (after < text.size() && text[after] == '"') {
                            out.pop_back();  // (its opening quote)
                            i = after;
                            cut = true;
                            break;
                        }
                    }
                    if (after < text.size() && text[after] == ']') {  // the last of its list: the comma before it goes
                        out.pop_back();
                        while (!out.empty() && (out.back() == ' ' || out.back() == '\n')) out.pop_back();
                        if (!out.empty() && out.back() == ',') out.pop_back();
                        i = e + 1;
                        cut = true;
                    }
                    break;
                }
                if (!out.empty() && out.back() == ' ') out.pop_back();  // a word: it and the space before it
                i = e;
                cut = true;
                break;
            }
        if (!cut) out += text[i++];
    }
    return out == text ? std::string() : out;
}

}  // namespace

// clangd for the working folder's project: its active configuration's
// commands (--compile-commands-dir), and --query-driver for the compilers
// in them (a cross compiler's own headers and target, which clangd does not
// know without it). Not where its settings give either already. Where ROCm
// is not installed, HIP's files read with a stand-in for its runtime header
// (in the commands, and in the fallbackFlags for a file with none).
void App::cmake_server_args(LspServer* s) {
    if (s->name != "clangd" || s->command.empty()) return;
    const std::string* root = panel_root();
    if (root && is_remote(*root)) return;
    // (Where ROCm is not installed, as on a Mac whose HIP is built on another
    // machine: HIP read without its headers, with Blit's stand-in for them.)
    const std::string stub = rocm_root("").empty() ? hip_stub_dir() : std::string();
    if (!stub.empty()) clangd_fallback_flags(s, hip_flags_without_rocm(stub));
    if (!root) return;
    std::vector<std::string> compilers;
    const std::string db = cmake_compile_db_dir(*root, &compilers);
    const bool has_db = std::ranges::any_of(s->command, [](const std::string& w) { return w.starts_with("--compile-commands-dir"); });
    const bool has_driver = std::ranges::any_of(s->command, [](const std::string& w) { return w.starts_with("--query-driver"); });
    if (!db.empty() && !has_db) {
        std::string dir = db, text, had, err;
        if (fs_read(db + "/compile_commands.json", &text, 256u << 20)) {
            // (A copy clangd reads, where the build's is not as clangd takes
            // it: HIP's without ROCm, and GCC's own flags clangd calls errors
            // on line 1 of every file, as a firmware's -fcallgraph-info.)
            std::string without = stub.empty() ? std::string() : hip_db_without_rocm(text, stub);
            if (std::string clean = db_without_gcc_flags(without.empty() ? text : without); !clean.empty()) without = std::move(clean);
            dir = cache_dir() + "/cmake-hip/" + std::to_string(std::hash<std::string>{}(db));
            if (without.empty()) dir = db;
            else if (!fs_read(dir + "/compile_commands.json", &had, 256u << 20) || had != without)
                if (!fs_mkdirs(dir, &err) || !fs_write(dir + "/compile_commands.json", without, &err)) dir = db;
        }
        s->command.push_back("--compile-commands-dir=" + dir);
    }
    if (!has_driver) {
        // (From the database's commands too: the first word of each, where it is a whole path.)
        if (!db.empty()) {
            std::string text;
            json::Doc doc;
            if (fs_read(db + "/compile_commands.json", &text, 256u << 20) && doc.parse(text))
                for (const json::Value c : doc.root()) {
                    std::string first;
                    if (c["arguments"].is_array() && c["arguments"].size()) first = std::string(c["arguments"].at(0).str());
                    else first = std::string(c["command"].str()).substr(0, std::string(c["command"].str()).find(' '));
                    if (first.size() > 1 && (first.front() == '\'' || first.front() == '"')) first = first.substr(1, first.size() - 2);
                    if (first.starts_with('/') && std::ranges::find(compilers, first) == compilers.end()) compilers.push_back(first);
                    if (compilers.size() > 16) break;
                }
        }
        std::string list;
        for (const std::string& c : compilers) list += (list.empty() ? "" : ",") + c;
        if (!list.empty()) s->command.push_back("--query-driver=" + list);
    }
}

// "Choose the CMake configuration…": the project's configure presets (as
// `cmake --list-presets` gives them, else as its presets files name them)
// and the folders it was configured in; the one chosen is the project's
// active one, asked about through CMake's file API, and configured now if
// it has not been since (so that CMake answers).
void App::cmake_choose() {
    const std::string* rootp = panel_root();
    if (!rootp) return notify("No folder open", 1);
    const std::string root = *rootp;
    if (fs_kind(root + "/CMakeLists.txt") != 1) return notify("Not a CMake project: no CMakeLists.txt in " + root, 1);
    script_run({"cmake", "--list-presets"}, root, [this, root](int code, const std::string& out, const std::string&) {
        struct Choice {
            std::string shown, dir, configure;  // (configure: the Build tab's task that configures it)
        };
        std::vector<Choice> choices;
        std::vector<std::string> presets = code == 0 ? cmake_listed_presets(out) : cmake_preset_names(root);
        for (const std::string& p : presets) {
            const std::string dir = cmake_preset_dir(root, p);
            choices.push_back({"Preset " + p + (dir.empty() ? "" : "  \xC2\xB7 " + dir), dir, "Configure (" + p + ")"});
        }
        auto configured = [&](const std::string& d) { return fs_kind(root + "/" + d + "/CMakeCache.txt") == 1; };
        for (const FsEntry& e : fs_list(root)) {
            if (!e.dir || !(e.name.starts_with("build") || e.name.starts_with("cmake-build") || e.name == "out")) continue;
            std::vector<std::string> dirs;
            if (configured(e.name)) dirs.push_back(e.name);
            else
                for (const FsEntry& in : fs_list(root + "/" + e.name))
                    if (in.dir && configured(e.name + "/" + in.name)) dirs.push_back(e.name + "/" + in.name);
            for (const std::string& d : dirs)
                if (std::ranges::none_of(choices, [&](const Choice& c) { return c.dir == d; }))
                    choices.push_back({"Folder " + d, d, d == "build" ? std::string("Configure") : "Configure (" + d + ")"});
        }
        if (choices.empty()) choices.push_back({"Folder build  \xC2\xB7 not configured yet", "build", "Configure"});
        const std::string now = cmake_active(root);
        std::vector<std::string> items;
        for (const Choice& c : choices) items.push_back((c.dir == now ? "\xE2\x97\x8F " : "  ") + c.shown);
        find_choose_item("CMake configuration", std::move(items), [this, root, choices](int i) {
            if (i < 0 || static_cast<size_t>(i) >= choices.size()) return;
            const Choice& c = choices[static_cast<size_t>(i)];
            if (c.dir.empty()) return notify("Its build folder is not known here (a binaryDir with $env{}): configure it with its task", 1);
            cmake_active_set(root, c.dir);
            const std::string build = root + "/" + c.dir;
            std::string why;
            if (!cmake_query(build, &why)) return notify("Cannot ask CMake about " + c.dir + ": " + why, 2);
            CmakeModel m;
            if (fs_kind(build + "/CMakeCache.txt") != 1 || !cmake_read(build, &m, &why)) {
                notify("CMake configuration: " + c.dir + ", configured now so that CMake describes it");
                if (!build_run_named(c.configure)) notify("No task " + c.configure + " in the Build tab", 1);
            } else {
                notify("CMake configuration: " + c.dir + (m.build_type.empty() ? "" : " (" + m.build_type + ")"));
            }
            build_changed();  // (its Run tasks and Target row from it)
            test_find();      // (its tests alone)
            if (cfg_.lsp) lsp_restart();  // (clangd given its commands)
        });
    });
}

// For the tests: the active configuration, its build type, and its targets
// (kind, and an executable's program); "db": clangd's database.
std::string App::cmake_dump(const std::string& what) {
    const std::string* root = panel_root();
    if (!root) return "no folder";
    if (what == "db") {  // (clangd's: the build folder's own, or one written; how many commands, and the compilers)
        std::vector<std::string> compilers;
        const std::string db = cmake_compile_db_dir(*root, &compilers);
        if (db.empty()) return "no database";
        std::string text;
        json::Doc doc;
        const size_t n = fs_read(db + "/compile_commands.json", &text, 256u << 20) && doc.parse(text) ? doc.root().size() : 0;
        std::string out = (db.starts_with(cache_dir()) ? "written" : "own") + std::string(" | ") + std::to_string(n) + " commands |";
        for (const std::string& c : compilers) out += " " + c.substr(c.rfind('/') + 1);
        return out;
    }
    const std::string build = cmake_active_build(*root);
    if (build.empty()) return "none";
    CmakeModel m;
    std::string why;
    if (!cmake_read(build, &m, &why)) return cmake_active(*root) + " | " + why;
    std::string out = cmake_active(*root) + " | " + m.build_type + " |";
    for (const CmakeTarget& t : m.targets) {
        if (t.type == "UTILITY") continue;
        out += " " + t.name + ":" + t.type;
        if (t.type == "EXECUTABLE" && !t.artifacts.empty()) out += "=" + t.artifacts[0].substr(t.artifacts[0].rfind('/') + 1);
    }
    return out;
}

}  // namespace blit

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
#include <cctype>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>

#include <sys/stat.h>

#include "builds.hpp"
#include "compat.hpp"  // (BLIT_HAS_EMBED)
#include "appcmake.hpp"
#include "build.hpp"
#include "cmakeproj.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "gpukit.hpp"
#include "isa.hpp"
#include "json.hpp"
#include "libraries.hpp"
#include "remote.hpp"
#include "trust.hpp"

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
    (void)fs_write(active_file(), text, &err);  // (remembered for the next blit only)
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

std::string cmake_choice(const std::string& root, const std::string& what) { return cmake_active(root + "\x1f" + what); }
void cmake_choice_set(const std::string& root, const std::string& what, const std::string& value) { cmake_active_set(root + "\x1f" + what, value); }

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

std::vector<std::string> CmakeFeature::programs() {
    std::vector<std::string> out;
    const std::string root = workspace_.build_root();
    if (!root.empty() && !is_remote(root)) {
        // (The active configuration's folder, else the usual ones.)
        std::vector<std::string> builds{cmake_active_build(root)};
        for (const char* b : {"build", "build/debug", "build/Debug"}) builds.push_back(root + "/" + b);
        for (const std::string& b : builds) {
            CmakeModel m;
            std::string why;
            if (b.empty() || !cmake_read(b, &m, &why)) continue;
            for (const CmakeTarget& t : m.targets)
                if (t.type == "EXECUTABLE")
                    for (const std::string& a : t.artifacts)
                        if (fs_kind(a) == 1 && std::ranges::find(out, a) == out.end()) out.push_back(a);
            break;
        }
    }
    if (const std::string made = build_.build_program(); !made.empty() && std::ranges::find(out, made) == out.end()) out.insert(out.begin(), made);
    return out;
}

// The compile_commands.json clangd is given for the project: the active
// folder's own, else one written from CMake's answer (in blit's cache);
// "" for none. And the compilers it was made with.
namespace {

// A file's or a folder's size and time of change, as a key ("" if it is not there).
std::string file_sig(const std::string& path) {
    struct stat st;
    if (::stat(path.c_str(), &st) != 0) return {};
#if defined(__APPLE__)
    const long long ns = static_cast<long long>(st.st_mtimespec.tv_sec) * 1'000'000'000ll + st.st_mtimespec.tv_nsec;
#else
    const long long ns = static_cast<long long>(st.st_mtim.tv_sec) * 1'000'000'000ll + st.st_mtim.tv_nsec;
#endif
    return std::to_string(ns) + ":" + std::to_string(static_cast<long long>(st.st_size));
}

// (What cmake_compile_db_dir keeps: worked out again.)
std::string cmake_compile_db_dir_read(const std::string& build, std::vector<std::string>* compilers);

}  // namespace

std::string cmake_compile_db_dir(const std::string& root, std::vector<std::string>* compilers) {
    const std::string build = cmake_active_build(root);
    if (build.empty()) return {};
    // (Kept from the last time it was worked out, while CMake's answer and
    // the folder's own database are as they were: each language server
    // started (each file opened) asks again, and reading CMake's answer is
    // a file a target, the database made from it up to 256 MB. Its index's
    // name changes at each configure, and the reply folder's time with it.)
    struct Kept {
        std::string key, dir;
        std::vector<std::string> compilers;
    };
    static std::mutex kept_mu;
    static std::map<std::string, Kept> kept;
    const std::string key = file_sig(build + "/.cmake/api/v1/reply") + "|" + file_sig(build + "/compile_commands.json") + "|" + cache_dir();
    {
        std::lock_guard lock(kept_mu);
        if (const auto it = kept.find(build); it != kept.end() && it->second.key == key && (it->second.dir.empty() || fs_kind(it->second.dir) == 2)) {
            if (compilers) compilers->insert(compilers->end(), it->second.compilers.begin(), it->second.compilers.end());
            return it->second.dir;
        }
    }
    std::vector<std::string> found;
    const std::string dir = cmake_compile_db_dir_read(build, &found);
    {
        std::lock_guard lock(kept_mu);
        kept[build] = {key, dir, found};
    }
    if (compilers) compilers->insert(compilers->end(), found.begin(), found.end());
    return dir;
}

namespace {

std::string cmake_compile_db_dir_read(const std::string& build, std::vector<std::string>* compilers) {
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

}  // namespace

namespace {

const char kHipStub[] = {
#if BLIT_HAS_EMBED
#embed "hipstub/hip/hip_runtime.h" suffix(, )
#else
#include "embed/hip_runtime.h.inc"
#endif
    0};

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

// A macOS SDK's C headers named as an include folder of the command's
// own ("-isystem .../MacOSX.sdk/usr/include", as a find_package gives
// them): GCC drops it, the compiler's own folder, but clang keeps it ahead
// of the C++ library's headers, whose <cstdlib> then finds the wrong
// <stdlib.h> ("unknown type name 'ldiv_t'", "<cctype> tried including
// <ctype.h> but didn't find libc++'s <ctype.h> header"). Whether `dir` is one.
bool sdk_c_headers(std::string_view dir) {
    while (dir.size() > 1 && dir.back() == '/') dir.remove_suffix(1);
    return dir.ends_with(".sdk/usr/include");
}

// A compile database's commands without the SDK's C headers as one of
// their include folders: "" when none has them.
std::string db_without_sdk_includes(const std::string& text) {
    if (text.find(".sdk/usr/include") == std::string::npos) return {};
    json::Doc doc;
    if (!doc.parse(text) || !doc.root().is_array()) return {};
    bool changed = false;
    // (The words left: "-isystem DIR", "-isystemDIR", "-I DIR", "-IDIR" for the SDK's go.)
    auto keep = [&](const std::vector<std::string>& words) {
        std::vector<std::string> out;
        for (size_t i = 0; i < words.size(); ++i) {
            const std::string& w = words[i];
            size_t gone = 0;  // (words that go: 2 for "-isystem DIR", 1 for "-isystemDIR")
            for (const char* flag : {"-isystem", "-I"})
                if (const size_t n = std::strlen(flag); !gone && w.starts_with(flag)) {
                    if (w.size() == n && i + 1 < words.size() && sdk_c_headers(words[i + 1])) gone = 2;
                    else if (w.size() > n && sdk_c_headers(std::string_view(w).substr(n))) gone = 1;
                }
            if (!gone) out.push_back(w);
            else changed = true, i += gone - 1;
        }
        return out;
    };
    json::Writer wr;
    wr.begin_array();
    for (const json::Value c : doc.root()) {
        wr.begin_object();
        for (const json::Value m : c) {
            wr.key(m.key());
            if (m.key() == "arguments" && m.is_array()) {
                std::vector<std::string> words;
                for (const json::Value a : m) words.emplace_back(a.str());
                wr.begin_array();
                for (const std::string& w : keep(words)) wr.value(w);
                wr.end_array();
            } else if (m.key() == "command" && m.is_string()) {
                // (Its words split at spaces: a word with a space in it, quoted, is kept as it is.)
                std::vector<std::string> words;
                const std::string_view cmd = m.str();
                for (size_t at = 0; at < cmd.size();) {
                    const size_t e = std::min(cmd.find(' ', at), cmd.size());
                    if (e > at) words.emplace_back(cmd.substr(at, e - at));
                    at = e + 1;
                }
                std::string out;
                for (const std::string& w : keep(words)) out += (out.empty() ? "" : " ") + w;
                wr.value(out);
            } else {
                std::string raw;
                json::dump(raw, m);
                wr.raw(raw);
            }
        }
        wr.end_object();
    }
    wr.end_array();
    return changed ? wr.out + "\n" : std::string();
}

// The folder of the compile database clangd is to read for the one in
// `db`: a copy in blit's cache where the build's is not as clangd takes it
// (HIP's without ROCm, GCC's own flags clangd calls errors on line 1 of
// every file, as a firmware's -fcallgraph-info, a macOS SDK's C headers
// named; HIP's commands made for the host's or a GPU's view as the project
// chose, appgpukit.cpp), else `db` itself.
std::string clangd_db_dir(const std::string& db, const std::string& stub, const std::string& pass, const std::string& arch) {
    std::string text, had, err;
    if (!fs_read(db + "/compile_commands.json", &text, 256u << 20)) return db;
    // (HIP's flags only where it has HIP's files: a C++ project's commands as they are.)
    const bool hip = text.find(".hip\"") != std::string::npos || text.find("-x hip") != std::string::npos || text.find("\"hip\"") != std::string::npos;
    std::string without = stub.empty() || !hip ? std::string() : hip_db_without_rocm(text, stub);
    if (std::string clean = db_without_gcc_flags(without.empty() ? text : without); !clean.empty()) without = std::move(clean);
    if (std::string clean = db_without_sdk_includes(without.empty() ? text : without); !clean.empty()) without = std::move(clean);
    if (!pass.empty())
        if (std::string passed = hip_db_with_pass(without.empty() ? text : without, pass, arch); !passed.empty()) without = std::move(passed);
    if (without.empty()) return db;
    const std::string dir = cache_dir() + "/cmake-hip/" + std::to_string(std::hash<std::string>{}(db));
    if (!fs_read(dir + "/compile_commands.json", &had, 256u << 20) || had != without)
        if (!fs_mkdirs(dir, &err) || !fs_write(dir + "/compile_commands.json", without, &err)) return db;
    return dir;
}

}  // namespace

namespace {

// A program whose name says it is a compiler (gcc, g++, clang, clang++, cc,
// c++, a cross compiler's arm-none-eabi-gcc, emcc, hipcc, nvcc, icx ...):
// what --query-driver may run. Not python or sh, which run a file named in
// their arguments (clangd's `-x c++` makes that a file in the project).
bool compiler_named(const std::string& path) {
    std::string name = path.substr(path.find_last_of('/') + 1);
    while (!name.empty() && (std::isdigit(static_cast<unsigned char>(name.back())) || name.back() == '.' || name.back() == '-')) name.pop_back();  // (gcc-14, clang++-19)
    if (name.ends_with("cc") || name.ends_with("++") || name.ends_with("clang")) return true;
    for (const char* n : {"icx", "icpx", "icpc", "armcl", "xlc", "xlC"})
        if (name == n) return true;
    return false;
}

}  // namespace

// clangd for the working folder's project: its active configuration's
// commands (--compile-commands-dir), and --query-driver for the compilers
// in them (a cross compiler's own headers and target, which clangd does not
// know without it). Not where its settings give either already. Where ROCm
// is not installed, HIP's files read with a stand-in for its runtime header
// (in the commands, and in the fallbackFlags for a file with none).
void CmakeFeature::server_args(LspServer* s) {
    if (s->name != "clangd" || s->command.empty()) return;
    const std::string* root = workspace_.open_folder();
    if (root && is_remote(*root)) return;
    // (Where ROCm is not installed, as on a Mac whose HIP is built on another
    // machine: HIP read without its headers, with Blit's stand-in for them.)
    const std::string stub = rocm_root("").empty() ? hip_stub_dir() : std::string();
    if (!stub.empty()) clangd_fallback_flags(s, hip_flags_without_rocm(stub));
    if (!root) return;
    std::vector<std::string> compilers;
    const std::string db = cmake_compile_db_dir(*root, &compilers);
    // (HIP's files read as the host's compile or a GPU's, as the project
    // chose: its database's HIP commands made so, appgpukit.cpp.)
    std::string arch;
    const std::string pass = perf_.gpu_hip_pass(&arch);
    const bool has_db = std::ranges::any_of(s->command, [](const std::string& w) { return w.starts_with("--compile-commands-dir"); });
    const bool has_driver = std::ranges::any_of(s->command, [](const std::string& w) { return w.starts_with("--query-driver"); });
    // (With no configuration chosen, the database clangd finds by itself:
    // the folder's compile_commands.json, else build/'s; given to it only
    // where its copy has to be changed.)
    std::string found = db;
    if (found.empty())
        for (const std::string& at : {*root, *root + "/build"})
            if (fs_kind(at + "/compile_commands.json") == 1) {
                found = at;
                break;
            }
    if (!found.empty() && !has_db)
        if (const std::string dir = clangd_db_dir(found, stub, pass, arch); !db.empty() || dir != found) s->command.push_back("--compile-commands-dir=" + dir);
    // (clangd runs each --query-driver program to ask it for its headers,
    // and compile_commands.json can name any program: so none from a folder
    // that is not trusted (its database and its build folder's CMake answer
    // are its own, trust.hpp), and in one that is, only programs named as
    // compilers are.)
    if (folder_held_back(*root)) compilers.clear();
    else if (!has_driver) {
        // (From the database's commands too: the first word of each, where it
        // is a whole path. A Homebrew GCC's commands read without GCC's own
        // headers are read with libc++'s, and the SDK's C headers ahead of them.)
        const std::string& from = found;
        if (!from.empty()) {
            std::string text;
            json::Doc doc;
            if (fs_read(from + "/compile_commands.json", &text, 256u << 20) && doc.parse(text))
                for (const json::Value c : doc.root()) {
                    std::string first;
                    if (c["arguments"].is_array() && c["arguments"].size()) first = std::string(c["arguments"].at(0).str());
                    else first = std::string(c["command"].str()).substr(0, std::string(c["command"].str()).find(' '));
                    if (first.size() > 1 && (first.front() == '\'' || first.front() == '"')) first = first.substr(1, first.size() - 2);
                    if (first.starts_with('/') && std::ranges::find(compilers, first) == compilers.end()) compilers.push_back(first);
                    if (compilers.size() > 16) break;
                }
        }
    }
    if (!has_driver) {
        std::string list;
        for (const std::string& c : compilers)
            if (compiler_named(c)) list += (list.empty() ? "" : ",") + c;
        if (!list.empty()) s->command.push_back("--query-driver=" + list);
    }
}

// "Choose the CMake configuration…": the project's configure presets (as
// `cmake --list-presets` gives them, else as its presets files name them)
// and the folders it was configured in; the one chosen is the project's
// active one, asked about through CMake's file API, and configured now if
// it has not been since (so that CMake answers).
void CmakeFeature::choose() {
    const std::string* rootp = workspace_.open_folder();
    if (!rootp) return status_.notify("No folder open", 1);
    const std::string root = *rootp;
    if (fs_kind(root + "/CMakeLists.txt") != 1) return status_.notify("Not a CMake project: no CMakeLists.txt in " + root, 1);
    struct Choice {
        std::string shown, dir, configure;  // (configure: the Build tab's task that configures it)
    };
    // (The list open at once, saying what it waits for, as cmake answers in
    // a second or so: what is typed meanwhile is the list's.)
    auto choices = std::make_shared<std::vector<Choice>>();
    status_.find_live_rows("CMake configuration", [](const std::string&) {}, [this, root, choices](int i) {
        if (i < 0 || static_cast<size_t>(i) > choices->size()) return;
        if (static_cast<size_t>(i) == choices->size()) return new_config(root);  // (the last: a new one)
        const Choice& c = (*choices)[static_cast<size_t>(i)];
        if (c.dir.empty()) return status_.notify("Its build folder is not known here (a binaryDir with $env{}): configure it with its task", 1);
        cmake_active_set(root, c.dir);
        const std::string build = root + "/" + c.dir;
        std::string why;
        if (!cmake_query(build, &why)) return status_.notify("Cannot ask CMake about " + c.dir + ": " + why, 2);
        CmakeModel m;
        if (fs_kind(build + "/CMakeCache.txt") != 1 || !cmake_read(build, &m, &why)) {
            status_.notify("CMake configuration: " + c.dir + ", configured now so that CMake describes it");
            // (Its task, or, the Build tab not having listed it yet, CMake's configure of it as it is.)
            if (!build_.build_run_named(c.configure)) tasks_.run_command(root, "cmake -S . -B " + sh_word(c.dir), c.configure);
        } else {
            status_.notify("CMake configuration: " + c.dir + (m.build_type.empty() ? "" : " (" + m.build_type + ")"));
        }
        build_.build_changed();  // (its Run tasks and Target row from it)
        tests_.tests_find();      // (its tests alone)
        if (workspace_.config().lsp) code_.restart_servers();  // (clangd given its commands)
    });
    input_.find_wait("Listing the presets\xE2\x80\xA6");
    tasks_.host_run("", {"cmake", "--list-presets"}, root, [this, root, choices](int code, const std::string& out, const std::string&) {
        std::vector<Choice>& list = *choices;
        std::vector<std::string> presets = code == 0 ? cmake_listed_presets(out) : cmake_preset_names(root);
        for (const std::string& p : presets) {
            const std::string dir = cmake_preset_dir(root, p);
            list.push_back({"Preset " + p + (dir.empty() ? "" : "  \xC2\xB7 " + dir), dir, "Configure (" + p + ")"});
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
                if (std::ranges::none_of(list, [&](const Choice& c) { return c.dir == d; }))
                    list.push_back({"Folder " + d, d, d == "build" ? std::string("Configure") : "Configure (" + d + ")"});
        }
        if (list.empty()) list.push_back({"Folder build  \xC2\xB7 not configured yet", "build", "Configure"});
        const std::string now = cmake_active(root);
        std::vector<std::string> items;
        for (const Choice& c : list) items.push_back((c.dir == now ? "\xE2\x97\x8F " : "  ") + c.shown);
        items.push_back("  New configuration\xE2\x80\xA6 (another compiler, another build type)");
        if (input_.find_waiting("CMake configuration")) status_.find_set_items(std::move(items));
    });
}

// A new build folder: a compiler of those installed (Apple's clang, GCC's
// g++-NN, Homebrew's LLVM...), a build type and a folder's name; configured
// with them, and made the active configuration.
void CmakeFeature::new_config(const std::string& root) {
    struct Compiler {
        std::string shown, cc, cxx;
    };
    std::vector<Compiler> found;
    auto have = [](const std::string& p) { return fs_kind(p) == 1; };
    std::vector<std::string> dirs;
    if (const char* path = std::getenv("PATH"))
        for (std::string_view rest = path; !rest.empty();) {
            const size_t colon = rest.find(':');
            dirs.emplace_back(rest.substr(0, colon));
            rest = colon == std::string_view::npos ? std::string_view() : rest.substr(colon + 1);
        }
    for (const char* extra : {"/opt/homebrew/opt/llvm/bin", "/usr/local/opt/llvm/bin", "/opt/homebrew/bin", "/usr/bin"}) dirs.emplace_back(extra);
    std::vector<std::string> seen;
    for (const std::string& d : dirs) {
        for (const FsEntry& e : fs_list(d)) {
            if (e.dir) continue;
            std::string c;
            const std::string& n = e.name;
            if (n == "g++" || (n.starts_with("g++-") && n.size() <= 7 && std::isdigit(static_cast<unsigned char>(n[4])))) c = "gcc" + n.substr(3);
            else if (n == "clang++" || (n.starts_with("clang++-") && n.size() <= 11 && std::isdigit(static_cast<unsigned char>(n[8])))) c = "clang" + n.substr(7);
            else continue;
            const std::string cxx = d + "/" + n, cc = d + "/" + c;
            if (!have(cc) || std::ranges::find(seen, cxx) != seen.end()) continue;
            seen.push_back(cxx);
            std::string shown = n + "  \xC2\xB7 " + d;
            if (d.find("/llvm/") != std::string::npos) shown = "LLVM's " + shown;
            found.push_back({shown, cc, cxx});
        }
    }
    if (found.empty()) return status_.notify("No C++ compiler found (g++, clang++) on the PATH", 1);
    std::vector<std::string> items;
    for (const Compiler& c : found) items.push_back(c.shown);
    status_.choose("New CMake configuration: the compiler", std::move(items), [this, root, found](int i) {
        if (i < 0 || static_cast<size_t>(i) >= found.size()) return;
        const Compiler c = found[static_cast<size_t>(i)];
        static const char* const kTypes[] = {"Debug", "Release", "RelWithDebInfo", "MinSizeRel"};
        status_.choose("New CMake configuration: the build type", {kTypes[0], kTypes[1], kTypes[2], kTypes[3]}, [this, root, c](int k) {
            if (k < 0 || k >= 4) return;
            const std::string type = kTypes[k];
            std::string name = c.cxx.substr(c.cxx.find_last_of('/') + 1);
            name = name.starts_with("g++") ? "gcc" + name.substr(3) : "clang" + name.substr(7);
            for (char& ch : name)
                if (ch == '+') ch = 'p';
            std::string suggest = "build-" + name + (type == "Debug" ? "" : "-" + type);
            for (char& ch : suggest) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            status_.ask("New CMake configuration: its folder", suggest, [this, root, c, type](const std::string& dir) {
                if (dir.empty()) return;
                cmake_active_set(root, dir);
                std::string why;
                cmake_query(root + "/" + dir, &why);  // (so that the configure answers what blit asks of it)
                tasks_.run_command(root, "cmake -S . -B " + sh_word(dir) + " -DCMAKE_BUILD_TYPE=" + type + " -DCMAKE_C_COMPILER=" + sh_word(c.cc) + " -DCMAKE_CXX_COMPILER=" + sh_word(c.cxx) + " -DCMAKE_EXPORT_COMPILE_COMMANDS=ON", "Configure (" + dir + ")");
                status_.notify("CMake configuration: " + dir + " (" + type + ", " + c.cxx.substr(c.cxx.find_last_of('/') + 1) + "), configured now");
                build_.build_changed();
                tests_.tests_find();
            });
        });
    });
}

// For the tests: the active configuration, its build type, and its targets
// (kind, and an executable's program); "db": clangd's database.
std::string CmakeFeature::dump(const std::string& what) {
    const std::string* root = workspace_.open_folder();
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

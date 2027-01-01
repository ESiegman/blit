#include "appfilecompile.hpp"

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_set>
#include <utility>

#include <sys/stat.h>

#include "asm.hpp"
#include "bazel.hpp"
#include "cmakeproj.hpp"
#include "config.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "gpucode.hpp"
#include "ircompilers.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "workspace.hpp"

namespace blit {

namespace {

// Whether a compilation database on this machine has a command for `file`
// (its name as the database has it): 1 yes, 0 no, -1 it cannot be read.
// The files of the last few databases are kept, by when they were written,
// so that each file opened does not have all of a large one read again;
// asked for by several threads at once, it is read by one.
int database_has(const std::string& db, const std::string& file) {
    struct Kept {
        std::string db;
        i64 stamp = 0;
        u64 size = 0;
        std::shared_ptr<const std::unordered_set<std::string>> files;
    };
    static std::mutex mu;
    static std::vector<Kept> kept;  // (the one used last first)
    struct stat st{};
    if (::stat(db.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return -1;
    const i64 stamp = file_stamp(db);
    const u64 size = static_cast<u64>(st.st_size);
    std::lock_guard lock(mu);
    if (const auto it = std::ranges::find(kept, db, &Kept::db); it != kept.end()) {
        std::rotate(kept.begin(), it, it + 1);
        if (kept[0].stamp == stamp && kept[0].size == size) return kept[0].files->contains(file);
        kept.erase(kept.begin());
    }
    std::string text;
    if (!fs_read(db, &text, 256u << 20)) return -1;
    auto files = std::make_shared<std::unordered_set<std::string>>();
    for (CompileCommand& c : compile_commands_read(text))
        if (!c.words.empty()) files->insert(std::move(c.file));
    const bool has = files->contains(file);
    kept.insert(kept.begin(), {db, stamp, size, std::move(files)});
    if (kept.size() > 8) kept.pop_back();
    return has;
}

std::map<std::string, std::vector<std::string>>& options_kept() {
    static std::map<std::string, std::vector<std::string>> kept;  // (the main thread's)
    return kept;
}

}  // namespace

const std::vector<std::string>& file_options(const std::string& path) {
    static const std::vector<std::string> none;
    const auto it = options_kept().find(path);
    return it == options_kept().end() ? none : it->second;
}

void file_options_set(const std::string& path, std::vector<std::string> words) {
    if (words.empty()) options_kept().erase(path);
    else options_kept()[path] = std::move(words);
}

FileCompileAsk file_compile_ask(const std::string& path, Workspace& workspace) {
    return {path, workspace.build_root(), is_remote(path) ? std::vector<std::string>{} : workspace.config().compiler_builds, file_options(path)};
}

FileCompile file_compile(const FileCompileAsk& ask) {
    FileCompile c;
    std::vector<std::string> argv;
    const bool found = command_for(ask.path, ask.root, &argv, &c.dir, nullptr, &c.from);
    FileCompile out = file_compile(ask, std::move(argv), std::move(c.dir));
    out.found = found;
    out.from = std::move(c.from);
    return out;
}

FileCompile file_compile(const FileCompileAsk& ask, std::vector<std::string> command, std::string dir) {
    FileCompile c;
    c.found = true;
    c.command = without_launcher(std::move(command));
    c.extra = ask.extra;
    c.dir = std::move(dir);
    std::string host, there;
    // (A GPU's code is its vendor's driver's to compile, which knows its headers and libraries.)
    const bool gpu = gpu_vendor_of(c.command, split_remote(ask.path, &host, &there) ? there : ask.path) != nullptr;
    c.own = own_compilers(compiler_builds(ask.builds, ask.root), gpu ? std::vector<std::string>{} : c.command);
    for (const OwnCompiler& o : c.own.all)
        if (o.first) c.command = own_command(o, c.command);
    return c;
}

std::string llvm_program(const OwnCompilers& own, const std::string& name) {
    if (std::string mine = own.tool(name); !mine.empty()) return mine;
    if (!Engine::which("", name).empty()) return name;
    for (int v = 24; v >= 14; --v)
        if (const std::string n = name + "-" + std::to_string(v); !Engine::which("", n).empty()) return n;
    for (const char* dir : {"/opt/homebrew/opt/llvm/bin/", "/usr/local/opt/llvm/bin/", "/opt/rocm/llvm/bin/", "/usr/lib/llvm/bin/"})
        if (fs_kind(dir + name) == 1) return dir + name;
    return {};
}

// The command that compiles `file`, its outputs left out: its own from a
// compile_commands.json in its folder or one above it (or in a build folder
// of one, or one level into that: a preset's build/debug; the one its
// .clangd names first), else the plain compiler for its kind. False: not a
// file that has one. (db_seen: only whether a database has it is asked, not
// its command, and this is the one that has it, or with false the first there is; from: the
// build folder it is of.)
bool command_for(const std::string& file, const std::string& root, std::vector<std::string>* argv, std::string* dir, std::string* db_seen, std::string* from) {
    // (Another machine's: its databases read there, and named by its own paths.)
    std::string host, there;
    const bool far = split_remote(file, &host, &there);
    const std::string& named = far ? there : file;
    // (True: it has the file's command, `argv`, unless only that is asked.)
    const auto has_command = [&](const std::string& db) {
        if (!is_remote(db)) {
            const int has = database_has(db, named);
            if (has >= 0 && db_seen && db_seen->empty()) *db_seen = db;
            if (has != 1) return false;
            if (db_seen) return true;
        }
        std::string text;
        if (!fs_read(db, &text, 256u << 20)) return false;
        if (db_seen && db_seen->empty()) *db_seen = db;
        return asm_command(text, named, argv, dir, AsmKind::kIr);
    };
    const auto found_in = [&](const std::string& db, const std::string& build) {
        if (db_seen) *db_seen = db;
        if (from) *from = build;
        return true;
    };
    // (The active CMake configuration's first: its own database, else the one written from CMake's answer.)
    if (!root.empty() && !is_remote(root)) {
        const std::string build = cmake_active_build(root);
        for (const std::string& db : {build + "/compile_commands.json", cache_dir() + "/cmake/" + std::to_string(std::hash<std::string>{}(build)) + "/compile_commands.json"}) {
            if (!build.empty() && has_command(db)) return found_in(db, build);
        }
        // (Then the one made of what Bazel said: appbazel.cpp.)
        if (const std::string made = bazel_db_made(root); build.empty() && !made.empty())
            if (has_command(made + "/compile_commands.json")) return found_in(made + "/compile_commands.json", made);
    }
    for (std::string at = parent_of(file); !at.empty();) {
        std::vector<std::string> dbs{at + "/compile_commands.json"};
        if (std::string clangd; fs_read(at + "/.clangd", &clangd, 64u << 10))
            if (const size_t key = clangd.find("CompilationDatabase:"); key != std::string::npos) {
                std::string db = clangd.substr(key + 20, clangd.find('\n', key) - key - 20);
                std::erase_if(db, [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '"' || c == '\''; });
                if (!db.empty()) dbs.insert(dbs.begin(), (db.starts_with('/') ? db : at + "/" + db) + "/compile_commands.json");
            }
        for (const FsEntry& e : fs_list(at)) {
            if (!e.dir || !e.name.starts_with("build")) continue;
            dbs.push_back(at + "/" + e.name + "/compile_commands.json");
            for (const FsEntry& in : fs_list(at + "/" + e.name))
                if (in.dir) dbs.push_back(at + "/" + e.name + "/" + in.name + "/compile_commands.json");
        }
        for (const std::string& db : dbs) {
            if (has_command(db)) return found_in(db, parent_of(db));
        }
        if (at == root || at == "/") break;
        const std::string up = parent_of(at);
        if (up == at) break;
        at = up;
    }
    if (db_seen) return false;  // (asked only whether a database has it)
    const std::string ext = file.substr(std::min(file.size(), file.find_last_of('.') + 1));
    const bool c = ext == "c", cpp = ext == "cpp" || ext == "cc" || ext == "cxx" || ext == "c++" || ext == "mm";
    *dir = parent_of(named);
    if (from) from->clear();  // (no build's: the plain compiler's)
    if (ext == "hip") return *argv = {"hipcc", "-x", "hip", "-O2", named}, true;  // (ROCm's compiler driver: its own include paths and libraries)
    if (!c && !cpp && ext != "m") return false;
    *argv = {c || ext == "m" ? "cc" : "c++", "-O2", named};
    if (cpp) argv->insert(argv->begin() + 1, "-std=c++20");
    return true;
}

// The compile_commands.json clangd would find for a file (as command_for
// looks), and its text; empty: none has it.
std::string database_for(const std::string& file, const std::string& root, std::string* text) {
    std::string seen;
    std::vector<std::string> argv;
    std::string dir;
    if (!command_for(file, root, &argv, &dir, &seen) || seen.empty() || !fs_read(seen, text, 256u << 20)) return {};
    return seen;
}

// Whether a compile_commands.json clangd would find has a command for the
// file (as command_for looks): 1 yes, 0 one is there without it (*db which), -1 none is there.
int compile_command_known(const std::string& file, const std::string& root, std::string* db) {
    std::vector<std::string> argv;
    std::string dir, seen;
    // (A file named from the current folder, "./build/...": whole, as the database's entries are.)
    const std::string whole = is_remote(file) ? file : full_path(file);
    if (command_for(whole, root.empty() || is_remote(root) ? root : full_path(root), &argv, &dir, &seen)) return 1;
    if (db) *db = seen;
    return seen.empty() ? -1 : 0;
}

// The compile_commands.json clangd would find for a file (as command_for
// looks), whether it has the file or not: "" for none (appclang.cpp).
std::string compile_database_path(const std::string& file, const std::string& root) {
    std::vector<std::string> argv;
    std::string dir, seen;
    command_for(file, root, &argv, &dir, &seen);
    return seen;
}

}  // namespace blit

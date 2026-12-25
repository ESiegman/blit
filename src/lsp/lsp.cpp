#include "lsp.hpp"

#include "shell.hpp"
#include "remote.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>

#include "cxxmodules.hpp"
#include "filewatch.hpp"
#include "finder.hpp"
#include "fsio.hpp"
#include "process.hpp"
#include "json.hpp"
#include "matlab.hpp"
#include "strutil.hpp"
#include "windowshost.hpp"

#if !defined(_WIN32)
#include <cerrno>
#include <climits>
#include <csignal>
#include <dirent.h>
#include <fcntl.h>
#include <ctime>
#include <poll.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace blit {

using json::Value;

// ---------------------------------------------------------------- servers

const std::vector<LspServer>& builtin_lsp_servers() {
    // Each server's usual command line. Where several servers handle one
    // language, the first one that is installed is used.
    static const std::vector<LspServer> list = {
        // (clangd indexes the whole project in the background, so that
        // references, rename and the counts reach files that are not open:
        // at its own low priority (the lowest on Linux), on four threads at
        // most whatever the machine, so that it never competes much with a
        // build; those four are its workers for the open files too. Only
        // flags clangd 14 knows, Ubuntu 22.04's and Debian 12's: it stops at
        // one it does not, so --background-index-priority, which came in
        // 15, is not given. How far it has got comes as $/progress, shown
        // beside its name.)
        // (CUDA too, by the name VS Code gives it. HIP's files are C++'s to
        // the servers: lsp_language.)
        {"clangd", {"clangd", "--background-index", "-j=4"}, {"c", "cpp", "cuda"},
         {"compile_commands.json", "compile_flags.txt", ".clangd", ".git"}, "", "", true, {{"cuda", "cuda-cpp"}}, {}, {}},
        {"pyright", {"pyright-langserver", "--stdio"}, {"python"},
         {"pyproject.toml", "setup.py", "setup.cfg", "requirements.txt", "pyrightconfig.json", ".git"}, "", "", true, {}, {}, {}, {}, {}, {}, {}, {}, {}, 0,
         {"pyrightconfig.json", "pyproject.toml:[tool.pyright]"}},
        // (basedpyright in pyright's own mode, "standard", not its noisiest:
        // a project's [tool.basedpyright] or pyrightconfig.json says otherwise.)
        {"basedpyright", {"basedpyright-langserver", "--stdio"}, {"python"},
         {"pyproject.toml", "setup.py", "setup.cfg", "requirements.txt", "pyrightconfig.json", ".git"}, "",
         R"({"basedpyright":{"analysis":{"typeCheckingMode":"standard"}}})", true, {}, {}, {}, {}, {}, {}, {}, {}, {}, 0,
         {"pyrightconfig.json", "pyproject.toml:[tool.basedpyright]"}},
        // (ty, Astral's: a language server and a checker in one program.)
        {"ty", {"ty", "server"}, {"python"}, {"ty.toml", "pyproject.toml", "setup.py", "setup.cfg", "requirements.txt", ".git"}, "", "", true, {}, {}, {}, {}, {}, {}, {}, {}, {}, 0,
         {"ty.toml", "pyproject.toml:[tool.ty]", "pyproject.toml:[tool.ty."}, true},
        {"pylsp", {"pylsp"}, {"python"}, {"pyproject.toml", "setup.py", "setup.cfg", "requirements.txt", ".git"}, "", "", true, {}, {}, {}},
        // Ruff beside whichever of those is there: its problems, its
        // formatting and its fixes (alone, everything it does).
        {"ruff", {"ruff", "server"}, {"python"}, {"pyproject.toml", "ruff.toml", ".ruff.toml", ".git"}, "", "", true, {}, {"diagnostics", "formatting", "actions"}, {}},
        // JavaScript and TypeScript: TypeScript 7's own server where that is
        // the version there (tsc before it has none, and is passed over),
        // else vtsls, which is VS Code's and brings a TypeScript of its own,
        // else typescript-language-server, which needs a TypeScript before 7.
        {.name = "typescript", .command = {"tsc", "--lsp", "--stdio"}, .languages = {"typescript", "tsx", "javascript"},
         .roots = {"tsconfig.json", "jsconfig.json", "package.json", ".git"}, .init_options = "", .settings = "", .language_ids = {{"tsx", "typescriptreact"}},
         .roles = {}, .start_commands = {}, .package = "typescript", .package_major = 7},
        {.name = "vtsls", .command = {"vtsls", "--stdio"}, .languages = {"typescript", "tsx", "javascript"},
         .roots = {"tsconfig.json", "jsconfig.json", "package.json", ".git"}, .init_options = "", .settings = "", .language_ids = {{"tsx", "typescriptreact"}},
         .roles = {}, .start_commands = {}},
        {.name = "typescript-language-server", .command = {"typescript-language-server", "--stdio"}, .languages = {"typescript", "tsx", "javascript"},
         .roots = {"tsconfig.json", "jsconfig.json", "package.json", ".git"}, .init_options = "", .settings = "", .language_ids = {{"tsx", "typescriptreact"}},
         .roles = {}, .start_commands = {}},
        // For those projects' other files (init.lua too).
        {"neocmakelsp", {"neocmakelsp", "stdio"}, {"cmake"}, {".git"}, "", "", true, {}, {}, {}},
        {"cmake-language-server", {"cmake-language-server"}, {"cmake"}, {".git"}, "", "", true, {}, {}, {}},
        {"vscode-json-language-server", {"vscode-json-language-server", "--stdio"}, {"json"}, {".git"}, "", "", true, {}, {}, {}},
        // (TOML and YAML checked against their schemas: pyproject.toml,
        // Cargo.toml and the like by taplo, the CI and tool files by
        // yaml-language-server, each from SchemaStore by its URL, which the
        // server fetches once and keeps; a project's own settings, a schema
        // file of its own say, win. Offline, a server that cannot fetch one
        // checks only the syntax.)
        {"taplo", {"taplo", "lsp", "stdio"}, {"toml"}, {"pyproject.toml", "Cargo.toml", ".taplo.toml", "taplo.toml", ".git"}, "",
         R"({"evenBetterToml":{"schema":{"enabled":true,"catalogs":["https://www.schemastore.org/api/json/catalog.json"],"associations":{)"
         R"("(^|/)pyproject\\.toml$":"https://json.schemastore.org/pyproject.json","(^|/)Cargo\\.toml$":"https://json.schemastore.org/cargo.json",)"
         R"("(^|/)(\\.)?ruff\\.toml$":"https://json.schemastore.org/ruff.json","(^|/)pixi\\.toml$":"https://pixi.sh/latest/schema/manifest/schema.json"}}}})",
         true, {}, {}, {}},
        {"yaml-language-server", {"yaml-language-server", "--stdio"}, {"yaml"}, {".git"}, "",
         R"({"yaml":{"validate":true,"schemaStore":{"enable":true},"schemas":{)"
         R"("https://json.schemastore.org/github-workflow.json":".github/workflows/*.{yml,yaml}","https://json.schemastore.org/github-action.json":"action.{yml,yaml}",)"
         R"("https://json.schemastore.org/pre-commit-config.json":".pre-commit-config.{yml,yaml}","https://json.schemastore.org/gitlab-ci.json":".gitlab-ci.yml",)"
         R"("https://json.schemastore.org/clang-format.json":".clang-format","https://json.schemastore.org/clangd.json":".clangd",)"
         R"("https://raw.githubusercontent.com/prefix-dev/recipe-format/main/schema.json":"recipe.yaml","https://json.schemastore.org/conda-environment.json":"environment.{yml,yaml}"}}})",
         true, {}, {}, {}},
        {"marksman", {"marksman", "server"}, {"markdown"}, {".marksman.toml", ".git"}, "", "", true, {}, {}, {}},
        {"bash-language-server", {"bash-language-server", "start"}, {"bash"}, {".git"}, "", "", true, {}, {}, {}},
        {"lua-language-server", {"lua-language-server"}, {"lua"}, {".luarc.json", ".luarc.jsonc", ".git"}, "", "", true, {}, {}, {}},
        // (Rust: its errors, the borrow checker's with them, are cargo
        // check's, which it runs as a file is saved. rustup puts a stand-in
        // of its name on the PATH before the component is there.)
        {"rust-analyzer", {"rust-analyzer"}, {"rust"}, {"Cargo.toml", "rust-project.json", ".git"}, "", "", true, {}, {}, {}, {}, {}, {},
         {"Cargo.toml", "[workspace"}, {"Unknown binary 'rust-analyzer'", "rustup has it to add: rustup component add rust-analyzer rust-src"}},
        // Hardware: slang-server, with verible beside it for its lint,
        // formatting and fixes (alone, everything it does).
        {"slang-server", {"slang-server"}, {"systemverilog", "verilog"}, {".slang", ".git"}, "", "", true, {}, {}, {}},
        {"verible", {"verible-verilog-ls"}, {"systemverilog", "verilog"}, {"verible.filelist", ".git"}, "", "", true, {}, {"diagnostics", "formatting", "actions"}, {}},
        // VHDL: rust_hdl's server, its libraries from the project's
        // vhdl_ls.toml, else the project's VHDL files as library work
        // (apphdl.cpp, hdl_server_args).
        {"vhdl_ls", {"vhdl_ls"}, {"vhdl"}, {"vhdl_ls.toml", ".git"}, "", "", true, {}, {}, {}},
        // The languages that write Verilog (hdlgen.hpp): Veryl's own server
        // (which formats too), and Scala's for SpinalHDL. Amaranth is
        // Python: its servers.
        {"veryl-ls", {"veryl-ls"}, {"veryl"}, {"Veryl.toml", ".git"}, "", "", true, {}, {}, {}},
        {"metals", {"metals"}, {"scala"}, {"build.sbt", "build.mill", "build.sc", ".git"}, "", "", true, {}, {}, {}},
        // Documents: texlab for LaTeX and BibTeX (its own build and forward
        // search left off: blit builds, apptex.cpp), tinymist for Typst.
        {"texlab", {"texlab"}, {"latex", "bibtex"}, {".latexmkrc", "latexmkrc", ".texlabroot", "texlabroot", "Tectonic.toml", ".git"}, "",
         R"({"texlab":{"build":{"onSave":false,"forwardSearchAfter":false},"chktex":{"onOpenAndSave":false}}})", true, {}, {}, {}},
        {"tinymist", {"tinymist", "lsp"}, {"typst"}, {"typst.toml", ".git"}, R"({"exportPdf":"never","formatterMode":"typstyle"})", "", true, {}, {}, {}},
        // Shaders: for GLSL and WGSL their own servers first, then the one for three.
        {"glsl_analyzer", {"glsl_analyzer"}, {"glsl"}, {".git"}, "", "", true, {}, {}, {}},
        {"wgsl-analyzer", {"wgsl-analyzer"}, {"wgsl"}, {".git"}, "", "", true, {}, {}, {}},
        {"shader-language-server", {"shader-language-server", "--stdio", "--glsl", "--hlsl", "--wgsl"}, {"glsl", "hlsl", "wgsl"}, {".git"}, "", "",
         true, {}, {}, {}},
        {"slangd", {"slangd"}, {"slang"}, {"slangdconfig.json", ".git"}, "", "", true, {}, {}, {}},
        // Firmware.
        {"dts-lsp", {"dts-lsp"}, {"devicetree"}, {".git"}, "", "", true, {}, {}, {}},
        // MATLAB: MathWorks' server (Node; built from its repository, as
        // Mason builds it: no package manager has it, and npm's package of
        // that name is not MathWorks'), which runs the MATLAB it is given
        // for its Code Analyzer, completion and formatting: the one blit
        // finds (matlab.hpp), unless its settings name one. No usage data
        // sent to MathWorks unless the settings say so. (A MATLAB is heavy, a
        // licence's seat: one for a project, its root found by a buildfile, a
        // MATLAB Project's .prj, a startup.m, blit's or git's folder, else the
        // folder worked in; never a package's, a class's or private folder.)
        {"matlab-language-server", {"matlab-language-server", "--stdio"}, {"matlab"}, {"buildfile.m", "*.prj", "startup.m", ".blit", ".git"}, "",
         R"({"MATLAB":{"telemetry":false}})", true, {}, {}, {}},
    };
    return list;
}

// A crash's signal in words, the same on every system: strsignal() says
// "Aborted" on Linux but "Abort trap: 6" on macOS.
static std::string signal_words(int sig) {
    switch (sig) {
    case SIGABRT: return "Aborted";
    case SIGSEGV: return "Segmentation fault";
    case SIGBUS: return "Bus error";
    case SIGILL: return "Illegal instruction";
    case SIGFPE: return "Floating point exception";
    case SIGKILL: return "Killed";
    case SIGTERM: return "Terminated";
    case SIGTRAP: return "Trace/breakpoint trap";
    case SIGPIPE: return "Broken pipe";
    default: break;
    }
    const char* s = strsignal(sig);
    return s ? s : "a signal";
}

static void merged(std::string& out, json::Value base, json::Value over);

namespace {
// The preset's settings (or initializationOptions) under the user's own:
// theirs win where they say something, the rest kept (MATLAB's usage data
// off, unless they turn it on).
std::string under(const std::string& preset, const std::string& own) {
    if (preset.empty()) return own;
    if (own.empty()) return preset;
    json::Doc a, b;
    if (!a.parse(preset) || !b.parse(own)) return own;
    std::string out;
    merged(out, a.root(), b.root());
    return out;
}

// A JSON object's text with each value put at its dotted path in it
// (objects made on the way; a value there, replaced).
std::string json_with_paths(const std::string& text, const std::vector<std::pair<std::string, std::string>>& at) {
    std::string out = text.empty() ? std::string("{}") : text;
    for (const auto& [path, value] : at) {
        json::Doc d;
        if (!d.parse(out) || !d.root().is_object()) d.parse("{}");
        std::vector<std::string> keys;
        for (size_t from = 0;;) {
            const size_t dot = path.find('.', from);
            keys.push_back(path.substr(from, dot == std::string::npos ? std::string::npos : dot - from));
            if (dot == std::string::npos) break;
            from = dot + 1;
        }
        json::Writer w;
        auto put = [&](auto& self, json::Value v, size_t depth) -> void {
            w.begin_object();
            bool done = false;
            if (v.is_object())
                for (const json::Value m : v) {
                    w.key(m.key());
                    if (m.key() != keys[depth]) {
                        std::string raw;
                        json::dump(raw, m);
                        w.raw(raw);
                    } else if (depth + 1 == keys.size()) {
                        w.raw(value), done = true;
                    } else {
                        self(self, m, depth + 1), done = true;
                    }
                }
            if (!done) {
                w.key(keys[depth]);
                if (depth + 1 == keys.size()) w.raw(value);
                else self(self, json::Value(), depth + 1);
            }
            w.end_object();
        };
        put(put, d.root(), 0);
        out = std::move(w.out);
    }
    return out;
}
}  // namespace

std::vector<LspServer> lsp_server_list(const std::vector<LspServer>& from_settings) {
    std::vector<LspServer> list;
    const std::vector<LspServer>& builtin = builtin_lsp_servers();
    for (LspServer s : from_settings) {
        if (!s.settings_at.empty()) s.settings = json_with_paths(s.settings, std::exchange(s.settings_at, {}));
        if (!s.init_options_at.empty()) s.init_options = json_with_paths(s.init_options, std::exchange(s.init_options_at, {}));
        for (const LspServer& b : builtin) {
            if (b.name != s.name) continue;
            if (s.command.empty()) s.command = b.command;
            if (s.languages.empty()) s.languages = b.languages;
            if (s.roots.empty()) s.roots = b.roots;
            if (s.workspace.empty()) s.workspace = b.workspace;
            if (s.cannot_start.empty()) s.cannot_start = b.cannot_start;
            if (s.language_ids.empty()) s.language_ids = b.language_ids;
            if (s.roles.empty()) s.roles = b.roles;
            if (s.configured_by.empty()) s.configured_by = b.configured_by;
            s.settings_once = s.settings_once || b.settings_once;
            s.settings = under(b.settings, s.settings);
            s.init_options = under(b.init_options, s.init_options);
        }
        list.push_back(std::move(s));
    }
    for (const LspServer& b : builtin) {
        const bool named = std::any_of(from_settings.begin(), from_settings.end(), [&](const LspServer& s) { return s.name == b.name; });
        if (!named) list.push_back(b);
    }
    return list;
}

namespace {

// Whether clangd should be told of C++20 modules for a project: its
// compile database (the folder's, else build/'s) builds them, and this
// clangd (19 on) knows --experimental-modules-support (an older one stops
// at a flag it does not know). Its version asked once a program.
bool clangd_modules(const std::string& program, const std::string& root) {
    std::string db;
    for (const char* at : {"/compile_commands.json", "/build/compile_commands.json"}) {
        if (FILE* f = std::fopen((root + at).c_str(), "rb")) {
            char buf[1 << 16];
            size_t n;
            while (db.size() < (16u << 20) && (n = std::fread(buf, 1, sizeof buf, f)) > 0) db.append(buf, n);
            std::fclose(f);
            break;
        }
    }
    if (db.empty() || !cxx_compdb_has_modules(db)) return false;
    static std::mutex mu;
    static std::map<std::string, int> majors;
    {
        std::lock_guard l(mu);
        if (const auto it = majors.find(program); it != majors.end()) return it->second >= 19;
    }
    // (Asked with the lock let go: a slow clangd does not hold up the others'.)
    ProcessSpec version;
    version.argv = {program, "--version"};
    version.err = Stdio::kOut;
    std::string said;
    if (process_run(version, &said, 10000) < 0) said.clear();
    const int major = clangd_major(said);
    std::lock_guard l(mu);
    majors.emplace(program, major);
    return major >= 19;
}

// clangd's background index as its command line has it: 0 not clangd, 1
// off, 2 on (clangd's own default; the last of the flags counts).
u8 clangd_index(const LspServer& s) {
    if (s.command.empty()) return 0;
    const std::string& program = s.command[0];
    if (s.name != "clangd" && !program.substr(program.rfind('/') + 1).starts_with("clangd")) return 0;
    u8 index = 2;
    for (size_t i = 1; i < s.command.size(); ++i) {
        std::string_view a = s.command[i];
        while (a.starts_with('-')) a.remove_prefix(1);
        if (a == "background-index" || a == "background-index=true" || a == "background-index=1") index = 2;
        else if (a == "background-index=false" || a == "background-index=0") index = 1;
    }
    return index;
}

// The protocol's name for a language, where it differs from blit's: as the
// server's language_id says, for the language or for every one.
std::string language_id(const std::string& language, const std::map<std::string, std::string, std::less<>>& ids) {
    if (const auto it = ids.find(language); it != ids.end()) return it->second;
    if (const auto it = ids.find(""); it != ids.end()) return it->second;
    if (language == "bash") return "shellscript";
    return language;
}

std::string path_to_uri(const std::string& path) {
    std::string u = "file://";
    for (const char ch : path) {
        const u8 c = static_cast<u8>(ch);
        const bool plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '/' ||
                           c == '-' || c == '.' || c == '_' || c == '~';
        if (plain) {
            u += ch;
        } else {
            char buf[4];
            std::snprintf(buf, sizeof buf, "%%%02X", c);
            u += buf;
        }
    }
    return u;
}

std::string uri_to_path(std::string_view uri) {
    if (!uri.starts_with("file://")) return {};
    uri.remove_prefix(7);
    if (const size_t slash = uri.find('/'); slash != std::string_view::npos) uri.remove_prefix(slash);  // skip a host
    auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    std::string p;
    for (size_t i = 0; i < uri.size(); ++i) {
        if (uri[i] == '%' && i + 2 < uri.size() && hex(uri[i + 1]) >= 0 && hex(uri[i + 2]) >= 0) {
            p += static_cast<char>(hex(uri[i + 1]) * 16 + hex(uri[i + 2]));
            i += 2;
        } else {
            p += uri[i];
        }
    }
    return p;
}

std::string home_dir() {
    const char* h = std::getenv("HOME");
    return h ? h : "";
}

// PATH (or `base`: a project's), plus the folders package managers install
// into. A program started from the Dock gets a PATH without them.
std::string search_path(const std::string& base = {}) {
    std::string path = !base.empty() ? base : std::getenv("PATH") ? std::getenv("PATH") : "";
    const std::string home = home_dir();
    std::vector<std::string> more;
    // (BLIT_PROGRAM_DIRS, the tests': the folders looked in after the PATH
    // instead of these, ":" between them; empty, none, so that a program
    // left off the PATH is not installed, wherever the system keeps it.)
    if (const char* dirs = std::getenv("BLIT_PROGRAM_DIRS")) {
        for (std::string_view rest = dirs; !rest.empty();) {
            const size_t colon = rest.find(':');
            if (colon != 0) more.emplace_back(rest.substr(0, colon));
            rest = colon == std::string_view::npos ? std::string_view() : rest.substr(colon + 1);
        }
    } else {
        more = {"/opt/homebrew/bin", "/usr/local/bin", "/usr/bin", "/bin"};
        if (!home.empty())
            for (const char* sub : {"/.local/bin", "/.cargo/bin", "/go/bin", "/.bun/bin", "/.deno/bin"}) more.push_back(home + sub);
    }
    for (const std::string& dir : more) {
        const std::string wrapped = ":" + path + ":";
        if (wrapped.find(":" + dir + ":") != std::string::npos) continue;
        if (!path.empty()) path += ':';
        path += dir;
    }
    return path;
}

#if !defined(_WIN32)
bool runnable(const std::string& file) {
    struct stat st;
    return stat(file.c_str(), &st) == 0 && S_ISREG(st.st_mode) && access(file.c_str(), X_OK) == 0;
}

bool exists(const std::string& file) {
    struct stat st;
    return stat(file.c_str(), &st) == 0;
}

// Whether a folder holds a marker: a file's name, or "*.prj", any file
// that ends so.
bool has_marker(const std::string& dir, const std::string& m) {
    if (m == ".git") return exists(dir + "/.git") || exists(dir + "/.jj");  // (any version control's own folder)
    if (!m.starts_with("*.")) return exists(dir + "/" + m);
    DIR* d = opendir(dir.c_str());
    if (!d) return false;
    bool found = false;
    const std::string_view tail = std::string_view(m).substr(1);
    while (const dirent* e = readdir(d))
        if (std::string_view(e->d_name).ends_with(tail) && std::strlen(e->d_name) > tail.size()) {
            found = true;
            break;
        }
    closedir(d);
    return found;
}

// The nearest folder at or above `dir` that holds one of the marker files;
// `dir` itself if none does (*found: whether one did).
std::string find_root(const std::string& dir, const std::vector<std::string>& markers, bool* found = nullptr) {
    std::string at = dir;
    if (found) *found = false;
    for (int depth = 0; depth < 64 && !at.empty(); ++depth) {
        for (const std::string& m : markers)
            if (has_marker(at, m)) {
                if (found) *found = true;
                return at;
            }
        const size_t slash = at.rfind('/');
        if (slash == std::string::npos || slash == 0) break;
        at.resize(slash);
    }
    return dir;
}
#endif

#if !defined(_WIN32)
// A file's text (its last `most` bytes).
std::string read_text(const std::string& file, long most) {
    std::string out;
    std::FILE* f = std::fopen(file.c_str(), "rb");
    if (!f) return out;
    if (std::fseek(f, 0, SEEK_END) == 0) {
        const long size = std::ftell(f);
        if (std::fseek(f, std::max(0L, size - most), SEEK_SET) == 0) {
            out.resize(static_cast<size_t>(std::max(0L, std::min(size, most))));
            out.resize(std::fread(out.data(), 1, out.size(), f));
        }
    }
    std::fclose(f);
    return out;
}

// The nearest folder at or above `root` whose marker file has the words
// that make it a whole workspace's (LspServer::workspace); `root` if none.
std::string workspace_root(const std::string& root, const std::vector<std::string>& workspace) {
    if (workspace.size() < 2) return root;
    std::string at = root;
    for (int depth = 0; depth < 64 && !at.empty(); ++depth) {
        if (const std::string text = read_text(at + "/" + workspace[0], 1l << 20); text.starts_with(workspace[1]) || text.find("\n" + workspace[1]) != std::string::npos) return at;
        const size_t slash = at.rfind('/');
        if (slash == std::string::npos || slash == 0) break;
        at.resize(slash);
    }
    return root;
}
#endif

// Text with snippet marks ("${1:name}", "$0") as plain text.
std::string strip_snippet(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '\\' && i + 1 < s.size()) {
            out += s[++i];
        } else if (c == '$' && i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '9') {
            while (i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '9') ++i;
        } else if (c == '$' && i + 1 < s.size() && s[i + 1] == '{') {
            // ${1:default}, ${1|a,b|} or ${1}: keep the default, or the first choice.
            size_t j = i + 2;
            while (j < s.size() && s[j] >= '0' && s[j] <= '9') ++j;
            int depth = 1;
            size_t k = j;
            while (k < s.size() && depth > 0) {
                if (s[k] == '\\' && k + 1 < s.size()) ++k;
                else if (s[k] == '{') ++depth;
                else if (s[k] == '}') --depth;
                ++k;
            }
            std::string_view body = s.substr(j, k > j ? k - j - 1 : 0);
            if (body.starts_with(":")) {
                out += strip_snippet(body.substr(1));
            } else if (body.starts_with("|")) {
                body.remove_prefix(1);
                out += body.substr(0, body.find_first_of(",|"));
            }
            i = k - 1;
        } else {
            out += c;
        }
    }
    return out;
}

}  // namespace

// How well `pattern` (what was typed) matches `text` (a completion's filter
// text): -1 for not at all, higher for better. Classes, best first: the
// whole word as typed (in any case), a prefix in the case typed, a prefix
// in another case, letters each at the start of a word part (get_width,
// getWidth), letters scattered through the word. Within a class, shorter
// and earlier is better: that order is for lists no server has ordered
// (the caller keeps a server's order within a class). `at`, if given,
// receives the byte position of each matched letter.
int lsp_match(std::string_view pattern, std::string_view text, std::vector<u32>* at) {
    if (at) at->clear();
    if (pattern.empty()) return 0;
    if (pattern.size() > text.size()) return -1;
    auto lower = [](char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); };  // (ASCII: no locale to ask)
    bool prefix = true, exact = true;
    for (size_t i = 0; prefix && i < pattern.size(); ++i) {
        prefix = lower(pattern[i]) == lower(text[i]);
        exact = exact && pattern[i] == text[i];
    }
    constexpr int kClass = 100000;
    if (prefix) {
        if (at)
            for (u32 i = 0; i < pattern.size(); ++i) at->push_back(i);
        const int cls = pattern.size() == text.size() ? 5 : exact ? 4 : 3;
        return cls * kClass + (exact ? 1000 : 0) + 50000 - static_cast<int>(std::min<size_t>(text.size() - pattern.size(), 40000));
    }
    int score = 50000;
    size_t j = 0;
    bool previous = false, starts = true;
    for (size_t i = 0; i < text.size() && j < pattern.size(); ++i) {
        if (lower(text[i]) != lower(pattern[j])) {
            previous = false;
            continue;
        }
        const bool boundary = i == 0 || text[i - 1] == '_' || text[i - 1] == '.' || text[i - 1] == ':' ||
                              (text[i] >= 'A' && text[i] <= 'Z' && text[i - 1] >= 'a' && text[i - 1] <= 'z');
        starts = starts && (boundary || previous);
        score += boundary ? 30 : previous ? 15 : 0;
        if (j == 0) score -= static_cast<int>(std::min<size_t>(i, 50));
        if (at) at->push_back(static_cast<u32>(i));
        previous = true;
        ++j;
    }
    if (j < pattern.size()) return -1;
    return (starts ? 2 : 1) * kClass + score - static_cast<int>(std::min<size_t>(text.size(), 60) / 4);
}

// ---------------------------------------------------------------- markdown

// Language servers describe things in a small part of Markdown: headings,
// fenced code, emphasis marks, links. This flattens it to lines of plain
// text, remembering which lines were code.
void Lsp::markdown_lines(std::string_view text, bool markdown, std::vector<InfoLine>* out) {
    bool in_code = false;
    auto blank_last = [&] { return out->empty() || out->back().text.empty(); };
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (!markdown) {
            out->push_back({std::string(line), InfoLine::kProse});
            continue;
        }
        std::string_view lead = line;
        while (!lead.empty() && lead.front() == ' ') lead.remove_prefix(1);
        if (lead.starts_with("```") || lead.starts_with("~~~")) {
            in_code = !in_code;
            continue;
        }
        if (in_code) {
            std::string s;
            for (const char c : line) {
                if (c == '\t') s += "    ";
                else s += c;
            }
            out->push_back({std::move(s), InfoLine::kCode});
            continue;
        }
        if (lead.empty()) {
            if (!blank_last()) out->push_back({});  // (a rule counts as blank: its text is empty)
            continue;
        }
        if (lead.find_first_not_of("-*_ ") == std::string_view::npos && lead.size() >= 3) {  // a rule: --- or ***
            while (!out->empty() && out->back().text.empty() && out->back().kind != InfoLine::kRule) out->pop_back();
            if (!out->empty() && out->back().kind != InfoLine::kRule) out->push_back({"", InfoLine::kRule});
            continue;
        }
        InfoLine::Kind kind = InfoLine::kProse;
        if (lead.front() == '#') {
            while (!lead.empty() && lead.front() == '#') lead.remove_prefix(1);
            while (!lead.empty() && lead.front() == ' ') lead.remove_prefix(1);
            line = lead;
            kind = InfoLine::kHeading;
        }
        std::string s;
        for (size_t i = 0; i < line.size(); ++i) {
            const char c = line[i];
            if (c == '\\' && i + 1 < line.size() && std::ispunct(static_cast<unsigned char>(line[i + 1]))) {
                s += line[++i];
            } else if (c == '`') {
                // code span: the marks go, the text stays
            } else if ((c == '*' || c == '_') && i + 1 < line.size() && line[i + 1] == c) {
                ++i;  // ** or __
            } else if (c == '*' && ((i + 1 < line.size() && line[i + 1] != ' ') || (i > 0 && line[i - 1] != ' '))) {
                // *emphasis*
            } else if (c == '[') {
                // [text](target) keeps the text
                const size_t close = line.find("](", i);
                const size_t end = close == std::string_view::npos ? close : line.find(')', close);
                if (end != std::string_view::npos && line.substr(i + 1, close - i - 1).find('[') == std::string_view::npos) {
                    s += line.substr(i + 1, close - i - 1);
                    i = end;
                } else {
                    s += c;
                }
            } else if (c == '&') {
                static const struct {
                    const char* name;
                    const char* text;
                } entities[] = {{"&nbsp;", " "}, {"&lt;", "<"}, {"&gt;", ">"}, {"&amp;", "&"}, {"&quot;", "\""}, {"&#39;", "'"}};
                bool hit = false;
                for (const auto& e : entities) {
                    if (line.substr(i).starts_with(e.name)) {
                        s += e.text;
                        i += std::strlen(e.name) - 1;
                        hit = true;
                        break;
                    }
                }
                if (!hit) s += c;
            } else if (c == '\t') {
                s += "    ";
            } else {
                s += c;
            }
        }
        while (!s.empty() && s.back() == ' ') s.pop_back();
        out->push_back({std::move(s), kind});
    }
    while (!out->empty() && (out->back().text.empty() || out->back().kind == InfoLine::kRule)) out->pop_back();
}


// ---------------------------------------------------------------- shared state

namespace {

// A read or write on a pipe that would have waited, or was cut short: try
// again later.
bool try_later(int e) { return would_block(e) || e == EINTR; }

struct RawRange {
    u32 l0 = 0, c0 = 0, l1 = 0, c1 = 0;
};

struct RawDiag {
    RawRange r;
    u8 severity = 1;
    bool fixes = false;
    std::string message, source, code, raw, href;
    std::vector<DiagRelated> related;
    u8 tags = 0;
};

struct RawItem {
    CompletionItem item;
    std::string sort;
    bool has_range = false;
    bool whole_range = false;  // (a TextEdit's range, which may go on past the cursor; not an InsertReplaceEdit's insert)
    RawRange range;
    struct Extra {
        RawRange r;
        std::string text;
    };
    std::vector<Extra> extra;
};

struct RawHint {
    u32 line = 0, character = 0;
    std::string label;
    u8 kind = 0;
    bool pad_left = false, pad_right = false;
};

enum : u8 {
    kInReady = 1, kInFailed, kInStopped, kInDiagnostics, kInCompletion, kInHover, kInSignature, kInDefinition,
    kInReferences, kInPrepareRename, kInRename, kInFormat, kInActions, kInResolve, kInHints, kInTokens,
    kInPull, kInWorkspacePull, kInApplyEdit, kInRefresh, kInIgnore, kInPlaces, kInHighlight, kInOutline, kInSymbols, kInSwitch,
    kInHierarchy, kInCount, kInProgress, kInItemResolve, kInWatch, kInUnwatch, kInLenses, kInLensResolve, kInLinks, kInLinkResolve,
    kInCommand, kInShowDocument, kInShowMessage, kInRaw, kInMoving,
    kInInspHover, kInInspDef, kInInspDecl, kInInspType, kInInspRefs, kInInspImpls,  // (the Inspector's: Lsp::inspect)
    kInInspCallPrep, kInInspTypePrep, kInInspCallers, kInInspCallees, kInInspSupers, kInInspSubs, kInInspHighlight, kInInspExpand,
};

struct RawLens {
    RawRange r;
    std::string title, name, command, resolve;
};

// A document link (textDocument/documentLink): its stretch, and where it
// goes: a file of the project's machine (at.path, maybe at a line), or an
// address of anything else (url). Neither while the server is still to
// fill it in (resolve, the link as sent).
struct RawLink {
    RawRange r;
    std::string url, resolve;
    LspLocation at;
    bool line = false;  // (the target names a line)
};

// A file pattern a server watches (client/registerCapability for
// workspace/didChangeWatchedFiles): matched against the path under `base`,
// or the whole path when there is none.
struct RawWatch {
    std::string id, base, glob;
    u8 kind = 7;  // (1 made, 2 changed, 4 taken away)
};
// What a server asks to have asked again (kInRefresh).
enum : u8 { kRefreshTokens = 1, kRefreshHints = 2, kRefreshDiagnostics = 4, kRefreshLenses = 8 };

RawRange range_of(Value r) {
    RawRange out;
    const Value s = r["start"], e = r["end"];
    out.l0 = static_cast<u32>(std::max<i64>(0, s["line"].integer()));
    out.c0 = static_cast<u32>(std::max<i64>(0, s["character"].integer()));
    out.l1 = static_cast<u32>(std::max<i64>(0, e["line"].integer()));
    out.c1 = static_cast<u32>(std::max<i64>(0, e["character"].integer()));
    return out;
}

// Documentation as servers send it: a string, or {kind, value}.
void doc_lines(Value doc, std::vector<InfoLine>* out) {
    if (doc.is_string()) Lsp::markdown_lines(doc.str(), false, out);
    else if (doc.is_object()) Lsp::markdown_lines(doc["value"].str(), doc["kind"].str() == "markdown", out);
}

// Byte offset in s of a column counted the way the server counts.
size_t column_in(std::string_view s, u32 col, bool utf16) {
    if (!utf16) return std::min<size_t>(col, s.size());
    u32 units = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const u8 b = static_cast<u8>(s[i]);
        if ((b & 0xC0) == 0x80) continue;
        if (units >= col) return i;
        units += b >= 0xF0 ? 2 : 1;
    }
    return s.size();
}

// A full answer of semantic tokens (five numbers each: lines down from the
// last, the column (from the last one's, on the same line), length, type,
// modifiers) as byte ranges in the text it is about. Made on the worker
// thread, against a copy of the text taken when they were asked for, in
// one pass forward: a line's columns walked from the last token's, not
// from the line's start.
std::vector<SemanticToken> decode_tokens(std::string_view text, const std::vector<u32>& data, bool utf16) {
    std::vector<SemanticToken> out;
    out.reserve(data.size() / 5);
    u32 line = 0, col = 0;
    size_t ls = 0, le = text.find('\n');
    if (le == std::string_view::npos) le = text.size();
    size_t walk_at = 0;  // (UTF-16: where the walk along the line is, in bytes, and its column)
    u32 walk_col = 0;
    auto byte_of = [&](u32 c) -> size_t {  // (the byte in the line of a column, as the server counts)
        if (!utf16) return std::min<size_t>(ls + c, le);
        if (c < walk_col) walk_at = ls, walk_col = 0;
        while (walk_at < le && walk_col < c) {
            const u8 b = static_cast<u8>(text[walk_at]);
            const size_t n = b < 0x80 ? 1 : b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : b >= 0xC0 ? 2 : 1;
            walk_col += b >= 0xF0 ? 2 : 1;
            walk_at = std::min(walk_at + n, le);
        }
        return walk_at;
    };
    for (size_t i = 0; i + 5 <= data.size(); i += 5) {
        const u32 dl = data[i], dc = data[i + 1], len = data[i + 2];
        if (dl) {
            for (u32 k = 0; k < dl; ++k) {  // (down that many lines)
                if (le >= text.size()) return out;
                ls = le + 1;
                le = text.find('\n', ls);
                if (le == std::string_view::npos) le = text.size();
            }
            line += dl;
            col = dc;
            walk_at = ls, walk_col = 0;
        } else {
            col += dc;
        }
        SemanticToken t;
        t.start = byte_of(col);
        t.end = byte_of(col + len);
        if (t.end <= t.start) continue;
        t.type = static_cast<u16>(std::min<u32>(data[i + 3], 0xFFFF));
        t.mods = data[i + 4];
        out.push_back(t);
    }
    (void)line;
    return out;
}

u64 steady_ms() {
    return static_cast<u64>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// A line as the preprocessor sees it: blank, or a directive (its word:
// "if", "ifdef", "elif", "endif"...; empty for any other line), and whether
// its condition (with the lines a backslash carries it on to) names the
// device pass's macros, which make it a HIP device branch (the condition
// is read only when asked for: whether a line is blank needs none of it).
struct Directive {
    char letters[8] = {};
    u8 size = 0;
    bool blank = false, device = false;
    std::string_view word() const { return {letters, size}; }
};
Directive directive_at(const Buffer& b, u64 line, bool condition = true) {
    Directive d;
    const u64 lines = b.line_count();
    if (line >= lines) return d;
    auto end_of = [&](u64 l) { return l + 1 < lines ? b.line_start(l + 1) : b.size(); };
    char text[1024];
    u64 start = b.line_start(line), end = end_of(line);
    u64 n = b.read(start, text, std::min<u64>(end - start, 64));
    u64 i = 0;
    while (i < n && (text[i] == ' ' || text[i] == '\t')) ++i;
    d.blank = i == n ? n < 64 : text[i] == '\n' || text[i] == '\r';
    if (i == n || text[i] != '#') return d;
    for (++i; i < n && (text[i] == ' ' || text[i] == '\t');) ++i;
    while (i < n && d.size < sizeof d.letters && text[i] >= 'a' && text[i] <= 'z') d.letters[d.size++] = text[i++];
    if (!condition || (!d.word().starts_with("if") && !d.word().starts_with("elif"))) return d;
    // The condition, whole (a line's end is the next one's start).
    n = 0;
    for (u64 l = line; n < sizeof text; start = end, end = end_of(l)) {
        n += b.read(start, text + n, std::min<u64>(end - start, sizeof text - n));
        while (n > 0 && (text[n - 1] == '\n' || text[n - 1] == '\r')) --n;
        if (n == 0 || text[n - 1] != '\\' || ++l >= lines) break;
        --n;
    }
    const std::string_view cond(text, n);
    d.device = cond.find("__HIP_DEVICE_COMPILE__") != std::string_view::npos || cond.find("__CUDA_ARCH__") != std::string_view::npos;
    return d;
}

// Whether the branch a directive opens (#if, #elif or #else, at `line`)
// is a HIP device branch: a condition of its chain, from its #if up to
// it, names the device pass's macros.
bool device_branch(const Buffer& b, u64 line) {
    Directive d = directive_at(b, line);
    for (int depth = 0;;) {
        if (depth == 0 && d.device) return true;
        if (depth == 0 && d.word().starts_with("if")) return false;  // (the chain's head)
        if (line == 0) return false;
        // (A directive carried on by backslashes is read from its first line.)
        d = directive_at(b, --line);
        if (d.word() == "endif") ++depth;
        else if (d.word().starts_with("if") && depth > 0) --depth, d = {};
    }
}

// clangd reads a HIP file as the host's compile sees it, so to it every
// device branch is a run of lines the preprocessor leaves out ("comment"
// tokens). Those are dropped, so that the device code keeps its colours:
// for each run, the directive above it (past blank lines) and its chain.
// A run goes on through an #elif or #else that follows a branch not taken
// (clangd leaves the skipping on until a branch is taken), so each of
// those in the run, outside the conditionals nested in it, is judged by
// its own chain: by its own condition, in a run a branch's directive opens
// (whose chain up to there the run's judgement already covers).
void drop_device_lines(const Buffer& b, std::vector<SemanticToken>& tokens, u16 comment) {
    u64 run_last = ~0ull;  // the last line of the run so far
    bool spared = false, opened = false;  // (opened: by a branch's directive)
    int depth = 0;  // (the conditionals opened in the run and not closed)
    Buffer::Reader at = b.reader(0);
    u64 at_off = 0;
    std::erase_if(tokens, [&](const SemanticToken& k) {
        if (k.type != comment) return false;
        const u64 line = b.line_of(k.start);
        if (line == run_last) return spared;  // (another token on the line)
        // (A run goes on past blank lines, which have no token.)
        u64 gap = run_last == ~0ull ? line : run_last + 1;
        while (gap < line && directive_at(b, gap, false).blank) ++gap;
        if (gap < line || run_last == ~0ull) {
            u64 head = line;
            while (head > 0 && directive_at(b, head - 1, false).blank) --head;
            while (head > 1) {  // (the first line of a directive carried on by backslashes)
                char tail[3];
                const u64 end = b.line_start(head - 1);
                u64 n = b.read(end - std::min<u64>(end, 3), tail, std::min<u64>(end, 3));
                while (n > 0 && (tail[n - 1] == '\n' || tail[n - 1] == '\r')) --n;
                if (n == 0 || tail[n - 1] != '\\') break;
                --head;
            }
            // (Only a branch's directive opens a run to judge: a server
            // that sends real comments as comment tokens is not walked back
            // from for each.)
            const Directive above = head > 0 ? directive_at(b, head - 1) : Directive();
            const std::string_view word = above.word();
            opened = word.starts_with("if") || word.starts_with("elif") || word == "else";
            spared = opened && (word.starts_with("if") ? above.device : device_branch(b, head - 1));
            depth = 0;
        }
        run_last = line;
        // (Most lines in a run are not directives. The token's first bytes
        // say so, read by a reader that goes along with the tokens (which
        // come in order) rather than by a walk of the buffer for each.)
        if (k.start < at_off) at = b.reader(k.start), at_off = k.start;
        while (at_off < k.start) {
            const u64 n = std::min<u64>(at.chunk().size(), k.start - at_off);
            if (n == 0) break;  // (the text's end)
            at.advance(static_cast<u32>(n));
            at_off += n;
        }
        bool hash = false;
        for (Buffer::Reader r = at; !r.at_end();) {
            const std::string_view c = r.chunk();
            const size_t i = c.find_first_not_of(" \t");
            if (i != std::string_view::npos) {
                hash = c[i] == '#';
                break;
            }
            r.advance(static_cast<u32>(c.size()));
        }
        const Directive d = hash ? directive_at(b, line) : Directive();
        if (depth == 0 && (d.word().starts_with("elif") || d.word() == "else")) spared = opened ? spared || d.device : device_branch(b, line);
        if (d.word().starts_with("if")) ++depth;
        else if (d.word() == "endif" && depth > 0) --depth;
        return spared;
    });
}

// Files a server wants to hear of the moves of (a FileOperationFilter).
struct MoveFilter {
    std::string glob;
    bool files = true, folders = true;
    bool any_case = false;
};

struct Caps {
    bool utf16 = true;
    int sync = 1;  // 0 none, 1 whole document on every change, 2 just the changes
    bool save = false;
    bool completion = false, hover = false, signature = false, definition = false;
    bool references = false, rename = false, prepare_rename = false, formatting = false, range_formatting = false;
    bool actions = false, resolve = false, hints = false, tokens = false, tokens_delta = false, pull = false, workspace_pull = false;
    bool execute = false;
    std::vector<std::string> commands;  // (those it runs: executeCommandProvider)
    bool lens = false;
    bool links = false;  // (documentLinkProvider)
    bool implementation = false, type_definition = false, declaration = false, highlight = false, outline = false, symbols = false;
    bool calls = false, types = false;  // call and type hierarchies
    u8 index = 0;  // clangd's background index (clangd_index())
    std::string completion_triggers, signature_triggers;
    std::vector<std::string> token_types, token_mods;
    std::vector<MoveFilter> will_move, did_move;  // (workspace.fileOperations: willRename, didRename)
};

// One message from a worker to the main thread.
struct In {
    u8 kind = 0;
    u32 server = 0;  // which connection it came from
    u32 id = 0;
    Caps caps;
    std::string text;  // why it failed, which document, or the id of a request to answer (JSON)
    i64 version = -1;
    std::vector<RawDiag> diags;
    std::vector<RawItem> items;
    bool incomplete = false;
    bool missing = false;  // (kInFailed: none of the servers is installed there)
    std::vector<InfoLine> lines;
    SignatureInfo sig;
    std::vector<SignatureInfo> sigs;  // (kInSignature: every overload)
    LspLocation loc;
    std::vector<LspPlace> places;
    std::vector<RawRange> ranges;  // (each place's, as the server counts)
    std::vector<u8> use_kinds;     // (kInHighlight: what each does, documentHighlight's kinds)
    RawRange range;
    bool flag = false;
    std::vector<LspTextEdit> edits;
    LspWorkspaceEdit wedit;
    std::vector<LspAction> actions;
    std::vector<RawHint> hints;
    std::vector<SemanticToken> decoded;  // (kInTokens: decoded on the worker, against the text as asked)
    u32 counts[4] = {};  // (kInInspHighlight: how many places of each kind, 1 text, 2 read, 3 write)
    std::string result_id;
    std::vector<LspSymbol> symbols;
    std::vector<LspHierItem> hier;
    std::vector<RawWatch> watches;
    std::vector<RawLens> lenses;
    std::vector<RawLink> links;
    std::string message;  // (a progress's: its title is in result_id, how far in percent in version)
};

}  // namespace

struct Lsp::Inbox {
    std::mutex mu;
    std::condition_variable arrived;
    std::vector<In> in;
    std::atomic<bool> any{false};
    std::function<void()> notify;

    // (The main thread is woken once for what has come since it last took
    // the inbox, not for each message: a server's thousands of progress
    // reports and diagnostics while it indexes are one event in SDL's
    // queue at a time, not thousands, as a terminal's output is.)
    void push(In&& m) {
        bool was;
        {
            std::lock_guard lock(mu);
            in.push_back(std::move(m));
            was = any.exchange(true, std::memory_order_acq_rel);
        }
        arrived.notify_all();
        if (notify && !was) notify();
    }
};

// "@host" for a server there ("ssh://tester@box": "@tester@box"; a
// container: "@docker:NAME"), as the tabs' paths name the machine (the
// servers that cannot be had there are kept by that name).
static std::string at_host(const std::string& remote) {
    std::string host, there;
    return "@" + (split_remote(remote, &host, &there) ? host : remote);
}

// Settings with others laid over them: an object's members merged, the
// others' value taken where they have one.
static void merged(std::string& out, json::Value base, json::Value over) {
    if (!base.is_object() || !over.is_object()) return json::dump(out, over.exists() ? over : base);
    out += '{';
    bool first = true;
    auto key = [&](std::string_view k) {
        if (!first) out += ',';
        first = false;
        json::quote(out, k);
        out += ':';
    };
    for (json::Value m : over) key(m.key()), merged(out, base[m.key()], m);
    for (json::Value m : base)
        if (!over[m.key()].exists()) key(m.key()), json::dump(out, m);
    out += '}';
}

// A server's settings with the project's Python in them: pyright's and
// basedpyright's python.pythonPath, pylsp's jedi environment, ty's
// environment.python (the server's own settings win, where they name one).
static std::string with_python(const std::string& settings, const std::string& path) {
    std::string ours = R"({"python":{"pythonPath":)";
    json::quote(ours, path);
    ours += R"(},"pylsp":{"plugins":{"jedi":{"environment":)";
    json::quote(ours, path);
    ours += R"(}}},"ty":{"configuration":{"environment":{"python":)";
    json::quote(ours, path);
    ours += "}}}}";
    json::Doc a, b;
    if (settings.empty() || !b.parse(settings) || !a.parse(ours)) return ours;
    std::string out;
    merged(out, a.root(), b.root());
    return out;
}

// A MATLAB server's settings with the MATLAB found here in them, as
// MATLAB.installPath (for settings that name none: an empty one is none).
static std::string with_matlab(const std::string& settings, const std::string& root) {
    std::string ours = R"({"MATLAB":{"installPath":)";
    json::quote(ours, root);
    ours += "}}";
    json::Doc a, b;
    if (settings.empty() || !b.parse(settings) || !a.parse(ours)) return ours;
    std::string out;
    merged(out, b.root(), a.root());
    return out;
}

// A Lua server's settings with a library folder in them (blit's API, for
// init.lua and the plugins), under its own.
static std::string with_lua_library(const std::string& settings, const std::string& dir) {
    std::string ours = R"({"Lua":{"workspace":{"library":[)";
    json::quote(ours, dir);
    ours += R"(]}}})";
    json::Doc a, b;
    if (settings.empty() || !b.parse(settings) || !a.parse(ours)) return ours;
    std::string out;
    merged(out, a.root(), b.root());  // (the user's own over ours)
    return out;
}

static bool for_lua(const LspServer& s) { return std::ranges::find(s.languages, std::string_view("lua")) != s.languages.end(); }

static bool for_matlab(const LspServer& s) { return std::ranges::find(s.languages, std::string_view("matlab")) != s.languages.end(); }



static bool for_python(const LspServer& s) { return std::ranges::find(s.languages, std::string_view("python")) != s.languages.end(); }

struct Lsp::Conn {
    struct Out {
        std::string head, tail;                            // the message, around the document text if there is one
        std::shared_ptr<const std::vector<Piece>> pieces;  // the document, when the message carries it as its buffer's pieces
        std::shared_ptr<const std::string> text;           // or as a copy
        const void* doc = nullptr;                         // whose text it is
        u32 id = 0;                                        // of a request; 0 for a notification
        u8 kind = 0;                                       // what its answer will be
        std::string about;                                 // the document a request is about (its uri), where the answer needs it
        bool whole = false;                                // a whole-document change, superseding an unsent older one
        bool dead = false;                                 // superseded while queued: not to be sent
        bool forget = false;                               // not a message: the worker forgets what it kept about `about`
        bool configure = false;                            // the server's settings are `head` from now on: told so
        std::shared_ptr<const std::string> against;        // (a request for semantic tokens) the text, as it was asked, to decode the answer against
    };

    std::mutex mu;
    std::vector<Out> out;  // main thread -> worker
    // The pieces of the document in front point into its buffer, which may
    // go (or be read again) once it is no longer in front. The worker holds
    // text_mu from taking the queue to having copied every piece in it;
    // the main thread, holding it, turns what is still queued into copies
    // before letting the document go (Lsp::materialize).
    std::mutex text_mu;
    bool stop = false;
    int wake_r = -1, wake_w = -1;  // a byte written here wakes the worker
    std::atomic<int> pid{0};
    std::shared_ptr<Inbox> inbox;
    u32 server_id = 0;

    // Set before the worker starts.
    LspServer server;
    std::string program, root, path_env;
    std::vector<std::string> env;  // (the project's environment but PATH, which is path_env: projenv.hpp)
    // A server on another machine: "ssh://host", which the paths here start
    // with and the server's do not; the servers that may be the one (the
    // first that is installed there is, chosen by the worker); and the
    // program, run there.
    std::string remote;
    std::vector<LspServer> candidates;
    std::shared_ptr<Remote> rconn;
    u32 rproc = 0;
    bool none_there = false;  // (the worker's: none of the candidates can be had there, now: none is installed, or no connection)
    bool missing = false;     // (and it is that none is installed)

    void push(In&& m) {
        m.server = server_id;
        inbox->push(std::move(m));
    }

#if !defined(_WIN32)
    void wake() {
        const char byte = 1;
        [[maybe_unused]] const ssize_t n = write(wake_w, &byte, 1);
    }
    ~Conn() {
        if (wake_r >= 0) close(wake_r);
        if (wake_w >= 0) close(wake_w);
    }

    struct Worker;
    static void run(std::shared_ptr<Conn> self);
#endif
};

// One connection as the main thread keeps it.
struct Lsp::Server {
    u32 id = 0;
    std::shared_ptr<Conn> conn;
    std::string name;   // the server's, as the settings name it
    std::string shown;  // as the user is told it (another machine's: name@host)
    std::string program, root, remote;
    std::string env_dir;                   // whose project's environment it was started with (set_env_source)
    std::vector<std::string> project_env;  // and what that was
    std::vector<std::string> candidates;  // (another machine's: the names it may turn out to be)
    std::string language;                 // (and the language they were looked for for)
    // The protocol's names for languages, by each of the servers it may be
    // (see language_id()).
    std::map<std::string, std::map<std::string, std::string, std::less<>>> language_ids;
    Caps caps;
    bool ready = false;
    std::vector<RawWatch> watches;  // the files it asked to hear of changing
    // clangd's background index: 0 not clangd, 1 off, 2 not built yet, 3
    // built (its first indexing has ended; it goes on as files change).
    // Until it is built clangd knows only the open files.
    u8 index = 0;
    std::set<std::string> said;  // what it has said to the user (window/showMessage): each once
    int docs = 0;           // documents on it
    u64 idle_since = 0;     // ns: when its last document went (0: it has some)
    // Problems in files that are not open, by path.
    std::map<std::string, std::vector<ProblemFile::Item>> closed;
    u32 workspace_id = 0;   // a workspace/diagnostic under way
    // What it says it is busy with ($/progress), by token, in the order begun:
    // its title, and the title with how far it has got.
    struct Progress {
        std::string token, title, said;
    };
    std::vector<Progress> progress;
    // A server for Python files: the project's Python it should have, the
    // one it was last given, and the settings each server it may be
    // (another machine's: any of the candidates) has of its own.
    bool python = false;
    std::string python_path, python_sent;
    std::map<std::string, std::string> settings_of;
    std::vector<std::string> settings_once;  // (those of them that ask for their settings only as they start)
    std::string began_in;                    // the project's folder as it was started for (another machine's says its own)
    std::vector<std::string> roles;  // what it is for beside a file's own server (none: everything)
    std::vector<std::string> start_commands;  // run once it is up (see LspServer)
};

// One open document.
struct Lsp::Document final : EditListener {
    Lsp* hub = nullptr;
    Server* server = nullptr;
    // The same file on a server beside its own (one with roles: Ruff beside
    // basedpyright): the document on its own server, whose diagnostics its
    // are put with (it keeps none itself). Null for that one.
    Document* primary = nullptr;
    u64 key = 0;
    Editor* ed = nullptr;  // null for attach()'s
    const Buffer* buf = nullptr;
    std::string as_given, path, uri, language, change_head;  // (language: blit's name)
    i64 version = 0;
    bool opened = false;
    u64 rev = 0;  // the editor's revision as last seen, to tell a text read afresh
    u32 old_end_char = 0;  // UTF-16 column of the end of the text about to go, from before_edit
    // A place on a line whose UTF-16 column is known, so that the next
    // column asked for on that line is counted from there rather than from
    // the line's start (typing far along a long line).
    u64 col_line = ~0ull, col_off = 0;
    u32 col_units = 0;
    std::vector<Diagnostic> diags;
    i64 diags_version = -1;  // the version the server's last diagnostics were for (none yet)
    u32 pull_id = 0;
    i64 pull_version = -1;
    bool pull_again = false;
    std::vector<InlayHint> hints;
    u64 hints_gen = 0;
    u64 hints_given = 0;  // (as hints_gen, but only as new ones replace them: not as an edit moves them)
    u32 hints_id = 0;
    i64 hints_version = -1;
    u64 hints_first = 1, hints_last = 0;  // the lines they were asked for (none yet)
    bool hints_stale = true;              // the text changed since
    std::vector<CodeLens> lenses;
    u64 lenses_gen = 0;
    u64 lenses_given = 0;  // (as lenses_gen, but only as they are replaced or some go: their places in the list)
    u32 lenses_id = 0;
    i64 lenses_version = -1;
    bool lenses_stale = true;
    std::map<u32, std::pair<size_t, u64>> lens_resolving;  // request -> which lens, of which lenses_given
    std::vector<SemanticToken> tokens;
    u64 tokens_gen = 0;
    u32 tokens_id = 0;
    i64 tokens_version = -1;  // asked for (or got) at this version
    std::string tokens_result;  // the last answer's resultId, for a delta
    // The cells of one language in a note: `path` and `uri` are those of the
    // file its server is given, `code` that file's text as last told. (Its
    // edits come through the note's Cells, not from the editor.)
    Cells* cells = nullptr;
    std::string code;

    u32 character_of(u64 line_start, u64 off);
    void position_json(std::string& out, u64 off);
    void before_edit(u64 off, u64 remove_len) override;
    void on_edit(const TextEdit& e) override;
    void move_marks(const TextEdit& e);  // what was said of the text stays on it until there is more
    const std::string& shown() const;    // the file the user has: the note's, for its cells
    // What its server says a place is, as a place of the user's file.
    RawRange home(RawRange r) const {
        if (cells) cells_range_home(&r);
        return r;
    }
    void cells_range_home(RawRange* r) const;
    bool edit_home(LspTextEdit* e) const;  // false: nothing it does to the user's file, or nothing that one edit can
};

// A note's cells on their languages' servers (Lsp::open_cells): a Document
// for each language, and what they say put together for the note.
struct Lsp::Cells final : EditListener {
    Lsp* hub = nullptr;
    u64 key = 0;
    Editor* ed = nullptr;
    u64 rev = 0;  // the editor's revision as last seen, to tell a text read afresh
    std::string as_given, path, dir;  // the note's: as given, on disk, and its folder
    LspCellSource source;
    std::vector<LspCell> cells;
    bool stale = true;            // the text changed since they were found
    bool held = false;            // what is asked is about a place followed to, not the cursor's cell (follow())
    std::set<std::string> none;   // the languages with no server
    std::map<std::string, std::string> parked;  // and those whose server went: the key of its Down (down_key)

    void before_edit(u64, u64) override {}
    void on_edit(const TextEdit& e) override;
    void sync();  // the cells found again after an edit, and each server told what changed of its file
    std::string file(std::string_view what, const std::string& language) const;
    std::string lead(u32 line, u32 bytes) const { return ed->buf.text(ed->buf.line_start(line), bytes); }
    std::vector<std::string> languages(bool to_open) const;
    bool scratch(const std::string& language, const LspCell& cell, LspTextEdit* e) const;  // an edit of one cell given as a file of its own

    // Every document's together, in the order of the note, made again when
    // one's changed (`gone`: what the generations of those let go of come to,
    // so that the sums only ever go up).
    u64 gone = 0;
    struct {
        u64 diags = ~0ull, hints = ~0ull, lenses = ~0ull, tokens = ~0ull;  // the generations they are of
    } at;
    std::vector<Diagnostic> diags;
    std::vector<InlayHint> hints;
    std::vector<CodeLens> lenses;
    std::vector<std::pair<Document*, size_t>> lens_of;  // (whose, and its place among them)
    std::vector<SemanticToken> tokens;
    std::vector<std::string> token_types, token_mods;
    template <class F>
    void each(F&& f) const;  // the note's documents, each on its own server
    template <class T, class F>
    void merge(std::vector<T>* out, F&& of) const;
    void merge_lenses();
    void merge_tokens();
};

// The client's own state (lsp.hpp's Lsp::impl_).
struct Lsp::Impl {

    std::shared_ptr<Inbox> inbox_ = std::make_shared<Inbox>();
    std::vector<std::unique_ptr<Server>> servers_;
    std::vector<std::unique_ptr<Document>> docs_;
    std::vector<std::unique_ptr<Cells>> cells_;
    // Each file a server was given of a note's cells, ever, by its path
    // there: whatever a server still says of it is of the note.
    struct CellFile {
        u64 key = 0;
        std::string note, language;
    };
    std::map<std::string, CellFile, std::less<>> cell_files_;
    std::string scratch_;  // one cell given to a server by itself, to format: its uri
    LspCell scratch_cell_;
    u64 front_key_ = 0;  // (the document followed, front_ or not: a note may be, at no cell of a server's)
    Document* front_ = nullptr;
    Server* last_ = nullptr;  // the front document's server (kept after release())
    u32 next_server_ = 1;
    u32 next_id_ = 100;
    u64 sent_ = 0;
    u64 idle_stop_ms_ = 30000;
    bool unopened_ = false;  // some document is still to be told to its server (see flush_opens())
    std::string message_;
    std::vector<std::string> failed_;
    std::vector<Down> down_, crashed_;
    std::map<u64, std::string> parked_;  // documents with no server because one went: the key of its Down (down_key)
    std::vector<Missing> missing_;
    std::function<std::string(const std::string&)> python_source_;
    std::vector<std::pair<std::string, std::string>> outdated_;  // (take_outdated)
    std::map<std::string, std::string> python_there_;            // another machine's projects' ("HOST\nFOLDER"), for a server started again
    std::function<std::string(const std::string&)> lua_library_;
    std::function<bool(const std::string&, std::vector<std::string>*)> env_source_;
    std::function<std::string(const std::string& dir)> folder_source_;

    u64 state_gen_ = 0;  // which documents are on which servers, and how those are
    u64 diags_gen_ = 0, problems_gen_ = 0, problems_built_ = ~0ull;
    std::vector<ProblemFile> problems_;
    std::vector<CompletionItem> items_;
    u64 items_serial_ = 0;
    bool items_incomplete_ = false;
    u32 complete_id_ = 0, hover_id_ = 0, sig_id_ = 0, def_id_ = 0, refs_id_ = 0, prepare_id_ = 0, rename_id_ = 0, format_id_ = 0,
        actions_id_ = 0, resolve_id_ = 0, place_id_ = 0, highlight_id_ = 0, outline_id_ = 0, found_id_ = 0, switch_id_ = 0;
    Server* asked_ = nullptr;  // the server the front's questions went to
    std::map<u32*, Server*> holder_;  // each question slot's (complete_id_, hover_id_...): the server its question under way went to
    u64 complete_at_ = 0, hover_at_ = 0;
    u64 complete_first_edit_ = ~0ull;  // the earliest place the text changed since completion was asked for
    u64 complete_typed_ = 0;  // where what has been typed since it was asked ends, all of it inserted at complete_at_ on (~0: other edits)
    std::vector<InfoLine> hover_lines_;
    std::string hover_markdown_;
    SignatureInfo sig_;
    std::vector<SignatureInfo> sigs_;  // (every overload of the last answer)
    std::string sig_raw_;              // (its signatures, as sent: named back to the server when asking again)
    i64 sig_param_ = -1;               // (its activeParameter, if it said)
    bool sig_chosen_ = false;          // (one gone to by hand: kept while the same overloads come back)
    LspLocation def_;
    std::vector<LspPlace> def_places_;
    LspLink link_;
    u32 link_id_ = 0;
    u64 link_at_ = 0;
    i64 link_version_ = -1;
    std::vector<LspPlace> refs_;
    std::vector<LspHierItem> hier_;
    u32 hier_id_ = 0;
    // (Asked, by request, and of which server: those of an earlier tag, or of
    // a server that has gone, are let go of, and there are never more than
    // a thousand or so.)
    struct Counting {
        RefCount r;
        Server* server = nullptr;
    };
    std::map<u32, Counting> counting_;
    std::vector<RefCount> counts_;
    Inspected insp_;
    std::vector<u32> insp_ids_;  // (the questions inspect() has under way)
    std::vector<LspPlace> places_;
    PlaceKind place_kind_ = kImplementation;
    std::vector<LspUse> highlights_;
    u64 highlight_at_ = 0;
    std::vector<LspSymbol> outline_, found_;
    std::vector<std::pair<u32, Server*>> found_more_;  // the project's symbols asked of each server, not yet answered
    u32 found_parts_ = 0;  // answers to the query had
    const void* highlight_doc_ = nullptr;  // (the documents those were asked about: an answer for another is dropped)
    const void* outline_doc_ = nullptr;
    std::string found_query_, found_asked_, switch_;
    u64 rename_lo_ = 0, rename_hi_ = 0, rename_at_ = 0;
    // The front document's version a rename, the code actions and an action
    // resolved were asked at: edits that arrive about a text changed since
    // are not used (their places are the old text's).
    i64 rename_version_ = 0, actions_version_ = 0, resolve_version_ = 0;
    u32 item_resolve_id_ = 0;
    size_t item_resolve_at_ = 0;
    u64 item_resolve_serial_ = 0;
    std::string rename_text_, rename_error_;
    LspWorkspaceEdit rename_edit_;
    std::vector<ByteEdit> format_edits_;
    u64 format_key_ = 0;
    std::string format_uri_;  // (and which of that key's it is)
    i64 format_version_ = 0;
    bool format_failed_ = false;
    std::vector<LspAction> actions_;
    // (Asked of the servers beside the file's own with actions as well: each
    // answer kept until the last is in.)
    std::vector<std::pair<u32, Server*>> actions_more_;
    std::vector<LspAction> actions_got_;
    Server* resolve_server_ = nullptr;
    u32 command_id_ = 0;
    struct RawAsked {
        u64 tag = 0;
        Server* server = nullptr;
    };
    std::map<u32, RawAsked> raw_asked_;  // request_raw()'s under way: each one's tag and server, by its id
    u32 unanswered_ = 0;                 // (the news of answers a server that stopped still owed: failed, told by poll())
    std::vector<RawAnswer> raw_answers_;
    std::map<u32, std::pair<u64, const Server*>> moving_asked_;  // files_moving()'s under way: the tag and the server, by id
    std::vector<std::pair<u64, LspWorkspaceEdit>> moving_answers_;
    LspLocation show_;
    bool show_at_ = false, show_utf16_ = false, show_external_ = false;
    std::string command_result_;
    bool command_failed_ = false;
    bool actions_flush_ = false;
    Server* format_server_ = nullptr;
    struct Apply {
        Server* server = nullptr;
        std::string id;  // the request's id (JSON)
        std::string label;
        LspWorkspaceEdit edit;
    };
    std::vector<ServerMessage> server_messages_;
    struct Asking {
        u64 serial = 0;
        Server* server = nullptr;
        std::string id;  // the request's id (JSON)
    };
    std::vector<Asking> asking_;  // servers' questions to the user not yet answered
    u64 message_serial_ = 0;
    std::vector<Apply> applies_;  // asked for, not yet taken
    std::vector<u32> executing_;  // commands run (workspace/executeCommand) not yet answered
    Apply applying_;              // taken, not yet answered
    std::vector<std::pair<u64, Apply>> held_;  // and those the user is still looking at, by number
    u64 held_last_ = 0;

    void home(In& m) const;
};

#if !defined(_WIN32)

// ---------------------------------------------------------------- the worker thread

struct Lsp::Conn::Worker {
    explicit Worker(Conn& conn) : c(conn) {}

    Conn& c;
    int to_fd = -1, from_fd = -1;  // the server's stdin and stdout
    std::string inbuf, outbuf;
    size_t in_at = 0, out_at = 0;
    struct Waiting {
        u8 kind;
        std::string about;
        std::shared_ptr<const std::string> against;  // (semantic tokens: the text they are about)
    };
    std::unordered_map<u32, Waiting> waiting;  // request id -> what kind of answer it gets
    json::Doc settings;
    bool utf16 = true;
    bool item_resolve = false;  // (it answers completionItem/resolve)
    bool lens_resolve = false;  // (and codeLens/resolve)
    bool link_resolve = false;  // (and documentLink/resolve)
    // Semantic tokens as last sent for each document (by uri), which a
    // delta is applied to.
    struct Tokens {
        std::string result;
        std::vector<u32> data;
    };
    std::unordered_map<std::string, Tokens> tokens;

    // The log: begun with a line saying which server, where and when (a log
    // grown past 4 MB starts again); the messages a server logs added to it.
    std::string log_file;
    void start_log(const std::string& path) {
        log_file = path;
        if (path == "/dev/null") return;
        if (const size_t slash = path.rfind('/'); slash != std::string::npos) ::mkdir(path.substr(0, slash).c_str(), 0755);
        struct stat st;
        const bool big = ::stat(path.c_str(), &st) == 0 && st.st_size > (4 << 20);
        if (std::FILE* f = std::fopen(path.c_str(), big ? "w" : "a")) {
            const std::time_t now = std::time(nullptr);
            char when[32];
            std::tm local{};
            ::localtime_r(&now, &local);  // (this is a server's thread: std::localtime's buffer is shared)
            std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &local);
            std::fprintf(f, "--- %s (%s) started in %s at %s\n", c.server.name.c_str(), c.program.c_str(), c.root.c_str(), when);
            std::fclose(f);
        }
    }
    // The log kept from growing while the server runs (its own stderr is
    // appended to it as it goes: clangd's line a request, for a week): looked
    // at every few seconds as messages come, and past 8 MB begun again from
    // its last MB. (The server's writes, O_APPEND's, go on at its new end.)
    u64 log_looked_ns = 0;
    void log_trim() {
        if (log_file.empty() || log_file == "/dev/null") return;
        const u64 now = now_ns();
        if (now - log_looked_ns < 5'000'000'000ull) return;
        log_looked_ns = now;
        struct stat st;
        if (::stat(log_file.c_str(), &st) != 0 || st.st_size <= (8 << 20)) return;
        std::string tail;
        if (std::FILE* f = std::fopen(log_file.c_str(), "rb")) {
            constexpr long kKeep = 1 << 20;
            std::fseek(f, -kKeep, SEEK_END);
            tail.resize(kKeep);
            tail.resize(std::fread(tail.data(), 1, tail.size(), f));
            std::fclose(f);
        }
        if (const size_t nl = tail.find('\n'); nl != std::string::npos) tail.erase(0, nl + 1);  // (from a whole line)
        if (::truncate(log_file.c_str(), 0) != 0) return;
        if (std::FILE* f = std::fopen(log_file.c_str(), "a")) {
            std::fprintf(f, "--- (the log grew past 8 MB: its last MB kept)\n");
            std::fwrite(tail.data(), 1, tail.size(), f);
            std::fclose(f);
        }
    }
    void log_message(Value p) {
        if (log_file.empty()) log_file = Lsp::log_path(c.server.name);
        static const char* const kType[] = {"", "error", "warning", "info", "log", "debug"};
        const i64 t = std::clamp<i64>(p["type"].integer(4), 0, 5);
        if (std::FILE* f = std::fopen(log_file.c_str(), "a")) {
            std::fprintf(f, "[%s] %.*s\n", kType[t], static_cast<int>(p["message"].str().size()), p["message"].str().data());
            std::fclose(f);
        }
    }

    // Paths as the server knows them (another machine's, without "ssh://host").
    std::string to_uri(const std::string& p) const { return path_to_uri(c.remote.empty() || !p.starts_with(c.remote) ? p : p.substr(c.remote.size())); }
    std::string there(const std::string& p) const { return c.remote.empty() || !p.starts_with(c.remote) ? p : p.substr(c.remote.size()); }
    std::string from_uri(std::string_view u) const {
        std::string p = uri_to_path(u);
        return p.empty() || c.remote.empty() ? p : c.remote + windows_path(p);  // (a Windows machine's server may say /c:/x)
    }

    // Runs a program on the other machine and gives what it printed (false if it could not be run).
    bool run_there(const std::vector<std::string>& argv, std::string* printed, int* status) {
        RemoteProc p;
        p.errors = false;  // (not read: not sent)
        std::string err;
        if (!c.rconn->spawn(argv, "", {}, &p, &err)) return false;
        close(p.in);
        close(p.err);
        char buf[4096];
        for (ssize_t n; (n = read(p.out, buf, sizeof buf)) != 0;) {
            if (n > 0) printed->append(buf, static_cast<size_t>(n));
            else if (errno != EINTR) break;
        }
        close(p.out);
        *status = c.rconn->wait(p.id);
        return true;
    }

    // Which of the servers is installed there, and the project's folder: the
    // nearest at or above the file's with one of the server's marker files.
    bool probe_there(std::string* why) {
        std::string host, dir;
        split_remote(c.root, &host, &dir);
        c.rconn = remote_for(c.root, &dir, kRemoteWaitMs);
        if (!c.rconn) {
            *why = remote_error(c.root);
            c.none_there = true;
            return false;
        }
        c.program.clear();
        bool all_answered = true;
        for (const LspServer& s : c.candidates) {
            bool answered = false;
            const std::string found = c.rconn->which(s.command[0], &answered);
            all_answered = all_answered && answered;
            if (found.empty()) continue;
            if (!s.package.empty()) {  // (its version, as it says it: "Version 7.1.2")
                std::string said;
                int status = 0;
                if (!run_there({found, "--version"}, &said, &status) || status != 0) continue;
                const size_t digit = said.find_first_of("0123456789");
                if (digit == std::string::npos || std::atoi(said.c_str() + digit) < s.package_major) continue;
            }
            c.server = s;
            c.program = found;
            break;
        }
        if (c.program.empty()) {  // (none is there; or the connection went while it was asked, and that is all that is known)
            c.none_there = true;
            // (Missing only where every question was answered: a link that
            // dropped while they were asked, and came back, knows nothing.)
            c.missing = all_answered && c.rconn->state() == Remote::kReady;
            *why = c.missing ? "no language server for this file is installed on " + host : remote_error(c.root);
            return false;
        }
        std::vector<std::string> argv = {"/bin/sh", "-c",
                                         "d=$1; shift; while :; do for m do [ -e \"$d/$m\" ] && { printf %s \"$d\"; exit 0; }; done; "
                                         "case $d in /|'') exit 1;; esac; d=${d%/*}; [ -n \"$d\" ] || d=/; done",
                                         "sh", dir};
        argv.insert(argv.end(), c.server.roots.begin(), c.server.roots.end());
        std::string found;
        int status = 0;
        if (!c.server.roots.empty() && run_there(argv, &found, &status) && status == 0 && found.starts_with('/')) dir = found;
        if (c.server.workspace.size() == 2) {
            const std::vector<std::string> whole = {"/bin/sh", "-c",
                                                    "d=$1; while [ -n \"$d\" ]; do grep -q \"^$3\" \"$d/$2\" 2>/dev/null && { printf %s \"$d\"; exit 0; }; d=${d%/*}; done; exit 1",
                                                    "sh", dir, c.server.workspace[0], "\\" + c.server.workspace[1]};
            if (run_there(whole, &found, &status) && status == 0 && found.starts_with('/')) dir = found;
        }
        c.root = c.remote + dir;
        return true;
    }

    void frame(std::string_view body) {
        char head[48];
        const int n = std::snprintf(head, sizeof head, "Content-Length: %zu\r\n\r\n", body.size());
        outbuf.append(head, static_cast<size_t>(n));
        outbuf.append(body);
    }

    bool spawn(std::string* why) {
        if (!c.remote.empty()) {  // on another machine, by blit's agent there
            if (!probe_there(why)) return false;
            std::vector<std::string> argv = {c.program};
            for (size_t i = 1; i < c.server.command.size(); ++i) argv.push_back(c.server.command[i]);
            RemoteProc p;
            p.errors = false;  // (what it says for people is not kept: it stays there)
            if (!c.rconn->spawn(argv, there(c.root), c.env, &p, why)) {
                *why = "cannot start " + c.program + ": " + *why;
                return false;
            }
            close(p.err);  // (what it says for people is not kept)
            c.rproc = p.id;
            to_fd = p.in;
            from_fd = p.out;
            fcntl(to_fd, F_SETFL, fcntl(to_fd, F_GETFL) | O_NONBLOCK);
            fcntl(from_fd, F_SETFL, fcntl(from_fd, F_GETFL) | O_NONBLOCK);
            signal(SIGPIPE, SIG_IGN);
            return true;
        }
        ProcessSpec spec;
        spec.argv.push_back(c.program);
        for (size_t i = 1; i < c.server.command.size(); ++i) spec.argv.push_back(c.server.command[i]);
        // (A project that builds C++20 modules: clangd told so, where it is new enough.)
        static const std::string modules_flag = "--experimental-modules-support";
        if (c.server.name == "clangd" && std::ranges::find(c.server.command, modules_flag) == c.server.command.end() && c.program.find('\'') == std::string::npos &&
            clangd_modules(c.program, c.root))
            spec.argv.push_back(modules_flag);
        std::vector<std::string> env_store;  // (blit's own, the project's over it, its PATH ours with the install folders)
        auto named = [](std::string_view e, std::string_view in) { return in.size() > e.find('=') && in.substr(0, e.find('=') + 1) == e.substr(0, e.find('=') + 1); };
        for (char** e = environ; e && *e; ++e)
            if (std::strncmp(*e, "PATH=", 5) != 0 && std::ranges::none_of(c.env, [&](const std::string& p) { return named(p, *e); })) env_store.emplace_back(*e);
        env_store.insert(env_store.end(), c.env.begin(), c.env.end());
        env_store.push_back("PATH=" + c.path_env);
        spec.env = &env_store;
        spec.cwd = c.root;
        spec.in = spec.out = Stdio::kPipe;
        // What the server prints for people goes to its log in blit's cache
        // ("Show the language server's log"), or to the file BLIT_LSP_LOG names.
        const char* log = std::getenv("BLIT_LSP_LOG");
        spec.log = log && *log ? std::string(log) : Lsp::log_path(c.server.name);
        start_log(spec.log);
        spec.err = Stdio::kAppend;
        Process p;
        if (!process_start(spec, &p)) {
            const int rc = errno;
            // "No such file" about a file that is there means the program
            // it is a script for is not.
            *why = "cannot start " + c.program + ": " +
                   (rc == ENOENT && runnable(c.program) ? "the interpreter named on its first line is missing" : std::strerror(rc));
            return false;
        }
        c.pid = p.pid;
        to_fd = p.in;
        from_fd = p.out;
        fcntl(to_fd, F_SETFL, fcntl(to_fd, F_GETFL) | O_NONBLOCK);
        fcntl(from_fd, F_SETFL, fcntl(from_fd, F_GETFL) | O_NONBLOCK);
        return true;
    }

    void send_initialize() {
        const std::string root_uri = to_uri(c.root);
        json::Writer w;
        w.begin_object().member("jsonrpc", "2.0").member("id", 1).member("method", "initialize").key("params").begin_object();
        if (c.remote.empty()) w.member("processId", static_cast<i64>(getpid()));
        else w.key("processId").null();  // (this process is not on that machine: a server that watches for it to end would end at once)
        w.key("clientInfo").begin_object().member("name", "blit").end_object();
        w.member("rootUri", root_uri).member("rootPath", there(c.root));
        w.key("workspaceFolders").begin_array().begin_object().member("uri", root_uri).member("name", c.root.substr(c.root.rfind('/') + 1)).end_object().end_array();
        json::Doc options;
        if (!c.server.init_options.empty() && options.parse(c.server.init_options)) w.key("initializationOptions").raw(c.server.init_options);
        // (codeActionsInline is clangd's: its problems say when it has a fix.
        // Files watched for a server on another machine only where its agent
        // can look at them there, kSnapshot: else it watches for itself.)
        bool watching = true;
        if (std::string host, path; !c.remote.empty() && split_remote(c.remote + "/", &host, &path)) {
            const std::shared_ptr<Remote> r = Remote::get(host);
            watching = r && r->agent_level() >= 13;
        }
        std::string caps =
            (R"({"general":{"positionEncodings":["utf-8","utf-16"]},)"
                 R"("offsetEncoding":["utf-8","utf-16"],)"
                 R"("textDocument":{)"
                 R"("synchronization":{"didSave":true},)"
                 R"("publishDiagnostics":{"versionSupport":true,"relatedInformation":true,"codeActionsInline":true,"tagSupport":{"valueSet":[1,2]},"codeDescriptionSupport":true},)"
                 R"("completion":{"contextSupport":true,"completionItem":{"snippetSupport":true,"insertReplaceSupport":true,"tagSupport":{"valueSet":[1]},"deprecatedSupport":true,)"
                 R"("labelDetailsSupport":true,"documentationFormat":["plaintext","markdown"],)"
                 R"("resolveSupport":{"properties":["documentation","detail"]}}},)"
                 R"("hover":{"contentFormat":["markdown","plaintext"]},)"
                 R"("documentSymbol":{"hierarchicalDocumentSymbolSupport":true},)"
                 R"("signatureHelp":{"signatureInformation":{"documentationFormat":["plaintext","markdown"],)"
                 R"("parameterInformation":{"labelOffsetSupport":true},"activeParameterSupport":true}},)"
                 R"("definition":{"linkSupport":true},)"
                 R"("references":{},"callHierarchy":{},"typeHierarchy":{},)"
                 R"("rename":{"prepareSupport":true},)"
                 R"("formatting":{},"rangeFormatting":{},)"
                 R"("codeAction":{"codeActionLiteralSupport":{"codeActionKind":{"valueSet":["","quickfix","refactor","refactor.extract",)"
                 R"("refactor.inline","refactor.rewrite","source","source.organizeImports","source.fixAll"]}},)"
                 R"("isPreferredSupport":true,"disabledSupport":true,"dataSupport":true,"resolveSupport":{"properties":["edit"]}},)"
                 R"("inlayHint":{},"codeLens":{},"documentLink":{"tooltipSupport":true},)"
                 R"("semanticTokens":{"requests":{"full":{"delta":true}},"formats":["relative"],)"
                 R"("tokenTypes":["namespace","type","class","enum","interface","struct","typeParameter","parameter","variable",)"
                 R"("property","enumMember","event","function","method","macro","keyword","modifier","comment","string","number",)"
                 R"("regexp","operator","decorator","concept"],)"
                 R"("tokenModifiers":["declaration","definition","readonly","static","deprecated","abstract","async",)"
                 R"("modification","documentation","defaultLibrary"],"overlappingTokenSupport":false,"multilineTokenSupport":false},)"
                 R"("diagnostic":{"relatedDocumentSupport":false}},)"
                 R"("workspace":{"configuration":true,"workspaceFolders":true,"applyEdit":true,"workspaceEdit":{"documentChanges":true,"resourceOperations":["create","rename","delete"],"failureHandling":"transactional"},)"
                 R"("didChangeWatchedFiles":{"dynamicRegistration":true,"relativePatternSupport":true},)"
                 R"("fileOperations":{"willRename":true,"didRename":true},)"
                 R"("executeCommand":{},"semanticTokens":{"refreshSupport":true},"inlayHint":{"refreshSupport":true},)"
                 R"("diagnostics":{"refreshSupport":true},"codeLens":{"refreshSupport":true}},)"
                 R"("window":{"workDoneProgress":true,"showDocument":{"support":true},"showMessage":{"messageActionItem":{"additionalPropertiesSupport":false}}}})");
        if (!watching) {
            const std::string_view on = R"("didChangeWatchedFiles":{"dynamicRegistration":true,)";
            if (const size_t at = caps.find(on); at != std::string::npos) caps.replace(at, on.size(), R"("didChangeWatchedFiles":{"dynamicRegistration":false,)");
        }
        w.key("capabilities").raw(caps);
        w.end_object().end_object();
        frame(w.out);
    }

    static bool truthy(Value v) { return v.is_object() || v.boolean(false); }

    void on_initialized(Value result) {
        Caps caps;
        const Value sc = result["capabilities"];
        std::string_view enc = sc["positionEncoding"].str();
        if (enc.empty()) enc = result["offsetEncoding"].str();  // how older clangd says it
        caps.utf16 = enc != "utf-8";
        utf16 = caps.utf16;
        const Value sync = sc["textDocumentSync"];
        if (sync.is_number()) {
            caps.sync = static_cast<int>(sync.integer());
        } else if (sync.is_object()) {
            caps.sync = static_cast<int>(sync["change"].integer(0));
            caps.save = truthy(sync["save"]);
        } else {
            caps.sync = 0;
        }
        auto triggers = [](Value list, std::string* out) {
            for (Value t : list) {
                const std::string_view s = t.str();
                if (s.size() == 1 && out->find(s[0]) == std::string::npos) *out += s[0];
            }
        };
        const Value cp = sc["completionProvider"];
        caps.completion = truthy(cp);
        triggers(cp["triggerCharacters"], &caps.completion_triggers);
        item_resolve = cp["resolveProvider"].boolean(false);
        caps.hover = truthy(sc["hoverProvider"]);
        const Value sp = sc["signatureHelpProvider"];
        caps.signature = truthy(sp);
        triggers(sp["triggerCharacters"], &caps.signature_triggers);
        triggers(sp["retriggerCharacters"], &caps.signature_triggers);
        if (caps.signature && caps.signature_triggers.empty()) caps.signature_triggers = "(,";  // (a server that offers it and names no characters, MATLAB's: the usual ones)
        caps.definition = truthy(sc["definitionProvider"]);
        caps.references = truthy(sc["referencesProvider"]);
        caps.implementation = truthy(sc["implementationProvider"]);
        caps.type_definition = truthy(sc["typeDefinitionProvider"]);
        caps.declaration = truthy(sc["declarationProvider"]);
        caps.highlight = truthy(sc["documentHighlightProvider"]);
        caps.outline = truthy(sc["documentSymbolProvider"]);
        caps.symbols = truthy(sc["workspaceSymbolProvider"]);
        caps.calls = truthy(sc["callHierarchyProvider"]);
        caps.types = truthy(sc["typeHierarchyProvider"]);
        const Value rp = sc["renameProvider"];
        caps.rename = truthy(rp);
        caps.prepare_rename = rp["prepareProvider"].boolean(false);
        caps.formatting = truthy(sc["documentFormattingProvider"]);
        caps.range_formatting = truthy(sc["documentRangeFormattingProvider"]);
        const Value ap = sc["codeActionProvider"];
        caps.actions = truthy(ap);
        caps.resolve = ap["resolveProvider"].boolean(false);
        caps.execute = truthy(sc["executeCommandProvider"]);
        for (Value k : sc["executeCommandProvider"]["commands"]) caps.commands.emplace_back(k.str());
        caps.lens = truthy(sc["codeLensProvider"]);
        lens_resolve = sc["codeLensProvider"]["resolveProvider"].boolean(false);
        caps.links = truthy(sc["documentLinkProvider"]);
        link_resolve = sc["documentLinkProvider"]["resolveProvider"].boolean(false);
        caps.hints = truthy(sc["inlayHintProvider"]);
        const Value tp = sc["semanticTokensProvider"];
        caps.tokens = tp.is_object() && truthy(tp["full"]);
        caps.tokens_delta = tp["full"]["delta"].boolean(false);
        for (Value t : tp["legend"]["tokenTypes"]) caps.token_types.emplace_back(t.str());
        for (Value t : tp["legend"]["tokenModifiers"]) caps.token_mods.emplace_back(t.str());
        const Value dp = sc["diagnosticProvider"];
        caps.pull = dp.is_object();
        caps.workspace_pull = dp["workspaceDiagnostics"].boolean(false);
        caps.index = clangd_index(c.server);
        auto moves = [&](const char* name, std::vector<MoveFilter>* out) {
            for (Value f : sc["workspace"]["fileOperations"][name]["filters"]) {
                if (const std::string_view scheme = f["scheme"].str(); !scheme.empty() && scheme != "file") continue;
                const Value p = f["pattern"];
                const std::string_view what = p["matches"].str();
                out->push_back({std::string(p["glob"].str()), what != "folder", what != "file", p["options"]["ignoreCase"].boolean(false)});
            }
        };
        moves("willRename", &caps.will_move);
        moves("didRename", &caps.did_move);

        frame(R"({"jsonrpc":"2.0","method":"initialized","params":{}})");
        if (!c.server.settings.empty() && settings.parse(c.server.settings)) {
            frame(R"({"jsonrpc":"2.0","method":"workspace/didChangeConfiguration","params":{"settings":)" + c.server.settings + "}}");
        }
        In m;
        m.kind = kInReady;
        m.caps = std::move(caps);
        if (!c.remote.empty()) m.text = c.server.name + at_host(c.remote) + "\n" + c.server.name + "\n" + c.root;  // (the one chosen there, and the project's folder found there)
        c.push(std::move(m));
    }

    // A request from the server. All of them get an answer, because a
    // server may wait for it; workspace/applyEdit is answered by the main
    // thread, once the edit has been made.
    void answer_request(Value id, std::string_view method, Value params) {
        std::string reply = R"({"jsonrpc":"2.0","id":)";
        json::dump(reply, id);
        if (method == "workspace/configuration") {
            reply += R"(,"result":[)";
            bool first = true;
            for (Value item : params["items"]) {
                if (!first) reply += ',';
                first = false;
                // "a.b.c" walks into the settings.
                Value at = settings.root();
                std::string_view section = item["section"].str();
                while (!section.empty() && at.exists()) {
                    const size_t dot = section.find('.');
                    at = at[section.substr(0, dot)];
                    section = dot == std::string_view::npos ? std::string_view{} : section.substr(dot + 1);
                }
                json::dump(reply, at);
            }
            reply += "]}";
        } else if (method == "workspace/workspaceFolders") {
            reply += R"(,"result":[{"uri":)";
            json::quote(reply, to_uri(c.root));
            reply += R"(,"name":)";
            json::quote(reply, c.root.substr(c.root.rfind('/') + 1));
            reply += "}]}";
        } else if (method == "workspace/applyEdit") {
            In m;
            m.kind = kInApplyEdit;
            json::dump(m.text, id);
            m.result_id = params["label"].str();
            m.wedit = workspace_edit(params["edit"]);
            c.push(std::move(m));
            return;
        } else if (method == "workspace/semanticTokens/refresh" || method == "workspace/inlayHint/refresh" || method == "workspace/diagnostic/refresh" ||
                   method == "workspace/codeLens/refresh") {
            In m;
            m.kind = kInRefresh;
            m.id = method == "workspace/semanticTokens/refresh" ? kRefreshTokens : method == "workspace/inlayHint/refresh" ? kRefreshHints
                 : method == "workspace/codeLens/refresh" ? kRefreshLenses : kRefreshDiagnostics;
            c.push(std::move(m));
            reply += R"(,"result":null})";
        } else if (method == "client/registerCapability" || method == "client/unregisterCapability") {
            // (Only the files it watches are of use here; the rest is said yes to and left.)
            In m;
            m.kind = method == "client/registerCapability" ? kInWatch : kInUnwatch;
            const Value list = m.kind == kInWatch ? params["registrations"] : params["unregisterations"].exists() ? params["unregisterations"] : params["unregistrations"];
            for (Value r : list) {
                if (r["method"].str() != "workspace/didChangeWatchedFiles") continue;
                if (m.kind == kInUnwatch) {
                    m.watches.push_back({std::string(r["id"].str()), {}, {}, 0});
                    continue;
                }
                for (Value w : r["registerOptions"]["watchers"]) {
                    RawWatch x;
                    x.id = r["id"].str();
                    x.kind = static_cast<u8>(std::clamp<i64>(w["kind"].integer(7), 0, 7));
                    const Value g = w["globPattern"];
                    if (g.is_string()) {
                        x.glob = g.str();
                    } else {
                        x.glob = g["pattern"].str();
                        const Value b = g["baseUri"];
                        x.base = from_uri(b.is_string() ? b.str() : b["uri"].str());
                    }
                    if (!x.glob.empty()) m.watches.push_back(std::move(x));
                }
            }
            if (!m.watches.empty()) c.push(std::move(m));
            reply += R"(,"result":null})";
        } else if (method == "window/showDocument") {  // (a file to show, at a place: slang-server's "Go to Instantiation")
            In m;
            m.kind = kInShowDocument;
            const std::string_view uri = params["uri"].str();
            if (uri.starts_with("file:") && !params["external"].boolean(false)) m.text = from_uri(uri);
            else m.message = uri;
            m.flag = params["selection"].is_object();
            if (m.flag) m.range = range_of(params["selection"]);
            c.push(std::move(m));
            reply += R"(,"result":{"success":true}})";
        } else if (method == "window/showMessageRequest") {  // (a question for the user: answered by the main thread, once chosen)
            log_message(params);
            In m;
            m.kind = kInShowMessage;
            m.flag = true;
            json::dump(m.text, id);
            m.id = static_cast<u32>(std::clamp<i64>(params["type"].integer(3), 1, 5));
            m.message = params["message"].str();
            for (Value a : params["actions"])
                if (a["title"].is_string() && m.actions.size() < 16) {
                    LspAction x;
                    x.title = a["title"].str();
                    m.actions.push_back(std::move(x));
                }
            c.push(std::move(m));
            return;
        } else if (method == "window/workDoneProgress/create") {
            reply += R"(,"result":null})";
        } else {
            reply += R"(,"error":{"code":-32601,"message":"not supported"}})";
        }
        frame(reply);
    }

    void diagnostic(Value d, RawDiag* r) {
        r->r = range_of(d["range"]);
        r->severity = static_cast<u8>(std::clamp<i64>(d["severity"].integer(1), 1, 4));
        r->message = d["message"].str();
        while (!r->message.empty() && (r->message.back() == '\n' || r->message.back() == ' ')) r->message.pop_back();
        r->source = d["source"].str();
        const Value code = d["code"];
        if (code.is_string()) r->code = code.str();
        else if (code.is_number()) r->code = std::to_string(code.integer());
        r->fixes = d["codeActions"].size() > 0;
        for (Value t : d["tags"]) r->tags |= t.integer() == 1 ? Diagnostic::kUnnecessary : t.integer() == 2 ? Diagnostic::kDeprecated : 0;
        r->href = d["codeDescription"]["href"].str();
        for (Value x : d["relatedInformation"]) {
            if (r->related.size() >= 100) break;
            const Value at = x["location"];
            const RawRange range = range_of(at["range"]);
            r->related.push_back({from_uri(at["uri"].str()), range.l0, range.c0, std::string(x["message"].str())});
        }
        json::dump(r->raw, d);
    }

    void on_diagnostics(Value params) {
        In m;
        m.kind = kInDiagnostics;
        m.text = from_uri(params["uri"].str());
        m.version = params["version"].is_number() ? params["version"].integer() : -1;
        for (Value d : params["diagnostics"]) {
            RawDiag r;
            diagnostic(d, &r);
            m.diags.push_back(std::move(r));
        }
        c.push(std::move(m));
    }

    // A document's diagnostics asked for (textDocument/diagnostic). An
    // answer that they have not changed changes nothing.
    void on_pull(u32 id, Value result, const std::string& path) {
        In m;
        m.kind = kInPull;
        m.id = id;
        m.text = path;
        m.flag = result["kind"].str() == "full";
        for (Value d : result["items"]) {
            RawDiag r;
            diagnostic(d, &r);
            m.diags.push_back(std::move(r));
        }
        c.push(std::move(m));
    }

    // The whole project's (workspace/diagnostic): a message for each file.
    void on_workspace_pull(u32 id, Value result) {
        for (Value report : result["items"]) {
            if (report["kind"].str() != "full") continue;
            In m;
            m.kind = kInDiagnostics;
            m.text = from_uri(report["uri"].str());
            m.version = report["version"].is_number() ? report["version"].integer() : -1;
            for (Value d : report["items"]) {
                RawDiag r;
                diagnostic(d, &r);
                m.diags.push_back(std::move(r));
            }
            c.push(std::move(m));
        }
        In done;
        done.kind = kInWorkspacePull;
        done.id = id;
        c.push(std::move(done));
    }

    void on_completion(u32 id, Value result) {
        In m;
        m.kind = kInCompletion;
        m.id = id;
        const Value list = result.is_array() ? result : result["items"];
        m.incomplete = result["isIncomplete"].boolean(false);
        m.items.reserve(list.size());
        for (Value it : list) {
            RawItem r;
            CompletionItem& o = r.item;
            o.label = it["label"].str();
            if (o.label.empty()) continue;
            o.kind = static_cast<u8>(std::clamp<i64>(it["kind"].integer(0), 0, 255));
            o.detail = it["detail"].str();
            const Value ld = it["labelDetails"];
            // (Its description beside the detail, first, where it says more:
            // basedpyright's detail is "Auto-import" on every such row, and
            // the description is the module it is from.)
            if (const std::string_view about = ld["description"].str(); o.detail.empty()) o.detail = about;
            else if (!about.empty() && o.detail.find(about) == std::string::npos) o.detail = std::string(about) + " \xC2\xB7 " + o.detail;
            if (const std::string_view sig = ld["detail"].str(); !sig.empty()) o.label += sig;
            o.filter = it["filterText"].str();
            if (o.filter.empty()) o.filter = it["label"].str();
            r.sort = it["sortText"].str();
            o.sorted = !r.sort.empty();
            o.preselect = it["preselect"].boolean(false);
            o.deprecated = it["deprecated"].boolean(false);
            for (Value t : it["tags"]) o.deprecated = o.deprecated || t.integer() == 1;
            if (r.sort.empty()) r.sort = it["label"].str();
            const Value edit = it["textEdit"];
            if (edit.is_object()) {
                o.insert = edit["newText"].str();
                r.has_range = true;
                r.whole_range = edit["range"].exists();
                r.range = range_of(r.whole_range ? edit["range"] : edit["insert"]);
            } else {
                o.insert = it["insertText"].str();
                if (o.insert.empty()) o.insert = it["label"].str();
            }
            o.snippet = it["insertTextFormat"].integer(1) == 2;  // (put in with its tab stops: appsnippet.cpp)
            std::vector<InfoLine> doc;
            doc_lines(it["documentation"], &doc);
            for (const InfoLine& l : doc) {
                if (o.doc.size() > 2000) break;
                if (!o.doc.empty()) o.doc += '\n';
                o.doc += l.text;
            }
            for (Value e : it["additionalTextEdits"]) r.extra.push_back({range_of(e["range"]), std::string(e["newText"].str())});
            // (Said little: the server is asked for the rest when it is selected.)
            if (item_resolve && (o.doc.empty() || o.detail.empty())) json::dump(o.resolve, it);
            // Leading blanks some servers put in labels for alignment.
            while (!o.label.empty() && o.label.front() == ' ') o.label.erase(0, 1);
            m.items.push_back(std::move(r));
        }
        std::stable_sort(m.items.begin(), m.items.end(), [](const RawItem& a, const RawItem& b) { return a.sort < b.sort; });
        c.push(std::move(m));
    }

    void on_hover(u32 id, Value result, u8 kind = kInHover) {
        In m;
        m.kind = kind;
        m.id = id;
        const Value contents = result["contents"];
        // (and as Markdown, whole, for the Docs tab: m.text)
        auto one = [&](Value v) {
            if (!m.text.empty()) m.text += "\n\n---\n\n";
            if (v.is_string()) {
                markdown_lines(v.str(), true, &m.lines);
                m.text += v.str();
            } else if (v.is_object()) {
                if (v["kind"].exists()) {
                    markdown_lines(v["value"].str(), v["kind"].str() == "markdown", &m.lines);
                    if (v["kind"].str() == "markdown") m.text += v["value"].str();
                    else m.text += "```\n" + std::string(v["value"].str()) + "\n```";
                } else {  // {language, value}: code
                    std::vector<InfoLine> code;
                    markdown_lines(v["value"].str(), false, &code);
                    for (InfoLine& l : code) l.kind = InfoLine::kCode;
                    m.lines.insert(m.lines.end(), code.begin(), code.end());
                    m.text += "```" + std::string(v["language"].str()) + "\n" + std::string(v["value"].str()) + "\n```";
                }
            }
        };
        if (contents.is_array()) {
            for (Value v : contents) {
                if (!m.lines.empty()) m.lines.push_back({});
                one(v);
            }
        } else {
            one(contents);
        }
        c.push(std::move(m));
    }

    void on_signature(u32 id, Value result) {
        In m;
        m.kind = kInSignature;
        m.id = id;
        const Value sigs = result["signatures"];
        const size_t active = static_cast<size_t>(std::max<i64>(0, result["activeSignature"].integer(0)));
        // Each overload, its argument being typed marked (to go through them,
        // Lsp::signature_next), and the answer as sent, to be named in the
        // next question (activeSignatureHelp).
        for (size_t k = 0; k < sigs.size() && k < 64; ++k) {
            const Value sig = sigs.at(k);
            if (!sig.is_object()) continue;
            SignatureInfo s;
            s.label = sig["label"].str();
            s.index = static_cast<u32>(m.sigs.size());
            doc_lines(sig["documentation"], &s.doc);
            const Value params = sig["parameters"];
            const Value own = sig["activeParameter"];
            const i64 ap = own.is_number() ? own.integer() : result["activeParameter"].integer(0);
            // Parameters are named by text or by position in the label.
            // Text is looked for after the previous parameter, so "int a,
            // int b" finds the second "int", and after the name's bracket,
            // as a word: "r" of orbit_energy(r, mu) is not orbit's.
            const size_t paren = s.label.find('(');
            size_t from = paren == std::string::npos ? 0 : paren + 1, index = 0;
            auto word_char = [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_'; };
            for (Value p : params) {
                const Value label = p["label"];
                size_t a = std::string::npos, b = 0;
                if (label.is_array()) {
                    a = column_in(s.label, static_cast<u32>(label.at(0).integer()), utf16);
                    b = column_in(s.label, static_cast<u32>(label.at(1).integer()), utf16);
                } else if (!label.str().empty()) {
                    const std::string_view want = label.str();
                    for (size_t at = s.label.find(want, from); at != std::string::npos; at = s.label.find(want, at + 1)) {
                        const size_t end = at + want.size();
                        const bool starts = !word_char(want.front()) || at == 0 || !word_char(s.label[at - 1]);
                        const bool ends = !word_char(want.back()) || end >= s.label.size() || !word_char(s.label[end]);
                        if (starts && ends) {
                            a = at, b = end;
                            break;
                        }
                    }
                    if (a == std::string::npos && (a = s.label.find(want, from)) != std::string::npos) b = a + want.size();  // (no whole word: as it is)
                }
                if (a != std::string::npos && b >= a) {
                    from = b;
                    if (static_cast<i64>(index) == ap) {
                        s.param_start = static_cast<u32>(a);
                        s.param_end = static_cast<u32>(b);
                    }
                }
                ++index;
            }
            if (k == active) m.sig = s;
            m.sigs.push_back(std::move(s));
        }
        if (m.sig.empty() && !m.sigs.empty()) m.sig = m.sigs[0];
        for (SignatureInfo& s : m.sigs) s.count = static_cast<u32>(m.sigs.size());
        m.sig.count = static_cast<u32>(m.sigs.size());
        if (!m.sigs.empty()) json::dump(m.text, sigs);
        m.flag = result["activeParameter"].is_number();
        m.version = result["activeParameter"].integer(0);
        c.push(std::move(m));
    }

    void on_definition(u32 id, Value result, u8 kind = kInDefinition) {
        In m;
        m.kind = kind;
        m.id = id;
        const Value first = result.is_array() ? result.at(0) : result;
        if (first.is_object()) {
            const bool link = first["targetUri"].exists();
            m.loc.path = from_uri((link ? first["targetUri"] : first["uri"]).str());
            const RawRange r = range_of(link ? (first["targetSelectionRange"].exists() ? first["targetSelectionRange"] : first["targetRange"])
                                             : first["range"]);
            m.loc.line = r.l0;
            m.loc.character = r.c0;
        }
        // (More than one, as for an overloaded name or a virtual call: every
        // one, as places, to choose from.)
        if (result.is_array() && result.size() > 1) {
            In all;
            fill_places(all, result);
            m.places = std::move(all.places);
            m.ranges = std::move(all.ranges);
        }
        c.push(std::move(m));
    }

    // A hierarchy's items: an item's own (where its name is), or a call's
    // (coming in: the caller, gone to where it calls; going out: the one
    // called, gone to where it is), each with its JSON to send back.
    void on_hierarchy(u32 id, Value result, u8 kind = kInHierarchy) {
        In m;
        m.kind = kind;
        m.id = id;
        for (const Value e : result) {
            const bool in = e["from"].exists(), outgoing = e["to"].exists();
            const Value item = in ? e["from"] : outgoing ? e["to"] : e;
            LspHierItem h;
            h.name = std::string(item["name"].str());
            h.detail = std::string(item["detail"].str());
            h.kind = static_cast<int>(item["kind"].integer());
            h.at.path = from_uri(item["uri"].str());
            const Value ranges = e["fromRanges"];
            const RawRange r = range_of(in && ranges.size() ? ranges.at(0) : item["selectionRange"].exists() ? item["selectionRange"] : item["range"]);
            h.at.line = r.l0;
            h.at.character = r.c0;
            json::dump(h.raw, item);
            if (!h.name.empty() && !h.at.path.empty()) m.hier.push_back(std::move(h));
        }
        c.push(std::move(m));
    }

    // Found references, each with its line's text: read here, from the
    // files on this machine (a file open in a tab gets its own text from
    // the main thread instead).
    void on_references(u32 id, Value result, u8 kind = kInReferences) {
        In m;
        m.kind = kind;
        m.id = id;
        fill_places(m, result);
        c.push(std::move(m));
    }

    void fill_places(In& m, Value result) {
        std::string file_path, file_text;
        std::vector<size_t> line_starts;
        bool readable = false;
        // (A Location, a list of them, or of LocationLinks: implementations
        // and the like come in any of those shapes.)
        std::vector<Value> locs;
        if (result.is_array()) {
            for (Value loc : result) locs.push_back(loc);
        } else if (result.is_object()) {
            locs.push_back(result);
        }
        for (Value loc : locs) {
            LspPlace p;
            const bool link = loc["targetUri"].exists();
            p.path = from_uri((link ? loc["targetUri"] : loc["uri"]).str());
            if (p.path.empty()) continue;
            const RawRange r = range_of(link ? (loc["targetSelectionRange"].exists() ? loc["targetSelectionRange"] : loc["targetRange"]) : loc["range"]);
            m.ranges.push_back(r);
            p.line = r.l0;
            if (p.path != file_path) {
                file_path = p.path;
                file_text.clear();
                line_starts.assign(1, 0);
                readable = c.remote.empty() && read_file(p.path, &file_text);
                if (readable)
                    for (size_t i = 0; i < file_text.size(); ++i)
                        if (file_text[i] == '\n') line_starts.push_back(i + 1);
            }
            if (readable && r.l0 < line_starts.size()) {
                const size_t a = line_starts[r.l0];
                size_t b = file_text.find('\n', a);
                if (b == std::string::npos) b = file_text.size();
                std::string_view line = std::string_view(file_text).substr(a, b - a);
                if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
                p.col = static_cast<u32>(column_in(line, r.c0, utf16));
                p.end_col = r.l1 == r.l0 ? static_cast<u32>(column_in(line, r.c1, utf16)) : static_cast<u32>(line.size());
                p.text = line.substr(0, std::min<size_t>(line.size(), 400));
            } else {
                p.col = r.c0;  // (as the server counts: converted where the text is known)
                p.end_col = r.l1 == r.l0 ? r.c1 : r.c0;
                p.utf16 = utf16;
            }
            m.places.push_back(std::move(p));
        }
    }

    static bool read_file(const std::string& path, std::string* out) {
        FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) return false;
        char buf[65536];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) {
            out->append(buf, n);
            if (out->size() > (64u << 20)) break;
        }
        std::fclose(f);
        return true;
    }

    std::vector<LspTextEdit> text_edits(Value list) {
        std::vector<LspTextEdit> edits;
        for (Value e : list) {
            LspTextEdit t;
            const RawRange r = range_of(e["range"]);
            t.l0 = r.l0, t.c0 = r.c0, t.l1 = r.l1, t.c1 = r.c1;
            t.text = e["newText"].str();
            if (e["insertTextFormat"].integer(1) == 2) t.text = strip_snippet(t.text);  // (a SnippetTextEdit's)
            edits.push_back(std::move(t));
        }
        return edits;
    }

    LspWorkspaceEdit workspace_edit(Value e) {
        LspWorkspaceEdit edit;
        edit.utf16 = utf16;
        auto file = [&](const std::string& path) -> LspFileEdit& {
            for (LspFileEdit& f : edit.files)
                if (f.path == path) return f;
            edit.files.push_back({path, {}});
            return edit.files.back();
        };
        const Value changes = e["documentChanges"];
        if (changes.is_array()) {
            for (Value ch : changes) {
                const std::string_view kind = ch["kind"].str();
                if (!kind.empty()) {  // create, rename or delete a file
                    LspFileOp op;
                    op.kind = kind == "create" ? LspFileOp::kCreate : kind == "rename" ? LspFileOp::kRename : LspFileOp::kDelete;
                    if (kind != "create" && kind != "rename" && kind != "delete") {
                        edit.unsupported = std::string(kind) + " " + uri_to_path(ch["uri"].str());
                        continue;
                    }
                    op.path = from_uri(kind == "rename" ? ch["oldUri"].str() : ch["uri"].str());
                    if (kind == "rename") op.to = from_uri(ch["newUri"].str());
                    const Value o = ch["options"];
                    op.overwrite = o["overwrite"].boolean(false);
                    op.ignore = o[kind == "delete" ? "ignoreIfNotExists" : "ignoreIfExists"].boolean(false);
                    op.recursive = o["recursive"].boolean(false);
                    op.at = edit.files.size();
                    if (op.path.empty() || (kind == "rename" && op.to.empty())) continue;
                    edit.ops.push_back(std::move(op));
                    continue;
                }
                const std::string path = from_uri(ch["textDocument"]["uri"].str());
                if (path.empty()) continue;
                std::vector<LspTextEdit> edits = text_edits(ch["edits"]);
                LspFileEdit& f = file(path);
                f.edits.insert(f.edits.end(), std::make_move_iterator(edits.begin()), std::make_move_iterator(edits.end()));
            }
        } else {
            for (Value ch : e["changes"]) {
                const std::string path = from_uri(ch.key());
                if (path.empty()) continue;
                std::vector<LspTextEdit> edits = text_edits(ch);
                LspFileEdit& f = file(path);
                f.edits.insert(f.edits.end(), std::make_move_iterator(edits.begin()), std::make_move_iterator(edits.end()));
            }
        }
        std::erase_if(edit.files, [](const LspFileEdit& f) { return f.edits.empty(); });
        return edit;
    }

    LspAction action(Value a) {
        LspAction act;
        act.title = a["title"].str();
        if (a["command"].is_string()) {  // a bare Command
            json::Writer w;
            w.begin_object().member("command", a["command"].str()).key("arguments");
            std::string args;
            json::dump(args, a["arguments"].exists() ? a["arguments"] : Value());
            w.raw(a["arguments"].exists() ? args : "[]").end_object();
            act.command = std::move(w.out);
            return act;
        }
        act.kind = a["kind"].str();
        act.preferred = a["isPreferred"].boolean(false);
        act.disabled = a["disabled"]["reason"].str();
        if (a["edit"].is_object()) act.edit = workspace_edit(a["edit"]);
        const Value cmd = a["command"];
        if (cmd.is_object()) {
            json::Writer w;
            w.begin_object().member("command", cmd["command"].str()).key("arguments");
            std::string args;
            if (cmd["arguments"].exists()) json::dump(args, cmd["arguments"]);
            w.raw(args.empty() ? "[]" : args).end_object();
            act.command = std::move(w.out);
        }
        if (!a["edit"].exists() && cmd.exists() == false && a["data"].exists()) json::dump(act.resolve, a);
        return act;
    }

    // The uses of a symbol in one document: their ranges, and what each does.
    void on_highlight(u32 id, Value result) {
        In m;
        m.kind = kInHighlight;
        m.id = id;
        for (Value h : result) {
            m.ranges.push_back(range_of(h["range"]));
            m.use_kinds.push_back(static_cast<u8>(std::clamp<i64>(h["kind"].integer(1), 1, 3)));
        }
        c.push(std::move(m));
    }

    // A document's symbols: nested DocumentSymbols (each with its children),
    // or SymbolInformation, flat, from older servers.
    void on_outline(u32 id, Value result) {
        In m;
        m.kind = kInOutline;
        m.id = id;
        auto add = [&](auto&& self, Value v, u32 depth) -> void {
            LspSymbol y;
            y.name = v["name"].str();
            y.detail = v["detail"].str();
            y.container = v["containerName"].str();
            y.kind = static_cast<u8>(v["kind"].integer());
            y.depth = depth;
            const Value at = v["selectionRange"].exists() ? v["selectionRange"] : v["range"].exists() ? v["range"] : v["location"]["range"];
            const RawRange r = range_of(at);
            y.line = r.l0;
            y.character = r.c0;
            const RawRange all = range_of(v["range"].exists() ? v["range"] : v["location"]["range"]);
            y.first_line = all.l0;
            y.last_line = all.c1 == 0 && all.l1 > all.l0 ? all.l1 - 1 : all.l1;  // (one that ends at a line's start ends on the line before)
            m.symbols.push_back(std::move(y));
            for (Value kid : v["children"]) self(self, kid, depth + 1);
        };
        for (Value v : result) add(add, v, 0);
        c.push(std::move(m));
    }

    // The project's symbols that match: SymbolInformation, or WorkspaceSymbols
    // (whose place may be a file alone).
    void on_symbols(u32 id, Value result) {
        In m;
        m.kind = kInSymbols;
        m.id = id;
        for (Value v : result) {
            LspSymbol y;
            y.name = v["name"].str();
            y.container = v["containerName"].str();
            y.kind = static_cast<u8>(v["kind"].integer());
            const Value loc = v["location"];
            y.path = from_uri(loc["uri"].str());
            if (y.path.empty()) continue;
            if (loc["range"].exists()) {
                const RawRange r = range_of(loc["range"]);
                y.line = r.l0;
                y.character = r.c0;
            }
            m.symbols.push_back(std::move(y));
        }
        c.push(std::move(m));
    }

    void on_actions(u32 id, Value result, bool resolved) {
        In m;
        m.kind = resolved ? kInResolve : kInActions;
        m.id = id;
        if (resolved) {
            if (result.is_object()) m.actions.push_back(action(result));
        } else {
            for (Value a : result) {
                LspAction x = action(a);
                if (!x.title.empty()) m.actions.push_back(std::move(x));
            }
        }
        c.push(std::move(m));
    }

    RawLens lens(Value l) {
        RawLens r;
        r.r = range_of(l["range"]);
        const Value cmd = l["command"];
        if (cmd.is_object()) {
            r.title = cmd["title"].str();
            r.name = cmd["command"].str();
            json::Writer w;
            w.begin_object().member("command", cmd["command"].str()).key("arguments");
            std::string args;
            if (cmd["arguments"].exists()) json::dump(args, cmd["arguments"]);
            w.raw(args.empty() ? "[]" : args).end_object();
            r.command = std::move(w.out);
        } else if (lens_resolve) {
            json::dump(r.resolve, l);
        }
        // (Line breaks in one would not fit at a line's end.)
        std::replace(r.title.begin(), r.title.end(), '\n', ' ');
        return r;
    }

    void on_lenses(u32 id, Value result, bool resolved) {
        In m;
        m.kind = resolved ? kInLensResolve : kInLenses;
        m.id = id;
        if (resolved) {
            if (result.is_object()) m.lenses.push_back(lens(result));
        } else {
            for (Value l : result) m.lenses.push_back(lens(l));
            std::stable_sort(m.lenses.begin(), m.lenses.end(), [](const RawLens& a, const RawLens& b) { return a.r.l0 != b.r.l0 ? a.r.l0 < b.r.l0 : a.r.c0 < b.r.c0; });
        }
        c.push(std::move(m));
    }

    // Where a link's target goes. A file's ("file:///a/b.h", "file:///a/b.h#L12",
    // "#L12,3" or "#12:3": a line from 1, and a column) on the server's
    // machine; anything else ("https://...") as it is.
    RawLink link(Value l) {
        RawLink r;
        r.r = range_of(l["range"]);
        const std::string_view t = l["target"].str();
        if (t.empty()) {
            if (link_resolve) json::dump(r.resolve, l);
            return r;
        }
        if (!t.starts_with("file:")) {
            r.url = t;
            return r;
        }
        std::string_view base = t, frag;
        if (const size_t hash = t.find('#'); hash != std::string_view::npos) base = t.substr(0, hash), frag = t.substr(hash + 1);
        if (const size_t q = base.find('?'); q != std::string_view::npos) base = base.substr(0, q);
        r.at.path = from_uri(base);
        if (!frag.empty() && (frag[0] == 'L' || frag[0] == 'l')) frag.remove_prefix(1);
        auto number = [&](u32* out) {
            size_t i = 0;
            u32 n = 0;
            for (; i < frag.size() && i < 9 && frag[i] >= '0' && frag[i] <= '9'; ++i) n = n * 10 + static_cast<u32>(frag[i] - '0');
            frag.remove_prefix(i);
            if (i && n) *out = n - 1;
            return i > 0;
        };
        r.line = number(&r.at.line);
        if (r.line && !frag.empty() && (frag[0] == ',' || frag[0] == ':' || frag[0] == 'C' || frag[0] == 'c')) {
            frag.remove_prefix(1);
            number(&r.at.character);
        }
        return r;
    }

    void on_links(u32 id, Value result, bool resolved) {
        In m;
        m.kind = resolved ? kInLinkResolve : kInLinks;
        m.id = id;
        if (resolved) {
            if (result.is_object()) m.links.push_back(link(result));
        } else {
            for (Value l : result) m.links.push_back(link(l));
        }
        c.push(std::move(m));
    }

    void on_hints(u32 id, Value result, bool error) {
        In m;
        m.kind = kInHints;
        m.id = id;
        m.flag = error;  // (no hints said, rather than none there)
        for (Value h : result) {
            RawHint r;
            r.line = static_cast<u32>(std::max<i64>(0, h["position"]["line"].integer()));
            r.character = static_cast<u32>(std::max<i64>(0, h["position"]["character"].integer()));
            const Value label = h["label"];
            if (label.is_string()) {
                r.label = label.str();
            } else {
                for (Value part : label) r.label += part["value"].str();
            }
            // (Line breaks in one would not fit between two characters.)
            std::replace(r.label.begin(), r.label.end(), '\n', ' ');
            if (r.label.empty()) continue;
            r.kind = static_cast<u8>(std::clamp<i64>(h["kind"].integer(0), 0, 2));
            r.pad_left = h["paddingLeft"].boolean(false);
            r.pad_right = h["paddingRight"].boolean(false);
            m.hints.push_back(std::move(r));
        }
        std::stable_sort(m.hints.begin(), m.hints.end(), [](const RawHint& a, const RawHint& b) { return a.line != b.line ? a.line < b.line : a.character < b.character; });
        c.push(std::move(m));
    }

    // Semantic tokens: the whole list, or the changes to the last one
    // (applied here, to the copy kept for that document).
    void on_tokens(u32 id, Value result, const std::string& uri, const std::string* against) {
        In m;
        m.kind = kInTokens;
        m.id = id;
        Tokens& t = tokens[uri];
        if (result["data"].is_array()) {
            t.data.clear();
            t.data.reserve(result["data"].size());
            for (Value v : result["data"]) t.data.push_back(static_cast<u32>(v.integer()));
        } else if (result["edits"].is_array()) {
            // Edits are against the old list; applied from the last, they leave the earlier ones' places alone.
            std::vector<std::pair<size_t, Value>> edits;
            for (Value e : result["edits"]) edits.push_back({static_cast<size_t>(std::max<i64>(0, e["start"].integer())), e});
            std::stable_sort(edits.begin(), edits.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            for (const auto& [start, e] : edits) {
                const size_t at = std::min(start, t.data.size());
                const size_t gone = std::min<size_t>(static_cast<size_t>(std::max<i64>(0, e["deleteCount"].integer())), t.data.size() - at);
                std::vector<u32> in;
                for (Value v : e["data"]) in.push_back(static_cast<u32>(v.integer()));
                t.data.erase(t.data.begin() + static_cast<std::ptrdiff_t>(at), t.data.begin() + static_cast<std::ptrdiff_t>(at + gone));
                t.data.insert(t.data.begin() + static_cast<std::ptrdiff_t>(at), in.begin(), in.end());
            }
        } else {
            m.flag = true;  // nothing (null, or an error): the request failed
        }
        t.result = result["resultId"].str();
        m.result_id = t.result;
        if (!m.flag && against) m.decoded = decode_tokens(*against, t.data, utf16);  // (the main thread takes them as they are)
        c.push(std::move(m));
    }

    // Work the server says it is doing (begun, how far, ended), such as
    // clangd's background index ("indexing", "31/72").
    void on_progress(Value params) {
        const Value value = params["value"];
        const std::string_view kind = value["kind"].str();
        In m;
        m.kind = kInProgress;
        json::dump(m.text, params["token"]);
        m.id = kind == "begin" ? 1 : kind == "report" ? 2 : kind == "end" ? 3 : 0;
        if (!m.id) return;
        m.result_id = value["title"].str();
        m.message = value["message"].str();
        m.version = value["percentage"].is_number() ? value["percentage"].integer() : -1;
        c.push(std::move(m));
    }

    void handle(std::string body) {
        log_trim();
        json::Doc doc;
        if (!doc.parse(std::move(body))) return;
        const Value v = doc.root();
        const Value id = v["id"];
        const std::string_view method = v["method"].str();
        if (!method.empty()) {
            if (id.exists()) answer_request(id, method, v["params"]);
            else if (method == "textDocument/publishDiagnostics") on_diagnostics(v["params"]);
            else if (method == "$/progress") on_progress(v["params"]);
            else if (method == "window/logMessage") log_message(v["params"]);
            else if (method == "window/showMessage") {  // (an error or a warning for the user: said; the rest only logged)
                log_message(v["params"]);
                if (const i64 type = v["params"]["type"].integer(3); type <= 2) {
                    In m;
                    m.kind = kInShowMessage;
                    m.id = static_cast<u32>(std::max<i64>(1, type));
                    m.message = v["params"]["message"].str();
                    c.push(std::move(m));
                }
            }
            return;
        }
        if (!id.is_number()) return;
        const u32 n = static_cast<u32>(id.integer());
        const Value result = v["result"];  // absent after an error: everything below reads as empty
        if (n == 1) {
            if (v["error"].exists()) {
                In m;
                m.kind = kInFailed;
                m.text = c.server.name + " refused to start: " + std::string(v["error"]["message"].str());
                c.push(std::move(m));
            } else {
                on_initialized(result);
            }
            return;
        }
        const auto it = waiting.find(n);
        if (it == waiting.end()) return;
        const Waiting w = std::move(it->second);
        waiting.erase(it);
        switch (w.kind) {
            case kInCompletion: on_completion(n, result); break;
            case kInHover: on_hover(n, result); break;
            case kInInspHover: on_hover(n, result, kInInspHover); break;
            case kInInspDef:
            case kInInspDecl:
            case kInInspType: on_definition(n, result, w.kind); break;
            case kInInspRefs:
            case kInInspImpls: {  // (how many: a list, one place, or none; and the references, where)
                In m;
                m.kind = w.kind;
                m.id = n;
                m.version = result.is_array() ? static_cast<i64>(result.size()) : result.is_object() ? 1 : 0;
                if (w.kind == kInInspRefs && result.is_array())
                    for (const Value loc : result) {
                        if (m.hier.size() >= 2000) break;
                        LspHierItem h;
                        const Value uri = loc["uri"].exists() ? loc["uri"] : loc["targetUri"];
                        h.at.path = from_uri(uri.str());
                        const RawRange r = range_of(loc["range"].exists() ? loc["range"] : loc["targetSelectionRange"]);
                        h.at.line = r.l0, h.at.character = r.c0;
                        if (!h.at.path.empty()) m.hier.push_back(std::move(h));
                    }
                c.push(std::move(m));
                break;
            }
            case kInInspCallPrep:
            case kInInspTypePrep:
            case kInInspCallers:
            case kInInspCallees:
            case kInInspSupers:
            case kInInspSubs:
                on_hierarchy(n, result, w.kind);
                break;
            case kInInspExpand: {  // (rust-analyzer's: the macro call at the place, expanded)
                In m;
                m.kind = kInInspExpand;
                m.id = n;
                if (result.is_object()) m.text = std::string(result["expansion"].str());
                c.push(std::move(m));
                break;
            }
            case kInInspHighlight: {  // (how many places of each kind: text, read, write)
                In m;
                m.kind = kInInspHighlight;
                m.id = n;
                for (const Value h : result) {
                    const i64 k = h["kind"].exists() ? h["kind"].integer() : 1;
                    ++m.counts[std::clamp<i64>(k, 1, 3)];
                }
                c.push(std::move(m));
                break;
            }
            case kInSignature: on_signature(n, result); break;
            case kInDefinition: on_definition(n, result); break;
            case kInReferences: on_references(n, result); break;
            case kInPlaces: on_references(n, result, kInPlaces); break;
            case kInHighlight: on_highlight(n, result); break;
            case kInOutline: on_outline(n, result); break;
            case kInSymbols: on_symbols(n, result); break;
            case kInHierarchy: on_hierarchy(n, result); break;
            case kInCount: {  // (how many: nothing else is needed of them)
                In m;
                m.kind = kInCount;
                m.id = n;
                m.version = result.is_array() ? static_cast<i64>(result.size()) : 0;
                c.push(std::move(m));
                break;
            }
            case kInSwitch: {  // (clangd's: the other file's URI, or null)
                In m;
                m.kind = kInSwitch;
                m.id = n;
                m.text = result.is_string() ? from_uri(result.str()) : std::string();
                c.push(std::move(m));
                break;
            }
            case kInPrepareRename: {
                In m;
                m.kind = kInPrepareRename;
                m.id = n;
                if (v["error"].exists()) {
                    m.text = v["error"]["message"].str();
                    m.flag = true;  // refused
                } else if (result["range"].is_object()) {
                    m.range = range_of(result["range"]);
                    m.result_id = result["placeholder"].str();
                } else if (result["start"].is_object()) {
                    m.range = range_of(result);
                } else if (result["defaultBehavior"].boolean(false)) {
                    m.version = 0;  // the word there
                } else {
                    m.flag = true;  // null: not something to rename
                }
                c.push(std::move(m));
                break;
            }
            case kInRename: {
                In m;
                m.kind = kInRename;
                m.id = n;
                if (v["error"].exists()) m.text = v["error"]["message"].str();
                else m.wedit = workspace_edit(result);
                c.push(std::move(m));
                break;
            }
            case kInMoving: {
                In m;
                m.kind = kInMoving;
                m.id = n;
                if (!v["error"].exists()) m.wedit = workspace_edit(result);
                c.push(std::move(m));
                break;
            }
            case kInFormat: {
                In m;
                m.kind = kInFormat;
                m.id = n;
                m.flag = v["error"].exists();
                if (m.flag) m.text = v["error"]["message"].str();
                m.edits = text_edits(result);
                c.push(std::move(m));
                break;
            }
            case kInActions: on_actions(n, result, false); break;
            case kInResolve: on_actions(n, result, true); break;
            case kInLenses: on_lenses(n, result, false); break;
            case kInLensResolve: on_lenses(n, result, true); break;
            case kInLinks: on_links(n, result, false); break;
            case kInLinkResolve: on_links(n, result, true); break;
            case kInItemResolve: {  // (its documentation and detail: the rest stays as it was)
                In m;
                m.kind = kInItemResolve;
                m.id = n;
                if (result.is_object()) {
                    m.text = result["detail"].str();
                    doc_lines(result["documentation"], &m.lines);
                }
                c.push(std::move(m));
                break;
            }
            case kInHints: on_hints(n, result, v["error"].exists()); break;
            case kInTokens: on_tokens(n, result, w.about, w.against.get()); break;
            case kInPull: on_pull(n, result, from_uri(w.about)); break;
            case kInWorkspacePull: on_workspace_pull(n, result); break;
            case kInCommand:  // (a command run for its answer: the answer as JSON, or the error's message)
            case kInRaw: {    // (and a script's request)
                In m;
                m.kind = w.kind;
                m.id = n;
                if (v["error"].exists()) {
                    m.flag = true;
                    m.text = v["error"]["message"].str();
                } else {
                    json::dump(m.text, result);
                }
                c.push(std::move(m));
                break;
            }
            case kInIgnore: {  // (answered: nothing else is needed of it)
                In m;
                m.kind = kInIgnore;
                m.id = n;
                c.push(std::move(m));
                break;
            }
            default: break;
        }
    }

    // Splits what has been read into messages.
    void drain_input() {
        for (;;) {
            const std::string_view rest = std::string_view(inbuf).substr(in_at);
            const size_t head_end = rest.find("\r\n\r\n");
            if (head_end == std::string_view::npos) break;
            // The length's header is looked for anywhere in the head, not
            // only at a line's start: a server that prints a line of its own
            // ("\n" alone, which ends no header) puts it in front, and so
            // does a message skipped below (its body is then in front of
            // the next header).
            size_t length = 0;
            bool found = false;
            const std::string_view head = rest.substr(0, head_end);
            static const char name[] = "content-length:";
            for (size_t at = 0; at + sizeof name - 1 <= head.size(); ++at) {
                bool same = true;
                for (size_t i = 0; same && i < sizeof name - 1; ++i) same = std::tolower(static_cast<unsigned char>(head[at + i])) == name[i];
                if (!same) continue;
                std::string_view value = head.substr(at + sizeof name - 1);
                value = value.substr(0, value.find("\r\n"));
                length = std::strtoull(std::string(value).c_str(), nullptr, 10);
                found = true;  // (the last one counts: anything before it is not a header)
            }
            if (!found || length > (1u << 30)) {  // not a message we can make sense of: resynchronize past it
                in_at += head_end + 4;
                continue;
            }
            if (rest.size() < head_end + 4 + length) break;
            handle(std::string(rest.substr(head_end + 4, length)));
            in_at += head_end + 4 + length;
        }
        if (in_at > 0 && in_at >= inbuf.size() / 2) {
            inbuf.erase(0, in_at);
            in_at = 0;
        }
    }

    void take_outgoing() {
        // (text_mu first, then mu: the order the main thread takes them in too.)
        std::lock_guard text_lock(c.text_mu);
        std::vector<Out> queued;
        {
            std::lock_guard lock(c.mu);
            queued.swap(c.out);
        }
        // Of several whole-document changes with nothing between that
        // needs the older one, only the newest is worth sending.
        bool later_whole = false;
        const void* later_doc = nullptr;
        for (size_t i = queued.size(); i-- > 0;) {
            Out& o = queued[i];
            if (o.whole) {
                if (later_whole && later_doc == o.doc) o.dead = true;
                later_whole = true;
                later_doc = o.doc;
            } else if (o.id || o.pieces || o.text || o.head.find("didClose") != std::string::npos) {
                later_whole = false;
            }
        }
        std::string body, text;
        for (Out& o : queued) {
            if (o.dead) continue;
            if (o.forget) {
                tokens.erase(o.about);
                continue;
            }
            if (o.configure) {  // (what workspace/configuration answers, and pylsp's way: the settings sent whole)
                frame(R"({"jsonrpc":"2.0","method":"workspace/didChangeConfiguration","params":{"settings":)" + o.head + "}}");
                settings.parse(std::move(o.head));
                continue;
            }
            if (o.id) waiting[o.id] = {o.kind, std::move(o.about), std::move(o.against)};
            if (!o.pieces && !o.text) {
                frame(o.head);
                continue;
            }
            // The document's text, as one JSON string made piece by piece.
            body = std::move(o.head);
            if (o.text) {
                json::quote(body, *o.text);
            } else {
                text.clear();
                size_t total = 0;
                for (const Piece& p : *o.pieces) total += p.len;
                text.reserve(total);
                for (const Piece& p : *o.pieces) text.append(p.p, p.len);
                json::quote(body, text);
            }
            body += o.tail;
            frame(body);
        }
    }

    void main() {
        std::string why;
        if (!spawn(&why)) {
            In m;
            m.kind = kInFailed;
            m.text = why;
            m.flag = c.none_there;  // (then none of them is to be tried again there)
            m.missing = c.missing;
            c.push(std::move(m));
            return;
        }
        send_initialize();
        bool stopping = false, eof = false;
        u64 deadline = 0;
        char buf[65536];
        while (!eof) {
            take_outgoing();
            if (!stopping) {
                std::lock_guard lock(c.mu);
                stopping = c.stop;
                if (stopping) {
                    frame(R"({"jsonrpc":"2.0","id":2,"method":"shutdown","params":null})");
                    frame(R"({"jsonrpc":"2.0","method":"exit","params":null})");
                    deadline = steady_ms() + 300;
                }
            }
            if (stopping && (out_at >= outbuf.size() || steady_ms() >= deadline)) break;

            // (The server's input only while something waits to be written: a
            // server that has closed it would have poll() say so, at once,
            // every time, and the loop spin until its output ends.)
            pollfd fds[3] = {{from_fd, POLLIN, 0}, {c.wake_r, POLLIN, 0}, {out_at < outbuf.size() ? to_fd : -1, POLLOUT, 0}};
            const int timeout = stopping ? static_cast<int>(deadline - std::min(deadline, steady_ms())) + 1 : -1;
            if (::poll(fds, 3, timeout) < 0 && errno != EINTR) break;
            if (fds[1].revents & POLLIN) {
                while (read(c.wake_r, buf, sizeof buf) > 0) {
                }
            }
            if (fds[2].revents & (POLLOUT | POLLERR | POLLHUP)) {
                while (out_at < outbuf.size()) {
                    const ssize_t n = write(to_fd, outbuf.data() + out_at, outbuf.size() - out_at);
                    if (n > 0) {
                        out_at += static_cast<size_t>(n);
                    } else if (n < 0 && try_later(errno)) {
                        break;
                    } else {
                        eof = true;  // the server is gone
                        break;
                    }
                }
                if (out_at >= outbuf.size()) {
                    outbuf.clear();
                    out_at = 0;
                }
            }
            if (fds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
                for (;;) {
                    const ssize_t n = read(from_fd, buf, sizeof buf);
                    if (n > 0) {
                        inbuf.append(buf, static_cast<size_t>(n));
                    } else if (n < 0 && try_later(errno)) {
                        break;
                    } else {
                        eof = true;
                        break;
                    }
                }
                if (!stopping) drain_input();
            }
        }
        close(to_fd);
        close(from_fd);

        if (c.rconn) {  // (on another machine: the same, there)
            if (c.rconn->wait(c.rproc, 250) == -2) {
                c.rconn->kill(c.rproc, SIGTERM);
                if (c.rconn->wait(c.rproc, 400) == -2) {
                    c.rconn->kill(c.rproc, SIGKILL);
                    c.rconn->wait(c.rproc, 2000);
                }
            }
            if (!stopping) {
                In m;
                m.kind = kInStopped;
                // (Ended with the connection, which is coming back, and the
                // server with it: the status bar says the link dropped.)
                if (c.rconn->state() == Remote::kReady) m.text = c.server.name + " stopped";
                c.push(std::move(m));
            }
            return;
        }
        // The server gets a moment to leave by itself, then is made to.
        const pid_t server_pid = c.pid.load();
        int ended = -1;  // (how it ended, as waitpid says: -1 not known)
        auto gone = [&](int ms) {
            const u64 until = steady_ms() + static_cast<u64>(ms);
            for (;;) {
                int status;
                const pid_t r = waitpid(server_pid, &status, WNOHANG);
                if (r == server_pid) ended = status;
                if (r == server_pid || (r < 0 && errno != EINTR)) return true;
                if (steady_ms() >= until) return false;
                usleep(5000);
            }
        };
        if (!gone(250)) {
            kill(server_pid, SIGTERM);
            if (!gone(400)) {
                kill(server_pid, SIGKILL);
                gone(2000);
            }
        }
        c.pid = 0;
        if (!stopping) {
            In m;
            m.kind = kInStopped;
            m.text = c.server.name + " stopped";
            // (How, where it went by itself: a crash's signal, an exit's code.)
            if (ended >= 0 && WIFSIGNALED(ended)) m.text += " (" + signal_words(WTERMSIG(ended)) + ")";
            else if (ended >= 0 && WIFEXITED(ended) && WEXITSTATUS(ended) != 0) m.text += " (exit code " + std::to_string(WEXITSTATUS(ended)) + ")";
            // (Installed, but not whole: what is missing, in place of that.)
            if (c.server.cannot_start.size() == 2 && read_text(log_file, 1000).find(c.server.cannot_start[0]) != std::string::npos) m.text = c.server.name + " is not all installed: " + c.server.cannot_start[1];
            c.push(std::move(m));
        }
    }
};

// (This thread keeps the priority of the thread that made it, the one that
// draws: that thread wakes it at every edit, and waking one of lower
// priority (see qos.hpp) cost the edit 0.9 µs more, measured.)
void Lsp::Conn::run(std::shared_ptr<Conn> self) {
    Worker w(*self);
    w.main();
}

void Lsp::fuzz_messages(std::string_view text, std::string_view bytes, size_t piece, bool utf16) {
    Conn conn;
    conn.inbox = std::make_shared<Inbox>();
    conn.server.name = "fuzz";
    Conn::Worker w(conn);
    w.log_file = "/dev/null";
    w.utf16 = utf16;
    w.item_resolve = w.lens_resolve = w.link_resolve = true;
    const auto against = std::make_shared<const std::string>(text);
    constexpr u32 kKinds = kInInspExpand;
    piece = std::max<size_t>(piece, 1);
    for (size_t at = 0; at < bytes.size(); at += piece) {
        for (u32 id = 2; id < 2 + kKinds; ++id)  // (each answered one asked again: an answer to each kind can come)
            if (!w.waiting.contains(id)) w.waiting[id] = {static_cast<u8>(1 + (id - 2) % kKinds), "file:///a.c", against};
        w.inbuf.append(bytes.substr(at, piece));
        w.drain_input();
        w.outbuf.clear();
    }
}

#endif  // !_WIN32

// ---------------------------------------------------------------- main thread: messages

namespace {

void queue(Lsp::Conn& c, Lsp::Conn::Out&& o) {
#if !defined(_WIN32)
    bool was_empty;
    {
        std::lock_guard lock(c.mu);
        was_empty = c.out.empty();
        if (o.whole && !c.out.empty() && c.out.back().whole && c.out.back().doc == o.doc) c.out.back() = std::move(o);
        else c.out.push_back(std::move(o));
    }
    if (was_empty) c.wake();  // otherwise the worker is already on its way
#else
    (void)c;
    (void)o;
#endif
}

void send(Lsp::Conn& c, std::string json, u32 id = 0, u8 kind = 0, std::string about = {}) {
    Lsp::Conn::Out o;
    o.head = std::move(json);
    o.id = id;
    o.kind = kind;
    o.about = std::move(about);
    queue(c, std::move(o));
}

}  // namespace

// A message that carries the whole document. The document in front hands
// its text over as a list of pieces, turned into JSON on the worker thread,
// so the size of the file costs the main thread nothing; any other's is
// copied (its buffer may be read again from disk while the message waits).
static void send_document(Lsp::Document& d, bool pinned, std::string head, std::string tail, bool replaces_unsent) {
    Lsp::Conn::Out o;
    o.head = std::move(head);
    o.tail = std::move(tail);
    o.doc = &d;
    o.whole = replaces_unsent;
    if (d.cells) {
        o.text = std::make_shared<const std::string>(d.code);
    } else if (pinned) {
        auto pieces = std::make_shared<std::vector<Piece>>();
        d.buf->snapshot(pieces.get());
        o.pieces = std::move(pieces);
    } else {
        o.text = std::make_shared<const std::string>(d.buf->text(0, d.buf->size()));
    }
    queue(*d.server->conn, std::move(o));
}

// The document in front, no longer: what is still queued with its pieces
// becomes copies, so that its buffer may go or be read again.
void Lsp::materialize(Document* d) {
    if (!d || !d->server || !d->server->conn) return;
    Conn& c = *d->server->conn;
    std::lock_guard text_lock(c.text_mu);
    std::lock_guard lock(c.mu);
    for (Conn::Out& o : c.out) {
        if (o.doc != d || !o.pieces) continue;
        std::string text;
        for (const Piece& p : *o.pieces) text.append(p.p, p.len);
        o.text = std::make_shared<const std::string>(std::move(text));
        o.pieces.reset();
    }
}

// ---------------------------------------------------------------- documents

// Column of `off` within its line, the way the server counts. In UTF-16
// that is counted from the last place asked about on the same line when
// that is before `off` (a long line is not walked from its start at every
// key), else from the line's start.
u32 Lsp::Document::character_of(u64 line_start, u64 off) {
    if (!server->caps.utf16) return static_cast<u32>(off - line_start);
    u64 from = line_start;
    u32 units = 0;
    if (col_line == line_start && col_off <= off) {
        from = col_off;
        units = col_units;
    }
    // One unit per character, two for those outside the first plane: every
    // byte that starts a character counts one, a four-byte starter one more.
    u64 left = off - from;
    for (Buffer::Reader rd = buf->reader(from); left > 0;) {
        const std::string_view ch = rd.chunk();
        if (ch.empty()) break;
        const size_t n = static_cast<size_t>(std::min<u64>(left, ch.size()));
        const u8* p = reinterpret_cast<const u8*>(ch.data());
        u32 run = 0;
        for (size_t i = 0; i < n; ++i) run += static_cast<u32>((p[i] & 0xC0) != 0x80) + static_cast<u32>(p[i] >= 0xF0);
        units += run;
        rd.advance(static_cast<u32>(n));
        left -= n;
    }
    col_line = line_start;
    col_off = off;
    col_units = units;
    return units;
}

void Lsp::Document::position_json(std::string& out, u64 off) {
    const u64 line = buf->line_of(off);
    u32 character = character_of(buf->line_start(line), off);
    if (cells) {  // (what is in front of a cell's line is not in the file, nor is what is in no cell)
        const LspCell* c = cell_at(cells->cells, static_cast<u32>(line), language);
        character = c ? character - std::min(character, c->cut[line - c->line]) : 0;
    }
    char text[64];
    const int n = std::snprintf(text, sizeof text, R"({"line":%llu,"character":%u})", static_cast<unsigned long long>(line), character);
    out.append(text, static_cast<size_t>(std::min<int>(n, sizeof text - 1)));
}

void Lsp::Document::before_edit(u64 off, u64 remove_len) {
    // In UTF-16 the column where the removed text ends has to be worked out
    // while that text is still there.
    if (!opened || !server->caps.utf16 || server->caps.sync != 2) return;
    const u64 end = off + remove_len;
    old_end_char = character_of(buf->line_start(buf->line_of(end)), end);
}

void Lsp::Document::move_marks(const TextEdit& e) {
    const i64 delta = static_cast<i64>(e.new_end) - static_cast<i64>(e.old_end);
    auto moved = [&](u64 x, u64 inside) {
        if (x <= e.start) return x;
        if (x >= e.old_end) return static_cast<u64>(static_cast<i64>(x) + delta);
        return inside;
    };
    // Diagnostics and hints stay on the text they were about until the
    // server sends new ones.
    if (!diags.empty()) {
        for (Diagnostic& d : diags) {
            d.start = moved(d.start, e.start);
            d.end = std::max(d.start, moved(d.end, e.new_end));
        }
        ++hub->impl_->diags_gen_;
        ++hub->impl_->problems_gen_;
    }
    if (!hints.empty()) {
        // (One inside what was replaced goes with it.)
        std::erase_if(hints, [&](const InlayHint& h) { return h.off > e.start && h.off < e.old_end; });
        for (InlayHint& h : hints) h.off = moved(h.off, e.start);
        ++hints_gen;
    }
    hints_stale = true;
    if (!lenses.empty()) {
        const size_t had = lenses.size();
        std::erase_if(lenses, [&](const CodeLens& l) { return l.off > e.start && l.off < e.old_end; });
        if (lenses.size() != had) ++lenses_given;
        for (CodeLens& l : lenses) l.off = moved(l.off, e.start);
        ++lenses_gen;
    }
    lenses_stale = true;
    if (!tokens.empty()) {
        std::erase_if(tokens, [&](const SemanticToken& t) { return t.end > e.start && t.start < e.old_end; });
        for (SemanticToken& t : tokens) {
            t.start = moved(t.start, e.start);
            t.end = moved(t.end, e.start);
        }
        ++tokens_gen;
    }
}

void Lsp::Document::on_edit(const TextEdit& e) {
    // (The editor counts its revision up once this returns.)
    const bool same_text = !ed || ed->revision() == rev;
    if (ed) rev = ed->revision() + 1;
    ++version;
    if (hub->impl_->front_ == this) {
        hub->impl_->complete_first_edit_ = std::min(hub->impl_->complete_first_edit_, e.start);
        // (Typing on from where completion was asked: still known where the text after it went.)
        hub->impl_->complete_typed_ = e.start == e.old_end && e.start == hub->impl_->complete_typed_ ? e.new_end : ~0ull;
    }
    move_marks(e);
    const i64 delta = static_cast<i64>(e.new_end) - static_cast<i64>(e.old_end);
    // The cached UTF-16 column holds while the text before it on its line
    // is as it was: a change after it leaves it be, one wholly before its
    // line (not taking the line's own start with it) moves it.
    if (col_line != ~0ull && e.start < col_off) {
        if (e.old_end < col_line) {
            col_line = static_cast<u64>(static_cast<i64>(col_line) + delta);
            col_off = static_cast<u64>(static_cast<i64>(col_off) + delta);
        } else {
            col_line = ~0ull;
        }
    }
    if (!opened || server->caps.sync == 0) return;
    const bool pinned = hub->impl_->front_ == this;
    std::string m = change_head;
    m += std::to_string(version);
    if (server->caps.sync == 1 || !same_text) {
        // (A text read afresh since the last change: the server's copy is
        // not that text, and only the whole of it will do.)
        m += R"(},"contentChanges":[{"text":)";
        send_document(*this, pinned, std::move(m), "}]}}", same_text);
    } else {
        char num[192];
        const u32 c0 = server->caps.utf16 ? character_of(buf->line_start(e.start_row), e.start) : e.start_col;
        const u32 c1 = server->caps.utf16 ? old_end_char : e.old_end_col;
        const int n = std::snprintf(num, sizeof num, R"(},"contentChanges":[{"range":{"start":{"line":%u,"character":%u},"end":{"line":%u,"character":%u}},"text":)",
                                    e.start_row, c0, e.old_end_row, c1);
        m.append(num, static_cast<size_t>(std::min<int>(n, sizeof num - 1)));
        const u64 len = e.new_end - e.start;
        if (len > 256 * 1024) {
            // A big paste: cheaper to hand over the document than to copy the
            // pasted text here. (A change without a range means "all of it".)
            std::string whole = change_head;
            whole += std::to_string(version);
            whole += R"(},"contentChanges":[{"text":)";
            send_document(*this, pinned, std::move(whole), "}]}}", false);
        } else {
            const std::string text = buf->text(e.start, len);
            json::quote(m, text);
            m += "}]}}";
            send(*server->conn, std::move(m));
            ++hub->impl_->sent_;
            // Typing along a line: the column after what went in is known
            // from the one before it, without counting from the line's start.
            if (server->caps.utf16 && e.new_end_row == e.start_row) {
                col_line = buf->line_start(e.start_row);
                col_off = e.new_end;
                col_units = c0 + utf16_units(text);
            }
        }
    }
    if (server->caps.pull) hub->pull_document(this);
}

Lsp::Document* Lsp::doc_of(u64 key) const {
    if (impl_->front_ && impl_->front_->key == key) return impl_->front_;
    if (Document* d = whole_of(key)) return d;
    for (const std::unique_ptr<Document>& d : impl_->docs_)
        if (d->key == key && !d->primary) return d.get();
    return nullptr;
}

Lsp::Document* Lsp::whole_of(u64 key) const {
    for (const std::unique_ptr<Document>& d : impl_->docs_)
        if (d->key == key && !d->primary && !d->cells) return d.get();
    return nullptr;
}

Lsp::Document* Lsp::part_of(u64 key, std::string_view language) const {
    for (const std::unique_ptr<Document>& d : impl_->docs_)
        if (d->key == key && !d->primary && d->cells && d->language == language) return d.get();
    return nullptr;
}

Lsp::Document* Lsp::part_at(u64 key, u64 at) const {
    if (Cells* c = cells_of(key)) {
        c->sync();
        const Buffer& b = c->ed->buf;
        if (const LspCell* cell = cell_at(c->cells, static_cast<u32>(b.line_of(std::min(at, b.size()))))) return part_of(key, cell->language);
    }
    return whole_of(key);
}

Lsp::Cells* Lsp::cells_of(u64 key) const {
    for (const std::unique_ptr<Cells>& c : impl_->cells_)
        if (c->key == key) return c.get();
    return nullptr;
}

const std::string& Lsp::Document::shown() const { return cells ? cells->path : path; }

void Lsp::Document::cells_range_home(RawRange* r) const { cells_range(cells->cells, language, &r->l0, &r->c0, &r->l1, &r->c1); }

bool Lsp::Document::edit_home(LspTextEdit* e) const {
    if (!cells) return true;
    return cells_edit(cells->cells, language, static_cast<u32>(buf->line_count()), [this](u32 line, u32 bytes) { return cells->lead(line, bytes); }, e) == CellEdit::kMade;
}

// ---- a note's cells

template <class F>
void Lsp::Cells::each(F&& f) const {
    for (const std::unique_ptr<Document>& d : hub->impl_->docs_)
        if (d->key == key && !d->primary) f(*d);
}

// The path a language's cells have as a file of its server's: the note's
// own with that language's ending ("Compilers.md.py"), so that what is
// beside the note is beside it, and never a file that is there.
std::string Lsp::Cells::file(std::string_view what, const std::string& language) const {
    std::string name = path + std::string(what);
    const std::string end = "." + (source.ending ? source.ending(language) : language);
#if !defined(_WIN32)
    for (struct stat st{}; stat((name + end).c_str(), &st) == 0;) name += ".cells";
#endif
    return name + end;
}

// The languages of its cells; to_open: but for those whose only cells are
// still being started (the cursor is on the line that names the language:
// "c", on the way to "cpp").
std::vector<std::string> Lsp::Cells::languages(bool to_open) const {
    std::vector<std::string> out;
    const u32 cursor = static_cast<u32>(ed->buf.line_of(ed->cursor()));
    for (const LspCell& c : cells)
        if (!c.cut.empty() && !(to_open && cursor + 1 == c.line) && std::ranges::find(out, c.language) == out.end()) out.push_back(c.language);
    return out;
}

void Lsp::Cells::on_edit(const TextEdit& e) {
    rev = ed->revision() + 1;  // (the editor counts it up once this returns)
    stale = true;
    each([&](Document& d) {
        if (d.cells) d.move_marks(e);
    });
    Impl& i = *hub->impl_;
    if (i.front_ && i.front_->cells == this) {
        i.complete_first_edit_ = std::min(i.complete_first_edit_, e.start);
        i.complete_typed_ = e.start == e.old_end && e.start == i.complete_typed_ ? e.new_end : ~0ull;
    }
}

// (Once for however many edits came since the servers were last asked, or
// heard: they are told what became of their files, not each step.)
void Lsp::Cells::sync() {
    if (!stale) return;
    stale = false;
    const std::string text = ed->buf.text(0, ed->buf.size());
    cells = source.read(text);
    std::map<std::string, std::string, std::less<>> files;
    for (const std::unique_ptr<Document>& x : hub->impl_->docs_) {
        Document& d = *x;
        if (d.cells != this) continue;
        const auto [f, fresh] = files.try_emplace(d.language);
        if (fresh) f->second = cells_code(text, cells, d.language);
        const std::string& now = f->second;
        CodeChange c;
        if (!code_change(d.code, now, d.server->caps.utf16, &c)) continue;
        ++d.version;
        d.hints_stale = d.lenses_stale = true;
        d.col_line = ~0ull;
        d.code = now;
        if (!d.opened || d.server->caps.sync == 0) continue;
        std::string m = d.change_head + std::to_string(d.version);
        if (d.server->caps.sync == 1) {
            m += R"(},"contentChanges":[{"text":)";
            send_document(d, false, std::move(m), "}]}}", true);
        } else {
            m += R"(},"contentChanges":[{"range":{"start":{"line":)" + std::to_string(c.l0) + R"(,"character":)" + std::to_string(c.c0) + R"(},"end":{"line":)" +
                 std::to_string(c.l1) + R"(,"character":)" + std::to_string(c.c1) + R"(}},"text":)";
            json::quote(m, std::string_view(now).substr(c.from, c.to - c.from));
            m += "}]}}";
            send(*d.server->conn, std::move(m));
        }
        ++hub->impl_->sent_;
        if (d.server->caps.pull) hub->pull_document(&d);
    }
}

template <class T, class F>
void Lsp::Cells::merge(std::vector<T>* out, F&& of) const {
    out->clear();
    each([&](Document& d) { out->insert(out->end(), of(d).begin(), of(d).end()); });
}

void Lsp::Cells::merge_lenses() {
    struct One {
        Document* d;
        size_t i;
    };
    std::vector<One> all;
    each([&](Document& d) {
        for (size_t i = 0; i < d.lenses.size(); ++i) all.push_back({&d, i});
    });
    std::ranges::stable_sort(all, {}, [](const One& o) { return o.d->lenses[o.i].off; });
    lenses.clear();
    lens_of.clear();
    for (const One& o : all) lenses.push_back(o.d->lenses[o.i]), lens_of.push_back({o.d, o.i});
}

// (Each server names its own types and modifiers: theirs are put in one
// list, which only grows, and every token given its place there.)
void Lsp::Cells::merge_tokens() {
    tokens.clear();
    auto place = [](std::vector<std::string>* names, const std::string& name) {
        const auto it = std::ranges::find(*names, name);
        if (it != names->end()) return static_cast<size_t>(it - names->begin());
        names->push_back(name);
        return names->size() - 1;
    };
    each([&](Document& d) {
        std::vector<u16> types;
        std::vector<size_t> mods;
        for (const std::string& t : d.server->caps.token_types) types.push_back(static_cast<u16>(place(&token_types, t)));
        for (const std::string& t : d.server->caps.token_mods) mods.push_back(place(&token_mods, t));
        for (SemanticToken t : d.tokens) {
            t.type = t.type < types.size() ? types[t.type] : static_cast<u16>(~0u);
            u32 bits = 0;
            for (size_t i = 0; i < mods.size() && i < 32; ++i)
                if ((t.mods >> i & 1) && mods[i] < 32) bits |= 1u << mods[i];
            t.mods = bits;
            tokens.push_back(t);
        }
    });
    std::ranges::stable_sort(tokens, {}, &SemanticToken::start);
}

bool Lsp::Cells::scratch(const std::string& language, const LspCell& cell, LspTextEdit* e) const {
    e->l0 += cell.line, e->l1 += cell.line;
    return cells_edit({&cell, 1}, language, static_cast<u32>(ed->buf.line_count()), [this](u32 line, u32 bytes) { return lead(line, bytes); }, e) == CellEdit::kMade;
}

// What its server calls the document's language.
static std::string language_there(const Lsp::Document& d) {
    static const std::map<std::string, std::string, std::less<>> none;
    const auto ids = d.server->language_ids.find(d.server->name);  // (another machine's: by the server it turned out to be)
    return language_id(d.language, ids != d.server->language_ids.end() ? ids->second : none);
}

static void open_on_server(Lsp::Document& d, bool pinned, u64* sent) {
    std::string head = R"({"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":)";
    json::quote(head, d.uri);
    head += R"(,"languageId":)";
    json::quote(head, language_there(d));
    head += R"(,"version":)" + std::to_string(d.version) + R"(,"text":)";
    send_document(d, pinned, std::move(head), "}}}", false);
    d.opened = true;
    if (d.ed) d.rev = d.ed->revision();
    ++*sent;
}

Lsp::Document* Lsp::add_document(Server* s, u64 key, Editor* ed, const Buffer* buf, const std::string& as_given, const std::string& full,
                                 const std::string& language, Cells* cells) {
    auto d = std::make_unique<Document>();
    d->hub = this;
    d->server = s;
    d->key = key;
    d->ed = ed;
    d->buf = buf;
    d->as_given = as_given;
    d->path = full;
    std::string host, there;
    d->uri = path_to_uri(split_remote(full, &host, &there) ? there : full);  // (another machine's: the path there)
    d->language = language;
    d->change_head = R"({"jsonrpc":"2.0","method":"textDocument/didChange","params":{"textDocument":{"uri":)";
    json::quote(d->change_head, d->uri);
    d->change_head += R"(,"version":)";
    if (cells) {
        d->cells = cells;
        d->code = cells_code(buf->text(0, buf->size()), cells->cells, language);
        impl_->cell_files_.insert_or_assign(full, Impl::CellFile{key, cells->path, language});
    } else if (ed) {
        d->rev = ed->revision();
        ed->listen(d.get());
    }
    ++s->docs;
    s->idle_since = 0;
    // (Problems it had while it was not open are now the open document's.)
    if (s->closed.erase(full)) ++impl_->problems_gen_;
    Document* raw = d.get();
    impl_->docs_.push_back(std::move(d));
    impl_->unopened_ = true;
    ++impl_->state_gen_;
    return raw;  // (told to its server by flush_opens(), once it is known whether it is the one in front)
}

// Documents not yet told to their servers (just opened, or their server
// just came up) are: the one in front with its buffer's pieces, the others
// copied.
void Lsp::flush_opens() {
    if (!impl_->unopened_) return;
    impl_->unopened_ = false;
    for (const std::unique_ptr<Document>& d : impl_->docs_) {
        if (!d->opened && !d->server->ready) impl_->unopened_ = true;  // (its server is still starting)
        if (d->opened || !d->server->ready) continue;
        open_on_server(*d, d.get() == impl_->front_, &impl_->sent_);
        if (d->server->caps.pull) pull_document(d.get());
    }
}

// Lets go of a document: its server is told (tell), its editor no longer
// reports to it, and whatever was said about it is forgotten.
void Lsp::drop_document(Document* d, bool tell) {
    if (!d) return;
    if (!d->primary) {  // (the same file on the servers beside its own goes with it)
        std::vector<Document*> beside;
        for (const std::unique_ptr<Document>& x : impl_->docs_)
            if (x->primary == d) beside.push_back(x.get());
        for (Document* x : beside) drop_document(x, tell);
    } else if (std::erase_if(d->primary->diags, [&](const Diagnostic& x) { return x.from == d->server->id; })) {
        ++impl_->diags_gen_, ++impl_->problems_gen_;
    }
    materialize(d);
    if (impl_->front_ == d) {
        impl_->front_ = nullptr;
        impl_->complete_id_ = impl_->hover_id_ = impl_->sig_id_ = impl_->def_id_ = impl_->refs_id_ = impl_->prepare_id_ = impl_->rename_id_ = impl_->actions_id_ = impl_->resolve_id_ = 0;
        impl_->actions_more_.clear();
        impl_->place_id_ = impl_->highlight_id_ = impl_->outline_id_ = impl_->switch_id_ = impl_->link_id_ = 0;
        impl_->highlights_.clear();
        impl_->outline_.clear();
        impl_->complete_first_edit_ = ~0ull;
        impl_->items_.clear();
        ++impl_->items_serial_;
        impl_->hover_lines_.clear();
        impl_->hover_markdown_.clear();
        impl_->sig_ = SignatureInfo{};
        impl_->def_ = LspLocation{};
    }
    if (d->ed && !d->cells) d->ed->unlisten(d);
    if (Cells* c = d->primary ? nullptr : cells_of(d->key)) c->gone += d->hints_gen + d->hints_given + d->lenses_gen + d->tokens_gen + 1, c->at = {};
    if (impl_->format_key_ == d->key) close_scratch();
    Server* s = d->server;
    if (s && s->conn && tell && d->opened) {
        std::string m = R"({"jsonrpc":"2.0","method":"textDocument/didClose","params":{"textDocument":{"uri":)";
        json::quote(m, d->uri);
        m += "}}}";
        send(*s->conn, std::move(m));
        Conn::Out forget;
        forget.forget = true;
        forget.about = d->uri;
        queue(*s->conn, std::move(forget));
        ++impl_->sent_;
    }
    if (s && --s->docs == 0) s->idle_since = std::max<u64>(1, now_ns());
    if (impl_->format_key_ == d->key) impl_->format_id_ = 0;
    if (!d->diags.empty()) ++impl_->diags_gen_, ++impl_->problems_gen_;
    std::erase_if(impl_->docs_, [&](const std::unique_ptr<Document>& x) { return x.get() == d; });
    ++impl_->state_gen_;
}

// (A Down's key, as parked_ holds it.)
static std::string down_key(const Lsp::Down& d) { return d.name + '\n' + d.remote + '\n' + d.root; }

bool Lsp::open(u64 key, Editor& ed, const std::string& path, const std::string& language, const std::vector<LspServer>& servers, bool* wait) {
    if (wait) *wait = false;
    if (Document* d = whole_of(key)) {
        if (d->as_given == path && d->ed == &ed) return true;
        drop_document(d, true);
    }
    const std::string was_parked = impl_->parked_.contains(key) ? impl_->parked_[key] : std::string();
    impl_->parked_.erase(key);
    if (!was_parked.empty()) ++impl_->state_gen_;
    // A server that went, for this file: held back (none), or in its pause
    // (the file waits for it). False if it may be started.
    auto parked = [&](Down* d) {
        if (!d || (d->crashed && !d->held && d->due)) return false;
        impl_->parked_[key] = down_key(*d);
        if (was_parked != impl_->parked_[key]) ++impl_->state_gen_;  // (the status bar says it)
        if (wait && d->crashed && !d->held) *wait = true;
        return true;
    };
#if defined(_WIN32)
    (void)path;
    (void)language;
    (void)servers;
    return false;
#else
    if (language.empty() || path.empty()) return false;
    std::string host, dir;
    if (split_remote(path, &host, &dir)) {  // another machine's: which server is installed there is found out there
        std::vector<LspServer> candidates;
        for (const LspServer& s : servers)
            if (s.enabled && !s.command.empty() && std::ranges::find(s.languages, language) != s.languages.end()) candidates.push_back(s);
        if (candidates.empty()) return false;
        const std::string remote = remote_prefix(host);
        for (Down& d : impl_->down_)
            if (d.crashed && d.remote == remote && path.starts_with(d.root + "/") && std::ranges::any_of(candidates, [&](const LspServer& c) { return c.name == d.name; }) &&
                parked(&d))
                return false;
        for (const std::unique_ptr<Server>& s : impl_->servers_) {
            if (s->remote != remote) continue;
            const bool same = s->ready ? std::ranges::any_of(candidates, [&](const LspServer& c) { return c.name == s->name; })
                                       : s->candidates.size() == candidates.size() &&
                                             std::ranges::equal(s->candidates, candidates, [](const std::string& a, const LspServer& b) { return a == b.name; });
            if (!same) continue;
            if (!s->ready) {  // still finding its project there: this file may or may not be in it
                if (wait) *wait = true;
                return false;
            }
            if (path.starts_with(s->root + "/")) {
                add_document(s.get(), key, &ed, &ed.buf, path, path, language);
                return true;
            }
        }
        std::vector<std::string> env;  // (the project's environment there)
        if (impl_->env_source_ && !impl_->env_source_(path.substr(0, path.rfind('/')), &env)) {
            if (wait) *wait = true;
            return false;
        }
        Server* s = start_server(candidates[0], candidates[0].command[0], path.substr(0, path.rfind('/')), remote, candidates, env);
        if (!s) return false;
        s->language = language;
        s->env_dir = path.substr(0, path.rfind('/'));
        s->project_env = env;
        add_document(s, key, &ed, &ed.buf, path, path, language);
        return true;
    }
    char real[PATH_MAX];
    if (!realpath(path.c_str(), real)) return false;  // not on disk yet: nothing a server could use
    const std::string full = real, folder = full.substr(0, full.rfind('/'));
    Down* gone = nullptr;
    if (open_here(key, ed, path, full, path.substr(0, path.rfind('/')), folder, language, servers, wait, &gone, nullptr)) return true;
    parked(gone);
    return false;
#endif
}

// (A server that went, held back or in its pause: not started again now.)
static bool still_down(const Lsp::Down* d) { return d && !(d->crashed && !d->held && d->due); }

// A document of this machine's on its server, and on those beside it. `dir`:
// whose project's environment they have; `folder`: where their project is
// looked for from. Null: none for it (*gone: the one that would be, but went).
Lsp::Document* Lsp::open_here(u64 key, Editor& ed, const std::string& as_given, const std::string& full, const std::string& dir, const std::string& folder,
                              const std::string& language, const std::vector<LspServer>& servers, bool* wait, Down** gone, Cells* cells) {
#if defined(_WIN32)
    (void)key, (void)ed, (void)as_given, (void)full, (void)dir, (void)folder, (void)language, (void)servers, (void)wait, (void)gone, (void)cells;
    return nullptr;
#else
    // The project's environment first (its PATH may have the server: direnv,
    // mise, a .blit/env's `module load`): the file waits while it is asked.
    std::vector<std::string> env;
    if (impl_->env_source_ && !impl_->env_source_(dir, &env)) {
        if (wait) *wait = true;
        return nullptr;
    }
    std::string project_path;
    for (const std::string& e : env)
        if (e.starts_with("PATH=")) project_path = e.substr(5);
    // (Those that would not start for this project left out: another may.)
    std::vector<LspServer> usable;
    Down* refused = nullptr;
    for (const LspServer& s : servers) {
        Down* d = nullptr;
        for (Down& x : impl_->down_)
            if (!x.crashed && x.remote.empty() && x.name == s.name && std::ranges::find(s.languages, language) != s.languages.end() && x.root == root_for(s, folder)) d = &x;
        if (!d) usable.push_back(s);
        else if (!refused) refused = d;
    }
    configured_first(&usable, language, folder);
    std::string program;
    const LspServer* server = pick(usable, language, &program, project_path);
    if (!server) {
        *gone = refused;
        return nullptr;
    }
    const std::string root = root_for(*server, folder);
    if (Down* d = down_at(server->name, {}, root); still_down(d)) {
        *gone = d;
        return nullptr;
    }
    auto server_here = [&](const LspServer& want, const std::string& prog, const std::string& top) {
        for (const std::unique_ptr<Server>& have : impl_->servers_)
            if (have->remote.empty() && have->name == want.name && have->program == prog && have->root == top) {
                if (have->start_commands != want.start_commands) {  // (the file list known since it started, or another: told it now)
                    have->start_commands = want.start_commands;
                    if (have->ready) send_start(have.get());
                }
                return have.get();
            }
        Server* const made = start_server(want, prog, top, {}, {}, env);
        if (made) made->env_dir = dir, made->project_env = env;
        return made;
    };
    Server* s = server_here(*server, program, root);
    if (!s) return nullptr;
    Document* d = add_document(s, key, &ed, &ed.buf, as_given, full, language, cells);
    // And on each server with roles for the language beside it.
    for (const auto& [other, prog] : beside(usable, language, server->name, project_path)) {
        const std::string top = root_for(*other, folder);
        if (still_down(down_at(other->name, {}, top))) continue;  // (held back, or in its pause: tick() opens the file again)
        Server* o = server_here(*other, prog, top);
        if (o) add_document(o, key, &ed, &ed.buf, as_given, full, language, cells)->primary = d;
    }
    return d;
#endif
}

std::vector<std::string> Lsp::open_cells(u64 key, Editor& ed, const std::string& path, const LspCellSource& source, const std::vector<LspServer>& servers, bool* wait) {
    std::vector<std::string> without;
    if (wait) *wait = false;
#if defined(_WIN32)
    (void)key, (void)ed, (void)path, (void)source, (void)servers;
#else
    Cells* c = cells_of(key);
    if (c && (c->as_given != path || c->ed != &ed)) close_cells(key), c = nullptr;
    if (!c) {
        char real[PATH_MAX];
        if (!realpath(path.c_str(), real)) return without;  // (not on disk yet, as in open())
        impl_->cells_.push_back(std::make_unique<Cells>());
        c = impl_->cells_.back().get();
        c->hub = this;
        c->key = key;
        c->ed = &ed;
        c->rev = ed.revision();
        c->as_given = path;
        c->path = real;
        c->dir = c->path.substr(0, c->path.rfind('/'));
        ed.listen(c);
        ++impl_->diags_gen_;
    }
    c->source = source;
    if (char real[PATH_MAX]; !source.folder.empty() && realpath(source.folder.c_str(), real)) c->source.folder = real;
    if (ed.revision() != c->rev) {  // (read again from disk: what was said of the old text is of another)
        c->rev = ed.revision();
        c->stale = true;
        const u64 size = ed.buf.size();
        c->each([&](Document& d) {
            if (!d.cells) return;
            for (Diagnostic& x : d.diags) x.start = std::min(x.start, size), x.end = std::min(x.end, size);
            d.hints.clear(), ++d.hints_gen, ++d.hints_given;
            d.lenses.clear(), ++d.lenses_gen, ++d.lenses_given;
            d.tokens.clear(), ++d.tokens_gen;
        });
        ++impl_->diags_gen_;
        ++impl_->problems_gen_;
    }
    c->sync();
    const std::vector<std::string> all = c->languages(false);
    std::vector<Document*> over;
    c->each([&](Document& d) {
        if (d.cells && std::ranges::find(all, d.language) == all.end()) over.push_back(&d);
    });
    for (Document* d : over) drop_document(d, true);
    std::erase_if(c->parked, [&](const auto& p) { return std::ranges::find(all, p.first) == all.end(); });
    for (const std::string& language : c->languages(true)) {
        if (c->none.contains(language) || part_of(key, language)) continue;
        // (Where its servers start: a project the note is in, else the notes' folder, one server for them all.)
        std::string folder = c->dir;
        const std::string& top = c->source.folder;
        if (!top.empty() && (folder == top || folder.starts_with(top + "/")))
            for (const LspServer& s : servers) {
                if (!s.enabled || s.command.empty() || std::ranges::find(s.languages, language) == s.languages.end()) continue;
                bool found = false;
                find_root(c->dir, s.roots, &found);
                folder = found ? c->dir : top;
                if (!server_program(s).empty()) break;
            }
        bool later = false;
        Down* gone = nullptr;
        c->parked.erase(language);
        if (open_here(key, ed, path, c->file({}, language), c->dir, folder, language, servers, &later, &gone, c)) continue;
        if (still_down(gone)) {
            c->parked[language] = down_key(*gone);
            ++impl_->state_gen_;
            if (gone->crashed && !gone->held) later = true;
        }
        if (later) {
            if (wait) *wait = true;
        } else if (!gone) {
            c->none.insert(language);
            without.push_back(language);
        }
    }
    if (impl_->front_key_ == key) follow(key);
#endif
    return without;
}

bool Lsp::has_cells(u64 key) const { return cells_of(key) != nullptr; }

bool Lsp::cells_wait(u64 key) const {
    Cells* c = cells_of(key);
    if (!c) return false;
    c->sync();
    const std::vector<std::string> all = c->languages(false), open = c->languages(true);
    bool more = false;
    c->each([&](Document& d) { more = more || (d.cells && std::ranges::find(all, d.language) == all.end()); });
    return more || std::ranges::any_of(open, [&](const std::string& l) { return !c->none.contains(l) && !c->parked.contains(l) && !part_of(key, l); });
}

void Lsp::close_cells(u64 key) {
    Cells* c = cells_of(key);
    if (!c) return;
    std::vector<Document*> all;
    c->each([&](Document& d) {
        if (d.cells) all.push_back(&d);
    });
    for (Document* d : all) drop_document(d, true);
    c->ed->unlisten(c);
    std::erase_if(impl_->cells_, [&](const std::unique_ptr<Cells>& x) { return x.get() == c; });
    ++impl_->diags_gen_;
}

void Lsp::forgive_cells() {
    for (const std::unique_ptr<Cells>& c : impl_->cells_) c->none.clear();
}

std::string Lsp::cell_language(u64 key, u64 at) const {
    Cells* c = cells_of(key);
    if (!c) return {};
    c->sync();
    const LspCell* cell = cell_at(c->cells, static_cast<u32>(c->ed->buf.line_of(std::min(at, c->ed->buf.size()))));
    return cell ? cell->language : std::string();
}

#if !defined(_WIN32)
// The project folder a server is started in for a file in `dir`: the
// nearest with one of its markers. MATLAB's (a MATLAB each, a licence's
// seat) looks above a package's (+pkg), a class's (@cls) or a private
// folder, and where nothing marks a project, is the folder worked in when
// the file is in it, else one of its servers' already started above it.
std::string Lsp::root_for(const LspServer& server, const std::string& dir) const {
    if (!for_matlab(server)) {
        // The nearest folder with a marker, but a git submodule (its .git a
        // file) inside a project that has a marker of its own above it
        // (compile_commands.json, .clangd) is the project's: vendored code,
        // the STM32 HAL or an ESP-IDF component, is not a project of its own.
        std::string root = find_root(dir, server.roots);
        if (struct stat st{}; stat((root + "/.git").c_str(), &st) == 0 && S_ISREG(st.st_mode) && root.rfind('/') != std::string::npos && root.rfind('/') > 0) {
            std::vector<std::string> own;
            for (const std::string& m : server.roots)
                if (m != ".git") own.push_back(m);
            bool found = false;
            const std::string above = own.empty() ? root : find_root(root.substr(0, root.rfind('/')), own, &found);
            if (found) root = above;
        }
        root = workspace_root(root, server.workspace);
        // And a server of its kind already running for a folder holding it
        // (a docs/requirements.txt inside a project pyright has): that one,
        // not a second one with its own index.
        const std::string* holder = nullptr;
        for (const std::unique_ptr<Server>& have : impl_->servers_)
            if (have->remote.empty() && have->name == server.name && root.starts_with(have->root + "/") && (!holder || have->root.size() > holder->size())) holder = &have->root;
        return holder ? *holder : root;
    }
    std::string at = dir;
    for (size_t slash; (slash = at.rfind('/')) != std::string::npos && slash > 0;) {
        const std::string_view name = std::string_view(at).substr(slash + 1);
        if (!name.starts_with('+') && !name.starts_with('@') && name != "private") break;
        at.resize(slash);
    }
    bool found = false;
    const std::string root = find_root(at, server.roots, &found);
    if (found) return root;
    auto within = [](const std::string& path, const std::string& top) { return !top.empty() && (path == top || path.starts_with(top + "/")); };
    if (impl_->folder_source_) {
        std::string folder = impl_->folder_source_(at);
        char real[PATH_MAX];
        if (!folder.empty() && realpath(folder.c_str(), real)) folder = real;
        if (within(at, folder)) return folder;
    }
    for (const std::unique_ptr<Server>& have : impl_->servers_)
        if (have->remote.empty() && have->name == server.name && within(at, have->root)) return have->root;
    return at;
}
#endif

Lsp::Server* Lsp::start_server(const LspServer& server, const std::string& program, const std::string& root, const std::string& remote,
                               std::vector<LspServer> candidates, const std::vector<std::string>& env) {
#if defined(_WIN32)
    (void)server, (void)program, (void)root, (void)remote, (void)candidates, (void)env;
    return nullptr;
#else
    auto conn = std::make_shared<Conn>();
    int wake[2];
    if (!pipe_cloexec(wake)) return nullptr;
    for (const int fd : wake) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    conn->wake_r = wake[0];
    conn->wake_w = wake[1];
    conn->server = server;
    conn->program = program;
    conn->root = root;
    conn->remote = remote;
    std::string project_path;  // (the project's PATH, where its environment sets one)
    for (const std::string& e : env)
        if (e.starts_with("PATH=")) project_path = e.substr(5);
        else conn->env.push_back(e);
    if (!remote.empty() && !project_path.empty()) conn->env.push_back("PATH=" + project_path);  // (there, as it is)
    if (remote.empty())
        for (const std::string& e : server.env) conn->env.push_back(e);
    conn->path_env = search_path(project_path);
    conn->inbox = impl_->inbox_;
    // Writing to a server that has died must be an error, not the end of
    // this program.
    signal(SIGPIPE, SIG_IGN);

    auto s = std::make_unique<Server>();
    s->id = impl_->next_server_++;
    conn->server_id = s->id;
    s->name = server.name;
    s->shown = server.name;
    s->program = program;
    s->root = root;
    s->remote = remote;
    s->language_ids[server.name] = server.language_ids;
    s->roles = server.roles;
    s->start_commands = server.start_commands;
    if (!remote.empty()) {
        s->shown += at_host(remote);  // (one that fails there may yet do here, and the other way round)
        for (const LspServer& c : candidates) s->candidates.push_back(c.name), s->language_ids[c.name] = c.language_ids;
        for (const LspServer& c : candidates) {
            s->python = s->python || for_python(c), s->settings_of[c.name] = c.settings;
            if (c.settings_once) s->settings_once.push_back(c.name);
        }
        conn->candidates = std::move(candidates);
    }
    // A server for Python files: the project's Python in its settings from the
    // start, where it is known (another machine's, once its folder there is).
    s->python = s->python || for_python(server);
    s->settings_of[server.name] = server.settings;
    s->began_in = root;
    if (server.settings_once) s->settings_once.push_back(server.name);
    if (const auto had = impl_->python_there_.find(remote + "\n" + root); s->python && !remote.empty() && had != impl_->python_there_.end()) {
        conn->server.settings = with_python(server.settings, had->second);
        for (LspServer& c : conn->candidates)
            if (for_python(c)) c.settings = with_python(c.settings, had->second);
        s->python_path = s->python_sent = had->second;
    }
    if (s->python && remote.empty() && impl_->python_source_)
        if (const std::string p = impl_->python_source_(root); !p.empty()) {
            conn->server.settings = with_python(server.settings, p);
            s->python_path = s->python_sent = p;
        }
    // A server for Lua files at blit's own folder (init.lua's, a plugin's): blit's API its library.
    if (remote.empty() && for_lua(conn->server) && impl_->lua_library_)
        if (const std::string dir = impl_->lua_library_(root); !dir.empty()) conn->server.settings = with_lua_library(conn->server.settings, dir);
    // A server for MATLAB files: the MATLAB found here, where it has none named.
    if (remote.empty() && for_matlab(conn->server))
        if (const std::string r = matlab_root(); !r.empty()) {
            json::Doc d;
            if (conn->server.settings.empty() || !d.parse(conn->server.settings) || d.root()["MATLAB"]["installPath"].str().empty())
                conn->server.settings = with_matlab(conn->server.settings, r);
        }
    s->conn = conn;
    Server* raw = s.get();
    impl_->servers_.push_back(std::move(s));
    std::thread(Conn::run, std::move(conn)).detach();
    return raw;
#endif
}

void Lsp::close_doc(u64 key) {
    impl_->parked_.erase(key);
    drop_document(whole_of(key), true);
    close_cells(key);
    if (impl_->front_key_ == key) impl_->front_key_ = 0;
}

bool Lsp::is_open(u64 key) const { return doc_of(key) != nullptr; }

const std::string* Lsp::opened_as(u64 key) const {
    const Document* d = whole_of(key);
    return d ? &d->as_given : nullptr;
}

u64 Lsp::key_of(const std::string& path) const {
    for (const std::unique_ptr<Document>& d : impl_->docs_)
        if (d->shown() == path && d->key != ~0ull && !d->primary) return d->key;
    return 0;
}

const std::string* Lsp::server_of(u64 key, bool* ready) const {
    const Document* d = doc_of(key);
    if (ready) *ready = d && d->server->ready;
    return d ? &d->server->shown : nullptr;
}

std::vector<std::string> Lsp::beside_of(u64 key) const {
    std::vector<std::string> out;
    const Document* d = doc_of(key);
    for (const std::unique_ptr<Document>& x : impl_->docs_)
        if (d && x->primary == d) out.push_back(x->server->shown);
    return out;
}

const std::string* Lsp::progress_of(u64 key) const {
    const Document* d = doc_of(key);
    return d && !d->server->progress.empty() ? &d->server->progress.back().said : nullptr;
}

void Lsp::refresh(u64 key) {
    Document* d = whole_of(key);
    if (!d || !d->ed || d->ed->revision() == d->rev) return;
    for (const std::unique_ptr<Document>& x : impl_->docs_)  // (the file on the servers beside its own: sent it whole too)
        if (x->primary == d && x->ed->revision() != x->rev) {
            x->rev = x->ed->revision();
            x->col_line = ~0ull;
            if (!x->opened || x->server->caps.sync == 0) continue;
            ++x->version;
            send_document(*x, false, x->change_head + std::to_string(x->version) + R"(},"contentChanges":[{"text":)", "}]}}", true);
            ++impl_->sent_;
            if (x->server->caps.pull) pull_document(x.get());
        }
    d->rev = d->ed->revision();
    d->col_line = ~0ull;
    // What was said about the old text no longer lines up with this one.
    const u64 size = d->buf->size();
    for (Diagnostic& x : d->diags) x.start = std::min(x.start, size), x.end = std::min(x.end, size);
    d->hints.clear();
    ++d->hints_gen;
    ++d->hints_given;
    d->tokens.clear();
    ++d->tokens_gen;
    ++impl_->diags_gen_;
    ++impl_->problems_gen_;
    if (!d->opened || d->server->caps.sync == 0) return;
    ++d->version;
    std::string m = d->change_head + std::to_string(d->version) + R"(},"contentChanges":[{"text":)";
    send_document(*d, d == impl_->front_, std::move(m), "}]}}", true);
    ++impl_->sent_;
    d->hints_stale = true;
    d->tokens_version = -1;
    if (d->server->caps.pull) pull_document(d);
}

void Lsp::follow(u64 key, u64 at) {
    Document* d = nullptr;
    if (Cells* c = key ? cells_of(key) : nullptr) {
        c->held = at != ~0ull;
        d = part_at(key, c->held ? at : c->ed->cursor());
    }
    else if (key) {
        d = whole_of(key);
    }
    if (std::exchange(impl_->front_key_, key) != key) ++impl_->diags_gen_;
    if (d == impl_->front_) {
        if (d) impl_->last_ = d->server;
        return;
    }
    Document* was = impl_->front_;
    materialize(was);
    // What was asked about the one in front is for nobody now.
    impl_->complete_id_ = impl_->hover_id_ = impl_->sig_id_ = impl_->def_id_ = impl_->refs_id_ = impl_->prepare_id_ = impl_->rename_id_ = impl_->actions_id_ = impl_->resolve_id_ = 0;
    impl_->actions_more_.clear();
    impl_->place_id_ = impl_->highlight_id_ = impl_->outline_id_ = impl_->switch_id_ = impl_->link_id_ = 0;
    impl_->highlights_.clear();
    impl_->outline_.clear();
    impl_->complete_first_edit_ = ~0ull;
    impl_->items_.clear();
    ++impl_->items_serial_;
    impl_->hover_lines_.clear();
    impl_->hover_markdown_.clear();
    impl_->sig_ = SignatureInfo{};
    impl_->def_ = LspLocation{};
    impl_->front_ = d;
    impl_->last_ = d ? d->server : nullptr;
    ++impl_->diags_gen_;
    flush_opens();
}

void Lsp::unfollow() {
    impl_->front_key_ = 0;
    if (!impl_->front_) return;
    Server* keep = impl_->front_->server;
    follow(0);
    impl_->last_ = keep;
}

u64 Lsp::front() const { return impl_->front_ ? impl_->front_->key : cells_of(impl_->front_key_) ? impl_->front_key_ : 0; }

#if !defined(_WIN32)
namespace {
// MATLAB's server starts a MATLAB of its own (and MATLAB its helpers),
// which do not always leave with it: one ignored SIGTERM and stayed, 1.5
// GB and a licence's seat, after blit had quit. So, as one stops, its
// descendants are noted, and a moment later (blit may have quit by then)
// those that are still there and are MATLAB's are made to go.
void reap_matlab(pid_t server) {
    ProcessSpec list;
    list.argv = {"ps", "-A", "-o", "pid=", "-o", "ppid="};
    std::string table;
    if (process_run(list, &table, 5000) != 0) return;
    std::unordered_map<long, std::vector<long>> kids;
    for (size_t at = 0; at < table.size();) {
        char* end = nullptr;
        const long pid = std::strtol(table.c_str() + at, &end, 10);
        const long ppid = std::strtol(end, &end, 10);
        if (end == table.c_str() + at) break;
        kids[ppid].push_back(pid);
        at = static_cast<size_t>(end - table.c_str());
    }
    std::vector<std::string> args{"/bin/sh", "-c",
                                  "( sleep 5; for p in \"$@\"; do ps -p \"$p\" -o command= 2>/dev/null | grep -qiE 'matlab|mathworks' && kill -9 \"$p\"; done ) "
                                  ">/dev/null 2>&1 </dev/null &",
                                  "sh"};
    std::vector<long> todo{static_cast<long>(server)};
    while (!todo.empty()) {
        const long at = todo.back();
        todo.pop_back();
        for (const long k : kids[at]) {
            args.push_back(std::to_string(k));
            todo.push_back(k);
        }
    }
    if (args.size() == 4) return;  // (none)
    ProcessSpec later;
    later.argv = std::move(args);
    later.out = Stdio::kNull;
    later.group = true;  // (not blit's group: what ends it does not end this)
    (void)process_run(later, nullptr, 5000);  // (the shell leaves at once, its child in the background; if it could not start, nothing is reaped)
}
}  // namespace
#endif

void Lsp::stop_server(Server* s, bool kill_now) {
    if (!s) return;
#if !defined(_WIN32)
    if (s->conn && s->remote.empty() && for_matlab(s->conn->server))
        if (const int pid = s->conn->pid.load(); pid > 0) reap_matlab(pid);
#endif
    std::vector<Document*> on;
    for (const std::unique_ptr<Document>& d : impl_->docs_)
        if (d->server == s) on.push_back(d.get());
    for (Document* d : on) drop_document(d, !kill_now);
    if (impl_->last_ == s) impl_->last_ = nullptr;
    if (impl_->asked_ == s) impl_->asked_ = nullptr;
    // (Who ran a command, or a script that asked, waits for its answer: it failed.)
    const std::string gone = s->shown + " stopped before it answered";
    if (const auto h = impl_->holder_.find(&impl_->command_id_); impl_->command_id_ && h != impl_->holder_.end() && h->second == s) {
        impl_->command_id_ = 0;
        impl_->command_result_ = gone;
        impl_->command_failed_ = true;
        impl_->unanswered_ |= kCommand;
    }
    std::erase_if(impl_->raw_asked_, [&](const auto& r) {
        if (r.second.server != s) return false;
        impl_->raw_answers_.push_back({r.second.tag, true, gone});
        impl_->unanswered_ |= kRaw;
        return true;
    });
    std::erase_if(impl_->holder_, [&](const auto& h) { return h.second == s; });
    std::erase_if(impl_->asking_, [&](const Impl::Asking& a) { return a.server == s; });
    std::erase_if(impl_->found_more_, [&](const auto& f) { return f.second == s; });
    impl_->found_id_ = impl_->found_more_.empty() ? 0 : impl_->found_more_.front().first;
    if (impl_->resolve_server_ == s) impl_->resolve_server_ = nullptr, impl_->resolve_id_ = 0;
    if (impl_->format_server_ == s) impl_->format_server_ = nullptr, impl_->format_id_ = 0, impl_->scratch_.clear();
    if (std::erase_if(impl_->actions_more_, [&](const auto& a) { return a.second == s; })) impl_->actions_flush_ = true;
    std::erase_if(impl_->applies_, [&](const Impl::Apply& a) { return a.server == s; });
    if (impl_->applying_.server == s) impl_->applying_.server = nullptr;
    std::erase_if(impl_->held_, [&](const auto& h) { return h.second.server == s; });
    std::erase_if(impl_->counting_, [&](const auto& c) { return c.second.server == s; });  // (their answers will not come)
#if !defined(_WIN32)
    if (s->conn) {
        const int pid = s->conn->pid.load();
        {
            std::lock_guard lock(s->conn->mu);
            s->conn->stop = true;
        }
        s->conn->wake();
        if (kill_now && pid > 0) kill(pid, SIGTERM);
    }
#endif
    if (!s->closed.empty()) ++impl_->problems_gen_;
    std::erase_if(impl_->servers_, [&](const std::unique_ptr<Server>& x) { return x.get() == s; });
}

namespace {
std::mutex log_dir_mu;
std::string log_dir_now;
}  // namespace

void Lsp::set_log_dir(const std::string& dir) {
    std::lock_guard l(log_dir_mu);
    log_dir_now = dir;
}

std::string Lsp::log_path(const std::string& server_name) {
    std::string name = server_name;
    for (char& ch : name)
        if (ch == '/' || ch == ' ' || ch == ':') ch = '_';
    std::lock_guard l(log_dir_mu);
    return log_dir_now.empty() ? std::string("/dev/null") : log_dir_now + "/" + name + ".log";
}

void Lsp::shutdown() {
    while (!impl_->servers_.empty()) stop_server(impl_->servers_.back().get(), false);
    impl_->down_.clear();
    impl_->parked_.clear();
    impl_->docs_.clear();
    for (const std::unique_ptr<Cells>& c : impl_->cells_) c->ed->unlisten(c.get());
    impl_->cells_.clear();
    impl_->front_ = nullptr;
    impl_->front_key_ = 0;
    impl_->last_ = nullptr;
    ++impl_->diags_gen_;
    ++impl_->problems_gen_;
}

bool Lsp::tick() {
    const u64 now = now_ns();
    for (size_t i = 0; i < impl_->servers_.size();) {
        Server* s = impl_->servers_[i].get();
        if (s->docs == 0 && s->idle_since && now - s->idle_since >= impl_->idle_stop_ms_ * 1'000'000 && s != impl_->last_) {
            stop_server(s, false);
            continue;
        }
        ++i;
    }
    bool again = false;
    for (Down& d : impl_->down_) {
        if (!d.crashed || d.held || d.due || now < d.retry_ns) continue;
        d.due = again = true;
        // (One beside files' own: those files are opened again, on both.)
        if (d.beside)
            for (const u64 key : d.keys)
                while (Document* x = doc_of(key)) drop_document(x, true);
    }
    if (again) ++impl_->state_gen_;
    return again;
}

u64 Lsp::next_tick_ns() const {
    u64 due = 0;
    for (const std::unique_ptr<Server>& s : impl_->servers_)
        if (s->docs == 0 && s->idle_since && s.get() != impl_->last_) {
            const u64 at = s->idle_since + impl_->idle_stop_ms_ * 1'000'000;
            due = due ? std::min(due, at) : at;
        }
    for (const Down& d : impl_->down_)
        if (d.crashed && !d.held && !d.due) due = due ? std::min(due, d.retry_ns) : d.retry_ns;
    return due;
}

std::string Lsp::servers_dump() const {
    std::vector<std::string> rows;
    for (const std::unique_ptr<Server>& s : impl_->servers_) {
        const size_t slash = s->root.rfind('/');
        rows.push_back(s->shown + " " + (slash == std::string::npos ? s->root : s->root.substr(slash + 1)) + " " + std::to_string(s->docs) +
                       (s->ready ? "" : " starting"));
    }
    std::sort(rows.begin(), rows.end());
    std::string out;
    for (const std::string& r : rows) out += (out.empty() ? "" : "; ") + r;
    return out.empty() ? "no servers" : out;
}

size_t Lsp::server_count() const { return impl_->servers_.size(); }

std::vector<Lsp::ServerRow> Lsp::server_rows() const {
    std::vector<ServerRow> out;
    for (const std::unique_ptr<Server>& s : impl_->servers_) {
        ServerRow r;
        r.name = s->name;
        r.shown = s->shown;
        r.root = s->root;
        r.program = s->program;
        r.docs = s->docs;
        r.state = !s->ready ? "starting" : !s->progress.empty() ? s->progress.back().said.empty() ? s->progress.back().title : s->progress.back().said
                : s->index == 2 ? "indexing" : "ready";
        for (const std::unique_ptr<Document>& d : impl_->docs_)
            if (d->server == s.get())
                for (const Diagnostic& g : d->diags) r.errors += g.severity == 1;
        for (const auto& [path, items] : s->closed)
            for (const ProblemFile::Item& it : items) r.errors += it.severity == 1;
        out.push_back(std::move(r));
    }
    return out;
}

namespace {

// An error that says the file could not be read whole: clangd's and
// GCC-like compilers' "fatal error", a header not found, too many errors.
bool fatal(std::string_view message, std::string_view code) {
    return message.find("fatal") != std::string_view::npos || message.find("file not found") != std::string_view::npos ||
           message.find("Too many errors") != std::string_view::npos || message.find("too many errors") != std::string_view::npos || code == "pp_file_not_found" ||
           code == "fatal_too_many_errors";
}

}  // namespace

std::vector<std::pair<std::string, std::string>> Lsp::fatal_files(const std::string& shown) const {
    std::vector<std::pair<std::string, std::string>> out;
    for (const std::unique_ptr<Server>& s : impl_->servers_) {
        if (!shown.empty() && s->shown != shown) continue;
        for (const std::unique_ptr<Document>& d : impl_->docs_) {
            if (d->server != s.get()) continue;
            for (const Diagnostic& g : d->diags)
                if (g.severity == 1 && fatal(g.message, g.code)) {
                    out.emplace_back(d->shown(), g.message);
                    break;
                }
        }
        for (const auto& [path, items] : s->closed)
            for (const ProblemFile::Item& it : items)
                if (it.severity == 1 && fatal(it.message, {})) {
                    out.emplace_back(path, it.message);
                    break;
                }
    }
    return out;
}

// ---------------------------------------------------------------- attach (tests and benchmarks)

namespace {
constexpr u64 kAttached = ~0ull;  // the key of attach()'s document
}

bool Lsp::attach(const Buffer& buf, const std::string& path, const std::string& language, const std::vector<LspServer>& servers) {
    if (Document* d = doc_of(kAttached)) drop_document(d, true);
#if defined(_WIN32)
    (void)buf, (void)path, (void)language, (void)servers;
    return false;
#else
    // (A server let go of by release() is used again if it is the one wanted.)
    std::string program;
    const LspServer* server = pick(servers, language, &program);
    char real[PATH_MAX];
    if (!server || path.empty() || !realpath(path.c_str(), real)) {
        detach();
        while (!impl_->servers_.empty()) stop_server(impl_->servers_.back().get(), false);
        return false;
    }
    const std::string full = real;
    const std::string root = root_for(*server, full.substr(0, full.rfind('/')));
    Server* s = nullptr;
    for (const std::unique_ptr<Server>& have : impl_->servers_)
        if (have->name == server->name && have->program == program && have->root == root) s = have.get();
    if (!s) s = start_server(*server, program, root, {}, {});
    if (!s) return false;
    Document* d = add_document(s, kAttached, nullptr, &buf, path, full, language);
    follow(kAttached);
    (void)d;
    return true;
#endif
}

void Lsp::release() {
    Document* d = doc_of(kAttached);
    if (!d) return;
    Server* s = d->server;
    if (!s->ready) return detach();  // still starting: not worth keeping
    drop_document(d, true);
    impl_->last_ = s;
}

void Lsp::detach() {
    Document* d = impl_->front_ ? impl_->front_ : doc_of(kAttached);
    Server* s = d ? d->server : impl_->last_;
    if (d) drop_document(d, true);
    if (s && s->docs == 0) stop_server(s, false);
    impl_->last_ = nullptr;
}

void Lsp::before_edit(u64 off, u64 remove_len) {
    if (impl_->front_ && !impl_->front_->ed) impl_->front_->before_edit(off, remove_len);
}

void Lsp::on_edit(const TextEdit& e) {
    if (impl_->front_ && !impl_->front_->ed) impl_->front_->on_edit(e);
}

// ---------------------------------------------------------------- the document in front

Lsp::Lsp() : impl_(std::make_unique<Impl>()) {}

// (What lsp.hpp hands out of impl_.)
void Lsp::set_python_source(std::function<std::string(const std::string& root)> source) { impl_->python_source_ = std::move(source); }
void Lsp::set_lua_library(std::function<std::string(const std::string& root)> source) { impl_->lua_library_ = std::move(source); }
void Lsp::set_env_source(std::function<bool(const std::string& dir, std::vector<std::string>* vars)> source) { impl_->env_source_ = std::move(source); }
void Lsp::set_folder_source(std::function<std::string(const std::string& dir)> source) { impl_->folder_source_ = std::move(source); }
u64 Lsp::state_generation() const { return impl_->state_gen_; }
const std::vector<Lsp::Down>& Lsp::downs() const { return impl_->down_; }
void Lsp::env_came(const std::string& dir, const std::vector<std::string>& vars) {
    for (const std::unique_ptr<Server>& s : impl_->servers_)
        if (s->env_dir == dir && s->project_env != vars) impl_->outdated_.emplace_back(s->shown, s->root);
}
std::vector<std::pair<std::string, std::string>> Lsp::take_outdated() { return std::exchange(impl_->outdated_, {}); }
std::vector<Lsp::Down> Lsp::take_crashes() { return std::exchange(impl_->crashed_, {}); }
void Lsp::set_idle_stop_ms(u64 ms) { impl_->idle_stop_ms_ = ms; }
const std::vector<LspHierItem>& Lsp::hierarchy_list() const { return impl_->hier_; }
const Lsp::Inspected& Lsp::inspected() const { return impl_->insp_; }
std::vector<Lsp::RefCount> Lsp::take_counts() { return std::exchange(impl_->counts_, {}); }
size_t Lsp::counts_asked() const { return impl_->counting_.size(); }
bool Lsp::finding() const { return impl_->refs_id_ != 0 || impl_->found_id_ != 0; }
std::vector<Lsp::RawAnswer> Lsp::take_raw() { return std::exchange(impl_->raw_answers_, {}); }
const std::string& Lsp::command_result() const { return impl_->command_result_; }
bool Lsp::command_failed() const { return impl_->command_failed_; }
const LspLocation& Lsp::show_document(bool* at, bool* utf16, bool* external) const {
    *at = impl_->show_at_, *utf16 = impl_->show_utf16_, *external = impl_->show_external_;
    return impl_->show_;
}
u64 Lsp::diagnostics_generation() const { return impl_->diags_gen_; }
u64 Lsp::problems_generation() const { return impl_->problems_gen_; }
std::vector<CompletionItem>& Lsp::completions() { return impl_->items_; }
u64 Lsp::completions_serial() const { return impl_->items_serial_; }
bool Lsp::completions_incomplete() const { return impl_->items_incomplete_; }
u64 Lsp::completion_offset() const { return impl_->complete_at_; }
const std::vector<InfoLine>& Lsp::hover_lines() const { return impl_->hover_lines_; }
const std::string& Lsp::hover_markdown() const { return impl_->hover_markdown_; }
u64 Lsp::hover_offset() const { return impl_->hover_at_; }
const SignatureInfo& Lsp::signature_info() const { return impl_->sig_; }
const LspLocation& Lsp::definition_target() const { return impl_->def_; }
const std::vector<LspPlace>& Lsp::definition_places() const { return impl_->def_places_; }
const LspLink& Lsp::link_target() const { return impl_->link_; }
const std::vector<LspPlace>& Lsp::reference_list() const { return impl_->refs_; }
const std::vector<LspPlace>& Lsp::place_list() const { return impl_->places_; }
Lsp::PlaceKind Lsp::place_kind() const { return impl_->place_kind_; }
const std::vector<LspUse>& Lsp::highlights() const { return impl_->highlights_; }
u64 Lsp::highlight_offset() const { return impl_->highlight_at_; }
const std::vector<LspSymbol>& Lsp::outline_list() const { return impl_->outline_; }
const std::vector<LspSymbol>& Lsp::found_symbols() const { return impl_->found_; }
const std::string& Lsp::found_query() const { return impl_->found_query_; }
const std::string& Lsp::switch_target() const { return impl_->switch_; }
u64 Lsp::rename_lo() const { return impl_->rename_lo_; }
u64 Lsp::rename_hi() const { return impl_->rename_hi_; }
const std::string& Lsp::rename_placeholder() const { return impl_->rename_text_; }
const std::string& Lsp::rename_error() const { return impl_->rename_error_; }
const LspWorkspaceEdit& Lsp::rename_edit() const { return impl_->rename_edit_; }
const std::vector<Lsp::ByteEdit>& Lsp::format_edits() const { return impl_->format_edits_; }
u64 Lsp::format_key() const { return impl_->format_key_; }
bool Lsp::format_failed() const { return impl_->format_failed_; }
const std::vector<LspAction>& Lsp::actions() const { return impl_->actions_; }
std::vector<Lsp::ServerMessage> Lsp::take_server_messages() { return std::exchange(impl_->server_messages_, {}); }
u64 Lsp::sent() const { return impl_->sent_; }

Lsp::~Lsp() {
    // The program is closing and will not wait for a polite goodbye: the
    // servers are told to go now.
    while (!impl_->servers_.empty()) stop_server(impl_->servers_.back().get(), true);
    impl_->docs_.clear();
}

void Lsp::set_notify(std::function<void()> fn) {
    std::lock_guard lock(impl_->inbox_->mu);
    impl_->inbox_->notify = std::move(fn);
}

void Lsp::set_python(const std::string& root, const std::string& path) {
    for (const std::unique_ptr<Server>& s : impl_->servers_) {
        if (!s->python || s->root != root || s->python_path == path) continue;
        s->python_path = path;
        if (s->ready) send_python(s.get());  // (else once it is)
    }
}

void Lsp::send_python(Server* s) {
    if (!s->conn) return;
    s->python_sent = s->python_path;
    if (std::ranges::find(s->settings_once, s->name) != s->settings_once.end()) {
        if (!s->remote.empty()) impl_->python_there_[s->remote + "\n" + s->began_in] = s->python_path;
        impl_->outdated_.emplace_back(s->shown, s->root);
        return;
    }
    Conn::Out o;
    o.configure = true;
    o.head = with_python(s->settings_of[s->name], s->python_path);
    queue(*s->conn, std::move(o));
}

std::string Lsp::find_program(const std::string& name, const std::string& path_in) {
#if defined(_WIN32)
    (void)name, (void)path_in;
    return {};
#else
    if (name.empty()) return {};
    if (name.find('/') != std::string::npos) {
        const std::string full = name.starts_with("~/") ? home_dir() + name.substr(1) : name;
        return runnable(full) ? full : std::string();
    }
    const std::string path = search_path(path_in);
    size_t at = 0;
    while (at <= path.size()) {
        const size_t colon = path.find(':', at);
        const std::string dir = path.substr(at, colon == std::string::npos ? std::string::npos : colon - at);
        if (!dir.empty() && runnable(dir + "/" + name)) return dir + "/" + name;
        if (colon == std::string::npos) break;
        at = colon + 1;
    }
    return {};
#endif
}

namespace {
// The major version of the npm package a program is from: its package.json
// beside the folder of the file the program's link leads to, or, for a shell
// script put in node_modules/.bin instead of a link, in the package's folder
// next to it. 0: not known.
int npm_major(const std::string& program, const std::string& package) {
#if defined(_WIN32)
    (void)program, (void)package;
    return 0;
#else
    std::vector<std::string> files;
    char real[PATH_MAX];
    auto folder = [](const std::string& p) { return p.substr(0, p.rfind('/')); };
    if (realpath(program.c_str(), real)) files.push_back(folder(folder(real)) + "/package.json");
    files.push_back(folder(program) + "/../" + package + "/package.json");
    for (const std::string& file : files) {
        std::ifstream in(file, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), {});
        json::Doc d;
        if (text.empty() || !d.parse(text) || d.root()["name"].str() != package) continue;
        return std::atoi(std::string(d.root()["version"].str()).c_str());
    }
    return 0;
#endif
}
}  // namespace

std::string Lsp::server_program(const LspServer& server, const std::string& path) {
    if (server.command.empty()) return {};
    std::string found = find_program(server.command[0], path);
    if (!found.empty() && !server.package.empty() && npm_major(found, server.package) < server.package_major) found.clear();
    return found;
}

bool lsp_full_server(const LspServer& s) { return s.roles.empty() || std::ranges::find(s.roles, std::string_view("all")) != s.roles.end(); }

bool lsp_has_role(const std::vector<std::string>& roles, std::string_view role) {
    return roles.empty() || std::ranges::find(roles, std::string_view("all")) != roles.end() || std::ranges::find(roles, role) != roles.end();
}

void Lsp::configured_first(std::vector<LspServer>* servers, std::string_view language, const std::string& folder) {
    auto handles = [&](const LspServer& s) { return !s.configured_by.empty() && std::ranges::find(s.languages, language) != s.languages.end(); };
    if (folder.empty() || std::ranges::none_of(*servers, handles)) return;
    std::string dir = folder;
    for (int up = 0; up < 32; ++up) {
        std::map<std::string, std::string> read;  // (each file of this folder once)
        auto here = [&](const std::string& mark) {
            const size_t colon = mark.find(':');
            const std::string file = mark.substr(0, colon);
            const auto [it, fresh] = read.try_emplace(file);
            if (fresh)
                if (std::ifstream in(dir + "/" + file, std::ios::binary); in) it->second.assign("\n").append((std::istreambuf_iterator<char>(in)), {});
            return !it->second.empty() && (colon == std::string::npos || it->second.find("\n" + mark.substr(colon + 1)) != std::string::npos);
        };
        const auto rest = std::ranges::stable_partition(*servers, [&](const LspServer& s) { return handles(s) && std::ranges::any_of(s.configured_by, here); });
        if (rest.begin() != servers->begin()) return;
        const size_t slash = dir.rfind('/');
        if (slash == std::string::npos || dir == "/") return;
        dir.resize(slash ? slash : 1);
    }
}

// (A server with roles is a file's own only where no server for everything is installed.)
const LspServer* Lsp::pick(const std::vector<LspServer>& servers, std::string_view language, std::string* program, const std::string& path) {
    if (language.empty()) return nullptr;
    for (const bool full : {true, false})
        for (const LspServer& s : servers) {
            if (!s.enabled || s.command.empty() || std::find(s.languages.begin(), s.languages.end(), language) == s.languages.end()) continue;
            if (full && !lsp_full_server(s)) continue;
            std::string found = server_program(s, path);
            if (found.empty()) continue;
            if (program) *program = std::move(found);
            return &s;
        }
    return nullptr;
}

std::vector<std::pair<const LspServer*, std::string>> Lsp::beside(const std::vector<LspServer>& servers, std::string_view language, std::string_view own,
                                                                   const std::string& path) {
    std::vector<std::pair<const LspServer*, std::string>> out;
    if (language.empty()) return out;
    for (const LspServer& s : servers) {
        if (!s.enabled || s.command.empty() || s.name == own || lsp_full_server(s) ||
            std::find(s.languages.begin(), s.languages.end(), language) == s.languages.end())
            continue;
        if (std::ranges::any_of(out, [&](const auto& o) { return o.first->name == s.name; })) continue;
        std::string found = server_program(s, path);
        if (!found.empty()) out.push_back({&s, std::move(found)});
    }
    return out;
}

// The questions about a note go to the server of the cell the cursor is in,
// wherever it has gone since they were last asked.
void Lsp::settle() const {
    if (Cells* c = cells_of(impl_->front_key_); c && !c->held) c->hub->follow(c->key);
}
bool Lsp::attached() const { return settle(), impl_->last_ != nullptr; }
bool Lsp::idle() const { return impl_->last_ && !impl_->front_; }
bool Lsp::ready() const { return settle(), impl_->last_ && impl_->last_->ready; }
bool Lsp::diagnosed() const {
    if (Cells* c = cells_of(impl_->front_key_)) {  // (a note: each server it has cells on)
        c->sync();
        bool any = false, all = true;
        for (const std::unique_ptr<Document>& d : impl_->docs_)
            if (d->key == c->key) any = true, all = all && d->diags_version == d->version;
        return any && all;
    }
    if (!impl_->front_ || impl_->front_->diags_version != impl_->front_->version) return false;
    for (const std::unique_ptr<Document>& d : impl_->docs_)  // (and those beside it that are up, theirs)
        if (d->primary == impl_->front_ && d->opened && d->server->ready && d->diags_version != d->version) return false;
    return true;
}
bool Lsp::front_ready() const {
    settle();
    if (impl_->front_ && impl_->front_->cells) impl_->front_->cells->sync();  // (about to be asked: of the text as it is now)
    return impl_->front_ && impl_->front_->opened && impl_->front_->server->ready;
}

const std::string& Lsp::server_name() const {
    settle();
    static const std::string none;
    return impl_->last_ ? impl_->last_->shown : none;
}
const std::string& Lsp::root() const {
    static const std::string none;
    return impl_->last_ ? impl_->last_->root : none;
}
const std::string& Lsp::path() const {
    static const std::string none;
    if (impl_->front_) return impl_->front_->shown();
    const Cells* c = cells_of(impl_->front_key_);
    return c ? c->path : none;
}
bool Lsp::counts_utf16() const {
    // (The answers it is for are those of the server last asked: the file's own, or one beside it.)
    if (impl_->asked_ && impl_->front_ && impl_->asked_ != impl_->last_)
        for (const std::unique_ptr<Document>& x : impl_->docs_)
            if (x->primary == impl_->front_ && x->server == impl_->asked_) return impl_->asked_->caps.utf16;
    return impl_->last_ ? impl_->last_->caps.utf16 : true;
}
bool Lsp::counts_utf16(u32 server) const {
    const Server* s = server ? server_by_id(server) : impl_->front_ ? impl_->front_->server : nullptr;
    return s ? s->caps.utf16 : true;
}
bool Lsp::partial() const { return impl_->last_ && (impl_->last_->index == 1 || impl_->last_->index == 2); }
std::string Lsp::partial_why() const {
    if (!partial()) return {};
    return impl_->last_->index == 1 ? impl_->last_->shown + "'s background index is off" : impl_->last_->shown + "'s index is not built yet";
}

const std::vector<Diagnostic>& Lsp::diagnostics() const {
    static const std::vector<Diagnostic> none;
    const std::vector<Diagnostic>* all = diagnostics_of(front());
    return all ? *all : none;
}

const std::vector<Diagnostic>* Lsp::diagnostics_of(u64 key) const {
    if (Cells* c = cells_of(key)) {
        if (std::exchange(c->at.diags, impl_->diags_gen_) == impl_->diags_gen_) return &c->diags;
        c->merge(&c->diags, [](const Document& d) -> const std::vector<Diagnostic>& { return d.diags; });
        std::ranges::stable_sort(c->diags, {}, &Diagnostic::start);
        return &c->diags;
    }
    const Document* d = doc_of(key);
    return d ? &d->diags : nullptr;
}

bool Lsp::can_complete() const { return front_ready() && impl_->front_->server->caps.completion; }
// The document in front on the server a question goes to: the file's own
// server where it can answer it, else a server beside it for "navigation"
// that can (verible's definitions where the file's own has none).
Lsp::Document* Lsp::asked_doc(bool (*can)(const Server&), Document* of) const {
    if (!of) of = front_ready() ? impl_->front_ : nullptr;
    if (!of || !of->opened || !of->server->ready) return nullptr;
    if (can(*of->server)) return of;
    for (const std::unique_ptr<Document>& x : impl_->docs_)
        if (x->primary == of && x->opened && x->server->ready && lsp_has_role(x->server->roles, "navigation") && can(*x->server)) return x.get();
    return nullptr;
}

namespace {
bool caps_hover(const Lsp::Server& s) { return s.caps.hover; }
bool caps_definition(const Lsp::Server& s) { return s.caps.definition; }
bool caps_references(const Lsp::Server& s) { return s.caps.references; }
bool caps_highlight(const Lsp::Server& s) { return s.caps.highlight; }
bool caps_expand_macro(const Lsp::Server& s) { return s.name == "rust-analyzer"; }  // (its own request: a macro call expanded)
bool caps_outline(const Lsp::Server& s) { return s.caps.outline; }
bool caps_symbols(const Lsp::Server& s) { return s.caps.symbols; }
bool caps_links(const Lsp::Server& s) { return s.caps.links; }
bool caps_calls(const Lsp::Server& s) { return s.caps.calls; }
bool caps_types(const Lsp::Server& s) { return s.caps.types; }
bool caps_implementation(const Lsp::Server& s) { return s.caps.implementation; }
bool caps_type_definition(const Lsp::Server& s) { return s.caps.type_definition; }
bool caps_declaration(const Lsp::Server& s) { return s.caps.declaration; }
bool (*const kPlaceCaps[])(const Lsp::Server&) = {caps_implementation, caps_type_definition, caps_declaration, caps_definition};
}  // namespace

bool Lsp::can_hover() const { return asked_doc(caps_hover); }
bool Lsp::can_signature() const { return front_ready() && impl_->front_->server->caps.signature; }
bool Lsp::can_define() const { return asked_doc(caps_definition); }
bool Lsp::can_link() const { return asked_doc(caps_links); }

std::string Lsp::uri_path(std::string_view uri) {
    if (const size_t cut = uri.find_first_of("#?"); cut != std::string_view::npos) uri = uri.substr(0, cut);
    return uri_to_path(uri);
}
bool Lsp::can_references() const { return asked_doc(caps_references); }
bool Lsp::can_place(PlaceKind kind) const { return asked_doc(kPlaceCaps[static_cast<u8>(kind)]); }
bool Lsp::can_highlight() const { return asked_doc(caps_highlight); }
bool Lsp::can_hierarchy(bool types) const { return asked_doc(types ? caps_types : caps_calls); }
bool Lsp::can_outline() const { return !cells_of(impl_->front_key_) && asked_doc(caps_outline); }
bool Lsp::can_find_symbols() const {
    if (asked_doc(caps_symbols)) return true;
    return std::ranges::any_of(impl_->servers_, [](const std::unique_ptr<Server>& s) { return s->ready && s->caps.symbols; });
}
bool Lsp::can_switch() const { return front_ready() && impl_->front_->server->shown.find("clangd") != std::string::npos; }
bool Lsp::can_rename() const { return front_ready() && impl_->front_->server->caps.rename; }
// (A server beside the file's own that is for formatting formats it, where
// it can: Ruff beside basedpyright, verible beside slang-server.)
Lsp::Document* Lsp::formatter(Document* d, bool range) const {
    if (!d) return nullptr;
    auto can = [&](const Document* x) {
        const Caps& c = x->server->caps;
        return x->opened && x->server->ready && (c.formatting || (range && c.range_formatting));
    };
    for (const std::unique_ptr<Document>& x : impl_->docs_)
        if (x->primary == d && lsp_has_role(x->server->roles, "formatting") && can(x.get())) return x.get();
    return can(d) ? d : nullptr;
}

Lsp::Server* Lsp::server_by_id(u32 id) const {
    for (const std::unique_ptr<Server>& s : impl_->servers_)
        if (s->id == id) return s.get();
    return nullptr;
}

bool Lsp::can_format(bool range) const { return front_ready() && formatter(impl_->front_, range); }
bool Lsp::can_format_range() const {
    const Document* d = front_ready() ? formatter(impl_->front_, true) : nullptr;
    return d && d->server->caps.range_formatting;
}
bool Lsp::can_act() const {
    if (!front_ready()) return false;
    if (impl_->front_->server->caps.actions) return true;
    for (const std::unique_ptr<Document>& x : impl_->docs_)
        if (x->primary == impl_->front_ && lsp_has_role(x->server->roles, "actions") && x->opened && x->server->ready && x->server->caps.actions) return true;
    return false;
}
bool Lsp::completion_trigger(char c) const { return front_ready() && impl_->front_->server->caps.completion_triggers.find(c) != std::string::npos; }
bool Lsp::signature_trigger(char c) const { return front_ready() && impl_->front_->server->caps.signature_triggers.find(c) != std::string::npos; }

void Lsp::did_save() {
    const u64 key = front();
    if (Cells* c = cells_of(key)) c->sync();
    for (const std::unique_ptr<Document>& x : impl_->docs_) {  // (the file on its own server, on those beside it, and its cells on theirs)
        if (!key || x->key != key) continue;
        if (x->opened && x->server->caps.save) {
            std::string m = R"({"jsonrpc":"2.0","method":"textDocument/didSave","params":{"textDocument":{"uri":)";
            json::quote(m, x->uri);
            m += "}}}";
            send(*x->server->conn, std::move(m));
            ++impl_->sent_;
        }
        if (!x->primary && x->server->caps.workspace_pull) pull_workspace(x->server);
    }
}

void Lsp::cancel(Server* s, u32* latest) {
    if (*latest && s && s->conn) {  // the answer still under way is no longer wanted
        send(*s->conn, R"({"jsonrpc":"2.0","method":"$/cancelRequest","params":{"id":)" + std::to_string(*latest) + "}}");
        ++impl_->sent_;
    }
    *latest = 0;
}

// The question under way in that slot cancelled on the server it went to
// (another than the last asked, with a server beside the file's own: a
// hover to one, a definition to the other).
void Lsp::cancel_held(u32* latest) {
    const auto it = impl_->holder_.find(latest);
    cancel(it != impl_->holder_.end() ? it->second : nullptr, latest);
}

u32 Lsp::ask(Document* d, const char* method, u64 offset, u8 kind, std::string_view extra, u32* latest) {
    cancel_held(latest);
    impl_->asked_ = d->server;
    const u32 id = impl_->next_id_++;
    std::string m = R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":")" + method + R"(","params":{"textDocument":{"uri":)";
    json::quote(m, d->uri);
    m += R"(},"position":)";
    d->position_json(m, offset);
    m += extra;
    m += "}}";
    send(*d->server->conn, std::move(m), id, kind);
    ++impl_->sent_;
    *latest = id;
    impl_->holder_[latest] = d->server;
    return id;
}

void Lsp::complete(u64 offset, char trigger, bool again) {
    if (!can_complete()) return;
    std::string context;
    if (again) {  // (TriggerForIncompleteCompletions: no character with it)
        context = R"(,"context":{"triggerKind":3})";
    } else if (trigger) {
        context = R"(,"context":{"triggerKind":2,"triggerCharacter":)";
        json::quote(context, std::string_view(&trigger, 1));
        context += '}';
    } else {
        context = R"(,"context":{"triggerKind":1})";
    }
    ask(impl_->front_, "textDocument/completion", offset, kInCompletion, context, &impl_->complete_id_);
    impl_->complete_at_ = offset;
    impl_->complete_first_edit_ = ~0ull;
    impl_->complete_typed_ = offset;
}

void Lsp::hover(u64 offset) {
    if (!can_hover()) return;
    ask(asked_doc(caps_hover), "textDocument/hover", offset, kInHover, {}, &impl_->hover_id_);
    impl_->hover_at_ = offset;
}

void Lsp::signature(u64 offset, char trigger, bool retrigger) {
    if (!can_signature()) return;
    // (What set it off, and, asked again while it shows, what it shows: the
    // server keeps the overload gone to, and says null once the call is left.)
    std::string context = R"(,"context":{"triggerKind":)" + std::string(trigger ? "2" : retrigger ? "3" : "1");
    if (trigger) {
        context += R"(,"triggerCharacter":)";
        json::quote(context, std::string_view(&trigger, 1));
    }
    context += std::string(R"(,"isRetrigger":)") + (retrigger && !impl_->sig_.empty() ? "true" : "false");
    if (retrigger && !impl_->sig_.empty() && !impl_->sig_raw_.empty()) {
        context += R"(,"activeSignatureHelp":{"signatures":)" + impl_->sig_raw_ + R"(,"activeSignature":)" + std::to_string(impl_->sig_.index);
        if (impl_->sig_param_ >= 0) context += R"(,"activeParameter":)" + std::to_string(impl_->sig_param_);
        context += "}";
    }
    context += "}";
    if (!retrigger) impl_->sig_chosen_ = false;
    ask(impl_->front_, "textDocument/signatureHelp", offset, kInSignature, context, &impl_->sig_id_);
}

bool Lsp::signature_next(int by) {
    if (impl_->sigs_.size() < 2 || impl_->sig_.empty()) return false;
    const size_t n = impl_->sigs_.size();
    impl_->sig_ = impl_->sigs_[(impl_->sig_.index + n + static_cast<size_t>(by % static_cast<int>(n) + static_cast<int>(n))) % n];
    impl_->sig_chosen_ = true;
    return true;
}

void Lsp::definition(u64 offset) {
    if (!can_define()) return;
    ask(asked_doc(caps_definition), "textDocument/definition", offset, kInDefinition, {}, &impl_->def_id_);
}

void Lsp::references(u64 offset, bool declaration) {
    if (!can_references()) return;
    ask(asked_doc(caps_references), "textDocument/references", offset, kInReferences, declaration ? R"(,"context":{"includeDeclaration":true})" : R"(,"context":{"includeDeclaration":false})", &impl_->refs_id_);
}

void Lsp::places(u64 offset, PlaceKind kind) {
    if (!can_place(kind)) return;
    static const char* const kMethods[] = {"textDocument/implementation", "textDocument/typeDefinition", "textDocument/declaration", "textDocument/definition"};
    impl_->place_kind_ = kind;
    ask(asked_doc(kPlaceCaps[static_cast<u8>(kind)]), kMethods[static_cast<u8>(kind)], offset, kInPlaces, {}, &impl_->place_id_);
}

void Lsp::highlight(u64 offset) {
    if (!can_highlight()) return;
    impl_->highlight_at_ = offset;
    impl_->highlight_doc_ = impl_->front_;
    ask(asked_doc(caps_highlight), "textDocument/documentHighlight", offset, kInHighlight, {}, &impl_->highlight_id_);
}

void Lsp::hierarchy_prepare(u64 offset, bool types) {
    if (!can_hierarchy(types)) return;
    impl_->hier_.clear();
    ask(asked_doc(types ? caps_types : caps_calls), types ? "textDocument/prepareTypeHierarchy" : "textDocument/prepareCallHierarchy", offset, kInHierarchy, {}, &impl_->hier_id_);
}

void Lsp::count_references(u64 offset, u64 tag) {
    Document* d = asked_doc(caps_references, cells_of(impl_->front_key_) ? part_at(impl_->front_key_, offset) : nullptr);
    if (!d) return;
    // Those asked with another tag are for nobody now (the text, or the
    // file, has changed since): the server is told so, and they are let go
    // of. So are the oldest, past a thousand or so (answers that never came).
    for (auto it = impl_->counting_.begin(); it != impl_->counting_.end();) {
        if (it->second.r.tag == tag && impl_->counting_.size() < 1024) {
            ++it;
            continue;
        }
        u32 was = it->first;
        cancel(it->second.server, &was);
        it = impl_->counting_.erase(it);
    }
    u32 id = 0;  // (one of many under way: none is cancelled for it)
    ask(d, "textDocument/references", offset, kInCount, R"(,"context":{"includeDeclaration":false})", &id);
    if (id) impl_->counting_[id] = {{tag, offset, 0}, d->server};
}

void Lsp::inspect(u64 offset) {
    impl_->insp_ids_.clear();  // (answers to what was asked before are let go of as they come)
    impl_->insp_ = {};
    impl_->insp_.offset = offset;
    struct Q {
        bool (*can)(const Server&);
        const char* method;
        u8 kind;
        const char* extra;
        bool Inspected::*asked;
    };
    static const Q kQs[] = {
        {caps_hover, "textDocument/hover", kInInspHover, "", &Inspected::asked_hover},
        {caps_definition, "textDocument/definition", kInInspDef, "", &Inspected::asked_def},
        {caps_declaration, "textDocument/declaration", kInInspDecl, "", &Inspected::asked_decl},
        {caps_type_definition, "textDocument/typeDefinition", kInInspType, "", &Inspected::asked_type},
        {caps_references, "textDocument/references", kInInspRefs, R"(,"context":{"includeDeclaration":false})", &Inspected::asked_refs},
        {caps_implementation, "textDocument/implementation", kInInspImpls, "", &Inspected::asked_impls},
        {caps_calls, "textDocument/prepareCallHierarchy", kInInspCallPrep, "", nullptr},
        {caps_types, "textDocument/prepareTypeHierarchy", kInInspTypePrep, "", nullptr},
        {caps_highlight, "textDocument/documentHighlight", kInInspHighlight, "", nullptr},
        {caps_expand_macro, "rust-analyzer/expandMacro", kInInspExpand, "", nullptr},
    };
    for (const Q& q : kQs) {
        Document* d = asked_doc(q.can);
        if (!d) continue;
        u32 id = 0;  // (one of several under way: none cancelled for another)
        ask(d, q.method, offset, q.kind, q.extra, &id);
        if (!id) continue;
        impl_->insp_ids_.push_back(id);
        if (q.asked) impl_->insp_.*q.asked = true;
        ++impl_->insp_.waiting;
    }
}

void Lsp::hierarchy_expand(const std::string& raw, HierKind kind) {
    if (!can_hierarchy(kind >= kSupertypes)) return;
    static const char* const kMethods[] = {"callHierarchy/incomingCalls", "callHierarchy/outgoingCalls", "typeHierarchy/supertypes", "typeHierarchy/subtypes"};
    impl_->hier_.clear();
    ask_with(asked_doc(kind >= kSupertypes ? caps_types : caps_calls)->server, kMethods[kind], "{\"item\":" + raw + "}", kInHierarchy, &impl_->hier_id_);
}

// A question whose parameters are not a document and a place.
u32 Lsp::ask_with(Server* s, const char* method, const std::string& params, u8 kind, u32* latest) {
    cancel_held(latest);
    impl_->asked_ = s;
    const u32 id = impl_->next_id_++;
    std::string m = R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":")" + method + R"(","params":)" + params + "}";
    send(*s->conn, std::move(m), id, kind);
    ++impl_->sent_;
    *latest = id;
    impl_->holder_[latest] = s;
    return id;
}

// The document's links (textDocument/documentLink: the server has no
// question for one place), the one at offset picked from them as they come.
void Lsp::link(u64 offset) {
    impl_->link_ = {};
    if (!can_link()) return;
    impl_->link_at_ = offset;
    Document* d = asked_doc(caps_links);
    impl_->link_version_ = d->version;
    std::string p = R"({"textDocument":{"uri":)";
    json::quote(p, d->uri);
    p += "}}";
    ask_with(d->server, "textDocument/documentLink", p, kInLinks, &impl_->link_id_);
}

void Lsp::outline() {
    if (!can_outline()) return;
    impl_->outline_doc_ = impl_->front_;
    std::string p = R"({"textDocument":{"uri":)";
    json::quote(p, impl_->front_->uri);
    p += "}}";
    ask_with(asked_doc(caps_outline)->server, "textDocument/documentSymbol", p, kInOutline, &impl_->outline_id_);
}

// Asked of every server that finds a project's symbols and is for this
// project (`root`: its folder, else every one), not the front file's alone:
// from a Python file, the C++ class of a pybind11 project; with no file
// open, still found. The answers are put together as they come.
void Lsp::find_symbols(const std::string& query, const std::string& root) {
    if (!can_find_symbols()) return;
    for (auto [id, s] : impl_->found_more_) cancel(s, &id);
    impl_->found_more_.clear();
    impl_->found_id_ = 0;
    impl_->found_asked_ = query;
    impl_->found_parts_ = 0;
    const Document* own = asked_doc(caps_symbols);
    for (const std::unique_ptr<Server>& s : impl_->servers_) {
        if (!s->ready || !s->caps.symbols || !s->conn) continue;
        const std::string top = s->remote + s->root;
        const bool fits = root.empty() || top == root || top.starts_with(root + "/") || root.starts_with(top + "/");
        if (!fits && !(own && own->server == s.get())) continue;
        const u32 id = impl_->next_id_++;
        std::string m = R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":"workspace/symbol","params":{"query":)";
        json::quote(m, query);
        m += "}}";
        send(*s->conn, std::move(m), id, kInSymbols);
        ++impl_->sent_;
        impl_->found_more_.push_back({id, s.get()});
    }
    if (!impl_->found_more_.empty()) impl_->found_id_ = impl_->found_more_.front().first;  // (asking() and finding(): some still to come)
}

void Lsp::switch_header() {
    if (!can_switch()) return;
    impl_->switch_.clear();
    std::string p = R"({"uri":)";
    json::quote(p, impl_->front_->uri);
    p += "}";
    ask_with(impl_->front_->server, "textDocument/switchSourceHeader", p, kInSwitch, &impl_->switch_id_);
}

const char* symbol_kind_name(u8 kind) {
    static const char* const kNames[] = {"",          "file",     "module",   "namespace", "package",  "class",       "method",
                                         "property",  "field",    "constructor", "enum",   "interface", "function",   "variable",
                                         "constant",  "string",   "number",   "boolean",   "array",    "object",      "key",
                                         "null",      "enum member", "struct", "event",    "operator", "type parameter"};
    return kind < std::size(kNames) ? kNames[kind] : "";
}

// The word at a place, as a rename starts from when the server does not
// say which bytes the name is.
static void word_around(const Buffer& b, u64 off, u64* lo, u64* hi) {
    auto word = [](u8 c) { return std::isalnum(c) || c == '_' || c >= 0x80; };
    char ch;
    u64 a = off, z = off;
    while (a > 0 && off - a < 400 && b.read(a - 1, &ch, 1) == 1 && word(static_cast<u8>(ch))) --a;
    while (z < b.size() && z - off < 400 && b.read(z, &ch, 1) == 1 && word(static_cast<u8>(ch))) ++z;
    *lo = a;
    *hi = z;
}

void Lsp::prepare_rename(u64 offset) {
    if (!can_rename()) return;
    impl_->rename_at_ = offset;
    impl_->rename_error_.clear();
    if (!impl_->front_->server->caps.prepare_rename) {  // nothing to ask: the word there
        word_around(*impl_->front_->buf, offset, &impl_->rename_lo_, &impl_->rename_hi_);
        impl_->rename_text_ = impl_->front_->buf->text(impl_->rename_lo_, impl_->rename_hi_ - impl_->rename_lo_);
        In m;
        m.kind = kInPrepareRename;
        m.server = impl_->front_->server->id;
        m.id = impl_->prepare_id_ = impl_->next_id_++;
        m.version = 0;
        impl_->inbox_->push(std::move(m));
        return;
    }
    // (What an earlier answer said is not this one's: a server that answers
    // "the word there" has the word found where this was asked.)
    impl_->rename_lo_ = impl_->rename_hi_ = offset;
    impl_->rename_text_.clear();
    ask(impl_->front_, "textDocument/prepareRename", offset, kInPrepareRename, {}, &impl_->prepare_id_);
}

void Lsp::rename(u64 offset, const std::string& name) {
    if (!can_rename()) return;
    std::string extra = R"(,"newName":)";
    json::quote(extra, name);
    ask(impl_->front_, "textDocument/rename", offset, kInRename, extra, &impl_->rename_id_);
    impl_->rename_version_ = impl_->front_->version;
}

void Lsp::format(u64 lo, u64 hi, bool whole, u64 key, u32 indent, bool spaces) {
    Document* d = formatter(key ? whole_of(key) : impl_->front_, !whole);
    if (!d) return;
    const Caps& caps = d->server->caps;
    if (!whole && !caps.range_formatting) whole = true;
    if (whole ? !caps.formatting : !caps.range_formatting) return;
    cancel(d->server, &impl_->format_id_);
    close_scratch();
    LspCell cell;
    if (d->cells) {
        // One cell of a note: given to the server as a file of its own, as
        // it would lay out the stretches between the cells too.
        const Buffer& b = *d->buf;
        const LspCell* c = cell_at(d->cells->cells, static_cast<u32>(b.line_of(std::min(whole ? d->ed->cursor() : lo, b.size()))), d->language);
        if (!c || !b.line_count()) return;
        cell = *c;
        const u64 end = cell.end() < b.line_count() ? b.line_start(cell.end()) : b.size();
        lo = std::clamp(lo, b.line_start(cell.line), end), hi = std::clamp(hi, lo, end);
        const std::string path = d->cells->file(".cell", d->language);
        impl_->cell_files_.insert_or_assign(path, Impl::CellFile{d->key, d->cells->path, d->language});
        impl_->scratch_ = path_to_uri(path);
        impl_->scratch_cell_ = cell;
        size_t from = 0;
        for (u32 l = 0; l < cell.line; ++l) from = d->code.find('\n', from) + 1;
        size_t to = from;
        for (u32 l = cell.line; l < cell.end() && to != std::string::npos; ++l)
            if (to = d->code.find('\n', to); to != std::string::npos) ++to;
        std::string text = d->code.substr(from, to == std::string::npos ? to : to - from);
        if (!text.ends_with('\n')) text += '\n';
        std::string open = R"({"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":)";
        json::quote(open, impl_->scratch_);
        open += R"(,"languageId":)";
        json::quote(open, language_there(*d));
        open += R"(,"version":1,"text":)";
        json::quote(open, text);
        open += "}}}";
        send(*d->server->conn, std::move(open));
        ++impl_->sent_;
    }
    const u32 id = impl_->next_id_++;
    json::Writer w;
    w.begin_object().member("jsonrpc", "2.0").member("id", id).member("method", whole ? "textDocument/formatting" : "textDocument/rangeFormatting");
    w.key("params").begin_object().key("textDocument").begin_object().member("uri", d->cells ? impl_->scratch_ : d->uri).end_object();
    if (!whole) {
        auto place = [&](u64 off) {
            std::string at;
            if (!d->cells) {
                d->position_json(at, off);
                return at;
            }
            const u64 line = d->buf->line_of(off);
            u32 character = 0;
            if (line < cell.end()) character = d->character_of(d->buf->line_start(line), off), character -= std::min(character, cell.cut[line - cell.line]);
            return R"({"line":)" + std::to_string(line - cell.line) + R"(,"character":)" + std::to_string(character) + "}";
        };
        const std::string from = place(lo), to = place(hi);
        w.key("range").raw(R"({"start":)" + from + R"(,"end":)" + to + "}");
    }
    // (How wide a level of indentation is and whether it is a tab, as the
    // editor has them: the App's, from the status bar, the settings, an
    // .editorconfig or the guess; else a guess from the text. A 2-space
    // JSON file, tabs 4 wide, stays at 2.)
    u32 tab = indent;
    bool tabs = indent && !spaces;
    if (!indent) {
        tab = d->ed ? d->ed->tab_width : 4;
        if (d->ed) {
            const u32 step = d->ed->guess_indent(&tabs);
            if (!tabs && step) tab = step;
        }
    }
    w.key("options").begin_object().member("tabSize", tab).member("insertSpaces", !tabs).member("trimTrailingWhitespace", true).end_object();
    w.end_object().end_object();
    send(*d->server->conn, std::move(w.out), id, kInFormat);
    ++impl_->sent_;
    impl_->format_id_ = id;
    impl_->format_key_ = d->key;
    impl_->format_server_ = d->server;
    impl_->format_uri_ = d->uri;
    impl_->format_version_ = d->version;
    impl_->format_edits_.clear();
    impl_->format_failed_ = false;
}

// The cell given to a server to format is a file no longer.
void Lsp::close_scratch() {
    if (impl_->scratch_.empty()) return;
    if (Server* s = impl_->format_server_; s && s->conn) {
        std::string m = R"({"jsonrpc":"2.0","method":"textDocument/didClose","params":{"textDocument":{"uri":)";
        json::quote(m, impl_->scratch_);
        m += "}}}";
        send(*s->conn, std::move(m));
        ++impl_->sent_;
    }
    impl_->scratch_.clear();
}

void Lsp::code_actions(u64 lo, u64 hi, u64 also_lo, u64 also_hi, const std::vector<std::string>& only, bool automatic) {
    if (!can_act()) return;
    Document* d = impl_->front_;
    cancel(d->server, &impl_->actions_id_);
    cancel(impl_->resolve_server_, &impl_->resolve_id_);  // (one of the last asked, being filled in: its answer is not these)
    for (auto [id, s] : impl_->actions_more_) cancel(s, &id);
    impl_->actions_more_.clear();
    impl_->actions_got_.clear();
    impl_->asked_ = d->server;
    // (Of the file's own server and of each beside it for actions, each with
    // the problems there that it said.)
    auto ask_on = [&](Document* on) {
        const u32 id = impl_->next_id_++;
        std::string m = R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":"textDocument/codeAction","params":{"textDocument":{"uri":)";
        json::quote(m, on->uri);
        m += R"(},"range":{"start":)";
        on->position_json(m, lo);
        m += R"(,"end":)";
        on->position_json(m, hi);
        m += R"(},"context":{"diagnostics":[)";
        bool first = true;
        for (const Diagnostic& x : d->diags) {
            if (x.raw.empty() || x.from != on->server->id) continue;
            // (Those at the range, and those at also_lo..also_hi: the line's
            // problem with a fix, where the cursor is beside it.)
            if ((x.start > hi || std::max(x.end, x.start + 1) < lo) && (x.start > also_hi || std::max(x.end, x.start + 1) < also_lo)) continue;
            if (!first) m += ',';
            first = false;
            m += x.raw;
        }
        m += "]";
        // (Of these kinds only, "source.organizeImports" say; and asked by
        // the user, or by blit itself, as before a save.)
        if (!only.empty()) {
            m += R"(,"only":[)";
            for (size_t k = 0; k < only.size(); ++k) {
                if (k) m += ',';
                json::quote(m, only[k]);
            }
            m += "]";
        }
        m += automatic ? R"(,"triggerKind":2}}})" : R"(,"triggerKind":1}}})";
        send(*on->server->conn, std::move(m), id, kInActions);
        ++impl_->sent_;
        return id;
    };
    if (d->server->caps.actions) impl_->actions_id_ = ask_on(d);
    for (const std::unique_ptr<Document>& x : impl_->docs_)
        if (x->primary == d && lsp_has_role(x->server->roles, "actions") && x->opened && x->server->ready && x->server->caps.actions)
            impl_->actions_more_.push_back({ask_on(x.get()), x->server});
    impl_->actions_version_ = d->version;
    impl_->actions_.clear();
}

void Lsp::resolve_action(const LspAction& a) {
    if (!front_ready() || a.resolve.empty()) return;
    Server* s = a.server ? server_by_id(a.server) : impl_->front_->server;  // (the server that offered it)
    if (!s || !s->ready || !s->caps.resolve) return;
    cancel(impl_->resolve_server_ ? impl_->resolve_server_ : s, &impl_->resolve_id_);
    impl_->resolve_server_ = s;
    const u32 id = impl_->next_id_++;
    send(*s->conn, R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":"codeAction/resolve","params":)" + a.resolve + "}", id, kInResolve);
    ++impl_->sent_;
    impl_->resolve_id_ = id;
    impl_->resolve_version_ = impl_->front_->version;
}

namespace {

// A pattern's {a,b} alternatives, each a pattern without them.
void expand_braces(const std::string& p, std::vector<std::string>* out) {
    const size_t open = p.find('{');
    if (open == std::string::npos || out->size() > 64) {
        out->push_back(p);
        return;
    }
    int depth = 0;
    size_t close = open, from = open + 1;
    std::vector<std::string> alts;
    for (; close < p.size(); ++close) {
        const char ch = p[close];
        if (ch == '{') ++depth;
        else if (ch == '}' && --depth == 0) break;
        else if (ch == ',' && depth == 1) alts.push_back(p.substr(from, close - from)), from = close + 1;
    }
    if (close >= p.size()) {
        out->push_back(p);
        return;
    }
    alts.push_back(p.substr(from, close - from));
    for (const std::string& a : alts) expand_braces(p.substr(0, open) + a + p.substr(close + 1), out);
}

bool watch_matches(const RawWatch& w, const std::string& path) {
    std::string_view t = path;
    if (!w.base.empty()) {
        if (!t.starts_with(w.base) || t.size() <= w.base.size() || t[w.base.size()] != '/') return false;
        t.remove_prefix(w.base.size() + 1);
    }
    std::vector<std::string> pats;
    expand_braces(w.glob, &pats);
    for (const std::string& p : pats)
        if (Finder::glob(p, t)) return true;
    return false;
}

}  // namespace

// (A server on another machine too: its files are looked at there, through
// blit's agent, filewatch.hpp; one whose agent cannot was not told blit
// watches for it, send_initialize, and watches for itself.)
bool Lsp::watches_files() const {
    for (const std::unique_ptr<Server>& s : impl_->servers_)
        if (!s->watches.empty()) return true;
    return false;
}

std::vector<std::string> Lsp::watched_roots() const {
    std::vector<std::string> out;
    for (const std::unique_ptr<Server>& s : impl_->servers_)
        if (!s->watches.empty() && !s->root.empty() && std::ranges::find(out, s->root) == out.end()) out.push_back(s->root);
    return out;
}

void Lsp::files_changed(const std::vector<FileChange>& changes) {
    for (const std::unique_ptr<Server>& s : impl_->servers_) {
        if (s->watches.empty() || !s->conn || !s->ready) continue;
        std::string m;
        for (const FileChange& f : changes) {
            const u8 bit = f.type == FileChange::kCreated ? 1 : f.type == FileChange::kChanged ? 2 : 4;
            if (std::ranges::none_of(s->watches, [&](const RawWatch& w) { return (w.kind & bit) && watch_matches(w, f.path); })) continue;
            if (!s->remote.empty() && !f.path.starts_with(s->remote + "/")) continue;  // (another machine's, or this one's: not its)
            m += m.empty() ? R"({"jsonrpc":"2.0","method":"workspace/didChangeWatchedFiles","params":{"changes":[)" : ",";
            m += R"({"uri":)";
            json::quote(m, path_to_uri(s->remote.empty() ? f.path : f.path.substr(s->remote.size())));
            m += R"(,"type":)" + std::to_string(static_cast<int>(f.type)) + "}";
        }
        if (m.empty()) continue;
        m += "]}}";
        send(*s->conn, std::move(m));
        ++impl_->sent_;
    }
}

// The moves a server wants to hear of, as {"files":[{oldUri, newUri}...]};
// "" for none.
std::string Lsp::moves_for(const Server& s, const Moves& moves, bool will) {
    const std::vector<MoveFilter>& want = will ? s.caps.will_move : s.caps.did_move;
    if (!s.conn || !s.ready || want.empty()) return {};
    auto wanted = [&](const std::string& path, bool folder) {
        return std::ranges::any_of(want, [&](const MoveFilter& f) {
            if (!(folder ? f.folders : f.files)) return false;
            std::vector<std::string> pats;
            expand_braces(f.any_case ? str_lower(f.glob) : f.glob, &pats);
            const std::string at = f.any_case ? str_lower(path) : path;
            return std::ranges::any_of(pats, [&](const std::string& p) { return Finder::glob(p, at); });
        });
    };
    std::string out;
    for (const auto& [from, to] : moves) {
        if (from == to) continue;
        std::string a = from, b = to;
        if (!s.remote.empty()) {  // (another machine's: by its own paths there)
            if (!from.starts_with(s.remote + "/") || !to.starts_with(s.remote + "/")) continue;
            a.erase(0, s.remote.size()), b.erase(0, s.remote.size());
        } else if (from.find("://") != std::string::npos) {
            continue;
        }
        if (!s.root.empty() && !from.starts_with(s.root + "/") && !to.starts_with(s.root + "/")) continue;  // (another project's)
        // (Another machine is not asked which it is.)
        const bool folder = s.remote.empty() && fs_kind(will ? from : to) == 2;
        if (!wanted(a, folder) && (s.remote.empty() || !wanted(a, true))) continue;
        out += out.empty() ? R"({"files":[{"oldUri":)" : R"(,{"oldUri":)";
        json::quote(out, path_to_uri(a));
        out += R"(,"newUri":)";
        json::quote(out, path_to_uri(b));
        out += '}';
    }
    return out.empty() ? out : out + "]}";
}

size_t Lsp::files_moving(const Moves& moves, u64 tag) {
    size_t asked = 0;
    for (const std::unique_ptr<Server>& s : impl_->servers_) {
        const std::string params = moves_for(*s, moves, true);
        if (params.empty()) continue;
        const u32 id = impl_->next_id_++;
        send(*s->conn, R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":"workspace/willRenameFiles","params":)" + params + "}", id, kInMoving);
        ++impl_->sent_;
        impl_->moving_asked_[id] = {tag, s.get()};
        ++asked;
    }
    return asked;
}

std::vector<std::pair<u64, LspWorkspaceEdit>> Lsp::take_moving() { return std::exchange(impl_->moving_answers_, {}); }

void Lsp::files_moved(const Moves& moves) {
    for (const std::unique_ptr<Server>& s : impl_->servers_) {
        const std::string params = moves_for(*s, moves, false);
        if (params.empty()) continue;
        send(*s->conn, R"({"jsonrpc":"2.0","method":"workspace/didRenameFiles","params":)" + params + "}");
        ++impl_->sent_;
    }
}

void Lsp::resolve_completion(size_t i) {
    if (!front_ready() || i >= impl_->items_.size() || impl_->items_[i].resolve.empty()) return;
    Server* s = impl_->front_->server;
    cancel(s, &impl_->item_resolve_id_);
    const u32 id = impl_->next_id_++;
    send(*s->conn, R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":"completionItem/resolve","params":)" + impl_->items_[i].resolve + "}", id, kInItemResolve);
    ++impl_->sent_;
    impl_->items_[i].resolve.clear();
    impl_->item_resolve_id_ = id;
    impl_->item_resolve_at_ = i;
    impl_->item_resolve_serial_ = impl_->items_serial_;
}

void Lsp::execute(const LspAction& a) {
    if (!front_ready() || a.command.empty()) return;
    Server* s = a.server ? server_by_id(a.server) : impl_->front_->server;  // (the server that offered it)
    if (!s || !s->ready) return;
    const u32 id = impl_->next_id_++;
    send(*s->conn, R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":"workspace/executeCommand","params":)" + a.command + "}", id, kInIgnore);
    ++impl_->sent_;
    impl_->executing_.push_back(id);
}

int Lsp::notify_named(std::string_view name, const std::string& method, const std::string& params) {
    int n = 0;
    for (const std::unique_ptr<Server>& s : impl_->servers_) {
        if (s->name != name || !s->ready || !s->conn) continue;
        Conn::Out o;
        o.head = R"({"jsonrpc":"2.0","method":")" + method + R"(","params":)" + params + "}";
        queue(*s->conn, std::move(o));
        ++n;
    }
    return n;
}

void Lsp::start_commands(const std::vector<LspServer>& servers, const std::string& top) {
    std::string in = top;
#if !defined(_WIN32)
    if (char real[PATH_MAX]; !in.empty() && realpath(in.c_str(), real)) in = real;  // (the servers' projects are real paths)
#endif
    for (const std::unique_ptr<Server>& s : impl_->servers_) {
        if (!s->remote.empty()) continue;
        if (!in.empty() && s->root != in && !s->root.starts_with(in + "/")) continue;
        const auto it = std::ranges::find(servers, s->name, &LspServer::name);
        if (it == servers.end() || it->start_commands == s->start_commands) continue;
        s->start_commands = it->start_commands;  // (the file list known since it started, or another: told it now)
        if (s->ready) send_start(s.get());
    }
}

void Lsp::send_start(Server* s) {
    for (const std::string& c : s->start_commands) {
        const u32 id = impl_->next_id_++;
        send(*s->conn, R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":"workspace/executeCommand","params":)" + c + "}", id, kInIgnore);
        ++impl_->sent_;
        impl_->executing_.push_back(id);
    }
}

bool Lsp::run_command(const std::string& command, u32 server) {
    if (!front_ready()) return false;
    Server* s = server ? server_by_id(server) : impl_->front_->server;
    if (!s || !s->ready || !s->conn) return false;
    impl_->command_result_.clear();
    impl_->command_failed_ = false;
    ask_with(s, "workspace/executeCommand", command, kInCommand, &impl_->command_id_);
    return true;
}

bool Lsp::request_raw(u64 key, const std::string& method, const std::string& params, u64 tag) {
    Document* d = key ? doc_of(key) : impl_->front_;
    if (!d || !d->server || !d->server->ready || !d->server->conn) return false;
    const u32 id = impl_->next_id_++;
    std::string m = R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":)";
    json::quote(m, method);
    m += R"(,"params":)" + (params.empty() ? std::string("null") : params) + "}";
    send(*d->server->conn, std::move(m), id, kInRaw);
    ++impl_->sent_;
    impl_->raw_asked_[id] = {tag, d->server};
    return true;
}

std::string Lsp::uri_of(u64 key) const {
    const Document* d = key ? doc_of(key) : impl_->front_;
    return d ? d->uri : std::string();
}

std::vector<std::pair<std::string, u32>> Lsp::commands() const {
    std::vector<std::pair<std::string, u32>> out;
    if (!front_ready()) return out;
    for (const std::string& c : impl_->front_->server->caps.commands) out.push_back({c, impl_->front_->server->id});
    for (const std::unique_ptr<Document>& x : impl_->docs_)  // (and those of the servers beside it)
        if (x->primary == impl_->front_ && x->server->ready)
            for (const std::string& c : x->server->caps.commands) out.push_back({c, x->server->id});
    return out;
}

const std::string& Lsp::server_shown(u32 id) const {
    static const std::string none;
    const Server* s = server_by_id(id);
    return s ? s->shown : none;
}

bool Lsp::asking() const {
    if (impl_->complete_id_ || impl_->item_resolve_id_ || impl_->hover_id_ || impl_->sig_id_ || impl_->def_id_ || impl_->refs_id_ || impl_->prepare_id_ || impl_->rename_id_ || impl_->format_id_ || impl_->actions_id_ || impl_->resolve_id_ ||
        !impl_->actions_more_.empty() || impl_->command_id_ || !impl_->raw_asked_.empty() || !impl_->moving_asked_.empty() ||
        impl_->place_id_ || impl_->highlight_id_ || impl_->outline_id_ || impl_->found_id_ || impl_->switch_id_ || impl_->hier_id_ || impl_->link_id_ || !impl_->counting_.empty() || !impl_->executing_.empty() ||
        !impl_->applies_.empty() || impl_->unopened_)
        return true;
    for (const std::unique_ptr<Document>& d : impl_->docs_)
        if (d->hints_id || d->tokens_id || d->pull_id || d->lenses_id || !d->lens_resolving.empty()) return true;
    for (const std::unique_ptr<Server>& sv : impl_->servers_)
        if (sv->workspace_id) return true;
    return false;
}

bool Lsp::progressing() const {
    for (const std::unique_ptr<Server>& sv : impl_->servers_)
        if (!sv->progress.empty()) return true;
    return false;
}

bool Lsp::take_apply(LspWorkspaceEdit* edit, std::string* label) {
    if (impl_->applies_.empty()) return false;
    impl_->applying_ = std::move(impl_->applies_.front());
    impl_->applies_.erase(impl_->applies_.begin());
    *edit = std::move(impl_->applying_.edit);
    *label = impl_->applying_.label;
    return true;
}

// A server's question (window/showMessageRequest) answered: the action
// chosen (its title), or none (-1: put aside).
void Lsp::answer_message(u64 serial, int choice, const std::vector<std::string>& actions) {
    const auto it = std::ranges::find(impl_->asking_, serial, &Impl::Asking::serial);
    if (it == impl_->asking_.end()) return;
    std::string m = R"({"jsonrpc":"2.0","id":)" + it->id + R"(,"result":)";
    if (choice >= 0 && static_cast<size_t>(choice) < actions.size()) {
        m += R"({"title":)";
        json::quote(m, actions[static_cast<size_t>(choice)]);
        m += "}}";
    } else {
        m += "null}";
    }
    if (it->server->conn) send(*it->server->conn, std::move(m));
    ++impl_->sent_;
    impl_->asking_.erase(it);
}

void Lsp::answer_apply(bool applied) {
    Server* s = impl_->applying_.server;
    if (!s || impl_->applying_.id.empty()) return;
    send(*s->conn, R"({"jsonrpc":"2.0","id":)" + impl_->applying_.id + R"(,"result":{"applied":)" + (applied ? "true" : "false") + "}}");
    ++impl_->sent_;
    impl_->applying_ = Impl::Apply{};
}

u64 Lsp::hold_apply() {
    impl_->held_.emplace_back(++impl_->held_last_, std::exchange(impl_->applying_, Impl::Apply{}));
    return impl_->held_last_;
}

void Lsp::answer_held(u64 held, bool applied) {
    const auto it = std::ranges::find(impl_->held_, held, [](const auto& h) { return h.first; });
    if (it == impl_->held_.end()) return;
    Impl::Apply now = std::exchange(impl_->applying_, std::move(it->second));
    impl_->held_.erase(it);
    answer_apply(applied);
    impl_->applying_ = std::move(now);
}

void Lsp::pull_document(Document* d) {
    if (!d->opened || !d->server->ready || !d->server->caps.pull) return;
    if (d->pull_id) {  // one at a time: the next when this one is answered
        d->pull_again = true;
        return;
    }
    const u32 id = impl_->next_id_++;
    std::string m = R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":"textDocument/diagnostic","params":{"textDocument":{"uri":)";
    json::quote(m, d->uri);
    m += "}}}";
    send(*d->server->conn, std::move(m), id, kInPull, d->uri);
    ++impl_->sent_;
    d->pull_id = id;
    d->pull_version = d->version;
    d->pull_again = false;
}

void Lsp::pull_workspace(Server* s) {
    if (!s->ready || !s->caps.workspace_pull || s->workspace_id) return;
    const u32 id = impl_->next_id_++;
    send(*s->conn, R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":"workspace/diagnostic","params":{"previousResultIds":[]}})", id,
         kInWorkspacePull);
    ++impl_->sent_;
    s->workspace_id = id;
}

// A document's own, and its cells' (each on its server), for what is asked
// and given of a document rather than of a place in it.
template <class F>
void Lsp::each_of(u64 key, F&& f) const {
    if (const Cells* c = cells_of(key)) c->each(f);
    else if (Document* d = doc_of(key)) f(*d);
}
namespace {
bool up(const Lsp::Document& d) { return d.opened && d.server->ready; }
bool hinted(const Lsp::Document& d) { return up(d) && d.server->caps.hints; }
bool lensed(const Lsp::Document& d) { return up(d) && d.server->caps.lens; }
bool coloured(const Lsp::Document& d) { return up(d) && d.server->caps.tokens; }
}  // namespace

bool Lsp::can_hint(u64 key) const {
    bool any = false;
    each_of(key, [&](const Document& d) { any = any || hinted(d); });
    return any;
}

void Lsp::ask_hints(u64 key, u64 first_line, u64 last_line) {
    if (Cells* c = cells_of(key)) c->sync();
    each_of(key, [&](Document& d) {
        if (hinted(d) && (!d.cells || d.hints_stale || d.hints_first > first_line || d.hints_last < last_line)) ask_hints(&d, first_line, last_line);
    });
}

void Lsp::ask_hints(Document* d, u64 first_line, u64 last_line) {
    if (d->hints_id) return;  // (one at a time: once it is answered, the lines then on show are asked for if it did not cover them)
    const u32 id = impl_->next_id_++;
    const u64 lines = d->buf->line_count();
    last_line = std::min(last_line, lines - 1);
    std::string m = R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":"textDocument/inlayHint","params":{"textDocument":{"uri":)";
    json::quote(m, d->uri);
    m += R"(},"range":{"start":{"line":)" + std::to_string(first_line) + R"(,"character":0},"end":)";
    const u64 end = last_line + 1 < lines ? d->buf->line_start(last_line + 1) : d->buf->size();
    d->position_json(m, end);
    m += "}}}";
    send(*d->server->conn, std::move(m), id, kInHints);
    ++impl_->sent_;
    d->hints_id = id;
    d->hints_version = d->version;
    d->hints_first = first_line;
    d->hints_last = last_line;
    d->hints_stale = false;
}

const std::vector<InlayHint>* Lsp::hints(u64 key) const {
    if (Cells* c = cells_of(key)) {
        if (const u64 now = hints_generation(key); std::exchange(c->at.hints, now) != now) {
            c->merge(&c->hints, [](const Document& d) -> const std::vector<InlayHint>& { return d.hints; });
            std::ranges::stable_sort(c->hints, {}, &InlayHint::off);
        }
        return &c->hints;
    }
    const Document* d = doc_of(key);
    return d ? &d->hints : nullptr;
}

u64 Lsp::hints_generation(u64 key) const {
    const Cells* c = cells_of(key);
    u64 sum = c ? c->gone : 0;
    each_of(key, [&](const Document& d) { sum += d.hints_gen; });
    return sum;
}

u64 Lsp::hints_given(u64 key) const {
    const Cells* c = cells_of(key);
    u64 sum = c ? c->gone : 0;
    each_of(key, [&](const Document& d) { sum += d.hints_given; });
    return sum;
}

bool Lsp::hints_cover(u64 key, u64 first_line, u64 last_line) const {
    const Cells* c = cells_of(key);
    bool any = false, all = true;
    each_of(key, [&](const Document& d) {
        if (c && !hinted(d)) return;  // (of a note's, those that have any)
        any = true;
        all = all && !d.hints_stale && d.hints_first <= first_line && d.hints_last >= last_line;
    });
    return any && all;
}

bool Lsp::can_count(u64 key) const {
    bool any = false;
    each_of(key, [&](Document& d) { any = any || asked_doc(caps_references, &d); });
    return any;
}

std::string Lsp::counted_by(u64 key, u64 offset) const {
    Document* d = part_at(key, offset);
    if (d) d = asked_doc(caps_references, d);
    return d ? d->server->shown : std::string();
}

bool Lsp::asking_place() const { return impl_->hover_id_ || impl_->def_id_ || impl_->link_id_; }

bool Lsp::can_lens(u64 key) const {
    bool any = false;
    each_of(key, [&](const Document& d) { any = any || lensed(d); });
    return any;
}

void Lsp::ask_lenses(u64 key) {
    const Cells* c = cells_of(key);
    if (Cells* now = cells_of(key)) now->sync();
    each_of(key, [&](Document& d) {
        if (!lensed(d) || d.lenses_id || (c && !d.lenses_stale)) return;
        const u32 id = impl_->next_id_++;
        std::string m = R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":"textDocument/codeLens","params":{"textDocument":{"uri":)";
        json::quote(m, d.uri);
        m += "}}}";
        send(*d.server->conn, std::move(m), id, kInLenses);
        ++impl_->sent_;
        d.lenses_id = id;
        d.lenses_version = d.version;
        d.lenses_stale = false;
    });
}

bool Lsp::lenses_current(u64 key) const {
    const Cells* c = cells_of(key);
    bool any = false, all = true;
    each_of(key, [&](const Document& d) {
        if (c && !lensed(d)) return;
        any = true;
        all = all && (!d.lenses_stale || d.lenses_id);
    });
    return any && all;
}

const std::vector<CodeLens>* Lsp::lenses(u64 key) const {
    if (Cells* c = cells_of(key)) {
        if (const u64 now = lenses_generation(key); std::exchange(c->at.lenses, now) != now) c->merge_lenses();
        return &c->lenses;
    }
    const Document* d = doc_of(key);
    return d ? &d->lenses : nullptr;
}

u64 Lsp::lenses_generation(u64 key) const {
    const Cells* c = cells_of(key);
    u64 sum = c ? c->gone : 0;
    each_of(key, [&](const Document& d) { sum += d.lenses_gen; });
    return sum;
}

void Lsp::resolve_lens(u64 key, size_t i) {
    Document* d = doc_of(key);
    if (Cells* c = cells_of(key)) {
        if (!lenses(key) || i >= c->lens_of.size()) return;
        c->lenses[i].resolve.clear();
        d = c->lens_of[i].first, i = c->lens_of[i].second;
    }
    if (!d || !up(*d) || i >= d->lenses.size() || d->lenses[i].resolve.empty()) return;
    const u32 id = impl_->next_id_++;
    send(*d->server->conn, R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":"codeLens/resolve","params":)" + d->lenses[i].resolve + "}", id, kInLensResolve);
    ++impl_->sent_;
    d->lenses[i].resolve.clear();
    d->lens_resolving[id] = {i, d->lenses_given};
}

bool Lsp::runs_command(std::string_view name) const {
    return front_ready() && std::ranges::find(impl_->front_->server->caps.commands, name) != impl_->front_->server->caps.commands.end();
}

bool Lsp::can_tokens(u64 key) const {
    bool any = false;
    each_of(key, [&](const Document& d) { any = any || coloured(d); });
    return any;
}

void Lsp::ask_tokens(u64 key) {
    Cells* c = cells_of(key);
    if (c) c->sync();
    each_of(key, [&](Document& d) {
        if (coloured(d) && !(c && d.tokens_version == d.version)) ask_tokens(&d);
    });
}

void Lsp::ask_tokens(Document* d) {
    if (d->tokens_id) return;  // (the answer under way says what it says; the version check asks again after)
    const u32 id = impl_->next_id_++;
    const bool delta = d->server->caps.tokens_delta && !d->tokens_result.empty();
    std::string m = R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":"textDocument/semanticTokens/full)" + (delta ? "/delta" : "") +
                    R"(","params":{"textDocument":{"uri":)";
    json::quote(m, d->uri);
    m += "}";
    if (delta) {
        m += R"(,"previousResultId":)";
        json::quote(m, d->tokens_result);
    }
    m += "}}";
    Lsp::Conn::Out o;
    o.head = std::move(m);
    o.id = id;
    o.kind = kInTokens;
    o.about = d->uri;
    o.against = std::make_shared<const std::string>(d->cells ? d->code : d->buf->text(0, d->buf->size()));  // (a copy, quick beside decoding: that is the worker's)
    queue(*d->server->conn, std::move(o));
    ++impl_->sent_;
    d->tokens_id = id;
    d->tokens_version = d->version;
}

const std::vector<SemanticToken>* Lsp::tokens(u64 key) const {
    if (Cells* c = cells_of(key)) {
        if (const u64 now = tokens_generation(key); std::exchange(c->at.tokens, now) != now) c->merge_tokens();
        return &c->tokens;
    }
    const Document* d = doc_of(key);
    return d ? &d->tokens : nullptr;
}

u64 Lsp::tokens_generation(u64 key) const {
    const Cells* c = cells_of(key);
    u64 sum = c ? c->gone : 0;
    each_of(key, [&](const Document& d) { sum += d.tokens_gen; });
    return sum;
}

bool Lsp::tokens_current(u64 key) const {
    Cells* c = cells_of(key);
    if (c) c->sync();
    bool any = false, all = true;
    each_of(key, [&](const Document& d) {
        if (c && !coloured(d)) return;
        any = true;
        all = all && d.tokens_version == d.version;
    });
    return any && all;
}

const std::vector<std::string>* Lsp::token_types(u64 key) const {
    if (Cells* c = cells_of(key)) return tokens(key), &c->token_types;
    const Document* d = doc_of(key);
    return d ? &d->server->caps.token_types : nullptr;
}

const std::vector<std::string>* Lsp::token_modifiers(u64 key) const {
    if (Cells* c = cells_of(key)) return tokens(key), &c->token_mods;
    const Document* d = doc_of(key);
    return d ? &d->server->caps.token_mods : nullptr;
}

// ---------------------------------------------------------------- taking in answers

// (none_there: no server for its language can be had on its machine (none is
// installed, or there is no connection), and none of them is tried there
// again until its connection is made again.)
void Lsp::server_gone(Server* s, const std::string& why, bool none_there) {
    if (!why.empty()) impl_->message_ = "language server: " + why;
    if (s->remote.empty() && !none_there) {  // (this machine's: not tried again for its project, which another may need it for)
        Down* d = down_at(s->name, s->remote, s->root);
        if (!d) {
            impl_->down_.push_back({});
            d = &impl_->down_.back();
        }
        d->name = s->name, d->shown = s->shown, d->root = s->root, d->why = why;
        d->crashed = d->held = d->due = false;
        d->at.clear(), d->keys.clear();
    } else {
        impl_->failed_.push_back(s->shown);
        if (none_there)
            for (const std::string& name : s->candidates) impl_->failed_.push_back(name + s->shown.substr(s->name.size()));  // (shown is the name and "@host")
    }
    // (Nobody is left to say goodbye to.)
    for (const std::unique_ptr<Document>& d : impl_->docs_)
        if (d->server == s) d->opened = false;
    stop_server(s, false);
}

Lsp::Down* Lsp::down_at(const std::string& name, const std::string& remote, const std::string& root) {
    for (Down& d : impl_->down_)
        if (d.name == name && d.remote == remote && d.root == root) return &d;
    return nullptr;
}


// A server that was up stopped by itself (it crashed, or ran out of
// memory): its documents wait a moment and go to it started again, as
// VS Code does, up to kRestarts times in kRestartWindowNs; then it is held
// back, for its project only, until restarted by hand.
void Lsp::server_crashed(Server* s, const std::string& why) {
    impl_->message_ = "language server: " + why;
    Down* d = down_at(s->name, s->remote, s->root);
    if (!d || !d->crashed) {
        if (!d) {
            impl_->down_.push_back({});
            d = &impl_->down_.back();
        }
        *d = {};
        d->name = s->name, d->shown = s->shown, d->remote = s->remote, d->root = s->root;
        d->crashed = true;
    }
    const u64 now = now_ns();
    d->why = why;
    std::erase_if(d->at, [&](u64 t) { return now - t > kRestartWindowNs; });
    d->at.push_back(now);
    d->held = d->at.size() >= static_cast<size_t>(kRestarts);
    d->retry_ns = d->held ? 0 : now + (500'000'000ull << (d->at.size() - 1));
    d->due = false;
    d->keys.clear();
    d->beside = false;
    for (const std::unique_ptr<Document>& x : impl_->docs_)
        if (x->server == s) {
            if (x->primary) d->beside = true;
            if (std::ranges::find(d->keys, x->key) == d->keys.end()) d->keys.push_back(x->key);
        }
    impl_->crashed_.push_back(*d);
    ++impl_->state_gen_;
    if (!d->beside)  // (a file's own: the file has none until it is back. One beside it: the file keeps its own meanwhile)
        for (const std::unique_ptr<Document>& x : impl_->docs_)
            if (x->server == s) (x->cells ? x->cells->parked[x->language] : impl_->parked_[x->key]) = down_key(*d);
    for (const std::unique_ptr<Document>& x : impl_->docs_)
        if (x->server == s) x->opened = false;
    stop_server(s, false);
}

const Lsp::Down* Lsp::down_of(u64 key) const {
    auto standing = [&](const std::string& down) -> const Down* {
        for (const Down& d : impl_->down_)
            if (down_key(d) == down) return !d.crashed || d.held || !d.due ? &d : nullptr;
        return nullptr;
    };
    if (const Cells* c = cells_of(key)) {  // (the cell's at the cursor)
        const auto it = c->parked.find(cell_language(key, c->ed->cursor()));
        if (it != c->parked.end()) return standing(it->second);
    }
    const auto it = impl_->parked_.find(key);
    return it == impl_->parked_.end() ? nullptr : standing(it->second);
}

std::string Lsp::restart(u64 key) {
    std::string name, remote, root, shown;
    const Down* here = cells_of(key) ? down_of(key) : nullptr;  // (a cell's server that went, the note being on others)
    if (const Document* d = here ? nullptr : doc_of(key)) {
        name = d->server->name, remote = d->server->remote, root = d->server->root, shown = d->server->shown;
    } else if (const Down* w = down_of(key)) {
        name = w->name, remote = w->remote, root = w->root, shown = w->shown;
    } else {
        return {};
    }
    std::erase_if(impl_->down_, [&](const Down& d) { return d.name == name && d.remote == remote && d.root == root; });
    std::erase_if(impl_->failed_, [&](const std::string& f) { return f == shown; });
    for (size_t i = impl_->servers_.size(); i-- > 0;)
        if (impl_->servers_[i]->name == name && impl_->servers_[i]->remote == remote && impl_->servers_[i]->root == root) stop_server(impl_->servers_[i].get(), true);
    impl_->parked_.clear();  // (each offered a server again: open() parks those still without)
    for (const std::unique_ptr<Cells>& c : impl_->cells_) c->parked.clear();
    ++impl_->state_gen_;
    return shown;
}

bool Lsp::restart_server(const std::string& shown, const std::string& root) {
    bool any = std::erase_if(impl_->down_, [&](const Down& d) { return d.shown == shown && d.root == root; }) > 0;
    for (size_t i = impl_->servers_.size(); i-- > 0;)
        if (impl_->servers_[i]->shown == shown && impl_->servers_[i]->root == root) stop_server(impl_->servers_[i].get(), true), any = true;
    impl_->parked_.clear();
    for (const std::unique_ptr<Cells>& c : impl_->cells_) c->parked.clear();
    ++impl_->state_gen_;
    return any;
}

// Whether nothing but blank lines and comments follow `at` in its cell of
// a notebook's script (whose next cell starts at a "# %%" line).
static bool ends_cell(const Buffer& b, u64 at) {
    for (u64 line = b.line_of(at), n = 0; line < b.line_count() && n < 4096; ++line, ++n) {
        const u64 from = n ? b.line_start(line) : at, to = line + 1 < b.line_count() ? b.line_start(line + 1) : b.size();
        const std::string text = b.text(from, to - from);
        const size_t c = text.find_first_not_of(" \t\r\n");
        if (c == std::string::npos) continue;
        if (n && text.compare(c, 4, "# %%") == 0) return true;
        if (text[c] != '#') return false;
    }
    return true;
}

// (Into the file's own document's list, in place of what this server said
// before: each of a file's servers says its own.)
static void convert_diags(Lsp::Document& from, std::vector<RawDiag>& raw, bool utf16) {
    from.diags_version = from.version;
    Lsp::Document& d = from.primary ? *from.primary : from;
    const u32 id = from.server->id;
    std::erase_if(d.diags, [&](const Diagnostic& x) { return x.from == id; });
    d.diags.reserve(d.diags.size() + raw.size());
    const bool notebook = d.path.ends_with(".ipynb");
    for (RawDiag& r : raw) {
        Diagnostic x;
        const RawRange at = from.home(r.r);
        x.start = Lsp::offset_at(*d.buf, at.l0, at.c0, utf16);
        x.end = std::max(x.start, Lsp::offset_at(*d.buf, at.l1, at.c1, utf16));
        // (A notebook's cell shows the value it ends with: the server, which
        // sees the script of the cells, calls that value unused. basedpyright's
        // code for it, and Ruff's.)
        if (notebook && (r.code == "reportUnusedExpression" || r.code == "reportUnusedCallResult" || r.code == "B018") && ends_cell(*d.buf, x.end)) continue;
        x.severity = r.severity;
        x.fixes = r.fixes;
        x.message = std::move(r.message);
        x.source = std::move(r.source);
        x.code = std::move(r.code);
        x.raw = std::move(r.raw);
        x.related = std::move(r.related);
        x.tags = r.tags;
        x.href = std::move(r.href);
        x.from = id;
        // (The same said twice at one place by a server: once. Two servers'
        // are both kept, each with its own fixes.)
        if (std::ranges::any_of(d.diags, [&](const Diagnostic& y) { return y.from == id && y.start == x.start && y.end == x.end && y.severity == x.severity && y.message == x.message; })) continue;
        d.diags.push_back(std::move(x));
    }
    std::stable_sort(d.diags.begin(), d.diags.end(), [](const Diagnostic& a, const Diagnostic& b) { return a.start < b.start; });
}

// What a server says of a note's cells as files of its own, as places in
// the note: the paths, lines and columns of a message that names files.
// (Those of the document it was asked about are put right where they
// become byte offsets: Document::home.)
void Lsp::Impl::home(In& m) const {
    auto cells_of = [&](u64 key) -> const Cells* {
        const auto it = std::ranges::find(cells_, key, [](const std::unique_ptr<Cells>& c) { return c->key; });
        return it == cells_.end() ? nullptr : it->get();
    };
    auto file = [&](const std::string& path) -> const CellFile* {
        const auto it = cell_files_.find(path);
        return it == cell_files_.end() ? nullptr : &it->second;
    };
    auto range = [&](const CellFile& f, RawRange* r) {
        if (const Cells* c = cells_of(f.key)) cells_range(c->cells, f.language, &r->l0, &r->c0, &r->l1, &r->c1);
    };
    auto place = [&](std::string* path, u32* line, u32* character) {
        const CellFile* f = path->empty() ? nullptr : file(*path);
        if (!f) return;
        RawRange r{*line, *character, *line, *character};
        range(*f, &r);
        *path = f->note, *line = r.l0, *character = r.c0;
    };
    auto edit = [&](LspWorkspaceEdit* e) {
        std::vector<LspFileEdit> files;
        for (LspFileEdit& x : e->files) {
            const CellFile* f = file(x.path);
            if (!f) {
                files.push_back(std::move(x));
                continue;
            }
            const Cells* c = cells_of(f->key);
            std::vector<LspTextEdit> made;
            for (LspTextEdit& t : x.edits) {
                const CellEdit did = !c ? CellEdit::kOutside
                                        : cells_edit(c->cells, f->language, static_cast<u32>(c->ed->buf.line_count()), [&](u32 line, u32 bytes) { return c->lead(line, bytes); }, &t);
                if (did == CellEdit::kMade) made.push_back(std::move(t));
                else if (did == CellEdit::kOutside && e->unsupported.empty()) e->unsupported = c ? "a change across several cells" : "a change to a note that is closed";
            }
            // (The note may have cells of two languages this server has: one file's edits.)
            const auto had = std::ranges::find(files, f->note, &LspFileEdit::path);
            if (had != files.end()) had->edits.insert(had->edits.end(), std::make_move_iterator(made.begin()), std::make_move_iterator(made.end()));
            else if (!made.empty()) files.push_back({f->note, std::move(made)});
        }
        e->files = std::move(files);
        if (std::erase_if(e->ops, [&](const LspFileOp& o) { return file(o.path) || file(o.to); }) && e->unsupported.empty()) e->unsupported = "a cell moved to a file";
    };
    place(&m.loc.path, &m.loc.line, &m.loc.character);
    for (size_t i = 0; i < m.places.size(); ++i) {
        LspPlace& p = m.places[i];
        const CellFile* f = file(p.path);
        if (!f) continue;
        RawRange r = i < m.ranges.size() ? m.ranges[i] : RawRange{p.line, p.col, p.line, p.end_col};
        range(*f, &r);
        p.path = f->note, p.line = r.l0, p.col = r.c0, p.end_col = r.c1;
        if (i < m.ranges.size()) m.ranges[i] = r;
    }
    for (LspHierItem& h : m.hier) place(&h.at.path, &h.at.line, &h.at.character);
    for (LspSymbol& y : m.symbols) place(&y.path, &y.line, &y.character);
    for (RawLink& l : m.links) place(&l.at.path, &l.at.line, &l.at.character);
    for (RawDiag& d : m.diags)
        for (DiagRelated& x : d.related) place(&x.path, &x.line, &x.col);
    edit(&m.wedit);
    for (LspAction& a : m.actions) edit(&a.edit);
    if (m.kind == kInShowDocument) place(&m.text, &m.range.l0, &m.range.c0);
    if (m.kind == kInSwitch && file(m.text)) m.text.clear();
}

u32 Lsp::poll() {
    if (!impl_->inbox_->any.load(std::memory_order_acquire) && impl_->applies_.empty()) {
        flush_opens();
        return std::exchange(impl_->unanswered_, 0);
    }
    std::vector<In> in;
    {
        std::lock_guard lock(impl_->inbox_->mu);
        in.swap(impl_->inbox_->in);
        impl_->inbox_->any.store(false, std::memory_order_relaxed);
    }
    u32 news = 0;
    settle();
    for (const std::unique_ptr<Cells>& c : impl_->cells_) c->sync();  // (what an answer is about is the text its version says)
    for (In& m : in) {
        if (!impl_->cell_files_.empty()) impl_->home(m);
        Server* s = nullptr;
        for (const std::unique_ptr<Server>& x : impl_->servers_)
            if (x->id == m.server) s = x.get();
        if (!s) continue;  // (one that has been stopped: what it says is for nobody)
        auto doc_by_path = [&](const std::string& path) -> Document* {
            for (const std::unique_ptr<Document>& d : impl_->docs_)
                if (d->server == s && d->path == path) return d.get();
            return nullptr;
        };
        // (Answers about the document in front: from its own server, or one beside it a question went to.)
        bool front_asked = impl_->front_ && impl_->front_->server == s;
        if (impl_->front_ && !front_asked)
            for (const std::unique_ptr<Document>& x : impl_->docs_) front_asked = front_asked || (x->primary == impl_->front_ && x->server == s);
        switch (m.kind) {
            case kInReady: {
                s->caps = std::move(m.caps);
                s->ready = true;
                s->index = s->caps.index;
                if (!m.text.empty()) {  // another machine's: which server it turned out to be, and its project's folder there
                    const size_t a = m.text.find('\n'), b = m.text.find('\n', a + 1);
                    s->shown = m.text.substr(0, a);
                    s->name = m.text.substr(a + 1, b - a - 1);
                    s->root = m.text.substr(b + 1);
                }
                if (s->python && impl_->python_source_) {
                    if (!s->remote.empty())
                        if (const std::string p = impl_->python_source_(s->root); !p.empty()) s->python_path = p;
                    if (s->python_path != s->python_sent) send_python(s);
                }
                if (s->caps.workspace_pull) pull_workspace(s);
                send_start(s);  // (blit's own calls for it: slang-server's file list)
                impl_->unopened_ = true;  // (its documents go to it below)
                ++impl_->state_gen_;
                news |= kState;
                break;
            }
            case kInFailed:
            case kInStopped:
                for (auto it = impl_->moving_asked_.begin(); it != impl_->moving_asked_.end();) {  // (what it was asked has no answer)
                    if (it->second.second != s) {
                        ++it;
                        continue;
                    }
                    impl_->moving_answers_.emplace_back(it->second.first, LspWorkspaceEdit{});
                    it = impl_->moving_asked_.erase(it);
                    news |= kMoving;
                }
                if (m.missing && m.kind == kInFailed && !s->remote.empty()) impl_->missing_.push_back({s->language, at_host(s->remote).substr(1), s->candidates});
                // (One that was up and went by itself is started again; one
                // whose connection dropped comes back with it.)
                if (m.kind == kInStopped && s->ready && !m.text.empty()) server_crashed(s, m.text);
                else server_gone(s, m.text, m.flag && m.kind == kInFailed);
                news |= kState | kDiagnostics;
                break;
            case kInDiagnostics: {
                Document* d = doc_by_path(m.text);
                if (!d && impl_->cell_files_.contains(m.text)) break;  // (cells no longer open: they are in no file)
                if (d) {
                    if (m.version >= 0 && m.version != d->version) break;
                    convert_diags(*d, m.diags, s->caps.utf16);
                } else if (m.diags.empty()) {
                    if (!s->closed.erase(m.text)) break;
                } else {
                    std::vector<ProblemFile::Item>& items = s->closed[m.text];
                    items.clear();
                    for (RawDiag& r : m.diags) items.push_back({r.r.l0, r.r.c0, r.severity, ~0ull, std::move(r.message), std::move(r.related), r.source.empty() ? s->name : std::move(r.source)});
                }
                ++impl_->diags_gen_;
                ++impl_->problems_gen_;
                news |= kDiagnostics;
                break;
            }
            case kInPull: {
                Document* d = nullptr;
                for (const std::unique_ptr<Document>& x : impl_->docs_)
                    if (x->server == s && x->pull_id == m.id) d = x.get();
                if (!d) break;
                d->pull_id = 0;
                if (m.flag && d->pull_version == d->version) {
                    convert_diags(*d, m.diags, s->caps.utf16);
                    ++impl_->diags_gen_;
                    ++impl_->problems_gen_;
                    news |= kDiagnostics;
                }
                if (d->pull_again || d->pull_version != d->version) pull_document(d);
                break;
            }
            case kInWorkspacePull:
                if (s->workspace_id == m.id) s->workspace_id = 0;
                break;
            case kInIgnore:
                std::erase(impl_->executing_, m.id);
                break;
            case kInShowMessage: {
                // Said once a distinct text a server (a question each time it is asked).
                std::string text = m.message;
                while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.pop_back();
                if (text.size() > 600) text.resize(600);
                if (!m.flag && !s->said.insert(text).second) break;
                if (!m.flag && s->said.size() > 200) s->said.clear();
                ServerMessage x;
                x.server = s->shown;
                x.type = static_cast<u8>(m.id);
                x.text = std::move(text);
                for (LspAction& a : m.actions) x.actions.push_back(std::move(a.title));
                if (m.flag) {
                    x.serial = ++impl_->message_serial_;
                    impl_->asking_.push_back({x.serial, s, std::move(m.text)});
                }
                impl_->server_messages_.push_back(std::move(x));
                news |= kState;
                break;
            }
            case kInShowDocument:
                impl_->show_ = {};
                impl_->show_.path = m.text.empty() ? m.message : m.text;
                impl_->show_.line = m.flag ? m.range.l0 : 0;
                impl_->show_.character = m.flag ? m.range.c0 : 0;
                impl_->show_utf16_ = s->caps.utf16;
                impl_->show_at_ = m.flag;
                impl_->show_external_ = m.text.empty();
                news |= kShow;
                break;
            case kInRaw: {
                const auto it = impl_->raw_asked_.find(m.id);
                if (it == impl_->raw_asked_.end()) break;
                impl_->raw_answers_.push_back({it->second.tag, m.flag, std::move(m.text)});
                impl_->raw_asked_.erase(it);
                news |= kRaw;
                break;
            }
            case kInMoving: {
                const auto it = impl_->moving_asked_.find(m.id);
                if (it == impl_->moving_asked_.end()) break;
                impl_->moving_answers_.emplace_back(it->second.first, std::move(m.wedit));
                impl_->moving_asked_.erase(it);
                news |= kMoving;
                break;
            }
            case kInCommand:
                if (m.id != impl_->command_id_) break;
                impl_->command_id_ = 0;
                impl_->command_result_ = std::move(m.text);
                impl_->command_failed_ = m.flag;
                news |= kCommand;
                break;
            case kInCompletion: {
                if (m.id != impl_->complete_id_ || !front_asked) break;
                impl_->complete_id_ = 0;
                // Positions in the answer are about the text as it was when
                // the question was asked. Typing has usually gone on since,
                // further along the line; everything before the first such
                // change is where it was, and only that much is trusted.
                // (A list of thousands is thousands of strings to free: that
                // is done on a thread of its own, not on the one that draws.)
                if (impl_->items_.size() > 2000) std::thread([gone = std::move(impl_->items_)] {}).detach();
                impl_->items_.clear();
                ++impl_->items_serial_;
                impl_->items_.reserve(m.items.size());
                // Nearly every item replaces the same word, so the position
                // worked out for one is usually the next one's too.
                u32 last_line = ~0u, last_col = ~0u;
                u64 last_from = 0;
                const Buffer& b = *impl_->front_->buf;
                for (RawItem& r : m.items) {
                    CompletionItem& it = r.item;
                    if (r.has_range) {
                        r.range = impl_->front_->home(r.range);
                        if (r.range.l0 != last_line || r.range.c0 != last_col) {
                            last_line = r.range.l0;
                            last_col = r.range.c0;
                            last_from = offset_at(b, last_line, last_col, s->caps.utf16);
                        }
                        if (last_from <= impl_->complete_first_edit_) it.replace_from = last_from;
                        // (Its range going on past where it was asked, on that
                        // line: those bytes go too, counted from the end of
                        // what has been typed since, which they follow.)
                        if (r.whole_range && it.replace_from != ~0ull && r.range.l1 == r.range.l0 && impl_->complete_typed_ != ~0ull && impl_->complete_typed_ <= b.size()) {
                            const u64 asked_line = b.line_of(impl_->complete_at_);
                            const std::string typed = b.text(impl_->complete_at_, impl_->complete_typed_ - impl_->complete_at_);
                            if (asked_line == r.range.l1 && typed.find('\n') == std::string::npos) {
                                const u32 more = s->caps.utf16 ? utf16_units(typed) : static_cast<u32>(typed.size());
                                const u64 end = offset_at(b, r.range.l1, r.range.c1 + more, s->caps.utf16);
                                if (end > impl_->complete_typed_ && end - impl_->complete_typed_ < 4096) it.replace_tail = static_cast<u32>(end - impl_->complete_typed_);
                            }
                        }
                    }
                    for (RawItem::Extra& x : r.extra) {
                        LspTextEdit e{x.r.l0, x.r.c0, x.r.l1, x.r.c1, std::move(x.text)};
                        if (!impl_->front_->edit_home(&e)) continue;
                        const u64 a = offset_at(b, e.l0, e.c0, s->caps.utf16), z = offset_at(b, e.l1, e.c1, s->caps.utf16);
                        if (a <= z && z <= impl_->complete_first_edit_) it.extra.push_back({a, z, std::move(e.text)});
                    }
                    impl_->items_.push_back(std::move(it));
                }
                impl_->items_incomplete_ = m.incomplete;
                news |= kCompletion;
                break;
            }
            case kInHover:
                if (m.id != impl_->hover_id_ || !front_asked) break;
                impl_->hover_id_ = 0;
                impl_->hover_lines_ = std::move(m.lines);
                impl_->hover_markdown_ = std::move(m.text);
                news |= kHover;
                break;
            case kInSignature: {
                if (m.id != impl_->sig_id_ || !front_asked) break;
                impl_->sig_id_ = 0;
                // (The same overloads as before, one of them gone to: that
                // one still, whatever the server took for the best.)
                const bool same = !impl_->sigs_.empty() && impl_->sigs_.size() == m.sigs.size() &&
                                  std::ranges::equal(impl_->sigs_, m.sigs, [](const SignatureInfo& x, const SignatureInfo& y) { return x.label == y.label; });
                const u32 chosen = impl_->sig_.index;
                impl_->sigs_ = std::move(m.sigs);
                impl_->sig_ = std::move(m.sig);
                if (same && impl_->sig_chosen_ && chosen < impl_->sigs_.size()) impl_->sig_ = impl_->sigs_[chosen];
                if (!same) impl_->sig_chosen_ = false;
                impl_->sig_raw_ = std::move(m.text);
                impl_->sig_param_ = m.flag ? m.version : -1;
                news |= kSignature;
                break;
            }
            case kInDefinition:
            case kInReferences:
            case kInPlaces: {
                const bool refs = m.kind == kInReferences, defs = m.kind == kInDefinition;
                u32& id = defs ? impl_->def_id_ : refs ? impl_->refs_id_ : impl_->place_id_;
                if (m.id != id || !front_asked) break;
                id = 0;
                if (defs) impl_->def_ = std::move(m.loc);
                std::vector<LspPlace>& list = defs ? impl_->def_places_ : refs ? impl_->refs_ : impl_->places_;
                list = std::move(m.places);
                // Lines in files that are open come from their tabs, as they are now.
                for (size_t i = 0; i < list.size() && i < m.ranges.size(); ++i) {
                    LspPlace& p = list[i];
                    const RawRange& r = m.ranges[i];
                    const Document* d = nullptr;
                    for (const std::unique_ptr<Document>& x : impl_->docs_)
                        if (x->server == s && x->shown() == p.path) d = x.get();
                    if (!d || p.line >= d->buf->line_count()) continue;
                    const u64 ls = d->buf->line_start(p.line);
                    const u64 le = p.line + 1 < d->buf->line_count() ? d->buf->line_start(p.line + 1) - 1 : d->buf->size();
                    std::string line = d->buf->text(ls, std::min<u64>(le - ls, 4096));
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    p.col = static_cast<u32>(column_in(line, r.c0, s->caps.utf16));
                    p.end_col = r.l1 == r.l0 ? static_cast<u32>(column_in(line, r.c1, s->caps.utf16)) : static_cast<u32>(line.size());
                    p.utf16 = false;
                    if (line.size() > 400) line.resize(400);
                    p.text = std::move(line);
                }
                news |= defs ? kDefinition : refs ? kReferences : kPlaces;
                break;
            }
            case kInInspHover:
            case kInInspDef:
            case kInInspDecl:
            case kInInspType:
            case kInInspRefs:
            case kInInspImpls:
            case kInInspCallPrep:
            case kInInspTypePrep:
            case kInInspCallers:
            case kInInspCallees:
            case kInInspSupers:
            case kInInspSubs:
            case kInInspHighlight:
            case kInInspExpand: {
                const auto it = std::ranges::find(impl_->insp_ids_, m.id);
                if (it == impl_->insp_ids_.end()) break;
                impl_->insp_ids_.erase(it);
                if (impl_->insp_.waiting) --impl_->insp_.waiting;
                ++impl_->insp_.serial;
                if (m.kind == kInInspHover) impl_->insp_.hover = std::move(m.lines), impl_->insp_.markdown = std::move(m.text);
                else if (m.kind == kInInspDef) impl_->insp_.def = std::move(m.loc);
                else if (m.kind == kInInspDecl) impl_->insp_.decl = std::move(m.loc);
                else if (m.kind == kInInspType) impl_->insp_.type = std::move(m.loc);
                else if (m.kind == kInInspRefs) {
                    impl_->insp_.refs = std::max<i64>(0, m.version);
                    for (LspHierItem& h : m.hier) impl_->insp_.ref_at.push_back(std::move(h.at));
                } else if (m.kind == kInInspImpls) impl_->insp_.impls = std::max<i64>(0, m.version);
                else if (m.kind == kInInspExpand) impl_->insp_.expansion = std::move(m.text);
                else if (m.kind == kInInspHighlight) impl_->insp_.mentions = static_cast<i32>(m.counts[1]), impl_->insp_.reads = static_cast<i32>(m.counts[2]), impl_->insp_.writes = static_cast<i32>(m.counts[3]);
                else if (m.kind == kInInspCallPrep || m.kind == kInInspTypePrep) {
                    // (The item at the name: what comes in and goes out of it asked next, of the same server.)
                    const bool types = m.kind == kInInspTypePrep;
                    if (types) impl_->insp_.types_known = true;
                    else impl_->insp_.calls_known = true;
                    Document* d = asked_doc(types ? caps_types : caps_calls);
                    if (!m.hier.empty() && d && d->server && d->server->conn) {
                        const std::string params = "{\"item\":" + m.hier.front().raw + "}";
                        for (const auto& [method, kind] : types ? std::initializer_list<std::pair<const char*, u8>>{{"typeHierarchy/supertypes", kInInspSupers}, {"typeHierarchy/subtypes", kInInspSubs}}
                                                                : std::initializer_list<std::pair<const char*, u8>>{{"callHierarchy/incomingCalls", kInInspCallers}, {"callHierarchy/outgoingCalls", kInInspCallees}}) {
                            u32 id = 0;  // (one of several under way: none cancelled for another)
                            ask_with(d->server, method, params, kind, &id);
                            impl_->insp_ids_.push_back(id);
                            ++impl_->insp_.waiting;
                        }
                    }
                } else if (m.kind == kInInspCallers) impl_->insp_.callers = std::move(m.hier);
                else if (m.kind == kInInspCallees) impl_->insp_.callees = std::move(m.hier);
                else if (m.kind == kInInspSupers) impl_->insp_.supertypes = std::move(m.hier);
                else if (m.kind == kInInspSubs) impl_->insp_.subtypes = std::move(m.hier);
                news |= kInspect;
                break;
            }
            case kInCount:
                if (const auto it = impl_->counting_.find(m.id); it != impl_->counting_.end()) {
                    RefCount r = it->second.r;
                    r.count = static_cast<u32>(std::max<i64>(0, m.version));
                    impl_->counting_.erase(it);
                    impl_->counts_.push_back(r);
                    news |= kCounts;
                }
                break;
            case kInHierarchy:
                if (m.id != impl_->hier_id_) break;
                impl_->hier_id_ = 0;
                impl_->hier_ = std::move(m.hier);
                news |= kHierarchy;
                break;
            case kInHighlight: {
                if (m.id != impl_->highlight_id_ || !front_asked || impl_->front_ != impl_->highlight_doc_) break;
                impl_->highlight_id_ = 0;
                impl_->highlights_.clear();
                for (size_t i = 0; i < m.ranges.size(); ++i) {
                    const RawRange r = impl_->front_->home(m.ranges[i]);
                    const u64 a = offset_at(*impl_->front_->buf, r.l0, r.c0, s->caps.utf16), b = offset_at(*impl_->front_->buf, r.l1, r.c1, s->caps.utf16);
                    if (b > a) impl_->highlights_.push_back({a, b, m.use_kinds[i]});
                }
                news |= kHighlights;
                break;
            }
            case kInLinks:
            case kInLinkResolve: {
                if (m.id != impl_->link_id_ || !front_asked) break;
                impl_->link_id_ = 0;
                impl_->link_ = {};
                news |= kLink;
                if (impl_->link_version_ != impl_->front_->version) break;  // (about a text that has changed since: no link said)
                const RawLink* hit = nullptr;
                if (m.kind == kInLinkResolve) {
                    if (!m.links.empty()) hit = &m.links[0];
                } else {
                    // (The narrowest one there, should they nest.)
                    u64 width = ~0ull;
                    for (const RawLink& r : m.links) {
                        const RawRange on = impl_->front_->home(r.r);
                        const u64 lo = offset_at(*impl_->front_->buf, on.l0, on.c0, s->caps.utf16), hi = offset_at(*impl_->front_->buf, on.l1, on.c1, s->caps.utf16);
                        if (lo <= impl_->link_at_ && impl_->link_at_ < hi && hi - lo < width) hit = &r, width = hi - lo;
                    }
                    if (hit && hit->url.empty() && !hit->at.valid() && !hit->resolve.empty()) {  // (its target still to be filled in: asked for)
                        ask_with(s, "documentLink/resolve", hit->resolve, kInLinkResolve, &impl_->link_id_);
                        news &= ~kLink;  // (the answer is the resolved one's)
                        break;
                    }
                }
                if (hit) {
                    impl_->link_.found = true;
                    impl_->link_.url = hit->url;
                    impl_->link_.at = hit->at;
                    impl_->link_.line = hit->line;
                }
                break;
            }
            case kInOutline: {
                if (m.id != impl_->outline_id_ || !front_asked || impl_->front_ != impl_->outline_doc_) break;
                impl_->outline_id_ = 0;
                impl_->outline_ = std::move(m.symbols);
                for (LspSymbol& y : impl_->outline_) {
                    const RawRange at = impl_->front_->home({y.line, y.character, y.line, y.character});
                    y.line = at.l0, y.character = at.c0;
                    y.offset = offset_at(*impl_->front_->buf, y.line, y.character, s->caps.utf16);
                }
                news |= kOutline;
                break;
            }
            case kInSymbols: {
                const auto it = std::ranges::find(impl_->found_more_, m.id, &std::pair<u32, Server*>::first);
                if (it == impl_->found_more_.end()) break;
                impl_->found_more_.erase(it);
                impl_->found_id_ = impl_->found_more_.empty() ? 0 : impl_->found_more_.front().first;
                // (The first answer to this query replaces the list; the
                // others' are added to it, but those already in it.)
                if (impl_->found_parts_++ == 0) impl_->found_.clear();
                for (LspSymbol& y : m.symbols)
                    if (std::ranges::none_of(impl_->found_, [&](const LspSymbol& z) { return z.name == y.name && z.path == y.path && z.line == y.line; }))
                        impl_->found_.push_back(std::move(y));
                impl_->found_query_ = impl_->found_asked_;
                news |= kSymbols;
                break;
            }
            case kInSwitch:
                if (m.id != impl_->switch_id_ || !front_asked) break;
                impl_->switch_id_ = 0;
                impl_->switch_ = std::move(m.text);
                news |= kSwitch;
                break;
            case kInPrepareRename: {
                if (m.id != impl_->prepare_id_ || !front_asked) break;
                impl_->prepare_id_ = 0;
                if (m.flag) {
                    impl_->rename_lo_ = impl_->rename_hi_ = impl_->rename_at_;
                    impl_->rename_text_.clear();
                    impl_->rename_error_ = m.text;
                } else if (m.version == 0) {
                    if (m.range.l0 || m.range.c0 || m.range.l1 || m.range.c1 || impl_->rename_text_.empty()) {
                        word_around(*impl_->front_->buf, impl_->rename_at_, &impl_->rename_lo_, &impl_->rename_hi_);
                        impl_->rename_text_ = impl_->front_->buf->text(impl_->rename_lo_, impl_->rename_hi_ - impl_->rename_lo_);
                    }
                } else {
                    m.range = impl_->front_->home(m.range);
                    impl_->rename_lo_ = offset_at(*impl_->front_->buf, m.range.l0, m.range.c0, s->caps.utf16);
                    impl_->rename_hi_ = std::max(impl_->rename_lo_, offset_at(*impl_->front_->buf, m.range.l1, m.range.c1, s->caps.utf16));
                    impl_->rename_text_ = m.result_id.empty() ? impl_->front_->buf->text(impl_->rename_lo_, impl_->rename_hi_ - impl_->rename_lo_) : m.result_id;
                }
                news |= kRenameRange;
                break;
            }
            case kInRename:
                if (m.id != impl_->rename_id_ || !front_asked) break;
                impl_->rename_id_ = 0;
                if (impl_->front_->version != impl_->rename_version_) {  // (typed in meanwhile: its places are the old text's)
                    impl_->rename_edit_ = {};
                    impl_->rename_error_ = "the text changed meanwhile";
                } else {
                    impl_->rename_edit_ = std::move(m.wedit);
                    impl_->rename_error_ = m.text;
                }
                news |= kRename;
                break;
            case kInFormat: {
                if (m.id != impl_->format_id_) break;
                impl_->format_id_ = 0;
                impl_->format_edits_.clear();
                impl_->format_failed_ = m.flag;
                Document* d = nullptr;  // (the file on the server that formatted it: its own, or one beside it)
                for (const std::unique_ptr<Document>& x : impl_->docs_)
                    if (x->key == impl_->format_key_ && x->server == s && x->uri == impl_->format_uri_) d = x.get();
                if (!d || s != impl_->format_server_) break;
                const bool one_cell = d->cells && !impl_->scratch_.empty();
                close_scratch();
                if (d->version == impl_->format_version_) {
                    for (LspTextEdit& t : m.edits) {
                        if (one_cell && !d->cells->scratch(d->language, impl_->scratch_cell_, &t)) continue;
                        const u64 a = offset_at(*d->buf, t.l0, t.c0, s->caps.utf16), z = offset_at(*d->buf, t.l1, t.c1, s->caps.utf16);
                        if (z >= a) impl_->format_edits_.push_back({a, z, std::move(t.text)});
                    }
                } else {
                    impl_->format_failed_ = true;  // (the text changed meanwhile: the edits are about another one)
                }
                news |= kFormat;
                break;
            }
            case kInActions: {
                const bool own = m.id == impl_->actions_id_ && front_asked;
                const auto more = std::ranges::find_if(impl_->actions_more_, [&](const auto& a) { return a.first == m.id && a.second == s; });
                if (!own && more == impl_->actions_more_.end()) break;
                if (own) impl_->actions_id_ = 0;
                else impl_->actions_more_.erase(more);
                for (LspAction& a : m.actions) {
                    a.server = s->id;
                    if (impl_->front_ && impl_->front_->version != impl_->actions_version_ && a.disabled.empty())  // (typed in meanwhile: what they would change is the old text's)
                        a.disabled = "the text changed meanwhile";
                }
                // (The file's own server's first, then those beside it, once all have answered.)
                impl_->actions_got_.insert(own ? impl_->actions_got_.begin() : impl_->actions_got_.end(), std::make_move_iterator(m.actions.begin()), std::make_move_iterator(m.actions.end()));
                if (impl_->actions_id_ || !impl_->actions_more_.empty()) break;
                impl_->actions_ = std::move(impl_->actions_got_);
                impl_->actions_got_.clear();
                news |= kActions;
                break;
            }
            case kInLenses: {
                Document* d = nullptr;
                for (const std::unique_ptr<Document>& x : impl_->docs_)
                    if (x->server == s && x->lenses_id == m.id) d = x.get();
                if (!d) break;
                d->lenses_id = 0;
                if (d->lenses_version != d->version) {
                    d->lenses_stale = true;  // (about a text that has changed since: asked again)
                    break;
                }
                d->lenses.clear();
                d->lens_resolving.clear();
                for (RawLens& r : m.lenses) {
                    CodeLens l;
                    const RawRange at = d->home(r.r);
                    l.off = offset_at(*d->buf, at.l0, at.c0, s->caps.utf16);
                    l.title = std::move(r.title);
                    l.name = std::move(r.name);
                    l.command = std::move(r.command);
                    l.resolve = std::move(r.resolve);
                    if (!l.title.empty() || !l.resolve.empty()) d->lenses.push_back(std::move(l));
                }
                ++d->lenses_gen;
                ++d->lenses_given;
                news |= kLenses;
                break;
            }
            case kInLensResolve: {
                for (const std::unique_ptr<Document>& x : impl_->docs_) {
                    if (x->server != s) continue;
                    const auto it = x->lens_resolving.find(m.id);
                    if (it == x->lens_resolving.end()) continue;
                    const auto [i, given] = it->second;
                    x->lens_resolving.erase(it);
                    if (given != x->lenses_given || i >= x->lenses.size() || m.lenses.empty()) break;
                    CodeLens& l = x->lenses[i];
                    l.title = std::move(m.lenses[0].title);
                    l.name = std::move(m.lenses[0].name);
                    l.command = std::move(m.lenses[0].command);
                    ++x->lenses_gen;
                    news |= kLenses;
                    break;
                }
                break;
            }
            case kInWatch:
                for (RawWatch& w : m.watches) s->watches.push_back(std::move(w));
                news |= kWatchers;
                break;
            case kInUnwatch:
                for (const RawWatch& w : m.watches) std::erase_if(s->watches, [&](const RawWatch& x) { return x.id == w.id; });
                news |= kWatchers;
                break;
            case kInItemResolve: {
                if (m.id != impl_->item_resolve_id_) break;
                impl_->item_resolve_id_ = 0;
                if (impl_->item_resolve_serial_ != impl_->items_serial_ || impl_->item_resolve_at_ >= impl_->items_.size()) break;
                CompletionItem& it = impl_->items_[impl_->item_resolve_at_];
                if (it.detail.empty()) it.detail = std::move(m.text);
                if (it.doc.empty())
                    for (const InfoLine& l : m.lines) {
                        if (it.doc.size() > 2000) break;
                        if (!it.doc.empty()) it.doc += '\n';
                        it.doc += l.text;
                    }
                news |= kCompletion;
                break;
            }
            case kInResolve:
                if (m.id != impl_->resolve_id_ || s != impl_->resolve_server_) break;
                impl_->resolve_id_ = 0;
                impl_->actions_ = std::move(m.actions);
                for (LspAction& a : impl_->actions_) a.resolve.clear(), a.server = s->id;
                if (impl_->front_->version != impl_->resolve_version_)
                    for (LspAction& a : impl_->actions_)
                        if (a.disabled.empty()) a.disabled = "the text changed meanwhile";
                news |= kActions;
                break;
            case kInHints: {
                Document* d = nullptr;
                for (const std::unique_ptr<Document>& x : impl_->docs_)
                    if (x->server == s && x->hints_id == m.id) d = x.get();
                if (!d) break;
                d->hints_id = 0;
                if (d->hints_version != d->version) {
                    d->hints_stale = true;  // (about a text that has changed since: asked again)
                    break;
                }
                // An error says nothing of the hints: those there are (kept
                // in step with the edits since) stay until the next edit
                // asks again, rather than none (asked again at once, a
                // server that cannot answer now would be asked again and again).
                if (m.flag) break;
                d->hints.clear();
                const Buffer& b = *d->buf;
                for (RawHint& h : m.hints) {
                    InlayHint x;
                    const RawRange at = d->home({h.line, h.character, h.line, h.character});
                    x.off = offset_at(b, at.l0, at.c0, s->caps.utf16);
                    x.label = std::move(h.label);
                    x.kind = h.kind;
                    x.pad_left = h.pad_left;
                    x.pad_right = h.pad_right;
                    d->hints.push_back(std::move(x));
                }
                ++d->hints_gen;
                ++d->hints_given;
                news |= kHints;
                break;
            }
            case kInTokens: {
                Document* d = nullptr;
                for (const std::unique_ptr<Document>& x : impl_->docs_)
                    if (x->server == s && x->tokens_id == m.id) d = x.get();
                if (!d) break;
                d->tokens_id = 0;
                if (m.flag) {
                    d->tokens_result.clear();
                    break;
                }
                d->tokens_result = std::move(m.result_id);
                if (d->tokens_version != d->version) {  // (about another text: the next frame asks again)
                    d->tokens_version = -1;
                    break;
                }
                // (Decoded on the worker, against the text as it was when
                // asked, which it still is: the version is the same.)
                const Buffer& b = *d->buf;
                d->tokens = std::move(m.decoded);
                if (d->cells) {  // (places in its cells' file: each line's are as far into the note's line, after what is in front of it)
                    const std::string& code = d->code;
                    u32 line = 0;
                    size_t from = 0, to = std::min(code.find('\n'), code.size());
                    const LspCell* cell = nullptr;
                    u64 there = 0;
                    std::erase_if(d->tokens, [&](SemanticToken& t) {
                        while (t.start > to && to < code.size()) {
                            from = to + 1, to = std::min(code.find('\n', from), code.size());
                            ++line, cell = nullptr;
                        }
                        if (!cell && !(cell = cell_at(d->cells->cells, line, d->language))) return true;
                        there = b.line_start(line) + cell->cut[line - cell->line];
                        const u64 a = there + (t.start - from), z = there + (std::min<u64>(t.end, to) - from);
                        t.start = a, t.end = z;
                        return a >= z;
                    });
                }
                if (auto c = std::ranges::find(s->caps.token_types, std::string_view("comment")); c != s->caps.token_types.end())
                    drop_device_lines(b, d->tokens, static_cast<u16>(c - s->caps.token_types.begin()));
                ++d->tokens_gen;
                news |= kTokens;
                break;
            }
            case kInApplyEdit:
                impl_->applies_.push_back({s, std::move(m.text), std::move(m.result_id), std::move(m.wedit)});
                break;
            case kInProgress: {
                auto at = std::ranges::find(s->progress, m.text, &Server::Progress::token);
                if (m.id == 3) {  // (ended)
                    if (at != s->progress.end()) s->progress.erase(at);
                    if (s->index == 2 && m.text == "\"backgroundIndexProgress\"") s->index = 3;  // (clangd's token for its index)
                } else {
                    if (at == s->progress.end()) at = s->progress.insert(at, {m.text, {}, {}});
                    if (m.id == 1) at->title = m.result_id;
                    // ("indexing 31/72": its title, with the message or else the percentage)
                    at->said = at->title;
                    if (!m.message.empty()) at->said += (at->said.empty() ? "" : " ") + m.message;
                    else if (m.version >= 0) at->said += (at->said.empty() ? "" : " ") + std::to_string(m.version) + "%";
                }
                ++impl_->state_gen_;
                news |= kProgress;
                break;
            }
            case kInRefresh:
                for (const std::unique_ptr<Document>& d : impl_->docs_) {
                    if (d->server != s) continue;
                    if (m.id == kRefreshTokens) d->tokens_version = -1, ++d->tokens_gen;
                    if (m.id == kRefreshHints) d->hints_stale = true, ++d->hints_gen;
                    if (m.id == kRefreshLenses) d->lenses_stale = true, ++d->lenses_gen;
                    if (m.id == kRefreshDiagnostics && s->caps.pull) pull_document(d.get());
                }
                if (m.id == kRefreshDiagnostics) pull_workspace(s);
                if (m.id == kRefreshTokens) news |= kTokens;
                if (m.id == kRefreshHints) news |= kHints;
                if (m.id == kRefreshLenses) news |= kLenses;
                break;
            default: break;
        }
    }
    flush_opens();
    if (!impl_->applies_.empty()) news |= kApplyEdit;
    news |= std::exchange(impl_->unanswered_, 0);
    if (impl_->actions_flush_ && !impl_->actions_id_ && impl_->actions_more_.empty()) {  // (a server beside the file's own went before it answered: the others' actions)
        impl_->actions_ = std::move(impl_->actions_got_);
        impl_->actions_got_.clear();
        news |= kActions;
    }
    impl_->actions_flush_ = false;
    return news;
}

namespace {
// A system's or a toolchain's header (a libc++ header the debugger opened):
// its problems are the compiler's flags', not the project's, and are kept
// out of the Problems tab and F8 (the file shows them still).
bool system_header(std::string_view p) {
    for (const std::string_view at : {"/usr/include/", "/usr/lib/", "/usr/local/include/", "/Library/Developer/", "/Applications/Xcode", "/opt/homebrew/Cellar/",
                                      "/opt/homebrew/include/", "/opt/rocm", "/nix/store/"})
        if (p.starts_with(at)) return true;
    return p.find(".sdk/usr/include/") != std::string_view::npos;
}
}  // namespace

const std::vector<ProblemFile>& Lsp::problems() {
    if (impl_->problems_built_ == impl_->problems_gen_) return impl_->problems_;
    impl_->problems_built_ = impl_->problems_gen_;
    impl_->problems_.clear();
    std::map<std::string, size_t> at;  // path -> its entry
    auto file = [&](const std::string& path) -> ProblemFile& {
        const auto [it, fresh] = at.try_emplace(path, impl_->problems_.size());
        if (fresh) impl_->problems_.push_back({path, 0, {}});
        return impl_->problems_[it->second];
    };
    for (const std::unique_ptr<Document>& d : impl_->docs_) {
        if (d->diags.empty() || d->key == kAttached || system_header(d->path)) continue;
        ProblemFile& f = file(d->shown());
        f.key = d->key;
        const Buffer& b = *d->buf;
        for (const Diagnostic& x : d->diags) {
            const u64 off = std::min(x.start, b.size()), line = b.line_of(off);
            const Server* by = server_by_id(x.from);
            f.items.push_back({static_cast<u32>(line), static_cast<u32>(off - b.line_start(line)), x.severity, off, x.message, x.related, !x.source.empty() ? x.source : by ? by->name : std::string()});
        }
    }
    for (const std::unique_ptr<Server>& s : impl_->servers_)
        for (const auto& [path, items] : s->closed) {
            if (items.empty() || system_header(path)) continue;
            ProblemFile& f = file(path);
            f.items.insert(f.items.end(), items.begin(), items.end());
        }
    for (ProblemFile& f : impl_->problems_)
        std::stable_sort(f.items.begin(), f.items.end(), [](const ProblemFile::Item& a, const ProblemFile::Item& b) { return a.line != b.line ? a.line < b.line : a.col < b.col; });
    std::sort(impl_->problems_.begin(), impl_->problems_.end(), [](const ProblemFile& a, const ProblemFile& b) { return a.path < b.path; });
    return impl_->problems_;
}

void Lsp::each_problem(const std::function<void(const std::string& path, u32 line, u8 severity)>& see) const {
    for (const std::unique_ptr<Document>& d : impl_->docs_) {
        if (d->diags.empty() || d->key == kAttached || system_header(d->path)) continue;
        const std::string path = d->shown();
        for (const Diagnostic& x : d->diags) see(path, static_cast<u32>(d->buf->line_of(std::min(x.start, d->buf->size()))), x.severity);
    }
    for (const std::unique_ptr<Server>& s : impl_->servers_)
        for (const auto& [path, items] : s->closed) {
            if (items.empty() || system_header(path)) continue;
            for (const ProblemFile::Item& x : items) see(path, x.line, x.severity);
        }
}

std::string Lsp::take_message() {
    std::string m;
    m.swap(impl_->message_);
    return m;
}

std::vector<Lsp::Missing> Lsp::take_missing() {
    std::vector<Missing> out;
    out.swap(impl_->missing_);
    return out;
}

std::vector<std::string> Lsp::take_failed() {
    std::vector<std::string> out;
    out.swap(impl_->failed_);
    return out;
}

u32 Lsp::utf16_units(std::string_view s) {
    u32 units = 0;
    for (const char ch : s) {
        const u8 c = static_cast<u8>(ch);
        units += static_cast<u32>((c & 0xC0) != 0x80) + static_cast<u32>(c >= 0xF0);
    }
    return units;
}

u64 Lsp::offset_at(const Buffer& b, u32 line, u32 character, bool utf16) {
    if (line >= b.line_count()) return b.size();
    const u64 start = b.line_start(line);
    const u64 limit = line + 1 < b.line_count() ? b.line_start(line + 1) - 1 : b.size();  // the line's newline, or the end
    if (!utf16) return std::min(start + character, limit);
    u32 units = 0;
    u64 off = start;
    for (Buffer::Reader rd = b.reader(start); off < limit;) {
        const std::string_view ch = rd.chunk();
        if (ch.empty()) break;
        const size_t n = static_cast<size_t>(std::min<u64>(limit - off, ch.size()));
        const u8* p = reinterpret_cast<const u8*>(ch.data());
        for (size_t i = 0; i < n; ++i) {
            if ((p[i] & 0xC0) == 0x80) continue;
            if (units >= character) return off + i;
            units += p[i] >= 0xF0 ? 2 : 1;
        }
        rd.advance(static_cast<u32>(n));
        off += n;
    }
    return limit;
}

u64 Lsp::offset_in(std::string_view text, u32 line, u32 character, bool utf16) {
    size_t at = 0;
    for (u32 l = 0; l < line; ++l) {
        const size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) return text.size();
        at = nl + 1;
    }
    size_t end = text.find('\n', at);
    if (end == std::string_view::npos) end = text.size();
    return at + column_in(text.substr(at, end - at), character, utf16);
}

bool Lsp::wait(int timeout_ms) {
    std::unique_lock lock(impl_->inbox_->mu);
    return impl_->inbox_->arrived.wait_for(lock, std::chrono::milliseconds(timeout_ms), [&] { return !impl_->inbox_->in.empty(); });
}

}  // namespace blit

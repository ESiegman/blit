#include "grammars.hpp"
#include "netlog.hpp"
#include "owngrammars.hpp"

#include <algorithm>
#include <cctype>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

#include <tree_sitter/api.h>

#if !defined(_WIN32)
#include <cerrno>
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "missing.hpp"
#include "qos.hpp"
#include "process.hpp"
#include "threadstart.hpp"
extern char** environ;
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace blit {

const std::vector<GrammarSource>& builtin_grammars() {
    // Each grammar's own repository, at the commit of its latest release
    // when this list was written (the tag is in the comment). A commit
    // names exact contents, so what gets compiled is what was looked at.
    static const std::vector<GrammarSource> list = {
        // The languages blit has built in: C, C++ and Python.
        {.name = "c", .repo = "tree-sitter/tree-sitter-c", .rev = "b780e47fc780ddc8da13afa35a3f4ed5c157823d"},                         // v0.24.2
        {.name = "cpp", .repo = "tree-sitter/tree-sitter-cpp", .rev = "f41e1a044c8a84ea9fa8577fdd2eab92ec96de02", .inherits = {"c"}},  // v0.23.4
        {.name = "python", .repo = "tree-sitter/tree-sitter-python", .rev = "293fdc02038ee2bf0e2e206711b69c90ac0d413f"},               // v0.25.0
        // What those projects' other files are written in (init.lua too).
        {.name = "cmake", .repo = "uyha/tree-sitter-cmake", .rev = "a3ec2b2144daf7132e7ee824d8cab9610523d10f"},                        // v0.7.6
        {.name = "make", .repo = "tree-sitter-grammars/tree-sitter-make", .rev = "5e9e8f8ff3387b0edcaa90f46ddf3629f4cfeb1d"},          // v1.1.1
        {.name = "json", .repo = "tree-sitter/tree-sitter-json", .rev = "ee35a6ebefcef0c5c416c0d1ccec7370cfca5a24"},                   // v0.24.8
        {.name = "toml", .repo = "tree-sitter-grammars/tree-sitter-toml", .rev = "64b56832c2cffe41758f28e05c756a3a98d16f41"},          // v0.7.0
        {.name = "yaml", .repo = "tree-sitter-grammars/tree-sitter-yaml", .rev = "7708026449bed86239b1cd5bce6e3c34dbca6415"},          // v0.7.2
        // (Markdown is two grammars: the blocks, and the text inside them,
        // emphasis, code spans and links, which the first injects.)
        {.name = "markdown", .repo = "tree-sitter-grammars/tree-sitter-markdown", .rev = "41ff24a6c775492c543b09228aeb98d1cd2b3a0f",
         .path = "tree-sitter-markdown", .with = {"markdown_inline"}},                                                                 // v0.5.4
        {.name = "markdown_inline", .repo = "tree-sitter-grammars/tree-sitter-markdown", .rev = "41ff24a6c775492c543b09228aeb98d1cd2b3a0f",
         .path = "tree-sitter-markdown-inline", .display = "Markdown (inline)"},                                                       // v0.5.4
        {.name = "bash", .repo = "tree-sitter/tree-sitter-bash", .rev = "a06c2e4415e9bc0346c6b86d401879ffb44058f7"},                   // v0.25.1
        {.name = "lua", .repo = "tree-sitter-grammars/tree-sitter-lua", .rev = "10fe0054734eec83049514ea2e718b2a56acd0c9"},            // v0.5.0
        {.name = "rust", .repo = "tree-sitter/tree-sitter-rust", .rev = "77a3747266f4d621d0757825e6b11edcbf991ca5"},                   // v0.24.2
        // JavaScript and TypeScript. TypeScript's repository holds two
        // grammars, one for .ts and one for .tsx (the first reads `<T>x` as a
        // cast, the second as JSX), and only its own part of the highlights:
        // JavaScript's come before them.
        {.name = "javascript", .repo = "tree-sitter/tree-sitter-javascript", .rev = "44c892e0be055ac465d5eeddae6d3e194424e7de", .comment = "//",
         .display = "JavaScript", .more = {"queries/highlights-params.scm", "queries/highlights-jsx.scm"}},                             // v0.25.0
        {.name = "typescript", .repo = "tree-sitter/tree-sitter-typescript", .rev = "f975a621f4e7f532fe322e13c4f79495e0a7b2e7", .path = "typescript",
         .inherits = {"javascript"}, .comment = "//", .display = "TypeScript"},                                                        // v0.23.2
        {.name = "tsx", .repo = "tree-sitter/tree-sitter-typescript", .rev = "f975a621f4e7f532fe322e13c4f79495e0a7b2e7", .path = "tsx",
         .inherits = {"javascript"}, .comment = "//", .display = "TSX",
         .more = {"tree-sitter/tree-sitter-javascript@44c892e0be055ac465d5eeddae6d3e194424e7de:queries/highlights-jsx.scm"}},          // v0.23.2
        // Hardware: SystemVerilog, with Verilog (a subset) parsed by its
        // grammar under its own name, and Tcl for the tools' scripts and
        // constraints (.xdc, .sdc).
        {.name = "systemverilog", .repo = "gmlarumbe/tree-sitter-systemverilog", .rev = "306458a919c0409e0ee53d5bf8731eb69915d7d1",
         .display = "SystemVerilog"},                                                                                                  // v0.5.0
        {.name = "verilog", .parser = "systemverilog", .display = "Verilog"},
        // VHDL: its highlight query Neovim's, from the grammar's own repository.
        {.name = "vhdl", .repo = "jpt13653903/tree-sitter-vhdl", .rev = "9227191efb27264fd10544936126a26cb21522da", .comment = "--", .display = "VHDL",
         .queries = "jpt13653903/tree-sitter-vhdl@9227191efb27264fd10544936126a26cb21522da:queries/Neovim"},  // v2.1.0
        // (No release yet: the commit is main's latest when this was written, 2026-11-09.)
        {.name = "tcl", .repo = "tree-sitter-grammars/tree-sitter-tcl", .rev = "90e87ed495a04fd0bf18db4be12b7033cd7402f6", .display = "Tcl"},
        // The languages that write Verilog: Veryl's own, and Scala for SpinalHDL.
        {.name = "veryl", .repo = "veryl-lang/tree-sitter-veryl", .rev = "f38156e6fa97e7386cdfbcbcc537dc970a13c3ce", .display = "Veryl"},  // (no release: its main at 2026-12-24)
        {.name = "scala", .repo = "tree-sitter/tree-sitter-scala", .rev = "854efe86bd888c11f3eef8c8a3c0a805555b7802", .display = "Scala"},  // v0.26.9
        // Shaders. Metal's language is C++ with more to it: C++'s grammar
        // under its own name. HLSL and Slang keep no highlight query of
        // their own; Neovim's are used (nvim-treesitter has made no release
        // since 2024: its main at 2026-11-21, which pins the same HLSL).
        {.name = "glsl", .repo = "tree-sitter-grammars/tree-sitter-glsl", .rev = "e47b8b62b59d0e3529f1c31b03e025d6bd475044", .inherits = {"c"},
         .display = "GLSL"},                                                                                                           // v0.2.0
        {.name = "hlsl", .repo = "tree-sitter-grammars/tree-sitter-hlsl", .rev = "bab9111922d53d43668fabb61869bec51bbcb915", .inherits = {"cpp"},
         .display = "HLSL", .queries = "nvim-treesitter/nvim-treesitter@52773f0d13a0c11d0c3ef33c14ab6ecc1c17148b:runtime/queries/hlsl"},  // v0.2.0
        // (No release: the commit is master's latest, 2023-01-09, which Neovim uses too.)
        {.name = "wgsl", .repo = "szebniok/tree-sitter-wgsl", .rev = "40259f3c77ea856841a4e0c4c807705f3e4a2b65", .display = "WGSL"},
        {.name = "slang", .repo = "tree-sitter-grammars/tree-sitter-slang", .rev = "c7ab1ee2bea2ac431fa78d72b80d8957d5a5bcd3", .inherits = {"c"},
         .display = "Slang", .queries = "nvim-treesitter/nvim-treesitter@52773f0d13a0c11d0c3ef33c14ab6ecc1c17148b:runtime/queries/slang"},  // v0.3.1
        {.name = "metal", .parser = "cpp", .display = "Metal"},
        // GPU kernels.
        {.name = "cuda", .repo = "tree-sitter-grammars/tree-sitter-cuda", .rev = "d58080a327756e4d1d16ec329ba7cb2048f6c6cd", .inherits = {"cpp"},
         .display = "CUDA"},                                                                                                           // v0.21.2
        // HIP: CUDA's grammar reads its kernels' qualifiers (__global__,
        // __shared__) and launches (<<<...>>>), which C++'s makes errors of.
        {.name = "hip", .parser = "cuda", .display = "HIP"},
        // Firmware: assembly (GNU as and the like), linker scripts, devicetree and Kconfig.
        {.name = "asm", .repo = "RubixDev/tree-sitter-asm", .rev = "5bb5b03e3c1ce5853b5282b9fba060f7c7bbf11e", .display = "Assembly"},  // v0.24.0
        // The RP2040's and RP2350's PIO programs (.pio): no grammar of their
        // own anywhere; the assembly one reads their directives, labels,
        // instructions and `;` comments.
        {.name = "pio", .parser = "asm", .comment = ";", .display = "PIO"},
        {.name = "linkerscript", .repo = "tree-sitter-grammars/tree-sitter-linkerscript", .rev = "f99011a3554213b654985a4b0a65b3b032ec4621",
         .display = "Linker script"},                                                                                                  // v1.0.0
        {.name = "devicetree", .repo = "joelspadin/tree-sitter-devicetree", .rev = "e685f1f6ac1702b046415efb476444167d63e41a",
         .display = "Devicetree"},                                                                                                     // v0.15.0
        {.name = "kconfig", .repo = "tree-sitter-grammars/tree-sitter-kconfig", .rev = "9934ff456d867d0d0f98ef365a0de410ff4e6705",
         .display = "Kconfig"},                                                                                                        // v1.3.0
        // What compilers are generated from: LLVM's TableGen (its grammar has
        // no release: the commit Neovim pins, with Neovim's queries), and
        // GCC's machine descriptions, whose grammar is blit's own
        // (owngrammars.hpp: nothing to fetch).
        {.name = "tablegen", .repo = "tree-sitter-grammars/tree-sitter-tablegen", .rev = "b1170880c61355aaf38fc06f4af7d3c55abdabc4", .comment = "//",
         .display = "TableGen", .queries = "nvim-treesitter/nvim-treesitter@52773f0d13a0c11d0c3ef33c14ab6ecc1c17148b:runtime/queries/tablegen"},
        {.name = "gccmd", .comment = ";;", .display = "GCC machine description"},
        // SQL of any dialect: blit's own too (the ones there are of one
        // dialect each, or 47 MB of C to compile).
        {.name = "sql", .comment = "--", .display = "SQL"},
        // Network requests as text (nettext.hpp): blit's own, as it reads
        // WebSocket, TCP and UDP ones too.
        {.name = "http", .comment = "#", .display = "HTTP requests"},
        // Formal specifications, blit's own as well: their words, so that a
        // half-typed one keeps its colours.
        {.name = "quint", .comment = "//", .display = "Quint"},
        {.name = "tlaplus", .comment = "\\*", .display = "TLA+"},
        {.name = "alloy", .comment = "//", .display = "Alloy"},
        // MATLAB (.m, told from Objective-C's by its first line). Its own
        // queries are in folders for each editor, with Neovim's old capture
        // names: nvim-treesitter's, which pins this same commit.
        {.name = "matlab", .repo = "acristoffers/tree-sitter-matlab", .rev = "1bdb8cf5e73620892a199f659ceb9c06d02e4b2f", .comment = "%",
         .display = "MATLAB", .queries = "nvim-treesitter/nvim-treesitter@52773f0d13a0c11d0c3ef33c14ab6ecc1c17148b:runtime/queries/matlab"},  // v1.3.4
        // LaTeX, BibTeX and Typst (texlab and tinymist serve them): the
        // commits Helix pins, with Helix's queries (tree-sitter-latex has
        // no generated parser after v0.3.0, nor queries of its own there).
        {.name = "latex", .repo = "latex-lsp/tree-sitter-latex", .rev = "8c75e93cd08ccb7ce1ccab22c1fbd6360e3bcea6", .comment = "%", .display = "LaTeX",
         .queries = "helix-editor/helix@ffcec2edeb996a0169ca50e5d3e707cf1a1fb4b4:runtime/queries/latex"},  // v0.3.0
        {.name = "bibtex", .repo = "latex-lsp/tree-sitter-bibtex", .rev = "8d04ed27b3bc7929f14b7df9236797dab9f3fa66", .comment = "%", .display = "BibTeX",
         .queries = "helix-editor/helix@ffcec2edeb996a0169ca50e5d3e707cf1a1fb4b4:runtime/queries/bibtex"},
        {.name = "typst", .repo = "uben0/tree-sitter-typst", .rev = "13863ddcbaa7b68ee6221cea2e3143415e64aea4", .comment = "//", .display = "Typst",
         .queries = "helix-editor/helix@ffcec2edeb996a0169ca50e5d3e707cf1a1fb4b4:runtime/queries/typst"},
    };
    return list;
}

std::vector<GrammarSource> grammar_list(const std::vector<GrammarSource>& from_settings) {
    std::vector<GrammarSource> list;
    const std::vector<GrammarSource>& builtin = builtin_grammars();
    for (GrammarSource g : from_settings) {
        for (const GrammarSource& b : builtin) {
            if (b.name != g.name) continue;
            // (A repository of its own makes an alias a grammar; another
            // repository leaves the built-in one's revision and queries.)
            if (g.parser.empty() && g.repo.empty()) g.parser = b.parser;
            if (g.repo.empty() && g.parser.empty()) g.repo = b.repo;
            if (g.rev.empty() && g.repo == b.repo) g.rev = b.rev;
            if (g.path.empty() && g.repo == b.repo) g.path = b.path;
            if (g.queries.empty() && g.repo == b.repo) g.queries = b.queries;
            if (g.inherits.empty()) g.inherits = b.inherits;
            if (g.comment.empty()) g.comment = b.comment;
            if (g.display.empty()) g.display = b.display;
            if (g.with.empty()) g.with = b.with;
            if (g.more.empty() && g.repo == b.repo) g.more = b.more;
        }
        list.push_back(std::move(g));
    }
    for (const GrammarSource& b : builtin)
        if (!find_grammar(from_settings, b.name)) list.push_back(b);
    return list;
}

const GrammarSource* find_grammar(const std::vector<GrammarSource>& list, std::string_view name) {
    for (const GrammarSource& g : list)
        if (g.name == name) return &g;
    return nullptr;
}

std::string grammar_parser(const std::vector<GrammarSource>& list, std::string_view name) {
    std::string at(name);
    for (int depth = 0; depth < 4; ++depth) {  // (an alias of an alias, but not round in a circle)
        const GrammarSource* g = find_grammar(list, at);
        if (!g || g->parser.empty() || g->parser == at) break;
        at = g->parser;
    }
    return at;
}

namespace {

// The languages the list above gives no comment for (Neovim's
// 'commentstring' for each).
CommentMarks known_marks(std::string_view lang) {
    static const struct {
        const char* left;
        const char* right;
        const char* langs;  // names between spaces
    } table[] = {
        {"// ", "", " c cpp cuda hip rust go zig java kotlin swift c_sharp javascript typescript tsx json5 scss php glsl hlsl wgsl slang metal "
                    "systemverilog verilog veryl scala devicetree "},
        {"# ", "", " python ruby bash toml yaml cmake make graphql tcl kconfig r julia "},
        {"-- ", "", " lua sql "},
        {"<!-- ", " -->", " html xml markdown vue svelte astro dtd "},
        {"/* ", " */", " css linkerscript asm "},  // (GNU as reads /* */ on every machine, and so does the C preprocessor before it)
        {"% ", "", " matlab "},
        {"\" ", "", " vim "},
        {"; ", "", " query "},
    };
    if (lang.empty()) return {};
    const std::string name = " " + std::string(lang) + " ";
    for (const auto& t : table)
        if (std::string_view(t.langs).find(name) != std::string_view::npos) return {t.left, t.right};
    return {};
}

// The marks a grammar's `comment` gives: "/* %s */" both ends, as Vim's
// 'commentstring' writes them; "//" only what starts one.
CommentMarks given_marks(std::string_view given) {
    const size_t at = given.find("%s");
    CommentMarks m{std::string(given.substr(0, at)), at == std::string_view::npos ? std::string() : std::string(given.substr(at + 2))};
    if (at == std::string_view::npos && !m.left.ends_with(' ')) m.left += ' ';
    return m;
}

}  // namespace

CommentMarks comment_marks(const std::vector<GrammarSource>& from_settings, std::string_view lang) {
    const std::vector<GrammarSource> list = grammar_list(from_settings);
    const GrammarSource* g = find_grammar(list, lang);
    CommentMarks m = g && !g->comment.empty() ? given_marks(g->comment) : known_marks(lang);
    if (m.left.empty())
        if (const std::string parser = grammar_parser(list, lang); parser != lang) m = known_marks(parser);
    return m;
}

std::string line_comment(const std::vector<GrammarSource>& from_settings, std::string_view lang) {
    CommentMarks m = comment_marks(from_settings, lang);
    if (!m.right.empty()) return {};
    while (m.left.ends_with(' ')) m.left.pop_back();
    return m.left;
}

std::vector<std::pair<std::string, std::string>> grammar_parsers(const std::vector<GrammarSource>& list) {
    std::vector<std::pair<std::string, std::string>> out;
    for (const GrammarSource& g : list)
        if (!g.parser.empty()) out.emplace_back(g.name, grammar_parser(list, g.name));
    return out;
}

std::string grammar_symbol(std::string_view name) {
    std::string out = "tree_sitter_" + std::string(name);
    std::ranges::replace(out, '-', '_');
    return out;
}

std::string grammar_dir() {
    auto env = [](const char* name) {
        const char* v = std::getenv(name);
        return std::string(v ? v : "");
    };
#if defined(_WIN32)
    return env("LOCALAPPDATA") + "\\blit";
#else
    return (!env("XDG_DATA_HOME").empty() ? env("XDG_DATA_HOME") : env("HOME") + "/.local/share") + "/blit";
#endif
}

std::string grammar_install_dir() {
    const char* v = std::getenv("BLIT_GRAMMAR_INSTALL_DIR");
    return v && *v ? std::string(v) : grammar_dir();
}

std::string bundled_grammar_dir() {
#if defined(_WIN32)
    return {};
#else
    static const std::string dir = [] {
        std::string exe;
#if defined(__APPLE__)
        char buf[4096];
        uint32_t size = sizeof buf;
        if (_NSGetExecutablePath(buf, &size) == 0) exe = buf;
        const char* up = "/../Resources";  // (Contents/MacOS/blit: Contents/Resources)
#else
        char buf[4096];
        const ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
        if (n > 0) exe.assign(buf, static_cast<size_t>(n));
        const char* up = "/../share/blit";  // (bin/blit: share/blit)
#endif
        const size_t slash = exe.find_last_of('/');
        if (slash == std::string::npos) return std::string();
        char real[4096];
        const std::string there = exe.substr(0, slash) + up;
        if (!realpath(there.c_str(), real)) return std::string();
        struct stat st{};
        const std::string found = real;
        return stat((found + "/parsers").c_str(), &st) == 0 && S_ISDIR(st.st_mode) ? found : std::string();
    }();
    return dir;
#endif
}

namespace {

// What the stamp beside an installed grammar says: where it came from.
std::string stamp_of(const GrammarSource& g) {
    std::string s = g.repo + "@" + g.rev + ":" + g.path + (g.queries.empty() ? "" : " " + g.queries);
    for (const std::string& m : g.more) s += " " + m;
    return s;
}

bool read_file(const std::string& path, std::string* out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    out->clear();
    char buf[8192];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) out->append(buf, n);
    std::fclose(f);
    return true;
}

bool write_file(const std::string& path, std::string_view text) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    return std::fclose(f) == 0 && ok;
}

// A name that is safe to put in a path and a command line.
bool plain_name(std::string_view s) {
    if (s.empty() || s.size() > 64) return false;
    for (const char c : s)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '+')) return false;
    return true;
}

#if !defined(_WIN32)
bool exists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

bool make_dirs(const std::string& path) {
    for (size_t at = 1; at <= path.size(); ++at) {
        if (at != path.size() && path[at] != '/') continue;
        const std::string part = path.substr(0, at);
        if (mkdir(part.c_str(), 0755) != 0 && errno != EEXIST) return false;
    }
    return true;
}

// Runs a program and waits for it. What it printed (both streams, the first
// 64 KB) goes to *output. Returns its exit status (128 + the signal that
// ended it), -2 if it could not be started (why in *output), or -1 if it
// went wrong otherwise.
int run(const std::vector<std::string>& argv, std::string* output) {
    ProcessSpec spec;
    spec.argv = argv;
    spec.err = Stdio::kOut;
    std::string said;
    const int code = process_run(spec, &said, 0);
    if (code == kProcessFailed) {
        if (output) *output = errno == ENOENT && argv[0].find('/') == std::string::npos ? not_installed(argv[0], {}) : argv[0] + ": " + std::strerror(errno);
        return -2;
    }
    if (output) *output = said.substr(0, 64 * 1024);
    return code < 0 ? -1 : code;
}

// The last few lines of a tool's output, for an error message.
std::string tail(const std::string& text) {
    std::string t = text;
    while (!t.empty() && (t.back() == '\n' || t.back() == ' ')) t.pop_back();
    size_t at = t.size();
    for (int lines = 0; lines < 4 && at != std::string::npos && at > 0; ++lines) at = t.rfind('\n', at - 1);
    return at == std::string::npos || at == 0 ? t : t.substr(at + 1);
}

bool install_one(const GrammarSource& g, std::string* err, const std::function<void(const std::string&)>& say) {
    auto tell = [&](const std::string& what) {
        if (say) say(what);
    };
    if (!plain_name(g.name) || g.repo.empty() || g.rev.empty() || g.repo.find_first_of(" \t'\"\\") != std::string::npos ||
        g.rev.find_first_of(" \t'\"\\/") != std::string::npos || g.path.find("..") != std::string::npos) {
        *err = "the grammar's name, repo or rev is not usable";
        return false;
    }
    const std::string dir = grammar_install_dir();
    const std::string work = dir + "/build/" + g.name + "." + std::to_string(getpid());
    struct Cleanup {
        std::string path;
        ~Cleanup() {
            std::string ignored;
            run({"rm", "-rf", path}, &ignored);
        }
    } cleanup{work};
    std::string out;
    run({"rm", "-rf", work}, &out);
    if (!make_dirs(work + "/src") || !make_dirs(dir + "/parsers") || !make_dirs(dir + "/queries/" + g.name)) {
        *err = "cannot create folders under " + dir;
        return false;
    }

    const std::string url = "https://github.com/" + g.repo + "/archive/" + g.rev + ".tar.gz";
    tell("fetching " + url);
    net_log("grammar", url);
    out.clear();
    if (const int rc = run({"curl", "-fsSL", "--retry", "2", "--connect-timeout", "20", "--max-time", "300", "-o", work + "/src.tar.gz", url}, &out); rc != 0) {
        *err = rc == -2 ? out : "could not fetch " + url + (out.empty() ? "" : ": " + tail(out));
        return false;
    }
    out.clear();
    if (const int rc = run({"tar", "-xzf", work + "/src.tar.gz", "-C", work + "/src", "--strip-components=1"}, &out); rc != 0) {
        *err = rc == -2 ? out : "could not unpack the source: " + tail(out);
        return false;
    }

    const std::string top = work + "/src", base = g.path.empty() ? top : top + "/" + g.path, src = base + "/src";
    if (!exists(src + "/parser.c")) {
        *err = "no src/parser.c in " + g.repo + (g.path.empty() ? "" : "/" + g.path) + " (this repository may not include its generated parser)";
        return false;
    }
    // The highlight query: beside the grammar, or at the top of a
    // repository that holds several grammars.
    std::string query;
    bool have_query = false;
    // (One file from elsewhere, "owner/name@commit:path", from that
    // repository at that commit.)
    auto fetch = [&](const std::string& what, std::string* text) {
        const size_t at = what.find('@'), colon = what.find(':', at == std::string::npos ? 0 : at);
        if (at == std::string::npos || colon == std::string::npos || what.find_first_of(" \t'\"\\") != std::string::npos || what.find("..") != std::string::npos) {
            *err = "the grammar's queries are not usable: " + what;
            return false;
        }
        const std::string from = "https://raw.githubusercontent.com/" + what.substr(0, at) + "/" + what.substr(at + 1, colon - at - 1) + "/" + what.substr(colon + 1);
        tell("fetching " + from);
        net_log("grammar's highlights", from);
        out.clear();
        if (const int rc = run({"curl", "-fsSL", "--retry", "2", "--connect-timeout", "20", "--max-time", "120", "-o", work + "/highlights.scm", from}, &out); rc != 0) {
            *err = rc == -2 ? out : "could not fetch " + from + (out.empty() ? "" : ": " + tail(out));
            return false;
        }
        return read_file(work + "/highlights.scm", text);
    };
    if (!g.queries.empty()) {  // or from elsewhere, for a grammar that keeps none of its own
        if (!fetch(g.queries + "/highlights.scm", &query)) return false;
        have_query = true;
    }
    for (const std::string& q : {base + "/queries/highlights.scm", top + "/queries/highlights.scm",
                                 base + "/queries/" + g.name + "/highlights.scm", top + "/queries/" + g.name + "/highlights.scm"}) {
        if (have_query || (have_query = read_file(q, &query))) break;
    }
    if (!have_query) {
        *err = "no queries/highlights.scm in " + g.repo;
        return false;
    }
    // Its own further queries, in a file of their own: a language that
    // inherits from it reads only its highlights.
    std::string more;
    for (const std::string& m : g.more) {
        std::string text;
        if (m.find('@') != std::string::npos) {
            if (!fetch(m, &text)) return false;
        } else if (!read_file(top + "/" + m, &text)) {
            *err = "no " + m + " in " + g.repo;
            return false;
        }
        more += text + "\n";
    }
    // Its injections, where it says what other languages its files have in
    // them (Markdown's code blocks and inline text): beside its highlights.
    std::string injections;
    for (const std::string& q : {base + "/queries/injections.scm", top + "/queries/injections.scm",
                                 base + "/queries/" + g.name + "/injections.scm", top + "/queries/" + g.name + "/injections.scm"})
        if (g.queries.empty() && read_file(q, &injections)) break;

    // Compile. The scanner, when a grammar has one, is C, or C++ in a few
    // older grammars.
    tell("building " + g.name);
    std::vector<std::string> objects;
    auto compile = [&](const char* driver, const std::string& file, const std::vector<std::string>& flags) {
        std::vector<std::string> cmd = {driver, "-O2", "-fPIC", "-w", "-I", src, "-c", file, "-o", file + ".o"};
        cmd.insert(cmd.begin() + 1, flags.begin(), flags.end());
        out.clear();
        if (const int rc = run(cmd, &out); rc != 0) {
            *err = rc == -2 ? out : std::string("the compiler failed on ") + file.substr(top.size() + 1) + ": " + tail(out);
            return false;
        }
        objects.push_back(file + ".o");
        return true;
    };
    bool cxx = false;
    if (!compile("cc", src + "/parser.c", {"-std=c11"})) return false;
    if (exists(src + "/scanner.c")) {
        if (!compile("cc", src + "/scanner.c", {"-std=c11"})) return false;
    } else if (exists(src + "/scanner.cc")) {
        cxx = true;
        if (!compile("c++", src + "/scanner.cc", {"-std=c++17"})) return false;
    }
    const std::string built = work + "/" + g.name + ".so";
    std::vector<std::string> link = {cxx ? "c++" : "cc", "-shared", "-o", built};
    link.insert(link.end(), objects.begin(), objects.end());
    out.clear();
    if (run(link, &out) != 0) {
        *err = "linking failed: " + tail(out);
        return false;
    }

    // Does it load, and is it a grammar this tree-sitter can use?
    void* lib = dlopen(built.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        *err = std::string("the built grammar does not load: ") + dlerror();
        return false;
    }
    using Entry = const TSLanguage* (*)();
    const std::string symbol = grammar_symbol(g.name);
    const Entry entry = reinterpret_cast<Entry>(dlsym(lib, symbol.c_str()));
    const u32 abi = entry ? ts_language_abi_version(entry()) : 0;
    dlclose(lib);
    if (!entry) {
        *err = "the built grammar has no " + symbol + "()";
        return false;
    }
    if (abi < TREE_SITTER_MIN_COMPATIBLE_LANGUAGE_VERSION || abi > TREE_SITTER_LANGUAGE_VERSION) {
        *err = "the grammar is version " + std::to_string(abi) + " of the grammar format; this tree-sitter reads " +
               std::to_string(TREE_SITTER_MIN_COMPATIBLE_LANGUAGE_VERSION) + " to " + std::to_string(TREE_SITTER_LANGUAGE_VERSION);
        return false;
    }

    // Into place: the query (after the queries it builds on), the grammar,
    // and a note of where they came from. Each is written beside its final
    // name and renamed, so a half-written file is never there to be read.
    // (A query that names what it inherits already, as Neovim's do, keeps its own line.)
    if (!g.inherits.empty() && !(query.starts_with(';') && query.substr(0, query.find('\n')).find("inherits:") != std::string::npos)) {
        std::string head = "; inherits: ";
        for (size_t i = 0; i < g.inherits.size(); ++i) head += (i ? "," : "") + g.inherits[i];
        query = head + "\n" + query;
    }
    const std::string query_path = dir + "/queries/" + g.name + "/highlights.scm", parser_path = dir + "/parsers/" + g.name + ".so";
    for (const auto& [file, text] : {std::pair<const char*, const std::string&>{"/injections.scm", injections}, {"/highlights-more.scm", more}}) {
        const std::string path = dir + "/queries/" + g.name + file;
        if (text.empty()) std::remove(path.c_str());
        else if (!write_file(path + ".new", text) || rename((path + ".new").c_str(), path.c_str()) != 0) {
            *err = "cannot write into " + dir;
            return false;
        }
    }
    if (!write_file(query_path + ".new", query) || rename((query_path + ".new").c_str(), query_path.c_str()) != 0 ||
        rename(built.c_str(), parser_path.c_str()) != 0 || !write_file(dir + "/parsers/" + g.name + ".rev", stamp_of(g))) {
        *err = "cannot write into " + dir;
        return false;
    }
    tell("installed " + g.name);
    return true;
}
#endif

bool install_with_parents(const std::vector<GrammarSource>& list, const std::string& name, std::string* err,
                          const std::function<void(const std::string&)>& say, int depth) {
#if defined(_WIN32)
    (void)list;
    (void)name;
    (void)say;
    (void)depth;
    *err = "installing grammars is not available on Windows yet";
    return false;
#else
    const GrammarSource* g = find_grammar(list, name);
    if (!g) {
        *err = "blit does not know where to get a grammar for " + name + "; blit.opt.syntax.grammars." + name + " in init.lua can say";
        return false;
    }
    if (depth > 4) {
        *err = "grammars inherit from each other in a circle";
        return false;
    }
    for (const std::string& parent : g->inherits) {
        const GrammarSource* p = find_grammar(list, parent);
        if (p && grammar_state(*p) == GrammarState::kInstalled) continue;
        if (!install_with_parents(list, parent, err, say, depth + 1)) {
            *err = "needs " + parent + " first: " + *err;
            return false;
        }
    }
    if (!install_one(*g, err, say)) return false;
    // (What it is installed along with: its file still coloured without one that fails.)
    for (const std::string& w : g->with) {
        const GrammarSource* x = find_grammar(list, w);
        std::string ignored;
        if (x && grammar_state(*x) != GrammarState::kInstalled) install_one(*x, &ignored, say);
    }
    return true;
#endif
}

}  // namespace

namespace {

GrammarState grammar_state_in(const std::string& dir, const GrammarSource& g) {
    std::string stamp;
    if (dir.empty() || !read_file(dir + "/parsers/" + g.name + ".rev", &stamp)) return GrammarState::kMissing;
    FILE* parser = std::fopen((dir + "/parsers/" + g.name + ".so").c_str(), "rb");
    if (!parser) return GrammarState::kMissing;
    std::fclose(parser);
    FILE* query = std::fopen((dir + "/queries/" + g.name + "/highlights.scm").c_str(), "rb");
    if (!query) return GrammarState::kMissing;
    std::fclose(query);
    return stamp == stamp_of(g) ? GrammarState::kInstalled : GrammarState::kOutdated;
}

}  // namespace

// (Installed where grammars are installed into, or carried by the release
// at the revision the list asks for.)
GrammarState grammar_state(const GrammarSource& g) {
    if (g.repo.empty() && own_grammar(g.name)) return GrammarState::kInstalled;
    const GrammarState own = grammar_state_in(grammar_install_dir(), g);
    if (own == GrammarState::kInstalled) return own;
    const GrammarState carried = grammar_state_in(bundled_grammar_dir(), g);
    return carried == GrammarState::kInstalled ? carried : own;
}

bool grammar_superseded(const std::vector<GrammarSource>& from_settings, const std::string& name) {
    // (The settings' are filled in from the built-in ones: a whole list made, so only where they have this one.)
    const std::vector<GrammarSource> asked = find_grammar(from_settings, name) ? grammar_list(from_settings) : std::vector<GrammarSource>();
    const GrammarSource* g = find_grammar(asked.empty() ? builtin_grammars() : asked, name);
    return g && grammar_state_in(grammar_dir(), *g) == GrammarState::kOutdated && grammar_state_in(bundled_grammar_dir(), *g) == GrammarState::kInstalled;
}

bool install_grammar(const std::vector<GrammarSource>& list, const std::string& name, std::string* err,
                     const std::function<void(const std::string&)>& say) {
    std::string local;
    if (const GrammarSource* g = find_grammar(list, grammar_parser(list, name)); g && g->repo.empty() && own_grammar(g->name)) return true;
    return install_with_parents(list, grammar_parser(list, name), err ? err : &local, say, 0);
}

int install_grammars_command(const std::vector<GrammarSource>& list, std::vector<std::string> names) {
    if (std::find(names.begin(), names.end(), "all") != names.end()) {
        names.clear();
        for (const GrammarSource& g : list) names.push_back(g.name);
    }
    int failed = 0;
    for (const std::string& name : names) {
        const GrammarSource* g = find_grammar(list, grammar_parser(list, name));  // (an alias: the grammar it uses)
        if (g && grammar_state(*g) == GrammarState::kInstalled) {
            std::printf("%-13s already installed\n", name.c_str());
            continue;
        }
        std::string err;
        const bool ok = install_grammar(list, name, &err, [&](const std::string& step) {
            std::printf("%-13s %s\n", name.c_str(), step.c_str());
            std::fflush(stdout);
        });
        if (!ok) {
            std::printf("%-13s FAILED: %s\n", name.c_str(), err.c_str());
            ++failed;
        }
    }
    return failed ? 1 : 0;
}

void print_grammars(const std::vector<GrammarSource>& list) {
    std::printf("grammars are installed into %s\n", grammar_install_dir().c_str());
    if (const std::string carried = bundled_grammar_dir(); !carried.empty()) std::printf("and this release carries its own, in %s\n", carried.c_str());
    for (const GrammarSource& g : list) {
        if (!g.parser.empty()) {
            std::printf("  %-13s %-10s the %s grammar\n", g.name.c_str(), "", grammar_parser(list, g.name).c_str());
            continue;
        }
        if (g.repo.empty() && own_grammar(g.name)) {
            std::printf("  %-13s %-10s part of blit\n", g.name.c_str(), "installed");
            continue;
        }
        const GrammarState st = grammar_state(g);
        std::printf("  %-13s %-10s %s%s%s @ %.12s\n", g.name.c_str(),
                    st == GrammarState::kInstalled ? "installed" : st == GrammarState::kOutdated ? "outdated" : "-", g.repo.c_str(),
                    g.path.empty() ? "" : "/", g.path.c_str(), g.rev.c_str());
    }
}

// ---------------------------------------------------------------- in the background

struct GrammarInstaller::State {
    std::mutex mu;
    std::condition_variable cv;
    struct Job {
        std::vector<GrammarSource> list;
        std::string name;
    };
    std::vector<Job> queue;
    std::vector<Done> done;
    std::vector<std::string> asked;  // queued, under way or failed: not to be queued again
    std::string current;
    std::function<void()> notify;
    bool stop = false, running = false;

    static void work(std::shared_ptr<State> s) {
        thread_soon(Soon::kBackground);
        for (;;) {
            Job job;
            {
                std::unique_lock lock(s->mu);
                if (s->stop || s->queue.empty()) {
                    s->running = false;
                    s->current.clear();
                    return;
                }
                job = std::move(s->queue.front());
                s->queue.erase(s->queue.begin());
                s->current = job.name;
            }
            Done d;
            d.name = job.name;
            d.ok = install_grammar(job.list, job.name, &d.message);
            std::function<void()> notify;
            {
                std::lock_guard lock(s->mu);
                // A success may be asked for again later (after an update);
                // a failure stays on the list until forgive().
                if (d.ok) std::erase(s->asked, d.name);
                s->done.push_back(std::move(d));
                notify = s->notify;
            }
            if (notify) notify();
        }
    }
};

GrammarInstaller::GrammarInstaller() : s_(std::make_shared<State>()) {}

GrammarInstaller::~GrammarInstaller() {
    // A fetch or compile under way is left to finish on its own; the thread
    // holds the state it needs and the program does not wait for it.
    std::lock_guard lock(s_->mu);
    s_->stop = true;
    s_->queue.clear();
    s_->notify = nullptr;
}

void GrammarInstaller::set_notify(std::function<void()> fn) {
    std::lock_guard lock(s_->mu);
    s_->notify = std::move(fn);
}

void GrammarInstaller::request(const std::vector<GrammarSource>& list, const std::string& name) {
    std::lock_guard lock(s_->mu);
    if (std::find(s_->asked.begin(), s_->asked.end(), name) != s_->asked.end()) return;
    s_->asked.push_back(name);
    s_->queue.push_back({list, name});
    if (!s_->running) {
        s_->running = true;
        thread_start(State::work, s_).detach();
    }
}

void GrammarInstaller::forgive() {
    std::lock_guard lock(s_->mu);
    std::erase_if(s_->asked, [&](const std::string& n) {
        if (n == s_->current) return false;
        for (const State::Job& j : s_->queue)
            if (j.name == n) return false;
        return true;
    });
}

std::vector<GrammarInstaller::Done> GrammarInstaller::poll() {
    std::lock_guard lock(s_->mu);
    std::vector<Done> out;
    out.swap(s_->done);
    return out;
}

std::string GrammarInstaller::current() const {
    std::lock_guard lock(s_->mu);
    return s_->current;
}

bool GrammarInstaller::busy() const {
    std::lock_guard lock(s_->mu);
    return !s_->queue.empty() || !s_->current.empty() || !s_->done.empty();
}

}  // namespace blit

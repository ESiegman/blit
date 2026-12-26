// The syntax engine (src/syntax): what makes a comment in a language, which
// grammar reads it, and what a highlight query's patterns match. What needs
// a grammar takes Python's, C++'s and Markdown's from the data folder blit
// uses (`blit --install-grammar`), and is left out where they are not
// installed. (Colours in the window: tests/drive/langs.py.)
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <sys/wait.h>
#include <unistd.h>

#include "grammars.hpp"
#include "syntax.hpp"

using namespace blit;
namespace fs = std::filesystem;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static void write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path) << text;
}

// ---------------------------------------------------------------- comments

static void comments() {
    GrammarSource own;
    own.name = "blk", own.parser = "c", own.comment = "/* %s */";
    GrammarSource alias;
    alias.name = "kernel", alias.parser = "cuda";
    GrammarSource python;
    python.name = "python", python.comment = "#:";
    const std::vector<GrammarSource> settings = {own, alias, python};
    const auto of = [&](const char* lang, const std::vector<GrammarSource>& s) {
        const CommentMarks m = comment_marks(s, lang);
        return m.left + "|" + m.right + "|" + line_comment(s, lang);
    };
    check("C++", of("cpp", {}), "// ||//");
    check("MATLAB, from the grammar list", of("matlab", {}), "% ||%");
    check("HTML: no line comment", of("html", {}), "<!-- | -->|");
    check("JSON: none", of("json", {}), "||");
    check("the settings' for a language of theirs", of("blk", settings), "/* | */|");
    check("over blit's own", of("python", settings), "#: ||#:");
    check("an alias with none: its grammar's", of("kernel", settings), "// ||//");
}

// ---------------------------------------------------------------- a Syntax let go of

static void detached() {
    TextReader r;
    r.lang = "sections", r.name = "Sections", r.styles = {"keyword"};
    r.is_file = [](std::string_view) { return false; };
    r.read = [](std::string_view text) {
        TextRead t;
        t.off = {0}, t.style = {1};
        SyntaxScope s;
        s.start = 0, s.end = text.size();
        t.shape.scopes.push_back(s);
        return t;
    };
    text_reader_add(r);
    Editor ed;
    ed.open_bytes("a.sections", "one\ntwo\n");
    Syntax s;
    s.attach(ed.buf, "sections", {});
    s.want(ed.buf, 0, 2);
    s.wait_idle();
    s.poll();
    check("its definitions", std::to_string(s.structure().scopes.size()), "1");
    const u64 gen = s.structure_generation();
    s.detach();
    check("let go of with the language", std::to_string(s.structure().scopes.size()) + (s.structure_generation() != gen ? " another" : " the same"), "0 another");
}

// ---------------------------------------------------------------- with grammars

// The style of the byte at `what` in a text, coloured by itself.
static std::string style_at(const std::string& lang, const std::string& text, const std::string& what, const SyntaxOptions& opt) {
    std::vector<u8> styles;
    std::vector<std::string> names;
    if (!Syntax::highlight_text(lang, text, opt, &styles, &names)) return "no grammar";
    return names[styles[text.find(what)]];
}

// The same in a file open in the window, where a code block is its language's.
static std::string style_in_file(const std::string& lang, const std::string& text, const std::string& what, const std::string& want, const SyntaxOptions& opt) {
    Editor ed;
    ed.open_bytes("a.md", text);
    Syntax s;
    if (!s.attach(ed.buf, lang, opt)) return "no grammar";
    // (Another language's grammar inside it may still be compiling: a moment later, then.)
    std::string got;
    for (int i = 0; !got.starts_with(want) && i < 200; ++i) {
        s.want(ed.buf, 0, ed.buf.line_count());
        s.wait_idle();
        s.poll();
        const Highlights& h = s.highlights();
        if (const size_t mark = h.upper(text.find(what))) got = s.style_names()[h.style[mark - 1]];
        if (!got.starts_with(want)) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return got.starts_with(want) ? want : got;
}

static fs::path real_data() { return grammar_dir(); }

// A grammar of the machine's put into another data folder, as `rev` (its own: "").
static void give(const fs::path& to, const std::string& lang) {
    const fs::path from = real_data();
    fs::create_directories(to / "parsers");
    fs::create_directories(to / "queries");
    for (const char* end : {".so", ".rev"}) fs::copy(from / "parsers" / (lang + end), to / "parsers" / (lang + end));
    fs::copy(from / "queries" / lang, to / "queries" / lang, fs::copy_options::recursive);
}

// This program run again as `program`, for one case, with a data folder of its own.
static void again(const fs::path& program, const char* which, const fs::path& data) {
    std::fflush(stdout);
    const pid_t pid = fork();
    if (pid == 0) {
        setenv("XDG_DATA_HOME", data.c_str(), 1);
        execl(program.c_str(), program.c_str(), "--case", which, static_cast<char*>(nullptr));
        _exit(127);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    if (status) ++failed, std::printf("(in the case %s)\n", which);
}

static void with_grammars(const fs::path& self) {
    const auto have = [](const char* lang) { return Syntax::installed(lang, {}) && fs::exists(real_data() / "queries" / lang); };
    const fs::path dir = fs::temp_directory_path() / ("syntax_test." + std::to_string(getpid()));
    if (have("python")) {
        // An older copy installed, the release beside it with the one asked for.
        const fs::path data = dir / "old/blit";
        write(data / "parsers/python.so", "not a library");
        write(data / "parsers/python.rev", "an older one");
        write(data / "queries/python/highlights.scm", "(comment) @comment\n");
#if defined(__APPLE__)
        give(dir / "release/Resources", "python");
#else
        give(dir / "release/share/blit", "python");
#endif
        fs::create_directories(dir / "release/bin");
        fs::copy_file(self, dir / "release/bin/blit");
        again(dir / "release/bin/blit", "upgraded", dir / "old");

        SyntaxOptions opt;
        opt.query_dirs = {(dir / "vim").string()};
        write(dir / "vim/python/highlights.scm", "((identifier) @constant (#vim-match? @constant \"<(red|blue)>\"))\n((identifier) @string (#vim-match? @string \"\\\\C^X+$\"))\n");
        const std::string text = "red = blues\nXX = xx\n";
        check("#vim-match? reads its pattern as Vim does, very magic", style_at("python", text, "red", opt), "constant");
        check("a word's end in it", style_at("python", text, "blues", opt), "");
        check("and its capitals", style_at("python", text, "XX", opt) + "|" + style_at("python", text, "xx", opt), "string|");
    } else {
        std::printf("(no python grammar: what needs it left out)\n");
    }
    if (have("cpp") && have("c")) {
        give(dir / "cpp/blit", "cpp");
        give(dir / "cpp/blit", "c");
        again(self, "cuda", dir / "cpp");
    } else {
        std::printf("(no C++ grammar: what needs it left out)\n");
    }
    if (have("markdown") && have("python")) {
        Config cfg;
        GrammarSource g;
        g.name = "recipe", g.parser = "python", g.extensions = {"rcp"};
        cfg.grammars.push_back(g);
        check("a code block's language by its name", style_in_file("markdown", "# A\n\n```python\nx = 1  # here\n```\n", "# here", "comment", syntax_options(cfg)), "comment");
        check("a code block named by an ending of the settings'", style_in_file("markdown", "# A\n\n```rcp\nx = 1  # here\n```\n", "# here", "comment", syntax_options(cfg)), "comment");
    } else {
        std::printf("(no Markdown grammar: what needs it left out)\n");
    }
    fs::remove_all(dir);
}

int main(int argc, char** argv) {
    if (argc == 3) {
        const std::string which = argv[2];
        if (which == "upgraded") check("the release's grammar over an older one installed", style_at("python", "x = 1  # c", "# c", {}).substr(0, 7) + " " + (style_at("python", "x = 1", "1", {}).empty() ? "old" : "new"), "comment new");
        if (which == "cuda") check("CUDA with C++'s grammar alone", style_at("cuda", "int x;  // c", "// c", {}).substr(0, 7) + " " + Syntax::language_named("cuda", {}, {}), "comment cpp");
        return failed ? 1 : 0;
    }
    comments();
    detached();
    with_grammars(fs::absolute(argv[0]));
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("syntax: all passed\n");
    return failed ? 1 : 0;
}

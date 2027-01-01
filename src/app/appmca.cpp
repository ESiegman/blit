// "Analyze the throughput of the selected instructions (llvm-mca)": the
// assembly tab's selected lines (or, in the file, the assembly of its
// selected lines; with no selection, the block the cursor is in, from one
// label to the next) given to llvm-mca, for the target and CPU the file's
// compile command builds for (mca.hpp). An assembly file's own lines are
// given to it as they are, for what its RUN line, its compile command or its
// text says (mca_source). Its report in a tab of its own (the timeline, each
// instruction's resources, the bottleneck analysis); what it comes to said
// in one line.
#include <algorithm>
#include <functional>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "appfilecompile.hpp"
#include "appmca.hpp"
#include "asmtab.hpp"
#include "build.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "mca.hpp"
#include "missing.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

// Some instructions to be given to llvm-mca.
struct McaFeature::Ask {
    std::string path;                // the file they are of ("": one not saved)
    std::string file;                // its name
    std::string what;                // which of its lines
    std::string made;                // what they were made with, or are read by: " (build, -O3)"
    std::string as;                  // what is said of that with the result ("": nothing)
    std::string input;
    std::vector<u32> line;           // each line's of the input in the file, from 0 (an assembly file's)
    std::vector<std::string> flags;  // the target and the options
    OwnCompilers own;
};

namespace {

// The command that tells a file's target. (A GCC as it is built is not named
// for its target: by the compiler whose place it took.)
std::vector<std::string> target_command(std::vector<std::string> command, const OwnCompilers& own) {
    for (const OwnCompiler& o : own.all)
        if (o.first && !command.empty() && command[0] == o.words[0] && !o.clang && !own.was.empty()) command[0] = own.was[0];
    return command;
}

}  // namespace

void McaFeature::analyze(const Compile& compile, std::optional<std::pair<u64, u64>> visual) {
    Doc* d = docs_.front_doc();
    u64 lo = d->ed.buf.line_of(d->ed.cursor()), hi = lo;
    if (!visual && d->ed.has_selection()) visual = {d->ed.sel_min(), d->ed.sel_max()};
    const bool chosen = visual.has_value();
    if (visual) {
        const auto [a, b] = *visual;
        lo = d->ed.buf.line_of(a), hi = d->ed.buf.line_of(b);
        if (hi > lo && b == d->ed.buf.line_start(hi)) --hi;
    }
    if (!d->asmv && d->has_own_text() && (d->lang.empty() ? docs_.doc_language(*d) : d->lang) == "asm") return analyze_file(*d, lo, hi, chosen, compile);
    Doc* tab = perf_.asm_tab_of(d);
    if (!tab || !tab->asmv || tab->asmv->kind != AsmKind::kAssembly || tab->asmv->vendor || !tab->asmv->program.empty())
        return status_.notify("No assembly beside this file: Show the assembly beside the file first (llvm-mca models a CPU's, not a GPU's)", 1);
    const AsmTab& t = *tab->asmv;
    // The assembly's lines: the tab's own chosen, or those of the file's lines chosen.
    const u64 count = tab->ed.buf.line_count();
    auto text_of = [&](u64 l) {
        const u64 s = tab->ed.buf.line_start(l);
        return tab->ed.buf.text(s, tab->ed.line_end(l) - s);
    };
    auto is_label = [&](u64 l) {
        const std::string s = text_of(l);
        return !s.empty() && s.back() == ':' && s.front() != ' ' && s.front() != '\t';
    };
    std::vector<std::string> lines;
    std::string what;
    if (d == tab) {
        if (!chosen) {  // (the block the cursor is in: from the label before it to the next)
            while (lo > 0 && !is_label(lo)) --lo;
            while (hi + 1 < count && !is_label(hi + 1)) ++hi;
        }
        for (u64 l = lo; l <= hi && l < count; ++l) lines.push_back(text_of(l));
        what = "lines " + std::to_string(lo + 1) + "\xE2\x80\x93" + std::to_string(hi + 1) + " of its assembly";
    } else {
        for (u64 l = 0; l < count && l < t.line.size(); ++l)
            if (t.line[l] >= lo + 1 && t.line[l] <= hi + 1) lines.push_back(text_of(l));
        what = lo == hi ? "line " + std::to_string(lo + 1) : "lines " + std::to_string(lo + 1) + "\xE2\x80\x93" + std::to_string(hi + 1);
    }
    const std::string input = mca_input(lines);
    if (input.empty()) return status_.notify("No instructions there: choose lines of the assembly (or of the file) that have some", 1);
    std::string why;
    std::vector<std::string> flags = mca_flags(target_command(t.argv, t.own), &why);
    if (!why.empty()) return status_.notify(why, 1);
    if (is_remote(t.path)) mca_elsewhere(&flags);
    Ask ask;
    ask.path = t.path, ask.file = path_base(t.path), ask.what = what, ask.input = input, ask.flags = std::move(flags), ask.own = t.own;
    // (What its assembly was made with: as its tab's heading says, after the file's name.)
    if (const size_t paren = tab->title.find(" ("); paren != std::string::npos) ask.made = tab->title.substr(paren);
    run(std::move(ask));
}

// An assembly file's own lines: its compile command looked for, then what
// llvm-mca is given read from its text as it is in the editor, on a worker.
void McaFeature::analyze_file(const Doc& d, u64 lo, u64 hi, bool chosen, const Compile& compile) {
    McaAsk of;
    of.from = static_cast<u32>(lo), of.to = static_cast<u32>(hi), of.chosen = chosen, of.far = is_remote(d.ed.path);
    const std::string path = d.ed.path.empty() || is_remote(d.ed.path) ? d.ed.path : full_path(d.ed.path);
    auto read = [this, of, path, text = d.ed.buf.text(0, d.ed.buf.size())](FileCompile c) mutable {
        if (c.found) of.compile = target_command(std::move(c.command), c.own);
        of.extra = std::move(c.extra);
        tasks_.job([this, of = std::move(of), path, text = std::move(text), own = std::move(c.own)](const std::stop_token&) -> std::function<void()> {
            return [this, path, own, s = mca_source(text, of)]() mutable {
                if (!s.why.empty()) return status_.notify(s.why, 1);
                Ask ask;
                ask.path = path, ask.file = path.empty() ? "untitled" : std::string(path_base(path)), ask.own = std::move(own);
                ask.what = s.piece.from == s.piece.to ? "line " + std::to_string(s.piece.from + 1) : "lines " + std::to_string(s.piece.from + 1) + "\xE2\x80\x93" + std::to_string(s.piece.to + 1);
                ask.made = " (" + s.by + ")";
                if (s.guessed) ask.as = ", " + s.by;
                ask.input = std::move(s.piece.input), ask.line = std::move(s.piece.line), ask.flags = std::move(s.flags);
                run(std::move(ask));
            };
        });
    };
    if (path.empty()) return read({});
    compile(path, std::move(read));
}

void McaFeature::run(Ask ask) {
    const std::string mca = llvm_program(ask.own, "llvm-mca");
    if (mca.empty()) return status_.notify(not_installed("llvm-mca", "") + " (LLVM's: in a build that compiler.builds names, on the PATH, Homebrew's llvm, or ROCm's)", 1);
    const std::string in = cache_dir() + "/mca/input.s";
    std::string werr0;
    if (!fs_mkdirs(parent_of(in), &werr0) || !fs_write(in, ask.input, &werr0)) return status_.notify("Cannot write llvm-mca's input: " + werr0, 1);
    std::vector<std::string> argv = {mca}, views = mca_views(ask.flags);
    argv.insert(argv.end(), std::make_move_iterator(ask.flags.begin()), std::make_move_iterator(ask.flags.end()));
    argv.insert(argv.end(), std::make_move_iterator(views.begin()), std::make_move_iterator(views.end()));
    argv.push_back(in);
    std::string shown = ask.own.called(mca);
    for (size_t i = 1; i + 1 < argv.size(); ++i) shown += " " + argv[i];
    status_.notify("llvm-mca on " + ask.file + "'s " + ask.what + "\xE2\x80\xA6");
    tasks_.host_run("", std::move(argv), parent_of(in), [this, ask = std::move(ask), shown](int code, const std::string& out, const std::string& err) {
        if (code != 0 || out.empty()) return status_.notify((ask.line.empty() ? "llvm-mca: " : "llvm-mca on " + ask.file + ": ") + mca_error(err, ask.line), 1);
        McaSummary s;
        mca_summary(out, &s);
        const std::string head = shown + "\n" + ask.file + ask.made + ", " + ask.what + ":\n\n" + ask.input + "\n";
        const std::string path = cache_dir() + "/mca/" + ask.file + " throughput.txt";
        std::string werr;
        if (!fs_write(path, head + out + (err.empty() ? "" : "\n" + err), &werr)) return status_.notify("Cannot write the report: " + werr, 1);
        docs_.open_file(path.c_str());
        said_ = mca_line(s);
        status_.notify(ask.file + ", " + ask.what + ask.as + ": " + said_);
    });
}

}  // namespace blit

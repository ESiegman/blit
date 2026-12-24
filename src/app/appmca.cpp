// "Analyze the throughput of the selected instructions (llvm-mca)": the
// assembly tab's selected lines (or, in the file, the assembly of its
// selected lines; with no selection, the block the cursor is in, from one
// label to the next) given to llvm-mca, for the target and CPU the file's
// compile command builds for (mca.hpp). Its report in a tab of its own
// (the timeline, each instruction's resources, the bottleneck analysis);
// what it comes to said in one line.
#include <algorithm>

#include "appmca.hpp"
#include "asmtab.hpp"
#include "build.hpp"
#include "doc.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "mca.hpp"
#include "missing.hpp"
#include "remote.hpp"

namespace blit {

namespace {

// llvm-mca here: the PATH's (or a versioned one's, the newest), else
// Homebrew's LLVM's, else ROCm's.
std::string mca_find() {
    if (!Engine::which("", "llvm-mca").empty()) return "llvm-mca";
    for (int v = 24; v >= 14; --v)
        if (const std::string n = "llvm-mca-" + std::to_string(v); !Engine::which("", n).empty()) return n;
    for (const char* p : {"/opt/homebrew/opt/llvm/bin/llvm-mca", "/usr/local/opt/llvm/bin/llvm-mca", "/opt/rocm/llvm/bin/llvm-mca", "/usr/lib/llvm/bin/llvm-mca"})
        if (fs_kind(p) == 1) return p;
    return {};
}

}  // namespace

void McaFeature::analyze() {
    Doc* d = docs_.front_doc();
    Doc* tab = perf_.asm_tab_of(d);
    if (!tab || !tab->asmv || tab->asmv->kind != AsmKind::kAssembly || tab->asmv->vendor || !tab->asmv->program.empty())
        return status_.notify("No assembly beside this file: Show the assembly beside the file first (llvm-mca models a CPU's, not a GPU's)", 1);
    const AsmTab& t = *tab->asmv;
    const Editor& ed = d->ed;
    u64 lo = ed.buf.line_of(ed.cursor()), hi = lo;
    if (ed.has_selection()) {
        const u64 a = std::min(ed.cursor(), ed.anchor()), b = std::max(ed.cursor(), ed.anchor());
        lo = ed.buf.line_of(a), hi = ed.buf.line_of(b);
        if (hi > lo && b == ed.buf.line_start(hi)) --hi;
    }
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
        if (!ed.has_selection()) {  // (the block the cursor is in: from the label before it to the next)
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
    std::vector<std::string> flags = mca_flags(t.argv, &why);
    if (!why.empty()) return status_.notify(why, 1);
    const std::string mca = mca_find();
    if (mca.empty()) return status_.notify(not_installed("llvm-mca", "") + " (LLVM's: on the PATH, Homebrew's llvm, or ROCm's)", 1);
    std::string host, there;
    if (split_remote(t.path, &host, &there) && std::ranges::find(flags, std::string("-mcpu=native")) != flags.end())
        std::erase(flags, std::string("-mcpu=native"));  // (another machine's file: this machine's CPU is not its; llvm-mca's generic model)
    const std::string file = t.path.substr(t.path.find_last_of('/') + 1);
    const std::string in = cache_dir() + "/mca/input.s";
    std::string werr0;
    if (!fs_mkdirs(parent_of(in), &werr0) || !fs_write(in, input, &werr0)) return status_.notify("Cannot write llvm-mca's input: " + werr0, 1);
    std::vector<std::string> argv = {mca};
    for (std::string& f : flags) argv.push_back(std::move(f));
    for (const char* f : {"-iterations=100", "-bottleneck-analysis", "-timeline", "-timeline-max-iterations=3"}) argv.emplace_back(f);
    argv.push_back(in);
    std::string shown;
    for (size_t i = 1; i + 1 < argv.size(); ++i) shown += " " + argv[i];
    status_.notify("llvm-mca on " + file + "'s " + what + "\xE2\x80\xA6");
    tasks_.host_run("", std::move(argv), parent_of(in), [this, file, what, shown, input](int code, const std::string& out, const std::string& err) {
        if (code != 0 || out.empty()) return status_.notify("llvm-mca: " + (err.empty() ? std::string("it failed") : err.substr(0, err.find('\n'))), 1);
        McaSummary s;
        mca_summary(out, &s);
        const std::string head = "llvm-mca" + shown + "\n" + file + ", " + what + ":\n\n" + input + "\n";
        const std::string path = cache_dir() + "/mca/" + file + " throughput.txt";
        std::string werr;
        if (!fs_write(path, head + out + (err.empty() ? "" : "\n" + err), &werr)) return status_.notify("Cannot write the report: " + werr, 1);
        docs_.open_file(path.c_str());
        said_ = mca_line(s);
        status_.notify(file + ", " + what + ": " + said_);
    });
}

}  // namespace blit

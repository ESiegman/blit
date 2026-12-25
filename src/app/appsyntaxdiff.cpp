// "Git: Compare the file by its syntax with a commit…" (syntaxdiff.hpp):
// the file in front as it is against a commit's version (HEAD unless
// another is typed), definition by definition, as the grammar finds them
// in each; the report in the project's state folder, shown.
#include <memory>

#include "appsyntaxdiff.hpp"
#include "buffer.hpp"
#include "fsio.hpp"
#include "grammars.hpp"
#include "syntax.hpp"
#include "syntaxdiff.hpp"
#include "vcs.hpp"

namespace blit {

namespace {

std::vector<SynDef> defs_of(const SyntaxStructure& s) {
    std::vector<SynDef> out;
    for (const SyntaxScope& c : s.scopes) {
        if (c.name.empty()) continue;
        out.push_back({c.name, c.kind, c.depth, c.start, c.end});
    }
    return out;
}

}  // namespace

void SyntaxDiffFeature::pick() {
    const std::string full = docs_.front_file();
    if (full.empty()) return status_.notify("Compare by syntax: open the file to compare");
    const GitSummary g = repo_.git_summary();
    if (!g.repo || !full.starts_with(g.root + "/")) return status_.notify("Compare by syntax: the file is in no git repository");
    status_.ask("Compare " + full.substr(full.rfind('/') + 1) + " by its syntax with the version of (a commit, a branch, a tag)", repo_.git_vcs().base(), [this, full](const std::string& rev) {
        if (!rev.empty()) show(full, rev);
    });
}

void SyntaxDiffFeature::show(const std::string& full, const std::string& rev) {
    const GitSummary g = repo_.git_summary();
    if (!g.repo || !full.starts_with(g.root + "/")) return;
    const std::string rel = full.substr(g.root.size() + 1);
    repo_.git_ask(repo_.git_vcs().file_at(rev, rel), "show " + rev + ":" + rel, [this, full, rev, rel, root = g.root](bool ok, std::string was) {
        if (!ok) return status_.notify("Compare by syntax: " + rel + " is not in " + rev, 1);
        if (!docs_.is_open(full)) return status_.notify("Compare by syntax: " + rel + " is no longer open");
        std::string lang, text;
        SyntaxStructure now, then;
        const SyntaxRead read = docs_.syntax_of(full, &lang, &text, &now);
        if (read == SyntaxRead::kLate) return status_.notify("Compare by syntax: " + rel + " took too long to parse", 1);
        if (read != SyntaxRead::kRead) return status_.notify("Compare by syntax: no grammar for " + rel + " (\"Install a grammar\" adds one)");
        // The commit's version parsed the same way, beside.
        SyntaxOptions so;
        so.parser_dirs = workspace_.config().parser_dirs;
        so.query_dirs = workspace_.config().query_dirs;
        so.parsers = grammar_parsers(grammar_list(workspace_.config().grammars));
        so.max_bytes = ~0ull;
        Buffer old;
        old.load_bytes(was);
        Syntax parse;
        if (!parse.attach(old, lang, so)) return status_.notify("Compare by syntax: the grammar for " + lang + " could not be loaded", 1);
        parse.want(old, 0, old.line_count());
        if (!parse.ask_all(old, &then, 10'000)) return status_.notify("Compare by syntax: " + rev + "'s version took too long to parse", 1);
        parse.detach();
        const std::vector<SynChange> rows = syntax_diff(lang, was, defs_of(then), text, defs_of(now));
        const std::string md = syntax_diff_markdown(rel, rev, rows);
        std::string err;
        const std::string dir = project_state(root, "git");
        (void)fs_mkdirs(dir, &err);  // (what is made in it says if this failed)
        std::string name = rel;
        std::ranges::replace(name, '/', '-');
        const std::string path = dir + "/syntax-diff-" + name + ".md";
        if (!fs_write(path, md, &err)) return status_.notify("Could not write " + path + ": " + err, 1);
        if (!panels_.open_report(path, nullptr)) return;
        size_t n = 0;
        for (const SynChange& c : rows) n += c.kind != SynChange::kSame || c.moved;
        status_.notify(rows.empty() ? rel + ": only white space differs from " + rev : rel + ": " + std::to_string(n) + (n == 1 ? " definition differs" : " definitions differ") + " from " + rev + ", by its syntax");
    });
}

}  // namespace blit

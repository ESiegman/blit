// "Git: Compare the file by its syntax with a commit…" (syntaxdiff.hpp):
// the file in front as it is against a commit's version (HEAD unless
// another is typed), definition by definition, as the grammar finds them
// in each; the report in the project's state folder, shown.
#include "app.hpp"
#include "buffer.hpp"
#include "fsio.hpp"
#include "grammars.hpp"
#include "syntax.hpp"
#include "syntaxdiff.hpp"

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

void App::syntax_diff_pick() {
    const Doc& d = *pane_->doc;
    if (d.ed.path.empty() || !d.title.empty()) return notify("Compare by syntax: open the file to compare");
    const GitSummary g = git_summary();
    const std::string full = full_path(d.ed.path);
    if (!g.repo || !full.starts_with(g.root + "/")) return notify("Compare by syntax: the file is in no git repository");
    find_choose(kFindInput, "Compare " + full.substr(full.rfind('/') + 1) + " by its syntax with the version of (a commit, a branch, a tag)", "HEAD", [this, full](const std::string& rev) {
        if (!rev.empty()) syntax_diff_show(full, rev);
    });
}

void App::syntax_diff_show(const std::string& full, const std::string& rev) {
    const GitSummary g = git_summary();
    if (!g.repo || !full.starts_with(g.root + "/")) return;
    const std::string rel = full.substr(g.root.size() + 1);
    git_ask({"show", rev + ":" + rel}, "show " + rev + ":" + rel, [this, full, rev, rel, root = g.root](bool ok, std::string was) {
        if (!ok) return notify("Compare by syntax: " + rel + " is not in " + rev, 1);
        Doc* d = nullptr;
        for (const std::unique_ptr<Pane>& p : panes_)
            for (const std::shared_ptr<Doc>& o : p->docs)
                if (!d && !o->ed.path.empty() && full_path(o->ed.path) == full) d = o.get();
        if (!d) return notify("Compare by syntax: " + rel + " is no longer open");
        const u64 first_nl = d->ed.buf.line_start(1);
        const std::string first = d->ed.buf.text(0, first_nl);
        const std::string lang = d->lang.empty() ? Syntax::language_for(d->ed.path, first, cfg_.grammars) : d->lang;
        SyntaxStructure now, then;
        if (lang.empty() || !d->syntax.active() || !d->syntax.ask_all(d->ed.buf, &now, 5'000)) return notify("Compare by syntax: no grammar for " + rel + " (\"Install a grammar\" adds one)");
        // The commit's version parsed the same way, beside.
        SyntaxOptions so;
        so.parser_dirs = cfg_.parser_dirs;
        so.query_dirs = cfg_.query_dirs;
        so.parsers = grammar_parsers(grammar_list(cfg_.grammars));
        so.max_bytes = ~0ull;
        Buffer old;
        old.load_bytes(was);
        Syntax parse;
        if (!parse.attach(old, lang, so)) return notify("Compare by syntax: the grammar for " + lang + " could not be loaded", 1);
        parse.want(old, 0, old.line_count());
        if (!parse.ask_all(old, &then, 10'000)) return notify("Compare by syntax: " + rev + "'s version took too long to parse", 1);
        parse.detach();
        const std::string text = d->ed.buf.text(0, d->ed.buf.size());
        const std::vector<SynChange> rows = syntax_diff(lang, was, defs_of(then), text, defs_of(now));
        const std::string md = syntax_diff_markdown(rel, rev, rows);
        std::string err;
        const std::string dir = project_state(root, "git");
        (void)fs_mkdirs(dir, &err);  // (what is made in it says if this failed)
        std::string name = rel;
        std::ranges::replace(name, '/', '-');
        const std::string path = dir + "/syntax-diff-" + name + ".md";
        if (!fs_write(path, md, &err)) return notify("Could not write " + path + ": " + err, 1);
        reload_changed();
        if (!open_path(path.c_str())) return;
        if (pane_->doc) pane_->doc->read_only = true;
        md_open();
        size_t n = 0;
        for (const SynChange& c : rows) n += c.kind != SynChange::kSame || c.moved;
        notify(rows.empty() ? rel + ": only white space differs from " + rev : rel + ": " + std::to_string(n) + (n == 1 ? " definition differs" : " definitions differ") + " from " + rev + ", by its syntax");
    });
}

}  // namespace blit

// "Git: Review the changes in call order…" (callorder.hpp): the functions
// changed since a branch or a commit, in chains by their calls, each with
// its reach (callers outside the change, the changed lines the tests ran);
// a mark for each one reviewed, kept for the branch.
#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <unistd.h>

#include "appcallorder.hpp"
#include "buffer.hpp"
#include "callorder.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "grammars.hpp"
#include "syntax.hpp"
#include "tests.hpp"

namespace blit {

namespace {

// The last review shown in each repository: what it was against, and its
// functions' names and keys, for marking them.
struct ReviewShown {
    std::string rev;
    std::vector<std::string> labels, keys;
};
std::map<std::string, ReviewShown>& reviews() {
    static std::map<std::string, ReviewShown> r;
    return r;
}

std::string reviewed_file(const std::string& root, const std::string& branch) {
    std::string b = branch.empty() ? std::string("HEAD") : branch;
    std::ranges::replace(b, '/', '-');
    return project_state(root, "git") + "/reviewed-" + b + ".txt";
}

std::set<std::string> reviewed_read(const std::string& path) {
    std::set<std::string> out;
    std::string text;
    if (!fs_read(path, &text)) return out;
    size_t at = 0;
    while (at < text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        if (nl > at) out.insert(text.substr(at, nl - at));
        at = nl + 1;
    }
    return out;
}

// (Text in Markdown that says only itself: a path's / and . as they are.)
std::string esc(const std::string& s) {
    std::string out;
    for (const char c : s) {
        if (c == '|' || c == '*' || c == '_' || c == '[' || c == ']' || c == '<' || c == '`' || c == '\\') out += '\\';
        out += c;
    }
    return out;
}

std::string plural(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

}  // namespace

void CallOrderFeature::pick() {
    const GitSummary g = repo_.git_summary();
    if (!g.repo) return status_.notify("Review in call order: not in a git repository", 1);
    // (Against the default branch from another branch; else what is not committed.)
    std::string def = "HEAD";
    if (g.branch != "main" && g.branch != "master" && !g.branch.empty()) {
        std::string own, common, packed;
        if (git_dirs(g.root, &own, &common)) fs_read(common + "/packed-refs", &packed);
        auto has = [&](const std::string& b) { return fs_kind(common + "/refs/heads/" + b) == 1 || packed.find(" refs/heads/" + b + "\n") != std::string::npos; };
        def = !has("main") && has("master") ? "master" : "main";
    }
    status_.ask("Review in call order: the changes since (a branch or a commit; HEAD: those not committed yet)", def, [this](const std::string& rev) {
        if (!rev.empty()) show(rev);
    });
}

void CallOrderFeature::show(const std::string& rev) {
    const GitSummary g = repo_.git_summary();
    if (!g.repo) return;
    repo_.git_ask({"merge-base", rev, "HEAD"}, "merge-base", [this, rev, root = g.root, branch = g.branch](bool ok, std::string base) {
        while (!base.empty() && (base.back() == '\n' || base.back() == ' ')) base.pop_back();
        if (!ok || base.empty()) base = rev;
        repo_.git_ask({"diff", "-U0", "--no-color", "--no-ext-diff", "--src-prefix=a/", "--dst-prefix=b/", base}, "diff " + rev, [this, rev, base, root, branch](bool ok2, std::string diff) {
            if (!ok2) return status_.notify("Review in call order: git cannot compare with " + rev, 1);
            const std::map<std::string, std::set<u32>> changed = diff_changed_lines(diff);
            // Each changed line's function: the innermost named scope the grammar finds there.
            std::vector<CoFunc> fns;
            size_t files = 0, outside = 0;
            SyntaxOptions so;
            so.parser_dirs = workspace_.config().parser_dirs;
            so.query_dirs = workspace_.config().query_dirs;
            so.parsers = grammar_parsers(grammar_list(workspace_.config().grammars));
            so.max_bytes = ~0ull;
            for (const auto& [rel, lines] : changed) {
                const std::string full = root + "/" + rel;
                std::string text;
                if (!fs_read(full, &text, 16u << 20)) continue;
                const std::string first = text.substr(0, text.find('\n'));
                const std::string lang = Syntax::language_for(full, first, workspace_.config().grammars);
                if (lang.empty()) continue;
                Buffer b;
                b.load_bytes(text);
                Syntax parse;
                SyntaxStructure st;
                if (!parse.attach(b, lang, so)) continue;
                parse.want(b, 0, b.line_count());
                const bool parsed = parse.ask_all(b, &st, 10'000);
                parse.detach();
                if (!parsed) continue;
                ++files;
                std::map<size_t, std::vector<u32>> by_scope;  // (a scope: its changed lines)
                for (const u32 l : lines) {
                    if (l == 0 || l > b.line_count()) continue;
                    const u64 at = b.line_start(l - 1);
                    const u64 end = l < b.line_count() ? b.line_start(l) : b.size();
                    size_t best = st.scopes.size();
                    for (size_t s = 0; s < st.scopes.size(); ++s) {
                        const SyntaxScope& c = st.scopes[s];
                        if (c.name.empty() || c.end <= at || c.start >= end) continue;
                        if (best == st.scopes.size() || c.depth > st.scopes[best].depth) best = s;
                    }
                    if (best == st.scopes.size()) ++outside;
                    else by_scope[best].push_back(l);
                }
                for (auto& [s, ls] : by_scope) {
                    const SyntaxScope& c = st.scopes[s];
                    CoFunc f;
                    f.path = rel, f.name = c.name;
                    f.line = static_cast<u32>(b.line_of(c.start) + 1), f.end = static_cast<u32>(b.line_of(c.end > c.start ? c.end - 1 : c.start) + 1);
                    f.body = text.substr(static_cast<size_t>(c.start), static_cast<size_t>(c.end - c.start));
                    f.test = co_test_path(rel) || c.name.starts_with("test_") || c.name.starts_with("Test") || c.name.starts_with("TEST");
                    f.changed = std::move(ls);
                    std::string what;
                    for (const u32 l : f.changed) {
                        const u64 a = b.line_start(l - 1), e = l < b.line_count() ? b.line_start(l) : b.size();
                        what += b.text(a, e - a);
                    }
                    f.key = rel + "\t" + f.name + "\t" + co_hash(what);
                    fns.push_back(std::move(f));
                }
            }
            if (fns.empty()) return status_.notify(changed.empty() ? "Review in call order: nothing changed since " + rev : "Review in call order: no changed function the grammars know (\"Install a grammar\" adds one)", 1);
            // Their callers outside the change, from git grep.
            std::vector<std::string> args = {"grep", "-n", "-w", "-I", "-F", "--no-color", "--no-column"};
            std::set<std::string> names;
            for (const CoFunc& f : fns)
                if (names.size() < 200 && names.insert(f.name).second) args.insert(args.end(), {"-e", f.name});
            repo_.git_ask(args, "grep", [this, rev, base, root, branch, fns = std::move(fns), files, outside, names](bool ok3, std::string grep) {
                // (git grep that finds nothing fails and says nothing: one that says why did not look.)
                const bool looked = ok3 || grep.empty();
                if (!looked) grep.clear();
                const std::vector<CoReach> reach = co_outside(fns, grep);
                std::vector<std::vector<size_t>> calls;
                const std::vector<CoPart> parts = call_order(fns, &calls);
                const std::string mark_path = reviewed_file(root, branch);
                const std::set<std::string> done = reviewed_read(mark_path);
                size_t marked = 0;
                for (const CoFunc& f : fns) marked += done.count(f.key);
                bool any_cov = false;
                std::string md = "# Review in call order\n\n";
                md += "The changes since `" + rev + "`" + (base != rev ? " (" + base.substr(0, 7) + ")" : std::string()) + ": " + plural(fns.size(), "function", "functions") + " changed in " +
                      plural(files, "file", "files") + ", " + plural(parts.size(), "independent part", "independent parts") + ". " + std::to_string(marked) + " of " +
                      std::to_string(fns.size()) + " reviewed.";
                if (outside) md += " (" + plural(outside, "changed line is", "changed lines are") + " in no function.)";
                md += "\n";
                ReviewShown shown;
                shown.rev = rev;
                for (size_t p = 0; p < parts.size(); ++p) {
                    md += "\n## Part " + std::to_string(p + 1) + " of " + std::to_string(parts.size()) + "\n\n";
                    for (const CoRow& r : parts[p].rows) {
                        const CoFunc& f = fns[r.fn];
                        const std::string pad(static_cast<size_t>(r.depth) * 2, ' ');
                        const bool is_done = done.count(f.key) > 0;
                        md += pad + "- " + (is_done ? "\xE2\x9C\x93 " : "\xE2\x98\x90 ") + (r.test ? "test " : "") + "**" + esc(f.name) + "** \xC2\xB7 [" + esc(f.path) + ":" +
                              std::to_string(f.line) + "](" + root + "/" + f.path + "#L" + std::to_string(f.line) + ") \xC2\xB7 " + plural(f.changed.size(), "line changed", "lines changed") + "\n";
                        // Its reach: callers outside the change; the changed lines the tests ran.
                        const CoReach& c = reach[r.fn];
                        std::string line;
                        if (!r.test) {
                            if (c.count == 0 && !looked) {
                                line = "callers outside the change not known: git could not look for them";
                            } else if (c.count == 0 && !names.contains(f.name)) {
                                line = "callers outside the change not looked for: too many functions changed";
                            } else if (c.count == 0 && co_operator(f.name)) {
                                line = "callers outside the change not known: an operator is used by its sign";
                            } else if (c.count == 0) {
                                line = "no callers outside the change";
                            } else {
                                line = "called from outside the change: " + plural(c.count, "place", "places") + " (";
                                for (size_t k = 0; k < c.places.size(); ++k) line += (k ? ", " : "") + c.places[k];
                                line += c.places.size() < c.count ? ", \xE2\x80\xA6)" : ")";
                                if (c.tests) line += ", " + std::to_string(c.tests) + " in tests";
                            }
                        }
                        if (const FileCoverage* cov = debug_.coverage_of(root + "/" + f.path)) {
                            any_cov = true;
                            size_t ran = 0, missed = 0;
                            for (const u32 l : f.changed) {
                                if (std::ranges::binary_search(cov->hit, l)) ++ran;
                                else if (std::ranges::binary_search(cov->missed, l)) ++missed;
                            }
                            if (ran + missed) line += std::string(line.empty() ? "" : "; ") + "the tests ran " + std::to_string(ran) + " of " + std::to_string(ran + missed) + " changed lines";
                        }
                        if (!line.empty()) md += pad + "  " + line + "\n";
                        shown.labels.push_back(std::string(is_done ? "\xE2\x9C\x93 " : "\xE2\x98\x90 ") + f.name + "  " + f.path + ":" + std::to_string(f.line));
                        shown.keys.push_back(f.key);
                    }
                }
                if (!any_cov) md += "\n(No coverage read: \"Run the tests with coverage\" shows which changed lines the tests run.)\n";
                reviews()[root] = std::move(shown);
                std::string err;
                const std::string dir = project_state(root, "git");
                (void)fs_mkdirs(dir, &err);  // (what is made in it says if this failed)
                const std::string path = dir + "/review-in-call-order.md";
                if (!fs_write(path, md, &err)) return status_.notify("Could not write " + path + ": " + err, 1);
                if (!panels_.open_report(path, &md)) return;
                status_.notify("Review in call order: " + plural(fns.size(), "function", "functions") + ", " + plural(parts.size(), "independent part", "independent parts") + ", " +
                       std::to_string(marked) + " reviewed");
            });
        });
    });
}

// "Git: Mark a function of the review as reviewed (on or off)…": the last
// review's functions listed, the one chosen marked (kept for the branch,
// until its changed lines change), the review shown again.
void CallOrderFeature::mark() {
    const GitSummary g = repo_.git_summary();
    if (!g.repo) return status_.notify("Review in call order: not in a git repository", 1);
    const auto it = reviews().find(g.root);
    if (it == reviews().end()) return status_.notify("No review yet: \"Git: Review the changes in call order\" first", 1);
    status_.choose("Mark as reviewed (or not)", it->second.labels, [this, root = g.root, branch = g.branch](int i) {
        const auto r = reviews().find(root);
        if (r == reviews().end() || i < 0 || static_cast<size_t>(i) >= r->second.keys.size()) return;
        const std::string path = reviewed_file(root, branch);
        std::set<std::string> done = reviewed_read(path);
        const std::string& key = r->second.keys[static_cast<size_t>(i)];
        if (!done.erase(key)) done.insert(key);
        std::string text, err;
        for (const std::string& k : done) text += k + "\n";
        (void)fs_mkdirs(project_state(root, "git"), &err);  // (what is made in it says if this failed)
        if (!fs_write(path, text, &err)) return status_.notify("Could not write " + path + ": " + err, 1);
        show(r->second.rev);
    });
}

}  // namespace blit

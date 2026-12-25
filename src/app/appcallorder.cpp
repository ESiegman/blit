// "Git: Review the changes in call order…" (callorder.hpp): the functions
// changed since a branch or a commit, in chains by their calls, each with
// its reach (callers outside the change, the changed lines the tests ran);
// a mark for each one reviewed, kept for the branch.
#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <stop_token>
#include <string>
#include <vector>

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

constexpr size_t kNamesAtOnce = 200;  // (a command's words are not to grow past what the system takes)

}  // namespace

// What a review is of: the changed functions, in call order, with their callers outside
// the change; the files they are in, the changed lines in no function.
struct CallOrderFeature::Changed {
    std::vector<CoFunc> fns;
    std::vector<CoPart> parts;
    std::vector<CoReach> reach;
    size_t files = 0, outside = 0;
};

// Each changed line's function: the innermost named scope the grammar finds
// there. (A worker's call.)
CallOrderFeature::Changed CallOrderFeature::changed_functions(const std::string& root, const std::map<std::string, std::set<u32>>& changed, const SyntaxOptions& so,
                                                              const std::vector<GrammarSource>& own, const std::stop_token& stop) {
    Changed out;
    for (const auto& [rel, lines] : changed) {
        if (stop.stop_requested()) break;
        const std::string full = root + "/" + rel;
        std::string text;
        if (!fs_read(full, &text, 16u << 20)) continue;
        const std::string first = text.substr(0, text.find('\n'));
        const std::string lang = Syntax::language_for(full, first, own);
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
        ++out.files;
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
            if (best == st.scopes.size()) ++out.outside;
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
            out.fns.push_back(std::move(f));
        }
    }
    if (!stop.stop_requested()) out.parts = call_order(out.fns);
    return out;
}

void CallOrderFeature::pick() {
    const GitSummary g = repo_.git_summary();
    if (!g.repo) return status_.notify("Review in call order: not in a git repository", 1);
    // (Against the default branch from another branch; else what is not committed.)
    repo_.git_ask({"for-each-ref", "--format=%(refname) %(symref)", "refs/heads", "refs/remotes/origin"}, "for-each-ref", [this, branch = g.branch](bool ok, const std::string& refs) {
        status_.ask("Review in call order: the changes since (a branch or a commit; HEAD: those not committed yet)", ok ? co_base(refs, branch) : "HEAD", [this](const std::string& rev) {
            if (!rev.empty()) show(rev);
        });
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
            if (changed.empty()) return status_.notify("Review in call order: nothing changed since " + rev, 1);
            SyntaxOptions so;
            so.parser_dirs = workspace_.config().parser_dirs;
            so.query_dirs = workspace_.config().query_dirs;
            so.parsers = grammar_parsers(grammar_list(workspace_.config().grammars));
            so.max_bytes = ~0ull;
            // The files read and parsed on a worker: there may be many.
            tasks_.job([this, rev, base, root, branch, changed, so, own = workspace_.config().grammars](std::stop_token stop) -> std::function<void()> {
                auto c = std::make_shared<Changed>(changed_functions(root, changed, so, own, stop));
                if (stop.stop_requested()) return {};
                return [this, rev, base, root, branch, c] {
                    if (c->fns.empty()) return status_.notify("Review in call order: no changed function the grammars know (\"Install a grammar\" adds one)", 1);
                    reach(rev, base, root, branch, c);
                };
            });
        });
    });
}

// Their callers outside the change, from git grep, asked for so many names
// at a time; both on git's thread.
void CallOrderFeature::reach(const std::string& rev, const std::string& base, const std::string& root, const std::string& branch, std::shared_ptr<Changed> c) {
    repo_.git_steps(
        [c](const GitCaller& git, std::string* said) {
            std::set<std::string> names;
            for (const CoFunc& f : c->fns) names.insert(f.name);
            std::string found;
            for (auto at = names.begin(); at != names.end();) {
                std::vector<std::string> args = {"grep", "-n", "-w", "-I", "-F", "--no-color", "--no-column"};
                for (size_t n = 0; n < kNamesAtOnce && at != names.end(); ++n, ++at) args.insert(args.end(), {"-e", *at});
                const GitRan r = git(args, {}, {});
                // (git grep that finds nothing fails and says nothing: one that says why did not look.)
                if (r.code != 0 && !r.err.empty()) return *said = r.err, false;
                found += r.out;
            }
            c->reach = co_outside(c->fns, found);
            return true;
        },
        "grep", false, [this, rev, base, root, branch, c](bool looked, const std::string&) {
            if (!looked) c->reach.assign(c->fns.size(), {});
            report(rev, base, root, branch, *c, looked);
        });
}

void CallOrderFeature::report(const std::string& rev, const std::string& base, const std::string& root, const std::string& branch, const Changed& c, bool looked) {
    const std::vector<CoFunc>& fns = c.fns;
    const std::vector<CoPart>& parts = c.parts;
    const std::string mark_path = reviewed_file(root, branch);
    const std::set<std::string> done = reviewed_read(mark_path);
    size_t marked = 0;
    for (const CoFunc& f : fns) marked += done.count(f.key);
    bool any_cov = false;
    std::string md = "# Review in call order\n\n";
    md += "The changes since `" + rev + "`" + (base != rev ? " (" + base.substr(0, 7) + ")" : std::string()) + ": " + plural(fns.size(), "function", "functions") + " changed in " +
          plural(c.files, "file", "files") + ", " + plural(parts.size(), "independent part", "independent parts") + ". " + std::to_string(marked) + " of " +
          std::to_string(fns.size()) + " reviewed.";
    if (c.outside) md += " (" + plural(c.outside, "changed line is", "changed lines are") + " in no function.)";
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
            const CoReach& out = c.reach[r.fn];
            std::string line;
            if (!r.test) {
                if (out.count == 0 && !looked) {
                    line = "callers outside the change not known: git could not look for them";
                } else if (out.count == 0 && co_operator(f.name)) {
                    line = "callers outside the change not known: an operator is used by its sign";
                } else if (out.count == 0) {
                    line = "no callers outside the change";
                } else {
                    line = "called from outside the change: " + plural(out.count, "place", "places") + " (";
                    for (size_t k = 0; k < out.places.size(); ++k) line += (k ? ", " : "") + out.places[k];
                    line += out.places.size() < out.count ? ", \xE2\x80\xA6)" : ")";
                    if (out.tests) line += ", " + std::to_string(out.tests) + " in tests";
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

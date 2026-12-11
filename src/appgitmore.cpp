// More of git in the editor (appgit.cpp has the Git tab's, the diff tabs'
// and the rebase's): the reflog, where HEAD has been, each place with what
// can be done there; undoing the last thing git did (from the reflog: a
// commit, an amend, a rebase, a reset, a merge, a change of branch), asked
// first with what it changes; a fixup commit of what is staged for an
// earlier commit, and the fixups folded into their commits (autosquash);
// commits saved as patches (format-patch) and patches or a mailbox applied
// (apply, checked first; am); and the branch's CI on the status bar, its
// failed jobs' logs read into the Problems tab.
#include <SDL3/SDL.h>

#include <algorithm>

#include "app.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "remote.hpp"

namespace blit {

namespace {

// One entry of the reflog: the commit HEAD was at, and what moved it there
// ("commit: Fix the parser", "rebase (finish): returning to refs/heads/main",
// "checkout: moving from main to side").
struct Reflog {
    std::string full, hash, when, what;
};

// `git reflog --format=%H%x1f%h%x1f%gd%x1f%gs` (%gd with --date=relative: "HEAD@{3 minutes ago}").
std::vector<Reflog> parse_reflog(std::string_view text) {
    std::vector<Reflog> out;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view l = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        Reflog e;
        std::string* const fields[] = {&e.full, &e.hash, &e.when, &e.what};
        for (std::string* f : fields) {
            const size_t sep = l.find('\x1f');
            *f = l.substr(0, sep);
            l = sep == std::string_view::npos ? std::string_view{} : l.substr(sep + 1);
        }
        if (e.when.starts_with("HEAD@{") && e.when.ends_with('}')) e.when = e.when.substr(6, e.when.size() - 7);
        if (!e.full.empty()) out.push_back(std::move(e));
    }
    return out;
}

const std::vector<std::string> kReflogArgs = {"reflog", "-n", "300", "--date=relative", "--format=%H%x1f%h%x1f%gd%x1f%gs", "--"};

// Commits as `git log --format=%h %s` lists them, a few by name and the
// rest counted ("abc1234 Fix it, def5678 Start and 3 more").
std::string some_commits(std::string_view text, size_t* count) {
    std::vector<std::string_view> lines;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        if (nl) lines.push_back(text.substr(0, nl));
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
    }
    *count = lines.size();
    std::string out;
    for (size_t i = 0; i < lines.size() && i < 3; ++i) out += (i ? ", " : "") + std::string(lines[i]);
    if (lines.size() > 3) out += " and " + std::to_string(lines.size() - 3) + " more";
    return out;
}

bool is_hash(std::string_view s) { return s.size() == 40 && std::ranges::all_of(s, [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; }); }

}  // namespace

// ---------------------------------------------------------------- the reflog

// "Git: Where HEAD has been (reflog)…": the reflog's entries, the latest
// first, each with when and what moved HEAD there; one chosen offers what
// can be done with it.
void App::git_reflog() {
    if (!git_status_known()) return notify("Not in a git repository");
    git_ask(kReflogArgs, "Reflog", [this](bool ok, std::string text) {
        if (!ok) return notify("git reflog: " + text, 1);
        const std::vector<Reflog> log = parse_reflog(text);
        if (log.empty()) return notify("The reflog is empty");
        std::vector<std::string> rows;
        for (const Reflog& e : log) rows.push_back(e.hash + "  " + e.what + "  \xC2\xB7 " + e.when);
        find_choose_item("Where HEAD has been", std::move(rows), [this, log](int i) {
            if (i < 0 || static_cast<size_t>(i) >= log.size()) return;
            const Reflog& e = log[static_cast<size_t>(i)];
            git_reflog_entry(e.full, e.hash + " (" + e.what + ", " + e.when + ")");
        });
    });
}

// What can be done with a commit of the reflog.
void App::git_reflog_entry(const std::string& full, const std::string& said) {
    const std::string hash = full.substr(0, 10);
    std::vector<std::string> rows = {"Show the commit", "Check it out (no branch)", "Reset the branch to it, keeping changed files (reset --keep)",
                                     "Reset the branch to it, the files too (reset --hard)", "New branch from it\xE2\x80\xA6"};
    find_choose_item(said, std::move(rows), [this, full, hash](int i) {
        switch (i) {
            case 0: git_open_text({"show", "--stat", "--patch", "--no-ext-diff", full}, hash); break;
            case 1:
                if (confirm("Check out " + hash + "? No branch is checked out then: commits made there belong to none until a branch is made.", "Check out"))
                    git_act({"checkout", "--detach", full}, "Check out " + hash);
                break;
            case 2: git_reset_to(full, "--keep", "reset to " + hash, "Reset"); break;
            case 3: git_reset_to(full, "--hard", "reset to " + hash, "Reset"); break;
            case 4:
                find_choose(kFindInput, "New branch at " + hash, {}, [this, full](const std::string& name) {
                    if (!name.empty()) git_act({"switch", "-c", name, full}, "New branch");
                });
                break;
            default: break;
        }
    });
}

// The branch (or HEAD) reset to `target` with git reset MODE, asked first
// with what it changes: the commits it leaves (still in the reflog), those
// it brings back, and, for --hard, that changed files go back too.
void App::git_reset_to(const std::string& target, const std::string& mode, const std::string& what, const std::string& label) {
    const GitStatus* st = git_status_known();
    if (!st) return notify("Not in a git repository");
    if (st->rebasing || st->merging || st->picking) return notify("A rebase, merge or cherry-pick is under way: finish or abort it first");
    git_ask({"log", "--format=%h %s", "HEAD", "^" + target, "--"}, "Reset", [this, target, mode, what, label](bool ok, std::string leaving) {
        if (!ok) return notify("git log: " + leaving, 1);
        git_ask({"log", "--format=%h %s", target, "^HEAD", "--"}, "Reset", [this, target, mode, what, label, leaving](bool ok2, std::string coming) {
            if (!ok2) return notify("git log: " + coming, 1);
            const GitStatus* now = git_status_known();
            const std::string branch = now && !now->branch.empty() ? now->branch : "HEAD";
            size_t out_n = 0, in_n = 0;
            const std::string out = some_commits(leaving, &out_n), in = some_commits(coming, &in_n);
            std::string q = "Undo: " + what + "?\n\n" + branch + " goes to " + target.substr(0, 10) + ".";
            if (out_n) q += "\n" + std::to_string(out_n) + (out_n == 1 ? " commit leaves it: " : " commits leave it: ") + out + " (the reflog keeps them).";
            if (in_n) q += "\n" + std::to_string(in_n) + (in_n == 1 ? " commit comes back: " : " commits come back: ") + in + ".";
            if (!out_n && !in_n) q += "\nNo commit changes.";
            if (mode == "--soft") q += "\nWhat they changed stays, staged.";
            else if (mode == "--keep") q += "\nFiles changed and not committed are kept (it stops if one would be overwritten).";
            else q += "\nFiles changed and not committed go back too: those changes are lost.";
            if (what.starts_with("reset to")) q.replace(0, 6, "");  // (the reflog's own: not an undo)
            if (!confirm(q, label.c_str())) return;
            git_act({"reset", mode, target}, label);
        });
    });
}

// "Git: Undo the last git action": the reflog's latest entry says what it
// was. A commit or an amend goes back to the commit before, what it
// changed staged (reset --soft); a rebase, to where the branch was before it
// began; a merge, a pull, a cherry-pick, a revert, a reset, to the commit
// before (reset --keep); a change of branch, back to the branch it left.
// Undoing again undoes the undo (it is a reset too).
void App::git_undo() {
    if (!git_status_known()) return notify("Not in a git repository");
    git_ask(kReflogArgs, "Undo", [this](bool ok, std::string text) {
        if (!ok) return notify("git reflog: " + text, 1);
        const std::vector<Reflog> log = parse_reflog(text);
        if (log.empty()) return notify("Nothing to undo: the reflog is empty");
        const std::string& what = log[0].what;
        const std::string_view verb = std::string_view(what).substr(0, what.find(':'));
        if (verb == "checkout") {  // "checkout: moving from A to B"
            const size_t from = what.find("moving from "), to = what.rfind(" to ");
            if (from == std::string::npos || to == std::string::npos || to < from + 12) return notify("Cannot tell what to undo: " + what, 1);
            const std::string back = what.substr(from + 12, to - from - 12), there = what.substr(to + 4);
            if (!confirm("Undo the change of branch to " + there + "? " + back + " is checked out again.", "Undo")) return;
            if (is_hash(back)) git_act({"checkout", "--detach", back}, "Undo");
            else git_act({"checkout", back}, "Undo");
            return;
        }
        if (log.size() < 2 || verb == "commit (initial)") return notify("Nothing before " + what + " to go back to");
        if (verb.starts_with("rebase")) {  // (back to before the rebase began: the entry before its start)
            for (size_t k = 0; k + 1 < log.size(); ++k) {
                const std::string_view w = log[k].what;
                if (w.starts_with("rebase") && w.find("(start)") != std::string_view::npos) return git_reset_to(log[k + 1].full, "--keep", "the rebase (" + what + ")", "Undo");
            }
            return notify("Cannot find where the rebase began in the reflog", 1);
        }
        if (verb == "commit" || verb == "commit (amend)") return git_reset_to(log[1].full, "--soft", verb == "commit" ? "the commit " + what.substr(8) : "the amend " + what.substr(16), "Undo");
        if (verb == "commit (merge)" || verb.starts_with("merge") || verb.starts_with("pull") || verb.starts_with("cherry-pick") || verb.starts_with("revert") ||
            verb.starts_with("reset") || verb.starts_with("am") || verb == "commit (cherry-pick)")
            return git_reset_to(log[1].full, "--keep", what, "Undo");
        notify("Nothing blit knows how to undo: the last thing git did was " + what);
    });
}

// ---------------------------------------------------------------- fixups

// "Git: Fix up a commit with what is staged…": the branch's commits; the one
// chosen gets a fixup commit of what is staged (git commit --fixup), which
// "Squash the fixups" folds into it.
void App::git_fixup_pick() {
    const GitStatus* st = git_status_known();
    const std::vector<GitCommit>* log = git_log_known();
    if (!st || !log) return notify("Not in a git repository");
    if (std::ranges::none_of(st->entries, [](const GitEntry& e) { return e.staged(); })) return notify("Nothing is staged to fix a commit up with");
    std::vector<std::string> rows, hashes;
    for (const GitCommit& c : *log) {
        if (c.subject.starts_with("fixup! ") || c.subject.starts_with("squash! ")) continue;
        hashes.push_back(c.full.empty() ? c.hash : c.full);
        rows.push_back(c.hash + "  " + c.subject + "  \xC2\xB7 " + c.author + ", " + c.when);
    }
    if (rows.empty()) return notify("No commits to fix up");
    find_choose_item("Fix up which commit", std::move(rows), [this, hashes](int i) {
        if (i >= 0 && static_cast<size_t>(i) < hashes.size()) git_fixup(hashes[static_cast<size_t>(i)], false);
    });
}

void App::git_fixup(const std::string& commit, bool squash) {
    git_act({"commit", squash ? "--squash=" + commit : "--fixup=" + commit, "--no-edit"}, squash ? "Squash commit" : "Fixup commit");
}

// "Git: Squash the fixups (autosquash)": an interactive rebase whose to-do
// is git's own, with each fixup! and squash! commit moved under the one it
// names, taken as it is (nothing to edit); from the branch the one checked
// out follows, else from the first commit. Asked first, naming them.
void App::git_autosquash() {
    const GitStatus* st = git_status_known();
    const std::vector<GitCommit>* log = git_log_known();
    if (!st || !log) return notify("Not in a git repository");
    if (st->rebasing || st->merging || st->picking) return notify("A rebase, merge or cherry-pick is under way");
    size_t n = 0;
    for (const GitCommit& c : *log) n += c.subject.starts_with("fixup! ") || c.subject.starts_with("squash! ") || c.subject.starts_with("amend! ");
    if (!n) return notify("No fixup! or squash! commits to fold in");
    const std::string base = st->upstream;
    if (!confirm("Fold " + std::to_string(n) + (n == 1 ? " fixup commit" : " fixup commits") + " into the commits they name, rebasing " +
                     (base.empty() ? "the whole branch" : "onto " + base) + "?",
                 "Squash")) return;
    std::vector<std::string> args = {"-c", "sequence.editor=true", "rebase", "-i", "--autosquash"};
    if (base.empty()) args.push_back("--root");
    else args.push_back(base);
    git_act(std::move(args), "Autosquash");
}

// ---------------------------------------------------------------- patches

namespace {

// A path as the repository's machine names it: one there is given without
// its "ssh://host" (git runs there), one here as it is; "" when it is on
// another machine than the repository.
std::string path_for_repo(const std::string& root, const std::string& path) {
    std::string rh, rt, ph, pt;
    const bool rr = split_remote(root, &rh, &rt), pr = split_remote(path, &ph, &pt);
    if (rr != pr || (rr && rh != ph)) return {};
    return rr ? pt : path;
}

}  // namespace

// "Git: Save commits as patches…": the commit chosen and those after it up
// to HEAD, each a patch file (git format-patch) in the folder typed.
void App::git_patches_out() {
    const GitStatus* st = git_status_known();
    const std::vector<GitCommit>* log = git_log_known();
    if (!st || !log || log->empty()) return notify("Not in a git repository, or no commits");
    std::vector<std::string> rows, hashes;
    for (size_t i = 0; i < log->size(); ++i) {
        const GitCommit& c = (*log)[i];
        hashes.push_back(c.full.empty() ? c.hash : c.full);
        rows.push_back(c.hash + "  " + c.subject + "  \xC2\xB7 " + (i == 0 ? "this one" : "it and the " + std::to_string(i) + " after it"));
    }
    const std::string root = st->root;
    find_choose_item("Patches from which commit to HEAD", std::move(rows), [this, hashes, root](int i) {
        if (i < 0 || static_cast<size_t>(i) >= hashes.size()) return;
        const std::string from = hashes[static_cast<size_t>(i)];
        find_choose(kFindInput, "Into the folder", root + "/patches", [this, from, root](const std::string& typed) {
            if (typed.empty()) return;
            const std::string dir = path_for_repo(root, typed);
            if (dir.empty()) return notify("The folder must be on the repository's machine", 1);
            // (The first commit of all has no parent: --root takes it.)
            git_ask({"rev-parse", "--verify", "-q", from + "^"}, "Patches", [this, from, dir](bool has_parent, std::string) {
                std::vector<std::string> args = {"format-patch", "-o", dir};
                if (has_parent) args.push_back(from + "^..HEAD");
                else args.insert(args.end(), {"--root", "HEAD"});
                git_ask(std::move(args), "Patches", [this, dir](bool ok, std::string text) {
                    if (!ok) return notify("git format-patch: " + text, 1);
                    size_t n = 0;
                    for (const char c : text) n += c == '\n';
                    notify("Saved " + std::to_string(n) + (n == 1 ? " patch in " : " patches in ") + dir);
                });
            });
        });
    });
}

// "Git: Apply a patch or a mailbox…": a mailbox of patches (format-patch's,
// or a list's: "From <hash>" first) is applied as commits, git am --3way;
// a plain diff to the files, git apply (all of it, or nothing and why). Its text is sent to git, so
// a file here applies to a repository on another machine too.
void App::git_patches_in() {
    const GitStatus* st = git_status_known();
    if (!st) return notify("Not in a git repository");
    const std::string root = st->root;
    find_choose(kFindInput, "Apply the patch or mailbox", is_remote(root) ? std::string() : root + "/", [this](const std::string& typed) {
        if (typed.empty()) return;
        std::string text;
        if (is_remote(typed)) return notify("Copy the patch to this machine first, or apply it in a terminal there", 1);
        if (!fs_read(typed, &text) || text.empty()) return notify("Cannot read " + typed, 1);
        const bool mbox = text.starts_with("From ") || (text.find("\nFrom ") != std::string::npos && text.find("\nSubject: ") != std::string::npos);
        if (mbox) {
            git_act({"am", "--3way"}, "Apply patches", std::move(text));
            return;
        }
        // (git apply changes nothing unless all of it applies: what it says
        // when not is the Git tab's note.)
        git_act({"apply", "-"}, "Apply patch", std::move(text));
    });
}

// ---------------------------------------------------------------- CI

// The status bar's word on CI: the pull request of the branch checked out
// and its checks, as the Git tab shows them (asked of gh in the background
// a minute apart; only where origin is on GitHub).
std::string App::ci_status_text() {
    const GitStatus* st = git_status_known();
    if (!st || st->branch.empty()) return {};
    return pr_branch_state(st->root, st->branch);
}

// "Git: Read the failed CI jobs' logs into Problems": the latest run on
// the branch checked out; each of its failed jobs' logs read as a build's
// output is (ci_log), what the compilers said there in the Problems tab.
void App::ci_failed_logs() {
    const GitStatus* st = git_status_known();
    if (!st || st->branch.empty()) return notify("No branch checked out");
    const std::string branch = st->branch;
    pr_run({"run", "list", "--branch", branch, "--limit", "1", "--json", "databaseId,number,workflowName,conclusion,status"},
           [this, branch](int code, const std::string& out, const std::string& err) {
               if (code != 0) return notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
               json::Doc doc;
               if (!doc.parse(out) || doc.root().size() == 0) return notify("No CI runs on " + branch);
               const json::Value r = doc.root().at(0);
               const i64 run = r["databaseId"].integer();
               const std::string title = std::string(r["workflowName"].str()) + " #" + std::to_string(r["number"].integer());
               pr_run({"run", "view", std::to_string(run), "--json", "jobs"}, [this, run, title](int code2, const std::string& out2, const std::string& err2) {
                   if (code2 != 0) return notify(gh_failed(code2, out2, err2), code2 < 0 ? 1 : 0);
                   json::Doc jobs;
                   size_t n = 0;
                   if (jobs.parse(out2))
                       for (const json::Value j : jobs.root()["jobs"])
                           if (j["conclusion"].str() == "failure" || j["conclusion"].str() == "timed_out") {
                               ci_log(run, j["databaseId"].integer(), title + " " + std::string(j["name"].str()));
                               ++n;
                           }
                   if (!n) notify("No failed jobs in " + title);
               });
           });
}

}  // namespace blit

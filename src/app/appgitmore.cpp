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
#include <cstdlib>

#include "appgitmore.hpp"
#include "apppr.hpp"
#include "appci.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "gitpanel.hpp"
#include "patchfiles.hpp"
#include "remote.hpp"
#include "vcs.hpp"

namespace blit {

namespace {

// The largest patch or mailbox read, and the largest file of a patch kept for its undo.
constexpr u64 kPatchMost = 256u << 20;

const std::vector<std::string> kReflogArgs = {"reflog", "-n", "300", "--date=relative", "--format=%H%x1f%h%x1f%gd%x1f%gs", "--"};

// In a Jujutsu repository, a command that is Git's own: how jj does it is
// said in its place, and it is not run.
bool jujutsu_instead(GitAccess& repo, Status& status, const char* instead) {
    const GitStatus* st = repo.git_status_known();
    if (!st || st->kind != VcsKind::kJj) return false;
    status.notify(instead);
    return true;
}

bool is_hash(std::string_view s) { return s.size() == 40 && std::ranges::all_of(s, [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; }); }

}  // namespace

// ---------------------------------------------------------------- the reflog

// "Git: Where HEAD has been (reflog)…": the reflog's entries, the latest
// first, each with when and what moved HEAD there; one chosen offers what
// can be done with it. (Jujutsu's is its log of operations, shown: Undo and
// Redo go through it.)
void GitMoreFeature::reflog() {
    const GitStatus* st = repo_.git_status_known();
    if (!st) return status_.notify("Not in a git repository");
    if (st->kind == VcsKind::kJj) return repo_.git_open_text({"jj", "--ignore-working-copy", "op", "log", "--limit", "300"}, "Operations");
    repo_.git_ask(kReflogArgs, "Reflog", [this](bool ok, std::string text) {
        if (!ok) return status_.notify("git reflog: " + text, 1);
        const std::vector<GitReflog> log = parse_reflog(text);
        if (log.empty()) return status_.notify("The reflog is empty");
        std::vector<std::string> rows;
        for (const GitReflog& e : log) rows.push_back(e.hash + "  " + e.what + "  \xC2\xB7 " + e.when);
        status_.choose("Where HEAD has been", std::move(rows), [this, log](int i) {
            if (i < 0 || static_cast<size_t>(i) >= log.size()) return;
            const GitReflog& e = log[static_cast<size_t>(i)];
            reflog_entry(e.full, e.hash + " (" + e.what + ", " + e.when + ")");
        });
    });
}

// What can be done with a commit of the reflog.
void GitMoreFeature::reflog_entry(const std::string& full, const std::string& said) {
    const std::string hash = full.substr(0, 10);
    std::vector<std::string> rows = {"Show the commit", "Check it out (no branch)", "Reset the branch to it, keeping changed files (reset --keep)",
                                     "Reset the branch to it, the files too (reset --hard)", "New branch from it\xE2\x80\xA6"};
    status_.choose(said, std::move(rows), [this, full, hash](int i) {
        switch (i) {
            case 0: repo_.git_open_text({"show", "--stat", "--patch", "--no-ext-diff", full}, hash); break;
            case 1:
                if (status_.confirm("Check out " + hash + "? No branch is checked out then: commits made there belong to none until a branch is made.", "Check out"))
                    repo_.git_act({"checkout", "--detach", full}, "Check out " + hash, {});
                break;
            case 2: reset_to(full, "--keep", "reset to " + hash, "Reset"); break;
            case 3: reset_to(full, "--hard", "reset to " + hash, "Reset"); break;
            case 4:
                status_.ask("New branch at " + hash, {}, [this, full](const std::string& name) {
                    if (!name.empty()) repo_.git_act({"switch", "-c", name, full}, "New branch", {});
                });
                break;
            default: break;
        }
    });
}

// The branch (or HEAD) reset to `target` with git reset MODE, asked first
// with what it changes: the commits it leaves (still in the reflog), those
// it brings back, and, for --hard, that changed files go back too.
void GitMoreFeature::reset_to(const std::string& target, const std::string& mode, const std::string& what, const std::string& label) {
    const GitStatus* st = repo_.git_status_known();
    if (!st) return status_.notify("Not in a git repository");
    if (st->halfway()) return status_.notify("A rebase, merge, cherry-pick or revert is under way: finish or abort it first");
    repo_.git_ask({"log", "--format=%h %s", "HEAD", "^" + target, "--"}, "Reset", [this, target, mode, what, label](bool ok, std::string leaving) {
        if (!ok) return status_.notify("git log: " + leaving, 1);
        repo_.git_ask({"log", "--format=%h %s", target, "^HEAD", "--"}, "Reset", [this, target, mode, what, label, leaving](bool ok2, std::string coming) {
            if (!ok2) return status_.notify("git log: " + coming, 1);
            const GitStatus* now = repo_.git_status_known();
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
            if (!status_.confirm(q, label.c_str())) return;
            repo_.git_act({"reset", mode, target}, label, {});
        });
    });
}

// "Git: Undo the last git action": the reflog's latest entry says what it
// was. A commit or an amend goes back to the commit before, what it
// changed staged (reset --soft); a rebase, and a pull that rebased
// (pull.rebase), to where the branch was before it began; a merge, a pull,
// a cherry-pick, a revert, a reset, to the commit before (reset --keep); a
// change of branch, back to the branch it left; changes absorbed, to the
// commits before, the changes staged (reset --soft). Undoing again undoes the
// undo (it is a reset too). Where what it would go back to is the commit
// checked out already, it says there is nothing to undo, rather than ask.
// (Jujutsu's own undo needs no reflog, nor asking: Redo takes it back.)
void GitMoreFeature::undo() {
    const GitStatus* st = repo_.git_status_known();
    if (!st) return status_.notify("Not in a git repository");
    if (st->kind == VcsKind::kJj) {
        repo_.panel_show_git();
        return repo_.git_command("undo", {});
    }
    repo_.git_ask(kReflogArgs, "Undo", [this](bool ok, std::string text) {
        if (!ok) return status_.notify("git reflog: " + text, 1);
        const std::vector<GitReflog> log = parse_reflog(text);
        if (log.empty()) return status_.notify("Nothing to undo: the reflog is empty");
        const std::string& what = log[0].what;
        const std::string_view verb = std::string_view(what).substr(0, what.find(':'));
        if (verb == "checkout") {  // "checkout: moving from A to B"
            const size_t from = what.find("moving from "), to = what.rfind(" to ");
            if (from == std::string::npos || to == std::string::npos || to < from + 12) return status_.notify("Cannot tell what to undo: " + what, 1);
            const std::string back = what.substr(from + 12, to - from - 12), there = what.substr(to + 4);
            if (!status_.confirm("Undo the change of branch to " + there + "? " + back + " is checked out again.", "Undo")) return;
            if (is_hash(back)) repo_.git_act({"checkout", "--detach", back}, "Undo", {});
            else repo_.git_act({"checkout", back}, "Undo", {});
            return;
        }
        if (log.size() < 2 || verb == "commit (initial)") return status_.notify("Nothing before " + what + " to go back to");
        // (Back to an entry: unless HEAD is at that commit already, which an
        // undo that changes nothing would only pretend to undo.)
        auto back_to = [&](const std::string& full, const char* mode, const std::string& said) {
            if (full == log[0].full) return status_.notify("Nothing to undo: " + said + " left the branch at the commit it was at (" + log[0].hash + ")");
            reset_to(full, mode, said, "Undo");
        };
        // A rebase, or a pull that rebased (pull.rebase: "pull --no-edit
        // (finish): returning to refs/heads/main", "(pick): ...", "(start):
        // checkout ..."): back to before it began, the entry before its
        // start, which has the same words before its "(".
        const size_t paren = verb.find(" (");
        const std::string_view step = paren == std::string_view::npos ? std::string_view{} : verb.substr(paren);
        const bool rebasing = verb.starts_with("rebase") ||
                              (verb.starts_with("pull") && (step.starts_with(" (start)") || step.starts_with(" (pick)") || step.starts_with(" (finish)") ||
                                                            step.starts_with(" (continue)") || step.starts_with(" (squash)") || step.starts_with(" (fixup)") ||
                                                            step.starts_with(" (reword)") || step.starts_with(" (edit)")));
        if (rebasing) {
            const std::string_view words = paren == std::string_view::npos ? verb : verb.substr(0, paren);
            for (size_t k = 0; k + 1 < log.size(); ++k) {
                const std::string_view w = log[k].what;
                if (w.starts_with(words) && w.find("(start)") != std::string_view::npos)
                    return back_to(log[k + 1].full, "--keep", (verb.starts_with("pull") ? "the pull (" : "the rebase (") + what + ")");
            }
            return status_.notify(verb.starts_with("pull") ? "Cannot find where the pull's rebase began in the reflog" : "Cannot find where the rebase began in the reflog", 1);
        }
        // Changes absorbed into their commits (gitabsorb.cpp) moved the branch
        // and neither the index nor the files: so does this, and they are
        // staged again. (Undone, and that undone: the same.)
        if (verb == "absorb") return back_to(log[1].full, "--soft", "what was absorbed (" + what.substr(8) + ")");
        if (verb == "reset" && log.size() > 2 && log[1].what.starts_with("absorb: ") && log[0].full == log[2].full &&
            std::ranges::any_of(repo_.git_status_known()->entries, [](const GitEntry& e) { return e.staged(); }))
            return back_to(log[1].full, "--soft", what);
        if (verb == "commit" || verb == "commit (amend)") return back_to(log[1].full, "--soft", verb == "commit" ? "the commit " + what.substr(8) : "the amend " + what.substr(16));
        if (verb == "commit (merge)" || verb.starts_with("merge") || verb.starts_with("pull") || verb.starts_with("cherry-pick") || verb.starts_with("revert") ||
            verb.starts_with("reset") || verb.starts_with("am") || verb == "commit (cherry-pick)")
            return back_to(log[1].full, "--keep", what);
        status_.notify("Nothing blit knows how to undo: the last thing git did was " + what);
    });
}

// ---------------------------------------------------------------- fixups

// "Git: Fix up a commit with what is staged…": the branch's commits; the one
// chosen gets a fixup commit of what is staged (git commit --fixup), which
// "Squash the fixups" folds into it.
void GitMoreFeature::fixup_pick() {
    if (jujutsu_instead(repo_, status_, "Jujutsu stages nothing: Edit (e on a change's row in History) works on that change itself, and Squash moves this one into its parent")) return;
    const GitStatus* st = repo_.git_status_known();
    const std::vector<GitCommit>* log = repo_.git_log_known();
    if (!st || !log) return status_.notify("Not in a git repository");
    if (std::ranges::none_of(st->entries, [](const GitEntry& e) { return e.staged(); })) return status_.notify("Nothing is staged to fix a commit up with");
    std::vector<std::string> rows, hashes;
    for (const GitCommit& c : *log) {
        if (c.subject.starts_with("fixup! ") || c.subject.starts_with("squash! ")) continue;
        hashes.push_back(c.full.empty() ? c.hash : c.full);
        rows.push_back(c.hash + "  " + c.subject + "  \xC2\xB7 " + c.author + ", " + c.when);
    }
    if (rows.empty()) return status_.notify("No commits to fix up");
    status_.choose("Fix up which commit", std::move(rows), [this, hashes](int i) {
        if (i >= 0 && static_cast<size_t>(i) < hashes.size()) fixup(hashes[static_cast<size_t>(i)], false);
    });
}

void GitMoreFeature::fixup(const std::string& commit, bool squash) {
    repo_.git_checked(true, "Not committed", [this, commit, squash] {
        repo_.git_act({"commit", squash ? "--squash=" + commit : "--fixup=" + commit, "--no-edit"}, squash ? "Squash commit" : "Fixup commit", {});
    });
}

// "Git: Squash the fixups (autosquash)": an interactive rebase whose to-do
// is git's own, with each fixup! and squash! commit moved under the one it
// names, taken as it is (nothing to edit); from the branch the one checked
// out follows, else from the first commit. Asked first, naming them.
void GitMoreFeature::autosquash() {
    if (jujutsu_instead(repo_, status_, "Jujutsu needs no fixup commits: s on a change's row in History squashes it into its parent, and what is on it follows")) return;
    const GitStatus* st = repo_.git_status_known();
    const std::vector<GitCommit>* log = repo_.git_log_known();
    if (!st || !log) return status_.notify("Not in a git repository");
    if (st->halfway()) return status_.notify("A rebase, merge, cherry-pick or revert is under way");
    size_t n = 0;
    for (const GitCommit& c : *log) n += c.subject.starts_with("fixup! ") || c.subject.starts_with("squash! ") || c.subject.starts_with("amend! ");
    if (!n) return status_.notify("No fixup! or squash! commits to fold in");
    const std::string base = st->upstream;
    if (!status_.confirm("Fold " + std::to_string(n) + (n == 1 ? " fixup commit" : " fixup commits") + " into the commits they name, rebasing " +
                     (base.empty() ? "the whole branch" : "onto " + base) + "?",
                 "Squash")) return;
    std::vector<std::string> args = {"-c", "sequence.editor=true", "rebase", "-i", "--autosquash"};
    if (base.empty()) args.push_back("--root");
    else args.push_back(base);
    repo_.git_act(std::move(args), "Autosquash", {});
}

// ---------------------------------------------------------------- the Git tab's actions, as commands

// "Git: Abort the merge, rebase or cherry-pick": whichever is under way (a revert too).
void GitMoreFeature::abort() {
    const GitStatus* st = repo_.git_status_known();
    if (!st) return status_.notify("Not in a git repository");
    if (st->kind == VcsKind::kJj) return status_.notify(repo_.git_vcs().step(gitui::kActAbortMerge, {}, *st).note);
    const char* what = st->rebasing ? "abortrebase" : st->picking ? "abortpick" : st->reverting ? "abortrevert" : st->merging ? "abort" : nullptr;
    if (!what) return status_.notify("No merge, rebase, cherry-pick or revert is under way");
    repo_.panel_show_git();
    repo_.git_command(what, {});
}

// "Git: Revert a commit…": one of History's, or any typed; the Git tab
// makes the commit that takes it back.
void GitMoreFeature::revert_pick() {
    const std::vector<GitCommit>* log = repo_.git_log_known();
    if (!repo_.git_status_known() || !log) return status_.notify("Not in a git repository");
    std::vector<std::string> rows, revs;
    for (const GitCommit& c : *log) {
        revs.push_back(c.full.empty() ? c.hash : c.full);
        rows.push_back(c.hash + "  " + c.subject + "  \xC2\xB7 " + c.author + ", " + c.when);
    }
    auto go = [this](const std::string& rev) {
        repo_.panel_show_git();
        repo_.git_command("revert", rev);
    };
    status_.choose("Revert which commit", std::move(rows), [revs, go](int i) {
        if (i >= 0 && static_cast<size_t>(i) < revs.size()) go(revs[static_cast<size_t>(i)]);
    });
    status_.choose_typed([go](const std::string& typed) {
        const size_t a = typed.find_first_not_of(" \t"), b = typed.find_last_not_of(" \t");
        if (a != std::string::npos) go(typed.substr(a, b + 1 - a));
    });
}

// "Git: Delete a branch…": the local branches but the one checked out;
// the one chosen deleted (asked first, by the Git tab).
void GitMoreFeature::branch_delete_pick() {
    const GitStatus* st = repo_.git_status_known();
    if (!st) return status_.notify("Not in a git repository");
    std::vector<std::string> names;
    for (const GitBranch& b : *repo_.git_branches_known())
        if ((!b.current || st->kind == VcsKind::kJj) && !b.remote) names.push_back(b.name);  // (no bookmark is checked out)
    if (names.empty()) return status_.notify(st->kind == VcsKind::kJj ? "No bookmark to delete" : "No branch to delete but the one checked out");
    status_.choose(std::string("Delete which ") + repo_.git_vcs().branch_said(), names, [this, names](int i) {
        if (i < 0 || static_cast<size_t>(i) >= names.size()) return;
        repo_.panel_show_git();
        repo_.git_command("delete", names[static_cast<size_t>(i)]);
    });
}

// "Git: Discard the file's changes": the file in front's changes not
// staged thrown away (asked first, by the Git tab).
void GitMoreFeature::discard_front() {
    const GitStatus* st = repo_.git_status_known();
    if (!st) return status_.notify("Not in a git repository");
    const Doc& d = *docs_.front_doc();
    const std::string rel = d.ed.path.empty() || d.gitview ? std::string() : path_in_repo(st->root, full_path(d.ed.path));
    if (rel.empty()) return status_.notify("The tab in front is not a file in the repository");
    const auto e = std::ranges::find_if(st->entries, [&](const GitEntry& x) { return x.path == rel; });
    if (e == st->entries.end() || !e->unstaged()) return status_.notify(rel + " " + (st->kind == VcsKind::kJj ? "has no changes" : "has no changes that are not staged"));
    if (d.ed.modified()) return status_.notify("Save or undo the tab's own changes first: discarding changes the file under it", 1);
    repo_.git_command("discard", rel);
}

// "Git: Apply a stash…", "Pop a stash…", "Drop a stash…", "Show a
// stash…": the stashes, newest first; the one chosen.
void GitMoreFeature::stash_pick(const std::string& verb) {
    const GitStatus* st = repo_.git_status_known();
    if (!st) return status_.notify("Not in a git repository");
    if (st->kind == VcsKind::kJj) return status_.notify(repo_.git_vcs().step(gitui::kActStash, {}, *st).note);
    const std::vector<GitStash>& stashes = *repo_.git_stashes_known();
    if (stashes.empty()) return status_.notify("No stashes");
    std::vector<std::string> rows, names;
    for (const GitStash& s : stashes) {
        names.push_back(s.name);
        rows.push_back(s.name + "  " + s.subject + "  \xC2\xB7 " + s.when);
    }
    const char* title = verb == "apply" ? "Apply which stash" : verb == "pop" ? "Pop which stash" : verb == "drop" ? "Drop which stash" : "Show which stash";
    status_.choose(title, std::move(rows), [this, names, verb](int i) {
        if (i < 0 || static_cast<size_t>(i) >= names.size()) return;
        if (verb != "showstash") repo_.panel_show_git();
        repo_.git_command(verb, names[static_cast<size_t>(i)]);
    });
}

// "Git: Rebase interactively onto…": the base chosen from the branch it
// follows, the other branches (local ones first) and the last few commits
// (HEAD~N); a name or a commit not listed may be typed.
void GitMoreFeature::rebase_onto_pick() {
    const GitStatus* st = repo_.git_status_known();
    const std::vector<GitCommit>* log = repo_.git_log_known();
    if (!st || !log) return status_.notify("Not in a git repository");
    if (st->kind == VcsKind::kJj) return repo_.git_rebase_open({});  // (it says how jj does it)
    std::vector<std::string> bases, rows;
    if (!st->upstream.empty()) {
        bases.push_back(st->upstream);
        rows.push_back(st->upstream + "  \xC2\xB7 the branch it follows");
    }
    for (const bool remote : {false, true})
        for (const GitBranch& b : *repo_.git_branches_known()) {
            if (b.current || b.remote != remote || b.name == st->upstream) continue;
            bases.push_back(b.name);
            rows.push_back(b.name + "  \xC2\xB7 " + (remote ? "remote branch" : "branch"));
        }
    for (const size_t n : {2, 3, 5, 10, 20})
        if (n < log->size()) {  // (only as far back as there is a commit before them)
            bases.push_back("HEAD~" + std::to_string(n));
            rows.push_back("The last " + std::to_string(n) + " commits  \xC2\xB7 HEAD~" + std::to_string(n) + ", from " + (*log)[n - 1].subject);
        }
    auto go = [this](const std::string& base) {
        const size_t a = base.find_first_not_of(" \t"), b = base.find_last_not_of(" \t");
        if (a != std::string::npos) repo_.git_rebase_open(base.substr(a, b + 1 - a));
    };
    if (bases.empty()) return status_.ask("Rebase onto", {}, go);
    status_.choose("Rebase interactively onto", std::move(rows), [bases, go](int i) {
        if (i >= 0 && static_cast<size_t>(i) < bases.size()) go(bases[static_cast<size_t>(i)]);
    });
    status_.choose_typed(go);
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
void GitMoreFeature::patches_out() {
    const GitStatus* st = repo_.git_status_known();
    const std::vector<GitCommit>* log = repo_.git_log_known();
    if (!st || !log || log->empty()) return status_.notify("Not in a git repository, or no commits");
    std::vector<std::string> rows, hashes;
    // (HEAD of a Jujutsu repository is what the change worked on is on, and
    // its History has other lines of work too: only what HEAD is on.)
    const bool jj = st->kind == VcsKind::kJj;
    std::vector<std::string> on = st->change.parents;
    for (const GitCommit& c : *log) {
        if (jj && std::ranges::none_of(on, [&](const std::string& p) { return c.full.starts_with(p); })) continue;
        if (jj) on.insert(on.end(), c.parents.begin(), c.parents.end());
        const size_t i = rows.size();
        hashes.push_back(c.full.empty() ? c.hash : c.full);
        rows.push_back(c.hash + "  " + c.subject + "  \xC2\xB7 " + (i == 0 ? "this one" : "it and the " + std::to_string(i) + " after it"));
    }
    if (rows.empty()) return status_.notify("No commits to save");
    const std::string root = st->root;
    status_.choose("Patches from which commit to HEAD", std::move(rows), [this, hashes, root](int i) {
        if (i < 0 || static_cast<size_t>(i) >= hashes.size()) return;
        const std::string from = hashes[static_cast<size_t>(i)];
        status_.ask("Into the folder", root + "/patches", [this, from, root](const std::string& typed) {
            if (typed.empty()) return;
            const std::string dir = path_for_repo(root, typed);
            if (dir.empty()) return status_.notify("The folder must be on the repository's machine", 1);
            // (The first commit of all has no parent: --root takes it.)
            repo_.git_ask({"rev-parse", "--verify", "-q", from + "^"}, "Patches", [this, from, dir](bool has_parent, std::string) {
                std::vector<std::string> args = {"format-patch", "-o", dir};
                if (has_parent) args.push_back(from + "^..HEAD");
                else args.insert(args.end(), {"--root", "HEAD"});
                repo_.git_ask(std::move(args), "Patches", [this, dir](bool ok, std::string text) {
                    if (!ok) return status_.notify("git format-patch: " + text, 1);
                    size_t n = 0;
                    for (const char c : text) n += c == '\n';
                    status_.notify("Saved " + std::to_string(n) + (n == 1 ? " patch in " : " patches in ") + dir);
                });
            });
        });
    });
}

// "Git: Apply a patch or a mailbox…": a mailbox of patches (format-patch's,
// or a list's: "From <hash>" first) is applied as commits, git am --3way
// (git's own undo takes it back); a plain diff to the files, git apply
// (all of it, or nothing and why). Its text is sent to git, so a file here
// applies to a repository on another machine too. In a repository here, the
// files it names are read before and after, so that the patch is one change
// to files (appfiletx.cpp) that "Undo the last change to files" takes back.
void GitMoreFeature::patches_in() {
    const GitStatus* st = repo_.git_status_known();
    if (!st) return status_.notify("Not in a git repository");
    const std::string root = st->root;
    status_.ask("Apply the patch or mailbox", is_remote(root) ? std::string() : root + "/", [this, root](const std::string& typed) {
        if (typed.empty()) return;
        std::string text, why;
        if (is_remote(typed)) return status_.notify("Copy the patch to this machine first, or apply it in a terminal there", 1);
        // (All of it, or none: git takes a mailbox cut short for a whole one.)
        if (!fs_read_whole(typed, &text, &why, kPatchMost, {})) return status_.notify("Cannot read " + typed + (why.empty() ? "" : ": " + why), 1);
        if (text.empty()) return status_.notify(typed + " is empty", 1);
        const bool mbox = text.starts_with("From ") || (text.find("\nFrom ") != std::string::npos && text.find("\nSubject: ") != std::string::npos);
        if (mbox) {
            repo_.git_act({"am", "--3way"}, "Apply patches", std::move(text));
            return;
        }
        // (git apply changes nothing unless all of it applies: what it says
        // when not is the Git tab's note, or the message.)
        if (is_remote(root)) return repo_.git_act({"apply", "-"}, "Apply patch", std::move(text));
        struct Before {
            PatchFile f;
            std::string text;
        };
        std::vector<Before> before;
        bool kept = true;  // (a file not read whole is not put back from what was read of it)
        for (PatchFile& f : patch_files(text)) {
            Before b{std::move(f), {}};
            if (!b.f.from.empty()) kept &= fs_read_whole(root + "/" + b.f.from, &b.text, &why, kPatchMost, {});
            before.push_back(std::move(b));
        }
        repo_.git_ask({"apply", full_path(typed)}, "Apply patch", [this, root, kept, before = std::move(before)](bool ok, std::string said) {
            if (!ok) return status_.notify("The patch was not applied: " + said.substr(0, said.find('\n')), 2);
            bool whole = kept;
            FileTx tx{"the patch", 0, {}};
            for (const Before& b : before) {
                std::string after, unread;
                if (!b.f.to.empty()) whole &= fs_read_whole(root + "/" + b.f.to, &after, &unread, kPatchMost, {});
                const std::string from = root + "/" + b.f.from, to = root + "/" + b.f.to;
                if (b.f.from.empty()) tx.steps.push_back({FileStep::kMake, to, {}, {}, after});
                else if (b.f.to.empty()) tx.steps.push_back({FileStep::kDelete, from, {}, b.text, {}});
                else {
                    if (from != to) tx.steps.push_back({FileStep::kMove, from, to, {}, {}});
                    if (b.text != after) tx.steps.push_back({FileStep::kText, to, {}, b.text, after});
                }
            }
            if (whole) session_.files_undo_keep(FilesUndo{std::move(tx), {}, {}});
            session_.reload_changed();
            status_.notify("Applied the patch: " + std::to_string(before.size()) + (before.size() == 1 ? " file" : " files") + (whole ? "" : " (one is too large for blit to undo it)"));
        });
    });
}

// ---------------------------------------------------------------- CI

// The status bar's word on CI: the pull request of the branch checked out
// and its checks, as the Git tab shows them (asked of the server in the
// background a minute apart; GitHub, a Gitea or a Forgejo).
std::string GitMoreFeature::ci_status_text() {
    const GitStatus* st = repo_.git_status_known();
    if (!st || st->branch.empty()) return {};
    return forge_.pr_branch_state(st->root, st->branch);
}

// "Git: Read the failed CI jobs' logs into Problems": the latest run on
// the branch checked out; each of its failed jobs' logs read as a build's
// output is (ci_log), what the compilers said there in the Problems tab.
void GitMoreFeature::ci_failed_logs() {
    const GitStatus* st = repo_.git_status_known();
    if (!st || st->branch.empty()) return status_.notify("No branch checked out");
    const std::string branch = st->branch;
    if (forge_.gitlab_origin()) return forge_.gitlab_pipelines();  // (GitLab's: listed, for the one to read)
    if (!forge_.forge_served("CI runs")) return;
    forge_.forge_server().ci_runs(branch, 1, [this, branch](const ForgeFault& f, const std::vector<CiRun>& runs) {
        if (!f.ok()) return status_.notify(f.why, f.level);
        if (runs.empty()) return status_.notify("No CI runs on " + branch);
        const i64 run = runs[0].id;
        const std::string title = runs[0].workflow + " #" + std::to_string(runs[0].number);
        forge_.forge_server().ci_run(run, [this, run, title](const ForgeFault& g, const CiRunView& v) {
            if (!g.ok()) return status_.notify(g.why, g.level);
            size_t n = 0;
            for (const CiJob& j : v.jobs)
                if (j.conclusion == "failure" || j.conclusion == "timed_out") forge_.ci_log(run, j.id, title + " " + j.name), ++n;
            if (!n) status_.notify("No failed jobs in " + title);
        });
    });
}

}  // namespace blit

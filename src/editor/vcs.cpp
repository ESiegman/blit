// Git's words and Jujutsu's for the same things (vcs.hpp): what the Git
// tab's diffs, histories and actions run in each.
#include "vcs.hpp"

#include <algorithm>

#include "gitpanel.hpp"
#include "jj.hpp"

namespace blit {

using namespace gitui;

namespace {

VcsStep said(std::string note, bool bad = false) {
    VcsStep s;
    s.handled = true;
    s.note = std::move(note);
    s.bad = bad;
    return s;
}
VcsStep runs(VcsWords args, std::string label, std::string input = {}) {
    VcsStep s;
    s.handled = true;
    s.args = std::move(args);
    s.label = std::move(label);
    s.input = std::move(input);
    return s;
}
VcsStep asks(std::string question, std::string yes, VcsStep s) {
    s.ask = std::move(question);
    s.yes = std::move(yes);
    return s;
}
// (Handled, with nothing to do: the action is not for what is picked.)
VcsStep nothing() {
    VcsStep s;
    s.handled = true;
    return s;
}

std::string plural(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// ---------------------------------------------------------------- Git

class GitVcs final : public Vcs {
public:
    VcsKind kind() const override { return VcsKind::kGit; }
    const char* name() const override { return "git"; }
    bool staging() const override { return true; }
    const char* base() const override { return "HEAD"; }
    const char* base_said() const override { return "the last commit"; }
    const char* branch_said() const override { return "branch"; }

    VcsWords show(const std::string& rev) const override { return {"show", "--stat", "--patch", "--no-ext-diff", rev}; }
    // (No file's text is read for it: names, and a rename only where the file is the same.)
    VcsWords brief(const std::string& rev) const override {
        return {"-c", "core.quotePath=false", "log", "-1", "-m", "--first-parent", "--no-color", "--no-show-signature", "--no-ext-diff", "--name-status", "--find-renames=100%",
                "--format=%h%x1f%an%x1f%ar%x1f%D%x1f%B%x1e", rev, "--"};
    }
    VcsWords show_stash(const std::string& stash) const override { return {"stash", "show", "-p", "--no-ext-diff", stash}; }
    // (The prefixes are spelt out: a patch of it goes back to git apply,
    // whatever the user's settings for diffs.)
    VcsWords file_diff(const std::string& rel, bool staged) const override {
        VcsWords args = {"diff", "--no-ext-diff", "--src-prefix=a/", "--dst-prefix=b/"};
        if (staged) args.push_back("--cached");
        args.insert(args.end(), {"--", git_pathspec(rel)});
        return args;
    }
    VcsWords file_since(const std::string& rev, const std::string& rel) const override {
        return {"diff", "--no-ext-diff", "--src-prefix=a/", "--dst-prefix=b/", rev, "--", git_pathspec(rel)};
    }
    VcsWords file_at(const std::string& rev, const std::string& rel) const override { return {"show", rev + ":" + rel}; }
    VcsWords project_since(const std::string& rev, bool branch) const override {
        return {"diff", "--no-ext-diff", "--src-prefix=a/", "--dst-prefix=b/", "--patch-with-stat", branch ? rev + "...HEAD" : rev, "--"};
    }
    VcsWords file_history(const std::string& rel) const override { return {"log", "--pretty=medium", "--no-ext-diff", "--follow", "--patch", "--", git_pathspec(rel)}; }
    VcsWords uncommitted(const std::string& root, const std::string& dir, bool staged) const override {
        VcsWords argv = {"git"};
        for (std::string& w : git_guard("git", root)) argv.push_back(std::move(w));
        argv.insert(argv.end(), {"-C", dir, "diff", staged ? "--cached" : "HEAD", "-U0", "--no-color", "--no-ext-diff", "--no-textconv", "--src-prefix=a/", "--dst-prefix=b/"});  // (whatever diff.noprefix says)
        return argv;
    }

    std::vector<u32> rows(const GitStatus& st, bool remote) const override {
        // (Pull, Push and Fetch only where there is a remote to do them
        // with; Amend and Stash only where there is a commit.)
        const bool born = !st.head.empty();
        std::vector<u32> out;
        for (const u32 a : {kActCommit, kActAmend, kActPull, kActPush, kActFetch, kActStageAll, kActStash, kActNewBranch, kActNewTag, kActBlame})
            if ((remote || (a != kActPull && a != kActPush && a != kActFetch)) && (born || (a != kActAmend && a != kActStash && a != kActNewTag))) out.push_back(a);
        if (st.merging) out.push_back(kActAbortMerge);
        if (st.rebasing || st.picking || st.reverting) out.push_back(kActContinue);
        if (st.skips) out.push_back(kActSkipCommit);
        if (st.rebasing) out.push_back(kActAbortRebase);
        if (st.picking) out.push_back(kActAbortPick);
        if (st.reverting) out.push_back(kActAbortRevert);
        if (st.bisect.on) out.insert(out.end(), {kActBisectGood, kActBisectBad, kActBisectSkip, kActBisectRun, kActBisectReset});
        return out;
    }
    std::string label(u32, const GitStatus&, const std::string&) const override { return {}; }

    VcsStep commit(const std::string& message, const GitStatus& st) const override {
        bool any_staged = false;
        u32 known = 0, fresh = 0;
        for (const GitEntry& e : st.entries) any_staged |= e.staged(), known += e.unstaged() && e.index != '?', fresh += e.index == '?';
        // (Only files git does not know yet: a commit would take nothing,
        // and git's "On branch main" would be all it said. A merge's
        // commit takes its resolution, staged or not.)
        if (!any_staged && !known && !st.merging)
            return said(fresh ? "Nothing staged: " + std::to_string(fresh) + (fresh == 1 ? " new file is" : " new files are") + " not in git yet. Stage all (or a file's row, s), then commit"
                              : std::string("Nothing to commit"));
        // With nothing staged, a commit takes every change to a file git already knows.
        return runs(any_staged ? VcsWords{"commit", "-q", "-F", "-"} : VcsWords{"commit", "-q", "-a", "-F", "-"}, "Commit", message + "\n");
    }
    VcsStep push(const std::string& remote, bool force, const GitStatus& st) const override {
        VcsStep s = runs({"push"}, force ? "Force push" : "Push");
        s.net = force ? "git push --force-with-lease" : "git push";
        if (force) s.args.insert(s.args.end(), {"--force-with-lease", "--force-if-includes"});
        if (st.upstream.empty()) s.args.insert(s.args.end(), {"-u", remote, "HEAD"});
        return s;
    }

    VcsStep step(u32 action, const VcsAsk& ask, const GitStatus& st) const override {
        const std::string& name = ask.name;
        const auto of = [&](VcsAsk::Of kind) { return ask.of == kind || ask.of == VcsAsk::kNamed ? name : std::string(); };
        switch (action) {
            case kActBisectReset: return runs({"bisect", "reset"}, "End bisect");
            case kActPull: {
                VcsStep s = runs({"pull", "--no-edit"}, "Pull");
                s.net = "git pull";
                return s;
            }
            case kActFetch: {
                VcsStep s = runs({"fetch", "--all", "--prune"}, "Fetch");
                s.net = "git fetch";
                return s;
            }
            case kActAbortMerge: return runs({"merge", "--abort"}, "Abort merge");
            case kActStage: return name.empty() ? nothing() : runs({"add", "--", git_pathspec(name)}, "Stage");
            case kActStageAll: return runs({"add", "-A"}, "Stage all");
            case kActUnstageAll:  // (the changes stay in the files)
                return st.head.empty() ? runs({"rm", "-r", "--cached", "-q", "--", ":/"}, "Unstage all") : runs({"reset", "-q"}, "Unstage all");
            case kActUnstage: {
                if (name.empty()) return nothing();
                if (st.head.empty()) return runs({"rm", "--cached", "-q", "--", git_pathspec(name)}, "Unstage");  // (no commit yet to go back to)
                VcsWords args = {"restore", "--staged", "--", git_pathspec(name)};
                if (ask.entry && !ask.entry->from.empty()) args.push_back(git_pathspec(ask.entry->from));
                return runs(std::move(args), "Unstage");
            }
            case kActDiscard:
                if (!ask.entry || ask.entry->index == '?') return said("A file git does not know is not thrown away from here (the Files tab can move it to the Trash)");
                return asks("Throw away the changes to " + std::string(name_of(name)) + " that are not staged? This cannot be undone.", "Discard", runs({"restore", "--", git_pathspec(name)}, "Discard"));
            case kActSwitch: {
                if (name.empty()) return nothing();
                // A branch on a server gets a local one of the same name that follows it.
                VcsStep s = runs(ask.of == VcsAsk::kBranch && ask.remote_branch ? VcsWords{"switch", "-q", "--track", name} : VcsWords{"switch", "-q", name}, "Switch");
                s.switches = true;
                return s;
            }
            case kActMerge: return name.empty() ? nothing() : runs({"merge", "--no-edit", name}, "Merge");
            case kActDeleteBranch: return name.empty() ? nothing() : asks("Delete the branch " + name + "?", "Delete", runs({"branch", "-d", name}, "Delete branch"));
            case kActNewTag:
                if (ask.of != VcsAsk::kNamed) return {};  // (its name is asked for)
                if (name[0] != '-') return runs({"tag", name}, "New tag");
                [[fallthrough]];
            case kActNewBranch: {
                if (ask.of != VcsAsk::kNamed) return {};
                VcsStep s = runs({"switch", "-q", "-c", name}, "New branch");
                s.switches = true;
                return s;
            }
            case kActPop: return name.empty() ? nothing() : runs({"stash", "pop", "-q", name}, "Pop stash");
            case kActApply: return name.empty() ? nothing() : runs({"stash", "apply", "-q", name}, "Apply stash");
            case kActDrop: return name.empty() ? nothing() : asks("Drop " + name + "? Its changes are gone with it.", "Drop", runs({"stash", "drop", "-q", name}, "Drop stash"));
            // The branch checked out rebased onto another (it asks: the
            // commits are made anew), a commit cherry-picked from another
            // branch's history. Either stops at conflicts for them to be
            // settled, staged, and then continued (or given up).
            case kActRebase: {
                const std::string onto = of(VcsAsk::kBranch);
                if (onto.empty() || onto == st.branch) return nothing();
                const std::string what = st.branch.empty() ? std::string("what is checked out") : st.branch;
                return asks("Rebase " + what + " onto " + onto + "? Its commits are made again on top of " + onto + ".", "Rebase", runs({"rebase", onto}, "Rebase"));
            }
            case kActContinue:
                if (st.rebasing) return runs({"rebase", "--continue"}, "Continue rebase");
                if (st.reverting) return runs({"revert", "--continue"}, "Continue revert");
                return st.picking ? runs({"cherry-pick", "--continue"}, "Continue cherry-pick") : nothing();
            // (Asked first: git puts the files back as the last commit has them.)
            case kActSkipCommit: {
                if (!st.skips) return said("Nothing has stopped at a commit to skip");
                const char* what = st.rebasing ? "rebase" : st.reverting ? "revert" : "cherry-pick";
                const std::string subject = st.merge_msg.substr(0, st.merge_msg.find('\n'));
                return asks("Skip " + (subject.empty() ? std::string("this commit") : "\"" + subject + "\"") + "? The " + what + " goes on without it, and what was done to settle its conflicts is lost.", "Skip",
                            runs({what, "--skip"}, "Skip commit"));
            }
            case kActAbortRebase: return runs({"rebase", "--abort"}, "Abort rebase");
            case kActPick: return of(VcsAsk::kCommit).empty() ? nothing() : runs({"cherry-pick", name}, "Cherry-pick");
            case kActAbortPick: return runs({"cherry-pick", "--abort"}, "Abort cherry-pick");
            // (A commit that takes it back: not asked, Undo takes that back.)
            case kActRevert: return of(VcsAsk::kCommit).empty() || name[0] == '-' ? nothing() : runs({"revert", "--no-edit", name}, "Revert");
            case kActAbortRevert: return runs({"revert", "--abort"}, "Abort revert");
            case kActPushTag: return of(VcsAsk::kTag).empty() ? nothing() : runs({"push", ask.server, "refs/tags/" + name}, "Push tag");
            case kActDeleteTag:
                return of(VcsAsk::kTag).empty() ? nothing() : asks("Delete the tag " + name + " here? (One pushed stays on the server.)", "Delete", runs({"tag", "-d", name}, "Delete tag"));
            case kActSubmodules: return runs({"submodule", "update", "--init", "--recursive"}, "Update submodules");
            // What Jujutsu alone has, by what git does instead.
            case kActDescribe: return said("Amend changes the last commit's message in a Git repository");
            case kActNewChange: return said("A Git repository has no change to start: Commit takes what is changed");
            case kActEdit: return said("Editing a commit is Jujutsu's: in a Git repository, Rebase interactively stops at one");
            case kActSquash: return said("Amend puts what is staged into the last commit in a Git repository");
            case kActAbandon: return said("Abandoning a change is Jujutsu's: in a Git repository, Rebase interactively drops a commit");
            case kActRedo: return said("The reflog has every commit git was at: Go back in the reflog");
            case kActMoveBookmark: return said("A Git branch goes along with its commits: there is no bookmark to move");
            case kActPushChange: return said("Push sends the branch in a Git repository: New branch makes one for these commits first");
            case kActPushDeleted: return said("Deleting a branch on the server is git push --delete");
            default: return {};
        }
    }
};

// ---------------------------------------------------------------- Jujutsu

class JjVcs final : public Vcs {
public:
    VcsKind kind() const override { return VcsKind::kJj; }
    const char* name() const override { return "jj"; }
    bool staging() const override { return false; }
    const char* base() const override { return "@-"; }
    const char* base_said() const override { return "the parent change"; }
    const char* branch_said() const override { return "bookmark"; }

    // (What only reads leaves the change as it is: the status has jj take
    // the files into it.)
    static VcsWords reads(VcsWords words) {
        words.insert(words.begin(), {"jj", "--ignore-working-copy"});
        return words;
    }
    VcsWords show(const std::string& rev) const override { return reads({"show", "--stat", "--git", "-T", jj_heading(false), jj_rev(rev)}); }
    VcsWords brief(const std::string& rev) const override {
        return reads({"show", "--summary", "-T",
                      "change_id.shortest(8) ++ \" \" ++ commit_id.shortest(8) ++ \"\\x1f\" ++ author.name() ++ \"\\x1f\" ++ author.timestamp().ago() ++ \"\\x1f\" ++ "
                      "separate(\", \", local_bookmarks.map(|b| b.name()).join(\", \"), tags.map(|t| \"tag: \" ++ t.name()).join(\", \")) ++ \"\\x1f\" ++ description ++ \"\\x1e\"",
                      jj_rev(rev)});
    }
    VcsWords show_stash(const std::string& stash) const override { return show(stash); }
    VcsWords file_diff(const std::string& rel, bool) const override { return reads({"diff", "--git", "-r", "@", jj_file(rel)}); }
    VcsWords file_since(const std::string& rev, const std::string& rel) const override {
        return is_base(rev) ? file_diff(rel, false) : reads({"diff", "--git", "--from", jj_rev(rev), jj_file(rel)});
    }
    // (Of a change with several parents, the newest: one revision is asked for.)
    VcsWords file_at(const std::string& rev, const std::string& rel) const override {
        return reads({"file", "show", "-r", rev.empty() || is_base(rev) ? std::string("latest(@-, 1)") : jj_rev(rev), jj_file(rel)});
    }
    VcsWords project_since(const std::string& rev, bool branch) const override {
        if (is_base(rev) && !branch) return reads({"diff", "--stat", "--git", "-r", "@"});
        return reads({"diff", "--stat", "--git", "--from", branch ? "fork_point((" + jj_rev(rev) + ") | @)" : jj_rev(rev)});
    }
    VcsWords file_history(const std::string& rel) const override {
        return reads({"log", "--no-graph", "--git", "-T", jj_heading(true), "-r", "::@", jj_file(rel)});
    }
    VcsWords uncommitted(const std::string& root, const std::string& dir, bool) const override { return jj_words("jj", {"-R", dir, "diff", "--git", "-r", "@"}, git_held_back(root)); }

    std::vector<u32> rows(const GitStatus& st, bool remote) const override {
        const GitStatus::Change& c = st.change;
        std::vector<u32> out = {kActCommit, kActDescribe, kActNewChange};
        if (!c.parents.empty() && (!c.empty || !c.description.empty())) out.push_back(kActSquash);
        if (remote) out.insert(out.end(), {kActFetch, kActPush});
        if (c.bookmark_behind) out.push_back(kActMoveBookmark);
        out.insert(out.end(), {kActNewBranch, kActNewTag, kActUndo});
        if (!c.redo.empty()) out.push_back(kActRedo);
        out.push_back(kActBlame);
        return out;
    }
    std::string label(u32 action, const GitStatus& st, const std::string&) const override {
        const GitStatus::Change& c = st.change;
        switch (action) {
            case kActCommit: {
                size_t files = 0;
                for (const GitEntry& e : st.entries) files += e.index != '?';
                return !can_commit(st) ? "Nothing to commit" : c.empty ? std::string("Commit the merge") : "Commit " + plural(files, "changed file", "changed files");
            }
            case kActDescribe: return "Describe the change";
            case kActNewChange: return "New change";
            case kActSquash: return "Squash into the parent";
            case kActPush: return st.branch.empty() ? "Push as a new bookmark" : "Push " + st.branch;
            case kActMoveBookmark: return "Move " + st.branch + (tip(st) == "@" ? " to this change" : " to the parent");
            case kActNewBranch: return "New bookmark\xE2\x80\xA6";
            case kActUndo: return c.undo.empty() ? std::string("Nothing to undo") : "Undo: " + c.undo;
            case kActRedo: return "Redo: " + c.redo;
            default: return {};
        }
    }

    bool own_keys() const override { return true; }
    std::vector<VcsKey> keys(const VcsAsk& p, const GitStatus& st) const override {
        std::vector<VcsKey> out;
        if (p.of == VcsAsk::kFile && p.entry) {
            const GitEntry& e = *p.entry;
            if (e.index == '?') {
                out.push_back({'\r', "open", "Open", kActOpenDiff});
                out.push_back({'s', "track", "Track it (jj file track)", kActStage});
                out.push_back({'i', "ignore", "Ignore (.gitignore)", kActIgnore});
                return out;
            }
            out.push_back({'\r', e.conflict ? "merge" : "diff", e.conflict ? "Merge its conflicts" : "Show the changes", kActOpenDiff});
            if (e.work != 'U') {
                out.push_back({'s', "squash", "Squash its changes into the parent", kActSquash});
                out.push_back({'\b', "discard", "Discard the changes", kActDiscard});
            }
            if (e.work == 'A') out.push_back({'i', "ignore", "Ignore (.gitignore) and leave it out", kActIgnore});
            out.push_back({'o', "open", "Open the file", kActOpenFile});
        } else if (p.of == VcsAsk::kBranch) {
            out.push_back({'\r', "new change on it", "New change on " + p.name, kActSwitch});
            out.push_back({'m', "merge", "Merge " + p.name + " with this change", kActMerge});
            out.push_back({'r', "rebase onto", "Rebase this change onto " + p.name, kActRebase});
            out.push_back({'h', "history", "Show its history (or back)", kActHistory});
            out.push_back({'f', "files", "Browse its files", kActBrowse});
            if (!p.remote_branch) {
                out.push_back({'b', "move here", "Move " + p.name + (tip(st) == "@" ? " to this change" : " to this change's parent"), kActMoveBookmark});
                out.push_back({'\b', "delete", "Delete " + p.name + "\xE2\x80\xA6", kActDeleteBranch});
            }
            out.push_back({'y', "copy name", "Copy its name", kActCopyName});
        } else if (p.of == VcsAsk::kCommit && p.commit) {
            const bool working = p.commit->marks & GitCommit::kWorking, fixed = p.commit->marks & GitCommit::kImmutable;
            out.push_back({'\r', "show", "Show the change", kActShowCommit});
            out.push_back({'f', "files", "Browse its files", kActBrowse});
            out.push_back({'n', "new on it", "New change on it", kActNewChange});
            if (!fixed) {
                if (!working) out.push_back({'e', "edit", "Edit it", kActEdit});
                out.push_back({'s', "squash", "Squash into its parent", kActSquash});
            }
            if (!working) out.push_back({'r', "rebase onto", "Rebase this change onto it", kActRebase});
            if (!st.branch.empty()) out.push_back({'b', "bookmark here", "Move " + st.branch + " here", kActMoveBookmark});
            if (!working) out.push_back({'c', "copy here", "Copy it under this change", kActPick});
            if (!working) out.push_back({'v', "revert", "Revert it, in a change under this one", kActRevert});
            out.push_back({'y', "copy id", "Copy its id", kActCopyName});
            if (!fixed) out.push_back({'\b', "abandon", "Abandon it\xE2\x80\xA6", kActAbandon});
        } else if (p.of == VcsAsk::kTag) {
            out.push_back({'\r', "show", "Show the tag", kActShowTag});
            out.push_back({'f', "files", "Browse its files", kActBrowse});
            out.push_back({'p', "push", "Push it", kActPushTag});
            out.push_back({'\b', "delete", "Delete it\xE2\x80\xA6", kActDeleteTag});
        }
        return out;
    }

    VcsStep commit(const std::string& message, const GitStatus& st) const override {
        if (!can_commit(st)) return said("Nothing to commit: this change is empty (Describe gives it a message all the same)");
        return runs({"jj", "commit", "--message=" + message}, "Commit");
    }
    VcsStep push(const std::string& remote, bool, const GitStatus& st) const override {
        // (The bookmark's own server, once it has one. A new bookmark is
        // turned down unless the server's is to be followed: it is, from
        // the push on, as git push -u has it.)
        const size_t at = st.upstream.rfind('@');
        const std::string to = at == std::string::npos ? remote : st.upstream.substr(at + 1);
        if (st.branch.empty()) return push_change(to, st);
        VcsWords args = {"jj"};
        if (st.upstream.empty()) args.insert(args.end(), {"--config", "remotes." + toml_key(to) + ".auto-track-bookmarks=\"*\""});
        args.insert(args.end(), {"git", "push", "--remote", to, "--bookmark", jj_exactly(st.branch)});
        VcsStep s = runs(std::move(args), "Push");
        s.net = "jj git push";
        return s;
    }

    VcsStep step(u32 action, const VcsAsk& ask, const GitStatus& st) const override {
        const std::string& name = ask.name;
        const GitStatus::Change& c = st.change;
        const bool named = ask.of == VcsAsk::kNamed;
        // The change an action is about: the one picked or named, else the one being worked on.
        const std::string rev = ask.of == VcsAsk::kCommit || named ? jj_rev(name) : ask.of == VcsAsk::kBranch ? jj_symbol(name, ask.remote_branch) : std::string();
        const std::string label_of = ask.of == VcsAsk::kCommit || named || ask.of == VcsAsk::kBranch ? name : std::string("this change");
        switch (action) {
            case kActDescribe: {
                std::string text = named ? name : ask.message;
                while (!text.empty() && (text.back() == '\n' || text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) text.pop_back();
                if (text.empty() && c.description.empty()) return {};  // (it needs saying: the message field)
                return runs({"jj", "describe", "--message=" + text}, "Describe");
            }
            case kActNewChange:
            case kActSwitch: {
                VcsStep s = runs(rev.empty() ? VcsWords{"jj", "new"} : VcsWords{"jj", "new", rev}, "New change");
                s.switches = !rev.empty();
                return s;
            }
            case kActEdit: {
                if (rev.empty()) return nothing();
                VcsStep s = runs({"jj", "edit", rev}, "Edit");
                s.switches = true;
                return s;
            }
            case kActAmend:
            case kActSquash:
                if (ask.of == VcsAsk::kFile || (named && ask.entry)) {
                    if (ask.entry && ask.entry->index == '?') return said(std::string(name_of(name)) + " is not in the change: s on its row tracks it");
                    VcsWords args = {"jj", "squash", jj_file(name)};
                    if (ask.entry && !ask.entry->from.empty()) args.push_back(jj_file(ask.entry->from));
                    return runs(std::move(args), "Squash");
                }
                return runs(rev.empty() || ask.of == VcsAsk::kBranch ? VcsWords{"jj", "squash"} : VcsWords{"jj", "squash", "-r", rev}, "Squash");
            case kActAbandon:
                return asks("Abandon " + label_of + "? What it changes goes with it, and what is on it is made again without it. (Undo brings it back.)", "Abandon",
                            runs({"jj", "abandon", rev.empty() ? std::string("@") : rev}, "Abandon"));
            case kActUndo: return runs({"jj", "@undo"}, "Undo");
            case kActRedo: return runs({"jj", "@redo"}, "Redo");
            case kActRebase:  // (with everything it is on that the other is not: a conflict stays in the change, to be settled when wanted)
                if (rev.empty() || (ask.commit && (ask.commit->marks & GitCommit::kWorking))) return nothing();
                return runs({"jj", "rebase", "-b", "@", "--onto", rev}, "Rebase");
            case kActMerge:  // (a change on both; an empty one's place is taken)
                if (rev.empty()) return nothing();
                return runs({"jj", "new", c.empty && c.description.empty() && c.parents.size() == 1 ? "@-" : "@", rev}, "Merge");
            case kActPick: return rev.empty() ? nothing() : runs({"jj", "duplicate", rev, "--insert-before", "@"}, "Copy");
            case kActRevert: return rev.empty() ? nothing() : runs({"jj", "revert", "-r", rev, "--insert-before", "@"}, "Revert");
            case kActMoveBookmark: {
                const bool other = ask.of == VcsAsk::kBranch || named;
                const std::string which = other ? name : st.branch;
                if (which.empty()) return said("No bookmark near this change to move: New bookmark makes one here");
                return runs({"jj", "bookmark", "set", "--allow-backwards", "-r", ask.of == VcsAsk::kCommit ? rev : tip(st), "--", which}, "Move " + which);
            }
            case kActNewBranch:
                if (!named) return {};
                return runs({"jj", "bookmark", "create", "-r", new_tip(st), "--", name}, "New bookmark");
            case kActNewTag:
                if (!named) return {};
                return runs({"jj", "tag", "set", "-r", new_tip(st), "--", name}, "New tag");
            case kActDeleteBranch:
                if (name.empty()) return nothing();
                if (ask.remote_branch) return said(name + " is the server's: it goes when the bookmark is deleted here and the deletion is pushed");
                return asks("Delete the bookmark " + name + "? (Its changes stay; right-click Push pushes the deletion.)", "Delete", runs({"jj", "bookmark", "delete", jj_exactly(name)}, "Delete bookmark"));
            case kActDeleteTag:
                if (ask.of != VcsAsk::kTag && !named) return nothing();
                return asks("Delete the tag " + name + " here? (One pushed stays on the server.)", "Delete", runs({"jj", "tag", "delete", jj_exactly(name)}, "Delete tag"));
            case kActPushTag: {
                if (ask.of != VcsAsk::kTag && !named) return nothing();
                const std::string to = ask.server.empty() ? std::string("origin") : ask.server;
                // (jj pushes tags itself from 0.43 on; git does, where it can.)
                VcsStep s = c.colocated ? runs({"push", to, "refs/tags/" + name}, "Push tag") : runs({"jj", "git", "push", "--remote", to, "--tag", jj_exactly(name)}, "Push tag");
                s.net = "jj git push";
                return s;
            }
            case kActPushChange: return push_change(ask.server.empty() ? std::string("origin") : ask.server, st);
            case kActPushDeleted: {
                VcsStep s = runs({"jj", "git", "push", "--deleted"}, "Push the deletions");
                s.net = "jj git push";
                return s;
            }
            case kActFetch: {
                VcsStep s = runs({"jj", "git", "fetch", "--all-remotes"}, "Fetch");
                s.net = "jj git fetch";
                return s;
            }
            case kActDiscard: {
                if (!ask.entry || ask.entry->index == '?') return said("A file jj does not track is not thrown away from here (the Files tab can move it to the Trash)");
                VcsWords args = {"jj", "restore", jj_file(name)};
                if (!ask.entry->from.empty()) args.push_back(jj_file(ask.entry->from));
                return runs(std::move(args), "Discard");  // (not asked: Undo brings them back)
            }
            case kActStage:
                if (ask.entry && ask.entry->index == '?') return runs({"jj", "file", "track", jj_file(name)}, "Track");
                [[fallthrough]];
            case kActUnstage:
            case kActStageAll:
            case kActUnstageAll: return said("Jujutsu stages nothing: the change has every edit as it is saved. Squash on a file's row moves only that file's into the parent");
            case kActStash:
            case kActStashAll:
            case kActStashKeep:
            case kActPop:
            case kActApply:
            case kActDrop:
            case kActShowStash: return said("Jujutsu needs no stash: New change leaves this one as it is, and Edit on its row in History comes back to it");
            case kActPull: return said("Jujutsu has no pull: Fetch, then Rebase onto the server's bookmark (r on its row)");
            case kActForcePush: return said("Push does it: jj replaces what the server has where a change was made again, unless someone else pushed there since");
            case kActAbortMerge:
            case kActAbortRebase:
            case kActAbortPick:
            case kActAbortRevert:
            case kActSkipCommit:
            case kActContinue: return said("Nothing is ever halfway in a Jujutsu repository: a merge or a rebase finishes, its conflicts kept in the change, and Undo takes it back");
            case kActBisectStart:
            case kActBisectGood:
            case kActBisectBad:
            case kActBisectSkip:
            case kActBisectRun:
            case kActBisectReset: return said("Bisecting from the tab is for Git repositories (jj bisect run in a terminal finds a bad change)");
            case kActNewTree:
            case kActRemoveTree:
            case kActOpenTree: return said("Worktrees are for Git repositories (jj workspace add makes another folder of this one)");
            case kActSubmodules: return said("Jujutsu leaves submodules alone: git submodule update in a terminal checks them out");
            default: return {};
        }
    }

private:
    static bool is_base(const std::string& rev) { return rev == "HEAD" || rev == "@-"; }
    // (jj names the bookmark after the change, and it follows the server's.)
    static VcsStep push_change(const std::string& to, const GitStatus& st) {
        VcsStep s = runs({"jj", "git", "push", "--remote", to, "--change", tip(st)}, "Push");
        s.net = "jj git push";
        return s;
    }
    static bool can_commit(const GitStatus& st) { return !st.change.empty || st.change.parents.size() > 1; }
    // The newest change with something in it and a message: this one, or
    // what it is on. (Where a bookmark belongs: what it is on can be pushed.)
    static std::string tip(const GitStatus& st) {
        const GitStatus::Change& c = st.change;
        return (!c.empty && !c.description.empty()) || c.parents.size() != 1 ? "@" : "@-";
    }
    // And where a new bookmark or tag goes: this change unless it is empty.
    static std::string new_tip(const GitStatus& st) {
        const GitStatus::Change& c = st.change;
        return !c.empty || !c.description.empty() || c.parents.size() != 1 ? "@" : "@-";
    }
    // A remote's name as a key of a setting: jj's settings are TOML.
    static std::string toml_key(const std::string& name) {
        std::string out = "\"";
        for (const char c : name) {
            if (c == '"' || c == '\\') out += '\\';
            out += c;
        }
        return out + "\"";
    }
};

}  // namespace

const Vcs& vcs_of(VcsKind kind) {
    static const GitVcs git;
    static const JjVcs jj;
    return kind == VcsKind::kJj ? static_cast<const Vcs&>(jj) : git;
}

namespace {

bool is_jj(const VcsWords& args) { return !args.empty() && args[0] == "jj"; }

}  // namespace

std::string_view vcs_verb(const VcsWords& args) {
    if (!is_jj(args)) return args.empty() ? std::string_view() : std::string_view(args[0]);
    for (size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--config") ++i;  // (and its value)
        else if (!args[i].starts_with("-")) return args[i];
    }
    return {};
}

bool vcs_of_files(const VcsWords& args) {
    if (vcs_verb(args) != "diff") return false;
    if (is_jj(args)) return std::ranges::find(args, std::string("--to")) == args.end();
    return std::ranges::none_of(args, [](const std::string& a) { return a == "--cached" || a == "--staged" || a.find("..") != std::string::npos; });
}

bool vcs_old_side(const VcsWords& args, bool staged, std::string* rev) {
    rev->clear();
    if (vcs_verb(args) != "diff") return false;
    if (is_jj(args)) {
        const auto from = std::ranges::find(args, std::string("--from"));
        if (from != args.end() && from + 1 != args.end()) return *rev = *(from + 1), vcs_of_files(args);
        *rev = "@-";
        return vcs_of_files(args);
    }
    if (staged) return *rev = "HEAD", true;
    const auto dd = std::ranges::find(args, std::string("--"));
    if (dd == args.begin() || dd == args.end()) return false;
    const std::string& before = *(dd - 1);
    if (before.starts_with("-")) return true;  // (no commit named: what is not staged, against what is)
    if (before.find("..") != std::string::npos) return false;
    *rev = before;
    return true;
}

std::string vcs_short(const std::string& rev) { return is_object_id(rev) ? rev.substr(0, 10) : rev; }

}  // namespace blit

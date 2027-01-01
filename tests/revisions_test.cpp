// The list every Git question for a commit, a branch or a tag asks with: its
// one order, what is typed in it, the preview (src/editor/revisions.hpp).
#include <cstdio>
#include <string>

#include "revisions.hpp"
#include "vcs.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string revs(const RevisionList& l) {
    std::string out;
    for (const Revision& r : l.rows) out += (out.empty() ? "" : " ") + r.rev;
    return out;
}

static GitCommit commit(const std::string& hash, const std::string& subject) {
    GitCommit c;
    c.hash = hash;
    c.full = hash + std::string(33, '0');
    c.subject = subject;
    c.author = "Ada";
    c.when = "2 days ago";
    return c;
}

int main() {
    const std::vector<GitBranch> branches = {{"origin/main", false, true, false}, {"main", true, false, false}, {"topic", false, false, false}, {"origin/topic", false, true, false}};
    const std::vector<std::string> tags = {"v2", "v1"};
    const std::vector<GitCommit> log = {commit("1111111", "Two"), commit("2222222", "fixup! One"), commit("3333333", "")};
    const RevisionsKnown known{&branches, &tags, &log, "origin/main", "HEAD", "the last commit", "branch", false};
    const std::string z(33, '0');

    RevisionWants all;
    all.base = true;
    const RevisionList l = revision_rows(known, all, {});
    check("branches, tags, commits; the one followed first, local ones before a server's", revs(l), "origin/main topic origin/topic v2 v1 HEAD 1111111" + z + " 2222222" + z + " 3333333" + z);
    check("a followed branch's row", l.rows[0].row, "origin/main  \xC2\xB7 the branch it follows");
    check("a branch's", l.rows[1].row, "topic  \xC2\xB7 branch");
    check("a server's", l.rows[2].row, "origin/topic  \xC2\xB7 remote branch");
    check("a tag's", l.rows[3].row, "v2  \xC2\xB7 tag");
    check("the last commit's", l.rows[5].row, "HEAD  \xC2\xB7 the last commit");
    check("a commit's", l.rows[6].row, "1111111  Two  \xC2\xB7 Ada, 2 days ago");
    check("one with no message", l.rows[8].row, "3333333  (no description set)  \xC2\xB7 Ada, 2 days ago");
    check("the last used first, the last of them at the top; one gone is not listed", revs(revision_rows(known, all, {"v1", "gone", "1111111" + z})),
          "v1 1111111" + z + " origin/main topic origin/topic v2 HEAD 2222222" + z + " 3333333" + z);

    RevisionWants commits;
    commits.branches = commits.tags = false;
    commits.leave_out = [](const GitCommit& c) { return c.subject.starts_with("fixup! "); };
    commits.said = [](const GitCommit&, size_t i) { return "number " + std::to_string(i); };
    const RevisionList some = revision_rows(known, commits, {});
    check("commits alone, some left out", revs(some), "1111111" + z + " 3333333" + z);
    check("with words of the question's own", some.rows[1].row, "3333333  (no description set)  \xC2\xB7 number 1");

    RevisionWants local;
    local.remotes = local.tags = local.commits = false;
    local.current = true;
    check("the branches here", revs(revision_rows(known, local, {})), "main topic");
    RevisionWants to;
    to.tags = to.commits = to.follows_first = false;
    check("without the one followed before the rest", revs(revision_rows(known, to, {})), "topic origin/main origin/topic");

    RevisionWants change;
    change.branches = change.tags = false;
    change.changes = true;
    check("a change by its own id", revs(revision_rows(known, change, {})), "1111111 2222222 3333333");
    const RevisionsKnown jj{&branches, &tags, &log, "", "@-", "the parent change", "bookmark", true};
    RevisionWants base;
    base.branches = base.tags = base.commits = false;
    base.base = true;
    check("jj's parent change", revision_rows(jj, base, {}).rows[0].row, "@-  \xC2\xB7 the parent change");
    base.for_git = true;
    check("as git itself knows it", revs(revision_rows(jj, base, {})), "HEAD");
    check("nothing known", revs(revision_rows({}, all, {})), "");

    // Many: cut, but for the one followed and those last used; the rest are taken when typed.
    std::vector<GitBranch> many;
    for (int i = 0; i < 50; ++i) many.push_back({"b" + std::to_string(i), false, false, false});
    RevisionsKnown big = known;
    big.branches = &many;
    big.upstream = "b40";
    const RevisionList cut = revision_rows(big, to, {"b30"}, 3);
    check("cut", revs(cut) + " +" + std::to_string(cut.left.size()), "b30 b0 b1 b2 +46");
    check("one not listed, typed", revision_whole("b45", cut, false) ? "whole" : "looked for", "whole");
    check("one listed", revision_whole("b1", cut, false) ? "whole" : "looked for", "looked for");

    for (const char* t : {"HEAD~3", "main^", "v1^{commit}", "HEAD@{1}", "ORIG_HEAD", " HEAD~1 ", "4444444", "abcdef0123"}) check(std::string("a revision: ") + t, revision_whole(t, l, false) ? "yes" : "no", "yes");
    for (const char* t : {"", "HEAD", "topic", "top", "v2", "1111111", "11111", "defaced", "fix: this", "~3", "^", "@-", "two words~1"}) check(std::string("looked for: ") + t, revision_whole(t, l, false) ? "yes" : "no", "no");
    for (const char* t : {"@", "@-", "@--"}) check(std::string("jj's: ") + t, revision_whole(t, l, true) ? "yes" : "no", "yes");
    check("HEAD, where no row is it", revision_whole("HEAD", some, false) ? "yes" : "no", "yes");

    std::string why;
    check("typed", revision_read("  HEAD~3\t", &why) + why, "HEAD~3");
    check("nothing typed", revision_read("  ", &why) + why, "");
    check("an option is none", revision_read("--output=x", &why) + why, "\"--output=x\" is no revision");

    check("git's", revision_preview("1111111\x1f" "Ada\x1f" "2 days ago\x1f" "HEAD -> main, tag: v1\x1f" "Two\n\nIts body.\n\x1e\n\nM\tsrc/a b.cpp\nR100\told.txt\tnew.txt\nD\tgone\n"),
          "1111111  (HEAD -> main, tag: v1)\nAda, 2 days ago  \xC2\xB7 3 files\n\nTwo\n\nIts body.\n\nM  src/a b.cpp\nR  old.txt \xE2\x86\x92 new.txt\nD  gone\n");
    check("jj's", revision_preview("kkkkkkkk 1111111\x1f" "Ada\x1f" "2 days ago\x1f\x1f\x1e" "A poem.txt\nR {a => b}.txt\n"),
          "kkkkkkkk 1111111\nAda, 2 days ago  \xC2\xB7 2 files\n\n(no description set)\n\nA  poem.txt\nR  {a => b}.txt\n");
    check("no files", revision_preview("1\x1f" "A\x1f" "now\x1f\x1f" "M\x1e"), "1\nA, now  \xC2\xB7 no files changed\n\nM\n");
    std::string longest = "1\x1f" "A\x1f" "now\x1f\x1f";
    for (int i = 0; i < 14; ++i) longest += "line\n";
    longest += "\x1e";
    for (int i = 0; i < 301; ++i) longest += "A\tf\n";
    const std::string shown = revision_preview(longest);
    check("a long message and many files are cut, and say so", shown.find(" 301 files\n") != std::string::npos && shown.find("\xE2\x80\xA6 8 more lines\n\nA  f\n") != std::string::npos && shown.ends_with("A  f\n\xE2\x80\xA6 1 more\n") ? "yes" : shown, "yes");
    check("something else", revision_preview("fatal: bad revision"), "");

    for (const VcsKind k : {VcsKind::kGit, VcsKind::kJj}) {
        const VcsWords w = vcs_of(k).brief("HEAD~1");
        check("only the names of the files are asked for", std::ranges::find(w, k == VcsKind::kGit ? "--name-status" : "--summary") != w.end() ? "yes" : "no", "yes");
    }
    if (!failed) std::printf("ok\n");
    return failed ? 1 : 0;
}

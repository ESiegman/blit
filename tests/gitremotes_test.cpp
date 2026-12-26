// A repository's remotes, read as git and jj list them, and the words that
// change them (src/editor/gitremotes.hpp).
#include <cstdio>
#include <string>

#include "gitremotes.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string said(const std::vector<GitRemote>& all) {
    std::string out;
    for (const GitRemote& r : all) out += r.name + "=" + r.address + (r.pushes.empty() ? "" : " pushes " + r.pushes) + "|";
    return out;
}

static std::string words(const VcsWords& all) {
    std::string out;
    for (const std::string& w : all) out += (out.empty() ? "" : " ") + w;
    return out;
}

int main() {
    check("git's", said(git_remotes_read("fork\tgit@example.invalid:bo/r.git (fetch)\nfork\tgit@example.invalid:bo/r.git (push)\n"
                                         "origin\thttps://example.invalid/r (fetch) [blob:none]\norigin\tssh://example.invalid/r (push)\n")),
          "fork=git@example.invalid:bo/r.git|origin=https://example.invalid/r pushes ssh://example.invalid/r|");
    check("a path with a space in it", said(git_remotes_read("origin\t/srv/my repos/r (fetch)\norigin\t/srv/my repos/r (push)\n")), "origin=/srv/my repos/r|");
    check("jj's", said(git_remotes_read("origin https://example.invalid/r\nfork https://example.invalid/a (push: ssh://example.invalid/b)\n")),
          "origin=https://example.invalid/r|fork=https://example.invalid/a pushes ssh://example.invalid/b|");
    check("none", said(git_remotes_read("")), "");

    for (const char* ok : {"origin", "my-fork", "team/bo", "a.b"}) check(std::string("a name: ") + ok, git_remote_name_ok(ok) ? "yes" : "no", "yes");
    for (const char* no : {"", "-f", "a b", "a..b", ".a", "a/", "/a", "a.lock", "a:b", "a~1", "@", "a@{b", "a\nb"}) check(std::string("not a name: ") + no, git_remote_name_ok(no) ? "yes" : "no", "no");
    check("the first one's name", git_remote_name_new({}), "origin");
    check("the second's", git_remote_name_new({{"origin", "x", {}}}), "upstream");
    check("a third's: none offered", git_remote_name_new({{"origin", "x", {}}, {"upstream", "y", {}}}), "");

    check("git: added", words(git_remote_words(VcsKind::kGit, RemoteChange::kAdd, "fork", "-x")), "remote add -- fork -x");
    check("git: renamed", words(git_remote_words(VcsKind::kGit, RemoteChange::kRename, "fork", "bo")), "remote rename -- fork bo");
    check("git: removed", words(git_remote_words(VcsKind::kGit, RemoteChange::kRemove, "fork")), "remote remove -- fork");
    check("jj: its address", words(git_remote_words(VcsKind::kJj, RemoteChange::kAddress, "fork", "/srv/r")), "jj git remote set-url -- fork /srv/r");
    check("jj: fetched", words(git_remote_fetch_words(VcsKind::kJj, "fork")), "jj git fetch --remote fork");
    if (failed) std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}

// A commit's files as a tree (gittree.hpp): what git says of a tree and of
// its objects, read; then a repository made here, browsed at two of its
// commits: files, links, a submodule, names that are odd, searched,
// compared with what is on the disk, and one of 50,000 files.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include "finder.hpp"
#include "git.hpp"
#include "gittree.hpp"
#include "remote.hpp"
#include "slowdown.hpp"
#include "vfs.hpp"

using namespace blit;
namespace fs = std::filesystem;

namespace {

int failed = 0;

void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
void check(const std::string& what, bool ok, const std::string& got = {}) { check(what, ok ? "yes" : "no " + got, "yes"); }

void parsing() {
    using namespace std::string_view_literals;
    std::string got;
    for (const GitTreeEntry& e : git_tree_read("040000 tree aaa\tsrc\0"
                                               "100644 blob bbb\tsrc/a b\tc.cpp\0"
                                               "100755 blob ccc\trun\0"
                                               "120000 blob ddd\tlink\0"
                                               "160000 commit eee\tsub\0nonsense\0"
                                               "100644 blob fff\t\0"
                                               "100644 blob\tx\0"
                                               "100644 blob 111\tcut"sv))
        got += std::to_string(e.kind) + " " + std::string(e.hash) + " " + std::string(e.path) + "|";
    check("ls-tree", got, "3 aaa src|0 bbb src/a b\tc.cpp|1 ccc run|2 ddd link|4 eee sub|0 111 cut|");
    std::string_view s = "abc blob 5\nhi\n\0x\nabd missing\nabe tree 0\n\nabf blob 9\nshort"sv;
    GitObjectAt o;
    check("an object", git_object_next(&s, true, &o) && o.hash == "abc" && o.size == 5 && o.bytes == "hi\n\0x"sv);
    check("one that is missing", git_object_next(&s, true, &o) && o.missing && o.hash == "abd");
    check("an empty one", git_object_next(&s, true, &o) && !o.missing && o.bytes.empty());
    check("one cut short", !git_object_next(&s, true, &o));
    s = "abc blob 5\nabd blob x\n";
    check("sizes alone", git_object_next(&s, false, &o) && o.size == 5 && o.bytes.empty() && !git_object_next(&s, false, &o));
}

std::string dir;

void sh(const std::string& script) {
    const std::string all = "set -e; cd '" + dir + "'; export HOME='" + dir + "' GIT_CONFIG_NOSYSTEM=1 GIT_AUTHOR_NAME=a GIT_AUTHOR_EMAIL=a@a GIT_COMMITTER_NAME=a GIT_COMMITTER_EMAIL=a@a GIT_COMMITTER_DATE='1700000000 +0000' GIT_AUTHOR_DATE='1700000000 +0000'; " + script;
    check("sh: " + script.substr(0, 60), std::system(all.c_str()) == 0);
}
void put(const std::string& name, const std::string& text) {
    fs::create_directories(fs::path(dir + "/" + name).parent_path());
    std::ofstream(dir + "/" + name, std::ios::binary) << text;
}

std::shared_ptr<TreeHost> tree_of(const std::string& repo, const std::string& rev, std::string* why) {
    auto t = git_tree(repo, rev, [repo](const std::vector<std::string>& args, std::string_view input, std::stop_token stop) { return git_ran(repo, args, input, stop); });
    return t->open({}, why) ? t : nullptr;
}

std::string text_of(TreeHost& t, const std::string& path) {
    std::string out;
    const int r = t.read(path, 0, ~0ull, 1u << 20, &out, {});
    return r == kReadOk ? out : "read says " + std::to_string(r);
}

std::string hits_of(TreeHost& t, const std::string& typed, bool no_generated = false, u64 most = 1u << 20) {
    FileIndex ix;
    std::vector<u32> files, hit_files;
    std::vector<FindHit> hits;
    bool capped = false;
    u64 too_big = 0;
    t.walk("/", {}, &ix, &files);
    t.grep(files, nullptr, typed, most, 1000, no_generated, &hits, &hit_files, &capped, &too_big, [] { return false; });
    std::string out;
    for (const FindHit& h : hits) out += t.entries()[files[h.file]].path + ":" + std::to_string(h.line + 1) + "|";
    if (too_big) out += std::to_string(too_big) + " too big";
    return out;
}

void a_repository() {
    sh("git init -q -b main work");
    put("work/README.md", "# Title\nneedle one\n");
    put("work/src/app.cpp", "int main() {}\n// Needle, Two\n");
    put("work/src/deep/x y.h", "#pragma once\n");
    put("work/bin.dat", std::string("\0\1\2needle", 9));
    put("work/caf\xC3\xA9.txt", "\xC3\xA9t\xC3\xA9 needle\n");
    fs::create_symlink("src/app.cpp", dir + "/work/main");
    fs::create_symlink("src", dir + "/work/code");
    sh("cd work && git add -A && git -c protocol.file.allow=always update-index --add --cacheinfo 160000,1111111111111111111111111111111111111111,third && git commit -qm one && git tag v1");
    put("work/README.md", "# Another title\n");
    put("work/new.txt", "two words needle\n");
    sh("cd work && git rm -q --cached third && git rm -qr src/deep && git add -A && git commit -qm two");
    const std::string repo = dir + "/work";
    std::string why;
    const std::shared_ptr<TreeHost> t = tree_of(repo, "v1", &why);
    check("v1 read", t != nullptr, why);
    if (!t) return;
    std::string got;
    for (const TreeHost::Entry& e : t->entries()) got += e.path + (e.kind == TreeHost::kFolder ? "/" : e.kind == TreeHost::kLink ? " -> " + e.link : "") + "|";
    check("its files", got, "README.md|bin.dat|caf\xC3\xA9.txt|code -> src|main -> src/app.cpp|src/|src/app.cpp|src/deep/|src/deep/x y.h|third/|");
    check("a file as it was", text_of(*t, "/README.md"), "# Title\nneedle one\n");
    check("again", text_of(*t, "/README.md"), "# Title\nneedle one\n");
    check("bytes as they are", text_of(*t, "/bin.dat"), std::string("\0\1\2needle", 9));
    check("by its links", text_of(*t, "/code/deep/x y.h") + text_of(*t, "/main"), "#pragma once\nint main() {}\n// Needle, Two\n");
    RemoteStat st;
    check("its size and time", t->stat("/src/app.cpp", &st) && st.kind == 1 && st.size == 29 && st.modified_ns == 1'700'000'000'000'000'000, std::to_string(st.size));
    std::vector<RemoteEntry> in;
    check("a submodule is an empty folder", t->list("/third", &in) && in.empty());
    check("searched: a word", hits_of(*t, "needle"), "README.md:2|caf\xC3\xA9.txt:1|src/app.cpp:2|");
    check("two on a line, in any order", hits_of(*t, "two needle"), "src/app.cpp:2|");
    check("letters outside ASCII", hits_of(*t, "\xC3\xA9t\xC3\xA9"), "caf\xC3\xA9.txt:1|");
    check("what is not there", hits_of(*t, "haystack"), "");
    check("a file over the most: counted, not read", hits_of(*t, "needle", false, 20), "README.md:2|caf\xC3\xA9.txt:1|1 too big");
    const std::shared_ptr<TreeHost> head = tree_of(repo, "HEAD", &why);
    check("HEAD's", head && text_of(*head, "/README.md") == "# Another title\n" && text_of(*head, "/src/deep/x y.h") == "read says " + std::to_string(kReadNone), why);

    // Many files at once, and marks: the same file has the same in both.
    if (head) {
        size_t n = 0;
        std::string all;
        head->take_all(head->under("/"), 1u << 20, [&](const TreeHost::Entry& e, const std::string* bytes) { return ++n, all += e.path + "=" + (bytes ? std::to_string(bytes->size()) : "?") + "|", true; }, {});
        check("taken together", all, "README.md=16|bin.dat=9|caf\xC3\xA9.txt=13|code=3|main=11|new.txt=17|src/app.cpp=29|");
        all.clear();
        head->take_all(head->under("/"), 16, [&](const TreeHost::Entry& e, const std::string* bytes) { return all += e.path + "=" + (bytes ? std::to_string(bytes->size()) : "?") + "|", true; }, {});
        check("none larger than asked for", all, "README.md=16|bin.dat=9|caf\xC3\xA9.txt=13|code=3|main=11|new.txt=?|src/app.cpp=?|");
        const std::vector<std::string> marks = head->marks_of(repo, {"README.md", "src/app.cpp"}, {});
        std::vector<std::string> want;
        for (const TreeHost::Entry* e : head->under("/"))
            if (e->path == "README.md" || e->path == "src/app.cpp") want.push_back(head->mark(*e));
        check("the disk's marks are the commit's", marks.size() == 2 && marks == want);
        put("work/src/app.cpp", "changed\n");
        const std::vector<std::string> after = head->marks_of(repo + "/src", {"app.cpp"}, {});
        check("but for what has changed", after.size() == 1 && want.size() == 2 && after[0] != want[1]);
        fs::create_directories(dir + "/elsewhere");
        put("elsewhere/README.md", "# Another title\n");
        const std::vector<std::string> out = head->marks_of(dir + "/elsewhere", {"README.md"}, {});
        check("a folder outside the repository", out.size() == 1 && out[0] == want[0]);
        check("a file that is not there: not told", head->marks_of(repo, {"nowhere"}, {}).empty());
    }
    check("no such revision", !tree_of(repo, "v9", &why) && why == "There is no work at v9: git knows no such revision there", why);
    check("an option is no revision", !tree_of(repo, "--all", &why) && why == "\"--all\" is no revision", why);
    check("no repository", !tree_of(dir + "/elsewhere", "v1", &why) && !why.empty());
    std::stop_source gone;
    gone.request_stop();
    auto stopped = git_tree(repo, "v1", [repo](const std::vector<std::string>& args, std::string_view input, std::stop_token stop) { return git_ran(repo, args, input, stop); });
    check("stopped", !stopped->open(gone.get_token(), &why));
}

// 50,000 files in a commit, read and their folders listed in under a second.
void many() {
    sh("git init -q --bare many && cd many && awk 'BEGIN{print \"commit refs/heads/main\\ncommitter a <a@a> 1700000000 +0000\\ndata 0\"; for(i=0;i<50000;i++) printf \"M 100644 inline src/d%d/file%d.c\\ndata 6\\n%05d\\n\\n\", i%500, i, i}' | git fast-import --quiet");
    using Clock = std::chrono::steady_clock;
    const Clock::time_point from = Clock::now();
    std::string why;
    const std::shared_ptr<TreeHost> t = tree_of(dir + "/many", "main", &why);
    size_t n = 0;
    std::vector<RemoteEntry> all, in;
    if (t && t->list("/src", &all))
        for (const RemoteEntry& d : all) t->list("/src/" + d.name, &in), n += in.size();
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - from).count();
    check("50,000 files: all there", n == 50000, std::to_string(n) + " " + why);
    check("50,000 files: in under a second", ms < 1000 * kSlowdown, std::to_string(ms) + " ms");
    std::printf("a commit of 50,000 files: %.0f ms\n", ms);
    if (t) check("one of them", text_of(*t, "/src/d499/file49999.c"), "49999\n");
    check("a branch that stayed where it was", t && !t->stale());
    const std::shared_ptr<TreeHost> named = tree_of(dir + "/many", "main", &why);
    sh("cd many && git update-ref refs/heads/main $(git -c user.name=a -c user.email=a@a commit-tree -m empty $(git mktree < /dev/null))");
    check("one that moved on: to be read again", named && named->stale());
}

}  // namespace

int main() {
    parsing();
    dir = (fs::canonical(fs::temp_directory_path()) / "blit-gittree").string();
    fs::remove_all(dir);
    fs::create_directories(dir);
    a_repository();
    many();
    fs::remove_all(dir);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("gittree: all passed\n");
    return failed ? 1 : 0;
}

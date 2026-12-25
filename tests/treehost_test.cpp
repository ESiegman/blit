// A tree that is no folder on a disk (treehost.hpp) and its addresses:
// written, read, shown and made whole; then a tree of the test's own,
// through Remote as everything that works on another machine's files asks it:
// listed, read, its links followed, walked, searched, never changed.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

#include "finder.hpp"
#include "findmore.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "slowdown.hpp"
#include "treehost.hpp"

using namespace blit;

namespace {

int failed = 0;

void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
void check(const std::string& what, bool ok, const std::string& got = {}) { check(what, ok ? "yes" : "no " + got, "yes"); }

int opened = 0;
bool old = false;

// Files from a table; one named "a/link" leads to what it holds, and there
// are as many more as it is asked for.
class Table final : public TreeHost {
public:
    Table(std::map<std::string, std::string> files, size_t more) : files_(std::move(files)), more_(more) {}
    bool open(std::stop_token, std::string* why) override {
        ++opened;
        if (files_.empty()) return *why = "nothing in it", false;
        for (const auto& [path, text] : files_) {
            Entry e;
            e.path = path, e.id = all_.size();
            if (path.find("link") != std::string::npos) e.kind = kLink, e.link = text;
            all_.push_back(&text), entries_.push_back(e);
        }
        for (size_t i = 0; i < more_; ++i) {
            Entry e;
            e.path = "many/d" + std::to_string(i % 500) + "/file" + std::to_string(i) + ".c";
            entries_.push_back(e);
        }
        modified_ns_ = 1'700'000'000'000'000'000;
        ready();
        return true;
    }
    bool stale() override { return std::exchange(old, false); }

protected:
    bool take(const Entry& e, std::string* out, std::string*, std::stop_token) override { return *out = *all_[e.id], true; }
    u64 size(const Entry& e) override { return all_[e.id]->size(); }

private:
    const std::map<std::string, std::string> files_;
    const size_t more_;
    std::vector<const std::string*> all_;
};

std::string read_of(const std::string& address) {
    TreeAddress a;
    return tree_address_read(address, &a) ? a.scheme + "|" + a.rev + "|" + a.of + "|" + a.path : "none";
}

void addresses(const std::string& dir) {
    check("a commit's", git_address("/home/me/my repo", "v1.2~3", "/src/a b.cpp"), "git://v1.2~3@%2Fhome%2Fme%2Fmy%20repo/src/a b.cpp");
    check("an image's", fw_address("/tmp/r@1.bin"), "fw://%2Ftmp%2Fr%401.bin/");
    check("read", read_of(git_address("/home/me/my repo", "feature/x", "/src")), "git|feature/x|/home/me/my repo|/src");
    check("one with no path is its top", read_of("fw://%2Fa.bin"), "fw||/a.bin|/");
    const std::string in = fw_address(git_address("ssh://box/srv/fw", "abc", "/out/image.bin"), "/etc/motd");
    check("an image in a commit on another machine", read_of(in), "fw||git://abc@ssh%3A%2F%2Fbox%2Fsrv%2Ffw/out/image.bin|/etc/motd");
    std::string host, there;
    check("its host is the address with no path", split_remote(in, &host, &there) && there == "/etc/motd" && remote_path(host, there) == in, host + " " + there);
    check("is_remote", is_remote(in) && is_remote("git://v1") && !is_remote("/git://x") && !tree_address("ssh://git/fw"));
    check("here", tree_here(fw_address("/a.bin")) && tree_here(fw_address(git_address("/r", "v1", "/x.bin"))) && !tree_here(in));
    check("shown", tree_shown(git_address("/home/me/blit", "1a2b3c4d5e6f708192a3b4c5d6e7f8091a2b3c4d", "/src/app.cpp")), "blit at 1a2b3c4d5e/src/app.cpp");
    check("a branch shown", tree_shown(git_address("/home/me/blit", "main")), "blit at main");
    check("an image shown", tree_shown(fw_address("/home/me/router.bin", "/etc")), "router.bin/etc");
    check("any other path as it is", tree_shown("/etc/motd"), "/etc/motd");

    // As typed.
    std::ofstream(dir + "/r.bin") << "x";
    std::filesystem::create_directories(dir + "/re@po/.git");
    check("an image and a path in it", tree_address_whole("fw://" + dir + "/r.bin/etc/motd"), fw_address(dir + "/r.bin", "/etc/motd"));
    check("a repository, its revision and a path", tree_address_whole("git://" + dir + "/re@po@v1/src"), git_address(dir + "/re@po", "v1", "/src"));
    check("the revision first", tree_address_whole("git://v1@" + dir + "/re@po/src/a.c"), git_address(dir + "/re@po", "v1", "/src/a.c"));
    check("whole already", tree_address_whole(fw_address("/x.bin", "/a%20b")), fw_address("/x.bin", "/a%20b"));
    check("nothing named", tree_address_whole("git://"), "git://");
    for (const char* odd : {"git://@", "git://%", "git://%2", "git://a@%zz/", "fw://", "fw:///", "fw://%00/x", "git://a@b/c"}) read_of(tree_address_whole(odd)), tree_shown(odd);
}

std::string names(const std::vector<RemoteEntry>& all) {
    std::string out;
    for (const RemoteEntry& e : all) out += e.name + (e.dir ? "/ " : " ");
    return out;
}

std::string table_top() {
    std::string top = fw_address("/table.bin");
    return top.pop_back(), top;  // (no slash at its end)
}

void a_tree() {
    const std::string top = table_top();
    std::string there, why, bytes;
    const std::shared_ptr<Remote> r = remote_for(top, &there, 5000);
    check("served", r != nullptr, remote_error(top));
    if (!r) return;
    std::vector<RemoteEntry> all;
    check("its top listed", r->list("/", &all) && names(all) == "a/ a-b/ a.txt link-dir/ link-out ", names(all));
    check("a folder", r->list("/a", &all) && names(all) == "deep/ link-file one.txt ", names(all));
    check("a folder by a link", r->list("/link-dir", &all) && names(all) == "x.c ", names(all));
    check("no such folder", !r->list("/b", &all) && !r->list("/a.txt", &all));
    RemoteStat st;
    check("a file's", r->stat("/a/one.txt", &st) && st.kind == 1 && st.size == 14 && st.modified_ns == 1'700'000'000'000'000'000);
    check("a folder's", r->stat("/a", &st) && st.kind == 2 && r->stat("/", &st) && st.kind == 2);
    check("nothing there", r->stat("/a/two.txt", &st) && st.kind == 0);
    check("read whole", fs_read_whole(top + "/a/one.txt", &bytes, &why, 1000, {}) && bytes == "alpha\nbeta two", bytes + why);
    check("read in part", fs_read_range(top + "/a/one.txt", 6, 4, 4, &bytes, &why, {}) && bytes == "beta", bytes + why);
    check("larger than asked for", !fs_read_whole(top + "/a/one.txt", &bytes, &why, 5, {}));
    check("by a link, from the image's own top", fs_read_whole(top + "/a/link-file", &bytes, &why, 1000, {}) && bytes == "int x; // beta\n", bytes + why);
    check("a link that leads out: where", fs_read_whole(top + "/link-out", &bytes, &why, 1000, {}) && bytes == "/nowhere/at/all", bytes + why);
    check("links in a ring end", !r->list("/a-b/link-ring1", &all));
    check("kinds", std::to_string(fs_kind(top + "/a")) + std::to_string(fs_kind(top + "/a.txt")) + std::to_string(fs_kind(top + "/c")), "210");

    // Found and searched, as the finder does.
    const auto engine = std::make_unique<Finder>(&finder_hooks());
    FinderOptions o;
    o.ignore = {"*.txt"};
    engine->set_options(o);
    engine->index(top);
    engine->wait_idle();
    engine->find_names("xc");
    engine->wait_idle();
    std::shared_ptr<const FindResults> f = engine->results();
    check("found by name, what the settings leave out left out", f && f->index && f->hits.size() == 1 && f->index->path(f->hits[0].file) == "a/deep/x.c", f && f->index ? std::to_string(f->hits.size()) + " of " + f->index->names : "none");
    engine->set_options({});
    engine->index(top);
    engine->wait_idle();
    engine->find_text("beta");
    engine->wait_idle();
    f = engine->results();
    std::string hits;
    if (f && f->index)
        for (const FindHit& h : f->hits) hits += std::string(f->index->path(h.file)) + ":" + std::to_string(h.line + 1) + ":" + std::to_string(h.col) + " " + h.text + "|";
    check("searched (a link's file under its own name)", hits, "a/deep/x.c:1:10 int x; // beta|a/one.txt:2:0 beta two|");

    // Never changed.
    const auto refused = [&](const char* what, bool ok) { check(std::string(what) + " refused", !ok && why == "table.bin is only to read", why); };
    why.clear();
    refused("a write", fs_write(top + "/a/one.txt", "x", &why));
    why.clear();
    refused("a new folder", r->make_dir("/new", false, &why));
    why.clear();
    refused("a new file", r->create("/new.txt", &why));
    why.clear();
    refused("a rename", r->rename("/a.txt", "/b.txt", &why));
    why.clear();
    refused("the Trash", r->trash("/a.txt", &why));
    RemoteProc p;
    why.clear();
    check("a program refused", !r->spawn({"ls"}, "/", {}, &p, &why) && why == "table.bin is only to read: no program runs in it", why);
    check("in no list of connections", std::ranges::none_of(Remote::all(), [&](const auto& x) { return x->host() == r->host(); }));

    // Read again once what it is of has changed.
    const int before = opened;
    old = true;
    r->list("/", &all);
    check("read again", std::to_string(opened - before), "1");
}

void bad() {
    std::string there, why, bytes;
    check("one that cannot be read says why", !remote_for(fw_address("/none.bin"), &there, 3000) && remote_error(fw_address("/none.bin")).find("nothing in it") != std::string::npos, remote_error(fw_address("/none.bin")));
    check("and a file of it", !fs_read_whole(fw_address("/none.bin", "/x"), &bytes, &why, 100, {}) && !why.empty());
    check("one nobody serves", !remote_for(git_address("/r", "v1"), &there, 3000), "");
}

// 50,000 files: read, and every folder of them listed, in under a second.
void many() {
    using Clock = std::chrono::steady_clock;
    const std::string top = fw_address("/many.bin", "");
    std::string there;
    const Clock::time_point t = Clock::now();
    const std::shared_ptr<Remote> r = remote_for(top, &there, 5000);
    size_t n = 0;
    std::vector<RemoteEntry> all, in;
    if (r && r->list("/many", &all))
        for (const RemoteEntry& d : all) r->list("/many/" + d.name, &in), n += in.size();
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t).count();
    check("every file listed", std::to_string(n), "50000");
    check("in under a second", ms < 1000 * kSlowdown, std::to_string(ms) + " ms");
    std::printf("50,000 files in 500 folders: %.0f ms\n", ms);
}

}  // namespace

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : (std::filesystem::temp_directory_path() / "blit-treehost").string();
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    addresses(std::filesystem::canonical(dir).string());
    set_tree_maker([](const TreeAddress& a) -> std::shared_ptr<TreeHost> {
        if (a.of == "/none.bin") return std::make_shared<Table>(std::map<std::string, std::string>{}, 0);
        if (a.of == "/many.bin") return std::make_shared<Table>(std::map<std::string, std::string>{{"a", "x"}}, 50'000);
        if (a.of != "/table.bin") return nullptr;
        return std::make_shared<Table>(std::map<std::string, std::string>{{"a.txt", "first"}, {"a/one.txt", "alpha\nbeta two"}, {"a/deep/x.c", "int x; // beta\n"}, {"a/link-file", "deep/x.c"}, {"link-dir", "/a/deep"}, {"link-out", "/nowhere/at/all"},
                                                                          {"a-b/link-ring1", "link-ring2"}, {"a-b/link-ring2", "../a-b/link-ring1"}}, 0);
    });
    a_tree();
    bad();
    many();
    Remote::close_all(false, true);
    std::filesystem::remove_all(dir);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("treehost: all passed\n");
    return failed ? 1 : 0;
}

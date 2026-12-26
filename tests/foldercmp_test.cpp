// Two folders compared, read (foldercmp.hpp): diff -rq's lines, what
// differs and what is only under one, in the order of their paths. And a
// tree of the test's own (treehost.hpp) held against a folder and against
// another, by its files' marks and by what is in them.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

#include "foldercmp.hpp"
#include "remote.hpp"
#include "treehost.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

namespace {

// Files from a table ("->x": a link to x); marked: by their first letter, as a commit's are by their hashes.
class Table final : public TreeHost {
public:
    Table(std::map<std::string, std::string> files, bool marked) : files_(std::move(files)), marked_(marked) {}
    bool open(std::stop_token, std::string*) override {
        for (const auto& [path, text] : files_) {
            Entry e;
            e.path = path, e.id = all_.size();
            if (text.starts_with("->")) e.kind = kLink, e.link = text.substr(2);
            all_.push_back(&text), entries_.push_back(e);
        }
        ready();
        return true;
    }
    std::string mark(const Entry& e) const override { return marked_ ? all_[e.id]->substr(0, 1) : std::string(); }
    std::vector<std::string> marks_of(const std::string& folder, const std::vector<std::string>& files, std::stop_token) const override {
        std::vector<std::string> out;
        for (const std::string& f : files) {
            std::ifstream in(folder + "/" + f);
            out.emplace_back(1, static_cast<char>(in.get()));
        }
        return out;
    }

protected:
    bool take(const Entry& e, std::string* out, std::string*, std::stop_token) override { return *out = *all_[e.id], true; }
    u64 size(const Entry& e) override { return all_[e.id]->size(); }

private:
    const std::map<std::string, std::string> files_;
    const bool marked_;
    std::vector<const std::string*> all_;
};

std::string compared(const std::string& a, const std::string& b, const FolderTracked& tracked = {}) {
    std::vector<FolderDiffRow> rows;
    std::string why, out;
    if (!folder_compare(a, b, tracked, &rows, &why, {})) return "failed: " + why;
    for (const FolderDiffRow& r : rows) out += std::to_string(r.kind) + " " + r.rel + "|";
    return out;
}

void trees() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "blit-foldercmp";
    fs::remove_all(dir);
    fs::create_directories(dir / "sub/in");
    fs::create_directories(dir / "built/deep");
    fs::create_directories(dir / "other");
    fs::create_directories(dir / ".git");
    const auto put = [&](const char* name, const char* text) { std::ofstream(dir / name) << text; };
    put("same.txt", "as it was"), put("changed.txt", "xs it was"), put("sub/in/new.c", "n"), put("built/deep/out.o", "o"), put(".git/HEAD", "h"), put("other/x", "x"), put("sub/tail.txt", "a, and more");
    fs::create_symlink("same.txt", dir / "link");
    fs::create_symlink("same.txt", dir / "link2");
    set_tree_maker([](const TreeAddress& a) -> std::shared_ptr<TreeHost> {
        std::map<std::string, std::string> files{{"same.txt", "as it was"}, {"changed.txt", "as it was"}, {"sub/tail.txt", "a, and less"}, {"gone/a.c", "g"}, {"gone/b/c.c", "g"}, {"link", "->same.txt"}, {"link2", "->changed.txt"}, {"other", "a file here"}};
        if (a.rev == "v2" || a.of == "/b.bin") files.erase("gone/a.c"), files["changed.txt"] = "bs it was";
        return std::make_shared<Table>(std::move(files), a.scheme == "git");
    });
    const auto top = [](std::string address) { return address.pop_back(), address; };
    const std::string v1 = top(git_address("/r", "v1")), v2 = top(git_address("/r", "v2")), image = top(fw_address("/a.bin")), image2 = top(fw_address("/b.bin")), here = dir.string();
    const FolderTracked tracked = [](const std::string&, std::vector<std::string>* files, std::stop_token) {
        *files = {"changed.txt", "deleted.txt", "link", "link2", "other/x", "same.txt", "sub/in/new.c", "sub/tail.txt"};
        return true;
    };
    // (sub/tail.txt's marks are the same: not read. other: a file there, a folder here.)
    check("a commit and the folder", compared(v1, here, tracked), "0 changed.txt|1 gone|0 link2|3 other|2 sub/in|");
    check("the folder and a commit", compared(here, v1, tracked), "0 changed.txt|2 gone|0 link2|3 other|1 sub/in|");
    check("not in a repository: every file", compared(v1, here, [](const auto&, auto*, auto) { return false; }), "2 built|0 changed.txt|1 gone|0 link2|3 other|2 sub/in|");
    check("an image and the folder: every file, read", compared(image, here, tracked), "2 built|0 changed.txt|1 gone|0 link2|3 other|2 sub/in|0 sub/tail.txt|");
    check("two commits", compared(v1, v2), "0 changed.txt|1 gone/a.c|");
    check("two images", compared(image, image2), "0 changed.txt|1 gone/a.c|");
    check("a commit and an image", compared(v1, image), "");
    check("a folder of each", compared(v1 + "/gone", v2 + "/gone"), "1 a.c|");
    check("one with itself", compared(image, image), "");
    check("no such folder", compared(image + "/nowhere", here), "failed: There is no folder a.bin/nowhere");
    check("no such folder here", compared(image, here + "/nowhere"), "failed: There is no folder " + here + "/nowhere");
    Remote::close_all(false, true);
    fs::remove_all(dir);
}

}  // namespace

int main() {
    trees();
    std::string got;
    for (const FolderDiffRow& r : folder_diff_read("Files /a/x and y.c and /b/x and y.c differ\n"
                                                   "Only in /a/sub: old.txt\nOnly in /b: new dir\n"
                                                   "File /a/z is a directory while file /b/z is a regular file\n"
                                                   "Only in /elsewhere: q\ndiff: something else\n",
                                                   "/a", "/b"))
        got += std::to_string(r.kind) + " " + r.rel + "|";
    check("diff -rq", got, "2 new dir|1 sub/old.txt|0 x and y.c|3 z|");
    got.clear();
    for (const FolderDiffRow& r : folder_diff_read("Only in /w/a: b: gone\nOnly in /w/a: b/sub: x\nOnly in /w/a: new: odd\n", "/w/a: b", "/w/a")) got += std::to_string(r.kind) + " " + r.rel + "|";
    check("a folder with \": \" in its path", got, "1 gone|2 new: odd|1 sub/x|");
    const std::vector<FolderDiffRow> none, one = {{0, "x"}};
    check("the same", folder_diff_why(0, "", "", none), "");
    check("they differ", folder_diff_why(1, "Files /a/x and /b/x differ\n", "", one), "");
    check("they differ, said in other words", folder_diff_why(1, "Dateien /a/x und /b/x sind verschieden.\n", "", none), "The folders differ, but what diff said of it could not be read: Dateien /a/x und /b/x sind verschieden.");
    check("one could not be read", folder_diff_why(2, "Files /a/x and /b/x differ\n", "diff: /a/y: Permission denied\n", one), "Not everything could be compared: diff: /a/y: Permission denied");
    check("no such folder", folder_diff_why(2, "", "diff: /b: No such file or directory\n", none), "The folders could not be compared: diff: /b: No such file or directory");
    check("never run", folder_diff_why(-1, "", "", none), "The folders could not be compared: diff could not be run");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("foldercmp: all passed\n");
    return failed ? 1 : 0;
}

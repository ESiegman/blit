// Changes to many files as one transaction (filetx.hpp): done, undone and
// redone on a disk of the test's own (in memory, a write made to fail on
// cue) and on the real one in a folder under /tmp; all or none (a failure
// part way puts back those done; a file changed since, or read-only, stops
// it before anything is changed); steps that rest on those before (a file
// moved, then changed where it went); those to the Trash put last, moved
// aside when their name is needed; kept as bytes and read back.
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "filetx.hpp"
#include "fsio.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool got) { check(what, got ? "true" : "false", "true"); }

static std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : "; ") + s;
    return out;
}

// A disk in memory: files with their texts, folders, and a write or move
// that fails on cue.
struct MemDisk : TxDisk {
    std::map<std::string, std::string> files;
    std::set<std::string> dirs, read_only, trashed;
    std::string fail_write;  // (a write to this path fails)
    int writes = 0;

    int kind(const std::string& p) override { return files.contains(p) ? 1 : dirs.contains(p) ? 2 : 0; }
    bool read(const std::string& p, std::string* t, std::string* why) override {
        if (!files.contains(p)) return *why = "not there", false;
        *t = files[p];
        return true;
    }
    bool write(const std::string& p, const std::string& t, std::string* why) override {
        if (p == fail_write) return *why = "the disk is full", false;
        ++writes;
        files[p] = t;
        return true;
    }
    bool move(const std::string& from, const std::string& to, std::string* why) override {
        if (files.contains(from)) {
            files[to] = files[from];
            files.erase(from);
            return true;
        }
        if (dirs.contains(from)) {
            dirs.erase(from), dirs.insert(to);
            std::map<std::string, std::string> moved;
            for (auto it = files.begin(); it != files.end();) {
                if (it->first.starts_with(from + "/")) moved[to + it->first.substr(from.size())] = it->second, it = files.erase(it);
                else ++it;
            }
            files.merge(moved);
            return true;
        }
        return *why = "not there", false;
    }
    bool make_dir(const std::string& p, std::string*) override { return dirs.insert(p), true; }
    bool remove(const std::string& p, std::string* why) override {
        if (files.erase(p)) return true;
        for (const auto& [f, _] : files)
            if (f.starts_with(p + "/")) return *why = "has files in it", false;
        return dirs.erase(p) ? true : (*why = "not there", false);
    }
    bool trash(const std::string& p, std::string*) override {
        trashed.insert(p);
        files.erase(p), dirs.erase(p);
        std::erase_if(files, [&](const auto& f) { return f.first.starts_with(p + "/"); });
        return true;
    }
    bool writable(const std::string& p, std::string* why) override { return read_only.contains(p) ? (*why = "read-only", false) : true; }

    std::string dump() const {
        std::string out;
        for (const std::string& d : dirs) out += d + "/ ";
        for (const auto& [f, t] : files) out += f + "=" + t + " ";
        return out;
    }
};

static MemDisk start() {
    MemDisk d;
    d.dirs = {"/p", "/p/src"};
    d.files = {{"/p/a.txt", "alpha"}, {"/p/b.txt", "beta"}, {"/p/src/c.txt", "gamma"}, {"/p/old.txt", "remove me"}};
    return d;
}

static FileTx sample() {
    FileTx tx{"the test's change", 1700000000, {}};
    tx.steps.push_back({FileStep::kText, "/p/a.txt", {}, "alpha", "ALPHA"});
    tx.steps.push_back({FileStep::kMove, "/p/b.txt", "/p/src/b2.txt", {}, {}});
    tx.steps.push_back({FileStep::kText, "/p/src/b2.txt", {}, "beta", "BETA"});  // (where it went)
    tx.steps.push_back({FileStep::kMakeDir, "/p/new", {}, {}, {}});
    tx.steps.push_back({FileStep::kMake, "/p/new/n.txt", {}, {}, "made"});
    tx.steps.push_back({FileStep::kDelete, "/p/old.txt", {}, "remove me", {}});
    return tx;
}

static void test_do_undo_redo() {
    MemDisk d = start();
    const std::string was = d.dump();
    const FileTx tx = sample();
    std::vector<std::string> why;
    check("done", filetx_run(tx, TxWay::kDo, d, &why));
    check("nothing said", joined(why), "");
    const std::string after = "/p/ /p/new/ /p/src/ /p/a.txt=ALPHA /p/new/n.txt=made /p/src/b2.txt=BETA /p/src/c.txt=gamma ";
    check("every step, in order (the moved file changed where it went)", d.dump(), after);
    check("undone: as it was", filetx_run(tx, TxWay::kUndo, d, &why) ? d.dump() : joined(why), was);
    check("redone: as it was left", filetx_run(tx, TxWay::kRedo, d, &why) ? d.dump() : joined(why), after);
}

static void test_all_or_none() {
    MemDisk d = start();
    const std::string was = d.dump();
    d.fail_write = "/p/new/n.txt";
    std::vector<std::string> why;
    check("a write that fails part way: false", !filetx_run(sample(), TxWay::kDo, d, &why));
    check("names it and why", joined(why), "n.txt (the disk is full)");
    check("those done before it put back", d.dump(), was);

    d = start();
    d.files["/p/a.txt"] = "alpha, changed elsewhere";
    why.clear();
    const int writes = d.writes;
    check("a file not as it was: false", !filetx_run(sample(), TxWay::kDo, d, &why));
    check("said as changed since", joined(why), "a.txt (changed since)");
    check("and nothing written", d.writes == writes);

    d = start();
    d.read_only.insert("/p/a.txt");
    why.clear();
    check("a read-only file: refused before anything", !filetx_run(sample(), TxWay::kDo, d, &why) && d.writes == 0);
    check("said", joined(why), "a.txt (read-only)");

    // Undone after a file it changed was changed again: nothing put back.
    d = start();
    why.clear();
    (void)filetx_run(sample(), TxWay::kDo, d, &why);
    d.files["/p/src/b2.txt"] = "BETA and more";
    d.files["/p/old.txt"] = "back again";
    const std::string left = d.dump();
    check("undo refused", !filetx_run(sample(), TxWay::kUndo, d, &why));
    check("each one in the way named", joined(why), "old.txt (is there again); b2.txt (changed since)");
    check("nothing changed", d.dump(), left);

    // A folder it made that has a file in it now cannot be taken away: the rest put back.
    d = start();
    why.clear();
    (void)filetx_run(sample(), TxWay::kDo, d, &why);
    d.files["/p/new/mine.txt"] = "the user's";
    const std::string before_undo = d.dump();
    check("a folder that has files in it now: undo fails", !filetx_run(sample(), TxWay::kUndo, d, &why));
    check("as it was before the undo", d.dump(), before_undo);
}

static void test_trash_last() {
    FileTx tx{"the folder's edit", 0, {}};
    tx.steps.push_back({FileStep::kTrash, "/d/x", {}, {}, {}});
    tx.steps.push_back({FileStep::kTrash, "/d/keep-out", {}, {}, {}});
    tx.steps.push_back({FileStep::kTrash, "/d/sub", {}, {}, {}});
    tx.steps.push_back({FileStep::kMove, "/d/y", "/d/x", {}, {}});
    tx.steps.push_back({FileStep::kMake, "/d/sub/inner", {}, {}, {}});
    const FileTx out = filetx_trash_last(tx);
    std::string got;
    for (const FileStep& s : out.steps) got += std::to_string(s.kind) + ":" + s.path + (s.to.empty() ? "" : ">" + s.to) + " ";
    check("those to the Trash last, moved aside first when their names are needed",
          got, "1:/d/x>/d/.blit-trash-1-x 1:/d/sub>/d/.blit-trash-2-sub 1:/d/y>/d/x 2:/d/sub/inner 5:/d/.blit-trash-1-x 5:/d/keep-out 5:/d/.blit-trash-2-sub ");

    MemDisk d;
    d.dirs = {"/d", "/d/sub"};
    d.files = {{"/d/x", "old x"}, {"/d/y", "y"}, {"/d/keep-out", "k"}, {"/d/sub/s", "s"}};
    std::vector<std::string> why;
    check("done", filetx_run(out, TxWay::kDo, d, &why));
    check("y is x now, the old x and sub in the Trash", d.dump(), "/d/ /d/sub/inner= /d/x=y ");
    check("what went to the Trash", std::to_string(d.trashed.size()), "3");
    d = MemDisk{};
    d.dirs = {"/d", "/d/sub"};
    d.files = {{"/d/x", "old x"}, {"/d/y", "y"}, {"/d/keep-out", "k"}, {"/d/sub/s", "s"}};
    d.fail_write = "/d/sub/inner";
    why.clear();
    check("one that fails before the Trash: nothing sent there, all put back", !filetx_run(out, TxWay::kDo, d, &why) && d.trashed.empty());
    check("as it was", d.dump(), "/d/ /d/sub/ /d/keep-out=k /d/sub/s=s /d/x=old x /d/y=y ");
    check("undoing it leaves the Trash be", filetx_run(FileTx{"", 0, {{FileStep::kTrash, "/d/x", {}, {}, {}}}}, TxWay::kUndo, d, &why));
}

static void test_bytes() {
    const FileTx tx = sample();
    FileTx back;
    check("read back as it was kept", filetx_decode(filetx_encode(tx), &back) && back.what == tx.what && back.when == tx.when && back.steps == tx.steps);
    FileTx binary{"x", 1, {{FileStep::kText, "/f", {}, std::string("a\0b\n", 4), std::string(70000, '\xff')}}};
    check("any bytes", filetx_decode(filetx_encode(binary), &back) && back.steps == binary.steps);
    std::string bytes = filetx_encode(tx);
    check("cut short: not one", !filetx_decode(std::string_view(bytes).substr(0, bytes.size() - 3), &back));
    check("something else: not one", !filetx_decode("hello", &back));
    bytes.back() = 'Z';
    bytes += "extra";
    check("more after it: not one", !filetx_decode(bytes, &back));
    check("said", filetx_said(tx), "the test's change: 2 files changed, 1 file moved, 2 files made and 1 file deleted");
}

static void test_real_files() {
    char tmpl[] = "/tmp/blit-filetx-XXXXXX";
    if (!mkdtemp(tmpl)) return check("a folder", false);
    const std::string dir = tmpl;
    std::string err;
    (void)fs_write(dir + "/one.txt", "one\n", &err);
    (void)fs_write(dir + "/two.txt", "two\n", &err);
    (void)fs_write(dir + "/gone.txt", "gone\n", &err);
    FileTx tx{"the real one", 0, {}};
    tx.steps.push_back({FileStep::kText, dir + "/one.txt", {}, "one\n", "ONE\n"});
    tx.steps.push_back({FileStep::kMove, dir + "/two.txt", dir + "/deep/er/two.txt", {}, {}});
    tx.steps.push_back({FileStep::kMakeDir, dir + "/made", {}, {}, {}});
    tx.steps.push_back({FileStep::kMake, dir + "/made/new.txt", {}, {}, "new\n"});
    tx.steps.push_back({FileStep::kDelete, dir + "/gone.txt", {}, "gone\n", {}});
    FileDisk disk;
    std::vector<std::string> why;
    auto text = [](const std::string& p) {
        std::string t;
        return fs_read(p, &t) ? t : std::string("(none)");
    };
    check("done on the disk", filetx_run(tx, TxWay::kDo, disk, &why));
    check("as the steps say", text(dir + "/one.txt") + text(dir + "/deep/er/two.txt") + text(dir + "/made/new.txt") + std::to_string(fs_kind(dir + "/gone.txt")) + std::to_string(fs_kind(dir + "/two.txt")),
          "ONE\ntwo\nnew\n00");
    check("undone", filetx_run(tx, TxWay::kUndo, disk, &why));
    check("as it was", text(dir + "/one.txt") + text(dir + "/two.txt") + text(dir + "/gone.txt") + std::to_string(fs_kind(dir + "/made")), "one\ntwo\ngone\n0");
    check("redone", filetx_run(tx, TxWay::kRedo, disk, &why));
    check("as it was left", text(dir + "/one.txt") + std::to_string(fs_kind(dir + "/made/new.txt")), "ONE\n1");
    ::chmod((dir + "/one.txt").c_str(), 0444);
    why.clear();
    if (::geteuid() != 0) {
        check("a read-only file: undo refused", !filetx_run(tx, TxWay::kUndo, disk, &why));
        check("said", joined(why), "one.txt (read-only)");
        check("nothing changed", text(dir + "/made/new.txt"), "new\n");
    }
    ::chmod((dir + "/one.txt").c_str(), 0644);
    if (!failed) {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
}

int main() {
    test_do_undo_redo();
    test_all_or_none();
    test_trash_last();
    test_bytes();
    test_real_files();
    std::printf(failed ? "%d failed\n" : "filetx: all passed\n", failed);
    return failed ? 1 : 0;
}

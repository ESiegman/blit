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
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "scratch.hpp"
#include "filetx.hpp"
#include "fsio.hpp"
#include "vfs.hpp"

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
    bool no_case = false;    // (a disk that does not tell case apart, as a Mac's)
    std::string fail_write;  // (a write to this path fails)
    int writes = 0;

    static std::string lower(std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }
    int kind(const std::string& p) override {
        if (no_case)
            for (const auto& [f, _] : files)
                if (lower(f) == lower(p)) return 1;
        return files.contains(p) ? 1 : dirs.contains(p) ? 2 : 0;
    }
    bool same(const std::string& from, const std::string& to) override { return no_case && files.contains(from) && !files.contains(to) && lower(from) == lower(to); }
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
    bool copy(const std::string& from, const std::string& to, std::string* why) override {
        if (from == fail_copy) return *why = "the disk is full", false;
        if (files.contains(from)) return files[to] = files[from], true;
        if (!dirs.contains(from)) return *why = "not there", false;
        std::map<std::string, std::string> more;
        for (const auto& [f, t] : files)
            if (f.starts_with(from + "/")) more[to + f.substr(from.size())] = t;
        dirs.insert(to), files.merge(more);
        return true;
    }
    std::string fail_copy;  // (copying this fails)
    bool make_dir(const std::string& p, std::string*) override { return dirs.insert(p), true; }
    bool remove(const std::string& p, std::string* why) override {
        if (files.erase(p)) return true;
        for (const auto& [f, _] : files)
            if (f.starts_with(p + "/")) return *why = "has files in it", false;
        return dirs.erase(p) ? true : (*why = "not there", false);
    }
    bool bin = false;          // (a Trash to take things back from: /T/files, its notes in /T/info, as a desktop's)
    std::string fail_trash;    // (sending this to the Trash fails)
    bool trash(const std::string& p, std::string* into, std::string* why) override {
        if (p == fail_trash) return *why = "the Trash is full", false;
        trashed.insert(p);
        if (bin) {
            const std::string name = p.substr(p.rfind('/') + 1);
            std::string to = "/T/files/" + name;
            for (int n = 2; kind(to) != 0; ++n) to = "/T/files/" + name + " " + std::to_string(n);
            dirs.insert("/T"), dirs.insert("/T/files"), dirs.insert("/T/info");
            files["/T/info/" + to.substr(9) + ".trashinfo"] = "Path=" + p;
            *into = to;
            return move(p, to, why);
        }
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

static void test_copies() {
    MemDisk d = start();
    d.bin = true;
    const std::string was = d.dump();
    FileTx tx{"the copy", 0, {}};
    tx.steps.push_back({FileStep::kCopy, "/p/a.txt", "/p/a (2).txt", {}, {}});
    tx.steps.push_back({FileStep::kCopy, "/p/src", "/p/src (2)", {}, {}});
    std::vector<std::string> why;
    check("copied", filetx_run(tx, TxWay::kDo, d, &why) ? d.dump() : joined(why),
          "/p/ /p/src/ /p/src (2)/ /p/a (2).txt=alpha /p/a.txt=alpha /p/b.txt=beta /p/old.txt=remove me /p/src (2)/c.txt=gamma /p/src/c.txt=gamma ");
    check("undone: the copies in the Trash", filetx_run(tx, TxWay::kUndo, d, &why) ? std::to_string(d.kind("/p/a (2).txt")) + std::to_string(d.kind("/p/src (2)")) + std::to_string(d.trashed.size()) : joined(why), "002");
    check("the originals as they were", d.files["/p/a.txt"] + " " + d.files["/p/src/c.txt"], "alpha gamma");
    d.files["/p/a.txt"] = "alpha, changed since";
    check("redone: copied again, as it is now", filetx_run(tx, TxWay::kRedo, d, &why) ? d.files["/p/a (2).txt"] : joined(why), "alpha, changed since");
    check("not over what is there", !filetx_run(tx, TxWay::kRedo, d, &why) ? joined(why) : "done", "a.txt (\"a (2).txt\" is there already); src (\"src (2)\" is there already)");
    d = start();
    d.fail_copy = "/p/src";
    why.clear();
    check("one that fails: the other taken back", filetx_run(tx, TxWay::kDo, d, &why) ? "done" : joined(why) + " | " + d.dump(), "src (the disk is full) | " + was);
    FileTx read;
    check("kept as bytes, and read", filetx_decode(filetx_encode(tx), &read) && read.steps.size() == 2 && read.steps[1].kind == FileStep::kCopy ? read.steps[1].to : "no", "/p/src (2)");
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

// What went to the Trash taken back from it (and its note let go), sent
// there again when redone; one whose place is not known left there.
static void test_trash_taken_back() {
    MemDisk d;
    d.bin = true;
    d.dirs = {"/d"};
    d.files = {{"/d/a", "a"}, {"/d/b", "b"}};
    FileTx tx{"the folder's edit", 0, {{FileStep::kTrash, "/d/a", {}, {}, {}}, {FileStep::kMove, "/d/b", "/d/c", {}, {}}}};
    std::vector<std::string> why;
    check("done", filetx_run(tx, TxWay::kDo, d, &why));
    check("where it went kept", tx.steps[0].to, "/T/files/a");
    check("in the Trash, with its note", d.dump(), "/T/ /T/files/ /T/info/ /d/ /T/files/a=a /T/info/a.trashinfo=Path=/d/a /d/c=b ");
    check("undone: taken back, its note gone", filetx_run(tx, TxWay::kUndo, d, &why) ? d.dump() : joined(why), "/T/ /T/files/ /T/info/ /d/ /d/a=a /d/b=b ");
    d.files["/T/files/a"] = "another a";  // (another of that name sent there since)
    check("redone: sent there again", filetx_run(tx, TxWay::kRedo, d, &why) ? tx.steps[0].to : joined(why), "/T/files/a 2");
    check("undone again", filetx_run(tx, TxWay::kUndo, d, &why) ? d.files["/d/a"] : joined(why), "a");
    (void)filetx_run(tx, TxWay::kRedo, d, &why);
    d.files.erase(tx.steps[0].to);  // (emptied from the Trash by hand)
    why.clear();
    check("no longer in the Trash: undo refused, nothing done", !filetx_run(tx, TxWay::kUndo, d, &why) && d.kind("/d/c") == 1);
    check("and why", joined(why), "a (no longer in the Trash)");

    // A second sent to the Trash fails: the first taken back out, its note let go.
    d = MemDisk{};
    d.bin = true;
    d.dirs = {"/d"};
    d.files = {{"/d/a", "a"}, {"/d/b", "b"}};
    d.fail_trash = "/d/b";
    FileTx two{"", 0, {{FileStep::kTrash, "/d/a", {}, {}, {}}, {FileStep::kTrash, "/d/b", {}, {}, {}}}};
    why.clear();
    check("one fails: none sent", !filetx_run(two, TxWay::kDo, d, &why) && d.files.size() == 2 && d.files["/d/a"] == "a" && two.steps[0].to.empty());

    // Where it went not known (another machine's): left in the Trash, not done again.
    d = MemDisk{};
    d.dirs = {"/d"};
    d.files = {{"/d/a", "a"}};
    FileTx one{"", 0, {{FileStep::kTrash, "/d/a", {}, {}, {}}}};
    check("done", filetx_run(one, TxWay::kDo, d, &why) && one.steps[0].to.empty());
    check("undone: it stays in the Trash", filetx_run(one, TxWay::kUndo, d, &why) && d.kind("/d/a") == 0);
    check("redone: nothing to do", filetx_run(one, TxWay::kRedo, d, &why) && d.trashed.size() == 1);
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
    std::string tmpl_name = scratch_name("blit-filetx-XXXXXX");
    char* const tmpl = tmpl_name.data();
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

// A desktop's Trash on the disk (files/ and info/, as the agent's is):
// where a thing went said, taken back out of it with its note let go (the
// agent's kUntrash, trash_take_back; FileDisk's untrash here), sent there
// again when redone.
struct BinDisk : FileDisk {
    TrashBin bin;
    bool trash(const std::string& path, std::string* into, std::string* why) override {
        const int e = trash_into(bin, path, path, false, into);
        return e == 0 ? true : (*why = std::strerror(e), false);
    }
};

static void test_real_trash() {
    std::string tmpl_name = scratch_name("blit-filetx-XXXXXX");
    char* const tmpl = tmpl_name.data();
    if (!mkdtemp(tmpl)) return check("a folder", false);
    const std::string dir = tmpl;
    std::string err, into;
    (void)fs_write(dir + "/a.txt", "a\n", &err);
    const TrashBin bin{dir + "/T/files", dir + "/T/info"};
    check("trash_into says where", trash_into(bin, dir + "/a.txt", dir + "/a.txt", false, &into) == 0 ? into : std::string("failed"), dir + "/T/files/a.txt");
    check("with its note", fs_kind(dir + "/T/info/a.txt.trashinfo") == 1);
    (void)fs_write(dir + "/a.txt", "another\n", &err);
    check("taken back to a name in use: refused", trash_take_back(into, dir + "/a.txt") == EEXIST && fs_kind(into) == 1);
    (void)std::remove((dir + "/a.txt").c_str());
    check("taken back", trash_take_back(into, dir + "/a.txt") == 0 && fs_kind(dir + "/a.txt") == 1 && fs_kind(into) == 0);
    check("its note let go", fs_kind(dir + "/T/info/a.txt.trashinfo") == 0);

    BinDisk disk;
    disk.bin = bin;
    (void)fs_write(dir + "/b.txt", "b\n", &err);
    FileTx tx{"the folder's edit", 0, {{FileStep::kTrash, dir + "/b.txt", {}, {}, {}}}};
    std::vector<std::string> why;
    check("sent to the Trash", filetx_run(tx, TxWay::kDo, disk, &why) && tx.steps[0].to == dir + "/T/files/b.txt");
    check("undone: back, its note gone", filetx_run(tx, TxWay::kUndo, disk, &why) && fs_kind(dir + "/b.txt") == 1 && fs_kind(dir + "/T/files/b.txt") == 0 && fs_kind(dir + "/T/info/b.txt.trashinfo") == 0);
    check("redone: in the Trash again", filetx_run(tx, TxWay::kRedo, disk, &why) && fs_kind(dir + "/b.txt") == 0 && fs_kind(tx.steps[0].to) == 1);
    // A Mac's: into home's .Trash, with no note (the Finder's own has none);
    // the freedesktop one where that one is kept from this program.
    const std::string home = dir + "/home";
    std::error_code made;
    std::filesystem::create_directories(home + "/.Trash", made);
    ::setenv("XDG_DATA_HOME", (dir + "/data").c_str(), 1);
    (void)fs_write(dir + "/m.txt", "m\n", &err);
    into.clear();
    check("a Mac's Trash", trash_mac(home, dir + "/m.txt", false, nullptr, nullptr, &into) == 0 ? into : std::string("failed"), home + "/.Trash/m.txt");
    check("nothing beside it", static_cast<int>(std::distance(std::filesystem::directory_iterator(home + "/.Trash", made), std::filesystem::directory_iterator())) == 1);
    check("and back", trash_take_back(into, dir + "/m.txt") == 0 && fs_kind(dir + "/m.txt") == 1);
    if (::geteuid() != 0) {
        ::chmod((home + "/.Trash").c_str(), 0);
        check("one kept from it: the other", trash_mac(home, dir + "/m.txt", false, nullptr, nullptr, &into) == 0 ? into : std::string("failed"), dir + "/data/Trash/files/m.txt");
        ::chmod((home + "/.Trash").c_str(), 0700);
    }
    ::unsetenv("XDG_DATA_HOME");
    if (!failed) {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
}

// Only the case of a name changed: done where the disk has it as the same
// file, refused where another file is there.
static void test_only_the_case() {
    const FileTx tx{"", 0, {{FileStep::kMove, "/d/readme.md", "/d/README.md", {}, {}}}};
    MemDisk d;
    d.no_case = true;
    d.dirs = {"/d"};
    d.files = {{"/d/readme.md", "r"}};
    std::vector<std::string> why;
    check("the same file: done", filetx_run(tx, TxWay::kDo, d, &why) ? d.dump() : joined(why), "/d/ /d/README.md=r ");
    check("undone", filetx_run(tx, TxWay::kUndo, d, &why) ? d.dump() : joined(why), "/d/ /d/readme.md=r ");
    const FileTx onto{"", 0, {{FileStep::kMove, "/d/a", "/d/README.md", {}, {}}}};
    d.files["/d/a"] = "a";
    why.clear();
    check("another file onto it: refused", !filetx_run(onto, TxWay::kDo, d, &why));
    check("and why", joined(why), "a (\"README.md\" is there already)");

    // The real disk, whichever kind the test's folder is on.
    std::string dir = scratch_name("blit-filetx-XXXXXX"), err;
    if (!::mkdtemp(dir.data())) return check("a folder", false);
    check("made", fs_write(dir + "/readme.md", "r", &err));
    const bool no_case = fs_kind(dir + "/README.md") == 1;
    check("one file where the disk says so", fs_same_but_case(dir + "/readme.md", dir + "/README.md") == no_case);
    if (!no_case) {
        check("a link beside it", ::link((dir + "/readme.md").c_str(), (dir + "/README.md").c_str()) == 0);
        check("two names for one file, both listed: something is there", !fs_same_but_case(dir + "/readme.md", dir + "/README.md"));
        ::unlink((dir + "/README.md").c_str());
    }
    FileDisk disk;
    const FileTx real{"", 0, {{FileStep::kMove, dir + "/readme.md", dir + "/README.md", {}, {}}}};
    why.clear();
    check("renamed there", filetx_run(real, TxWay::kDo, disk, &why) ? "" : joined(why), "");
    const std::vector<FsEntry> now = fs_list(dir);
    check("its new name", now.size() == 1 ? now[0].name : std::to_string(now.size()), "README.md");
    std::filesystem::remove_all(dir);
}

int main() {
    test_do_undo_redo();
    test_copies();
    test_all_or_none();
    test_trash_last();
    test_trash_taken_back();
    test_bytes();
    test_real_files();
    test_real_trash();
    test_only_the_case();
    std::printf(failed ? "%d failed\n" : "filetx: all passed\n", failed);
    return failed ? 1 : 0;
}

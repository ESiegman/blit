// Files carried and read whole (ctest: carry): a folder copied with links
// in it that lead back up, names numbered beside those taken
// (carry.hpp); a copy written as a save is (fsio.hpp's fs_copy); a read
// that fails partway said to have failed, never given as the file
// (vfs.hpp, fs_read); one name for a file however its path is typed
// (full_path); another file system's trash used only if it is this
// user's; and a folder that cannot be read for a moment not taken for one
// taken away (filewatch.hpp).
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "carry.hpp"
#include "filewatch.hpp"
#include "fsio.hpp"
#include "scratch.hpp"
#include "table.hpp"
#include "vfs.hpp"
#include "wave.hpp"

using namespace blit;

// A disk that fails, or a file cut short on its server: once `left` bytes
// have been read (of any file), each read fails with `error` (0: says the
// file ends there).
static std::atomic<long> left{-1};  // (-1: none fails)
static int error = EIO;

static ssize_t limited(ssize_t (*real)(int, void*, size_t), int fd, void* to, size_t n) {
    if (left < 0) return real(fd, to, n);
    if (left == 0) return error ? (errno = error, -1) : 0;
    const ssize_t k = real(fd, to, std::min<size_t>(n, static_cast<size_t>(left)));
    if (k > 0) left -= k;
    return k;
}
extern "C" ssize_t read(int fd, void* to, size_t n) {
    static auto* const real = reinterpret_cast<ssize_t (*)(int, void*, size_t)>(::dlsym(RTLD_NEXT, "read"));
    return limited(real, fd, to, n);
}
extern "C" ssize_t pread(int fd, void* to, size_t n, off_t at) {
    static auto* const real = reinterpret_cast<ssize_t (*)(int, void*, size_t, off_t)>(::dlsym(RTLD_NEXT, "pread"));
    if (left < 0) return real(fd, to, n, at);
    if (left == 0) return error ? (errno = error, -1) : 0;
    const ssize_t k = real(fd, to, std::min<size_t>(n, static_cast<size_t>(left)), at);
    if (k > 0) left -= k;
    return k;
}

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string yes(bool b) { return b ? "yes" : "no"; }

static void put(const std::string& path, const std::string& text) {
    std::string err;
    if (!fs_write(path, text, &err)) check(("write " + path).c_str(), err, "");
}

static void folder(const std::string& path) {
    std::string err;
    if (!fs_mkdirs(path, &err)) check(("make " + path).c_str(), err, "");
}

static void link_to(const std::string& what, const std::string& at) {
    if (::symlink(what.c_str(), at.c_str()) != 0) check(("link " + at).c_str(), "not made", "made");
}

static std::string text_of(const std::string& path) {
    std::string out;
    return fs_read(path, &out) ? out : "(none)";
}

// What is under a folder, links not followed.
static std::string under(const std::string& dir, const std::string& rel = {}) {
    std::string out;
    for (const FsEntry& e : fs_list(dir + "/" + rel)) {
        struct stat st{};
        const std::string p = rel + e.name;
        ::lstat((dir + "/" + p).c_str(), &st);
        if (S_ISDIR(st.st_mode)) out += p + "/ " + under(dir, p + "/");
        else out += p + (S_ISLNK(st.st_mode) ? "@ " : " ");
    }
    return out;
}

int main() {
    std::string root = scratch_name("blit-carry-XXXXXX");
    if (!::mkdtemp(root.data())) return std::perror("mkdtemp"), 1;
    if (char* real = ::realpath(root.c_str(), nullptr)) root = real, std::free(real);
    std::string why;

    // ---- names beside those taken
    check("numbered", carry_numbered("notes.txt", 2, false) + " " + carry_numbered("a.tar.gz", 3, false) + " " + carry_numbered(".bashrc", 2, false) + " " + carry_numbered("v1.2", 2, true) + " " +
                          carry_numbered("Makefile", 2, false),
          "notes (2).txt a (3).tar.gz .bashrc (2) v1.2 (2) Makefile (2)");
    put(root + "/x.txt", "x");
    put(root + "/x (2).txt", "x");
    check("the first free", carry_free(root, "x.txt", false, &why, {}), "x (3).txt");
    // (Each done before what it says is put together: C++ leaves the order of that open.)
    int kind = -1;
    bool ok = carry_there(root + "/none", &kind, &why, {});
    check("nothing there", yes(ok) + std::to_string(kind), "yes0");
    link_to("nowhere", root + "/dangling");
    ok = carry_there(root + "/dangling", &kind, &why, {});
    check("a link to nothing is something there", yes(ok) + std::to_string(kind), "yes1");

    // ---- a folder with links in it
    folder(root + "/from/sub/deep");
    put(root + "/from/a.txt", "a");
    put(root + "/from/sub/b.txt", "b");
    link_to("..", root + "/from/sub/up");
    link_to(".", root + "/from/sub/deep/self");
    link_to("../a.txt", root + "/from/sub/a-link");
    link_to("nowhere", root + "/from/sub/gone");
    ::mkfifo((root + "/from/fifo").c_str(), 0600);
    Carried done;
    ok = carry(root + "/from", root + "/to/here", &done, &why, {});
    check("a folder copied", yes(ok) + " " + std::to_string(done.files) + " files, " + std::to_string(done.left_out) + " left out",
          "yes 3 files, 4 left out");
    check("what came", under(root + "/to/here"), "a.txt sub/ sub/a-link sub/b.txt sub/deep/ ");
    check("a link to a file: what it names", text_of(root + "/to/here/sub/a-link"), "a");
    folder(root + "/bare/in/it");
    ok = carry(root + "/bare", root + "/to/bare", &done, &why, {});
    check("empty folders too", yes(ok) + " " + under(root + "/to/bare"), "yes in/ in/it/ ");
    ok = carry(root + "/none", root + "/to/none", &done, &why, {});
    check("a file that is not there", yes(ok) + ": " + why, "no: there is no such file");
    if (::geteuid() != 0) {
        ::chmod((root + "/from/sub").c_str(), 0);
        why.clear();
        ok = carry(root + "/from", root + "/to/again", &done, &why, {});
        check("a folder that cannot be read: said", yes(ok) + yes(why.contains("ermission")), "noyes");
        ::chmod((root + "/from/sub").c_str(), 0700);
    }

    // ---- a copy is written as a save is
    put(root + "/other", "kept");
    link_to("other", root + "/copy.blit-tmp");
    ok = fs_copy(root + "/from/a.txt", root + "/copy", &why, {});
    check("a copy", yes(ok) + " " + text_of(root + "/copy"), "yes a");
    check("no other file is written", text_of(root + "/other"), "kept");
    put(root + "/fixed", "fixed");
    ::chmod((root + "/fixed").c_str(), 0444);
    why.clear();
    ok = fs_copy(root + "/from/a.txt", root + "/fixed", &why, {});
    check("a read-only file refused", yes(ok) + ": " + why + ": " + text_of(root + "/fixed"), "no: it is read-only: fixed");
    check("nothing left beside them", yes(under(root).contains(".blit-") && !under(root).contains("copy.blit-tmp@")), "no");
    check("a pipe is no file to copy", yes(fs_copy(root + "/from/fifo", root + "/copy2", &why, {})), "no");

    // ---- a read that fails partway
    std::string big(300'000, 'x'), got;
    put(root + "/big", big);
    i64 when = 0;
    u64 size = 0;
    const u8 all = read_whole(root + "/big", 1u << 20, &got, &when);
    check("read whole", std::to_string(all) + yes(got == big), std::to_string(kReadOk) + "yes");
    for (const int e : {EIO, 0}) {
        error = e;
        const std::string how = e ? " (an error)" : " (it says it ends)";
        left = 100'000;
        const u8 whole = read_whole(root + "/big", 1u << 20, &got, &when);
        left = -1;
        check(("read whole, failing partway" + how).c_str(), std::to_string(whole) + " " + std::to_string(got.size()), std::to_string(kReadFailed) + " 0");
        left = 50'000;
        const u8 part = read_part(root + "/big", 1000, 200'000, &got, &size, &when);
        left = -1;
        check(("read a part, failing partway" + how).c_str(), std::to_string(part) + " " + std::to_string(got.size()), std::to_string(kReadFailed) + " 0");
    }
    // (A pipe with nobody at its other end: an answer, not a wait for one.)
    {
        const std::string pipe = root + "/pipe";
        if (::mkfifo(pipe.c_str(), 0600) != 0) check("mkfifo", "not made", "made");
        const u8 whole = read_whole(pipe, 100, &got, &when), part = read_part(pipe, 0, 100, &got, &size, &when);
        check("a named pipe is no file", std::to_string(whole) + " " + std::to_string(part), std::to_string(kReadNotFile) + " " + std::to_string(kReadNotFile));
        const auto table = CsvSource::open_file(pipe, {}, {}, &why);
        check("nor a table", yes(table != nullptr) + ": " + why, "no: it is not a file");
        WaveLoad::ReadAt read_at;
        ok = WaveLoad::local_file(pipe, &read_at, &size, &why);
        check("nor waves", yes(ok) + ": " + why, "no: it is not a file");
    }
#if defined(__linux__)
    // (stdio reads by itself: a file whose first bytes can be read and the next cannot is this process's memory.)
    got = "was";
    ok = fs_read("/proc/self/mem", &got);
    check("fs_read, failing", yes(ok) + got, "no");
    const u8 sys = read_whole("/sys/kernel/mm/transparent_hugepage/enabled", 1u << 20, &got, &when);
    check("a file of /sys, shorter than it says", sys == kReadNone || (sys == kReadOk && !got.empty()) ? "read" : std::to_string(sys), "read");  // (a kernel without it: none)
#endif

    // ---- one name for a file
    check("whole paths", full_path("/a/./b//c") + " " + full_path("/a/b/../c") + " " + full_path("/a/b/..") + " " + full_path("/..") + " " + full_path("/a/b/") + " " + full_path("/a/b/."),
          "/a/b/c /a/c /a / /a/b/ /a/b");
    check("from the current folder", yes(full_path("./x.txt") == full_path("x.txt") && full_path("sub/../x.txt") == full_path("x.txt") && !full_path(".").ends_with("/.") && full_path("./") == full_path(".") + "/"), "yes");
    folder(root + "/tree/in");
    link_to("tree/in", root + "/link");
    check(".. after a link: up from where it leads", full_path(root + "/link/../f"), root + "/tree/f");
    check("a link itself is not followed", full_path(root + "/./link"), root + "/link");
    check("another machine's: its .. kept, as only it knows its links", full_path("ssh://box/a/./b//c") + " " + full_path("ssh://box/a/../b/./c") + " " + full_path("ssh://box/~/x.txt"),
          "ssh://box/a/b/c ssh://box/a/../b/c ssh://box/~/x.txt");

    // ---- another file system's trash
    {
        const std::string top = root + "/disk", bin = top + "/.Trash-" + std::to_string(::getuid());
        folder(top + "/work");
        folder(root + "/elsewhere/files");
        folder(root + "/elsewhere/info");
        put(top + "/work/one", "1");
        link_to(root + "/elsewhere", bin.c_str());
        std::string into, volume;
        int not_moved = trash_on_volume(top, top + "/work/one", false, &volume, &into);
        check("one that is a link: not used", yes(not_moved != 0) + text_of(top + "/work/one") + yes(volume == bin), "yes1yes");
        check("nothing went where it leads", under(root + "/elsewhere"), "files/ info/ ");
        ::unlink(bin.c_str());
        ::mkdir(bin.c_str(), 0700);
        link_to(root + "/elsewhere/files", bin + "/files");
        not_moved = trash_on_volume(top, top + "/work/one", false);
        check("nor one whose files/ is", yes(not_moved != 0) + under(root + "/elsewhere"), "yesfiles/ info/ ");
        ::unlink((bin + "/files").c_str());
        not_moved = trash_on_volume(top, top + "/work/one", false, nullptr, &into);
        check("this user's own", std::to_string(not_moved) + " " + yes(into == bin + "/files/one") + text_of(into), "0 yes1");
    }

    // ---- a folder that cannot be read for a moment
    if (::geteuid() != 0) {
        const std::string dir = root + "/watched";
        folder(dir + "/in");
        put(dir + "/in/f", "f");
        FileSnapshots snaps;
        snaps.seed(dir, {}, 1000);
        auto said = [&](const std::vector<FileChange>& every) {
            std::string out;
            for (const FileChange& c : every) out += std::to_string(c.type) + c.path.substr(dir.size()) + " ";
            return out + (snaps.missed() ? "missed" : "");
        };
        ::chmod((dir + "/in").c_str(), 0);
        check("a folder shut: nothing taken away", said(snaps.look({dir + "/in"})), "");
        ::chmod((dir + "/in").c_str(), 0700);
        put(dir + "/in/g", "g");
        check("read again: what changed since", said(snaps.look({dir + "/in"})), "1/in/g ");
        std::remove((dir + "/in/f").c_str());
        std::remove((dir + "/in/g").c_str());
        ::rmdir((dir + "/in").c_str());
        check("taken away: its files too", said(snaps.look({dir + "/in"})), "3/in/f 3/in/g ");
    }

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("carry: all passed\n");
    return failed ? 1 : 0;
}

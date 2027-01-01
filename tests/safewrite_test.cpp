// A file written safely (safewrite.hpp), in a folder of its own under
// /tmp: a new file and an old one (its mode kept, the temporary file
// readable by its owner alone as it is written, and gone after); a link
// written through, to a file there and to one not there yet; a planted
// link at a temporary file's name, and a planted file, never followed nor
// taken; a read-only file refused, then forced; a hard link and another
// group's file written in place; a folder that cannot be written in; a
// FIFO; a failure leaving the original as it was; a save that says what it
// goes over, and what is there changed, gone, come or read-only, before it
// begins and as it is written; and Buffer::save_file on
// top of it, its mapped text kept when written in place (refused with no
// memory for that), and a pipe read as a file.
#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

#include "scratch.hpp"
#include "buffer.hpp"
#include "safewrite.hpp"
#include "vfs.hpp"

// (Memory refused by a limit: Linux counts a private mapping written to in
// RLIMIT_DATA. Not under a sanitizer, whose own memory it is too.)
#if defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(memory_sanitizer)
#define BLIT_LIMIT_TEST 0
#endif
#endif
#if !defined(BLIT_LIMIT_TEST)
#if defined(__linux__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
#define BLIT_LIMIT_TEST 1
#else
#define BLIT_LIMIT_TEST 0
#endif
#endif

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string dir;

static std::string at(const char* name) { return dir + "/" + name; }

static std::string read_file(const std::string& path) {
    std::string out;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        char b[4096];
        size_t n;
        while ((n = std::fread(b, 1, sizeof b, f)) > 0) out.append(b, n);
        std::fclose(f);
    } else {
        return "(none)";
    }
    return out;
}

static void write_file(const std::string& path, const std::string& text, mode_t mode = 0644) {
    ::unlink(path.c_str());
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0) return;
    (void)!::write(fd, text.data(), text.size());
    ::fchmod(fd, mode);
    ::close(fd);
}

static std::string mode_of(const std::string& path) {
    struct stat st;
    if (::lstat(path.c_str(), &st) != 0) return "(none)";
    char b[16];
    std::snprintf(b, sizeof b, "%s%o", S_ISLNK(st.st_mode) ? "link " : "", st.st_mode & 07777);
    return b;
}

static std::string inode_of(const std::string& path) {
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 ? std::to_string(st.st_ino) : "(none)";
}

// The names in the folder that are a temporary file's (.NAME.blit-XXXXXX).
static std::string leftovers() {
    std::string out;
    if (DIR* d = ::opendir(dir.c_str())) {
        while (const dirent* e = ::readdir(d))
            if (std::strstr(e->d_name, ".blit-")) out += std::string(out.empty() ? "" : " ") + e->d_name;
        ::closedir(d);
    }
    return out;
}

static std::string result(int r) { return r == SafeWrite::kOpen ? "written" : r == SafeWrite::kReadOnly ? "read-only" : "failed"; }

static std::string told(int how) {
    static constexpr const char* kNames[] = {"written", "read-only", "failed", "changed", "gone", "exists"};
    return how >= 0 && how < 6 ? kNames[how] : "?";
}

static i64 time_of(const std::string& path) {
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 ? mtime_ns(st) : 0;
}

// Another program's text in its place, as most write it (a new file renamed
// over it) or where it is, its time well past the one before.
static void theirs(const std::string& path, const std::string& text, bool in_place) {
    const i64 was = time_of(path);
    const std::string to = in_place ? path : path + ".theirs";
    if (FILE* f = std::fopen(to.c_str(), "wb")) {
        std::fwrite(text.data(), 1, text.size(), f);
        std::fclose(f);
    }
    if (!in_place) ::rename(to.c_str(), path.c_str());
    const i64 then = was + 5'000'000'000;
    const timespec at_time{static_cast<time_t>(then / 1'000'000'000), static_cast<long>(then % 1'000'000'000)};
    const timespec both[2] = {at_time, at_time};
    ::utimensat(AT_FDCWD, path.c_str(), both, 0);
}

// Saves that say what they go over (FileWant).
static void wanted(bool root) {
    const auto version = [](const std::string& path) { return FileWant{FileWant::kVersion, time_of(path)}; };
    constexpr FileWant kNothing{FileWant::kNone, 0};
    // What came of a save of "mine", with `meanwhile` done between its text and its commit.
    const auto save = [](const std::string& path, FileWant want, const std::function<void()>& meanwhile = {}, unsigned flags = 0) {
        SafeWrite w;
        if (w.begin(path, flags, want) == SafeWrite::kOpen) {
            w.add(std::string("mine\n"));
            if (meanwhile) meanwhile();
            w.commit();
        }
        std::string out = told(w.how()) + " " + read_file(path);
        if (w.how() == SafeWrite::kOpen || w.how() == SafeWrite::kChanged || w.how() == SafeWrite::kExists) out += w.modified() == time_of(path) ? "its time" : "another time";
        return out + (leftovers().empty() ? "" : " left " + leftovers());
    };
    const std::string f = at("want.txt");
    const auto put = [&] { write_file(f, "read\n"); };

    put();
    check("as it was read: written", save(f, version(f)), "written mine\nits time");
    put();
    check("changed before: left", save(f, {FileWant::kVersion, time_of(f) - 1}), "changed read\nits time");
    for (const bool in_place : {false, true}) {
        put();
        check("changed as it is written: left", save(f, version(f), [&] { theirs(f, "theirs\n", in_place); }), "changed theirs\nits time");
    }
    put();
    {
        // (Its time put back, as cp -p and tar do: another file all the same.)
        const i64 was = time_of(f);
        check("another file of the same time: left", save(f, version(f), [&] {
                  theirs(f, "theirs\n", false);
                  const timespec t{static_cast<time_t>(was / 1'000'000'000), static_cast<long>(was % 1'000'000'000)};
                  const timespec both[2] = {t, t};
                  ::utimensat(AT_FDCWD, f.c_str(), both, 0);
              }), "changed theirs\nits time");
    }
    ::unlink(f.c_str());
    check("gone before: not made again", save(f, {FileWant::kVersion, 1}), "gone (none)");
    put();
    check("gone as it is written: not made again", save(f, version(f), [&] { ::unlink(f.c_str()); }), "gone (none)");
    check("gone with its folder", save(at("no/such/f.txt"), {FileWant::kVersion, 1}), "gone (none)");
    put();
    ::chmod(f.c_str(), 0444);
    check("read-only: left", save(f, version(f)), "read-only read\n");
    check("read-only, forced", save(f, version(f), {}, SafeWrite::kForce), "written mine\nits time");
    put();
    check("made read-only as it is written: left", save(f, version(f), [&] { ::chmod(f.c_str(), 0444); }), "read-only read\n");
    ::unlink(f.c_str());

    // Where nothing is to be.
    check("a new file", save(f, kNothing), "written mine\nits time");
    check("one there: left", save(f, kNothing), "exists mine\nits time");
    ::unlink(f.c_str());
    check("one come as it is written: left", save(f, kNothing, [&] { write_file(f, "theirs\n"); }), "exists theirs\nits time");
    ::unlink(f.c_str());
    ::symlink("want-made.txt", at("want-link.txt").c_str());
    std::string got = save(at("want-link.txt"), kNothing);  // (on its own: which side of a + is done first is the compiler's choice)
    check("through a link to none", got + (mode_of(at("want-link.txt")).starts_with("link") ? " a link" : " no link"), "written mine\nits time a link");
    put();
    got = save(at("want-link.txt"), version(at("want-link.txt")), [&] {
        ::unlink(at("want-link.txt").c_str());
        ::symlink("old.txt", at("want-link.txt").c_str());
    });
    check("the link led elsewhere as it is written: both left", got + read_file(at("want-made.txt")), "changed new\nits timemine\n");

    // Written where it is (a hard link): none of it before the last look.
    put();
    ::link(f.c_str(), at("want-other.txt").c_str());
    got = save(f, version(f));
    check("in place: written", got + read_file(at("want-other.txt")), "written mine\nits timemine\n");
    check("in place, changed as it is written: left", save(f, version(f), [&] { theirs(f, "theirs\n", true); }), "changed theirs\nits time");
    {
        SafeWrite w;
        w.begin(f, 0, version(f));
        const std::string big(3u << 20, 'x');
        w.add(big);
        w.add(big);
        const std::string before = read_file(f);
        const bool ok = w.commit();
        check("in place, a large text: held until then", before + (ok && read_file(f) == big + big ? "whole" : "not whole"), "theirs\nwhole");
    }

    // A folder that may not be looked into: not "gone".
    if (!root) {
        ::mkdir(at("shut").c_str(), 0755);
        write_file(at("shut/f.txt"), "read\n");
        const FileWant was = version(at("shut/f.txt"));
        SafeWrite w;
        ::chmod(at("shut").c_str(), 0);
        const int how = w.begin(at("shut/f.txt"), 0, was);
        check("a folder shut before", told(how) + " " + w.why(), "failed Permission denied");
        check("nor is it taken for none there", told(w.begin(at("shut/f.txt"), 0, kNothing)) + " " + w.why(), "failed Permission denied");
        ::chmod(at("shut").c_str(), 0755);
        w.begin(at("shut/f.txt"), 0, was);
        w.add("mine\n");
        ::chmod(at("shut").c_str(), 0);
        const bool ok = w.commit();
        ::chmod(at("shut").c_str(), 0755);
        check("and as it is written", std::string(ok ? "ok " : "") + told(w.how()) + " " + w.why() + " " + read_file(at("shut/f.txt")), "failed Permission denied read\n");
    }
}

int main() {
    std::string tmpl_name = scratch_name("blit-safewrite-XXXXXX");
    char* const tmpl = tmpl_name.data();
    if (!::mkdtemp(tmpl)) return std::printf("no folder\n"), 1;
    dir = tmpl;
    const bool root = ::geteuid() == 0;
    std::string err;

    // A new file: made with the mode new files have here.
    const mode_t mask = ::umask(022);
    {
        const std::string first = result(safe_write(at("new.txt"), "hello\n", &err));
        check("a new file", first + " " + read_file(at("new.txt")) + mode_of(at("new.txt")), "written hello\n644");
    }
    ::umask(mask);

    // An old one: its text replaced, its mode kept, nothing left beside it.
    write_file(at("old.txt"), "old text that is longer\n", 0640);
    {
        const std::string first = result(safe_write(at("old.txt"), "new\n", &err));
        check("an old one, its mode kept", first + " " + read_file(at("old.txt")) + mode_of(at("old.txt")), "written new\n640");
    }
    check("no temporary file left", leftovers(), "");

    // While it is written: the temporary file beside it, readable by its
    // owner alone until it has the original's mode (a secret's 0600 the
    // same; a 0644 file's 0644 before any text is in it).
    write_file(at("secret.env"), "KEY=1\n", 0600);
    {
        SafeWrite w;
        check("begun", result(w.begin(at("secret.env"))), "written");
        w.add("KEY=2\n");
        const std::string tmp = leftovers();
        check("its temporary file: hidden, beside it, random", tmp.starts_with(".secret.env.blit-") && tmp.size() == std::strlen(".secret.env.blit-") + 6 ? "yes" : tmp, "yes");
        check("readable by its owner alone", mode_of(dir + "/" + tmp), "600");
        check("the original as it was meanwhile", read_file(at("secret.env")), "KEY=1\n");
        check("committed", w.commit() ? "yes" : w.why(), "yes");
    }
    check("then in its place", read_file(at("secret.env")) + mode_of(at("secret.env")) + " [" + leftovers() + "]", "KEY=2\n600 []");

    // A link: written through, to the file it names; it stays a link.
    write_file(at("target.txt"), "t\n");
    ::symlink("target.txt", at("link.txt").c_str());
    const std::string link_mode = mode_of(at("link.txt"));  // (a link's own mode: 777 on Linux, the umask's on a Mac)
    {
        const std::string first = result(safe_write(at("link.txt"), "via link\n", &err));
        check("through a link", first + " " + read_file(at("target.txt")) + mode_of(at("link.txt")), "written via link\n" + link_mode);
    }
    // A link to a file not there yet: that file made, the link kept.
    ::symlink("made.txt", at("dangling.txt").c_str());
    const std::string dangling_mode = mode_of(at("dangling.txt"));
    {
        const std::string first = result(safe_write(at("dangling.txt"), "made\n", &err));
        check("through a link to a file not there", first + " " + read_file(at("made.txt")) + mode_of(at("dangling.txt")), "written made\n" + dangling_mode);
    }

    // A planted link where an old fixed name (x.blit-tmp) would be, and at
    // every name of the new kind: never followed (O_EXCL, O_NOFOLLOW).
    write_file(at("victim.txt"), "victim\n");
    write_file(at("s.txt"), "s\n");
    ::symlink("victim.txt", at("s.txt.blit-tmp").c_str());
    {
        const std::string first = result(safe_write(at("s.txt"), "mine\n", &err));
        check("a planted link: not followed", first + " " + read_file(at("s.txt")) + read_file(at("victim.txt")) + mode_of(at("s.txt")), "written mine\nvictim\n644");
    }
    ::unlink(at("s.txt.blit-tmp").c_str());

    // A read-only file: refused, as it was; forced, written, still read-only.
    write_file(at("ro.txt"), "ro\n", 0444);
    check("read-only: said", file_read_only(at("ro.txt")) ? "yes" : "no", "yes");
    {
        const std::string first = result(safe_write(at("ro.txt"), "changed\n", &err));
        check("read-only: refused", first + " " + err + " " + read_file(at("ro.txt")), "read-only it is read-only ro\n");
    }
    {
        const std::string first = result(safe_write(at("ro.txt"), "changed\n", &err, SafeWrite::kForce));
        check("forced: written, its mode kept", first + " " + read_file(at("ro.txt")) + mode_of(at("ro.txt")), "written changed\n444");
    }
    check("a writable one is not read-only", file_read_only(at("old.txt")) ? "yes" : "no", "no");
    check("nor one not there", file_read_only(at("nothing.txt")) ? "yes" : "no", "no");

    // A hard link: written where it is, so the other name has the text too.
    write_file(at("hard1.txt"), "one\n");
    ::link(at("hard1.txt").c_str(), at("hard2.txt").c_str());
    const std::string ino = inode_of(at("hard1.txt"));
    {
        const std::string first = result(safe_write(at("hard1.txt"), "both\n", &err));
        check("a hard link: written in place", first + " " + read_file(at("hard2.txt")) + (inode_of(at("hard1.txt")) == ino ? "same" : "another"), "written both\nsame");
    }
    {
        const std::string first = result(safe_write(at("hard1.txt"), "b\n", &err));
        check("and cut to its new length", first + " " + read_file(at("hard2.txt")), "written b\n");
    }

    // A FIFO: written into, not replaced by a file.
    ::mkfifo(at("fifo").c_str(), 0600);
    if (const int rd = ::open(at("fifo").c_str(), O_RDONLY | O_NONBLOCK); rd >= 0) {
        check("a FIFO: written into", result(safe_write(at("fifo"), "piped\n", &err)), "written");
        char b[16] = {};
        (void)!::read(rd, b, sizeof b - 1);
        ::close(rd);
        check("its reader has it, and it is still a FIFO", std::string(b) + (mode_of(at("fifo")) == "600" ? "fifo" : mode_of(at("fifo"))), "piped\nfifo");
    }

    // A folder: refused, nothing made.
    ::mkdir(at("sub").c_str(), 0755);
    {
        const std::string first = result(safe_write(at("sub"), "x", &err));
        check("a folder is not written", first + " " + err, "failed Is a directory");
    }

    // A folder not there: failed, said why.
    {
        const std::string first = result(safe_write(at("none/x.txt"), "x", &err));
        check("in a folder not there", first + " " + err, "failed No such file or directory");
    }

    // Given up half way: the original as it was, nothing left beside it.
    write_file(at("keep.txt"), "kept\n");
    {
        SafeWrite w;
        w.begin(at("keep.txt"));
        w.add("half");
        w.abort();
    }
    check("given up: the original kept", read_file(at("keep.txt")) + " [" + leftovers() + "]", "kept\n []");

    // A large text (more than the chunk gathered for each write), in pieces.
    {
        std::string big;
        for (int i = 0; i < 300000; ++i) big += "line " + std::to_string(i) + "\n";
        SafeWrite w;
        w.begin(at("big.txt"));
        for (size_t k = 0; k < big.size(); k += 777) w.add(std::string_view(big).substr(k, 777));
        w.add(std::string(3u << 20, 'x'));
        check("a large text in pieces", w.commit() && read_file(at("big.txt")) == big + std::string(3u << 20, 'x') ? "same" : "differs", "same");
    }

    // A folder that cannot be written in, with a file in it that can: in
    // place. (Not as root, which can write in any folder.)
    if (!root) {
        ::mkdir(at("locked").c_str(), 0755);
        write_file(at("locked/f.txt"), "f\n", 0666);
        ::chmod(at("locked").c_str(), 0555);
        {
            const std::string first = result(safe_write(at("locked/f.txt"), "in place\n", &err));
            check("a folder not to be written in: the file in place", first + " " + read_file(at("locked/f.txt")), "written in place\n");
        }
        {
            const std::string first = result(safe_write(at("locked/g.txt"), "g", &err));
            check("a new file there: failed", first + " " + err, "failed Permission denied");
        }
        ::chmod(at("locked").c_str(), 0755);
    }

    // A name as long as the file system takes: the file written beside it
    // first has a name of its own that is no longer.
    {
        std::string longest(255, 'n'), accents;
        while (accents.size() + 2 <= 250) accents += "\xC3\xA9";
        for (const std::string& name : {longest, accents}) {
            write_file(at(name.c_str()), "old\n");
            const std::string before = inode_of(at(name.c_str()));
            err.clear();
            const std::string first = result(safe_write(at(name.c_str()), "new\n", &err));
            check("a long name", first + " " + read_file(at(name.c_str())) + (inode_of(at(name.c_str())) != before ? "a new file" : "in place") + leftovers() + err, "written new\na new file");
        }
    }

    // Pieces large and small, one after another: each as it was given.
    {
        SafeWrite w;
        std::string want;
        bool ok = w.begin(at("pieces.txt")) == SafeWrite::kOpen;
        for (const size_t n : {size_t{3}, size_t{3} << 20, size_t{5}, size_t{0}, size_t{1} << 20}) {
            const std::string piece(n, static_cast<char>('a' + want.size() % 26));
            ok = ok && w.add(piece);
            want += piece;
        }
        ok = ok && w.commit();
        check("pieces large and small", std::string(ok ? "written " : "failed ") + (read_file(at("pieces.txt")) == want ? "same" : "differs"), "written same");
    }

    wanted(root);

    // Buffer::save_file: through the helper; a read-only file refused with
    // the path said, then forced; a hard-linked file, mapped, written in
    // place with its own text kept (the mapping made the buffer's own).
    {
        write_file(at("buf.txt"), "abc\n");
        Buffer b;
        b.load_file(at("buf.txt").c_str(), &err);
        b.insert(0, "X");
        {
            const std::string first = (b.save_file(at("buf.txt").c_str(), &err) ? "saved " : err);
            check("Buffer::save_file", first + read_file(at("buf.txt")), "saved Xabc\n");
        }
        ::chmod(at("buf.txt").c_str(), 0444);
        b.insert(0, "Y");
        {
            const std::string first = (b.save_file(at("buf.txt").c_str(), &err) ? "saved" : err);
            check("Buffer::save_file: read-only refused", first + " " + read_file(at("buf.txt")), "cannot save: " + at("buf.txt") + " (it is read-only) Xabc\n");
        }
        {
            const std::string first = (b.save_file(at("buf.txt").c_str(), &err, SafeWrite::kForce) ? "saved " : err);
            check("and forced", first + read_file(at("buf.txt")) + mode_of(at("buf.txt")), "saved YXabc\n444");
        }
        std::string text = "0123456789\n";
        for (int i = 0; i < 2000; ++i) text += "a line of the mapped file " + std::to_string(i) + "\n";
        write_file(at("mapped.txt"), text);
        ::link(at("mapped.txt").c_str(), at("mapped2.txt").c_str());
        Buffer m;
        m.load_file(at("mapped.txt").c_str(), &err);
        m.erase(0, 5);
        const std::string want = m.text(0, m.size());
        {
            const std::string first = (m.save_file(at("mapped.txt").c_str(), &err) ? "saved" : err);
            check("a mapped hard link written in place", first + (read_file(at("mapped2.txt")) == want ? " same" : " differs") + (m.text(0, m.size()) == want ? " kept" : " changed"),
                  "saved same kept");
        }
#if BLIT_LIMIT_TEST
        // No memory for a copy of its text: not written over, which would
        // take the text away with it.
        write_file(at("full.txt"), text);
        ::link(at("full.txt").c_str(), at("full2.txt").c_str());
        Buffer f;
        f.load_file(at("full.txt").c_str(), &err);
        err.reserve(4096);
        rlimit was{};
        ::getrlimit(RLIMIT_DATA, &was);
        const rlimit none{4096, was.rlim_max};  // (0 is let through, for Valgrind)
        ::setrlimit(RLIMIT_DATA, &none);
        void* const some = ::mmap(nullptr, 1 << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        const bool counted = some == MAP_FAILED;  // (some sandboxes' kernels count nothing in it)
        if (!counted) ::munmap(some, 1 << 20);
        f.erase(0, 5);
        const bool saved = f.save_file(at("full.txt").c_str(), &err);
        ::setrlimit(RLIMIT_DATA, &was);
        if (counted) check("no memory for its copy: refused, the file as it was", std::string(saved ? "saved" : err) + (read_file(at("full.txt")) == text ? " same" : " differs") + (f.text(0, f.size()) == want ? " kept" : " changed"),
              "cannot save: " + at("full.txt") + " (it is written where it is, and there is no memory for a copy of its text first) same kept");
        const bool again = f.save_file(at("full.txt").c_str(), &err);
        check("and with memory again: saved", std::string(again ? "saved" : err) + (read_file(at("full2.txt")) == want ? " same" : " differs"), "saved same");
#endif
    }
    // A large one, copied on a thread of its own.
    {
        std::string text;
        while (text.size() < (65u << 20)) text += "a line of the large file " + std::to_string(text.size()) + "\n";
        write_file(at("large.txt"), text);
        ::link(at("large.txt").c_str(), at("large2.txt").c_str());
        Buffer b;
        b.load_file(at("large.txt").c_str(), &err);
        b.insert(0, "X");
        b.erase(b.size() - 1, 1);
        const std::string first = b.save_file(at("large.txt").c_str(), &err) ? "saved" : err;
        const std::string want = "X" + text.substr(0, text.size() - 1);
        check("a large mapped hard link written in place", first + (read_file(at("large2.txt")) == want ? " same" : " differs") + (b.text(0, b.size()) == want ? " kept" : " changed"), "saved same kept");
    }
    // A pipe opened as a file: all that is written to it, by a program that
    // opens it once.
    {
        ::mkfifo(at("in").c_str(), 0600);
        std::signal(SIGPIPE, SIG_IGN);
        ::alarm(60);  // (one opened a second time waits for good)
        std::string sent;
        for (int i = 0; i < 20'000; ++i) sent += "line " + std::to_string(i) + "\n";
        std::thread writer([&] {
            const int fd = ::open(at("in").c_str(), O_WRONLY);
            for (size_t n = 0; n < sent.size();) {
                const ssize_t w = ::write(fd, sent.data() + n, std::min<size_t>(sent.size() - n, 5000));
                if (w <= 0) break;
                n += static_cast<size_t>(w);
            }
            ::close(fd);
        });
        Buffer b;
        const bool read = b.load_file(at("in").c_str(), &err);
        writer.join();
        ::alarm(0);
        check("a pipe read to its end", std::string(read ? "read" : err) + (b.text(0, b.size()) == sent ? " whole" : " " + std::to_string(b.size()) + " bytes"), "read whole");
    }

    // (The folder taken away.)
    std::string cmd = "rm -rf '" + dir + "'";
    (void)!std::system(cmd.c_str());
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("safewrite: all passed\n");
    return failed ? 1 : 0;
}

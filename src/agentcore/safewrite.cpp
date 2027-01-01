#include "safewrite.hpp"

#include "vfs.hpp"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__linux__) || defined(__APPLE__)
#include <sys/xattr.h>
#endif
#if defined(__APPLE__)
#include <sys/acl.h>
#endif

namespace blit {

namespace {

constexpr size_t kChunk = 1u << 20;  // (text gathered into writes this large)

std::string parent_dir(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    if (slash == std::string::npos) return ".";
    return slash == 0 ? "/" : path.substr(0, slash);
}

// The file a path names: through every link it ends in (to a file not
// there yet too: the one the last link names, to be made). The folders on
// the way are left as they were named (a Mac's /tmp is not made
// /private/tmp): the file is the same, and its name the one the user knows.
std::string resolved(std::string path) {
#if defined(_WIN32)  // (the Windows agent's: src/agent/windows/posix.hpp)
    struct stat link;
    char real[PATH_MAX];
    return ::lstat(path.c_str(), &link) == 0 && S_ISLNK(link.st_mode) && ::realpath(path.c_str(), real) ? std::string(real) : path;
#else
    for (int hops = 0; hops < 40; ++hops) {
        struct stat st;
        if (::lstat(path.c_str(), &st) != 0 || !S_ISLNK(st.st_mode)) break;
        char to[PATH_MAX];
        const ssize_t n = ::readlink(path.c_str(), to, sizeof to - 1);
        if (n <= 0) break;
        to[n] = 0;
        path = to[0] == '/' ? std::string(to) : parent_dir(path) + "/" + to;
    }
    return path;
#endif
}

#if !defined(_WIN32)
// What new files are made with here (0666 less it), without changing it
// even for a moment where it can be read.
mode_t current_umask() {
#if defined(__linux__)
    if (FILE* f = std::fopen("/proc/self/status", "r")) {
        char line[256];
        unsigned mask = 0;
        bool found = false;
        while (!found && std::fgets(line, sizeof line, f)) found = std::sscanf(line, "Umask: %o", &mask) == 1;
        std::fclose(f);
        if (found) return static_cast<mode_t>(mask);
    }
#endif
    const mode_t m = ::umask(022);
    ::umask(m);
    return m;
}
#endif

// A name beside the file that nothing else has: .NAME.blit-XXXXXX, its
// last part random (made again if it is taken). A long NAME is cut short, at
// the start of a character: a file system takes 255 bytes in a name (some
// 143), and the file's own may be as long as that.
std::string temp_name(const std::string& path, unsigned attempt) {
    static std::atomic<unsigned long long> counter{0};
    unsigned long long h = static_cast<unsigned long long>(std::chrono::steady_clock::now().time_since_epoch().count());
    h ^= (static_cast<unsigned long long>(::getpid()) << 32) ^ (counter.fetch_add(1) * 0x9e3779b97f4a7c15ull) ^ attempt;
    h ^= reinterpret_cast<unsigned long long>(&h);
    static constexpr char kChars[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    char tail[7];
    for (int i = 0; i < 6; ++i) {
        h = h * 6364136223846793005ull + 1442695040888963407ull;
        tail[i] = kChars[(h >> 33) % 62];
    }
    tail[6] = 0;
    const size_t slash = path.find_last_of('/');
    const std::string dir = slash == std::string::npos ? std::string() : path.substr(0, slash + 1);
    std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    if (constexpr size_t kNameMost = 120; name.size() > kNameMost) {
        size_t n = kNameMost;
        while (n > 0 && (static_cast<unsigned char>(name[n]) & 0xC0) == 0x80) --n;
        name.resize(n);
    }
    return dir + "." + name + ".blit-" + tail;
}

#if !defined(_WIN32)
// What made the file it replaces its own: its owner and group, its extended
// attributes (with them, on Linux, its access control list, which is one;
// on a Mac the list, copied as such) and its permissions. Only root can give
// a file to another user; anyone can give it a group they are in, so the
// group is tried alone if both cannot be. Each is done as far as it can be:
// a save is not failed for an attribute the system would not copy (an
// SELinux label, say, which the new file has from its folder anyway).
// Permissions last, as a change of owner clears setuid.
void keep_attributes(int fd, const char* path, const struct stat& st) {
    if (st.st_uid != geteuid() || st.st_gid != getegid())
        if (fchown(fd, st.st_uid, st.st_gid) != 0) (void)!fchown(fd, static_cast<uid_t>(-1), st.st_gid);
#if defined(__linux__) || defined(__APPLE__)
#if defined(__APPLE__)
    const ssize_t n = listxattr(path, nullptr, 0, 0);
#else
    const ssize_t n = listxattr(path, nullptr, 0);
#endif
    if (n > 0) {
        std::string names(static_cast<size_t>(n), '\0');
#if defined(__APPLE__)
        const ssize_t got = listxattr(path, names.data(), names.size(), 0);
#else
        const ssize_t got = listxattr(path, names.data(), names.size());
#endif
        std::string value;
        for (size_t at = 0; got > 0 && at < static_cast<size_t>(got);) {
            const char* name = names.c_str() + at;
            at += std::strlen(name) + 1;
#if defined(__APPLE__)
            const ssize_t size = getxattr(path, name, nullptr, 0, 0, 0);
#else
            const ssize_t size = getxattr(path, name, nullptr, 0);
#endif
            if (size < 0) continue;
            value.resize(static_cast<size_t>(size));
#if defined(__APPLE__)
            const ssize_t k = getxattr(path, name, value.data(), value.size(), 0, 0);
            if (k >= 0) (void)fsetxattr(fd, name, value.data(), static_cast<size_t>(k), 0, 0);
#else
            const ssize_t k = getxattr(path, name, value.data(), value.size());
            if (k >= 0) (void)fsetxattr(fd, name, value.data(), static_cast<size_t>(k), 0);
#endif
        }
    }
#endif
#if defined(__APPLE__)
    if (acl_t acl = acl_get_file(path, ACL_TYPE_EXTENDED)) {
        (void)acl_set_fd_np(fd, acl, ACL_TYPE_EXTENDED);
        acl_free(acl);
    }
#endif
    (void)fchmod(fd, st.st_mode & 07777);
}
#endif

// Made read-only on purpose: no write permission for anyone, or none for
// its owner when that is this user. (Another user's file this one may not
// write is not refused as read-only: written where it is, it fails, and
// saving as root is offered.)
bool read_only(const struct stat& st) {
    return S_ISREG(st.st_mode) && ((st.st_mode & 0222) == 0 || (st.st_uid == geteuid() && !(st.st_mode & S_IWUSR)));
}

}  // namespace

bool file_read_only(std::string_view path) {
    struct stat st;
    return ::stat(resolved(std::string(path)).c_str(), &st) == 0 && read_only(st);
}

bool read_only_writable(std::string_view path) {
    const std::string file = resolved(std::string(path));
    return ::access(parent_dir(file).c_str(), W_OK) == 0 || ::access(file.c_str(), W_OK) == 0;
}

SafeWrite::~SafeWrite() { abort(); }

int SafeWrite::refuse(int how, const char* why) {
    why_ = why;
    failed_ = true;
    return how_ = how;
}

// Whether what is there is what was wanted (kOpen), or what it is instead.
// again: nor changed since the writing began, in a way its time does not
// show. By the name as it was asked for: a link led elsewhere since leads to
// another file.
int SafeWrite::look(bool again) {
    struct stat st;
    const bool there = ::stat(asked_.c_str(), &st) == 0;
    if (!there && errno != ENOENT && errno != ENOTDIR) return fail(), kFailed;  // (not "there is none": it cannot be looked at)
    if (there) modified_ = mtime_ns(st);
    if (want_.kind == FileWant::kNone) return there ? refuse(kExists, "a file of that name is there") : kOpen;
    if (!there) return refuse(kGone, "it is no longer there");
    const auto dev = static_cast<unsigned long long>(st.st_dev), ino = static_cast<unsigned long long>(st.st_ino);
    const auto size = static_cast<long long>(st.st_size);
    if (modified_ != want_.modified || (again && (dev != was_.dev || ino != was_.ino || size != was_.size))) return refuse(kChanged, "it has changed since it was read");
    was_ = {dev, ino, size};
    if (read_only(st) && !(flags_ & kForce)) return refuse(kReadOnly, "it is read-only");
    return kOpen;
}

int SafeWrite::begin(std::string_view path, unsigned flags, FileWant want) {
    abort();
    why_.clear();
    buf_.clear();
    failed_ = in_place_ = false;
    plain_ = true;
    written_ = 0;
    modified_ = 0;
    how_ = kOpen;
    flags_ = flags;
    want_ = want;
    asked_ = path;
    path_ = resolved(asked_);
    if (want_.kind != FileWant::kAny)
        if (const int got = look(false); got != kOpen) return got;
    struct stat st;
    const bool had = ::stat(path_.c_str(), &st) == 0;
    if (had && S_ISDIR(st.st_mode)) {
        errno = EISDIR;
        return fail(), kFailed;
    }
    plain_ = !had || S_ISREG(st.st_mode);
    const bool writable = had && ::access(path_.c_str(), W_OK) == 0;
    if (had && read_only(st) && !(flags & kForce)) return refuse(kReadOnly, "it is read-only");
    const uid_t me = geteuid();
    in_place_ = had && (!plain_ || st.st_nlink > 1 || (me != 0 && st.st_uid != me));
    if (!in_place_) {
        for (unsigned attempt = 0; attempt < 100 && fd_ < 0; ++attempt) {
            tmp_ = temp_name(path_, attempt);
            fd_ = ::open(tmp_.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
            if (fd_ < 0 && errno != EEXIST) break;
        }
        if (fd_ < 0) {
            tmp_.clear();
            // (A file that can be written in a folder that cannot: where it is.)
            if (had && (errno == EACCES || errno == EPERM) && writable) in_place_ = true;
            else return fail(), kFailed;
        }
#if !defined(_WIN32)  // (there replace_file keeps what was the old file's own)
        else if (had) {
            keep_attributes(fd_, path_.c_str(), st);
            // (A group it could not be given, a shared file's: written where
            // it is instead, where it keeps it, if it can be.)
            struct stat now;
            if (writable && ::fstat(fd_, &now) == 0 && now.st_gid != st.st_gid) {
                ::close(fd_);
                fd_ = -1;
                ::unlink(tmp_.c_str());
                tmp_.clear();
                in_place_ = true;
            }
        } else {
            (void)fchmod(fd_, 0666 & ~current_umask());
        }
#endif
    }
    if (in_place_) {
        fd_ = ::open(path_.c_str(), O_WRONLY | O_CLOEXEC | (plain_ ? O_NOFOLLOW : 0));
        if (fd_ < 0) return fail(), kFailed;
    }
    return kOpen;
}

bool SafeWrite::fail() {
    if (why_.empty()) why_ = std::strerror(errno);
    failed_ = true;
    how_ = kFailed;
    return false;
}

bool SafeWrite::put(std::string_view data) {
    for (size_t done = 0; done < data.size();) {
        const ssize_t n = ::write(fd_, data.data() + done, data.size() - done);
        if (n > 0) done += static_cast<size_t>(n);
        else if (n < 0 && errno == EINTR) continue;
        else {
            if (n == 0) errno = ENOSPC;
            return fail();
        }
    }
    written_ += data.size();
    return true;
}

bool SafeWrite::flush() {
    if (!put(buf_)) return false;
    buf_.clear();
    return true;
}

bool SafeWrite::add(std::string_view data) {
    if (fd_ < 0 || failed_) return false;
    // (Written where it is, a file looked at once more first: none of it
    // before that, so all of it is held.)
    if (in_place_ && want_.kind != FileWant::kAny) return buf_.append(data), true;
    if (buf_.size() + data.size() <= kChunk) {
        buf_.append(data);
        return buf_.size() < kChunk || flush();
    }
    if (!flush()) return false;
    if (data.size() < kChunk) {
        buf_.append(data);
        return true;
    }
    return put(data);  // (a large piece: written as it is, from where it is)
}

// The new file in the place of the one it is for.
bool SafeWrite::take_place() {
    if (want_.kind != FileWant::kAny && look(true) != kOpen) return false;
#if defined(_WIN32)
    return ::replace_file(tmp_.c_str(), path_.c_str()) == 0 || fail();
#else
    // (Made where nothing is to be: a second name for it fails if one has come there.)
    if (want_.kind == FileWant::kNone) {
        if (::link(tmp_.c_str(), path_.c_str()) == 0) return ::unlink(tmp_.c_str()), true;
        struct stat st;
        if (errno == EEXIST) return modified_ = ::stat(path_.c_str(), &st) == 0 ? mtime_ns(st) : 0, refuse(kExists, "a file of that name is there"), false;
        // (No hard links on this file system: renamed, a moment after the look.)
    }
    return ::rename(tmp_.c_str(), path_.c_str()) == 0 || fail();
#endif
}

bool SafeWrite::commit() {
    if (fd_ < 0) {
        if (!failed_) refuse(kFailed, "nothing to write");
        return false;
    }
    bool ok = !failed_;
    if (ok && in_place_ && want_.kind != FileWant::kAny) ok = look(true) == kOpen;
    ok = ok && flush();
    if (ok && in_place_ && plain_) ok = ::ftruncate(fd_, static_cast<off_t>(written_)) == 0 || fail();
    // (The data on disk before the rename, or a crash could leave an empty
    // file where the original was.)
    if (ok && plain_) ok = ::fsync(fd_) == 0 || fail();
    struct stat mine{};
    const bool stated = ok && ::fstat(fd_, &mine) == 0;
    const int e = errno;
    if (::close(fd_) != 0 && ok) ok = fail();
    else errno = e;
    fd_ = -1;
    if (!in_place_) {
        ok = ok && take_place();
        if (!ok) ::unlink(tmp_.c_str());
        tmp_.clear();
    }
    if (!ok) return false;
    // (Its time, as the system settled it; not another program's that has
    // written there already: the next save would take that for this one's.)
    struct stat now{};
    const bool there = ::stat(path_.c_str(), &now) == 0;
#if defined(_WIN32)
    modified_ = there ? mtime_ns(now) : stated ? mtime_ns(mine) : 0;
#else
    modified_ = there && stated && now.st_dev == mine.st_dev && now.st_ino == mine.st_ino && now.st_size == mine.st_size ? mtime_ns(now) : stated ? mtime_ns(mine) : 0;
#endif
    if (in_place_) return true;
    // (The rename itself made durable: not worth failing the save for.)
    if (const int dfd = ::open(parent_dir(path_).c_str(), O_RDONLY | O_CLOEXEC); dfd >= 0) {
        (void)::fsync(dfd);
        ::close(dfd);
    }
    return true;
}

void SafeWrite::abort() {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    if (!tmp_.empty()) {
        ::unlink(tmp_.c_str());
        tmp_.clear();
    }
    buf_.clear();
}

int safe_write(std::string_view path, std::string_view data, std::string* err, unsigned flags) {
    SafeWrite w;
    const int got = w.begin(path, flags);
    if (got == SafeWrite::kOpen && w.add(data) && w.commit()) return SafeWrite::kOpen;
    if (err) *err = w.why();
    return got == SafeWrite::kReadOnly ? SafeWrite::kReadOnly : SafeWrite::kFailed;
}

}  // namespace blit

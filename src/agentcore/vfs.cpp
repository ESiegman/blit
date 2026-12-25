#include "vfs.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/statfs.h>
#elif defined(__APPLE__)
#include <sys/mount.h>
#include <sys/param.h>
#endif

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

#include "uri.hpp"
#include "utf16.hpp"

namespace blit {

i64 mtime_ns(const struct stat& st) {
#if defined(__APPLE__)
    return static_cast<i64>(st.st_mtimespec.tv_sec) * 1'000'000'000 + st.st_mtimespec.tv_nsec;
#else
    return static_cast<i64>(st.st_mtim.tv_sec) * 1'000'000'000 + st.st_mtim.tv_nsec;
#endif
}

namespace {

// A read that ended (0 bytes) at `got`, short of the size its file had:
// whether that is a failure. Not if the file has become that short since;
// nor if it never was as long as it says: /sys gives each file a page and
// no blocks.
bool cut_short(int fd, u64 got) {
    struct stat st{};
    if (::fstat(fd, &st) != 0) return true;
#if defined(_WIN32)
    return static_cast<u64>(st.st_size) > got;
#else
    return static_cast<u64>(st.st_size) > got && st.st_blocks > 0;
#endif
}

// A file that says it holds nothing may hold something all the same (/proc's,
// made as they are read): read from `from` to its end, no more than `most`
// bytes. False when it could not be read; *over: there is more. (Read without
// waiting: one with nothing to say now, /proc/kmsg, has ended.)
constexpr u64 kUnsizedMost = 64u << 20;
bool read_unsized(int fd, u64 from, u64 most, std::string* out, bool* over) {
    out->clear();
    *over = false;
    char buf[16384];
    for (;;) {
        const ssize_t k = ::pread(fd, buf, sizeof buf, static_cast<off_t>(from + out->size()));
        if (k < 0 && errno == EINTR) continue;
        if (k < 0 && !would_block(errno)) return out->clear(), false;
        if (k <= 0) return true;
        const size_t n = std::min(static_cast<size_t>(k), static_cast<size_t>(most - out->size()));
        out->append(buf, n);
        if (n < static_cast<size_t>(k)) return *over = true;
    }
}

}  // namespace

u8 read_whole(const std::string& path, u64 most, std::string* out, i64* modified, bool text_only) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);  // (never waiting for a named pipe's other end: it is refused below)
    if (fd < 0) return errno == ENOENT ? kReadNone : kReadFailed;
    struct stat st{};
    if (::fstat(fd, &st) != 0) {
        ::close(fd);
        return kReadFailed;
    }
    if (!S_ISREG(st.st_mode) || static_cast<u64>(st.st_size) > most) {
        const bool file = S_ISREG(st.st_mode);
        ::close(fd);
        return file ? kReadTooBig : kReadNotFile;
    }
    *modified = mtime_ns(st);
    if (st.st_size == 0) {
        bool over = false;
        const bool read = read_unsized(fd, 0, std::min(most, kUnsizedMost), out, &over);
        ::close(fd);
        if (!read || over) return out->clear(), read ? kReadTooBig : kReadFailed;
        if (text_only && !out->empty() && std::memchr(out->data(), 0, std::min<size_t>(out->size(), 8192))) return out->clear(), kReadNotFile;
        return kReadOk;
    }
    size_t got = 0;
    bool binary = false, failed = false;
    out->resize_and_overwrite(static_cast<size_t>(st.st_size), [&](char* p, size_t n) {
        constexpr size_t kFirst = 8192;
        while (got < n) {
            const ssize_t k = ::read(fd, p + got, (text_only && got < kFirst ? std::min(n, kFirst) : n) - got);
            if (k > 0) got += static_cast<size_t>(k);
            else if (k < 0 && errno == EINTR) continue;
            else {
                failed = k < 0 || cut_short(fd, got);
                break;
            }
            if (text_only && got <= kFirst && (got == n || got == kFirst) && std::memchr(p, 0, got) && !utf16_bom({p, got})) {
                binary = true;
                break;
            }
        }
        return binary || failed ? 0 : got;  // (never a part of it for the whole)
    });
    ::close(fd);
    return binary ? kReadNotFile : failed ? kReadFailed : kReadOk;
}

u8 read_part(const std::string& path, u64 offset, u64 length, std::string* out, u64* size, i64* modified, u64 most) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);  // (never waiting for a named pipe's other end: it is refused below)
    if (fd < 0) return errno == ENOENT ? kReadNone : kReadFailed;
    struct stat st{};
    const bool stated = ::fstat(fd, &st) == 0;
    if (!stated || !S_ISREG(st.st_mode)) {
        ::close(fd);
        return stated ? kReadNotFile : kReadFailed;
    }
    *size = static_cast<u64>(st.st_size);
    *modified = mtime_ns(st);
    if (*size == 0) {  // (its size is what there is to read: all of it read to know, and the part asked for kept)
        bool over = false;
        const bool read = read_unsized(fd, 0, kUnsizedMost, out, &over);
        ::close(fd);
        if (!read || over) return out->clear(), read ? kReadTooBig : kReadFailed;
        *size = out->size();
        const u64 n = offset < *size ? std::min(length, *size - offset) : 0;
        if (n > most) return out->clear(), kReadTooBig;
        out->erase(0, static_cast<size_t>(std::min(offset, *size)));
        out->resize(static_cast<size_t>(n));
        return kReadOk;
    }
    const u64 n = offset < *size ? std::min(length, *size - offset) : 0;
    if (n > most) {
        ::close(fd);
        return kReadTooBig;
    }
    size_t got = 0;
    bool failed = false;
    out->resize_and_overwrite(static_cast<size_t>(n), [&](char* p, size_t want) {
        while (got < want) {
            const ssize_t k = ::pread(fd, p + got, want - got, static_cast<off_t>(offset + got));
            if (k > 0) got += static_cast<size_t>(k);
            else if (k < 0 && errno == EINTR) continue;
            else {
                failed = k < 0 || cut_short(fd, offset + got);
                break;
            }
        }
        return failed ? 0 : got;
    });
    ::close(fd);
    return failed ? kReadFailed : kReadOk;
}

int make_dirs(const std::string& path, bool parents, mode_t mode, mode_t parent_mode) {
    if (parents)
        for (size_t at = 1; (at = path.find('/', at)) != std::string::npos; ++at) ::mkdir(path.substr(0, at).c_str(), parent_mode);
    if (::mkdir(path.c_str(), mode) == 0 || (parents && errno == EEXIST)) return 0;
    return errno;
}

std::string dir_of(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    if (slash == std::string::npos) return ".";
    return slash == 0 ? "/" : path.substr(0, slash);
}

bool network_fs([[maybe_unused]] const std::string& dir) {
#if defined(__linux__)
    struct statfs s;
    if (::statfs(dir.c_str(), &s) != 0) return false;
    switch (static_cast<unsigned>(s.f_type)) {
        case 0x6969u:      // NFS
        case 0x517Bu:      // SMB
        case 0xFF534D42u:  // CIFS
        case 0xFE534D42u:  // SMB2
        case 0x65735546u:  // FUSE: sshfs and the like
        case 0x01021997u:  // 9p: a VM's shared folder, WSL's Windows drives
        case 0x6B414653u:  // AFS
        case 0x564Cu:      // NCP
        case 0x73757245u:  // Coda
        case 0x47504653u:  // GPFS
        case 0x00C36400u:  // Ceph
        case 0x0BD00BD0u:  // Lustre
        case 0x786F4256u:  // VirtualBox's shared folders
            return true;
        default:
            return false;
    }
#elif defined(__APPLE__)
    // (What the system does not call local: SMB, NFS, AFP, WebDAV. And
    // FUSE's, some of which say they are.)
    struct statfs s;
    if (::statfs(dir.c_str(), &s) != 0) return false;
    return !(s.f_flags & MNT_LOCAL) || std::strstr(s.f_fstypename, "fuse");
#else
    return false;
#endif
}

u64 fs_signature(const std::string& path, bool file) {
    u64 h = 0xcbf29ce484222325ull;
    auto mix = [&](const void* p, size_t n) {
        for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const unsigned char*>(p)[i]) * 0x100000001b3ull;
    };
    auto stamp = [&](const struct stat& st) {
        const i64 t = mtime_ns(st);
        mix(&t, sizeof t);
        mix(&st.st_size, sizeof st.st_size);
        mix(&st.st_mode, sizeof st.st_mode);
        mix(&st.st_ino, sizeof st.st_ino);
    };
    struct stat st;
    if (file) {
        if (::stat(path.c_str(), &st) != 0) return 0;
        stamp(st);
        return h | 1;
    }
    DIR* d = ::opendir(path.c_str());
    if (!d) return 0;
    std::vector<std::string> names;
    while (const dirent* e = ::readdir(d))
        if (std::strcmp(e->d_name, ".") != 0 && std::strcmp(e->d_name, "..") != 0) names.emplace_back(e->d_name);
    ::closedir(d);
    std::ranges::sort(names);
    for (const std::string& n : names) {
        mix(n.data(), n.size() + 1);
        if (::lstat((path + "/" + n).c_str(), &st) == 0) stamp(st);
    }
    return h | 1;
}

namespace {

// (A link is there even when what it leads to is not: nothing is moved over it.)
bool taken(const std::string& path) {
    struct stat st;
    return ::lstat(path.c_str(), &st) == 0;
}

}  // namespace

int trash_into(const TrashBin& bin, const std::string& path, const std::string& noted, bool plain, std::string* into) {
    make_dirs(bin.files, true, 0700);
    if (!bin.info.empty()) make_dirs(bin.info, true, 0700);
    const std::string leaf = path.substr(path.find_last_of('/') + 1);
    const size_t dot = plain ? std::string::npos : leaf.rfind('.');
    const std::string stem = dot == std::string::npos || dot == 0 ? leaf : leaf.substr(0, dot);
    const std::string ext = dot == std::string::npos || dot == 0 ? "" : leaf.substr(dot);
    // A name not taken in the trash: neither in files/ nor in info/, whose
    // NAME.trashinfo is made first, as the desktop's own trash does, to keep
    // the name.
    std::string name = leaf, note;
    int fd = -1;
    for (int n = 2;; ++n) {
        if (!taken(bin.files + "/" + name)) {
            if (errno == EPERM || errno == EACCES) return errno;  // (it does not say what it holds: nothing there is written over)
            if (bin.info.empty()) break;
            note = bin.info + "/" + name + ".trashinfo";
            fd = ::open(note.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
            if (fd >= 0 || errno != EEXIST) break;
        }
        if (n >= 10000) break;
        name = stem + " " + std::to_string(n) + ext;
    }
    if (fd >= 0) {  // (what the desktop needs to offer "restore")
        char when[32];
        const std::time_t now = std::time(nullptr);
        struct tm t;
        ::localtime_r(&now, &t);
        std::strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S", &t);
        const std::string text = "[Trash Info]\nPath=" + percent_encoded(noted, kUriPath) + "\nDeletionDate=" + when + "\n";
        [[maybe_unused]] const ssize_t put = ::write(fd, text.data(), text.size());
        ::close(fd);
    }
    if (::rename(path.c_str(), (bin.files + "/" + name).c_str()) == 0) {
        if (into) *into = bin.files + "/" + name;
        return 0;
    }
    const int why = errno;
    if (fd >= 0) ::unlink(note.c_str());
    return why;
}

#if !defined(_WIN32)  // (its Recycle Bin: src/agent/windows/machine.cpp)
namespace {

// A folder of this user's own at `path`, made if there is nothing there:
// 0, or why not (errno's). A link is not one, wherever it leads, nor is
// another user's folder.
int own_folder(const std::string& path) {
    if (::mkdir(path.c_str(), 0700) != 0 && errno != EEXIST) return errno;
    struct stat st{};
    if (::lstat(path.c_str(), &st) != 0) return errno;
    return !S_ISDIR(st.st_mode) ? ENOTDIR : st.st_uid != ::geteuid() ? EACCES : 0;
}

}  // namespace

int trash_on_volume(const std::string& top, const std::string& path, bool plain, std::string* volume, std::string* into) {
    const std::string vol = top + "/.Trash-" + std::to_string(::getuid());
    if (volume) *volume = vol;
    // (Its top can be a folder everyone writes in: a trash there is used
    // only if it is this user's.)
    for (const char* in : {"", "/files", "/info"})
        if (const int why = own_folder(vol + in); why != 0) return why;
    return trash_into({vol + "/files", vol + "/info"}, path, path.substr(std::min(path.size(), top.size() + 1)), plain, into);
}

namespace {

// The trash of the file system `path` is on, at its top (/tmp's tmpfs, a
// USB stick, a second disk): what cannot be moved into the home folder's.
int trash_beside(const std::string& path, bool plain, std::string* volume, std::string* into) {
    struct stat at{}, up{};
    if (::lstat(path.c_str(), &at) != 0) return errno;
    std::string top = path.substr(0, path.find_last_of('/'));
    while (!top.empty()) {
        const std::string parent = top.substr(0, top.find_last_of('/'));
        if (::stat(parent.empty() ? "/" : parent.c_str(), &up) != 0 || up.st_dev != at.st_dev) break;
        top = parent;
    }
    return trash_on_volume(top, path, plain, volume, into);
}

// `why` as it is, unless the home folder's trash is on another file system:
// then what came of the one there.
int or_beside(int why, const std::string& path, bool plain, std::string* volume, int* volume_why, std::string* into) {
    if (why != EXDEV) return why;
    std::string vol;
    const int vwhy = trash_beside(path, plain, &vol, into);
    if (vwhy == 0) return 0;
    if (volume) *volume = vol;
    if (volume_why) *volume_why = vwhy;
    return why;
}

}  // namespace

int trash_mac(const std::string& home, const std::string& path, bool plain, std::string* volume, int* volume_why, std::string* into) {
    const int why = trash_into({home + "/.Trash", ""}, path, path, plain, into);
    if (why == EPERM || why == EACCES) return trash_freedesktop(path, plain, volume, volume_why, into);
    return or_beside(why, path, plain, volume, volume_why, into);
}

int trash_freedesktop(const std::string& path, bool plain, std::string* volume, int* volume_why, std::string* into) {
    const char* data = std::getenv("XDG_DATA_HOME");
    const char* home = std::getenv("HOME");
    const std::string base = (data && *data ? std::string(data) : std::string(home ? home : "") + "/.local/share") + "/Trash";
    return or_beside(trash_into({base + "/files", base + "/info"}, path, path, plain, into), path, plain, volume, volume_why, into);
}

int trash_take_back(const std::string& into, const std::string& path) {
    struct stat st;
    if (::lstat(path.c_str(), &st) == 0) return EEXIST;
    if (::lstat(into.c_str(), &st) != 0) return errno;
    if (::rename(into.c_str(), path.c_str()) != 0) return errno;
    const size_t slash = into.find_last_of('/');
    if (slash != std::string::npos && slash >= 6 && into.compare(slash - 6, 6, "/files") == 0)  // (a freedesktop trash: its note let go)
        ::unlink((into.substr(0, slash - 5) + "info/" + into.substr(slash + 1) + ".trashinfo").c_str());
    return 0;
}
#endif

}  // namespace blit

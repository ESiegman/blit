#include "confine.hpp"

#if !defined(_WIN32)

#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <fcntl.h>
#include <unistd.h>

#if defined(__linux__)
#include <dirent.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#endif

#include "common.hpp"

namespace blit {

namespace {

// The folder without links, as the system names it.
std::string real(const std::string& path) {
    char buf[PATH_MAX];
    return ::realpath(path.c_str(), buf) ? std::string(buf) : path;
}

#if defined(__linux__)

// Landlock, by its system calls (linux/landlock.h, which an older system's
// headers lack, or have less of).
constexpr long kCreate = 444, kAdd = 445, kRestrict = 446;
struct Ruleset {
    u64 fs = 0;
};
struct __attribute__((packed)) PathRule {
    u64 allowed = 0;
    i32 fd = -1;
};
constexpr u64 kWriteFile = 1u << 1, kRemoveDir = 1u << 4, kRemoveFile = 1u << 5, kMake = 0x7Fu << 6, kRefer = 1u << 13, kTruncate = 1u << 14;

bool allow(int rules, const std::string& path, u64 what) {
    const int fd = ::open(path.c_str(), O_PATH | O_CLOEXEC);
    if (fd < 0) return false;
    PathRule r;
    r.allowed = what;
    r.fd = fd;
    const bool ok = ::syscall(kAdd, rules, 1, &r, 0) == 0;
    ::close(fd);
    return ok;
}

// What a graphics card's driver and a terminal are written to through, and
// what is written to nowhere. (Not the rest of /dev: a serial port is a board.)
constexpr const char* kDevices[] = {"/dev/null", "/dev/zero", "/dev/full", "/dev/random", "/dev/urandom", "/dev/tty", "/dev/ptmx", "/dev/kfd"};
constexpr const char* kDeviceFolders[] = {"/dev/pts", "/dev/shm", "/dev/dri"};

// Landlock has no say in a file's mode, owner, times or attributes: those
// calls do nothing, and say they did (unless they are let). Nor in
// truncate(), before its third version (Linux 6.2): refused then. Nor in the
// network, but for TCP's ports: offline, no socket is made but this
// machine's own kind (and no io_uring, which makes them by itself).
bool filter_calls(bool truncates, const ConfineAlso& also) {
#if defined(__x86_64__)
    constexpr u32 kThis = AUDIT_ARCH_X86_64;
#elif defined(__aarch64__)
    constexpr u32 kThis = AUDIT_ARCH_AARCH64;
#else
    constexpr u32 kThis = 0;
#endif
    std::vector<sock_filter> f;
    f.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, arch)));
    f.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, kThis, 1, 0));  // (another's calls, a 32-bit program's, have other numbers)
    f.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW));
    f.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, nr)));
    if (!also.modes) for (const long call : {
#ifdef __NR_chmod
             long{__NR_chmod}, long{__NR_chown}, long{__NR_lchown}, long{__NR_utime}, long{__NR_utimes}, long{__NR_futimesat},
#endif
             long{__NR_fchmod}, long{__NR_fchmodat}, long{452} /* fchmodat2 */, long{__NR_fchown}, long{__NR_fchownat}, long{__NR_utimensat}, long{__NR_setxattr},
             long{__NR_lsetxattr}, long{__NR_fsetxattr}, long{__NR_removexattr}, long{__NR_lremovexattr}, long{__NR_fremovexattr}}) {
        f.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, static_cast<u32>(call), 0, 1));
        f.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO));
    }
    if (!truncates) {
        f.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, static_cast<u32>(__NR_truncate), 0, 1));
        f.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EACCES));
    }
    if (also.offline) {
        f.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 425 /* io_uring_setup */, 0, 1));
        f.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | ENOSYS));
        f.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, static_cast<u32>(__NR_socket), 0, 5));
        f.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, args)));  // (its family: the low half of the first, on these processors)
        f.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_UNIX, 2, 0));
        f.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_NETLINK, 1, 0));
        f.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EACCES));
        f.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW));
    }
    f.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW));
    const sock_fprog prog{static_cast<unsigned short>(f.size()), f.data()};
    return ::prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog, 0, 0) == 0;
}

bool confine(const std::vector<std::string>& folders, const ConfineAlso& also, std::string* why) {
    const long version = ::syscall(kCreate, nullptr, 0, 1);
    if (version < 1) return *why = "this system cannot keep a program from changing files (it needs Linux 5.13 or later, with Landlock)", false;
    Ruleset all;
    all.fs = kWriteFile | kRemoveDir | kRemoveFile | kMake | (version >= 2 ? kRefer : 0) | (version >= 3 ? kTruncate : 0);
    const int rules = static_cast<int>(::syscall(kCreate, &all, sizeof all, 0));
    if (rules < 0) return *why = std::string("Landlock: ") + std::strerror(errno), false;
    for (const std::string& f : folders)
        if (!allow(rules, f, all.fs)) return *why = f + ": " + std::strerror(errno), ::close(rules), false;
    const u64 file = all.fs & (kWriteFile | kTruncate);
    for (const char* d : kDevices) (void)allow(rules, d, file);  // (those there are)
    for (const char* d : kDeviceFolders) (void)allow(rules, d, all.fs);
    if (DIR* dev = ::opendir("/dev")) {
        while (const dirent* e = ::readdir(dev))
            if (std::strncmp(e->d_name, "nvidia", 6) == 0) (void)allow(rules, std::string("/dev/") + e->d_name, file);
        ::closedir(dev);
    }
    const bool ok = ::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == 0 && ::syscall(kRestrict, rules, 0) == 0 && filter_calls(version >= 3, also);
    if (!ok) *why = std::string("Landlock: ") + std::strerror(errno);
    ::close(rules);
    return ok;
}

#endif

}  // namespace

std::vector<std::string> confined_argv([[maybe_unused]] const std::string& blit, const std::vector<std::string>& folders, const std::vector<std::string>& argv,
                                       [[maybe_unused]] const std::vector<std::string>& temporary, ConfineAlso also) {
    std::vector<std::string> out;
#if defined(__APPLE__)
    auto quoted = [](const std::string& s) {
        std::string q = "\"";
        for (const char c : s) {
            if (c == '"' || c == '\\') q += '\\';
            q += c;
        }
        return q + "\"";
    };
    std::string profile =
        "(version 1)(allow default)(deny file-write*)(allow file-write* (literal \"/dev/null\") (literal \"/dev/zero\") (literal \"/dev/tty\") (literal \"/dev/ptmx\")"
        " (literal \"/dev/dtracehelper\") (regex #\"^/dev/ttys[0-9]+$\")";
    for (const std::string& f : folders) profile += " (subpath " + quoted(real(f)) + ")";
    char system[PATH_MAX];
    if (const size_t n = temporary.empty() ? 0 : ::confstr(_CS_DARWIN_USER_TEMP_DIR, system, sizeof system); n > 0 && n <= sizeof system)
        for (const std::string& t : temporary)
            if (!t.empty()) profile += " (prefix " + quoted(real(system) + "/" + t) + ")";
    profile += ")";
    if (also.offline) {
        // (A rule after another is the one that counts. USB's, by the classes
        // a program opens a device through.)
        profile += "(deny network*)(allow network-bind network-inbound (local ip))(allow network-outbound (remote ip \"localhost:*\"))"
                   "(deny iokit-open (iokit-user-client-class \"IOUSBDeviceUserClientV2\" \"IOUSBInterfaceUserClientV3\" \"AppleUSBHostDeviceUserClient\" \"AppleUSBHostInterfaceUserClient\" \"IOHIDLibUserClient\"))";
        for (const std::string& f : folders) profile += "(allow network-bind network-inbound network-outbound (subpath " + quoted(real(f)) + "))";
    }
    out = {"/usr/bin/sandbox-exec", "-p", profile};
#else
    out = {blit, "--confined"};
    if (also.offline) out.emplace_back("offline");
    if (also.modes) out.emplace_back("modes");
    for (const std::string& f : folders) out.push_back(real(f));
    out.push_back("--");
#endif
    out.insert(out.end(), argv.begin(), argv.end());
    return out;
}

int confined_main([[maybe_unused]] int argc, [[maybe_unused]] char** argv) {
#if defined(__linux__)
    std::vector<std::string> folders;
    ConfineAlso also;
    int i = 2;
    // (A folder's path is a whole one, so neither word is one.)
    for (; i < argc && argv[i][0] != '/' && argv[i][0] != '-'; ++i) (std::strcmp(argv[i], "offline") == 0 ? also.offline : also.modes) = true;
    for (; i < argc && std::strcmp(argv[i], "--") != 0; ++i) folders.emplace_back(argv[i]);
    if (i + 1 >= argc) return std::fprintf(stderr, "blit --confined [offline] [modes] FOLDER... -- PROGRAM ARGS...\n"), 2;
    std::string why;
    if (!confine(folders, also, &why)) return std::fprintf(stderr, "%s\n", why.c_str()), 126;
    ::execvp(argv[i + 1], argv + i + 1);
    std::perror(argv[i + 1]);
    return 127;
#else
    std::fprintf(stderr, "blit --confined is for Linux\n");
    return 2;
#endif
}

}  // namespace blit

#endif

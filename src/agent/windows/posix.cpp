// The Windows agent's files, folders, sockets and waiting, under the names
// posix.hpp gives them: each a call or two of Windows's.
#include "native.hpp"

#include <afunix.h>
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#include <objbase.h>
#include <sys/types.h>
#include <winioctl.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace blit::win {

std::wstring wide(std::string_view s) {
    std::wstring out(s.size(), L'\0');  // (never more units than bytes)
    out.resize(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), static_cast<int>(out.size()))));
    return out;
}

std::string narrow(std::wstring_view s) {
    std::string out(s.size() * 3, '\0');
    out.resize(static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), static_cast<int>(out.size()), nullptr, nullptr)));
    return out;
}

namespace {

bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

std::wstring registry_text(HKEY root, const wchar_t* key, const wchar_t* name) {
    wchar_t buf[MAX_PATH];
    DWORD n = sizeof buf;
    return RegGetValueW(root, key, name, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, buf, &n) == ERROR_SUCCESS ? buf : L"";
}

bool there(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

std::wstring variable(const wchar_t* name) {
    std::wstring v(32768, L'\0');
    v.resize(GetEnvironmentVariableW(name, v.data(), static_cast<DWORD>(v.size())));
    return v;
}

}  // namespace

const std::wstring& git_folder() {
    static const std::wstring found = [] {
        std::vector<std::wstring> at;
        for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) at.push_back(registry_text(root, L"SOFTWARE\\GitForWindows", L"InstallPath"));
        // (One that is unpacked, not installed: the git.exe of the PATH, in its cmd, bin or mingw64\bin.)
        wchar_t git[MAX_PATH];
        if (SearchPathW(nullptr, L"git.exe", nullptr, MAX_PATH, git, nullptr)) {
            std::wstring p = git;
            for (int up = 0; up < 3; ++up) {
                const size_t cut = p.rfind(L'\\');
                if (cut == std::wstring::npos) break;
                p.resize(cut);
                at.push_back(p);
            }
        }
        at.push_back(variable(L"ProgramFiles") + L"\\Git");
        at.push_back(variable(L"LOCALAPPDATA") + L"\\Programs\\Git");
        at.push_back(variable(L"SystemDrive") + L"\\msys64");  // (MSYS2's, which Git's is made from)
        for (std::wstring& p : at) {
            while (p.ends_with(L'\\')) p.pop_back();
            if (!p.empty() && there(p + L"\\usr\\bin\\sh.exe")) return p;
        }
        return std::wstring();
    }();
    return found;
}

std::wstring native_path(std::string_view path) {
    std::string p(path);
    std::ranges::replace(p, '\\', '/');
    if (p == "/") return {};
    if (p.starts_with("//?/") || p.starts_with("//./")) p.erase(0, 4);
    auto drive = [](std::string_view s) { return s.size() >= 2 && letter(s[0]) && s[1] == ':' && (s.size() == 2 || s[2] == '/'); };
    if (p.starts_with('/') && drive(std::string_view(p).substr(1))) p.erase(0, 1);
    std::wstring w;
    if (drive(p)) {
        if (p.size() == 2) p += '/';
        w = wide(p);
    } else if (p == "/dev/null") {
        return L"NUL";
    } else if (p.starts_with('/') && !p.starts_with("//")) {
        if (p.size() >= 2 && letter(p[1]) && (p.size() == 2 || p[2] == '/')) {  // (/c/x)
            w = wide(std::string(1, p[1]) + ":" + (p.size() == 2 ? "/" : p.substr(2)));
        } else if (p == "/tmp" || p.starts_with("/tmp/")) {
            wchar_t tmp[MAX_PATH];
            const DWORD n = GetTempPathW(MAX_PATH, tmp);
            w = std::wstring(tmp, n) + wide(p.size() > 5 ? p.substr(5) : "");
        } else {
            w = git_folder() + wide(p.starts_with("/bin/") ? "/usr" + p : p);
        }
    } else {
        w = wide(p);
    }
    std::ranges::replace(w, L'/', L'\\');
    // (Windows takes no more than 260 characters but behind \\?\, where it
    // takes the path to the letter: whole, with no "." or ".." in it.)
    if (w.size() < 240) return w;
    std::wstring whole(32768, L'\0');
    whole.resize(GetFullPathNameW(w.c_str(), static_cast<DWORD>(whole.size()), whole.data(), nullptr));
    if (whole.empty()) return w;
    return whole.starts_with(L"\\\\") ? L"\\\\?\\UNC" + whole.substr(1) : L"\\\\?\\" + whole;
}

std::string posix_path(std::wstring_view path) {
    if (path.starts_with(L"\\\\?\\UNC\\")) return "/" + posix_path(path.substr(7));
    if (path.starts_with(L"\\\\?\\")) path.remove_prefix(4);
    std::string p = narrow(path);
    std::ranges::replace(p, '\\', '/');
    if (p.size() >= 2 && letter(p[0]) && p[1] == ':') {
        p[0] = static_cast<char>(p[0] & ~0x20);
        return "/" + p;
    }
    return p;
}

std::string native_word(std::string_view word) {
    std::string out;
    out.reserve(word.size());
    for (size_t i = 0; i < word.size(); ++i) {
        const bool path = word[i] == '/' && i + 2 < word.size() && word[i + 1] >= 'A' && word[i + 1] <= 'Z' && word[i + 2] == ':' &&
                          (i + 3 == word.size() || !(letter(word[i + 3]) || (word[i + 3] >= '0' && word[i + 3] <= '9'))) && (i == 0 || word[i - 1] != '/');
        if (!path) out += word[i];
    }
    return out;
}

std::string native_script(std::string_view script) {
    std::string out;
    while (!script.empty()) {
        // (Not a login shell's: its files would put Git's own link.exe and
        // find.exe before Visual Studio's and Windows's, which the PATH this
        // agent gives has in order.)
        const size_t login = script.find(" -lc "), path = script.find("export PATH=");
        const size_t at = std::min(login, path);
        out += native_word(script.substr(0, at));
        if (at == std::string_view::npos) break;
        script.remove_prefix(at);
        if (at == login) {
            out += " -c ";
            script.remove_prefix(5);
            continue;
        }
        // (sh's own PATH has a colon between its folders: /c/tools, not C:/tools.)
        const std::string_view paths = script.substr(0, script.find(';'));
        for (size_t i = 0; i < paths.size(); ++i) {
            if (paths[i] == '/' && i + 2 < paths.size() && paths[i + 1] >= 'A' && paths[i + 1] <= 'Z' && paths[i + 2] == ':') {
                out += '/';
                out += static_cast<char>(paths[i + 1] - 'A' + 'a');
                i += 2;
            } else {
                out += paths[i];
            }
        }
        script.remove_prefix(paths.size());
    }
    return out;
}

int error_number(DWORD error) {
    switch (error) {
        case ERROR_SUCCESS: return 0;
        case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: case ERROR_INVALID_DRIVE: case ERROR_BAD_NETPATH: case ERROR_BAD_NET_NAME:
        case ERROR_INVALID_NAME: case ERROR_NOT_READY: return ENOENT;
        case ERROR_ACCESS_DENIED: case ERROR_WRITE_PROTECT: case ERROR_PRIVILEGE_NOT_HELD: return EACCES;
        case ERROR_SHARING_VIOLATION: case ERROR_LOCK_VIOLATION: case ERROR_USER_MAPPED_FILE: case ERROR_BUSY: return EBUSY;
        case ERROR_ALREADY_EXISTS: case ERROR_FILE_EXISTS: return EEXIST;
        case ERROR_DIR_NOT_EMPTY: return ENOTEMPTY;
        case ERROR_DIRECTORY: return ENOTDIR;
        case ERROR_NOT_SAME_DEVICE: return EXDEV;
        case ERROR_DISK_FULL: case ERROR_HANDLE_DISK_FULL: return ENOSPC;
        case ERROR_NOT_ENOUGH_MEMORY: case ERROR_OUTOFMEMORY: return ENOMEM;
        case ERROR_TOO_MANY_OPEN_FILES: return EMFILE;
        case ERROR_BROKEN_PIPE: case ERROR_NO_DATA: return EPIPE;
        case ERROR_FILENAME_EXCED_RANGE: return ENAMETOOLONG;
        case ERROR_BAD_EXE_FORMAT: return ENOEXEC;
        case WSAEWOULDBLOCK: return EAGAIN;
        case WSAEINPROGRESS: return EINPROGRESS;
        case WSAECONNREFUSED: return ECONNREFUSED;
        case WSAECONNRESET: case WSAECONNABORTED: return ECONNRESET;
        case WSAETIMEDOUT: return ETIMEDOUT;
        case WSAEADDRINUSE: return EADDRINUSE;
        case WSAEACCES: return EACCES;
        case WSAEADDRNOTAVAIL: return EADDRNOTAVAIL;
        case WSAEAFNOSUPPORT: return EAFNOSUPPORT;
        case WSAENETUNREACH: return ENETUNREACH;
        case WSAEHOSTUNREACH: return EHOSTUNREACH;
        case WSAENOTCONN: return ENOTCONN;
        case WSAEINTR: return EINTR;
        default: return EIO;
    }
}

}  // namespace blit::win

using namespace blit::win;

namespace {

int failed(DWORD e = GetLastError()) { return errno = error_number(e), -1; }
int socket_failed() { return failed(static_cast<DWORD>(WSAGetLastError())); }

// ---------------------------------------------------------------- descriptors

struct Open {
    HANDLE file = INVALID_HANDLE_VALUE;
    SOCKET sock = INVALID_SOCKET;
    bool waits = true;  // (a socket's: not O_NONBLOCK)
};
std::mutex open_mu;
std::map<int, Open> opened;
int next_fd = 16;

int new_fd(Open o) {
    std::lock_guard lock(open_mu);
    // (Numbers go round, so that one just closed is not another's at once.)
    do next_fd = next_fd >= 1 << 20 ? 16 : next_fd + 1;
    while (opened.contains(next_fd));
    opened[next_fd] = o;
    return next_fd;
}

void wsa_begin() {
    static const bool done = [] {
        WSADATA d;
        return WSAStartup(MAKEWORD(2, 2), &d) == 0;
    }();
    (void)done;
}

// Two sockets connected to one another: over 127.0.0.1, as Windows has no
// socketpair. Whoever else might connect first is not taken for the other end.
bool socket_pair(SOCKET out[2]) {
    wsa_begin();
    for (int tries = 0; tries < 10; ++tries) {
        const SOCKET l = WSASocketW(AF_INET, SOCK_STREAM, 0, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
        const SOCKET a = WSASocketW(AF_INET, SOCK_STREAM, 0, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
        SOCKET b = INVALID_SOCKET;
        sockaddr_in at{}, mine{}, from{};
        at.sin_family = AF_INET;
        at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int n = sizeof at, m = sizeof mine, k = sizeof from;
        const bool ok = bind(l, reinterpret_cast<sockaddr*>(&at), sizeof at) == 0 && listen(l, 1) == 0 && getsockname(l, reinterpret_cast<sockaddr*>(&at), &n) == 0 &&
                        connect(a, reinterpret_cast<sockaddr*>(&at), sizeof at) == 0 && getsockname(a, reinterpret_cast<sockaddr*>(&mine), &m) == 0 &&
                        (b = accept(l, reinterpret_cast<sockaddr*>(&from), &k)) != INVALID_SOCKET && from.sin_port == mine.sin_port && from.sin_addr.s_addr == mine.sin_addr.s_addr;
        closesocket(l);
        if (ok) {
            const BOOL one = TRUE;
            for (const SOCKET s : {a, b}) {
                setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof one);
                SetHandleInformation(reinterpret_cast<HANDLE>(s), HANDLE_FLAG_INHERIT, 0);
            }
            out[0] = a, out[1] = b;
            return true;
        }
        const int e = WSAGetLastError();
        closesocket(a);
        if (b != INVALID_SOCKET) closesocket(b);
        WSASetLastError(e);
    }
    return false;
}

bool send_all(SOCKET s, const char* p, size_t n) {
    while (n > 0) {
        const int k = send(s, p, static_cast<int>(std::min<size_t>(n, 1u << 20)), 0);
        if (k <= 0) return false;
        p += k, n -= static_cast<size_t>(k);
    }
    return true;
}

// A pipe's reading thread, while it reads (adopt_pipes, no_more_comes).
struct Reader {
    std::mutex mu;
    HANDLE thread = nullptr, pipe = nullptr;
    bool over = false;
};
std::mutex readers_mu;
std::map<int, std::weak_ptr<Reader>> readers;

// The threads that carry a pair of pipes to the socket `s` and back.
void carry(SOCKET s, HANDLE from, HANDLE to, const std::shared_ptr<Reader>& reader, std::function<void()> written) {
    auto left = std::make_shared<std::atomic<int>>((from ? 1 : 0) + (to ? 1 : 0));
    auto done = [s, left] {
        if (--*left == 0) closesocket(s);
    };
    if (from) {
        HANDLE me = nullptr;
        std::thread t([=] {
            std::vector<char> buf(64u << 10);
            DWORD k = 0;
            // (Nothing read is not a pipe's end there: something wrote
            // nothing to it. A great many in a row are, Wine's.)
            for (int none = 0; none < 1000 && ReadFile(from, buf.data(), static_cast<DWORD>(buf.size()), &k, nullptr); none = k ? 0 : none + 1)
                if (k && !send_all(s, buf.data(), k)) break;
            {
                std::lock_guard lock(reader->mu);
                if (reader->thread) CloseHandle(reader->thread);
                reader->thread = reader->pipe = nullptr;
                reader->over = true;
                CloseHandle(from);
            }
            shutdown(s, SD_SEND);
            done();
        });
        {
            std::lock_guard lock(reader->mu);
            if (!reader->over && DuplicateHandle(GetCurrentProcess(), reinterpret_cast<HANDLE>(pthread_gethandle(t.native_handle())), GetCurrentProcess(), &me, 0, FALSE, DUPLICATE_SAME_ACCESS))
                reader->thread = me, reader->pipe = from;
        }
        t.detach();
    }
    if (to)
        std::thread([=] {
            std::vector<char> buf(64u << 10);
            for (int k; (k = recv(s, buf.data(), static_cast<int>(buf.size()), 0)) > 0;) {
                DWORD put = 0;
                bool ok = true;
                for (DWORD at = 0; ok && at < static_cast<DWORD>(k); at += put) ok = WriteFile(to, buf.data() + at, static_cast<DWORD>(k) - at, &put, nullptr);
                if (!ok) break;
            }
            CloseHandle(to);
            shutdown(s, SD_RECEIVE);
            if (written) written();
            done();
        }).detach();
}

// This process's own input and output (0, 1; and 2, for what says why it
// failed), each carried to a socket the first time it is asked for.
std::mutex stdio_mu;
std::condition_variable stdio_cv;
int stdio_writing = 0;
bool stdio_begun[3];  // (once each: one that was closed is not opened again)

void stdio_begin(int fd) {
    std::lock_guard begin(stdio_mu);
    if (std::exchange(stdio_begun[fd], true)) return;
    HANDLE h = GetStdHandle(fd == 0 ? STD_INPUT_HANDLE : fd == 1 ? STD_OUTPUT_HANDLE : STD_ERROR_HANDLE), mine = nullptr;
    DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &mine, 0, FALSE, DUPLICATE_SAME_ACCESS);
    SOCKET s[2];
    if (!mine || !socket_pair(s)) return;
    if (fd > 0) ++stdio_writing;
    carry(s[1], fd == 0 ? mine : nullptr, fd == 0 ? nullptr : mine, std::make_shared<Reader>(), [] {
        std::lock_guard lock(stdio_mu);
        --stdio_writing;
        stdio_cv.notify_all();
    });
    std::lock_guard lock(open_mu);
    opened[fd] = {.sock = s[0]};
}

// What was written to this process's output gone out (a few seconds, for a
// reader that has stopped).
void stdio_end() {
    for (const int fd : {1, 2}) {
        std::lock_guard lock(open_mu);
        if (const auto it = opened.find(fd); it != opened.end()) shutdown(it->second.sock, SD_SEND);
    }
    std::unique_lock lock(stdio_mu);
    stdio_cv.wait_for(lock, std::chrono::seconds(5), [] { return stdio_writing == 0; });
}

Open of(int fd) {
    if (fd >= 0 && fd <= 2) stdio_begin(fd);
    std::lock_guard lock(open_mu);
    const auto it = opened.find(fd);
    if (it == opened.end()) errno = EBADF;
    return it == opened.end() ? Open{} : it->second;
}

SOCKET sock_of(int fd) {
    const SOCKET s = of(fd).sock;
    if (s == INVALID_SOCKET) WSASetLastError(WSAENOTSOCK);
    return s;
}

long long unix_ns(const FILETIME& t) { return ((static_cast<long long>(t.dwHighDateTime) << 32 | t.dwLowDateTime) - 116444736000000000ll) * 100; }

struct Stat {  // (posix.hpp's blit_stat)
    unsigned long long dev, ino;
    unsigned mode, links, uid, gid;
    long long size;
    struct timespec time;
};

constexpr unsigned kFile = 0x8000, kFolder = 0x4000, kLink = 0xA000, kSocket = 0xC000;

unsigned mode_of(DWORD attributes, DWORD tag, bool follow) {
    unsigned m = attributes & FILE_ATTRIBUTE_READONLY && !(attributes & FILE_ATTRIBUTE_DIRECTORY) ? 0555 : 0755;
    if (attributes & FILE_ATTRIBUTE_REPARSE_POINT && !follow) {
        if (tag == IO_REPARSE_TAG_SYMLINK || tag == IO_REPARSE_TAG_MOUNT_POINT) return m | kLink;
        if (tag == IO_REPARSE_TAG_AF_UNIX) return m | kSocket;
    }
    return m | (attributes & FILE_ATTRIBUTE_DIRECTORY ? kFolder : kFile);
}

int stat_handle(HANDLE h, Stat* st, bool follow) {
    BY_HANDLE_FILE_INFORMATION i;
    if (!GetFileInformationByHandle(h, &i)) return failed();
    FILE_ATTRIBUTE_TAG_INFO tag{};
    if (i.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) GetFileInformationByHandleEx(h, FileAttributeTagInfo, &tag, sizeof tag);
    const long long t = unix_ns(i.ftLastWriteTime);
    *st = {.dev = i.dwVolumeSerialNumber,
           .ino = static_cast<unsigned long long>(i.nFileIndexHigh) << 32 | i.nFileIndexLow,
           .mode = mode_of(i.dwFileAttributes, tag.ReparseTag, follow),
           .links = i.nNumberOfLinks,
           .uid = 0,
           .gid = 0,
           .size = static_cast<long long>(i.nFileSizeHigh) << 32 | i.nFileSizeLow,
           .time = {.tv_sec = t / 1'000'000'000, .tv_nsec = static_cast<long>(t % 1'000'000'000)}};
    return 0;
}

int stat_path(const char* path, Stat* st, bool follow) {
    const std::wstring p = native_path(path);
    if (p.empty()) {  // ("/": the folder of the drives)
        if (!*path) return errno = ENOENT, -1;
        *st = {.dev = 0, .ino = 1, .mode = 0755 | kFolder, .links = 1, .uid = 0, .gid = 0, .size = 0, .time = {}};
        return 0;
    }
    const HANDLE h = CreateFileW(p.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_BACKUP_SEMANTICS | (follow ? 0 : FILE_FLAG_OPEN_REPARSE_POINT), nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        // (Some are not to be opened, only listed: another program's own, the paging file, a socket.)
        WIN32_FIND_DATAW d;
        const DWORD e = GetLastError();
        const HANDLE f = e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? INVALID_HANDLE_VALUE : FindFirstFileW(p.c_str(), &d);
        if (f == INVALID_HANDLE_VALUE) return failed(e);
        FindClose(f);
        const long long t = unix_ns(d.ftLastWriteTime);
        *st = {.dev = 0, .ino = 0, .mode = mode_of(d.dwFileAttributes, d.dwReserved0, false), .links = 1, .uid = 0, .gid = 0,
               .size = static_cast<long long>(d.nFileSizeHigh) << 32 | d.nFileSizeLow,
               .time = {.tv_sec = t / 1'000'000'000, .tv_nsec = static_cast<long>(t % 1'000'000'000)}};
        return 0;
    }
    const int rc = stat_handle(h, st, follow);
    CloseHandle(h);
    return rc;
}

struct Dirent {  // (posix.hpp's blit_dirent)
    unsigned char type;
    char name[1024];
};
constexpr unsigned char kDtDir = 4, kDtFile = 8, kDtLink = 10, kDtSocket = 12;

struct Dir {
    HANDLE find = INVALID_HANDLE_VALUE;
    WIN32_FIND_DATAW data{};
    bool have = false;
    DWORD drives = 0;
    Dirent out{};
};

void put_name(Dirent* d, const std::string& name) {
    const size_t n = std::min(name.size(), sizeof d->name - 1);
    std::memcpy(d->name, name.data(), n);
    d->name[n] = 0;
}

}  // namespace

namespace blit::win {

int adopt_pipes(HANDLE from, HANDLE to) {
    SOCKET s[2];
    if (!socket_pair(s)) return socket_failed();
    auto reader = std::make_shared<Reader>();
    const int fd = new_fd({.sock = s[0]});
    {
        std::lock_guard lock(readers_mu);
        std::erase_if(readers, [](const auto& r) { return r.second.expired(); });
        readers[fd] = reader;
    }
    carry(s[1], from, to, reader, {});
    return fd;
}

void no_more_comes(int fd) {
    std::shared_ptr<Reader> r;
    {
        std::lock_guard lock(readers_mu);
        if (const auto it = readers.find(fd); it != readers.end()) r = it->second.lock();
    }
    while (r) {
        std::lock_guard lock(r->mu);
        if (!r->pipe) return;
        DWORD waiting = 0;
        if (!PeekNamedPipe(r->pipe, nullptr, 0, nullptr, &waiting, nullptr) || waiting == 0) CancelSynchronousIo(r->thread);
        Sleep(20);
    }
}

DWORD peer_of(int fd) {
    constexpr DWORD kGetPeerPid = 0x58000100;  // (SIO_AF_UNIX_GETPEERPID)
    DWORD pid = 0, n = 0;
    return WSAIoctl(of(fd).sock, kGetPeerPid, nullptr, 0, &pid, sizeof pid, &n, nullptr, nullptr) == 0 ? pid : 0;
}

std::vector<std::string> own_environment() {
    std::vector<std::string> out;
    wchar_t* const all = GetEnvironmentStringsW();
    for (const wchar_t* e = all; e && *e; e += std::wcslen(e) + 1) {
        std::string v = narrow(e);
        if (v.starts_with('=')) continue;  // (cmd's own: each drive's folder)
        // (PATH is "Path" there, and names are the same whatever their case.)
        if (v.size() > 5 && v[4] == '=' && _strnicmp(v.c_str(), "PATH", 4) == 0) v.replace(0, 4, "PATH");
        out.push_back(std::move(v));
    }
    FreeEnvironmentStringsW(all);
    return out;
}

namespace {
void (*child_ended)(int) = nullptr;
}
void program_ended() {
    if (child_ended) child_ended(17);
}

}  // namespace blit::win

// ---------------------------------------------------------------- what posix.hpp declares

struct blit_stat;
struct blit_dirent;
struct blit_DIR;
struct sigaction;
struct utsname;
struct Poll {  // (posix.hpp's pollfd)
    int fd;
    short events, revents;
};
struct pollfd;

int blit_stat(const char* path, struct blit_stat* st) { return stat_path(path, reinterpret_cast<Stat*>(st), true); }
int blit_lstat(const char* path, struct blit_stat* st) { return stat_path(path, reinterpret_cast<Stat*>(st), false); }
int blit_fstat(int fd, struct blit_stat* st) {
    const Open o = of(fd);
    Stat* const s = reinterpret_cast<Stat*>(st);
    if (o.sock != INVALID_SOCKET) return *s = {.dev = 0, .ino = 0, .mode = 0755 | kSocket, .links = 1, .uid = 0, .gid = 0, .size = 0, .time = {}}, 0;
    return stat_handle(o.file, s, true);
}

blit_DIR* blit_opendir(const char* path) {
    auto d = std::make_unique<Dir>();
    const std::wstring p = native_path(path);
    if (p.empty()) {
        d->drives = GetLogicalDrives();
        return reinterpret_cast<blit_DIR*>(d.release());
    }
    d->find = FindFirstFileExW((p + (p.ends_with(L'\\') ? L"*" : L"\\*")).c_str(), FindExInfoBasic, &d->data, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    d->have = d->find != INVALID_HANDLE_VALUE;
    if (!d->have && GetLastError() != ERROR_FILE_NOT_FOUND) return failed(), nullptr;
    return reinterpret_cast<blit_DIR*>(d.release());
}
blit_dirent* blit_readdir(blit_DIR* dir) {
    Dir* const d = reinterpret_cast<Dir*>(dir);
    for (int i = 0; d->drives && i < 26; ++i)
        if (d->drives & 1u << i) {
            d->drives &= ~(1u << i);
            d->out.type = kDtDir;
            put_name(&d->out, std::string(1, static_cast<char>('A' + i)) + ":");
            return reinterpret_cast<blit_dirent*>(&d->out);
        }
    if (!d->have) return nullptr;
    const DWORD a = d->data.dwFileAttributes, tag = d->data.dwReserved0;
    d->out.type = a & FILE_ATTRIBUTE_REPARSE_POINT && (tag == IO_REPARSE_TAG_SYMLINK || tag == IO_REPARSE_TAG_MOUNT_POINT) ? kDtLink
                  : a & FILE_ATTRIBUTE_REPARSE_POINT && tag == IO_REPARSE_TAG_AF_UNIX                                       ? kDtSocket
                  : a & FILE_ATTRIBUTE_DIRECTORY                                                                            ? kDtDir
                                                                                                                            : kDtFile;
    put_name(&d->out, narrow(d->data.cFileName));
    d->have = FindNextFileW(d->find, &d->data);
    return reinterpret_cast<blit_dirent*>(&d->out);
}
int blit_closedir(blit_DIR* dir) {
    Dir* const d = reinterpret_cast<Dir*>(dir);
    if (d->find != INVALID_HANDLE_VALUE) FindClose(d->find);
    delete d;
    return 0;
}

int blit_open(const char* path, int flags, int) {
    const std::wstring p = native_path(path);
    if (p.empty()) return errno = EISDIR, -1;
    const int how = flags & (_O_WRONLY | _O_RDWR);
    const DWORD access = how == _O_WRONLY ? GENERIC_WRITE : how == _O_RDWR ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ;
    const DWORD make = flags & _O_CREAT ? (flags & _O_EXCL ? CREATE_NEW : flags & _O_TRUNC ? CREATE_ALWAYS : OPEN_ALWAYS) : (flags & _O_TRUNC ? TRUNCATE_EXISTING : OPEN_EXISTING);
    // (Shared in every way, as a file on a Unix is: a build may write over
    // it, or it be deleted, while it is read.)
    const HANDLE h = CreateFileW(p.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, make, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return failed();
    return new_fd({.file = h});
}

ssize_t blit_read(int fd, void* to, size_t n) {
    const Open o = of(fd);
    const DWORD most = static_cast<DWORD>(std::min<size_t>(n, 1u << 30));
    if (o.sock != INVALID_SOCKET) {
        const int k = recv(o.sock, static_cast<char*>(to), static_cast<int>(most), 0);
        return k < 0 ? socket_failed() : k;
    }
    DWORD k = 0;
    if (ReadFile(o.file, to, most, &k, nullptr)) return k;
    return GetLastError() == ERROR_HANDLE_EOF || GetLastError() == ERROR_BROKEN_PIPE ? 0 : failed();
}
ssize_t blit_write(int fd, const void* from, size_t n) {
    const Open o = of(fd);
    const DWORD most = static_cast<DWORD>(std::min<size_t>(n, 1u << 30));
    if (o.sock != INVALID_SOCKET) {
        if (o.waits) return send_all(o.sock, static_cast<const char*>(from), n) ? static_cast<ssize_t>(n) : socket_failed();
        const int k = send(o.sock, static_cast<const char*>(from), static_cast<int>(most), 0);
        return k < 0 ? socket_failed() : k;
    }
    DWORD k = 0;
    return WriteFile(o.file, from, most, &k, nullptr) ? static_cast<ssize_t>(k) : failed();
}
ssize_t blit_pread(int fd, void* to, size_t n, long long offset) {
    const Open o = of(fd);
    OVERLAPPED at{};
    at.Offset = static_cast<DWORD>(offset), at.OffsetHigh = static_cast<DWORD>(offset >> 32);
    DWORD k = 0;
    if (ReadFile(o.file, to, static_cast<DWORD>(std::min<size_t>(n, 1u << 30)), &k, &at)) return k;
    return GetLastError() == ERROR_HANDLE_EOF ? 0 : failed();
}
int blit_close(int fd) {
    Open o;
    {
        std::lock_guard lock(open_mu);
        const auto it = opened.find(fd);
        if (it == opened.end()) return errno = EBADF, -1;
        o = it->second;
        opened.erase(it);
    }
    if (o.sock != INVALID_SOCKET) return closesocket(o.sock) == 0 ? 0 : socket_failed();
    return CloseHandle(o.file) ? 0 : failed();
}

int blit_mkdir(const char* path, int) {
    const std::wstring p = native_path(path);
    if (p.empty() || (p.size() <= 3 && p.size() >= 2 && p[1] == L':')) return errno = EEXIST, -1;
    return CreateDirectoryW(p.c_str(), nullptr) ? 0 : failed();
}
int blit_unlink(const char* path) { return DeleteFileW(native_path(path).c_str()) ? 0 : failed(); }
int blit_rename(const char* from, const char* to) {
    const std::wstring a = native_path(from), b = native_path(to);
    // (Another program may have it open for a moment, a virus scanner above all.)
    for (int tries = 0;; ++tries) {
        if (MoveFileExW(a.c_str(), b.c_str(), MOVEFILE_REPLACE_EXISTING)) return 0;
        const DWORD e = GetLastError();
        if (tries == 10 || (e != ERROR_SHARING_VIOLATION && e != ERROR_ACCESS_DENIED)) return failed(e);
        Sleep(20);
    }
}
int replace_file(const char* from, const char* to) {
    const std::wstring a = native_path(from), b = native_path(to);
    const DWORD had = GetFileAttributesW(b.c_str());
    if (had == INVALID_FILE_ATTRIBUTES) return blit_rename(from, to);
    // (A read-only one, which its writer was told of and wants written.)
    if (had & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(b.c_str(), had & ~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY));
    DWORD e = 0;
    for (int tries = 0; tries < 10; ++tries) {
        if (ReplaceFileW(b.c_str(), a.c_str(), nullptr, REPLACEFILE_IGNORE_MERGE_ERRORS | REPLACEFILE_IGNORE_ACL_ERRORS, nullptr, nullptr)) {
            e = 0;
            break;
        }
        e = GetLastError();
        if (e != ERROR_SHARING_VIOLATION && e != ERROR_ACCESS_DENIED && e != ERROR_UNABLE_TO_REMOVE_REPLACED) break;
        Sleep(20);
    }
    if (had & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(b.c_str(), had);
    if (e == ERROR_NOT_SUPPORTED || e == ERROR_INVALID_PARAMETER || e == ERROR_CALL_NOT_IMPLEMENTED) return blit_rename(from, to);  // (a network drive's that has none)
    return e ? failed(e == ERROR_UNABLE_TO_REMOVE_REPLACED ? static_cast<DWORD>(ERROR_SHARING_VIOLATION) : e) : 0;
}
int blit_fsync(int fd) { return FlushFileBuffers(of(fd).file) ? 0 : failed(); }
int blit_ftruncate(int fd, long long size) {
    FILE_END_OF_FILE_INFO end{};
    end.EndOfFile.QuadPart = size;
    return SetFileInformationByHandle(of(fd).file, FileEndOfFileInfo, &end, sizeof end) ? 0 : failed();
}
int blit_access(const char* path, int) {
    const std::wstring p = native_path(path);
    return p.empty() || GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES ? 0 : failed();
}
char* blit_realpath(const char* path, char* out) {
    const std::wstring p = native_path(path);
    if (p.empty()) return std::strcpy(out, "/");
    const HANDLE h = CreateFileW(p.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return failed(), nullptr;
    std::wstring real(32768, L'\0');
    real.resize(GetFinalPathNameByHandleW(h, real.data(), static_cast<DWORD>(real.size()), FILE_NAME_NORMALIZED));
    if (real.empty()) {  // (a drive of a kind that has no such name: a RAM disk, subst's)
        real.resize(32768);
        real.resize(GetFullPathNameW(p.c_str(), static_cast<DWORD>(real.size()), real.data(), nullptr));
    }
    CloseHandle(h);
    const std::string s = posix_path(real);
    if (s.empty() || s.size() >= 4096) return errno = ENAMETOOLONG, nullptr;
    return std::strcpy(out, s.c_str());
}
char* blit_getcwd(char* out, size_t n) {
    std::wstring w(32768, L'\0');
    w.resize(GetCurrentDirectoryW(static_cast<DWORD>(w.size()), w.data()));
    const std::string s = posix_path(w);
    if (s.empty() || s.size() >= n) return errno = ENAMETOOLONG, nullptr;
    return std::strcpy(out, s.c_str());
}
FILE* blit_fopen(const char* path, const char* mode) { return _wfopen(native_path(path).c_str(), wide(std::string(mode) + (std::strchr(mode, 'b') ? "" : "b")).c_str()); }

int blit_fcntl(int fd, int what, int value) {
    constexpr int kGetFl = 3, kSetFl = 4, kNonBlock = 0x02000000;
    const Open o = of(fd);
    if (o.sock == INVALID_SOCKET) return 0;
    if (what == kGetFl) return o.waits ? 0 : kNonBlock;
    if (what != kSetFl) return 0;
    u_long on = value & kNonBlock ? 1 : 0;
    if (ioctlsocket(o.sock, static_cast<long>(FIONBIO), &on) != 0) return socket_failed();
    std::lock_guard lock(open_mu);
    if (const auto it = opened.find(fd); it != opened.end()) it->second.waits = !on;
    return 0;
}
int blit_flock(int fd, int) {
    OVERLAPPED at{};
    return LockFileEx(of(fd).file, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &at) ? 0 : failed();
}

void* mmap(void*, size_t, int, int, int fd, long long) {
    const HANDLE m = CreateFileMappingW(of(fd).file, nullptr, PAGE_READONLY, 0, 0, nullptr);
    void* const p = m ? MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0) : nullptr;
    if (!p) failed();
    if (m) CloseHandle(m);
    return p ? p : reinterpret_cast<void*>(-1);
}
int munmap(void* p, size_t) { return UnmapViewOfFile(p) ? 0 : failed(); }

int blit_poll(pollfd* fds, unsigned long n, int ms) {
    constexpr short kIn = 1, kOut = 4, kErr = 8, kHup = 16, kNval = 32;
    Poll* const p = reinterpret_cast<Poll*>(fds);
    std::vector<WSAPOLLFD> w;
    std::vector<unsigned long> which;
    int ready = 0;
    for (unsigned long i = 0; i < n; ++i) {
        p[i].revents = 0;
        if (p[i].fd < 0) continue;
        const Open o = of(p[i].fd);
        if (o.sock == INVALID_SOCKET) {
            p[i].revents = o.file == INVALID_HANDLE_VALUE ? kNval : static_cast<short>(p[i].events & (kIn | kOut));
            ready += p[i].revents != 0;
            continue;
        }
        w.push_back({o.sock, static_cast<short>((p[i].events & kIn ? POLLRDNORM : 0) | (p[i].events & kOut ? POLLWRNORM : 0)), 0});
        which.push_back(i);
    }
    if (ready) ms = 0;
    if (w.empty()) return Sleep(static_cast<DWORD>(ms)), ready;
    const int k = WSAPoll(w.data(), static_cast<ULONG>(w.size()), ms);
    if (k < 0) return socket_failed();
    for (size_t i = 0; i < w.size(); ++i) {
        const short r = w[i].revents;
        p[which[i]].revents = static_cast<short>((r & POLLRDNORM ? kIn : 0) | (r & POLLWRNORM ? kOut : 0) | (r & POLLERR ? kErr : 0) | (r & POLLHUP ? kHup : 0) | (r & POLLNVAL ? kNval : 0));
        ready += p[which[i]].revents != 0;
    }
    return ready;
}
int blit_pipe(int fds[2]) {
    SOCKET s[2];
    if (!socket_pair(s)) return socket_failed();
    fds[0] = new_fd({.sock = s[0]}), fds[1] = new_fd({.sock = s[1]});
    return 0;
}

int blit_socket(int family, int type, int protocol) {
    wsa_begin();
    const SOCKET s = WSASocketW(family, type, protocol, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
    return s == INVALID_SOCKET ? socket_failed() : new_fd({.sock = s});
}

namespace {
// (A socket's path as Windows has it: the rest of the address is as it was.)
int local_address(const sockaddr* a, sockaddr_un* out) {
    std::string p = narrow(native_path(reinterpret_cast<const sockaddr_un*>(a)->sun_path));
    if (p.size() >= sizeof out->sun_path) return errno = ENAMETOOLONG, -1;
    *out = {};
    out->sun_family = AF_UNIX;
    std::memcpy(out->sun_path, p.c_str(), p.size() + 1);
    return 0;
}
}  // namespace

int blit_connect(int fd, const sockaddr* a, size_t n) {
    sockaddr_un u;
    if (a->sa_family == AF_UNIX) {
        if (local_address(a, &u) != 0) return -1;
        a = reinterpret_cast<const sockaddr*>(&u), n = sizeof u;
    }
    if (connect(sock_of(fd), a, static_cast<int>(n)) == 0) return 0;
    return WSAGetLastError() == WSAEWOULDBLOCK ? (errno = EINPROGRESS, -1) : socket_failed();
}
int blit_bind(int fd, const sockaddr* a, size_t n) {
    sockaddr_un u;
    if (a->sa_family == AF_UNIX) {
        if (local_address(a, &u) != 0) return -1;
        a = reinterpret_cast<const sockaddr*>(&u), n = sizeof u;
    }
    return bind(sock_of(fd), a, static_cast<int>(n)) == 0 ? 0 : socket_failed();
}
int blit_listen(int fd, int most) { return listen(sock_of(fd), most) == 0 ? 0 : socket_failed(); }
int blit_accept(int fd, sockaddr* a, int* n) {
    const SOCKET s = accept(sock_of(fd), a, n);
    if (s == INVALID_SOCKET) return socket_failed();
    SetHandleInformation(reinterpret_cast<HANDLE>(s), HANDLE_FLAG_INHERIT, 0);
    u_long off = 0;  // (it takes after the one that listens, which does not wait)
    ioctlsocket(s, static_cast<long>(FIONBIO), &off);
    return new_fd({.sock = s});
}
int blit_shutdown(int fd, int how) { return shutdown(sock_of(fd), how) == 0 ? 0 : socket_failed(); }
ssize_t blit_send(int fd, const void* p, size_t n, int) { return blit_write(fd, p, n); }
int blit_getsockname(int fd, sockaddr* a, int* n) { return getsockname(sock_of(fd), a, n) == 0 ? 0 : socket_failed(); }
int blit_getsockopt(int fd, int level, int what, void* value, int* n) {
    if (getsockopt(sock_of(fd), level, what, static_cast<char*>(value), n) != 0) return socket_failed();
    if (level == SOL_SOCKET && what == SO_ERROR) *static_cast<int*>(value) = error_number(static_cast<DWORD>(*static_cast<int*>(value)));
    return 0;
}
int blit_setsockopt(int fd, int level, int what, const void* value, int n) {
    // (There SO_REUSEADDR lets another program take a port in use.)
    if (level == SOL_SOCKET && what == SO_REUSEADDR) return 0;
    if (level == SOL_SOCKET && what == SO_RCVTIMEO) {
        const auto* const t = static_cast<const struct timeval*>(value);
        const DWORD ms = static_cast<DWORD>(t->tv_sec * 1000 + t->tv_usec / 1000);
        return setsockopt(sock_of(fd), level, what, reinterpret_cast<const char*>(&ms), sizeof ms) == 0 ? 0 : socket_failed();
    }
    return setsockopt(sock_of(fd), level, what, static_cast<const char*>(value), n) == 0 ? 0 : socket_failed();
}
int blit_getaddrinfo(const char* host, const char* port, const addrinfo* hints, addrinfo** out) {
    wsa_begin();
    return getaddrinfo(host, port, hints, out);
}
void blit_freeaddrinfo(addrinfo* a) { freeaddrinfo(a); }
const char* blit_gai_strerror(int e) {
    static thread_local std::string said;
    wchar_t buf[512];
    const DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, static_cast<DWORD>(e), 0, buf, 512, nullptr);
    said = narrow({buf, n});
    while (said.ends_with('\n') || said.ends_with('\r') || said.ends_with(' ')) said.pop_back();
    return said.c_str();
}

int sigaction(int sig, const struct sigaction* a, struct sigaction*) {
    if (sig == 17) child_ended = *reinterpret_cast<void (*const*)(int)>(a);  // (its first member)
    return 0;
}
void (*blit_signal(int, void (*)(int)))(int) { return SIG_DFL; }

int uname(utsname* u) {
    struct Names {
        char system[16], machine[32];
    }* const n = reinterpret_cast<Names*>(u);
    USHORT process = 0, native = 0;
    if (!IsWow64Process2(GetCurrentProcess(), &process, &native)) native = IMAGE_FILE_MACHINE_AMD64;
    std::strcpy(n->system, "Windows");
    std::strcpy(n->machine, native == IMAGE_FILE_MACHINE_ARM64 ? "aarch64" : "x86_64");
    return 0;
}

[[noreturn]] void blit_exit_now(int status) {
    std::fflush(nullptr);
    stdio_end();
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(status));
    __builtin_unreachable();
}

char** blit_environ = [] {
    static const std::vector<std::string> own = own_environment();
    static std::vector<char*> all;
    for (const std::string& e : own) all.push_back(const_cast<char*>(e.c_str()));
    all.push_back(nullptr);
    // (Bytes are what this process reads and writes; and what is left when
    // main returns goes out.)
    for (const int fd : {0, 1, 2}) _setmode(fd, _O_BINARY);
    std::atexit(stdio_end);
    return all.data();
}();

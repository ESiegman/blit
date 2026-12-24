#pragma once
// What blit's agent takes from POSIX, on Windows: the agent and
// blit_agentcore are written for a Unix, and stay so. This header, included
// ahead of each of their files in the Windows build (src/agent/build-in.sh),
// gives them the few calls they make (open, read, poll, sockets, folders,
// mmap) under names of blit's own, which posix.cpp carries out with
// Windows's. Starting programs is not among them: pty.hpp's functions have a
// Windows version (programs.cpp).
//
// A path is written as blit writes it on another machine, from "/": the
// drive first, "/C:/Users/me/x.cpp", and "/" itself the folder of the
// drives, "//server/share/x" a network's. (With "file://" in front that is
// the URL a language server speaks of, and after "ssh://HOST" what blit
// opens.) A path Windows's own way (C:\x, C:/x) and Git for Windows's
// (/c/x, /tmp/x) are understood too, as they are what programs there say.
//
// A descriptor is a number of posix.cpp's own: a file, or a socket. All that
// is waited for is a socket (poll takes nothing else on Windows): a
// program's pipes, a terminal and this process's own input and output are
// each carried to one end of a pair of sockets by a thread.
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <climits>
#include <condition_variable>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

// ---------------------------------------------------------------- files

#undef PATH_MAX
#define PATH_MAX 4096
#define O_CLOEXEC 0x01000000
#define O_NONBLOCK 0x02000000
#define O_NOFOLLOW 0x04000000
#define O_NOCTTY 0
#ifndef S_IFLNK
#define S_IFLNK 0xA000
#endif
#ifndef S_IFSOCK
#define S_IFSOCK 0xC000
#endif
#undef S_ISLNK
#undef S_ISSOCK
#define S_ISLNK(m) (((m) & 0xF000) == S_IFLNK)
#define S_ISSOCK(m) (((m) & 0xF000) == S_IFSOCK)

struct blit_stat {
    unsigned long long st_dev, st_ino;
    unsigned st_mode, st_nlink, st_uid, st_gid;
    long long st_size;
    struct timespec st_mtim;
};
int blit_stat(const char* path, struct blit_stat* st);
int blit_lstat(const char* path, struct blit_stat* st);
int blit_fstat(int fd, struct blit_stat* st);

enum : unsigned char { DT_UNKNOWN = 0, DT_DIR = 4, DT_REG = 8, DT_LNK = 10, DT_SOCK = 12 };
struct blit_dirent {
    unsigned char d_type;
    char d_name[1024];
};
struct blit_DIR;
blit_DIR* blit_opendir(const char* path);
blit_dirent* blit_readdir(blit_DIR* d);
int blit_closedir(blit_DIR* d);

int blit_open(const char* path, int flags, int mode = 0);
ssize_t blit_read(int fd, void* to, size_t n);
ssize_t blit_write(int fd, const void* from, size_t n);
ssize_t blit_pread(int fd, void* to, size_t n, long long offset);
int blit_close(int fd);
int blit_mkdir(const char* path, int mode);
int blit_unlink(const char* path);
int blit_rename(const char* from, const char* to);
int blit_access(const char* path, int mode);
char* blit_realpath(const char* path, char* out);
char* blit_getcwd(char* out, size_t n);
FILE* blit_fopen(const char* path, const char* mode);

enum { F_GETFD = 1, F_SETFD, F_GETFL, F_SETFL };
enum { FD_CLOEXEC = 1 };
int blit_fcntl(int fd, int what, int value = 0);
enum { LOCK_EX = 2, LOCK_NB = 4 };
int blit_flock(int fd, int how);

enum { PROT_READ = 1, MAP_PRIVATE = 2, MADV_SEQUENTIAL = 0, MADV_RANDOM = 0 };
#define MAP_FAILED (reinterpret_cast<void*>(-1))
void* mmap(void* at, size_t n, int prot, int flags, int fd, long long offset);
int munmap(void* p, size_t n);
inline int madvise(void*, size_t, int) { return 0; }

// (One user: what is asked is whether a file is this one's, and what others
// may enter is said by the lists of who may, which a profile's folder has.)
using uid_t = unsigned;
inline unsigned getuid() { return 0; }
inline unsigned geteuid() { return 0; }
inline int blit_umask(int) { return 0; }
int blit_fsync(int fd);
int blit_ftruncate(int fd, long long size);
// `from` in the place of `to`, whose attributes and access rights it takes
// (a new file, where there is no `to`).
int replace_file(const char* from, const char* to);

// ---------------------------------------------------------------- waiting, sockets

struct pollfd {
    int fd;
    short events, revents;
};
using nfds_t = unsigned long;
enum : short { POLLIN = 1, POLLOUT = 4, POLLERR = 8, POLLHUP = 16, POLLNVAL = 32 };
int blit_poll(pollfd* p, nfds_t n, int ms);
int blit_pipe(int fds[2]);

// (Laid out, and numbered, as Windows's own.)
using socklen_t = int;
struct sockaddr {
    unsigned short sa_family;
    char sa_data[14];
};
struct sockaddr_un {
    unsigned short sun_family;
    char sun_path[108];
};
struct in_addr {
    unsigned s_addr;
};
struct sockaddr_in {
    unsigned short sin_family, sin_port;
    in_addr sin_addr;
    char sin_zero[8];
};
struct in6_addr {
    unsigned char s6_addr[16];
};
struct sockaddr_in6 {
    unsigned short sin6_family, sin6_port;
    unsigned sin6_flowinfo;
    in6_addr sin6_addr;
    unsigned sin6_scope_id;
};
struct sockaddr_storage {
    alignas(8) unsigned short ss_family;
    char rest[126];
};
struct addrinfo {
    int ai_flags, ai_family, ai_socktype, ai_protocol;
    size_t ai_addrlen;
    char* ai_canonname;
    sockaddr* ai_addr;
    addrinfo* ai_next;
};
constexpr in6_addr in6addr_loopback{{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}};
enum { AF_UNSPEC = 0, AF_UNIX = 1, AF_INET = 2, AF_INET6 = 23, SOCK_STREAM = 1 };
enum { SOL_SOCKET = 0xFFFF, SO_REUSEADDR = 4, SO_RCVTIMEO = 0x1006, SO_ERROR = 0x1007 };
enum { IPPROTO_TCP = 6, IPPROTO_IPV6 = 41, IPV6_V6ONLY = 27, TCP_NODELAY = 1 };
enum { SHUT_RD = 0, SHUT_WR = 1, SHUT_RDWR = 2 };
enum { AI_NUMERICHOST = 4, AI_NUMERICSERV = 8, AI_ADDRCONFIG = 0x400, EAI_NONAME = 11001 };
constexpr unsigned INADDR_LOOPBACK = 0x7F000001;
constexpr unsigned short htons(unsigned short v) { return __builtin_bswap16(v); }
constexpr unsigned short ntohs(unsigned short v) { return __builtin_bswap16(v); }
constexpr unsigned htonl(unsigned v) { return __builtin_bswap32(v); }
int blit_socket(int family, int type, int protocol);
int blit_connect(int fd, const sockaddr* a, size_t n);
int blit_bind(int fd, const sockaddr* a, size_t n);
int blit_listen(int fd, int most);
int blit_accept(int fd, sockaddr* a, socklen_t* n);
int blit_shutdown(int fd, int how);
ssize_t blit_send(int fd, const void* p, size_t n, int flags);
int blit_getsockname(int fd, sockaddr* a, socklen_t* n);
int blit_getsockopt(int fd, int level, int what, void* value, socklen_t* n);
int blit_setsockopt(int fd, int level, int what, const void* value, socklen_t n);
int blit_getaddrinfo(const char* host, const char* port, const addrinfo* hints, addrinfo** out);
void blit_freeaddrinfo(addrinfo* a);
const char* blit_gai_strerror(int e);

// ---------------------------------------------------------------- the process

#ifndef SIGHUP
#define SIGHUP 1
#endif
#ifndef SIGQUIT
#define SIGQUIT 3
#endif
#ifndef SIGKILL
#define SIGKILL 9
#endif
#ifndef SIGPIPE
#define SIGPIPE 13
#endif
#ifndef SIGCHLD
#define SIGCHLD 17
#endif
// (Nothing here is sent a signal by another program: SIGCHLD's handler alone
// is ever run, by a thread, when a program started here ends.)
enum { SA_RESTART = 1, SA_NOCLDSTOP = 2 };
struct sigaction {
    void (*sa_handler)(int) = nullptr;
    int sa_mask = 0, sa_flags = 0;
};
inline int sigemptyset(int*) { return 0; }
int sigaction(int sig, const struct sigaction* a, struct sigaction* was);
// (Programs started by pty.hpp's functions, by their numbers: programs.cpp.)
struct siginfo_t {
    int si_code, si_status;
    pid_t si_pid;
};
using id_t = pid_t;
enum { P_PID = 1, WNOHANG = 1, WEXITED = 4, WNOWAIT = 8, CLD_EXITED = 1 };
int waitid(int which, id_t pid, siginfo_t* out, int how);
pid_t waitpid(pid_t pid, int* status, int how);
// The program in front of a terminal: its shell, or another once the shell has started one.
pid_t tcgetpgrp(int fd);
struct utsname {
    char sysname[16], machine[32];
};
int uname(utsname* u);  // "Windows", and the processor as Linux names it
void (*blit_signal(int sig, void (*what)(int)))(int);
[[noreturn]] void blit_exit_now(int status);  // (once what was written to this process's output has gone)
extern char** blit_environ;                   // as UTF-8, PATH by that name

namespace std {
using ::blit_exit_now;
using ::blit_fopen;
using ::blit_rename;
using ::blit_signal;
}  // namespace std

#undef stat
#undef lstat
#undef fstat
#undef environ
#undef ftruncate
#undef umask
#define stat blit_stat
#define lstat blit_lstat
#define fstat blit_fstat
#define dirent blit_dirent
#define DIR blit_DIR
#define opendir blit_opendir
#define readdir blit_readdir
#define closedir blit_closedir
#define open blit_open
#define read blit_read
#define write blit_write
#define pread blit_pread
#define close blit_close
#define mkdir blit_mkdir
#define unlink blit_unlink
#define rename blit_rename
#define fsync blit_fsync
#define umask blit_umask
#define ftruncate blit_ftruncate
#define access blit_access
#define realpath blit_realpath
#define getcwd blit_getcwd
#define fopen blit_fopen
#define fcntl blit_fcntl
#define flock blit_flock
#define poll blit_poll
#define pipe blit_pipe
#define socket blit_socket
#define connect blit_connect
#define bind blit_bind
#define listen blit_listen
#define accept blit_accept
#define shutdown blit_shutdown
#define send blit_send
#define getsockname blit_getsockname
#define getsockopt blit_getsockopt
#define setsockopt blit_setsockopt
#define getaddrinfo blit_getaddrinfo
#define freeaddrinfo blit_freeaddrinfo
#define gai_strerror blit_gai_strerror
#define signal blit_signal
#define _Exit blit_exit_now
#define environ blit_environ

#include "remote.hpp"
#include "fnv.hpp"
#include "threadstart.hpp"
#include "treehost.hpp"
#include "netlog.hpp"

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cerrno>
#include <climits>
#include <condition_variable>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <format>
#include <map>
#include <mutex>
#include <random>
#include <thread>
#include <utility>

#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include "paths.hpp"
#include "protocol.hpp"
#include "finder.hpp"
#include "missing.hpp"
#include "sample.hpp"
#include "process.hpp"
#include "sha256.hpp"
#include "windowshost.hpp"

extern char** environ;

namespace blit {

namespace {

using namespace blit_wire;

// The agents blit carries, one for each kind of machine. Linux's and
// Windows's are built by src/agent/build.sh and fetched from a release at
// configure time, or built here (cmake/agents.cmake), each file passed in as
// BLIT_AGENT_LINUX_* and BLIT_AGENT_WINDOWS;
// this machine's own kind by CMake, with blit.
// (Each only when CMake passed it and the file is there: __has_embed of a
// name not defined would not compile.)
#ifdef BLIT_AGENT_LINUX_X64
#if __has_embed(BLIT_AGENT_LINUX_X64)
#define BLIT_HAS_LINUX_X64 1
#endif
#endif
#ifdef BLIT_AGENT_LINUX_ARM64
#if __has_embed(BLIT_AGENT_LINUX_ARM64)
#define BLIT_HAS_LINUX_ARM64 1
#endif
#endif
#ifdef BLIT_AGENT_LINUX_ARMV7
#if __has_embed(BLIT_AGENT_LINUX_ARMV7)
#define BLIT_HAS_LINUX_ARMV7 1
#endif
#endif
#ifdef BLIT_AGENT_LINUX_RISCV64
#if __has_embed(BLIT_AGENT_LINUX_RISCV64)
#define BLIT_HAS_LINUX_RISCV64 1
#endif
#endif
#ifdef BLIT_AGENT_WINDOWS
#if __has_embed(BLIT_AGENT_WINDOWS)
#define BLIT_HAS_WINDOWS 1
#endif
#endif
#ifdef BLIT_AGENT_DARWIN_ARM64
#if __has_embed(BLIT_AGENT_DARWIN_ARM64)
#define BLIT_HAS_DARWIN_ARM64 1
#endif
#endif
#ifdef BLIT_AGENT_DARWIN_X64
#if __has_embed(BLIT_AGENT_DARWIN_X64)
#define BLIT_HAS_DARWIN_X64 1
#endif
#endif
#ifdef BLIT_HAS_LINUX_X64
constexpr unsigned char kLinuxX64[] = {
#embed BLIT_AGENT_LINUX_X64
};
#endif
#ifdef BLIT_HAS_LINUX_ARM64
constexpr unsigned char kLinuxArm[] = {
#embed BLIT_AGENT_LINUX_ARM64
};
#endif
#ifdef BLIT_HAS_LINUX_ARMV7
constexpr unsigned char kLinuxArm32[] = {
#embed BLIT_AGENT_LINUX_ARMV7
};
#endif
#ifdef BLIT_HAS_LINUX_RISCV64
constexpr unsigned char kLinuxRiscv[] = {
#embed BLIT_AGENT_LINUX_RISCV64
};
#endif
#ifdef BLIT_HAS_WINDOWS
constexpr unsigned char kWindows[] = {
#embed BLIT_AGENT_WINDOWS
};
#endif
#ifdef BLIT_HAS_DARWIN_ARM64
constexpr unsigned char kDarwinArm[] = {
#embed BLIT_AGENT_DARWIN_ARM64
};
#endif
#ifdef BLIT_HAS_DARWIN_X64
constexpr unsigned char kDarwinX64[] = {
#embed BLIT_AGENT_DARWIN_X64
};
#endif
#if defined(BLIT_AGENT_HERE) && __has_embed(BLIT_AGENT_HERE) && (defined(__APPLE__) || defined(BLIT_AGENT_PREFER_HERE))
constexpr unsigned char kHere[] = {
#embed BLIT_AGENT_HERE
};
#endif
// (Their sums, which CMake writes: a compiler cache that does not know of
// the files #embed reads sees the change in these.)
#if __has_include("agent_sums.h")
#include "agent_sums.h"
#endif

struct AgentBinary {
    std::string_view system;  // as `uname -s` and `uname -m` say it there
    std::string_view bytes;
};

std::vector<AgentBinary> agent_binaries() {
    std::vector<AgentBinary> out;
#ifdef BLIT_HAS_LINUX_X64
    out.push_back({"Linux x86_64", {reinterpret_cast<const char*>(kLinuxX64), sizeof kLinuxX64}});
#endif
#ifdef BLIT_HAS_LINUX_ARM64
    out.push_back({"Linux aarch64", {reinterpret_cast<const char*>(kLinuxArm), sizeof kLinuxArm}});
    out.push_back({"Linux arm64", {reinterpret_cast<const char*>(kLinuxArm), sizeof kLinuxArm}});
#endif
#ifdef BLIT_HAS_LINUX_ARMV7
    for (const std::string_view m : {"Linux armv7l", "Linux armv7", "Linux armv8l"})  // (armv8l: a 32-bit system on a 64-bit ARM)
        out.push_back({m, {reinterpret_cast<const char*>(kLinuxArm32), sizeof kLinuxArm32}});
#endif
#ifdef BLIT_HAS_LINUX_RISCV64
    out.push_back({"Linux riscv64", {reinterpret_cast<const char*>(kLinuxRiscv), sizeof kLinuxRiscv}});
#endif
#ifdef BLIT_HAS_WINDOWS
    out.push_back({"Windows x86_64", {reinterpret_cast<const char*>(kWindows), sizeof kWindows}});  // (arm64's Windows runs it too)
#endif
#ifdef BLIT_HAS_DARWIN_ARM64
    out.push_back({"Darwin arm64", {reinterpret_cast<const char*>(kDarwinArm), sizeof kDarwinArm}});
#endif
#ifdef BLIT_HAS_DARWIN_X64
    out.push_back({"Darwin x86_64", {reinterpret_cast<const char*>(kDarwinX64), sizeof kDarwinX64}});
#endif
#if defined(BLIT_AGENT_HERE) && __has_embed(BLIT_AGENT_HERE)
#if defined(__APPLE__) && defined(__aarch64__)
    out.push_back({"Darwin arm64", {reinterpret_cast<const char*>(kHere), sizeof kHere}});
#elif defined(__APPLE__)
    out.push_back({"Darwin x86_64", {reinterpret_cast<const char*>(kHere), sizeof kHere}});
#elif defined(BLIT_AGENT_PREFER_HERE)
    // (A build of blit's own with its tests' hooks (BLIT_DEV): the agent built
    // from these very sources, after the fetched one, so that it is
    // the one used (the last that matches), and the tests check the sources,
    // not a binary built from older ones. A release carries the fetched ones,
    // linked statically for any Linux.)
    const std::string_view here{reinterpret_cast<const char*>(kHere), sizeof kHere};
#if defined(__x86_64__)
    out.push_back({"Linux x86_64", here});
#elif defined(__aarch64__)
    out.push_back({"Linux aarch64", here});
    out.push_back({"Linux arm64", here});
#elif defined(__riscv) && __riscv_xlen == 64
    out.push_back({"Linux riscv64", here});
#endif
#endif
#if defined(BLIT_AGENT_STANDIN)
    if (std::getenv("BLIT_FAKE_WINDOWS")) out.push_back({"Windows x86_64", {reinterpret_cast<const char*>(kHere), sizeof kHere}});
#endif
#endif
    return out;
}

// A name for an agent that changes when the agent does (so that an old one
// on a machine is never used by a newer blit, nor the other way round).
std::string agent_name(std::string_view bytes, std::string_view system) {
    const u64 h = fnv1a(bytes, kFnvShortStart);
    std::string sys(system);
    for (char& c : sys)
        if (c == ' ') c = '-';
    return std::format("blit-agent-{}-{:016x}{}", sys, h, windows_system(system) ? ".exe" : "");
}

// What ssh runs there (as one command, in the user's shell, whatever shell
// that is: so it is a plain sh script, and has no ' in it). It finds the
// PATH a login shell would have (where language servers and git usually
// are), with the folders a user's own programs go in after it where they
// are there and it has not got them (~/.local/bin, which many shells add
// only in an interactive shell's file, ~/.cargo/bin ...), says what the
// machine is, takes the agent's name, and runs it,
// first copying it from blit if it is not there (its size and checksum, as
// cksum has them, checked before it is put in place: a copy cut short by a
// dropped link is never kept; and one blit found would not start is taken
// away first, "again" after its name, to be copied afresh). The agent used is touched,
// so its time says when it was last used; and, in the background, the other
// agents in the folder (older blits', a half-copied one) are deleted once
// none has been used for a day and none is running (no process there runs
// that file: /proc says, so this is only done where there is a /proc).
constexpr std::string_view kBootstrap =
    "p=$(\"${SHELL:-/bin/sh}\" -lc \"printf \\\"\\\\nBLIT-PATH=%s\\\\n\\\" \\\"\\$PATH\\\"\" </dev/null 2>/dev/null | sed -n \"s/^BLIT-PATH=//p\" | tail -n 1); "
    "[ -n \"$p\" ] && PATH=\"$p\" && export PATH; "
    "BLIT-FOLDERS; "  // (sh_path_with_installs)
    "d=\"$HOME/.cache/blit\"; echo \"BLIT-DIR $d\"; echo \"BLIT $(uname -s) $(uname -m)\"; read f r; f=\"$d/$f\"; [ \"$r\" = again ] && rm -f \"$f\"; "
    "( [ -d /proc/self ] && cd \"$d\" 2>/dev/null && for o in blit-agent-*; do [ -f \"$o\" ] && [ \"$d/$o\" != \"$f\" ] || continue; "
    "[ -n \"$(find \"$o\" -mmin +1440 2>/dev/null)\" ] || continue; ls -l /proc/[0-9]*/exe 2>/dev/null | grep -qF \"$d/$o\" && continue; rm -f \"$o\"; done ) </dev/null >/dev/null 2>&1 & "
    "if [ -x \"$f\" ]; then touch \"$f\" 2>/dev/null; echo BLIT-HAVE; else echo BLIT-NEED; read n c; "
    "mkdir -p \"$d\" && head -c \"$n\" > \"$f.tmp.$$\" && set -- $(cksum < \"$f.tmp.$$\" 2>/dev/null || echo \"$c\" $(wc -c < \"$f.tmp.$$\")) && [ \"$1 $2\" = \"$c $n\" ] && "
    "chmod +x \"$f.tmp.$$\" && mv \"$f.tmp.$$\" \"$f\" || { rm -f \"$f.tmp.$$\"; echo BLIT-FAILED; exit 1; }; fi; "
    "echo BLIT-START; exec \"$f\" --attach";

// The bootstrap with the folder the agent is kept in there: the host
// table's agent_dir (a whole path, or one from home; $USER and the like the
// shell's there), else ~/.cache/blit.
std::string agent_folder(const std::string& dir) {
    // (Inside the bootstrap's double quotes, itself in single quotes: no
    // quote, backslash or backquote of its own, as config.cpp has it for via.)
    if (dir.empty() || dir.find_first_of("'\"\\`\n") != std::string::npos) return "$HOME/.cache/blit";
    return dir.starts_with("~/") ? "$HOME/" + dir.substr(2) : dir[0] == '/' || dir[0] == '$' ? dir : "$HOME/" + dir;
}

std::string bootstrap(const std::string& dir) {
    std::string b(kBootstrap);
    const std::string was = "d=\"$HOME/.cache/blit\"";
    b.replace(b.find(was), was.size(), "d=\"" + agent_folder(dir) + "\"");
    constexpr std::string_view kFolders = "BLIT-FOLDERS; ";
    b.replace(b.find(kFolders), kFolders.size(), sh_path_with_installs());
    return b;
}

// The bootstrap for a job's node (hops.hpp): its agent the job's own, and,
// where what is started there ends with what started it, one that is held
// apart from the connection, waited for.
std::string job_bootstrap(const HopKind& hop, const std::string& host, const std::string& dir) {
    std::string b = hop_job_folder(host) + bootstrap(dir);
    if (hop.holds) b.insert(b.rfind("echo BLIT-START"), kHopHeld);
    return b;
}

// (Never destroyed: a thread nobody waits for may still ask of a machine as blit ends.)
std::mutex& registry_mu = *new std::mutex;
std::map<std::string, std::shared_ptr<Remote>> registry;  // (empty by then: Remote::close_all)
bool all_closed = false;  // (under registry_mu) blit is quitting: Remote::close_all(..., true) has been called, and no connection is made from now on
std::function<void()> notify_fn;
std::function<void(const std::string&, u32, u8, std::vector<std::string>)> watch_fn;  // (see Remote::set_watch_notify)
std::function<void(const std::string&, u32, std::vector<std::string>)> edit_fn;         // (see Remote::set_edit_notify)
std::string askpass_program;  // (see Remote::set_askpass)
std::map<std::string, RemoteHost>& host_table = *new std::map<std::string, RemoteHost>;  // (see Remote::set_hosts)
std::map<std::string, RemoteHost>& own_hosts = *new std::map<std::string, RemoteHost>;   // (see Remote::set_own_host)
std::function<std::vector<std::string>(Remote&)>& spawn_env = *new std::function<std::vector<std::string>(Remote&)>;  // (see Remote::set_spawn_env)

// A host's settings (registry_mu held): as written (me@box:2222), else as
// ssh is given it (me@box), else without whose it is (box).
// (A container: as written alone; docker:NAME@box is not box. A job's node
// has box's, as its files and programs are: but for how box itself is
// reached.)
RemoteHost host_settings_locked(const std::string& written) {
    if (const HopKind* hop = hop_kind(written)) {
        if (auto it = host_table.find(written); it != host_table.end()) return it->second;
        if (auto it = own_hosts.find(written); it != own_hosts.end()) return it->second;
        const std::string machine = hop_machine(written);
        if (!hop->job || machine.empty()) return {};
        RemoteHost h = host_settings_locked(machine);
        h.via.clear();
        h.forward_agent = h.control_master = false;
        return h;
    }
    std::string host, port;
    host_port(written, &host, &port);
    for (const std::string& k : {written, host, host.substr(host.find('@') + 1)})
        if (auto it = host_table.find(k); it != host_table.end()) return it->second;
    if (auto it = own_hosts.find(written); it != own_hosts.end()) return it->second;
    return {};
}

// Each host's log: what its connection did (ssh started, the agent copied
// and started, up, gone, and why) and what ssh said on its error stream,
// each line with when, the last kLogMost lines (Remote::log).
constexpr size_t kLogMost = 1000;
std::mutex log_mu;
std::map<std::string, std::deque<std::string>> logs;

void log_line(const std::string& host, std::string_view text) {
    timespec ts{};
    ::clock_gettime(CLOCK_REALTIME, &ts);
    tm t{};
    ::localtime_r(&ts.tv_sec, &t);
    std::string l = std::format("{:02}:{:02}:{:02}.{:03}  {}", t.tm_hour, t.tm_min, t.tm_sec, ts.tv_nsec / 1'000'000, text);
    std::lock_guard lock(log_mu);
    std::deque<std::string>& d = logs[host];
    d.push_back(std::move(l));
    while (d.size() > kLogMost) d.pop_front();
}

bool write_all(int fd, const char* p, size_t n);

// ssh's questions, waiting for their answers (see AskServer).
struct AskSlot {
    RemoteAsk ask;
    bool done = false, cancelled = false;
    std::string answer;
    // One a program on another machine asked (kAsk): nobody here waits for
    // it. It is pending_asks' own (made with new), and its answer goes back
    // to the agent (kAnswer, with kAsk's number, on the connection it came
    // on); unanswered at `until_ns`, it is given up (kTimedOut).
    bool agent = false;
    u32 agent_ask = 0, ups = 0;
    u64 until_ns = 0;
};
// The askpass blit gives what it starts (Remote::set_askpass_options; registry_mu).
bool askpass_on = true, askpass_terminals = false;
u32 askpass_timeout_s = 120;

// What a question is, by its words: a yes or no and a name are not hidden as
// they are typed; a key's passphrase may be kept in the keychain.
void ask_kind(RemoteAsk& a) {
    std::string lower = a.prompt;
    for (char& ch : lower) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (lower.find("yes/no") != std::string::npos || lower.starts_with("username")) a.secret = false;
    a.keep = a.secret && lower.find("passphrase") != std::string::npos;
}
std::mutex asks_mu;
std::condition_variable asks_cv;
std::map<u64, AskSlot*> pending_asks;
u64 next_ask = 1;

void wipe(std::string& s) {  // (an answer is not left lying in memory)
    volatile char* p = s.data();
    for (size_t i = 0; i < s.size(); ++i) p[i] = 0;
    s.clear();
}

// Where ssh asks its questions while one connection is being made: a
// socket in a folder only this user can enter, which the askpass program
// (blit, see remote_askpass) connects to with each question. Gone when
// the connection is made, or has failed.
class AskServer {
public:
    // (programs: the questions are programs' here (askpass_env), each given
    // up after remote.askpass_timeout, rather than ssh's connecting.)
    AskServer(const std::string& host, std::function<void()> told, bool programs = false) : host_(host), told_(std::move(told)), programs_(programs) {
        const char* tmp = std::getenv("TMPDIR");
        std::string dir = std::string(tmp && *tmp ? tmp : "/tmp");
        while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
        dir += "/blit-ask-XXXXXX";
        if (!::mkdtemp(dir.data())) return;
        dir_ = dir;
        path_ = dir_ + "/s";
        sockaddr_un a{};
        a.sun_family = AF_UNIX;
        if (path_.size() >= sizeof a.sun_path) return;
        std::memcpy(a.sun_path, path_.c_str(), path_.size() + 1);
        fd_ = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd_ < 0) return;
        ::fcntl(fd_, F_SETFD, FD_CLOEXEC);
        if (::bind(fd_, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || ::listen(fd_, 4) != 0) {
            ::close(fd_);
            fd_ = -1;
            return;
        }
        thread_ = jthread_start([this](std::stop_token stop) { serve(stop); });
    }
    ~AskServer() {
        thread_.request_stop();
        if (thread_.joinable()) thread_.join();
        if (fd_ >= 0) ::close(fd_);
        if (!path_.empty()) ::unlink(path_.c_str());
        if (!dir_.empty()) ::rmdir(dir_.c_str());
    }
    bool ok() const { return fd_ >= 0; }
    const std::string& path() const { return path_; }

private:
    // Who is at the other end of a local socket (-1 if that cannot be told):
    // BSD's call on macOS, the socket's credentials on Linux.
    static uid_t peer_uid(int c) {
#if defined(__linux__)
        ucred cred{};
        socklen_t len = sizeof cred;
        return ::getsockopt(c, SOL_SOCKET, SO_PEERCRED, &cred, &len) == 0 ? cred.uid : static_cast<uid_t>(-1);
#else
        uid_t uid = 0;
        gid_t gid = 0;
        return ::getpeereid(c, &uid, &gid) == 0 ? uid : static_cast<uid_t>(-1);
#endif
    }
    void serve(std::stop_token stop) {
        while (!stop.stop_requested()) {
            pollfd p{fd_, POLLIN, 0};
            if (::poll(&p, 1, 100) <= 0) continue;
            const int c = ::accept(fd_, nullptr, nullptr);
            if (c < 0) continue;
            ::fcntl(c, F_SETFD, FD_CLOEXEC);
            one(c, stop);
            ::close(c);
        }
    }
    // One question: read it, wait for the answer, send it back.
    void one(int c, std::stop_token& stop) {
        if (peer_uid(c) != ::getuid()) return;  // (only this user's programs are answered)
        std::string prompt;
        char buf[512];
        for (;;) {
            pollfd p{c, POLLIN, 0};
            if (::poll(&p, 1, 5000) <= 0) return;
            const ssize_t k = ::read(c, buf, sizeof buf);
            if (k < 0 && errno == EINTR) continue;
            if (k <= 0) break;
            prompt.append(buf, static_cast<size_t>(k));
            if (prompt.size() > 4096) return;
        }
        while (!prompt.empty() && (prompt.back() == '\n' || prompt.back() == '\r' || prompt.back() == ' ')) prompt.pop_back();
        AskSlot slot;
        slot.ask.host = host_;
        slot.ask.prompt = prompt;
        slot.ask.program = programs_;
        ask_kind(slot.ask);
        if (!programs_) slot.ask.keep = false;  // (ssh's own: remote.remember_passwords says)
        u64 until = 0;
        if (programs_) {
            std::lock_guard lock(registry_mu);
            until = now_ns() + askpass_timeout_s * 1'000'000'000ull;
        }
        {
            std::lock_guard lock(asks_mu);
            slot.ask.id = next_ask++;
            pending_asks[slot.ask.id] = &slot;
        }
        if (told_) told_();
        {
            std::unique_lock lock(asks_mu);
            while (!slot.done && !stop.stop_requested() && (!until || now_ns() < until)) asks_cv.wait_for(lock, std::chrono::milliseconds(100));
            pending_asks.erase(slot.ask.id);
        }
        if (told_) told_();  // (the box asking it goes, if it was not answered there)
        if (slot.done && !slot.cancelled) {
            slot.answer += '\n';
            write_all(c, slot.answer.data(), slot.answer.size());
        }
        wipe(slot.answer);
    }

    std::string host_, dir_, path_;
    std::function<void()> told_;
    bool programs_ = false;
    int fd_ = -1;
    std::jthread thread_;
};

// This program, by its full path (what ssh is told to run to ask).
std::string this_program() {
#if defined(__APPLE__)
    char buf[4096];
    uint32_t n = sizeof buf;
    if (_NSGetExecutablePath(buf, &n) != 0) return {};
    char real[PATH_MAX];
    return ::realpath(buf, real) ? real : buf;
#else
    char buf[4096];
    const ssize_t n = ::readlink("/proc/self/exe", buf, sizeof buf - 1);
    std::string at = n > 0 ? std::string(buf, static_cast<size_t>(n)) : std::string();
    // (Replaced by an update while it runs: the new one, at the same place.)
    constexpr std::string_view kGone = " (deleted)";
    if (at.ends_with(kGone) && ::access(at.substr(0, at.size() - kGone.size()).c_str(), X_OK) == 0) at.resize(at.size() - kGone.size());
    return at;
#endif
}

bool write_all(int fd, const char* p, size_t n) {
    while (n > 0) {
        const ssize_t k = ::write(fd, p, n);
        if (k > 0) p += k, n -= static_cast<size_t>(k);
        else if (k < 0 && errno == EINTR) continue;
        else return false;
    }
    return true;
}

// Reads exactly n bytes (false on the end, or an error).
bool read_all(int fd, char* p, size_t n) {
    while (n > 0) {
        const ssize_t k = ::read(fd, p, n);
        if (k > 0) p += k, n -= static_cast<size_t>(k);
        else if (k < 0 && errno == EINTR) continue;
        else return false;
    }
    return true;
}

// A frame's head: its length (counting `more` bytes that follow the payload,
// sent after it as they are), operation, number, and the payload.
std::string frame_head(u8 op, u32 id, const std::string& payload, size_t more) {
    Writer w;
    w.u32(static_cast<u32>(5 + payload.size() + more)).u8(op).u32(id);
    w.b += payload;
    return std::move(w.b);
}

// A program's output held here for its reader: past kHoldMost the agent is
// told to stop reading it (kFlow), and under kHoldLess to read on. What was
// already on its way still comes; past kHoldHard (or past kHoldMost, from an
// agent that cannot be told) no more frames are read until its reader has
// taken some, which holds up the whole connection: the last resort.
constexpr size_t kHoldMost = 4u << 20, kHoldLess = 1u << 20, kHoldHard = 16u << 20;
// What a program writes to its input waits to go, at most this much at a time
// (more waits for room); a request is never kept waiting for room.
constexpr size_t kSendMost = 4u << 20;
// What is big goes to the agent behind what is small (keys, requests): a
// file saved, in parts of kSavePart, and what programs that are not terminals
// are sent (a language server's text); no more than kBulkMost of it waits at
// once, so that a key waits behind no more than a part of it.
constexpr size_t kSavePart = 256u << 10, kBulkMost = 1u << 20;
// A file fetched from an agent of level 5 (Remote::fetch) comes in parts of
// kFetchPart, each a kReadAt whose answer, with its head, is one frame; no
// more than kFetchFlying of them are asked for at once (enough to keep the
// connection busy while each is answered, few enough that what else it
// carries is not held up long behind them).
constexpr u64 kFetchPart = kPartMost - 4096;
constexpr size_t kFetchFlying = 4;
// One larger than this is shown on the bottom row as it comes (Remote::fetches).
constexpr u64 kFetchShown = 4u << 20;

// The fetches shown, for the bottom row: each a stop of its own.
struct FetchShown {
    RemoteFetch f;
    bool stop = false;
};
std::mutex fetches_mu;
std::vector<FetchShown> fetches_shown;
u64 next_fetch = 1;

}  // namespace

// POSIX cksum's checksum of the bytes (CRC-32, polynomial 0x04C11DB7, over
// the bytes and then their length, complemented): what the bootstrap checks
// the agent it was sent against (cksum is on every Unix; where it is not,
// only the size is checked).
u32 remote_cksum(std::string_view bytes) {
    static const auto table = [] {
        std::array<u32, 256> t{};
        for (u32 i = 0; i < 256; ++i) {
            u32 c = i << 24;
            for (int k = 0; k < 8; ++k) c = c & 0x80000000u ? (c << 1) ^ 0x04C11DB7u : c << 1;
            t[i] = c;
        }
        return t;
    }();
    u32 crc = 0;
    auto put = [&](u8 b) { crc = (crc << 8) ^ table[(crc >> 24) ^ b]; };
    for (const char c : bytes) put(static_cast<u8>(c));
    for (u64 n = bytes.size(); n; n >>= 8) put(static_cast<u8>(n & 0xFF));
    return ~crc;
}

#if !defined(BLIT_NO_REMOTE)
bool is_remote(std::string_view path) { return !path.starts_with('/') && (path.starts_with("ssh://") || hop_scheme(path) || tree_address(path)); }

// (A hop's "host" is "docker:NAME" or "slurm:JOB". An ssh host of such a
// name with a port, ssh://slurm:2222/, is "[slurm]:2222".)
bool split_remote(std::string_view path, std::string* host, std::string* there) {
    if (!is_remote(path)) return false;
    const bool tree = tree_address(path);
    const size_t colon = path.find("://");
    const std::string scheme(path.substr(0, colon));
    path.remove_prefix(colon + 3);
    const size_t slash = path.find('/');
    *host = std::string(path.substr(0, slash));
    *there = slash == std::string_view::npos ? std::string("/") : std::string(path.substr(slash));
    if (host->empty() || host->front() == '-' || host->front() == '+') return false;  // (never one ssh, docker or kubectl would take for an option)
    if (tree) *host = scheme + "://" + *host;  // (as its address: no machine's name has a slash)
    else if (scheme != "ssh") *host = scheme + ":" + *host;
    else if (const HopKind* k = hop_kind(*host)) *host = "[" + std::string(k->scheme) + "]" + host->substr(k->scheme.size());
    return true;
}
#endif

// A host as written in a path ("bench:2222", "me@bench:2222",
// "[fe80::1]:2222"): the host ssh is given, and its port ("" for ssh's own).
void host_port(const std::string& written, std::string* host, std::string* port) {
    *host = written, port->clear();
    const size_t colon = written.rfind(':');
    if (colon == std::string::npos || colon + 1 == written.size() || written.find_first_not_of("0123456789", colon + 1) != std::string::npos) return;
    std::string h = written.substr(0, colon);
    if (h.find(':') != std::string::npos) {  // (an IPv6 address: its port only after brackets)
        if (h.size() < 2 || h.back() != ']') return;
        const size_t open = h.find('[');
        if (open == std::string::npos) return;
        h = h.substr(0, open) + h.substr(open + 1, h.size() - open - 2);
    } else if (h.size() > 2 && h.front() == '[' && h.back() == ']') {  // ("[slurm]:2222": split_remote)
        h = h.substr(1, h.size() - 2);
    }
    *host = h;
    *port = written.substr(colon + 1);
}

std::string remote_prefix(std::string_view host) {
    if (tree_address(host)) return std::string(host);
    if (hop_host(host)) {
        const size_t colon = host.find(':');
        return std::format("{}://{}", host.substr(0, colon), host.substr(colon + 1));
    }
    return std::format("ssh://{}", host);
}

std::string remote_start(std::string_view path, std::string* there) {
    std::string host;
    if (!split_remote(path, &host, there)) return *there = std::string(path), std::string();
    return std::string(path.substr(0, path.find('/', path.find("://") + 3)));
}

std::string_view remote_typed(std::string_view typed) {
    for (size_t at = typed.rfind("://"); at != std::string_view::npos; at = at ? typed.rfind("://", at - 1) : std::string_view::npos) {
        size_t from = at;
        while (from > 0 && std::isalnum(static_cast<unsigned char>(typed[from - 1]))) --from;
        for (; from < at; ++from)
            if (is_remote(typed.substr(from))) return typed.substr(from);
    }
    return typed;
}

std::string path_in(const std::string& root, const std::string& path) {
    if (path.empty() || root.empty() || is_remote(path)) return path;
    if (path[0] != '/') return root + "/" + path;
    std::string host, there;
    return split_remote(root, &host, &there) ? remote_prefix(host) + path : path;
}

std::string typed_path(const std::string& root, const std::string& typed) {
    return typed.empty() || root.empty() || typed[0] == '/' || is_remote(typed) ? typed : root + "/" + typed;
}

bool remote_prompt_keepable(std::string_view prompt) {
    std::string p(prompt);
    for (char& c : p) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const std::string_view once : {"code", "token", "otp", "verif", "passcode", "duo", "response", "one-time", "one time", "challenge", "yubi", "2fa", "mfa"})
        if (p.find(once) != std::string::npos) return false;
    return p.find("password") != std::string::npos || p.find("passphrase") != std::string::npos;
}

std::string remote_path(std::string_view host, std::string_view there) {
    const std::string p = windows_path(there);  // (C:\\x of a Windows machine: /C:/x)
    return std::format("{}{}{}", remote_prefix(host), p.starts_with('/') ? "" : "/", p);
}

std::string program_path() {
    // (As it was when first asked, as blit starts: an update moves the folder
    // it runs from aside and puts the new one in its place, and Linux would
    // then name the one moved, or say that it is deleted.)
    static const std::string at = this_program();
    return at;
}

int remote_askpass(const char* socket_path, const char* prompt) {
    if (const char* kind = std::getenv("SSH_ASKPASS_PROMPT"); kind && std::string_view(kind) == "none") return 0;  // (ssh only telling: touch the security key)
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    if (std::strlen(socket_path) >= sizeof a.sun_path) return 1;
    std::strcpy(a.sun_path, socket_path);
    const int c = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (c < 0 || ::connect(c, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) return 1;
    write_all(c, prompt, std::strlen(prompt));
    ::shutdown(c, SHUT_WR);
    std::string answer;
    char buf[512];
    for (ssize_t k; (k = ::read(c, buf, sizeof buf)) != 0;) {
        if (k > 0) answer.append(buf, static_cast<size_t>(k));
        else if (errno != EINTR) break;
    }
    ::close(c);
    if (answer.empty()) return 1;  // not answered: ssh gives up
    const bool ok = write_all(1, answer.data(), answer.size());
    wipe(answer);
    return ok ? 0 : 1;
}

std::shared_ptr<Remote> remote_for(std::string_view path, std::string* there, int wait_ms, std::stop_token stop) {
    std::string host;
    if (!split_remote(path, &host, there)) return nullptr;
    std::shared_ptr<Remote> r = Remote::get(host);
    if (r->state() == Remote::kReady || (wait_ms > 0 && r->wait_ready(wait_ms, std::move(stop)))) return r;
    return nullptr;
}

namespace {
thread_local u64 asked_until_ns = 0;  // (RemoteUntil's; 0: none)
// A wait of `ms` from now, no longer than that leaves.
int wait_left_ms(int ms) {
    if (!asked_until_ns) return ms;
    const u64 now = now_ns();
    return now >= asked_until_ns ? 0 : static_cast<int>(std::min<u64>(static_cast<u64>(ms), (asked_until_ns - now + 999'999) / 1'000'000));
}
}  // namespace

RemoteUntil::RemoteUntil(u64 until_ns) : was_(std::exchange(asked_until_ns, until_ns)) {}
RemoteUntil::~RemoteUntil() { asked_until_ns = was_; }

PingLook ping_look(u64 now, u64 sent, u64 dead, u64 heard, bool bulk) {
    if (heard >= sent) dead += heard - sent;
    if (now < dead) return {false, static_cast<int>((dead - now) / 1'000'000) + 10};
    return {!bulk, 0};
}

bool remote_coming(std::string_view path) {
    std::string host, there;
    return split_remote(path, &host, &there) && Remote::get(host)->coming();
}

std::string remote_error(std::string_view path) {
    std::string host, there;
    if (!split_remote(path, &host, &there)) return "not on another machine: " + std::string(path);
    std::shared_ptr<Remote> r;
    {
        std::lock_guard lock(registry_mu);
        if (auto it = registry.find(host); it != registry.end()) r = it->second;
    }
    if (tree_address(host)) {
        const std::string name = tree_label(host);
        if (!r || r->state() == Remote::kConnecting) return std::format("still reading {}", name);
        return r->state() == Remote::kFailed ? r->error() : std::format("{} could not be read", name);
    }
    if (!r) return std::format("not connected to {}", host);
    switch (r->state()) {
        case Remote::kConnecting: return std::format("still connecting to {}", hop_label(host));
        case Remote::kFailed: return r->error();
        default: return std::format("no answer from {}", host);
    }
}

// ---------------------------------------------------------------- the connection

namespace {
// How long the agent there waits with nothing to do and nobody attached,
// and with something kept running and nobody attached (Remote::set_agent_times).
u32 agent_idle_s = 600, agent_keep_s = 86400;
// A connection that goes is made again: first at once, then waiting longer
// each time; but no more than kTriesMost connections are begun in kTriesNs
// (a firewall's limit on new connections counts the agent's too: ufw's
// LIMIT blocks after six in 30 s).
constexpr int kTriesMost = 4;
constexpr u64 kTriesNs = 30'000'000'000ull;
constexpr u64 kBackoffMs[] = {500, 2000, 5000, 10'000, 20'000, 30'000, 60'000};
constexpr int kPingEveryS = 3;  // (a connection's latency looked at that often)
// A ping unanswered this long, with nothing else heard from the agent since
// it went, is a link that has gone (a laptop that slept, a change of Wi-Fi
// or VPN): ssh is let go of and the connection made again (the agent kept
// what it runs). Longer on a slow link (four of its round trips); shorter
// for the ping sent at once after the machine woke or the window came to
// the front. (Not while something large is being sent: the ping may be
// behind it. ssh's own keepalive is there for that.)
constexpr u64 kPingDeadNs = 10'000'000'000ull, kProbeDeadNs = 5'000'000'000ull, kBulkGraceNs = 10'000'000'000ull;
// A latency as the status bar shows it: a few ms as it is, then rounded more
// the larger it is (so that it is not drawn again for each ms it wavers by).
i64 latency_shown(i64 ms) { return ms < 0 ? -1 : ms < 20 ? ms : ms < 200 ? ms / 10 * 10 : ms / 50 * 50; }
// A worker that wants the connection waits for it while it is being made
// again: while a try is under way, or the next is this near (the first ones
// after a drop, which a blip's end comes in time for). Once the next is
// further off, it is not waited for (a save just after a drop goes once the
// connection is back; one while the host stays down fails at once).
constexpr u64 kSoonNs = 2'000'000'000ull;

u64 wall_ns() { return static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count()); }

// A tree of a commit or an image that nothing is open on is kept this long after it was last asked for.
constexpr u64 kTreeKeptNs = 60'000'000'000ull;

// What ssh says when it was refused, rather than not reaching the host:
// such a one is not tried again by itself (a login node that asks for a
// second factor is not to be asked over and over).
bool refused(std::string_view said) {
    for (const std::string_view s : {"Permission denied", "Authentication failed", "Too many authentication failures", "Host key verification failed"})
        if (said.find(s) != std::string_view::npos) return true;
    return false;
}

std::string new_session_name() {
    std::random_device rd;
    return std::format("{:08x}{:08x}{:08x}{:08x}", rd(), rd(), static_cast<u32>(::getpid()), static_cast<u32>(now_ns()));
}
}  // namespace

struct Remote::Impl {
    Remote* self = nullptr;
    mutable std::mutex mu;
    std::condition_variable cv;
    // kConnecting, kReady (from the agent's start: calls may go; up once
    // it has said hello, and taken back what it kept), kFailed (the
    // connection went, or could not be made).
    State state = kConnecting;
    bool up = false;
    bool gone = false;  // this connection has gone (or could not be made): the connection's thread lets go of it
    bool dropped = false;  // it went after it was up (and has not been up since)
    u64 failed_ns = 0;  // when it went
    std::string error, progress, home, system;
    std::string agent_file;  // the agent's name there, in `dir`
    // The agent there did not start, or broke off at once, once it was there
    // already (a copy left cut short, or damaged): taken away and copied
    // afresh on the next try, which is made by itself (once, until it is up).
    bool recopy = false, recopied = false;
    // (The connection's thread's.) windows: the host is asked in
    // PowerShell's words (windowshost.hpp), not sh's. Asked in the wrong
    // ones it ends the connection, having said nothing of blit's: it is
    // then asked in the other's, once (other). first_why: why the first failed.
    bool windows = false, windows_known = false, other = false;
    std::string first_why;
    std::string dir;         // where it is kept there (~/.cache/blit, or the host table's agent_dir), as the bootstrap said it
    std::string ssh_errors;  // the last of what ssh said on its error stream
    pid_t ssh = -1;
    std::shared_ptr<Remote> carrier;  // a hop on another machine: that machine's connection, whose agent runs docker exec (or srun...)
    u32 carried = 0;                  // (and the program it runs: what stands for ssh)
    u32 machine_ups = 0;              // that machine's Remote::connection() when it was last asked for
    bool machine_refused = false;     // refused_once, because that machine's was
    bool over = false;                // refused_once, because the job it was in has ended, and all it ran
    int to = -1, from = -1, errs = -1;  // ssh's input (written here), output and errors (read here)
    u32 agent_level = 0;  // what the agent can do (protocol.hpp's kAgentLevel, as it says it)
    bool lasting = false; // the agent outlives the connection (it says so in hello)
    u32 ups = 0;          // how many times it has been up (Remote::connection)
    u32 next_id = 1;
    // The round trip of a request that asks nothing (a look at "/"), made
    // every few seconds while it is up: the latency the status bar shows.
    u32 ping_id = 0;          // the one on its way (0: none)
    u64 ping_sent_ns = 0;
    u64 ping_dead_ns = 0;     // when it is taken as never coming
    i64 latency_ms = -1;      // the last one's (-1: none yet)
    bool probe = false;       // a ping wanted at once, with a short wait (Remote::nudge)
    std::atomic<u64> heard_ns{0};  // when the agent last sent anything
    std::atomic<u64> big_ns{0};    // when something large was last being written to it (its frames' writer)
    std::atomic<bool> writing_big{false};
    // Making it again. The connection's own thread (live) makes it, waits for
    // it to go, and makes it again when it is asked to (get, reconnect,
    // nudge) or by itself, while it is wanted.
    const std::string session = new_session_name();  // blit's name for itself there, the same each time
    bool closing = false;      // closed: made no more
    int stop[2] = {-1, -1};    // written to as it is closed: a wait for ssh's first lines ends then (line), whatever ssh does
    bool ever_up = false;      // it has been up: once it goes, it is made again by itself
    bool refused_once = false; // ssh was refused: not made again until asked to by hand
    bool stopped = false;      // its agent was told to stop: likewise
    bool asked = false;        // a new connection is wanted now
    u64 retry_ns = 0;          // when it is to be made again by itself (0: it is not)
    int backoff = 0;
    std::deque<u64> tries;     // when the last connections were begun
    std::atomic<bool> wanted{false};  // something is open there (Remote::set_wanted)
    // What is to go to ssh's input, in order, written by a thread of its own:
    // nobody waits for a long write (a big file being saved) but whoever
    // waits for its answer. Its own lock, never taken with mu's held the
    // other way round (mu first, then this one, if both).
    struct Out {
        std::string head, tail;  // (tail: a file's text, sent after its request's head without being copied into it)
    };
    std::mutex out_mu;
    std::condition_variable out_cv;  // something to write, or room for more
    std::deque<Out> outq, bulkq;     // (bulkq: what is big, written when nothing waits in outq)
    size_t out_bytes = 0, bulk_bytes = 0;
    u32 next_write = 1;  // (a file written in parts: its number, out_mu)
    bool out_done = false;    // nothing more goes: the writer lets go of ssh's input (and closes it)
    bool out_finish = false;  // what waits still goes, and then the writer closes it (quitting: the goodbye)
    std::jthread writer;
    struct Slot {
        bool done = false, failed = false;
        std::string body;
    };
    std::map<u32, Slot*> pending;
    // The programs running there.
    struct Proc {
        int out_w = -1, err_w = -1, in_r = -1;  // this end of the pipes blit's code was given the other end of
        std::deque<std::pair<int, std::string>> queue;  // output to put into the pipes (stream, bytes); stream 0: the end
        size_t held = 0;      // bytes of output in the queue, or being written into a pipe
        bool paused = false;  // the agent has been told to stop reading its output (kFlow)
        bool in_paused = false;  // and it has told blit to hold what goes to its input (kInFlow)
        bool quiet = false;   // its errors are not wanted (an older agent sends them anyway: they are dropped)
        bool keep = false;    // it outlives the connection (kKeep)
        bool working = false; // as the agent counts it (kWorking)
        u64 had[3] = {0, 0, 0};  // how much of each stream has come (what the agent is told in kResume)
        u32 size[4] = {0, 0, 0, 0};  // its pseudo-terminal's last size asked for (rows, columns, pixels): told again once it is taken back
        bool exited = false, ended = false;
        int status = -1;
        int wake[2] = {-1, -1};  // (written to when pump_in is to stop: its wait on the input ends)
        std::jthread pump_in, pump_out;
        ~Proc() {
            pump_in.request_stop();
            if (pump_in.joinable()) pump_in.join();
            for (const int fd : wake)
                if (fd >= 0) ::close(fd);
        }
    };
    std::map<u32, std::unique_ptr<Proc>> procs;
    u32 next_proc = 1;
    std::condition_variable room;  // a program's held output has been taken (for the reader, when it waits for that)
    size_t held_most = 0;
    std::atomic<u64> frame_most{0};  // the largest frame the agent has sent (with its length), since the connection was made
    // The last frames each way, their heads only (Remote::frames: the
    // agent's messages as a sequence diagram), under their own mutex.
    static constexpr size_t kTrailMost = 2000;
    std::mutex trail_mu;
    std::deque<RemoteFrame> trail;
    void trail_add(bool sent, u8 op, u32 id, u32 size) {
        std::lock_guard lock(trail_mu);
        if (trail.size() >= kTrailMost) trail.pop_front();
        trail.push_back({now_ns(), sent, op, id, size});
    }
    std::jthread live_thread, reader, err_reader;
    std::atomic<bool> live_done{false};  // (live_thread's work is over: it can be joined at once)

    // The questions programs there asked (kAsk) that `which` picks, of this
    // host's: taken out (their boxes close), and answered `how` (kAnswer's)
    // where the agent is still waiting for them (-1: it is not). Neither mu
    // nor asks_mu is held.
    void drop_asks(const std::function<bool(const AskSlot&)>& which, int how) {
        std::vector<AskSlot*> taken;
        {
            std::lock_guard lock(asks_mu);
            for (auto it = pending_asks.begin(); it != pending_asks.end();) {
                AskSlot* a = it->second;
                if (a->agent && a->ask.host == self->host_ && which(*a)) {
                    taken.push_back(a);
                    it = pending_asks.erase(it);
                } else {
                    ++it;
                }
            }
        }
        for (AskSlot* a : taken) {
            if (how >= 0) answer_ask(*a, static_cast<u8>(how), {});
            delete a;
        }
        if (!taken.empty() && notify_fn) notify_fn();
    }
    // kAnswer, for a question a program there asked (on this connection only:
    // one made since has an agent that forgot it).
    void answer_ask(const AskSlot& a, u8 how, const std::string& text) {
        {
            std::lock_guard lock(mu);
            if (a.ups != ups) return;
        }
        Writer w;
        w.u32(a.agent_ask).u8(how).str(text);
        send(kAnswer, w.b);
        wipe(w.b);
    }
    // Whether a question a program there asked is waiting (for live: its time is looked at).
    bool asks_waiting() const {
        std::lock_guard lock(asks_mu);
        for (const auto& [id, a] : pending_asks)
            if (a->agent && a->ask.host == self->host_) return true;
        return false;
    }

    // ---- A tree that is on no machine (treehost.hpp), in place of a connection.
    const bool is_tree;
    std::shared_ptr<TreeHost> tree;  // (null until it has been read)
    std::stop_source tree_stop;
    std::atomic<u64> used_ns{0};     // when it was last asked for
    // The last walks of it, by the number each was given (what grep is asked of).
    struct TreeWalk {
        u32 id = 0;
        std::shared_ptr<TreeHost> tree;
        std::vector<u32> files;
    };
    std::deque<TreeWalk> walks;

    explicit Impl(bool a_tree) : is_tree(a_tree) {}

    std::shared_ptr<TreeHost> read_tree(std::string* why) {
        std::shared_ptr<TreeHost> t = make_tree(self->host_);
        if (!t) return *why = std::format("nothing reads {}", self->host_), nullptr;
        return t->open(tree_stop.get_token(), why) ? t : nullptr;
    }

    // In live()'s place: it is read, and read again when it is asked for after that failed.
    void live_tree() {
        for (;;) {
            {
                std::lock_guard lock(mu);
                if (closing) return;
                state = kConnecting;
                asked = false;
            }
            std::string why;
            std::shared_ptr<TreeHost> t = read_tree(&why);
            {
                std::lock_guard lock(mu);
                if (closing) return;
                state = t ? kReady : kFailed;
                up = t != nullptr;
                error = why;
                failed_ns = now_ns();
                if (t) ++ups;
                tree = std::move(t);
            }
            cv.notify_all();
            if (notify_fn) notify_fn();
            std::unique_lock lock(mu);
            cv.wait(lock, [&] { return closing || asked; });
        }
    }

    // It, to ask something of (null: not read). `now`: read again first, if
    // what it is of has changed since (an image built again).
    std::shared_ptr<TreeHost> held(bool now = false) {
        std::shared_ptr<TreeHost> t;
        {
            std::lock_guard lock(mu);
            t = tree;
        }
        used_ns = now_ns();
        if (!t || !now || !t->stale()) return t;
        std::string why;
        std::shared_ptr<TreeHost> again = read_tree(&why);
        if (!again) return t;  // (half written, say: as it was, until it can be read)
        std::lock_guard lock(mu);
        return tree = std::move(again);
    }

    // Why nothing is changed, or run, in it.
    std::string refused_there() const { return tree_label(self->host_) + " is only to read"; }

    // Made again now (mu is held): connecting from here on, as far as anyone
    // asking can tell (the connection's thread is woken to do it).
    void again_now() {
        asked = true;
        state = kConnecting;
        progress = std::format("{} to {}", ever_up ? "reconnecting" : "connecting", hop_label(self->host_));
    }

    // Whether it is being made, or is about to be: worth waiting for.
    bool coming() const {
        std::lock_guard lock(mu);
        return coming_locked();
    }
    bool coming_locked() const {
        return state == kConnecting || (state == kReady && !up) || (retry_ns && (retry_ns == ~0ull || retry_ns <= now_ns() + kSoonNs)) || asked;
    }

    // How many times that host's connection has been up, if it is now (0: it is not).
    static u32 machine_up(const std::string& host) {
        std::shared_ptr<Remote> r;
        {
            std::lock_guard lock(registry_mu);
            if (auto it = registry.find(host); it != registry.end()) r = it->second;
        }
        return r && r->state() == Remote::kReady ? r->connection() : 0;
    }

    // Whether it is to be made again by itself when it goes (mu is held).
    bool again_by_itself() const {
        if (recopy && !refused_once && !stopped && !closing) return true;
        if (!ever_up || refused_once || stopped || closing) return false;
        for (const auto& [id, p] : procs)
            if (p->keep && !p->exited) return true;
        return wanted.load();
    }

    // The connection has gone, or could not be made. What waits for an
    // answer fails; what it was running fails with it, but what the agent
    // keeps running, which waits for the connection to come back.
    void fail(const std::string& why) {
        {
            std::lock_guard lock(mu);
            if (gone) return;
            log_line(self->host_, std::format("{}: {}", up ? "gone" : "failed", why));
            state = kFailed;
            // (While it is being made again after it went, why it went is
            // what is said, until it is refused.)
            if (up) dropped = true;
            if (up || !dropped || refused_once) error = why;
            up = false;
            gone = true;
            failed_ns = now_ns();
            retry_ns = again_by_itself() ? ~0ull : 0;  // (when: decided once the connection has been let go of)
            for (auto& [id, slot] : pending) slot->done = slot->failed = true;
            for (auto& [id, p] : procs)
                if (!p->exited && !(p->keep && lasting && !closing && !stopped && !over)) {
                    p->exited = true;
                    p->status = -1;
                    p->queue.push_back({0, {}});
                }
        }
        cv.notify_all();
        room.notify_all();
        stop_writing();
        if (notify_fn) notify_fn();
    }

    // Nothing more is written: what waits to go is dropped (but when it is
    // to finish: quitting's goodbye), and the writer closes ssh's input once
    // what it is writing now has gone (or failed). True if there is a
    // writer to do that.
    bool stop_writing() {
        bool writing;
        {
            std::lock_guard lock(out_mu);
            out_done = true;
            if (!out_finish) {
                outq.clear();
                bulkq.clear();
                out_bytes = bulk_bytes = 0;
            }
            writing = writer.joinable();
        }
        out_cv.notify_all();
        return writing;
    }

    void write_frames() {
        bool broken = false;  // (ssh has gone: the reader says so; until then what comes is dropped)
        for (;;) {
            Out o;
            bool bulk;
            {
                std::unique_lock lock(out_mu);
                out_cv.wait(lock, [&] { return out_done || !outq.empty() || !bulkq.empty(); });
                if (outq.empty() && bulkq.empty()) break;
                if (out_done && !out_finish) break;
                bulk = outq.empty();  // (what is small first)
                std::deque<Out>& q = bulk ? bulkq : outq;
                o = std::move(q.front());
                q.pop_front();
            }
            const bool big = o.head.size() + o.tail.size() > (64u << 10);
            if (big) writing_big = true;
            if (!broken) broken = !write_all(to, o.head.data(), o.head.size()) || !write_all(to, o.tail.data(), o.tail.size());
            if (big) big_ns = now_ns(), writing_big = false;
            {
                std::lock_guard lock(out_mu);
                size_t& bytes = bulk ? bulk_bytes : out_bytes;
                bytes -= std::min(bytes, o.head.size() + o.tail.size());
            }
            out_cv.notify_all();
        }
        ::close(to);
    }

    // A frame, to go when those before it in its queue have (tail: more of
    // it, after head; bulk: the queue of what is big, which goes when nothing
    // else waits). may_wait: the caller waits while much is waiting to go
    // already (a program's input, a file's parts); a request, or anything from
    // the main thread, never does. False if nothing more goes on this connection.
    bool enqueue(std::string head, std::string tail = {}, bool may_wait = false, bool bulk = false) {
        {
            std::unique_lock lock(out_mu);
            size_t& bytes = bulk ? bulk_bytes : out_bytes;
            if (may_wait) out_cv.wait(lock, [&] { return out_done || bytes < (bulk ? kBulkMost : kSendMost); });
            if (out_done) return false;
            bytes += head.size() + tail.size();
            if (head.size() >= 9) {  // (u32 length, u8 op, u32 id, little-endian)
                Reader h(head.data(), 9);
                const u32 len = h.u32();
                const u8 op = h.u8();
                trail_add(true, op, h.u32(), len >= 5 ? len - 5 : 0);
            }
            (bulk ? bulkq : outq).push_back({std::move(head), std::move(tail)});
        }
        out_cv.notify_all();
        return true;
    }

    void set_progress(std::string what) {
        if (!what.empty()) log_line(self->host_, what);
        {
            std::lock_guard lock(mu);
            progress = std::move(what);
        }
        if (notify_fn) notify_fn();
    }

    // A line of the bootstrap's text (not the newline), waiting no longer
    // than ms, and not past the connection being closed (an ssh that does
    // not end on SIGTERM would have held quitting up for ms).
    bool line(std::string* out, int ms) {
        out->clear();
        for (;;) {
            pollfd p[2] = {{from, POLLIN, 0}, {stop[0], POLLIN, 0}};
            if (::poll(p, stop[0] >= 0 ? 2 : 1, ms) <= 0 || (p[1].revents & POLLIN)) return false;
            char c;
            const ssize_t k = ::read(from, &c, 1);  // (one at a time: what follows the last line is the agent's)
            if (k <= 0) return false;
            if (c == '\n') return true;
            *out += c;
        }
    }

    // The connection's own thread: it makes the connection, waits for it to
    // go, and makes it again (when asked, or by itself while it is wanted).
    void live() {
        for (;;) {
            // No more than kTriesMost begun in kTriesNs.
            {
                std::unique_lock lock(mu);
                for (;;) {
                    while (!tries.empty() && now_ns() - tries.front() >= kTriesNs) tries.pop_front();
                    if (closing || static_cast<int>(tries.size()) < kTriesMost) break;
                    if (retry_ns) retry_ns = tries.front() + kTriesNs;  // (by itself: when it will be, for those waiting)
                    cv.wait_for(lock, std::chrono::nanoseconds(tries.front() + kTriesNs - now_ns()));
                }
                if (closing) return;
                tries.push_back(now_ns());
                state = kConnecting;
                up = false;
                gone = false;
                retry_ns = 0;
                asked = false;
                ssh_errors.clear();
            }
            {
                std::lock_guard lock(out_mu);
                out_done = false;
                outq.clear();
                bulkq.clear();
                out_bytes = bulk_bytes = 0;
            }
            if (notify_fn) notify_fn();
            connect();
            {
                // While it is up, a ping every few seconds (the first at
                // once): its round trip is the latency shown. One that
                // goes unanswered, with nothing else heard meanwhile, is a
                // link that has gone: made again at once, rather than after
                // ssh's own keepalive gives up. A machine that slept (the
                // wall clock went on where this one did not), or the window
                // come to the front, sends one at once, waited for less.
                std::unique_lock lock(mu);
                latency_ms = -1;
                ping_id = 0;
                u64 wall = wall_ns(), mono = now_ns();
                while (!gone) {
                    const u64 w2 = wall_ns(), m2 = now_ns();
                    const bool woke = static_cast<i64>(w2 - wall) - static_cast<i64>(m2 - mono) > 5'000'000'000ll;
                    wall = w2, mono = m2;
                    const bool soon = std::exchange(probe, false) || woke;
                    if (woke) log_line(self->host_, "this machine woke: the link looked at");
                    if (soon && ping_id) ping_id = 0;  // (one on its way from before: its answer not waited for)
                    if (state == kReady && up && !ping_id) {
                        Writer w;
                        if (agent_level < 13) w.str("/");  // (an older agent: a look at "/", which its loop answers)
                        ping_id = next_id++;
                        ping_sent_ns = now_ns();
                        ping_dead_ns = ping_sent_ns + std::max<u64>(soon ? kProbeDeadNs : kPingDeadNs, static_cast<u64>(std::max<i64>(latency_ms, 0)) * 4'000'000ull);
                        enqueue(frame_head(agent_level >= 13 ? kPing : kStat, ping_id, w.b, 0));
                    }
                    const bool bulk = writing_big.load() || now_ns() - big_ns.load() <= kBulkGraceNs;
                    const PingLook look = ping_id && up ? ping_look(now_ns(), ping_sent_ns, ping_dead_ns, heard_ns.load(), bulk) : PingLook{};
                    if (look.dead) {
                        const u64 waited = (now_ns() - std::max(ping_sent_ns, heard_ns.load())) / 1'000'000'000ull;
                        lock.unlock();
                        fail(std::format("no answer from {} for {} s: the link has gone", self->host_, waited));
                        lock.lock();
                        break;
                    }
                    // (A question a program there asked: its time looked at a few times a second.)
                    const bool asks = asks_waiting();
                    auto wait = asks ? std::chrono::milliseconds(250) : std::chrono::milliseconds(1000 * (up ? kPingEveryS : 1));
                    if (look.wait_ms) wait = std::min(wait, std::chrono::milliseconds(look.wait_ms));
                    cv.wait_for(lock, wait, [&] { return gone || probe; });
                    if (!gone && ping_id && notify_fn) notify_fn();  // (still unanswered: the bar shows how long it has waited)
                    if (asks || asks_waiting()) {
                        lock.unlock();
                        const u64 now = now_ns();
                        drop_asks([now](const AskSlot& a) { return now >= a.until_ns; }, kTimedOut);
                        lock.lock();
                    }
                }
                ping_id = 0;
            }
            let_go();
            // Again: when asked, or by itself after a wait that grows.
            std::unique_lock lock(mu);
            if (closing) return;
            const bool by_itself = again_by_itself();
            retry_ns = 0;
            if (by_itself) {
                const u64 wait = kBackoffMs[std::min<size_t>(static_cast<size_t>(backoff), std::size(kBackoffMs) - 1)];
                ++backoff;
                retry_ns = now_ns() + wait * 1'000'000;
            }
            progress = by_itself ? std::format("reconnecting to {}", hop_label(self->host_)) : std::string();
            lock.unlock();
            if (notify_fn) notify_fn();
            lock.lock();
            // (A machine that slept: the wall clock has gone on where this one
            // did not. Woken, it tries again at once.)
            u64 wall = wall_ns(), mono = now_ns();
            const std::string machine = hop_machine(self->host_);
            while (!closing && !asked && !(retry_ns && now_ns() >= retry_ns)) {
                cv.wait_for(lock, std::chrono::milliseconds(machine.empty() ? 1000 : 250));
                // (The machine on the way to it is back: tried at once.)
                if (!machine.empty() && (retry_ns || machine_refused)) {
                    lock.unlock();
                    const u32 ups_now = machine_up(machine);
                    lock.lock();
                    if (ups_now && ups_now != machine_ups) {
                        if (std::exchange(machine_refused, false)) refused_once = false;
                        machine_ups = ups_now;
                        if (again_by_itself()) break;
                    }
                }
                const u64 w2 = wall_ns(), m2 = now_ns();
                if (retry_ns && static_cast<i64>(w2 - wall) - static_cast<i64>(m2 - mono) > 5'000'000'000ll) break;
                wall = w2, mono = m2;
            }
            if (closing) return;
        }
    }

    // What one connection had: ssh, and the threads that served it.
    void let_go() {
        drop_asks([](const AskSlot&) { return true; }, -1);  // (the agent answers their askpasses itself, the connection gone)
        pid_t pid;
        std::shared_ptr<Remote> by;
        u32 carried_proc = 0;
        {
            std::lock_guard lock(mu);
            pid = ssh;
            ssh = -1;
            by = std::move(carrier);
            carried_proc = std::exchange(carried, 0);
        }
        if (by && carried_proc) {  // (its input closed by the writer, it ends; else it is made to)
            if (writer.joinable()) writer.join();
            else if (to >= 0) ::close(to);
            to = -1;
            by->end(carried_proc, 0, 1000);
        }
        if (pid > 0) {
            // ssh ends once its input has (the writer closes it); else it is
            // told to, and then made to: an ssh (or what stands in for one)
            // that is past hearing SIGTERM never holds up quitting.
            (void)process_end({.pid = pid}, 1000, 200);
        }
        if (writer.joinable()) writer.join();
        else if (to >= 0) ::close(to);
        if (reader.joinable()) reader.join();
        if (err_reader.joinable()) err_reader.join();
        if (from >= 0) ::close(from);
        if (errs >= 0) ::close(errs);
        to = from = errs = -1;
        std::lock_guard lock(out_mu);
        out_finish = false;
    }

    void connect() {
        if (!std::exchange(windows_known, true)) windows = windows_host(self->host_);
        first_why.clear();
        other = false;
        connect_once();
        if (!other) return;
        let_go();
        {
            std::lock_guard lock(mu);
            ssh_errors.clear();
        }
        windows = !windows;
        log_line(self->host_, windows ? "no sh there: asked as a Windows machine" : "no PowerShell there: asked with sh");
        connect_once();
        // (Neither: with sh first again the next time.)
        std::lock_guard lock(mu);
        if (gone && !up && !first_why.empty()) windows = false;
    }

    // Whether the connection ended there with nothing of blit's said, as it
    // does where the words it was asked in are another system's: ssh was let
    // in (its own failures are 255), and what ran there ended at once.
    bool other_words(const std::string& why) {
        if (!first_why.empty() || hop_host(self->host_)) return false;
        pid_t pid;
        {
            std::lock_guard lock(mu);
            if (closing || refused_once) return false;
            pid = ssh;
        }
        int st = 0;
        pid_t ended = 0;
        for (int i = 0; i < 100 && pid > 0 && (ended = ::waitpid(pid, &st, WNOHANG)) == 0; ++i) ::usleep(10'000);
        if (ended != pid || pid <= 0) return false;
        {
            std::lock_guard lock(mu);
            ssh = -1;
        }
        if (!WIFEXITED(st) || WEXITSTATUS(st) == 255) return false;
        first_why = why;
        return other = true;
    }

    void connect_once() {
        const std::string& host = self->host_;
        // ssh, with its input, output and errors on pipes here.
        const char* ssh_env = std::getenv("BLIT_SSH");  // (the tests' stand-in for ssh)
        // ssh's questions (a password, a passphrase, a new host's key) come
        // to blit, which shows them; with nobody to ask, ssh asks nothing.
        std::unique_ptr<AskServer> asking;
        std::string program;
        {
            std::lock_guard lock(registry_mu);
            program = askpass_program;
        }
        if (!program.empty()) {
            asking = std::make_unique<AskServer>(host, notify_fn);
            if (!asking->ok()) asking.reset();
        }
        std::string ssh_host, port;  // (ssh://host:2222/…: its port)
        host_port(host, &ssh_host, &port);
        RemoteHost hs;
        {
            std::lock_guard lock(registry_mu);
            hs = host_settings_locked(host);
        }
        const HopKind* const hop = hop_kind(host);
        if (hop && hop->same_home && hs.agent_dir.empty()) hs.agent_dir = hop_agent_folder(host);
        const std::string boot = (hop && hop->keeps_env ? "d=\"" + agent_folder(hs.agent_dir) + "\"; " + std::string(kHopShell) : std::string()) + bootstrap(hs.agent_dir);
        std::vector<std::string> words = {ssh_env && *ssh_env ? ssh_env : "ssh", "-T", "-o", asking ? "BatchMode=no" : "BatchMode=yes", "-o", "ServerAliveInterval=15",
                                          "-o", "ServerAliveCountMax=2", "-o", "ConnectTimeout=20"};
        // (No ControlMaster of ~/.ssh/config's, unless the host's settings
        // say so: after a change of network a persisted master keeps its dead
        // connection, and each new ssh would wait on it. blit keeps one ssh
        // and a lasting agent, so a master gains it little.)
        if (!hs.control_master) words.insert(words.end(), {"-o", "ControlMaster=no", "-o", "ControlPath=none"});
        if (!port.empty()) words.insert(words.end(), {"-p", port});
        // (The ssh agent here forwarded: git's pushes and ssh there use the
        // keys on this computer, which never leave it.)
        if (hs.forward_agent) words.insert(words.end(), {"-o", "ForwardAgent=yes"});
        std::string via;  // (the agent started under these: srun into a job's node; no ' in them)
        for (const std::string& w : hs.via) via += "'" + w + "' ";
        words.insert(words.end(), {"--", ssh_host, windows ? windows_bootstrap(hs.agent_dir) : std::format(":;exec {}/bin/sh -c '{}'", via, boot)});
        // (":;": to cmd.exe the line is then a label, and it does nothing,
        // rather than what it makes of the rest.)
        const std::string machine = hop_machine(host);
        if (hop) {  // a container, a pod or a job's node: the same, through docker exec, srun... (nothing to ask)
            std::vector<std::string> hold;
            if (hop->holds) {
                std::vector<std::string> names;
                for (const AgentBinary& a : agent_binaries()) names.push_back(agent_name(a.bytes, a.system));
                // (Of two for one system, the last is the one used: handshake.)
                hold = {"/bin/sh", "-c", hop_hold(host, agent_folder(hs.agent_dir), names)};
            }
            words = hop_exec(host, hs.user, {"/bin/sh", "-c", hop->job ? job_bootstrap(*hop, host, hs.agent_dir) : boot}, !machine.empty(), hold);
            asking.reset();
        }
        if (hop && !machine.empty()) {
            // On another machine (docker://NAME@HOST/path): run there by that
            // machine's agent, over its connection, its pipes standing for
            // ssh's. (The program as a login shell there finds it.)
            log_line(host, std::format("{} on {}, by its agent", hop->called, machine));
            set_progress(std::format("{} to {}", ever_up ? "reconnecting" : "connecting", machine));
            std::shared_ptr<Remote> by = Remote::get(machine);
            bool ready = by->wait_ready(0);
            for (int waited = 0; !ready && waited < 60'000 && by->impl_->coming(); waited += 200) {
                bool closed;
                {
                    std::lock_guard lock(mu);
                    closed = closing;
                }
                if (closed) return fail("closed");
                ready = by->wait_ready(200);
            }
            {
                std::lock_guard lock(mu);
                machine_ups = by->connection();
            }
            if (!ready) {
                bool for_good;  // (refused, or its agent stopped: this one waits for it to be connected by hand, too)
                {
                    std::lock_guard lock(by->impl_->mu);
                    for_good = by->impl_->refused_once || by->impl_->stopped;
                }
                std::lock_guard lock(mu);
                refused_once = machine_refused = for_good;
                if (!tries.empty()) tries.pop_back();  // (nothing was begun: not one of the few in a while)
            }
            if (!ready) {
                const std::string why = by->error();
                const std::string said = std::format("cannot connect to {}", machine);
                return fail(why.starts_with(said) ? why : std::format("{}: {}", said, why.empty() ? std::string("no answer") : why));
            }
            const bool windows_there = by->windows();
            if (hop->windows && !windows_there) {
                {
                    std::lock_guard lock(mu);
                    refused_once = true;
                }
                return fail(std::format("{} has no {}: it is not a Windows machine", machine, hop->program));
            }
            const std::vector<std::string> run = {"/bin/sh", "-c", hop->job ? job_bootstrap(*hop, host, hs.agent_dir) : boot};
            if (windows_there) words = hop_exec_windows(host, hs.user, run);
            const std::vector<std::string> env = hop->windows ? std::vector<std::string>{"WSL_UTF8=1"} : std::vector<std::string>();
            RemoteProc p;
            p.bare = true;
            std::string why_not;
            if (hop->idles) {  // (what keeps it from being stopped, started by that machine apart from this connection)
                RemoteProc stay;
                stay.bare = true, stay.errors = false;
                std::vector<std::string> apart = {by->agent_path(), "--apart"};
                const std::vector<std::string> w = hop_exec_windows(host, hs.user, {"/bin/sh", "-c", std::string(kHopStay), "blit-hop-stay"});
                apart.insert(apart.end(), w.begin(), w.end());
                if (by->spawn(apart, {}, env, &stay, &why_not)) by->wait(stay.id, 10'000);
                else log_line(host, "nothing keeps it running once blit has gone: " + why_not);
                for (const int fd : {stay.in, stay.out, stay.err})
                    if (fd >= 0) ::close(fd);
            }
            if (!by->spawn(words, {}, env, &p, &why_not)) return fail(std::format("cannot run {} on {}: {}", hop->program, machine, why_not));
            {
                std::lock_guard lock(mu);
                carrier = by;
                carried = p.id;
            }
            to = p.in, from = p.out, errs = p.err;
            return handshake(nullptr);
        }
        {
            std::string said;  // (the command, but for the bootstrap's script)
            for (size_t i = 0; i + 1 < words.size(); ++i) said += (i ? " " : "") + words[i];
            log_line(host, said + " <bootstrap>");
            if (!hop) net_log("connection to another machine (ssh)", host);
            if (!hs.agent_dir.empty()) log_line(host, "the agent kept in " + hs.agent_dir);
            if (!hs.via.empty() && !hop) {
                std::string v;
                for (const std::string& x : hs.via) v += (v.empty() ? "" : " ") + x;
                log_line(host, "the agent started under " + v);
            }
            if (!hs.wrap.empty() || !hs.env.empty()) {
                std::string w;
                for (const std::string& x : hs.wrap) w += (w.empty() ? "" : " ") + x;
                log_line(host, std::format("programs started{}{}", w.empty() ? "" : " under " + w, hs.env.empty() ? "" : std::format(" with {} variable{}", hs.env.size(), hs.env.size() == 1 ? "" : "s")));
            }
        }
        std::vector<std::string> env_words;
        for (char** e = environ; e && *e; ++e) {
            const std::string_view v(*e);
            if (asking && (v.starts_with("SSH_ASKPASS=") || v.starts_with("SSH_ASKPASS_REQUIRE=") || v.starts_with("BLIT_ASKPASS_SOCKET="))) continue;
            env_words.emplace_back(v);
        }
        if (asking) {
            env_words.push_back("SSH_ASKPASS=" + program);
            env_words.push_back("SSH_ASKPASS_REQUIRE=force");
            env_words.push_back("BLIT_ASKPASS_SOCKET=" + asking->path());
        }
        ProcessSpec spec;
        spec.argv = words;
        spec.env = &env_words;
        spec.in = spec.out = spec.err = Stdio::kPipe;
        Process p;
        const bool started = process_start(spec, &p);
        const int rc = started ? 0 : errno;
        {
            std::lock_guard lock(mu);
            ssh = p.pid;
        }
        if (!started)  // (ssh, or a hop's program: which, where it is not installed)
            return fail(rc == ENOENT && words[0].find('/') == std::string::npos ? not_installed(words[0], {}) : std::format("cannot run {}: {}", words[0], std::strerror(rc)));
        to = p.in, from = p.out, errs = p.err;
        handshake(std::move(asking));
    }

    // The bootstrap's lines, the agent copied if it is not there, and its
    // hello: on ssh's pipes (or a hop's program's, run here or by another
    // machine's agent).
    void handshake(std::unique_ptr<AskServer> asking) {
        const std::string& host = self->host_;
        const std::string called = hop_label(host);
        const HopKind* const hop = hop_kind(host);
        // What ssh says goes nowhere until it is needed to say why something failed.
        err_reader = jthread_start([this] {
            char buf[4096];
            std::string part;  // (a line not yet ended, for the log)
            for (ssize_t k; (k = ::read(errs, buf, sizeof buf)) > 0;) {
                part.append(buf, static_cast<size_t>(k));
                for (size_t nl; (nl = part.find('\n')) != std::string::npos; part.erase(0, nl + 1)) {
                    std::string_view l(part.data(), nl);
                    if (l.ends_with('\r')) l.remove_suffix(1);
                    if (!l.empty() && !powershell_aside(l)) log_line(self->host_, std::format("ssh: {}", l));
                }
                if (part.size() > 4096) part.clear();
                std::lock_guard lock(mu);
                ssh_errors.append(buf, static_cast<size_t>(k));
                if (ssh_errors.size() > 4096) ssh_errors.erase(0, ssh_errors.size() - 4096);
            }
        });
        auto why = [&](std::string_view what) {
            ::usleep(100'000);  // (ssh's own reason may come just after)
            std::lock_guard lock(mu);
            std::string said = ssh_errors;
            if (hop) {
                if (!hop->over.empty() && said.find(hop->over) != std::string::npos) refused_once = over = true;
                if (hop_missing(*hop, said)) return not_installed(hop->program, hop_machine(self->host_));
                said = hop_why(*hop, said);
            }
            if (refused(said)) refused_once = true;
            for (;;) {  // (its last line that says anything)
                while (!said.empty() && (said.back() == '\n' || said.back() == '\r')) said.pop_back();
                const size_t nl = said.rfind('\n'), at = nl == std::string::npos ? 0 : nl + 1;
                if (powershell_aside(std::string_view(said).substr(at))) said.resize(at);
                else {
                    said.erase(0, at);
                    break;
                }
            }
            return said.empty() ? std::string(what) : std::format("{}: {}", what, said);
        };
        set_progress(std::format("{} to {}", ever_up ? "reconnecting" : "connecting", called));
        std::string l;
        do {  // (a person typing a password may take a while; so may a Nix shell being built)
            if (!line(&l, asking || (hop && hop->slow) ? 600'000 : 30'000)) {
                const std::string said = why(std::format("cannot connect to {}", called));
                if (other_words(said)) return;
                return fail(first_why.empty() ? said : first_why);
            }
            if (l.starts_with("BLIT-DIR ")) {
                std::lock_guard lock(mu);
                dir = l.substr(9);
            } else if (hop_host(host) && !l.starts_with("BLIT")) {
                // (Why it cannot, said as its output: wsl.exe does, and may in UTF-16.)
                std::erase_if(l, [](char c) { return c == '\0' || c == '\r'; });
                std::lock_guard lock(mu);
                if (!l.empty() && ssh_errors.size() < 4096) ssh_errors += l + "\n";
            }
        } while (!l.starts_with("BLIT "));
        asking.reset();  // (in: ssh has nothing more to ask)
        const std::string said_sys = l.substr(5);
        // (Git for Windows's sh, a Windows machine's shell: its names for it.)
        const std::string sys = windows_system(said_sys) ? "Windows x86_64" : said_sys;
        if (!hop_host(host)) windows_host_note(host, windows);
        const AgentBinary* agent = nullptr;
        const std::vector<AgentBinary> agents = agent_binaries();
        for (const AgentBinary& a : agents)
            if (a.system == sys) agent = &a;
        if (!agent) return fail(std::format("blit has no agent for {} ({})", called, sys));
        const std::string file = agent_name(agent->bytes, agent->system);
        bool again;
        {
            std::lock_guard lock(mu);
            agent_file = file;
            again = std::exchange(recopy, false);
            recopied |= again;
        }
        if (again) log_line(host, "the agent there taken away, to be copied again");
        const std::string name = file + (again ? " again\n" : "\n");
        if (!write_all(to, name.data(), name.size()) || !line(&l, 30'000)) return fail(why(std::format("{} stopped answering", called)));
        const bool had = l == "BLIT-HAVE";
        if (l == "BLIT-NEED") {
            set_progress(std::format("copying blit's agent to {}", called));
            if (!hop || !hop->here || !hop_machine(host).empty()) net_log(std::format("blit's agent copied there ({} bytes)", agent->bytes.size()), host);
            const std::string size = std::format("{} {}\n", agent->bytes.size(), windows ? sha256_hex(agent->bytes) : std::to_string(remote_cksum(agent->bytes)));
            if (!write_all(to, size.data(), size.size()) || !write_all(to, agent->bytes.data(), agent->bytes.size()) || !line(&l, 120'000))
                return fail(why(std::format("cannot copy blit's agent to {}", called)));
        } else if (l == "BLIT-HAVE" && !line(&l, 30'000)) {
            return fail(why(std::format("{} stopped answering", called)));
        }
        if (l != "BLIT-START") return fail(why(std::format("cannot start blit's agent on {}", called)));
        frame_most = 0;
        reader = jthread_start([this] { read_frames(); });
        {
            std::lock_guard lock(out_mu);
            if (!out_done) writer = jthread_start([this] { write_frames(); });  // (from here on, only it writes to ssh)
        }
        // Hello: the agent's version, and where home is there; and blit's
        // name for itself there, which the agent keeps what it ran under.
        std::string body;
        Writer w;
        u32 idle = agent_idle_s;
        if (const char* e = std::getenv("BLIT_AGENT_IDLE"); e && *e) idle = static_cast<u32>(std::max(1, std::atoi(e)));  // (the tests')
        w.u32(kHelloFirst).u32(kBlitLevel).str(session).u32(idle).u32(agent_keep_s);
        // One that was there already and broke off at once (it could not
        // run, or said what is not a frame): copied afresh next time. (A
        // link that drops is slower to be seen than this.) Looked at with mu
        // held, whether its end is seen before hello is asked or after.
        const u64 asked_ns = now_ns();
        auto broke_off = [&] {
            if (had && !recopied && !closing && gone && now_ns() - asked_ns < 10'000'000'000ull) {
                recopy = true;
                retry_ns = ~0ull;  // (made again by itself: decided once the connection has been let go of)
                log_line(host, "the agent there did not start: it is copied again");
            }
        };
        {
            std::lock_guard lock(mu);
            if (gone) return broke_off();  // (closed meanwhile, or the agent ended at once)
            state = kReady;  // (for the call: set back below if it fails)
        }
        if (!call(kHello, w.b, &body, 30'000)) {
            {
                std::lock_guard lock(mu);
                broke_off();
            }
            return fail(why(std::format("blit's agent on {} did not answer", called)));
        }
        const u64 hello_ms = (now_ns() - asked_ns) / 1'000'000;
        Reader r(body.data(), body.size());
        const std::string version = r.str();  // "blit-agent 2"
        u32 level = static_cast<u32>(std::atoi(version.c_str() + std::min(version.size(), version.find_last_of(' ') + 1)));
        // (BLIT_AGENT_LEVEL: the tests' way to meet an agent from before what a level brings.)
        if (const char* as = std::getenv("BLIT_AGENT_LEVEL"); as && *as) level = std::min(level, static_cast<u32>(std::atoi(as)));
        const std::string home_there = r.str(), system_there = r.str();
        r.u32();
        const bool lasts = level >= 4 && r.n > 0 && r.u8() != 0;
        // What it kept running, taken back: what each wrote meanwhile comes
        // after the answer. (One it does not have is gone: the machine
        // restarted, or it was the agent of one connection.)
        std::vector<u32> kept;
        {
            std::lock_guard lock(mu);
            for (const auto& [id, p] : procs)
                if (p->keep && !p->exited) kept.push_back(id);
        }
        std::vector<u32> lost;
        if (lasts) {
            Writer k;
            k.u32(static_cast<u32>(kept.size()));
            {
                std::lock_guard lock(mu);
                for (const u32 id : kept) k.u32(id).u64(procs[id]->had[1]).u64(procs[id]->had[2]);
            }
            std::string answer;
            if (!call(kResume, k.b, &answer, 30'000)) return fail(why(std::format("blit's agent on {} did not answer", called)));
            Reader a(answer.data(), answer.size());
            for (u32 n = a.u32(); n > 0 && a.ok; --n) {
                const u32 id = a.u32();
                if (!a.u8()) lost.push_back(id);
            }
        } else {
            lost = kept;
        }
        std::vector<std::string> sizes;  // (kResize's, for each taken back: a size asked for while the connection was down never went)
        {
            std::lock_guard lock(mu);
            for (const u32 id : lost)
                if (auto it = procs.find(id); it != procs.end() && !it->second->exited) {
                    it->second->exited = true;
                    it->second->status = -1;
                    it->second->queue.push_back({0, {}});
                }
            for (const u32 id : kept)
                if (auto it = procs.find(id); it != procs.end() && !it->second->exited && it->second->size[0]) {
                    const u32* z = it->second->size;
                    Writer rs;
                    rs.u32(id).u32(z[0]).u32(z[1]);
                    if (z[2] && z[3]) rs.u32(z[2]).u32(z[3]);
                    sizes.push_back(std::move(rs.b));
                }
            agent_level = level;
            lasting = lasts;
            home = home_there;
            system = system_there;
            progress.clear();
            up = true;
            ++ups;
            log_line(self->host_, std::format("up: {} ({}), level {}, {}; hello answered in {} ms", version, system_there, level, lasts ? "lasting" : "for this connection", hello_ms));
            ever_up = true;
            recopied = false;
            dropped = false;
            error.clear();
            backoff = 0;
        }
        for (const std::string& rs : sizes) send(kResize, rs);
        cv.notify_all();
        if (notify_fn) notify_fn();
    }

    void read_frames() {
        std::string body;
        for (;;) {
            char head[4];
            if (!read_all(from, head, 4)) break;
            const u32 size = Reader(head, 4).u32();
            if (size < 5 || size > kFrameMost) break;
            if (size + 4ull > frame_most.load(std::memory_order_relaxed)) frame_most.store(size + 4ull, std::memory_order_relaxed);
            body.resize(size);
            if (!read_all(from, body.data(), size)) break;
            heard_ns = now_ns();
            Reader f(body.data(), size);
            const u8 op = f.u8();
            const u32 id = f.u32();
            const std::string_view rest = std::string_view(body).substr(5);
            trail_add(false, op, id, size - 5);
            if (op == kReply) {
                std::lock_guard lock(mu);
                if (id && id == ping_id) {  // (the ping: its round trip kept; the status bar told when it shows another number)
                    const i64 was = latency_ms;
                    latency_ms = static_cast<i64>((now_ns() - ping_sent_ns) / 1'000'000);
                    ping_id = 0;
                    if (latency_shown(was) != latency_shown(latency_ms) && notify_fn) notify_fn();
                    continue;
                }
                if (auto it = pending.find(id); it != pending.end()) {
                    it->second->body = rest;
                    it->second->done = true;
                }
                cv.notify_all();
            } else if (op == kPart) {  // (a large reply, a piece at a time: put together here, and done with the last)
                Reader r(rest.data(), rest.size());
                const bool last = r.u8() != 0;
                const u32 k = r.u32();
                std::lock_guard lock(mu);
                bool ended = last;
                if (auto it = pending.find(id); it != pending.end() && !it->second->done) {
                    std::string& b = it->second->body;
                    const size_t piece = std::min<size_t>(k, r.n);
                    if (b.size() + piece > kFrameMost) {  // (more than any reply is: an agent gone wrong, answered with nothing, which reads as a failure)
                        b.clear();
                        it->second->done = ended = true;
                    } else {
                        b.append(r.p, piece);
                        it->second->done = last;
                    }
                }
                if (ended) cv.notify_all();
            } else if (op == kChanged) {  // (what the agent heard in a folder watched: kWatch)
                Reader r(rest.data(), rest.size());
                const u32 watch = r.u32();
                const u8 flags = r.u8();
                std::vector<std::string> dirs(std::min<u32>(r.u32(), 65536));
                for (std::string& d : dirs) d = r.str();
                if (r.ok && flags == kChangedPolled) {  // (agent 13: folders there it looks at every few seconds, nothing changed in them)
                    for (const std::string& d : dirs)
                        log_line(self->host_, std::format("polled: network file system ({} looked at every few seconds there: inotify hears only that machine's changes)", d));
                } else if (r.ok && watch_fn) {
                    watch_fn(self->host_, watch, flags, std::move(dirs));
                }
            } else if (op == kEdit) {  // (EDITOR in a terminal there: files to open, kEdited once they are closed)
                Reader r(rest.data(), rest.size());
                const u32 edit = r.u32();
                std::vector<std::string> files(std::min<u32>(r.u32(), 4096));
                for (std::string& file : files) file = r.str();
                if (r.ok && edit_fn) edit_fn(self->host_, edit, std::move(files));
                else if (r.ok) {
                    Writer w;
                    w.u32(edit);
                    send(kEdited, w.b);
                }
            } else if (op == kAsk) {  // (a program there asks, through the askpass the agent gave it: blit's box, then kAnswer)
                Reader r(rest.data(), rest.size());
                auto slot = std::make_unique<AskSlot>();
                slot->agent = true;
                slot->agent_ask = r.u32();
                slot->ask.prompt = r.str();
                slot->ask.who = r.str();
                const u8 flags = r.u8();
                if (!r.ok) continue;
                std::string& prompt = slot->ask.prompt;
                while (!prompt.empty() && (prompt.back() == '\n' || prompt.back() == '\r' || prompt.back() == ' ')) prompt.pop_back();
                slot->ask.host = self->host_;
                slot->ask.program = true;
                slot->ask.secret = (flags & kAskSecret) != 0;
                ask_kind(slot->ask);
                {
                    std::lock_guard lock(mu);
                    slot->ups = ups;
                }
                {
                    std::lock_guard lock(registry_mu);
                    slot->until_ns = now_ns() + askpass_timeout_s * 1'000'000'000ull;
                }
                {
                    std::lock_guard lock(asks_mu);
                    const u64 n = slot->ask.id = next_ask++;
                    pending_asks[n] = slot.release();  // (pending_asks' own from here: see drop_asks, Remote::answer)
                }
                cv.notify_all();  // (live looks at its time from now on)
                if (notify_fn) notify_fn();
            } else if (op == kAskGone) {  // (the program that asked went, unanswered: its box closes)
                Reader r(rest.data(), rest.size());
                const u32 n = r.u32();
                drop_asks([n](const AskSlot& a) { return a.agent_ask == n; }, -1);
            } else if (op == kInFlow || op == kWorking) {  // (kInFlow: a program has more of what it was sent than it has taken: what it is sent waits)
                Reader r(rest.data(), rest.size());
                const u32 proc = r.u32();
                const bool on = r.u8() != 0;
                std::lock_guard lock(mu);
                if (auto it = procs.find(proc); it != procs.end()) (op == kInFlow ? it->second->in_paused : it->second->working) = on;
                cv.notify_all();
            } else if (op == kOutput || op == kExit) {
                Reader r(rest.data(), rest.size());
                const u32 proc = r.u32();
                std::unique_lock lock(mu);
                auto it = procs.find(proc);
                if (it == procs.end()) continue;
                Proc& p = *it->second;
                if (op == kOutput) {
                    const int stream = r.u8();
                    std::string bytes = r.str();
                    if (stream == 1 || stream == 2) p.had[stream] += bytes.size();
                    if (stream == 2 && p.quiet) continue;  // (an older agent's: nobody here reads them)
                    p.held += bytes.size();
                    held_most = std::max(held_most, p.held);
                    p.queue.push_back({stream, std::move(bytes)});
                    if (p.held > kHoldMost && !p.paused && agent_level >= 2) {
                        p.paused = true;
                        flow(proc, true);
                    }
                } else {
                    p.exited = true;
                    p.working = false;
                    p.status = static_cast<int>(r.u32());
                    p.queue.push_back({0, {}});
                }
                cv.notify_all();
                // Far more than its reader has taken: nothing more is read
                // until it has taken some (an agent that was told to pause
                // it does not get here but for what was already on its way).
                if (op == kOutput && p.held > (agent_level >= 2 ? kHoldHard : kHoldMost)) {
                    Proc* const held = &p;  // (not looked at once the connection has failed: it may be gone then)
                    room.wait(lock, [&] { return state == kFailed || held->held <= kHoldLess; });
                }
            }
        }
        fail(std::format("the connection to {} was lost", hop_label(self->host_)));
    }

    // A request, and its answer (false if there is none: no connection, or it
    // went). tail: bytes that end the request, as they are (a file's text);
    // bulk: it goes behind what is small (enqueue). (Until the agent has said
    // hello and given back what it kept, only those go.)
    // (unwanted: looked at as it waits; once true, or once a stop is asked
    // for, which it sees at once, the request is no longer waited for, and
    // an agent of level 13 is told to stop it: kCancel.)
    bool call(u8 op, const std::string& payload, std::string* answer, int ms = 60'000, std::string tail = {}, bool bulk = false,
              const std::function<bool()>& unwanted = {}, const std::stop_token& wanted_no_more = {}) {
        ms = wait_left_ms(ms);
        if (is_tree || wanted_no_more.stop_requested()) return false;  // (nobody is at the other end: what a tree answers is asked of it before this)
        Slot slot;
        u32 id;
        {
            std::lock_guard lock(mu);
            if (state != kReady || (!up && op != kHello && op != kResume)) return false;
            id = next_id++;
            pending[id] = &slot;
        }
        const size_t more = tail.size();
        const bool sent = enqueue(frame_head(op, id, payload, more), std::move(tail), bulk, bulk);
        const std::stop_callback woken(wanted_no_more, [this] {
            { std::lock_guard held(mu); }  // (it is waiting by now, or has yet to look)
            cv.notify_all();
        });
        std::unique_lock lock(mu);
        if (sent && !unwanted) cv.wait_for(lock, std::chrono::milliseconds(ms), [&] { return slot.done || wanted_no_more.stop_requested(); });
        bool given_up = wanted_no_more.stop_requested();
        if (sent && unwanted)
            for (const u64 until = now_ns() + static_cast<u64>(ms) * 1'000'000; !slot.done && now_ns() < until;) {
                cv.wait_for(lock, std::chrono::milliseconds(100), [&] { return slot.done; });
                if (slot.done) break;
                lock.unlock();
                given_up = unwanted();
                lock.lock();
                if (given_up) break;
            }
        pending.erase(id);
        if (given_up && !slot.done && agent_level >= 13) {
            lock.unlock();
            Writer c;
            c.u32(id);
            send(kCancel, c.b);
            return false;
        }
        if (!slot.done || slot.failed) return false;
        *answer = std::move(slot.body);
        return true;
    }

    // A request sent, whose answer is waited for apart (several may be on
    // their way at once): its number, 0 if it could not go. The slot is in
    // `pending` until let go of (drop), whether it was answered or not.
    u32 ask(u8 op, const std::string& payload, Slot* slot) {
        if (is_tree) return 0;
        u32 id;
        {
            std::lock_guard lock(mu);
            if (state != kReady || !up) return 0;
            id = next_id++;
            pending[id] = slot;
        }
        if (enqueue(frame_head(op, id, payload, 0))) return id;
        drop(id);
        return 0;
    }
    void drop(u32 id) {
        std::lock_guard lock(mu);
        pending.erase(id);
    }

    // A message that has no answer. may_wait, bulk: as enqueue's.
    void send(u8 op, const std::string& payload, bool may_wait = false, bool bulk = false) {
        if (is_tree) return;
        {
            std::lock_guard lock(mu);
            if (state != kReady || !up) return;
        }
        enqueue(frame_head(op, 0, payload, 0), {}, may_wait, bulk);
    }

    // The agent is to stop reading a program's output, or to read on (mu is held).
    void flow(u32 proc, bool paused) {
        if (state != kReady) return;
        Writer w;
        w.u32(proc).u8(paused);
        enqueue(frame_head(kFlow, 0, w.b, 0));
    }

    // Closed: blit is quitting, or the connection is let go of. With an
    // agent that lasts, it is told first (what is working is kept, or not).
    void close(bool keep) {
        bool goodbye;
        {
            std::lock_guard lock(mu);
            if (closing) return;
            closing = true;
            goodbye = up && lasting;
            // (Gone already, with programs its agent goes on keeping: nobody
            // hears of them again, so whoever reads or waits for one is told
            // here that it has ended. fail() does so for a link still there.)
            if (gone)
                for (auto& [id, p] : procs)
                    if (!p->exited) {
                        p->exited = true;
                        p->status = -1;
                        p->queue.push_back({0, {}});
                    }
            if (!up && ssh > 0) ::kill(ssh, SIGTERM);  // (still connecting: a password may be waited for)
            if (!up && carrier && carried) carrier->kill(carried, SIGTERM);
        }
        if (is_tree) return tree_stop.request_stop(), cv.notify_all();
        if (stop[1] >= 0) (void)!::write(stop[1], "x", 1);
        if (goodbye) {
            Writer w;
            w.u8(keep);
            {
                std::lock_guard lock(out_mu);
                out_finish = true;  // (it goes before the connection is let go of)
            }
            enqueue(frame_head(kGoodbye, 0, w.b, 0));
        }
        cv.notify_all();
        fail("closed");
    }
};

Remote::Remote(std::string host) : host_(std::move(host)), impl_(std::make_unique<Impl>(tree_address(host_))) {
    impl_->self = this;
    if (!impl_->is_tree && !pipe_cloexec(impl_->stop)) impl_->stop[0] = impl_->stop[1] = -1;
}

Remote::~Remote() {
    Impl& m = *impl_;
    m.close(false);
    // The agent sees its input end (the writer closes it, once what it is
    // writing has gone); ssh then ends, and the connection's thread with it.
    {
        std::lock_guard lock(m.out_mu);
        m.out_done = true;
    }
    m.out_cv.notify_all();
    // (ssh ends once the agent has gone, at once on a live link. A dead
    // one, the Wi-Fi or a VPN dropped, it would notice only after its
    // keep-alives went unanswered for a minute, with blit's window gone
    // and its process lingering meanwhile: half a second, then ssh is
    // ended, and two more, then killed.)
    if (m.live_thread.joinable()) {
        auto wait = [&](int ms) {
            for (int waited = 0; waited < ms && !m.live_done.load(); waited += 10) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            return m.live_done.load();
        };
        auto end = [&](int sig) {
            std::lock_guard lock(m.mu);
            if (m.ssh > 0) ::kill(m.ssh, sig);
            if (m.carrier && m.carried) m.carrier->kill(m.carried, sig);
        };
        if (!wait(500)) {
            end(SIGTERM);
            if (!wait(2000)) end(SIGKILL);
        }
        m.live_thread.join();
    }
    for (auto& [id, p] : m.procs) {
        if (p->pump_out.joinable()) p->pump_out.join();
        p->pump_in.request_stop();
        if (p->pump_in.joinable()) p->pump_in.join();
        if (p->in_r >= 0) ::close(p->in_r);
    }
    for (const int fd : m.stop)
        if (fd >= 0) ::close(fd);
}

std::shared_ptr<Remote> Remote::get(const std::string& host) {
    // A write to a connection that has just gone must fail, not end blit.
    static const bool quiet = (std::signal(SIGPIPE, SIG_IGN), true);
    (void)quiet;
    std::lock_guard lock(registry_mu);
    if (auto it = registry.find(host); it != registry.end()) {
        // One that failed is made again, when asked for a while after (not
        // over and over while the host cannot be reached; and not one that
        // was refused, or whose agent was stopped, until asked to by hand).
        constexpr u64 kAgainNs = 3'000'000'000ull;
        Impl& m = *it->second->impl_;
        {
            std::lock_guard lock_m(m.mu);
            if (m.state == kFailed && !m.asked && !m.refused_once && !m.stopped && now_ns() - m.failed_ns >= kAgainNs) m.again_now();
        }
        m.cv.notify_all();
        return it->second;
    }
    std::shared_ptr<Remote> r(new Remote(host));
    if (all_closed) {
        // Quitting: a worker that is still going (the build's look at the
        // folder's tasks, the tree's reader) is given one that has failed,
        // not a new connection begun as blit ends.
        Impl& m = *r->impl_;
        m.closing = m.gone = true;
        m.state = kFailed;
        m.error = std::format("blit is quitting: no connection to {}", host);
        return r;
    }
    r->impl_->used_ns = now_ns();
    registry[host] = r;
    Remote* raw = r.get();
    raw->impl_->live_thread = jthread_start([raw] {
        if (raw->impl_->is_tree) raw->impl_->live_tree();
        else raw->impl_->live();
        raw->impl_->live_done = true;
    });
    return r;
}

void Remote::set_notify(std::function<void()> fn) { notify_fn = std::move(fn); }

void Remote::set_askpass(std::string program) {
    std::lock_guard lock(registry_mu);
    askpass_program = std::move(program);
}

void Remote::set_agent_times(u32 idle_s, u32 keep_s) {
    std::lock_guard lock(registry_mu);
    agent_idle_s = std::max<u32>(idle_s, 1);
    agent_keep_s = std::max<u32>(keep_s, 1);
}

void Remote::set_wanted(const std::vector<std::string>& hosts) {
    std::vector<std::shared_ptr<Remote>> let_go;  // (their threads joined once the lock is let go of)
    std::lock_guard lock(registry_mu);
    std::vector<std::string> all;  // (and each machine on the way to one)
    for (const std::string& h : hosts)
        for (std::string at = h; !at.empty(); at = hop_machine(at)) all.push_back(at);
    for (auto it = registry.begin(); it != registry.end();) {
        Impl& m = *it->second->impl_;
        m.wanted = std::ranges::find(all, it->first) != all.end();
        // (A tree nothing is open on, and not asked for lately: what it holds, an image's bytes, let go of.)
        const bool done = m.is_tree && !m.wanted && now_ns() - m.used_ns > kTreeKeptNs;
        if (done) let_go.push_back(std::move(it->second));
        it = done ? registry.erase(it) : std::next(it);
    }
}

std::vector<RemoteAsk> Remote::asks() {
    std::lock_guard lock(asks_mu);
    std::vector<RemoteAsk> out;
    for (const auto& [id, slot] : pending_asks)
        if (!slot->done) out.push_back(slot->ask);
    return out;
}

void Remote::answer(u64 id, const std::string* text) {
    std::unique_ptr<AskSlot> agent;  // (a program's on another machine: its answer goes to the agent)
    {
        std::lock_guard lock(asks_mu);
        auto it = pending_asks.find(id);
        if (it == pending_asks.end()) return;
        if (it->second->agent) {
            agent.reset(it->second);
            pending_asks.erase(it);
        } else {
            it->second->done = true;
            it->second->cancelled = text == nullptr;
            if (text) it->second->answer = *text;
        }
    }
    if (!agent) return asks_cv.notify_all();
    std::shared_ptr<Remote> r;
    {
        std::lock_guard lock(registry_mu);
        if (auto it = registry.find(agent->ask.host); it != registry.end()) r = it->second;
    }
    if (r) r->impl_->answer_ask(*agent, text ? kAnswered : kCancelled, text ? *text : std::string());
}

void Remote::set_askpass_options(bool on, bool terminals, u32 timeout_s) {
    std::lock_guard lock(registry_mu);
    askpass_on = on;
    askpass_terminals = terminals;
    askpass_timeout_s = std::max<u32>(timeout_s, 1);
}

namespace {
// The questions programs here ask (askpass_env), on a socket of this blit's,
// made the first time one is given it.
std::mutex local_ask_mu;
std::unique_ptr<AskServer> local_ask;
}  // namespace

std::vector<std::string> askpass_env() {
    std::string program;
    {
        std::lock_guard lock(registry_mu);
        if (!askpass_on || askpass_program.empty()) return {};
        program = askpass_program;
    }
    std::lock_guard lock(local_ask_mu);
    if (!local_ask) local_ask = std::make_unique<AskServer>("", [] { if (notify_fn) notify_fn(); }, true);
    if (!local_ask->ok()) return {};
    return {"GIT_ASKPASS=" + program, "SSH_ASKPASS=" + program, "SSH_ASKPASS_REQUIRE=force", "BLIT_ASKPASS_SOCKET=" + local_ask->path()};
}

std::optional<std::string> Remote::ask(const std::string& host, const std::string& prompt, bool secret, std::stop_token stop) {
    AskSlot slot;
    slot.ask.host = host;
    slot.ask.prompt = prompt;
    slot.ask.secret = secret;
    slot.ask.program = true;  // (not ssh connecting: its answer never kept, and Escape gives up no connection)
    {
        std::lock_guard lock(asks_mu);
        slot.ask.id = next_ask++;
        pending_asks[slot.ask.id] = &slot;
    }
    if (notify_fn) notify_fn();
    {
        std::unique_lock lock(asks_mu);
        while (!slot.done && !stop.stop_requested()) asks_cv.wait_for(lock, std::chrono::milliseconds(100));
        pending_asks.erase(slot.ask.id);
    }
    if (notify_fn) notify_fn();  // (the box asking it goes, if it was not answered there)
    std::optional<std::string> out;
    if (slot.done && !slot.cancelled) out = slot.answer;
    wipe(slot.answer);
    return out;
}

void Remote::reconnect(const std::string& host) {
    if (const std::string machine = hop_machine(host); !machine.empty()) reconnect(machine);
    std::shared_ptr<Remote> r;
    {
        std::lock_guard lock(registry_mu);
        auto it = registry.find(host);
        if (it == registry.end()) return;
        r = it->second;
    }
    Impl& m = *r->impl_;
    {
        std::lock_guard lock(m.mu);
        if (m.state != kFailed) return;
        m.refused_once = m.machine_refused = m.over = m.stopped = false;  // (by hand: whatever stopped it)
        m.again_now();
    }
    m.cv.notify_all();
}

void Remote::nudge() {
    for (const std::shared_ptr<Remote>& r : all()) {
        Impl& m = *r->impl_;
        {
            std::lock_guard lock(m.mu);
            if (m.up && m.state == kReady) {  // (one up: a ping at once, waited for less; a link gone meanwhile is seen in seconds)
                m.probe = true;
                m.cv.notify_all();
                continue;
            }
            if (m.state != kFailed || !m.retry_ns) continue;  // (only one that is being made again by itself)
            m.again_now();
        }
        m.cv.notify_all();
    }
}

std::vector<std::shared_ptr<Remote>> Remote::all() {
    std::lock_guard lock(registry_mu);
    std::vector<std::shared_ptr<Remote>> out;
    for (auto& [host, r] : registry)
        if (!r->impl_->is_tree) out.push_back(r);
    return out;
}

void Remote::close_all(bool keep_working, bool for_good) {
    std::map<std::string, std::shared_ptr<Remote>> gone;
    {
        std::lock_guard lock(registry_mu);
        gone.swap(registry);
        all_closed = all_closed || for_good;
    }
    for (auto& [host, r] : gone) r->impl_->close(keep_working);  // (what waits for one is woken, and fails)
}

Remote::State Remote::state() const {
    std::lock_guard lock(impl_->mu);
    return impl_->state == kReady && !impl_->up ? kConnecting : impl_->state;
}
std::string Remote::error() const {
    std::lock_guard lock(impl_->mu);
    return impl_->error;
}
std::string Remote::progress() const {
    std::lock_guard lock(impl_->mu);
    return impl_->progress;
}
bool Remote::retrying() const {
    std::lock_guard lock(impl_->mu);
    return impl_->state == kFailed && impl_->retry_ns != 0;
}
bool Remote::lasting() const {
    std::lock_guard lock(impl_->mu);
    return impl_->lasting;
}
bool Remote::stopped() const {
    std::lock_guard lock(impl_->mu);
    return impl_->stopped;
}
std::string Remote::home() const {
    std::lock_guard lock(impl_->mu);
    return impl_->home;
}
std::string Remote::system() const {
    std::lock_guard lock(impl_->mu);
    return impl_->system;
}
bool Remote::windows() const { return windows_system(system()); }
std::string remote_system(std::string_view path) {
    std::string host, there;
    if (!split_remote(path, &host, &there)) return {};
    for (const std::shared_ptr<Remote>& r : Remote::all())
        if (r->host() == host)
            if (std::string s = r->system(); !s.empty()) return s;
    return windows_host(host) ? "Windows x86_64" : "";
}
std::string Remote::agent_path() const {
    std::lock_guard lock(impl_->mu);
    return impl_->dir.empty() || impl_->agent_file.empty() ? std::string() : impl_->dir + "/" + impl_->agent_file;
}
std::string Remote::cache() const {
    std::lock_guard lock(impl_->mu);
    return !impl_->dir.empty() ? impl_->dir : impl_->home.empty() ? std::string() : impl_->home + "/.cache/blit";
}
void Remote::set_hosts(std::map<std::string, RemoteHost> hosts) {
    std::lock_guard lock(registry_mu);
    host_table = std::move(hosts);
}
void Remote::set_own_host(const std::string& host, RemoteHost h) {
    std::lock_guard lock(registry_mu);
    own_hosts[host] = std::move(h);
}
void Remote::set_spawn_env(std::function<std::vector<std::string>(Remote&)> fn) {
    std::lock_guard lock(registry_mu);
    spawn_env = std::move(fn);
}
RemoteHost Remote::host_settings(const std::string& host) {
    std::lock_guard lock(registry_mu);
    return host_settings_locked(host);
}
u32 Remote::agent_level() const {
    std::lock_guard lock(impl_->mu);
    return impl_->agent_level;
}

int Remote::working() const {
    std::lock_guard lock(impl_->mu);
    int n = 0;
    for (const auto& [id, p] : impl_->procs) n += p->keep && p->working && !p->exited;
    return n;
}

bool Remote::stop_agent() {
    Impl& m = *impl_;
    {
        std::lock_guard lock(m.mu);
        if (!m.up || !m.lasting) return false;
        m.stopped = true;
    }
    m.send(kStop, {});
    return true;
}

bool Remote::coming() const {
    const Impl& m = *impl_;
    std::lock_guard lock(m.mu);
    return !(m.up && m.state == kReady) && !m.closing && m.coming_locked();
}

// Ready, or (while it is being made again by itself, and the next try is
// soon) once it is back: a save just after a drop waits for that.
bool Remote::wait_ready(int ms, std::stop_token stop) {
    Impl& m = *impl_;
    const u64 until = now_ns() + static_cast<u64>(std::max(ms, 0)) * 1'000'000;
    std::unique_lock lock(m.mu);
    for (;;) {
        if (m.up && m.state == kReady) return true;
        if (m.closing || !m.coming_locked() || stop.stop_requested() || now_ns() >= until) return false;
        m.cv.wait_for(lock, std::chrono::nanoseconds(std::min<u64>(until - now_ns(), 100'000'000)));
    }
}

// ---------------------------------------------------------------- calls

std::shared_ptr<TreeHost> Remote::tree() { return impl_->is_tree ? impl_->held(true) : nullptr; }

bool Remote::stat(const std::string& path, RemoteStat* out) {
    if (impl_->is_tree) {
        const std::shared_ptr<TreeHost> t = impl_->held(true);
        return t && t->stat(path, out);
    }
    Writer w;
    w.str(path);
    std::string a;
    if (!impl_->call(kStat, w.b, &a)) return false;
    Reader r(a.data(), a.size());
    out->kind = r.u8();
    out->size = r.u64();
    out->modified_ns = r.i64();
    out->mode = r.u32();
    return r.ok;
}

int Remote::read(const std::string& path, u64 most, std::string* out, i64* modified_ns) {
    if (impl_->is_tree) return fetch(path, 0, ~0ull, most, out, {}, {}, modified_ns);
    bool parts;
    {
        std::lock_guard lock(impl_->mu);
        parts = impl_->agent_level >= 5;
    }
    if (parts) return fetch(path, 0, ~0ull, most, out, {}, {}, modified_ns);  // (in parts, between what else the connection carries)
    Writer w;
    w.str(path).u64(most);
    std::string a;
    if (!impl_->call(kRead, w.b, &a, 300'000)) return 5;
    Reader r(a.data(), a.size());
    const int status = r.u8();
    *out = r.str();
    const i64 m = r.i64();
    if (modified_ns) *modified_ns = m;
    return r.ok ? status : 4;
}

int Remote::fetch(const std::string& path, u64 offset, u64 length, u64 most, std::string* out, std::stop_token stop,
                  const std::function<void(u64 done, u64 total)>& progress, i64* modified_ns) {
    Impl& m = *impl_;
    if (m.is_tree) {
        const std::shared_ptr<TreeHost> t = m.held(true);
        if (!t) return 5;
        const int got = t->read(path, offset, length, most, out, stop);
        if (RemoteStat st; got == 0 && modified_ns && t->stat(path, &st)) *modified_ns = st.modified_ns;
        if (got == 0 && progress) progress(out->size(), out->size());
        return got;
    }
    out->clear();
    u32 level;
    {
        std::lock_guard lock(m.mu);
        level = m.agent_level;
    }
    if (level < 5) {  // (an older agent: the whole file at once, as before, and the part cut from it)
        std::string all;
        Writer w;
        w.str(path).u64((1ull << 30) - 4096);  // (the connection drops a frame over 1 GiB: the reply, with its head, must fit)
        std::string a;
        if (!m.call(kRead, w.b, &a, 300'000)) return 5;
        Reader r(a.data(), a.size());
        const int status = r.u8();
        all = r.str();
        const i64 when = r.i64();
        if (!r.ok) return 4;
        if (status != 0) return status;
        const u64 from = std::min<u64>(offset, all.size()), n = std::min<u64>(length, all.size() - from);
        if (n > most) return 3;
        if (modified_ns) *modified_ns = when;
        if (from == 0 && n == all.size()) *out = std::move(all);
        else out->assign(all, from, n);
        if (progress) progress(n, n);
        return 0;
    }
    // The parts on their way, oldest first; let go of however this ends.
    struct Part {
        u64 at = 0, n = 0;
        u32 id = 0;
        Impl::Slot slot;
    };
    std::deque<std::unique_ptr<Part>> flying;
    u64 shown = 0;  // (its number among the fetches shown, once it is one)
    struct Done {
        Impl& m;
        std::deque<std::unique_ptr<Part>>& flying;
        u64& shown;
        ~Done() {
            for (const std::unique_ptr<Part>& p : flying) m.drop(p->id);  // (what comes for them is dropped)
            if (!shown) return;
            {
                std::lock_guard lock(fetches_mu);
                std::erase_if(fetches_shown, [&](const FetchShown& f) { return f.f.id == shown; });
            }
            if (notify_fn) notify_fn();
        }
    } done_with{m, flying, shown};
    auto ask = [&](u64 at, u64 n) {
        auto p = std::make_unique<Part>();
        p->at = at, p->n = n;
        Writer w;
        w.str(path).u64(at).u64(n);
        p->id = m.ask(kReadAt, w.b, &p->slot);
        if (!p->id) return false;
        flying.push_back(std::move(p));
        return true;
    };
    const std::string whole = remote_path(host_, path);
    u64 end = 0, next = 0, got = 0, total = 0, told_ns = 0;
    bool known = false;
    if (!ask(offset, std::min(length, kFetchPart))) return 5;
    while (!flying.empty()) {
        Part& p = *flying.front();
        // Its answer, waited for (and whether to stop, looked at now and then).
        {
            std::unique_lock lock(m.mu);
            const u64 until = now_ns() + static_cast<u64>(wait_left_ms(300'000)) * 1'000'000;
            for (;;) {
                if (p.slot.done) break;
                bool stopped = stop.stop_requested();
                if (shown) {
                    std::lock_guard l2(fetches_mu);
                    for (const FetchShown& f : fetches_shown) stopped |= f.f.id == shown && f.stop;
                }
                if (stopped) return 7;
                if (now_ns() >= until) return 5;
                m.cv.wait_for(lock, std::chrono::milliseconds(50));
            }
            if (p.slot.failed) return 5;
        }
        m.drop(p.id);
        Reader r(p.slot.body.data(), p.slot.body.size());
        const int status = r.u8();
        const u64 size = r.u64();
        const i64 when = r.i64();
        const u32 k = r.u32();
        if (!r.take(k)) return 4;
        if (status != 0) return status;
        if (!known) {  // the first: how large it is, and so what is wanted of it
            known = true;
            total = offset < size ? std::min(length, size - offset) : 0;
            if (total > most) return 3;
            if (modified_ns) *modified_ns = when;
            end = offset + total;
            next = offset + p.n;
            out->resize(static_cast<size_t>(total));
            if (total > kFetchShown) {
                std::lock_guard lock(fetches_mu);
                shown = next_fetch++;
                fetches_shown.push_back({{shown, whole, 0, total}});
            }
        }
        if (k != std::min(p.n, end > p.at ? end - p.at : 0)) return 4;  // (shorter than it was: it changed meanwhile)
        std::memcpy(out->data() + (p.at - offset), r.p, k);
        got += k;
        flying.pop_front();
        if (progress) progress(got, total);
        if (shown) {
            {
                std::lock_guard lock(fetches_mu);
                for (FetchShown& f : fetches_shown)
                    if (f.f.id == shown) f.f.done = got;
            }
            if (const u64 t = now_ns(); notify_fn && t - told_ns >= 100'000'000) told_ns = t, notify_fn();  // (the bottom row, a few times a second)
        }
        while (flying.size() < kFetchFlying && next < end) {
            const u64 n = std::min(kFetchPart, end - next);
            if (!ask(next, n)) return 5;
            next += n;
        }
    }
    return 0;
}

std::vector<RemoteFetch> Remote::fetches() {
    std::lock_guard lock(fetches_mu);
    std::vector<RemoteFetch> out;
    for (const FetchShown& f : fetches_shown) out.push_back(f.f);
    return out;
}

void Remote::stop_fetch(u64 id) {
    std::lock_guard lock(fetches_mu);
    for (FetchShown& f : fetches_shown)
        if (f.f.id == id) f.stop = true;
}

u64 Remote::transfer_shown(const std::string& path, u64 total) {
    u64 id;
    {
        std::lock_guard lock(fetches_mu);
        id = next_fetch++;
        fetches_shown.push_back({{id, path, 0, total}});
    }
    if (notify_fn) notify_fn();
    return id;
}

bool Remote::transfer_done(u64 id, u64 done) {
    bool stopped = false;
    {
        std::lock_guard lock(fetches_mu);
        for (FetchShown& f : fetches_shown)
            if (f.f.id == id) f.f.done = done, stopped = f.stop;
    }
    if (notify_fn) notify_fn();
    return !stopped;
}

void Remote::transfer_end(u64 id) {
    {
        std::lock_guard lock(fetches_mu);
        std::erase_if(fetches_shown, [&](const FetchShown& f) { return f.f.id == id; });
    }
    if (notify_fn) notify_fn();
}

u64 Remote::frame_most() const { return impl_->frame_most.load(); }

std::vector<RemoteFrame> Remote::frames() const {
    std::lock_guard lock(impl_->trail_mu);
    return {impl_->trail.begin(), impl_->trail.end()};
}

// A file's text sent to be written there, and what the agent said of it
// (false: no connection). check: what goes with a kChecked first part (agent
// 20), null for a write that minds nothing.
bool Remote::send_file(const std::string& path, std::string data, const std::string* check, std::string* answer) {
    Impl& m = *impl_;
    if (check || (agent_level() >= 3 && data.size() > kSavePart)) {
        // In parts, each behind what else is waiting to go (a key to a
        // terminal there waits for a part at most, not the whole file); the
        // last is answered.
        u32 number;
        {
            std::lock_guard lock(m.out_mu);
            number = m.next_write++;
        }
        for (size_t at = 0;;) {
            const size_t n = std::min(kSavePart, data.size() - at);
            const bool first = at == 0, last = at + n == data.size();
            Writer w;
            w.u32(number).u8((first ? kFirst : 0) | (last ? kLast : 0) | (first && check ? kChecked : 0)).str(path);
            if (first && check) w.b += *check;
            w.u32(static_cast<u32>(n));
            std::string piece = data.substr(at, n);
            at += n;
            if (last) return m.call(kWritePart, w.b, answer, 300'000, std::move(piece), true);
            if (!m.enqueue(frame_head(kWritePart, 0, w.b, n), std::move(piece), true, true)) return false;
        }
    }
    Writer w;
    w.str(path).u32(static_cast<u32>(data.size()));  // (the text itself follows, as it is)
    return m.call(kWrite, w.b, answer, 300'000, std::move(data), true);
}

bool Remote::write(const std::string& path, std::string data, std::string* err, i64* modified_ns) {
    if (impl_->is_tree) {
        if (err) *err = impl_->refused_there();
        return false;
    }
    std::string a;
    if (!send_file(path, std::move(data), nullptr, &a)) {
        if (err) *err = std::format("no connection to {}", hop_label(host_));
        return false;
    }
    Reader r(a.data(), a.size());
    const bool ok = r.u8() != 0;
    const std::string e = r.str();
    const i64 when = r.i64();
    if (!ok && err) *err = e;
    if (modified_ns) *modified_ns = when;
    return ok;
}

int Remote::look(const std::string& path, FileWant want, bool force, std::string* err, i64* modified_ns) {
    const auto none = [&] { return *err = std::format("no connection to {}", hop_label(host_)), kNoAnswer; };
    *modified_ns = 0;
    RemoteStat st;
    if (!stat(path, &st)) return none();
    if (st.kind == 0) {
        // (A stat says no more than that it failed: reading it says whether
        // there is none, or it, or its folder, may not be looked at.)
        std::string head;
        const int got = read(path, 0, &head);
        if (got == 5) return none();
        if (got == 0 || got == 2 || got == 3) return *err = "it came back as it was looked at", SafeWrite::kChanged;
        if (got != 1) return *err = "what is there cannot be looked at", SafeWrite::kFailed;
        return want.kind != FileWant::kVersion ? SafeWrite::kOpen : (*err = "it is no longer there", SafeWrite::kGone);
    }
    *modified_ns = st.modified_ns;
    if (want.kind == FileWant::kNone) return *err = "a file of that name is there", SafeWrite::kExists;
    if (want.kind == FileWant::kVersion && (st.kind != 1 || st.modified_ns != want.modified)) return *err = "it has changed since it was read", SafeWrite::kChanged;
    if (!force && st.kind == 1 && (st.mode & 0222) == 0) return *err = "it is read-only", SafeWrite::kReadOnly;
    return SafeWrite::kOpen;
}

int Remote::write_over(const std::string& path, std::string data, FileWant want, bool force, std::string* err, i64* modified_ns) {
    if (impl_->is_tree) return *err = impl_->refused_there(), SafeWrite::kFailed;
    const bool checks = agent_level() >= 20;
    // (A large one is not sent for nothing.)
    if (!checks || data.size() > kSavePart)
        if (const int got = look(path, want, force || checks, err, modified_ns); got != SafeWrite::kOpen) return got;
    if (!checks) return write(path, std::move(data), err, modified_ns) ? int{SafeWrite::kOpen} : state() == kReady ? int{SafeWrite::kFailed} : kNoAnswer;
    Writer check;
    check.u8(want.kind).i64(want.modified).u8(force);
    std::string a;
    if (!send_file(path, std::move(data), &check.b, &a)) return *err = std::format("no connection to {}", hop_label(host_)), kNoAnswer;
    Reader r(a.data(), a.size());
    const bool ok = r.u8() != 0;
    *err = r.str();
    *modified_ns = r.i64();
    const int how = r.u8();
    if (!r.ok) return *err = "blit's agent on " + hop_label(host_) + " answered what blit cannot read", SafeWrite::kFailed;
    return ok ? SafeWrite::kOpen : how == SafeWrite::kOpen ? SafeWrite::kFailed : how;
}

bool Remote::write_parts(const std::string& path, const std::function<bool(std::string* part, bool* last)>& next, std::string* err) {
    Impl& m = *impl_;
    u32 level;
    {
        std::lock_guard lock(m.mu);
        level = m.agent_level;
    }
    if (level < 3) {  // (an older agent: the file whole)
        std::string all, part;
        for (bool last = false; !last;) {
            if (!next(&part, &last)) return false;
            all += part;
        }
        return write(path, std::move(all), err);
    }
    // Each part goes behind what else is waiting (kWritePart, as a save in
    // parts does), and waits for room (kBulkMost) before it is read: what
    // is held here is a part or two. The agent writes them into a file
    // beside the one named and puts it in its place with the last; a copy
    // that stops before its last leaves that file (".blit-tmp"), and the
    // one named as it was.
    u32 number;
    {
        std::lock_guard lock(m.out_mu);
        number = m.next_write++;
    }
    std::string part, a;
    bool first = true;
    for (bool last = false; !last;) {
        if (!next(&part, &last)) return false;
        // (A part no larger than kSavePart, as the agent's frames are cut.)
        for (size_t at = 0; at < part.size() || (at == 0 && part.empty());) {
            const size_t n = std::min(kSavePart, part.size() - at);
            const bool end = last && at + n == part.size();
            const u8 flags = (first ? kFirst : 0) | (end ? kLast : 0);
            first = false;
            Writer w;
            w.u32(number).u8(flags).str(path).u32(static_cast<u32>(n));
            std::string piece = part.substr(at, n);
            at += n;
            if (end) {
                if (!m.call(kWritePart, w.b, &a, 300'000, std::move(piece), true)) {
                    if (err) *err = std::format("no connection to {}", hop_label(host_));
                    return false;
                }
                Reader r(a.data(), a.size());
                const bool ok = r.u8() != 0;
                const std::string e = r.str();
                if (!ok && err) *err = e;
                return ok;
            }
            if (!m.enqueue(frame_head(kWritePart, 0, w.b, n), std::move(piece), true, true)) {
                if (err) *err = std::format("no connection to {}", hop_label(host_));
                return false;
            }
            if (n == 0) break;
        }
    }
    return false;
}

bool Remote::copy_there(const std::string& from, const std::string& to, const std::function<bool()>& unwanted, std::string* err) {
    Writer w;
    w.str(from).str(to);
    std::string a;
    bool stopped = false;
    if (!impl_->call(kCopy, w.b, &a, 3'600'000, {}, false, [&] { return stopped = unwanted(); })) return *err = stopped ? std::string("stopped") : std::format("no connection to {}", hop_label(host_)), false;
    Reader r(a.data(), a.size());
    const bool ok = r.u8() != 0;
    std::string why = r.str();
    if (!ok) *err = r.ok ? std::move(why) : "blit's agent on " + hop_label(host_) + " answered what blit cannot read";
    return ok;
}

bool Remote::list(const std::string& path, std::vector<RemoteEntry>* out) {
    if (impl_->is_tree) {
        const std::shared_ptr<TreeHost> t = impl_->held(true);
        return t && t->list(path, out);
    }
    Writer w;
    w.str(path);
    std::string a;
    if (!impl_->call(kList, w.b, &a)) return false;
    Reader r(a.data(), a.size());
    if (!r.u8()) return false;
    out->resize(r.count(5));
    for (RemoteEntry& e : *out) {
        e.name = r.str();
        e.dir = r.u8() == 2;
    }
    return r.ok;
}

namespace {
bool ok_or(Remote::Impl& m, u8 op, const std::string& payload, std::string* err, const std::string& host) {
    std::string a;
    if (m.is_tree) {
        if (err) *err = m.refused_there();
        return false;
    }
    if (!m.call(op, payload, &a)) {
        if (err) *err = std::format("no connection to {}", host);
        return false;
    }
    Reader r(a.data(), a.size());
    const bool ok = r.u8() != 0;
    if (!ok && err) *err = r.str();
    return ok;
}
}  // namespace

bool Remote::make_dir(const std::string& path, bool parents, std::string* err) {
    Writer w;
    w.str(path).u8(parents);
    return ok_or(*impl_, kMkdir, w.b, err, host_);
}
bool Remote::create(const std::string& path, std::string* err) {
    Writer w;
    w.str(path);
    return ok_or(*impl_, kCreate, w.b, err, host_);
}
bool Remote::rename(const std::string& from, const std::string& to, std::string* err) {
    Writer w;
    w.str(from).str(to);
    return ok_or(*impl_, kRename, w.b, err, host_);
}
bool Remote::trash(const std::string& path, std::string* err, std::string* into) {
    Writer w;
    w.str(path);
    std::string a;
    if (!impl_->call(kTrash, w.b, &a)) {
        if (err) *err = impl_->is_tree ? impl_->refused_there() : std::format("no connection to {}", hop_label(host_));
        return false;
    }
    Reader r(a.data(), a.size());
    if (r.u8() == 0) {
        if (err) *err = r.str();
        return false;
    }
    (void)r.str();
    if (into && agent_level() >= 14) {  // (an older agent says nothing of where it went)
        std::string where = r.str();
        if (r.ok) *into = std::move(where);
    }
    return true;
}
bool Remote::untrash(const std::string& into, const std::string& path, std::string* err) {
    if (agent_level() < 14) {
        if (err) *err = impl_->is_tree ? impl_->refused_there() : std::format("blit's agent on {} is an older one, which cannot take things back out of its trash", hop_label(host_));
        return false;
    }
    Writer w;
    w.str(into).str(path);
    return ok_or(*impl_, kUntrash, w.b, err, host_);
}

std::string Remote::realpath(const std::string& path) {
    if (impl_->is_tree) {
        const std::shared_ptr<TreeHost> t = impl_->held();
        return t ? t->realpath(path) : path;
    }
    Writer w;
    w.str(path);
    std::string a;
    if (!impl_->call(kRealpath, w.b, &a)) return path;
    Reader r(a.data(), a.size());
    r.u8();
    std::string real = r.str();
    return r.ok ? real : path;
}

bool Remote::query(const std::string& path, const std::string& sql, u64 most, std::string* answer, const std::stop_token& stop) {
    Writer w;
    w.str(path).str(sql).u64(most);
    return impl_->call(kQuery, w.b, answer, 600'000, {}, false, {}, stop);
}

u64 Remote::table_fetch_most() {
#if BLIT_DEV
    if (const char* e = std::getenv("BLIT_TABLE_FETCH_MOST"); e && *e) return std::strtoull(e, nullptr, 10);  // (the tests': a small file read there)
#endif
    return 64ull << 20;
}

bool Remote::table_is_large(const std::string& path) {
    RemoteStat st;
    return stat(path, &st) && st.kind == 1 && st.size > table_fetch_most();
}

bool Remote::table(u8 what, const std::string& body, std::string* answer, const std::stop_token& stop) {
    std::string b(1, static_cast<char>(what));
    b += body;
    return impl_->call(kTable, b, answer, 600'000, {}, false, {}, stop);
}

void Remote::table_close(const std::string& body) {
    std::string b(1, static_cast<char>(blit_wire::kTableClose));
    b += body;
    impl_->send(kTable, b);
}

bool Remote::sample(u32 most, MachineSample* out, std::string* why) {
    if (agent_level() < 9) return *why = "blit's agent on " + host_ + " is too old to look at the machine", false;
    Writer w;
    w.u32(most);
    std::string a;
    if (!impl_->call(kSample, w.b, &a, 30'000)) return *why = "no connection to " + host_, false;
    Reader r(a.data(), a.size());
    const bool ok = r.u8() != 0;
    *why = r.str();
    const std::string bytes = r.str();
    if (!ok) return false;
    if (!machine_sample_decode(bytes, out)) return *why = "blit's agent on " + host_ + " answered what cannot be read", false;
    return true;
}

std::string Remote::which(const std::string& program, bool* answered) {
    Writer w;
    w.str(program);
    std::string a;
    if (answered) *answered = false;
    if (!impl_->call(kWhich, w.b, &a)) return {};
    Reader r(a.data(), a.size());
    std::string at = r.str();
    if (answered) *answered = r.ok;  // (an empty answer: the agent could not look)
    return at;
}

bool Remote::walk(const std::string& root, const FinderOptions& o, FileIndex* out, u32* walk_id) {
    if (impl_->is_tree) {
        Impl::TreeWalk w;
        w.tree = impl_->held(true);
        if (!w.tree || !w.tree->walk(root, o, out, &w.files)) return false;
        out->root = remote_path(host_, root == "/" ? "" : root);
        while (out->root.ends_with('/')) out->root.pop_back();
        std::lock_guard lock(impl_->mu);
        *walk_id = w.id = impl_->next_id++;
        impl_->walks.push_back(std::move(w));
        if (impl_->walks.size() > 4) impl_->walks.pop_front();  // (Go to file's, Search in files' and a script's: the last few)
        return true;
    }
    Writer w;
    w.str(root).u8(o.gitignore).u8(o.hidden).u32(o.max_files).u32(static_cast<u32>(o.ignore.size()));
    for (const std::string& rule : o.ignore) w.str(rule);
    std::string a;
    if (!impl_->call(kWalk, w.b, &a, 600'000)) return false;
    Reader r(a.data(), a.size());
    *walk_id = r.u32();
    out->truncated = r.u8() != 0;
    const u32 n = r.u32();
    out->root = remote_path(host_, root);
    out->names.clear();
    out->offs.clear();
    out->offs.reserve(n + 1);
    for (u32 i = 0; i < n && r.ok; ++i) {
        out->offs.push_back(static_cast<u32>(out->names.size()));
        out->names += r.str();
    }
    out->offs.push_back(static_cast<u32>(out->names.size()));
    return r.ok;
}

bool Remote::snapshot(const std::string& path, bool deep, u32 most, const std::vector<std::string>& skip,
                      std::vector<std::pair<std::string, std::vector<Stamped>>>* folders) {
    if (agent_level() < 13) return false;
    Writer w;
    w.str(path).u8(deep).u32(most).u32(static_cast<u32>(skip.size()));
    for (const std::string& k : skip) w.str(k);
    std::string a;
    if (!impl_->call(kSnapshot, w.b, &a, 600'000)) return false;
    Reader r(a.data(), a.size());
    const bool ok = r.u8() != 0;
    folders->clear();
    for (u32 n = r.u32(); n > 0 && r.ok; --n) {
        auto& [dir, entries] = folders->emplace_back(r.str(), std::vector<Stamped>{});
        entries.resize(r.count(21));
        for (Stamped& e : entries) {
            e.name = r.str();
            e.dir = r.u8() != 0;
            e.modified_ns = r.i64();
            e.size = r.i64();
        }
    }
    return ok && r.ok;
}

bool Remote::grep(u32 walk_id, const std::vector<u32>* only, const std::string& typed, u64 most_bytes, u32 most_lines, bool no_generated, std::vector<FindHit>* hits,
                  std::vector<u32>* hit_files, bool* capped, u64* too_big, const std::function<bool()>& stopped, bool* gone) {
    if (gone) *gone = false;
    *too_big = 0;
    if (only && only->empty()) {  // (no file to look in: asked there, none named means every one)
        hits->clear(), hit_files->clear(), *capped = false;
        return true;
    }
    if (impl_->is_tree) {
        Impl::TreeWalk w;
        {
            std::lock_guard lock(impl_->mu);
            const auto it = std::ranges::find(impl_->walks, walk_id, &Impl::TreeWalk::id);
            if (it == impl_->walks.end()) {
                if (gone) *gone = true;
                return false;
            }
            w = *it;
        }
        impl_->used_ns = now_ns();
        w.tree->grep(w.files, only, typed, most_bytes, most_lines, no_generated, hits, hit_files, capped, too_big, stopped);
        return !(stopped && stopped());
    }
    Writer w;
    w.u32(walk_id).u32(only ? static_cast<u32>(only->size()) : 0);
    if (only)
        for (const u32 f : *only) w.u32(f);
    w.str(typed).u64(most_bytes).u32(most_lines).u8(no_generated ? kNoGenerated : 0);  // (an agent before level 17 reads no further than the lines, and leaves none out)
    std::string a;
    if (!impl_->call(kGrep, w.b, &a, 600'000, {}, false, stopped)) return false;
    Reader r(a.data(), a.size());
    *capped = r.u8() != 0;
    hits->resize(r.count(16));
    for (FindHit& h : *hits) {
        h.file = r.u32();
        h.line = r.u32();
        h.col = r.u32();
        h.text = r.str();
    }
    hit_files->resize(r.count(4));
    for (u32& f : *hit_files) f = r.u32();
    if (!r.ok) return false;
    if (r.n > 0 && r.u8() != 0) {  // (an older agent does not say)
        if (gone) *gone = true;
        return false;
    }
    if (r.n > 0) *too_big = r.u32();  // (nor how many it passed over for their size)
    return r.ok;
}

// ---------------------------------------------------------------- programs

bool Remote::spawn(const std::vector<std::string>& argv, const std::string& cwd, const std::vector<std::string>& env, RemoteProc* out, std::string* err,
                   unsigned rows, unsigned cols) {
    Impl& m = *impl_;
    if (m.is_tree) return *err = std::format("{} is only to read: no program runs in it", tree_label(host_)), false;
    std::vector<std::string> given;  // (blit's own for every program there: asked first, as it may make what they name there)
    {
        std::function<std::vector<std::string>(Remote&)> fn;
        {
            std::lock_guard lock(registry_mu);
            fn = spawn_env;
        }
        if (fn) given = fn(*this);
    }
    int in[2], o[2], e[2];
    if (!pipe_cloexec(in) || !pipe_cloexec(o) || !pipe_cloexec(e)) {
        if (err) *err = "cannot make a pipe";
        return false;
    }
    const bool quiet = !out->errors && !rows;
    if (quiet) {  // (no pipe for what nobody reads)
        ::close(e[0]), ::close(e[1]);
        e[0] = e[1] = -1;
    }
    auto p = std::make_unique<Impl::Proc>();
    p->in_r = in[0], p->out_w = o[1], p->err_w = e[1];
    p->quiet = quiet;
    p->keep = out->keep;
    u32 id;
    {
        std::lock_guard lock(m.mu);
        id = m.next_proc++;
        m.procs[id] = std::move(p);
    }
    // The host table's: its variables under the program's own, and its
    // wrapper before the program (but blit's agent itself, run for a pump).
    // And blit's own for every program there (given), where neither names it.
    const RemoteHost hs = host_settings(host_);
    std::vector<std::string> words = argv, vars;
    for (const std::string& v : given) {
        if (const size_t eq = v.find('='); eq != std::string::npos && eq > 0 && v[eq - 1] == '+') continue;  // (once the rest are known)
        const std::string_view name = std::string_view(v).substr(0, v.find('=') + 1);
        auto names = [&](const std::string& var) { return var.starts_with(name); };
        if (std::ranges::none_of(hs.env, names) && std::ranges::none_of(env, names)) vars.push_back(v);
    }
    vars.insert(vars.end(), hs.env.begin(), hs.env.end());
    if (!hs.wrap.empty() && !argv.empty() && !out->bare && argv[0] != agent_path()) words.insert(words.begin(), hs.wrap.begin(), hs.wrap.end());
    vars.insert(vars.end(), env.begin(), env.end());
    for (const std::string& v : given) {
        const size_t eq = v.find('=');
        if (eq == std::string::npos || eq == 0 || v[eq - 1] != '+') continue;
        const std::string name = v.substr(0, eq - 1) + "=", first = v.substr(eq + 1);
        const auto last = std::find_if(vars.rbegin(), vars.rend(), [&](const std::string& var) { return var.starts_with(name); });
        if (last == vars.rend()) vars.push_back(name + first);
        else if (last->size() == name.size()) *last += first;
        else last->insert(name.size(), first + (windows() ? ";" : ":"));
    }
    Writer w;
    w.u32(id).str(cwd);
    if (rows) w.u32(rows).u32(cols);
    w.u32(static_cast<u32>(words.size()));
    for (const std::string& a : words) w.str(a);
    w.u32(static_cast<u32>(vars.size()));
    for (const std::string& v : vars) w.str(v);
    bool askpass;  // (the askpass, asking in blit's box: kAskpass)
    {
        std::lock_guard lock(registry_mu);
        askpass = askpass_on && (!out->shell || askpass_terminals);
    }
    {
        std::lock_guard lock(m.mu);
        askpass = askpass && m.agent_level >= 11;
    }
    const u8 flags = (quiet ? kQuiet : 0) | (out->keep ? kKeep : 0) | (out->work ? kWork : 0) | (askpass ? kAskpass : 0);
    if (!rows) w.u8(flags).str(out->done);  // (an agent from before the flags reads no further, and one from before 4 no further than them)
    else w.u8(flags);
    std::string a;
    bool ok = m.call(rows ? kSpawnPty : kSpawn, w.b, &a);
    std::string why = std::format("no connection to {}", hop_label(host_));
    if (ok) {
        Reader r(a.data(), a.size());
        ok = r.u8() != 0;
        why = r.str();
    }
    if (!ok) {
        {
            std::lock_guard lock(m.mu);
            m.procs.erase(id);
        }
        for (const int fd : {in[0], in[1], o[0], o[1], e[0], e[1]})
            if (fd >= 0) ::close(fd);
        if (err) *err = why;
        return false;
    }
    Impl::Proc* proc;
    {
        std::lock_guard lock(m.mu);
        proc = m.procs[id].get();
    }
    // What is written to its input goes there (a terminal's ahead of what is
    // big, anything else's behind it); what it writes comes back into its pipes.
    if (pipe_cloexec(proc->wake))
        for (const int fd : proc->wake) ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    proc->pump_in = jthread_start([&m, proc, id, fd = in[0], bulk = rows == 0](std::stop_token stop) {
        // (Stopping writes to its wake pipe: a read that waits is not woken by closing its pipe.)
        std::stop_callback woken(stop, [w = proc->wake[1]] {
            if (w >= 0) [[maybe_unused]] const ssize_t n = ::write(w, "x", 1);
        });
        char buf[65536];
        std::string held;  // (read, and not sent yet)
        bool at_end = false;
        while (!stop.stop_requested()) {
            {
                // The program there has not taken what it was sent: nothing more goes until it has
                // (so that whatever writes here waits, as a program writing into a full pipe does).
                // Nor while one kept running there is without its connection: what is typed goes when it is back.
                // (Rare, and short: looked at again a few times a second.)
                std::unique_lock lock(m.mu);
                if (proc->keep && !m.up && !proc->exited && !m.closing) {
                    m.cv.wait_for(lock, std::chrono::milliseconds(100));
                    continue;
                }
                if (proc->in_paused && !proc->exited) {  // (once it has ended, nothing says that it takes more)
                    m.cv.wait_for(lock, std::chrono::milliseconds(100), [&] { return !proc->in_paused || proc->exited; });
                    continue;
                }
            }
            if (!held.empty()) {
                Writer chunk;
                chunk.u32(id).str(held);
                held.clear();
                m.send(kStdin, chunk.b, true, bulk);  // (a program fed faster than the connection takes it waits)
                continue;
            }
            if (at_end) break;
            // (Waiting for ever: for input, or to be stopped.)
            pollfd ready[2] = {{fd, POLLIN, 0}, {proc->wake[0], POLLIN, 0}};
            if (::poll(ready, proc->wake[0] >= 0 ? 2 : 1, proc->wake[0] >= 0 ? -1 : 100) <= 0) continue;
            if (ready[1].revents & POLLIN) {
                char drain[16];
                while (::read(proc->wake[0], drain, sizeof drain) > 0) {}
            }
            if (!(ready[0].revents & (POLLIN | POLLHUP | POLLERR))) continue;
            const ssize_t k = ::read(fd, buf, sizeof buf);
            if (k < 0 && errno == EINTR) continue;
            if (k <= 0) at_end = true;
            else held.assign(buf, static_cast<size_t>(k));  // (sent at the top: once the connection and the program can take it)
        }
        Writer done;
        done.u32(id).str("", 0);  // (its input is closed)
        m.send(kStdin, done.b, false, bulk);
    });
    proc->pump_out = jthread_start([&m, proc, id] {
        for (;;) {
            std::pair<int, std::string> item;
            {
                std::unique_lock lock(m.mu);
                m.cv.wait(lock, [&] { return !proc->queue.empty(); });
                item = std::move(proc->queue.front());
                proc->queue.pop_front();
            }
            if (item.first == 0) break;
            // (Into a pipe whose reader has gone, it goes nowhere, at once.)
            const int fd = item.first == 1 ? proc->out_w : proc->err_w;
            if (fd >= 0) write_all(fd, item.second.data(), item.second.size());
            {
                std::lock_guard lock(m.mu);
                proc->held -= std::min(proc->held, item.second.size());
                if (proc->paused && proc->held <= kHoldLess) {  // taken: the agent reads on
                    proc->paused = false;
                    m.flow(id, false);
                }
            }
            m.room.notify_all();
        }
        ::close(proc->out_w);
        if (proc->err_w >= 0) ::close(proc->err_w);
        std::lock_guard lock(m.mu);
        proc->ended = true;
        m.cv.notify_all();
    });
    out->id = id;
    out->in = in[1];
    out->out = o[0];
    out->err = e[0];  // (-1 when its errors are not wanted)
    return true;
}

int Remote::wait(u32 id, int ms) {
    Impl& m = *impl_;
    std::unique_ptr<Impl::Proc> p;
    {
        std::unique_lock lock(m.mu);
        auto it = m.procs.find(id);
        if (it == m.procs.end()) return -1;
        Impl::Proc* proc = it->second.get();
        if (ms < 0) m.cv.wait(lock, [&] { return proc->ended; });
        else if (!m.cv.wait_for(lock, std::chrono::milliseconds(ms), [&] { return proc->ended; })) return -2;
        p = std::move(it->second);
        m.procs.erase(it);
    }
    if (p->pump_out.joinable()) p->pump_out.join();
    p->pump_in.request_stop();  // (if the program's own code has not closed its end of the input yet)
    if (p->pump_in.joinable()) p->pump_in.join();
    ::close(p->in_r);
    return p->status;
}

int Remote::end(u32 proc, int asked_ms, int alone_ms) {
    return process_end_by([&](int ms) { return wait(proc, ms); }, [&](int sig) { kill(proc, sig); }, asked_ms, alone_ms);
}

void Remote::resize(u32 proc, unsigned rows, unsigned cols, unsigned width_px, unsigned height_px) {
    {
        std::lock_guard lock(impl_->mu);  // (kept: told again when the connection comes back, should this one not go now)
        if (auto it = impl_->procs.find(proc); it != impl_->procs.end()) {
            u32* z = it->second->size;
            z[0] = rows, z[1] = cols, z[2] = width_px, z[3] = height_px;
        }
    }
    Writer w;
    w.u32(proc).u32(rows).u32(cols);
    if (width_px && height_px) w.u32(width_px).u32(height_px);
    impl_->send(kResize, w.b);
}

void Remote::watch(u32 watch, u8 what, const std::string& path) {
    Writer w;
    w.u32(watch).u8(what).str(path);
    impl_->send(kWatch, w.b);
}

std::vector<std::string> Remote::log_hosts() {
    std::lock_guard lock(log_mu);
    std::vector<std::string> out;
    for (const auto& [h, d] : logs) out.push_back(h);
    return out;
}

std::vector<std::string> Remote::log(const std::string& host) {
    std::lock_guard lock(log_mu);
    const auto it = logs.find(host);
    return it == logs.end() ? std::vector<std::string>{} : std::vector<std::string>(it->second.begin(), it->second.end());
}

void Remote::set_watch_notify(std::function<void(const std::string&, u32, u8, std::vector<std::string>)> fn) { watch_fn = std::move(fn); }

void Remote::set_edit_notify(std::function<void(const std::string&, u32, std::vector<std::string>)> fn) { edit_fn = std::move(fn); }

void Remote::edited(u32 edit) {
    Writer w;
    w.u32(edit);
    impl_->send(kEdited, w.b);
}

i64 Remote::latency_ms() const {
    std::lock_guard lock(impl_->mu);
    if (!impl_->up) return -1;
    i64 ms = impl_->latency_ms;
    if (impl_->ping_id) ms = std::max(ms, static_cast<i64>((now_ns() - impl_->ping_sent_ns) / 1'000'000));  // (one long on its way: at least that)
    return ms < 0 ? -1 : latency_shown(ms);
}

u32 Remote::connection() const {
    std::lock_guard lock(impl_->mu);
    return impl_->up ? impl_->ups : 0;
}

void Remote::busy(u32 proc) {
    Writer w;
    w.u32(proc);
    impl_->send(kBusy, w.b);
}

int Remote::wave_read(const std::string& path, u64 most, std::string* lanes, u64* size, std::string* why) {
    if (agent_level() < 10) return 1;
    Writer w;
    w.u8(kWaveRead).str(path).u64(most);
    std::string a;
    if (!impl_->call(kWave, w.b, &a, 3'600'000)) return *why = "the connection to " + host_ + " was lost", 2;
    Reader r(a.data(), a.size());
    const bool ok = r.u8() != 0;
    *why = r.str();
    *lanes = r.str();
    *size = r.u64();
    if (!r.ok) return *why = "blit's agent on " + host_ + " answered what blit cannot read", 2;
    return ok ? 0 : 2;
}

void Remote::wave_done(const std::string& lanes) {
    Writer w;
    w.u8(kWaveDone).str(lanes);
    impl_->send(kWave, w.b);
}

int Remote::wave_open(const std::string& path, u64 most, u32* wave, std::string* header, std::string* why) {
    if (agent_level() < 12) return 1;
    Writer w;
    w.u8(kWaveOpen).str(path).u64(most);
    std::string a;
    if (!impl_->call(kWave, w.b, &a, 120'000)) return *why = "the connection to " + host_ + " was lost", 2;
    Reader r(a.data(), a.size());
    const bool ok = r.u8() != 0;
    *why = r.str();
    *wave = r.u32();
    *header = r.str();
    if (!r.ok) return *why = "blit's agent on " + host_ + " answered what blit cannot read", 2;
    return ok ? 0 : 2;
}

int Remote::wave_lanes(u32 wave, const std::vector<std::pair<u32, u64>>& ask, u64 most, std::string* lanes, std::string* why) {
    Writer w;
    w.u8(kWaveLanes).u32(wave).u32(static_cast<u32>(ask.size()));
    for (const auto& [lane, from] : ask) w.u32(lane).u64(from);
    w.u64(most);
    std::string a;
    if (!impl_->call(kWave, w.b, &a, 600'000)) return *why = "the connection to " + host_ + " was lost", 2;
    Reader r(a.data(), a.size());
    const u8 ok = r.u8();
    *why = r.str();
    *lanes = r.str();
    if (!r.ok) return *why = "blit's agent on " + host_ + " answered what blit cannot read", 2;
    return ok == 1 ? 0 : ok == 2 ? 1 : 2;
}

void Remote::wave_close(u32 wave) {
    Writer w;
    w.u8(kWaveClose).u32(wave);
    impl_->send(kWave, w.b);
}

void Remote::kill(u32 proc, int sig) {
    Writer w;
    w.u32(proc).u32(static_cast<u32>(sig));
    impl_->send(kKill, w.b);
}

u64 Remote::held_most() const {
    std::lock_guard lock(impl_->mu);
    return impl_->held_most;
}

}  // namespace blit

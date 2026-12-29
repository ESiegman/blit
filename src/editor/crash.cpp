#include "crash.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <format>
#include <typeinfo>
#include <vector>

#include <cxxabi.h>

#include "amount.hpp"
#include "fsio.hpp"
#include "perfhud.hpp"
#include "profile.hpp"
#include "threadstart.hpp"

#if !defined(_WIN32)
#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#if defined(__APPLE__)
#include <sys/ucontext.h>
#else
#include <ucontext.h>
#endif
#include <unistd.h>
#endif

namespace blit {

#if !defined(_WIN32)
namespace {

// What the handler needs, set before any crash: nothing in it allocates.
char g_dir[1024];
char g_version[64];
char g_reason[512];  // (an exception's what(), set as std::terminate is called)
volatile sig_atomic_t g_in = 0;
constinit bool g_installed = false;
alignas(16) char g_stack[64 * 1024];  // (its own stack: a stack overflow leaves none)

// Writing without allocating: a string, a number in decimal or hex.
struct Out {
    int fd;
    void s(const char* t) {
        if (t) (void)!::write(fd, t, std::strlen(t));
    }
    void u(unsigned long long v) {
        char b[24];
        int n = 0;
        do b[n++] = static_cast<char>('0' + v % 10), v /= 10;
        while (v);
        char r[24];
        for (int i = 0; i < n; ++i) r[i] = b[n - 1 - i];
        (void)!::write(fd, r, static_cast<size_t>(n));
    }
    void x(unsigned long long v) {
        char b[19] = "0x";
        int n = 0;
        char d[16];
        do d[n++] = "0123456789abcdef"[v & 15], v >>= 4;
        while (v);
        for (int i = 0; i < n; ++i) b[2 + i] = d[n - 1 - i];
        (void)!::write(fd, b, static_cast<size_t>(2 + n));
    }
};

const char* signal_name(int sig) {
    switch (sig) {
    case SIGSEGV: return "SIGSEGV";
    case SIGBUS: return "SIGBUS";
    case SIGILL: return "SIGILL";
    case SIGFPE: return "SIGFPE";
    case SIGABRT: return "SIGABRT";
    default: return "a signal";
    }
}

int open_report();
void write_report(int fd, int sig, siginfo_t* info, unsigned long long pc);

// Where it crashed: the program counter the signal stopped (0: not known here).
unsigned long long crash_pc(void* ctx) {
    if (!ctx) return 0;
    const ucontext_t* uc = static_cast<const ucontext_t*>(ctx);
#if defined(__APPLE__) && defined(__aarch64__)
    return uc->uc_mcontext ? uc->uc_mcontext->__ss.__pc : 0;
#elif defined(__APPLE__) && defined(__x86_64__)
    return uc->uc_mcontext ? uc->uc_mcontext->__ss.__rip : 0;
#elif defined(__linux__) && defined(__x86_64__)
    return static_cast<unsigned long long>(uc->uc_mcontext.gregs[REG_RIP]);
#elif defined(__linux__) && defined(__aarch64__)
    return uc->uc_mcontext.pc;
#else
    (void)uc;
    return 0;
#endif
}

void on_crash(int sig, siginfo_t* info, void* ctx) {
    if (g_in) {  // (a crash while writing the last: as the system would)
        ::signal(sig, SIG_DFL);
        ::raise(sig);
        return;
    }
    g_in = 1;
    const int fd = g_dir[0] ? open_report() : -1;
    if (fd >= 0) write_report(fd, sig, info, crash_pc(ctx));
    // Then as the system would have it: its own report (macOS's .ips), a core.
    ::signal(sig, SIG_DFL);
    if (sig == SIGABRT || !info || info->si_code <= 0) ::raise(sig);  // (sent, not a fault: sent again; a fault happens again on return)
}

int open_report() {
    char path[1200];
    std::strcpy(path, g_dir);
    std::strcat(path, "/blit-");
    {
        char num[24];
        auto put = [&](unsigned long long v) {
            int n = 0;
            char b[24];
            do b[n++] = static_cast<char>('0' + v % 10), v /= 10;
            while (v);
            for (int i = 0; i < n; ++i) num[i] = b[n - 1 - i];
            num[n] = 0;
            std::strcat(path, num);
        };
        put(static_cast<unsigned long long>(::time(nullptr)));
        std::strcat(path, "-");
        put(static_cast<unsigned long long>(::getpid()));
    }
    std::strcat(path, ".crash");
    return ::open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
}

void write_report(int fd, int sig, siginfo_t* info, unsigned long long pc) {
    {
        Out o{fd};
        o.s("blit-crash 1\nversion ");
        o.s(g_version);
        o.s("\nwhen ");
        o.u(static_cast<unsigned long long>(::time(nullptr)));
        o.s("\npid ");
        o.u(static_cast<unsigned long long>(::getpid()));
        struct utsname un{};
        if (::uname(&un) == 0) {
            o.s("\nsystem ");
            o.s(un.sysname);
            o.s(" ");
            o.s(un.release);
            o.s(" ");
            o.s(un.machine);
        }
        o.s("\nsignal ");
        o.s(signal_name(sig));
        if (sig == SIGSEGV || sig == SIGBUS) {
            o.s("\naddress ");
            o.x(reinterpret_cast<unsigned long long>(info ? info->si_addr : nullptr));
        }
        if (g_reason[0]) {
            o.s("\nexception ");
            o.s(g_reason);
        }
        o.s("\n");
        // The last frame's time, the memory, and the last commands run,
        // oldest first (perfhud.cpp: written with write(2) alone too).
        perf::crash_write(fd, now_ns());
        // The frames, innermost first, from where it crashed: those of this
        // handler and the system's way into it left out (up to the one at
        // the program counter the signal stopped; all of them where that is
        // not known, or not among them, as for abort's).
        void* frames[96];
        const int n = ::backtrace(frames, 96);
        int from = 0;
        bool found = false;
        for (int i = 0; pc && i < n && i < 12; ++i)
            if (reinterpret_cast<unsigned long long>(frames[i]) == pc) {
                from = i, found = true;
                break;
            }
        auto frame = [&](void* at) {
            Dl_info d{};
            const bool known = ::dladdr(at, &d) && d.dli_fname;
            o.s("a ");
            o.x(reinterpret_cast<unsigned long long>(at));
            o.s(" ");
            o.x(reinterpret_cast<unsigned long long>(known ? d.dli_fbase : nullptr));
            o.s(" ");
            o.s(known ? d.dli_fname : "?");
            o.s("\t");
            o.s(known && d.dli_sname ? d.dli_sname : "");
            o.s("\n");
        };
        // (Said where the first frame is where it stopped, not where a call
        // returns to, as all the others are: crash_report_readable.)
        auto at_pc = [&] {
            o.s("pc ");
            o.x(pc);
            o.s("\n");
        };
        if (found) at_pc();
        // (macOS's backtrace from a signal handler goes from the system's
        // _sigtramp to the caller of the function that crashed, leaving it
        // out: the program counter first, then the frames after _sigtramp.)
        if (pc && !found)
            for (int i = 0; i < n && i < 12; ++i) {
                Dl_info d{};
                if (::dladdr(frames[i], &d) && d.dli_sname && std::strstr(d.dli_sname, "sigtramp")) {
                    at_pc();
                    frame(reinterpret_cast<void*>(pc));
                    from = i + 1;
                    break;
                }
            }
        for (int i = from; i < n; ++i) frame(frames[i]);
        ::close(fd);
    }
}

void on_terminate() {
    // (An exception nobody caught, thrown by the C++ library, blit itself
    // being built without them: its type, for the report SIGABRT writes.)
    if (const std::type_info* t = abi::__cxa_current_exception_type()) {
        int status = 0;
        char* name = abi::__cxa_demangle(t->name(), nullptr, nullptr, &status);
        std::strncpy(g_reason, status == 0 && name ? name : t->name(), sizeof g_reason - 1);
        std::free(name);
    } else {
        std::strncpy(g_reason, "std::terminate called with none", sizeof g_reason - 1);
    }
    std::abort();
}

}  // namespace

void crash_watch(const std::string& dir, const std::string& version) {
    if (dir.empty()) {  // (turned off: the handler stays, and writes nothing)
        g_dir[0] = 0;
        return;
    }
    if (dir.size() >= sizeof g_dir) return;
    std::string why;
    if (!fs_mkdirs(dir, &why)) return;
    std::strncpy(g_dir, dir.c_str(), sizeof g_dir - 1);
    std::strncpy(g_version, version.c_str(), sizeof g_version - 1);
    if (g_installed) return;
    g_installed = true;
    void* warm[2];
    (void)::backtrace(warm, 2);  // (backtrace loads what it needs the first time: done now, not in a crash)
    stack_t ss{};
    ss.ss_sp = g_stack;
    ss.ss_size = sizeof g_stack;
    ::sigaltstack(&ss, nullptr);
    struct sigaction sa{};
    sa.sa_sigaction = on_crash;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    // (buffer.cpp's handler for a mapped file cut short is put in later, and
    // hands a fault not its own to this one.)
    for (const int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) ::sigaction(sig, &sa, nullptr);
    std::set_terminate(on_terminate);
}

std::vector<std::string> crash_reports_new(const std::string& dir) {
    std::vector<std::string> out;
    for (const FsEntry& e : fs_list(dir))
        if (!e.dir && e.name.starts_with("blit-") && e.name.ends_with(".crash")) out.push_back(dir + "/" + e.name);
    std::ranges::sort(out);  // (by the time in their names: oldest first, as long as the times have as many digits)
    for (std::string& p : out) {
        const std::string seen = p.substr(0, p.size() - 6) + ".seen";
        if (::rename(p.c_str(), seen.c_str()) == 0) p = seen;
    }
    return out;
}

#else

void crash_watch(const std::string&, const std::string&) {}
std::vector<std::string> crash_reports_new(const std::string&) { return {}; }

#endif

namespace {

std::string_view field(std::string_view text, std::string_view key) {
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = text.substr(at, nl - at);
        if (line.size() > key.size() && line.starts_with(key) && line[key.size()] == ' ') return line.substr(key.size() + 1);
        at = nl + 1;
    }
    return {};
}

}  // namespace

std::string crash_report_why(std::string_view text) {
    if (const std::string_view e = field(text, "exception"); !e.empty()) return "an exception: " + std::string(e);
    return std::string(field(text, "signal"));
}

std::string crash_report_readable(const std::string& path, std::string* why, std::stop_token stop) {
    std::string text;
    if (!fs_read(path, &text)) {
        if (why) *why = "cannot read " + path;
        return {};
    }
    if (!text.starts_with("blit-crash 1")) {
        if (why) *why = "not a crash report of blit's";
        return {};
    }
    std::string missing;
    // (addresses_named looks one byte before each address, as a call is before
    // where it returns to. The first is the instruction it stopped at: asked
    // for one byte on, or the line before, of another function inlined there
    // perhaps, would be named.)
    const std::string_view pc = field(text, "pc");
    const u64 stopped = pc.empty() ? 0 : std::strtoull(std::string(pc).c_str(), nullptr, 16);
    std::string asked = text;
    if (const std::string first = "\na " + std::string(pc) + " "; stopped)
        if (const size_t at = asked.find(first); at != std::string::npos) asked.replace(at, first.size(), std::format("\na {:#x} ", stopped + 1));
    const auto names = addresses_named(asked, &missing, stop);
    const auto places = alloc_places(text);
    std::string out = "blit " + std::string(field(text, "version")) + " crashed: " + crash_report_why(text);
    if (const std::string_view a = field(text, "address"); !a.empty()) out += " at address " + std::string(a);
    out += "\n";
    if (const std::string_view w = field(text, "when"); !w.empty()) {
        const std::time_t t = static_cast<std::time_t>(std::strtoll(std::string(w).c_str(), nullptr, 10));
        char when[64] = {};
        if (std::tm tm{}; localtime_r(&t, &tm)) std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &tm);
        out += std::string("on ") + when;
    }
    if (const std::string_view p = field(text, "pid"); !p.empty()) out += ", process " + std::string(p);
    if (const std::string_view s = field(text, "system"); !s.empty()) out += ", " + std::string(s);
    out += "\n";
    if (const std::string_view f = field(text, "frame_us"); !f.empty())
        out += std::format("Its last frame took {} (frame {})", time_text(static_cast<double>(std::strtoull(std::string(f).c_str(), nullptr, 10)) * 1e3), field(text, "frames"));
    if (const std::string_view r = field(text, "resident"); !r.empty()) {
        auto size = [](std::string_view b) { return size_text(std::strtoull(std::string(b).c_str(), nullptr, 10)); };
        out += std::format("{}memory in use {} (the most it had been, {})", field(text, "frame_us").empty() ? "Its " : "; ", size(r), size(field(text, "peak")));
    }
    if (!field(text, "frame_us").empty() || !field(text, "resident").empty()) out += "\n";
    // The last commands run (and chords pressed), oldest first.
    std::string cmds;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        const std::string_view line = std::string_view(text).substr(at, nl - at);
        at = nl + 1;
        if (!line.starts_with("cmd ")) continue;
        const size_t sp = line.find(' ', 4);
        if (sp == std::string_view::npos) continue;
        const double ago = static_cast<double>(std::strtoull(std::string(line.substr(4, sp - 4)).c_str(), nullptr, 10)) / 1000.0;
        cmds += std::format("  {:>9.1f} s before  {}\n", ago, line.substr(sp + 1));
    }
    if (!cmds.empty()) out += "\nThe last commands, oldest first:\n" + cmds;
    out += "\nWhat was running, innermost first:\n";
    int k = 0;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        const std::string_view line = std::string_view(text).substr(at, nl - at);
        at = nl + 1;
        if (!line.starts_with("a ")) continue;
        const u64 addr = std::strtoull(std::string(line.substr(2, line.find(' ', 2) - 2)).c_str(), nullptr, 16);
        std::string name, where;
        if (auto it = names.find(stopped && k == 0 ? stopped + 1 : addr); it != names.end() && !it->second.name.empty()) {
            name = it->second.name;
            if (!it->second.file.empty()) where = it->second.file + ":" + std::to_string(it->second.line);
        }
        const auto pl = places.find(addr);
        if (name.empty() && pl != places.end()) name = pl->second.symbol;
        std::string image = pl != places.end() ? pl->second.image : std::string();
        if (const size_t slash = image.rfind('/'); slash != std::string::npos) image = image.substr(slash + 1);
        out += std::format("  #{:<3} {}", k++, name.empty() ? std::format("{:#x}", addr) : name);
        out += where.empty() ? "  (" + image + ")" : "  " + where;
        out += "\n";
    }
    if (!missing.empty()) out += "\n(Not named: " + missing + ".)\n";
    out += "\nThis report stays on this machine: blit sends it nowhere. The raw one is " + path + ".\n";
    std::string readable = path;
    if (const size_t dot = readable.rfind('.'); dot != std::string::npos && dot > readable.rfind('/')) readable.erase(dot);
    readable += ".txt";
    if (!fs_write(readable, out, why)) return {};
    return readable;
}

namespace {

// (Calls itself until the stack is used up.)
int deeper(int n) {
    volatile char room[4096];
    room[static_cast<size_t>(n) % sizeof room] = static_cast<char>(n);
    return n > 0 ? deeper(n % 1000 + 1) + room[0] : 0;
}

}  // namespace

[[noreturn]] void crash_now(std::string_view how) {
    if (how == "abort") std::abort();
    if (how == "throw") {  // (the library's throw: blit has no exceptions of its own)
        std::vector<int> none;
        (void)none.at(static_cast<size_t>(std::rand() % 2 + 1));
    }
    if (how == "overflow") thread_start([] { (void)deeper(1); }).join();
    volatile int* nowhere = nullptr;
    *nowhere = 1;
    std::abort();
}

}  // namespace blit

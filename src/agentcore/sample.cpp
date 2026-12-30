// One look at a machine (sample.hpp).
#include "sample.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>

#if defined(__APPLE__)
#include <libproc.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <pwd.h>
#include <sys/sysctl.h>
#endif

#include "protocol.hpp"

namespace blit {

#if defined(_WIN32)  // (src/agent/windows/machine.cpp)
bool windows_look(std::vector<std::pair<u64, u64>>* cores, std::map<i32, u64>* times, std::map<i32, MachineProc>* procs, MachineSample* s, std::string* why);
void windows_finish(MachineProc& m);
#endif

namespace {

// What the look before left: each core's busy and total time, and each
// process's CPU time (and when).
struct Before {
    std::vector<std::pair<u64, u64>> cores;  // busy, total (ticks)
    std::map<i32, u64> procs;                // CPU time (ns)
    u64 at_ns = 0;
};
// (Never destroyed: a thread nobody waits for may still be at it as the program ends.)
std::mutex& before_mu = *new std::mutex;
Before& before = *new Before;

u64 mono_ns() {
    return static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

struct Raw {
    std::vector<std::pair<u64, u64>> cores;
    std::map<i32, u64> times;  // CPU time (ns)
    std::map<i32, MachineProc> procs;
};

#if defined(__linux__)

std::string slurp(const char* path, size_t most = 1 << 20) {
    std::string s;
    const int fd = ::open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return s;
    char buf[8192];
    for (ssize_t k; s.size() < most && (k = ::read(fd, buf, sizeof buf)) > 0;) s.append(buf, static_cast<size_t>(k));
    ::close(fd);
    return s;
}

// The users' names (from /etc/passwd: a static agent's C library may not look them up).
// (Read once, by whichever thread asks first: the Machine tab's, or the
// main thread's through blit.machine; a static's own initialisation is the
// one the others wait for, and nothing changes it after. Never destroyed,
// as `before` is not.)
std::string user_of(u32 uid) {
    static const std::map<u32, std::string>& names = *[] {
        auto* const made = new std::map<u32, std::string>;
        std::map<u32, std::string>& all = *made;
        const std::string p = slurp("/etc/passwd");
        for (size_t at = 0; at < p.size();) {
            size_t nl = p.find('\n', at);
            if (nl == std::string::npos) nl = p.size();
            const std::string line = p.substr(at, nl - at);
            at = nl + 1;
            const size_t a = line.find(':'), b = a == std::string::npos ? a : line.find(':', a + 1), c = b == std::string::npos ? b : line.find(':', b + 1);
            if (c == std::string::npos) continue;
            all.emplace(static_cast<u32>(std::strtoul(line.c_str() + b + 1, nullptr, 10)), line.substr(0, a));
        }
        return made;
    }();
    const auto it = names.find(uid);
    return it != names.end() ? it->second : std::to_string(uid);
}

bool look(Raw& r, MachineSample* s, std::string* why) {
    const std::string stat = slurp("/proc/stat");
    if (stat.empty()) return *why = "/proc/stat cannot be read", false;
    for (size_t at = 0; at < stat.size();) {
        size_t nl = stat.find('\n', at);
        if (nl == std::string::npos) nl = stat.size();
        const std::string line = stat.substr(at, nl - at);
        at = nl + 1;
        if (!line.starts_with("cpu") || line.size() < 4 || line[3] == ' ') continue;  // (each core's: "cpu0 ...", not the sum)
        const char* p = line.c_str() + line.find(' ');
        u64 v[10] = {}, total = 0;
        for (u64& x : v) {
            char* end = nullptr;
            x = std::strtoull(p, &end, 10);
            if (end == p) break;
            p = end;
        }
        for (int i = 0; i < 8; ++i) total += v[i];  // (guest time is in user's already)
        r.cores.emplace_back(total - v[3] - v[4], total);
    }
    const std::string mem = slurp("/proc/meminfo");
    auto kb = [&](const char* name) -> u64 {
        const size_t at = mem.find(std::string("\n") + name + ":");
        const size_t first = mem.starts_with(std::string(name) + ":") ? 0 : at == std::string::npos ? at : at + 1;
        return first == std::string::npos ? 0 : std::strtoull(mem.c_str() + first + std::strlen(name) + 1, nullptr, 10) * 1024;
    };
    s->mem_total = kb("MemTotal");
    const u64 avail = kb("MemAvailable");
    s->mem_used = s->mem_total > avail ? s->mem_total - avail : 0;
    s->mem_cached = std::min(s->mem_total - s->mem_used, kb("Cached") + kb("Buffers") + kb("SReclaimable"));
    s->swap_total = kb("SwapTotal");
    s->swap_used = s->swap_total - std::min(s->swap_total, kb("SwapFree"));
    const std::string load = slurp("/proc/loadavg");
    std::sscanf(load.c_str(), "%lf %lf %lf", &s->load[0], &s->load[1], &s->load[2]);
    static const double tick_ns = 1e9 / static_cast<double>(::sysconf(_SC_CLK_TCK));
    static const u64 page = static_cast<u64>(::sysconf(_SC_PAGESIZE));
    DIR* d = ::opendir("/proc");
    if (!d) return true;
    while (const dirent* e = ::readdir(d)) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        const i32 pid = std::atoi(e->d_name);
        char path[64];
        std::snprintf(path, sizeof path, "/proc/%d/stat", pid);
        const std::string st = slurp(path, 4096);
        const size_t open = st.find('('), close = st.rfind(')');
        if (open == std::string::npos || close == std::string::npos || close < open) continue;
        std::vector<u64> f;  // (the fields after its name, the state first)
        const char* p = st.c_str() + close + 2;
        for (int i = 0; i < 24 && *p; ++i) {
            while (*p == ' ') ++p;
            f.push_back(std::strtoull(p, nullptr, 10));
            while (*p && *p != ' ') ++p;
        }
        if (f.size() < 22) continue;
        MachineProc m;
        m.pid = pid;
        m.command = st.substr(open + 1, close - open - 1);
        m.rss = f[21] * page;
        struct stat ps{};
        std::snprintf(path, sizeof path, "/proc/%d", pid);
        if (::stat(path, &ps) == 0) m.user = std::to_string(ps.st_uid);
        r.times[pid] = static_cast<u64>(static_cast<double>(f[11] + f[12]) * tick_ns);
        r.procs.emplace(pid, std::move(m));
    }
    ::closedir(d);
    return true;
}

void finish(MachineProc& m) {
    m.user = user_of(static_cast<u32>(std::strtoul(m.user.c_str(), nullptr, 10)));
    char path[64];
    std::snprintf(path, sizeof path, "/proc/%d/cmdline", m.pid);
    std::string cmd = slurp(path, 4096);
    while (!cmd.empty() && cmd.back() == '\0') cmd.pop_back();
    std::replace(cmd.begin(), cmd.end(), '\0', ' ');
    if (!cmd.empty()) m.command = cmd.substr(0, 300);
}

#elif defined(__APPLE__)

bool look(Raw& r, MachineSample* s, std::string* why) {
    natural_t n = 0;
    processor_info_array_t info = nullptr;
    mach_msg_type_number_t count = 0;
    if (host_processor_info(mach_host_self(), PROCESSOR_CPU_LOAD_INFO, &n, &info, &count) != KERN_SUCCESS) return *why = "the processors' figures cannot be read", false;
    for (natural_t i = 0; i < n; ++i) {
        const integer_t* t = info + CPU_STATE_MAX * i;
        const u64 busy = static_cast<u64>(t[CPU_STATE_USER]) + static_cast<u64>(t[CPU_STATE_SYSTEM]) + static_cast<u64>(t[CPU_STATE_NICE]);
        r.cores.emplace_back(busy, busy + static_cast<u64>(t[CPU_STATE_IDLE]));
    }
    vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(info), count * sizeof(integer_t));
    u64 total = 0;
    size_t len = sizeof total;
    sysctlbyname("hw.memsize", &total, &len, nullptr, 0);
    s->mem_total = total;
    vm_statistics64_data_t vm{};
    mach_msg_type_number_t vcount = HOST_VM_INFO64_COUNT;
    if (host_statistics64(mach_host_self(), HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&vm), &vcount) == KERN_SUCCESS) {
        const u64 page = vm_kernel_page_size;
        const u64 app = vm.internal_page_count > vm.purgeable_count ? vm.internal_page_count - vm.purgeable_count : 0;
        s->mem_used = std::min(total, (app + vm.wire_count + vm.compressor_page_count) * page);  // (as Activity Monitor counts it)
        s->mem_cached = std::min(total - s->mem_used, (static_cast<u64>(vm.external_page_count) + vm.purgeable_count) * page);
    }
    xsw_usage sw{};
    len = sizeof sw;
    if (sysctlbyname("vm.swapusage", &sw, &len, nullptr, 0) == 0) s->swap_total = sw.xsu_total, s->swap_used = sw.xsu_used;
    getloadavg(s->load, 3);
    mach_timebase_info_data_t tb{};
    mach_timebase_info(&tb);
    std::vector<pid_t> pids(4096);
    int got = proc_listallpids(pids.data(), static_cast<int>(pids.size() * sizeof(pid_t)));
    if (got > 0 && static_cast<size_t>(got) >= pids.size()) {
        pids.resize(static_cast<size_t>(got) * 2);
        got = proc_listallpids(pids.data(), static_cast<int>(pids.size() * sizeof(pid_t)));
    }
    for (int i = 0; i < got; ++i) {
        const pid_t pid = pids[static_cast<size_t>(i)];
        if (pid <= 0) continue;
        proc_bsdshortinfo b{};
        if (proc_pidinfo(pid, PROC_PIDT_SHORTBSDINFO, 0, &b, sizeof b) != sizeof b) continue;
        MachineProc m;
        m.pid = pid;
        m.command = b.pbsi_comm;
        m.user = std::to_string(b.pbsi_uid);
        proc_taskinfo ti{};
        if (proc_pidinfo(pid, PROC_PIDTASKINFO, 0, &ti, sizeof ti) == sizeof ti) {  // (another user's: not readable but by root)
            m.rss = ti.pti_resident_size;
            r.times[pid] = (ti.pti_total_user + ti.pti_total_system) * tb.numer / tb.denom;  // (Mach's time units, not ns, on Apple's chips)
        }
        r.procs.emplace(pid, std::move(m));
    }
    return true;
}

void finish(MachineProc& m) {
    const passwd* pw = ::getpwuid(static_cast<uid_t>(std::strtoul(m.user.c_str(), nullptr, 10)));
    if (pw) m.user = pw->pw_name;
    // Its arguments (KERN_PROCARGS2: argc, the program's path, then argv), where they can be read.
    int mib[3] = {CTL_KERN, KERN_PROCARGS2, m.pid};
    std::string buf(64 * 1024, '\0');
    size_t len = buf.size();
    if (sysctl(mib, 3, buf.data(), &len, nullptr, 0) != 0 || len < sizeof(int)) return;
    int argc = 0;
    std::memcpy(&argc, buf.data(), sizeof argc);
    size_t at = sizeof argc;
    while (at < len && buf[at]) ++at;  // (the path)
    while (at < len && !buf[at]) ++at;
    std::string cmd;
    for (int k = 0; k < argc && at < len; ++k) {
        const size_t end = std::min(len, buf.find('\0', at));
        cmd += (cmd.empty() ? "" : " ") + buf.substr(at, end - at);
        at = end + 1;
    }
    if (!cmd.empty()) m.command = cmd.substr(0, 300);
}

#elif defined(_WIN32)

bool look(Raw& r, MachineSample* s, std::string* why) { return windows_look(&r.cores, &r.times, &r.procs, s, why); }
void finish(MachineProc& m) { windows_finish(m); }

#else

bool look(Raw&, MachineSample*, std::string* why) { return *why = "this system's figures are not read", false; }
void finish(MachineProc&) {}

#endif

}  // namespace

bool machine_sample(u32 most, MachineSample* out, std::string* why) {
    std::lock_guard lock(before_mu);
    Raw r;
    MachineSample s;
    if (!look(r, &s, why)) return false;
    u64 now = mono_ns();
    if (before.at_ns == 0) {  // (the first look: what is busy measured over a moment)
        before.cores = r.cores;
        before.procs = r.times;
        before.at_ns = now;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        r = {};
        s = {};
        if (!look(r, &s, why)) return false;
        now = mono_ns();
    }
    u64 busy = 0, total = 0;
    for (size_t i = 0; i < r.cores.size(); ++i) {
        const auto [b0, t0] = i < before.cores.size() ? before.cores[i] : std::pair<u64, u64>{0, 0};
        const u64 db = r.cores[i].first - std::min(b0, r.cores[i].first), dt = r.cores[i].second - std::min(t0, r.cores[i].second);
        s.cores.push_back(dt ? 100.0 * static_cast<double>(db) / static_cast<double>(dt) : 0);
        busy += db, total += dt;
    }
    s.cpu = total ? 100.0 * static_cast<double>(busy) / static_cast<double>(total) : 0;
    const double span = static_cast<double>(std::max<u64>(1, now - before.at_ns));
    std::vector<MachineProc> all;
    for (auto& [pid, m] : r.procs) {
        if (const auto t = r.times.find(pid); t != r.times.end()) {
            const auto was = before.procs.find(pid);
            const u64 d = was != before.procs.end() && was->second <= t->second ? t->second - was->second : 0;
            m.cpu = 100.0 * static_cast<double>(d) / span;
        }
        all.push_back(std::move(m));
    }
    s.procs = static_cast<u32>(all.size());
    before.cores = std::move(r.cores);
    before.procs = std::move(r.times);
    before.at_ns = now;
    auto top = [&](auto key) {
        std::vector<MachineProc> v = all;
        const size_t n = std::min<size_t>(most, v.size());
        std::partial_sort(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(n), v.end(), [&](const MachineProc& a, const MachineProc& b) { return key(a) > key(b); });
        v.resize(n);
        for (MachineProc& m : v) finish(m);
        return v;
    };
    s.by_cpu = top([](const MachineProc& m) { return m.cpu; });
    s.by_mem = top([](const MachineProc& m) { return static_cast<double>(m.rss); });
    *out = std::move(s);
    return true;
}

namespace {

void put_procs(blit_wire::Writer& w, const std::vector<MachineProc>& v) {
    w.u32(static_cast<uint32_t>(v.size()));
    for (const MachineProc& m : v) w.u32(static_cast<uint32_t>(m.pid)).str(m.user).str(m.command).u64(std::bit_cast<uint64_t>(m.cpu)).u64(m.rss);
}

bool get_procs(blit_wire::Reader& r, std::vector<MachineProc>* v) {
    for (uint32_t n = r.u32(); n > 0 && r.ok && v->size() < 10000; --n) {
        MachineProc m;
        m.pid = static_cast<i32>(r.u32());
        m.user = r.str();
        m.command = r.str();
        m.cpu = std::bit_cast<double>(r.u64());
        m.rss = r.u64();
        v->push_back(std::move(m));
    }
    return r.ok;
}

}  // namespace

std::string machine_sample_encode(const MachineSample& s) {
    blit_wire::Writer w;
    w.u64(std::bit_cast<uint64_t>(s.cpu)).u32(static_cast<uint32_t>(s.cores.size()));
    for (const double c : s.cores) w.u64(std::bit_cast<uint64_t>(c));
    w.u64(s.mem_total).u64(s.mem_used).u64(s.mem_cached).u64(s.swap_total).u64(s.swap_used);
    for (const double l : s.load) w.u64(std::bit_cast<uint64_t>(l));
    w.u32(s.procs);
    put_procs(w, s.by_cpu);
    put_procs(w, s.by_mem);
    return w.b;
}

bool machine_sample_decode(std::string_view bytes, MachineSample* out) {
    blit_wire::Reader r(bytes.data(), bytes.size());
    MachineSample s;
    s.cpu = std::bit_cast<double>(r.u64());
    for (uint32_t n = r.u32(); n > 0 && r.ok && s.cores.size() < 4096; --n) s.cores.push_back(std::bit_cast<double>(r.u64()));
    s.mem_total = r.u64(), s.mem_used = r.u64(), s.mem_cached = r.u64(), s.swap_total = r.u64(), s.swap_used = r.u64();
    for (double& l : s.load) l = std::bit_cast<double>(r.u64());
    s.procs = r.u32();
    if (!get_procs(r, &s.by_cpu) || !get_procs(r, &s.by_mem)) return false;
    *out = std::move(s);
    return true;
}

}  // namespace blit

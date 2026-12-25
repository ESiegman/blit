// Kernels that outlive blit (kernelkeep.hpp): a keeper itself, this test
// started again as one, over a small shell script that reads and answers as
// blit's Python helper does (lines), or as a shell with a marked prompt
// does (not lines). What it was asked and said comes back to the next blit,
// what the file has is let go of, the cells that wait are run with no blit,
// each cell's time and memory are measured, and it ends when told to or
// once idle. And the same through the agent's pump and lists.
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "kernelkeep.hpp"
#include "pty.hpp"
#include "treemem.hpp"

using namespace blit;

namespace {

int failed = 0, passed = 0;

void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) {
        ++passed;
        return;
    }
    std::printf("FAIL: %s\n  got:  %s\n  want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}
void check(const std::string& what, bool got) { check(what, got ? "yes" : "no", "yes"); }

bool wait_for(const std::function<bool()>& f, int ms = 8000) {
    for (int k = 0; k < ms / 10; ++k) {
        if (f()) return true;
        ::usleep(10'000);
    }
    return f();
}

std::string self;

bool run(const std::vector<std::string>& argv, int* in, int* out, std::string* why) {
    Piped p;
    if (!pipe_spawn(argv, {}, {}, false, &p, why, nullptr, true)) return false;
    ::close(p.err);
    *in = p.in, *out = p.out;
    return true;
}

// blit's side of a keeper, as far as a test needs it.
struct Client {
    int in = -1, out = -1;  // (a socket: the same one)
    std::string got;        // the records, a line each: "o:text"
    std::string joined, no, ended;
    KeepFields info;
    bool live = false;
    u64 last = 0;  // the last record's number
    std::string buf;
    bool answer = true;  // (kKeepThere)

    explicit Client(int fd = -1) : in(fd), out(fd) {}
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;
    ~Client() { drop(); }
    void drop() {
        if (out >= 0 && out != in) ::close(out);
        if (in >= 0) ::close(in);
        in = out = -1;
    }
    void say(u8 type, const KeepFields& f) {
        const std::string m = keep_message(type, keep_pack(f));
        if (in == out) (void)keep_put(in, m);
        else (void)!::write(in, m.data(), m.size());
    }
    void hear(int ms = 20) {
        fd_set r;
        FD_ZERO(&r);
        FD_SET(out, &r);
        timeval tv{0, ms * 1000};
        if (out < 0 || ::select(out + 1, &r, nullptr, nullptr, &tv) <= 0) return;
        char b[65536];
        const ssize_t n = ::read(out, b, sizeof b);
        if (n <= 0) return;
        buf.append(b, static_cast<size_t>(n));
        (void)keep_messages(&buf, [&](u8 type, std::string_view body) {
            const KeepFields f = type == kKeepRecord ? KeepFields() : keep_unpack(body);
            if (type == kKeepJoined) joined = "yes", info = f;
            if (type == kKeepNo) no = keep_field(f, "why");
            if (type == kKeepNow) live = true, got += "--\n";
            if (type == kKeepEnded) ended = keep_field(f, "status");
            if (type == kKeepThere && answer) say(kKeepHere, {});
            if (type != kKeepRecord) return;
            last = 0;
            for (size_t k = 8; k > 0; --k) last = last << 8 | static_cast<unsigned char>(body[k]);
            got += body[0];
            got += ":";
            got += body[0] == kRecordCost ? "" : std::string(body.substr(9));
            if (body[0] == kRecordCost) cost = body.substr(9);
            if (got.back() != '\n') got += "\n";
        });
    }
    std::string cost;
    bool until(const std::function<bool()>& f, int ms = 8000) {
        // (By the clock: a Mac's socket gives 8 KB at a time.)
        for (const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms); !f() && std::chrono::steady_clock::now() < end;) hear();
        return f();
    }
    bool has(const std::string& s, int ms = 8000) {
        return until([&] { return got.find(s) != std::string::npos; }, ms);
    }
    void cell(const std::string& n, const std::string& cmd) { say(kKeepWrite, {{"bytes", n + " " + cmd + "\n"}, {"works", "1"}, {"cell", "1"}, {"key", n}}); }
};

// 64 MB in use (each page written, so that no compiler leaves it out).
struct Big {
    std::vector<char> room = std::vector<char>(64u << 20);
    Big() {
        volatile char* const p = room.data();
        for (size_t k = 0; k < room.size(); k += 1024) p[k] = 'x';
    }
};

KernelKeep lines_kernel() {
    KernelKeep k;
    k.argv = {"/bin/sh", "-c", "while read -r n cmd; do echo \"start $n\"; if eval \"$cmd\"; then echo \"done $n ok\"; else echo \"done $n no\"; fi; done"};
    k.labels = {{"path", "/a b/x.ipynb"}, {"lang", "python"}};
    k.begin = "start ", k.done = "done ", k.good = "ok", k.bulk = "out ", k.pass = {"val ", "also "};
    k.keep = true;
    return k;
}
int start(const KernelKeep& k, std::string* id) {
    std::string why;
    const int fd = kernel_keep_start(self, k, run, id, &why);
    check("a keeper starts", fd >= 0 ? "" : why, "");
    return fd;
}
const KernelKept* find(const std::vector<KernelKept>& all, const std::string& id) {
    for (const KernelKept& k : all)
        if (k.id == id) return &k;
    return nullptr;
}
bool gone(const std::string& id, int ms = 8000) {
    return wait_for([&] { return !find(kernel_kept_list(), id); }, ms);
}

void test_text() {
    KernelKept a;
    a.id = "00aa", a.labels = {{"path", "/a\tb\n100%.ipynb"}, {"lang", "python"}};
    a.pid = 12, a.keeper = 11, a.started = 99, a.quiet_s = 3, a.idle_s = 60, a.memory = 1u << 20, a.waiting = 2, a.busy = true, a.status = 4;
    const std::string s = kernel_kept_text({a, a});
    const std::vector<KernelKept> b = kernel_kept_read("Welcome to the machine\n" + s + "blit-kernel\tid=../x\n");
    check("a list as a text, read back", std::to_string(b.size()), "2");
    if (b.size() == 2) check("  as it was", kernel_kept_text(b), s);
    if (b.size() == 2) check("  its path", b[1].label("path"), a.label("path"));
    check("nothing is no kernels", kernel_kept_read("").empty());
}

void test_memory() {
    check("a line of /proc", std::to_string(proc_kb_line("VmPeak:\t 9 kB\nVmHWM:\t  123 kB\nVmRSS:\t 7 kB", "VmHWM:")), "125952");
    check("  the last, with no line end", std::to_string(proc_kb_line("VmPeak:\t 9 kB\nVmRSS:\t 7 kB", "VmRSS:")), "7168");
    check("  not there", std::to_string(proc_kb_line("VmPeak:\t 9 kB\n", "VmRSS:")), "0");
#if defined(__linux__) || defined(__APPLE__)
    TreeMemory m(::getpid());
    const u64 before = m.now();
    check("this process's memory", before > 100'000);
    m.begin();
    {
        const Big big;
        check("  is more with more in use", m.now() > before + (48u << 20));
        m.look();
    }
    check("  and the most is known when it is given back", m.most() > before + (48u << 20));
#if defined(__linux__)
    m.begin();
    { const Big big; }
    check("  also with no look in between", m.most() > before + (48u << 20));
#endif
    // What it starts counts too.
    std::string why;
    int in = -1, out = -1;
    check("  a child", run({self, "--big"}, &in, &out, &why));
    check("  counts", wait_for([&] { return m.now() > before + (48u << 20); }));
    ::close(in), ::close(out);
#endif
}

void test_rejoin() {
    std::string id;
    {
        Client a(start(lines_kernel(), &id));
        a.say(kKeepJoin, {{"wait", "1000"}});
        check("joined at once", a.until([&] { return a.live; }));
        check("  its labels", keep_field(a.info, "label.path"), "/a b/x.ipynb");
        a.cell("1", "echo out one; echo val two; echo also three; x=5");
        check("a cell's output", a.has("c:"));
        check("  in order", a.got, "--\ni:1 echo out one; echo val two; echo also three; x=5\no:start 1\no:out one\no:val two\no:also three\no:done 1 ok\nc:\n");
        a.say(kKeepMark, {{"upto", std::to_string(a.last)}});
        a.cell("2", "echo out early; sleep 0.6; echo out late $x");
        check("a second", a.has("o:out early"));
        // (Gone in the middle of it.)
    }
    ::usleep(900'000);
    const std::vector<KernelKept> all = kernel_kept_list();
    const KernelKept* const k = find(all, id);
    check("listed with no blit", k && !k->joined && !k->ended && !k->busy);
    check("  by its labels", k ? k->label("lang") : "", "python");
    Client b(kernel_keep_reach(id));
    b.say(kKeepJoin, {{"wait", "1000"}});
    check("joined again", b.until([&] { return b.live; }));
    check("  what the file has let go of, the rest there", b.got,
          "i:1 echo out one; echo val two; echo also three; x=5\no:start 1\no:done 1 ok\nc:\n"
          "i:2 echo out early; sleep 0.6; echo out late $x\no:start 2\no:out early\no:out late 5\no:done 2 ok\nc:\n--\n");
    check("  and up to where the file has it", keep_number(b.info, "saved") > 0);
    double ms = 0;
    unsigned long long before = 0, most = 0, after = 0;
    check("  the second's time", std::sscanf(b.cost.c_str(), "%lf %llu %llu %llu", &ms, &before, &most, &after) == 4 && ms > 550 && ms < 5000);
#if defined(__linux__) || defined(__APPLE__)
    check("  and memory", before > 0 && most >= before && after > 0);
#endif
    b.cell("3", "echo out $x");
    check("  its variables are there", b.has("o:out 5"));

    // Another blit is told that it is taken, and why; one whose blit no longer answers is its own.
    {
        Client c(kernel_keep_reach(id));
        c.say(kKeepJoin, {{"wait", "3000"}});
        check("a second blit", wait_for([&] {
                  b.hear(5), c.hear(5);
                  return !c.no.empty();
              }) && c.joined.empty());
    }
    Client d(kernel_keep_reach(id));
    d.say(kKeepJoin, {{"wait", "300"}});
    check("  the first being stuck, has it", d.until([&] { return d.live; }));

    // A signal, and its end.
    d.cell("4", "trap 'echo out caught' INT; sleep 5 & wait; trap - INT; true");
    d.has("start 4");
    ::usleep(150'000);
    d.say(kKeepSignal, {{"sig", std::to_string(SIGINT)}});
    check("a signal", d.has("out caught", 3000));
    d.has("done 4");
    d.cell("5", "exit 7");
    check("its end", d.until([&] { return !d.ended.empty(); }) && d.ended == "7");
    check("  and nothing left", gone(id));
}

void test_waiting() {
    std::string id;
    const auto item = [](const std::string& n, const std::string& cmd) { return keep_pack({{"key", n}, {"bytes", n + " " + cmd + "\n"}, {"works", "1"}, {"note", "note " + n}}); };
    {
        Client a(start(lines_kernel(), &id));
        a.say(kKeepJoin, {});
        a.cell("1", "sleep 0.3; echo out one");
        a.say(kKeepWaits, {{"clear", "1"}, {"item", item("2", "echo out two")}, {"item", item("3", "echo out three; false")}, {"item", item("4", "echo out four")}});
        check("cells wait", a.has("start 1"));
    }
    check("they run with no blit, as far as one that fails", wait_for([&] {
              const auto all = kernel_kept_list();
              const KernelKept* const k = find(all, id);
              return k && !k->busy && !k->waiting;
          }));
    Client b(kernel_keep_reach(id));
    b.say(kKeepJoin, {});
    b.until([&] { return b.live; });
    check("  and are there", b.has("o:out three", 100) && b.got.find("i:note 2\no:start 2\no:out two\no:done 2 ok\n") != std::string::npos);
    check("  the last is not run", b.got.find("four") == std::string::npos);
    check("ended from outside", kernel_kept_end(id) && gone(id));
}

// What the kernel is told once its blit has gone (a debugger there let go
// of), and the memory of what one of its programs left running.
void test_alone() {
    KernelKeep k = lines_kernel();
    k.argv = {"/bin/sh", "-c", "while read -r n cmd; do if [ \"$n\" = gone ]; then g=yes; continue; fi; echo \"start $n\"; eval \"$cmd\"; echo \"done $n ok\"; done"};
    k.alone = "gone\n";
    std::string id;
    {
        Client a(start(k, &id));
        a.say(kKeepJoin, {});
        a.cell("1", "echo out ${g:-no}; sleep 0.3");
        check("not told while blit is there", a.has("out no"));
    }
    Client b(kernel_keep_reach(id));
    b.say(kKeepJoin, {});
    b.until([&] { return b.live; });
    b.cell("2", "echo out $g");
    check("told that blit had gone", b.has("out yes"));
#if defined(__linux__) || defined(__APPLE__)
    // (`--big` whose parent ends at once: nobody's child but the keeper's.)
    b.cell("3", "mkfifo \"$TMPDIR/hold\"; ('" + self + "' --big < \"$TMPDIR/hold\" > /dev/null 2>&1 &); exec 9> \"$TMPDIR/hold\"; sleep 0.6");
    b.until([&] { return std::ranges::count(b.got, 'c') >= 1 && b.got.find("done 3") != std::string::npos && b.got.ends_with("c:\n"); });
    unsigned long long before = 0, most = 0;
    double ms = 0;
    check("the memory of a program left running counts", std::sscanf(b.cost.c_str(), "%lf %llu %llu", &ms, &before, &most) == 3 && most > before + (48u << 20));
    b.cell("4", "exec 9>&-");
    b.has("done 4");
#endif
    b.say(kKeepEnd, {});
    check("  ended", b.until([&] { return !b.ended.empty(); }) && gone(id));
}

// A shell with a marked prompt: bytes, the prompt anywhere.
void test_bytes() {
    KernelKeep k = lines_kernel();
    k.argv = {"/bin/sh", "-c", "printf '<<0 >>'; while read -r cmd; do eval \"$cmd\"; printf '<<%s >>' $?; done"};
    k.lines = false, k.begin.clear(), k.done = "<<", k.stop = ">>", k.good = "0 ", k.greets = true;
    std::string id;
    Client a(start(k, &id));
    a.say(kKeepJoin, {});
    ::usleep(200'000);  // (its first prompt has come by itself long before anything is asked)
    a.say(kKeepWrite, {{"bytes", "echo 'PS1=<<$n $?>>'; sleep 0.2\n"}, {"works", "1"}});  // (its variables: the prompt as it is written is no end)
    a.say(kKeepWrite, {{"bytes", "printf 'a<b'; sleep 0.6; printf '<c'\n"}, {"works", "1"}, {"cell", "1"}, {"note", "the note"}});
    a.say(kKeepWrite, {{"bytes", "printf second; false\n"}, {"works", "1"}, {"cell", "1"}});
    check("a shell's cells", a.until([&] { return a.got.find("<<1 >>") != std::string::npos && a.got.ends_with("c:\n"); }));
    std::string flat;
    for (size_t at = 0; at < a.got.size();) {
        const size_t nl = a.got.find('\n', at);
        if (a.got.compare(at, 2, "o:") == 0) flat += a.got.substr(at + 2, nl - at - 2);
        at = nl + 1;
    }
    check("  all of it, once", flat, "<<0 >>PS1=<<$n $?>><<0 >>a<b<c<<0 >>second<<1 >>");
    double ms = 0;
    // (Its first prompt came before the shell was joined, or after.)
    check("  a cell's time is its own", std::sscanf(a.cost.c_str(), "%lf", &ms) == 1 && ms < 500 && (a.got.starts_with("--\n") || a.got.starts_with("o:<<0 >>\n--\n")) && std::ranges::count(a.got, 'c') >= 2 && a.got.find("PS1=") < a.got.find("c:\n"));
    check("  its note", a.got.find("i:the note\n") != std::string::npos);
    a.say(kKeepMark, {{"upto", std::to_string(a.last)}});
    a.say(kKeepEnd, {});
    check("  told to end", a.until([&] { return !a.ended.empty(); }));
    check("  and gone", gone(id));
}

void test_ends() {
    // One that is not to be kept goes with its blit; one with a time to be idle goes after it.
    KernelKeep k = lines_kernel();
    k.keep = false;
    std::string id;
    {
        Client a(start(k, &id));
        a.say(kKeepJoin, {});
        check("not kept, but there while its blit is", a.until([&] { return a.live; }) && find(kernel_kept_list(), id));
    }
    check("  and gone with it", gone(id));
    {
        Client a(start(k, &id));
        a.say(kKeepJoin, {});
        a.say(kKeepBelongs, {{"keep", "1"}, {"idle", "1"}, {"label.path", "/moved.py"}});
        a.cell("1", "sleep 1.5");
        a.has("start 1");
    }
    ::usleep(1'200'000);
    const std::vector<KernelKept> all = kernel_kept_list();
    check("its file moved, kept, and not idle while a cell runs", find(all, id) && find(all, id)->label("path") == "/moved.py");
    check("  gone once idle", gone(id, 5000));

    // Too much written: the oldest goes, and says so.
    k.keep = true;
    Client a(start(k, &id));
    a.say(kKeepJoin, {});
    a.until([&] { return a.live; });
    a.cell("1", "head -c 700000 /dev/zero | tr '\\0' x > \"$TMPDIR/big\"; i=0; while [ $i -lt 120 ]; do printf 'out '; cat \"$TMPDIR/big\"; echo; i=$((i+1)); done");
    a.has("start 1");
    a.drop();
    check("84 MB with no blit", wait_for([&] {
              const auto now = kernel_kept_list(2000);
              const KernelKept* const one = find(now, id);
              return one && !one->busy;
          }, 60'000));
    Client b(kernel_keep_reach(id));
    b.say(kKeepJoin, {});
    check("  comes back", b.until([&] { return b.live; }, 60'000));
    check("  less its oldest, which is said", b.got.find("i:1 ") == 0 && b.got.find("\ng:") != std::string::npos && b.got.size() > (40u << 20) && b.got.size() < (66u << 20));
    b.say(kKeepEnd, {});
    check("  ended", gone(id));
}

// The agent's: a pump on two pipes in place of the socket.
void test_pump() {
    std::string why, id;
    Client a;
    check("a pump", run({self, "--kernel"}, &a.in, &a.out, &why));
    KernelKeep k = lines_kernel();
    const std::string first = keep_message(kKeepStart, kernel_keep_pack(k, {}, {}));
    (void)!::write(a.in, first.data(), first.size());
    a.cell("1", "x=there; echo out here");
    check("  starts a kernel", a.has("out here"));
    id = keep_field(a.info, "id");
    a.drop();
    check("  which goes on without it", wait_for([&] {
              const auto all = kernel_kept_list();
              const KernelKept* const one = find(all, id);
              return one && !one->joined;
          }));
    Client b;
    check("another", run({self, "--kernel"}, &b.in, &b.out, &why));
    b.say(kKeepJoin, {{"id", id}, {"wait", "1000"}});
    b.cell("2", "echo out $x");
    check("  joins it", b.has("out there"));
    b.say(kKeepEnd, {});
    check("  and ends it", b.until([&] { return !b.ended.empty(); }) && gone(id));
    Client c;
    check("one for a kernel that is not there", run({self, "--kernel"}, &c.in, &c.out, &why));
    c.say(kKeepJoin, {{"id", id}});
    check("  says so", c.until([&] { return !c.no.empty(); }) && c.no == "it has ended");
    Client d;
    check("one for a program that is not there", run({self, "--kernel"}, &d.in, &d.out, &why));
    k.argv = {"/no/such/program"};
    const std::string bad = keep_message(kKeepStart, kernel_keep_pack(k, {}, {}));
    (void)!::write(d.in, bad.data(), bad.size());
    check("  says so", d.until([&] { return !d.no.empty() || !d.ended.empty(); }));
}

// A child that writes a byte for each SIGINT it takes, in a group of its own
// or in this test's: `times` of them sent one at a time, and how many came.
volatile sig_atomic_t g_say = -1;
size_t interrupts_taken(bool group, size_t times) {
    int p[2];
    if (::pipe(p) != 0) return 0;
    const pid_t pid = ::fork();
    if (pid == 0) {
        if (group) ::setpgid(0, 0);
        g_say = p[1];
        ::signal(SIGINT, [](int) { (void)!::write(static_cast<int>(g_say), "i", 1); });
        (void)!::write(p[1], "r", 1);
        for (;;) ::pause();
    }
    ::close(p[1]);
    char b[64];
    bool up = pid > 0 && ::read(p[0], b, 1) == 1;
    size_t took = 0;
    for (size_t k = 0; up && k < times; ++k) {
        signal_group(pid, SIGINT);
        const ssize_t n = ::read(p[0], b, sizeof b);
        up = n > 0;
        took += up ? static_cast<size_t>(n) : 0;
    }
    ::usleep(50'000);  // (one more, if one more was sent)
    if (pid > 0) ::kill(pid, SIGKILL);
    for (ssize_t n = 0; (n = ::read(p[0], b, sizeof b)) > 0;) took += static_cast<size_t>(n);
    ::close(p[0]);
    return took;
}

void test_signalled_once() {
    check("a group's leader takes a signal once", std::to_string(interrupts_taken(true, 300)), "300");
    check("one in no group of its own takes it", std::to_string(interrupts_taken(false, 20)), "20");
}

}  // namespace

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "";
    if (mode == "--keep-kernel") return keep_kernel_main();
    if (mode == "--kernel") return kernel_pump_main(argv[0], run);
    if (mode == "--big") {  // (a child with memory of its own, till its input ends)
        const Big big;
        char c;
        return ::read(0, &c, 1) == 0 ? 0 : 1;
    }
    char real[4096];
    self = ::realpath(argv[0], real) ? real : argv[0];
    ::signal(SIGPIPE, SIG_IGN);
    ::signal(SIGCHLD, SIG_IGN);
    const char* const tmp = std::getenv("TMPDIR");
    std::string dir = std::string(tmp ? tmp : "/tmp") + "/kernelkeep-XXXXXX";
    if (!::mkdtemp(dir.data())) return 1;  // (short: a socket's name)
    ::setenv("BLIT_STATE_DIR", dir.c_str(), 1);
    ::setenv("TMPDIR", dir.c_str(), 1);
    test_signalled_once();
    test_text();
    test_memory();
    test_rejoin();
    test_waiting();
    test_alone();
    test_bytes();
    test_ends();
    test_pump();
    for (const KernelKept& k : kernel_kept_list()) kernel_kept_end(k.id);
    std::printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}

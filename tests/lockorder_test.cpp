// The order threads take locks in (lockorder.hpp): the same program's under
// gdb and under lldb, recorded (tests/lockorder/pay-audit.*: one thread takes
// accounts and then journal, and once it is done another takes journal and
// then accounts), and orders written here that do and do not allow a deadlock.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "json.hpp"
#include "lockorder.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void has(const std::string& what, const std::string& text, const std::string& want) {
    if (text.find(want) != std::string::npos) return;
    std::printf("FAIL: %s\n    looked for %s\n    in         %s\n", what.c_str(), want.c_str(), text.c_str());
    ++failed;
}

static std::string file(const std::string& name) {
    std::ifstream in("tests/lockorder/" + name);
    std::stringstream s;
    s << in.rdbuf();
    if (!in) std::printf("FAIL: %s cannot be read\n", name.c_str()), ++failed;
    return s.str();
}

// gdb's events, a line each.
static LockRecord from_gdb(const std::string& text) {
    LockRecord r;
    LockFeed feed;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        json::Doc d;
        LockEvent e;
        std::string why;
        if (!d.parse(line)) check("gdb's line", line, "JSON");
        else if (feed.take_event(d.root(), &e, &why)) r.add(e);
        else check("gdb's event", why, "taken");
    }
    return r;
}
// lldb's console, in pieces of `step` bytes; what was not its word of a lock in *rest.
static LockRecord from_lldb(const std::string& text, size_t step, std::string* rest) {
    LockRecord r;
    LockFeed feed;
    for (size_t i = 0; i < text.size(); i += step) {
        std::string piece = text.substr(i, step);
        for (const LockEvent& e : feed.take_console(&piece)) r.add(e);
        *rest += piece;
    }
    if (const auto e = feed.last()) r.add(*e);
    return r;
}

// An order written short: "1+a" thread 1 locks a, "-" unlocks, "s" shares,
// "?" tries, "w" waits on a condition with it, "x" destroys it.
static LockRecord written(const std::string& s) {
    LockRecord r;
    std::istringstream in(s);
    for (std::string w; in >> w;) {
        LockEvent e;
        e.thread = w[0] - '0', e.symbol = w.substr(2), e.lock = static_cast<u64>(0x1000 + 0x100 * (w[2] - 'a'));
        e.op = w[1] == '+' ? LockOp::kLock : w[1] == '-' ? LockOp::kUnlock : w[1] == 's' ? LockOp::kShared : w[1] == '?' ? LockOp::kTry : w[1] == 'w' ? LockOp::kWait : LockOp::kDestroy;
        e.frames = {{"std::mutex::lock", "/usr/include/c++/16/bits/std_mutex.h", 116}, {"work" + std::to_string(e.thread), "/p/a.cpp", static_cast<u32>(10 * e.thread + (w[2] - 'a'))}};
        r.add(e);
    }
    return r;
}
static std::string cycles(const LockRecord& r) {
    const LockOrder o = lock_order(r);
    std::string s;
    for (const LockOrder::Cycle& c : o.cycles) {
        s += s.empty() ? "" : " ";
        for (const size_t e : c.edges) s += r.locks()[o.edges[e].from].symbol;
        s += c.now ? "!" : "";
    }
    return s.empty() ? "none" : s;
}

int main() {
    std::string rest, whole;
    const LockRecord g = from_gdb(file("pay-audit.gdb"));
    const LockRecord l = from_lldb(file("pay-audit.lldb"), 4096, &whole);
    const LockRecord bits = from_lldb(file("pay-audit.lldb"), 7, &rest);
    check("cut up, lldb's say the same", std::to_string(bits.size()) + rest, std::to_string(l.size()) + whole);
    check("nothing of ours left", whole.find("register read") == std::string::npos && whole.find("frame #") == std::string::npos ? "" : whole, "");
    has("what is not ours is", whole, "Attached to process");
    for (const auto& [name, r] : {std::pair{"gdb", &g}, std::pair{"lldb", &l}}) {
        const std::string n = name;
        const LockOrder o = lock_order(*r);
        check(n + ": one possible deadlock", std::to_string(o.cycles.size()) + (o.cycles.empty() || !o.cycles[0].now ? "" : " now"), "1");
        const std::string md = lock_markdown(*r, o, "/p", "");
        has(n + ": of the two", md, "`accounts`");
        has(n + ": and where the first takes it", md, "- Thread 2 took `journal` at [locks.cpp:6](/p/locks.cpp#L6) while it held `accounts`, taken at [locks.cpp:6](/p/locks.cpp#L6)");
        has(n + ": the other way round", md, "- Thread 3 took `accounts` at [locks.cpp:7](/p/locks.cpp#L7) while it held `journal`, taken at [locks.cpp:7](/p/locks.cpp#L7)");
        has(n + ": drawn", md, "-->|thread 2|");
        has(n + ": in red", md, "linkStyle 0,1 ");
        has(n + ": the library's own locks apart", md, "(a library's own)");
    }

    check("one order", cycles(written("1+a 1+b 1-b 1-a 2+a 2+b 2-b 2-a")), "none");
    check("two orders", cycles(written("1+a 1+b 1-b 1-a 2+b 2+a 2-a 2-b")), "ab");
    check("two orders in one thread", cycles(written("1+a 1+b 1-b 1-a 1+b 1+a 1-a 1-b")), "none");
    check("a third held by both around them", cycles(written("1+c 1+a 1+b 1-b 1-a 1-c 2+c 2+b 2+a 2-a 2-b 2-c")), "none");
    check("three in a ring", cycles(written("1+a 1+b 1-b 1-a 2+b 2+c 2-c 2-b 3+c 3+a 3-a 3-c")), "abc");
    check("let go of in between", cycles(written("1+a 1-a 1+b 1-b 2+b 2-b 2+a 2-a")), "none");
    check("shared by both", cycles(written("1sa 1sb 1-b 1-a 2sb 2sa 2-a 2-b")), "none");
    check("shared by one, taken by the other", cycles(written("1sa 1+b 1-b 1-a 2+b 2+a 2-a 2-b")), "ab");
    check("only tried for", cycles(written("1+a 1?b 1-b 1-a 2+b 2+a 2-a 2-b")), "none");
    check("tried for, then held", cycles(written("1?a 1+b 1-b 1-a 2+b 2+a 2-a 2-b")), "ab");
    check("waiting on a condition lets go of it, and takes it again", cycles(written("1+b 1+a 1wa 1-a 1-b 2+a 2+b 2-b 2-a")), "ba");
    check("another lock at its address", cycles(written("1+a 1+b 1-b 1-a 1xa 2+b 2+a 2-a 2-b")), "none");
    check("deadlocked now", cycles(written("1+a 2+b 1+b 2+a")), "ab!");
    check("no lock", cycles(written("")), "none");
    has("no lock, said", lock_markdown(written(""), lock_order(written("")), "", ""), "No lock has been taken yet.");
    has("the state said", lock_markdown(g, lock_order(g), "", "As it is at this stop."), "\n\nAs it is at this stop.\n\n");
    const LockRecord now = written("1+a 2+b 1+b 2+a");
    has("a deadlock's page", lock_markdown(now, lock_order(now), "/p", ""), "**deadlocked now**, each waits for what the next holds\n\n- Thread 1 waits for `b` at [a.cpp:11](/p/a.cpp#L11), holding `a`, taken at [a.cpp:10](/p/a.cpp#L10)\n- Thread 2 waits for `a` at [a.cpp:20](/p/a.cpp#L20), holding `b`, taken at [a.cpp:21](/p/a.cpp#L21)\n");
    // Too many to draw: only those of a possible deadlock are.
    std::string many;
    for (char x = 'a'; x < 'm'; ++x)
        for (char y = static_cast<char>(x + 1); y <= 'm'; ++y) many += std::string("1+") + x + " 1+" + y + " 1-" + y + " 1-" + x + " ";
    const LockRecord lots = written(many + "2+b 2+a 2-a 2-b");
    const std::string md = lock_markdown(lots, lock_order(lots), "/p", "");
    has("many orders", md, "79 pairs of locks");
    has("the bad ones drawn", md, "```mermaid\nflowchart LR\n  l0[\"a\"]\n  l1[\"b\"]\n  l0 -->|thread 1| l1\n  l1 -->|thread 2| l0\n  linkStyle 0,1 ");

    // gdb's program that could not say.
    LockFeed feed;
    json::Doc d;
    LockEvent e;
    std::string why;
    check("it says why", std::to_string(d.parse("{\"why\": \"which register has the lock is not known for vax\"}") && feed.take_event(d.root(), &e, &why)) + why, "0which register has the lock is not known for vax");
    // lldb's begin at main (what its system's libraries lock before it is left
    // alone); that said in its console is ours, and the program's words are not.
    const std::vector<std::string> main = lock_start_commands(false, true);
    has("held back until main", main[1], " --disable ");
    has("begun there", main.back(), "--one-shot true --auto-continue true --breakpoint-name blitlocks -n main -C \"" + lock_enable_command() + "\"");
    LockFeed begun;
    std::string words = "(lldb)  breakpoint enable blitlocks\n2 breakpoints enabled.\nhello\n";
    begun.take_console(&words);
    check("its word for it taken out", words, "hello\n");
    // Each debugger is told of every function, and each processor's registers are gdb's data.
    for (const bool gdb : {true, false}) {
        std::string all;
        for (const std::string& c : lock_start_commands(gdb, false)) all += c + "\n";
        for (const LockFunction& f : lock_functions()) has(gdb ? "gdb is told" : "lldb is told", all, f.name);
        if (gdb)
            for (const char* reg : {"$rdi", "$x0", "$a0"}) has("a processor's argument", all, reg);
        check("and to stop", lock_stop_commands(gdb).empty() ? "nothing" : "", "");
    }
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("ok\n");
    return 0;
}

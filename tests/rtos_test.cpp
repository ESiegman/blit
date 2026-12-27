// FreeRTOS's kernel objects (rtos.hpp): a layout as gdb's Python prints it
// (32-bit, FreeRTOS 10's field names), a target's memory laid out as the
// kernel keeps it, and the walk run again until it wants nothing more:
// the tasks, their states, what they wait on, their stacks; the queues,
// semaphores and mutexes the registry names; FreeRTOS's heap (heap_4's
// free list, with and without the heap protector's canary; heap_1; none);
// Zephyr's and ThreadX's threads, and Zephyr's kernel objects; each task's
// share of the CPU; the kernel read while it runs, its memory changing
// between the reads and in the middle of one.
#include <cstdio>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "rtos.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// (ListItem_t: xItemValue 0, pxNext 4, pxPrevious 8, pvOwner 12, pxContainer 16; List_t: uxNumberOfItems 0, pxIndex 4, xListEnd 8.)
static const char* kLayout =
    "Z tcb 84\n"
    "T tcb pxTopOfStack 0 4\nT tcb xStateListItem 4 20\nT tcb xStateListItem.xItemValue 4 4\nT tcb xStateListItem.pxNext 8 4\n"
    "T tcb xStateListItem.pxPrevious 12 4\nT tcb xStateListItem.pvOwner 16 4\nT tcb xStateListItem.pxContainer 20 4\n"
    "T tcb xEventListItem 24 20\nT tcb xEventListItem.xItemValue 24 4\nT tcb xEventListItem.pxNext 28 4\nT tcb xEventListItem.pxPrevious 32 4\n"
    "T tcb xEventListItem.pvOwner 36 4\nT tcb xEventListItem.pxContainer 40 4\n"
    "T tcb uxPriority 44 4\nT tcb pxStack 48 4\nT tcb pcTaskName 52 16\nT tcb pxEndOfStack 68 4\nT tcb uxBasePriority 72 4\n"
    "T tcb ulNotifiedValue 76 4\nT tcb ucNotifyState 80 1\n"
    "Z list 20\nT list uxNumberOfItems 0 4\nT list pxIndex 4 4\nT list xListEnd 8 12\nT list xListEnd.xItemValue 8 4\nT list xListEnd.pxNext 12 4\nT list xListEnd.pxPrevious 16 4\n"
    "Z queue 72\nT queue pcHead 0 4\nT queue pcWriteTo 4 4\nT queue u 8 8\nT queue u.xQueue 8 8\nT queue u.xQueue.pcTail 8 4\nT queue u.xQueue.pcReadFrom 12 4\n"
    "T queue u.xSemaphore 8 8\nT queue u.xSemaphore.xMutexHolder 8 4\nT queue u.xSemaphore.uxRecursiveCallCount 12 4\n"
    "T queue xTasksWaitingToSend 16 20\nT queue xTasksWaitingToReceive 36 20\nT queue uxMessagesWaiting 56 4\nT queue uxLength 60 4\nT queue uxItemSize 64 4\n"
    "Z reg 8\nT reg pcQueueName 0 4\nT reg xHandle 4 4\n"
    "S pxCurrentTCB 536870912 4\nS pxReadyTasksLists 536870916 100\nS xDelayedTaskList1 536871016 20\nS xDelayedTaskList2 536871036 20\n"
    "S xSuspendedTaskList 536871056 20\nS xTasksWaitingTermination 536871076 20\nS xPendingReadyList 536871096 20\n"
    "S xQueueRegistry 536891392 32\nS xTickCount 536871116 4\nS xSchedulerRunning 536871120 4\nP 4\n";

struct Target {
    std::map<u64, u8> b;
    void w(u64 a, u64 x, int n = 4) {
        for (int i = 0; i < n; ++i) b[a + i] = static_cast<u8>(x >> (8 * i));
    }
    void s(u64 a, const std::string& t, size_t n) {
        for (size_t i = 0; i < n; ++i) b[a + i] = i < t.size() ? static_cast<u8>(t[i]) : 0;
    }
    std::string read(u64 a, u64 n) const {
        std::string out;
        for (u64 i = 0; i < n; ++i) {
            const auto it = b.find(a + i);
            if (it == b.end()) break;
            out += static_cast<char>(it->second);
        }
        return out;
    }
    // A list holding these items (each an item's address), linked as vListInsertEnd leaves them.
    void list(u64 l, const std::vector<u64>& items) {
        const u64 end = l + 8;
        w(l, items.size()), w(l + 4, end), w(end, 0xFFFFFFFF);
        u64 prev = end;
        for (const u64 i : items) {
            w(prev + 4, i), w(i + 8, prev), w(i + 16, l);
            prev = i;
        }
        w(prev + 4, end), w(end + 8, prev);
    }
};

constexpr u64 kRam = 0x20000000, kTcb = 0x20001000, kStacks = 0x20002000, kQueues = 0x20004000, kReg = 0x20005000, kNames = 0x20005100;

static u64 task(Target& t, int i, const std::string& name, u32 prio, u32 used) {
    const u64 tcb = kTcb + i * 0x100, stack = kStacks + i * 0x200;
    for (u64 a = stack; a < stack + 0x200; ++a) t.b[a] = 0xA5;
    for (u64 a = stack + 0x200 - used; a < stack + 0x200; ++a) t.b[a] = 0x11;
    t.w(tcb, stack + 0x200 - used / 2);  // (pxTopOfStack: half of what it has used is in use now)
    t.w(tcb + 4 + 12, tcb), t.w(tcb + 24 + 12, tcb);
    t.w(tcb + 20, 0), t.w(tcb + 40, 0);
    t.w(tcb + 44, prio), t.w(tcb + 72, prio);
    t.w(tcb + 48, stack), t.w(tcb + 68, stack + 0x200 - 4);
    t.s(tcb + 52, name, 16);
    t.w(tcb + 76, 0), t.w(tcb + 80, 0, 4);
    return tcb;
}

static void queue(Target& t, int i, const std::string& name, u64 head, u32 waiting, u32 length, u32 item, u64 holder) {
    const u64 q = kQueues + i * 0x100;
    t.w(q, head), t.w(q + 4, head), t.w(q + 8, holder), t.w(q + 12, 0);
    t.list(q + 16, {}), t.list(q + 36, {});
    t.w(q + 56, waiting), t.w(q + 60, length), t.w(q + 64, item), t.w(q + 68, 0);
    t.s(kNames + i * 16, name, 16);
    t.w(kReg + i * 8, kNames + i * 16), t.w(kReg + i * 8 + 4, q);
}

static RtosView walk(const RtosLayout& l, const Target& t, int* rounds) {
    RtosMemory m;
    RtosView v;
    for (*rounds = 1; *rounds < 100; ++*rounds) {
        rtos_walk(l, m, &v);
        const auto want = m.wanted();
        if (want.empty()) break;
        m.clear_wanted();
        for (const auto& [a, n] : want) m.take(a, t.read(a, n), n);
    }
    return v;
}

// Shares of the CPU.
static void shares_of_the_cpu() {
    auto shares = [](const RtosView& v) {
        std::string out;
        for (const RtosTask& k : v.tasks) {
            char b[48];
            std::snprintf(b, sizeof b, "%s %.1f, ", k.name.c_str(), k.share);
            out += b;
        }
        char b[80];
        std::snprintf(b, sizeof b, "busy %.1f, %s", v.busy, v.share_from.c_str());
        return out + b;
};
    // (Three tasks' counts, in 32 bits, at a time and tick.)
    auto counted = [](i64 tick, u32 a, u32 b, u32 idle) {
        RtosView v;
        v.tick = tick;
        v.current = {1};
        const std::pair<const char*, u32> of[] = {{"a", a}, {"b", b}, {"IDLE", idle}};
        for (u64 i = 0; i < 3; ++i) {
            RtosTask k;
            k.tcb = i + 1, k.name = of[i].first, k.run_time = of[i].second, k.run_bits = 32, k.state = i ? "ready" : "running";
            v.tasks.push_back(k);
        }
        return v;
};
    constexpr u64 kMs = 1'000'000;
    RtosShares s;
    RtosView v = counted(100, 1000, 0xFFFFFF00u, 5000);
    s.take(&v, 1000 * kMs);
    check("one reading says nothing", shares(v), "a -1.0, b -1.0, IDLE -1.0, busy -1.0, ");
    v = counted(1100, 1300, 0xFFFFFF00u + 600u, 5100);  // (b's count wrapped)
    s.take(&v, 2000 * kMs);
    check("counted", shares(v), "a 30.0, b 60.0, IDLE 10.0, busy 90.0, counted by the kernel");
    v = counted(2100, 1300, 344, 6100);
    s.take(&v, 3000 * kMs);
    check("over the last two seconds", shares(v), "a 15.0, b 30.0, IDLE 55.0, busy 45.0, counted by the kernel");
    v = counted(3100, 1300, 344, 7100);
    s.take(&v, 4000 * kMs);
    check("older ones forgotten", shares(v), "a 0.0, b 0.0, IDLE 100.0, busy 0.0, counted by the kernel");
    v = counted(4100, 1300, 344, 7100);
    s.take(&v, 5000 * kMs);
    v = counted(5100, 1300, 344, 7100);
    s.take(&v, 6000 * kMs);
    check("one running all along, counted when it is switched out", shares(v), "a 100.0, b 0.0, IDLE 0.0, busy 100.0, counted by the kernel");
    v = counted(10, 5, 5, 5);
    s.take(&v, 7000 * kMs);
    check("reset: begun again", shares(v), "a -1.0, b -1.0, IDLE -1.0, busy -1.0, ");
    // (No count: which one runs, looked at.)
    s.clear();
    auto uncounted = [&] {
        RtosView u = counted(1, 0, 0, 0);
        for (RtosTask& k : u.tasks) k.run_time = -1;
        return u;
};
    for (u64 i = 0; i < 8; ++i) s.saw({i % 4 ? 3u : 2u}, 1000 * kMs + i * kMs);
    v = uncounted();
    s.take(&v, 1010 * kMs);
    check("too few looks", shares(v), "a -1.0, b -1.0, IDLE -1.0, busy -1.0, ");
    for (u64 i = 0; i < 10; ++i) s.saw({i % 2 ? 3u : 2u}, 1020 * kMs + i * kMs);
    v = uncounted();
    s.take(&v, 1040 * kMs);
    check("sampled", shares(v), "a 10.0, b 35.0, IDLE 55.0, busy 45.0, sampled 20 times");
    for (u64 i = 0; i < 10; ++i) s.saw({1, 3}, 8000 * kMs + i * kMs);
    v = uncounted();
    v.current = {1, 3};
    s.take(&v, 8020 * kMs);
    check("two cores, the older looks forgotten", shares(v), "a 50.0, b 0.0, IDLE 50.0, busy 50.0, sampled 11 times");
}

// Read while it runs.
static void read_while_it_runs(const RtosLayout& l) {
    RtosLayout lt = l;
    lt.types["tcb"]["ulRunTimeCounter"] = {84, 4};
    lt.type_size["tcb"] = 88;
    lt.read("S uxCurrentNumberOfTasks 536871124 4\n");
    check("this build counts time", std::string(lt.counts_time() ? "yes" : "no") + (l.counts_time() ? " yes" : " no"), "yes no");
    Target r;
    for (u64 a = kRam; a < kRam + 0x7000; ++a) r.b[a] = 0;
    const u64 rest = task(r, 0, "IDLE", 0, 64), work = task(r, 1, "work", 2, 200), wait = task(r, 2, "wait", 3, 96);
    auto lists = [&](const std::vector<u64>& ready2, const std::vector<u64>& delayed) {
        r.list(0x20000004 + 0 * 20, {rest + 4});
        for (u64 p = 1; p < 5; ++p) r.list(0x20000004 + p * 20, {});
        r.list(0x20000004 + 2 * 20, ready2);
        r.list(0x20000068, delayed);
        for (const u64 a : {0x2000007Cu, 0x20000090u, 0x200000A4u, 0x200000B8u}) r.list(a, {});
};
    lists({work + 4}, {wait + 4});
    r.w(0x20000000, work), r.w(0x200000CC, 1000), r.w(0x200000D0, 1), r.w(0x200000D4, 3), r.w(work + 84, 700), r.w(rest + 84, 50);
    int reads = 0;
    std::function<void(int)> meanwhile;
    const RtosLive::Read read = [&](u64 a, u32 n, std::string* b, std::string* why) {
        if (meanwhile) meanwhile(reads);
        ++reads;
        *b = r.read(a, n);
        if (b->size() == n) return true;
        *why = "no memory there";
        return false;
};
    RtosLive live(lt);
    auto states = [](const RtosView& v) {
        std::string out;
        for (const RtosTask& k : v.tasks) out += k.name + " " + k.state + ", ";
        return out + std::to_string(v.tick);
};
    RtosView v;
    std::string why;
    check("read", live.pass(read, 1'000'000'000, &v, &why) ? states(v) : "no: " + why, "wait blocked, work running, IDLE ready, 1000");
    const int first = std::exchange(reads, 0);
    lists({work + 4, wait + 4}, {});
    r.w(0x20000000, wait), r.w(0x200000CC, 1500), r.w(work + 84, 1000), r.w(rest + 84, 150);
    check("read again, changed", live.pass(read, 1'500'000'000, &v, &why) ? states(v) : "no: " + why, "wait running, work ready, IDLE ready, 1500");
    if (reads >= first) std::printf("FAIL: the second read took %d reads, the first %d\n", reads, first), ++failed;
    char got_share[64];
    std::snprintf(got_share, sizeof got_share, "%.0f %.0f %.0f, busy %.0f", v.tasks[0].share, v.tasks[1].share, v.tasks[2].share, v.busy);
    check("its shares", got_share, "0 75 25, busy 75");
    // (Taken off one list and not on the next yet, as the lists are read: still there.)
    lists({work + 4}, {});
    r.w(0x20000000, work), r.w(wait + 20, 0);
    check("a task between two lists", live.pass(read, 2'000'000'000, &v, &why) ? states(v).substr(0, 5) + std::to_string(v.tasks.size()) : "no: " + why, "wait 3");
    // (Deleted: the kernel counts two.)
    r.w(0x200000D4, 2);
    check("a task deleted", live.pass(read, 2'500'000'000, &v, &why) ? states(v) : "no: " + why, "work running, IDLE ready, 1500");
    // (The board gone.)
    const Target had = std::exchange(r, {});
    reads = 0;
    check("nothing can be read", live.pass(read, 3'000'000'000, &v, &why) ? "read" : why, "no memory there");
    if (reads > 3) std::printf("FAIL: %d reads of a board that gives none\n", reads), ++failed;
    r = had;
    check("and back", live.pass(read, 3'500'000'000, &v, &why) ? states(v) : "no: " + why, "work running, IDLE ready, 1500");
}

int main() {
    RtosLayout l;
    check("the layout read", l.read(std::string("(gdb noise)\n") + kLayout) ? "yes" : "no", "yes");
    check("a field", std::to_string(l.field("tcb", "xEventListItem.pxContainer")->off), "40");
    check("a variable", std::to_string(l.symbol("xQueueRegistry")->off), "536891392");
    check("the command is one line", rtos_layout_command().find('\n') == std::string::npos ? "yes" : "no", "yes");

    Target t;
    for (u64 a = kRam; a < kRam + 0x7000; ++a) t.b[a] = 0;  // (RAM: all of it can be read)
    const u64 idle = task(t, 0, "IDLE", 0, 64), blink = task(t, 1, "blink", 2, 200), uart = task(t, 2, "uart", 3, 96);
    const u64 logger = task(t, 3, "logger", 1, 32), worker = task(t, 4, "worker", 4, 128), notified = task(t, 5, "notified", 1, 48);
    // (Ready: IDLE at 0, blink at 2, running. uart waits to receive from rx; worker, at 4, for the mutex
    // blink holds, its priority lent to blink; notified for a notification; logger suspended.)
    t.list(0x20000004 + 0 * 20, {idle + 4});
    t.list(0x20000004 + 1 * 20, {});
    t.list(0x20000004 + 2 * 20, {blink + 4});
    t.list(0x20000004 + 3 * 20, {});
    t.list(0x20000004 + 4 * 20, {});
    t.list(0x20000068, {uart + 4, notified + 4});
    t.list(0x2000007C, {worker + 4});
    t.list(0x20000090, {logger + 4});
    t.list(0x200000A4, {});
    t.list(0x200000B8, {});
    t.w(0x20000000, blink);
    t.w(0x200000CC, 1234), t.w(0x200000D0, 1);
    queue(t, 0, "rx", 0x20006000, 0, 8, 4, 0);
    queue(t, 1, "lock", 0, 0, 1, 0, blink);
    queue(t, 2, "ready", 0x20006100, 2, 5, 0, 0);
    t.list(kQueues + 36, {uart + 24});
    t.list(kQueues + 0x100 + 36, {worker + 24});
    t.w(uart + 40, kQueues + 36), t.w(worker + 40, kQueues + 0x100 + 36);
    t.w(blink + 44, 4);
    t.w(notified + 80, 1, 1);

    int rounds = 0;
    const RtosView v = walk(l, t, &rounds);
    check("the kernel", v.kernel + " " + v.why, "FreeRTOS ");
    std::string got;
    for (const RtosTask& k : v.tasks) got += k.name + ": " + rtos_task_words(k) + " | ";
    check("the tasks",
          got,
          "blink: running, priority 4 (inherited; its own 2) \xC2\xB7 stack least 312 B free of 512 B | "
          "worker: blocked, priority 4, waiting for taking lock \xC2\xB7 stack 448 B free, least 384 B of 512 B | "
          "uart: blocked, priority 3, waiting for receiving from rx \xC2\xB7 stack 464 B free, least 416 B of 512 B | "
          "notified: blocked, priority 1, waiting for a notification \xC2\xB7 stack 488 B free, least 464 B of 512 B | "
          "logger: suspended, priority 1 \xC2\xB7 stack 496 B free, least 480 B of 512 B | "
          "IDLE: ready, priority 0 \xC2\xB7 stack 480 B free, least 448 B of 512 B | ");
    got.clear();
    for (const RtosQueue& q : v.queues) got += q.name + ": " + rtos_queue_words(q) + " | ";
    check("the queues", got,
          "rx: queue, 0 of 8 waiting (4 B each) \xC2\xB7 receiving: uart | lock: mutex, held by blink \xC2\xB7 taking: worker | ready: counting semaphore, 2 of 5 | ");
    check("the tick", std::to_string(v.tick) + " " + std::to_string(v.scheduler), "1234 1");
    check("all of it read", v.complete ? "yes" : "no", "yes");
    if (rounds > 12) check("the rounds it took", std::to_string(rounds), "12 or fewer");

    // (Waiting for a notification with no time out: the kernel has it on the
    // suspended list, and calls it blocked. Its second entry's state awaited.)
    {
        RtosLayout two = l;
        two.read("T tcb ucNotifyState 80 3\n");
        t.list(0x20000068, {uart + 4}), t.list(0x20000090, {logger + 4, notified + 4});
        t.w(notified + 80, 0, 1), t.w(notified + 81, 1, 1);
        std::string said;
        const RtosView kept = walk(two, t, &rounds);
        for (const RtosTask& k : kept.tasks)
            if (k.name == "notified" || k.name == "logger") said += k.name + ": " + rtos_task_words(k).substr(0, rtos_task_words(k).find(" \xC2\xB7")) + " | ";
        check("waiting for a notification for ever", said, "logger: suspended, priority 1 | notified: blocked, priority 1, waiting for a notification | ");
        t.list(0x20000068, {uart + 4, notified + 4}), t.list(0x20000090, {logger + 4});
        t.w(notified + 80, 1, 1), t.w(notified + 81, 0, 1);
    }

    // (A task whose TCB cannot be read: its list read up to it, the rest as before; said to be incomplete.)
    for (u64 a = notified; a < notified + 0x100; ++a) t.b.erase(a);
    const RtosView u = walk(l, t, &rounds);
    got.clear();
    for (const RtosTask& k : u.tasks) got += k.name + " ";
    check("an unreadable TCB", got + (u.complete ? "complete" : "incomplete"), "blink worker uart logger IDLE incomplete");

    // (No FreeRTOS: said.)
    RtosLayout none;
    none.read("P 4\n");
    RtosMemory m;
    RtosView n;
    freertos_walk(none, m, &n);
    check("no FreeRTOS", n.why, "No FreeRTOS in this firmware (no pxReadyTasksLists)");

    // ---- FreeRTOS's heap: heap_4, its free list two blocks, a block given out before them.
    {
        constexpr u64 kVars = 0x20006800, kHeap = 0x20007000;
        RtosLayout h4 = l;
        h4.read("Z block 8\nT block pxNextFreeBlock 0 4\nT block xBlockSize 4 4\n"
                "S xStart 536897536 8\nS pxEnd 536897544 4\nS xFreeBytesRemaining 536897548 4\nS xMinimumEverFreeBytesRemaining 536897552 4\n"
                "S xNumberOfSuccessfulAllocations 536897556 4\nS xNumberOfSuccessfulFrees 536897560 4\nS ucHeap 536899584 4096\n");
        for (u64 a = kHeap; a < kHeap + 0x1000; ++a) t.b[a] = 0;
        auto heap = [&](u64 canary) {
            const u64 b1 = kHeap + 0x100, b2 = kHeap + 0x800, end = kHeap + 0xFF8;
            t.w(kVars, b1 ^ canary), t.w(kVars + 4, 0);
            t.w(kVars + 8, end), t.w(kVars + 12, 0x600), t.w(kVars + 16, 0x400), t.w(kVars + 20, 7), t.w(kVars + 24, 2);
            t.w(kHeap, 0), t.w(kHeap + 4, 0x80000100);  // (given out: the top bit set)
            t.w(b1, b2 ^ canary), t.w(b1 + 4, 0x200);
            t.w(b2, end ^ canary), t.w(b2 + 4, 0x400);
            t.w(end, 0), t.w(end + 4, 0);
        };
        auto lines = [](const RtosHeap& hp) {
            std::string out;
            for (const std::string& x : rtos_heap_lines(hp)) out += x + " | ";
            return out;
        };
        for (u64 a = kVars; a < kVars + 28; ++a) t.b[a] = 0;
        RtosView hv = walk(h4, t, &rounds);
        check("heap_4 before the first pvPortMalloc", lines(hv.heap), "heap_4: 4096 B | nothing allocated yet: the first pvPortMalloc sets it up | ");
        heap(0);
        hv = walk(h4, t, &rounds);
        check("heap_4", lines(hv.heap),
              "heap_4: 1536 B free of 4096 B, least ever 1024 B \xC2\xB7 7 allocations, 2 frees | 2 free blocks, largest 1024 B, 1536 B in all | "
              "  0x20007100  512 B |   0x20007800  1024 B | ");
        t.w(kVars + 20, 1), t.w(kVars + 24, 1);
        hv = walk(h4, t, &rounds);
        check("one of each", hv.heap.scheme.empty() ? "no heap" : rtos_heap_lines(hv.heap)[0], "heap_4: 1536 B free of 4096 B, least ever 1024 B \xC2\xB7 1 allocation, 1 free");
        // (FreeRTOS 11's heap protector: each pointer XORed with xHeapCanary.)
        RtosLayout hp = h4;
        hp.read("S xHeapCanary 536897564 4\n");
        t.w(kVars + 28, 0x5A5A0000);
        heap(0x5A5A0000);
        hv = walk(hp, t, &rounds);
        check("heap_4 with its canary", lines(hv.heap),
              "heap_4: 1536 B free of 4096 B, least ever 1024 B \xC2\xB7 7 allocations, 2 frees | 2 free blocks, largest 1024 B, 1536 B in all | "
              "  0x20007100  512 B |   0x20007800  1024 B | ");
        // (A list that runs into a block given out: cut, said.)
        heap(0);
        t.w(kHeap + 0x800 + 4, 0x80000400);
        hv = walk(h4, t, &rounds);
        check("a list that is not one", lines(hv.heap).substr(0, lines(hv.heap).find(" | ", 90)),
              "heap_4: 1536 B free of 4096 B, least ever 1024 B \xC2\xB7 7 allocations, 2 frees | 1 free block, largest 512 B, 512 B in all (the list goes on past what was walked)");
        RtosLayout h1 = l;
        h1.read("S xNextFreeByte 536897536 4\nS ucHeap 536899584 4096\n");
        t.w(kVars, 1096);
        hv = walk(h1, t, &rounds);
        check("heap_1", lines(hv.heap), "heap_1: 3000 B free of 4096 B | heap_1 never frees: what is left is all it will ever have | ");
        hv = walk(l, t, &rounds);
        check("heap_3, or none", lines(hv.heap), "No heap_1, 2, 4 or 5 in this build: heap_3 (the C library's malloc, whose use is its own to say), the SDK's own (ESP-IDF's, which \"Show the board's heap as a map\" reads), or none | ");
    }

    // ---- Zephyr: _kernel.threads through next_thread; the running one cpus[0].current.
    {
        RtosLayout z;
        z.read("Z zthread 200\nT zthread base 0 32\nT zthread base.pended_on 8 4\nT zthread base.thread_state 12 1\nT zthread base.prio 14 1\n"
               "T zthread callee_saved 40 40\nT zthread callee_saved.psp 72 4\nT zthread next_thread 100 4\nT zthread name 104 32\n"
               "T zthread stack_info 140 12\nT zthread stack_info.start 140 4\nT zthread stack_info.size 144 4\n"
               "Z zkernel 64\nT zkernel cpus 0 40\nT zkernel threads 48 4\nZ zcpu 40\nT zcpu current 8 4\nS _kernel 536870912 64\nP 4\n");
        Target zt;
        for (u64 a = kRam; a < kRam + 0x4000; ++a) zt.b[a] = 0;
        auto thread = [&](int i, const std::string& name, int prio, u8 state, u32 used, u64 next) {
            const u64 th = kRam + 0x1000 + i * 0x100, stack = kRam + 0x2000 + i * 0x400;
            for (u64 a = stack; a < stack + 0x400; ++a) zt.b[a] = 0xAA;
            for (u64 a = stack + 0x400 - used; a < stack + 0x400; ++a) zt.b[a] = 0x11;
            zt.w(th + 12, state, 1), zt.w(th + 14, static_cast<u8>(prio), 1);
            zt.w(th + 72, stack + 0x400 - used / 2);
            zt.w(th + 100, next), zt.s(th + 104, name, 32);
            zt.w(th + 140, stack), zt.w(th + 144, 0x400);
            return th;
        };
        const u64 t4 = thread(4, "", 3, 8, 64, 0);
        const u64 t3 = thread(3, "sleeper", 7, 4, 96, t4);
        const u64 t2 = thread(2, "sysworkq", -1, 2, 128, t3);
        zt.w(t2 + 8, 0x20000400);
        const u64 t1 = thread(1, "idle", 15, 0, 64, t2);
        const u64 t0 = thread(0, "main", 0, 0, 256, t1);
        zt.w(kRam + 48, t0), zt.w(kRam + 8, t0);
        RtosMemory zm;
        RtosView zv;
        for (int i = 0; i < 50; ++i) {
            rtos_walk(z, zm, &zv);
            const auto want = zm.wanted();
            if (want.empty()) break;
            zm.clear_wanted();
            for (const auto& [ad, len] : want) zm.take(ad, zt.read(ad, len), len);
        }
        std::string zg = zv.kernel + ": ";
        for (const RtosTask& k : zv.tasks) zg += k.name + ": " + rtos_task_words(k) + " | ";
        check("Zephyr's threads", zg,
              "Zephyr: sysworkq: blocked, priority -1, waiting for a wait queue at 0x20000400 \xC2\xB7 stack 960 B free, least 896 B of 1024 B | "
              "main: running, priority 0 \xC2\xB7 stack least 768 B free of 1024 B | "
              "0x20001400: dead, priority 3 \xC2\xB7 stack 992 B free, least 960 B of 1024 B | "
              "sleeper: blocked, priority 7, waiting for a delay (or not started) \xC2\xB7 stack 976 B free, least 928 B of 1024 B | "
              "idle: ready, priority 15 \xC2\xB7 stack 992 B free, least 960 B of 1024 B | ");
        // Its objects, those that are variables: a full message queue (sysworkq waits to
        // send to it), a semaphore without a limit, a mutex main holds, a FIFO of two items.
        RtosLayout zo = z;
        zo.read("Z zmsgq 64\nT zmsgq wait_q 0 8\nT zmsgq msg_size 12 4\nT zmsgq max_msgs 16 4\nT zmsgq used_msgs 36 4\n"
                "Z zsem 24\nT zsem wait_q 0 8\nT zsem count 8 4\nT zsem limit 12 4\n"
                "Z zmutex 20\nT zmutex wait_q 0 8\nT zmutex owner 8 4\nT zmutex lock_count 12 4\n"
                "Z zqueue 24\nT zqueue data_q 0 8\nT zqueue data_q.head 0 4\nT zqueue wait_q 12 8\n"
                "S curr_tick 536871424 8\n"
                "O zmsgq 536871936 samples\nO zsem 536872064 ticks\nO zsem 536872192 ready\nO zmutex 536872320 lock\nO zqueue 536872448 fifo\nO other 1 x\n");
        check("the objects read", std::to_string(zo.objects.size()), "6");
        zt.w(0x20000200, 987654, 8);
        zt.w(0x20000400 + 12, 16), zt.w(0x20000400 + 16, 4), zt.w(0x20000400 + 36, 4);
        zt.w(0x20000480 + 8, 7), zt.w(0x20000480 + 12, 0xFFFFFFFF);
        zt.w(0x20000500 + 8, 0), zt.w(0x20000500 + 12, 1), zt.w(t3 + 12, 2, 1), zt.w(t3 + 8, 0x20000500);
        zt.w(0x20000580 + 8, t0), zt.w(0x20000580 + 12, 1);
        zt.w(0x20000600, 0x20000700), zt.w(0x20000700, 0x20000740 | 1), zt.w(0x20000740, 0);
        auto queues_of = [](const RtosView& q) {
            std::string out;
            for (const RtosQueue& x : q.queues) out += x.name + ": " + rtos_queue_words(x) + " | ";
            return out;
        };
        int zrounds = 0;
        zv = walk(zo, zt, &zrounds);
        check("Zephyr's objects", queues_of(zv),
              "samples: queue, 4 of 4 waiting (16 B each) \xC2\xB7 sending: sysworkq | ticks: counting semaphore, 7 | "
              "ready: binary semaphore, 0 of 1 \xC2\xB7 taking: sleeper | lock: mutex, held by main | fifo: queue, 2 waiting | ");
        check("Zephyr's waits by name", zv.tasks[0].waiting + ", " + zv.tasks[3].waiting + ", tick " + std::to_string(zv.tick), "sending to samples, taking ready, tick 987654");
        // (Read as it runs: an item taken off and used for something else, whose first word is no item's.)
        zt.w(0x20000700, 0x61626364);
        RtosMemory lm;
        for (int i = 0; i < 50; ++i) {
            rtos_walk(zo, lm, &zv, {{}, true});
            const auto want = lm.wanted();
            if (want.empty()) break;
            lm.clear_wanted();
            for (const auto& [ad, len] : want) lm.take(ad, zt.read(ad, len), len);
        }
        check("a list changing as it is read", rtos_queue_words(zv.queues.back()), "queue");
        RtosLayout nomon = z;
        nomon.types["zkernel"].erase("threads");
        rtos_walk(nomon, zm, &zv);
        check("Zephyr without CONFIG_THREAD_MONITOR", zv.why, "Zephyr keeps no list of its threads in this build: CONFIG_THREAD_MONITOR=y (or CONFIG_DEBUG_THREAD_INFO=y) keeps one");
    }

    // ---- ThreadX: the ring from _tx_thread_created_ptr; a thread waiting on a named queue.
    {
        RtosLayout x;
        x.read("Z txthread 176\nT txthread tx_thread_id 0 4\nT txthread tx_thread_run_count 4 4\nT txthread tx_thread_stack_ptr 8 4\n"
               "T txthread tx_thread_stack_start 12 4\nT txthread tx_thread_stack_end 16 4\nT txthread tx_thread_stack_size 20 4\n"
               "T txthread tx_thread_name 52 4\nT txthread tx_thread_priority 56 4\nT txthread tx_thread_state 60 4\n"
               "T txthread tx_thread_suspend_control_block 80 4\nT txthread tx_thread_created_next 136 4\n"
               "S _tx_thread_created_ptr 536870912 4\nS _tx_thread_created_count 536870916 4\nS _tx_thread_current_ptr 536870920 4\nP 4\n");
        Target xt;
        for (u64 a = kRam; a < kRam + 0x4000; ++a) xt.b[a] = 0;
        auto thread = [&](int i, const std::string& name, u32 prio, u32 state, u32 used) {
            const u64 th = kRam + 0x1000 + i * 0x100, stack = kRam + 0x2000 + i * 0x400;
            for (u64 a = stack; a < stack + 0x400; ++a) xt.b[a] = 0xEF;
            for (u64 a = stack + 0x400 - used; a < stack + 0x400; ++a) xt.b[a] = 0x11;
            xt.w(th + 8, stack + 0x400 - used / 2), xt.w(th + 12, stack), xt.w(th + 16, stack + 0x3FF), xt.w(th + 20, 0x400);
            xt.s(kRam + 0x800 + i * 32, name, 32), xt.w(th + 52, kRam + 0x800 + i * 32);
            xt.w(th + 56, prio), xt.w(th + 60, state);
            return th;
        };
        const u64 a = thread(0, "main", 1, 0, 200), b = thread(1, "rx", 4, 5, 100), c = thread(2, "blinky", 8, 4, 64);
        xt.w(a + 136, b), xt.w(b + 136, c), xt.w(c + 136, a);  // (a ring)
        xt.w(kRam, a), xt.w(kRam + 4, 3), xt.w(kRam + 8, a);
        xt.w(kRam + 0x600, 0x51554555), xt.w(kRam + 0x604, kRam + 0x700), xt.s(kRam + 0x700, "uart queue", 16);  // (TX_QUEUE: its id, its name)
        xt.w(b + 80, kRam + 0x600);
        RtosMemory xm;
        RtosView xv;
        for (int i = 0; i < 50; ++i) {
            rtos_walk(x, xm, &xv);
            const auto want = xm.wanted();
            if (want.empty()) break;
            xm.clear_wanted();
            for (const auto& [ad, len] : want) xm.take(ad, xt.read(ad, len), len);
        }
        std::string xg = xv.kernel + ": ";
        for (const RtosTask& k : xv.tasks) xg += k.name + ": " + rtos_task_words(k) + " | ";
        check("ThreadX's threads", xg,
              "ThreadX: main: running, priority 1 \xC2\xB7 stack least 824 B free of 1024 B | "
              "rx: blocked, priority 4, waiting for queue uart queue \xC2\xB7 stack 974 B free, least 924 B of 1024 B | "
              "blinky: blocked, priority 8, waiting for a delay \xC2\xB7 stack 992 B free, least 960 B of 1024 B | ");
    }

    // ---- whether a firmware has a kernel, by its symbols
    for (const auto& [name, want] : std::vector<std::pair<std::string, bool>>{{"pxReadyTasksLists", true}, {"_kernel", true}, {"_tx_thread_created_ptr", true}, {"main", false}})
        check(("a kernel by " + name).c_str(), rtos_in([&](std::string_view s) { return s == name; }) ? "yes" : "no", want ? "yes" : "no");

    shares_of_the_cpu();
    read_while_it_runs(l);

    // A task switched out by FreeRTOS's ARM_CM3 port: r4-r11, then the
    // core's frame (r0-r3, r12, lr, pc, xPSR); and by ARM_CM4F's, with
    // EXC_RETURN after r4-r11 (no FPU frame: bit 4 set).
    {
        auto le = [](std::vector<u32> w) {
            std::string b;
            for (const u32 word : w)
                for (int k = 0; k < 4; ++k) b += static_cast<char>((word >> (8 * k)) & 0xFF);
            return b;
        };
        std::vector<std::pair<std::string, u64>> regs;
        auto said = [&] {
            std::string out;
            for (const auto& [reg, val] : regs)
                if (reg == "r4" || reg == "lr" || reg == "pc" || reg == "sp") out += reg + "=" + std::to_string(val) + " ";
            return out;
        };
        check("cm3", cortex_m_saved(le({4, 5, 6, 7, 8, 9, 10, 11, 0, 1, 2, 3, 12, 0x08000201, 0x08000300, 0x01000000}), 0x20000100, &regs) ? said() : "no",
              "r4=4 lr=134218241 pc=134218496 sp=536871232 ");
        check("cm4f", cortex_m_saved(le({4, 5, 6, 7, 8, 9, 10, 11, 0xFFFFFFFD, 0, 1, 2, 3, 12, 0x08000201, 0x08000300, 0x01000000}), 0x20000100, &regs) ? said() : "no",
              "r4=4 lr=134218241 pc=134218496 sp=536871236 ");
        check("not a frame (no Thumb bit)", cortex_m_saved(le({4, 5, 6, 7, 8, 9, 10, 11, 0, 1, 2, 3, 12, 0x08000201, 0x08000300, 0}), 0x20000100, &regs) ? "yes" : "no", "no");
        const std::map<u64, std::string> at = rtos_where_read("W 536870912 0\txQueueReceive\t/fw/queue.c:1572\nW 536870912 1\trx_task\t/fw/main.c:88\nnoise\n"
                                                              "W 7 0\tMotor::wait(int, char*)\t/my work/motor task.cpp:12\nW 7 1\tstart\t?\?:0\n");
        check("where", at.contains(536870912) ? at.at(536870912) : "none", "xQueueReceive (queue.c:1572) \xE2\x86\x90 rx_task (main.c:88)");
        check("where: names and paths with spaces", at.contains(7) ? at.at(7) : "none", "Motor::wait(int, char*) (motor task.cpp:12) \xE2\x86\x90 start");
    }

    // The other processors' ports: which is the layout's to say.
    {
        auto le = [](std::vector<u64> w, int size) {
            std::string b;
            for (const u64 word : w)
                for (int k = 0; k < size; ++k) b += static_cast<char>((word >> (8 * k)) & 0xFF);
            return b;
        };
        auto counted = [](u64 pc, size_t regs, std::vector<u64> rest) {  // (a frame whose registers are 101, 102, ...)
            std::vector<u64> w{pc};
            for (size_t i = 0; i < regs; ++i) w.push_back(101 + i);
            w.insert(w.end(), rest.begin(), rest.end());
            w.resize(37, 0xEEEEEEEE);  // (the stack past it)
            return w;
        };
        auto saved = [&](const std::string& layout, const std::string& bytes) {
            RtosLayout lay;
            lay.read(layout);
            std::vector<std::pair<std::string, u64>> regs;
            if (!rtos_saved(lay, bytes, 0x1000, &regs)) return std::string("no");
            std::string out;
            for (const auto& [reg, val] : regs)
                if (reg == "ra" || reg == "s0" || reg == "a5" || reg == "t6" || reg == "pc" || reg == "sp" || reg == "a0" || reg == "a1") out += reg + "=" + std::to_string(val) + " ";
            return out;
        };
        const std::string rv32 = "P 4\nA riscv:rv32\n", rv64 = "P 8\nA riscv:rv64\n";
        check("RISC-V", saved(rv32, le(counted(0x80000100, 28, {0, 0x1880}), 4)), "ra=101 s0=105 a0=107 a1=108 a5=112 t6=128 pc=2147483904 sp=4220 ");
        check("RISC-V, 64 bits", saved(rv64, le(counted(0x80000100, 28, {0, 0xA00001880}), 8)), "ra=101 s0=105 a0=107 a1=108 a5=112 t6=128 pc=2147483904 sp=4344 ");
        check("RISC-V, before the critical nesting was saved", saved(rv32, le(counted(0x80000100, 28, {0x1880}), 4)), "ra=101 s0=105 a0=107 a1=108 a5=112 t6=128 pc=2147483904 sp=4216 ");
        check("RV32E", saved(rv32, le(counted(0x80000100, 12, {0, 0x1880}), 4)), "ra=101 s0=105 a0=107 a1=108 a5=112 pc=2147483904 sp=4156 ");
        std::vector<u64> pulp = counted(0x80000100, 5, {0});
        const std::vector<u64> block = counted(9, 28, {1, 0x1880});
        pulp.resize(6), pulp.insert(pulp.end(), block.begin(), block.end());
        check("RISC-V, a chip's own registers under it", saved(rv32, le(pulp, 4)), "ra=101 s0=105 a0=107 a1=108 a5=112 t6=128 pc=2147483904 sp=4244 ");
        check("RISC-V: not a frame", saved(rv32, le(std::vector<u64>(37, 0x80000100), 4)), "no");
        std::string idf = rv32 + "Z rvframe 148\n";
        static constexpr const char* kIdf[] = {"mepc", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0", "a1", "a2", "a3", "a4", "a5", "a6", "a7", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"};
        for (size_t i = 0; i < std::size(kIdf); ++i) idf += "T rvframe " + std::string(kIdf[i]) + " " + std::to_string(4 * i) + " 4\n";
        check("ESP-IDF's RISC-V", saved(idf, le(counted(0x42000100, 31, {}), 4)), "ra=101 s0=108 a0=110 a1=111 a5=115 t6=131 pc=1107296512 sp=4224 ");
        const std::string xt = "P 4\nA xtensa\n";
        check("Xtensa, by an interrupt", saved(xt, le({0x40080000, 0x400D1234, 0x60020, 0x800D2000, 0x3FFB1000, 5, 6, 7}, 4)), "pc=1074598452 a0=2148343808 a1=1073418240 ");
        check("Xtensa, by its own yield", saved(xt, le({0, 0x800D2000, 0x60020, 0, 5, 6, 7, 8}, 4)), "pc=0 a0=2148343808 a1=4096 ");
        check("another processor", saved("P 4\nA mips\n", le(std::vector<u64>(40, 1), 4)), "no");
        auto why = [](const std::string& layout, const char* kernel) {
            RtosLayout lay;
            lay.read(layout);
            return rtos_where_why(lay, kernel);
        };
        check("why: none needed", why(rv32, "FreeRTOS") + why(xt, "FreeRTOS") + why("P 4\nA armv7e-m\n", "FreeRTOS"), "");
        check("why: the processor", why("P 4\nA mips\n", "FreeRTOS"),
              "The tasks' places in the code are not shown: what FreeRTOS saves of a task is known for Cortex-M, RISC-V and ESP-IDF's Xtensa, not for mips");
        check("why: the kernel", why(rv32, "Zephyr"), "The threads' places in the code are not shown: those are read for FreeRTOS's tasks alone");
        RtosLayout lay;
        check("a processor's name, and its port's frame, are no kernel", lay.read("P 4\nA xtensa\nZ xtframe 128\nT xtframe exit 0 4\n") ? "yes" : "no", "no");
    }
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("rtos: all passed\n");
    return failed ? 1 : 0;
}

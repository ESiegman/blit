// FreeRTOS's kernel objects (rtos.hpp): a layout as gdb's Python prints it
// (32-bit, FreeRTOS 10's field names), a target's memory laid out as the
// kernel keeps it, and the walk run again until it wants nothing more:
// the tasks, their states, what they wait on, their stacks; the queues,
// semaphores and mutexes the registry names.
#include <cstdio>
#include <map>
#include <string>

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
        freertos_walk(l, m, &v);
        const auto want = m.wanted();
        if (want.empty()) break;
        m.clear_wanted();
        for (const auto& [a, n] : want) m.take(a, t.read(a, n), n);
    }
    return v;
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
          "blink: running, priority 4 (inherited; its own 2) \xC2\xB7 stack 412 B free, least 312 B of 512 B | "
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

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("rtos: all passed\n");
    return failed ? 1 : 0;
}

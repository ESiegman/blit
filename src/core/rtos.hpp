#pragma once
// An RTOS's kernel objects at a board's stop (milestone 18): FreeRTOS's
// tasks (from its ready, delayed, suspended and deleted lists, the running
// one from pxCurrentTCB), what each waits on, its stack (free now, and the
// least it has had free, from the 0xA5 its stack was filled with), and the
// queues, semaphores and mutexes named in its queue registry, with their
// counts, waiters and holders.
//
// The structures' layouts come from the firmware's debug information, asked
// of gdb in one command (rtos_layout_command: Python that prints each
// field's offset and size, and the kernel's variables' addresses); their
// contents are read through a memory cache (RtosMemory) that says what it
// does not hold yet: the walk is run again once that has been read, until
// nothing more is wanted.
//
// Also FreeRTOS's heap (heap_4 and heap_5: the free list walked, the bytes
// free and the least ever free; heap_2's list and free bytes; heap_1's
// bytes left; heap_3 is the C library's malloc, which keeps nothing blit
// can read), and the threads of Zephyr (_kernel.threads, a list kept only
// with CONFIG_THREAD_MONITOR) and of ThreadX (the ring from
// _tx_thread_created_ptr), with their states and stacks; Zephyr's message
// queues, semaphores, mutexes and FIFOs, by the variables that are them.
//
// While the board runs, RtosLive reads the same through the live watch's
// connection (livewatch.hpp), the core never halted: a kernel that changes
// as it is read, so each task's state is taken from its own TCB (which list
// its item says it is in), and one missed between two lists is looked at
// by itself. Each task's share of the CPU is from the kernel's own run time
// counters where the build has them, else from which task was running each
// time it was looked at.
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct RtosField {
    u64 off = 0, size = 0;  // (for a variable: its address and size)
};

// A kernel object that is a variable of the firmware's (Zephyr's: `kind`
// "zmsgq", "zsem", "zmutex", "zqueue", its type's name in the layout).
struct RtosObject {
    std::string kind, name;
    u64 addr = 0;
};

struct RtosLayout {
    // "tcb", "list", "queue", "reg" → field ("xStateListItem.pvOwner") → offset and size.
    std::map<std::string, std::map<std::string, RtosField, std::less<>>, std::less<>> types;
    std::map<std::string, u64, std::less<>> type_size;
    std::map<std::string, RtosField, std::less<>> symbols;
    std::vector<RtosObject> objects;
    u32 ptr = 4;
    std::string arch;  // the processor, as gdb names it ("armv7e-m", "riscv:rv32", "xtensa"; "" not said)
    // gdb's answer to rtos_layout_command; false if it holds no layout lines.
    bool read(std::string_view text);
    const RtosField* field(std::string_view type, std::string_view name) const;
    const RtosField* symbol(std::string_view name) const;
    // Whether the kernel's structures count each task's run time.
    bool counts_time() const;
};

// Whether a firmware has a kernel this reads, by its symbols' names (each
// asked of `has`).
bool rtos_in(const std::function<bool(std::string_view)>& has);

// A Python script as one line gdb's console takes.
std::string gdb_python_command(std::string_view script);
// The gdb command (one line: Python) whose output RtosLayout::read takes.
std::string rtos_layout_command();

// Target memory in blocks of 64 bytes: what has been read, what could not
// be, and what a walk wanted and did not find.
class RtosMemory {
public:
    static constexpr u64 kBlock = 64;
    // The bytes, if all are held (else false: those not asked for yet are wanted).
    bool read(u64 addr, u64 len, std::string* out);
    // Whether they have all been asked for already (read, or found not to be readable).
    bool held(u64 addr, u64 len) const;
    // What is wanted, as ranges (address, length) of at most 4 KB.
    std::vector<std::pair<u64, u64>> wanted() const;
    // `bytes` read from `addr` of `asked`: blocks past them could not be read.
    void take(u64 addr, std::string_view bytes, u64 asked);
    void clear_wanted() { want_.clear(); }
    void clear() { blocks_.clear(), want_.clear(), used_.clear(), slow_.clear(); }
    // To be read again (a board that runs): what the last walk used is
    // wanted, so that it comes in one go, and the rest forgotten; what
    // was read between slow(true) and slow(false) alone (stacks, looked
    // through for their fill) is kept as it is, unless `all`.
    void again(bool all);
    void slow(bool on) { slow_now_ = on; }

private:
    std::map<u64, std::string> blocks_;  // (block's address → its bytes; "" could not be read)
    std::set<u64> want_;
    std::set<u64> used_, slow_;  // (since again(): used as any memory is; as slow memory)
    bool slow_now_ = false;
};

struct RtosTask {
    u64 tcb = 0;
    std::string name;
    std::string state;  // "running", "ready", "blocked", "suspended", "deleted"
    i64 prio = -1, base_prio = -1;
    bool signed_prio = false;  // (Zephyr's: below 0 is a cooperative thread's, and is a priority all the same)
    i32 core = -1;      // (running: on which core, where there are more than one)
    u64 stack = 0, top = 0, end = 0;  // pxStack, pxTopOfStack, pxEndOfStack (0: not in this build)
    i64 free_now = -1, least_free = -1, size = -1;  // bytes (-1: not known)
    u64 event_list = 0;  // the list its event item is in (what it waits on)
    std::string waiting; // "receiving from rx", "taking lock", "a notification", "delayed"
    i64 run_time = -1;   // as the kernel counts it, in its own units (-1: it does not)
    u32 run_bits = 0;    // (and how many bits it counts in: it wraps)
    double share = -1;   // of the CPU, lately, in percent (RtosShares; -1: not known)
    std::string at;      // where it is, unwound from its saved context ("xQueueReceive (queue.c:1572) <- rx_task (main.c:88)"; "" not read)
};

struct RtosQueue {
    u64 addr = 0;
    std::string name, kind;  // kind: "queue", "mutex", "recursive mutex", "binary semaphore", "counting semaphore"
    i64 count = -1, length = -1, item = -1;
    u64 holder = 0;          // (a mutex: the task that holds it)
    std::string holder_name;
    u64 send_list = 0, receive_list = 0;
    std::vector<std::string> senders, receivers;  // (the tasks waiting, by name)
};

// FreeRTOS's heap, as its heap_N.c keeps it.
struct RtosHeap {
    std::string scheme;  // "heap_1", "heap_2", "heap_4", "heap_5" ("" none found: heap_3, or no heap)
    i64 total = -1, free = -1, least_free = -1, allocs = -1, frees = -1;  // bytes, counts (-1: not kept by it)
    std::vector<std::pair<u64, u64>> blocks;  // the free list: (address, size)
    bool cut = false;  // (the list was longer than is walked, or ran off into memory that is not a list)
    std::string note;  // what this scheme does not keep
    bool listed = true;  // (its free blocks were walked: not while the board runs)
};

struct RtosView {
    std::string kernel;  // "FreeRTOS", "Zephyr", "ThreadX"
    std::string why;     // (no kernel found: why)
    std::vector<RtosTask> tasks;
    std::vector<RtosQueue> queues;
    std::string where_why;  // (why no task has its `at`)
    bool registry = false;  // (the queue registry is in this build)
    i64 tick = -1, scheduler = -1;
    std::vector<u64> current;  // (the running task on each core: 0 none)
    double busy = -1;       // of the CPU, not idle, in percent (RtosShares)
    std::string share_from; // where the shares are from: "counted by the kernel", "sampled 120 times"
    bool complete = true;   // (nothing was wanted that was not read)
    RtosHeap heap;          // (FreeRTOS's)
};

// One pass over FreeRTOS's lists. What memory does not hold yet is left
// out and wanted (memory.wanted()); run it again once that has been read.
// (`how`: as RtosLive asks.)
struct RtosHow {
    std::span<const u64> known = {};  // the tasks there were: one in no list, but still counted, is looked at by itself
    bool live = false;                // it runs as it is read: the heap's free blocks are not walked
};
void freertos_walk(const RtosLayout& layout, RtosMemory& memory, RtosView* view, const RtosHow& how = {});
// Zephyr's threads (CONFIG_THREAD_MONITOR's list), and ThreadX's.
void zephyr_walk(const RtosLayout& layout, RtosMemory& memory, RtosView* view, const RtosHow& how = {});
void threadx_walk(const RtosLayout& layout, RtosMemory& memory, RtosView* view);
// The walk of the kernel the layout has: FreeRTOS, Zephyr or ThreadX.
void rtos_walk(const RtosLayout& layout, RtosMemory& memory, RtosView* view, const RtosHow& how = {});

// Each task's share of the CPU over the last few seconds, from views read
// one after another (at `ns`): by the run time each has gained, or (none
// kept) by how often each was the one running.
class RtosShares {
public:
    void take(RtosView* view, u64 ns);  // (its tasks' shares filled in)
    void saw(const std::vector<u64>& current, u64 ns);  // the running tasks looked at alone, between views
    void clear() { counted_.clear(), seen_.clear(); }

private:
    static constexpr u64 kCounted = 2'000'000'000, kSampled = 5'000'000'000;  // (how long is "lately")
    struct Counts {
        u64 ns = 0;
        i64 tick = -1;
        std::map<u64, u64> run;  // (by TCB)
    };
    std::deque<Counts> counted_;
    std::deque<std::pair<u64, std::vector<u64>>> seen_;
};

// Memory read while the board runs (false: why).
using RtosRead = std::function<bool(u64 addr, u32 len, std::string* bytes, std::string* why)>;
// A walk over memory run until it wants nothing more, what it wants read
// each time, `rounds` times at most. False (why) when nothing could be read.
bool rtos_memory_pass(RtosMemory& memory, const RtosRead& read, int rounds, const std::function<void()>& walk, std::string* why);

// The kernel read while the board runs.
class RtosLive {
public:
    using Read = RtosRead;
    explicit RtosLive(RtosLayout layout) : layout_(std::move(layout)) {}
    // Everything read once more; false (why) when nothing could be.
    bool pass(const Read& read, u64 ns, RtosView* view, std::string* why);
    // Which task runs, looked at alone (for builds that count no run time).
    void look(const Read& read, u64 ns);
    bool counts_time() const { return layout_.counts_time(); }

private:
    RtosLayout layout_;
    RtosMemory memory_;
    RtosShares shares_;
    std::vector<u64> known_;
    u64 passes_ = 0;
};

// A task that is not running, where it is: the registers FreeRTOS's
// Cortex-M ports saved on its stack when it was switched out (`bytes`
// read from its pxTopOfStack, `top`; 160 bytes is enough): r4-r11 by
// PendSV, EXC_RETURN with them on the ARM_CM4F/CM7 and ARMv8-M (CM33,
// CM23) ports (and the FPU's s16-s31 when its bit 4 is clear), then the
// core's own frame, r0-r3, r12, lr, pc, xPSR; sp as it was before the
// switch. Names as gdb's ("r4", "sp", "pc"); false when the bytes do not
// hold such a frame.
bool cortex_m_saved(std::string_view bytes, u64 top, std::vector<std::pair<std::string, u64>>* regs);
// The same of FreeRTOS's port to whichever processor the layout names:
// Cortex-M, RISC-V (FreeRTOS's own port, 32 and 64 bits, and ESP-IDF's) or
// ESP-IDF's Xtensa ("pc", "a0", "a1" alone: pc 0 where a0 is a return
// address to begin at). `bytes`: rtos_saved_bytes read from `top`.
u32 rtos_saved_bytes(const RtosLayout& layout);
bool rtos_saved(const RtosLayout& layout, std::string_view bytes, u64 top, std::vector<std::pair<std::string, u64>>* regs);
// Why no task's place can be read of this kernel on this processor ("" it can).
std::string rtos_where_why(const RtosLayout& layout, std::string_view kernel);
// The gdb command (one line: Python) that unwinds each of those tasks
// (tcb, its registers): the core's registers set to the task's, its frames
// read (those in a function the debug information knows, up to the first
// that is not), then the core's put back, whatever happens. On an Xtensa
// no register is set: the frames are followed through the stack. Each a
// line, "W TCB DEPTH", the function and FILE:LINE, tabs between the three.
std::string rtos_where_command(const RtosLayout& layout, const std::vector<std::pair<u64, std::vector<std::pair<std::string, u64>>>>& tasks);
// Its answer: each task's frames in a line, by its TCB.
std::map<u64, std::string> rtos_where_read(std::string_view out);

// A task's or queue's line, as the Kernel tab shows it (the tests read these too).
std::string rtos_task_words(const RtosTask& t);
std::string rtos_queue_words(const RtosQueue& q);
// The heap's lines: what it has free, then its free blocks.
std::vector<std::string> rtos_heap_lines(const RtosHeap& h);

}  // namespace blit

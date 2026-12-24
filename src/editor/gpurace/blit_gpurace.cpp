// blit's race recorder: the CPU's and the GPU's accesses to the memory they
// share, and what orders them, as a program runs. Compiled by blit into a
// HIP or CUDA program under test ("Find CPU and GPU races", gpurace.hpp).
//
// The CPU's side is ThreadSanitizer's: the program is compiled with it, and
// it knows every access of its threads and what orders them. This file tells
// it the GPU's side, in its own terms: each stream is a thread of its own (a
// "fiber" that runs nothing), and as a kernel or a copy is given to a stream
// the memory it reads and writes is marked as that thread's; a launch orders
// what the CPU did before it, a wait orders what the stream did before that.
// ThreadSanitizer then finds any two accesses with nothing between them,
// CPU against GPU and stream against stream, whether or not they came close
// in this run. (The way of CuSan: Hueck et al., SC24-W.)
//
// What a kernel does with each pointer comes from the compiler's text for
// the GPU (blit_gpurace_code.hpp), else from its name's types. How much of
// the memory it touches is not known: it counts from the pointer to the end
// of what was allocated there.
//
// The runtime's functions are taken by the linker (--wrap), so that a
// static CUDA runtime is seen as a shared one is; blit_gpurace_calls.inc has
// them, once for each runtime. Nothing here includes a runtime's headers.
#include <cxxabi.h>
#include <dirent.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <sched.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "blit_gpurace_code.hpp"

extern "C" {
// ThreadSanitizer's own interface (its headers are not always installed).
void* __tsan_get_current_fiber();
void* __tsan_create_fiber(unsigned flags);
void __tsan_switch_to_fiber(void* fiber, unsigned flags);
void __tsan_set_fiber_name(void* fiber, const char* name);
void __tsan_acquire(void* at);
void __tsan_release(void* at);
void __tsan_read_range(void* at, unsigned long size);
void __tsan_write_range(void* at, unsigned long size);
void __tsan_func_entry(void* pc);
void __tsan_func_exit();
void __tsan_ignore_thread_begin();
void __tsan_ignore_thread_end();
void AnnotateIgnoreSyncBegin(const char* file, int line);
void AnnotateIgnoreSyncEnd(const char* file, int line);
const char* __tsan_locate_address(uintptr_t at, char* name, size_t name_size, uintptr_t* start, size_t* size);
void __sanitizer_symbolize_pc(void* pc, const char* format, char* out, size_t size);
int __tsan_get_report_data(void* report, const char** description, int* count, int* stacks, int* mops, int* locs, int* mutexes, int* threads, int* unique_tids, void** sleep, unsigned long sleep_size);
int __tsan_get_report_mop(void* report, unsigned long idx, int* tid, void** addr, int* size, int* write, int* atomic, void** trace, unsigned long trace_size);
int __tsan_get_report_loc(void* report, unsigned long idx, const char** type, void** addr, unsigned long* start, unsigned long* size, int* tid, int* fd, int* suppressable, void** trace, unsigned long trace_size);
int __tsan_get_report_thread(void* report, unsigned long idx, int* tid, unsigned long long* os_id, int* running, const char** name, int* parent_tid, void** trace, unsigned long trace_size);
}

namespace blit_gpurace {
namespace {

constexpr int kFrames = 24;
constexpr unsigned kNoSync = 1;  // (a switch of fibers orders nothing)

// ---- a lock ThreadSanitizer does not see: one it saw would order the program's own threads

std::atomic_flag g_lock = ATOMIC_FLAG_INIT;

struct Lock {
    Lock() {
        while (g_lock.test_and_set(std::memory_order_acquire)) sched_yield();
        __tsan_ignore_thread_begin();  // (this file's own memory, which its lock orders)
    }
    ~Lock() {
        __tsan_ignore_thread_end();
        g_lock.clear(std::memory_order_release);
    }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
};

// The runtime's own work, its locks and its copies of memory, unseen.
struct Quiet {
    Quiet() { AnnotateIgnoreSyncBegin("", 0), __tsan_ignore_thread_begin(); }
    ~Quiet() { __tsan_ignore_thread_end(), AnnotateIgnoreSyncEnd("", 0); }
    Quiet(const Quiet&) = delete;
    Quiet& operator=(const Quiet&) = delete;
};

// ---- where the program is

struct Stack {
    void* pc[kFrames];
    int n = 0;
    bool operator<(const Stack& o) const { return n != o.n ? n < o.n : std::memcmp(pc, o.pc, sizeof(void*) * static_cast<size_t>(n)) < 0; }
};

// The calls that led to a runtime's function, from its caller out. (`from`:
// that function's return address; what is further in is this file.)
Stack stack_from(void* from) {
    void* all[kFrames + 16];
    const int n = backtrace(all, kFrames + 16);
    int at = 0;
    while (at < n && all[at] != from) ++at;
    Stack s;
    if (at == n) s.pc[s.n++] = from;
    for (; at < n && s.n < kFrames; ++at) s.pc[s.n++] = all[at];
    return s;
}

// ---- memory

struct Block {
    uintptr_t start = 0;
    size_t size = 0;
    const char* call = "";  // that made it
    bool shared = false;    // the CPU can reach it
    bool own = false;       // the GPU's runtime made it, or was told of it (else the program's own malloc, or a global)
    Stack at;
    std::string name;       // a managed variable's
};

struct Alias { uintptr_t device; size_t size; uintptr_t host; };

// ---- what the GPU is given

struct Stream {
    int number = 0;       // in reports; 0 the default one
    void* fiber = nullptr;
    char done = 0;        // (its address: what the stream has done so far, as ThreadSanitizer keeps it)
    bool blocks = true;   // it and the default stream wait for each other
    int device = 0;
    unsigned long evented = 0, waited = 0;  // when an event was last recorded on it, and the CPU last waited for it
    unsigned long given = 0;                // the items it was given
    struct Item {
        unsigned long nth = 0;
        std::vector<std::pair<Stream*, unsigned long>> after;  // other streams' items, done before it
        std::shared_ptr<bool> until;                           // (a function of the program's: that it has ended)
        std::function<void()> run;
    };
    std::deque<Item> items;  // those that cannot be marked yet
    bool past(unsigned long nth) const { return items.empty() || items.front().nth > nth; }
};

struct Event {
    std::shared_ptr<char> token;  // what the stream had done as it was recorded
    Stream* stream = nullptr;
    unsigned long nth = 0;        // the item that records it
};

// One access of the GPU's in the program: a pointer of a kernel launched, a
// side of a copy made, at one place. Its number is what ThreadSanitizer is
// told as the innermost function, and gives back in a race.
struct Site {
    const char* call = "";  // the runtime's function
    std::string kernel;     // demangled ("": a copy, a fill)
    Touch touch;
    bool guessed = false;   // from the kernel's name alone
    Stack at;
    std::atomic<unsigned long> last{0};  // when it was last given to a stream
};
constexpr size_t kSites = 1u << 16;
Site* g_sites[kSites];
size_t g_site_count = 1;
char g_site_pc[kSites];  // (never read or written: an address for each)

struct Kept {  // a race, as ThreadSanitizer told it
    struct Access {
        int tid = -1, size = 0, write = 0, atomic = 0;
        void* addr = nullptr;
        void* trace[kFrames] = {};
        char thread[64] = {};
        int os_id = 0;
    } a[2];
    unsigned long when = 0;
    char kind[32] = {};       // of memory: "heap", "global", "stack"
    unsigned long start = 0, size = 0;
    void* made[kFrames] = {};
};
constexpr unsigned kMostKept = 4096;
Kept* g_kept;                       // written by reports, which hold ThreadSanitizer's own locks: no lock of this file's there
std::atomic<unsigned> g_told{0};
std::atomic<bool> g_kept_ready[kMostKept];
unsigned g_written = 0;

struct State {
    int out = -1;
    std::map<uintptr_t, Block> blocks;
    std::vector<Alias> aliases;
    std::map<void*, Stream*> streams;
    std::map<std::pair<long, int>, Stream*> defaults;  // by thread (0: the one all share) and device
    std::vector<Stream*> idle;                         // those the program let go of
    std::map<void*, Event> events;
    std::map<const void*, std::string> names;      // a kernel's stub, or a runtime's handle for it, and its name for the GPU
    std::map<std::string, std::pair<void**, size_t>> managed;
    Kernels kernels;
    std::map<std::string, std::pair<std::string, std::vector<Touch>>> seen;  // a kernel's name: demangled, and what it touches
    std::map<std::string, bool> guessed;
    std::set<std::string> notes;
    std::map<std::pair<Stack, std::string>, size_t> sites;
    int numbers = 0;
    unsigned long launches = 0, copies = 0, waits = 0;
    char allocator = 0;
};
std::atomic<unsigned long> g_clock{1};

unsigned long now() { return g_clock.fetch_add(1, std::memory_order_relaxed); }

// ---- what is written, a line of JSON each

std::string quoted(const std::string& s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\', out += c;
        else if (static_cast<unsigned char>(c) < 0x20) {
            char b[8];
            std::snprintf(b, sizeof b, "\\u%04x", c);
            out += b;
        } else out += c;
    }
    return out + "\"";
}
std::string number(unsigned long n) { return std::to_string(n); }

void write_line(State& s, const std::string& line) {
    if (s.out < 0) return;
    const std::string all = line + "\n";
    for (size_t at = 0; at < all.size();) {
        const ssize_t n = ::write(s.out, all.data() + at, all.size() - at);
        if (n <= 0) return;
        at += static_cast<size_t>(n);
    }
}

// The frames of an address, those inlined there first.
std::string frames(void* const* pc, int n) {
    std::string out = "[";
    void* last = nullptr;
    for (int i = 0; i < n && pc[i]; ++i) {
        if (pc[i] == last) continue;  // (one for each function inlined there: all are said at once below)
        last = pc[i];
        char text[4096] = {};
        __sanitizer_symbolize_pc(static_cast<char*>(pc[i]) - 1, "%f\t%s\t%l\t%c", text, sizeof text);
        for (const char* f = text; f < text + sizeof text && *f; f += std::strlen(f) + 1) {
            std::string part[4];
            int k = 0;
            for (const char* c = f; *c; ++c) {
                if (*c == '\t' && k < 3) ++k;
                else part[k] += *c;
            }
            for (std::string& p : part)
                if (p == "<null>" || p == "??") p.clear();
            if (part[0].empty() && part[1].empty()) continue;
            out += (out.size() > 1 ? "," : "") + std::string("{\"function\":") + quoted(part[0]) + ",\"file\":" + quoted(part[1]) + ",\"line\":" + number(std::strtoul(part[2].c_str(), nullptr, 10)) +
                   ",\"column\":" + number(std::strtoul(part[3].c_str(), nullptr, 10)) + "}";
        }
    }
    return out + "]";
}

const Block* block_of(const State& s, uintptr_t at) {
    auto b = s.blocks.upper_bound(at);
    if (b == s.blocks.begin()) return nullptr;
    --b;
    return at < b->second.start + std::max<size_t>(b->second.size, 1) ? &b->second : nullptr;
}

size_t site_of(void* pc) {
    const char* p = static_cast<char*>(pc);
    return p > g_site_pc && p < g_site_pc + kSites ? static_cast<size_t>(p - g_site_pc) : 0;
}

void write_race(State& s, const Kept& k) {
    std::string line = "{\"race\":[";
    bool gpu = false;
    for (int i = 0; i < 2; ++i) {
        const Kept::Access& a = k.a[i];
        size_t site = 0;
        for (void* pc : a.trace)
            if (!site) site = site_of(pc);
        const int stream = std::strncmp(a.thread, "blit stream ", 12) == 0 ? std::atoi(a.thread + 12) : -1;
        line += (i ? ",{" : "{");
        if (stream >= 0) {
            gpu = true;
            const Site* t = site ? g_sites[site] : nullptr;
            const Stream* on = nullptr;
            for (const auto& [handle, x] : s.streams)
                if (x->number == stream) on = x;
            line += "\"side\":\"gpu\",\"stream\":" + std::to_string(stream) + ",\"write\":" + (a.write ? "true" : "false");
            if (t) {
                const Place& at = a.write ? t->touch.write_at : t->touch.read_at;
                line += ",\"call\":" + quoted(t->call) + ",\"kernel\":" + quoted(t->kernel) + ",\"arg\":" + std::to_string(t->touch.arg) + ",\"offset\":" + number(t->touch.offset) +
                        ",\"global\":" + quoted(t->touch.global) + ",\"guessed\":" + (t->guessed ? "true" : "false") + ",\"at\":{\"file\":" + quoted(at.file) + ",\"line\":" + number(at.line) + "}";
                const unsigned long last = t->last.load(std::memory_order_relaxed);
                if (on) line += std::string(",\"event_after\":") + (on->evented > last ? "true" : "false") + ",\"waited_after\":" + (on->waited > last && on->waited < k.when ? "true" : "false");
                line += ",\"stack\":" + frames(t->at.pc, t->at.n);
            }
        } else {
            line += "\"side\":\"cpu\",\"thread\":" + quoted(a.thread) + ",\"main\":" + (a.tid == 0 ? "true" : "false") + ",\"tid\":" + std::to_string(a.tid) + ",\"write\":" + (a.write ? "true" : "false") +
                    ",\"atomic\":" + (a.atomic ? "true" : "false") + ",\"size\":" + std::to_string(a.size) + ",\"stack\":" + frames(a.trace, kFrames);
        }
        line += "}";
    }
    if (!gpu) return s.notes.insert("cpu"), void();  // (between the CPU's own threads: ThreadSanitizer's to say)
    line += "]";
    const uintptr_t at = reinterpret_cast<uintptr_t>(k.a[0].addr);
    if (const Block* b = block_of(s, at)) {
        line += ",\"memory\":{\"call\":" + quoted(b->call) + ",\"name\":" + quoted(b->name) + ",\"size\":" + number(b->size) + ",\"byte\":" + number(at - b->start) + ",\"stack\":" + frames(b->at.pc, b->at.n) + "}";
    } else if (k.size) {
        line += ",\"memory\":{\"call\":" + quoted(k.kind) + ",\"name\":\"\",\"size\":" + number(k.size) + ",\"byte\":" + number(at - k.start) + ",\"stack\":" + frames(k.made, kFrames) + "}";
    }
    write_line(s, line + "}");
}

void write_kept(State& s) {
    for (; g_written < kMostKept && g_kept_ready[g_written].load(std::memory_order_acquire); ++g_written) write_race(s, g_kept[g_written]);
}

void note(State& s, const std::string& what, const std::string& of) {
    if (s.notes.insert(what + "\n" + of).second) write_line(s, "{\"note\":" + quoted(what) + ",\"of\":" + quoted(of) + "}");
}

// ---- the state, made at the first thing that needs it (a kernel is
// registered before main begins), kept to the end

std::string folder() {
    const char* f = std::getenv("BLIT_GPURACE_DIR");
    return f ? f : "";
}

State& state() {  // (with the lock held)
    static State* s = nullptr;
    if (s) return *s;
    s = new State;
    const std::string dir = folder();
    g_kept = new Kept[kMostKept];
    if (dir.empty()) return *s;
    s->out = ::open((dir + "/races.jsonl").c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    write_line(*s, "{\"begin\":1,\"pid\":" + std::to_string(::getpid()) + "}");
    const std::string code = dir + "/code";
    if (DIR* d = ::opendir(code.c_str())) {
        while (const dirent* e = ::readdir(d)) {
            const std::string n = e->d_name;
            if (n.size() < 4 || (n.compare(n.size() - 3, 3, ".ll") != 0 && n.compare(n.size() - 4, 4, ".ptx") != 0)) continue;
            if (std::FILE* f = std::fopen((code + "/" + n).c_str(), "rb")) {
                std::string text;
                char part[65536];
                for (size_t got; (got = std::fread(part, 1, sizeof part, f)) > 0;) text.append(part, got);
                std::fclose(f);
                read_code(text, &s->kernels);
            }
        }
        ::closedir(d);
    }
    return *s;
}

struct AtEnd {
    ~AtEnd() {
        const Quiet quiet;
        const Lock lock;
        State& s = state();
        write_kept(s);
        write_line(s, "{\"end\":1,\"launches\":" + number(s.launches) + ",\"copies\":" + number(s.copies) + ",\"waits\":" + number(s.waits) + ",\"streams\":" + std::to_string(s.numbers) +
                          ",\"told\":" + number(g_told.load()) + ",\"cpu\":" + (s.notes.count("cpu") ? "true" : "false") + "}");
    }
} g_at_end;

// ---- streams

Stream* stream_new(State& s, bool blocks, int number, int device) {
    Stream* t = new Stream;
    t->number = number, t->blocks = blocks, t->device = device;
    t->fiber = __tsan_create_fiber(0);
    __tsan_set_fiber_name(t->fiber, ("blit stream " + std::to_string(number)).c_str());
    s.streams[t] = t;  // (its own address: found by number)
    return t;
}

// The stream a handle is. 0 (or "legacy", 1) is the default one, of each
// device; 2, or a function compiled for it (`own`), each thread's.
Stream* stream_of(State& s, void* handle, bool own, int device) {
    const uintptr_t h = reinterpret_cast<uintptr_t>(handle);
    if (h > 2) {
        if (const auto at = s.streams.find(handle); at != s.streams.end()) return at->second;
        return s.streams[handle] = stream_new(s, true, ++s.numbers, device);  // (made where it was not seen)
    }
    static std::atomic<long> threads{0};
    thread_local long mine = ++threads;
    const bool per_thread = h == 2 || (h == 0 && own);
    Stream*& t = s.defaults[{per_thread ? mine : 0, device}];
    if (!t) t = stream_new(s, true, per_thread || device ? ++s.numbers : 0, device);
    return t;
}
bool is_default(const State& s, const Stream* t) {
    for (const auto& [key, d] : s.defaults)
        if (d == t && key.first == 0) return true;
    return false;
}

void drain(State& s) {
    for (bool moved = true; moved;) {
        moved = false;
        std::set<Stream*> all;
        for (const auto& [h, t] : s.streams) all.insert(t);
        for (Stream* t : all)
            while (!t->items.empty()) {
                Stream::Item& i = t->items.front();
                bool ready = !i.until || *i.until;
                for (const auto& [other, nth] : i.after) ready = ready && other->past(nth);
                if (!ready) break;
                const std::function<void()> run = std::move(i.run);
                if (run) run();
                t->items.pop_front();
                moved = true;
            }
    }
}

// Something given to a stream: `work` runs as the stream, once what is
// before it has.
void give(State& s, Stream* t, std::function<void()> work, std::vector<std::pair<Stream*, unsigned long>> after = {}, std::shared_ptr<bool> until = {}) {
    std::shared_ptr<char> token(new char(0), std::default_delete<char>());
    __tsan_release(token.get());  // (what this thread has done: before it)
    std::vector<Stream*> joined;
    if (t->blocks) {  // the default stream and those that wait for it
        std::set<Stream*> seen;
        for (const auto& [h, o] : s.streams)
            if (o != t && o->blocks && o->device == t->device && (is_default(s, t) || is_default(s, o)) && seen.insert(o).second) joined.push_back(o), after.emplace_back(o, o->given);
    }
    Stream::Item i;
    i.nth = ++t->given, i.after = std::move(after), i.until = std::move(until);
    i.run = [t, token, joined, work = std::move(work)] {
        void* const back = __tsan_get_current_fiber();
        __tsan_switch_to_fiber(t->fiber, kNoSync);
        __tsan_acquire(token.get());
        for (Stream* o : joined) __tsan_acquire(&o->done);
        if (work) work();
        __tsan_release(&t->done);
        __tsan_switch_to_fiber(back, kNoSync);
    };
    t->items.push_back(std::move(i));
    drain(s);
}

// The CPU has waited for a stream.
void waited(State& s, Stream* t) {
    write_kept(s);  // (which say what had been waited for before them)
    ++s.waits;
    t->waited = now();
    __tsan_acquire(&t->done);
}
void waited_all(State& s, int device) {
    std::set<Stream*> all;
    for (const auto& [h, t] : s.streams) all.insert(t);
    for (Stream* t : all)
        if (device < 0 || t->device == device) waited(s, t);
}

// A stream made, and one let go of (what it was given is still done). A
// program that makes one for each piece of work is given the old ones
// again: ThreadSanitizer has room for some thousands of threads.
void stream_made(State& s, void* handle, bool blocks, int device) {
    for (size_t i = 0; s.numbers > 256 && i < s.idle.size(); ++i)
        if (Stream* t = s.idle[i]; t->blocks == blocks && t->device == device) {
            s.idle.erase(s.idle.begin() + static_cast<std::ptrdiff_t>(i));
            s.streams[handle] = t;
            return;
        }
    s.streams[handle] = stream_new(s, blocks, ++s.numbers, device);
}
void stream_gone(State& s, void* handle) {
    const auto at = s.streams.find(handle);
    if (at == s.streams.end()) return;
    s.idle.push_back(at->second);
    s.streams.erase(at);
}

// ---- events

void event_recorded(State& s, void* event, Stream* t) {
    Event e;
    e.token = std::shared_ptr<char>(new char(0)), e.stream = t;
    give(s, t, [token = e.token] { __tsan_release(token.get()); });
    e.nth = t->given;
    t->evented = now();
    s.events[event] = e;
}
void event_waited(State& s, void* event) {
    const auto e = s.events.find(event);
    if (e == s.events.end()) return;
    ++s.waits;
    e->second.stream->waited = now();
    __tsan_acquire(e->second.token.get());
}
void stream_waits(State& s, Stream* t, void* event) {
    const auto e = s.events.find(event);
    if (e == s.events.end()) return;
    give(s, t, [token = e->second.token] { __tsan_acquire(token.get()); }, {{e->second.stream, e->second.nth}});
}

// ---- accesses

// Where a pointer the GPU was given points, for the CPU.
uintptr_t host_side(const State& s, uintptr_t p) {
    for (const Alias& a : s.aliases)
        if (p >= a.device && p < a.device + a.size) return a.host + (p - a.device);
    return p;
}

// What the GPU touches from a pointer on: to the end of its block. False:
// nothing the CPU shares.
bool reach(const State& s, uintptr_t p, uintptr_t* at, size_t* size) {
    *at = host_side(s, p);
    if (const Block* b = block_of(s, *at)) {
        *size = b->start + b->size - *at;
        return b->shared && *size > 0;
    }
    // The program's own memory, which a GPU that shares the CPU's page tables
    // is given as it is: as large as ThreadSanitizer knows it to be.
    char name[256];
    uintptr_t start = 0;
    size_t all = 0;
    const char* kind = __tsan_locate_address(*at, name, sizeof name, &start, &all);
    if (!kind || (std::strcmp(kind, "heap") != 0 && std::strcmp(kind, "global") != 0) || !start || *at >= start + all) return false;
    *size = start + all - *at;
    return true;
}

struct Mark {
    uintptr_t at;
    size_t size;
    size_t site;
    bool write;
};

size_t site_for(State& s, const char* call, const std::string& kernel, const Touch& t, bool guessed, const Stack& at) {
    const std::string key = kernel + "\n" + call + "\n" + std::to_string(t.arg) + "+" + std::to_string(t.offset) + t.global + (t.write ? "w" : "r");
    size_t& n = s.sites[{at, key}];
    if (!n) {
        if (g_site_count >= kSites) return 0;
        Site* x = new Site;
        x->call = call, x->kernel = kernel, x->touch = t, x->guessed = guessed, x->at = at;
        g_sites[g_site_count] = x;
        n = g_site_count++;
    }
    g_sites[n]->last.store(now(), std::memory_order_relaxed);
    return n;
}

// Whether ThreadSanitizer keeps a history for an address (a driver may map a
// GPU's memory where a program's never is; asked about there, it crashes).
bool followed(uintptr_t at) {
#if defined(__x86_64__)
    static const uintptr_t stack = reinterpret_cast<uintptr_t>(&at) >> 40, own = [] {
        void* const p = std::malloc(1);
        const uintptr_t x = reinterpret_cast<uintptr_t>(p) >> 40;
        std::free(p);
        return x;
    }();
    const uintptr_t x = at >> 40;
    return x < 0x02 || (x >= 0x55 && x < 0x57) || x == stack || x == own || (x >= 0x7e && x <= 0x7f);
#else
    return at != 0;
#endif
}

void mark(const std::vector<Mark>& marks) {  // (as the stream)
    for (const Mark& m : marks) {
        if (!followed(m.at) || !followed(m.at + m.size)) continue;
        const Stack& calls = g_sites[m.site]->at;
        for (int i = calls.n; i-- > 0;) __tsan_func_entry(calls.pc[i]);
        __tsan_func_entry(g_site_pc + m.site);
        // (In parts: a range found racing is not marked any further.)
        const size_t part = std::max<size_t>(4096, m.size / 64 + 8) & ~size_t{7};
        for (size_t at = 0; at < m.size; at += part) {
            void* const p = reinterpret_cast<void*>(m.at + at);
            const size_t n = std::min(part, m.size - at);
            if (m.write) __tsan_write_range(p, n);
            else __tsan_read_range(p, n);
        }
        __tsan_func_exit();
        for (int i = 0; i < calls.n; ++i) __tsan_func_exit();
    }
}

const std::pair<std::string, std::vector<Touch>>& kernel_named(State& s, const std::string& name) {
    const auto had = s.seen.find(name);
    if (had != s.seen.end()) return had->second;
    int status = 0;
    char* const plain = abi::__cxa_demangle(name.c_str(), nullptr, nullptr, &status);
    std::pair<std::string, std::vector<Touch>> k{plain ? plain : name, {}};
    std::free(plain);
    if (const auto at = s.kernels.find(name); at != s.kernels.end()) {
        k.second = at->second;
    } else {
        bool known = false;
        k.second = read_signature(k.first, &known);
        s.guessed[name] = true;
        note(s, known ? "signature" : "unknown", k.first);
    }
    return s.seen[name] = std::move(k);
}

// `args`: a pointer to each argument, as both runtimes are given them.
void launch(State& s, const char* call, Stream* t, const std::string& name, void* const* args, const Stack& at) {
    write_kept(s);
    ++s.launches;
    const auto& [plain, touches] = kernel_named(s, name);
    const bool guessed = s.guessed.count(name) > 0;
    std::vector<Mark> marks;
    for (const Touch& x : touches) {
        uintptr_t p = 0, from = 0;
        size_t size = 0;
        if (x.arg < 0) {
            const auto g = s.managed.find(x.global);
            if (g == s.managed.end() || !*g->second.first) continue;
            const uintptr_t start = reinterpret_cast<uintptr_t>(*g->second.first);
            Block& b = s.blocks[start];
            if (!b.size) b.start = start, b.size = g->second.second, b.call = "__managed__", b.shared = b.own = true, b.name = x.global;
            p = start;
        } else {
            if (!args || !args[x.arg]) continue;
            std::memcpy(&p, static_cast<const char*>(args[x.arg]) + x.offset, sizeof p);
        }
        if (!p || !reach(s, p, &from, &size)) {
            continue;
        }
        if (const size_t site = site_for(s, call, plain, x, guessed, at)) marks.push_back({from, size, site, x.write});
    }
    give(s, t, [marks] { mark(marks); });
}

struct Side {
    uintptr_t at = 0;
    size_t size = 0;
};
// A copy's or a fill's side as the stream's access (its memory shared) or
// as the calling thread's own (ordinary memory, staged before it returns).
void side(State& s, const char* call, std::vector<Mark>* marks, std::vector<std::pair<Side, bool>>* here, Side x, bool write, const Stack& at) {
    const uintptr_t p = host_side(s, x.at);
    const Block* b = block_of(s, p);
    if (!b) return here->push_back({{p, x.size}, write});
    if (!b->shared) return;
    Touch t;
    t.read = !write, t.write = write;
    if (const size_t site = site_for(s, call, "", t, false, at)) marks->push_back({p, x.size, site, write});
}

// A copy (`from` empty: a fill) of `rows` rows, each `size` bytes.
void copy(State& s, const char* call, Stream* t, Side to, size_t to_pitch, Side from, size_t from_pitch, size_t rows, bool wait, const Stack& at) {
    ++s.copies;
    std::vector<Mark> marks;
    std::vector<std::pair<Side, bool>> here;
    for (size_t r = 0; r < rows; ++r) {
        if (from.at && from.size) side(s, call, &marks, &here, {from.at + r * from_pitch, from.size}, false, at);
        if (to.at && to.size) side(s, call, &marks, &here, {to.at + r * to_pitch, to.size}, true, at);
    }
    const bool shared = !marks.empty() || !here.empty();
    __tsan_ignore_thread_end();
    for (const auto& [x, write] : here)
        if (!write) __tsan_read_range(reinterpret_cast<void*>(x.at), x.size);
    __tsan_ignore_thread_begin();
    give(s, t, [marks = std::move(marks)] { mark(marks); });
    // (One the CPU waits for; and one into ordinary memory, which is whole
    // as the call returns. From one place of the GPU's to another, neither
    // runtime waits.)
    bool into = false;
    for (const auto& [x, write] : here) into = into || write;
    if ((wait && shared) || into) waited(s, t);
    __tsan_ignore_thread_end();
    for (const auto& [x, write] : here)
        if (write) __tsan_write_range(reinterpret_cast<void*>(x.at), x.size);
    __tsan_ignore_thread_begin();
}

void made(State& s, const char* call, void* p, size_t size, bool shared, const Stack& at) {
    if (!p) return;
    Block b;
    b.start = reinterpret_cast<uintptr_t>(p), b.size = size, b.call = call, b.shared = shared, b.own = true, b.at = at;
    // (What was there before is gone.)
    for (auto o = s.blocks.lower_bound(b.start); o != s.blocks.end() && o->first < b.start + size;) o = s.blocks.erase(o);
    s.blocks[b.start] = std::move(b);
    __tsan_acquire(&s.allocator);
}
void gone(State& s, void* p, bool waits) {
    if (!p) return;
    if (waits) waited_all(s, -1);
    write_kept(s);
    __tsan_release(&s.allocator);
    s.blocks.erase(reinterpret_cast<uintptr_t>(p));
}

// ---- functions of the program's that a stream runs, on a thread of the runtime's

struct Called {
    void (*plain)(void*) = nullptr;                    // (...LaunchHostFunc's)
    void (*status)(void*, int, void*) = nullptr;       // (...StreamAddCallback's)
    void* data = nullptr;
    Stream* stream = nullptr;
    std::shared_ptr<char> begins = std::shared_ptr<char>(new char(0)), ends = std::shared_ptr<char>(new char(0));
    std::shared_ptr<bool> ended = std::make_shared<bool>(false);
};
void call_begins(Called* c) {
    const Lock lock;
    __tsan_acquire(c->begins.get());
}
void call_ends(Called* c) {
    const Lock lock;
    __tsan_release(c->ends.get());
    *c->ended = true;
    drain(state());
    delete c;
}
void called_plain(void* p) {
    Called* c = static_cast<Called*>(p);
    call_begins(c);
    c->plain(c->data);
    call_ends(c);
}
void called_status(void* handle, int status, void* p) {
    Called* c = static_cast<Called*>(p);
    call_begins(c);
    c->status(handle, status, c->data);
    call_ends(c);
}
Called* call_given(State& s, Stream* t) {
    Called* c = new Called;
    c->stream = t;
    give(s, t, [begins = c->begins] { __tsan_release(begins.get()); });
    give(s, t, [ends = c->ends] { __tsan_acquire(ends.get()); }, {}, c->ended);
    return c;
}

// A runtime's own function, behind the one the linker put before it.
template <class F>
F real(F linked, const char* name) {
    if (linked) return linked;
    // (A program linked to it only through a library of its own.)
    F f = reinterpret_cast<F>(::dlsym(RTLD_DEFAULT, name));
    if (!f) std::fprintf(stderr, "blit: %s was called and is in no library of the program's\n", name), std::abort();
    return f;
}

// The name the GPU knows a kernel by, of its stub or its handle.
std::string name_of(const State& s, const void* kernel) {
    const auto at = s.names.find(kernel);
    return at == s.names.end() ? std::string("a kernel") : at->second;
}

}  // namespace

struct Dim3 {
    unsigned x, y, z;
};
}  // namespace blit_gpurace

// ThreadSanitizer's own hook: a race was found. Kept as numbers; written by
// this file's next turn, or at the program's end.
extern "C" __attribute__((visibility("default"))) void __tsan_on_report(void* report) {
    using namespace blit_gpurace;
    if (!g_kept) return;
    const char* what = nullptr;
    int count = 0, stacks = 0, mops = 0, locs = 0, mutexes = 0, threads = 0, tids = 0;
    void* sleep[1];
    __tsan_get_report_data(report, &what, &count, &stacks, &mops, &locs, &mutexes, &threads, &tids, sleep, 1);
    if (mops < 2) return;
    const unsigned n = g_told.fetch_add(1);
    if (n >= kMostKept) return;
    Kept& k = g_kept[n];
    k.when = now();
    for (int i = 0; i < 2; ++i) {
        Kept::Access& a = k.a[i];
        __tsan_get_report_mop(report, static_cast<unsigned long>(i), &a.tid, &a.addr, &a.size, &a.write, &a.atomic, a.trace, kFrames);
        for (int t = 0; t < threads; ++t) {
            int tid = -1, running = 0, parent = 0;
            unsigned long long os = 0;
            const char* name = nullptr;
            void* trace[1];
            __tsan_get_report_thread(report, static_cast<unsigned long>(t), &tid, &os, &running, &name, &parent, trace, 1);
            if (tid == a.tid && name) std::snprintf(a.thread, sizeof a.thread, "%s", name);
        }
    }
    if (locs > 0) {
        const char* type = nullptr;
        void* addr = nullptr;
        int tid = 0, fd = 0, hides = 0;
        __tsan_get_report_loc(report, 0, &type, &addr, &k.start, &k.size, &tid, &fd, &hides, k.made, kFrames);
        std::snprintf(k.kind, sizeof k.kind, "%s", type ? type : "");
        if (k.start == 0) k.size = 0;
    }
    g_kept_ready[n].store(true, std::memory_order_release);
}

#define BLIT_JOIN2(a, b) a##b
#define BLIT_JOIN(a, b) BLIT_JOIN2(a, b)
#define BLIT_TEXT2(a) #a
#define BLIT_TEXT(a) BLIT_TEXT2(a)

// (Two that differ: how a managed variable is registered.)
#define BLIT_IS_hip 1
#define BLIT_IS_cuda 2

#define BLIT_PREFIX hip
#define BLIT_HIDDEN __hip
#define BLIT_OWN _spt
#define BLIT_OWN_NOW _spt
#include "blit_gpurace_calls.inc"
#undef BLIT_PREFIX
#undef BLIT_HIDDEN
#undef BLIT_OWN
#undef BLIT_OWN_NOW

#define BLIT_PREFIX cuda
#define BLIT_HIDDEN __cuda
#define BLIT_OWN _ptsz
#define BLIT_OWN_NOW _ptds
#include "blit_gpurace_calls.inc"

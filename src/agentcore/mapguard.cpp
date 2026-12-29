#include "mapguard.hpp"

#include <signal.h>
#include <sys/mman.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <mutex>

namespace blit {

namespace {

// (A slot is written under g_adding, its length before its base: two threads
// mapping files at once took the same slot, and one's length was the other's,
// so a file cut short past it ended blit. The handler takes no lock.)
struct Mapping {
    std::atomic<char*> base{nullptr};
    std::atomic<size_t> len{0};
};
// (64 at a time, in chunks that are added as more files are open and never
// freed: the signal handler walks them with no lock and no allocation.)
struct MapChunk {
    Mapping slots[64];
    std::atomic<MapChunk*> next{nullptr};
};
constinit MapChunk g_maps;
constinit std::mutex g_adding;
constinit bool g_guard_installed = false;  // (g_adding)
struct sigaction g_old_bus, g_old_segv;

void on_bad_page(int sig, siginfo_t* info, void* ctx) {
    char* addr = static_cast<char*>(info->si_addr);
    for (MapChunk* c = &g_maps; c; c = c->next.load(std::memory_order_acquire))
    for (Mapping& m : c->slots) {
        char* base = m.base.load(std::memory_order_acquire);
        if (!base || addr < base || addr >= base + m.len.load(std::memory_order_acquire)) continue;
        const size_t page = static_cast<size_t>(sysconf(_SC_PAGESIZE));
        char* at = reinterpret_cast<char*>(reinterpret_cast<uintptr_t>(addr) & ~(page - 1));
        // (Writable, as own_map writes to every page of the mapping.)
        if (mmap(at, page, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_PRIVATE | MAP_ANON, -1, 0) != MAP_FAILED) return;
    }
    // Not ours: hand over to whoever was there before, or the default.
    struct sigaction* old = sig == SIGBUS ? &g_old_bus : &g_old_segv;
    if (old->sa_flags & SA_SIGINFO) {
        if (old->sa_sigaction) return old->sa_sigaction(sig, info, ctx);
    } else if (old->sa_handler != SIG_DFL && old->sa_handler != SIG_IGN) {
        return old->sa_handler(sig);
    }
    signal(sig, SIG_DFL);
}

}  // namespace

void guard_mapping(const void* at, size_t len) {
    char* const base = static_cast<char*>(const_cast<void*>(at));
    std::lock_guard lock(g_adding);
    if (!g_guard_installed) {
        g_guard_installed = true;
        struct sigaction sa{};
        sa.sa_sigaction = on_bad_page;
        sa.sa_flags = SA_SIGINFO | SA_ONSTACK;  // (a stack overflow: its thread's own stack for a crash, if it has one)
        sigemptyset(&sa.sa_mask);
        sigaction(SIGBUS, &sa, &g_old_bus);
        sigaction(SIGSEGV, &sa, &g_old_segv);  // some systems report it this way
    }
    for (MapChunk* c = &g_maps;;) {
        for (Mapping& m : c->slots) {
            if (m.base.load() != nullptr) continue;
            m.len.store(len);
            m.base.store(base);
            return;
        }
        MapChunk* next = c->next.load(std::memory_order_acquire);
        if (!next) {  // (all taken: another chunk)
            next = new MapChunk;
            c->next.store(next, std::memory_order_release);
        }
        c = next;
    }
}

void unguard_mapping(const void* base) {
    for (MapChunk* c = &g_maps; c; c = c->next.load(std::memory_order_acquire))
        for (Mapping& m : c->slots)
            if (m.base.load() == base) m.base.store(nullptr);
}

}  // namespace blit

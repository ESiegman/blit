#include "threadstart.hpp"

#if !defined(_WIN32)
#include <sys/mman.h>

#include <csignal>
#endif

namespace blit {

#if defined(_WIN32)
void crash_stack() {}
#else
namespace {

constexpr size_t kBytes = 64 * 1024;  // (as much as the main thread's, src/editor/crash.cpp)

struct CrashStack {
    void* at = nullptr;

    CrashStack() {
        stack_t has{};
        if (::sigaltstack(nullptr, &has) != 0 || !(has.ss_flags & SS_DISABLE)) return;
        void* const p = ::mmap(nullptr, kBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (p == MAP_FAILED) return;
        stack_t ss{};
        ss.ss_sp = p;
        ss.ss_size = kBytes;
        if (::sigaltstack(&ss, nullptr) == 0) at = p;
        else ::munmap(p, kBytes);
    }
    ~CrashStack() {
        if (!at) return;
        stack_t off{};
        off.ss_flags = SS_DISABLE;
        off.ss_size = kBytes;  // (macOS looks at it even so)
        ::sigaltstack(&off, nullptr);
        ::munmap(at, kBytes);
    }
    CrashStack(const CrashStack&) = delete;
    CrashStack& operator=(const CrashStack&) = delete;
};

}  // namespace

void crash_stack() { thread_local const CrashStack own; }
#endif

}  // namespace blit

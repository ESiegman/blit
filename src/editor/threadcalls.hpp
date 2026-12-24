#pragma once
// The calls that begin threads, tasks and interrupt handlers, and those that
// take and let go of locks, in C and C++ code of any library: a row each, so
// that a library not known here is another row. For what reads code by its
// words (irqshare.hpp, cacheshare.hpp, contracts.hpp).
#include <span>
#include <string_view>

#include "common.hpp"

namespace blit {

struct ThreadStart {
    enum Kind : u8 { kThread, kTask, kInterrupt };  // (an RTOS's task; what an interrupt calls)
    std::string_view name;
    u32 argument = 0;       // which of its arguments it runs, from 0
    Kind kind = kThread;
    bool declares = false;  // a type: `std::thread t(work, x)` too, and a list of them's emplace_back(work, x)
    bool many = false;      // starts several at once
};
std::span<const ThreadStart> thread_starts();
const ThreadStart* thread_start(std::string_view name);  // null: it is none
// Whether a function is an interrupt's by its name (UART0_IRQHandler, tick_isr, HAL_UART_RxCpltCallback).
bool interrupt_name(std::string_view name);

struct LockCall {
    enum Kind : u8 {
        kTake,
        kTakeShared,  // with others that share it
        kTry,         // holds it if it was free
        kRelease,
        kIrqOff,      // interrupts off: a lock of its own, which no interrupt can break into
        kIrqOn,
    };
    std::string_view name;
    Kind kind = kTake;
    i32 argument = 0;  // which argument is the lock; -1: the call has one lock of its own (vTaskSuspendAll)
};
std::span<const LockCall> lock_calls();
const LockCall* lock_call(std::string_view name);
// The same of a lock's own methods: mu.lock(), mu.ReaderLock().
const LockCall* lock_method(std::string_view name);

// A type whose variables hold a lock for as long as they live.
struct LockGuardType {
    std::string_view name;
    bool shared = false;
};
const LockGuardType* lock_guard_type(std::string_view name);
// A lock's own type, by its name: std::mutex, pthread_mutex_t, SemaphoreHandle_t, SpinLock.
bool lock_type(std::string_view name);

}  // namespace blit

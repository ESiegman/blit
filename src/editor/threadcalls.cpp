#include "threadcalls.hpp"

#include <algorithm>
#include <iterator>

#include "strutil.hpp"

namespace blit {

namespace {

using S = ThreadStart;
constexpr ThreadStart kStarts[] = {
    // C++, POSIX, C11, Windows, Linux's kernel, SDL, GLib, Qt.
    {"thread", 0, S::kThread, true}, {"jthread", 0, S::kThread, true}, {"async", 0},
    {"pthread_create", 2}, {"thrd_create", 1}, {"CreateThread", 2}, {"_beginthreadex", 2}, {"_beginthread", 0},
    {"kthread_run", 0}, {"kthread_create", 0}, {"SDL_CreateThread", 0}, {"g_thread_new", 1},
    {"parallel_for", 1, S::kThread, false, true}, {"parallel_for_each", 1, S::kThread, false, true},
    // RTOSes: FreeRTOS (its timers' too, which its timer task runs), CMSIS-RTOS, Zephyr, ThreadX, the Pico's second core.
    {"xTaskCreate", 0, S::kTask}, {"xTaskCreateStatic", 0, S::kTask}, {"xTaskCreatePinnedToCore", 0, S::kTask},
    {"xTaskCreateStaticPinnedToCore", 0, S::kTask}, {"xTaskCreateRestricted", 0, S::kTask}, {"xTimerCreate", 4, S::kTask},
    {"osThreadNew", 0, S::kTask}, {"osThreadCreate", 0, S::kTask},
    {"k_thread_create", 3, S::kTask}, {"K_THREAD_DEFINE", 2, S::kTask}, {"tx_thread_create", 2, S::kTask}, {"multicore_launch_core1", 0, S::kTask},
    // Interrupts: the Pico's SDK, ESP-IDF, Arduino, CMSIS, Zephyr, Linux's kernel.
    {"irq_set_exclusive_handler", 1, S::kInterrupt}, {"irq_add_shared_handler", 1, S::kInterrupt},
    {"gpio_set_irq_enabled_with_callback", 3, S::kInterrupt}, {"gpio_set_irq_callback", 0, S::kInterrupt}, {"gpio_add_raw_irq_handler", 1, S::kInterrupt},
    {"add_repeating_timer_ms", 1, S::kInterrupt}, {"add_repeating_timer_us", 1, S::kInterrupt}, {"add_alarm_in_ms", 1, S::kInterrupt}, {"add_alarm_in_us", 1, S::kInterrupt},
    {"gpio_isr_handler_add", 1, S::kInterrupt}, {"esp_intr_alloc", 2, S::kInterrupt}, {"attachInterrupt", 1, S::kInterrupt},
    {"NVIC_SetVector", 1, S::kInterrupt}, {"IRQ_CONNECT", 2, S::kInterrupt}, {"request_irq", 1, S::kInterrupt},
};

using L = LockCall;
constexpr LockCall kLocks[] = {
    // POSIX, C11, Windows, macOS, SDL, GLib.
    {"pthread_mutex_lock", L::kTake, 0}, {"pthread_mutex_trylock", L::kTry, 0}, {"pthread_mutex_timedlock", L::kTry, 0}, {"pthread_mutex_unlock", L::kRelease, 0},
    {"pthread_rwlock_rdlock", L::kTakeShared, 0}, {"pthread_rwlock_wrlock", L::kTake, 0}, {"pthread_rwlock_unlock", L::kRelease, 0},
    {"pthread_spin_lock", L::kTake, 0}, {"pthread_spin_unlock", L::kRelease, 0},
    {"mtx_lock", L::kTake, 0}, {"mtx_trylock", L::kTry, 0}, {"mtx_unlock", L::kRelease, 0},
    {"EnterCriticalSection", L::kTake, 0}, {"TryEnterCriticalSection", L::kTry, 0}, {"LeaveCriticalSection", L::kRelease, 0},
    {"AcquireSRWLockExclusive", L::kTake, 0}, {"AcquireSRWLockShared", L::kTakeShared, 0}, {"ReleaseSRWLockExclusive", L::kRelease, 0}, {"ReleaseSRWLockShared", L::kRelease, 0},
    {"os_unfair_lock_lock", L::kTake, 0}, {"os_unfair_lock_trylock", L::kTry, 0}, {"os_unfair_lock_unlock", L::kRelease, 0},
    {"SDL_LockMutex", L::kTake, 0}, {"SDL_TryLockMutex", L::kTry, 0}, {"SDL_UnlockMutex", L::kRelease, 0},
    {"g_mutex_lock", L::kTake, 0}, {"g_mutex_trylock", L::kTry, 0}, {"g_mutex_unlock", L::kRelease, 0},
    // Linux's kernel.
    {"mutex_lock", L::kTake, 0}, {"mutex_lock_interruptible", L::kTry, 0}, {"mutex_trylock", L::kTry, 0}, {"mutex_unlock", L::kRelease, 0},
    {"spin_lock", L::kTake, 0}, {"spin_lock_bh", L::kTake, 0}, {"spin_lock_irq", L::kTake, 0}, {"spin_lock_irqsave", L::kTake, 0}, {"spin_trylock", L::kTry, 0},
    {"spin_unlock", L::kRelease, 0}, {"spin_unlock_bh", L::kRelease, 0}, {"spin_unlock_irq", L::kRelease, 0}, {"spin_unlock_irqrestore", L::kRelease, 0},
    {"raw_spin_lock", L::kTake, 0}, {"raw_spin_unlock", L::kRelease, 0}, {"down_read", L::kTakeShared, 0}, {"up_read", L::kRelease, 0}, {"down_write", L::kTake, 0}, {"up_write", L::kRelease, 0},
    // RTOSes: FreeRTOS, CMSIS-RTOS, Zephyr, ChibiOS, the Pico's SDK.
    {"xSemaphoreTake", L::kTake, 0}, {"xSemaphoreTakeRecursive", L::kTake, 0}, {"xSemaphoreGive", L::kRelease, 0}, {"xSemaphoreGiveRecursive", L::kRelease, 0},
    {"vTaskSuspendAll", L::kTake, -1}, {"xTaskResumeAll", L::kRelease, -1},
    {"osMutexAcquire", L::kTake, 0}, {"osMutexWait", L::kTake, 0}, {"osMutexRelease", L::kRelease, 0}, {"osSemaphoreAcquire", L::kTake, 0}, {"osSemaphoreRelease", L::kRelease, 0},
    {"k_mutex_lock", L::kTake, 0}, {"k_mutex_unlock", L::kRelease, 0}, {"k_sem_take", L::kTake, 0}, {"k_sem_give", L::kRelease, 0}, {"chMtxLock", L::kTake, 0}, {"chMtxUnlock", L::kRelease, 0},
    {"mutex_enter_blocking", L::kTake, 0}, {"mutex_exit", L::kRelease, 0}, {"recursive_mutex_enter_blocking", L::kTake, 0}, {"recursive_mutex_exit", L::kRelease, 0},
    // Interrupts off and on.
    {"__disable_irq", L::kIrqOff, -1}, {"__enable_irq", L::kIrqOn, -1}, {"__disable_interrupt", L::kIrqOff, -1}, {"__enable_interrupt", L::kIrqOn, -1},
    {"noInterrupts", L::kIrqOff, -1}, {"interrupts", L::kIrqOn, -1}, {"irq_lock", L::kIrqOff, -1}, {"irq_unlock", L::kIrqOn, -1},
    {"local_irq_disable", L::kIrqOff, -1}, {"local_irq_enable", L::kIrqOn, -1}, {"local_irq_save", L::kIrqOff, -1}, {"local_irq_restore", L::kIrqOn, -1},
    {"taskENTER_CRITICAL", L::kIrqOff, -1}, {"taskEXIT_CRITICAL", L::kIrqOn, -1}, {"taskENTER_CRITICAL_FROM_ISR", L::kIrqOff, -1}, {"taskEXIT_CRITICAL_FROM_ISR", L::kIrqOn, -1},
    {"taskENTER_CRITICAL_ISR", L::kIrqOff, -1}, {"taskEXIT_CRITICAL_ISR", L::kIrqOn, -1}, {"portENTER_CRITICAL", L::kIrqOff, -1}, {"portEXIT_CRITICAL", L::kIrqOn, -1},
    {"portENTER_CRITICAL_ISR", L::kIrqOff, -1}, {"portEXIT_CRITICAL_ISR", L::kIrqOn, -1}, {"portENTER_CRITICAL_SAFE", L::kIrqOff, -1}, {"portEXIT_CRITICAL_SAFE", L::kIrqOn, -1},
    {"vPortEnterCritical", L::kIrqOff, -1}, {"vPortExitCritical", L::kIrqOn, -1}, {"taskDISABLE_INTERRUPTS", L::kIrqOff, -1}, {"taskENABLE_INTERRUPTS", L::kIrqOn, -1},
    {"taskDISABLE_INTERRUPTS_FROM_ISR", L::kIrqOff, -1}, {"portDISABLE_INTERRUPTS", L::kIrqOff, -1}, {"portENABLE_INTERRUPTS", L::kIrqOn, -1},
    {"portSET_INTERRUPT_MASK_FROM_ISR", L::kIrqOff, -1}, {"portCLEAR_INTERRUPT_MASK_FROM_ISR", L::kIrqOn, -1},
    {"save_and_disable_interrupts", L::kIrqOff, -1}, {"restore_interrupts", L::kIrqOn, -1}, {"restore_interrupts_from_disabled", L::kIrqOn, -1},
    {"critical_section_enter_blocking", L::kIrqOff, -1}, {"critical_section_exit", L::kIrqOn, -1}, {"spin_lock_blocking", L::kIrqOff, -1},
    {"chSysLock", L::kIrqOff, -1}, {"chSysUnlock", L::kIrqOn, -1}, {"osKernelLock", L::kIrqOff, -1}, {"osKernelUnlock", L::kIrqOn, -1},
};
constexpr LockCall kMethods[] = {
    {"lock", L::kTake, -1}, {"unlock", L::kRelease, -1}, {"try_lock", L::kTry, -1}, {"try_lock_for", L::kTry, -1}, {"try_lock_until", L::kTry, -1},
    {"lock_shared", L::kTakeShared, -1}, {"unlock_shared", L::kRelease, -1}, {"try_lock_shared", L::kTry, -1},
    {"Lock", L::kTake, -1}, {"Unlock", L::kRelease, -1}, {"TryLock", L::kTry, -1}, {"WriterLock", L::kTake, -1}, {"WriterUnlock", L::kRelease, -1},
    {"ReaderLock", L::kTakeShared, -1}, {"ReaderUnlock", L::kRelease, -1}, {"ReaderTryLock", L::kTry, -1}, {"tryLock", L::kTry, -1},
    {"lockForRead", L::kTakeShared, -1}, {"lockForWrite", L::kTake, -1}, {"acquire", L::kTake, -1}, {"release", L::kRelease, -1},
};
constexpr LockGuardType kGuards[] = {
    {"lock_guard"}, {"unique_lock"}, {"scoped_lock"}, {"shared_lock", true},
    {"MutexLock"}, {"WriterMutexLock"}, {"ReaderMutexLock", true}, {"LockGuard"}, {"AutoLock"},
    {"QMutexLocker"}, {"QWriteLocker"}, {"QReadLocker", true}, {"CSingleLock"}, {"CriticalSectionLock"},
};

template <typename T, size_t N>
const T* named(const T (&list)[N], std::string_view name) {
    const auto it = std::ranges::find(list, name, &T::name);
    return it == std::end(list) ? nullptr : &*it;
}

}  // namespace

std::span<const ThreadStart> thread_starts() { return kStarts; }
const ThreadStart* thread_start(std::string_view name) { return named(kStarts, name); }
bool interrupt_name(std::string_view n) {
    return n.ends_with("_IRQHandler") || (n.ends_with("_Handler") && n != "Default_Handler" && n != "Reset_Handler") || n.ends_with("_ISR") || n.ends_with("_isr") || n.starts_with("isr_") || (n.starts_with("HAL_") && n.ends_with("Callback"));
}

std::span<const LockCall> lock_calls() { return kLocks; }
const LockCall* lock_call(std::string_view name) { return named(kLocks, name); }
const LockCall* lock_method(std::string_view name) { return named(kMethods, name); }
const LockGuardType* lock_guard_type(std::string_view name) { return named(kGuards, name); }
bool lock_type(std::string_view name) {
    const std::string n = str_lower(name);
    if (lock_guard_type(name)) return false;
    return n.find("mutex") != std::string::npos || n.find("spinlock") != std::string::npos || n == "critical_section" || n == "srwlock" || n == "mtx_t" || n == "k_sem" || n == "semaphorehandle_t" || n == "rw_semaphore" ||
           n == "pthread_rwlock_t" || n == "os_unfair_lock" || n == "counting_semaphore" || n == "binary_semaphore" || n == "qreadwritelock" || n == "rwlock_t";
}

}  // namespace blit

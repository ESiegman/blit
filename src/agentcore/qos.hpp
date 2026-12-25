#pragma once
// How soon a thread's work is wanted, told to the system's scheduler: on
// macOS a "quality of service", which decides which cores a thread may run
// on and how it fares against the thread that draws (which keeps the
// highest). Without it a worker has its maker's: the drawing thread's.
// On Linux background work alone is told apart, by the thread's nice value,
// which only goes one way: a thread lowered once is never raised again
// (without root), so it is to do nothing else after (kLoweredForGood: the
// job queue keeps threads of their own for it), and what it starts, threads
// and programs, is lowered too.
#if defined(__APPLE__)
#include <pthread/qos.h>
#elif defined(__linux__)
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include "common.hpp"

namespace blit {

// The job queue's priorities (jobqueue.hpp), each told to the scheduler as
// the worker that runs the job starts it.
enum class Priority : u8 {
    kInteractive,  // somebody is waiting for the answer as they type: a search, its preview
    kNormal,       // somebody asked for it and looks for it soon: a diff opened, a folder read
    kBackground,   // nobody is: git's marks, files watched, a design's index made again
};

#if defined(__linux__)
inline constexpr bool kLoweredForGood = true;
#else
inline constexpr bool kLoweredForGood = false;
#endif

inline void thread_priority(Priority p) {
#if defined(__APPLE__)
    pthread_set_qos_class_self_np(p == Priority::kInteractive ? QOS_CLASS_USER_INITIATED : p == Priority::kNormal ? QOS_CLASS_DEFAULT : QOS_CLASS_UTILITY, 0);
#elif defined(__linux__)
    if (p == Priority::kBackground) ::setpriority(PRIO_PROCESS, static_cast<id_t>(::syscall(SYS_gettid)), 10);  // (the thread's own, on Linux)
#else
    (void)p;
#endif
}

// The same, for a thread of its own (not one of the job queue's).
enum class Soon {
    kWaitedFor,   // somebody is waiting for the answer: colours after an edit, a search, a completion
    kBackground,  // nobody is: a measurement, a grammar being built
};

inline void thread_soon(Soon s) { thread_priority(s == Soon::kWaitedFor ? Priority::kInteractive : Priority::kBackground); }

}  // namespace blit

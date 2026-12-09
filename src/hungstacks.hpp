#pragma once
// A paused program's threads, grouped as Visual Studio's Parallel Stacks
// does (the threads that share the outer part of their stacks in one box,
// which splits where they go different ways), and its locks: each thread
// waiting in a mutex's lock, the mutex, and the thread that holds it
// (glibc's pthread_mutex_t says its owner's LWP), a cycle of waits said as
// the deadlock it is. Reading only; the debugger is asked elsewhere.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct HungFrame {
    std::string name, path;
    u32 line = 0;
    i64 id = 0;  // (the debugger's, to evaluate in)
};
struct HungThread {
    i64 id = 0, lwp = 0;
    std::string name;
    std::vector<HungFrame> frames;  // innermost first
    std::string mutex;              // the mutex it waits for ("0x7ffd..."), "" if none
    i64 owner_lwp = 0;              // its holder's, 0 if not known
};

// Where in a stack a thread waits for a mutex, and what to evaluate there:
// the frame's index, the mutex's address and its owner's LWP (glibc's).
struct HungLockAsk {
    size_t frame = 0;
    std::string address, owner;
};
std::optional<HungLockAsk> hung_lock_ask(const std::vector<HungFrame>& frames);
// Whether the stack waits in a lock at all (also where the owner cannot be read).
bool hung_waits(const std::vector<HungFrame>& frames);

struct HungBox {
    std::vector<HungFrame> frames;  // outermost first
    std::vector<i64> threads;       // the threads through it
    std::vector<HungBox> kids;      // where they part
};
// The threads' stacks merged from the outermost frame (frames alike by
// function and line).
std::vector<HungBox> hung_group(const std::vector<HungThread>& threads);

// Each cycle of threads waiting on each other's mutexes (by thread id).
std::vector<std::vector<i64>> hung_cycles(const std::vector<HungThread>& threads);

std::string hung_markdown(const std::vector<HungThread>& threads, const std::string& root);

}  // namespace blit

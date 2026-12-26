#pragma once
// Threads started so that one that runs out of stack still leaves a crash
// report: the handler (src/editor/crash.cpp) then runs on a stack of its
// own, which sigaltstack gives each thread apart, so each sets one up first.
// Every thread blit starts by std::thread or std::jthread is started here
// (.github/ci/greps.py).
#include <functional>
#include <thread>
#include <type_traits>
#include <utility>

#include "compat.hpp"

namespace blit {

// The stack for a crash on the calling thread, made if it has none (a
// sanitizer's is left), and let go as the thread ends.
void crash_stack();

template <class F, class... Args>
std::thread thread_start(F&& f, Args&&... args) {
    return std::thread(
        [f = std::decay_t<F>(std::forward<F>(f))](auto&&... with) mutable {
            crash_stack();
            std::invoke(std::move(f), std::forward<decltype(with)>(with)...);
        },
        std::forward<Args>(args)...);
}

// `f` is given the thread's stop token if it takes one, as std::jthread does.
template <class F, class... Args>
std::jthread jthread_start(F&& f, Args&&... args) {
    if constexpr (std::is_invocable_v<std::decay_t<F>, std::stop_token, std::decay_t<Args>...>)
        return std::jthread(
            [f = std::decay_t<F>(std::forward<F>(f))](std::stop_token stop, auto&&... with) mutable {
                crash_stack();
                std::invoke(std::move(f), std::move(stop), std::forward<decltype(with)>(with)...);
            },
            std::forward<Args>(args)...);
    else
        return std::jthread(
            [f = std::decay_t<F>(std::forward<F>(f))](auto&&... with) mutable requires std::is_invocable_v<std::decay_t<F>, decltype(with)...> {  // (not with a stop token: std::jthread asks)
                crash_stack();
                std::invoke(std::move(f), std::forward<decltype(with)>(with)...);
            },
            std::forward<Args>(args)...);
}

}  // namespace blit

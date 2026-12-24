#pragma once
// As much of <atomic>, <mutex> and <thread> as share.cpp uses, so that its
// debug information is small.
namespace std {
template <class T> struct atomic {
    T value;
    T load(int = 5) const;
    void store(T x, int = 5);
    T fetch_add(T x, int = 5);
};
struct mutex {
    long words[5];
    void lock();
    void unlock();
};
template <class M> struct lock_guard {
    explicit lock_guard(M& m) : held(m) { held.lock(); }
    ~lock_guard() { held.unlock(); }
    M& held;
};
struct thread {
    template <class F, class... A> explicit thread(F, A...) {}
    void join();
    long id;
};
}  // namespace std

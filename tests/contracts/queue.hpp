#pragma once
#include <mutex>
#include <vector>

#define GUARDED_BY(x) __attribute__((guarded_by(x)))
#define REQUIRES(...) __attribute__((requires_capability(__VA_ARGS__)))
#define EXCLUDES(...) __attribute__((locks_excluded(__VA_ARGS__)))

namespace app {

// A queue between threads, with Clang's annotations.
class Queue {
public:
    // Adds one at the end.
    void push(int n) EXCLUDES(mu_);
    [[nodiscard]] bool pop(int* to) EXCLUDES(mu_);
    int size() const;
    void clear();
    void refill(int count) pre(count > 0) pre(count <= kMost) post(!empty_now());

private:
    void push_locked(int n) REQUIRES(mu_);
    void grow();
    bool empty_now() const REQUIRES(mu_) { return items_.empty(); }

    static constexpr int kMost = 64;
    mutable std::mutex mu_;
    std::vector<int> items_ GUARDED_BY(mu_);
};

// The same, said in comments.
class Log {
public:
    /// Writes a line.
    /// @param text the line; must not be null
    /// @pre level >= 0
    /// @throws std::runtime_error when the disk is full
    void write(const char* text, int level);

    // Draws the last lines. Must be called from the main thread.
    void draw();

    // Not safe to call from an interrupt.
    void flush();

private:
    // Caller must hold mu_.
    void rotate();

    std::mutex mu_;
    int lines_ = 0;  // guarded by mu_
};

}  // namespace app

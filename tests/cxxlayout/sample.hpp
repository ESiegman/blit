#pragma once
// What tests/cxxlayout's two sources share: a coroutine's return type, an
// awaiter, and classes over one another. With no header of the standard
// library's, so that the objects made of them are small.
extern "C" int printf(const char*, ...);
extern "C" void* malloc(__SIZE_TYPE__);
extern "C" void free(void*);
namespace std {
template <class R, class... A> struct coroutine_traits { using promise_type = typename R::promise_type; };
template <class P = void> struct coroutine_handle;
template <> struct coroutine_handle<void> {
    void* at = nullptr;
    static coroutine_handle from_address(void* p) noexcept { coroutine_handle h; h.at = p; return h; }
    void* address() const noexcept { return at; }
    void destroy() const { __builtin_coro_destroy(at); }
};
template <class P> struct coroutine_handle : coroutine_handle<void> {
    static coroutine_handle from_address(void* p) noexcept { coroutine_handle h; h.at = p; return h; }
    static coroutine_handle from_promise(P& p) { coroutine_handle h; h.at = __builtin_coro_promise(&p, alignof(P), true); return h; }
};
struct suspend_always {
    bool await_ready() const noexcept { return false; }
    void await_suspend(coroutine_handle<>) const noexcept {}
    void await_resume() const noexcept {}
};
}  // namespace std

struct Task {
    struct promise_type {
        int last = 0;
        Task get_return_object() { return {std::coroutine_handle<promise_type>::from_promise(*this)}; }
        std::suspend_always initial_suspend() noexcept { return {}; }
        std::suspend_always final_suspend() noexcept { return {}; }
        std::suspend_always yield_value(int v) { last = v; return {}; }
        void return_void() {}
        void unhandled_exception() {}
    };
    std::coroutine_handle<promise_type> h;
};
struct Wait {
    long ticks;
    bool await_ready() const noexcept { return false; }
    void await_suspend(std::coroutine_handle<>) noexcept {}
    long await_resume() noexcept { return ticks; }
};
void use(const void*);

namespace ui {
struct Shape {
    virtual ~Shape();
    virtual double area() const = 0;
    virtual const char* name() const { return "shape"; }
    int id;
};
struct Saved {
    virtual void save();
    virtual ~Saved() {}
    long n;
};
struct Base : virtual Saved {
    virtual void two();
    int q;
};
struct Circle final : Shape, Saved {
    ~Circle() override;
    double area() const override;
    void save() override;
    virtual void spin();
    double r;
};
struct Dot : Base, Shape {
    double area() const override { return 0; }
    void save() override;
};
}  // namespace ui

Task serving(const Wait& first);
Task once(int n);
int risky(int);
int locked(int);
int caught(int);
void check(int);
int quiet(int) noexcept;

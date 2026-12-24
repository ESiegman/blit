// A stand-in for a GPU's runtime library (libamdhip64, libcudart), for the
// race checker's tests, which have no GPU: it takes the calls the compilers
// and the tests' programs make, runs no kernel, copies what is copied, and
// runs a stream's host functions on a thread of its own, after a while, as a
// real one does. `g++ -shared -fPIC -DGPU=hip -DHIDDEN=__hip gpu.cpp`, or cuda.
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

#define JOIN2(a, b) a##b
#define JOIN(a, b) JOIN2(a, b)
#define NAME(f) JOIN(GPU, f)
#define OWN(f) JOIN(HIDDEN, f)

namespace {

struct Dim3 {
    unsigned x, y, z;
};
struct Queue {
    std::mutex mu;
    std::condition_variable wake;
    std::deque<std::function<void()>> work;
    bool busy = false, over = false;
    std::thread thread{[this] {
        std::unique_lock lock(mu);
        for (;;) {
            wake.wait(lock, [&] { return over || !work.empty(); });
            if (work.empty()) return;
            const auto f = std::move(work.front());
            work.pop_front();
            busy = true;
            lock.unlock();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            f();
            lock.lock();
            busy = false;
            wake.notify_all();
        }
    }};
    void add(std::function<void()> f) {
        const std::lock_guard lock(mu);
        work.push_back(std::move(f));
        wake.notify_all();
    }
    void wait() {
        std::unique_lock lock(mu);
        wake.wait(lock, [&] { return work.empty() && !busy; });
    }
    bool idle() {
        const std::lock_guard lock(mu);
        return work.empty() && !busy;
    }
};
// (One for all: a stand-in needs no more than each stream's own order.)
Queue& queue() {
    static Queue* q = new Queue;
    return *q;
}
struct Config {
    Dim3 grid, block;
    size_t shared;
    void* stream;
};
thread_local Config g_config;
constexpr int kNotReady = 600;

}  // namespace

extern "C" {
void** OWN(RegisterFatBinary)(const void*) {
    static void* module = nullptr;
    return &module;
}
void OWN(RegisterFatBinaryEnd)(void**) {}
void OWN(UnregisterFatBinary)(void**) {}
void OWN(RegisterFunction)(void**, const void*, char*, const char*, int, void*, void*, void*, void*, int*) {}
char OWN(InitModule)(void**) { return 0; }
int OWN(PushCallConfiguration)(Dim3 grid, Dim3 block, size_t shared, void* stream) { return g_config = {grid, block, shared, stream}, 0; }
int OWN(PopCallConfiguration)(Dim3* grid, Dim3* block, size_t* shared, void** stream) {
    return *grid = g_config.grid, *block = g_config.block, *shared = g_config.shared, *stream = g_config.stream, 0;
}
int OWN(GetKernel)(void** kernel, const void* stub) { return *kernel = const_cast<void*>(stub), 0; }
int OWN(LaunchKernel)(const void*, Dim3, Dim3, void**, size_t, void*) { return queue().add([] {}), 0; }
int NAME(LaunchKernel)(const void*, Dim3, Dim3, void**, size_t, void*) { return queue().add([] {}), 0; }

int NAME(MallocManaged)(void** p, size_t n, unsigned) { return *p = std::calloc(1, n), 0; }
int NAME(HostMalloc)(void** p, size_t n, unsigned) { return *p = std::calloc(1, n), 0; }
int NAME(HostAlloc)(void** p, size_t n, unsigned) { return *p = std::calloc(1, n), 0; }
int NAME(Free)(void* p) { return queue().wait(), std::free(p), 0; }
int NAME(HostFree)(void* p) { return queue().wait(), std::free(p), 0; }
int NAME(FreeHost)(void* p) { return queue().wait(), std::free(p), 0; }

int NAME(StreamCreate)(void** s) { return *s = std::malloc(8), 0; }
int NAME(StreamDestroy)(void* s) { return std::free(s), 0; }
int NAME(StreamSynchronize)(void*) { return queue().wait(), 0; }
int NAME(StreamQuery)(void*) { return queue().idle() ? 0 : kNotReady; }
int NAME(DeviceSynchronize)() { return queue().wait(), 0; }
int NAME(EventCreate)(void** e) { return *e = std::malloc(8), 0; }
int NAME(EventRecord)(void*, void*) { return 0; }
int NAME(EventSynchronize)(void*) { return queue().wait(), 0; }
int NAME(EventQuery)(void*) { return queue().idle() ? 0 : kNotReady; }
int NAME(StreamWaitEvent)(void*, void*, unsigned) { return 0; }

int NAME(Memcpy)(void* to, const void* from, size_t n, int) { return queue().wait(), std::memcpy(to, from, n), 0; }
int NAME(MemcpyAsync)(void* to, const void* from, size_t n, int, void*) { return queue().wait(), std::memcpy(to, from, n), 0; }
int NAME(LaunchHostFunc)(void*, void (*f)(void*), void* data) { return queue().add([=] { f(data); }), 0; }
}

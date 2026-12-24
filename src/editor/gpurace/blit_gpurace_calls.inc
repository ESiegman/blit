// A GPU runtime's functions as the program calls them, put before its own by
// the linker (--wrap): included by blit_gpurace.cpp once for each runtime
// whose functions go by these names, BLIT_PREFIX what they begin with (hip,
// cuda), BLIT_HIDDEN what the compiler's own calls do (__hip, __cuda), and
// BLIT_OWN and BLIT_OWN_NOW what is put after a function's name where the
// program was compiled for a default stream of each thread's own (of one
// that returns at once, and of one that waits). What each does is the same
// in all of them; one that a runtime lacks is never called.

#define NAME(f) BLIT_JOIN(BLIT_PREFIX, f)
#define HIDDEN(f) BLIT_JOIN(BLIT_HIDDEN, f)
#define PREFIX BLIT_TEXT(BLIT_PREFIX)

// `f` put before the runtime's: `params` its parameters, `given` them passed
// on; then the body, in which real() is the runtime's own and FROM where it
// was called from.
#define WRAP(ret, f, params, ...)                                                \
    extern "C" __attribute__((weak)) ret BLIT_JOIN(__real_, f) params;           \
    extern "C" __attribute__((visibility("default"))) ret BLIT_JOIN(__wrap_, f) params; \
    extern "C" ret BLIT_JOIN(__wrap_, f) params {                                \
        using namespace blit_gpurace;                                            \
        [[maybe_unused]] void* const FROM = __builtin_return_address(0);         \
        [[maybe_unused]] constexpr const char* CALL = BLIT_TEXT(f);              \
        [[maybe_unused]] static const auto REAL = real(&BLIT_JOIN(__real_, f), BLIT_TEXT(f)); \
        __VA_ARGS__                                                              \
    }
// The same for the function and for its name with `suffix`: `OWN` whether
// it is that one. (Reports name it as the program's source does.)
#define WRAP_BOTH(ret, f, suffix, params, ...)                                   \
    WRAP(ret, NAME(f), params, [[maybe_unused]] constexpr bool OWN = false; [[maybe_unused]] constexpr const char* SAID = PREFIX #f; __VA_ARGS__) \
    WRAP(ret, BLIT_JOIN(NAME(f), suffix), params, [[maybe_unused]] constexpr bool OWN = true; [[maybe_unused]] constexpr const char* SAID = PREFIX #f; __VA_ARGS__)
// What the runtime's own function said, its insides not looked at.
#define ASK(...) [&] { const Quiet quiet; return REAL(__VA_ARGS__); }()

namespace blit_gpurace {
namespace {
namespace BLIT_JOIN(runtime_, BLIT_PREFIX) {
extern "C" __attribute__((weak)) int NAME(GetDevice)(int*);
int device() {
    int d = 0;
    static const auto f = reinterpret_cast<int (*)(int*)>(&NAME(GetDevice) ? reinterpret_cast<void*>(&NAME(GetDevice)) : ::dlsym(RTLD_DEFAULT, BLIT_TEXT(NAME(GetDevice))));
    const Quiet quiet;
    return f && f(&d) == 0 ? d : 0;
}
}  // namespace
}  // namespace
}  // namespace blit_gpurace
#define DEVICE BLIT_JOIN(runtime_, BLIT_PREFIX)::device()
#define STREAM(h) stream_of(s, h, OWN, on)

// ---- what the compiler registers before main

WRAP(void, HIDDEN(RegisterFunction), (void** module, const void* stub, char* function, const char* name, int limit, void* tid, void* bid, void* block, void* grid, int* wsize),
     REAL(module, stub, function, name, limit, tid, bid, block, grid, wsize);
     const Lock lock;
     if (name) state().names[stub] = name;)

// (A runtime's handle for a kernel's stub.)
WRAP(int, HIDDEN(GetKernel), (void** kernel, const void* stub),
     const int e = ASK(kernel, stub);
     const Lock lock;
     State& s = state();
     if (const auto at = s.names.find(stub); e == 0 && at != s.names.end()) { const std::string name = at->second; s.names[*kernel] = name; }
     return e;)

#if BLIT_JOIN(BLIT_IS_, BLIT_PREFIX) == 1
WRAP(void, HIDDEN(RegisterManagedVar), (void* module, void** pointer, void* init, const char* name, size_t size, unsigned align),
     REAL(module, pointer, init, name, size, align);
     const Lock lock;
     state().managed[name] = {pointer, size};)
#else
WRAP(void, HIDDEN(RegisterManagedVar), (void** module, void** pointer, char* device, const char* name, int ext, size_t size, int constant, int global),
     REAL(module, pointer, device, name, ext, size, constant, global);
     const Lock lock;
     state().managed[name] = {pointer, size};)
#endif

// ---- memory

WRAP(int, NAME(MallocManaged), (void** p, size_t size, unsigned flags), const Stack at = stack_from(FROM); const int e = ASK(p, size, flags); if (e == 0) { const Lock lock; made(state(), CALL, *p, size, true, at); } return e;)
WRAP(int, NAME(MallocHost), (void** p, size_t size), const Stack at = stack_from(FROM); const int e = ASK(p, size); if (e == 0) { const Lock lock; made(state(), CALL, *p, size, true, at); } return e;)
WRAP(int, NAME(HostAlloc), (void** p, size_t size, unsigned flags), const Stack at = stack_from(FROM); const int e = ASK(p, size, flags); if (e == 0) { const Lock lock; made(state(), CALL, *p, size, true, at); } return e;)
WRAP(int, NAME(HostMalloc), (void** p, size_t size, unsigned flags), const Stack at = stack_from(FROM); const int e = ASK(p, size, flags); if (e == 0) { const Lock lock; made(state(), CALL, *p, size, true, at); } return e;)
WRAP(int, NAME(HostRegister), (void* p, size_t size, unsigned flags), const Stack at = stack_from(FROM); const int e = ASK(p, size, flags); if (e == 0) { const Lock lock; made(state(), CALL, p, size, true, at); } return e;)
WRAP(int, NAME(Malloc), (void** p, size_t size), const Stack at = stack_from(FROM); const int e = ASK(p, size); if (e == 0) { const Lock lock; made(state(), CALL, *p, size, false, at); } return e;)
WRAP(int, NAME(MallocAsync), (void** p, size_t size, void* stream), const Stack at = stack_from(FROM); const int e = ASK(p, size, stream); if (e == 0) { const Lock lock; made(state(), CALL, *p, size, false, at); } return e;)
WRAP(int, NAME(MallocPitch), (void** p, size_t* pitch, size_t width, size_t height), const Stack at = stack_from(FROM); const int e = ASK(p, pitch, width, height); if (e == 0) { const Lock lock; made(state(), CALL, *p, *pitch * height, false, at); } return e;)

// (Freeing waits for the GPU; it is said before, so that what is made next
// in the same place finds the old accesses past.)
WRAP(int, NAME(Free), (void* p), { const Lock lock; gone(state(), p, true); } return ASK(p);)
WRAP(int, NAME(FreeHost), (void* p), { const Lock lock; gone(state(), p, true); } return ASK(p);)
WRAP(int, NAME(HostFree), (void* p), { const Lock lock; gone(state(), p, true); } return ASK(p);)
WRAP(int, NAME(HostUnregister), (void* p), { const Lock lock; gone(state(), p, false); } return ASK(p);)
WRAP(int, NAME(FreeAsync), (void* p, void* stream), { const Lock lock; gone(state(), p, false); } return ASK(p, stream);)

// (The address the GPU knows the CPU's pinned memory by, where it is another.)
WRAP(int, NAME(HostGetDevicePointer), (void** device, void* host, unsigned flags),
     const int e = ASK(device, host, flags);
     if (e == 0 && *device != host) {
         const Lock lock;
         State& s = state();
         if (const Block* b = block_of(s, reinterpret_cast<uintptr_t>(host)))
             s.aliases.push_back({reinterpret_cast<uintptr_t>(*device) - (reinterpret_cast<uintptr_t>(host) - b->start), b->size, b->start});
     }
     return e;)

// ---- streams, events, and the CPU waiting for them

WRAP(int, NAME(StreamCreate), (void** stream), const int on = DEVICE; const int e = ASK(stream); if (e == 0) { const Lock lock; State& s = state(); stream_made(s, *stream, true, on); } return e;)
WRAP(int, NAME(StreamCreateWithFlags), (void** stream, unsigned flags), const int on = DEVICE; const int e = ASK(stream, flags); if (e == 0) { const Lock lock; State& s = state(); stream_made(s, *stream, !(flags & 1), on); } return e;)
WRAP(int, NAME(StreamCreateWithPriority), (void** stream, unsigned flags, int priority), const int on = DEVICE; const int e = ASK(stream, flags, priority); if (e == 0) { const Lock lock; State& s = state(); stream_made(s, *stream, !(flags & 1), on); } return e;)
WRAP(int, NAME(StreamDestroy), (void* stream), { const Lock lock; stream_gone(state(), stream); } return ASK(stream);)

WRAP_BOTH(int, StreamSynchronize, BLIT_OWN, (void* stream), const int on = DEVICE; const int e = ASK(stream); const Lock lock; State& s = state(); if (e == 0) waited(s, STREAM(stream)); write_kept(s); return e;)
WRAP_BOTH(int, StreamQuery, BLIT_OWN, (void* stream), const int on = DEVICE; const int e = ASK(stream); if (e == 0) { const Lock lock; State& s = state(); waited(s, STREAM(stream)); } return e;)
WRAP(int, NAME(DeviceSynchronize), (), const int on = DEVICE; const int e = ASK(); const Lock lock; State& s = state(); if (e == 0) waited_all(s, on); write_kept(s); return e;)

WRAP_BOTH(int, EventRecord, BLIT_OWN, (void* event, void* stream), const int on = DEVICE; { const Lock lock; State& s = state(); event_recorded(s, event, STREAM(stream)); } return ASK(event, stream);)
WRAP_BOTH(int, EventRecordWithFlags, BLIT_OWN, (void* event, void* stream, unsigned flags), const int on = DEVICE; { const Lock lock; State& s = state(); event_recorded(s, event, STREAM(stream)); } return ASK(event, stream, flags);)
WRAP(int, NAME(EventSynchronize), (void* event), const int e = ASK(event); const Lock lock; State& s = state(); if (e == 0) event_waited(s, event); write_kept(s); return e;)
WRAP(int, NAME(EventQuery), (void* event), const int e = ASK(event); if (e == 0) { const Lock lock; event_waited(state(), event); } return e;)
WRAP(int, NAME(EventDestroy), (void* event), { const Lock lock; state().events.erase(event); } return ASK(event);)
WRAP_BOTH(int, StreamWaitEvent, BLIT_OWN, (void* stream, void* event, unsigned flags), const int on = DEVICE; { const Lock lock; State& s = state(); stream_waits(s, STREAM(stream), event); } return ASK(stream, event, flags);)

// ---- kernels

WRAP_BOTH(int, LaunchKernel, BLIT_OWN, (const void* stub, blit_gpurace::Dim3 grid, blit_gpurace::Dim3 block, void** args, size_t shared, void* stream),
          const Stack at = stack_from(FROM); const int on = DEVICE;
          { const Lock lock; State& s = state(); launch(s, SAID, STREAM(stream), name_of(s, stub), args, at); }
          return ASK(stub, grid, block, args, shared, stream);)
#define SAID_HIDDEN PREFIX "LaunchKernel"
WRAP(int, HIDDEN(LaunchKernel), (const void* kernel, blit_gpurace::Dim3 grid, blit_gpurace::Dim3 block, void** args, size_t shared, void* stream),
     [[maybe_unused]] constexpr bool OWN = false; const Stack at = stack_from(FROM); const int on = DEVICE;
     { const Lock lock; State& s = state(); launch(s, SAID_HIDDEN, STREAM(stream), name_of(s, kernel), args, at); }
     return ASK(kernel, grid, block, args, shared, stream);)
WRAP(int, BLIT_JOIN(HIDDEN(LaunchKernel), BLIT_OWN), (const void* kernel, blit_gpurace::Dim3 grid, blit_gpurace::Dim3 block, void** args, size_t shared, void* stream),
     [[maybe_unused]] constexpr bool OWN = true; const Stack at = stack_from(FROM); const int on = DEVICE;
     { const Lock lock; State& s = state(); launch(s, SAID_HIDDEN, STREAM(stream), name_of(s, kernel), args, at); }
     return ASK(kernel, grid, block, args, shared, stream);)
#undef SAID_HIDDEN

// (Kernels of code loaded or compiled as the program runs.)
WRAP(int, NAME(ModuleGetFunction), (void** function, void* module, const char* name),
     const int e = ASK(function, module, name); if (e == 0) { const Lock lock; state().names[*function] = name; } return e;)
WRAP(int, NAME(ModuleLaunchKernel), (void* f, unsigned gx, unsigned gy, unsigned gz, unsigned bx, unsigned by, unsigned bz, unsigned shared, void* stream, void** params, void** extra),
     [[maybe_unused]] constexpr bool OWN = false; const Stack at = stack_from(FROM); const int on = DEVICE;
     { const Lock lock; State& s = state(); if (!params) note(s, "packed", name_of(s, f)); launch(s, CALL, STREAM(stream), name_of(s, f), params, at); }
     return ASK(f, gx, gy, gz, bx, by, bz, shared, stream, params, extra);)

// (A graph's kernels are not looked into.)
WRAP_BOTH(int, GraphLaunch, BLIT_OWN, (void* graph, void* stream), const int on = DEVICE; { const Lock lock; State& s = state(); note(s, "graph", SAID); give(s, STREAM(stream), {}); } return ASK(graph, stream);)

// ---- the program's own functions, run by a stream

WRAP_BOTH(int, LaunchHostFunc, BLIT_OWN, (void* stream, void (*f)(void*), void* data),
          const int on = DEVICE; Called* c = nullptr;
          { const Lock lock; State& s = state(); c = call_given(s, STREAM(stream)); c->plain = f; c->data = data; }
          return ASK(stream, called_plain, c);)
WRAP_BOTH(int, StreamAddCallback, BLIT_OWN, (void* stream, void (*f)(void*, int, void*), void* data, unsigned flags),
          const int on = DEVICE; Called* c = nullptr;
          { const Lock lock; State& s = state(); c = call_given(s, STREAM(stream)); c->status = f; c->data = data; }
          return ASK(stream, called_status, c, flags);)

// ---- copies and fills. One that waits is said once it has: what the CPU
// did before is before it either way.

#define SIDE(p, n) Side{reinterpret_cast<uintptr_t>(p), n}
WRAP_BOTH(int, Memcpy, BLIT_OWN_NOW, (void* to, const void* from, size_t n, int kind), const Stack at = stack_from(FROM); const int on = DEVICE; const int e = ASK(to, from, n, kind);
          const Lock lock; State& s = state(); if (e == 0) copy(s, SAID, STREAM(nullptr), SIDE(to, n), 0, SIDE(from, n), 0, 1, true, at); return e;)
WRAP_BOTH(int, MemcpyAsync, BLIT_OWN, (void* to, const void* from, size_t n, int kind, void* stream), const Stack at = stack_from(FROM); const int on = DEVICE;
          { const Lock lock; State& s = state(); copy(s, SAID, STREAM(stream), SIDE(to, n), 0, SIDE(from, n), 0, 1, false, at); } return ASK(to, from, n, kind, stream);)
WRAP_BOTH(int, Memcpy2D, BLIT_OWN_NOW, (void* to, size_t to_pitch, const void* from, size_t from_pitch, size_t width, size_t height, int kind), const Stack at = stack_from(FROM); const int on = DEVICE;
          const int e = ASK(to, to_pitch, from, from_pitch, width, height, kind);
          const Lock lock; State& s = state(); if (e == 0) copy(s, SAID, STREAM(nullptr), SIDE(to, width), to_pitch, SIDE(from, width), from_pitch, height, true, at); return e;)
WRAP_BOTH(int, Memcpy2DAsync, BLIT_OWN, (void* to, size_t to_pitch, const void* from, size_t from_pitch, size_t width, size_t height, int kind, void* stream), const Stack at = stack_from(FROM); const int on = DEVICE;
          { const Lock lock; State& s = state(); copy(s, SAID, STREAM(stream), SIDE(to, width), to_pitch, SIDE(from, width), from_pitch, height, false, at); }
          return ASK(to, to_pitch, from, from_pitch, width, height, kind, stream);)
WRAP_BOTH(int, Memset, BLIT_OWN_NOW, (void* to, int value, size_t n), const Stack at = stack_from(FROM); const int on = DEVICE; const int e = ASK(to, value, n);
          const Lock lock; State& s = state(); if (e == 0) copy(s, SAID, STREAM(nullptr), SIDE(to, n), 0, {}, 0, 1, true, at); return e;)
WRAP_BOTH(int, MemsetAsync, BLIT_OWN, (void* to, int value, size_t n, void* stream), const Stack at = stack_from(FROM); const int on = DEVICE;
          { const Lock lock; State& s = state(); copy(s, SAID, STREAM(stream), SIDE(to, n), 0, {}, 0, 1, false, at); } return ASK(to, value, n, stream);)

WRAP_BOTH(int, MemcpyWithStream, BLIT_OWN, (void* to, const void* from, size_t n, int kind, void* stream), const Stack at = stack_from(FROM); const int on = DEVICE; const int e = ASK(to, from, n, kind, stream);
          const Lock lock; State& s = state(); if (e == 0) copy(s, SAID, STREAM(stream), SIDE(to, n), 0, SIDE(from, n), 0, 1, true, at); return e;)
WRAP(int, NAME(MemcpyHtoD), (void* to, const void* from, size_t n), [[maybe_unused]] constexpr bool OWN = false; const Stack at = stack_from(FROM); const int on = DEVICE; const int e = ASK(to, from, n);
     const Lock lock; State& s = state(); if (e == 0) copy(s, CALL, STREAM(nullptr), SIDE(to, n), 0, SIDE(from, n), 0, 1, true, at); return e;)
WRAP(int, NAME(MemcpyDtoH), (void* to, const void* from, size_t n), [[maybe_unused]] constexpr bool OWN = false; const Stack at = stack_from(FROM); const int on = DEVICE; const int e = ASK(to, from, n);
     const Lock lock; State& s = state(); if (e == 0) copy(s, CALL, STREAM(nullptr), SIDE(to, n), 0, SIDE(from, n), 0, 1, true, at); return e;)
WRAP(int, NAME(MemcpyHtoDAsync), (void* to, const void* from, size_t n, void* stream), [[maybe_unused]] constexpr bool OWN = false; const Stack at = stack_from(FROM); const int on = DEVICE;
     { const Lock lock; State& s = state(); copy(s, CALL, STREAM(stream), SIDE(to, n), 0, SIDE(from, n), 0, 1, false, at); } return ASK(to, from, n, stream);)
WRAP(int, NAME(MemcpyDtoHAsync), (void* to, const void* from, size_t n, void* stream), [[maybe_unused]] constexpr bool OWN = false; const Stack at = stack_from(FROM); const int on = DEVICE;
     { const Lock lock; State& s = state(); copy(s, CALL, STREAM(stream), SIDE(to, n), 0, SIDE(from, n), 0, 1, false, at); } return ASK(to, from, n, stream);)

#undef SIDE
#undef STREAM
#undef DEVICE
#undef ASK
#undef WRAP_BOTH
#undef WRAP
#undef PREFIX
#undef HIDDEN
#undef NAME

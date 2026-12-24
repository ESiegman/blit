// As much of HIP's and CUDA's headers as the race checker's test programs
// use, for the stand-in compilers (tests/gpurace/standin.py).
#include <cstddef>

#define GPU_JOIN2(a, b) a##b
#define GPU_JOIN(a, b) GPU_JOIN2(a, b)
#define GPU_API(f) GPU_JOIN(GPU, f)
#define GPU_OWN(f) GPU_JOIN(HIDDEN, f)

struct dim3 {
    unsigned x, y, z;
    dim3(unsigned x_ = 1, unsigned y_ = 1, unsigned z_ = 1) : x(x_), y(y_), z(z_) {}
};
typedef struct gpu_stream* GPU_API(Stream_t);
typedef struct gpu_event* GPU_API(Event_t);
enum GPU_API(Error_t) { GPU_API(Success) = 0, GPU_API(ErrorNotReady) = 600 };
enum GPU_API(MemcpyKind) { GPU_API(MemcpyDefault) = 4 };

extern "C" {
void** GPU_OWN(RegisterFatBinary)(const void*);
void GPU_OWN(RegisterFunction)(void**, const void*, char*, const char*, int, void*, void*, void*, void*, int*);
int GPU_OWN(PushCallConfiguration)(dim3, dim3, size_t, GPU_API(Stream_t));
int GPU_OWN(PopCallConfiguration)(dim3*, dim3*, size_t*, void**);
GPU_API(Error_t) GPU_API(LaunchKernel)(const void*, dim3, dim3, void**, size_t, GPU_API(Stream_t));
GPU_API(Error_t) GPU_API(MallocManaged)(void**, size_t, unsigned = 1);
GPU_API(Error_t) GPU_API(HostMalloc)(void**, size_t, unsigned);
GPU_API(Error_t) GPU_API(HostAlloc)(void**, size_t, unsigned);
GPU_API(Error_t) GPU_API(Free)(void*);
GPU_API(Error_t) GPU_API(HostFree)(void*);
GPU_API(Error_t) GPU_API(FreeHost)(void*);
GPU_API(Error_t) GPU_API(StreamCreate)(GPU_API(Stream_t)*);
GPU_API(Error_t) GPU_API(StreamDestroy)(GPU_API(Stream_t));
GPU_API(Error_t) GPU_API(StreamSynchronize)(GPU_API(Stream_t));
GPU_API(Error_t) GPU_API(StreamQuery)(GPU_API(Stream_t));
GPU_API(Error_t) GPU_API(StreamWaitEvent)(GPU_API(Stream_t), GPU_API(Event_t), unsigned);
GPU_API(Error_t) GPU_API(DeviceSynchronize)();
GPU_API(Error_t) GPU_API(EventCreate)(GPU_API(Event_t)*);
GPU_API(Error_t) GPU_API(EventRecord)(GPU_API(Event_t), GPU_API(Stream_t));
GPU_API(Error_t) GPU_API(EventSynchronize)(GPU_API(Event_t));
GPU_API(Error_t) GPU_API(EventQuery)(GPU_API(Event_t));
GPU_API(Error_t) GPU_API(Memcpy)(void*, const void*, size_t, GPU_API(MemcpyKind));
GPU_API(Error_t) GPU_API(MemcpyAsync)(void*, const void*, size_t, GPU_API(MemcpyKind), GPU_API(Stream_t) = nullptr);
GPU_API(Error_t) GPU_API(LaunchHostFunc)(GPU_API(Stream_t), void (*)(void*), void*);
}

// What the stand-in compiler writes a launch and a kernel with.
inline void gpu_given(dim3 grid, dim3 block, size_t shared = 0, GPU_API(Stream_t) stream = nullptr) { GPU_OWN(PushCallConfiguration)(grid, block, shared, stream); }
inline void gpu_launch(const void* kernel, void** args) {
    dim3 grid, block;
    size_t shared;
    void* stream;
    GPU_OWN(PopCallConfiguration)(&grid, &block, &shared, &stream);
    GPU_API(LaunchKernel)(kernel, grid, block, args, shared, static_cast<GPU_API(Stream_t)>(stream));
}
struct gpu_kernel {
    gpu_kernel(const void* kernel, const char* name) { GPU_OWN(RegisterFunction)(GPU_OWN(RegisterFatBinary)(nullptr), kernel, const_cast<char*>(name), name, -1, nullptr, nullptr, nullptr, nullptr, nullptr); }
};

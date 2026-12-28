// A HIP graph: a copy in, two kernels at once, one after both, a copy out. Prints graph.dot.
#include <hip/hip_runtime.h>

#include <cstdio>
#include <cstdlib>
#include <vector>

#define CHECK(call)                                                                  \
    do {                                                                             \
        const hipError_t e = (call);                                                 \
        if (e != hipSuccess) {                                                       \
            std::fprintf(stderr, "%s: %s\n", #call, hipGetErrorString(e));           \
            std::exit(1);                                                            \
        }                                                                            \
    } while (0)

__global__ void scale(const float* in, float* out, float by, int n) {
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i < n) out[i] = in[i] * by;
}
__global__ void add(const float* a, const float* b, float* out, int n) {
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i < n) out[i] = a[i] + b[i];
}

int main() {
    int n = 4096;
    std::vector<float> host(n, 1.0f), result(n);
    float *in, *left, *right, *out;
    for (float** p : {&in, &left, &right, &out}) CHECK(hipMalloc(p, n * sizeof(float)));
    hipGraph_t graph;
    CHECK(hipGraphCreate(&graph, 0));
    hipGraphNode_t up, l, r, sum, down;
    CHECK(hipGraphAddMemcpyNode1D(&up, graph, nullptr, 0, in, host.data(), n * sizeof(float), hipMemcpyHostToDevice));
    auto kernel = [&](hipGraphNode_t* node, std::vector<hipGraphNode_t> after, void* f, void** args) {
        hipKernelNodeParams k{};
        k.func = f;
        k.gridDim = dim3(n / 64);
        k.blockDim = dim3(64);
        k.kernelParams = args;
        CHECK(hipGraphAddKernelNode(node, graph, after.data(), after.size(), &k));
    };
    float two = 2.0f, three = 3.0f;
    void* la[] = {&in, &left, &two, &n};
    void* ra[] = {&in, &right, &three, &n};
    void* sa[] = {&left, &right, &out, &n};
    kernel(&l, {up}, reinterpret_cast<void*>(scale), la);
    kernel(&r, {up}, reinterpret_cast<void*>(scale), ra);
    kernel(&sum, {l, r}, reinterpret_cast<void*>(add), sa);
    CHECK(hipGraphAddMemcpyNode1D(&down, graph, &sum, 1, result.data(), out, n * sizeof(float), hipMemcpyDeviceToHost));
    CHECK(hipGraphDebugDotPrint(graph, "graph.dot", hipGraphDebugDotFlagsVerbose));
    CHECK(hipGraphDebugDotPrint(graph, "graph-plain.dot", 0));
    hipGraphExec_t exec;
    CHECK(hipGraphInstantiate(&exec, graph, nullptr, nullptr, 0));
    hipStream_t stream;
    CHECK(hipStreamCreate(&stream));
    CHECK(hipGraphLaunch(exec, stream));
    CHECK(hipStreamSynchronize(stream));
    std::printf("result %g (5 is right)\n", result[0]);
    return result[0] != 5.0f;
}

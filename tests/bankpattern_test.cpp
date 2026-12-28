// A GPU memory access worked out from its index (bankpattern.hpp), against
// counts taken on real GPUs:
// - AMD: the patterns of Omniprobe's own hardware check
//   (tests/lds_bank_check.py, MIT), whose figures equal SQ_LDS_BANK_CONFLICT
//   on an MI210 (CDNA 2) and an MI350X (CDNA 4), per wave;
// - AMD's CDNA 5: what the bank model of its rocjitsu, timed on a gfx1250,
//   gives for the same accesses (ROCm/rocm-systems, pull request 18383);
// - NVIDIA: the wavefronts Nsight Compute counts for a row of 32 ints,
//   floats' worth of 4, 8 and 16 bytes (NVIDIA's forum, "Problem about bank
//   conflict test").
// And the access as it is found in code of each GPU language.
#include <cstdio>
#include <string>

#include "bankpattern.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void has(const std::string& what, const std::string& got, const std::string& want) {
    if (got.find(want) != std::string::npos) return;
    std::printf("FAIL: %s\n    expected %s\n    in       %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static BankCost cost(const std::string& line) {
    AccessAsk q;
    BankCost c;
    if (read_access_ask(line, &q, &c.why)) c = access_cost(q);
    if (!c.why.empty()) std::printf("FAIL: %s: %s\n", line.c_str(), c.why.c_str()), ++failed;
    return c;
}
static std::string conflicts(const std::string& line) { return std::to_string(cost(line).conflicts); }
static std::string lines(const std::string& line) {
    const BankCost c = cost(line);
    return std::to_string(c.used) + "/" + std::to_string(c.needed) + " " + std::to_string(c.sectors) + "/" + std::to_string(c.sectors_needed);
}
static std::string refused(const std::string& line) {
    AccessAsk q;
    std::string why;
    return read_access_ask(line, &q, &why) ? access_cost(q).why : why;
}
// The access where `|` stands in the code.
static std::string found(std::string code, const char* gpu = "nvidia") {
    const size_t at = code.find('|');
    code.erase(at, 1);
    return access_at(code, at, gpu);
}

int main() {
    // ---- AMD, as measured: CDNA 2's read and write (an MI300X's, CDNA 3, are the same), CDNA 4's read and write
    struct {
        const char* type;
        const char* index;
        int want[4];
    } const kMeasured[] = {
        {"float", "x", {0, 0, 0, 0}},
        {"float", "2 * x", {2, 2, 2, 2}},
        {"float", "x % 32 + 64 * (x / 32)", {0, 0, 0, 0}},
        {"float", "32 * x", {62, 62, 62, 62}},
        {"float", "64 * x", {62, 62, 62, 62}},
        {"float", "33 * x", {0, 0, 0, 0}},
        {"float", "0", {0, 0, 0, 0}},
        {"float", "x + (x >> 4)", {2, 2, 2, 2}},
        {"float", "x + (x >> 5)", {0, 0, 0, 0}},
        {"double", "x", {0, 0, 0, 0}},
        {"double", "2 * x", {4, 4, 2, 4}},
        {"double", "x % 16 + 32 * (x / 16)", {0, 0, 2, 0}},
        {"double", "x % 32 + 32 * (x / 32)", {0, 0, 0, 0}},
        {"double", "16 * x", {60, 60, 30, 60}},
        {"double", "17 * x", {0, 0, 0, 0}},
        {"float4", "x", {0, 0, 0, 0}},
        {"float4", "8 * x", {56, 56, 28, 56}},
        {"float4", "8 * (x / 4) + 4 * ((x / 16) % 2) + (x % 4)", {0, 8, 0, 8}},
    };
    for (const auto& m : kMeasured) {
        const std::string access = std::string(" shared ") + m.type + "[" + m.index + "] block=64 ";
        check("gfx90a reads" + access, conflicts("gfx90a" + access + "read"), std::to_string(m.want[0]));
        check("gfx90a writes" + access, conflicts("gfx90a" + access + "write"), std::to_string(m.want[1]));
        check("gfx942 reads" + access, conflicts("gfx942" + access + "read"), std::to_string(m.want[0]));
        check("gfx942 writes" + access, conflicts("gfx942" + access + "write"), std::to_string(m.want[1]));
        check("gfx950 reads" + access, conflicts("gfx950" + access + "read"), std::to_string(m.want[2]));
        check("gfx950 writes" + access, conflicts("gfx950" + access + "write"), std::to_string(m.want[3]));
    }
    // An atomic takes the lanes of one address in turn; a compare and swap has half the banks.
    check("atomics side by side", conflicts("cdna3 shared uint[x] block=64 atomic"), "0");
    check("atomics on one address", conflicts("cdna3 shared uint[0] block=64 atomic"), "62");
    check("atomics on one address, 8 bytes", conflicts("cdna3 shared ulong[0] block=64 atomic"), "60");
    check("compare and swap in one bank", conflicts("cdna3 shared uint[16 * x] block=64 swap"), "60");

    // ---- CDNA 5: waves of 32, 64 banks, fewer lanes a pass the less an address is aligned
    struct {
        const char* access;
        const char* want;  // (conflicts, and the passes there are with none)
    } const kCdna5[] = {
        {"float[x] block=32 read", "0 1"},        {"float[2 * x] block=32 read", "0 1"},     {"float[4 * x] block=32 read", "1 1"},      {"float[32 * x] block=32 write", "15 1"},
        {"float[64 * x] block=64 read", "62 2"},  {"char[x * 256] block=32 read", "31 1"},   {"double[x] block=32 read", "0 1"},         {"double[8 * x] block=32 read", "7 1"},
        {"double[x] block=32 base=4 read", "0 2"}, {"float4[x] block=32 read", "0 2"},       {"float4[16 * x] block=32 write", "30 2"},  {"float4[x] block=32 base=4 read", "0 4"},
        {"12[x] block=32 read", "0 3"},           {"12[x] block=32 write", "0 4"},           {"12[64 * x] block=32 read", "30 2"},       {"uint[64 * x] block=32 atomic", "31 1"},
        {"float[64 * x] block=32 atomic", "30 2"}, {"ulong[32 * x] block=32 atomic", "30 2"}, {"uint[64 * x] block=32 swap", "30 2"},     {"float[x] block=32 base=2 read", "0 4"},
    };
    for (const auto& m : kCdna5) {
        const BankCost c = cost(std::string("gfx1250 shared ") + m.access);
        check(std::string("gfx1250 ") + m.access, std::to_string(c.conflicts) + " " + std::to_string(c.least), m.want);
    }
    check("pairs of halves are not served by banks", refused("gfx1250 shared half2[x] atomic"), "how many passes AMD CDNA 5's LDS takes for atomics on 16-bit floats is not worked out: it does not go by banks");
    // Which rules an architecture has, and one nobody has measured.
    const auto rules = [](const char* arch) { const GpuBanks* const g = gpu_banks_of(arch); return std::string(g ? g->name : "none"); };
    check("an architecture's rules", rules("gfx900") + " " + rules("gfx702") + " " + rules("gfx908:sramecc+") + " " + rules("GFX950") + " " + rules("gfx1036") + " " + rules("gfx12-generic") + " " + rules("gfx1250-strict") + " " + rules("mi455x") + " " + rules("mi325x") + " " + rules("mi25") + " " + rules("gfx1310") + " " + rules("gfx1299"),
          "gcn gcn16 cdna3 cdna4 rdna rdna cdna5 cdna5 cdna3 gcn none none");
    check("banks not measured", refused("gfx1251 shared float[x]"), "how AMD GFX12.5's LDS serves its lanes is not published");
    check("its cache lines are known", lines("gfx1251 global float[x * 32] block=32"), "32/1 32/1");
    check("nothing known", refused("gfx1310 global float[x]"), "how gfx1310 serves its lanes' memory accesses is not published");

    // ---- NVIDIA, as measured: 32, 32 and 32 wavefronts where 1, 2 and 4 are needed
    struct {
        const char* type;
        int stride;
        const char* want;
    } const kNvidia[] = {{"int", 32, "32 1"}, {"long", 16, "32 2"}, {"int4", 8, "32 4"}, {"int", 1, "1 1"}, {"int4", 1, "4 4"}};
    for (const auto& m : kNvidia) {
        const BankCost c = cost(std::string("nvidia shared ") + m.type + "[threadIdx.x * " + std::to_string(m.stride) + "] block=32");
        check(std::string("NVIDIA's wavefronts, ") + m.type + " by " + std::to_string(m.stride), std::to_string(c.passes) + " " + std::to_string(c.least), m.want);
    }
    // A bank per lane whatever the odd stride; half the banks for a stride of 2, a quarter for 4.
    check("a stride of 2", conflicts("nvidia shared float[x * 2] block=32"), "1");
    check("a stride of 4", conflicts("nvidia shared float[x * 4] block=32"), "3");
    check("a stride of 7", conflicts("nvidia shared float[x * 7] block=32"), "0");
    check("every warp counts", conflicts("nvidia shared float[x * 32] block=256"), "248");
    // Intel's guide: 16 ints apart all lie in one bank, 17 apart in one each.
    check("Intel, 16 apart", conflicts("intel shared int[x * 16] block=16"), "15");
    check("Intel, 17 apart", conflicts("intel shared int[x * 17] block=16"), "0");
    // A transposed tile: rows of 32 read down their columns.
    check("a tile by columns", conflicts("nvidia shared float[y + x * 32] block=32,32"), "992");
    check("a tile by rows", conflicts("nvidia shared float[x + y * 32] block=32,32"), "0");

    // ---- global memory: cache lines and sectors a block touches / needs
    check("floats side by side", lines("nvidia global float[x] block=32"), "1/1 4/4");
    check("floats a row apart", lines("nvidia global float[x * N] block=32 N=1024"), "32/1 32/4");
    check("one field of a struct of four", lines("nvidia global float[x * 4 + 1] block=32"), "4/1 16/4");
    check("every lane the same", lines("nvidia global float[7] block=32"), "1/1 1/1");
    check("an array that starts inside a line", lines("nvidia global float[x] block=32 base=64"), "2/1 4/4");
    check("AMD's wave of 64", lines("gfx942 global float[x] block=64"), "2/2 2/2");

    // ---- what is typed, and said back
    AccessAsk q;
    std::string why;
    if (!read_access_ask("gfx942:xnack- lds float4[get_local_id(0) + get_local_id(1) * W] block=16,16 write W=16 base=16", &q, &why)) check("the typed access", why, "");
    check("the typed access, said back", access_ask_text(q), "gfx942:xnack- shared float4[x + y * W] block=16,16 base=16 write W=16");
    check("a block's third size", (read_access_ask("nvidia shared int[z] block=4,4,4", &q, &why), access_ask_text(q)), "nvidia shared int[z] block=4,4,4 read");
    check("a name with no value", refused("nvidia shared int[x * N]"), "give N a value too: N=1024 (the thread's place in its block is x, y and z)");
    check("a value left open", refused("nvidia shared int[x * N] N=?"), "give N a value: the code at the cursor does not say it");
    check("no such GPU", refused("vax shared int[x]"), "no GPU called \"vax\" is known: nvidia, cdna3, cdna4, cdna5, rdna, intel, gcn, gcn16, gfx12.5, or an architecture's name (gfx942)");
    check("an index read from memory", refused("nvidia shared int[order[x]]"), "an index that is itself read from memory is not known before the program runs");
    check("a type of its own", refused("nvidia shared Cell[x]"), "how large a Cell is is not known: write its bytes in its place (12[...])");
    check("atomics nobody measured", refused("nvidia shared int[x] atomic"), "how NVIDIA's shared memory serves atomics of 4 bytes is not published");
    check("too many threads", refused("nvidia shared int[x] block=65536,64"), "a block of at most 65536 threads is worked out");
    check("too many bytes a lane", refused("nvidia shared 64[x]"), "an access of 64 bytes a lane is made of several: work out one of them");
    check("a division by zero", refused("nvidia shared int[7 / x]").empty() ? "none" : "said", "said");
    check("no brackets", refused("nvidia shared int"), "as: nvidia shared float[x * 32] block=256");
    has("negative places are banks too", conflicts("nvidia shared int[0 - x * 32] block=32"), "31");

    // ---- the page
    read_access_ask("nvidia shared float[x * 32] block=256", &q, &why);
    const std::string page = access_text(q);
    has("the page: the count", page, "Bank conflicts: 248 passes more than the 8 needed in the block's 8 warps, 31 in each.\n");
    has("the page: the stride", page, "Stride: each lane is 32 elements (128 bytes) after the one before it.\n");
    has("the page: the banks", page, "Banks: 1 of 32 used by the worst warp.");
    has("the page: padding", page, "one element of padding after every 32 (i + i / 32): no conflicts\n");
    has("the page: a longer row", page, "a stride of 33: rows one element longer: no conflicts\n");
    has("the page: other strides", page, "  stride       0    1    2    3    4    7    8   16   17   31   32   33   64\n  conflicts    0    0    1    0    3    0    7   15    0    0   31    0   31\n");
    read_access_ask("nvidia global float[y + x * 1024] block=32,32", &q, &why);
    has("the page: global memory", access_text(q), "Not coalesced: 1,024 cache lines of 128 bytes in the block's 32 warps where 32 would do (32 times); 1024 sectors of 32 bytes where 128 would do.\n");
    has("the page: turned round", access_text(q), "x and y the other way round: float[x + y * 1024]: 32 cache lines\n");
    read_access_ask("cdna3 shared float[x] block=64", &q, &why);
    has("the page: none", access_text(q), "No bank conflicts: each wavefront of 64 is served in 2 passes, the least there is.\n");

    // ---- from the code at the cursor
    check("CUDA", found(R"(
#define TILE 32
__global__ void k(const float* in, float* out, int n) {
    __shared__ float tile[TILE][TILE];  // [not] this
    const int row = threadIdx.y, col = threadIdx.x;
    tile[row][col] = in[n * row + col];
    __syncthreads();
    out[row] = tile[c|ol][row];
})"),
          "nvidia shared float[x * 32 + y] block=256 read");
    check("CUDA: what is written", found(R"(
__global__ void k(const float* in, int n) {
    __shared__ float4 tile[256];
    ti|le[threadIdx.x] = f(in[n * threadIdx.x]);
})"),
          "nvidia shared float4[x] block=256 write");
    check("CUDA: global, by a name the code does not set", found(R"(
__global__ void k(const double* in, int n) {
    double v = in[n * thre|adIdx.x + (int)blockDim.x];
})"),
          "nvidia global double[n * x + dx] block=256 read n=?");
    check("HIP: an atomic on a shared bin, a loop's first round", found(R"(
void k() {
    __shared__ unsigned int bins[256];
    for (int i = 4; i < 8; ++i) atomicAdd(&bi|ns[threadIdx.x * 16 + i], 1u);
})", "gfx942"),
          "gfx942 shared int[x * 16 + i] block=256 atomic i=4");
    check("OpenCL", found(R"(
__kernel __attribute__((reqd_work_group_size(16, 16, 1)))
void k(__global const float* in, __local float* tmp) {
    const size_t me = get_local_id(1);
    tmp[me + get_local_size(1) * get_loc|al_id(0)] = 0;
})", "intel"),
          "intel shared float[y + dy * x] block=16,16 write");
    check("GLSL", found(R"(
layout(local_size_x = 8, local_size_y = 4) in;
shared vec4 cells[32];
void main() { cells[gl_LocalInvocationID.x * |4 + gl_LocalInvocationID.y] = vec4(0); }
)"),
          "nvidia shared vec4[x * 4 + y] block=8,4 write");
    check("HLSL", found(R"(
groupshared uint cells[64];
[numthreads(8, 8, 1)]
void main(uint3 id : SV_GroupThreadID, uint at : SV_GroupIndex) { InterlockedAdd(cells[id.y * 8 +| id.x], 1); }
)", "rdna"),
          "rdna shared uint[y * 8 + x] block=8,8 atomic");
    check("Metal", found(R"(
kernel void k(device const float* in [[buffer(0)]], threadgroup float* t [[threadgroup(0)]], uint2 p [[thread_position_in_threadgroup]]) {
    t[p.y * 16 +| p.x] = 0;
})"),
          "nvidia shared float[y * 16 + x] block=256 write");
    check("SYCL: its last dimension runs fastest", found(R"(
sycl::local_accessor<double, 1> tmp(256, h);
h.parallel_for(r, [=](sycl::nd_item<2> it) { tmp[it.get_local_id(0) * 16 + it.get_lo|cal_id(1)] = 0; });
)", "intel"),
          "intel shared double[y * 16 + x] block=256 write");
    check("a comment holds no access", found("// a[|x]\n"), "");
    check("nor does a declaration", found("__shared__ float t[3|2];\n"), "");
    // What was found can be worked out once its names have values.
    check("found and worked out", conflicts(found("void k() {\n __shared__ int t[1024];\n f(t[thread|Idx.x * 32]);\n}")), "248");

    if (!failed) std::printf("bankpattern: all right\n");
    return failed != 0;
}

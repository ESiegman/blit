// Batch 10's GPU pieces without a GPU: two arrays compared with a
// tolerance (arraycmp.hpp), a Triton kernel's metadata and assembly read
// (triton.hpp), a kernel tuning sweep's run read (gpukit.hpp's
// sweep_kernels_read), and rocprofv3's CSV of two ranks as one trace
// (tracereaders.hpp's read_rocprof_csv), and what each instruction family
// does (gpukit.hpp's insn_doc_table). The CSV and Triton texts are
// written in the shape rocprofv3 (ROCm 7) and Triton 3 write them.
#include <cmath>
#include <cstdio>
#include <string>

#include "arraycmp.hpp"
#include "gpukit.hpp"
#include "tracereaders.hpp"
#include "triton.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    // ---- arrays
    NumArray a, b;
    std::string why;
    std::vector<float> fa(12), fb(12);
    for (int i = 0; i < 12; ++i) fa[i] = fb[i] = static_cast<float>(i) * 0.5f;
    fa[7] = std::nextafter(fb[7], 100.0f);  // one ULP
    fa[10] = fb[10] + 0.25f;                // far
    fa[3] = NAN;
    if (!array_read("a.npy", npy_f32({3, 4}, fa), "", &a, &why)) std::printf("FAIL: a.npy: %s\n", why.c_str()), ++failed;
    if (!array_read("b.npy", npy_f32({3, 4}, fb), "", &b, &why)) std::printf("FAIL: b.npy: %s\n", why.c_str()), ++failed;
    check("npy read: its type and shape", a.what, "npy <f4 (3, 4)");
    ArrayTolerance tol;
    ArrayDiff d;
    array_compare(a, b, tol, &d, &why);
    check("allclose's defaults: the far one and the NaN differ (one ULP does not)", std::to_string(d.differ) + " " + std::to_string(d.nan_only_one), "2 1");
    check("the worst first: the NaN, then [2, 2]", d.worst.size() == 2 ? array_index(a.shape, d.worst[0]) + " " + array_index(a.shape, d.worst[1]) : "?", "[0, 3] [2, 2]");
    check("the largest absolute difference and where", std::to_string(d.max_abs) + " " + array_index(a.shape, d.at_abs), "0.25 [2, 2]");
    if (!read_tolerance("ulp=0", &tol, &why)) std::printf("FAIL: ulp=0: %s\n", why.c_str()), ++failed;
    array_compare(a, b, tol, &d, &why);
    check("within 0 ULPs: the one ULP differs too", std::to_string(d.differ), "3");
    if (read_tolerance("tol=3", &tol, &why)) std::printf("FAIL: tol=3 taken\n"), ++failed;
    NumArray t;
    if (!array_read("ref.csv", "x,y\n1,2\n3,4.5\n", "", &t, &why)) std::printf("FAIL: csv: %s\n", why.c_str()), ++failed;
    check("text: a header skipped, rows and columns", t.what + " " + std::to_string(t.v[3]), "text (2, 2) 4.5");
    NumArray r;
    const double raw[2] = {1.5, -2};
    if (!array_read("x.f64", std::string(reinterpret_cast<const char*>(raw), sizeof raw), "", &r, &why)) std::printf("FAIL: raw: %s\n", why.c_str()), ++failed;
    check("raw f64", r.what + " " + std::to_string(r.v[1]), "raw f8 (2,) -2");
    ArrayDiff bad;
    if (array_compare(a, t, ArrayTolerance{}, &bad, &why)) std::printf("FAIL: different counts compared\n"), ++failed;
    a.v[3] = 1.5, a.v[10] = b.v[10];
    ArrayDiff same;
    array_compare(a, b, ArrayTolerance{}, &same, &why);
    const std::string md = array_compare_markdown("a.npy", a, "b.npy", b, ArrayTolerance{}, same);
    check("the report: all agree", md.find("**All 12 values agree.**") != std::string::npos ? "yes" : md, "yes");

    // ---- Triton
    const std::string json = R"({"hash": "ab12", "target": {"backend": "hip", "arch": "gfx942", "warp_size": 64}, "num_warps": 4, "num_ctas": 1, "num_stages": 2, "shared": 0, "name": "add_kernel"})";
    const std::string amdgcn = "\t.amdgcn_target \"amdgcn-amd-amdhsa--gfx942\"\n\t.text\n\t.globl\tadd_kernel\n\t.file\t1 \"/home/u/proj\" \"add.py\"\nadd_kernel:\n\t.loc\t1 28 0\n\ts_load_dwordx4 s[0:3], s[0:1], 0x0\n";
    TritonKernel k;
    if (!triton_read_kernel(json, amdgcn, &k)) std::printf("FAIL: the Triton kernel not read\n"), ++failed;
    k.assembly = "/c/ab12/add_kernel.amdgcn";
    check("Triton: name, arch, its Python and line, warps", triton_label(k) + " | " + k.source, "add_kernel \xC2\xB7 gfx942 \xC2\xB7 add.py:28 \xC2\xB7 4 warps | /home/u/proj/add.py");
    TritonKernel g;
    if (triton_read_kernel(R"({"child_paths": {}})", "", &g)) std::printf("FAIL: a group file taken for a kernel\n"), ++failed;

    // ---- a kernel tuning sweep's run
    const std::string out = std::string("rate 12.5\n") + kSweepKernelsMark + "\n"
                            "\"Kind\",\"Agent_Id\",\"Queue_Id\",\"Stream_Id\",\"Thread_Id\",\"Dispatch_Id\",\"Kernel_Id\",\"Kernel_Name\",\"Correlation_Id\",\"Start_Timestamp\",\"End_Timestamp\",\"LDS_Block_Size\",\"Scratch_Size\",\"VGPR_Count\",\"Accum_VGPR_Count\",\"SGPR_Count\",\"Workgroup_Size_X\",\"Workgroup_Size_Y\",\"Workgroup_Size_Z\",\"Grid_Size_X\",\"Grid_Size_Y\",\"Grid_Size_Z\"\n"
                            "\"KERNEL_DISPATCH\",\"Agent 4\",\"1\",\"0\",\"9\",\"1\",\"3\",\"tiny(int*)\",\"1\",\"1000\",\"2000\",\"0\",\"0\",\"8\",\"0\",\"16\",\"64\",\"1\",\"1\",\"64\",\"1\",\"1\"\n"
                            "\"KERNEL_DISPATCH\",\"Agent 4\",\"1\",\"0\",\"9\",\"2\",\"4\",\"void gemm<128>(float*)\",\"2\",\"3000\",\"2003000\",\"16384\",\"0\",\"128\",\"0\",\"32\",\"256\",\"1\",\"1\",\"8192\",\"1\",\"1\"\n"
                            "\"KERNEL_DISPATCH\",\"Agent 4\",\"1\",\"0\",\"9\",\"3\",\"4\",\"void gemm<128>(float*)\",\"3\",\"2003000\",\"4003000\",\"16384\",\"0\",\"128\",\"0\",\"32\",\"256\",\"1\",\"1\",\"8192\",\"1\",\"1\"\n";
    SweepKernel sk;
    const std::string said = sweep_kernels_read(out, gpu_arch("gfx942"), &sk);
    check("the program's own output, apart", said, "rate 12.5\n");
    check("the busiest kernel: dispatches, GPU time, registers, LDS, group", sk.name + " " + std::to_string(sk.dispatches) + " " + std::to_string(sk.gpu_ms) + " " + std::to_string(sk.vgprs) + " " + std::to_string(sk.sgprs) + " " + std::to_string(sk.lds) + " " + std::to_string(sk.group), "void gemm<128>(float*) 2 4 128 32 16384 256");
    check("its occupancy on gfx942: 512 VGPRs a lane over 128", sk.occupancy, "4 waves/SIMD (VGPRs)");
    Sweep sw;
    read_sweep("B=1,2 : ./b {B}", &sw, &why);
    SweepRow row;
    row.point = {"1"}, row.seconds = 1, row.kernel = sk;
    const std::string csv = sweep_csv(sw, {row}, false, true);
    check("the sweep's CSV with the kernels' columns", csv.substr(0, csv.find('\n')), "B,seconds,kernel,dispatches,gpu_ms,vgprs,agprs,sgprs,lds,scratch,workgroup,occupancy,status");

    // ---- rocprofv3's CSV, two ranks
    auto hip = [](int pid) {
        return std::string("\"Domain\",\"Function\",\"Process_Id\",\"Thread_Id\",\"Correlation_Id\",\"Start_Timestamp\",\"End_Timestamp\"\n\"HIP_RUNTIME_API\",\"hipMalloc\",\"") + std::to_string(pid) + "\",\"" + std::to_string(pid) + "\",\"1\",\"100\",\"200\"\n";
    };
    auto rccl = [](int pid) { return std::string("\"Domain\",\"Function\",\"Process_Id\",\"Thread_Id\",\"Correlation_Id\",\"Start_Timestamp\",\"End_Timestamp\"\n\"RCCL_API\",\"ncclAllReduce\",\"") + std::to_string(pid) + "\",\"" + std::to_string(pid) + "\",\"2\",\"300\",\"900\"\n"; };
    const std::string mem = "\"Kind\",\"Operation\",\"Agent_Id\",\"Allocation_Size\",\"Address\",\"Correlation_Id\",\"Start_Timestamp\",\"End_Timestamp\"\n\"MEMORY_ALLOCATION\",\"MEMORY_ALLOCATION_ALLOCATE\",\"Agent 2\",\"2097152\",\"0x7f00\",\"1\",\"150\",\"160\"\n";
    TraceIndex ix;
    TraceAbout about;
    if (!read_rocprof_csv({{"/r/n/11/11_hip_api_trace.csv", hip(11)}, {"/r/n/11/11_rccl_api_trace.csv", rccl(11)}, {"/r/n/12/12_rccl_api_trace.csv", rccl(12)}, {"/r/n/12/12_memory_allocation_trace.csv", mem}, {"/r/n/12/12_hip_api_trace.csv", hip(12)}}, &ix, &about, &why))
        std::printf("FAIL: the CSV not read: %s\n", why.c_str()), ++failed;
    std::string tracks;
    for (const TraceTrack& tr : ix.tracks()) tracks += (tracks.empty() ? "" : ", ") + tr.name;
    check("tracks: the collectives first, each rank's, its threads and memory", tracks, "RCCL collectives, Process 11, Process 12, Thread 11, Process 11, Thread 12, Process 12, GPU 2 memory in use (MiB)");
    check("counts", std::to_string(about.api) + " API, " + about.program, "4 API, 2 processes");
    check("what was never freed, and what allocated it", about.memory.find("| `0x7f00` | 2.0 MiB | 2 | `hipMalloc` | 1 |") != std::string::npos ? "yes" : about.memory, "yes");

    // ---- what an instruction does: insn_doc_table's families, each found by
    // its own name (none hidden behind another's, none empty)
    {
        const std::string table = insn_doc_table();
        size_t families = 0, unfound = 0;
        for (size_t at = 0; at < table.size();) {
            const size_t nl = table.find('\n', at), tab = table.find('\t', at);
            const std::string prefix = table.substr(at, tab - at), text = table.substr(tab + 1, nl - tab - 1);
            ++families;
            if (text.empty() || insn_doc(prefix) != text) std::printf("FAIL: the family %s not found by its name: [%s]\n", prefix.c_str(), insn_doc(prefix).c_str()), ++unfound;
            at = nl + 1;
        }
        failed += static_cast<int>(unfound);
        check("insn_doc_table: families", families > 20 ? "many" : std::to_string(families), "many");
        check("insn_doc: an encoding's note after its family's", insn_doc("v_mov_b32_dpp").ends_with("without LDS.)") ? "yes" : insn_doc("v_mov_b32_dpp"), "yes");
    }

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("all passed\n");
    return failed ? 1 : 0;
}

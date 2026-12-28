// Batch 10's GPU pieces without a GPU: two arrays compared with a
// tolerance (arraycmp.hpp), a kernel tuning sweep's run read (gpukit.hpp's
// sweep_kernels_read), and rocprofv3's CSV of two ranks as one trace
// (tracereaders.hpp's read_rocprof_csv), and what each instruction family
// does (gpukit.hpp's insn_doc_table). The CSV texts are written in the
// shape rocprofv3 (ROCm 7) writes them.
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

#include "arraycmp.hpp"
#include "gpukit.hpp"
#include "gpuplace.hpp"
#include "isa.hpp"
#include "npy.hpp"
#include "remarks.hpp"
#include "strutil.hpp"
#include "tracereaders.hpp"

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
    if (!array_read("a.npy", npy_write({3, 4}, fa), "", &a, &why)) std::printf("FAIL: a.npy: %s\n", why.c_str()), ++failed;
    if (!array_read("b.npy", npy_write({3, 4}, fb), "", &b, &why)) std::printf("FAIL: b.npy: %s\n", why.c_str()), ++failed;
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
    // A byte order mark is no header: the first row counts.
    if (!array_read("excel.csv", "\xEF\xBB\xBF" "1,2\n3,4\n", "", &t, &why)) std::printf("FAIL: csv: %s\n", why.c_str()), ++failed;
    check("text with a byte order mark: every row", t.what + " " + std::to_string(t.v[0]), "text (2, 2) 1");
    {
        NumArray p, q;
        const double x[4] = {1, 0.0, -1e300, 5e-324}, y[4] = {std::nextafter(1.0, 2.0), -0.0, std::nextafter(-1e300, 0.0), -5e-324};
        (void)array_read("p.f64", std::string(reinterpret_cast<const char*>(x), sizeof x), "", &p, &why);
        (void)array_read("q.f64", std::string(reinterpret_cast<const char*>(y), sizeof y), "", &q, &why);
        ArrayDiff u;
        array_compare(p, q, ArrayTolerance{0, 0, 0}, &u, &why);
        check("float64's ULPs, exact: one each, the zeros none, two around zero", std::to_string(u.differ) + " " + std::to_string(u.max_ulp), "3 2");
        p.v = {-std::numeric_limits<double>::infinity()}, q.v = {std::numeric_limits<double>::infinity()};
        array_compare(p, q, ArrayTolerance{0, 0, 0}, &u, &why);
        check("the furthest apart", std::to_string(u.max_ulp), "18437736874454810624");
    }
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

    {
        // Two arrays apart everywhere: the worst twenty of them all, alike ones in their order.
        NumArray p, q;
        p.shape = q.shape = {5000};
        p.v.assign(5000, 0), q.v.assign(5000, 1);
        for (int i = 0; i < 18; ++i) p.v[static_cast<size_t>(4000 - 100 * i)] = -1 - i;
        p.v[4999] = NAN;
        ArrayDiff u;
        array_compare(p, q, ArrayTolerance{0, 0, 0}, &u, &why);
        std::string at;
        for (const u64 i : u.worst) at += (at.empty() ? "" : " ") + std::to_string(i);
        check("the worst twenty of 5000", std::to_string(u.differ) + ": " + at, "5000: 4999 2300 2400 2500 2600 2700 2800 2900 3000 3100 3200 3300 3400 3500 3600 3700 3800 3900 4000 0");
    }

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
    // rocprofv3 10.1's own tables of an RX 7900 XT beside a Ryzen's GPU (the agents' cut to a few columns): the GPU it ran on, whatever the project is set to.
    const std::string real = std::string(kSweepKernelsMark) + " amd\n"
                             "\"Node_Id\",\"Logical_Node_Id\",\"Agent_Type\",\"Gfx_Target_Version\",\"Name\",\"Vendor_Name\",\"Product_Name\"\n"
                             "0,0,\"CPU\",0,\"AMD Ryzen 9 9950X3D 16-Core Processor\",\"CPU\",\"AMD Ryzen 9 9950X3D 16-Core Processor\"\n"
                             "1,1,\"GPU\",110000,\"gfx1100\",\"AMD\",\"AMD Radeon RX 7900 XT\"\n"
                             "2,2,\"GPU\",100306,\"gfx1036\",\"AMD\",\"AMD Radeon Graphics\"\n"
                             "\"Kind\",\"Agent_Id\",\"Queue_Id\",\"Stream_Id\",\"Thread_Id\",\"Dispatch_Id\",\"Kernel_Id\",\"Kernel_Name\",\"Correlation_Id\",\"Start_Timestamp\",\"End_Timestamp\",\"LDS_Block_Size\",\"Scratch_Size\",\"VGPR_Count\",\"Accum_VGPR_Count\",\"SGPR_Count\",\"Workgroup_Size_X\",\"Workgroup_Size_Y\",\"Workgroup_Size_Z\",\"Grid_Size_X\",\"Grid_Size_Y\",\"Grid_Size_Z\"\n"
                             "\"KERNEL_DISPATCH\",\"Agent 1\",1,0,1045693,2,20,\"tiles(float const*, float*, int)\",2,23419265006429,23419265009909,1024,0,16,0,128,256,1,1,65536,1,1\n";
    SweepKernel rk;
    sweep_kernels_read(real, gpu_arch("gfx942"), &rk);
    check("the GPU it ran on, and its occupancy there", rk.gpu + " " + rk.name + ": " + rk.occupancy, "gfx1100 tiles(float const*, float*, int): 16 waves/SIMD (VGPRs)");
    Sweep sw;
    read_sweep("B=1,2 : ./b {B}", &sw, &why);
    SweepRow row;
    row.point = {"1"}, row.seconds = 1, row.kernel = sk;
    const std::string csv = sweep_csv(sw, {row}, false, true);
    check("the sweep's CSV with the kernels' columns", csv.substr(0, csv.find('\n')), "B,seconds,kernel,dispatches,gpu_ms,vgprs,agprs,sgprs,lds,scratch,workgroup,occupancy,status");

    // The same of an NVIDIA GPU: nsys's cuda_gpu_trace, after what nsys says itself, its copies left out.
    const std::string nsys = std::string("rate 9\n") + kSweepKernelsMark + " nvidia\n"
                             "Generating SQLite file /tmp/x/k.sqlite from /tmp/x/k.nsys-rep\n"
                             "Start (ns),Duration (ns),CorrId,GrdX,GrdY,GrdZ,BlkX,BlkY,BlkZ,Reg/Trd,StcSMem,DymSMem,Bytes,Throughput,SrcMemKd,DstMemKd,Device,Ctx,GreenCtx,Strm,Name\n"
                             "100,9000000,11,,,,,,,,,,4096,512,Pageable,Device,NVIDIA H100 PCIe (0),1,,7,[CUDA memcpy Host-to-Device]\n"
                             "200,1500000,12,64,2,1,128,1,1,24,1024,512,,,,,NVIDIA H100 PCIe (0),1,,7,\"void halo<float, 3>(float *, int)\"\n"
                             "300,500000,13,64,2,1,128,1,1,24,1024,512,,,,,NVIDIA H100 PCIe (0),1,,7,\"void halo<float, 3>(float *, int)\"\n"
                             "400,700000,14,8,1,1,32,2,1,10,0,0,,,,,NVIDIA H100 PCIe (0),1,,7,tiny\n";
    SweepKernel nk;
    check("nsys's: the program's own output, apart", sweep_kernels_read(nsys, nullptr, &nk), "rate 9\n");
    check("its busiest kernel, not a copy: dispatches, GPU time, registers, shared memory, block",
          nk.maker + " " + nk.name + " " + std::to_string(nk.dispatches) + " " + std::to_string(nk.gpu_ms) + " " + std::to_string(nk.registers) + " " + std::to_string(nk.shared) + " " + std::to_string(nk.group),
          "nvidia void halo<float, 3>(float *, int) 2 2 24 1536 128");
    SweepRow untraced = row;
    untraced.kernel = {};
    row.kernel = nk;
    const std::string ncsv = sweep_csv(sw, {untraced, row}, false, true);
    check("the CSV in NVIDIA's words, a run that was not traced too", ncsv,
          "B,seconds,kernel,dispatches,gpu_ms,registers,shared,block,status\n1,1.0000,,,,,,,0\n1,1.0000,\"void halo<float, 3>(float *, int)\",2,2.0000,24,1536,128,0\n");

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
    check("what was never freed, and what allocated it", about.use->events.size() == 1 && about.use->events[0].address == 0x7f00 && about.use->events[0].bytes == 2097152 && about.use->pools[0].place == "GPU 2" && GpuPlaces(ix, *about.use).of(about.use->events[0].corr, -1, 0).call == "hipMalloc" ? "yes" : "no", "yes");

    check("any of its files opens them: the HSA calls' too", looks_like_rocprof_csv("/r/n/11/11_hsa_api_trace.csv") ? "yes" : "no", "yes");

    // ---- a machine's GPUs: rocminfo's, else amdgpu-arch's; the card before a processor's graphics
    {
        auto machine = [](std::string_view text) {
            const std::vector<std::string> archs = read_machine_archs(text);
            std::string list = main_arch(archs) + " of";
            for (const std::string& arch : archs) list += " " + arch;
            return list;
        };
        check("rocminfo's", machine("*******\nAgent 1\n*******\n  Name:  gfx1036\n  Device Type:  GPU\n*******\nAgent 2\n*******\n  Name:  gfx1100\n  Device Type:  GPU\n*******\nAgent 3\n*******\n  Name:  gfx1100\n  Device Type:  GPU\n--- amdgpu-arch\ngfx906\n"), "gfx1100 of gfx1036 gfx1100");
        check("amdgpu-arch's", machine("--- amdgpu-arch\ngfx942\ngfx942\n"), "gfx942 of gfx942");
        check("a processor's alone", machine("--- amdgpu-arch\ngfx1036\n"), "gfx1036 of gfx1036");
        check("a processor's own of any kind", machine("--- amdgpu-arch\ngfx1154\ngfx1250\n"), "gfx1250 of gfx1154 gfx1250");
        check("none", machine("--- amdgpu-arch\n") + "|" + machine(""), " of| of");
    }

    // ---- the table of AMD's GPUs: each row whole, a generic target's GPUs all in it
    {
        std::string wrong;
        for (const GpuArch& g : gpu_archs()) {
            const std::string n = g.name;
            if (gpu_arch(n + ":xnack+") != &g) wrong += n + " not found; ";
            if (g.max_groups <= 0 || g.lds_granule <= 0 || g.lds_kb * 1024 % g.lds_granule || g.vgprs % g.vgpr_granule || g.max_vgprs > g.vgprs || g.lds_wg_kb > g.lds_kb || (g.wave != 32 && g.wave != 64)) wrong += n + " does not add up; ";
            for (const std::string_view of : str_split(g.runs_on, ' '))
                if (!of.empty() && (!gpu_arch(of) || *gpu_arch(of)->runs_on)) wrong += n + " runs on " + std::string(of) + "; ";
            if (!occupancy(g, 8, 0, 16, 1024, 256, 0).fits) wrong += n + " holds nothing; ";
        }
        check("each row", wrong, "");
        const auto of = [](const char* arch, int vgprs, int lds, int group) {
            const Occupancy o = occupancy(*gpu_arch(arch), vgprs, 0, 40, lds, group, 0);
            return std::to_string(o.groups) + " " + o.limit;
        };
        // (LLVM's getMaxWorkGroupsPerCU, getMaxNumVGPRs and LDS granules.)
        check("a GCN unit has 16 barriers", of("gfx900", 8, 0, 128), "16 barriers");
        check("a work-group of one wave needs none", of("gfx900", 8, 0, 64), "40 VGPRs");
        check("Tonga gives each wave 96 SGPRs", of("gfx802", 8, 0, 64), "32 SGPRs");
        check("RDNA 1 holds 20 waves a SIMD", of("gfx1010", 48, 0, 32), "80 VGPRs");
        check("RDNA 2 gives LDS by the kilobyte", of("gfx1030", 8, 600, 32), "64 VGPRs");
        check("an MI455X's WGP", of("gfx1250", 1024, 0, 128) + ", " + of("gfx1250", 16, 160 * 1024, 64) + ", " + of("gfx1250", 16, 0, 64), "1 VGPRs, 2 LDS, 32 VGPRs");
        check("code for sh: a GPU's generic target", generic_cases().find("gfx1200|gfx1201) g=gfx12-generic ;; ") != std::string::npos ? "yes" : "no", "yes");
        // The targets' names of ROCm 10.2's compiler beside those before it.
        const auto arch = [](const char* triple) { return code_object_arch(std::string("amdhsa.kernels:\n  - .name: k\namdhsa.target:   ") + triple + "\n"); };
        check("a code object's GPU", arch("amdgcn-amd-amdhsa--gfx90a:xnack+") + " " + arch("'amdgpu12.50-amd-amdhsa-unknown-gfx1250'") + " " + arch("amdgpu12-amd-amdhsa-unknown-gfx12-generic"), "gfx90a:xnack+ gfx1250 gfx12-generic");
        check("a remarks file's GPU", remarks_target("/b/k-hip-amdgcn-amd-amdhsa-gfx942.opt.yaml") + " " + remarks_target("/b/k-hip-amdgpu12.50-amd-amdhsa-gfx1250.opt.yaml") + " " + remarks_target("/b/k-host-x86_64-unknown-linux-gnu.opt.yaml"), "gfx942 gfx1250 host");
        check("registers above the 256th", registers_meant("v_add_u64 v[84:85] /*v[340:341]*/, v[2:3], v1 /*v257*/") + "|" + registers_meant("s_set_vgpr_msb 0x40 ;  msbs: dst=1"), "v_add_u64 v[340:341], v[2:3], v257|");
    }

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

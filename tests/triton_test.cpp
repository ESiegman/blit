// Triton's cache (src/editor/triton.hpp), and a kernel from it followed
// through its compile: a line of the Python to what became of it in every
// stage, on an AMD and an NVIDIA GPU. tests/gpu/triton has what Triton 3.9
// kept of scale.py for each (its paths made /work's), and what nvdisasm and
// llvm-objdump made of the two binaries.
#include <cstdio>
#include <string>
#include <vector>

#include "gpucode.hpp"
#include "ir.hpp"
#include "triton.hpp"

namespace blit {
extern const GpuAdded amd_gpu, nvidia_gpu;
extern const IrAdded llvm_ir, mlir_ir;
}
// (Named, or the linker leaves an adapter in a library out: nothing else here names them.)
[[gnu::used]] static const blit::GpuAdded* const vendors[] = {&blit::amd_gpu, &blit::nvidia_gpu};
[[gnu::used]] static const blit::IrAdded* const irs[] = {&blit::llvm_ir, &blit::mlir_ir};

using namespace blit;

namespace {

int failed = 0;

void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n  got:  %s\n  want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

std::string slurp(const std::string& path) {
    std::string s;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        char buf[65536];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) s.append(buf, n);
        std::fclose(f);
    }
    if (s.empty()) std::printf("FAIL: %s is not there\n", path.c_str()), ++failed;
    return s;
}

// The lines of a text that are of a line of the Python, their first words (a
// name and what it is given left out), one after another.
std::string of_line(const std::string& text, LinePlaces places, u32 line) {
    places.settle("/work/scale.py", "/");
    std::string out;
    size_t at = 0;
    for (size_t k = 0; at < text.size(); ++k) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        bool on = false;
        for (const LinePlaces::Place& p : places.of(k)) on |= places.files[p.file].empty() && p.line == line;
        std::string_view l = std::string_view(text).substr(at, nl - at);
        at = nl + 1;
        if (!on) continue;
        while (l.starts_with(' ')) l.remove_prefix(1);
        if (const size_t eq = l.find(" = "); eq != std::string_view::npos) l = l.substr(eq + 3);
        out += (out.empty() ? "" : " ") + std::string(l.substr(0, l.find_first_of(" (")));
    }
    return out;
}

std::string stage(const std::string& dir, const TritonStage& s, u32 line) {
    if (!s.ir.empty()) {
        const IrAdapter* const ir = ir_adapter(s.ir);
        if (!ir) return "no adapter for " + std::string(s.ir);
        const IrShown v = ir->show(slurp(dir + "/scale_add." + std::string(s.ending)), "/work/scale.py", false);
        return of_line(v.text, v.places, line);
    }
    const GpuVendor* const gpu = gpu_vendor(s.gpu);
    if (!gpu || s.form >= gpu->forms.size()) return "no adapter for " + std::string(s.gpu);
    const std::string text = slurp(dir + "/scale_add." + (s.binary ? s.gpu == "AMD" ? "objdump" : "nvdisasm" : std::string(s.ending)));
    const GpuOutput o{text, "", s.binary ? "" : "/work/scale.py", s.form};
    const GpuListing l = s.binary ? gpu->program_read(o) : gpu->read(o);
    return of_line(l.code.v.text, l.code.v.places, line);
}

void follow(const std::string& dir, u32 line, const std::vector<std::pair<std::string, std::string>>& want) {
    for (const auto& [ending, words] : want)
        for (const TritonStage& s : triton_stages())
            if (s.ending == ending) check(dir.substr(dir.rfind('/') + 1) + ": line " + std::to_string(line) + " in its " + std::string(s.name), stage(dir, s, line), words);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return std::printf("usage: blit_triton_test tests/gpu/triton\n"), 2;
    const std::string dir = argv[1];

    // ---- a kernel's metadata and place
    const std::string json = R"({"hash": "ab12", "target": {"backend": "hip", "arch": "gfx942", "warp_size": 64}, "num_warps": 4, "num_ctas": 1, "num_stages": 2, "shared": 0, "name": "add_kernel"})";
    const std::string amdgcn = "\t.amdgcn_target \"amdgcn-amd-amdhsa--gfx942\"\n\t.text\n\t.globl\tadd_kernel\n\t.file\t1 \"/home/u/proj\" \"add.py\"\nadd_kernel:\n\t.loc\t1 28 0\n\ts_load_dwordx4 s[0:3], s[0:1], 0x0\n";
    TritonKernel k;
    if (!triton_read_kernel(json, amdgcn, &k)) std::printf("FAIL: the Triton kernel not read\n"), ++failed;
    k.kept.push_back({});
    check("name, arch, its Python and line, warps", triton_label(k) + " | " + k.source, "add_kernel \xC2\xB7 gfx942 \xC2\xB7 add.py:28 \xC2\xB7 4 warps | /home/u/proj/add.py");
    TritonKernel g;
    if (triton_read_kernel(R"({"child_paths": {}})", "", &g)) std::printf("FAIL: a group file taken for a kernel\n"), ++failed;
    for (const char* const at : {"/amd/scale_add", "/nvidia/scale_add"})
        for (const TritonStage& s : triton_stages()) {
            if (s.lines == TritonStage::kNone || s.ending == "glir" || (s.ending == "ptx") != (at[1] == 'n' && s.lines == TritonStage::kAssembly)) continue;
            if (!triton_read_kernel(slurp(dir + at + ".json"), slurp(dir + at + "." + std::string(s.ending)), &k)) std::printf("FAIL: %s not read\n", at), ++failed;
            check(std::string(at) + "'s place, from its " + std::string(s.name), k.source + ":" + std::to_string(k.line), "/work/scale.py:6");
        }

    // ---- the cache, listed
    const TritonCache c = triton_list_read(
        "cache /c\nkernel AB/add\nj {\"name\": \"add\", \"num_warps\": 1,\nj \"target\": {\"backend\": \"cuda\", \"arch\": 90}}\nstage source\np #loc3 = loc(\"p\"(#loc))\np   tt.func public @add(%p: !tt.ptr<f32> loc(\"p\"(#loc))) {\n"
        "p #loc = loc(callsite(\"/w/k.py\":4:1 at \"/w/run.py\":9:2))\nstage ptx\nstage cubin\nstage zebin\nkernel CD/__grp__x\nj {\"child_paths\": {}}\nstage ttir\nkernel EF/mul\nj {\"name\": \"mul\", \"num_warps\": 4}\nkernel GH/add\nj {\"name\": \"add\", \"num_warps\": 2}\n"
        "stage hsaco\np \t.file\t1 \"/w/k.py\"\n");
    std::string all = c.dir;
    for (const TritonKernel& x : c.kernels) {
        all += " | " + triton_label(x) + ", " + x.json;
        for (const TritonKernel::Kept& f : x.kept) all += " " + f.path;
        all += " code " + std::to_string(x.code()) + " ir " + std::to_string(x.first_ir());
    }
    check("the cache: each kernel's label, files, the code shown first", all,
          "/c | add \xC2\xB7 cuda 90 \xC2\xB7 k.py:4 \xC2\xB7 1 warp, /c/AB/add.json /c/AB/add.source /c/AB/add.ptx /c/AB/add.cubin code 1 ir 0"
          " | mul \xC2\xB7 4 warps (nothing kept of its compile), /c/EF/mul.json code -1 ir -1 | add \xC2\xB7 k.py \xC2\xB7 2 warps, /c/GH/add.json /c/GH/add.hsaco code 0 ir -1");
    TritonCache same;
    for (const auto& [name, file, line] : {std::tuple{"a", "/w/a.py", 3u}, {"b", "/w/a.py", 9u}, {"a", "/w/a.py", 2u}, {"b", "/w/b.py", 1u}, {"c", "", 0u}}) {
        TritonKernel& x = same.kernels.emplace_back();
        x.name = name, x.source = file, x.line = line;
    }
    std::string places;
    for (const auto& [name, at] : triton_places(same)) places += name + " " + at.first + ":" + std::to_string(at.second) + ";";
    check("where each is defined: the newest's, and none of a name two files have", places, "a /w/a.py:3;");

    // ---- what writes a stage out, and its tab's title
    if (!triton_read_kernel(slurp(dir + "/nvidia/scale_add.json"), "", &k)) std::printf("FAIL: the NVIDIA kernel not read\n"), ++failed;
    k.kept.clear();
    for (size_t i = 0; i < triton_stages().size(); ++i)
        if (triton_stages()[i].ending == "ptx" || triton_stages()[i].ending == "cubin") k.kept.push_back({i, "/c/it's." + std::string(triton_stages()[i].ending)});
    std::string said;
    for (size_t i = 0; i < k.kept.size(); ++i) {
        said += triton_stage_title(k, i) + " | ";
        for (const std::string& w : triton_stage_command(k, i)) said += w.size() > 200 ? "SCRIPT " : w + " ";
    }
    check("the stages' commands, a binary's with Triton's own tools", said,
          "PTX: scale_add (cuda 80, 1 of 2) | cat /c/it's.ptx SASS: scale_add (cuda 80, 2 of 2) | sh -c PATH=\"${PATH:-/usr/bin:/bin}${1:+:$1}\"; export PATH; shift; exec \"$@\" sh /opt/venv/triton/backends/nvidia/bin sh -c SCRIPT sh sh -c SCRIPT ");

    // ---- a line of the Python, stage by stage: "out = x * factor + tl.exp(y)", then the store under it
    const std::string sum = "tt.splat arith.mulf math.exp arith.addf", store = "tt.splat tt.addptr tt.store";
    const std::string sum_isa = "v_mov_b32_e32 s_waitcnt v_mul_f32_e32 v_cmp_gt_f32_e32 s_nop v_cndmask_b32_e32 v_add_f32_e32 v_exp_f32_e32 v_not_b32_e32 v_cndmask_b32_e32 v_ldexp_f32 s_waitcnt v_fmac_f32_e32";
    follow(dir + "/amd", 12, {{"source", sum}, {"ttir", sum}, {"ttgir", sum}, {"llir", "declare fmul fmul tail fadd"}, {"amdgcn", sum_isa}, {"hsaco", sum_isa}});
    follow(dir + "/amd", 13, {{"ttgir", store}, {"amdgcn", "s_and_b32 v_lshl_add_u64 global_store_dword"}, {"hsaco", "s_and_b32 v_lshl_add_u64 global_store_dword"}});
    follow(dir + "/nvidia", 12, {{"source", sum}, {"ttir", sum}, {"ttgir", sum}, {"llir", "fmul fmul fmul tail fmul tail fadd fadd"}, {"ptx", "mul.f32 ex2.approx.f32 mul.f32 ex2.approx.f32 fma.rn.f32 fma.rn.f32"}, {"cubin", "FMUL FSETP.GEU.AND FMUL FSETP.GEU.AND @!P0 MUFU.EX2 @!P1 MUFU.EX2 @!P0 FFMA @!P1 FFMA"}});
    follow(dir + "/nvidia", 13, {{"ttgir", store}, {"ptx", "add.s64 add.s64 @%p1 @%p2"}, {"cubin", "IMAD.WIDE @!P2 @P3 STG.E"}});

    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("Triton: ok\n");
    return 0;
}

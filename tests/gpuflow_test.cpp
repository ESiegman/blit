// What is worked out from a GPU kernel's code (src/editor/gpuflow.hpp):
// threads that part, barriers some of them never reach, and the lines that
// needed too many registers. The code is what the real compilers made of
// tests/gpu/flow's kernels, each finding wanted at its line there. With a
// folder: all of that checked. Else, for looking at one:
//
//   blit_gpuflow_test find VENDOR FORM FILE SOURCE [ERRORS]   what is found in a compiler's output
//   blit_gpuflow_test program VENDOR FORM FILE                in a program's listing
//   blit_gpuflow_test write FOLDER                            the expected findings (*.found) written again: look at what changed
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "gpucode.hpp"
#include "gpuflow.hpp"

namespace blit {
extern const GpuAdded amd_gpu, nvidia_gpu;
}
// (Named, or the linker leaves an adapter in a library out: nothing else here names them.)
[[gnu::used]] static const blit::GpuAdded* const vendors[] = {&blit::amd_gpu, &blit::nvidia_gpu};

using namespace blit;

namespace {

std::string slurp(const std::string& path) {
    std::string s;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        char buf[65536];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) s.append(buf, n);
        std::fclose(f);
    }
    return s;
}

std::string at(const GpuSource& p) { return (p.file.empty() ? "" : p.file.substr(p.file.rfind('/') + 1) + ":") + std::to_string(p.line); }

std::string shown(const GpuChecked& c) {
    static constexpr const char* kKinds[] = {"barrier", "spill", "divergent"};
    std::string out;
    for (const GpuFinding& g : c.findings) {
        out += at(g.place) + " " + kKinds[g.kind] + (g.sure ? "!" : "") + " in " + g.function + ", row " + std::to_string(g.row) + "\n    " + g.text + "\n    [" + g.label + "]\n";
        for (const GpuFinding::Note& n : g.notes) out += "    " + at(n.place) + ": " + n.text + (n.label.empty() ? "" : " [" + n.label + "]") + "\n";
    }
    for (const std::string& f : c.unfollowed) out += f + " cannot be followed\n";
    return out;
}

GpuChecked find(const std::string& vendor, size_t form, const std::string& out, const std::string& err, const std::string& source) {
    const GpuVendor& v = *gpu_vendor(vendor);
    return gpu_check_code(source.empty() ? v.program_read({out, err, {}, form}) : v.read({out, err, source, form}), v, form, source);
}

int failed = 0;

void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n  got:  [%s]\n  want: [%s]\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

struct Listing {
    const char *file, *vendor;
    size_t form;
    const char* errors;  // what the compiler said beside it ("": nothing kept)
    bool program;
    const char* only;    // the functions it holds ("": all of the file's)
};
constexpr Listing kListings[] = {
    {"gfx90a.s", "AMD", 0, "gfx90a.err", false, ""},
    {"gfx1201.s", "AMD", 0, "gfx1201.err", false, ""},
    {"gfx1250.s", "AMD", 0, "gfx1250.err", false, ""},
    {"gfx90a.program", "AMD", 0, "", true, "halves calls crowded"},
    {"gfx1250.program", "AMD", 0, "", true, "halves calls crowded"},
    {"sm_90.sass", "NVIDIA", 0, "sm_90.err", false, ""},
    {"checks.ptx", "NVIDIA", 1, "", false, ""},
};

GpuChecked found_in(const std::string& dir, const Listing& l) {
    return find(l.vendor, l.form, slurp(dir + l.file), *l.errors ? slurp(dir + l.errors) : "", l.program ? "" : "/w/checks.hip");
}

// The barriers marked "// finds: ..." in the source, as "13 deadlock\n".
std::string marked(const std::string& source, std::string_view only) {
    std::string out, kernel;
    size_t line = 0;
    for (size_t a = 0; a < source.size();) {
        const size_t e = std::min(source.find('\n', a), source.size());
        const std::string_view l = std::string_view(source).substr(a, e - a);
        a = e + 1, ++line;
        if (l.starts_with("__global__")) {
            const size_t to = l.find('('), from = l.rfind(' ', to) + 1;
            kernel = l.substr(from, to - from);
        }
        if (const size_t m = l.find("// finds: "); m != std::string_view::npos && (only.empty() || only.find(kernel) != std::string_view::npos)) out += std::to_string(line) + " " + std::string(l.substr(m + 10)) + "\n";
    }
    return out;
}
std::string barriers(const GpuChecked& c) {
    std::vector<std::pair<u32, std::string>> all;
    for (const GpuFinding& g : c.findings)
        if (g.kind == GpuFinding::kBarrier) all.emplace_back(g.place.line, g.sure ? "deadlock" : g.label.find("end before") != std::string::npos ? "ended" : "another");
    std::sort(all.begin(), all.end());
    std::string out;
    for (const auto& [line, what] : all) out += std::to_string(line) + " " + what + "\n";
    return out;
}
// The lines of a kind of finding, each "150! " (sure) or "150 ".
std::string lines(const GpuChecked& c, GpuFinding::Kind kind) {
    std::string out;
    for (const GpuFinding& g : c.findings)
        if (g.kind == kind) out += std::to_string(g.place.line) + (g.sure ? "! " : " ");
    return out;
}

void real_compilers(const std::string& dir) {
    const std::string source = slurp(dir + "checks.hip");
    for (const Listing& l : kListings) {
        const GpuChecked c = found_in(dir, l);
        check(std::string(l.file) + ": the barriers marked in checks.hip, and no other", barriers(c), marked(source, l.only));
        if (l.form == 0) {
            // (The loop that needs them all; NVIDIA's keeps some for line 150 too.)
            check(std::string(l.file) + ": the spills' lines", lines(c, GpuFinding::kSpill), l.vendor == std::string("AMD") ? "153! " : "150! 153! ");
        }
        check(std::string(l.file) + ": every kernel followed", std::to_string(c.unfollowed.size()), "0");
        check(std::string(l.file) + " (blit_gpuflow_test write writes the .found again)", shown(c), slurp(dir + l.file + ".found"));
        // Cut short anywhere, it is read without harm.
        const std::string whole = slurp(dir + l.file);
        for (size_t part = 1; part < 12; ++part) find(l.vendor, l.form, whole.substr(0, whole.size() * part / 12), "", l.program ? "" : "/w/checks.hip");
    }
}

// Code written for one case each, a line of the source for each instruction.
GpuChecked amd(const std::string& code, const std::string& err = "") {
    std::string s = "\t.file\t0 \"/w\" \"k.hip\"\n";
    size_t n = 0;
    for (size_t a = 0; a < code.size();) {
        const size_t e = std::min(code.find('\n', a), code.size());
        const std::string l = code.substr(a, e - a);
        a = e + 1, ++n;
        if (!l.ends_with(':')) s += "\t.loc\t0 " + std::to_string(n) + " 1\n\t" + l + "\n";
        else s += l + "\n";
    }
    return find("AMD", 0, s, err, "/w/k.hip");
}

void one_by_one() {
    check("nothing to read", shown(find("AMD", 0, "", "", "/w/k.hip")) + shown(find("NVIDIA", 0, "", "", "/w/k.cu")) + shown(find("NVIDIA", 1, "", "", "/w/k.cu")), "");
    check("a vendor whose code is not followed", shown(find("AMD", 0, "k:\n\ts_barrier\n", "", "/w/k.hip")), "");
    // The work-group's number is every thread's, the thread's own is not.
    const auto branch = [](const std::string& test) { return "k:\n" + test + "\ns_cbranch_scc1 .L1\ns_barrier\n.L1:\nds_write_b32 v2, v3\ns_endpgm\n"; };
    check("a branch all take alike", barriers(amd(branch("s_cmp_eq_u32 s8, 0"))), "");
    check("one lane's value for the whole wave", barriers(amd(branch("v_readfirstlane_b32 s0, v0\ns_cmp_eq_u32 s0, 0"))), "5 deadlock\n");
    check("a kernel that ends right after", barriers(amd("k:\nv_readfirstlane_b32 s0, v0\ns_cmp_eq_u32 s0, 0\ns_cbranch_scc1 .L1\ns_barrier\n.L1:\ns_endpgm\n")), "5 ended\n");
    // gfx1250's: a named barrier is waited for by the waves that joined it; v1 /*v257*/ is not v1; a load to LDS sets no register.
    const auto part = [](const std::string& before, const std::string& barrier) { return "k:\n" + before + "v_cmpx_ne_u32_e32 0, v1\ns_cbranch_execz .L1\n" + barrier + "\n.L1:\nds_store_b32 v2, v3\ns_endpgm\n"; };
    check("the work-group's barrier", barriers(amd(part("v_mov_b32_e32 v1, v0\n", "s_barrier_wait -1"))), "5 deadlock\n");
    check("a named barrier", barriers(amd(part("v_mov_b32_e32 v1, v0\n", "s_barrier_wait 1"))), "");
    check("a register above the 256th", barriers(amd(part("v_mov_b32_e32 v1, 0\ns_set_vgpr_msb 0x40\nv_mov_b32_e32 v1 /*v257*/, v0\n", "s_barrier_wait -1"))), "");
    check("a load straight to LDS", barriers(amd(part("v_mov_b32_e32 v1, 0\nglobal_load_async_to_lds_b32 v1, v[4:5], s[0:1]\n", "s_barrier_wait -1"))), "");
    // Two instructions in one: each result is its own half's, with what it adds to and the mask that is not written.
    check("a constant beside a sum", barriers(amd(part("v_dual_mov_b32 v1, 0 :: v_dual_add_nc_u32 v0, 1, v0\n", "s_barrier"))), "");
    check("the sum beside it", barriers(amd(part("v_dual_mov_b32 v3, 0 :: v_dual_add_nc_u32 v1, 1, v0\n", "s_barrier"))), "5 deadlock\n");
    check("a sum onto what was there", barriers(amd(part("v_mov_b32_e32 v1, v0\nv_dual_mov_b32 v3, 0 :: v_dual_fmac_f32 v1, v4, v5\n", "s_barrier"))), "6 deadlock\n");
    check("a choice by vcc", barriers(amd(part("v_cmp_eq_u32_e32 vcc_lo, 0, v0\nv_dual_mov_b32 v3, 0 :: v_dual_cndmask_b32 v1, v4, v5\n", "s_barrier"))), "6 deadlock\n");
    // An else whose lanes are kept in another register than the whole mask (gfx600's compiler's choice).
    check("an else, its mask elsewhere",
          barriers(amd("k:\nv_cmp_eq_u32_e32 vcc, 1, v0\ns_and_saveexec_b64 s[0:1], vcc\ns_xor_b64 s[4:5], exec, s[0:1]\ns_cbranch_execz .L1\ns_barrier\n.L1:\ns_or_saveexec_b64 s[0:1], s[4:5]\ns_xor_b64 exec, exec, s[0:1]\ns_cbranch_execz .L2\ns_barrier\n.L2:\ns_or_b64 exec, exec, s[0:1]\nds_write_b32 v2, v3\ns_endpgm\n")),
          "6 another\n11 another\n");
    // What a function that is not in the listing answers can be anything.
    check("a call not known", barriers(amd("k:\ns_swappc_b64 s[30:31], s[4:5]\nv_cmp_eq_u32_e32 vcc, 0, v0\ns_and_saveexec_b64 s[0:1], vcc\ns_cbranch_execz .L1\ns_barrier\n.L1:\ns_or_b64 exec, exec, s[0:1]\nds_write_b32 v2, v3\ns_endpgm\n")), "6 deadlock\n");
    // A function that calls itself, and one that waits two calls down.
    check("calls in a ring, a barrier below",
          barriers(amd("a:\ns_getpc_b64 s[4:5]\ns_add_u32 s4, s4, b@rel32@lo+4\ns_addc_u32 s5, s5, b@rel32@hi+12\ns_swappc_b64 s[30:31], s[4:5]\ns_setpc_b64 s[30:31]\n"
                       "b:\ns_barrier\ns_getpc_b64 s[4:5]\ns_add_u32 s4, s4, a@rel32@lo+4\ns_addc_u32 s5, s5, a@rel32@hi+12\ns_swappc_b64 s[30:31], s[4:5]\ns_setpc_b64 s[30:31]\n"
                       "k:\nv_cmp_eq_u32_e32 vcc, 0, v0\ns_and_saveexec_b64 s[0:1], vcc\ns_cbranch_execz .L1\ns_getpc_b64 s[4:5]\ns_add_u32 s4, s4, a@rel32@lo+4\ns_addc_u32 s5, s5, a@rel32@hi+12\ns_swappc_b64 s[30:31], s[4:5]\n.L1:\ns_or_b64 exec, exec, s[0:1]\nds_write_b32 v2, v3\ns_endpgm\n")),
          "21 deadlock\n");
    // Compiled without optimization the mask is itself in memory: said, not guessed at.
    const GpuChecked o0 = amd("k:\nscratch_load_dword v1, off, s32, 0 ; 4-byte Folded Reload\nv_readlane_b32 s0, v1, 0\nv_readlane_b32 s1, v1, 1\ns_and_saveexec_b64 s[2:3], s[0:1]\ns_cbranch_execz .L1\ns_barrier\n.L1:\ns_or_b64 exec, exec, s[2:3]\ns_endpgm\n");
    check("a kernel that cannot be followed", o0.unfollowed.empty() ? "" : o0.unfollowed[0], "k");
}

}  // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> a(argv + 1, argv + argc);
    if (a.size() >= 5 && a[0] == "find") return std::fputs(shown(find(a[1], std::strtoul(a[2].c_str(), nullptr, 10), slurp(a[3]), a.size() > 5 ? slurp(a[5]) : "", a[4])).c_str(), stdout), 0;
    if (a.size() >= 4 && a[0] == "program") return std::fputs(shown(find(a[1], std::strtoul(a[2].c_str(), nullptr, 10), slurp(a[3]), "", "")).c_str(), stdout), 0;
    if (a.size() >= 2 && a[0] == "write") {
        for (const Listing& l : kListings)
            if (FILE* f = std::fopen((a[1] + "/" + l.file + ".found").c_str(), "wb")) std::fputs(shown(found_in(a[1] + "/", l)).c_str(), f), std::fclose(f);
        return 0;
    }
    if (a.empty()) return std::puts("usage: blit_gpuflow_test FOLDER"), 2;
    real_compilers(a[0] + "/");
    one_by_one();
    if (!failed) std::puts("ok");
    return failed ? 1 : 0;
}

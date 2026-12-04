// The ISA tab's readers (src/isa.hpp), for tests/drive/isa.py:
//
//   blit_isa_test remarks FILE        clang's resource remarks in a compiler's output, a kernel a line
//   blit_isa_test metadata FILE       a code object's AMDGPU metadata (llvm-readelf --notes, or a .s)
//   blit_isa_test objdump FILE        llvm-objdump -d -l's listing as the tab has it: "line|file:line|addr"
//   blit_isa_test asm FILE SOURCE     an assembly as read_asm reads it: "line|text"
//   blit_isa_test device WORDS...     a compile command made device-only (gpu.arch from $ARCH)
//   blit_isa_test samples FILE        rocprofv3's PC samples by instruction
//   blit_isa_test kinds MNEMONIC...   each instruction's kind
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "isa.hpp"

using namespace blit;

namespace {

std::string slurp(const char* path) {
    std::string s;
    if (FILE* f = std::fopen(path, "rb")) {
        char buf[65536];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) s.append(buf, n);
        std::fclose(f);
    }
    return s;
}

void print(const KernelResources& r) {
    std::printf("%s @%s:%u | %s%s\n", r.name.c_str(), r.file.c_str(), r.line, resource_label(r).c_str(), resource_warn(r) ? " | warn" : "");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) return std::fprintf(stderr, "usage: blit_isa_test remarks|metadata|objdump|asm|device|samples|kinds ...\n"), 2;
    const std::string what = argv[1];
    if (what == "remarks") {
        for (const KernelResources& r : read_resource_remarks(slurp(argv[2]))) print(r);
    } else if (what == "metadata") {
        for (const KernelResources& r : read_amdgpu_metadata(slurp(argv[2]))) print(r);
    } else if (what == "objdump") {
        const IsaView iv = read_objdump(slurp(argv[2]));
        size_t k = 0;
        for (size_t at = 0; at <= iv.v.text.size(); ++k) {
            size_t nl = iv.v.text.find('\n', at);
            if (nl == std::string::npos) nl = iv.v.text.size();
            const std::string l = iv.v.text.substr(at, nl - at);
            const i32 f = k < iv.file.size() ? iv.file[k] : -1;
            std::printf("%s|%s:%u|%llx\n", l.c_str(), f >= 0 ? iv.files[static_cast<size_t>(f)].c_str() : "", k < iv.v.line.size() ? iv.v.line[k] : 0,
                        static_cast<unsigned long long>(k < iv.addr.size() ? iv.addr[k] : 0));
            at = nl + 1;
        }
    } else if (what == "asm") {
        if (argc < 4) return 2;
        const AsmView v = read_asm(slurp(argv[2]), argv[3]);
        size_t k = 0;
        for (size_t at = 0; at <= v.text.size(); ++k) {
            size_t nl = v.text.find('\n', at);
            if (nl == std::string::npos) nl = v.text.size();
            std::printf("%u|%s\n", k < v.line.size() ? v.line[k] : 0, v.text.substr(at, nl - at).c_str());
            at = nl + 1;
        }
    } else if (what == "device") {
        std::vector<std::string> words(argv + 2, argv + argc), archs;
        std::string chosen;
        const char* arch = std::getenv("ARCH");
        std::printf("hip: %s\n", hip_command(words, words.back()) ? "yes" : "no");
        hip_device_command(&words, arch ? arch : "", &archs, &chosen);
        std::string a;
        for (const std::string& x : archs) a += (a.empty() ? "" : ",") + x;
        std::printf("archs: %s\nchosen: %s\n", a.c_str(), chosen.c_str());
        for (const std::string& w : words) std::printf("%s ", w.c_str());
        std::printf("\n");
    } else if (what == "samples") {
        IsaSamples s;
        std::string why;
        if (!read_isa_samples(slurp(argv[2]), "", &s, &why)) return std::printf("no: %s\n", why.c_str()), 1;
        for (const auto& [file, lines] : s)
            for (const auto& [line, insns] : lines)
                for (const auto& [insn, n] : insns) {
                    std::string st;
                    for (const auto& [why2, c] : n.stalls) st += " " + why2 + "=" + std::to_string(c);
                    std::printf("%s:%u %s | %llu issued %llu%s\n", file.c_str(), line, insn.c_str(), static_cast<unsigned long long>(n.samples), static_cast<unsigned long long>(n.issued), st.c_str());
                }
    } else if (what == "hipdb") {  // (hipdb DB STUB)
        std::fputs(hip_db_without_rocm(slurp(argv[2]), argv[3]).c_str(), stdout);
    } else if (what == "kernlog") {  // (kernlog OUTPUT SINCE)
        const KernelLog k = read_kernel_log(slurp(argv[2]), std::atoll(argv[3]));
        std::printf("read: %s%s%s | telling %d\n", k.read ? "yes" : "no", k.why.empty() ? "" : " | ", k.why.c_str(), k.telling);
        for (const std::string& l : k.lines) std::printf("%s\n", l.c_str());
    } else if (what == "gpufail") {
        std::printf("%s\n", gpu_failure_seen(slurp(argv[2])) ? "yes" : "no");
    } else if (what == "kinds") {
        for (int i = 2; i < argc; ++i) std::printf("%s %s\n", argv[i], insn_kind_name(insn_kind(argv[i])));
    } else {
        return 2;
    }
    return 0;
}

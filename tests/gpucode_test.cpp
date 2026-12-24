// GPU code from every vendor (src/editor/gpucode.hpp), against what the real
// compilers and disassemblers wrote (tests/gpu/code). With a folder: all of
// that checked. Else, for looking at one:
//
//   blit_gpucode_test read VENDOR FORM FILE SOURCE [ERRORS]  a compiler's output: "line|text" each line, then each kernel's counts
//   blit_gpucode_test program VENDOR FORM FILE                a program's listing: "file:line|address|text"
//   blit_gpucode_test make VENDOR FORM ARCH FILE [WORDS...]   the command that makes a file's, a word a line
//   blit_gpucode_test script PROGRAM ARCH FORM                the script that lists a program's
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "gpucode.hpp"
#include "gpukit.hpp"
#include "ir.hpp"

namespace blit {
extern const GpuAdded amd_gpu, nvidia_gpu, metal_gpu, spirv_gpu;
extern const IrAdded llvm_ir;
}
// (Named, or the linker leaves an adapter in a library out: nothing else here names them.)
[[gnu::used]] static const blit::GpuAdded* const vendors[] = {&blit::amd_gpu, &blit::nvidia_gpu, &blit::metal_gpu, &blit::spirv_gpu};
[[gnu::used]] static const blit::IrAdded* const irs[] = {&blit::llvm_ir};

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

// A listing as text: what the tab has, each line's source line in front.
std::string shown(const GpuListing& l, bool program = false) {
    std::string out;
    const IsaView& c = l.code;
    size_t at = 0;
    for (size_t k = 0; k < c.v.line.size(); ++k) {
        const size_t nl = std::min(c.v.text.find('\n', at), c.v.text.size());
        std::string from;
        if (program) {
            char hex[32];
            std::snprintf(hex, sizeof hex, "|%llx", static_cast<unsigned long long>(c.addr[k]));
            from = (c.file[k] < 0 ? "-" : c.files[static_cast<size_t>(c.file[k])] + ":" + std::to_string(c.v.line[k])) + hex;
        } else {
            for (const LinePlaces::Place& p : c.v.places.of(k)) {
                const std::string& f = c.v.places.files[p.file];
                from += (from.empty() ? "" : "<") + f.substr(f.rfind('/') + 1) + ":" + std::to_string(p.line);
            }
            from = std::to_string(c.v.line[k]) + (from.empty() ? "" : " " + from);
        }
        out += from + "|" + c.v.text.substr(at, nl - at) + "\n";
        at = nl + 1;
    }
    if (!l.arch.empty()) out += "for " + l.arch + "\n";
    for (const KernelResources& r : l.res)
        out += r.name + (r.line ? " (line " + std::to_string(r.line) + ")" : "") + ": " + resource_label(r) + (resource_warn(r) ? "  !" : "") + "\n";
    return out;
}

int failed = 0;

void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n  got:  [%s]\n  want: [%s]\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

#include "gpucode_checks.inc"

}  // namespace

int main(int argc, char** argv) {
    const std::string what = argc > 1 ? argv[1] : "";
    const GpuVendor* const v = argc > 2 ? gpu_vendor(argv[2]) : nullptr;
    const size_t form = argc > 3 ? static_cast<size_t>(std::atoi(argv[3])) : 0;
    if (what == "read" && v && argc > 5) {
        const std::string out = slurp(argv[4]), err = argc > 6 ? slurp(argv[6]) : "";
        GpuListing l = v->read({out, err, argv[5], form});
        place_kernels(&l.res, l.code.v, slurp(argv[5]), argv[5]);
        std::fputs(shown(l).c_str(), stdout);
    } else if (what == "program" && v && argc > 4) {
        const std::string out = slurp(argv[4]);
        std::fputs(shown(v->program_read({out, {}, {}, form}), true).c_str(), stdout);
    } else if (what == "make" && v && argc > 5) {
        GpuAsk ask;
        ask.argv.assign(argv + 6, argv + argc), ask.file = argv[5], ask.text = slurp(argv[5]), ask.arch = argv[4], ask.form = form;
        for (const std::string& w : with_tools(v->path, v->make(ask).argv)) std::printf("%s%c", w.c_str(), std::getenv("NUL") ? '\0' : '\n');
    } else if (what == "script" && argc > 4) {
        for (const std::string& w : gpu_program_command(argv[2], argv[3], static_cast<size_t>(std::atoi(argv[4])))) std::printf("%s%c", w.c_str(), std::getenv("NUL") ? '\0' : '\n');
    } else {
        run_checks(what);
        std::printf("%s\n", failed ? "failed" : "ok");
        return failed ? 1 : 0;
    }
    return 0;
}

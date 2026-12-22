#include <cstdio>
#include <fstream>
#include <sstream>
#include <chrono>
#include "irpasses.hpp"
using namespace blit;
namespace blit { extern const IrAdded llvm_ir, mlir_ir, gimple_ir, rtl_ir; extern const PassesAdded llvm_passes, gcc_passes, mlir_passes; }
[[gnu::used]] static const IrAdded* const adapters[] = {&llvm_ir, &mlir_ir, &gimple_ir, &rtl_ir};
[[gnu::used]] static const PassesAdded* const rs[] = {&llvm_passes, &gcc_passes, &mlir_passes};
#include "shell.hpp"
int main(int c, char** v) {
    const PassRecorder* by = pass_recorders()[std::stoul(v[1])];
    if (std::string(v[2]) == "cmd" || std::string(v[2]) == "tool" || std::string(v[2]) == "gather") {
        std::vector<std::string> w(v + 3, v + c);
        w = v[2][0] == 'c' ? by->command(w) : v[2][0] == 't' ? by->tool_command(w) : by->gather(w[0]);
        std::puts(sh_join(w).c_str());
        return 0;
    }
    std::ifstream f(v[2]); std::stringstream s; s << f.rdbuf();
    auto t0 = std::chrono::steady_clock::now();
    PassRecord r = pass_read(*by, s.str(), v[3]);
    std::printf("%lld ms, %zu steps, %zu units, stopped '%s'\n", (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count(), r.steps.size(), r.units.size(), r.stopped.c_str());
    for (auto& u : r.units) std::printf("unit '%s' %zu texts\n", u.name.c_str(), u.texts.size());
    for (u32 k = 0; k < r.steps.size(); ++k) { auto& p = r.steps[k]; if (!p.changed && k) continue; auto n = pass_count(r, k); std::printf("%u %s [%s] on '%s' (%zu) +%u -%u %s\n", k, p.name.c_str(), p.detail.c_str(), p.on.c_str(), p.units.size(), n.added, n.removed, p.note.c_str()); }
    if (c > 5) { auto d = pass_diff(r, std::stoul(v[4]), std::stoul(v[5])); size_t at = 0; for (size_t k = 0; k < d.line.size(); ++k) { size_t nl = d.text.find('\n', at); if (nl == std::string::npos) nl = d.text.size(); std::printf("%c%4u %s\n", " +-"[d.sign[k]], d.line[k], d.text.substr(at, nl - at).c_str()); at = nl + 1; } }
    if (c > 6) for (auto& h : pass_find(r, v[6])) std::printf("%s %u %s: %s\n", h.added ? "+" : "-", h.step, r.steps[h.step].name.c_str(), h.line.c_str());
}

// llvm-mca's input, options and report, and perf's top-down shares
// (mca.hpp, topdown.hpp). The reports are real: tests/cputune/zen5-mca.txt
// is llvm-mca 23.1.5 on a Ryzen 9 9950X3D (-mcpu=native), m1-mca.txt
// Homebrew's llvm-mca 23.1.6 with -mcpu=apple-m1, zen5-pipeline.json
// perf 7.3.6's `perf stat -j -M PipelineL1` and `-M PipelineL2` on the
// same Zen 5 (a loop of dependent double adds: backend bound).
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "mca.hpp"
#include "topdown.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string dir = "tests/cputune";

static std::string read(const std::string& name) {
    std::ifstream f(dir + "/" + name);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static std::string join(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : " ") + s;
    return out;
}

int main(int argc, char** argv) {
    if (argc > 1) dir = argv[1];
    // Input: directives, labels, comments out; immediates kept.
    const std::vector<std::string> lines = {"main:", "\t.cfi_startproc", "\tpushq\t%rbp  # save", ".L3:", "\taddq\t$1, %rax", "\tcmpq\t%rax, %rbx", "\tjne\t.L3", "\tadds\tr0, r0, #4 @ Arm", "\tvaddpd %ymm1, %ymm2, %ymm3 // x"};
    check("instructions alone", mca_input(lines), "pushq\t%rbp\naddq\t$1, %rax\ncmpq\t%rax, %rbx\njne\t.L3\nadds\tr0, r0, #4\nvaddpd %ymm1, %ymm2, %ymm3\n");

    // Options from the compile command.
    std::string why;
    check("native build: this machine's CPU", join(mca_flags(std::vector<std::string>{"/usr/bin/c++", "-O2", "-S", "x.cpp"}, &why)), "-mcpu=native");
    check("x86 -march=znver5", join(mca_flags(std::vector<std::string>{"g++", "-march=znver5", "-masm=intel"}, &why)), "-mcpu=znver5 -x86-asm-syntax=intel");
    check("x86-64-v3 is no CPU: native", join(mca_flags(std::vector<std::string>{"g++", "-march=x86-64-v3"}, &why)), "-mcpu=native");
    check("STM32H7: Cortex-M7", join(mca_flags(std::vector<std::string>{"arm-none-eabi-gcc", "-mcpu=cortex-m7", "-mthumb"}, &why)), "-mtriple=thumbv7em-none-eabi -mcpu=cortex-m7");
    check("RP2040: Cortex-M0+", join(mca_flags(std::vector<std::string>{"/opt/arm/bin/arm-none-eabi-gcc", "-mcpu=cortex-m0plus"}, &why)), "-mtriple=thumbv6m-none-eabi -mcpu=cortex-m0plus");
    check("RP2350: Cortex-M33", join(mca_flags(std::vector<std::string>{"arm-none-eabi-gcc", "-mcpu=cortex-m33"}, &why)), "-mtriple=thumbv8m.main-none-eabi -mcpu=cortex-m33");
    check("clang --target", join(mca_flags(std::vector<std::string>{"clang", "--target=aarch64-apple-macos", "-mcpu=apple-m1"}, &why)), "-mtriple=aarch64-apple-macos -mcpu=apple-m1");
    check("ESP32-C3: RISC-V, no CPU", join(mca_flags(std::vector<std::string>{"riscv32-esp-elf-gcc", "-march=rv32imc_zicsr"}, &why)), "-mtriple=riscv32-unknown-elf");
    why.clear();
    check("ESP32: Xtensa, not modelled", join(mca_flags(std::vector<std::string>{"xtensa-esp32-elf-gcc", "-mlongcalls"}, &why)) + "|" + why, "|llvm-mca has no model of Xtensa (an ESP32's or ESP32-S3's core)");

    // Reports.
    McaSummary s;
    check("Zen 5's read", mca_summary(read("zen5-mca.txt"), &s) ? "yes" : "no", "yes");
    check("Zen 5: a register dependency the bottleneck", mca_line(s), "3.03 cycles an iteration (at best 1.00) \xC2\xB7 IPC 0.99 \xC2\xB7 bottleneck: Data Dependencies 21.78%: Register Dependencies");
    check("its counts", std::to_string(s.iterations) + " " + std::to_string(s.instructions) + " " + std::to_string(s.cycles) + " " + std::to_string(s.uops), "100 300 303 300");
    mca_summary(read("m1-mca.txt"), &s);
    check("M1: resource pressure on three units", mca_line(s), "1.07 cycles an iteration (at best 1.00) \xC2\xB7 IPC 2.80 \xC2\xB7 bottleneck: Resource Pressure 70.09%: CyUnitBR, CyUnitIM, CyUnitIS");
    check("not a report", mca_summary("error: unknown CPU\n", &s) ? "yes" : "no", "no");

    // Top-down.
    const std::vector<TopdownShare> td = topdown_read(read("zen5-pipeline.json"));
    std::string tree;
    for (const std::string& l : topdown_lines(td)) tree += l + "|";
    check("Zen 5's shares, largest first, each with its parts", tree,
          "Backend bound        91.5%  \xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88|"
          "  memory             58.3%  \xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88|"
          "  CPU                33.2%  \xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88|"
          "Retiring              8.3%  \xE2\x96\x88\xE2\x96\x88\xE2\x96\x88|"
          "  fastpath            8.3%  \xE2\x96\x88\xE2\x96\x88\xE2\x96\x88|"
          "  microcode           0.0%|"
          "Frontend bound        0.1%|"
          "  latency             0.1%|"
          "  bandwidth           0.0%|"
          "Bad speculation       0.0%|"
          "  mispredicts         0.0%|"
          "  pipeline restarts   0.0%|"
          "SMT contention        0.0%|");
    check("in one line", topdown_summary(td), "Backend bound 91.5% (memory 58.3%, CPU 33.2%) \xC2\xB7 retiring 8.3% \xC2\xB7 frontend bound 0.1% \xC2\xB7 bad speculation 0.0% \xC2\xB7 SMT contention 0.0%");
    check("none in plain perf stat", std::to_string(topdown_read("{\"counter-value\" : \"5.0\", \"event\" : \"cycles\"}\n").size()), "0");

    if (failed) return 1;
    std::printf("mca: all passed\n");
    return 0;
}

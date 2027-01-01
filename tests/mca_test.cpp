// llvm-mca's input, options and report, and perf's top-down shares
// (mca.hpp, topdown.hpp). The reports are real: tests/cputune/zen5-mca.txt
// is llvm-mca 23.1.5 on a Ryzen 9 9950X3D (-mcpu=native), m1-mca.txt
// Homebrew's llvm-mca 23.1.6 with -mcpu=apple-m1, zen5-pipeline.json
// perf 7.3.6's `perf stat -j -M PipelineL1` and `-M PipelineL2` on the
// same Zen 5 (a loop of dependent double adds: backend bound).
// And two small reports beside them: energy by region, Omniprobe's.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "energy.hpp"
#include "mca.hpp"
#include "omniprobe.hpp"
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
    check("a CPU with a dash in its name", join(mca_flags(std::vector<std::string>{"g++", "-march=skylake-avx512"}, &why)), "-mcpu=skylake-avx512");
    check("a level, and the CPU it is tuned for", join(mca_flags(std::vector<std::string>{"g++", "-march=x86-64-v3", "-mtune=znver4"}, &why)), "-mcpu=znver4");
    check("32-bit Arm Linux", join(mca_flags(std::vector<std::string>{"arm-linux-gnueabihf-g++", "-mcpu=cortex-a72"}, &why)), "-mtriple=arm-linux-gnueabihf -mcpu=cortex-a72");
    check("its version after it, and a level of the architecture", join(mca_flags(std::vector<std::string>{"/usr/bin/arm-linux-gnueabihf-gcc-14", "-march=armv7-a", "-mtune=cortex-a8"}, &why)), "-mtriple=arm-linux-gnueabihf -mcpu=cortex-a8");
    check("PowerPC", join(mca_flags(std::vector<std::string>{"powerpc64le-linux-gnu-gcc", "-mcpu=pwr9"}, &why)), "-mtriple=powerpc64le-linux-gnu -mcpu=pwr9");
    check("one RISC-V compiler for both", join(mca_flags(std::vector<std::string>{"riscv-none-elf-gcc", "-march=rv64gc", "-mtune=sifive-u74"}, &why)), "-mtriple=riscv64-unknown-elf -mcpu=sifive-u74 -mattr=+m,+a,+f,+d,+zicsr,+zifencei,+c");
#if defined(__x86_64__)
    check("this machine's own, named in full", join(mca_flags(std::vector<std::string>{"x86_64-linux-gnu-g++-14"}, &why)), "-mtriple=x86_64-linux-gnu -mcpu=native");
#endif
    const auto elsewhere = [](std::vector<std::string> flags) { mca_elsewhere(&flags); return join(flags); };
    check("another machine's file: not this one's CPU", elsewhere({"-mtriple=x86_64-linux-gnu", "-mcpu=native"}), "-mtriple=x86_64-linux-gnu -mcpu=x86-64");
    check("its target not named", elsewhere({"-mcpu=native"}), "-mcpu=generic");
    check("its CPU named", elsewhere({"-mcpu=znver4"}), "-mcpu=znver4");
    check("no triple in a wrapper's name", join(mca_flags(std::vector<std::string>{"my-gcc"}, &why)), "-mcpu=native");
    check("STM32H7: Cortex-M7", join(mca_flags(std::vector<std::string>{"arm-none-eabi-gcc", "-mcpu=cortex-m7", "-mthumb"}, &why)), "-mtriple=thumbv7em-none-eabi -mcpu=cortex-m7");
    check("RP2040: Cortex-M0+", join(mca_flags(std::vector<std::string>{"/opt/arm/bin/arm-none-eabi-gcc", "-mcpu=cortex-m0plus"}, &why)), "-mtriple=thumbv6m-none-eabi -mcpu=cortex-m0plus");
    check("RP2350: Cortex-M33", join(mca_flags(std::vector<std::string>{"arm-none-eabi-gcc", "-mcpu=cortex-m33"}, &why)), "-mtriple=thumbv8m.main-none-eabi -mcpu=cortex-m33");
    check("clang --target", join(mca_flags(std::vector<std::string>{"clang", "--target=aarch64-apple-macos", "-mcpu=apple-m1"}, &why)), "-mtriple=aarch64-apple-macos -mcpu=apple-m1");
    check("ESP32-C3: RISC-V, no CPU", join(mca_flags(std::vector<std::string>{"riscv32-esp-elf-gcc", "-march=rv32imc_zicsr"}, &why)), "-mtriple=riscv32-unknown-elf -mcpu=sifive-e76 -mattr=+m,+c,+zicsr");
    check("another machine's with no CPU named: one LLVM has times for", join(mca_flags(std::vector<std::string>{"arm-none-eabi-gcc", "-mthumb"}, &why)), "-mtriple=thumbv7m-none-eabi -mcpu=cortex-m3");
    check("llc's own options", join(mca_flags(std::vector<std::string>{"/opt/llvm/bin/llc", "-O2", "-mtriple=riscv64", "-mattr=+v", "-relocation-model=pic", "-o", "-", "a.ll"}, &why)), "-mtriple=riscv64 -mcpu=sifive-u74 -mattr=+v");
    check("llc's -march= is an architecture's name", join(mca_flags(std::vector<std::string>{"llc-21", "-march=riscv32", "-mcpu=sifive-e76", "a.ll"}, &why)), "-march=riscv32 -mcpu=sifive-e76");
    check("llvm-mca's, but for what prints another report", join(mca_flags(std::vector<std::string>{"llvm-mca", "-mtriple=x86_64", "-mcpu=btver2", "-dispatch=2", "-json", "-instruction-tables", "-noalias=false"}, &why)),
          "-mtriple=x86_64 -mcpu=btver2 -dispatch=2 -noalias=false");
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

    check("why there are none: the first line said, after perf's own", topdown_said("blit: groups PipelineL1\n\nblit: said Error: No permission to enable the event.\n"),
          "Error: No permission to enable the event.");
    check("nothing said", topdown_said("blit: groups PipelineL1\n{}\n"), "");

    // Energy: a bin of 100 us with D0 high for its first 30 us and D1 for 20
    // to 50 of it: 50 us are in no region, not none.
    {
        const EnergyReport r = energy_regions("$comment blit ppk2 mode=ampere mv=1000 $end\n$var real 64 a current_uA $end\n$var wire 1 d D0 $end\n$var wire 1 e D1 $end\n$enddefinitions $end\n"
                                              "#90\nr100 a\n#100\n1d\n#120\n1e\n#130\n0d\n#150\n0e\n#190\nr100 a\n",
                                              3300, {});
        char said[96];
        std::snprintf(said, sizeof said, "%zu regions; outside %.0f of %.0f us, %.4f of %.4f uJ", r.regions.size(), r.outside_us, r.span_us, r.outside_uj, r.uj);
        check("energy outside the regions, in a bin partly in them", said, "2 regions; outside 150 of 200 us, 0.0150 of 0.0200 uJ");
    }

    // Omniprobe: a place in a file whose name has a bracket in it is still one link.
    {
        const OpReport r = omniprobe_read("[{\"kernel\":\"k(int*) [clone .kd]\",\"dispatch_id\":1,\"accesses\":[{\"source_file\":\"/p/a (copy).hip\",\"line\":3,\"column\":5,\"memory_space\":\"global\","
                                          "\"access_type\":\"read\",\"execution_count\":1,\"cache_lines_needed\":1,\"cache_lines_used\":4}]}]");
        check("a link to a name with a bracket", omniprobe_report(r, "/p").find("](</p/a (copy).hip#L3>)") != std::string::npos ? "yes" : "no", "yes");
    }

    // What Omniprobe says of a program built without -g, as it wrote it on an MI300X: accesses with no line, and those it left out.
    {
        const std::string left = ",\"unanalyzed_flat_accesses\":1,\"unattributed_accesses\":3072,\"metadata\":{\"gpu_info\":{\"architecture\":\"gfx942\",\"cache_line_size\":128}}";
        const std::string lds = "{\"source_file\":\"<unknown source file>\",\"line\":0,\"column\":0,\"memory_space\":\"lds\",\"access_type\":\"write\",\"execution_count\":1024,\"ir_bytes\":4,\"bank_conflicts\":";
        const OpReport r = omniprobe_read("[{\"kernel\":\"saxpy(int) [clone .kd]\",\"dispatch_id\":1,\"accesses\":[]" + left + "},{\"kernel\":\"tiles(int) [clone .kd]\",\"dispatch_id\":2,\"accesses\":[" + lds + "14336}]" + left + "}]");
        check("Omniprobe: the accesses it left out, of every dispatch", std::to_string(r.unplaced) + " " + std::to_string(r.mixed), "6144 2");
        check("a finding with no line is in no file", r.findings.empty() ? "none" : "[" + r.findings[0].a.file + "] " + std::to_string(r.findings[0].a.conflicts), "[] 14336");
        const std::string md = omniprobe_report(r, "/p");
        auto in = [&md](const char* what) { return std::string(md.find(what) != std::string::npos ? "yes" : "no"); };
        check("its report: no line", in("| no line | tiles | lds write |") + in("unknown source"), "yesno");
        check("its report: what is left out, and why", in("## saxpy(int) (dispatch 1)\n\n- 3,072 accesses left out: no line is known for them (build with `-g`)\n- 1 access left out: made through a pointer"), "yes");
        // With no conflicts that is still no clean bill for the accesses left out.
        const std::string clean = omniprobe_report(omniprobe_read("[{\"kernel\":\"tiles(int)\",\"dispatch_id\":2,\"accesses\":[" + lds + "0}]" + left + "}]"), "/p");
        check("nothing found, with some left out", clean.find("Every access analyzed is coalesced") != std::string::npos ? "yes" : "no", "yes");
        const std::string bare = omniprobe_report(omniprobe_read("[{\"kernel\":\"saxpy(int)\",\"dispatch_id\":1,\"accesses\":[]" + left + "}]"), "/p");
        check("every access left out", bare.find("Nothing is known of the accesses.") != std::string::npos ? "yes" : "no", "yes");
        check("an empty report", omniprobe_read("\n").error, "it wrote an empty report");
    }

    if (failed) return 1;
    std::printf("mca: all passed\n");
    return 0;
}

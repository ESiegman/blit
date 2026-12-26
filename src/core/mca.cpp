#include "mca.hpp"
#include "strutil.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, kIsSpace); }

std::string base_of(std::string_view p) { return std::string(path_base(p)); }

// A level of an architecture ("x86-64-v3", "armv8.2-a", "rv64gc"), which no
// CPU is named by; any other -march= is a CPU's ("skylake-avx512").
bool is_level(std::string_view march) {
    return march == "generic" || march == "x86-64" || march.starts_with("x86-64-") || march.starts_with("rv") || march.starts_with("armv");
}

// The machine a cross compiler's name starts with ("arm-linux-gnueabihf"
// of arm-linux-gnueabihf-g++-14), "" for a compiler named plainly.
std::string named_triple(std::string_view cc) {
    for (const std::string_view tool : {"-gcc", "-g++", "-c++", "-cc", "-clang"})
        if (const size_t at = cc.find(tool); at != std::string_view::npos && cc.substr(0, at).find('-') != std::string_view::npos) return std::string(cc.substr(0, at));
    return {};
}

// Whether a triple is of this machine's own kind of CPU.
bool is_native(std::string_view triple) {
#if defined(__x86_64__)
    return triple.starts_with("x86_64-") || (triple.size() > 4 && triple[0] == 'i' && triple.substr(2).starts_with("86-"));
#elif defined(__aarch64__)
    return triple.starts_with("aarch64-") || triple.starts_with("arm64-");
#else
    return triple.empty();
#endif
}

}  // namespace

std::string mca_input(std::span<const std::string> lines) {
    std::string out;
    for (const std::string& raw : lines) {
        std::string_view l = trim(raw);
        // (A comment: GAS's # and @ (Arm), ; and //; after the code, the
        // same, but not # in an Arm immediate (#4) or a $ x86 one.)
        for (const std::string_view c : {std::string_view("//"), std::string_view(";"), std::string_view(" @ "), std::string_view("\t@ ")})
            if (const size_t at = l.find(c); at != std::string_view::npos) l = trim(l.substr(0, at));
        if (l.starts_with('#') || l.starts_with('@')) continue;
        if (const size_t hash = l.find(" #"); hash != std::string_view::npos && hash + 2 < l.size() && !std::isdigit(static_cast<u8>(l[hash + 2])) && l[hash + 2] != '-')
            l = trim(l.substr(0, hash));
        if (l.empty() || l.starts_with('.')) continue;
        if (l.ends_with(':')) continue;  // (a label: a branch to it is left as a symbol)
        out += std::string(l) + "\n";
    }
    return out;
}

std::vector<std::string> mca_flags(std::span<const std::string> compile, std::string* why) {
    std::vector<std::string> out;
    const std::string cc = compile.empty() ? std::string() : base_of(compile[0]);
    std::string cpu, march, tune, triple;
    bool intel = false, cross = false;
    for (size_t i = 1; i < compile.size(); ++i) {
        const std::string& w = compile[i];
        if (w.starts_with("-mcpu=")) cpu = w.substr(6);
        else if (w.starts_with("-march=")) march = w.substr(7);
        else if (w.starts_with("-mtune=")) tune = w.substr(7);
        else if (w == "-masm=intel") intel = true;
        else if (w.starts_with("--target=")) triple = w.substr(9);
        else if (w == "-target" && i + 1 < compile.size()) triple = compile[++i];
    }
    if (cc.find("xtensa") != std::string::npos) {
        if (why) *why = "llvm-mca has no model of Xtensa (an ESP32's or ESP32-S3's core)";
        return {};
    }
    const bool named = triple.empty();  // (by the compiler, not by a --target=)
    if (named) {
        if (cc.find("arm-none-eabi") != std::string::npos) {
            const std::string c = cpu;
            triple = c == "cortex-m0" || c == "cortex-m0plus" || c == "cortex-m0+" || c == "cortex-m1" ? "thumbv6m-none-eabi"
                     : c == "cortex-m33" || c == "cortex-m35p" || c == "cortex-m55" || c == "cortex-m85" ? "thumbv8m.main-none-eabi"
                     : c == "cortex-m4" || c == "cortex-m7" ? "thumbv7em-none-eabi"
                                                             : "thumbv7m-none-eabi";
        } else if (cc.find("aarch64") != std::string::npos) {
            triple = "aarch64-linux-gnu";
        } else if (cc.find("riscv32") != std::string::npos) {
            triple = "riscv32-unknown-elf";
        } else if (cc.find("riscv64") != std::string::npos) {
            triple = "riscv64-unknown-linux-gnu";
        } else if (cc.starts_with("riscv-")) {  // (one compiler for both: -march= says which)
            triple = march.starts_with("rv64") ? "riscv64-unknown-elf" : "riscv32-unknown-elf";
        } else {
            triple = named_triple(cc);
        }
    }
    cross = !triple.empty() && !(named && is_native(triple));
    if (!triple.empty()) out.push_back("-mtriple=" + triple);
    // The CPU: -mcpu= (Arm's, RISC-V's), else x86's -march= or -mtune=;
    // native, or none on a native build, is this machine's own.
    std::string model = !cpu.empty() ? cpu : !march.empty() && !is_level(march) ? march : tune;
    if (is_level(model)) model.clear();
    if (model.empty() && !cross) model = "native";
    if (model == "cortex-m0plus") model = "cortex-m0plus";
    if (!model.empty()) out.push_back("-mcpu=" + model);
    if (intel) out.push_back("-x86-asm-syntax=intel");
    return out;
}

bool mca_summary(std::string_view report, McaSummary* out) {
    *out = {};
    bool any = false, in_bottlenecks = false, last_dropped = false;
    while (!report.empty()) {
        const size_t nl = report.find('\n');
        const std::string_view raw = report.substr(0, nl);
        report.remove_prefix(nl == std::string_view::npos ? report.size() : nl + 1);
        const std::string_view l = trim(raw);
        auto value = [&](std::string_view key) -> std::string_view {
            if (!l.starts_with(key)) return {};
            return trim(l.substr(key.size()));
        };
        if (auto v = value("Iterations:"); !v.empty()) out->iterations = std::strtoull(std::string(v).c_str(), nullptr, 10), any = true;
        else if (auto v2 = value("Instructions:"); !v2.empty()) out->instructions = std::strtoull(std::string(v2).c_str(), nullptr, 10);
        else if (auto v3 = value("Total Cycles:"); !v3.empty()) out->cycles = std::strtoull(std::string(v3).c_str(), nullptr, 10);
        else if (auto v4 = value("Total uOps:"); !v4.empty()) out->uops = std::strtoull(std::string(v4).c_str(), nullptr, 10);
        else if (auto v5 = value("Dispatch Width:"); !v5.empty()) out->dispatch = std::strtod(std::string(v5).c_str(), nullptr);
        else if (auto v6 = value("IPC:"); !v6.empty()) out->ipc = std::strtod(std::string(v6).c_str(), nullptr);
        else if (auto v7 = value("Block RThroughput:"); !v7.empty()) out->rthroughput = std::strtod(std::string(v7).c_str(), nullptr);
        else if (l.starts_with("No resource or data dependency bottlenecks discovered")) out->none = true;
        else if (l.starts_with("Throughput Bottlenecks:")) in_bottlenecks = true;
        else if (in_bottlenecks) {
            if (l.empty()) {
                in_bottlenecks = false;
                continue;
            }
            // "Resource Pressure       [ 34.29% ]", "- Zn5FPP1  [ 34.29% ]", "Data Dependencies:      [ 0.00% ]"
            const size_t open = l.find('['), close = l.find(']');
            if (open == std::string_view::npos || close == std::string_view::npos) continue;
            const std::string pct(trim(l.substr(open + 1, close - open - 1)));
            std::string name(trim(l.substr(0, open)));
            if (name.ends_with(':')) name.pop_back();
            if (std::strtod(pct.c_str(), nullptr) <= 0) {
                if (!name.starts_with("- ")) last_dropped = true;
                continue;
            }
            if (name.starts_with("- ")) {  // (what the one above it comes from: its resources, its kinds of dependency)
                if (!out->bottlenecks.empty() && !last_dropped) {
                    std::string& b = out->bottlenecks.back();
                    b += b.find(": ") == std::string::npos ? ": " + name.substr(2) : ", " + name.substr(2);
                }
                continue;
            }
            last_dropped = false;
            out->bottlenecks.push_back(name + " " + pct);
        }
    }
    return any;
}

std::string mca_line(const McaSummary& s) {
    char buf[128];
    const double per = s.iterations ? static_cast<double>(s.cycles) / static_cast<double>(s.iterations) : s.rthroughput;
    std::snprintf(buf, sizeof buf, "%.2f cycles an iteration (at best %.2f) \xC2\xB7 IPC %.2f", per, s.rthroughput, s.ipc);
    std::string out = buf;
    if (!s.bottlenecks.empty()) {
        out += " \xC2\xB7 bottleneck: ";
        for (size_t i = 0; i < s.bottlenecks.size(); ++i) out += (i ? "; " : "") + s.bottlenecks[i];
    } else if (s.none) {
        out += " \xC2\xB7 no resource or data dependency bottleneck";
    }
    return out;
}

}  // namespace blit

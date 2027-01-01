#include "mca.hpp"
#include "runlines.hpp"
#include "strutil.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <iterator>
#include <utility>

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
    return triple == "x86_64" || triple.starts_with("x86_64-") || (triple.size() > 4 && triple[0] == 'i' && triple.substr(2).starts_with("86-"));
#elif defined(__aarch64__)
    return triple == "aarch64" || triple.starts_with("aarch64-") || triple.starts_with("arm64-");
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

std::string mca_plain_cpu(std::string_view triple) {
    const auto of = [&](std::string_view arch) { return triple.starts_with(arch); };
    if (of("x86_64") || of("i386") || of("i486") || of("i586") || of("i686")) return "x86-64";
    // (LLVM's plain RISC-V core has had times only since LLVM 21, its plain Arm one has none.)
    if (of("riscv64")) return "sifive-u74";
    if (of("riscv32")) return "sifive-e76";
    if (of("thumbv8.1m")) return "cortex-m55";
    if (of("thumbv8m.main")) return "cortex-m33";
    if (of("thumbv7em")) return "cortex-m4";
    if (of("thumbv7m")) return "cortex-m3";
    if (of("thumbv6m") || of("thumbv8m")) return "generic";  // (LLVM has no times for these: it says so)
    if (of("armv8") || of("thumbv8")) return "cortex-a57";
    if (of("arm") && !of("arm64")) return "cortex-a9";
    if (of("thumb")) return "cortex-a9";
    if (of("powerpc64le")) return "ppc64le";
    if (of("powerpc64")) return "ppc64";
    if (of("s390x")) return "z14";
    return "generic";
}

void mca_elsewhere(std::vector<std::string>* flags) {
    std::string triple;
    for (const std::string& f : *flags)
        if (f.starts_with("-mtriple=")) triple = f.substr(9);
    std::ranges::replace(*flags, std::string("-mcpu=native"), "-mcpu=" + mca_plain_cpu(triple));
}

std::vector<std::string> mca_flags(std::span<const std::string> compile, std::string* why) {
    std::vector<std::string> out;
    const std::string cc = compile.empty() ? std::string() : base_of(compile[0]);
    const bool mca = cc.starts_with("llvm-mca"), llvm = mca || cc.starts_with("llvm-mc") || cc == "llc" || cc.starts_with("llc-") || cc == "opt" || cc.starts_with("opt-");
    std::string cpu, march, tune, triple, arch, attrs;
    std::vector<std::string> others;
    bool intel = false, cross = false;
    const auto attrs_more = [&](std::string_view more) {
        if (!more.empty()) attrs += (attrs.empty() ? "" : ",") + std::string(more);
    };
    const std::vector<std::string> words = compile.empty() ? std::vector<std::string>{} : llvm ? llvm_options(compile.subspan(1)) : std::vector<std::string>(compile.begin() + 1, compile.end());
    for (size_t i = 0; i < words.size(); ++i) {
        const std::string& w = words[i];
        if (w.starts_with("-mcpu=")) cpu = w.substr(6);
        else if (w.starts_with("-march=")) (llvm && !w.starts_with("-march=rv") ? arch : march) = w.substr(7);
        else if (w.starts_with("-mtune=")) tune = w.substr(7);
        else if (w.starts_with("-mattr=")) attrs_more(std::string_view(w).substr(7));
        else if (w == "-masm=intel" || w == "-x86-asm-syntax=intel") intel = true;
        else if (w.starts_with("--target=")) triple = w.substr(9);
        else if (w.starts_with("-mtriple=")) triple = w.substr(9);
        else if ((w == "-target" || w == "-triple") && i + 1 < words.size()) triple = words[++i];
        else if (w == "-arch" && i + 1 < words.size()) triple = words[++i] + "-apple-macosx";  // (Apple's compilers)
        else if (mca && w.starts_with('-')) others.push_back(w);
    }
    if (cc.find("xtensa") != std::string::npos) {
        if (why) *why = "llvm-mca has no model of Xtensa (an ESP32's or ESP32-S3's core)";
        return {};
    }
    if (triple.empty() && !llvm) {  // (named by the compiler, not by a --target=)
        if (cc.find("arm-none-eabi") != std::string::npos) triple = cortex_m_triple(cpu);
        else if (cc.find("aarch64") != std::string::npos) triple = "aarch64-linux-gnu";
        else if (cc.find("riscv32") != std::string::npos) triple = "riscv32-unknown-elf";
        else if (cc.find("riscv64") != std::string::npos) triple = "riscv64-unknown-linux-gnu";
        else if (cc.starts_with("riscv-")) triple = march.starts_with("rv64") ? "riscv64-unknown-elf" : "riscv32-unknown-elf";  // (one compiler for both: -march= says which)
        else triple = named_triple(cc);
    }
    cross = !arch.empty() || (!triple.empty() && !is_native(triple));
    if (!triple.empty()) out.push_back("-mtriple=" + triple);
    if (!arch.empty()) out.push_back("-march=" + arch);
    // The CPU: -mcpu= (Arm's, RISC-V's), else x86's -march= or -mtune=;
    // native, or none on a native build, is this machine's own.
    std::string model = !cpu.empty() ? cpu : !march.empty() && !is_level(march) ? march : tune;
    if (is_level(model) && (cpu.empty() || !(llvm || cpu.starts_with("x86-64")))) model.clear();
    if (model.empty()) model = !cross ? "native" : mca_plain_cpu(arch.empty() || arch == "x86" ? triple : arch == "x86-64" ? "x86_64" : std::string_view(arch));
    out.push_back("-mcpu=" + model);
    if (march.starts_with("rv")) attrs_more(riscv_attrs(march));
    if (!attrs.empty()) out.push_back("-mattr=" + attrs);
    if (intel) out.push_back("-x86-asm-syntax=intel");
    // (Of llvm-mca's own, not those that print another report than the one read here.)
    static constexpr std::string_view kNot[] = {"-o", "-json", "-instruction-tables", "-all-views", "-summary-view"};
    for (std::string& w : others)
        if (std::ranges::find(kNot, llvm_option_name(w)) == std::end(kNot)) out.push_back(std::move(w));
    return out;
}

std::vector<std::string> mca_views(std::span<const std::string> flags) {
    std::vector<std::string> out;
    for (const std::string_view v : {"-iterations=100", "-bottleneck-analysis", "-timeline", "-timeline-max-iterations=3"})
        if (std::ranges::none_of(flags, [&](const std::string& f) { return llvm_option_name(f) == llvm_option_name(v); })) out.emplace_back(v);
    return out;
}

McaSource mca_source(std::string_view text, const McaAsk& ask) {
    static constexpr std::string_view kTools[] = {"llvm-mca", "llvm-mc", "clang"};
    McaSource out;
    const AsmTarget is = asm_target(text);
    const std::vector<ToolRun> runs = tool_runs(text, kTools);
    const ToolRun* const run = tool_run_for(runs, ask.chosen ? 0 : ask.from + 1);
    const auto names = [](const std::vector<std::string>& words, std::initializer_list<std::string_view> options) {
        return std::ranges::any_of(words, [&](const std::string& w) { return std::ranges::any_of(options, [&](std::string_view o) { return w.starts_with(o); }); });
    };
    std::vector<std::string> words;
    // (An assembler's own command, NASM's, has nothing llvm-mca is told by.)
    const std::string cc = ask.compile.empty() ? std::string() : base_of(ask.compile[0]);
    const bool command = !cc.empty() && !cc.starts_with("nasm") && !cc.starts_with("yasm") && !cc.starts_with("ml");
    if (run) {
        words = run->words, out.by = run->said();
        if (words[0] == "clang") words.insert(words.end(), ask.extra.begin(), ask.extra.end());
        else llvm_options_add(&words, ask.extra);
        if (!names(words, {"-mtriple=", "-march=", "--target", "-target", "-triple"}) && !is.triple.empty()) words.insert(words.begin() + 1, "-mtriple=" + is.triple);
    } else if (command) {
        words = ask.compile, out.by = "its compile command";
        words.insert(words.end(), ask.extra.begin(), ask.extra.end());
    } else {
        words = {"clang"};
        if (!is.triple.empty()) words.push_back("-mtriple=" + is.triple);
        if (!is.attrs.empty() && !names(ask.extra, {"-march=", "-mcpu=", "-mattr=", "-mtriple=", "--target", "-target"})) words.push_back("-mattr=" + is.attrs);
        if (!is.cpu.empty()) words.push_back("-mcpu=" + is.cpu);
        words.insert(words.end(), ask.extra.begin(), ask.extra.end());
        out.guessed = !is.triple.empty() && !names(ask.extra, {"-mtriple=", "--target", "-target"});
        out.by = out.guessed ? "read as " + is.name : "the options set for it";
        if (is.triple.empty() && !names(words, {"-mtriple=", "--target", "-target"})) {
            out.why = "What CPU it is for is not told by its text: name it, as -mtriple=riscv64 -mcpu=sifive-u74, with \xE2\x80\x9C" "Change the compiler's options for the assembly\xE2\x80\xA6\xE2\x80\x9D";
            return out;
        }
    }
    if (is.intel && !names(words, {"-x86-asm-syntax="})) words.emplace_back("-x86-asm-syntax=intel");
    out.flags = mca_flags(words, &out.why);
    if (!out.why.empty()) return out;
    if (ask.far) mca_elsewhere(&out.flags);
    for (const std::string& f : out.flags)
        if (out.guessed && f.starts_with("-mcpu=")) out.by += " for " + (f == "-mcpu=native" ? std::string("this machine's CPU") : f == "-mcpu=generic" || f == "-mcpu=x86-64" ? "LLVM's plain model" : f.substr(6));
    std::string triple = is.triple;
    for (const std::string& f : out.flags)
        if (f.starts_with("-mtriple=")) triple = f.substr(9);
    const std::vector<AsmStatement> all = asm_statements(text, triple, is.nasm);
    const auto [from, to] = ask.chosen ? std::pair{ask.from, ask.to} : asm_block(all, ask.from);
    out.piece = asm_piece(all, from, to);
    if (!out.piece.count) out.why = "No instructions there: choose lines of the file that have some";
    return out;
}

std::string mca_error(std::string_view err, std::span<const u32> line) {
    std::string first;
    for (const std::string_view l : str_lines(err)) {
        const size_t at = l.find("error: ");
        if (at == std::string_view::npos) {
            if (first.empty() && !trim(l).empty() && l.find("(ignoring ") == std::string_view::npos) first = trim(l);
            continue;
        }
        std::string said(trim(l.substr(at + 7)));
        if (said.starts_with("unable to find instruction-level scheduling")) said += " Name a CPU it has with -mcpu=, in the options set for the file.";
        // ("FILE:LINE:COLUMN: error: ...")
        const std::vector<std::string_view> parts = str_split(l.substr(0, at), ':');
        if (parts.size() < 4) return said;
        const size_t n = std::strtoull(std::string(parts[parts.size() - 3]).c_str(), nullptr, 10);
        return n && n <= line.size() ? "line " + std::to_string(line[n - 1] + 1) + ": " + said : said;
    }
    if (first.starts_with("llvm-mca: ")) first.erase(0, 10);
    return first.empty() ? "it failed" : first;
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

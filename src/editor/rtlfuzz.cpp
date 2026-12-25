#include "rtlfuzz.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <set>

#include "strutil.hpp"

namespace blit {

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A word of a name that is a clock's: clk, clock or aclk, with a number or
// a frequency after it or not (clk0, clk100mhz).
bool clock_word(std::string_view w) {
    for (const std::string_view c : {"clk", "clock", "aclk"}) {
        if (!w.starts_with(c)) continue;
        std::string_view rest = w.substr(c.size());
        while (!rest.empty() && std::isdigit(static_cast<unsigned char>(rest.front()))) rest.remove_prefix(1);
        if (rest.empty() || (rest.size() < w.size() - c.size() && (rest == "m" || rest == "mhz"))) return true;
    }
    return false;
}

// By its words: the first or the last is a clock's (an i for "input" beside
// it passed over), and none says that it is about one, not one (clk_en, clk_sel).
bool is_clock(const std::string& name) {
    static constexpr std::string_view kAbout[] = {"en", "ena", "enable", "enabled", "ce", "sel", "select", "gate", "gated", "valid", "ok", "ready", "rdy", "lock", "locked", "req", "ack", "stop",
                                                  "rst", "rstn", "reset", "resetn", "arst"};
    const std::string n = lower(name);
    std::vector<std::string_view> words;
    for (const std::string_view w : str_split(n, '_'))
        if (!w.empty()) words.push_back(w);
    if (words.size() > 1 && words.front() == "i") words.erase(words.begin());
    if (words.size() > 1 && words.back() == "i") words.pop_back();
    if (words.empty() || !(clock_word(words.front()) || clock_word(words.back()))) return false;
    return std::ranges::none_of(words, [](std::string_view w) {
        while (!w.empty() && std::isdigit(static_cast<unsigned char>(w.back()))) w.remove_suffix(1);
        return std::ranges::find(kAbout, w) != std::end(kAbout);
    });
}

bool is_reset(const std::string& name, bool* low) {
    const std::string n = lower(name);
    const bool named = n == "rst" || n == "reset" || n == "rst_n" || n == "resetn" || n == "reset_n" || n == "aresetn" || n == "areset_n" || n == "areset" || n == "i_rst" ||
                       n == "rst_i" || n == "rst_ni" || n.starts_with("rst_") || n.ends_with("_rst") || n.ends_with("_rst_n") || n.ends_with("_reset") || n.ends_with("_resetn");
    if (named) *low = n.ends_with("_n") || n.ends_with("resetn") || n.ends_with("_ni") || n.ends_with("_b");
    return named;
}

std::string replaced(std::string s, std::string_view what, std::string_view with) {
    for (size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + with.size())) s.replace(at, what.size(), with);
    return s;
}

constexpr std::string_view kHarness = R"CPP(// Written by blit ("Fuzz the design"): a coverage-guided fuzzer of @TOP@,
// as RFUZZ does it. Each input is @CYCLES@ clock cycles of @PER@ bytes,
// driving the inputs; an input that reaches a branch none before did is
// kept, and mutated in turn. Run: fuzz SECONDS [SEED].
#include <fcntl.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <type_traits>
#include <vector>

#include "V@TOP@.h"
#include "V@TOP@__Syms.h"
#include "V@TOP@___024root.h"
#include "verilated.h"
#include "verilated_cov.h"
#include "verilated_vcd_c.h"

namespace {

constexpr int kCycles = @CYCLES@, kPer = @PER@;
// The coverage counters: the model's own (Verilator 5.054 on, which keeps
// them in each module's object; the design's modules are inlined into it),
// else the symbol table's (before).
template <class R, class S>
auto cov_counts(R* r, S*, int) -> decltype((r->__Vcoverage)) { return r->__Vcoverage; }
template <class R, class S>
auto cov_counts(R*, S* s, long) -> decltype((s->__Vcoverage)) { return s->__Vcoverage; }
using CovArray = std::remove_reference_t<decltype(cov_counts((V@TOP@___024root*)nullptr, (V@TOP@__Syms*)nullptr, 0))>;
constexpr size_t kPoints = std::extent<CovArray>::value;  // (C++14: what Verilator builds with on a Mac)
struct Port { int at, bytes; };
const Port kPorts[] = {@PORTS@};
const uint64_t kConstants[] = {@CONSTANTS@};

void drive(V@TOP@& t, const uint8_t* b) {
@DRIVE@}

struct Ran {
    std::vector<uint8_t> hit;
    bool failed = false;
    int cycle = -1;
};

// One input: the reset held for two cycles, then its cycles. The model's
// coverage counts on from what they were.
Ran cycles(V@TOP@& t, VerilatedContext* ctx, const std::vector<uint8_t>& in, VerilatedVcdC* wave) {
    Ran r;
    uint64_t now = ctx->time();
    auto step = [&] {
        t.eval();
        if (wave) wave->dump(now);
        now += 5;
        ctx->time(now);
    };
    std::vector<uint8_t> zero(kPer, 0);
    for (int c = 0; c < 2; ++c) {  // (reset held)
        drive(t, zero.data());
@RESET_ON@@CLOCK_LO@        step();
@CLOCK_HI@        step();
    }
@RESET_OFF@    const int n = static_cast<int>(in.size() / kPer);
    for (int c = 0; c < n; ++c) {
        drive(t, in.data() + c * kPer);
@CLOCK_LO@        step();
@CLOCK_HI@        step();
        if (ctx->gotError() || ctx->gotFinish()) {
            r.failed = ctx->gotError();
            r.cycle = c;
            break;
        }
    }
    r.hit.resize(kPoints);
    const auto& counts = cov_counts(t.rootp, t.rootp->vlSymsp, 0);
    for (size_t i = 0; i < kPoints; ++i) r.hit[i] = counts[i] > 0;
    return r;
}

// One input in a model of its own (a context of its own: one model each
// with coverage), its waves written where vcd says.
Ran run(const std::vector<uint8_t>& in, const char* vcd = nullptr) {
    VerilatedContext ctx;
    ctx.fatalOnError(false);
    Verilated::threadContextp(&ctx);  // (where $error and $stop say so)
    if (vcd) ctx.traceEverOn(true);
    V@TOP@ t{&ctx, "TOP"};
    std::unique_ptr<VerilatedVcdC> wave;
    if (vcd) {
        wave = std::make_unique<VerilatedVcdC>();
        t.trace(wave.get(), 99);
        wave->open(vcd);
    }
    Ran r = cycles(t, &ctx, in, wave.get());
    t.final();
    if (wave) wave->close();
    return r;
}

}  // namespace

int main(int argc, char** argv) {
    const double seconds = argc > 1 ? std::atof(argv[1]) : 60;
    std::mt19937_64 rng(argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 1);
    std::vector<std::vector<uint8_t>> corpus{std::vector<uint8_t>(static_cast<size_t>(kCycles * kPer), 0)};
    std::vector<uint8_t> total(kPoints, 0);
    std::vector<std::vector<uint8_t>> failing;
    std::set<int> failing_cycles;
    size_t covered = 0, runs = 0, fails = 0;
    const auto t0 = std::chrono::steady_clock::now();
    const int devnull = open("/dev/null", O_WRONLY), out = dup(1);
    FILE* csv = std::fopen("coverage.csv", "w");
    if (csv) std::fprintf(csv, "seconds,runs,covered,points\n");
    double said = -1;
    auto say = [&](double now) {
        std::printf("fuzz: %.0f s, %zu runs, %zu of %zu points, %zu kept, %zu failing\n", now, runs, covered, kPoints, corpus.size(), fails);
        std::fflush(stdout);
    };
    for (;;) {
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (now >= seconds) break;
        std::vector<uint8_t> in = runs == 0 ? corpus[0] : corpus[rng() % corpus.size()];
        if (runs > 0 && kPer > 0) {
            const int n = 1 + static_cast<int>(rng() % 4);
            for (int k = 0; k < n; ++k) {
                const size_t at = rng() % in.size();
                switch (rng() % 5) {
                    case 0: in[at] ^= static_cast<uint8_t>(1u << (rng() % 8)); break;
                    case 1: in[at] = static_cast<uint8_t>(rng()); break;
                    case 2: in[at] = in[rng() % in.size()]; break;
                    default: {  // (one of the design's constants, into an input at a cycle)
                        if (!sizeof(kConstants) || !kConstants[0]) break;
                        const Port& p = kPorts[rng() % (sizeof(kPorts) / sizeof(kPorts[0]))];
                        const uint64_t v = kConstants[rng() % (sizeof(kConstants) / sizeof(kConstants[0]))];
                        const size_t c = rng() % kCycles;
                        for (int i = 0; i < p.bytes && i < 8; ++i) in[c * kPer + p.at + i] = static_cast<uint8_t>(v >> (8 * i));
                    }
                }
            }
        }
        std::fflush(stdout);
        dup2(devnull, 1);  // (an assertion's message, said once its input is replayed)
        const Ran r = run(in);
        std::fflush(stdout);
        dup2(out, 1);
        ++runs;
        bool fresh = false;
        for (size_t i = 0; i < kPoints; ++i)
            if (r.hit[i] && !total[i]) total[i] = 1, ++covered, fresh = true;
        if (fresh) {
            corpus.push_back(in);
            if (csv) std::fprintf(csv, "%.3f,%zu,%zu,%zu\n", now, runs, covered, kPoints), std::fflush(csv);
        }
        if (r.failed) {
            ++fails;
            if (failing.size() < 10 && failing_cycles.insert(r.cycle).second) {
                std::vector<uint8_t> cut(in.begin(), in.begin() + static_cast<std::ptrdiff_t>((r.cycle + 1) * kPer));
                failing.push_back(cut);
                const std::string name = "crash-" + std::to_string(failing.size()) + ".bin";
                if (FILE* f = std::fopen(name.c_str(), "wb")) std::fwrite(cut.data(), 1, cut.size(), f), std::fclose(f);
            }
        }
        if (now - said >= 1) said = now, say(now);
    }
    const double end = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (csv) std::fprintf(csv, "%.3f,%zu,%zu,%zu\n", end, runs, covered, kPoints), std::fclose(csv);
    say(end);
    // The corpus's coverage, for the sources' gutters: each input in turn
    // in one model, its counts adding up.
    {
        VerilatedContext all;
        all.fatalOnError(false);
        Verilated::threadContextp(&all);
        V@TOP@ t{&all, "TOP"};
        dup2(devnull, 1);
        for (const auto& in : corpus) {
            all.gotError(false), all.gotFinish(false);
            cycles(t, &all, in, nullptr);
        }
        std::fflush(stdout);
        dup2(out, 1);
        all.coveragep()->write("coverage.dat");
        t.final();
    }
    // The shortest failing input again, its message said and its waves written.
    if (!failing.empty()) {
        size_t k = 0;
        for (size_t i = 1; i < failing.size(); ++i)
            if (failing[i].size() < failing[k].size()) k = i;
        const std::string name = "crash-" + std::to_string(k + 1);
        std::printf("fuzz: %zu inputs failed; the shortest, %s.bin (%zu cycles), again:\n", fails, name.c_str(), failing[k].size() / kPer);
        std::fflush(stdout);
        run(failing[k], (name + ".vcd").c_str());
        std::fflush(stdout);
        std::printf("counterexample trace: %s.vcd\n", name.c_str());
        return 1;
    }
    return 0;
}
)CPP";

}  // namespace

FuzzPlan fuzz_plan(const std::string& top, const std::vector<std::pair<std::string, int>>& inputs) {
    FuzzPlan p;
    p.top = top;
    for (const auto& [name, width] : inputs) {
        bool low = false;
        if (width == 1 && is_clock(name)) {
            p.clocks.push_back(name);
        } else if (width == 1 && p.reset.empty() && is_reset(name, &low)) {
            p.reset = name, p.reset_low = low;
        } else if (width <= 0) {
            p.skipped.push_back(name);
        } else {
            p.inputs.push_back({name, static_cast<u32>(width)});
        }
    }
    return p;
}

std::vector<u64> fuzz_constants(std::string_view src) {
    std::set<u64> seen;
    std::vector<u64> out;
    auto add = [&](u64 v) {
        if (out.size() < 256 && seen.insert(v).second) out.push_back(v);
    };
    for (size_t i = 0; i < src.size(); ++i) {
        // (A comment skipped.)
        if (src[i] == '/' && i + 1 < src.size() && src[i + 1] == '/') {
            while (i < src.size() && src[i] != '\n') ++i;
            continue;
        }
        if (src[i] == '\'' && i + 1 < src.size()) {
            size_t j = i + 1;
            if (j < src.size() && (src[j] == 's' || src[j] == 'S')) ++j;
            if (j >= src.size()) continue;
            const char b = static_cast<char>(std::tolower(static_cast<unsigned char>(src[j])));
            const int base = b == 'h' ? 16 : b == 'b' ? 2 : b == 'o' ? 8 : b == 'd' ? 10 : 0;
            if (!base) continue;
            u64 v = 0;
            bool any = false;
            for (++j; j < src.size(); ++j) {
                const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(src[j])));
                if (c == '_') continue;
                int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c == 'x' || c == 'z' || c == '?' ? 0 : -1;
                if (d < 0 || d >= base) break;
                v = v * static_cast<u64>(base) + static_cast<u64>(d), any = true;
            }
            if (any) add(v);
            i = j - 1;
            continue;
        }
        // (A plain number, not part of a name nor a sized literal's width.)
        if (std::isdigit(static_cast<unsigned char>(src[i])) && (i == 0 || !(std::isalnum(static_cast<unsigned char>(src[i - 1])) || src[i - 1] == '_' || src[i - 1] == '\''))) {
            size_t j = i;
            u64 v = 0;
            while (j < src.size() && std::isdigit(static_cast<unsigned char>(src[j]))) v = v * 10 + static_cast<u64>(src[j++] - '0');
            if (j < src.size() && src[j] == '\'') {  // (a width: its literal comes next)
                i = j - 1;
                continue;
            }
            if (v >= 2 && v < (1ull << 32) && !(j < src.size() && (std::isalpha(static_cast<unsigned char>(src[j])) || src[j] == '.'))) add(v);
            i = j - 1;
        }
    }
    return out;
}

std::string fuzz_harness(const FuzzPlan& p, const std::vector<u64>& constants) {
    std::string drive, ports;
    u32 at = 0;
    for (const FuzzPort& in : p.inputs) {
        const u32 bytes = (in.width + 7) / 8;
        char line[512];
        if (in.width <= 64) {
            const unsigned long long mask = in.width == 64 ? ~0ull : (1ull << in.width) - 1;
            std::snprintf(line, sizeof line, "    { uint64_t v = 0; std::memcpy(&v, b + %u, %u); t.%s = v & 0x%llxull; }\n", at, bytes, in.name.c_str(), mask);
        } else {
            const u32 words = (in.width + 31) / 32;
            std::snprintf(line, sizeof line, "    for (int i = 0; i < %u; ++i) { uint32_t v = 0; std::memcpy(&v, b + %u + 4 * i, i * 4 + 4 <= %u ? 4 : %u - i * 4); t.%s[i] = v; }\n", words, at, bytes,
                          bytes, in.name.c_str());
        }
        drive += line;
        ports += (ports.empty() ? "" : ", ") + std::string("{") + std::to_string(at) + ", " + std::to_string(bytes) + "}";
        at += bytes;
    }
    if (ports.empty()) ports = "{0, 0}";
    if (drive.empty()) drive = "    (void)t, (void)b;\n";
    std::string consts;
    for (const u64 v : constants) consts += (consts.empty() ? "" : ", ") + std::to_string(v) + "ull";
    if (consts.empty()) consts = "0";
    std::string lo, hi;
    for (const std::string& c : p.clocks) lo += "        t." + c + " = 0;\n", hi += "        t." + c + " = 1;\n";
    const std::string on = p.reset.empty() ? std::string() : "        t." + p.reset + " = " + (p.reset_low ? "0" : "1") + ";\n";
    const std::string off = p.reset.empty() ? std::string() : "    t." + p.reset + " = " + (p.reset_low ? "1" : "0") + ";\n";
    std::string s(kHarness);
    s = replaced(s, "@TOP@", p.top);
    s = replaced(s, "@CYCLES@", std::to_string(p.cycles));
    s = replaced(s, "@PER@", std::to_string(at));
    s = replaced(s, "@PORTS@", ports);
    s = replaced(s, "@CONSTANTS@", consts);
    s = replaced(s, "@DRIVE@", drive);
    s = replaced(s, "@RESET_ON@", on);
    s = replaced(s, "@RESET_OFF@", off);
    s = replaced(s, "@CLOCK_LO@", lo);
    s = replaced(s, "@CLOCK_HI@", hi);
    return s;
}

}  // namespace blit

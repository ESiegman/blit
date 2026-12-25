// Nsight Compute's reports read (src/editor/ncureport.hpp) and compared
// (src/editor/compute.hpp): reports made here, field by field, as its
// published .proto files number them; no NVIDIA software is needed.
//   ncureport_test             the checks
//   ncureport_test make DIR    the reports tests/drive/compute.py opens:
//                              DIR/before.ncu-rep, DIR/after.ncu-repz
//   ncureport_test show FILE   what is read of a report
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>

#include <zstd.h>

#include "compute.hpp"
#include "ncureport.hpp"
#include "sql.hpp"

using namespace blit;

namespace {

int failed = 0;
void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("%s:\n  got  %s\n  want %s\n", what, got.c_str(), want.c_str());
}
void check(const char* what, bool ok) {
    if (!ok) ++failed, std::printf("%s: no\n", what);
}

// --- Protocol Buffers written.
std::string varint(u64 v) {
    std::string s;
    for (; v >= 0x80; v >>= 7) s += static_cast<char>(v | 0x80);
    return s + static_cast<char>(v);
}
std::string num(u32 field, u64 v) { return varint(field << 3) + varint(v); }
std::string str(u32 field, const std::string& b) { return varint(field << 3 | 2) + varint(b.size()) + b; }
std::string real(u32 field, double v) {
    std::string b(8, '\0');
    std::memcpy(b.data(), &v, 8);
    return varint(field << 3 | 1) + b;
}
std::string sized(const std::string& b) {
    std::string n(4, '\0');
    for (int i = 0; i < 4; ++i) n[static_cast<size_t>(i)] = static_cast<char>(b.size() >> (8 * i));
    return n + b;
}

// --- A report's parts.
struct Kernel {
    std::string name;
    std::vector<std::pair<std::string, double>> values;
    std::string advice;
    bool slow = false;
    std::string cache = "PREFER_SHARED";
};
std::vector<std::string> names;  // (the string table)
u64 id_of(const std::string& name) {
    for (size_t i = 0; i < names.size(); ++i)
        if (names[i] == name) return i;
    names.push_back(name);
    return names.size() - 1;
}
std::string metric(const std::string& name, const std::string& label, const std::string& more = {}) { return str(1, name) + str(2, label) + more; }
std::string named(const std::string& name) { return str(2, str(1, name)); }  // (a roofline value: a metric)

std::string filter(u32 lo, u32 hi) { return num(1, lo) + (hi ? num(2, hi) : std::string()); }

std::vector<std::string> sections() {
    const std::string speed = str(1, "SpeedOfLight") + str(2, "GPU Speed Of Light Throughput") + num(3, 10) +
                              str(4, str(2, metric("gpu__time_duration.sum", "Duration")) + str(2, metric("sm__cycles_elapsed.avg.per_second", "SM Frequency"))) +
                              str(5, str(1, str(2, str(1, "Throughput") + str(5, metric("sm__throughput.avg.pct_of_peak_sustained_elapsed", "Compute (SM) [%]")) + num(6, 1) +
                                                         str(5, metric("gpu__dram_throughput.avg.pct_of_peak_sustained_elapsed", "Memory [%]"))) )) +
                              str(5, str(1, str(1, str(1, "Newer chips only") + str(5, metric("gpu__time_duration.sum", "Never shown"))) + str(200, filter(90, 0))));
    const std::string launch = str(1, "LaunchStats") + str(2, "Launch Statistics") + num(3, 20) +
                               str(4, str(2, metric("launch__grid_size", "Grid Size")) + str(2, metric("launch__func_cache_config", "Cache Mode")) +
                                          str(2, metric("launch__old_name", "Threads", str(7, str(1, "launch__thread_count") + str(3, filter(80, 89)))))) +
                               str(5, str(1, str(8, str(1, "Clocks") + str(2, str(1, str(1, "avg") ) + str(1, str(1, "max"))) + str(3, str(1, metric("sm__cycles_active", "SM Active")))))) +
                               str(5, str(1, str(9, str(1, "Opcodes") + str(5, metric("sass__inst_executed_per_opcode", "Opcodes")))));
    const std::string roof = str(1, "Roofline") + str(2, "Roofline Model") + num(3, 30) +
                             str(5, str(1, str(6, str(1, "Single Precision") +
                                                      str(4, str(1, str(3, str(1, metric("peak_flop", "")) + str(2, metric("clock", "")))) + str(2, named("peak_bytes")) + str(3, str(1, "DRAM"))) +
                                                      str(5, str(1, named("flops")) + str(2, named("bytes")) + str(3, str(1, "DRAM")))))) +
                             str(10, str(1, str(1, "ipc") + str(2, "(insts + 2*insts) / cycles - 0.5"))) + str(6, str(1, metric("ipc", "Instructions a cycle")));
    // (Listed out of order: they are shown by their Order.)
    return {roof, launch, speed};
}

constexpr u64 kCode = 0x7f1200001000;  // (where a kernel was in the GPU's memory)

std::string fixed(u64 v, u32 n) {
    std::string s;
    for (u32 i = 0; i < n; ++i) s += static_cast<char>(i < 8 ? v >> (8 * i) : 0);
    return s;
}

// A kernel's program as nvcc -lineinfo leaves it: an ELF whose line table has
// a sequence for each kernel, both from address 0, a relocation saying which
// is whose. The stencil's: line 40, line 42 twice, line 44.
std::string cubin() {
    const std::string header = std::string("\x01\x01\xfb\x0e\x0a", 5) + std::string("\0\1\1\1\1\0\0\0\1", 9) + std::string("/src/app\0\0", 10) + std::string("stencil.cu\0\1\0\0\0", 15);
    std::string program;
    std::vector<size_t> where;
    auto from = [&](int line) {
        program += std::string("\0\x09\x02", 3);
        where.push_back(program.size());
        program += fixed(0, 8) + "\x03" + static_cast<char>(line - 1) + "\x01";
    };
    auto next = [&](int lines) { program += "\x02\x10\x03" + std::string(1, static_cast<char>(lines & 0x7f)) + "\x01"; };
    from(10), next(1);
    program += std::string("\x02\x10\0\1\1", 5);
    from(40), next(2), next(0), next(2);
    program += std::string("\x02\x10\0\1\1", 5);
    const std::string unit = fixed(2, 2) + fixed(header.size(), 4) + header + program;
    const std::string line = fixed(unit.size(), 4) + unit;
    const size_t at = 4 + 2 + 4 + header.size();
    const std::string stencil = "_Z7stencilIfEvPfi", reduce = "_Z6reducePf";
    // Sections: none, names, .symtab, .debug_line, .rel.debug_line, the two kernels'.
    const std::vector<std::pair<std::string, std::string>> parts = {
        {".strtab", {}},
        {".symtab", fixed(0, 24) + fixed(0, 4) + fixed(0x12, 2) + fixed(5, 2) + fixed(0, 16) + fixed(0, 4) + fixed(0x12, 2) + fixed(6, 2) + fixed(0, 16)},
        {".debug_line", line},
        {".rel.debug_line", fixed(at + where[0], 8) + fixed(1ull << 32 | 2, 8) + fixed(at + where[1], 8) + fixed(2ull << 32 | 2, 8)},
        {".text." + reduce, std::string(32, '\0')},
        {".text." + stencil, std::string(64, '\0')}};
    std::string table(1, '\0'), body, heads(64, '\0');
    std::vector<size_t> named;
    for (const auto& [n, b] : parts) named.push_back(table.size()), table += n + '\0';
    for (size_t i = 0; i < parts.size(); ++i) {
        const std::string& b = i == 0 ? table : parts[i].second;
        const u32 type = i == 0 ? 3 : i == 1 ? 2 : i == 3 ? 9 : 1;
        heads += fixed(named[i], 4) + fixed(type, 4) + fixed(0, 16) + fixed(64 + body.size(), 8) + fixed(b.size(), 8) + fixed(i == 1 ? 1 : i == 3 ? 2 : 0, 4) + fixed(0, 4) + fixed(1, 8) + fixed(i == 1 ? 24 : i == 3 ? 16 : 0, 8);
        body += b;
    }
    return std::string("\x7f" "ELF\2\1\1", 7) + std::string(9, '\0') + fixed(2, 2) + fixed(190, 2) + fixed(1, 4) + fixed(0, 16) + fixed(64 + body.size(), 8) + fixed(0, 4) + fixed(64, 2) + fixed(0, 4) + fixed(64, 2) + fixed(parts.size() + 1, 2) + fixed(1, 2) + body + heads;
}

std::string kernel(const Kernel& k) {
    std::string b = str(5, k.slow ? "_Z7stencilIfEvPfi" : "_Z6reducePf") + str(6, k.name.substr(0, k.name.find('<'))) + str(7, k.name) + str(10, num(1, 8) + num(2, 4) + num(3, 1)) + str(11, num(1, 256) + num(2, 1) + num(3, 1));
    auto value = [&](const std::string& name, const std::string& v) { b += str(13, num(1, id_of(name)) + v); };
    value("device__attribute_compute_capability_major", str(2, num(4, 8)));
    value("device__attribute_compute_capability_minor", str(2, num(4, 6)));
    value("device__attribute_display_name", str(2, str(1, "Test GPU")));
    value("launch__func_cache_config", str(2, str(1, k.cache)));
    value("launch__function_pcs", str(2, num(5, kCode)));
    if (k.slow)  // (samples and runs by instruction, each at its address; the last past the kernel's own lines)
        for (const auto& [name, each] : std::vector<std::pair<std::string, std::vector<u32>>>{{"smsp__pcsamp_sample_count", {10, 60, 25, 5}}, {"smsp__pcsamp_warps_issue_stalled_selected", {10, 6, 5, 0}},
                                                                                             {"smsp__pcsamp_warps_issue_stalled_long_scoreboard", {0, 50, 0, 0}}, {"smsp__pcsamp_warps_issue_stalled_long_scoreboard_not_issued", {0, 40, 0, 0}},
                                                                                             {"smsp__pcsamp_warps_issue_stalled_math", {0, 4, 20, 5}}, {"inst_executed", {1000, 2000, 1000, 10}}, {"thread_inst_executed_true", {32000, 32000, 32000, 10}}}) {
            std::string list;
            for (u32 i = 0; i < each.size(); ++i) list += str(3, str(1, num(5, kCode + 16 * i)) + str(2, num(5, each[i])));
            u64 sum = 0;
            for (const u32 n : each) sum += n;
            value(name, str(2, num(5, sum)) + list);
        }
    value("sass__inst_executed_per_opcode", str(2, num(5, 300)) + str(3, str(1, str(1, "FADD")) + str(2, num(5, 100))) + str(3, str(1, str(1, "MOV")) + str(2, num(5, 200))));
    for (const auto& [name, v] : k.values) value(name, str(2, real(3, v)));
    for (const std::string& s : sections()) b += str(17, s);
    if (!k.advice.empty())
        b += str(19, str(1, "Bottleneck") + str(2, "Bottleneck Analysis") + str(4, "SpeedOfLight") +
                         str(3, str(1, str(1, str(1, k.advice) + num(2, 4) + str(4, "Bottleneck")) + str(10, num(1, 2) + real(2, 12.5)) +
                                           str(12, str(1, str(1, "Where")) + str(2, str(1, "Place") + str(4, "loop") + str(4, "tail")) + str(2, str(1, "Samples") + num(6, 40) + num(6, 2))))) +
                         str(5, num(1, 1) + num(2, 42) + str(4, "40% of the samples") + str(6, "/src/app/stencil.cu")));
    return b;
}

std::string report(const std::string& program, const std::vector<Kernel>& kernels) {
    names.clear();
    std::string payload = sized(num(1, 1) + str(4, cubin()));
    for (const Kernel& k : kernels) payload += sized(kernel(k));
    std::string strings;
    for (const std::string& n : names) strings += str(1, n);
    const std::string head = num(1, 1) + num(2, kernels.size()) + str(3, str(8, str(1, "Nsight Compute") + str(2, "2026.4.1")) + str(9, str(1, "/work/" + program))) + str(4, strings) + num(5, payload.size());
    return std::string("NVR\0", 4) + sized(num(1, 7)) + sized(head) + payload;
}

std::vector<std::pair<std::string, double>> measured(double ns, double sm, double dram) {
    return {{"gpu__time_duration.sum", ns}, {"sm__cycles_elapsed.avg.per_second", 1.5e9}, {"sm__throughput.avg.pct_of_peak_sustained_elapsed", sm}, {"gpu__dram_throughput.avg.pct_of_peak_sustained_elapsed", dram},
            {"launch__grid_size", 32}, {"launch__thread_count", 8192}, {"sm__cycles_active.avg", 1000}, {"sm__cycles_active.max", 1200},
            {"peak_flop", 2000}, {"clock", 1.5e9}, {"peak_bytes", 4e11}, {"flops", 6e11}, {"bytes", 3e11}, {"insts", 1000}, {"cycles", 2000}};
}
std::string before() {
    return report("stencil", {{"stencil<float>(float*, int)", measured(4e6, 35, 82), "Memory is more heavily utilized than Compute: look at @url:the memory chart:https://example.com@.", true},
                              {"reduce(float*)", measured(1e6, 60, 20), {}, false}});
}
std::string after() { return report("stencil", {{"reduce(float*)", measured(1e6, 60, 20), {}, false}, {"stencil<float>(float*, int)", measured(2e6, 70, 60), {}, true, "PREFER_NONE"}}); }

std::string packed(const std::string& s) {
    std::string out(ZSTD_compressBound(s.size()), '\0');
    out.resize(ZSTD_compress(out.data(), out.size(), s.data(), s.size(), 3));
    return out;
}

std::shared_ptr<const ComputeModel> load(const std::string& bytes, std::string* why) { return ncu_load(bytes, "x.ncu-rep", {}, why); }

// A model as text: each table's rows with kernel k's values.
std::string shown(const ComputeModel& m, size_t k) {
    std::string out;
    for (const ComputeTable& t : m.tables) {
        out += t.block_no + " " + t.block + (t.sub.empty() ? "" : " / " + t.sub) + ":";
        for (const u32 i : t.metrics) {
            const ComputeMetric& mt = m.metrics[i];
            out += " " + mt.name + "=";
            if (const auto s = m.each[k]->said.find(mt.uuid); s != m.each[k]->said.end()) out += s->second;
            else if (const auto v = m.each[k]->of.find(mt.uuid); v != m.each[k]->of.end()) {
                char b[32];
                std::snprintf(b, sizeof b, "%.6g", v->second[0].second);
                out += b;
            }
            out += mt.unit;
            out += ";";
        }
        out += "\n";
    }
    return out;
}
std::string line_with(const std::string& text, const std::string& of) {
    const size_t at = text.find(of);
    return at == std::string::npos ? "none" : text.substr(text.rfind('\n', at) + 1, text.find('\n', at) - text.rfind('\n', at) - 1);
}

void a_report() {
    std::string why;
    const auto m = load(before(), &why);
    if (!m) return check("read", why, "");
    check("its heading", m->workload + " | " + m->gpu + " | " + m->arch + " | " + m->tool_name + " " + m->tool, "stencil | Test GPU | compute capability 8.6 | Nsight Compute 2026.4.1");
    std::string kernels;
    for (const ComputeKernel& k : m->kernels) kernels += k.name + " " + std::to_string(static_cast<int>(k.total / 1000)) + "; ";
    check("the kernels, the most time first", kernels, "All kernels 5000; stencil<float>(float*, int) 4000; reduce(float*) 1000; ");
    check("a kernel's shape", m->kernels[1].full, "stencil<float>(float*, int) \xC2\xB7 grid 8\xC3\x97" "4\xC3\x97" "1 \xC2\xB7 block 256\xC3\x97" "1\xC3\x97" "1");
    const std::string s = shown(*m, 1);
    check("sections by their order, a header's metrics in their units", line_with(s, "Duration="), "1 GPU Speed Of Light Throughput: Duration=4ms; SM Frequency=1.5GHz;");
    check("a chart sorted by value", line_with(s, "Throughput / Throughput"), "1 GPU Speed Of Light Throughput / Throughput: Memory [%]=82; Compute (SM) [%]=35;");
    check("what is for other chips left out", line_with(s, "Newer chips"), "none");
    check("a metric's name for this chip, a value of words", line_with(s, "Grid Size="), "2 Launch Statistics: Grid Size=32; Cache Mode=PREFER_SHARED; Threads=8192;");
    check("a table of suffixes", line_with(s, "/ Clocks"), "2 Launch Statistics / Clocks: SM Active avg=1000cycles; SM Active max=1200cycles;");
    check("a metric's instances, the largest first", line_with(s, "/ Opcodes"), "2 Launch Statistics / Opcodes: MOV=200inst; FADD=100inst;");
    check("a metric worked out from others", line_with(s, "Instructions a cycle"), "3 Roofline Model: Instructions a cycle=1;");
    check("every metric by its own name last", line_with(s, "Every metric / gpu:"), "5 Every metric / gpu: gpu__dram_throughput.avg.pct_of_peak_sustained_elapsed=82; gpu__time_duration.sum=4ms;");
    check("all kernels: the mean, least and most", [&] {
        for (const ComputeMetric& mt : m->metrics)
            if (mt.name == "Duration") {
                std::string out;
                for (const auto& [n, v] : m->all->of.at(mt.uuid)) out += n + " " + std::to_string(static_cast<int>(v * 10)) + " ";
                return out;
            }
        return std::string("no Duration");
    }(), "Avg 25 Min 10 Max 40 ");
    check("the roofline's plot", m->has_roof && m->roof.plots.size() == 1 && m->roof_no == "3" && m->roof.plots[0].name == "Single Precision");
    if (m->has_roof) {
        const ComputeRoof::Plot& p = m->roof.plots[0];
        check("its ceiling: metrics times a rate", p.ceilings.size() == 1 && std::lround(p.ceilings[0].peak) == 3000 && std::lround(p.ceilings[0].gbs) == 400);
        check("what each kernel reached", p.points.size() == 2 && p.points[0].kernel == 1 && std::fabs(p.points[0].x - 2) < 1e-9 && std::lround(p.points[0].y) == 600);
    }
    std::string lines;
    for (const ComputeNote& n : m->each[1]->notes)
        if (n.block_no == "4") lines += n.title + " | " + n.text[0] + " | " + n.file + ":" + std::to_string(n.line) + "\n";
    check("where in the source it spent its time: the samples by line, the most first", lines,
          "stencil.cu:42  85.0% of the samples | 85 samples, waiting for: long scoreboard 58.8%, math 28.2%; 3,000 instructions run, by 21.3 threads each | /src/app/stencil.cu:42\n"
          "stencil.cu:40  10.0% of the samples | 10 samples; 1,000 instructions run, by 32.0 threads each | /src/app/stencil.cu:40\n"
          "stencil.cu:44  5.0% of the samples | 5 samples, waiting for: math 100.0%; 10 instructions run, by 1.0 threads each | /src/app/stencil.cu:44\n");
    if (m->each[1]->notes.size() != 4) return check("the notes", std::to_string(m->each[1]->notes.size()), "4");
    const ComputeNote& n = m->each[1]->notes[3];
    check("its place, where Enter goes", n.file + ":" + std::to_string(n.line), "/src/app/stencil.cu:42");
    check("the advice: its section, title and speedup", n.block_no + " " + n.title, "1 Bottleneck Analysis: Bottleneck (expected speedup 12.5% of the kernel)");
    std::string text;
    for (const std::string& l : n.text) text += l + "|";
    check("its words without their markup, its table, its place", text, "Memory is more heavily utilized than Compute: look at the memory chart (https://example.com).|Where:|  Place  Samples|  loop   40|  tail   2|stencil.cu:42 40% of the samples|");
    check("as a table", compute_table(*m)->rows() > 40);
}

void compared() {
    std::string why;
    const auto b = load(before(), &why), a = load(packed(after()), &why);
    if (!a || !b) return check("read", why, "");
    const auto m = compute_against(*a, b);
    check("the order is each report's own", m->kernels[1].name + ", " + b->kernels[1].name, "stencil<float>(float*, int), stencil<float>(float*, int)");
    check("a kernel's place in the baseline, by name", std::to_string(compute_base_kernel(*m, 1)) + std::to_string(compute_base_kernel(*m, 2)) + std::to_string(compute_base_kernel(*m, 0)), "120");
    check("against none", compute_against(*m, nullptr)->base == nullptr);
}

// Reports cut short or changed anywhere end with a reason or a model, never otherwise.
void damaged() {
    const std::string whole = before();
    std::string why;
    check("not a report", !load("not one", &why) && !why.empty());
    for (size_t n = 0; n < whole.size(); n += 7) {
        why.clear();
        if (!load(whole.substr(0, n), &why)) check("a reason", !why.empty());
    }
    for (size_t i = 4; i < whole.size(); i += 3) {
        std::string b = whole;
        b[i] = static_cast<char>(b[i] ^ (1 << (i % 8)));
        load(b, &why);
    }
}

int show(const char* path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    std::string why;
    const auto m = load(s.str(), &why);
    if (!m) return std::printf("not read: %s\n", why.c_str()), 1;
    std::printf("%s | %s | %s | %s %s\n", m->workload.c_str(), m->gpu.c_str(), m->arch.c_str(), m->tool_name.c_str(), m->tool.c_str());
    for (size_t k = 1; k < m->kernels.size(); ++k) {
        std::printf("kernel %s %.0f ns\n%s", m->kernels[k].full.c_str(), m->kernels[k].total, shown(*m, k).c_str());
        for (const ComputeNote& n : m->each[k]->notes) {
            std::printf("note %d %s %s\n", static_cast<int>(n.kind), n.block_no.c_str(), n.title.c_str());
            for (const std::string& l : n.text) std::printf("    %s\n", l.c_str());
        }
    }
    for (const ComputeRoof::Plot& p : m->roof.plots) {
        std::printf("roofline %s:", p.name.c_str());
        for (const auto& c : p.ceilings) std::printf(" %s %.6g GFLOP/s %.6g GB/s;", c.name.c_str(), c.peak, c.gbs);
        for (const auto& q : p.points) std::printf(" kernel %u %s at %.6g, %.6g;", q.kernel, q.name.c_str(), q.x, q.y);
        std::printf("\n");
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 3 && !std::strcmp(argv[1], "show")) return show(argv[2]);
    if (argc == 3 && !std::strcmp(argv[1], "make")) {
        std::ofstream(std::string(argv[2]) + "/before.ncu-rep", std::ios::binary) << before();
        std::ofstream(std::string(argv[2]) + "/after.ncu-repz", std::ios::binary) << packed(after());
        return 0;
    }
    a_report();
    compared();
    damaged();
    std::printf("%s\n", failed ? "FAILED" : "ok");
    return failed != 0;
}
